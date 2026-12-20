/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * max1: the EUI 5.8 (Android 6) camera HAL calls android::Fence::~Fence()
 * out of line. Android 11 libui has it inline. Layout is identical on
 * 32-bit (LightRefBase mCount @0, fd @4), so close the fd here.
 */
#include <unistd.h>
#include <android/fdsan.h>

extern "C" void _ZN7android5FenceD1Ev(void *self) {
    int fd = *reinterpret_cast<int *>(reinterpret_cast<char *>(self) + 4);
    /* Fences created by Android 11 libui own their fd through unique_fd,
     * so close it with its fdsan owner tag. */
    if (fd >= 0) android_fdsan_close_with_tag(fd, android_fdsan_get_owner_tag(fd));
}

/*
 * The EUI HAL also exposes HAL1 through open_legacy, but its HAL1 device is
 * broken with HAL3 enabled (get_parameters returns an error code as a
 * string), which crashes the provider while enumerating device@1.0.
 * The HAL's module symbol is renamed HMI -> HMX in the binary (see HMX
 * below), and this library exports a forwarding HMI without open_legacy (and with the
 * Android 7+ init hook explicitly NULL, which the Android 6 struct lacks).
 */
#include <hardware/camera_common.h>
#include <hardware/hardware.h>
#include <hardware/camera3.h>

#include <elf.h>
#include <errno.h>
#include <link.h>
#include <string.h>
#include <log/log.h>

/* The HAL's own module symbol was renamed HMI -> HMX in the binary. Its
 * unchanged GNU hash table cannot find "HMX" any more, so:
 *  - symbolic references from the HAL bind to the HMX storage exported here
 *    (kept as a copy of the real module),
 *  - the real, HAL-initialized module is found by scanning its .dynsym. */
extern "C" __attribute__((visibility("default"))) camera_module_t HMX = {};
static camera_module_t *g_real;

static int find_real_cb(struct dl_phdr_info *info, size_t, void *) {
    if (!info->dlpi_name || !strstr(info->dlpi_name, "hw/camera.msm8994.so")) return 0;
    const ElfW(Dyn) *dyn = nullptr;
    for (int i = 0; i < info->dlpi_phnum; i++)
        if (info->dlpi_phdr[i].p_type == PT_DYNAMIC)
            dyn = reinterpret_cast<const ElfW(Dyn) *>(info->dlpi_addr + info->dlpi_phdr[i].p_vaddr);
    if (!dyn) return 0;
    const ElfW(Sym) *symtab = nullptr;
    const char *strtab = nullptr;
    for (; dyn->d_tag != DT_NULL; dyn++) {
        if (dyn->d_tag == DT_SYMTAB) symtab = reinterpret_cast<const ElfW(Sym) *>(info->dlpi_addr + dyn->d_un.d_ptr);
        if (dyn->d_tag == DT_STRTAB) strtab = reinterpret_cast<const char *>(info->dlpi_addr + dyn->d_un.d_ptr);
    }
    if (!symtab || !strtab || reinterpret_cast<const char *>(symtab) >= strtab) return 0;
    /* .dynsym is laid out right before .dynstr */
    uint32_t nsyms = (strtab - reinterpret_cast<const char *>(symtab)) / sizeof(ElfW(Sym));
    for (uint32_t i = 0; i < nsyms; i++) {
        if (symtab[i].st_shndx != SHN_UNDEF && strcmp(strtab + symtab[i].st_name, "HMX") == 0) {
            g_real = reinterpret_cast<camera_module_t *>(info->dlpi_addr + symtab[i].st_value);
            return 1;
        }
    }
    return 0;
}

static camera_module_t &real() {
    if (!g_real) {
        dl_iterate_phdr(find_real_cb, nullptr);
        if (g_real) {
            __android_log_print(ANDROID_LOG_INFO, "max1_camshim",
                "real=%p tag=%#x methods=%p ncam=%p | HMX tag=%#x methods=%p ncam=%p",
                g_real, g_real->common.tag, g_real->common.methods, g_real->get_number_of_cameras,
                HMX.common.tag, HMX.common.methods, HMX.get_number_of_cameras);
            /* The HAL's initializer is split: .common lands in the exported
             * HMX (symbolic reference), the function pointers in its own
             * copy. Merge both so either view is complete. */
            if (g_real->common.tag == 0) g_real->common = HMX.common;
            if (HMX.get_number_of_cameras == nullptr) {
                hw_module_t common = HMX.common;
                memcpy(&HMX, g_real, sizeof(HMX));
                HMX.common = common;
            }
        }
    }
    return *g_real;
}

/*
 * The EUI HAL3 flush() dereferences NULL when the framework flushes before
 * reconfiguring streams (e.g. switching to video). Report flush as a no-op:
 * Camera3Device then simply waits for in-flight requests to drain.
 */
static camera3_device_ops_t g_ops;
static bool g_ops_init;

static int noop_flush(const struct camera3_device *) { return 0; }

static int fwd_open(const hw_module_t *, const char *id, hw_device_t **dev) {
    real(); /* merge views; the HAL checks module == &HMX.common */
    int ret = HMX.common.methods->open(&HMX.common, id, dev);
    if (ret == 0 && dev && *dev && (*dev)->version >= CAMERA_DEVICE_API_VERSION_3_0) {
        camera3_device_t *cam = reinterpret_cast<camera3_device_t *>(*dev);
        if (!g_ops_init) {
            g_ops = *cam->ops;
            g_ops.flush = noop_flush;
            g_ops_init = true;
        }
        cam->ops = &g_ops;
    }
    return ret;
}
static hw_module_methods_t fwd_methods = {.open = fwd_open};

static int fwd_get_number_of_cameras() { return real().get_number_of_cameras(); }
static int fwd_get_camera_info(int id, struct camera_info *info) {
    return real().get_camera_info(id, info);
}
static int fwd_set_callbacks(const camera_module_callbacks_t *cb) {
    return real().set_callbacks(cb);
}
static void fwd_get_vendor_tag_ops(vendor_tag_ops_t *ops) { real().get_vendor_tag_ops(ops); }
static int fwd_set_torch_mode(const char *id, bool enabled) {
    return real().set_torch_mode ? real().set_torch_mode(id, enabled) : -ENOSYS;
}

extern "C" camera_module_t HAL_MODULE_INFO_SYM __attribute__((visibility("default"))) = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = CAMERA_MODULE_API_VERSION_2_4,
        .hal_api_version = HARDWARE_HAL_API_VERSION,
        .id = CAMERA_HARDWARE_MODULE_ID,
        .name = "QCamera Module (EUI, max1 wrapper)",
        .author = "Qualcomm Innovation Center Inc / LineageOS",
        .methods = &fwd_methods,
        .dso = nullptr,
        .reserved = {0},
    },
    .get_number_of_cameras = fwd_get_number_of_cameras,
    .get_camera_info = fwd_get_camera_info,
    .set_callbacks = fwd_set_callbacks,
    .get_vendor_tag_ops = fwd_get_vendor_tag_ops,
    .open_legacy = nullptr,
    .set_torch_mode = fwd_set_torch_mode,
    .init = nullptr,
    .reserved = {nullptr},
};
