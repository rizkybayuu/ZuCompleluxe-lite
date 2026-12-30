#ifndef ZC_PATCHER_CLAY_APP_H
#define ZC_PATCHER_CLAY_APP_H

#include "zc_comp_metas.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*zc_action_callback_fn)(void);

typedef enum {
    ZC_THEME_DARK = 0,
    ZC_THEME_LIGHT = 1
} zc_theme_mode_t;

typedef enum {
    ZC_THEME_PREF_LIGHT = 0,
    ZC_THEME_PREF_DARK = 1,
    ZC_THEME_PREF_SYSTEM = 2
} zc_theme_pref_t;

typedef enum {
    ZC_RES_640x480 = 0,
    ZC_RES_1200x675 = 1,
    ZC_RES_CUSTOM = 2
} zc_res_preset_t;

typedef enum {
    ZC_OPEN_MENU_NONE = 0,
    ZC_OPEN_MENU_FILE,
    ZC_OPEN_MENU_VIEW,
    ZC_OPEN_MENU_SETTINGS,
    ZC_OPEN_MENU_HELP
} zc_open_menu_t;

typedef enum {
    ZC_DROPDOWN_NONE = 0,
    ZC_DROPDOWN_RES,
    ZC_DROPDOWN_SPHERES
} zc_dropdown_t;

typedef enum {
    ZC_MODAL_NONE = 0,
    ZC_MODAL_PREFERENCES,
    ZC_MODAL_PRESETS,
    ZC_MODAL_SHORTCUTS,
    ZC_MODAL_ABOUT,
    ZC_MODAL_GITHUB,
    ZC_MODAL_GITLAB,
    ZC_MODAL_UPDATES,
    ZC_MODAL_COFFEE,
    ZC_MODAL_CONFIRM_RESTORE,
    ZC_MODAL_SAFEGUARD,
    ZC_MODAL_TEXT_EDIT
} zc_modal_t;

typedef enum {
    ZC_TEXT_TARGET_NONE = 0,
    ZC_TEXT_TARGET_DIR = 1,
    ZC_TEXT_TARGET_RES_W = 2,
    ZC_TEXT_TARGET_RES_H = 3,
    ZC_TEXT_TARGET_PRESET_NAME = 4,
    ZC_TEXT_TARGET_APP_NAME = 5,
    ZC_TEXT_TARGET_PRESET_RENAME = 6,
    ZC_TEXT_TARGET_GH_TOKEN = 7,
    ZC_TEXT_TARGET_GL_TOKEN = 8,
    ZC_TEXT_TARGET_PRESET_W = 9,
    ZC_TEXT_TARGET_PRESET_H = 10
} zc_text_target_t;

typedef enum {
    ZC_REPO_UI_IDLE = 0,
    ZC_REPO_UI_DEVICE_WAIT = 1,
    ZC_REPO_UI_TOKEN_INPUT = 2,
    ZC_REPO_UI_BUSY = 3,
    ZC_REPO_UI_CONNECTED = 4
} zc_repo_ui_mode_t;

typedef enum {
    ZC_REPO_ACT_START_BROWSER_LOGIN = 0,
    ZC_REPO_ACT_VERIFY_ACCESS       = 1,
    ZC_REPO_ACT_DISCONNECT          = 2,
    ZC_REPO_ACT_OPEN_TOKEN_PAGE     = 3,
    ZC_REPO_ACT_OPEN_DEVICE_URI     = 4,
    ZC_REPO_ACT_COPY_DEVICE_CODE    = 5,
    ZC_REPO_ACT_CANCEL_FLOW         = 6,
    ZC_REPO_ACT_PASTE_TOKEN         = 7
} zc_repo_auth_action_t;

/* Bridge callbacks invoked cleanly inside PatcherActivity / JNI */
typedef struct {
    void (*on_browse_folder)(void);
    void (*on_request_text_edit)(int target_id, const char *title, const char *initial_value, bool numeric_only);
    void (*on_start_patch)(void);
    void (*on_start_restore)(void);
    void (*on_launch_game)(void);
    void (*on_quit_game)(void);
    void (*on_request_permissions)(void);
    void (*on_open_url)(const char *url);
    void (*on_exit_app)(void);
    void (*on_copy_text)(const char *text, const char *toast_msg);
    void (*on_repo_auth_action)(int provider, int action); /* see zc_repo_auth_action_t */
    void (*on_repo_token_submitted)(int provider, const char *token);
    void (*on_check_updates)(bool is_manual);
    void (*on_download_update)(int provider, const char *download_url, const char *asset_name);
} zc_patcher_host_cbs_t;

void zc_patcher_app_init(bool is_lite, const char *config_dir, const char *default_dir,
                         const zc_patcher_host_cbs_t *cbs);
void zc_patcher_app_set_permissions(bool has_all_files, bool has_install_unknown);
void zc_patcher_app_set_system_dark(bool is_dark);
int  zc_patcher_app_get_auto_update_mode(void);
bool zc_patcher_app_get_minimize_on_launch(void);
bool zc_patcher_app_is_sound_muted(void);
bool zc_patcher_app_consume_pending_beep(bool *out_is_warn);
void zc_patcher_app_set_repo_session(int provider, bool connected, bool busy,
                                      bool repo_checked, bool repo_ok,
                                      const char *username, const char *status_line,
                                      const char *detail_line);
void zc_patcher_app_set_repo_flow_state(int provider, int mode,
                                        const char *user_code,
                                        const char *verification_uri);
void zc_patcher_app_repo_paste_token(int provider, const char *text);
void zc_patcher_app_set_update_state(int state, int provider, bool auth_required,
                                      const char *latest_tag, const char *title,
                                      const char *notes, const char *html_url,
                                      const char *download_url, const char *asset_name,
                                      const char *status_msg, int progress_pct, bool open_modal);
bool zc_patcher_app_on_shortcut(int shortcut_id);
void zc_patcher_app_set_folder(const char *dir_path);
void zc_patcher_app_apply_text_edit(int target_id, const char *text);
void zc_patcher_app_begin_inline_text_edit(int target_id, const char *title, const char *initial_value, bool numeric_only);
bool zc_patcher_app_is_text_edit_active(void);
bool zc_patcher_app_is_inline_wh_editing(void);
void zc_patcher_app_on_text_input(const char *utf8);
void zc_patcher_app_on_text_key(int key_kind); /* 1=backspace, 2=enter, 3=escape, 4=clear, 5=tab */
void zc_patcher_app_set_busy(bool busy, const char *status_text);
void zc_patcher_app_set_game_running(bool running, int pid);
void zc_patcher_app_set_status(int led_kind, const char *status_text); /* 0=neutral, 1=green, 2=blue, 3=red */
void zc_patcher_app_log(const char *line);
void zc_patcher_app_clear_log(void);

/* Snapshot current patch options for background worker */
bool zc_patcher_app_is_full_game_mode(void);
void zc_patcher_app_get_app_name(char *out_name, size_t out_sz);
void zc_patcher_app_sync_target_conf(void);
void zc_patcher_app_mark_pending_auto_repatch(void);
void zc_patcher_app_record_patched_version(const char *ver);
bool zc_patcher_app_consume_auto_repatch(bool force_cli_flag, const char *cur_ver);
void zc_patcher_app_get_patch_params(
    char *out_dir, size_t dir_sz,
    bool *out_is_lite,
    bool *out_full_game_mode,
    bool *out_official_spheres,
    int  *out_w,
    int  *out_h,
    bool out_comp_checked[ZC_COMP_COUNT]
);

/* Touch / pointer input in physical surface pixels */
void zc_patcher_app_on_touch(int action, float px_x, float px_y); /* action: 0=down, 1=up, 2=move, 3=cancel */
void zc_patcher_app_on_mouse_move(float px_x, float px_y);
void zc_patcher_app_on_right_click(float px_x, float px_y);
int  zc_patcher_app_get_cursor_type(void); /* 0=arrow, 1=hand, 2=ibeam */
void zc_patcher_app_on_scroll(float px_x, float px_y, float dx, float dy);
bool zc_patcher_app_on_back_pressed(void);

/* Render one frame via zc_clay_gles */
void zc_patcher_app_draw_frame(float dt_sec);
bool zc_patcher_app_needs_anim_tick(void);
bool zc_patcher_app_consume_dirty(void);

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if defined(__ANDROID__) || (defined(__APPLE__) && defined(TARGET_OS_IOS) && TARGET_OS_IOS)
#define ZC_MOBILE_UI 1
#endif

#ifndef ZC_MOBILE_UI
/* Desktop separate native OS modal window query & render API */
bool zc_patcher_app_get_modal_spec(int *out_modal_kind, char *out_title, size_t title_sz,
                                   int *out_w, int *out_h);
int  zc_patcher_app_measure_modal_height(int modal_w, int max_win_h);
void zc_patcher_app_draw_modal_frame(float dt_sec, int max_win_h, int *out_measured_h);
#endif

#ifdef __cplusplus
}
#endif

#endif /* ZC_PATCHER_CLAY_APP_H */
