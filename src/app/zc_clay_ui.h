#ifndef ZC_CLAY_UI_H
#define ZC_CLAY_UI_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include <windows.h>
#include <stdbool.h>
#include <stdint.h>
#include "clay.h"
#include "zc_pe_patcher.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ZC_THEME_LIGHT = 0,
    ZC_THEME_DARK = 1
} zc_theme_t;

typedef enum {
    ZC_RES_PRESET_640x480 = 0,
    ZC_RES_PRESET_1200x675 = 1,
    ZC_RES_PRESET_CUSTOM = 2
} zc_res_preset_t;

typedef enum {
    ZC_DROPDOWN_NONE = 0,
    ZC_DROPDOWN_RES = 1,
    ZC_DROPDOWN_SPHERES = 2
} zc_dropdown_t;

#define ZC_COMP_COUNT 141

typedef enum {
    ZC_COMP_TYPE_CORE = 0,               /* Blue: Core / Required */
    ZC_COMP_TYPE_DEPENDENT_CRITICAL = 1, /* Orange: Critical Dependent (crash risk if missing) */
    ZC_COMP_TYPE_DEPENDENT_VISUAL = 2,   /* Yellow: Companion / Non-critical visual scaling dependent (customres) */
    ZC_COMP_TYPE_OPTIONAL = 3            /* Green: Optional / Independent */
} zc_comp_type_t;

#define ZC_COMP_TYPE_CONDITIONAL ZC_COMP_TYPE_DEPENDENT_CRITICAL

typedef struct {
    const char *name;
    const char *cat_name;
    int category; /* 0: modules/, 1: properties/, 2: images/, 3: imagescustomres/ */
    zc_comp_type_t type;
    bool omitted_in_lite;
    int parent_dep; /* -1 if none, or index of parent sidecar */
    const char *tooltip;
} zc_comp_meta_t;

extern const zc_comp_meta_t g_comp_metas[ZC_COMP_COUNT];

typedef struct {
    COLORREF workspace_bg;
    COLORREF card_bg;
    COLORREF card_border;
    COLORREF bar_bg;
    COLORREF bar_border;
    COLORREF btn_bg;
    COLORREF btn_bg_pressed;
    COLORREF btn_border;
    COLORREF btn_text;
    COLORREF text_primary;
    COLORREF text_secondary;
    COLORREF text_accent_blue;
    COLORREF text_accent_green;
    COLORREF text_accent_red;
    COLORREF text_dim;
} zc_theme_colors_t;

typedef struct {
    HWND hwnd;
    zc_theme_t theme;
    bool is_lite;

    /* Mode: false = Patch-Only, true = Full-Game */
    bool full_game_mode;

    /* Target directory */
    char zuma_dir[MAX_PATH];
    char zuma_exe_name[MAX_PATH];
    bool is_valid_dir;
    bool is_patched;
    bool is_game_running;
    DWORD game_pid;

    /* Resolution & Dropdown selection */
    zc_res_preset_t res_preset;
    zc_dropdown_t open_dropdown;
    int custom_w;
    int custom_h;
    bool editing_custom_w;
    bool editing_custom_h;
    char edit_buf[16];
    int edit_cursor_pos;
    DWORD last_wheel_time;
    int wheel_streak;

    /* Options */
    bool official_spheres;

    /* Patch Components Checklist */
    bool comp_checked[ZC_COMP_COUNT];
    int comp_scroll_y;
    int comp_hovered_idx;
    bool show_blue_warning_modal;

    /* Saved Patch-Only configuration (preserved across Full-Game toggles & restarts) */
    zc_res_preset_t patch_only_res_preset;
    int patch_only_w;
    int patch_only_h;
    bool patch_only_official_spheres;
    bool patch_only_comp_checked[ZC_COMP_COUNT];

    /* Patching state */
    bool is_patching;
    bool patch_success;
    float patch_progress; // 0.0f - 1.0f
    char status_text[256];

    /* Log buffer */
    char log_lines[128][256];
    int log_count;
    int log_scroll;
    int log_vis_lines;
    int log_scroll_x;
    int log_max_scroll_x;
    bool is_dragging_scroll;
    bool is_dragging_hscroll;
    int drag_start_y;
    int drag_start_scroll;
    int drag_start_x;
    int drag_start_scroll_x;

    /* Mouse & layout */
    int mouse_x;
    int mouse_y;
    bool mouse_down;
    int window_w;
    int window_h;

    /* Fonts (Atkinson Hyperlegible & JetBrains Mono) */
    HFONT font_primary_regular;
    HFONT font_primary_bold;
    HFONT font_title_bold;
    HFONT font_mono_regular;
    HFONT font_mono_bold;

    /* Font RAM resource handles */
    HANDLE font_mem_handles[4];

    /* GDI double buffer */
    HDC mem_dc;
    HBITMAP mem_bmp;
    int mem_w;
    int mem_h;
} zc_ui_state_t;

extern zc_ui_state_t g_ui_state;

const zc_theme_colors_t *zc_get_theme(void);
bool zc_ui_init(HWND hwnd, bool is_lite);
void zc_ui_cleanup(void);
void zc_ui_set_dimensions(int width, int height);
void zc_ui_set_mouse(int x, int y, bool is_down);
void zc_ui_handle_click(int x, int y);
void zc_ui_handle_mouse_wheel(int delta, bool is_shift_down, bool is_ctrl_down);
void zc_ui_handle_mouse_hwheel(int delta);
void zc_ui_handle_char(char ch);
void zc_ui_handle_keydown(int vk);
void zc_ui_render(HDC hdc);
void zc_ui_log(const char *msg);
void zc_ui_set_theme(zc_theme_t theme);
void zc_ui_sanitize_omitted_components(void);
void zc_ui_trigger_patch(void);
void zc_ui_trigger_restore(void);
void zc_ui_trigger_launch(void);
void zc_ui_poll_game_status(void);
void zc_ui_tick_feedback(void);
void zc_ui_browse_folder(void);
bool zc_ui_pick_folder(HWND owner, const char *initial_dir, char *out_path, size_t out_sz);
void zc_ui_set_zuma_dir(const char *new_dir);
bool zc_ui_save_screenshot(const char *bmp_path);

#define WM_APP_ELEVATE_EXEC       (WM_APP + 110)
#define WM_APP_RESTORE_FOREGROUND (WM_APP + 111)
#define ZC_TIMER_RESTORE_FG       2

typedef struct {
    const char *exe_path;
    const char *params;
    const char *work_dir;
    int show_cmd;
    BOOL ok;
    DWORD last_err;
    HANDLE hProcess;
} zc_elevate_exec_req_t;

void zc_ui_restore_foreground(HWND hwnd);
void zc_ui_handle_elevate_exec(HWND hwnd, zc_elevate_exec_req_t *req);

/* Declarative Clay Modal Layouts (100% Parity with ZuPather) */
typedef struct {
    RECT rc_badge;
    RECT rc_header;
    RECT rc_body;
    RECT rc_chk_session;
    RECT rc_chk_perm;
    RECT rc_btn_primary;
    RECT rc_btn_cancel;
    int  dialog_width;
    int  dialog_height;
} ZCClayModalLayout;

bool zc_clay_layout_modal(
    int width,
    int hdr_h,
    int body_h,
    bool has_checkboxes,
    bool has_cancel,
    int btn_w,
    int btn_h,
    ZCClayModalLayout *out_layout
);

/* Settings & Preferences Layout (100% Parity with ZuPather) */
typedef struct {
    RECT rc_header_title;
    RECT rc_header_sub;

    RECT rc_card_behavior;
    RECT rc_chk_remember;
    RECT rc_desc_remember;
    RECT rc_chk_autoscroll;
    RECT rc_desc_autoscroll;
    RECT rc_chk_min_launch;
    RECT rc_desc_min_launch;

    RECT rc_card_workspace;
    RECT rc_lbl_theme;
    RECT rc_combo_theme;
    RECT rc_lbl_auto_update;
    RECT rc_combo_auto_update;
    RECT rc_chk_auto_apply_preset;
    RECT rc_lbl_zuma_dir;
    RECT rc_txt_zuma_dir;
    RECT rc_btn_change_zuma;

    RECT rc_card_safeguards;
    RECT rc_safeguard_label;
    RECT rc_safeguard_combo;
    RECT rc_safeguard_chk_session;
    RECT rc_safeguard_chk_perm;
    RECT rc_safeguard_btn_reset_all;

    RECT rc_btn_reset_defaults;
    RECT rc_btn_cancel;
    RECT rc_btn_save;

    int  dialog_width;
    int  dialog_height;
} ZCClayPrefLayout;

bool zc_clay_layout_preferences(
    int width,
    int top_offset,
    bool is_lite,
    ZCClayPrefLayout *out_layout
);

/* Dedicated Patch Presets Manager Layout */
typedef struct {
    RECT rc_title;
    RECT rc_subtitle;

    RECT rc_card_presets;
    RECT rc_card_presets_hdr;
    RECT rc_dirty_badge;
    RECT rc_lbl_list;
    RECT rc_lbl_count;
    RECT rc_list_box;
    RECT rc_btn_create;

    RECT rc_lbl_editor;
    RECT rc_editor_box;
    RECT rc_lbl_name;
    RECT rc_edit_name;
    RECT rc_lbl_mode;
    RECT rc_mode[2];
    RECT rc_lbl_res;
    RECT rc_res[3];
    RECT rc_lbl_size;
    RECT rc_edit_w;
    RECT rc_lbl_x;
    RECT rc_edit_h;
    RECT rc_lbl_unit;
    RECT rc_lbl_sph;
    RECT rc_sph[2];
    RECT rc_sph_lite;
    RECT rc_lbl_comp;
    RECT rc_val_comp;
    RECT rc_btn_sync_main;
    RECT rc_btn_save;
    RECT rc_btn_apply;
    RECT rc_btn_delete;

    RECT rc_footer_txt;
    RECT rc_btn_close;

    int  dialog_width;
    int  dialog_height;
} ZCClayPresetsLayout;

bool zc_clay_layout_presets(
    int width,
    int top_offset,
    bool is_lite,
    ZCClayPresetsLayout *out_layout
);

typedef struct {
    RECT rc_badge;
    RECT rc_title;
    RECT rc_msg;
    RECT rc_pbar;
    int  dialog_width;
    int  dialog_height;
} ZCClayUpdateStatusLayout;

bool zc_clay_layout_update_status(
    int width,
    bool has_progress,
    ZCClayUpdateStatusLayout *out_layout
);

typedef struct {
    RECT rc_title;
    RECT rc_ver;
    RECT rc_notes_card;
    RECT rc_notes_text;
    RECT rc_btn_now;
    RECT rc_btn_github;
    RECT rc_btn_later;
    int  dialog_width;
    int  dialog_height;
} ZCClayUpdatePromptLayout;

bool zc_clay_layout_update_prompt(
    int width,
    int notes_h,
    ZCClayUpdatePromptLayout *out_layout
);

typedef enum {
    ZC_GH_CLAY_MODE_TEXT = 0,
    ZC_GH_CLAY_MODE_DEVICE_CODE = 1,
    ZC_GH_CLAY_MODE_TOKEN_INPUT = 2
} ZCClayGitHubMode;

typedef struct {
    RECT rc_title;
    RECT rc_subtitle;
    RECT rc_card;
    RECT rc_status;
    RECT rc_code_lbl;
    RECT rc_code_box;
    RECT rc_token_lbl;
    RECT rc_token_box;
    RECT rc_token_paste;
    RECT rc_detail;
    RECT rc_btn_primary;
    RECT rc_btn_secondary;
    RECT rc_btn_close;
    int  dialog_width;
    int  dialog_height;
} ZCClayGitHubConnectLayout;

bool zc_clay_layout_github_connect(
    int width,
    int height,
    ZCClayGitHubMode mode,
    ZCClayGitHubConnectLayout *out_layout
);

typedef struct {
    RECT rc_icon;
    RECT rc_title;
    RECT rc_subtitle;
    RECT rc_version;
    RECT rc_desc;
    RECT rc_card_info;
    RECT rc_info_row_lbl[7];
    RECT rc_info_row_val[7];
    RECT rc_btn_check_updates;
    RECT rc_btn_buy_coffee;
    RECT rc_btn_github;
    RECT rc_btn_gitlab;
    RECT rc_btn_close;
    int  dialog_width;
    int  dialog_height;
} ZCClayAboutLayout;

bool zc_clay_layout_about(
    int width,
    int top_offset,
    ZCClayAboutLayout *out_layout
);

typedef struct {
    RECT rc_header;
    RECT rc_title;
    RECT rc_subtitle;
    RECT rc_card[3];
    RECT rc_card_hdr[3];
    RECT rc_card_title[3];
    RECT rc_card_sep[3];
    RECT rc_card_body[3];
    RECT rc_row_bg[3][10];
    RECT rc_row_lbl[3][10];
    RECT rc_row_badge[3][10];
    RECT rc_footer_bar;
    RECT rc_footer_hint;
    RECT rc_btn_close;
    int  dialog_width;
    int  dialog_height;
} ZCClayShortcutsLayout;

bool zc_clay_layout_shortcuts(
    int width,
    int top_offset,
    const int card_row_counts[3],
    int uniform_badge_w,
    ZCClayShortcutsLayout *out_layout
);

#ifdef __cplusplus
}
#endif

#endif /* ZC_CLAY_UI_H */
