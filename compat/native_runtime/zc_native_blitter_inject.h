#ifndef ZC_NATIVE_BLITTER_INJECT_H
#define ZC_NATIVE_BLITTER_INJECT_H

#include "zc_win32_native.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Install exact-VA native ARM64/NEON binary hooks for hot PopCap software
 * image operations in Zuma.exe (CommitBits, NormalBlt, NormalFillRect).
 * Safe against patched pages: falls back to original AOT function whenever
 * a guest byte is dirty-patched or preconditions are not met.
 */
void zc_native_blitter_set_native_lib_dir(const char *native_lib_dir);
void zc_native_blitter_install(ZcWin32Native *shim);
void zc_native_blitter_on_dll_loaded(ZcWin32Native *shim, const ZcNativePeImage *img);

#ifdef __cplusplus
}
#endif

#endif /* ZC_NATIVE_BLITTER_INJECT_H */
