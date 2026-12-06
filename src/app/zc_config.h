#ifndef ZC_CONFIG_H
#define ZC_CONFIG_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include <windows.h>
#include <stdbool.h>
#include <stddef.h>
#include "zc_clay_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ZC_THEME_PREF_LIGHT = 0,
    ZC_THEME_PREF_DARK = 1,
    ZC_THEME_PREF_SYSTEM = 2
} zc_theme_pref_t;

typedef enum {
    ZC_AUTO_UPDATE_DISABLED = 0,
    ZC_AUTO_UPDATE_ASK = 1,
    ZC_AUTO_UPDATE_SILENT = 2
} zc_auto_update_mode_t;

#define ZC_MAX_PRESETS     32
#define ZC_PRESET_NAME_MAX 64

typedef struct {
    char name[ZC_PRESET_NAME_MAX];
    bool full_game_mode;
    zc_res_preset_t res_preset;
    int custom_w;
    int custom_h;
    bool official_spheres;
    bool comp_checked[ZC_COMP_COUNT];
} zc_patch_preset_t;

extern zc_theme_pref_t g_zc_theme_pref;
extern zc_auto_update_mode_t g_zc_auto_update_mode;
extern bool g_zc_pref_remember_config;
extern bool g_zc_pref_auto_scroll_console;
extern bool g_zc_pref_minimize_on_launch;
extern bool g_zc_pref_auto_apply_preset;
extern zc_patch_preset_t g_zc_presets[ZC_MAX_PRESETS];
extern int g_zc_preset_count;
extern int g_zc_active_preset;

bool zc_is_win10_dark_mode_supported(void);
bool zc_is_win11_or_later(void);
bool zc_is_winxp_or_older(void);
HRESULT zc_dwm_set_window_attribute(HWND hwnd, DWORD attr, LPCVOID val, DWORD cb);
HRESULT zc_uxtheme_set_window_theme(HWND hwnd, LPCWSTR subapp, LPCWSTR subid);
bool is_system_dark_mode(void);
void update_window_theme_attributes(HWND hwnd, bool is_dark);
void apply_control_dark_mode(HWND hwnd_ctrl, bool is_dark);
void zc_config_get_file_path(bool is_lite, char *out_path, size_t sz);
void load_zc_config(bool is_lite);
void save_zc_config(bool is_lite);
void zc_config_pull_sidecars_from_dir(const char *zuma_dir);
void zc_config_push_sidecars_to_dir(const char *zuma_dir, const bool *comp_checked);
void apply_zc_theme_preference(HWND hwnd, zc_theme_pref_t pref);
void toggle_zc_theme(HWND hwnd);

#ifndef ZC_BUILD_LITE
/* GitHub & GitLab Session Storage (Windows Credential Manager) */
bool zc_config_has_github_session(void);
bool zc_config_get_github_session(char *out_username, size_t user_sz, char *out_token, size_t tok_sz);
bool zc_config_set_github_session(const char *username, const char *token);
void zc_config_clear_github_session(void);
bool zc_config_get_oauth_client_id(char *out_cid, size_t cid_sz);

bool zc_config_has_gitlab_session(void);
bool zc_config_get_gitlab_session(char *out_username, size_t user_sz, char *out_token, size_t tok_sz);
bool zc_config_set_gitlab_session(const char *username, const char *token);
void zc_config_clear_gitlab_session(void);
bool zc_config_get_gitlab_oauth_client_id(char *out_cid, size_t cid_sz);
bool zc_config_get_gitlab_refresh_token(char *out_rtok, size_t rtok_sz);
bool zc_config_set_gitlab_refresh_token(const char *username, const char *refresh_token);
#endif

/* Patch Preset Management */
int  zc_preset_create(const char *name);
bool zc_preset_apply(int idx);
bool zc_preset_overwrite(int idx);
bool zc_preset_rename(int idx, const char *new_name);
bool zc_preset_delete(int idx);

/* Notifications & Safeguards (Synced with ZuPather Standard) */
#define ZC_SAFEGUARD_COUNT 6

typedef enum {
    ZC_SAFE_COMP_CONFLICT = 0,
    ZC_SAFE_RESTORE_ORIG  = 1,
    ZC_SAFE_DELETE_PRESET = 2,
    ZC_SAFE_LOWRES_OMIT   = 3,
    ZC_SAFE_SOUND_ALERTS  = 4,
    ZC_SAFE_ACTIVE_GAME   = 5
} zc_safeguard_id_t;

extern bool g_zc_warn_session[ZC_SAFEGUARD_COUNT];
extern bool g_zc_warn_perm[ZC_SAFEGUARD_COUNT];

bool zc_safeguard_is_muted(int idx);
void zc_safeguard_mute(int idx, bool mute_session, bool mute_perm, bool is_lite);
void zc_safeguard_reset_all(bool is_lite);
int  zc_safeguard_count_muted(void);
const char *zc_safeguard_get_name(int idx);
void zc_safeguard_beep(UINT beep_type);

/* Settings & Preferences, Patch Presets, and Game Folder Path Modals */
void zc_show_preferences_dialog(HWND parent_hwnd);
void zc_show_presets_dialog(HWND parent_hwnd);
bool zc_show_dir_path_dialog(HWND parent_hwnd, const char *cur_dir, char *out_dir, size_t out_sz);

#ifdef __cplusplus
}
#endif

#endif /* ZC_CONFIG_H */
