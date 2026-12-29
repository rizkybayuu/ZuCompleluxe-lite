#ifndef ZC_EDITION_CAPS_H
#define ZC_EDITION_CAPS_H

#ifndef ZUCOMPLELUXE_EDITION_LITE
#define ZUCOMPLELUXE_EDITION_LITE 0
#endif

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#ifdef __ANDROID__
#define ZC_PLATFORM_NAME "Android"
#elif defined(__APPLE__) && TARGET_OS_IOS
#define ZC_PLATFORM_NAME "iOS"
#elif defined(__APPLE__)
#define ZC_PLATFORM_NAME "macOS"
#else
#define ZC_PLATFORM_NAME "Linux"
#endif

#if defined(__aarch64__)
#define ZC_ARCH_NAME "arm64"
#elif defined(__x86_64__)
#define ZC_ARCH_NAME "x86_64"
#else
#define ZC_ARCH_NAME "native"
#endif

#define ZC_PLATFORM_ARCH_NAME ZC_PLATFORM_NAME " " ZC_ARCH_NAME

#if ZUCOMPLELUXE_EDITION_LITE
#ifdef __ANDROID__
#define ZC_EDITION_NAME   "ZuCompleluxe Lite v0.9.0.1 (Android Native)"
#elif defined(__APPLE__) && TARGET_OS_IOS
#define ZC_EDITION_NAME   "ZuCompleluxe Lite v0.9.0.1 (iOS Native)"
#elif defined(__APPLE__)
#define ZC_EDITION_NAME   "ZuCompleluxe Lite v0.9.0.1 (macOS Native)"
#else
#define ZC_EDITION_NAME   "ZuCompleluxe Lite v0.9.0.1 (Linux Native)"
#endif
#define ZC_EDITION_TAG    "LITE"
#define ZC_MAX_CURVES     10
#define ZC_MAX_COLORS     12
#define ZC_HAS_WEBP       0
#else
#ifdef __ANDROID__
#define ZC_EDITION_NAME   "ZuCompleluxe Full v0.9.0.1 (Android Native)"
#elif defined(__APPLE__) && TARGET_OS_IOS
#define ZC_EDITION_NAME   "ZuCompleluxe Full v0.9.0.1 (iOS Native)"
#elif defined(__APPLE__)
#define ZC_EDITION_NAME   "ZuCompleluxe Full v0.9.0.1 (macOS Native)"
#else
#define ZC_EDITION_NAME   "ZuCompleluxe Full v0.9.0.1 (Linux Native)"
#endif
#define ZC_EDITION_TAG    "FULL"
#define ZC_MAX_CURVES     10
#define ZC_MAX_COLORS     12
#define ZC_HAS_WEBP       1
#endif

#endif /* ZC_EDITION_CAPS_H */
