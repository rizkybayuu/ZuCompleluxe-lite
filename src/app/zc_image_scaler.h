#ifndef ZC_IMAGE_SCALER_H
#define ZC_IMAGE_SCALER_H

#include <windows.h>
#include <stdbool.h>
#include "zc_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initializes GDI+ subsystem */
bool zc_image_scaler_init(void);

/* Shuts down GDI+ subsystem */
void zc_image_scaler_shutdown(void);

/* Procedurally reconstructs seamless menubar.jpg and _menubar.gif at target_w x target_h */
bool zc_generate_custom_menubar(const char *zuma_dir, int target_w, int target_h, zc_log_fn logger);

/* Procedurally scales all menu UI assets from resources.xml into imagescustomres/ */
bool zc_generate_scaled_ui_assets(const char *zuma_dir, int target_w, int target_h, bool full_game_mode, zc_log_fn logger);

/* Pure mathematical asset generators (Zero baked dependencies) */
bool zc_generate_procedural_retail_assets(const char *target_zuma_dir, const bool *comp_checked, zc_log_fn logger);
bool zc_generate_dialog_button_locked(const char *target_zuma_dir, zc_log_fn logger);
bool zc_generate_advtemple5_tut(const char *target_zuma_dir, zc_log_fn logger);
bool zc_generate_badotz_extra(const char *target_zuma_dir, zc_log_fn logger);
bool zc_generate_powerups(const char *target_zuma_dir, const bool *comp_checked, zc_log_fn logger);
bool zc_generate_legacy_balls(const char *target_zuma_dir, const bool *comp_checked, zc_log_fn logger);

#ifdef __cplusplus
}
#endif

#endif /* ZC_IMAGE_SCALER_H */
