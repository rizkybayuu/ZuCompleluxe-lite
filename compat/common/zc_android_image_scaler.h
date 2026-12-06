#ifndef ZC_ANDROID_IMAGE_SCALER_H
#define ZC_ANDROID_IMAGE_SCALER_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*zc_android_scaler_log_fn)(const char *msg);

/* Generates derived UI & game media in <target_dir>/images/ */
bool zc_android_generate_procedural_retail_assets(const char *target_dir, const bool *comp_checked, zc_android_scaler_log_fn logger);
bool zc_android_generate_dialog_button_locked(const char *target_dir, zc_android_scaler_log_fn logger);
bool zc_android_generate_advtemple5_tut(const char *target_dir, zc_android_scaler_log_fn logger);
bool zc_android_generate_badotz_extra(const char *target_dir, zc_android_scaler_log_fn logger);
bool zc_android_generate_powerups(const char *target_dir, const bool *comp_checked, zc_android_scaler_log_fn logger);

/* Generates <target_dir>/properties/resources_extra.xml from resources.xml */
bool zc_android_generate_resources_extra_xml(
    const char *target_dir,
    bool is_lite,
    bool full_game_mode,
    int target_w,
    int target_h,
    const bool *comp_checked,
    zc_android_scaler_log_fn logger
);

/* Procedurally reconstructs seamless menubar.jpg and _menubar.gif in imagescustomres/ */
bool zc_android_generate_custom_menubar(
    const char *target_dir,
    int target_w,
    int target_h,
    zc_android_scaler_log_fn logger
);

/* Scales UI/menu screens, doors, buttons & masks into <target_dir>/imagescustomres/ */
bool zc_android_generate_scaled_ui_assets(
    const char *target_dir,
    int target_w,
    int target_h,
    bool full_game_mode,
    zc_android_scaler_log_fn logger
);

/* Generates populated <target_dir>/properties/layout.xml scaled for target_w x target_h */
bool zc_android_generate_populated_layout_xml(
    const char *target_dir,
    const char *exe_path,
    int target_w,
    int target_h,
    zc_android_scaler_log_fn logger
);

#ifdef __cplusplus
}
#endif

#endif /* ZC_ANDROID_IMAGE_SCALER_H */
