#ifndef ZC_PLATFORM_H
#define ZC_PLATFORM_H

#include <stdio.h>
#include <time.h>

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

static inline double zc_time_now_sec(void) {
    struct timespec ts;
#ifdef CLOCK_MONOTONIC
    clock_gettime(CLOCK_MONOTONIC, &ts);
#else
    timespec_get(&ts, TIME_UTC);
#endif
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

#endif /* ZC_PLATFORM_H */
