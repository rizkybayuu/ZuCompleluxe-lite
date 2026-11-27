#ifndef ZC_LINUX_UPDATER_H
#define ZC_LINUX_UPDATER_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize updater paths and load private app-owned token config.
   Reads cached GitHub/GitLab sessions from <cfg_dir>/repo_auth.conf (0600)
   and optional OAuthClientId from compile-time macro, zucomplexconf.ini, or repo_auth.conf
   (never from external git credential stores). */
void zc_linux_updater_init(const char *cfg_dir, bool is_lite, const char *current_version);
void zc_linux_updater_set_conf_dir(const char *conf_dir);

/* Register host callbacks for opening browser URLs, copying text to clipboard, and quitting. */
void zc_linux_updater_set_host_cbs(void (*open_url_cb)(const char *url),
                                   void (*copy_text_cb)(const char *text, const char *toast_msg),
                                   void (*quit_cb)(void));

/* Clean up residual .old / .new files left by a prior atomic self-swap. */
void zc_linux_updater_cleanup_residuals(const char *argv0);

/* Set/clear private PAT token for provider (0=GitHub, 1=GitLab), save, and verify async. */
void zc_linux_updater_set_token(int provider, const char *token);

/* Trigger repo auth UI/network actions for provider (0=GitHub, 1=GitLab).
   See zc_repo_auth_action_t in zc_patcher_clay_app.h for action codes. */
void zc_linux_updater_handle_auth_action(int provider, int action);

/* Async check for latest release from GitHub (with GitLab fallback). */
void zc_linux_updater_check_async(bool is_manual);

/* Register app quit callback used when auto-update downloads & relaunches automatically. */
void zc_linux_updater_set_quit_cb(void (*quit_cb)(void));

/* Async download + ELF64 verification + in-process atomic swap + relaunch.
   exit_cb is invoked from the main thread or signals shutdown once execv succeeds/forks. */
void zc_linux_updater_download_async(int provider, const char *download_url,
                                     const char *asset_name, void (*request_quit_cb)(void));

#ifdef __cplusplus
}
#endif

#endif /* ZC_LINUX_UPDATER_H */
