#ifndef ZC_PLATFORM_H
#define ZC_PLATFORM_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <mach/mach_time.h>
#include <limits.h>
#else
#include <unistd.h>
#endif

#if defined(__ANDROID__) && !defined(ZC_HOST_CLI)
#include <android/log.h>
#define ZC_LOGI(tag, ...) __android_log_print(ANDROID_LOG_INFO,  (tag), __VA_ARGS__)
#define ZC_LOGW(tag, ...) __android_log_print(ANDROID_LOG_WARN,  (tag), __VA_ARGS__)
#define ZC_LOGE(tag, ...) __android_log_print(ANDROID_LOG_ERROR, (tag), __VA_ARGS__)
#else
#define ZC_LOGI(tag, ...) do { fprintf(stderr, "[I][%s] ", (tag)); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } while (0)
#define ZC_LOGW(tag, ...) do { fprintf(stderr, "[W][%s] ", (tag)); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } while (0)
#define ZC_LOGE(tag, ...) do { fprintf(stderr, "[E][%s] ", (tag)); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } while (0)
#endif

static inline int zc_get_self_exe_path(char *out, size_t cap) {
    if (!out || cap == 0) return 0;
    out[0] = '\0';
#if defined(__APPLE__)
    char raw[PATH_MAX * 2];
    uint32_t sz = (uint32_t)sizeof(raw);
    if (_NSGetExecutablePath(raw, &sz) == 0) {
        char resolved[PATH_MAX];
        if (realpath(raw, resolved)) {
            snprintf(out, cap, "%s", resolved);
        } else {
            snprintf(out, cap, "%s", raw);
        }
        return out[0] != '\0';
    }
    return 0;
#else
    ssize_t n = readlink("/proc/self/exe", out, cap - 1);
    if (n > 0) {
        out[n] = '\0';
        return 1;
    }
    return 0;
#endif
}

static inline double zc_time_now_sec(void) {
#if defined(__APPLE__)
    static mach_timebase_info_data_t s_tb = {0, 0};
    if (s_tb.denom == 0) mach_timebase_info(&s_tb);
    uint64_t t = mach_absolute_time();
    return ((double)t * (double)s_tb.numer / (double)s_tb.denom) * 1e-9;
#elif defined(CLOCK_MONOTONIC)
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#else
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#endif
}

#endif /* ZC_PLATFORM_H */
