#ifndef ZC_MACOS_UPDATER_H
#define ZC_MACOS_UPDATER_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*zc_macos_open_url_fn)(const char *url);
typedef void (*zc_macos_copy_text_fn)(const char *text, const char *toast_msg);
typedef void (*zc_macos_exit_app_fn)(void);

void zc_macos_updater_set_conf_dir(const char *conf_dir);
void zc_macos_updater_init(const char *state_dir, bool is_lite, const char *current_version);
void zc_macos_updater_set_host_cbs(zc_macos_open_url_fn open_url,
                                   zc_macos_copy_text_fn copy_text,
                                   zc_macos_exit_app_fn exit_app);
void zc_macos_updater_cleanup_residuals(const char *argv0);
void zc_macos_updater_check_async(bool is_manual);
void zc_macos_updater_download_async(int provider,
                                     const char *download_url,
                                     const char *asset_name,
                                     zc_macos_exit_app_fn exit_cb);

#ifdef __cplusplus
}
#endif

#endif /* ZC_MACOS_UPDATER_H */
