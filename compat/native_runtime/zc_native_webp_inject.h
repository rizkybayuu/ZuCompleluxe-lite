#ifndef ZC_NATIVE_WEBP_INJECT_H
#define ZC_NATIVE_WEBP_INJECT_H

#include "zc_win32_native.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Callback registered via zc_win32_native_set_dll_hook().
 * Dynamically scans newly loaded PE DLLs (zumawebploader.dll, zumawebpplayer.dll,
 * zumatransition.dll) for WebPDecodeBGRAInto / WebPGetInfo entry points and
 * injects native ARM64 NEON libwebpdecoder.so hooks via zc_aot_register_native_hook().
 */
void zc_native_webp_on_dll_loaded(ZcWin32Native *shim, const ZcNativePeImage *img);
void zc_native_webp_release_disk_cache(void);

#ifdef __cplusplus
}
#endif

#endif /* ZC_NATIVE_WEBP_INJECT_H */
