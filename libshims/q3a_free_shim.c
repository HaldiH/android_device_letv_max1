/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * max1: the EUI 5.8 libmmcamera2_stats_modules.so (AF/AEC/AWB/ASD/IS
 * ports) has a use-after-free in its q3a thread message path:
 *
 *     if (q3a_af_thread_en_q_msg(thread, msg) == 1 && msg->sync_flag == 1)
 *         free(msg);
 *
 * Asynchronous messages are freed by the q3a thread, which may run before
 * the caller reads msg->sync_flag. With Android 6 jemalloc the stale read was
 * harmless; on Android 11 the freed 8 KB slab can already be unmapped
 * (SIGSEGV in CAM_MctCtrl, fault addr = msg + 4) or reused.
 *
 * The blob's "free" import is renamed to "qfre" (and its DT_NEEDED
 * libcutils.so to libshim3a.so, which pulls libcutils back in). Small blocks
 * are kept in a FIFO quarantine and only released QUARANTINE frees later,
 * so late reads see the unchanged message.
 */
#include <malloc.h>
#include <pthread.h>
#include <stdlib.h>
#include <cutils/properties.h>
#include <dlfcn.h>
#include <log/log.h>

#define QUARANTINE 512
#define MAX_DEFER_SIZE (64 * 1024)

static void *g_ring[QUARANTINE];
static unsigned g_pos;
static unsigned g_depth = QUARANTINE;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;

static void init_depth(void) {
    int d = property_get_int32("persist.vendor.camera.q3a_quarantine", QUARANTINE);
    if (d < 0) d = 0;
    if (d > QUARANTINE) d = QUARANTINE;
    g_depth = (unsigned)d;
}

__attribute__((visibility("default"))) void qfre(void *p) {
    void *old;

    if (!p) return;
    pthread_once(&g_once, init_depth);
    if (g_depth == 0 || malloc_usable_size(p) > MAX_DEFER_SIZE) {
        free(p);
        return;
    }
    pthread_mutex_lock(&g_lock);
    old = g_ring[g_pos];
    g_ring[g_pos] = p;
    g_pos = (g_pos + 1) % g_depth;
    pthread_mutex_unlock(&g_lock);
    free(old);
}

/* max1 23.2 ctor: the ISP blob destroys a mutex twice when a stream stops. bionic aborts on
 * that from target SDK 28 on and returns EBUSY below. */
__attribute__((constructor)) static void lower_target_sdk(void) {
    void (*set)(int) = (void (*)(int))dlsym(RTLD_DEFAULT, "android_set_application_target_sdk_version");
    if (!set) set = (void (*)(int))dlsym(RTLD_DEFAULT, "__loader_android_set_application_target_sdk_version");
    if (set) set(27);
    __android_log_print(set ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR, "max1_camshim",
                        "daemon target sdk 27: %s", set ? "set" : "setter not found");
}
