#ifndef ZC_ASSET_PATCHER_H
#define ZC_ASSET_PATCHER_H

#include <windows.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*zc_log_fn)(const char *msg);

bool zc_asset_patch_xml_and_media(
    const char *target_zuma_dir,
    bool is_lite,
    bool official_spheres,
    const bool *comp_checked,
    bool full_game_mode,
    bool allow_customres,
    int target_w,
    int target_h,
    zc_log_fn logger
);

bool zc_asset_patch_custom_resolution(
    const char *target_zuma_dir,
    int width,
    int height,
    const bool *comp_checked,
    bool full_game_mode,
    zc_log_fn logger
);

bool zc_generate_populated_layout_xml(
    const char *target_zuma_dir,
    int target_w,
    int target_h,
    zc_log_fn logger
);

#ifdef __cplusplus
}
#endif

#endif /* ZC_ASSET_PATCHER_H */
