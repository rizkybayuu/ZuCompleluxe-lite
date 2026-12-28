#ifndef ZC_ACH_ASSETS_H
#define ZC_ACH_ASSETS_H

#include <stdbool.h>
#include <stdint.h>
#include "zc_proc_assets.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef bool (*ZcAchLoadRgbFn)(void *ctx, const char *rel_path, ZcProcBuf *out_rgb);
typedef bool (*ZcAchLoadGrayFn)(void *ctx, const char *rel_path, ZcProcBuf *out_gray);
typedef bool (*ZcAchSaveJpgFn)(void *ctx, const char *filename, int w, int h, const uint8_t *rgb, int quality);
typedef bool (*ZcAchSavePngFn)(void *ctx, const char *filename, int w, int h, const uint8_t *rgba);
typedef void (*ZcAchLogFn)(const char *msg);

typedef struct {
    void *ctx;
    ZcAchLoadRgbFn  load_rgb;
    ZcAchLoadGrayFn load_gray;
    ZcAchSaveJpgFn  save_jpg;
    ZcAchSavePngFn  save_png;
} ZcAchIoCallbacks;

/* Procedurally synthesizes all 13 pure-retail Achievement & Trophies UI assets
 * strictly from retail Zuma Deluxe 2003 files + compact zlib-compressed donor recipes.
 * Writes into <target_zuma_dir>/images/ via io callbacks.
 */
bool zc_ach_synthesize_all_assets(const ZcAchIoCallbacks *io, ZcAchLogFn logger);

/* Heap-allocated on-demand session API (used by zumaachievement.dll at runtime
 * when baked images/ach_* files are absent on disk). Loads donors once, caches
 * shared intermediates, and synthesizes any requested ach_* stem cleanly.
 * Note: io->save_jpg and io->save_png may be NULL for session mode. */
typedef struct ZcAchSession ZcAchSession;
ZcAchSession *zc_ach_session_open(const ZcAchIoCallbacks *io, ZcAchLogFn logger);
bool zc_ach_session_build_rgba(ZcAchSession *sess, const char *stem, uint8_t **out_rgba, int *out_w, int *out_h);
void zc_ach_session_close(ZcAchSession *sess);

/* Individual pure-math utilities exposed for verification/reuse */
bool zc_ach_build_interior_mask(const uint8_t *bg_rgb, int w, int h, uint8_t *out_mask, uint8_t *out_overlay_rgba);
void zc_ach_build_toast_bg_210x36(const uint8_t *bg_rgb, int bg_w, int bg_h, uint8_t *out_rgba); /* 210x36 RGBA */
void zc_ach_build_locked_atlas(const uint8_t *src_rgba, int w, int h, uint8_t *dst_rgba);
void zc_ach_build_tile_frames_44(uint8_t *out_rgba); /* 264x44 RGBA */
void zc_ach_build_tier_pips_8(uint8_t *out_rgba);    /* 48x8 RGBA */

#ifdef __cplusplus
}
#endif

#endif /* ZC_ACH_ASSETS_H */
