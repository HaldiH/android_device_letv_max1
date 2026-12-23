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
#include <hardware/gralloc.h>

#include <elf.h>
#include <errno.h>
#include <dlfcn.h>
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
 * The EUI HAL3 flush() walks mStreamInfo and calls stop()/start() on every
 * stream's channel (stream->priv) without a NULL check; a stream without a
 * channel crashed the provider (seen when switching to video). Give such
 * streams a dummy channel whose virtual methods all return 0 for the
 * duration of flush.
 *   QCamera3HardwareInterface (camera3_device_t.priv):
 *     +0x2655c  List<stream_info_t*> sentinel node pointer
 *   node: [0] stream_info_t*, [8] next;  stream_info_t: [0] camera3_stream_t*
 */
static const size_t kStreamInfoListOff = 0x26400 + 348;
static int dummy_method(void *) { return 0; }
typedef int (*dummy_fn)(void *);
static dummy_fn g_dummy_vtbl[64];
static struct { dummy_fn *vtbl; char pad[256]; } g_dummy_chan;

#include <cutils/properties.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <vector>

static int (*g_real_flush)(const struct camera3_device *);
static pthread_mutex_t g_flush_lock = PTHREAD_MUTEX_INITIALIZER;

__attribute__((unused)) static int safe_flush(const struct camera3_device *dev) {
    if (!g_real_flush) return 0;
    pthread_mutex_lock(&g_flush_lock);
    if (!g_dummy_chan.vtbl) {
        for (auto &f : g_dummy_vtbl) f = dummy_method;
        g_dummy_chan.vtbl = g_dummy_vtbl;
    }
    std::vector<camera3_stream_t *> patched;
    char *hw = static_cast<char *>(dev->priv);
    void **sentinel = hw ? *reinterpret_cast<void ***>(hw + kStreamInfoListOff) : nullptr;
    int guard = 0;
    for (void **node = sentinel ? static_cast<void **>(sentinel[2]) : nullptr;
         node && node != sentinel && guard < 32; node = static_cast<void **>(node[2]), guard++) {
        camera3_stream_t *s = node[0] ? *static_cast<camera3_stream_t **>(node[0]) : nullptr;
        if (s && !s->priv) {
            s->priv = &g_dummy_chan;
            patched.push_back(s);
        }
    }
    __android_log_print(ANDROID_LOG_INFO, "max1_camshim", "flush: %zu stream(s) without channel",
                        patched.size());
    int ret = g_real_flush(dev);
    for (auto *s : patched)
        if (s->priv == &g_dummy_chan) s->priv = nullptr;
    pthread_mutex_unlock(&g_flush_lock);
    return ret;
}

/*
 * After a flash still capture the daemon stops filling the in-flight preview
 * buffers until a new request arrives. API1 (Camera2Client) stops the
 * repeating request for takePicture() and then waits for the HAL to drain,
 * so it times out after 5 s and errors the device. Track every output buffer
 * handed to the HAL; when nothing has moved for kStallNs after a still (BLOB)
 * request, return the stuck buffers to the framework with an error status
 * (ERROR_BUFFER, the request itself and its JPEG stay valid). If the HAL
 * returns them later, those late copies are dropped.
 */
struct PendingBuf {
    uint32_t frame;
    camera3_stream_t *stream;
    buffer_handle_t *buffer;
};
static const camera3_callback_ops_t *g_cb;
static camera3_callback_ops_t g_cb_wrap;
static const camera3_device_t *g_dev;
static pthread_mutex_t g_track_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_faked_cond = PTHREAD_COND_INITIALIZER;
static std::vector<PendingBuf> g_pending, g_faked;
static int64_t g_last_req, g_last_res, g_armed_at;
static const int64_t kArmNs = 15000000000LL; /* a capture sequence never takes longer */
static bool g_watch_run, g_armed;
static int g_in_pcr;
static bool g_wd_always = true;
static pthread_t g_watch_thread;
static const int64_t kStallNs = 600000000LL;

static int64_t now_ns() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static bool take(std::vector<PendingBuf> &v, uint32_t frame, const camera3_stream_buffer_t &b) {
    for (auto it = v.begin(); it != v.end(); ++it)
        if (it->frame == frame && it->stream == b.stream && it->buffer == b.buffer) {
            v.erase(it);
            return true;
        }
    return false;
}

static void wrap_result(const camera3_callback_ops_t *, const camera3_capture_result_t *r) {
    std::vector<camera3_stream_buffer_t> keep;
    pthread_mutex_lock(&g_track_lock);
    g_last_res = now_ns();
    for (uint32_t i = 0; i < r->num_output_buffers; i++) {
        const camera3_stream_buffer_t &b = r->output_buffers[i];
        if (take(g_faked, r->frame_number, b)) {
            /* already returned as an error buffer: drop the late copy */
            if (b.release_fence >= 0) close(b.release_fence);
            pthread_cond_broadcast(&g_faked_cond);
            continue;
        }
        take(g_pending, r->frame_number, b);
        keep.push_back(b);
    }
    pthread_mutex_unlock(&g_track_lock);
    if (keep.size() == r->num_output_buffers) {
        g_cb->process_capture_result(g_cb, r);
        return;
    }
    __android_log_print(ANDROID_LOG_INFO, "max1_camshim", "frame %u: dropped %zu late buffer(s)",
                        r->frame_number, r->num_output_buffers - keep.size());
    if (keep.empty() && !r->result && !r->input_buffer) return;
    camera3_capture_result_t copy = *r;
    copy.num_output_buffers = keep.size();
    copy.output_buffers = keep.empty() ? nullptr : keep.data();
    g_cb->process_capture_result(g_cb, &copy);
}

static void wrap_notify(const camera3_callback_ops_t *, const camera3_notify_msg_t *m) {
    pthread_mutex_lock(&g_track_lock);
    g_last_res = now_ns();
    pthread_mutex_unlock(&g_track_lock);
    g_cb->notify(g_cb, m);
}

static void fail_stuck_buffers(std::vector<PendingBuf> &stuck) {
    for (auto &p : stuck) {
        camera3_notify_msg_t msg = {};
        msg.type = CAMERA3_MSG_ERROR;
        msg.message.error.frame_number = p.frame;
        msg.message.error.error_stream = p.stream;
        msg.message.error.error_code = CAMERA3_MSG_ERROR_BUFFER;
        g_cb->notify(g_cb, &msg);
        camera3_stream_buffer_t b = {};
        b.stream = p.stream;
        b.buffer = p.buffer;
        b.status = CAMERA3_BUFFER_STATUS_ERROR;
        b.acquire_fence = -1;
        b.release_fence = -1;
        camera3_capture_result_t r = {};
        r.frame_number = p.frame;
        r.num_output_buffers = 1;
        r.output_buffers = &b;
        r.partial_result = 0;
        g_cb->process_capture_result(g_cb, &r);
    }
}

static void *watch_fn(void *) {
    while (true) {
        usleep(100000);
        std::vector<PendingBuf> stuck;
        pthread_mutex_lock(&g_track_lock);
        if (!g_watch_run) { pthread_mutex_unlock(&g_track_lock); break; }
        int64_t t = now_ns();
        /* Only after a still (BLOB) request: preview start-up may also go
         * >1 s without results while process_capture_request blocks. */
        /* Armed after a still/precapture request, or always unless
         * persist.vendor.camera.max1.wd_always=0: the daemon also keeps
         * preview buffers when the repeating request stops (stopPreview
         * after a flash shot). Startup is safe: the framework then sits in
         * process_capture_request (g_in_pcr > 0) while the HAL fills. */
        if (g_armed && t - g_armed_at > kArmNs) g_armed = false;
        if ((g_armed || g_wd_always) && g_in_pcr == 0 && !g_pending.empty() && g_dev &&
            t - g_last_res > kStallNs && t - g_last_req > kStallNs) {
            g_armed = false;
            for (auto &p : g_pending)
                if (p.stream->format != HAL_PIXEL_FORMAT_BLOB) stuck.push_back(p);
            for (auto &p : stuck) {
                camera3_stream_buffer_t b = {p.stream, p.buffer, 0, -1, -1};
                take(g_pending, p.frame, b);
                g_faked.push_back(p);
            }
            if (g_faked.size() > 64) g_faked.erase(g_faked.begin(), g_faked.end() - 64);
        }
        pthread_mutex_unlock(&g_track_lock);
        if (!stuck.empty()) {
            __android_log_print(ANDROID_LOG_WARN, "max1_camshim",
                                "HAL stalled (no requests/results): returning %zu buffer(s) "
                                "(frames %u-%u) with error", stuck.size(), stuck.front().frame,
                                stuck.back().frame);
            fail_stuck_buffers(stuck);
        }
    }
    return nullptr;
}

/*
 * preview + video + 21 MP JPEG together makes VIDIOC_STREAMON fail on the
 * video channel (SOF freeze). When a video encoder stream is configured,
 * hide the BLOB stream from the HAL and fail any buffer requested on it
 * (video snapshot) with ERROR_BUFFER.
 */
static camera3_stream_t *g_hidden_blob;
static int (*g_real_configure)(const struct camera3_device *, camera3_stream_configuration_t *);

static int configure_hide_blob(const struct camera3_device *dev, camera3_stream_configuration_t *cfg) {
    g_hidden_blob = nullptr;
    camera3_stream_t *blob = nullptr;
    bool video = false;
    for (uint32_t i = 0; i < cfg->num_streams; i++) {
        camera3_stream_t *st = cfg->streams[i];
        if (st->stream_type == CAMERA3_STREAM_OUTPUT && st->format == HAL_PIXEL_FORMAT_BLOB)
            blob = st;
        if (st->usage & GRALLOC_USAGE_HW_VIDEO_ENCODER) video = true;
    }
    if (!blob || !video) return g_real_configure(dev, cfg);
    std::vector<camera3_stream_t *> streams;
    for (uint32_t i = 0; i < cfg->num_streams; i++)
        if (cfg->streams[i] != blob) streams.push_back(cfg->streams[i]);
    camera3_stream_configuration_t c = *cfg;
    c.num_streams = streams.size();
    c.streams = streams.data();
    int ret = g_real_configure(dev, &c);
    if (ret == 0) {
        blob->max_buffers = 1;
        blob->usage |= GRALLOC_USAGE_SW_WRITE_OFTEN;
        blob->priv = nullptr;
        g_hidden_blob = blob;
        __android_log_print(ANDROID_LOG_INFO, "max1_camshim",
                            "video config: JPEG stream %ux%u hidden from the HAL", blob->width,
                            blob->height);
    }
    return ret;
}

static void fail_hidden(uint32_t frame, const camera3_stream_buffer_t &in, bool whole_request) {
    camera3_notify_msg_t msg = {};
    msg.type = CAMERA3_MSG_ERROR;
    msg.message.error.frame_number = frame;
    msg.message.error.error_stream = whole_request ? nullptr : in.stream;
    msg.message.error.error_code = whole_request ? CAMERA3_MSG_ERROR_REQUEST : CAMERA3_MSG_ERROR_BUFFER;
    g_cb->notify(g_cb, &msg);
    camera3_stream_buffer_t b = in;
    b.status = CAMERA3_BUFFER_STATUS_ERROR;
    b.release_fence = in.acquire_fence; /* hand the unused acquire fence back */
    b.acquire_fence = -1;
    camera3_capture_result_t r = {};
    r.frame_number = frame;
    r.num_output_buffers = 1;
    r.output_buffers = &b;
    g_cb->process_capture_result(g_cb, &r);
}

static int (*g_real_initialize)(const struct camera3_device *, const camera3_callback_ops_t *);
static int (*g_real_pcr)(const struct camera3_device *, camera3_capture_request_t *);
static int (*g_real_close)(hw_device_t *);

static int wrap_initialize(const struct camera3_device *dev, const camera3_callback_ops_t *cb) {
    g_cb = cb;
    g_cb_wrap = *cb;
    g_cb_wrap.process_capture_result = wrap_result;
    g_cb_wrap.notify = wrap_notify;
    pthread_mutex_lock(&g_track_lock);
    g_dev = dev;
    g_pending.clear();
    g_faked.clear();
    g_last_req = g_last_res = now_ns();
    g_armed = false;
    g_in_pcr = 0;
    g_wd_always = property_get_bool("persist.vendor.camera.max1.wd_always", true);
    if (!g_watch_run) {
        g_watch_run = true;
        pthread_create(&g_watch_thread, nullptr, watch_fn, nullptr);
    }
    pthread_mutex_unlock(&g_track_lock);
    return g_real_initialize(dev, &g_cb_wrap);
}

static int track_pcr(const struct camera3_device *dev, camera3_capture_request_t *req);

static int wrap_pcr(const struct camera3_device *dev, camera3_capture_request_t *req) {
    camera3_stream_t *hidden = g_hidden_blob;
    int idx = -1;
    for (uint32_t i = 0; hidden && i < req->num_output_buffers; i++)
        if (req->output_buffers[i].stream == hidden) idx = i;
    if (idx < 0) return track_pcr(dev, req);
    camera3_stream_buffer_t blob = req->output_buffers[idx];
    std::vector<camera3_stream_buffer_t> rest;
    for (uint32_t i = 0; i < req->num_output_buffers; i++)
        if ((int)i != idx) rest.push_back(req->output_buffers[i]);
    __android_log_print(ANDROID_LOG_WARN, "max1_camshim",
                        "frame %u: JPEG requested during video, not supported", req->frame_number);
    if (rest.empty()) {
        fail_hidden(req->frame_number, blob, true);
        return 0;
    }
    camera3_capture_request_t r = *req;
    r.num_output_buffers = rest.size();
    r.output_buffers = rest.data();
    int ret = track_pcr(dev, &r);
    if (ret == 0) fail_hidden(req->frame_number, blob, false);
    return ret;
}

static bool faked_in_use(const camera3_capture_request_t *req) {
    for (uint32_t i = 0; i < req->num_output_buffers; i++)
        for (auto &p : g_faked)
            if (p.buffer == req->output_buffers[i].buffer) return true;
    return false;
}

static int track_pcr(const struct camera3_device *dev, camera3_capture_request_t *req) {
    pthread_mutex_lock(&g_track_lock);
    /* A buffer we returned with an error may still be held by the HAL; the
     * framework can reuse it right away (preview restart). Wait for the HAL's
     * late copy before handing it back, else the request fails. */
    if (faked_in_use(req)) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += 1;
        while (faked_in_use(req))
            if (pthread_cond_timedwait(&g_faked_cond, &g_track_lock, &ts) != 0) break;
        if (faked_in_use(req)) {
            __android_log_print(ANDROID_LOG_WARN, "max1_camshim",
                                "frame %u: reused buffer still held by HAL after 1 s",
                                req->frame_number);
            /* the HAL will never return it: forget it, the request may fail */
            for (uint32_t i = 0; i < req->num_output_buffers; i++)
                for (auto it = g_faked.begin(); it != g_faked.end();)
                    it = it->buffer == req->output_buffers[i].buffer ? g_faked.erase(it) : it + 1;
        }
    }
    g_last_req = now_ns();
    for (uint32_t i = 0; i < req->num_output_buffers; i++) {
        const camera3_stream_buffer_t &b = req->output_buffers[i];
        g_pending.push_back({req->frame_number, b.stream, b.buffer});
        if (b.stream && b.stream->format == HAL_PIXEL_FORMAT_BLOB) g_armed = true, g_armed_at = g_last_req;
    }
    if (req->settings) {
        camera_metadata_ro_entry_t e;
        if (find_camera_metadata_ro_entry(req->settings, ANDROID_CONTROL_AE_PRECAPTURE_TRIGGER,
                                          &e) == 0 && e.count &&
            e.data.u8[0] == ANDROID_CONTROL_AE_PRECAPTURE_TRIGGER_START)
            g_armed = true, g_armed_at = g_last_req;
    }
    g_in_pcr++;
    pthread_mutex_unlock(&g_track_lock);
    int ret = g_real_pcr(dev, req);
    pthread_mutex_lock(&g_track_lock);
    g_in_pcr--;
    g_last_req = now_ns();
    if (ret != 0)
        for (uint32_t i = 0; i < req->num_output_buffers; i++)
            take(g_pending, req->frame_number, req->output_buffers[i]);
    pthread_mutex_unlock(&g_track_lock);
    return ret;
}

/* max1 torch: LM3643 through the kernel's flashled nodes, which also power the rear sensor:
 * never touch them while a camera is open. */
#include <fcntl.h>
#define MAX1_TORCH "/sys/devices/soc.0/qcom,camera-flash.79/"
static pthread_mutex_t g_torch_lock = PTHREAD_MUTEX_INITIALIZER;
static const camera_module_callbacks_t *g_torch_cb;
static int g_cam_open;
static bool g_torch_on;

static int torch_write(const char *node, const char *val) {
    int fd = open(node, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    ssize_t n = write(fd, val, strlen(val));
    int ret = n < 0 ? -errno : 0;
    close(fd);
    return ret;
}
static int torch_hw(bool on) {
    int a = torch_write(on ? MAX1_TORCH "flashled1" : MAX1_TORCH "flashled2", on ? "90" : "0");
    int b = torch_write(on ? MAX1_TORCH "flashled2" : MAX1_TORCH "flashled1", on ? "90" : "0");
    if (a || b) __android_log_print(ANDROID_LOG_ERROR, "max1_camshim", "torch %d: %d %d", on, a, b);
    return a ? a : b;
}
static void torch_notify(int status) {
    if (g_torch_cb && g_torch_cb->torch_mode_status_change)
        g_torch_cb->torch_mode_status_change(g_torch_cb, "0", status);
}
static void torch_camera_opening() {
    pthread_mutex_lock(&g_torch_lock);
    if (g_cam_open++ == 0) {
        if (g_torch_on) { torch_hw(false); g_torch_on = false; }
        torch_notify(TORCH_MODE_STATUS_NOT_AVAILABLE);
    }
    pthread_mutex_unlock(&g_torch_lock);
}
static void torch_camera_closed() {
    pthread_mutex_lock(&g_torch_lock);
    if (g_cam_open > 0 && --g_cam_open == 0) torch_notify(TORCH_MODE_STATUS_AVAILABLE_OFF);
    pthread_mutex_unlock(&g_torch_lock);
}

/* Give the framework spare preview buffers: see tools/flashfreeze23.py */
static int wrap_configure(const struct camera3_device *dev, camera3_stream_configuration_t *cfg) {
    int ret = configure_hide_blob(dev, cfg);
    int extra = property_get_int32("persist.vendor.camera.max1.extra_buf", 0);
    if (ret != 0 || extra <= 0 || extra > 8) extra = 0;
    for (uint32_t i = 0; ret == 0 && i < cfg->num_streams; i++) {
        camera3_stream_t *st = cfg->streams[i];
        uint32_t was = st->max_buffers;
        if (st->stream_type == CAMERA3_STREAM_OUTPUT && st->format != HAL_PIXEL_FORMAT_BLOB &&
            !(st->usage & GRALLOC_USAGE_HW_VIDEO_ENCODER))
            st->max_buffers += extra;
        __android_log_print(ANDROID_LOG_INFO, "max1_camshim",
                            "stream %ux%u fmt 0x%x usage 0x%x: max_buffers %u -> %u", st->width,
                            st->height, st->format, st->usage, was, st->max_buffers);
    }
    return ret;
}

static int wrap_close(hw_device_t *dev) {
    bool join = false;
    pthread_mutex_lock(&g_track_lock);
    if (g_watch_run) { g_watch_run = false; join = true; }
    g_dev = nullptr;
    pthread_mutex_unlock(&g_track_lock);
    if (join) pthread_join(g_watch_thread, nullptr);
    int ret = g_real_close(dev);
    torch_camera_closed();
    return ret;
}

static camera3_device_ops_t g_ops;
static bool g_ops_init;

static int noop_flush(const struct camera3_device *) { return 0; }

static int fwd_open(const hw_module_t *, const char *id, hw_device_t **dev) {
    real(); /* merge views; the HAL checks module == &HMX.common */
    torch_camera_opening();
    int ret = HMX.common.methods->open(&HMX.common, id, dev);
    /* wrap_close() is only installed on HAL3 devices */
    if (ret != 0 || !dev || !*dev || (*dev)->version < CAMERA_DEVICE_API_VERSION_3_0)
        torch_camera_closed();
    if (ret == 0 && dev && *dev && (*dev)->version >= CAMERA_DEVICE_API_VERSION_3_0) {
        camera3_device_t *cam = reinterpret_cast<camera3_device_t *>(*dev);
        if (!g_ops_init) {
            g_ops = *cam->ops;
            g_real_flush = cam->ops->flush;
            g_real_initialize = cam->ops->initialize;
            g_real_pcr = cam->ops->process_capture_request;
            g_real_configure = cam->ops->configure_streams;
            g_ops.configure_streams = wrap_configure;
            /* Framework-initiated flush stays a no-op: the real one can wedge
             * the daemon (STREAMOFF timeouts) when the session is already in
             * error; only the stall watchdog below uses safe_flush. */
            g_ops.flush = noop_flush;
            g_ops.initialize = wrap_initialize;
            g_ops.process_capture_request = wrap_pcr;
            g_ops_init = true;
        }
        cam->ops = &g_ops;
        g_real_close = cam->common.close;
        cam->common.close = wrap_close;
    }
    return ret;
}
static hw_module_methods_t fwd_methods = {.open = fwd_open};

static int fwd_get_number_of_cameras() { return real().get_number_of_cameras(); }
/*
 * The HAL reports 66 ms min frame duration for every JPEG size >= 4608x3456,
 * so Camera2Client (API1) runs in "slowJpeg" mode: the JPEG stream is only
 * added (stream reconfiguration) between the AE precapture sequence and the
 * capture. The daemon then fires the main flash on the reconfiguration, not
 * on the capture frame, and flash photos come out black. Advertise the BLOB
 * streams at <= 33.3 ms so the JPEG stream is configured with preview.
 * (persist.vendor.camera.max1.cap_jpeg=0 disables it.) Side effect: API1
 * video mode then also configures the JPEG stream next to the video stream,
 * which this HAL cannot stream; see the configure_streams wrapper.
 */
#include <system/camera_metadata.h>
#include <cutils/properties.h>
#define MAX_CAMS 4
static camera_metadata_t *g_static[MAX_CAMS];
static const int64_t kMaxBlobDuration = 33333333LL;

static const camera_metadata_t *fix_static(int id, const camera_metadata_t *src) {
    if (id < 0 || id >= MAX_CAMS || !src) return src;
    if (g_static[id]) return g_static[id];
    if (!property_get_bool("persist.vendor.camera.max1.cap_jpeg", true)) return src;
    /* Only cameras with a flash: the front camera's capture breaks with the
     * JPEG stream configured next to preview. */
    camera_metadata_ro_entry_t f;
    if (find_camera_metadata_ro_entry(src, ANDROID_FLASH_INFO_AVAILABLE, &f) != 0 || !f.count ||
        f.data.u8[0] != ANDROID_FLASH_INFO_AVAILABLE_TRUE)
        return src;
    camera_metadata_t *m = clone_camera_metadata(src);
    if (!m) return src;
    camera_metadata_entry_t e;
    if (find_camera_metadata_entry(m, ANDROID_SCALER_AVAILABLE_MIN_FRAME_DURATIONS, &e) == 0) {
        int n = 0;
        for (size_t i = 0; i + 3 < e.count; i += 4) {
            if (e.data.i64[i] == HAL_PIXEL_FORMAT_BLOB && e.data.i64[i + 3] > kMaxBlobDuration) {
                e.data.i64[i + 3] = kMaxBlobDuration; /* entry data points into m */
                n++;
            }
        }
        __android_log_print(ANDROID_LOG_INFO, "max1_camshim",
                            "camera %d: capped %d BLOB min frame durations", id, n);
    }
    g_static[id] = m;
    return m;
}

static int fwd_get_camera_info(int id, struct camera_info *info) {
    int ret = real().get_camera_info(id, info);
    if (ret == 0 && info && info->device_version >= CAMERA_DEVICE_API_VERSION_3_0)
        info->static_camera_characteristics = fix_static(id, info->static_camera_characteristics);
    return ret;
}
static int fwd_set_callbacks(const camera_module_callbacks_t *cb) {
    g_torch_cb = cb;
    return real().set_callbacks(cb);
}
static void fwd_get_vendor_tag_ops(vendor_tag_ops_t *ops) { real().get_vendor_tag_ops(ops); }
static int fwd_set_torch_mode(const char *id, bool enabled) {
    if (!id) return -EINVAL;
    if (strcmp(id, "0") != 0) return strcmp(id, "1") == 0 ? -ENOSYS : -EINVAL;
    pthread_mutex_lock(&g_torch_lock);
    int ret = 0;
    if (g_cam_open) {
        ret = -EBUSY;
    } else {
        if (enabled != g_torch_on) ret = torch_hw(enabled);
        if (ret == 0) {
            g_torch_on = enabled;
            torch_notify(enabled ? TORCH_MODE_STATUS_AVAILABLE_ON : TORCH_MODE_STATUS_AVAILABLE_OFF);
        }
    }
    pthread_mutex_unlock(&g_torch_lock);
    return ret;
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

/* max1 23.2 ctor: the JPEG encoder libs are dlclosed after a photo and take libcrypto with
 * them, but the encoding thread still has libcrypto's TLS destructor registered and jumps
 * into unmapped memory when it exits. Keep libcrypto mapped. */
__attribute__((constructor)) static void pin_libcrypto() {
    if (!dlopen("libcrypto.so", RTLD_NOW | RTLD_NODELETE))
        __android_log_print(ANDROID_LOG_ERROR, "max1_camshim", "cannot pin libcrypto: %s", dlerror());
}
