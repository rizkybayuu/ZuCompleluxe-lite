#ifndef ZC_EDITION_CAPS_H
#define ZC_EDITION_CAPS_H

#ifndef ZUCOMPLELUXE_EDITION_LITE
#define ZUCOMPLELUXE_EDITION_LITE 0
#endif

#if ZUCOMPLELUXE_EDITION_LITE
#ifdef __ANDROID__
#define ZC_EDITION_NAME   "ZuCompleluxe Lite v0.8.0.1 (Android Native)"
#else
#define ZC_EDITION_NAME   "ZuCompleluxe Lite v0.8.0.1 (Linux Native)"
#endif
#define ZC_EDITION_TAG    "LITE"
#define ZC_MAX_CURVES     10
#define ZC_MAX_COLORS     12
#define ZC_HAS_WEBP       0
#else
#ifdef __ANDROID__
#define ZC_EDITION_NAME   "ZuCompleluxe Full v0.8.0.1 (Android Native)"
#else
#define ZC_EDITION_NAME   "ZuCompleluxe Full v0.8.0.1 (Linux Native)"
#endif
#define ZC_EDITION_TAG    "FULL"
#define ZC_MAX_CURVES     10
#define ZC_MAX_COLORS     12
#define ZC_HAS_WEBP       1
#endif

#endif /* ZC_EDITION_CAPS_H */
