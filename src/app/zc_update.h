#ifndef ZC_UPDATE_H
#define ZC_UPDATE_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include <windows.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WM_APP_UPDATE_CHECK_DONE (WM_APP + 101)

#define ZC_KOFI_URL "https://ko-fi.com/rizkybayuu_/tip"
#define ZC_GITHUB_REPO_FULL_URL "https://github.com/rizkybayuu/ZuCompleluxe"
#define ZC_GITHUB_REPO_LITE_URL "https://github.com/rizkybayuu/ZuCompleluxe-lite"
#define ZC_GITHUB_API_FULL_URL  "https://api.github.com/repos/rizkybayuu/ZuCompleluxe/releases/latest"
#define ZC_GITHUB_API_LITE_URL  "https://api.github.com/repos/rizkybayuu/ZuCompleluxe-lite/releases/latest"

#define ZC_GITLAB_REPO_FULL_URL "https://gitlab.com/zucompleluxe-beta-tester/ZuCompleluxe"
#define ZC_GITLAB_REPO_LITE_URL "https://gitlab.com/rizkybayuu/ZuCompleluxe-lite"
#define ZC_GITLAB_API_FULL_URL  "https://gitlab.com/api/v4/projects/zucompleluxe-beta-tester%2FZuCompleluxe/releases?per_page=1"
#define ZC_GITLAB_API_LITE_URL  "https://gitlab.com/api/v4/projects/rizkybayuu%2FZuCompleluxe-lite/releases?per_page=1"
#define ZC_GITLAB_PROJ_FULL_URL "https://gitlab.com/api/v4/projects/zucompleluxe-beta-tester%2FZuCompleluxe"

#define ZC_APP_VERSION_STR "v0.7.3"
#define ZC_GITHUB_OAUTH_CLIENT_ID ""
#define ZC_GITLAB_OAUTH_CLIENT_ID ""

typedef enum {
    ZC_PROVIDER_GITHUB = 0,
    ZC_PROVIDER_GITLAB = 1
} zc_update_provider_t;

typedef struct {
    HWND parent_hwnd;
    zc_update_provider_t provider;
    bool is_manual;
    bool network_ok;
    bool has_release;
    bool update_available;
    DWORD http_status;
    char latest_tag[32];
    char release_title[128];
    char html_url[256];
    char release_notes[2048];
    char download_url[512];
    char api_asset_url[256];
    char asset_name[128];
} ZCUpdateCheckResult;

void zc_trigger_update_check(HWND parent_hwnd, bool is_manual);
void zc_handle_update_check_result(HWND hwnd, WPARAM wParam, LPARAM lParam);
void zc_show_keyboard_shortcuts_dialog(HWND parent_hwnd);
void zc_show_about_dialog(HWND parent_hwnd, bool is_lite);
bool zc_show_themed_notice_dialog_ex(HWND parent_hwnd, const char *title, const char *header, const char *body, int dlg_w, bool has_cancel);
bool zc_show_themed_notice_action_dialog(HWND parent_hwnd, const char *title, const char *header, const char *body,
                                         int dlg_w, const char *ok_label, const char *cancel_label,
                                         int ok_w, int cancel_w);
void zc_show_themed_notice_dialog(HWND parent_hwnd, const char *title, const char *header, const char *body);
bool zc_show_themed_confirm_dialog(HWND parent_hwnd, const char *title, const char *header, const char *body);
bool zc_show_safeguard_confirm_dialog(HWND parent_hwnd, int safeguard_id, const char *title, const char *header, const char *body);
bool zc_show_safeguard_action_dialog(HWND parent_hwnd, int safeguard_id, const char *title, const char *header, const char *body,
                                     int dlg_w, const char *ok_label, const char *cancel_label,
                                     int ok_w, int cancel_w);
#ifndef ZC_BUILD_LITE
bool zc_show_github_connect_dialog(HWND parent_hwnd);
bool zc_show_gitlab_connect_dialog(HWND parent_hwnd);
#endif
void zc_open_kofi(HWND hwnd);
void zc_open_github(HWND hwnd, bool is_lite);
void zc_open_gitlab(HWND hwnd, bool is_lite);

#ifdef __cplusplus
}
#endif

#endif /* ZC_UPDATE_H */
