#include "zc_patcher_clay_app.h"
#include "zc_clay_gles.h"
#include "zc_android_pe_patcher.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_LOG_LINES 512
#define MAX_LOG_LEN   320
#define MAX_PRESETS   32
#define ZC_SAFEGUARD_COUNT 6

static const char *s_safeguard_names[ZC_SAFEGUARD_COUNT] = {
    "1. Component Conflict Warning (Missing DLLs)",
    "2. Restore Original Confirmation Prompt",
    "3. Delete Saved Preset Confirmation",
    "4. 640x480 Omitted Modules Warning",
    "5. Completion Sound & Alert Beeps",
    "6. Active Game Process Warning (Patch / Restore)"
};

static const char *s_safeguard_ini_keys[ZC_SAFEGUARD_COUNT] = {
    "MuteConflictPerm",
    "MuteRestorePerm",
    "MuteDeletePresetPerm",
    "MuteLowResOmitPerm",
    "MuteSoundsPerm",
    "MuteActiveGamePerm"
};

typedef enum {
    ZC_SAFE_COMP_CONFLICT = 0,
    ZC_SAFE_RESTORE_ORIG  = 1,
    ZC_SAFE_DELETE_PRESET = 2,
    ZC_SAFE_LOWRES_OMIT   = 3,
    ZC_SAFE_SOUND_ALERTS  = 4,
    ZC_SAFE_ACTIVE_GAME   = 5
} zc_safeguard_id_t;

#ifdef ZC_MOBILE_UI
#define ZC_UI_MENU_BAR_H        34
#define ZC_UI_MENU_BTN_H        26
#define ZC_UI_MENU_ITEM_H       34
#define ZC_UI_MENU_POPUP_W      264
#define ZC_UI_TOOLBAR_H         42
#define ZC_UI_TB_BTN_H          32
#define ZC_UI_SEG_BTN_W         104
#define ZC_UI_SEG_WRAP_W        200
#define ZC_UI_MINI_BTN_H(port)  ((port) ? 26 : 22)
#define ZC_UI_CAT_HDR_H         28
#define ZC_UI_CAT_BTN_W         42
#define ZC_UI_CAT_BTN_H         22
#define ZC_UI_COMP_ITEM_H       26
#define ZC_UI_CB_SZ             16
#define ZC_UI_LOG_BTN_H         26
#define ZC_UI_FOOTER_BTN_H      38
#define ZC_UI_MODAL_BTN_H       34
#define ZC_UI_RAD_BTN           4
#define ZC_UI_RAD_CTRL          4
#define ZC_UI_RAD_CARD          6
#else
#define ZC_UI_MENU_BAR_H        22
#define ZC_UI_MENU_BTN_H        20
#define ZC_UI_MENU_ITEM_H       22
#define ZC_UI_MENU_POPUP_W      244
#define ZC_UI_TOOLBAR_H         40
#define ZC_UI_TB_BTN_H          26
#define ZC_UI_SEG_BTN_W         96
#define ZC_UI_SEG_WRAP_W        194
#define ZC_UI_MINI_BTN_H(port)  20
#define ZC_UI_CAT_HDR_H         20
#define ZC_UI_CAT_BTN_W         32
#define ZC_UI_CAT_BTN_H         18
#define ZC_UI_COMP_ITEM_H       20
#define ZC_UI_CB_SZ             13
#define ZC_UI_LOG_BTN_H         20
#define ZC_UI_FOOTER_BTN_H      28
#define ZC_UI_MODAL_BTN_H       30
#define ZC_UI_RAD_BTN           4
#define ZC_UI_RAD_CTRL          3
#define ZC_UI_RAD_CARD          6
#endif

typedef struct {
    char name[64];
    bool full_game_mode;
    int  width;
    int  height;
    int  res_preset;
    bool official_spheres;
    bool comp_checked[ZC_COMP_COUNT];
} zc_preset_t;

typedef struct {
    Clay_Color workspace_bg;
    Clay_Color card_bg;
    Clay_Color card_border;
    Clay_Color bar_bg;
    Clay_Color bar_border;
    Clay_Color btn_bg;
    Clay_Color btn_bg_pressed;
    Clay_Color btn_border;
    Clay_Color btn_text;
    Clay_Color text_primary;
    Clay_Color text_secondary;
    Clay_Color text_accent_blue;
    Clay_Color text_accent_green;
    Clay_Color text_accent_red;
    Clay_Color text_accent_amber;
    Clay_Color text_dim;
} zc_palette_t;

/* Exact Windows ZuCompleluxe dark & light palettes */
static const zc_palette_t s_dark = {
    .workspace_bg      = { 28,  31,  37,  255 },
    .card_bg           = { 28,  32,  40,  255 },
    .card_border       = { 55,  62,  75,  255 },
    .bar_bg            = { 22,  24,  28,  255 },
    .bar_border        = { 44,  48,  56,  255 },
    .btn_bg            = { 36,  40,  48,  255 },
    .btn_bg_pressed    = { 20,  22,  27,  255 },
    .btn_border        = { 62,  69,  82,  255 },
    .btn_text          = { 222, 226, 235, 255 },
    .text_primary      = { 222, 226, 235, 255 },
    .text_secondary    = { 160, 168, 182, 255 },
    .text_accent_blue  = { 97,  175, 239, 255 },
    .text_accent_green = { 152, 195, 121, 255 },
    .text_accent_red   = { 224, 108, 117, 255 },
    .text_accent_amber = { 229, 192, 123, 255 },
    .text_dim          = { 110, 118, 132, 255 }
};

static const zc_palette_t s_light = {
    .workspace_bg      = { 238, 240, 244, 255 },
    .card_bg           = { 255, 255, 255, 255 },
    .card_border       = { 215, 220, 230, 255 },
    .bar_bg            = { 225, 228, 234, 255 },
    .bar_border        = { 180, 185, 195, 255 },
    .btn_bg            = { 255, 255, 255, 255 },
    .btn_bg_pressed    = { 218, 222, 230, 255 },
    .btn_border        = { 175, 182, 194, 255 },
    .btn_text          = { 32,  36,  44,  255 },
    .text_primary      = { 32,  36,  44,  255 },
    .text_secondary    = { 85,  92,  105, 255 },
    .text_accent_blue  = { 24,  90,  175, 255 },
    .text_accent_green = { 22,  125, 50,  255 },
    .text_accent_red   = { 185, 45,  40,  255 },
    .text_accent_amber = { 175, 110, 10,  255 },
    .text_dim          = { 115, 122, 135, 255 }
};

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    bool is_lite;
    bool initialized;
    char config_dir[512];
    char dir_path[512];
    char app_name[64];

    zc_theme_mode_t theme;
    bool full_game_mode;
    zc_res_preset_t res_preset;
    int  custom_w;
    int  custom_h;
    bool official_spheres;
    bool comp_checked[ZC_COMP_COUNT];
    int  selected_comp_idx;
    char last_patched_version[32];
    bool pending_auto_repatch;

    /* Patch-Only snapshot across Full-Game toggles */
    bool has_snap;
    int  snap_w;
    int  snap_h;
    zc_res_preset_t snap_res_preset;
    bool snap_official_spheres;
    bool snap_comp_checked[ZC_COMP_COUNT];

    /* Preferences, safeguards & auto-update */
    zc_theme_pref_t theme_pref;
    bool system_dark;
    bool pref_remember_config;
    bool pref_auto_scroll;
    bool pref_minimize_on_launch;
    bool pref_auto_apply_preset;
    bool pref_confirm_restore;
    int  auto_update_mode; /* 0=Off, 1=Ask on Launch, 2=Silent Check */
    bool warn_session[ZC_SAFEGUARD_COUNT];
    bool warn_perm[ZC_SAFEGUARD_COUNT];

    /* Preferences dialog temporary draft state (Cancel discards, Save & Apply commits) */
    zc_theme_pref_t pref_temp_theme;
    bool pref_temp_remember;
    bool pref_temp_autoscroll;
    bool pref_temp_min_launch;
    bool pref_temp_auto_apply;
    int  pref_temp_upd_mode;
    bool pref_temp_warn_sess[ZC_SAFEGUARD_COUNT];
    bool pref_temp_warn_perm[ZC_SAFEGUARD_COUNT];
    int  pref_sel_safeguard;
    int  pref_open_combo; /* 0=none, 1=Theme, 2=Auto-Update, 3=Safeguard */

    zc_preset_t presets[MAX_PRESETS];
    int  preset_count;
    int  selected_preset;
    int  active_preset;
    zc_preset_t preset_draft;
    bool preset_dirty;
    char preset_footer_note[160];

    /* Repo accounts & updater state */
    struct {
        bool connected;
        bool busy;
        bool repo_checked;
        bool repo_ok;
        int  mode; /* zc_repo_ui_mode_t: 0=idle, 1=device_wait, 2=token_input, 3=busy, 4=connected */
        char username[64];
        char status_line[128];
        char detail_line[512];
        char user_code[32];
        char verification_uri[256];
        char token_input[512];
    } repo_ui[2];
    int  upd_state; /* 0=idle, 1=checking, 2=up_to_date, 3=available, 4=auth_required, 5=downloading, 6=error */
    int  upd_provider;
    bool upd_auth_required;
    char upd_tag[32];
    char upd_title[128];
    char upd_notes[1024];
    char upd_html_url[256];
    char upd_dl_url[512];
    char upd_asset_name[128];
    char upd_status_msg[256];
    int  upd_progress_pct;

    /* Folder inspection */
    zc_android_dir_status_t dir_status;
    bool has_all_files_perm;
    bool has_install_perm;

    /* Menus / Dropdowns / Modals */
    zc_open_menu_t open_menu;
    zc_dropdown_t  open_dropdown;
    zc_modal_t     open_modal;
    bool show_view_theme_sub;
    bool show_help_autoupd_sub;

    /* Safeguard Confirmation Modal (1:1 Windows ZCNoticeModal parity) */
    int  safe_id;
    int  safe_flow; /* 1=patch_active, 2=patch_conflict, 3=patch_lowres, 4=restore_active, 5=restore_confirm, 6=delete_preset */
    char safe_title[96];
    char safe_header[128];
    char safe_body[1024];
    char safe_ok_lbl[48];
    char safe_cancel_lbl[48];
    float safe_ok_w;
    float safe_cancel_w;
    bool safe_chk_session;
    bool safe_chk_perm;
    bool pending_beep;
    bool pending_beep_warn;

    /* Logs */
    char logs[MAX_LOG_LINES][MAX_LOG_LEN];
    int  log_count;

    /* Status & Busy */
    bool busy;
    int  status_led; /* 0=neutral, 1=green, 2=blue, 3=red */
    char status_text[160];

    /* Scroll offsets */
    float comp_scroll_y;
    float comp_content_h;
    float comp_view_h;
    float console_scroll_y;
    float console_content_h;
    float console_view_h;
    float console_scroll_x;
    float console_max_scroll_x;
    float console_view_w;
    float root_scroll_y;
    float root_content_h;
    float root_view_h;
    float modal_scroll_y;
    float modal_content_h;
    float modal_view_h;
    bool  scroll_console_to_bottom;

    /* Pointer, hover & scrollbar drag tracking */
    bool  pointer_down;
    bool  dragging;
    float down_lx;
    float down_ly;
    float last_lx;
    float last_ly;
    float hover_lx;
    float hover_ly;
    bool  has_hover;
    int   hovered_comp_idx;
    int   drag_target; /* 0=none, 1=root, 2=comp_box, 3=console_box, 4=modal_box */
    int   scroll_drag_kind; /* 0=none, 1=comp_v, 2=con_v, 3=con_h */
    float scroll_drag_start_mouse;
    float scroll_drag_start_val;
    bool  has_pending_click;
    float click_lx;
    float click_ly;

    /* Live game process & desktop inline W/H edit + copy feedback */
    bool  is_game_running;
    int   game_pid;
    int   inline_wh_target; /* 0=none, 1=W, 2=H, 3=AppName */
    char  inline_wh_buf[64];
    float caret_anim_t;
    float copy_feedback_timer;

    /* Frame formatting scratch strings (valid for 1 Clay build pass) */
    char str_dir_ellip[256];
    char str_res_display[128];
    char str_w[16];
    char str_h[16];
    char str_tooltip[320];
    char str_perm_banner[160];
    char str_gh_menu[96];
    char str_gl_menu[96];
    char str_upd_hdr[128];
    char str_upd_prog[64];
    char str_repo_tok_masked[128];

    /* Inline text-edit modal state (used on desktop SDL2 or headless WM hosts) */
    int  text_edit_target;
    bool text_edit_numeric;
    char text_edit_title[128];
    char text_edit_buf[512];
    bool ui_dirty;

    zc_patcher_host_cbs_t cbs;
} zc_app_state_t;

typedef enum {
    ZC_ACT_NONE = 0,
    ZC_ACT_BROWSE,
    ZC_ACT_TEXT_EDIT,
    ZC_ACT_PATCH,
    ZC_ACT_RESTORE,
    ZC_ACT_LAUNCH,
    ZC_ACT_QUIT_GAME,
    ZC_ACT_PERMS,
    ZC_ACT_OPEN_URL,
    ZC_ACT_EXIT,
    ZC_ACT_COPY_LOG,
    ZC_ACT_REPO_AUTH,
    ZC_ACT_REPO_TOKEN_SUBMIT,
    ZC_ACT_CHECK_UPDATES,
    ZC_ACT_DOWNLOAD_UPDATE
} zc_act_kind_t;

typedef struct {
    zc_act_kind_t kind;
    int  target_id;
    char title[64];
    char init_val[512];
    bool numeric;
    char url[512];
    int  provider;
    int  sub_action;
    bool is_manual;
    char asset_name[128];
    char text[512];
} zc_pending_action_t;

static char *s_copy_log_buf = NULL;

static zc_app_state_t s_ui;

static Clay_String cs(const char *s) {
    if (!s) return (Clay_String){ .length = 0, .chars = "" };
    return (Clay_String){ .length = (int32_t)strlen(s), .chars = s };
}

static const zc_palette_t *pal(void) {
    return (s_ui.theme == ZC_THEME_DARK) ? &s_dark : &s_light;
}

static bool is_comp_omitted(int idx) {
    if (idx < 0 || idx >= ZC_COMP_COUNT) return false;
    if (s_ui.is_lite && g_comp_metas[idx].omitted_in_lite) return true;
    if (s_ui.custom_w == 640 && s_ui.custom_h == 480 && g_comp_metas[idx].category == 3) return true;
    return false;
}

static void sanitize_omitted_components(void) {
    if (s_ui.full_game_mode) {
        for (int i = 0; i < ZC_COMP_COUNT; ++i) {
            s_ui.comp_checked[i] = true;
        }
    }
    for (int i = 0; i < ZC_COMP_COUNT; ++i) {
        if (is_comp_omitted(i)) {
            s_ui.comp_checked[i] = false;
        }
    }
}

static Clay_Color comp_type_color(zc_comp_type_t type, bool omitted, bool dark) {
    if (omitted) {
        return dark ? (Clay_Color){120, 130, 145, 255} : (Clay_Color){140, 148, 160, 255};
    }
    switch (type) {
        case ZC_COMP_TYPE_CORE:
            return dark ? (Clay_Color){56, 152, 255, 255} : (Clay_Color){24, 110, 210, 255};
        case ZC_COMP_TYPE_DEPENDENT_CRITICAL:
            return dark ? (Clay_Color){245, 140, 30, 255} : (Clay_Color){220, 110, 10, 255};
        case ZC_COMP_TYPE_DEPENDENT_VISUAL:
            return dark ? (Clay_Color){235, 195, 35, 255} : (Clay_Color){200, 160, 10, 255};
        case ZC_COMP_TYPE_OPTIONAL:
        default:
            return dark ? (Clay_Color){46, 194, 126, 255} : (Clay_Color){30, 150, 90, 255};
    }
}

static void log_unlocked(const char *line) {
    if (!line || !*line) return;
    if (s_ui.log_count >= MAX_LOG_LINES) {
        memmove(s_ui.logs[0], s_ui.logs[1], sizeof(s_ui.logs[0]) * (MAX_LOG_LINES - 1));
        s_ui.log_count = MAX_LOG_LINES - 1;
    }
    snprintf(s_ui.logs[s_ui.log_count], MAX_LOG_LEN, "%s", line);
    s_ui.log_count++;
    if (s_ui.pref_auto_scroll) {
        s_ui.scroll_console_to_bottom = true;
    }
}

static const struct {
    int         comp_idx;
    const char *dll_name;
} k_zc_sidecar_inf_map[] = {
    {   1, "zumaextracolor.dll"  },
    {   2, "zumaextracurve.dll"  },
    {   3, "zumapriority.dll"    },
    {   4, "zumacustommap.dll"   },
    {   5, "zumacplxcredit.dll"  },
    {   6, "zumatestingkit.dll"  },
    {   7, "zumadisplay.dll"     },
    {   8, "zumareshandler.dll"  },
    {   9, "zumapathattr.dll"    },
    {  10, "zumawebploader.dll"  },
    {  11, "zumawebpplayer.dll"  },
    { 130, "zumaoverlay.dll"     },
    { 131, "zumablends.dll"      },
    { 133, "zumatransition.dll"  },
    { 135, "zumaextraoption.dll" },
    { 136, "zumacolorblind.dll"  },
    { 140, "zumaerrorreport.dll" },
    { 141, "zumaextraskin.dll"   },
    { 142, "zumacustompath.dll"  },
    { 143, "zumacolorramp.dll"   },
    { 144, "zumaachievement.dll" },
    { 145, "zumaextraadv.dll"    },
    { 146, "zumapopup.dll"       }
};

static bool dir_exists_unlocked(const char *path) {
    if (!path || !path[0]) return false;
    struct stat st;
    return (stat(path, &st) == 0 && S_ISDIR(st.st_mode));
}

static bool resolve_ci_child(const char *parent, const char *name, char *out_path, size_t cap) {
    if (!parent || !parent[0] || !name || !name[0] || !out_path || cap == 0) return false;
    DIR *d = opendir(parent);
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            if (strcasecmp(ent->d_name, name) == 0) {
                snprintf(out_path, cap, "%s/%s", parent, ent->d_name);
                closedir(d);
                return true;
            }
        }
        closedir(d);
    }
    snprintf(out_path, cap, "%s/%s", parent, name);
    return false;
}

static void resolve_conf_inf_path(const char *base_dir, bool ensure_dirs, char *out_path, size_t cap) {
    if (!out_path || cap == 0) return;
    out_path[0] = '\0';
    if (!base_dir || !base_dir[0]) return;
    if (ensure_dirs) mkdir(base_dir, 0755);

    char prop_dir[600] = {0};
    resolve_ci_child(base_dir, "properties", prop_dir, sizeof(prop_dir));
    if (ensure_dirs) mkdir(prop_dir, 0755);

    resolve_ci_child(prop_dir, "zucomplexconf.ini", out_path, cap);
    struct stat st;
    if (stat(out_path, &st) != 0) {
        char legacy_inf[640] = {0};
        if (resolve_ci_child(prop_dir, "zucomplexconf.inf", legacy_inf, sizeof(legacy_inf)) ||
            stat(legacy_inf, &st) == 0) {
            if (rename(legacy_inf, out_path) != 0 && !ensure_dirs) {
                snprintf(out_path, cap, "%s", legacy_inf);
            }
        }
    }
}

static bool check_prop_dir_writable_unlocked(const char *base_dir) {
    if (!base_dir || !base_dir[0] || !dir_exists_unlocked(base_dir)) return false;
    char prop_dir[600] = {0};
    resolve_ci_child(base_dir, "properties", prop_dir, sizeof(prop_dir));
    if (!dir_exists_unlocked(prop_dir)) {
        if (mkdir(prop_dir, 0755) != 0 && errno != EEXIST) return false;
    }
    char probe[680];
    snprintf(probe, sizeof(probe), "%s/.zc_conf_probe_%d", prop_dir, (int)getpid());
    FILE *pf = fopen(probe, "wb");
    if (!pf) return false;
    fclose(pf);
    unlink(probe);
    return true;
}

static void encode_comp_mask_str(const bool comp[ZC_COMP_COUNT], char out[ZC_COMP_COUNT + 1]) {
    for (int i = 0; i < ZC_COMP_COUNT; ++i) {
        out[i] = comp[i] ? '1' : '0';
    }
    out[ZC_COMP_COUNT] = '\0';
}

static bool decode_comp_mask_str(const char *bits, bool comp[ZC_COMP_COUNT]) {
    if (!bits) return false;
    size_t len = strlen(bits);
    if (len < 124 || len > ZC_COMP_COUNT) return false;
    for (size_t i = 0; i < len; ++i) {
        if (bits[i] != '0' && bits[i] != '1') return false;
    }
    for (size_t i = 0; i < len; ++i) {
        comp[i] = (bits[i] == '1');
    }
    return true;
}

static void sync_parent_dep_assets(bool comp[ZC_COMP_COUNT]) {
    for (int c = 0; c < ZC_COMP_COUNT; ++c) {
        int p = g_comp_metas[c].parent_idx;
        if (p >= 0 && p < ZC_COMP_COUNT) {
            comp[c] = comp[p];
        }
    }
}

static bool is_managed_inf_section(const char *sec, bool manage_patcher, bool manage_sidecars) {
    if (!sec || !sec[0]) return false;
    if (manage_sidecars && strcasecmp(sec, "Sidecars") == 0) return true;
    if (manage_patcher) {
        if (strcasecmp(sec, "Preferences") == 0 ||
            strcasecmp(sec, "Safeguards") == 0 ||
            strcasecmp(sec, "Zuma") == 0 ||
            strcasecmp(sec, "PatchOnly") == 0 ||
            strcasecmp(sec, "Presets") == 0 ||
            strncasecmp(sec, "Preset_", 7) == 0) {
            return true;
        }
    }
    return false;
}

static void sync_resolved_theme_unlocked(void) {
    if (s_ui.theme_pref == ZC_THEME_PREF_SYSTEM) {
        s_ui.theme = s_ui.system_dark ? ZC_THEME_DARK : ZC_THEME_LIGHT;
    } else if (s_ui.theme_pref == ZC_THEME_PREF_LIGHT) {
        s_ui.theme = ZC_THEME_LIGHT;
    } else {
        s_ui.theme = ZC_THEME_DARK;
    }
}

static void apply_preset_by_index_unlocked(int idx, bool switch_to_patch_only) {
    if (idx < 0 || idx >= s_ui.preset_count) return;
    if (!s_ui.is_lite) {
        s_ui.full_game_mode = s_ui.presets[idx].full_game_mode;
    } else if (switch_to_patch_only) {
        s_ui.full_game_mode = false;
    }
    if (s_ui.full_game_mode) {
        s_ui.res_preset = ZC_RES_1200x675;
        s_ui.custom_w = 1200;
        s_ui.custom_h = 675;
        s_ui.official_spheres = true;
    } else {
        s_ui.custom_w = s_ui.presets[idx].width >= 480 ? s_ui.presets[idx].width : 640;
        s_ui.custom_h = s_ui.presets[idx].height >= 320 ? s_ui.presets[idx].height : 480;
        s_ui.res_preset = (zc_res_preset_t)s_ui.presets[idx].res_preset;
        s_ui.official_spheres = s_ui.presets[idx].official_spheres;
        memcpy(s_ui.comp_checked, s_ui.presets[idx].comp_checked, sizeof(s_ui.comp_checked));
    }
    sanitize_omitted_components();
    s_ui.active_preset = idx;
    s_ui.selected_preset = idx;
}

static void write_zucomplex_inf(const char *inf_path, bool write_patcher, bool write_sidecars,
                                const bool sidecars_comp[ZC_COMP_COUNT]) {
    if (!inf_path || !inf_path[0]) return;

    /* Preserve any external sections (e.g., [GameOptions], [ExtraOptions], auth) */
    const int MAX_PRESERVE = 4096;
    char (*kept)[1024] = calloc((size_t)MAX_PRESERVE, 1024);
    int kept_cnt = 0;
    if (kept) {
        FILE *rf = fopen(inf_path, "rb");
        if (rf) {
            char raw[1024];
            bool skip_sec = false;
            while (fgets(raw, sizeof(raw), rf)) {
                size_t l = strlen(raw);
                while (l > 0 && (raw[l - 1] == '\n' || raw[l - 1] == '\r')) raw[--l] = '\0';
                char *tr = raw;
                while (*tr == ' ' || *tr == '\t') tr++;
                if (tr[0] == '[') {
                    char *rb = strchr(tr, ']');
                    if (rb) {
                        char sec[64] = {0};
                        size_t sl = (size_t)(rb - (tr + 1));
                        if (sl >= sizeof(sec)) sl = sizeof(sec) - 1;
                        memcpy(sec, tr + 1, sl);
                        sec[sl] = '\0';
                        skip_sec = is_managed_inf_section(sec, write_patcher, write_sidecars);
                    }
                }
                if (!skip_sec && kept_cnt < MAX_PRESERVE) {
                    snprintf(kept[kept_cnt++], 1024, "%s", raw);
                }
            }
            fclose(rf);
        }
    }

    FILE *wf = fopen(inf_path, "wb");
    if (!wf) {
        free(kept);
        return;
    }

    while (kept_cnt > 0 && kept[kept_cnt - 1][0] == '\0') kept_cnt--;
    for (int i = 0; i < kept_cnt; ++i) {
        fprintf(wf, "%s\n", kept[i]);
    }
    if (kept_cnt > 0) fprintf(wf, "\n");
    free(kept);

    if (write_patcher) {
        char comp_mask[ZC_COMP_COUNT + 1];
        encode_comp_mask_str(s_ui.comp_checked, comp_mask);

        const bool *po_comp = s_ui.full_game_mode && s_ui.has_snap ? s_ui.snap_comp_checked : s_ui.comp_checked;
        int po_w = s_ui.full_game_mode && s_ui.has_snap ? s_ui.snap_w : s_ui.custom_w;
        int po_h = s_ui.full_game_mode && s_ui.has_snap ? s_ui.snap_h : s_ui.custom_h;
        int po_rp = (int)(s_ui.full_game_mode && s_ui.has_snap ? s_ui.snap_res_preset : s_ui.res_preset);
        bool po_sph = s_ui.full_game_mode && s_ui.has_snap ? s_ui.snap_official_spheres : s_ui.official_spheres;
        char po_mask[ZC_COMP_COUNT + 1];
        encode_comp_mask_str(po_comp, po_mask);

        const char *theme_str = (s_ui.theme_pref == ZC_THEME_PREF_SYSTEM)
            ? "system"
            : ((s_ui.theme_pref == ZC_THEME_PREF_LIGHT) ? "light" : "dark");
        fprintf(wf, "[Preferences]\n");
        fprintf(wf, "Theme=%s\n", theme_str);
        fprintf(wf, "RememberConfig=%d\n", s_ui.pref_remember_config ? 1 : 0);
        fprintf(wf, "AutoScrollConsole=%d\n", s_ui.pref_auto_scroll ? 1 : 0);
        fprintf(wf, "MinimizeOnLaunch=%d\n", s_ui.pref_minimize_on_launch ? 1 : 0);
        fprintf(wf, "AutoApplyPreset=%d\n", s_ui.pref_auto_apply_preset ? 1 : 0);
        fprintf(wf, "AutoUpdateMode=%d\n\n", s_ui.auto_update_mode);

        fprintf(wf, "[Safeguards]\n");
        fprintf(wf, "ConfirmRestore=%d\n", s_ui.pref_confirm_restore ? 1 : 0);
        for (int sg = 0; sg < ZC_SAFEGUARD_COUNT; ++sg) {
            fprintf(wf, "%s=%d\n", s_safeguard_ini_keys[sg], s_ui.warn_perm[sg] ? 1 : 0);
        }
        fprintf(wf, "\n");

        fprintf(wf, "[Zuma]\n");
        fprintf(wf, "RootDir=%s\n", s_ui.dir_path);
        fprintf(wf, "AppName=%s\n", s_ui.app_name[0] ? s_ui.app_name : "Zuma Deluxe");
        fprintf(wf, "FullGameMode=%d\n", s_ui.full_game_mode ? 1 : 0);
        fprintf(wf, "ActivePreset=%d\n", s_ui.active_preset);
        fprintf(wf, "Width=%d\n", s_ui.custom_w);
        fprintf(wf, "Height=%d\n", s_ui.custom_h);
        fprintf(wf, "ResPreset=%d\n", (int)s_ui.res_preset);
        fprintf(wf, "OfficialSpheres=%d\n", s_ui.official_spheres ? 1 : 0);
        fprintf(wf, "LastPatchedVersion=%s\n", s_ui.last_patched_version);
        fprintf(wf, "PendingAutoRepatch=%d\n", s_ui.pending_auto_repatch ? 1 : 0);
        fprintf(wf, "CompMask=%s\n\n", comp_mask);

        fprintf(wf, "[PatchOnly]\n");
        fprintf(wf, "Width=%d\n", po_w);
        fprintf(wf, "Height=%d\n", po_h);
        fprintf(wf, "ResPreset=%d\n", po_rp);
        fprintf(wf, "OfficialSpheres=%d\n", po_sph ? 1 : 0);
        fprintf(wf, "CompMask=%s\n\n", po_mask);

        fprintf(wf, "[Presets]\n");
        fprintf(wf, "Count=%d\n\n", s_ui.preset_count);
        for (int p = 0; p < s_ui.preset_count; ++p) {
            char pm[ZC_COMP_COUNT + 1];
            encode_comp_mask_str(s_ui.presets[p].comp_checked, pm);
            fprintf(wf, "[Preset_%d]\n", p);
            fprintf(wf, "Name=%s\n", s_ui.presets[p].name);
            fprintf(wf, "FullGame=%d\n", s_ui.presets[p].full_game_mode ? 1 : 0);
            fprintf(wf, "Width=%d\n", s_ui.presets[p].width);
            fprintf(wf, "Height=%d\n", s_ui.presets[p].height);
            fprintf(wf, "ResPreset=%d\n", s_ui.presets[p].res_preset);
            fprintf(wf, "OfficialSpheres=%d\n", s_ui.presets[p].official_spheres ? 1 : 0);
            fprintf(wf, "CompMask=%s\n\n", pm);
        }
    }

    if (write_sidecars && sidecars_comp) {
        fprintf(wf, "[Sidecars]\n");
        for (size_t i = 0; i < sizeof(k_zc_sidecar_inf_map) / sizeof(k_zc_sidecar_inf_map[0]); ++i) {
            int idx = k_zc_sidecar_inf_map[i].comp_idx;
            if (idx >= 0 && idx < ZC_COMP_COUNT) {
                fprintf(wf, "%s=%d\n", k_zc_sidecar_inf_map[i].dll_name, sidecars_comp[idx] ? 1 : 0);
            }
        }
    }
    fclose(wf);
}

static bool pull_sidecars_from_inf(const char *inf_path, bool comp[ZC_COMP_COUNT]) {
    if (!inf_path || !inf_path[0] || !comp) return false;
    FILE *f = fopen(inf_path, "rb");
    if (!f) return false;
    char line[512];
    bool in_sidecars = false;
    bool changed = false;
    while (fgets(line, sizeof(line), f)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
        char *tr = line;
        while (*tr == ' ' || *tr == '\t') tr++;
        if (!tr[0] || tr[0] == ';' || tr[0] == '#') continue;
        if (tr[0] == '[') {
            char *rb = strchr(tr, ']');
            if (rb) {
                char sec[64] = {0};
                size_t sl = (size_t)(rb - (tr + 1));
                if (sl >= sizeof(sec)) sl = sizeof(sec) - 1;
                memcpy(sec, tr + 1, sl);
                in_sidecars = (strcasecmp(sec, "Sidecars") == 0);
            }
            continue;
        }
        if (!in_sidecars) continue;
        char *eq = strchr(tr, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = tr;
        char *ke = eq;
        while (ke > k && (ke[-1] == ' ' || ke[-1] == '\t')) *(--ke) = '\0';
        char *v = eq + 1;
        while (*v == ' ' || *v == '\t') v++;
        int val = atoi(v);
        if (val != 0 && val != 1) continue;

        for (size_t i = 0; i < sizeof(k_zc_sidecar_inf_map) / sizeof(k_zc_sidecar_inf_map[0]); ++i) {
            if (strcasecmp(k, k_zc_sidecar_inf_map[i].dll_name) == 0 ||
                (k_zc_sidecar_inf_map[i].comp_idx == 136 && strcasecmp(k, "zumablindcolor.dll") == 0) ||
                (k_zc_sidecar_inf_map[i].comp_idx == 2 && strcasecmp(k, "zumaextrapath.dll") == 0)) {
                int idx = k_zc_sidecar_inf_map[i].comp_idx;
                if (!is_comp_omitted(idx)) {
                    comp[idx] = (val != 0);
                    changed = true;
                }
                break;
            }
        }
    }
    fclose(f);
    if (changed) {
        sync_parent_dep_assets(comp);
    }
    return changed;
}

static void pull_sidecars_from_dir_unlocked(const char *zuma_dir) {
    if (!zuma_dir || !zuma_dir[0]) return;
    char target_inf[640] = {0};
    resolve_conf_inf_path(zuma_dir, false, target_inf, sizeof(target_inf));
    if (s_ui.full_game_mode) {
        pull_sidecars_from_inf(target_inf, s_ui.snap_comp_checked);
        for (int i = 0; i < ZC_COMP_COUNT; ++i) {
            s_ui.comp_checked[i] = true;
        }
        return;
    }
    if (pull_sidecars_from_inf(target_inf, s_ui.comp_checked)) {
        memcpy(s_ui.snap_comp_checked, s_ui.comp_checked, sizeof(s_ui.comp_checked));
    }
}

static void push_sidecars_to_dir_unlocked(const char *zuma_dir, const bool comp[ZC_COMP_COUNT]) {
    if (!zuma_dir || !zuma_dir[0] || !comp || !dir_exists_unlocked(zuma_dir)) return;
    char target_inf[640] = {0};
    resolve_conf_inf_path(zuma_dir, true, target_inf, sizeof(target_inf));
    write_zucomplex_inf(target_inf, false, true, comp);
}

static void save_config_unlocked(void) {
    if (!s_ui.config_dir[0] || !s_ui.pref_remember_config) return;
    char inf_path[640] = {0};
    resolve_conf_inf_path(s_ui.config_dir, true, inf_path, sizeof(inf_path));
    write_zucomplex_inf(inf_path, true, true, s_ui.comp_checked);
    if (s_ui.dir_status.valid && s_ui.dir_path[0] && strcmp(s_ui.dir_path, s_ui.config_dir) != 0) {
#ifdef __ANDROID__
        if (check_prop_dir_writable_unlocked(s_ui.dir_path)) {
            char target_inf[640] = {0};
            resolve_conf_inf_path(s_ui.dir_path, true, target_inf, sizeof(target_inf));
            write_zucomplex_inf(target_inf, true, true, s_ui.comp_checked);
            return;
        }
#endif
        push_sidecars_to_dir_unlocked(s_ui.dir_path, s_ui.comp_checked);
    }
}

static void load_legacy_cfg_unlocked(const char *cfg_path) {
    FILE *f = fopen(cfg_path, "rb");
    if (!f) return;
    char line[640];
    while (fgets(line, sizeof(line), f)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
        if (strncmp(line, "dir=", 4) == 0 && line[4]) {
            if (dir_exists_unlocked(line + 4)) {
                snprintf(s_ui.dir_path, sizeof(s_ui.dir_path), "%s", line + 4);
            }
        } else if (strncmp(line, "app_name=", 9) == 0 && line[9]) {
            snprintf(s_ui.app_name, sizeof(s_ui.app_name), "%s", line + 9);
        } else if (strncmp(line, "theme=", 6) == 0) {
            s_ui.theme = atoi(line + 6) ? ZC_THEME_LIGHT : ZC_THEME_DARK;
        } else if (strncmp(line, "full_game=", 10) == 0) {
            s_ui.full_game_mode = (atoi(line + 10) != 0);
        } else if (strncmp(line, "res_preset=", 11) == 0) {
            int rp = atoi(line + 11);
            if (rp >= 0 && rp <= 2) s_ui.res_preset = (zc_res_preset_t)rp;
        } else if (strncmp(line, "custom_w=", 9) == 0) {
            int w = atoi(line + 9);
            if (w >= 480) s_ui.custom_w = w;
        } else if (strncmp(line, "custom_h=", 9) == 0) {
            int h = atoi(line + 9);
            if (h >= 320) s_ui.custom_h = h;
        } else if (strncmp(line, "official_spheres=", 17) == 0) {
            s_ui.official_spheres = (atoi(line + 17) != 0);
        } else if (strncmp(line, "remember=", 9) == 0) {
            s_ui.pref_remember_config = (atoi(line + 9) != 0);
        } else if (strncmp(line, "auto_scroll=", 12) == 0) {
            s_ui.pref_auto_scroll = (atoi(line + 12) != 0);
        } else if (strncmp(line, "auto_preset=", 12) == 0) {
            s_ui.pref_auto_apply_preset = (atoi(line + 12) != 0);
        } else if (strncmp(line, "auto_update=", 12) == 0) {
            int am = atoi(line + 12);
            if (am >= 0 && am <= 2) s_ui.auto_update_mode = am;
        } else if (strncmp(line, "comp=", 5) == 0) {
            decode_comp_mask_str(line + 5, s_ui.comp_checked);
        } else if (strncmp(line, "preset_count=", 13) == 0) {
            int pc = atoi(line + 13);
            if (pc >= 0 && pc <= MAX_PRESETS) s_ui.preset_count = pc;
        } else if (strncmp(line, "preset_", 7) == 0) {
            int idx = atoi(line + 7);
            char *eq = strchr(line, '=');
            if (idx >= 0 && idx < MAX_PRESETS && eq) {
                char *p = eq + 1;
                char *f1 = strchr(p, '|');
                char *f2 = f1 ? strchr(f1 + 1, '|') : NULL;
                char *f3 = f2 ? strchr(f2 + 1, '|') : NULL;
                char *f4 = f3 ? strchr(f3 + 1, '|') : NULL;
                char *f5 = f4 ? strchr(f4 + 1, '|') : NULL;
                if (f1 && f2 && f3 && f4 && f5) {
                    *f1 = *f2 = *f3 = *f4 = *f5 = '\0';
                    snprintf(s_ui.presets[idx].name, sizeof(s_ui.presets[idx].name), "%s", p);
                    s_ui.presets[idx].width = atoi(f1 + 1);
                    s_ui.presets[idx].height = atoi(f2 + 1);
                    s_ui.presets[idx].res_preset = atoi(f3 + 1);
                    s_ui.presets[idx].official_spheres = (atoi(f4 + 1) != 0);
                    decode_comp_mask_str(f5 + 1, s_ui.presets[idx].comp_checked);
                }
            }
        }
    }
    fclose(f);
}

static bool load_config_from_inf_unlocked(const char *inf_path, char *out_root_dir, size_t root_cap,
                                          bool apply_root_dir) {
    FILE *f = fopen(inf_path, "rb");
    if (!f) return false;

    char line[768];
    char cur_sec[64] = {0};
    char loaded_root_dir[512] = {0};
    bool has_patcher_sec = false;
    while (fgets(line, sizeof(line), f)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
        char *tr = line;
        while (*tr == ' ' || *tr == '\t') tr++;
        if (!tr[0] || tr[0] == ';' || tr[0] == '#') continue;
        if (tr[0] == '[') {
            char *rb = strchr(tr, ']');
            if (rb) {
                size_t sl = (size_t)(rb - (tr + 1));
                if (sl >= sizeof(cur_sec)) sl = sizeof(cur_sec) - 1;
                memcpy(cur_sec, tr + 1, sl);
                cur_sec[sl] = '\0';
                if (strcasecmp(cur_sec, "Preferences") == 0 ||
                    strcasecmp(cur_sec, "Zuma") == 0 ||
                    strcasecmp(cur_sec, "PatchOnly") == 0 ||
                    strcasecmp(cur_sec, "Presets") == 0) {
                    has_patcher_sec = true;
                }
            }
            continue;
        }
        char *eq = strchr(tr, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = tr;
        char *ke = eq;
        while (ke > k && (ke[-1] == ' ' || ke[-1] == '\t')) *(--ke) = '\0';
        char *v = eq + 1;
        while (*v == ' ' || *v == '\t') v++;

        if (strcasecmp(cur_sec, "Preferences") == 0) {
            if (strcasecmp(k, "Theme") == 0) {
                if (strcasecmp(v, "light") == 0) s_ui.theme_pref = ZC_THEME_PREF_LIGHT;
                else if (strcasecmp(v, "system") == 0) s_ui.theme_pref = ZC_THEME_PREF_SYSTEM;
                else s_ui.theme_pref = ZC_THEME_PREF_DARK;
                sync_resolved_theme_unlocked();
            }
            else if (strcasecmp(k, "RememberConfig") == 0) s_ui.pref_remember_config = (atoi(v) != 0);
            else if (strcasecmp(k, "AutoScrollConsole") == 0) s_ui.pref_auto_scroll = (atoi(v) != 0);
            else if (strcasecmp(k, "MinimizeOnLaunch") == 0) s_ui.pref_minimize_on_launch = (atoi(v) != 0);
            else if (strcasecmp(k, "AutoApplyPreset") == 0) s_ui.pref_auto_apply_preset = (atoi(v) != 0);
            else if (strcasecmp(k, "AutoUpdateMode") == 0) {
                int am = atoi(v);
                if (am >= 0 && am <= 2) s_ui.auto_update_mode = am;
            }
        } else if (strcasecmp(cur_sec, "Safeguards") == 0) {
            if (strcasecmp(k, "ConfirmRestore") == 0) {
                s_ui.pref_confirm_restore = (atoi(v) != 0);
                s_ui.warn_perm[1] = !s_ui.pref_confirm_restore;
                s_ui.warn_session[1] = s_ui.warn_perm[1];
            } else {
                for (int sg = 0; sg < ZC_SAFEGUARD_COUNT; ++sg) {
                    if (strcasecmp(k, s_safeguard_ini_keys[sg]) == 0) {
                        s_ui.warn_perm[sg] = (atoi(v) != 0);
                        s_ui.warn_session[sg] = s_ui.warn_perm[sg];
                        if (sg == 1) s_ui.pref_confirm_restore = !s_ui.warn_perm[1];
                        break;
                    }
                }
            }
        } else if (strcasecmp(cur_sec, "Zuma") == 0) {
            if (strcasecmp(k, "RootDir") == 0 && v[0]) {
                snprintf(loaded_root_dir, sizeof(loaded_root_dir), "%s", v);
            } else if (strcasecmp(k, "AppName") == 0 && v[0]) {
                snprintf(s_ui.app_name, sizeof(s_ui.app_name), "%s", v);
            } else if (strcasecmp(k, "FullGameMode") == 0) {
                s_ui.full_game_mode = (atoi(v) != 0);
            } else if (strcasecmp(k, "ActivePreset") == 0) {
                s_ui.active_preset = atoi(v);
            } else if (strcasecmp(k, "Width") == 0) {
                int w = atoi(v);
                if (w >= 480) s_ui.custom_w = w;
            } else if (strcasecmp(k, "Height") == 0) {
                int h = atoi(v);
                if (h >= 320) s_ui.custom_h = h;
            } else if (strcasecmp(k, "ResPreset") == 0) {
                int rp = atoi(v);
                if (rp >= 0 && rp <= 2) s_ui.res_preset = (zc_res_preset_t)rp;
            } else if (strcasecmp(k, "OfficialSpheres") == 0) {
                s_ui.official_spheres = (atoi(v) != 0);
            } else if (strcasecmp(k, "LastPatchedVersion") == 0) {
                snprintf(s_ui.last_patched_version, sizeof(s_ui.last_patched_version), "%s", v);
            } else if (strcasecmp(k, "PendingAutoRepatch") == 0) {
                s_ui.pending_auto_repatch = (atoi(v) != 0);
            } else if (strcasecmp(k, "CompMask") == 0) {
                decode_comp_mask_str(v, s_ui.comp_checked);
            }
        } else if (strcasecmp(cur_sec, "PatchOnly") == 0) {
            s_ui.has_snap = true;
            if (strcasecmp(k, "Width") == 0) { int w = atoi(v); if (w >= 480) s_ui.snap_w = w; }
            else if (strcasecmp(k, "Height") == 0) { int h = atoi(v); if (h >= 320) s_ui.snap_h = h; }
            else if (strcasecmp(k, "ResPreset") == 0) {
                int rp = atoi(v);
                if (rp >= 0 && rp <= 2) s_ui.snap_res_preset = (zc_res_preset_t)rp;
            } else if (strcasecmp(k, "OfficialSpheres") == 0) {
                s_ui.snap_official_spheres = (atoi(v) != 0);
            } else if (strcasecmp(k, "CompMask") == 0) {
                decode_comp_mask_str(v, s_ui.snap_comp_checked);
            }
        } else if (strcasecmp(cur_sec, "Presets") == 0) {
            if (strcasecmp(k, "Count") == 0) {
                int pc = atoi(v);
                if (pc >= 0 && pc <= MAX_PRESETS) s_ui.preset_count = pc;
            }
        } else if (strncasecmp(cur_sec, "Preset_", 7) == 0) {
            int idx = atoi(cur_sec + 7);
            if (idx >= 0 && idx < MAX_PRESETS) {
                if (strcasecmp(k, "Name") == 0) snprintf(s_ui.presets[idx].name, sizeof(s_ui.presets[idx].name), "%s", v);
                else if (strcasecmp(k, "FullGame") == 0) s_ui.presets[idx].full_game_mode = (atoi(v) != 0);
                else if (strcasecmp(k, "Width") == 0) s_ui.presets[idx].width = atoi(v);
                else if (strcasecmp(k, "Height") == 0) s_ui.presets[idx].height = atoi(v);
                else if (strcasecmp(k, "ResPreset") == 0) s_ui.presets[idx].res_preset = atoi(v);
                else if (strcasecmp(k, "OfficialSpheres") == 0) s_ui.presets[idx].official_spheres = (atoi(v) != 0);
                else if (strcasecmp(k, "CompMask") == 0) decode_comp_mask_str(v, s_ui.presets[idx].comp_checked);
            }
        }
    }
    fclose(f);
    if (out_root_dir && root_cap > 0) {
        snprintf(out_root_dir, root_cap, "%s", loaded_root_dir);
    }
    if (apply_root_dir && s_ui.pref_remember_config && loaded_root_dir[0] && dir_exists_unlocked(loaded_root_dir)) {
        snprintf(s_ui.dir_path, sizeof(s_ui.dir_path), "%s", loaded_root_dir);
    }
    pull_sidecars_from_inf(inf_path, s_ui.comp_checked);
    return has_patcher_sec;
}

static void load_config_unlocked(void) {
    if (!s_ui.config_dir[0]) return;
    char inf_path[640] = {0};
    resolve_conf_inf_path(s_ui.config_dir, false, inf_path, sizeof(inf_path));
    char loaded_root_dir[512] = {0};
    if (!load_config_from_inf_unlocked(inf_path, loaded_root_dir, sizeof(loaded_root_dir), true)) {
        char legacy_path[640] = {0};
        snprintf(legacy_path, sizeof(legacy_path), "%s/zucompleluxe_%s.cfg",
                 s_ui.config_dir, s_ui.is_lite ? "lite" : "full");
        FILE *lf = fopen(legacy_path, "rb");
        if (lf) {
            fclose(lf);
            load_legacy_cfg_unlocked(legacy_path);
            save_config_unlocked();
        }
        return;
    }
#ifdef __ANDROID__
    const char *cand_dir = (s_ui.dir_path[0] && dir_exists_unlocked(s_ui.dir_path))
        ? s_ui.dir_path : (loaded_root_dir[0] && dir_exists_unlocked(loaded_root_dir) ? loaded_root_dir : "");
    if (cand_dir[0] && strcmp(cand_dir, s_ui.config_dir) != 0) {
        char game_ini[640] = {0};
        resolve_conf_inf_path(cand_dir, false, game_ini, sizeof(game_ini));
        load_config_from_inf_unlocked(game_ini, NULL, 0, false);
    }
#endif
}

static void emit_folder_inspection_logs_unlocked(bool startup) {
    char msg[384];
    snprintf(msg, sizeof(msg), "%s Inspecting target folder: %s",
             startup ? "[DETECT] (STARTUP)" : "[DETECT]",
             s_ui.dir_path[0] ? s_ui.dir_path : "(none)");
    log_unlocked(msg);

    if (s_ui.dir_status.valid) {
        snprintf(msg, sizeof(msg), "[OK] Game executable verified: %s (32-bit PE x86)",
                 s_ui.dir_status.exe_name[0] ? s_ui.dir_status.exe_name : "Zuma.exe");
        log_unlocked(msg);
        log_unlocked("[OK] Core asset directories found: images/, properties/, levels/");
        if (s_ui.dir_status.is_patched) {
            snprintf(msg, sizeof(msg), "[OK] Patch signature detected (.zdata/.zldr active, %dx%d)",
                     s_ui.dir_status.patched_w, s_ui.dir_status.patched_h);
            log_unlocked(msg);
            log_unlocked("[READY] Target folder is VALID and ALREADY PATCHED - Ready to launch.");
        } else {
            log_unlocked("[READY] Target folder is VALID (Clean Retail) - Ready to patch.");
        }
    } else {
        log_unlocked("[ERROR] Zuma.exe not found in target folder.");
    }
}

static void refresh_folder_unlocked(void) {
    zc_android_inspect_zuma_dir(s_ui.dir_path, &s_ui.dir_status);
    if (!s_ui.dir_status.valid) {
        s_ui.status_led = 3;
        snprintf(s_ui.status_text, sizeof(s_ui.status_text),
                 "Invalid target - Please select a valid Zuma Deluxe folder");
    } else if (s_ui.dir_status.is_patched) {
        s_ui.status_led = 1;
        snprintf(s_ui.status_text, sizeof(s_ui.status_text),
                 "Ready - ZuCompleluxe patch is active");
    } else {
        s_ui.status_led = 2;
        snprintf(s_ui.status_text, sizeof(s_ui.status_text),
                 "Ready - Clean Zuma Deluxe installation detected");
    }
}

static void snapshot_patch_only_unlocked(void) {
    s_ui.has_snap = true;
    s_ui.snap_w = s_ui.custom_w;
    s_ui.snap_h = s_ui.custom_h;
    s_ui.snap_res_preset = s_ui.res_preset;
    s_ui.snap_official_spheres = s_ui.official_spheres;
    memcpy(s_ui.snap_comp_checked, s_ui.comp_checked, sizeof(s_ui.comp_checked));
}

static void restore_patch_only_unlocked(void) {
    if (!s_ui.has_snap) return;
    s_ui.custom_w = s_ui.snap_w;
    s_ui.custom_h = s_ui.snap_h;
    s_ui.res_preset = s_ui.snap_res_preset;
    s_ui.official_spheres = s_ui.snap_official_spheres;
    memcpy(s_ui.comp_checked, s_ui.snap_comp_checked, sizeof(s_ui.comp_checked));
}

static void switch_mode_unlocked(bool to_full_game) {
    if (to_full_game == s_ui.full_game_mode) return;
    s_ui.open_dropdown = ZC_DROPDOWN_NONE;
    s_ui.inline_wh_target = 0;
    if (to_full_game) {
        snapshot_patch_only_unlocked();
        s_ui.full_game_mode = true;
        s_ui.res_preset = ZC_RES_1200x675;
        s_ui.custom_w = 1200;
        s_ui.custom_h = 675;
        s_ui.official_spheres = true;
        for (int i = 0; i < ZC_COMP_COUNT; ++i) s_ui.comp_checked[i] = true;
        sanitize_omitted_components();
        save_config_unlocked();
        log_unlocked("[MODE] Switched to Full-Game Mode (Standard complete package).");
    } else {
        s_ui.full_game_mode = false;
        restore_patch_only_unlocked();
        sanitize_omitted_components();
        save_config_unlocked();
        log_unlocked("[MODE] Switched to Patch-Only Mode (Fully customizable components).");
    }
}

void zc_patcher_app_init(bool is_lite, const char *config_dir, const char *default_dir,
                         const zc_patcher_host_cbs_t *cbs) {
    pthread_mutex_lock(&s_lock);
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.is_lite = is_lite;
    s_ui.theme_pref = ZC_THEME_PREF_DARK;
    s_ui.system_dark = true;
    s_ui.theme = ZC_THEME_DARK;
    s_ui.res_preset = ZC_RES_640x480;
    s_ui.custom_w = 640;
    s_ui.custom_h = 480;
    s_ui.official_spheres = true;
    s_ui.selected_comp_idx = -1;
    s_ui.hovered_comp_idx = -1;
    s_ui.selected_preset = -1;
    s_ui.active_preset = -1;
    s_ui.pref_remember_config = true;
    s_ui.pref_auto_scroll = true;
    s_ui.pref_minimize_on_launch = false;
    s_ui.pref_confirm_restore = true;
    s_ui.auto_update_mode = 1;
    for (int p = 0; p < 2; ++p) {
        snprintf(s_ui.repo_ui[p].status_line, sizeof(s_ui.repo_ui[p].status_line), "Not connected");
        snprintf(s_ui.repo_ui[p].detail_line, sizeof(s_ui.repo_ui[p].detail_line),
                 "Connect a %s Personal Access Token to verify access and check private beta-tester releases.",
                 p == 1 ? "GitLab" : "GitHub");
    }
    snprintf(s_ui.upd_status_msg, sizeof(s_ui.upd_status_msg), "Click Check Again to query GitHub & GitLab Releases.");
    snprintf(s_ui.upd_html_url, sizeof(s_ui.upd_html_url), "%s/releases",
             is_lite ? "https://github.com/rizkybayuu/ZuCompleluxe-lite"
                     : "https://github.com/rizkybayuu/ZuCompleluxe");
    for (int i = 0; i < ZC_COMP_COUNT; ++i) {
        s_ui.comp_checked[i] = true;
    }
    snapshot_patch_only_unlocked();

    if (!is_lite) {
        s_ui.full_game_mode = true;
        s_ui.res_preset = ZC_RES_1200x675;
        s_ui.custom_w = 1200;
        s_ui.custom_h = 675;
    } else {
        s_ui.full_game_mode = false;
    }

    if (config_dir) snprintf(s_ui.config_dir, sizeof(s_ui.config_dir), "%s", config_dir);
    if (default_dir) snprintf(s_ui.dir_path, sizeof(s_ui.dir_path), "%s", default_dir);
    snprintf(s_ui.app_name, sizeof(s_ui.app_name), "Zuma Deluxe");
    if (cbs) s_ui.cbs = *cbs;

    load_config_unlocked();
    sync_resolved_theme_unlocked();
    if (s_ui.preset_count > 0 && s_ui.selected_preset < 0) {
        s_ui.selected_preset = (s_ui.active_preset >= 0 && s_ui.active_preset < s_ui.preset_count)
            ? s_ui.active_preset : 0;
    }
    if (s_ui.pref_auto_apply_preset &&
        s_ui.active_preset >= 0 && s_ui.active_preset < s_ui.preset_count) {
        apply_preset_by_index_unlocked(s_ui.active_preset, true);
    }
    refresh_folder_unlocked();
    if (s_ui.dir_status.valid) {
        pull_sidecars_from_dir_unlocked(s_ui.dir_path);
    }
    if (s_ui.full_game_mode) {
        s_ui.res_preset = ZC_RES_1200x675;
        s_ui.custom_w = 1200;
        s_ui.custom_h = 675;
        s_ui.official_spheres = true;
        for (int i = 0; i < ZC_COMP_COUNT; ++i) s_ui.comp_checked[i] = true;
    } else if (!s_ui.has_snap) {
        snapshot_patch_only_unlocked();
    }
    sanitize_omitted_components();

    log_unlocked(is_lite
                 ? "ZuCompleluxe Lite v0.9.3 initialized."
                 : "ZuCompleluxe v0.9.3 initialized.");
    emit_folder_inspection_logs_unlocked(true);
    s_ui.ui_dirty = true;
    s_ui.initialized = true;
    pthread_mutex_unlock(&s_lock);
}

bool zc_patcher_app_needs_anim_tick(void) {
    pthread_mutex_lock(&s_lock);
    bool anim = (s_ui.inline_wh_target != 0 ||
                 s_ui.text_edit_target != ZC_TEXT_TARGET_NONE ||
                 s_ui.copy_feedback_timer > 0.0f ||
                 s_ui.repo_ui[0].mode == ZC_REPO_UI_TOKEN_INPUT ||
                 s_ui.repo_ui[1].mode == ZC_REPO_UI_TOKEN_INPUT ||
                 s_ui.scroll_console_to_bottom);
    pthread_mutex_unlock(&s_lock);
    return anim;
}

bool zc_patcher_app_consume_dirty(void) {
    pthread_mutex_lock(&s_lock);
    bool d = s_ui.ui_dirty;
    s_ui.ui_dirty = false;
    pthread_mutex_unlock(&s_lock);
    return d;
}

void zc_patcher_app_set_permissions(bool has_all_files, bool has_install_unknown) {
    pthread_mutex_lock(&s_lock);
    bool gained = (!s_ui.has_all_files_perm && has_all_files);
    s_ui.has_all_files_perm = has_all_files;
    s_ui.has_install_perm = has_install_unknown;
    if (gained) {
        refresh_folder_unlocked();
        if (s_ui.dir_status.valid) {
            pull_sidecars_from_dir_unlocked(s_ui.dir_path);
            sanitize_omitted_components();
        }
    }
    s_ui.ui_dirty = true;
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_set_folder(const char *dir_path) {
    if (!dir_path || !*dir_path) return;
    pthread_mutex_lock(&s_lock);
    snprintf(s_ui.dir_path, sizeof(s_ui.dir_path), "%s", dir_path);
    refresh_folder_unlocked();
    if (s_ui.dir_status.valid) {
#ifdef __ANDROID__
        if (strcmp(s_ui.dir_path, s_ui.config_dir) != 0) {
            char game_ini[640] = {0};
            resolve_conf_inf_path(s_ui.dir_path, false, game_ini, sizeof(game_ini));
            load_config_from_inf_unlocked(game_ini, NULL, 0, false);
        }
#endif
        pull_sidecars_from_dir_unlocked(s_ui.dir_path);
        sanitize_omitted_components();
    }
    save_config_unlocked();
    emit_folder_inspection_logs_unlocked(false);
    s_ui.ui_dirty = true;
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_set_game_running(bool running, int pid) {
    pthread_mutex_lock(&s_lock);
    bool was = s_ui.is_game_running;
    int old_pid = s_ui.game_pid;
    int new_pid = running ? pid : 0;
    s_ui.is_game_running = running;
    s_ui.game_pid = new_pid;
    if (was != running || old_pid != new_pid) {
        s_ui.ui_dirty = true;
    }
    if (was && !running) {
        log_unlocked("[GAME] Active Zuma process ended.");
        s_ui.ui_dirty = true;
    }
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_sync_target_conf(void) {
    pthread_mutex_lock(&s_lock);
    push_sidecars_to_dir_unlocked(s_ui.dir_path, s_ui.comp_checked);
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_mark_pending_auto_repatch(void) {
    pthread_mutex_lock(&s_lock);
    s_ui.pending_auto_repatch = true;
    save_config_unlocked();
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_record_patched_version(const char *ver) {
    pthread_mutex_lock(&s_lock);
    if (ver && ver[0]) {
        snprintf(s_ui.last_patched_version, sizeof(s_ui.last_patched_version), "%s", ver);
    }
    s_ui.pending_auto_repatch = false;
    save_config_unlocked();
    pthread_mutex_unlock(&s_lock);
}

bool zc_patcher_app_consume_auto_repatch(bool force_cli_flag, const char *cur_ver) {
    bool should = false;
    pthread_mutex_lock(&s_lock);
    bool ver_mismatch = (cur_ver && cur_ver[0] && s_ui.last_patched_version[0] &&
                         strcasecmp(s_ui.last_patched_version, cur_ver) != 0);
    if (s_ui.dir_status.valid && s_ui.dir_status.is_patched &&
        (force_cli_flag || s_ui.pending_auto_repatch || ver_mismatch)) {
        should = true;
        char msg[256];
        if (ver_mismatch) {
            snprintf(msg, sizeof(msg),
                     "[AUTO-REPATCH] Updated %s -> %s; re-applying patch to keep game binaries synchronized.",
                     s_ui.last_patched_version, cur_ver);
        } else {
            snprintf(msg, sizeof(msg),
                     "[AUTO-REPATCH] Post-update auto-repatch triggered (%s); re-applying patch.",
                     (cur_ver && cur_ver[0]) ? cur_ver : "latest");
        }
        s_ui.pending_auto_repatch = false;
        save_config_unlocked();
        log_unlocked(msg);
        s_ui.ui_dirty = true;
    } else if (s_ui.pending_auto_repatch) {
        s_ui.pending_auto_repatch = false;
        save_config_unlocked();
    }
    pthread_mutex_unlock(&s_lock);
    return should;
}

void zc_patcher_app_apply_text_edit(int target_id, const char *text) {
    if (!text) return;
    pthread_mutex_lock(&s_lock);
    if (target_id == ZC_TEXT_TARGET_DIR) {
        snprintf(s_ui.dir_path, sizeof(s_ui.dir_path), "%s", text);
        refresh_folder_unlocked();
        if (s_ui.dir_status.valid) {
            pull_sidecars_from_dir_unlocked(s_ui.dir_path);
            sanitize_omitted_components();
        }
        save_config_unlocked();
    } else if (target_id == ZC_TEXT_TARGET_RES_W && !s_ui.full_game_mode) {
        int w = atoi(text);
        if (w < 480) w = 480;
        s_ui.custom_w = w;
        if (s_ui.custom_w == 640 && s_ui.custom_h == 480) s_ui.res_preset = ZC_RES_640x480;
        else if (s_ui.custom_w == 1200 && s_ui.custom_h == 675) s_ui.res_preset = ZC_RES_1200x675;
        else s_ui.res_preset = ZC_RES_CUSTOM;
        sanitize_omitted_components();
        save_config_unlocked();
    } else if (target_id == ZC_TEXT_TARGET_RES_H && !s_ui.full_game_mode) {
        int h = atoi(text);
        if (h < 320) h = 320;
        s_ui.custom_h = h;
        if (s_ui.custom_w == 640 && s_ui.custom_h == 480) s_ui.res_preset = ZC_RES_640x480;
        else if (s_ui.custom_w == 1200 && s_ui.custom_h == 675) s_ui.res_preset = ZC_RES_1200x675;
        else s_ui.res_preset = ZC_RES_CUSTOM;
        sanitize_omitted_components();
        save_config_unlocked();
    } else if (target_id == ZC_TEXT_TARGET_PRESET_NAME && *text) {
        if (s_ui.preset_count < MAX_PRESETS) {
            int p_idx = s_ui.preset_count++;
            zc_preset_t *pr = &s_ui.presets[p_idx];
            snprintf(pr->name, sizeof(pr->name), "%s", text);
            pr->full_game_mode = (!s_ui.is_lite && s_ui.full_game_mode);
            pr->width = s_ui.custom_w;
            pr->height = s_ui.custom_h;
            pr->res_preset = (int)s_ui.res_preset;
            pr->official_spheres = s_ui.official_spheres;
            memcpy(pr->comp_checked, s_ui.comp_checked, sizeof(pr->comp_checked));
            s_ui.selected_preset = p_idx;
            s_ui.active_preset = p_idx;
            save_config_unlocked();
            s_ui.open_modal = ZC_MODAL_PRESETS;
            char msg[128];
            snprintf(msg, sizeof(msg), "[PRESET] Saved preset \"%s\" (%dx%d).", pr->name, pr->width, pr->height);
            log_unlocked(msg);
        }
    } else if (target_id == ZC_TEXT_TARGET_PRESET_RENAME && *text) {
        snprintf(s_ui.preset_draft.name, sizeof(s_ui.preset_draft.name), "%s", text);
        if (s_ui.selected_preset >= 0 && s_ui.selected_preset < s_ui.preset_count) {
            s_ui.preset_dirty = true;
        }
        s_ui.open_modal = ZC_MODAL_PRESETS;
    } else if ((target_id == ZC_TEXT_TARGET_PRESET_W || target_id == ZC_TEXT_TARGET_PRESET_H) && *text) {
        if (!s_ui.preset_draft.full_game_mode) {
            int val = atoi(text);
            if (target_id == ZC_TEXT_TARGET_PRESET_W) {
                if (val < 480) val = 480;
                s_ui.preset_draft.width = val;
            } else {
                if (val < 320) val = 320;
                s_ui.preset_draft.height = val;
            }
            if (s_ui.preset_draft.width == 640 && s_ui.preset_draft.height == 480) s_ui.preset_draft.res_preset = ZC_RES_640x480;
            else if (s_ui.preset_draft.width == 1200 && s_ui.preset_draft.height == 675) s_ui.preset_draft.res_preset = ZC_RES_1200x675;
            else s_ui.preset_draft.res_preset = ZC_RES_CUSTOM;
            if (s_ui.selected_preset >= 0 && s_ui.selected_preset < s_ui.preset_count) {
                s_ui.preset_dirty = true;
            }
        }
        s_ui.open_modal = ZC_MODAL_PRESETS;
    } else if (target_id == ZC_TEXT_TARGET_APP_NAME) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%s", text);
        size_t start = 0;
        while (buf[start] == ' ' || buf[start] == '\t') start++;
        size_t len = strlen(buf + start);
        while (len > 0 && (buf[start + len - 1] == ' ' || buf[start + len - 1] == '\t')) len--;
        if (len > 9 && strcasecmp(buf + start + len - 9, ".appimage") == 0) {
            len -= 9;
            while (len > 0 && (buf[start + len - 1] == ' ' || buf[start + len - 1] == '\t')) len--;
        }
        if (len == 0) {
            snprintf(s_ui.app_name, sizeof(s_ui.app_name), "Zuma Deluxe");
        } else {
            if (len > 48) len = 48;
            memcpy(s_ui.app_name, buf + start, len);
            s_ui.app_name[len] = '\0';
        }
        save_config_unlocked();
        char msg[160];
#ifdef ZC_MOBILE_UI
        snprintf(msg, sizeof(msg), "[SHORTCUT] Home shortcut name set to \"%s\".", s_ui.app_name);
#elif defined(__APPLE__)
        snprintf(msg, sizeof(msg), "[APP] Output macOS app name set to \"%s.app\".", s_ui.app_name);
#else
        snprintf(msg, sizeof(msg), "[APPIMAGE] Output AppImage name set to \"%s.AppImage\".", s_ui.app_name);
#endif
        log_unlocked(msg);
    } else if (target_id == ZC_TEXT_TARGET_GH_TOKEN || target_id == ZC_TEXT_TARGET_GL_TOKEN) {
        int prov = (target_id == ZC_TEXT_TARGET_GL_TOKEN) ? 1 : 0;
        snprintf(s_ui.repo_ui[prov].token_input, sizeof(s_ui.repo_ui[prov].token_input), "%s", text);
        s_ui.caret_anim_t = 0.0f;
        s_ui.ui_dirty = true;
        void (*fn)(int, const char *) = s_ui.cbs.on_repo_token_submitted;
        pthread_mutex_unlock(&s_lock);
        if (fn) fn(prov, text);
        return;
    }
    s_ui.ui_dirty = true;
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_get_app_name(char *out_name, size_t out_sz) {
    if (!out_name || out_sz == 0) return;
    pthread_mutex_lock(&s_lock);
    snprintf(out_name, out_sz, "%s", s_ui.app_name[0] ? s_ui.app_name : "Zuma Deluxe");
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_set_busy(bool busy, const char *status_text) {
    pthread_mutex_lock(&s_lock);
    s_ui.busy = busy;
    if (status_text && *status_text) {
        snprintf(s_ui.status_text, sizeof(s_ui.status_text), "%s", status_text);
        s_ui.status_led = busy ? 2 : s_ui.status_led;
    }
    if (!busy) {
        zc_android_inspect_zuma_dir(s_ui.dir_path, &s_ui.dir_status);
    }
    s_ui.ui_dirty = true;
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_set_status(int led_kind, const char *status_text) {
    pthread_mutex_lock(&s_lock);
    s_ui.status_led = led_kind;
    if (status_text && *status_text) {
        snprintf(s_ui.status_text, sizeof(s_ui.status_text), "%s", status_text);
    }
    zc_android_inspect_zuma_dir(s_ui.dir_path, &s_ui.dir_status);
    s_ui.ui_dirty = true;
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_log(const char *line) {
    pthread_mutex_lock(&s_lock);
    log_unlocked(line);
    s_ui.ui_dirty = true;
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_clear_log(void) {
    pthread_mutex_lock(&s_lock);
    s_ui.log_count = 0;
    s_ui.console_scroll_y = 0.0f;
    s_ui.ui_dirty = true;
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_set_system_dark(bool is_dark) {
    pthread_mutex_lock(&s_lock);
    bool changed = (s_ui.system_dark != is_dark);
    s_ui.system_dark = is_dark;
    sync_resolved_theme_unlocked();
    if (changed) s_ui.ui_dirty = true;
    pthread_mutex_unlock(&s_lock);
}

int zc_patcher_app_get_auto_update_mode(void) {
    pthread_mutex_lock(&s_lock);
    int m = s_ui.auto_update_mode;
    pthread_mutex_unlock(&s_lock);
    return m;
}

bool zc_patcher_app_get_minimize_on_launch(void) {
    pthread_mutex_lock(&s_lock);
    bool v = s_ui.pref_minimize_on_launch;
    pthread_mutex_unlock(&s_lock);
    return v;
}

bool zc_patcher_app_is_sound_muted(void) {
    pthread_mutex_lock(&s_lock);
    bool muted = (s_ui.warn_session[ZC_SAFE_SOUND_ALERTS] || s_ui.warn_perm[ZC_SAFE_SOUND_ALERTS]);
    pthread_mutex_unlock(&s_lock);
    return muted;
}

bool zc_patcher_app_consume_pending_beep(bool *out_is_warn) {
    pthread_mutex_lock(&s_lock);
    bool had = s_ui.pending_beep;
    if (had) {
        if (out_is_warn) *out_is_warn = s_ui.pending_beep_warn;
        s_ui.pending_beep = false;
    }
    pthread_mutex_unlock(&s_lock);
    return had;
}

void zc_patcher_app_set_repo_session(int provider, bool connected, bool busy,
                                      bool repo_checked, bool repo_ok,
                                      const char *username, const char *status_line,
                                      const char *detail_line) {
    if (provider < 0 || provider > 1) return;
    pthread_mutex_lock(&s_lock);
    s_ui.repo_ui[provider].connected = connected;
    s_ui.repo_ui[provider].busy = busy;
    s_ui.repo_ui[provider].repo_checked = repo_checked;
    s_ui.repo_ui[provider].repo_ok = repo_ok;
    snprintf(s_ui.repo_ui[provider].username, sizeof(s_ui.repo_ui[provider].username),
             "%s", username ? username : "");
    snprintf(s_ui.repo_ui[provider].status_line, sizeof(s_ui.repo_ui[provider].status_line),
             "%s", status_line ? status_line : (connected ? "Connected" : "Not connected"));
    snprintf(s_ui.repo_ui[provider].detail_line, sizeof(s_ui.repo_ui[provider].detail_line),
             "%s", detail_line ? detail_line : "");
    if (busy) {
        s_ui.repo_ui[provider].mode = ZC_REPO_UI_BUSY;
    } else if (connected) {
        s_ui.repo_ui[provider].mode = ZC_REPO_UI_CONNECTED;
        s_ui.repo_ui[provider].user_code[0] = '\0';
        s_ui.repo_ui[provider].verification_uri[0] = '\0';
        memset(s_ui.repo_ui[provider].token_input, 0, sizeof(s_ui.repo_ui[provider].token_input));
    } else {
        s_ui.repo_ui[provider].mode = ZC_REPO_UI_TOKEN_INPUT;
    }
    s_ui.ui_dirty = true;
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_set_repo_flow_state(int provider, int mode,
                                        const char *user_code,
                                        const char *verification_uri) {
    if (provider < 0 || provider > 1) return;
    int eff_mode = (mode == ZC_REPO_UI_IDLE || mode == ZC_REPO_UI_DEVICE_WAIT)
        ? ZC_REPO_UI_TOKEN_INPUT
        : mode;
    pthread_mutex_lock(&s_lock);
    s_ui.repo_ui[provider].mode = eff_mode;
    if (eff_mode != ZC_REPO_UI_BUSY) {
        s_ui.repo_ui[provider].busy = false;
    } else {
        s_ui.repo_ui[provider].busy = true;
    }
    if (user_code) {
        snprintf(s_ui.repo_ui[provider].user_code, sizeof(s_ui.repo_ui[provider].user_code), "%s", user_code);
    } else if (eff_mode != ZC_REPO_UI_DEVICE_WAIT) {
        s_ui.repo_ui[provider].user_code[0] = '\0';
    }
    if (verification_uri) {
        snprintf(s_ui.repo_ui[provider].verification_uri,
                 sizeof(s_ui.repo_ui[provider].verification_uri), "%s", verification_uri);
    } else if (eff_mode == ZC_REPO_UI_TOKEN_INPUT || eff_mode == ZC_REPO_UI_CONNECTED) {
        s_ui.repo_ui[provider].verification_uri[0] = '\0';
    }
    if (mode == ZC_REPO_UI_IDLE || mode == ZC_REPO_UI_CONNECTED) {
        memset(s_ui.repo_ui[provider].token_input, 0, sizeof(s_ui.repo_ui[provider].token_input));
    }
    if (eff_mode == ZC_REPO_UI_TOKEN_INPUT) {
        s_ui.caret_anim_t = 0.0f;
    }
    s_ui.ui_dirty = true;
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_repo_paste_token(int provider, const char *text) {
    if (provider < 0 || provider > 1 || !text) return;
    char clean[512];
    snprintf(clean, sizeof(clean), "%s", text);
    char *start = clean;
    while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') start++;
    size_t slen = strlen(start);
    while (slen > 0 && (start[slen - 1] == ' ' || start[slen - 1] == '\t' ||
                        start[slen - 1] == '\r' || start[slen - 1] == '\n')) {
        start[--slen] = '\0';
    }
    if (!start[0]) return;
    pthread_mutex_lock(&s_lock);
    char *dst = s_ui.repo_ui[provider].token_input;
    size_t cur = strlen(dst);
    for (const char *p = start; *p && cur + 1 < sizeof(s_ui.repo_ui[provider].token_input); ++p) {
        unsigned char ch = (unsigned char)*p;
        if (ch >= 32 && ch != 127) {
            dst[cur++] = (char)ch;
        }
    }
    dst[cur] = '\0';
    s_ui.caret_anim_t = 0.0f;
    pthread_mutex_unlock(&s_lock);
    memset(clean, 0, sizeof(clean));
}

void zc_patcher_app_set_update_state(int state, int provider, bool auth_required,
                                      const char *latest_tag, const char *title,
                                      const char *notes, const char *html_url,
                                      const char *download_url, const char *asset_name,
                                      const char *status_msg, int progress_pct, bool open_modal) {
    pthread_mutex_lock(&s_lock);
    s_ui.upd_state = state;
    s_ui.upd_provider = provider;
    s_ui.upd_auth_required = auth_required;
    if (latest_tag)   snprintf(s_ui.upd_tag, sizeof(s_ui.upd_tag), "%s", latest_tag);
    if (title)        snprintf(s_ui.upd_title, sizeof(s_ui.upd_title), "%s", title);
    if (notes)        snprintf(s_ui.upd_notes, sizeof(s_ui.upd_notes), "%s", notes);
    if (html_url && html_url[0]) snprintf(s_ui.upd_html_url, sizeof(s_ui.upd_html_url), "%s", html_url);
    if (download_url) snprintf(s_ui.upd_dl_url, sizeof(s_ui.upd_dl_url), "%s", download_url);
    if (asset_name)   snprintf(s_ui.upd_asset_name, sizeof(s_ui.upd_asset_name), "%s", asset_name);
    if (status_msg)   snprintf(s_ui.upd_status_msg, sizeof(s_ui.upd_status_msg), "%s", status_msg);
    s_ui.upd_progress_pct = progress_pct;
    if (open_modal) {
        s_ui.open_menu = ZC_OPEN_MENU_NONE;
        s_ui.open_dropdown = ZC_DROPDOWN_NONE;
        s_ui.open_modal = ZC_MODAL_UPDATES;
        s_ui.modal_scroll_y = 0.0f;
    }
    s_ui.ui_dirty = true;
    pthread_mutex_unlock(&s_lock);
}

static int count_available_comps_unlocked(void) {
    int n = 0;
    for (int i = 0; i < ZC_COMP_COUNT; ++i) {
        if (!is_comp_omitted(i)) n++;
    }
    return n;
}

static int count_checked_comps_unlocked(const bool comp[ZC_COMP_COUNT]) {
    int n = 0;
    for (int i = 0; i < ZC_COMP_COUNT; ++i) {
        if (!is_comp_omitted(i) && comp[i]) n++;
    }
    return n;
}

static int find_preset_by_name_ci_unlocked(const char *name, int ignore_idx) {
    if (!name || !name[0]) return -1;
    for (int i = 0; i < s_ui.preset_count; ++i) {
        if (i == ignore_idx) continue;
        if (strcasecmp(s_ui.presets[i].name, name) == 0) return i;
    }
    return -1;
}

static void load_preset_draft_from_selection_unlocked(void) {
    if (s_ui.selected_preset >= 0 && s_ui.selected_preset < s_ui.preset_count) {
        s_ui.preset_draft = s_ui.presets[s_ui.selected_preset];
    } else {
        memset(&s_ui.preset_draft, 0, sizeof(s_ui.preset_draft));
        s_ui.preset_draft.full_game_mode = (!s_ui.is_lite && s_ui.full_game_mode);
        s_ui.preset_draft.width = s_ui.custom_w >= 480 ? s_ui.custom_w : 640;
        s_ui.preset_draft.height = s_ui.custom_h >= 320 ? s_ui.custom_h : 480;
        s_ui.preset_draft.res_preset = (int)s_ui.res_preset;
        s_ui.preset_draft.official_spheres = s_ui.official_spheres;
        memcpy(s_ui.preset_draft.comp_checked, s_ui.comp_checked, sizeof(s_ui.preset_draft.comp_checked));
    }
    s_ui.preset_dirty = false;
}

static void open_preferences_modal_unlocked(void) {
    s_ui.open_menu = ZC_OPEN_MENU_NONE;
    s_ui.open_dropdown = ZC_DROPDOWN_NONE;
    s_ui.pref_temp_theme = s_ui.theme_pref;
    s_ui.pref_temp_remember = s_ui.pref_remember_config;
    s_ui.pref_temp_autoscroll = s_ui.pref_auto_scroll;
    s_ui.pref_temp_min_launch = s_ui.pref_minimize_on_launch;
    s_ui.pref_temp_auto_apply = s_ui.pref_auto_apply_preset;
    s_ui.pref_temp_upd_mode = s_ui.auto_update_mode;
    for (int i = 0; i < ZC_SAFEGUARD_COUNT; ++i) {
        s_ui.pref_temp_warn_sess[i] = s_ui.warn_session[i];
        s_ui.pref_temp_warn_perm[i] = s_ui.warn_perm[i];
    }
    s_ui.pref_sel_safeguard = 0;
    s_ui.pref_open_combo = 0;
    s_ui.open_modal = ZC_MODAL_PREFERENCES;
    s_ui.modal_scroll_y = 0.0f;
}

static bool zc_safeguard_is_muted_unlocked(int idx) {
    if (idx < 0 || idx >= ZC_SAFEGUARD_COUNT) return false;
    return (s_ui.warn_session[idx] || s_ui.warn_perm[idx]);
}

static void zc_safeguard_mute_unlocked(int idx, bool mute_session, bool mute_perm) {
    if (idx < 0 || idx >= ZC_SAFEGUARD_COUNT) return;
    if (mute_perm) {
        s_ui.warn_perm[idx] = true;
        s_ui.warn_session[idx] = true;
        if (idx == ZC_SAFE_RESTORE_ORIG) s_ui.pref_confirm_restore = false;
        save_config_unlocked();
    } else if (mute_session) {
        s_ui.warn_session[idx] = true;
        if (idx == ZC_SAFE_RESTORE_ORIG) s_ui.pref_confirm_restore = false;
    }
}

static void request_beep_unlocked(bool is_warn) {
    if (!zc_safeguard_is_muted_unlocked(ZC_SAFE_SOUND_ALERTS)) {
        s_ui.pending_beep = true;
        s_ui.pending_beep_warn = is_warn;
    }
}

static void open_safeguard_modal_unlocked(int safe_id, int flow, const char *title,
                                        const char *header, const char *body,
                                        const char *ok_lbl, const char *cancel_lbl,
                                        float ok_w, float cancel_w) {
    s_ui.safe_id = safe_id;
    s_ui.safe_flow = flow;
    snprintf(s_ui.safe_title, sizeof(s_ui.safe_title), "%s", title ? title : "Notice");
    snprintf(s_ui.safe_header, sizeof(s_ui.safe_header), "%s", header ? header : "");
    snprintf(s_ui.safe_body, sizeof(s_ui.safe_body), "%s", body ? body : "");
    snprintf(s_ui.safe_ok_lbl, sizeof(s_ui.safe_ok_lbl), "%s", (ok_lbl && ok_lbl[0]) ? ok_lbl : "OK");
    snprintf(s_ui.safe_cancel_lbl, sizeof(s_ui.safe_cancel_lbl), "%s", (cancel_lbl && cancel_lbl[0]) ? cancel_lbl : "Cancel");
    s_ui.safe_ok_w = (ok_w > 0.0f) ? ok_w : 92.0f;
    s_ui.safe_cancel_w = (cancel_w > 0.0f) ? cancel_w : 92.0f;
    s_ui.safe_chk_session = false;
    s_ui.safe_chk_perm = false;
    request_beep_unlocked(true);
    s_ui.open_menu = ZC_OPEN_MENU_NONE;
    s_ui.open_dropdown = ZC_DROPDOWN_NONE;
    s_ui.open_modal = ZC_MODAL_SAFEGUARD;
    s_ui.modal_scroll_y = 0.0f;
}

static void emit_safeguard_action(zc_pending_action_t *out_act, int *out_direct_act, zc_act_kind_t k) {
    if (out_act) out_act->kind = k;
    if (out_direct_act) *out_direct_act = (int)k;
}

static void advance_patch_pipeline_unlocked(int from_step, zc_pending_action_t *out_act, int *out_direct_act) {
    if (!s_ui.dir_status.valid) {
        log_unlocked("[ERROR] Cannot patch: Invalid Zuma Deluxe directory.");
        return;
    }
    if (from_step <= 0 && s_ui.is_game_running && !zc_safeguard_is_muted_unlocked(ZC_SAFE_ACTIVE_GAME)) {
        const char *exe_name = s_ui.dir_status.exe_name[0] ? s_ui.dir_status.exe_name : "Zuma.exe";
        char warn_body[512];
        snprintf(warn_body, sizeof(warn_body),
                 "%s (PID %d) is currently running.\n\n"
                 "Patching while the game is active will fail due to locked files. "
                 "Do you want to terminate %s and continue patching anyway?",
                 exe_name, s_ui.game_pid, exe_name);
        open_safeguard_modal_unlocked(ZC_SAFE_ACTIVE_GAME, 1,
                                    "Active Game Process", "Zuma Deluxe Is Still Running",
                                    warn_body, "Patch Anyway", "Go Back", 126.0f, 96.0f);
        return;
    }
    if (from_step <= 1 && !s_ui.full_game_mode) {
        bool has_unchecked_blue = false;
        bool has_orphan_dependent = false;
        char orphan_reason[512] = {0};
        for (int i = 0; i < ZC_COMP_COUNT; ++i) {
            if (is_comp_omitted(i)) continue;
            if (g_comp_metas[i].type == ZC_COMP_TYPE_CORE) {
                if (!s_ui.comp_checked[i]) has_unchecked_blue = true;
            } else if (g_comp_metas[i].type == ZC_COMP_TYPE_DEPENDENT_CRITICAL) {
                int p = g_comp_metas[i].parent_idx;
                if (p >= 0 && p < ZC_COMP_COUNT && s_ui.comp_checked[p] && !s_ui.comp_checked[i]) {
                    has_orphan_dependent = true;
                    if (!orphan_reason[0]) {
                        snprintf(orphan_reason, sizeof(orphan_reason),
                                 "'%s' is unchecked while parent '%s' is enabled",
                                 g_comp_metas[i].name, g_comp_metas[p].name);
                    }
                }
            }
        }
        if ((has_unchecked_blue || has_orphan_dependent) && !zc_safeguard_is_muted_unlocked(ZC_SAFE_COMP_CONFLICT)) {
            char warn_msg[1024];
            if (has_unchecked_blue && has_orphan_dependent) {
                snprintf(warn_msg, sizeof(warn_msg),
                         "Core module zumadllchecker.dll is unchecked, AND required child asset(s) are missing while their parent DLL is enabled (%s).\n\nRunning Zuma.exe without these components will cause startup or runtime crashes. Do you want to proceed anyway?",
                         orphan_reason);
            } else if (has_unchecked_blue) {
                snprintf(warn_msg, sizeof(warn_msg),
                         "Core module zumadllchecker.dll is unchecked.\n\nRunning Zuma.exe without this essential guard will cause startup failures. Do you want to proceed anyway?");
            } else {
                snprintf(warn_msg, sizeof(warn_msg),
                         "Dependent component conflict detected: %s.\n\nRunning a sidecar module without its required assets or configuration files will cause runtime errors or crashes. Do you want to proceed anyway?",
                         orphan_reason);
            }
            open_safeguard_modal_unlocked(ZC_SAFE_COMP_CONFLICT, 2,
                                        "Component Conflict Warning", "Component Prerequisite Warning",
                                        warn_msg, "OK", "Cancel", 92.0f, 92.0f);
            return;
        }
    }
    if (from_step <= 2 && !s_ui.full_game_mode) {
        int tw = 640, th = 480;
        if (s_ui.res_preset == ZC_RES_1200x675) { tw = 1200; th = 675; }
        else if (s_ui.res_preset == ZC_RES_CUSTOM) { tw = s_ui.custom_w; th = s_ui.custom_h; }
        if (tw == 640 && th == 480 && !zc_safeguard_is_muted_unlocked(ZC_SAFE_LOWRES_OMIT)) {
            open_safeguard_modal_unlocked(ZC_SAFE_LOWRES_OMIT, 3,
                                        "640x480 Resolution Notice",
                                        "Custom-Resolution Assets Omitted at 640x480",
                                        "In 640x480 mode, 70 custom-resolution UI assets (imagescustomres/) are automatically omitted. Continue patching at 640x480?",
                                        "OK", "Cancel", 92.0f, 92.0f);
            return;
        }
    }
    s_ui.open_modal = ZC_MODAL_NONE;
    emit_safeguard_action(out_act, out_direct_act, ZC_ACT_PATCH);
}

static void advance_restore_pipeline_unlocked(int from_step, zc_pending_action_t *out_act, int *out_direct_act) {
    if (!s_ui.dir_status.valid) {
        log_unlocked("[ERROR] Cannot restore: Invalid Zuma Deluxe directory.");
        return;
    }
    if (from_step <= 0 && s_ui.is_game_running && !zc_safeguard_is_muted_unlocked(ZC_SAFE_ACTIVE_GAME)) {
        const char *exe_name = s_ui.dir_status.exe_name[0] ? s_ui.dir_status.exe_name : "Zuma.exe";
        char warn_body[512];
        snprintf(warn_body, sizeof(warn_body),
                 "%s (PID %d) is currently running.\n\n"
                 "Restoring original files while the game is active will fail due to locked files. "
                 "Do you want to terminate %s and continue restoring anyway?",
                 exe_name, s_ui.game_pid, exe_name);
        open_safeguard_modal_unlocked(ZC_SAFE_ACTIVE_GAME, 4,
                                    "Active Game Process", "Zuma Deluxe Is Still Running",
                                    warn_body, "Restore Anyway", "Go Back", 136.0f, 96.0f);
        return;
    }
    if (from_step <= 1 && !zc_safeguard_is_muted_unlocked(ZC_SAFE_RESTORE_ORIG)) {
        open_safeguard_modal_unlocked(ZC_SAFE_RESTORE_ORIG, 5,
                                    "Restore Original Files", "Restore Original Zuma Deluxe?",
                                    "This will remove all patch files and restore your original Zuma Deluxe executable and game files. Continue?",
                                    "OK", "Cancel", 92.0f, 92.0f);
        return;
    }
    s_ui.open_modal = ZC_MODAL_NONE;
    emit_safeguard_action(out_act, out_direct_act, ZC_ACT_RESTORE);
}

static void perform_delete_selected_preset_unlocked(void) {
    if (s_ui.selected_preset < 0 || s_ui.selected_preset >= s_ui.preset_count) return;
    int p = s_ui.selected_preset;
    char old_name[64];
    snprintf(old_name, sizeof(old_name), "%s", s_ui.presets[p].name);
    for (int k = p; k + 1 < s_ui.preset_count; ++k) {
        s_ui.presets[k] = s_ui.presets[k + 1];
    }
    s_ui.preset_count--;
    if (s_ui.active_preset == p) s_ui.active_preset = -1;
    else if (s_ui.active_preset > p) s_ui.active_preset--;
    if (s_ui.selected_preset >= s_ui.preset_count) s_ui.selected_preset = s_ui.preset_count - 1;
    save_config_unlocked();
    load_preset_draft_from_selection_unlocked();
    snprintf(s_ui.preset_footer_note, sizeof(s_ui.preset_footer_note),
             "Deleted preset \"%s\"", old_name);
    char msg[128];
    snprintf(msg, sizeof(msg), "[PRESET] Deleted preset \"%s\".", old_name);
    log_unlocked(msg);
}

static void open_presets_modal_unlocked(void) {
    s_ui.open_menu = ZC_OPEN_MENU_NONE;
    s_ui.open_dropdown = ZC_DROPDOWN_NONE;
    if (s_ui.preset_count > 0 && (s_ui.selected_preset < 0 || s_ui.selected_preset >= s_ui.preset_count)) {
        s_ui.selected_preset = (s_ui.active_preset >= 0 && s_ui.active_preset < s_ui.preset_count)
            ? s_ui.active_preset : 0;
    } else if (s_ui.preset_count == 0) {
        s_ui.selected_preset = -1;
    }
    load_preset_draft_from_selection_unlocked();
    s_ui.preset_footer_note[0] = '\0';
    s_ui.open_modal = ZC_MODAL_PRESETS;
    s_ui.modal_scroll_y = 0.0f;
}

static bool commit_preset_draft_to_selected_unlocked(void) {
    int sel = s_ui.selected_preset;
    if (sel < 0 || sel >= s_ui.preset_count) return false;
    char req_name[64] = {0};
    snprintf(req_name, sizeof(req_name), "%s", s_ui.preset_draft.name);
    if (!req_name[0]) {
        snprintf(s_ui.preset_footer_note, sizeof(s_ui.preset_footer_note),
                 "Preset name cannot be empty.");
        return false;
    }
    if (find_preset_by_name_ci_unlocked(req_name, sel) >= 0) {
        snprintf(s_ui.preset_footer_note, sizeof(s_ui.preset_footer_note),
                 "A preset named \"%s\" already exists.", req_name);
        return false;
    }
    s_ui.presets[sel] = s_ui.preset_draft;
    save_config_unlocked();
    s_ui.preset_dirty = false;
    snprintf(s_ui.preset_footer_note, sizeof(s_ui.preset_footer_note),
             "Saved changes to \"%s\"", s_ui.presets[sel].name);
    return true;
}

bool zc_patcher_app_on_shortcut(int shortcut_id) {
    zc_patcher_host_cbs_t cbs_copy;
    int act_kind = 0;
    bool handled = true;
    pthread_mutex_lock(&s_lock);
    cbs_copy = s_ui.cbs;
    switch (shortcut_id) {
        case 1: /* Ctrl+O */
            s_ui.open_menu = ZC_OPEN_MENU_NONE;
            s_ui.open_modal = ZC_MODAL_NONE;
            act_kind = ZC_ACT_BROWSE;
            break;
        case 2: /* Ctrl+P */
            if (!s_ui.busy) {
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                advance_patch_pipeline_unlocked(0, NULL, &act_kind);
            }
            break;
        case 3: /* Ctrl+R */
            if (!s_ui.busy) {
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                advance_restore_pipeline_unlocked(0, NULL, &act_kind);
            }
            break;
        case 4: /* Ctrl+L */
            s_ui.open_menu = ZC_OPEN_MENU_NONE;
            s_ui.open_modal = ZC_MODAL_NONE;
            act_kind = ZC_ACT_LAUNCH;
            break;
        case 5: /* Ctrl+T */
            s_ui.theme_pref = (s_ui.theme == ZC_THEME_DARK) ? ZC_THEME_PREF_LIGHT : ZC_THEME_PREF_DARK;
            sync_resolved_theme_unlocked();
            save_config_unlocked();
            break;
        case 6: /* Ctrl+, */
            open_preferences_modal_unlocked();
            break;
        case 7: /* Ctrl+Shift+P */
            open_presets_modal_unlocked();
            break;
        case 8: /* Ctrl+H */
            s_ui.open_menu = ZC_OPEN_MENU_NONE;
            s_ui.open_modal = ZC_MODAL_SHORTCUTS;
            s_ui.modal_scroll_y = 0.0f;
            break;
        default:
            handled = false;
            break;
    }
    pthread_mutex_unlock(&s_lock);
    if (act_kind == ZC_ACT_BROWSE && cbs_copy.on_browse_folder) cbs_copy.on_browse_folder();
    else if (act_kind == ZC_ACT_PATCH && cbs_copy.on_start_patch) cbs_copy.on_start_patch();
    else if (act_kind == ZC_ACT_RESTORE && cbs_copy.on_start_restore) cbs_copy.on_start_restore();
    else if (act_kind == ZC_ACT_LAUNCH && cbs_copy.on_launch_game) cbs_copy.on_launch_game();
    return handled;
}

bool zc_patcher_app_is_full_game_mode(void) {
    pthread_mutex_lock(&s_lock);
    bool fg = s_ui.full_game_mode;
    pthread_mutex_unlock(&s_lock);
    return fg;
}

void zc_patcher_app_get_patch_params(
    char *out_dir, size_t dir_sz,
    bool *out_is_lite,
    bool *out_full_game_mode,
    bool *out_official_spheres,
    int  *out_w,
    int  *out_h,
    bool out_comp_checked[ZC_COMP_COUNT]
) {
    pthread_mutex_lock(&s_lock);
    if (out_dir && dir_sz > 0) snprintf(out_dir, dir_sz, "%s", s_ui.dir_path);
    if (out_is_lite) *out_is_lite = s_ui.is_lite;
    if (out_full_game_mode) *out_full_game_mode = s_ui.full_game_mode;
    if (out_official_spheres) *out_official_spheres = s_ui.official_spheres;
    if (out_w) *out_w = s_ui.custom_w;
    if (out_h) *out_h = s_ui.custom_h;
    if (out_comp_checked) memcpy(out_comp_checked, s_ui.comp_checked, sizeof(s_ui.comp_checked));
    pthread_mutex_unlock(&s_lock);
}

static bool pt_in_elem(Clay_ElementId id, float x, float y) {
    Clay_ElementData ed = Clay_GetElementData(id);
    if (!ed.found) return false;
    Clay_BoundingBox b = ed.boundingBox;
    return (x >= b.x && x <= b.x + b.width && y >= b.y && y <= b.y + b.height);
}

static bool pt_in_box(Clay_BoundingBox b, float x, float y) {
    return (b.width > 0.0f && b.height > 0.0f &&
            x >= b.x && x <= b.x + b.width && y >= b.y && y <= b.y + b.height);
}

static void clamp_scrolls_unlocked(void) {
    float max_c = s_ui.comp_content_h - s_ui.comp_view_h;
    if (max_c < 0.0f) max_c = 0.0f;
    if (s_ui.comp_scroll_y < 0.0f) s_ui.comp_scroll_y = 0.0f;
    if (s_ui.comp_scroll_y > max_c) s_ui.comp_scroll_y = max_c;

    float max_l = s_ui.console_content_h - s_ui.console_view_h;
    if (max_l < 0.0f) max_l = 0.0f;
    if (s_ui.scroll_console_to_bottom) {
        s_ui.console_scroll_y = max_l;
        s_ui.scroll_console_to_bottom = false;
    }
    if (s_ui.console_scroll_y < 0.0f) s_ui.console_scroll_y = 0.0f;
    if (s_ui.console_scroll_y > max_l) s_ui.console_scroll_y = max_l;

    if (s_ui.console_max_scroll_x < 0.0f) s_ui.console_max_scroll_x = 0.0f;
    if (s_ui.console_scroll_x < 0.0f) s_ui.console_scroll_x = 0.0f;
    if (s_ui.console_scroll_x > s_ui.console_max_scroll_x) s_ui.console_scroll_x = s_ui.console_max_scroll_x;

    float max_r = s_ui.root_content_h - s_ui.root_view_h;
    if (max_r < 0.0f) max_r = 0.0f;
    if (s_ui.root_scroll_y < 0.0f) s_ui.root_scroll_y = 0.0f;
    if (s_ui.root_scroll_y > max_r) s_ui.root_scroll_y = max_r;

    float max_m = s_ui.modal_content_h - s_ui.modal_view_h;
    if (max_m < 0.0f) max_m = 0.0f;
    if (s_ui.modal_scroll_y < 0.0f) s_ui.modal_scroll_y = 0.0f;
    if (s_ui.modal_scroll_y > max_m) s_ui.modal_scroll_y = max_m;
}

static void sanitize_inline_appname_unlocked(const char *raw) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%s", raw ? raw : "");
    size_t start = 0;
    while (buf[start] == ' ' || buf[start] == '\t') start++;
    size_t len = strlen(buf + start);
    while (len > 0 && (buf[start + len - 1] == ' ' || buf[start + len - 1] == '\t')) len--;
    if (len > 9 && strcasecmp(buf + start + len - 9, ".appimage") == 0) {
        len -= 9;
        while (len > 0 && (buf[start + len - 1] == ' ' || buf[start + len - 1] == '\t')) len--;
    }
    if (len == 0) {
        snprintf(s_ui.app_name, sizeof(s_ui.app_name), "Zuma Deluxe");
    } else {
        if (len > 48) len = 48;
        memcpy(s_ui.app_name, buf + start, len);
        s_ui.app_name[len] = '\0';
    }
    save_config_unlocked();
}

static void commit_inline_wh_unlocked(bool apply_val) {
    int tgt = s_ui.inline_wh_target;
    s_ui.inline_wh_target = 0;
    if (!apply_val || tgt == 0) return;

    if (tgt == 3) {
        sanitize_inline_appname_unlocked(s_ui.inline_wh_buf);
#ifndef ZC_MOBILE_UI
        char msg[160];
#if defined(__APPLE__)
        snprintf(msg, sizeof(msg), "[APP] Output macOS app name set to \"%s.app\".", s_ui.app_name);
#else
        snprintf(msg, sizeof(msg), "[APPIMAGE] Output AppImage name set to \"%s.AppImage\".", s_ui.app_name);
#endif
        log_unlocked(msg);
#endif
        return;
    }

    if (s_ui.full_game_mode) return;
    int val = atoi(s_ui.inline_wh_buf);
    if (tgt == 1) {
        if (val < 480) val = 480;
        s_ui.custom_w = val;
    } else if (tgt == 2) {
        if (val < 320) val = 320;
        s_ui.custom_h = val;
    }
    if (s_ui.custom_w == 640 && s_ui.custom_h == 480) s_ui.res_preset = ZC_RES_640x480;
    else if (s_ui.custom_w == 1200 && s_ui.custom_h == 675) s_ui.res_preset = ZC_RES_1200x675;
    else s_ui.res_preset = ZC_RES_CUSTOM;
    sanitize_omitted_components();
    save_config_unlocked();
}

void zc_patcher_app_on_mouse_move(float px_x, float px_y) {
    float sc = zc_clay_gles_ui_scale();
    if (sc <= 0.1f) sc = 1.0f;
    float lx = px_x / sc;
    float ly = px_y / sc;

    pthread_mutex_lock(&s_lock);
    bool moved = (!s_ui.has_hover || fabsf(s_ui.hover_lx - lx) > 0.25f || fabsf(s_ui.hover_ly - ly) > 0.25f);
    if (moved) s_ui.ui_dirty = true;
    s_ui.hover_lx = lx;
    s_ui.hover_ly = ly;
    s_ui.has_hover = true;
    Clay_SetPointerState((Clay_Vector2){ lx, ly }, s_ui.pointer_down);

    if (s_ui.open_menu != ZC_OPEN_MENU_NONE) {
        zc_open_menu_t prev_m = s_ui.open_menu;
        if (pt_in_elem(CLAY_ID("ZCMenuBtnFile"), lx, ly))          s_ui.open_menu = ZC_OPEN_MENU_FILE;
        else if (pt_in_elem(CLAY_ID("ZCMenuBtnView"), lx, ly))     s_ui.open_menu = ZC_OPEN_MENU_VIEW;
        else if (pt_in_elem(CLAY_ID("ZCMenuBtnSettings"), lx, ly)) s_ui.open_menu = ZC_OPEN_MENU_SETTINGS;
        else if (pt_in_elem(CLAY_ID("ZCMenuBtnHelp"), lx, ly))     s_ui.open_menu = ZC_OPEN_MENU_HELP;
        if (s_ui.open_menu != prev_m) {
            s_ui.show_view_theme_sub = false;
            s_ui.show_help_autoupd_sub = false;
        }
        if (s_ui.open_menu == ZC_OPEN_MENU_VIEW) {
            if (pt_in_elem(CLAY_ID("ZCMViewTheme"), lx, ly) ||
                (s_ui.show_view_theme_sub && pt_in_elem(CLAY_ID("ZCSubMenuPopup"), lx, ly))) {
                s_ui.show_view_theme_sub = true;
            } else if (pt_in_elem(CLAY_ID("ZCMenuPopup"), lx, ly)) {
                s_ui.show_view_theme_sub = false;
            }
        } else if (s_ui.open_menu == ZC_OPEN_MENU_HELP) {
            if (pt_in_elem(CLAY_ID("ZCMHelpAutoUpd"), lx, ly) ||
                (s_ui.show_help_autoupd_sub && pt_in_elem(CLAY_ID("ZCSubMenuPopup"), lx, ly))) {
                s_ui.show_help_autoupd_sub = true;
            } else if (pt_in_elem(CLAY_ID("ZCMenuPopup"), lx, ly)) {
                s_ui.show_help_autoupd_sub = false;
            }
        }
    }

#ifndef ZC_MOBILE_UI
    int new_hov = -1;
    if (s_ui.open_modal == ZC_MODAL_NONE &&
        s_ui.open_menu == ZC_OPEN_MENU_NONE &&
        s_ui.open_dropdown == ZC_DROPDOWN_NONE) {
        Clay_ElementData cbox = Clay_GetElementData(CLAY_ID("ZCCompBox"));
        if (cbox.found && pt_in_box(cbox.boundingBox, lx, ly)) {
            for (int i = 0; i < ZC_COMP_COUNT; ++i) {
                if (pt_in_elem(CLAY_IDI("ZCCompItem", i), lx, ly)) {
                    new_hov = i;
                    break;
                }
            }
        }
    }
    s_ui.hovered_comp_idx = new_hov;
#endif
    pthread_mutex_unlock(&s_lock);
}

int zc_patcher_app_get_cursor_type(void) {
    int kind = 0;
    pthread_mutex_lock(&s_lock);
    if (!s_ui.has_hover) {
        pthread_mutex_unlock(&s_lock);
        return 0;
    }
    float x = s_ui.hover_lx;
    float y = s_ui.hover_ly;

    if (s_ui.open_modal != ZC_MODAL_NONE) {
        if (pt_in_elem(CLAY_ID("ZCModalClose"), x, y) ||
            pt_in_elem(CLAY_ID("ZCAboutUpdBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCAboutCoffeeBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCAboutGhBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCAboutGlBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCAboutDevGh"), x, y) ||
            pt_in_elem(CLAY_ID("ZCAboutDevGl"), x, y) ||
            pt_in_elem(CLAY_ID("ZCUpdDlBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCUpdCheckBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCUpdRelBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCUpdConnGLBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCUpdConnGHBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCRepoPriBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCRepoSecBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCRepoCloseBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCRepoDiscBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCRepoTokenPaste"), x, y) ||
            pt_in_elem(CLAY_ID("ZCCoffeeOpenBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCRestNoAsk"), x, y) ||
            pt_in_elem(CLAY_ID("ZCRestConfirmBtn"), x, y) ||
            (!s_ui.safe_chk_perm && pt_in_elem(CLAY_ID("ZCSafeChkSess"), x, y)) ||
            pt_in_elem(CLAY_ID("ZCSafeChkPerm"), x, y) ||
            pt_in_elem(CLAY_ID("ZCSafeBtnOk"), x, y) ||
            pt_in_elem(CLAY_ID("ZCSafeBtnCancel"), x, y) ||
            pt_in_elem(CLAY_ID("ZCTextEditOk"), x, y) ||
            pt_in_elem(CLAY_ID("ZCTextEditClr"), x, y) ||
            pt_in_elem(CLAY_ID("ZCTextEditCancel"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefComboTheme"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefComboUpd"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefComboSafe"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefThemeOpt0"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefThemeOpt1"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefThemeOpt2"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefUpdOpt0"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefUpdOpt1"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefUpdOpt2"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefRemember"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefAutoScroll"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefMinLaunch"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefAutoPreset"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefBtnChangeZuma"), x, y) ||
            (s_ui.open_modal == ZC_MODAL_PREFERENCES &&
             !s_ui.pref_temp_warn_perm[(s_ui.pref_sel_safeguard >= 0 && s_ui.pref_sel_safeguard < ZC_SAFEGUARD_COUNT) ? s_ui.pref_sel_safeguard : 0] &&
             pt_in_elem(CLAY_ID("ZCPrefSafeChkSess"), x, y)) ||
            pt_in_elem(CLAY_ID("ZCPrefSafeChkPerm"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefSafeBtnResetAll"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefResetDefaults"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefBtnCancel"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPrefBtnSave"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPresetSaveBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPresetBtnSaveChanges"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPresetApplyBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPresetOverBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPresetDelBtn"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPresetMode0"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPresetMode1"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPresetRes0"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPresetRes1"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPresetRes2"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPresetSph0"), x, y) ||
            pt_in_elem(CLAY_ID("ZCPresetSph1"), x, y)) {
            kind = 1;
        } else if (pt_in_elem(CLAY_ID("ZCTextEditBox"), x, y) ||
                   pt_in_elem(CLAY_ID("ZCRepoTokenBox"), x, y) ||
                   pt_in_elem(CLAY_ID("ZCPresetRenBtn"), x, y) ||
                   pt_in_elem(CLAY_ID("ZCPresetEditW"), x, y) ||
                   pt_in_elem(CLAY_ID("ZCPresetEditH"), x, y)) {
            kind = 2;
        } else if (s_ui.open_modal == ZC_MODAL_PREFERENCES && s_ui.pref_open_combo == 3) {
            for (int sg = 0; sg < ZC_SAFEGUARD_COUNT; ++sg) {
                if (pt_in_elem(CLAY_IDI("ZCPrefSafeOpt", sg), x, y)) { kind = 1; break; }
            }
        } else if (s_ui.open_modal == ZC_MODAL_PRESETS) {
            for (int p = 0; p < s_ui.preset_count; ++p) {
                if (pt_in_elem(CLAY_IDI("ZCPresetRow", p), x, y)) { kind = 1; break; }
            }
        }
        pthread_mutex_unlock(&s_lock);
        return kind;
    }

    if (pt_in_elem(CLAY_ID("ZCInputDir"), x, y) ||
        pt_in_elem(CLAY_ID("ZCInputAppName"), x, y) ||
        (!s_ui.full_game_mode && (pt_in_elem(CLAY_ID("ZCInputW"), x, y) || pt_in_elem(CLAY_ID("ZCInputH"), x, y)))) {
        kind = 2;
    } else if (pt_in_elem(CLAY_ID("ZCMenuBtnFile"), x, y) ||
               pt_in_elem(CLAY_ID("ZCMenuBtnView"), x, y) ||
               pt_in_elem(CLAY_ID("ZCMenuBtnSettings"), x, y) ||
               pt_in_elem(CLAY_ID("ZCMenuBtnHelp"), x, y) ||
               pt_in_elem(CLAY_ID("ZCSegPatchOnly"), x, y) ||
               pt_in_elem(CLAY_ID("ZCSegFullGame"), x, y) ||
               pt_in_elem(CLAY_ID("ZCBtnBrowse"), x, y) ||
               pt_in_elem(CLAY_ID("ZCBtnAppNameReset"), x, y) ||
               pt_in_elem(CLAY_ID("ZCBtnCopyLog"), x, y) ||
               pt_in_elem(CLAY_ID("ZCBtnClearLog"), x, y) ||
               pt_in_elem(CLAY_ID("ZCBtnRestore"), x, y) ||
               pt_in_elem(CLAY_ID("ZCBtnLaunch"), x, y) ||
               pt_in_elem(CLAY_ID("ZCBtnPatch"), x, y) ||
               pt_in_elem(CLAY_ID("ZCCompSBThumb"), x, y) ||
               pt_in_elem(CLAY_ID("ZCConVSBThumb"), x, y) ||
               pt_in_elem(CLAY_ID("ZCConHSBThumb"), x, y) ||
               (!s_ui.full_game_mode && (
                   pt_in_elem(CLAY_ID("ZCComboRes"), x, y) ||
                   pt_in_elem(CLAY_ID("ZCComboSpheres"), x, y) ||
                   pt_in_elem(CLAY_ID("ZCBtnCompCheckAll"), x, y) ||
                   pt_in_elem(CLAY_ID("ZCBtnCompDeselAll"), x, y)))) {
        kind = 1;
    } else if (!s_ui.full_game_mode && s_ui.hovered_comp_idx >= 0) {
        kind = 1;
    }
    pthread_mutex_unlock(&s_lock);
    return kind;
}

void zc_patcher_app_on_touch(int action, float px_x, float px_y) {
    float sc = zc_clay_gles_ui_scale();
    if (sc <= 0.1f) sc = 1.0f;
    float lx = px_x / sc;
    float ly = px_y / sc;

    pthread_mutex_lock(&s_lock);
    s_ui.hover_lx = lx;
    s_ui.hover_ly = ly;
    s_ui.has_hover = true;

    if (action == 0) {
        s_ui.pointer_down = true;
        s_ui.dragging = false;
        s_ui.down_lx = lx;
        s_ui.down_ly = ly;
        s_ui.last_lx = lx;
        s_ui.last_ly = ly;
        s_ui.drag_target = 0;
        s_ui.scroll_drag_kind = 0;

        if (s_ui.inline_wh_target != 0) {
            bool inside_active =
                (s_ui.inline_wh_target == 1 && pt_in_elem(CLAY_ID("ZCInputW"), lx, ly)) ||
                (s_ui.inline_wh_target == 2 && pt_in_elem(CLAY_ID("ZCInputH"), lx, ly)) ||
                (s_ui.inline_wh_target == 3 && pt_in_elem(CLAY_ID("ZCInputAppName"), lx, ly));
            if (!inside_active) {
                commit_inline_wh_unlocked(true);
            }
        }

        if (s_ui.open_modal == ZC_MODAL_NONE &&
            s_ui.open_menu == ZC_OPEN_MENU_NONE &&
            s_ui.open_dropdown == ZC_DROPDOWN_NONE) {
            if (pt_in_elem(CLAY_ID("ZCCompSBThumb"), lx, ly)) {
                s_ui.scroll_drag_kind = 1;
                s_ui.scroll_drag_start_mouse = ly;
                s_ui.scroll_drag_start_val = s_ui.comp_scroll_y;
                s_ui.dragging = true;
            } else if (pt_in_elem(CLAY_ID("ZCConVSBThumb"), lx, ly)) {
                s_ui.scroll_drag_kind = 2;
                s_ui.scroll_drag_start_mouse = ly;
                s_ui.scroll_drag_start_val = s_ui.console_scroll_y;
                s_ui.dragging = true;
            } else if (pt_in_elem(CLAY_ID("ZCConHSBThumb"), lx, ly)) {
                s_ui.scroll_drag_kind = 3;
                s_ui.scroll_drag_start_mouse = lx;
                s_ui.scroll_drag_start_val = s_ui.console_scroll_x;
                s_ui.dragging = true;
            } else if (pt_in_elem(CLAY_ID("ZCCompSBTrack"), lx, ly)) {
                Clay_ElementData tr = Clay_GetElementData(CLAY_ID("ZCCompSBTrack"));
                if (tr.found && tr.boundingBox.height > 1.0f) {
                    float frac = (ly - tr.boundingBox.y) / tr.boundingBox.height;
                    float max_c = s_ui.comp_content_h - s_ui.comp_view_h;
                    if (max_c > 0.0f) {
                        s_ui.comp_scroll_y = frac * max_c;
                        clamp_scrolls_unlocked();
                    }
                    s_ui.dragging = true;
                }
            } else if (pt_in_elem(CLAY_ID("ZCConVSBTrack"), lx, ly)) {
                Clay_ElementData tr = Clay_GetElementData(CLAY_ID("ZCConVSBTrack"));
                if (tr.found && tr.boundingBox.height > 1.0f) {
                    float frac = (ly - tr.boundingBox.y) / tr.boundingBox.height;
                    float max_l = s_ui.console_content_h - s_ui.console_view_h;
                    if (max_l > 0.0f) {
                        s_ui.console_scroll_y = frac * max_l;
                        clamp_scrolls_unlocked();
                    }
                    s_ui.dragging = true;
                }
            } else if (pt_in_elem(CLAY_ID("ZCConHSBTrack"), lx, ly)) {
                Clay_ElementData tr = Clay_GetElementData(CLAY_ID("ZCConHSBTrack"));
                if (tr.found && tr.boundingBox.width > 1.0f && s_ui.console_max_scroll_x > 0.0f) {
                    float frac = (lx - tr.boundingBox.x) / tr.boundingBox.width;
                    s_ui.console_scroll_x = frac * s_ui.console_max_scroll_x;
                    clamp_scrolls_unlocked();
                    s_ui.dragging = true;
                }
            }
        }

        if (s_ui.scroll_drag_kind == 0 && !s_ui.dragging) {
            if (s_ui.open_modal != ZC_MODAL_NONE) {
#ifdef ZC_MOBILE_UI
                s_ui.drag_target = 4;
#endif
            } else if (s_ui.open_menu == ZC_OPEN_MENU_NONE &&
                       s_ui.open_dropdown == ZC_DROPDOWN_NONE) {
                if (pt_in_elem(CLAY_ID("ZCConsoleBox"), lx, ly)) {
                    s_ui.drag_target = 3;
                }
#ifdef ZC_MOBILE_UI
                else if (pt_in_elem(CLAY_ID("ZCCompFrame"), lx, ly)) {
                    s_ui.drag_target = 2;
                } else {
                    s_ui.drag_target = 1;
                }
#endif
            }
        }
        Clay_SetPointerState((Clay_Vector2){ lx, ly }, true);
    } else if (action == 2) {
        if (s_ui.scroll_drag_kind == 1 && s_ui.pointer_down) {
            Clay_ElementData tr = Clay_GetElementData(CLAY_ID("ZCCompSBTrack"));
            Clay_ElementData th_ed = Clay_GetElementData(CLAY_ID("ZCCompSBThumb"));
            float max_c = s_ui.comp_content_h - s_ui.comp_view_h;
            float avail = (tr.found && th_ed.found) ? (tr.boundingBox.height - th_ed.boundingBox.height) : 0.0f;
            if (avail > 1.0f && max_c > 0.0f) {
                s_ui.comp_scroll_y = s_ui.scroll_drag_start_val + ((ly - s_ui.scroll_drag_start_mouse) / avail) * max_c;
                clamp_scrolls_unlocked();
            }
        } else if (s_ui.scroll_drag_kind == 2 && s_ui.pointer_down) {
            Clay_ElementData tr = Clay_GetElementData(CLAY_ID("ZCConVSBTrack"));
            Clay_ElementData th_ed = Clay_GetElementData(CLAY_ID("ZCConVSBThumb"));
            float max_l = s_ui.console_content_h - s_ui.console_view_h;
            float avail = (tr.found && th_ed.found) ? (tr.boundingBox.height - th_ed.boundingBox.height) : 0.0f;
            if (avail > 1.0f && max_l > 0.0f) {
                s_ui.console_scroll_y = s_ui.scroll_drag_start_val + ((ly - s_ui.scroll_drag_start_mouse) / avail) * max_l;
                clamp_scrolls_unlocked();
            }
        } else if (s_ui.scroll_drag_kind == 3 && s_ui.pointer_down) {
            Clay_ElementData tr = Clay_GetElementData(CLAY_ID("ZCConHSBTrack"));
            Clay_ElementData th_ed = Clay_GetElementData(CLAY_ID("ZCConHSBThumb"));
            float avail = (tr.found && th_ed.found) ? (tr.boundingBox.width - th_ed.boundingBox.width) : 0.0f;
            if (avail > 1.0f && s_ui.console_max_scroll_x > 0.0f) {
                s_ui.console_scroll_x = s_ui.scroll_drag_start_val + ((lx - s_ui.scroll_drag_start_mouse) / avail) * s_ui.console_max_scroll_x;
                clamp_scrolls_unlocked();
            }
        } else if (s_ui.drag_target != 0 && s_ui.pointer_down) {
            float dx_tot = lx - s_ui.down_lx;
            float dy_tot = ly - s_ui.down_ly;
            float slop = (s_ui.drag_target == 3) ? 4.0f : 7.0f;
            if (fabsf(dx_tot) > slop || fabsf(dy_tot) > slop) {
                s_ui.dragging = true;
            }
            if (s_ui.dragging) {
                float dx = lx - s_ui.last_lx;
                float dy = ly - s_ui.last_ly;
                if (s_ui.drag_target == 2) s_ui.comp_scroll_y -= dy;
                else if (s_ui.drag_target == 3) {
                    s_ui.console_scroll_x -= dx;
                    s_ui.console_scroll_y -= dy;
                }
                else if (s_ui.drag_target == 4) s_ui.modal_scroll_y -= dy;
                else if (s_ui.drag_target == 1) s_ui.root_scroll_y -= dy;
                clamp_scrolls_unlocked();
            }
        }
        s_ui.last_lx = lx;
        s_ui.last_ly = ly;
        Clay_SetPointerState((Clay_Vector2){ lx, ly }, true);
    } else if (action == 1 || action == 3) {
        if (action == 1 && !s_ui.dragging) {
            s_ui.has_pending_click = true;
            s_ui.click_lx = lx;
            s_ui.click_ly = ly;
        }
        s_ui.pointer_down = false;
        s_ui.dragging = false;
        s_ui.drag_target = 0;
        s_ui.scroll_drag_kind = 0;
        Clay_SetPointerState((Clay_Vector2){ lx, ly }, false);
    }
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_on_scroll(float px_x, float px_y, float dx, float dy) {
    float sc = zc_clay_gles_ui_scale();
    if (sc <= 0.1f) sc = 1.0f;
    float lx = px_x / sc;
    float ly = px_y / sc;
    pthread_mutex_lock(&s_lock);
    if (s_ui.open_modal != ZC_MODAL_NONE) {
        s_ui.modal_scroll_y -= dy * 42.0f;
    } else if (pt_in_elem(CLAY_ID("ZCCompFrame"), lx, ly)) {
        s_ui.comp_scroll_y -= dy * 42.0f;
    } else if (pt_in_elem(CLAY_ID("ZCConsoleFrame"), lx, ly)) {
        s_ui.console_scroll_y -= dy * 42.0f;
        if (dx != 0.0f) {
            s_ui.console_scroll_x += dx * 48.0f;
        }
    } else {
        s_ui.root_scroll_y -= dy * 42.0f;
    }
    clamp_scrolls_unlocked();
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_on_right_click(float px_x, float px_y) {
    float sc = zc_clay_gles_ui_scale();
    if (sc <= 0.1f) sc = 1.0f;
    float lx = px_x / sc;
    float ly = px_y / sc;
    pthread_mutex_lock(&s_lock);
    s_ui.hover_lx = lx;
    s_ui.hover_ly = ly;
    s_ui.has_hover = true;
    if (s_ui.open_menu != ZC_OPEN_MENU_NONE || s_ui.open_dropdown != ZC_DROPDOWN_NONE) {
        s_ui.open_menu = ZC_OPEN_MENU_NONE;
        s_ui.open_dropdown = ZC_DROPDOWN_NONE;
        s_ui.ui_dirty = true;
    }
    pthread_mutex_unlock(&s_lock);
}


bool zc_patcher_app_on_back_pressed(void) {
    bool consumed = false;
    bool notify_repo_cancel = false;
    int  cancel_prov = 0;
    void (*repo_cb)(int, int) = NULL;
    pthread_mutex_lock(&s_lock);
    if (s_ui.inline_wh_target != 0) {
        commit_inline_wh_unlocked(false);
        consumed = true;
    } else if (s_ui.open_modal != ZC_MODAL_NONE) {
        if (s_ui.open_modal == ZC_MODAL_PREFERENCES && s_ui.pref_open_combo != 0) {
            s_ui.pref_open_combo = 0;
        } else if (s_ui.open_modal == ZC_MODAL_SAFEGUARD && s_ui.safe_flow == 6) {
            s_ui.open_modal = ZC_MODAL_PRESETS;
        } else if (s_ui.open_modal == ZC_MODAL_GITHUB || s_ui.open_modal == ZC_MODAL_GITLAB) {
            int prov = (s_ui.open_modal == ZC_MODAL_GITLAB) ? 1 : 0;
            int m = s_ui.repo_ui[prov].mode;
            if (m == ZC_REPO_UI_BUSY) {
                memset(s_ui.repo_ui[prov].token_input, 0, sizeof(s_ui.repo_ui[prov].token_input));
                s_ui.repo_ui[prov].busy = false;
                s_ui.repo_ui[prov].mode = s_ui.repo_ui[prov].connected ? ZC_REPO_UI_CONNECTED : ZC_REPO_UI_TOKEN_INPUT;
                notify_repo_cancel = true;
                cancel_prov = prov;
                repo_cb = s_ui.cbs.on_repo_auth_action;
            } else {
                memset(s_ui.repo_ui[prov].token_input, 0, sizeof(s_ui.repo_ui[prov].token_input));
                s_ui.open_modal = ZC_MODAL_NONE;
            }
        } else {
            s_ui.open_modal = ZC_MODAL_NONE;
        }
        consumed = true;
    } else if (s_ui.open_menu != ZC_OPEN_MENU_NONE) {
        s_ui.open_menu = ZC_OPEN_MENU_NONE;
        consumed = true;
    } else if (s_ui.open_dropdown != ZC_DROPDOWN_NONE) {
        s_ui.open_dropdown = ZC_DROPDOWN_NONE;
        consumed = true;
    }
    pthread_mutex_unlock(&s_lock);
    if (notify_repo_cancel && repo_cb) {
        repo_cb(cancel_prov, ZC_REPO_ACT_CANCEL_FLOW);
    }
    return consumed;
}

static void set_act_simple(zc_pending_action_t *out, zc_act_kind_t k) {
    if (out) out->kind = k;
}

static void set_act_text_edit(zc_pending_action_t *out, int target_id,
                              const char *title, const char *init_val, bool numeric) {
    if (!out) return;
    out->kind = ZC_ACT_TEXT_EDIT;
    out->target_id = target_id;
    snprintf(out->title, sizeof(out->title), "%s", title ? title : "");
    snprintf(out->init_val, sizeof(out->init_val), "%s", init_val ? init_val : "");
    out->numeric = numeric;
}

static void trigger_restore_flow_unlocked(zc_pending_action_t *out_act) {
    advance_restore_pipeline_unlocked(0, out_act, NULL);
}

static void dispatch_click_unlocked(float x, float y, zc_pending_action_t *out_act) {
    /* 1. Active Modal takes priority */
    if (s_ui.open_modal != ZC_MODAL_NONE) {
        if (s_ui.open_modal == ZC_MODAL_SAFEGUARD) {
            if (pt_in_elem(CLAY_ID("ZCSafeChkSess"), x, y)) {
                if (!s_ui.safe_chk_perm) {
                    s_ui.safe_chk_session = !s_ui.safe_chk_session;
                }
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCSafeChkPerm"), x, y)) {
                s_ui.safe_chk_perm = !s_ui.safe_chk_perm;
                if (s_ui.safe_chk_perm) s_ui.safe_chk_session = true;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCSafeBtnOk"), x, y)) {
                if (s_ui.safe_chk_perm || s_ui.safe_chk_session) {
                    zc_safeguard_mute_unlocked(s_ui.safe_id, s_ui.safe_chk_session, s_ui.safe_chk_perm);
                }
                int flow = s_ui.safe_flow;
                if (flow == 1) {
                    advance_patch_pipeline_unlocked(1, out_act, NULL);
                } else if (flow == 2) {
                    advance_patch_pipeline_unlocked(2, out_act, NULL);
                } else if (flow == 3) {
                    advance_patch_pipeline_unlocked(3, out_act, NULL);
                } else if (flow == 4 || flow == 5) {
                    advance_restore_pipeline_unlocked(2, out_act, NULL);
                } else if (flow == 6) {
                    perform_delete_selected_preset_unlocked();
                    s_ui.open_modal = ZC_MODAL_PRESETS;
                    s_ui.modal_scroll_y = 0.0f;
                } else {
                    s_ui.open_modal = ZC_MODAL_NONE;
                }
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCSafeBtnCancel"), x, y)) {
                int flow = s_ui.safe_flow;
                if (flow == 1) log_unlocked("[PATCH] Patch aborted: Zuma.exe is still active.");
                else if (flow == 2) log_unlocked("[PATCH] Patch aborted by user (Prerequisite Warning).");
                else if (flow == 3) log_unlocked("[PATCH] Patch cancelled by user (640x480 omitted modules notice).");
                else if (flow == 4) log_unlocked("[RESTORE] Restore aborted: Zuma.exe is still active.");
                s_ui.open_modal = (flow == 6) ? ZC_MODAL_PRESETS : ZC_MODAL_NONE;
                s_ui.modal_scroll_y = 0.0f;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCModalCard"), x, y)) return;
#ifdef ZC_MOBILE_UI
            /* Clicking backdrop of safeguard prompt keeps prompt or cancels safely */
            s_ui.open_modal = (s_ui.safe_flow == 6) ? ZC_MODAL_PRESETS : ZC_MODAL_NONE;
#endif
            return;
        }
        if (pt_in_elem(CLAY_ID("ZCModalClose"), x, y)) {
            s_ui.open_modal = ZC_MODAL_NONE;
            save_config_unlocked();
            return;
        }
        if (s_ui.open_modal == ZC_MODAL_CONFIRM_RESTORE) {
            if (pt_in_elem(CLAY_ID("ZCRestNoAsk"), x, y)) {
                s_ui.pref_confirm_restore = !s_ui.pref_confirm_restore;
                s_ui.warn_session[1] = !s_ui.pref_confirm_restore;
                s_ui.warn_perm[1] = !s_ui.pref_confirm_restore;
                save_config_unlocked();
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCRestConfirmBtn"), x, y)) {
                s_ui.open_modal = ZC_MODAL_NONE;
                save_config_unlocked();
                set_act_simple(out_act, ZC_ACT_RESTORE);
                return;
            }
        } else if (s_ui.open_modal == ZC_MODAL_PREFERENCES) {
            int sg = (s_ui.pref_sel_safeguard >= 0 && s_ui.pref_sel_safeguard < ZC_SAFEGUARD_COUNT)
                   ? s_ui.pref_sel_safeguard : 0;
            /* Open floating combo menus inside Preferences intercept clicks first */
            if (s_ui.pref_open_combo == 1) {
                for (int t = 0; t < 3; ++t) {
                    if (pt_in_elem(CLAY_IDI("ZCPrefThemeOpt", t), x, y)) {
                        s_ui.pref_temp_theme = (zc_theme_pref_t)t;
                        s_ui.pref_open_combo = 0;
                        return;
                    }
                }
                s_ui.pref_open_combo = 0;
                if (!pt_in_elem(CLAY_ID("ZCPrefComboTheme"), x, y)) return;
            } else if (s_ui.pref_open_combo == 2) {
                for (int u = 0; u < 3; ++u) {
                    if (pt_in_elem(CLAY_IDI("ZCPrefUpdOpt", u), x, y)) {
                        s_ui.pref_temp_upd_mode = u;
                        s_ui.pref_open_combo = 0;
                        return;
                    }
                }
                s_ui.pref_open_combo = 0;
                if (!pt_in_elem(CLAY_ID("ZCPrefComboUpd"), x, y)) return;
            } else if (s_ui.pref_open_combo == 3) {
                for (int k = 0; k < ZC_SAFEGUARD_COUNT; ++k) {
                    if (pt_in_elem(CLAY_IDI("ZCPrefSafeOpt", k), x, y)) {
                        s_ui.pref_sel_safeguard = k;
                        s_ui.pref_open_combo = 0;
                        return;
                    }
                }
                s_ui.pref_open_combo = 0;
                if (!pt_in_elem(CLAY_ID("ZCPrefComboSafe"), x, y)) return;
            }

            if (pt_in_elem(CLAY_ID("ZCPrefComboTheme"), x, y)) {
                s_ui.pref_open_combo = (s_ui.pref_open_combo == 1) ? 0 : 1;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPrefComboUpd"), x, y)) {
                s_ui.pref_open_combo = (s_ui.pref_open_combo == 2) ? 0 : 2;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPrefComboSafe"), x, y)) {
                s_ui.pref_open_combo = (s_ui.pref_open_combo == 3) ? 0 : 3;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPrefRemember"), x, y)) {
                s_ui.pref_temp_remember = !s_ui.pref_temp_remember;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPrefAutoScroll"), x, y)) {
                s_ui.pref_temp_autoscroll = !s_ui.pref_temp_autoscroll;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPrefMinLaunch"), x, y)) {
                s_ui.pref_temp_min_launch = !s_ui.pref_temp_min_launch;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPrefAutoPreset"), x, y)) {
                s_ui.pref_temp_auto_apply = !s_ui.pref_temp_auto_apply;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPrefBtnChangeZuma"), x, y)) {
                set_act_simple(out_act, ZC_ACT_BROWSE);
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPrefSafeChkSess"), x, y)) {
                if (!s_ui.pref_temp_warn_perm[sg]) {
                    s_ui.pref_temp_warn_sess[sg] = !s_ui.pref_temp_warn_sess[sg];
                }
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPrefSafeChkPerm"), x, y)) {
                bool perm = !s_ui.pref_temp_warn_perm[sg];
                s_ui.pref_temp_warn_perm[sg] = perm;
                if (perm) s_ui.pref_temp_warn_sess[sg] = true;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPrefSafeBtnResetAll"), x, y)) {
                bool any_muted = false;
                for (int k = 0; k < ZC_SAFEGUARD_COUNT; ++k) {
                    if (s_ui.pref_temp_warn_sess[k] || s_ui.pref_temp_warn_perm[k]) {
                        any_muted = true;
                        break;
                    }
                }
                if (any_muted) {
                    for (int k = 0; k < ZC_SAFEGUARD_COUNT; ++k) {
                        s_ui.pref_temp_warn_sess[k] = false;
                        s_ui.pref_temp_warn_perm[k] = false;
                    }
                }
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPrefResetDefaults"), x, y)) {
                s_ui.pref_temp_remember = true;
                s_ui.pref_temp_autoscroll = true;
                s_ui.pref_temp_min_launch = false;
                s_ui.pref_temp_theme = ZC_THEME_PREF_SYSTEM;
                s_ui.pref_temp_upd_mode = 1;
                s_ui.pref_temp_auto_apply = true;
                for (int k = 0; k < ZC_SAFEGUARD_COUNT; ++k) {
                    s_ui.pref_temp_warn_sess[k] = false;
                    s_ui.pref_temp_warn_perm[k] = false;
                }
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPrefBtnCancel"), x, y)) {
                s_ui.pref_open_combo = 0;
                s_ui.open_modal = ZC_MODAL_NONE;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPrefBtnSave"), x, y)) {
                s_ui.pref_open_combo = 0;
                s_ui.pref_remember_config = s_ui.pref_temp_remember;
                s_ui.pref_auto_scroll = s_ui.pref_temp_autoscroll;
                s_ui.pref_minimize_on_launch = s_ui.pref_temp_min_launch;
                s_ui.theme_pref = s_ui.pref_temp_theme;
                s_ui.auto_update_mode = s_ui.pref_temp_upd_mode;
                s_ui.pref_auto_apply_preset = s_ui.pref_temp_auto_apply;
                for (int k = 0; k < ZC_SAFEGUARD_COUNT; ++k) {
                    s_ui.warn_session[k] = s_ui.pref_temp_warn_sess[k];
                    s_ui.warn_perm[k] = s_ui.pref_temp_warn_perm[k];
                }
                s_ui.pref_confirm_restore = !s_ui.warn_session[1];
                sync_resolved_theme_unlocked();
                save_config_unlocked();
                s_ui.open_modal = ZC_MODAL_NONE;
                log_unlocked("[PREFS] Preferences saved and applied.");
                return;
            }
        } else if (s_ui.open_modal == ZC_MODAL_PRESETS) {
            bool has_sel = (s_ui.selected_preset >= 0 && s_ui.selected_preset < s_ui.preset_count);
            if (pt_in_elem(CLAY_ID("ZCPresetSaveBtn"), x, y)) {
                if (s_ui.preset_count >= MAX_PRESETS) {
                    snprintf(s_ui.preset_footer_note, sizeof(s_ui.preset_footer_note),
                             "Maximum 32 presets reached. Delete one first.");
                    return;
                }
                char req_name[64] = {0};
                snprintf(req_name, sizeof(req_name), "%s", s_ui.preset_draft.name);
                if (has_sel && strcasecmp(req_name, s_ui.presets[s_ui.selected_preset].name) == 0) {
                    req_name[0] = '\0';
                }
                if (!req_name[0]) {
                    for (int n = s_ui.preset_count + 1; n <= MAX_PRESETS + 10; ++n) {
                        snprintf(req_name, sizeof(req_name), "Preset %d", n);
                        if (find_preset_by_name_ci_unlocked(req_name, -1) < 0) break;
                    }
                }
                if (find_preset_by_name_ci_unlocked(req_name, -1) >= 0) {
                    snprintf(s_ui.preset_footer_note, sizeof(s_ui.preset_footer_note),
                             "Preset \"%s\" already exists.", req_name);
                    return;
                }
                int new_idx = s_ui.preset_count++;
                s_ui.presets[new_idx] = s_ui.preset_draft;
                snprintf(s_ui.presets[new_idx].name, sizeof(s_ui.presets[new_idx].name), "%s", req_name);
                s_ui.active_preset = new_idx;
                s_ui.selected_preset = new_idx;
                save_config_unlocked();
                load_preset_draft_from_selection_unlocked();
                snprintf(s_ui.preset_footer_note, sizeof(s_ui.preset_footer_note),
                         "Created preset \"%s\"", s_ui.presets[new_idx].name);
                return;
            }
            if (has_sel && pt_in_elem(CLAY_ID("ZCPresetBtnSaveChanges"), x, y)) {
                commit_preset_draft_to_selected_unlocked();
                return;
            }
            if (has_sel && pt_in_elem(CLAY_ID("ZCPresetApplyBtn"), x, y)) {
                if (s_ui.preset_dirty && !commit_preset_draft_to_selected_unlocked()) {
                    return;
                }
                int p = s_ui.selected_preset;
                apply_preset_by_index_unlocked(p, true);
                save_config_unlocked();
                load_preset_draft_from_selection_unlocked();
                snprintf(s_ui.preset_footer_note, sizeof(s_ui.preset_footer_note),
                         "Applied \"%s\" to main patcher", s_ui.presets[p].name);
                char msg[128];
                snprintf(msg, sizeof(msg), "[PRESET] Applied preset \"%s\" (%dx%d).",
                         s_ui.presets[p].name, s_ui.custom_w, s_ui.custom_h);
                log_unlocked(msg);
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPresetOverBtn"), x, y)) {
                memcpy(s_ui.preset_draft.comp_checked, s_ui.comp_checked, sizeof(s_ui.preset_draft.comp_checked));
                if (has_sel) s_ui.preset_dirty = true;
                snprintf(s_ui.preset_footer_note, sizeof(s_ui.preset_footer_note),
                         "Loaded %d active component(s) from main window",
                         count_checked_comps_unlocked(s_ui.preset_draft.comp_checked));
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCPresetRenBtn"), x, y)) {
                set_act_text_edit(out_act, ZC_TEXT_TARGET_PRESET_RENAME,
                                  "Preset Name", s_ui.preset_draft.name, false);
                return;
            }
            if (!s_ui.is_lite && pt_in_elem(CLAY_ID("ZCPresetMode0"), x, y)) {
                s_ui.preset_draft.full_game_mode = false;
                if (has_sel) s_ui.preset_dirty = true;
                return;
            }
            if (!s_ui.is_lite && pt_in_elem(CLAY_ID("ZCPresetMode1"), x, y)) {
                s_ui.preset_draft.full_game_mode = true;
                s_ui.preset_draft.res_preset = ZC_RES_1200x675;
                s_ui.preset_draft.width = 1200;
                s_ui.preset_draft.height = 675;
                s_ui.preset_draft.official_spheres = true;
                if (has_sel) s_ui.preset_dirty = true;
                return;
            }
            if (!s_ui.preset_draft.full_game_mode) {
                if (pt_in_elem(CLAY_ID("ZCPresetRes0"), x, y)) {
                    s_ui.preset_draft.res_preset = ZC_RES_640x480;
                    s_ui.preset_draft.width = 640; s_ui.preset_draft.height = 480;
                    if (has_sel) s_ui.preset_dirty = true;
                    return;
                }
                if (pt_in_elem(CLAY_ID("ZCPresetRes1"), x, y)) {
                    s_ui.preset_draft.res_preset = ZC_RES_1200x675;
                    s_ui.preset_draft.width = 1200; s_ui.preset_draft.height = 675;
                    if (has_sel) s_ui.preset_dirty = true;
                    return;
                }
                if (pt_in_elem(CLAY_ID("ZCPresetRes2"), x, y)) {
                    s_ui.preset_draft.res_preset = ZC_RES_CUSTOM;
                    if (has_sel) s_ui.preset_dirty = true;
                    return;
                }
                if (pt_in_elem(CLAY_ID("ZCPresetEditW"), x, y)) {
                    char wbuf[16]; snprintf(wbuf, sizeof(wbuf), "%d", s_ui.preset_draft.width);
                    set_act_text_edit(out_act, ZC_TEXT_TARGET_PRESET_W, "Preset Width (px)", wbuf, true);
                    return;
                }
                if (pt_in_elem(CLAY_ID("ZCPresetEditH"), x, y)) {
                    char hbuf[16]; snprintf(hbuf, sizeof(hbuf), "%d", s_ui.preset_draft.height);
                    set_act_text_edit(out_act, ZC_TEXT_TARGET_PRESET_H, "Preset Height (px)", hbuf, true);
                    return;
                }
                if (pt_in_elem(CLAY_ID("ZCPresetSph0"), x, y)) {
                    s_ui.preset_draft.official_spheres = true;
                    if (has_sel) s_ui.preset_dirty = true;
                    return;
                }
                if (pt_in_elem(CLAY_ID("ZCPresetSph1"), x, y)) {
                    s_ui.preset_draft.official_spheres = false;
                    if (has_sel) s_ui.preset_dirty = true;
                    return;
                }
            }
            if (has_sel && pt_in_elem(CLAY_ID("ZCPresetDelBtn"), x, y)) {
                if (zc_safeguard_is_muted_unlocked(ZC_SAFE_DELETE_PRESET)) {
                    perform_delete_selected_preset_unlocked();
                } else {
                    char msg_txt[256];
                    snprintf(msg_txt, sizeof(msg_txt),
                             "Delete saved preset \"%s\" from properties/zucomplexconf.ini?",
                             s_ui.presets[s_ui.selected_preset].name);
                    open_safeguard_modal_unlocked(ZC_SAFE_DELETE_PRESET, 6,
                                                "Delete Preset", "Delete Saved Preset?",
                                                msg_txt, "OK", "Cancel", 92.0f, 92.0f);
                }
                return;
            }
            for (int p = 0; p < s_ui.preset_count; ++p) {
                if (pt_in_elem(CLAY_IDI("ZCPresetRow", p), x, y)) {
                    s_ui.selected_preset = p;
                    load_preset_draft_from_selection_unlocked();
                    s_ui.preset_footer_note[0] = '\0';
                    return;
                }
            }
        } else if (s_ui.open_modal == ZC_MODAL_GITHUB || s_ui.open_modal == ZC_MODAL_GITLAB) {
            int prov = (s_ui.open_modal == ZC_MODAL_GITLAB) ? 1 : 0;
            int m = s_ui.repo_ui[prov].mode;
            const char *prov_name = (prov == 1) ? "GitLab" : "GitHub";
            const char *req_scope = (prov == 1) ? "read_api" : "repo";

            if (m == ZC_REPO_UI_TOKEN_INPUT && pt_in_elem(CLAY_ID("ZCRepoTokenPaste"), x, y)) {
                out_act->kind = ZC_ACT_REPO_AUTH;
                out_act->provider = prov;
                out_act->sub_action = ZC_REPO_ACT_PASTE_TOKEN;
                return;
            }
#ifdef ZC_MOBILE_UI
            if (m == ZC_REPO_UI_TOKEN_INPUT && pt_in_elem(CLAY_ID("ZCRepoTokenBox"), x, y)) {
                out_act->kind = ZC_ACT_TEXT_EDIT;
                out_act->target_id = (prov == 1) ? ZC_TEXT_TARGET_GL_TOKEN : ZC_TEXT_TARGET_GH_TOKEN;
                snprintf(out_act->title, sizeof(out_act->title),
                         (prov == 1) ? "Enter GitLab Token" : "Enter GitHub Token");
                snprintf(out_act->init_val, sizeof(out_act->init_val), "%s", s_ui.repo_ui[prov].token_input);
                out_act->numeric = false;
                return;
            }
#endif
            if (m != ZC_REPO_UI_BUSY && pt_in_elem(CLAY_ID("ZCRepoPriBtn"), x, y)) {
                if (m == ZC_REPO_UI_TOKEN_INPUT || m == ZC_REPO_UI_IDLE) {
                    char tok_buf[512] = {0};
                    snprintf(tok_buf, sizeof(tok_buf), "%s", s_ui.repo_ui[prov].token_input);
                    char *start = tok_buf;
                    while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') start++;
                    size_t slen = strlen(start);
                    while (slen > 0 && (start[slen - 1] == ' ' || start[slen - 1] == '\t' ||
                                        start[slen - 1] == '\r' || start[slen - 1] == '\n')) {
                        start[--slen] = '\0';
                    }
                    if (!start[0]) {
                        snprintf(s_ui.repo_ui[prov].status_line, sizeof(s_ui.repo_ui[prov].status_line),
                                 "Token Required");
                        snprintf(s_ui.repo_ui[prov].detail_line, sizeof(s_ui.repo_ui[prov].detail_line),
                                 "Paste a %s Personal Access Token (%s scope) into the field below before clicking Verify & Connect.",
                                 prov_name, req_scope);
                    } else {
                        out_act->kind = ZC_ACT_REPO_TOKEN_SUBMIT;
                        out_act->provider = prov;
                        snprintf(out_act->text, sizeof(out_act->text), "%s", start);
                    }
                    memset(tok_buf, 0, sizeof(tok_buf));
                } else if (m == ZC_REPO_UI_CONNECTED) {
                    out_act->kind = ZC_ACT_REPO_AUTH;
                    out_act->provider = prov;
                    out_act->sub_action = ZC_REPO_ACT_VERIFY_ACCESS;
                }
                return;
            }
            if (m != ZC_REPO_UI_BUSY && pt_in_elem(CLAY_ID("ZCRepoSecBtn"), x, y)) {
                if (m == ZC_REPO_UI_TOKEN_INPUT || m == ZC_REPO_UI_IDLE) {
                    out_act->kind = ZC_ACT_REPO_AUTH;
                    out_act->provider = prov;
                    out_act->sub_action = ZC_REPO_ACT_OPEN_TOKEN_PAGE;
                } else if (m == ZC_REPO_UI_CONNECTED) {
                    out_act->kind = ZC_ACT_REPO_AUTH;
                    out_act->provider = prov;
                    out_act->sub_action = ZC_REPO_ACT_DISCONNECT;
                }
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCRepoCloseBtn"), x, y)) {
                if (m == ZC_REPO_UI_BUSY) {
                    memset(s_ui.repo_ui[prov].token_input, 0, sizeof(s_ui.repo_ui[prov].token_input));
                    s_ui.repo_ui[prov].busy = false;
                    s_ui.repo_ui[prov].mode = s_ui.repo_ui[prov].connected ? ZC_REPO_UI_CONNECTED : ZC_REPO_UI_TOKEN_INPUT;
                    out_act->kind = ZC_ACT_REPO_AUTH;
                    out_act->provider = prov;
                    out_act->sub_action = ZC_REPO_ACT_CANCEL_FLOW;
                } else {
                    memset(s_ui.repo_ui[prov].token_input, 0, sizeof(s_ui.repo_ui[prov].token_input));
                    s_ui.open_modal = ZC_MODAL_NONE;
                }
                return;
            }
        } else if (s_ui.open_modal == ZC_MODAL_UPDATES) {
            if (pt_in_elem(CLAY_ID("ZCUpdDlBtn"), x, y) && s_ui.upd_state == 3 && s_ui.upd_dl_url[0]) {
                out_act->kind = ZC_ACT_DOWNLOAD_UPDATE;
                out_act->provider = s_ui.upd_provider;
                snprintf(out_act->url, sizeof(out_act->url), "%s", s_ui.upd_dl_url);
                snprintf(out_act->asset_name, sizeof(out_act->asset_name), "%s", s_ui.upd_asset_name);
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCUpdCheckBtn"), x, y) && s_ui.upd_state != 1 && s_ui.upd_state != 5) {
                s_ui.upd_state = 1;
                snprintf(s_ui.upd_status_msg, sizeof(s_ui.upd_status_msg), "Connecting to GitHub & GitLab Releases...");
                out_act->kind = ZC_ACT_CHECK_UPDATES;
                out_act->is_manual = true;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCUpdRelBtn"), x, y) && s_ui.upd_html_url[0]) {
                out_act->kind = ZC_ACT_OPEN_URL;
                snprintf(out_act->url, sizeof(out_act->url), "%s", s_ui.upd_html_url);
                return;
            }
        } else if (s_ui.open_modal == ZC_MODAL_ABOUT) {
            if (pt_in_elem(CLAY_ID("ZCAboutUpdBtn"), x, y)) {
                s_ui.open_modal = ZC_MODAL_UPDATES;
                s_ui.modal_scroll_y = 0.0f;
                s_ui.upd_state = 1;
                snprintf(s_ui.upd_status_msg, sizeof(s_ui.upd_status_msg), "Connecting to GitHub & GitLab Releases...");
                out_act->kind = ZC_ACT_CHECK_UPDATES;
                out_act->is_manual = true;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCAboutCoffeeBtn"), x, y)) {
                out_act->kind = ZC_ACT_OPEN_URL;
                snprintf(out_act->url, sizeof(out_act->url), "https://ko-fi.com/rizkybayuu_/tip");
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCAboutGhBtn"), x, y)) {
                out_act->kind = ZC_ACT_OPEN_URL;
                snprintf(out_act->url, sizeof(out_act->url),
                         s_ui.is_lite ? "https://github.com/rizkybayuu/ZuCompleluxe-lite"
                                      : "https://github.com/rizkybayuu/ZuCompleluxe");
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCAboutGlBtn"), x, y)) {
                out_act->kind = ZC_ACT_OPEN_URL;
                snprintf(out_act->url, sizeof(out_act->url),
                         s_ui.is_lite ? "https://gitlab.com/rizkybayuu/ZuCompleluxe-lite"
                                      : "https://gitlab.com/rizkybayuu/ZuCompleluxe");
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCAboutDevGh"), x, y)) {
                out_act->kind = ZC_ACT_OPEN_URL;
                snprintf(out_act->url, sizeof(out_act->url), "https://github.com/rizkybayuu");
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCAboutDevGl"), x, y)) {
                out_act->kind = ZC_ACT_OPEN_URL;
                snprintf(out_act->url, sizeof(out_act->url), "https://gitlab.com/rizkybayuu");
                return;
            }
        } else if (s_ui.open_modal == ZC_MODAL_COFFEE) {
            if (pt_in_elem(CLAY_ID("ZCCoffeeOpenBtn"), x, y)) {
                out_act->kind = ZC_ACT_OPEN_URL;
                snprintf(out_act->url, sizeof(out_act->url), "https://ko-fi.com/rizkybayuu_/tip");
                return;
            }
        } else if (s_ui.open_modal == ZC_MODAL_TEXT_EDIT) {
            if (pt_in_elem(CLAY_ID("ZCTextEditOk"), x, y)) {
                int tgt = s_ui.text_edit_target;
                char tmp[512];
                snprintf(tmp, sizeof(tmp), "%s", s_ui.text_edit_buf);
                s_ui.open_modal = ZC_MODAL_NONE;
                s_ui.text_edit_target = ZC_TEXT_TARGET_NONE;
                /* Apply immediately while preserving lock safety */
                if (tgt == ZC_TEXT_TARGET_DIR) {
                    snprintf(s_ui.dir_path, sizeof(s_ui.dir_path), "%s", tmp);
                    refresh_folder_unlocked();
                    save_config_unlocked();
                } else if (tgt == ZC_TEXT_TARGET_RES_W) {
                    int w = atoi(tmp);
                    if (w < 480) w = 480;
                    s_ui.custom_w = w;
                    s_ui.res_preset = ZC_RES_CUSTOM;
                    save_config_unlocked();
                } else if (tgt == ZC_TEXT_TARGET_RES_H) {
                    int h = atoi(tmp);
                    if (h < 320) h = 320;
                    s_ui.custom_h = h;
                    s_ui.res_preset = ZC_RES_CUSTOM;
                    save_config_unlocked();
                } else if (tgt == ZC_TEXT_TARGET_APP_NAME) {
                    sanitize_inline_appname_unlocked(tmp);
                } else if (tgt == ZC_TEXT_TARGET_PRESET_NAME && s_ui.preset_count < MAX_PRESETS && tmp[0]) {
                    zc_preset_t *pr = &s_ui.presets[s_ui.preset_count];
                    snprintf(pr->name, sizeof(pr->name), "%s", tmp);
                    pr->full_game_mode = (!s_ui.is_lite && s_ui.full_game_mode);
                    pr->width = s_ui.custom_w;
                    pr->height = s_ui.custom_h;
                    pr->res_preset = (int)s_ui.res_preset;
                    pr->official_spheres = s_ui.official_spheres;
                    memcpy(pr->comp_checked, s_ui.comp_checked, sizeof(pr->comp_checked));
                    s_ui.selected_preset = s_ui.preset_count;
                    s_ui.active_preset = s_ui.preset_count;
                    s_ui.preset_count++;
                    save_config_unlocked();
                    s_ui.open_modal = ZC_MODAL_PRESETS;
                } else if (tgt == ZC_TEXT_TARGET_PRESET_RENAME && tmp[0]) {
                    snprintf(s_ui.preset_draft.name,
                             sizeof(s_ui.preset_draft.name), "%s", tmp);
                    if (s_ui.selected_preset >= 0 && s_ui.selected_preset < s_ui.preset_count) {
                        s_ui.preset_dirty = true;
                    }
                    s_ui.open_modal = ZC_MODAL_PRESETS;
                } else if (tgt == ZC_TEXT_TARGET_PRESET_W || tgt == ZC_TEXT_TARGET_PRESET_H) {
                    if (!s_ui.preset_draft.full_game_mode && tmp[0]) {
                        int val = atoi(tmp);
                        if (tgt == ZC_TEXT_TARGET_PRESET_W) {
                            if (val < 480) val = 480;
                            s_ui.preset_draft.width = val;
                        } else {
                            if (val < 320) val = 320;
                            s_ui.preset_draft.height = val;
                        }
                        if (s_ui.preset_draft.width == 640 && s_ui.preset_draft.height == 480) s_ui.preset_draft.res_preset = ZC_RES_640x480;
                        else if (s_ui.preset_draft.width == 1200 && s_ui.preset_draft.height == 675) s_ui.preset_draft.res_preset = ZC_RES_1200x675;
                        else s_ui.preset_draft.res_preset = ZC_RES_CUSTOM;
                        if (s_ui.selected_preset >= 0 && s_ui.selected_preset < s_ui.preset_count) {
                            s_ui.preset_dirty = true;
                        }
                    }
                    s_ui.open_modal = ZC_MODAL_PRESETS;
                } else if (tgt == ZC_TEXT_TARGET_GH_TOKEN || tgt == ZC_TEXT_TARGET_GL_TOKEN) {
                    int prov = (tgt == ZC_TEXT_TARGET_GL_TOKEN) ? 1 : 0;
                    void (*fn)(int, const char *) = s_ui.cbs.on_repo_token_submitted;
                    if (fn) {
                        pthread_mutex_unlock(&s_lock);
                        fn(prov, tmp);
                        pthread_mutex_lock(&s_lock);
                    }
                    s_ui.open_modal = (prov == 1) ? ZC_MODAL_GITLAB : ZC_MODAL_GITHUB;
                }
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCTextEditClr"), x, y)) {
                s_ui.text_edit_buf[0] = '\0';
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCTextEditCancel"), x, y)) {
                int tgt = s_ui.text_edit_target;
                bool back_presets = (tgt == ZC_TEXT_TARGET_PRESET_NAME || tgt == ZC_TEXT_TARGET_PRESET_RENAME ||
                                     tgt == ZC_TEXT_TARGET_PRESET_W || tgt == ZC_TEXT_TARGET_PRESET_H);
                s_ui.open_modal = back_presets ? ZC_MODAL_PRESETS : ZC_MODAL_NONE;
                s_ui.text_edit_target = ZC_TEXT_TARGET_NONE;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCModalCard"), x, y)) return;
        }
#ifdef ZC_MOBILE_UI
        if (!pt_in_elem(CLAY_ID("ZCModalCard"), x, y)) {
            s_ui.open_modal = ZC_MODAL_NONE;
        }
#endif
        return;
    }

    /* 2. Open Menu Bar Dropdowns */
    if (s_ui.open_menu != ZC_OPEN_MENU_NONE) {
        if (s_ui.open_menu == ZC_OPEN_MENU_FILE) {
            if (pt_in_elem(CLAY_ID("ZCMFileBrowse"), x, y)) {
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                set_act_simple(out_act, ZC_ACT_BROWSE);
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMFilePatch"), x, y)) {
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                if (!s_ui.busy) advance_patch_pipeline_unlocked(0, out_act, NULL);
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMFileRestore"), x, y)) {
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                if (!s_ui.busy) trigger_restore_flow_unlocked(out_act);
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMFileLaunch"), x, y)) {
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                set_act_simple(out_act, ZC_ACT_LAUNCH);
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMFileExit"), x, y)) {
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                set_act_simple(out_act, ZC_ACT_EXIT);
                return;
            }
        } else if (s_ui.open_menu == ZC_OPEN_MENU_VIEW) {
            if (pt_in_elem(CLAY_ID("ZCMViewTheme"), x, y)) {
                s_ui.show_view_theme_sub = !s_ui.show_view_theme_sub;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMViewLight"), x, y)) {
                s_ui.theme_pref = ZC_THEME_PREF_LIGHT;
                sync_resolved_theme_unlocked();
                save_config_unlocked();
                s_ui.show_view_theme_sub = false;
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMViewDark"), x, y)) {
                s_ui.theme_pref = ZC_THEME_PREF_DARK;
                sync_resolved_theme_unlocked();
                save_config_unlocked();
                s_ui.show_view_theme_sub = false;
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMViewSystem"), x, y)) {
                s_ui.theme_pref = ZC_THEME_PREF_SYSTEM;
                sync_resolved_theme_unlocked();
                save_config_unlocked();
                s_ui.show_view_theme_sub = false;
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMViewToggle"), x, y)) {
                s_ui.theme_pref = (s_ui.theme == ZC_THEME_DARK) ? ZC_THEME_PREF_LIGHT : ZC_THEME_PREF_DARK;
                sync_resolved_theme_unlocked();
                save_config_unlocked();
                s_ui.show_view_theme_sub = false;
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                return;
            }
        } else if (s_ui.open_menu == ZC_OPEN_MENU_SETTINGS) {
            if (pt_in_elem(CLAY_ID("ZCMSetPrefs"), x, y)) {
                open_preferences_modal_unlocked();
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMSetPresets"), x, y)) {
                open_presets_modal_unlocked();
                return;
            }
        } else if (s_ui.open_menu == ZC_OPEN_MENU_HELP) {
            if (pt_in_elem(CLAY_ID("ZCMHelpKeys"), x, y)) {
                s_ui.show_help_autoupd_sub = false;
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                s_ui.open_modal = ZC_MODAL_SHORTCUTS;
                s_ui.modal_scroll_y = 0.0f;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMHelpCheckUpd"), x, y)) {
                s_ui.show_help_autoupd_sub = false;
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                s_ui.open_modal = ZC_MODAL_UPDATES;
                s_ui.modal_scroll_y = 0.0f;
                if (s_ui.upd_state != 1 && s_ui.upd_state != 5) {
                    s_ui.upd_state = 1;
                    snprintf(s_ui.upd_status_msg, sizeof(s_ui.upd_status_msg), "Connecting to GitHub & GitLab Releases...");
                    out_act->kind = ZC_ACT_CHECK_UPDATES;
                    out_act->is_manual = true;
                }
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMHelpAutoUpd"), x, y)) {
                s_ui.show_help_autoupd_sub = !s_ui.show_help_autoupd_sub;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMHelpAutoOff"), x, y)) {
                s_ui.auto_update_mode = 0; save_config_unlocked();
                s_ui.show_help_autoupd_sub = false;
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                log_unlocked("[UPDATE] Auto-Update mode set to Off.");
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMHelpAutoAsk"), x, y)) {
                s_ui.auto_update_mode = 1; save_config_unlocked();
                s_ui.show_help_autoupd_sub = false;
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                log_unlocked("[UPDATE] Auto-Update mode set to Always Ask.");
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMHelpAutoOn"), x, y)) {
                s_ui.auto_update_mode = 2; save_config_unlocked();
                s_ui.show_help_autoupd_sub = false;
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                log_unlocked("[UPDATE] Auto-Update mode set to Update Automatically.");
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMHelpCoffee"), x, y)) {
                s_ui.show_help_autoupd_sub = false;
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
#ifdef ZC_MOBILE_UI
                s_ui.open_modal = ZC_MODAL_COFFEE;
                s_ui.modal_scroll_y = 0.0f;
#else
                out_act->kind = ZC_ACT_OPEN_URL;
                snprintf(out_act->url, sizeof(out_act->url), "https://ko-fi.com/rizkybayuu_/tip");
#endif
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCMHelpAbout"), x, y)) {
                s_ui.show_help_autoupd_sub = false;
                s_ui.open_menu = ZC_OPEN_MENU_NONE;
                s_ui.open_modal = ZC_MODAL_ABOUT;
                s_ui.modal_scroll_y = 0.0f;
                return;
            }
        }
        /* Allow switching top menu tab directly */
        if (pt_in_elem(CLAY_ID("ZCMenuBtnFile"), x, y))     { s_ui.show_view_theme_sub = false; s_ui.show_help_autoupd_sub = false; s_ui.open_menu = (s_ui.open_menu == ZC_OPEN_MENU_FILE)     ? ZC_OPEN_MENU_NONE : ZC_OPEN_MENU_FILE;     return; }
        if (pt_in_elem(CLAY_ID("ZCMenuBtnView"), x, y))     { s_ui.show_view_theme_sub = false; s_ui.show_help_autoupd_sub = false; s_ui.open_menu = (s_ui.open_menu == ZC_OPEN_MENU_VIEW)     ? ZC_OPEN_MENU_NONE : ZC_OPEN_MENU_VIEW;     return; }
        if (pt_in_elem(CLAY_ID("ZCMenuBtnSettings"), x, y)) { s_ui.show_view_theme_sub = false; s_ui.show_help_autoupd_sub = false; s_ui.open_menu = (s_ui.open_menu == ZC_OPEN_MENU_SETTINGS) ? ZC_OPEN_MENU_NONE : ZC_OPEN_MENU_SETTINGS; return; }
        if (pt_in_elem(CLAY_ID("ZCMenuBtnHelp"), x, y))     { s_ui.show_view_theme_sub = false; s_ui.show_help_autoupd_sub = false; s_ui.open_menu = (s_ui.open_menu == ZC_OPEN_MENU_HELP)     ? ZC_OPEN_MENU_NONE : ZC_OPEN_MENU_HELP;     return; }

        s_ui.show_view_theme_sub = false;
        s_ui.show_help_autoupd_sub = false;
        s_ui.open_menu = ZC_OPEN_MENU_NONE;
        return;
    }

    /* 3. Open Resolution / Ball Spheres Dropdowns */
    if (s_ui.open_dropdown != ZC_DROPDOWN_NONE) {
        if (s_ui.open_dropdown == ZC_DROPDOWN_RES) {
            if (pt_in_elem(CLAY_ID("ZCDDRes0"), x, y)) {
                s_ui.res_preset = ZC_RES_640x480;
                s_ui.custom_w = 640; s_ui.custom_h = 480;
                sanitize_omitted_components();
                save_config_unlocked();
                s_ui.open_dropdown = ZC_DROPDOWN_NONE;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCDDRes1"), x, y)) {
                s_ui.res_preset = ZC_RES_1200x675;
                s_ui.custom_w = 1200; s_ui.custom_h = 675;
                sanitize_omitted_components();
                save_config_unlocked();
                s_ui.open_dropdown = ZC_DROPDOWN_NONE;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCDDRes2"), x, y)) {
                s_ui.res_preset = ZC_RES_CUSTOM;
                save_config_unlocked();
                s_ui.open_dropdown = ZC_DROPDOWN_NONE;
                return;
            }
        } else if (s_ui.open_dropdown == ZC_DROPDOWN_SPHERES) {
            if (pt_in_elem(CLAY_ID("ZCDDSph0"), x, y)) {
                s_ui.official_spheres = true;
                save_config_unlocked();
                s_ui.open_dropdown = ZC_DROPDOWN_NONE;
                return;
            }
            if (pt_in_elem(CLAY_ID("ZCDDSph1"), x, y)) {
                s_ui.official_spheres = false;
                save_config_unlocked();
                s_ui.open_dropdown = ZC_DROPDOWN_NONE;
                return;
            }
        }
        s_ui.open_dropdown = ZC_DROPDOWN_NONE;
        return;
    }

    /* 4. Top Menu Bar tabs */
    if (pt_in_elem(CLAY_ID("ZCMenuBtnFile"), x, y))     { s_ui.show_view_theme_sub = false; s_ui.show_help_autoupd_sub = false; s_ui.open_menu = ZC_OPEN_MENU_FILE;     return; }
    if (pt_in_elem(CLAY_ID("ZCMenuBtnView"), x, y))     { s_ui.show_view_theme_sub = false; s_ui.show_help_autoupd_sub = false; s_ui.open_menu = ZC_OPEN_MENU_VIEW;     return; }
    if (pt_in_elem(CLAY_ID("ZCMenuBtnSettings"), x, y)) { s_ui.show_view_theme_sub = false; s_ui.show_help_autoupd_sub = false; s_ui.open_menu = ZC_OPEN_MENU_SETTINGS; return; }
    if (pt_in_elem(CLAY_ID("ZCMenuBtnHelp"), x, y))     { s_ui.show_view_theme_sub = false; s_ui.show_help_autoupd_sub = false; s_ui.open_menu = ZC_OPEN_MENU_HELP;     return; }

    /* 5. Toolbar segmented switch & Theme button */
    if (pt_in_elem(CLAY_ID("ZCSegPatchOnly"), x, y)) {
        switch_mode_unlocked(false);
        return;
    }
    if (pt_in_elem(CLAY_ID("ZCSegFullGame"), x, y)) {
        switch_mode_unlocked(true);
        return;
    }
    if (pt_in_elem(CLAY_ID("ZCBtnTheme"), x, y)) {
        s_ui.theme_pref = (s_ui.theme == ZC_THEME_DARK) ? ZC_THEME_PREF_LIGHT : ZC_THEME_PREF_DARK;
        sync_resolved_theme_unlocked();
        save_config_unlocked();
        return;
    }

    /* 6. Android storage/install permission banner */
    if ((!s_ui.has_all_files_perm || !s_ui.has_install_perm) &&
        pt_in_elem(CLAY_ID("ZCBtnGrantPerm"), x, y)) {
        set_act_simple(out_act, ZC_ACT_PERMS);
        return;
    }

    /* 7. Config Card Controls */
    if (pt_in_elem(CLAY_ID("ZCBtnBrowse"), x, y)) {
        set_act_simple(out_act, ZC_ACT_BROWSE);
        return;
    }
    if (pt_in_elem(CLAY_ID("ZCInputDir"), x, y)) {
        set_act_text_edit(out_act, ZC_TEXT_TARGET_DIR,
                          "Game Folder Path", s_ui.dir_path, false);
        return;
    }
    if (pt_in_elem(CLAY_ID("ZCInputAppName"), x, y)) {
#ifndef ZC_MOBILE_UI
        s_ui.inline_wh_target = 3;
        snprintf(s_ui.inline_wh_buf, sizeof(s_ui.inline_wh_buf), "%s", s_ui.app_name);
        s_ui.caret_anim_t = 0.0f;
#else
        set_act_text_edit(out_act, ZC_TEXT_TARGET_APP_NAME,
                          "Shortcut Name (Default: Zuma Deluxe)",
                          s_ui.app_name, false);
#endif
        return;
    }
    if (strcmp(s_ui.app_name, "Zuma Deluxe") != 0 && pt_in_elem(CLAY_ID("ZCBtnAppNameReset"), x, y)) {
        snprintf(s_ui.app_name, sizeof(s_ui.app_name), "Zuma Deluxe");
        s_ui.inline_wh_target = 0;
        save_config_unlocked();
#ifdef ZC_MOBILE_UI
        log_unlocked("[SHORTCUT] Home shortcut name reset to default \"Zuma Deluxe\".");
#elif defined(__APPLE__)
        log_unlocked("[APP] Output macOS app name reset to default \"Zuma Deluxe.app\".");
#else
        log_unlocked("[APPIMAGE] Output AppImage name reset to default \"Zuma Deluxe.AppImage\".");
#endif
        return;
    }
    if (!s_ui.full_game_mode) {
        if (pt_in_elem(CLAY_ID("ZCComboRes"), x, y)) {
            s_ui.open_dropdown = ZC_DROPDOWN_RES;
            return;
        }
        if (pt_in_elem(CLAY_ID("ZCInputW"), x, y)) {
#ifndef ZC_MOBILE_UI
            s_ui.inline_wh_target = 1;
            snprintf(s_ui.inline_wh_buf, sizeof(s_ui.inline_wh_buf), "%d", s_ui.custom_w);
            s_ui.caret_anim_t = 0.0f;
#else
            char buf[16];
            snprintf(buf, sizeof(buf), "%d", s_ui.custom_w);
            set_act_text_edit(out_act, ZC_TEXT_TARGET_RES_W, "Resolution Width (px)", buf, true);
#endif
            return;
        }
        if (pt_in_elem(CLAY_ID("ZCInputH"), x, y)) {
#ifndef ZC_MOBILE_UI
            s_ui.inline_wh_target = 2;
            snprintf(s_ui.inline_wh_buf, sizeof(s_ui.inline_wh_buf), "%d", s_ui.custom_h);
            s_ui.caret_anim_t = 0.0f;
#else
            char buf[16];
            snprintf(buf, sizeof(buf), "%d", s_ui.custom_h);
            set_act_text_edit(out_act, ZC_TEXT_TARGET_RES_H, "Resolution Height (px)", buf, true);
#endif
            return;
        }
        if (pt_in_elem(CLAY_ID("ZCComboSpheres"), x, y)) {
            s_ui.open_dropdown = ZC_DROPDOWN_SPHERES;
            return;
        }
        if (pt_in_elem(CLAY_ID("ZCBtnCompCheckAll"), x, y)) {
            for (int i = 0; i < ZC_COMP_COUNT; ++i) {
                if (!is_comp_omitted(i)) s_ui.comp_checked[i] = true;
            }
            save_config_unlocked();
            return;
        }
        if (pt_in_elem(CLAY_ID("ZCBtnCompDeselAll"), x, y)) {
            for (int i = 0; i < ZC_COMP_COUNT; ++i) {
                if (!is_comp_omitted(i)) s_ui.comp_checked[i] = false;
            }
            save_config_unlocked();
            return;
        }
    }

    /* Checklist box hits (check clipped inside ZCCompBox) */
    Clay_ElementData comp_box = Clay_GetElementData(CLAY_ID("ZCCompBox"));
    if (comp_box.found && pt_in_box(comp_box.boundingBox, x, y)) {
        for (int c = 0; c < ZC_COMP_CAT_COUNT; ++c) {
            if (!s_ui.full_game_mode && pt_in_elem(CLAY_IDI("ZCCatAll", c), x, y)) {
                int idxs[ZC_COMP_COUNT];
                int n = zc_collect_cat_indices(s_comp_cats[c].cat_id, idxs);
                for (int k = 0; k < n; ++k) {
                    if (!is_comp_omitted(idxs[k])) s_ui.comp_checked[idxs[k]] = true;
                }
                save_config_unlocked();
                return;
            }
            if (!s_ui.full_game_mode && pt_in_elem(CLAY_IDI("ZCCatNone", c), x, y)) {
                int idxs[ZC_COMP_COUNT];
                int n = zc_collect_cat_indices(s_comp_cats[c].cat_id, idxs);
                for (int k = 0; k < n; ++k) {
                    if (!is_comp_omitted(idxs[k])) s_ui.comp_checked[idxs[k]] = false;
                }
                save_config_unlocked();
                return;
            }
        }
        for (int i = 0; i < ZC_COMP_COUNT; ++i) {
            if (pt_in_elem(CLAY_IDI("ZCCompItem", i), x, y)) {
                s_ui.selected_comp_idx = i;
                if (!s_ui.full_game_mode && !is_comp_omitted(i)) {
                    s_ui.comp_checked[i] = !s_ui.comp_checked[i];
                    save_config_unlocked();
                }
                return;
            }
        }
    }

    /* 8. Console Copy & Clear */
    if (pt_in_elem(CLAY_ID("ZCBtnCopyLog"), x, y) && s_ui.log_count > 0) {
        s_ui.copy_feedback_timer = 1.5f;
        set_act_simple(out_act, ZC_ACT_COPY_LOG);
        return;
    }
    if (pt_in_elem(CLAY_ID("ZCBtnClearLog"), x, y) && s_ui.log_count > 0) {
        s_ui.log_count = 0;
        s_ui.console_scroll_y = 0.0f;
        s_ui.console_scroll_x = 0.0f;
        s_ui.console_max_scroll_x = 0.0f;
        return;
    }

    /* 9. Footer Actions */
    if (!s_ui.busy && pt_in_elem(CLAY_ID("ZCBtnRestore"), x, y)) {
        trigger_restore_flow_unlocked(out_act);
        return;
    }
    if (!s_ui.busy && pt_in_elem(CLAY_ID("ZCBtnLaunch"), x, y)) {
        if (s_ui.is_game_running) {
            set_act_simple(out_act, ZC_ACT_QUIT_GAME);
        } else if (s_ui.dir_status.valid) {
            set_act_simple(out_act, ZC_ACT_LAUNCH);
        }
        return;
    }
    if (!s_ui.busy && pt_in_elem(CLAY_ID("ZCBtnPatch"), x, y)) {
        advance_patch_pipeline_unlocked(0, out_act, NULL);
        return;
    }
}

static Clay_Color blend_50(Clay_Color c, Clay_Color bg) {
    return (Clay_Color){
        (c.r + bg.r) * 0.5f,
        (c.g + bg.g) * 0.5f,
        (c.b + bg.b) * 0.5f,
        255.0f
    };
}

static bool is_hov_main(Clay_ElementId id) {
    return s_ui.has_hover &&
           s_ui.open_modal == ZC_MODAL_NONE &&
           s_ui.open_menu == ZC_OPEN_MENU_NONE &&
           s_ui.open_dropdown == ZC_DROPDOWN_NONE &&
           pt_in_elem(id, s_ui.hover_lx, s_ui.hover_ly);
}

static bool is_hov_any(Clay_ElementId id) {
    return s_ui.has_hover && pt_in_elem(id, s_ui.hover_lx, s_ui.hover_ly);
}

static void compute_btn_colors(Clay_ElementId id, bool is_primary, bool is_disabled,
                               bool half_opacity, const zc_palette_t *th, bool dark,
                               Clay_Color *out_bg, Clay_Color *out_bd, Clay_Color *out_fg) {
    bool hov = !is_disabled && is_hov_main(id);
    bool prs = hov && s_ui.pointer_down;
    Clay_Color bg, bd, fg;
    if (is_disabled) {
        bg = th->card_bg;
        bd = th->card_border;
        fg = th->text_dim;
    } else if (is_primary) {
        if (dark) {
            bg = prs ? (Clay_Color){ 72, 145, 210, 255 } : (hov ? (Clay_Color){ 120, 190, 250, 255 } : th->text_accent_blue);
            bd = th->text_accent_blue;
            fg = (Clay_Color){ 12, 15, 20, 255 };
        } else {
            bg = prs ? (Clay_Color){ 18, 70, 140, 255 } : (hov ? (Clay_Color){ 40, 110, 200, 255 } : th->text_accent_blue);
            bd = th->text_accent_blue;
            fg = (Clay_Color){ 255, 255, 255, 255 };
        }
    } else {
        bg = prs ? th->btn_bg_pressed : (hov ? (dark ? (Clay_Color){ 45, 52, 64, 255 } : (Clay_Color){ 235, 240, 248, 255 }) : th->btn_bg);
        bd = hov ? th->text_accent_blue : th->btn_border;
        fg = th->btn_text;
    }
    if (half_opacity && !is_disabled) {
        bg = blend_50(bg, th->workspace_bg);
        bd = blend_50(bd, th->workspace_bg);
        fg = blend_50(fg, bg);
    }
    *out_bg = bg;
    *out_bd = bd;
    *out_fg = fg;
}

static float measure_str_px(const char *s, uint16_t font_id, uint16_t font_sz) {
    if (!s || !s[0]) return 0.0f;
    Clay_TextElementConfig cfg = { .fontId = font_id, .fontSize = font_sz };
    Clay_StringSlice sl = { .length = (int32_t)strlen(s), .chars = s, .baseChars = s };
    return zc_clay_gles_measure_text(sl, &cfg, NULL).width;
}

static void middle_ellipsize_path(const char *src, float max_px, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    if (!src || !src[0]) { out[0] = '\0'; return; }
    if (max_px < 40.0f || measure_str_px(src, ZC_FONT_MONO_REGULAR, 12) <= max_px) {
        snprintf(out, out_sz, "%s", src);
        return;
    }
    size_t len = strlen(src);
    const char *last_sep = strrchr(src, '/');
    if (!last_sep) last_sep = strrchr(src, '\\');
    size_t suf_len = (last_sep && (size_t)(last_sep - src) > 2) ? strlen(last_sep) : (len / 2);
    if (suf_len > len - 3) suf_len = len / 2;
    size_t pref_len = (len > suf_len + 4) ? (len - suf_len - 4) : 3;
    while (pref_len > 2) {
        char cand[256];
        size_t cp = pref_len;
        if (cp + 3 + suf_len >= sizeof(cand)) cp = sizeof(cand) - 4 - suf_len;
        memcpy(cand, src, cp);
        memcpy(cand + cp, "...", 3);
        snprintf(cand + cp + 3, sizeof(cand) - cp - 3, "%s", src + (len - suf_len));
        if (measure_str_px(cand, ZC_FONT_MONO_REGULAR, 12) <= max_px) {
            snprintf(out, out_sz, "%s", cand);
            return;
        }
        pref_len--;
    }
    snprintf(out, out_sz, "...%s", src + (len - suf_len));
}

static void render_menu_sep(Clay_ElementId id) {
    const zc_palette_t *th = pal();
    CLAY(id, {
        .layout = {
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(7) },
            .padding = { 20, 6, 3, 3 }
        }
    }) {
        CLAY(CLAY_IDI("ZCMenSepLn", (int)(id.id & 0xFFFF)), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
            .backgroundColor = th->bar_border
        }) {}
    }
}

static void render_menu_item_sub(Clay_ElementId id, const char *label, const char *shortcut,
                                 bool enabled, bool checked, bool has_sub, bool sub_open, bool sub_inline) {
    const zc_palette_t *th = pal();
    bool dark = (s_ui.theme == ZC_THEME_DARK);
    bool hov = enabled && (is_hov_any(id) || sub_open);
    Clay_Color row_bg = hov ? (dark ? (Clay_Color){ 38, 54, 82, 255 } : (Clay_Color){ 220, 232, 250, 255 })
                            : (Clay_Color){ 0, 0, 0, 0 };
    Clay_Color row_bd = hov ? (dark ? (Clay_Color){ 70, 110, 180, 255 } : (Clay_Color){ 140, 180, 235, 255 })
                            : (Clay_Color){ 0, 0, 0, 0 };
    Clay_Color tc = !enabled ? th->text_dim
                  : (hov ? (dark ? (Clay_Color){ 255, 255, 255, 255 } : (Clay_Color){ 10, 20, 40, 255 })
                         : (checked ? (dark ? (Clay_Color){ 100, 215, 255, 255 } : (Clay_Color){ 0, 102, 204, 255 })
                                    : th->text_primary));
    Clay_Color sc_col = !enabled ? th->text_dim
                      : (hov ? (dark ? (Clay_Color){ 180, 205, 240, 255 } : (Clay_Color){ 40, 80, 140, 255 })
                             : th->text_secondary);
    CLAY(id, {
        .layout = {
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_MENU_ITEM_H) },
            .padding = { 4, 8, 0, 0 },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
            .childGap = 2
        },
        .backgroundColor = row_bg,
        .cornerRadius = CLAY_CORNER_RADIUS(2),
        .border = hov ? (Clay_BorderElementConfig){ .width = CLAY_BORDER_OUTSIDE(1), .color = row_bd }
                      : (Clay_BorderElementConfig){0}
    }) {
        CLAY(CLAY_IDI("ZCMChk", (int)(id.id & 0xFFFF)), {
            .layout = { .sizing = { CLAY_SIZING_FIXED(18), CLAY_SIZING_FIXED(14) }, .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER } }
        }) {
            if (checked) {
                CLAY(CLAY_IDI("ZCMChkG", (int)(id.id & 0xFFFF)), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(12), CLAY_SIZING_FIXED(12) } },
                    .custom = { .customData = (void *)(uintptr_t)(dark ? 11 : 12) }
                }) {}
            }
        }
        CLAY_TEXT(cs(label), { .textColor = tc, .fontSize = 13, .fontId = checked ? ZC_FONT_BOLD : ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
        CLAY(CLAY_IDI("ZCMSp", (int)(id.id & 0xFFFF)), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
        if (shortcut && shortcut[0]) {
            CLAY_TEXT(cs(shortcut), { .textColor = sc_col, .fontSize = 12, .fontId = ZC_FONT_MONO_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
        } else if (has_sub) {
            uintptr_t sub_tag;
            if (sub_inline && sub_open) {
                sub_tag = dark ? (hov ? 17u : 7u) : (hov ? 18u : 10u);
            } else {
                sub_tag = dark ? (hov ? 15u : 13u) : (hov ? 16u : 14u);
            }
            CLAY(CLAY_IDI("ZCMSubA", (int)(id.id & 0xFFFF)), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(12), CLAY_SIZING_FIXED(14) } },
                .custom = { .customData = (void *)sub_tag }
            }) {}
        }
    }
}

static void render_menu_item_ex(Clay_ElementId id, const char *label, const char *shortcut,
                                bool enabled, bool checked, bool has_sub, bool sub_open) {
    render_menu_item_sub(id, label, shortcut, enabled, checked, has_sub, sub_open, false);
}

static void render_menu_item(Clay_ElementId id, const char *label, bool enabled, bool checked) {
    render_menu_item_ex(id, label, NULL, enabled, checked, false, false);
}

static void render_floating_caret(Clay_ElementId caret_id, bool attach_right,
                                  float off_x, float height, int16_t z_idx, Clay_Color col) {
    CLAY(caret_id, {
        .layout = { .sizing = { CLAY_SIZING_FIXED(1.5f), CLAY_SIZING_FIXED(height) } },
        .backgroundColor = col,
        .floating = {
            .attachTo = CLAY_ATTACH_TO_PARENT,
            .attachPoints = {
                .element = CLAY_ATTACH_POINT_LEFT_CENTER,
                .parent  = attach_right ? CLAY_ATTACH_POINT_RIGHT_CENTER : CLAY_ATTACH_POINT_LEFT_CENTER
            },
            .offset = { off_x, 0.0f },
            .zIndex = z_idx,
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH,
            .clipTo = CLAY_CLIP_TO_ATTACHED_PARENT
        }
    }) {}
}

static void render_pref_checkbox_ex_d(Clay_ElementId row_id, Clay_ElementId cb_id, const char *label,
                                      bool checked, float row_h, uint16_t font_sz, float fixed_w, bool disabled) {
    const zc_palette_t *th = pal();
    bool dark = (s_ui.theme == ZC_THEME_DARK);
    bool hov = !disabled && is_hov_any(row_id);
    Clay_Color row_bg = hov ? (dark ? (Clay_Color){ 45, 60, 85, 255 } : (Clay_Color){ 215, 230, 252, 255 })
                            : (Clay_Color){ 0, 0, 0, 0 };
    Clay_Color cb_bg = disabled
        ? (checked ? blend_50(th->text_accent_blue, th->card_bg) : th->bar_bg)
        : (checked ? th->text_accent_blue : (dark ? (Clay_Color){ 20, 23, 30, 255 } : (Clay_Color){ 255, 255, 255, 255 }));
    Clay_Color cb_bd = disabled
        ? th->card_border
        : (checked ? th->text_accent_blue : th->btn_border);
    Clay_Color fg = disabled
        ? th->text_dim
        : (hov ? (dark ? (Clay_Color){ 255, 255, 255, 255 } : (Clay_Color){ 10, 30, 60, 255 }) : th->text_primary);
    CLAY(row_id, {
        .layout = {
            .sizing = { (fixed_w > 0.0f) ? CLAY_SIZING_FIXED(fixed_w) : CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(row_h) },
            .padding = { 2, 4, 0, 0 },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
            .childGap = 8
        },
        .backgroundColor = row_bg,
        .cornerRadius = CLAY_CORNER_RADIUS(3)
    }) {
        CLAY(cb_id, {
            .layout = { .sizing = { CLAY_SIZING_FIXED(14), CLAY_SIZING_FIXED(14) } },
            .backgroundColor = cb_bg,
            .cornerRadius = CLAY_CORNER_RADIUS(3),
            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = cb_bd }
        }) {
            if (checked) {
                CLAY(CLAY_IDI("ZCPrefChkGlyph", cb_id.id), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) } },
                    .custom = { .customData = (void *)(uintptr_t)1 }
                }) {}
            }
        }
        CLAY_TEXT(cs(label), {
            .textColor = fg,
            .fontSize = font_sz, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE
        });
    }
}

static void render_pref_checkbox_ex(Clay_ElementId row_id, Clay_ElementId cb_id, const char *label,
                                    bool checked, float row_h, uint16_t font_sz, float fixed_w) {
    render_pref_checkbox_ex_d(row_id, cb_id, label, checked, row_h, font_sz, fixed_w, false);
}

static void render_pref_checkbox(Clay_ElementId row_id, Clay_ElementId cb_id, const char *label, bool checked) {
    render_pref_checkbox_ex(row_id, cb_id, label, checked, ZC_UI_MENU_ITEM_H, 13, 0.0f);
}

static Clay_Color log_line_color(const char *s, const zc_palette_t *th) {
    if (strstr(s, "[ERROR]") || strstr(s, "ERROR")) return th->text_accent_red;
    if (strstr(s, "[SUCCESS]") || strstr(s, "[OK]") || strstr(s, "[PASS]") || strstr(s, "[READY]")) return th->text_accent_green;
    if (strstr(s, "[WARN]")) return th->text_accent_amber;
    if (strstr(s, "[PATCH]") || strstr(s, "[ANALYZE]") || strstr(s, "[BUILD]") ||
        strstr(s, "[VERIFY]") || strstr(s, "[APK]") || strstr(s, "[APPIMAGE]") ||
        strstr(s, "[AOT]") || strstr(s, "[BACKUP]") || strstr(s, "[MODE]")) {
        return th->text_accent_blue;
    }
    return th->text_secondary;
}

static void build_config_card(bool portrait, bool is_wide_layout, float stacked_cfg_h) {
    (void)is_wide_layout;
    (void)stacked_cfg_h;
    const zc_palette_t *th = pal();
    bool dark = (s_ui.theme == ZC_THEME_DARK);
    bool locked = s_ui.full_game_mode;

    if (locked) {
        snprintf(s_ui.str_res_display, sizeof(s_ui.str_res_display),
                 "1200x675 - Zuma Compleluxe (16:9 HD) [Locked]");
    } else if (s_ui.res_preset == ZC_RES_640x480) {
        snprintf(s_ui.str_res_display, sizeof(s_ui.str_res_display),
                 "1. Vanilla Default (640x480) [Default]");
    } else if (s_ui.res_preset == ZC_RES_1200x675) {
        snprintf(s_ui.str_res_display, sizeof(s_ui.str_res_display),
                 "2. Zuma Compleluxe Standard (1200x675)");
    } else {
        snprintf(s_ui.str_res_display, sizeof(s_ui.str_res_display),
                 "3. Custom Resolution (%d x %d)", s_ui.custom_w, s_ui.custom_h);
    }

    const char *sph_label = "Zuma Compleluxe Standard Assets [Locked]";
    bool sph_locked = locked;
    if (!locked) {
        sph_label = s_ui.official_spheres
            ? "1. Official Handcrafted Extra Spheres (High Quality GIF) [Default]"
            : "2. Legacy Algorithmic Color Transformation (Palette LUT GIF)";
    }

    bool ed_w = (!locked && s_ui.inline_wh_target == 1);
    bool ed_h = (!locked && s_ui.inline_wh_target == 2);
    bool ed_app = (s_ui.inline_wh_target == 3);
    bool caret_on = (fmodf(s_ui.caret_anim_t, 1.0f) < 0.55f);
    if (ed_w) snprintf(s_ui.str_w, sizeof(s_ui.str_w), "%s", s_ui.inline_wh_buf);
    else      snprintf(s_ui.str_w, sizeof(s_ui.str_w), "%d", s_ui.custom_w);
    if (ed_h) snprintf(s_ui.str_h, sizeof(s_ui.str_h), "%s", s_ui.inline_wh_buf);
    else      snprintf(s_ui.str_h, sizeof(s_ui.str_h), "%d", s_ui.custom_h);

    Clay_ElementData dir_ed = Clay_GetElementData(CLAY_ID("ZCInputDir"));
    float dir_max_px = (dir_ed.found && dir_ed.boundingBox.width > 32.0f) ? (dir_ed.boundingBox.width - 18.0f) : 260.0f;
    middle_ellipsize_path(s_ui.dir_path, dir_max_px, s_ui.str_dir_ellip, sizeof(s_ui.str_dir_ellip));

    const char *badge_lbl = !s_ui.dir_status.valid ? "INVALID"
                            : (s_ui.dir_status.is_patched ? "PATCHED" : "READY");
    Clay_Color badge_col = !s_ui.dir_status.valid ? th->text_accent_red
                           : (s_ui.dir_status.is_patched ? th->text_accent_blue : th->text_accent_green);

#ifdef ZC_MOBILE_UI
    const float row_h = portrait ? 34.0f : 28.0f;
#else
    const float row_h = 24.0f;
#endif
    CLAY(CLAY_ID("ZCCardConfig"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = portrait
                ? (Clay_Sizing){ CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(548) }
#ifdef ZC_MOBILE_UI
                : (Clay_Sizing){ CLAY_SIZING_PERCENT(0.55f), CLAY_SIZING_GROW(0) },
#else
                : (is_wide_layout
                    ? (Clay_Sizing){ CLAY_SIZING_PERCENT(0.56f), CLAY_SIZING_GROW(0) }
                    : (Clay_Sizing){ CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(stacked_cfg_h) }),
#endif
            .padding = portrait ? (Clay_Padding){ 12, 12, 8, 10 } : (Clay_Padding){ 12, 12, 8, 12 },
            .childGap = portrait ? 7 : 6
        },
        .backgroundColor = th->card_bg,
        .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CARD),
        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border }
    }) {
        CLAY(CLAY_ID("ZCCfgHdrRow"), {
            .layout = {
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(20) },
                .childGap = 8,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            CLAY_TEXT(CLAY_STRING("PATCH CONFIGURATION"), {
                .textColor = th->text_accent_blue, .fontSize = 13, .fontId = ZC_FONT_BOLD
            });
#ifdef ZC_MOBILE_UI
            CLAY(CLAY_ID("ZCCfgHdrSp"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } }
            }) {}
            CLAY(CLAY_ID("ZCBadgeDir"), {
                .layout = {
                    .sizing = { CLAY_SIZING_FIT(58), CLAY_SIZING_FIXED(20) },
                    .padding = { 8, 8, 0, 0 },
                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                },
                .backgroundColor = badge_col,
                .cornerRadius = CLAY_CORNER_RADIUS(4)
            }) {
                CLAY_TEXT(cs(badge_lbl), {
                    .textColor = (!s_ui.dir_status.valid || !dark)
                                     ? (Clay_Color){ 255, 255, 255, 255 }
                                     : (Clay_Color){ 12, 15, 20, 255 },
                    .fontSize = 10, .fontId = ZC_FONT_BOLD
                });
            }
#endif
        }
        CLAY(CLAY_ID("ZCCfgHdrSep"), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
            .backgroundColor = th->card_border
        }) {}

        /* Folder row */
        Clay_Color inset_bg = dark ? (Clay_Color){ 18, 20, 25, 255 } : (Clay_Color){ 244, 246, 250, 255 };
        Clay_Color inset_bd = dark ? (Clay_Color){ 42, 48, 60, 255 } : (Clay_Color){ 218, 222, 230, 255 };
        Clay_Color dir_box_bg = dark ? (Clay_Color){ 20, 22, 27, 255 } : (Clay_Color){ 244, 247, 252, 255 };
        Clay_Color brw_bg, brw_bd, brw_fg;
        compute_btn_colors(CLAY_ID("ZCBtnBrowse"), false, false, false, th, dark, &brw_bg, &brw_bd, &brw_fg);
        CLAY(CLAY_ID("ZCRowFolder"), {
            .layout = {
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(row_h) },
                .childGap = 8,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
#ifndef ZC_MOBILE_UI
            CLAY(CLAY_ID("ZCLblFolder"), {
                .layout = {
                    .sizing = { CLAY_SIZING_FIXED(100), CLAY_SIZING_GROW(0) },
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY_TEXT(CLAY_STRING("Game Folder:"), {
                    .textColor = th->text_secondary, .fontSize = 13, .fontId = ZC_FONT_REGULAR
                });
            }
#endif
            CLAY(CLAY_ID("ZCInputDir"), {
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .padding = { 8, 8, 0, 0 },
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                },
                .backgroundColor = dir_box_bg,
                .cornerRadius = CLAY_CORNER_RADIUS(4),
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = is_hov_main(CLAY_ID("ZCInputDir")) ? th->text_accent_blue : th->btn_border },
                .clip = { .horizontal = true }
            }) {
                CLAY_TEXT(cs(s_ui.str_dir_ellip), {
                    .textColor = th->text_primary, .fontSize = 12, .fontId = ZC_FONT_MONO_REGULAR,
                    .wrapMode = CLAY_TEXT_WRAP_NONE
                });
            }
            CLAY(CLAY_ID("ZCBtnBrowse"), {
                .layout = {
                    .sizing = { CLAY_SIZING_FIXED(78), CLAY_SIZING_GROW(0) },
                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                },
                .backgroundColor = brw_bg,
                .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CTRL),
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = brw_bd }
            }) {
                CLAY_TEXT(CLAY_STRING("Browse..."), {
                    .textColor = brw_fg, .fontSize = 13, .fontId = ZC_FONT_REGULAR
                });
            }
#ifndef ZC_MOBILE_UI
            CLAY(CLAY_ID("ZCBadgeDir"), {
                .layout = {
                    .sizing = { CLAY_SIZING_FIXED(68), CLAY_SIZING_GROW(0) },
                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                },
                .backgroundColor = badge_col,
                .cornerRadius = CLAY_CORNER_RADIUS(4)
            }) {
                CLAY_TEXT(cs(badge_lbl), {
                    .textColor = (!s_ui.dir_status.valid || !dark)
                                     ? (Clay_Color){ 255, 255, 255, 255 }
                                     : (Clay_Color){ 12, 15, 20, 255 },
                    .fontSize = 11, .fontId = ZC_FONT_BOLD
                });
            }
#endif
        }

        /* Output App Name Row (Android: APK Name; Linux: AppImage Name -> <name>.AppImage) */
        {
            bool custom_app_name = (strcmp(s_ui.app_name, "Zuma Deluxe") != 0);
            static char s_app_disp[80];
            if (ed_app) {
                snprintf(s_app_disp, sizeof(s_app_disp), "%s", s_ui.inline_wh_buf);
            } else {
                snprintf(s_app_disp, sizeof(s_app_disp), "%s", s_ui.app_name);
            }
            Clay_Color app_bg = ed_app
                ? (dark ? (Clay_Color){ 14, 18, 24, 255 } : (Clay_Color){ 242, 247, 255, 255 })
                : dir_box_bg;
            Clay_Color app_bd = ed_app ? th->text_accent_blue
                : (is_hov_main(CLAY_ID("ZCInputAppName")) ? th->text_accent_blue : th->btn_border);
            Clay_Color rst_bg, rst_bd, rst_fg;
            compute_btn_colors(CLAY_ID("ZCBtnAppNameReset"), false, false, false, th, dark, &rst_bg, &rst_bd, &rst_fg);

            CLAY(CLAY_ID("ZCRowAppName"), {
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(row_h) },
#ifdef ZC_MOBILE_UI
                    .childGap = 6,
#else
                    .childGap = 8,
#endif
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("ZCLblAppName"), {
                    .layout = {
#ifdef ZC_MOBILE_UI
                        .sizing = { CLAY_SIZING_FIXED(82), CLAY_SIZING_GROW(0) },
#else
                        .sizing = { CLAY_SIZING_FIXED(100), CLAY_SIZING_GROW(0) },
#endif
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    }
                }) {
                    CLAY_TEXT(CLAY_STRING(
#ifdef ZC_MOBILE_UI
                        "Shortcut Name:"
#else
                        "App Name:"
#endif
                    ), {
                        .textColor = th->text_secondary, .fontSize = 13, .fontId = ZC_FONT_REGULAR
                    });
                }
                CLAY(CLAY_ID("ZCInputAppName"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                        .padding = { 8, 8, 0, 0 },
                        .childGap = 4,
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = app_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CTRL),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = app_bd },
                    .clip = { .horizontal = true }
                }) {
                    CLAY(CLAY_ID("ZCInputAppNameTxt"), {
                        .layout = {
                            .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) },
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        }
                    }) {
                        CLAY_TEXT(cs(s_app_disp), {
                            .textColor = ed_app ? th->text_accent_blue : th->text_primary,
                            .fontSize = 12, .fontId = ZC_FONT_MONO_REGULAR,
                            .wrapMode = CLAY_TEXT_WRAP_NONE
                        });
                        if (ed_app && caret_on) {
                            render_floating_caret(CLAY_ID("ZCInputAppNameCaret"), true,
                                                  s_app_disp[0] ? 1.0f : 0.0f, 14.0f, 2, th->text_accent_blue);
                        }
                    }
                    CLAY(CLAY_ID("ZCAppNameSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                    CLAY_TEXT(CLAY_STRING(
#ifdef __ANDROID__
                        ".apk"
#elif defined(__APPLE__) && defined(TARGET_OS_IOS) && TARGET_OS_IOS
                        ".ipa"
#elif defined(__APPLE__)
                        ".app"
#else
                        ".AppImage"
#endif
                    ), {
                        .textColor = th->text_dim, .fontSize = 12, .fontId = ZC_FONT_MONO_REGULAR,
                        .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
                if (custom_app_name) {
                    CLAY(CLAY_ID("ZCBtnAppNameReset"), {
                        .layout = {
                            .sizing = { CLAY_SIZING_FIT(54), CLAY_SIZING_GROW(0) },
                            .padding = { 8, 8, 0, 0 },
                            .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                        },
                        .backgroundColor = rst_bg,
                        .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CTRL),
                        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = rst_bd }
                    }) {
                        CLAY_TEXT(CLAY_STRING("Reset"), {
                            .textColor = th->text_accent_blue, .fontSize = 12, .fontId = ZC_FONT_BOLD
                        });
                    }
                }
            }
        }

        /* Resolution Row */
        {
            bool hov_res = !locked && is_hov_main(CLAY_ID("ZCComboRes"));
            bool open_res = (!locked && s_ui.open_dropdown == ZC_DROPDOWN_RES);
            Clay_Color combo_bg = dark ? (Clay_Color){ 36, 40, 48, 255 } : (Clay_Color){ 255, 255, 255, 255 };
            Clay_Color combo_bd = dark
                ? (open_res ? th->text_accent_blue : (hov_res ? (Clay_Color){ 90, 100, 118, 255 } : (Clay_Color){ 70, 78, 92, 255 }))
                : (open_res ? th->text_accent_blue : (hov_res ? (Clay_Color){ 140, 150, 165, 255 } : (Clay_Color){ 175, 182, 194, 255 }));
            Clay_Color combo_fg = locked
                ? (dark ? (Clay_Color){ 105, 112, 126, 255 } : (Clay_Color){ 150, 156, 168, 255 })
                : th->text_primary;

            Clay_Color w_bg = locked
                ? (dark ? (Clay_Color){ 26, 30, 38, 255 } : (Clay_Color){ 232, 236, 242, 255 })
                : (ed_w ? (dark ? (Clay_Color){ 14, 18, 24, 255 } : (Clay_Color){ 242, 247, 255, 255 })
                        : (dark ? (Clay_Color){ 20, 23, 28, 255 } : (Clay_Color){ 255, 255, 255, 255 }));
            Clay_Color w_bd = locked ? (dark ? (Clay_Color){ 55, 62, 75, 255 } : (Clay_Color){ 175, 182, 192, 255 })
                                     : (ed_w ? th->text_accent_blue : th->card_border);
            Clay_Color h_bg = locked
                ? (dark ? (Clay_Color){ 26, 30, 38, 255 } : (Clay_Color){ 232, 236, 242, 255 })
                : (ed_h ? (dark ? (Clay_Color){ 14, 18, 24, 255 } : (Clay_Color){ 242, 247, 255, 255 })
                        : (dark ? (Clay_Color){ 20, 23, 28, 255 } : (Clay_Color){ 255, 255, 255, 255 }));
            Clay_Color h_bd = locked ? (dark ? (Clay_Color){ 55, 62, 75, 255 } : (Clay_Color){ 175, 182, 192, 255 })
                                     : (ed_h ? th->text_accent_blue : th->card_border);

            CLAY(CLAY_ID("ZCRowRes"), {
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(row_h) },
#ifdef ZC_MOBILE_UI
                    .childGap = 6,
#else
                    .childGap = 8,
#endif
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("ZCLblRes"), {
                    .layout = {
#ifdef ZC_MOBILE_UI
                        .sizing = { CLAY_SIZING_FIXED(82), CLAY_SIZING_GROW(0) },
#else
                        .sizing = { CLAY_SIZING_FIXED(100), CLAY_SIZING_GROW(0) },
#endif
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    }
                }) {
                    CLAY_TEXT(CLAY_STRING("Resolution:"), {
                        .textColor = locked ? th->text_dim : th->text_secondary, .fontSize = 13, .fontId = ZC_FONT_REGULAR
                    });
                }
                CLAY(CLAY_ID("ZCComboRes"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = combo_bg,
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = combo_bd }
                }) {
                    CLAY(CLAY_ID("ZCComboResTxt"), {
                        .layout = {
                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                            .padding = { 8, 6, 0, 0 },
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        },
                        .clip = { .horizontal = true }
                    }) {
                        CLAY_TEXT(cs(s_ui.str_res_display), {
                            .textColor = combo_fg, .fontSize = 13, .fontId = ZC_FONT_REGULAR,
                            .wrapMode = CLAY_TEXT_WRAP_NONE
                        });
                    }
                    if (!locked) {
                        CLAY(CLAY_ID("ZCComboResSep"), {
                            .layout = { .sizing = { CLAY_SIZING_FIXED(1), CLAY_SIZING_FIXED(row_h - 6.0f) } },
                            .backgroundColor = combo_bd
                        }) {}
                        CLAY(CLAY_ID("ZCComboResArr"), {
                            .layout = { .sizing = { CLAY_SIZING_FIXED(18), CLAY_SIZING_GROW(0) } },
                            .custom = { .customData = (void *)(uintptr_t)(dark ? 7 : 10) }
                        }) {}
                    }
                }
                CLAY(CLAY_ID("ZCInputW"), {
                    .layout = {
#ifdef ZC_MOBILE_UI
                        .sizing = { CLAY_SIZING_FIXED(54), CLAY_SIZING_GROW(0) },
#else
                        .sizing = { CLAY_SIZING_FIXED(66), CLAY_SIZING_GROW(0) },
#endif
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = w_bg,
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = w_bd },
                    .clip = { .horizontal = true }
                }) {
                    CLAY(CLAY_ID("ZCInputWTxt"), {
                        .layout = {
                            .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) },
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        }
                    }) {
                        CLAY_TEXT(cs(s_ui.str_w), {
                            .textColor = locked ? th->text_dim : (ed_w ? th->text_accent_blue : th->text_primary),
                            .fontSize = 12, .fontId = ZC_FONT_MONO_REGULAR,
                            .wrapMode = CLAY_TEXT_WRAP_NONE
                        });
                        if (ed_w && caret_on) {
                            render_floating_caret(CLAY_ID("ZCInputWCaret"), true,
                                                  s_ui.str_w[0] ? 1.0f : -0.75f, 14.0f, 2, th->text_accent_blue);
                        }
                    }
                }
                CLAY_TEXT(CLAY_STRING("x"), { .textColor = locked ? th->text_dim : th->text_secondary, .fontSize = 13, .fontId = ZC_FONT_REGULAR });
                CLAY(CLAY_ID("ZCInputH"), {
                    .layout = {
#ifdef ZC_MOBILE_UI
                        .sizing = { CLAY_SIZING_FIXED(54), CLAY_SIZING_GROW(0) },
#else
                        .sizing = { CLAY_SIZING_FIXED(66), CLAY_SIZING_GROW(0) },
#endif
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = h_bg,
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = h_bd },
                    .clip = { .horizontal = true }
                }) {
                    CLAY(CLAY_ID("ZCInputHTxt"), {
                        .layout = {
                            .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) },
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        }
                    }) {
                        CLAY_TEXT(cs(s_ui.str_h), {
                            .textColor = locked ? th->text_dim : (ed_h ? th->text_accent_blue : th->text_primary),
                            .fontSize = 12, .fontId = ZC_FONT_MONO_REGULAR,
                            .wrapMode = CLAY_TEXT_WRAP_NONE
                        });
                        if (ed_h && caret_on) {
                            render_floating_caret(CLAY_ID("ZCInputHCaret"), true,
                                                  s_ui.str_h[0] ? 1.0f : -0.75f, 14.0f, 2, th->text_accent_blue);
                        }
                    }
                }
            }
        }

        /* Ball Spheres Row */
        {
            bool hov_sph = !sph_locked && is_hov_main(CLAY_ID("ZCComboSpheres"));
            bool open_sph = (!sph_locked && s_ui.open_dropdown == ZC_DROPDOWN_SPHERES);
            Clay_Color combo_bg = dark ? (Clay_Color){ 36, 40, 48, 255 } : (Clay_Color){ 255, 255, 255, 255 };
            Clay_Color combo_bd = dark
                ? (open_sph ? th->text_accent_blue : (hov_sph ? (Clay_Color){ 90, 100, 118, 255 } : (Clay_Color){ 70, 78, 92, 255 }))
                : (open_sph ? th->text_accent_blue : (hov_sph ? (Clay_Color){ 140, 150, 165, 255 } : (Clay_Color){ 175, 182, 194, 255 }));
            Clay_Color combo_fg = sph_locked
                ? (dark ? (Clay_Color){ 105, 112, 126, 255 } : (Clay_Color){ 150, 156, 168, 255 })
                : th->text_primary;

            CLAY(CLAY_ID("ZCRowSpheres"), {
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(row_h) },
#ifdef ZC_MOBILE_UI
                    .childGap = 6,
#else
                    .childGap = 8,
#endif
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("ZCLblSpheres"), {
                    .layout = {
#ifdef ZC_MOBILE_UI
                        .sizing = { CLAY_SIZING_FIXED(82), CLAY_SIZING_GROW(0) },
#else
                        .sizing = { CLAY_SIZING_FIXED(100), CLAY_SIZING_GROW(0) },
#endif
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    }
                }) {
                    CLAY_TEXT(CLAY_STRING("Ball Spheres:"), {
                        .textColor = sph_locked ? th->text_dim : th->text_secondary,
                        .fontSize = 13, .fontId = ZC_FONT_REGULAR
                    });
                }
                CLAY(CLAY_ID("ZCComboSpheres"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = combo_bg,
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = combo_bd }
                }) {
                    CLAY(CLAY_ID("ZCComboSphTxt"), {
                        .layout = {
                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                            .padding = { 8, 6, 0, 0 },
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        },
                        .clip = { .horizontal = true }
                    }) {
                        CLAY_TEXT(cs(sph_label), {
                            .textColor = combo_fg, .fontSize = 13, .fontId = ZC_FONT_REGULAR,
                            .wrapMode = CLAY_TEXT_WRAP_NONE
                        });
                    }
                    if (!sph_locked) {
                        CLAY(CLAY_ID("ZCComboSphSep"), {
                            .layout = { .sizing = { CLAY_SIZING_FIXED(1), CLAY_SIZING_FIXED(row_h - 6.0f) } },
                            .backgroundColor = combo_bd
                        }) {}
                        CLAY(CLAY_ID("ZCComboSphArr"), {
                            .layout = { .sizing = { CLAY_SIZING_FIXED(18), CLAY_SIZING_GROW(0) } },
                            .custom = { .customData = (void *)(uintptr_t)(dark ? 7 : 10) }
                        }) {}
                    }
                }
            }
        }

        /* Component Header + Dynamic Legend + Check All / Deselect All */
        {
            const char *leg_names[5] = { "Core", "Dependent", "Companion", "Optional", "Omitted" };
            Clay_Color leg_cols[5] = {
                comp_type_color(ZC_COMP_TYPE_CORE, false, dark),
                comp_type_color(ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, dark),
                comp_type_color(ZC_COMP_TYPE_DEPENDENT_VISUAL, false, dark),
                comp_type_color(ZC_COMP_TYPE_OPTIONAL, false, dark),
                comp_type_color(ZC_COMP_TYPE_OPTIONAL, true, dark)
            };
            int leg_cnt = s_ui.is_lite ? 5 : 4;
            Clay_Color ca_bg, ca_bd, ca_fg, da_bg, da_bd, da_fg;
            compute_btn_colors(CLAY_ID("ZCBtnCompCheckAll"), false, locked, false, th, dark, &ca_bg, &ca_bd, &ca_fg);
            compute_btn_colors(CLAY_ID("ZCBtnCompDeselAll"), false, locked, false, th, dark, &da_bg, &da_bd, &da_fg);

#ifndef ZC_MOBILE_UI
            Clay_ElementData hdr_ed = Clay_GetElementData(CLAY_ID("ZCRowCompHeader"));
            float hdr_w = (hdr_ed.found && hdr_ed.boundingBox.width > 200.0f) ? hdr_ed.boundingBox.width : 540.0f;
            float avail_leg_w = hdr_w - 134.0f - 78.0f - 88.0f - 16.0f;
            float used_leg_w = 0.0f;

            CLAY(CLAY_ID("ZCRowCompHeader"), {
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(22) },
                    .childGap = 6,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY_TEXT(CLAY_STRING("Patch Components:"), {
                    .textColor = th->text_secondary, .fontSize = 13, .fontId = ZC_FONT_REGULAR,
                    .wrapMode = CLAY_TEXT_WRAP_NONE
                });
                for (int l = 0; l < leg_cnt; ++l) {
                    float iw = 14.0f + measure_str_px(leg_names[l], ZC_FONT_MONO_REGULAR, 11) + 6.0f;
                    if (used_leg_w + iw > avail_leg_w) break;
                    used_leg_w += iw;
                    CLAY(CLAY_IDI("ZCLeg", l), {
                        .layout = { .childGap = 3, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                    }) {
                        CLAY(CLAY_IDI("ZCLegDot", l), {
                            .layout = { .sizing = { CLAY_SIZING_FIXED(7), CLAY_SIZING_FIXED(l == 4 ? 2 : 7) } },
                            .backgroundColor = leg_cols[l],
                            .cornerRadius = CLAY_CORNER_RADIUS(2)
                        }) {}
                        CLAY_TEXT(cs(leg_names[l]), {
                            .textColor = th->text_dim, .fontSize = 11, .fontId = ZC_FONT_MONO_REGULAR,
                            .wrapMode = CLAY_TEXT_WRAP_NONE
                        });
                    }
                }
                CLAY(CLAY_ID("ZCSpacerCH"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                CLAY(CLAY_ID("ZCBtnCompCheckAll"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIXED(76), CLAY_SIZING_FIXED(20) },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = ca_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CTRL),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = ca_bd }
                }) {
                    CLAY_TEXT(CLAY_STRING("Check All"), {
                        .textColor = ca_fg, .fontSize = 12, .fontId = ZC_FONT_REGULAR,
                        .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
                CLAY(CLAY_ID("ZCBtnCompDeselAll"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIXED(86), CLAY_SIZING_FIXED(20) },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = da_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CTRL),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = da_bd }
                }) {
                    CLAY_TEXT(CLAY_STRING("Deselect All"), {
                        .textColor = da_fg, .fontSize = 12, .fontId = ZC_FONT_REGULAR,
                        .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
            }
#else
            CLAY(CLAY_ID("ZCRowCompHeader"), {
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(portrait ? 28 : 24) },
                    .childGap = 6,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY_TEXT(CLAY_STRING("Patch Components:"), {
                    .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_BOLD
                });
                CLAY(CLAY_ID("ZCSpacerCH"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                CLAY(CLAY_ID("ZCBtnCompCheckAll"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIT(74), CLAY_SIZING_FIXED(ZC_UI_MINI_BTN_H(portrait)) },
                        .padding = { 8, 8, 0, 0 },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = ca_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CTRL),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = ca_bd }
                }) {
                    CLAY_TEXT(CLAY_STRING("Check All"), {
                        .textColor = ca_fg, .fontSize = 11, .fontId = ZC_FONT_REGULAR
                    });
                }
                CLAY(CLAY_ID("ZCBtnCompDeselAll"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIT(82), CLAY_SIZING_FIXED(ZC_UI_MINI_BTN_H(portrait)) },
                        .padding = { 8, 8, 0, 0 },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = da_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CTRL),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = da_bd }
                }) {
                    CLAY_TEXT(CLAY_STRING("Deselect All"), {
                        .textColor = da_fg, .fontSize = 11, .fontId = ZC_FONT_REGULAR
                    });
                }
            }

            /* Color Legend Bar */
            CLAY(CLAY_ID("ZCRowLegend"), {
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(18) },
                    .childGap = 10,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                for (int l = 0; l < leg_cnt; ++l) {
                    CLAY(CLAY_IDI("ZCLeg", l), {
                        .layout = { .childGap = 4, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                    }) {
                        CLAY(CLAY_IDI("ZCLegDot", l), {
                            .layout = { .sizing = { CLAY_SIZING_FIXED(8), CLAY_SIZING_FIXED(l == 4 ? 2 : 8) } },
                            .backgroundColor = leg_cols[l],
                            .cornerRadius = CLAY_CORNER_RADIUS(2)
                        }) {}
                        CLAY_TEXT(cs(leg_names[l]), {
                            .textColor = th->text_dim, .fontSize = 10, .fontId = ZC_FONT_REGULAR
                        });
                    }
                }
            }
#endif
        }

        /* 140-item Scrollable Checklist + Proportional Vertical Scrollbar */
        CLAY(CLAY_ID("ZCCompFrame"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(0), portrait ? CLAY_SIZING_GROW(120) : CLAY_SIZING_GROW(0) },
                .padding = { 3, 3, 3, 3 },
                .childGap = 4
            },
            .backgroundColor = inset_bg,
            .cornerRadius = CLAY_CORNER_RADIUS(4),
            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = inset_bd }
        }) {
            CLAY(CLAY_ID("ZCCompBox"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .padding = { 0, 0, 0, 2 },
                    .childGap = portrait ? 2 : 0
                },
                .clip = { .vertical = true, .childOffset = { 0, -s_ui.comp_scroll_y } }
            }) {
                for (int c = 0; c < ZC_COMP_CAT_COUNT; ++c) {
                    int cat_id = s_comp_cats[c].cat_id;
                    bool is_cat3_omitted = (cat_id == 3 && s_ui.custom_w == 640 && s_ui.custom_h == 480);
                    bool cat_btn_locked = locked || is_cat3_omitted;
                    const char *cat_title = is_cat3_omitted
                        ? "imagescustomres/ (Omitted - native images/ already match 640x480)"
                        : s_comp_cats[c].title;
                    Clay_Color cat_bg = dark ? (Clay_Color){ 28, 32, 42, 255 } : (Clay_Color){ 228, 233, 242, 255 };
                    Clay_Color cat_all_bg, cat_all_bd, cat_all_fg, cat_none_bg, cat_none_bd, cat_none_fg;
                    compute_btn_colors(CLAY_IDI("ZCCatAll", c), false, cat_btn_locked, false, th, dark, &cat_all_bg, &cat_all_bd, &cat_all_fg);
                    compute_btn_colors(CLAY_IDI("ZCCatNone", c), false, cat_btn_locked, false, th, dark, &cat_none_bg, &cat_none_bd, &cat_none_fg);

                    int idxs[ZC_COMP_COUNT];
                    int n = zc_collect_cat_indices(cat_id, idxs);
                    CLAY(CLAY_IDI("ZCCatHdr", c), {
                        .layout = {
                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_CAT_HDR_H) },
                            .padding = { 6, 4, 0, 0 },
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                            .childGap = 4
                        },
                        .backgroundColor = cat_bg
                    }) {
                        CLAY(CLAY_IDI("ZCCatTitleWrap", c), {
                            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                            .clip = { .horizontal = true }
                        }) {
                            CLAY_TEXT(cs(cat_title), {
                                .textColor = cat_btn_locked ? th->text_dim : th->text_accent_blue,
                                .fontSize = 12, .fontId = ZC_FONT_BOLD, .wrapMode = CLAY_TEXT_WRAP_NONE
                            });
                        }
                        CLAY(CLAY_IDI("ZCCatAll", c), {
                            .layout = {
                                .sizing = { CLAY_SIZING_FIXED(ZC_UI_CAT_BTN_W), CLAY_SIZING_FIXED(ZC_UI_CAT_BTN_H) },
                                .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                            },
                            .backgroundColor = cat_all_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(3),
                            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = cat_all_bd }
                        }) {
                            CLAY_TEXT(CLAY_STRING("All"), { .textColor = cat_all_fg, .fontSize = 11, .fontId = ZC_FONT_MONO_REGULAR });
                        }
                        CLAY(CLAY_IDI("ZCCatNone", c), {
                            .layout = {
                                .sizing = { CLAY_SIZING_FIXED(ZC_UI_CAT_BTN_W), CLAY_SIZING_FIXED(ZC_UI_CAT_BTN_H) },
                                .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                            },
                            .backgroundColor = cat_none_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(3),
                            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = cat_none_bd }
                        }) {
                            CLAY_TEXT(CLAY_STRING("None"), { .textColor = cat_none_fg, .fontSize = 11, .fontId = ZC_FONT_MONO_REGULAR });
                        }
                    }

                    for (int k = 0; k < n; ++k) {
                        int idx = idxs[k];
                        bool omitted = is_comp_omitted(idx);
                        bool chk = omitted ? false : s_ui.comp_checked[idx];
                        Clay_Color accent = comp_type_color(g_comp_metas[idx].type, omitted, dark);
                        if (locked && !omitted) {
                            if (dark) { accent.r *= 0.5f; accent.g *= 0.5f; accent.b *= 0.5f; }
                            else      { accent.r = 128.0f + accent.r * 0.5f; accent.g = 128.0f + accent.g * 0.5f; accent.b = 128.0f + accent.b * 0.5f; }
                        }
                        Clay_Color cb_bg = omitted
                            ? (dark ? (Clay_Color){ 26, 29, 36, 255 } : (Clay_Color){ 230, 233, 238, 255 })
                            : (locked
                                ? (dark ? (Clay_Color){ 26, 30, 38, 255 } : (Clay_Color){ 232, 236, 242, 255 })
                                : (chk ? accent : (dark ? (Clay_Color){ 20, 23, 30, 255 } : (Clay_Color){ 255, 255, 255, 255 })));
                        Clay_Color cb_bd = (omitted || locked)
                            ? (dark ? (Clay_Color){ 55, 62, 75, 255 } : (Clay_Color){ 175, 182, 192, 255 })
                            : accent;
                        bool is_hov = (s_ui.hovered_comp_idx == idx) || (s_ui.selected_comp_idx == idx);
                        Clay_Color row_bg = is_hov
                            ? (dark ? (Clay_Color){ 32, 37, 48, 255 } : (Clay_Color){ 232, 237, 246, 255 })
                            : (Clay_Color){ 0, 0, 0, 0 };
                        uintptr_t glyph_tag = omitted ? 2 : (locked ? (dark ? 8 : 9) : 1);

                        CLAY(CLAY_IDI("ZCCompItem", idx), {
                            .layout = {
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_COMP_ITEM_H) },
                                .padding = { 6, 6, 0, 0 },
                                .childGap = 8,
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                            },
                            .backgroundColor = row_bg
                        }) {
                            CLAY(CLAY_IDI("ZCCb", idx), {
                                .layout = { .sizing = { CLAY_SIZING_FIXED(ZC_UI_CB_SZ), CLAY_SIZING_FIXED(ZC_UI_CB_SZ) } },
                                .backgroundColor = cb_bg,
                                .cornerRadius = CLAY_CORNER_RADIUS(3),
                                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = cb_bd }
                            }) {
                                if (omitted || chk) {
                                    CLAY(CLAY_IDI("ZCCbGlyph", idx), {
                                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) } },
                                        .custom = { .customData = (void *)glyph_tag }
                                    }) {}
                                }
                            }
                            CLAY_TEXT(cs(g_comp_metas[idx].name), {
                                .textColor = (omitted || locked) ? th->text_dim : th->text_primary,
                                .fontSize = 13, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE
                            });
                            CLAY(CLAY_IDI("ZCCSp", idx), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                            const char *rtag = omitted
                                ? ((s_ui.custom_w == 640 && s_ui.custom_h == 480 && g_comp_metas[idx].category == 3)
                                   ? "[Omitted (640x480)]" : "[Omitted in Lite]")
                                : g_comp_metas[idx].cat_name;
                            CLAY_TEXT(cs(rtag), {
                                .textColor = th->text_dim, .fontSize = 11, .fontId = ZC_FONT_MONO_REGULAR,
                                .wrapMode = CLAY_TEXT_WRAP_NONE
                            });
                        }
                    }
                }
            }

            /* Checklist Vertical Scrollbar */
            {
                Clay_Color sb_track_bg = dark ? (Clay_Color){ 25, 28, 35, 255 } : (Clay_Color){ 232, 236, 242, 255 };
                bool need_csb = (s_ui.comp_content_h > s_ui.comp_view_h + 2.0f && s_ui.comp_view_h > 24.0f);
                Clay_ElementData tr_ed = Clay_GetElementData(CLAY_ID("ZCCompSBTrack"));
                float def_ch = (s_ui.comp_view_h > 20.0f) ? s_ui.comp_view_h : 120.0f;
                float track_h = (tr_ed.found && tr_ed.boundingBox.height > 20.0f) ? tr_ed.boundingBox.height : def_ch;
                float ratio = need_csb ? (s_ui.comp_view_h / s_ui.comp_content_h) : 1.0f;
                float thumb_h = track_h * ratio;
                if (thumb_h < 20.0f) thumb_h = 20.0f;
                if (thumb_h > track_h) thumb_h = track_h;
                float max_c = s_ui.comp_content_h - s_ui.comp_view_h;
                float thumb_top = (need_csb && max_c > 0.0f) ? (s_ui.comp_scroll_y / max_c) * (track_h - thumb_h) : 0.0f;
                bool hov_th = is_hov_main(CLAY_ID("ZCCompSBThumb")) || (s_ui.scroll_drag_kind == 1);
                Clay_Color thumb_col = hov_th
                    ? (dark ? (Clay_Color){ 95, 105, 125, 255 } : (Clay_Color){ 140, 148, 160, 255 })
                    : (dark ? (Clay_Color){ 65, 75, 90, 255 } : (Clay_Color){ 175, 182, 195, 255 });

                CLAY(CLAY_ID("ZCCompSBTrack"), {
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { CLAY_SIZING_FIXED(6), CLAY_SIZING_GROW(0) }
                    },
                    .backgroundColor = sb_track_bg
                }) {
                    if (need_csb) {
                        CLAY(CLAY_ID("ZCCompSBThumb"), {
                            .layout = { .sizing = { CLAY_SIZING_FIXED(6), CLAY_SIZING_FIXED(thumb_h) } },
                            .backgroundColor = thumb_col,
                            .cornerRadius = CLAY_CORNER_RADIUS(3),
                            .floating = {
                                .attachTo = CLAY_ATTACH_TO_PARENT,
                                .attachPoints = { .element = CLAY_ATTACH_POINT_LEFT_TOP, .parent = CLAY_ATTACH_POINT_LEFT_TOP },
                                .offset = { 0, thumb_top },
                                .clipTo = CLAY_CLIP_TO_ATTACHED_PARENT,
                                .zIndex = 5
                            }
                        }) {}
                    }
                }
            }
        }

        /* Tooltip Detail Bar */
        int tip_idx = (s_ui.hovered_comp_idx >= 0 && s_ui.hovered_comp_idx < ZC_COMP_COUNT)
            ? s_ui.hovered_comp_idx : s_ui.selected_comp_idx;
        Clay_Color tip_dot_col = th->text_dim;
        Clay_Color tip_text_col = th->text_dim;
        if (s_ui.full_game_mode) {
            tip_dot_col = th->text_accent_blue;
            tip_text_col = th->text_accent_blue;
            snprintf(s_ui.str_tooltip, sizeof(s_ui.str_tooltip),
                     "Full-Game Mode Active: Standard Compleluxe configuration with bundled assets is locked.");
        } else if (tip_idx >= 0 && tip_idx < ZC_COMP_COUNT) {
            tip_dot_col = comp_type_color(g_comp_metas[tip_idx].type, is_comp_omitted(tip_idx), dark);
            tip_text_col = th->text_primary;
            if (s_ui.custom_w == 640 && s_ui.custom_h == 480 && g_comp_metas[tip_idx].category == 3) {
                snprintf(s_ui.str_tooltip, sizeof(s_ui.str_tooltip),
                         "Omitted for 640x480 - imagescustomres/ is not needed because native images/ already match 640x480.");
            } else {
                snprintf(s_ui.str_tooltip, sizeof(s_ui.str_tooltip), "%s", g_comp_metas[tip_idx].desc);
            }
        } else {
            snprintf(s_ui.str_tooltip, sizeof(s_ui.str_tooltip),
                     "Hover over any component for dependency requirements and safety advice.");
        }
        CLAY(CLAY_ID("ZCCompTooltip"), {
            .layout = {
                .sizing = { CLAY_SIZING_GROW(0), portrait ? CLAY_SIZING_FIT(32) : CLAY_SIZING_FIXED(20) },
                .padding = { 8, 8, 0, 0 },
                .childGap = 6,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            },
            .backgroundColor = dark ? (Clay_Color){ 16, 18, 23, 255 } : (Clay_Color){ 236, 240, 246, 255 },
            .cornerRadius = CLAY_CORNER_RADIUS(4),
            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border },
            .clip = { .horizontal = true }
        }) {
            CLAY(CLAY_ID("ZCTipDot"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(7), CLAY_SIZING_FIXED(7) } },
                .backgroundColor = tip_dot_col,
                .cornerRadius = CLAY_CORNER_RADIUS(2)
            }) {}
            CLAY_TEXT(cs(s_ui.str_tooltip), {
                .textColor = tip_text_col, .fontSize = 12, .fontId = ZC_FONT_REGULAR,
                .wrapMode = portrait ? CLAY_TEXT_WRAP_WORDS : CLAY_TEXT_WRAP_NONE
            });
        }
    }
}

static void build_console_card(bool portrait) {
    const zc_palette_t *th = pal();
    bool dark = (s_ui.theme == ZC_THEME_DARK);
    Clay_Color con_bg = dark ? (Clay_Color){ 18, 20, 25, 255 } : (Clay_Color){ 244, 246, 250, 255 };
    Clay_Color con_bd = dark ? (Clay_Color){ 42, 48, 60, 255 } : (Clay_Color){ 218, 222, 230, 255 };
    bool log_empty = (s_ui.log_count <= 0);
    bool copied_on = (s_ui.copy_feedback_timer > 0.0f);
    Clay_Color cpy_bg, cpy_bd, cpy_fg, clr_bg, clr_bd, clr_fg;
    compute_btn_colors(CLAY_ID("ZCBtnCopyLog"), false, log_empty, false, th, dark, &cpy_bg, &cpy_bd, &cpy_fg);
    compute_btn_colors(CLAY_ID("ZCBtnClearLog"), false, log_empty, false, th, dark, &clr_bg, &clr_bd, &clr_fg);

    CLAY(CLAY_ID("ZCCardConsole"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = portrait
                ? (Clay_Sizing){ CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(260) }
                : (Clay_Sizing){ CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
            .padding = portrait ? (Clay_Padding){ 12, 12, 8, 10 } : (Clay_Padding){ 12, 12, 8, 12 },
            .childGap = 6
        },
        .backgroundColor = th->card_bg,
        .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CARD),
        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border }
    }) {
        CLAY(CLAY_ID("ZCConHdr"), {
            .layout = {
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_LOG_BTN_H) },
                .childGap = 6,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            CLAY_TEXT(CLAY_STRING("DIAGNOSTIC CONSOLE"), {
                .textColor = th->text_accent_blue, .fontSize = 13, .fontId = ZC_FONT_BOLD
            });
            CLAY(CLAY_ID("ZCConSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
            CLAY(CLAY_ID("ZCBtnCopyLog"), {
                .layout = {
                    .sizing = { CLAY_SIZING_FIXED(copied_on ? 62 : 52), CLAY_SIZING_FIXED(ZC_UI_LOG_BTN_H) },
                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                },
                .backgroundColor = cpy_bg,
                .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CTRL),
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = cpy_bd }
            }) {
                CLAY_TEXT(cs(copied_on ? "Copied!" : "Copy"), {
                    .textColor = cpy_fg, .fontSize = 12, .fontId = ZC_FONT_REGULAR
                });
            }
            CLAY(CLAY_ID("ZCBtnClearLog"), {
                .layout = {
                    .sizing = { CLAY_SIZING_FIXED(52), CLAY_SIZING_FIXED(ZC_UI_LOG_BTN_H) },
                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                },
                .backgroundColor = clr_bg,
                .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CTRL),
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = clr_bd }
            }) {
                CLAY_TEXT(CLAY_STRING("Clear"), {
                    .textColor = clr_fg, .fontSize = 12, .fontId = ZC_FONT_REGULAR
                });
            }
        }
        CLAY(CLAY_ID("ZCConHdrSep"), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
            .backgroundColor = th->card_border
        }) {}

        float max_line_w = 0.0f;
        for (int i = 0; i < s_ui.log_count; ++i) {
            float lw_px = measure_str_px(s_ui.logs[i], ZC_FONT_MONO_REGULAR, 12);
            if (lw_px > max_line_w) max_line_w = lw_px;
        }
        float con_vw = (s_ui.console_view_w > 16.0f) ? s_ui.console_view_w : 320.0f;
        s_ui.console_max_scroll_x = (max_line_w > con_vw) ? (max_line_w - con_vw + 12.0f) : 0.0f;
        if (s_ui.console_scroll_x > s_ui.console_max_scroll_x) s_ui.console_scroll_x = s_ui.console_max_scroll_x;
        if (s_ui.console_scroll_x < 0.0f) s_ui.console_scroll_x = 0.0f;
        bool need_hsb = (s_ui.console_max_scroll_x > 1.0f);
        Clay_Color sb_track_bg = dark ? (Clay_Color){ 25, 28, 35, 255 } : (Clay_Color){ 232, 236, 242, 255 };

        CLAY(CLAY_ID("ZCConsoleFrame"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                .padding = { 6, 6, 5, 5 },
                .childGap = 3
            },
            .backgroundColor = con_bg,
            .cornerRadius = CLAY_CORNER_RADIUS(4),
            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = con_bd }
        }) {
            CLAY(CLAY_ID("ZCConsoleTopRow"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .childGap = 4
                }
            }) {
                CLAY(CLAY_ID("ZCConsoleBox"), {
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                        .padding = { 2, 2, 1, 2 },
                        .childGap = 2
                    },
                    .clip = {
                        .horizontal = true,
                        .vertical = true,
                        .childOffset = { -s_ui.console_scroll_x, -s_ui.console_scroll_y }
                    }
                }) {
                    for (int i = 0; i < s_ui.log_count; ++i) {
                        CLAY(CLAY_IDI("ZCLogLine", i), {
                            .layout = {
                                .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIXED(16) },
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                            }
                        }) {
                            CLAY_TEXT(cs(s_ui.logs[i]), {
                                .textColor = log_line_color(s_ui.logs[i], th),
                                .fontSize = 12, .fontId = ZC_FONT_MONO_REGULAR,
                                .wrapMode = CLAY_TEXT_WRAP_NONE
                            });
                        }
                    }
                }

                /* Console Vertical Scrollbar */
                {
                    bool need_vsb = (s_ui.console_content_h > s_ui.console_view_h + 2.0f && s_ui.console_view_h > 24.0f);
                    Clay_ElementData tr_ed = Clay_GetElementData(CLAY_ID("ZCConVSBTrack"));
                    float def_lh = (s_ui.console_view_h > 20.0f) ? s_ui.console_view_h : 100.0f;
                    float track_h = (tr_ed.found && tr_ed.boundingBox.height > 20.0f) ? tr_ed.boundingBox.height : def_lh;
                    float ratio = need_vsb ? (s_ui.console_view_h / s_ui.console_content_h) : 1.0f;
                    float thumb_h = track_h * ratio;
                    if (thumb_h < 24.0f) thumb_h = 24.0f;
                    if (thumb_h > track_h) thumb_h = track_h;
                    float max_l = s_ui.console_content_h - s_ui.console_view_h;
                    float thumb_top = (need_vsb && max_l > 0.0f) ? (s_ui.console_scroll_y / max_l) * (track_h - thumb_h) : 0.0f;
                    bool hov_th = is_hov_main(CLAY_ID("ZCConVSBThumb")) || (s_ui.scroll_drag_kind == 2);
                    Clay_Color thumb_col = hov_th
                        ? (dark ? (Clay_Color){ 95, 105, 125, 255 } : (Clay_Color){ 140, 148, 160, 255 })
                        : (dark ? (Clay_Color){ 65, 75, 90, 255 } : (Clay_Color){ 175, 182, 195, 255 });

                    CLAY(CLAY_ID("ZCConVSBTrack"), {
                        .layout = {
                            .layoutDirection = CLAY_TOP_TO_BOTTOM,
                            .sizing = { CLAY_SIZING_FIXED(6), CLAY_SIZING_GROW(0) }
                        },
                        .backgroundColor = sb_track_bg
                    }) {
                        if (need_vsb) {
                            CLAY(CLAY_ID("ZCConVSBThumb"), {
                                .layout = { .sizing = { CLAY_SIZING_FIXED(6), CLAY_SIZING_FIXED(thumb_h) } },
                                .backgroundColor = thumb_col,
                                .cornerRadius = CLAY_CORNER_RADIUS(3),
                                .floating = {
                                    .attachTo = CLAY_ATTACH_TO_PARENT,
                                    .attachPoints = { .element = CLAY_ATTACH_POINT_LEFT_TOP, .parent = CLAY_ATTACH_POINT_LEFT_TOP },
                                    .offset = { 0, thumb_top },
                                    .clipTo = CLAY_CLIP_TO_ATTACHED_PARENT,
                                    .zIndex = 5
                                }
                            }) {}
                        }
                    }
                }
            }

            /* Console Horizontal Scrollbar */
            if (need_hsb) {
                Clay_ElementData htr_ed = Clay_GetElementData(CLAY_ID("ZCConHSBTrack"));
                float track_w = (htr_ed.found && htr_ed.boundingBox.width > 20.0f) ? htr_ed.boundingBox.width : con_vw;
                float total_w = con_vw + s_ui.console_max_scroll_x;
                float hratio = (total_w > 1.0f) ? (con_vw / total_w) : 1.0f;
                float thumb_w = track_w * hratio;
                if (thumb_w < 28.0f) thumb_w = 28.0f;
                if (thumb_w > track_w) thumb_w = track_w;
                float thumb_left = (s_ui.console_max_scroll_x > 0.0f)
                    ? (s_ui.console_scroll_x / s_ui.console_max_scroll_x) * (track_w - thumb_w) : 0.0f;
                bool hov_hth = is_hov_main(CLAY_ID("ZCConHSBThumb")) || (s_ui.scroll_drag_kind == 3);
                Clay_Color hthumb_col = hov_hth
                    ? (dark ? (Clay_Color){ 95, 105, 125, 255 } : (Clay_Color){ 140, 148, 160, 255 })
                    : (dark ? (Clay_Color){ 65, 75, 90, 255 } : (Clay_Color){ 175, 182, 195, 255 });

                CLAY(CLAY_ID("ZCConHSBTrack"), {
                    .layout = {
                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(6) }
                    },
                    .backgroundColor = sb_track_bg
                }) {
                    CLAY(CLAY_ID("ZCConHSBThumb"), {
                        .layout = { .sizing = { CLAY_SIZING_FIXED(thumb_w), CLAY_SIZING_FIXED(6) } },
                        .backgroundColor = hthumb_col,
                        .cornerRadius = CLAY_CORNER_RADIUS(3),
                        .floating = {
                            .attachTo = CLAY_ATTACH_TO_PARENT,
                            .attachPoints = { .element = CLAY_ATTACH_POINT_LEFT_TOP, .parent = CLAY_ATTACH_POINT_LEFT_TOP },
                            .offset = { thumb_left, 0 },
                            .clipTo = CLAY_CLIP_TO_ATTACHED_PARENT,
                            .zIndex = 5
                        }
                    }) {}
                }
            }
        }
    }
}

static void render_modal_btn_wh(Clay_ElementId id, const char *label, int variant, bool disabled, float fixed_w, float fixed_h) {
    /* variant: 0=standard, 1=primary_blue, 2=green, 3=danger_red, 4=amber_coffee */
    const zc_palette_t *th = pal();
    bool dark = (s_ui.theme == ZC_THEME_DARK);
    bool hov = !disabled && is_hov_any(id);
    bool prs = hov && s_ui.pointer_down;
    Clay_Color bg = th->btn_bg;
    Clay_Color bd = th->btn_border;
    Clay_Color fg = th->btn_text;

    if (disabled) {
        bg = th->bar_bg;
        bd = th->card_border;
        fg = th->text_dim;
    } else if (variant == 1) {
        if (dark) {
            bg = prs ? (Clay_Color){ 72, 145, 210, 255 } : (hov ? (Clay_Color){ 120, 190, 250, 255 } : th->text_accent_blue);
            fg = (Clay_Color){ 12, 15, 20, 255 };
        } else {
            bg = prs ? (Clay_Color){ 18, 70, 140, 255 } : (hov ? (Clay_Color){ 40, 110, 200, 255 } : th->text_accent_blue);
            fg = (Clay_Color){ 255, 255, 255, 255 };
        }
        bd = th->text_accent_blue;
    } else if (variant == 2) {
        bg = hov ? (dark ? (Clay_Color){ 46, 120, 70, 255 } : (Clay_Color){ 28, 150, 62, 255 })
                 : (dark ? (Clay_Color){ 36, 98, 56, 255 } : (Clay_Color){ 22, 125, 50, 255 });
        bd = th->text_accent_green;
        fg = (Clay_Color){ 255, 255, 255, 255 };
    } else if (variant == 3) {
        bg = hov ? (dark ? (Clay_Color){ 52, 26, 30, 255 } : (Clay_Color){ 252, 232, 232, 255 }) : th->bar_bg;
        bd = th->text_accent_red;
        fg = th->text_accent_red;
    } else if (variant == 4) {
        bg = prs ? (dark ? (Clay_Color){ 195, 125, 10, 255 } : (Clay_Color){ 180, 105, 5, 255 })
                 : (hov ? (dark ? (Clay_Color){ 250, 175, 40, 255 } : (Clay_Color){ 235, 150, 20, 255 })
                        : (dark ? (Clay_Color){ 235, 155, 15, 255 } : (Clay_Color){ 215, 130, 10, 255 }));
        bd = dark ? (Clay_Color){ 200, 120, 10, 255 } : (Clay_Color){ 160, 90, 5, 255 };
        fg = dark ? (Clay_Color){ 12, 15, 20, 255 } : (Clay_Color){ 255, 255, 255, 255 };
    } else {
        bg = prs ? th->btn_bg_pressed : (hov ? (dark ? (Clay_Color){ 45, 52, 64, 255 } : (Clay_Color){ 235, 240, 248, 255 }) : th->btn_bg);
        bd = hov ? th->text_accent_blue : th->btn_border;
    }

    float use_h = (fixed_h > 0.0f) ? fixed_h : (float)ZC_UI_MODAL_BTN_H;
    uint16_t use_fs = ((fixed_h > 0.0f && fixed_h <= 24.0f) || fixed_w > 0.0f) ? 11 : 12;

    CLAY(id, {
        .layout = {
            .sizing = { (fixed_w > 0.0f) ? CLAY_SIZING_FIXED(fixed_w) : CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(use_h) },
            .padding = (fixed_w > 0.0f) ? (Clay_Padding){ 4, 4, 0, 0 } : (Clay_Padding){ 8, 8, 0, 0 },
            .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = bg,
        .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CTRL),
        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = bd }
    }) {
        CLAY_TEXT(cs(label), {
            .textColor = fg, .fontSize = use_fs,
            .fontId = (variant != 0 && !disabled) ? ZC_FONT_BOLD : ZC_FONT_REGULAR,
            .wrapMode = CLAY_TEXT_WRAP_NONE
        });
    }
}

static void render_modal_btn_w(Clay_ElementId id, const char *label, int variant, bool disabled, float fixed_w) {
    render_modal_btn_wh(id, label, variant, disabled, fixed_w, 0.0f);
}

static void render_modal_btn(Clay_ElementId id, const char *label, int variant, bool disabled) {
    render_modal_btn_wh(id, label, variant, disabled, 0.0f, 0.0f);
}

static void render_about_row(int idx, const char *lbl, const char *val) {
    const zc_palette_t *th = pal();
    CLAY(CLAY_IDI("ZCAboutRow", idx), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
            .childGap = 1
        }
    }) {
        CLAY_TEXT(cs(lbl), { .textColor = th->text_secondary, .fontSize = 11, .fontId = ZC_FONT_BOLD });
        CLAY_TEXT(cs(val), { .textColor = th->text_primary, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_WORDS });
    }
}

static void declare_modal_card_contents_unlocked(const zc_palette_t *th, float mw, float body_max_h);

static void build_floating_menus_and_modals(void) {
    const zc_palette_t *th = pal();

    if (!s_ui.is_lite) {
        if (s_ui.repo_ui[0].connected && s_ui.repo_ui[0].username[0]) {
            snprintf(s_ui.str_gh_menu, sizeof(s_ui.str_gh_menu), "GitHub (@%s)...", s_ui.repo_ui[0].username);
        } else {
            snprintf(s_ui.str_gh_menu, sizeof(s_ui.str_gh_menu), "Connect to GitHub...");
        }
        if (s_ui.repo_ui[1].connected && s_ui.repo_ui[1].username[0]) {
            snprintf(s_ui.str_gl_menu, sizeof(s_ui.str_gl_menu), "GitLab (@%s)...", s_ui.repo_ui[1].username);
        } else {
            snprintf(s_ui.str_gl_menu, sizeof(s_ui.str_gl_menu), "Connect to GitLab...");
        }
    }

    /* Top Menu Dropdown Popup + Adaptive Nested Submenus (Flyout or Inline Accordion on Narrow/Overflow) */
    float lw = zc_clay_gles_logical_w();
    float lh = zc_clay_gles_logical_h();
    if (s_ui.open_menu != ZC_OPEN_MENU_NONE) {
        bool mdark = (s_ui.theme == ZC_THEME_DARK);
        Clay_Color mpopup_bd = mdark ? (Clay_Color){ 55, 65, 82, 255 } : (Clay_Color){ 180, 190, 205, 255 };
        Clay_Color sub_in_bg = mdark ? (Clay_Color){ 33, 37, 46, 255 } : (Clay_Color){ 211, 216, 226, 255 };
        Clay_Color sub_in_bd = mdark ? (Clay_Color){ 58, 68, 86, 255 } : (Clay_Color){ 172, 180, 196, 255 };
        Clay_ElementId anchor =
            (s_ui.open_menu == ZC_OPEN_MENU_FILE)     ? CLAY_ID("ZCMenuBtnFile") :
            (s_ui.open_menu == ZC_OPEN_MENU_VIEW)     ? CLAY_ID("ZCMenuBtnView") :
            (s_ui.open_menu == ZC_OPEN_MENU_SETTINGS) ? CLAY_ID("ZCMenuBtnSettings") :
                                                        CLAY_ID("ZCMenuBtnHelp");
        float menu_w = (float)ZC_UI_MENU_POPUP_W;
        if (lw > 40.0f && menu_w > lw - 12.0f) menu_w = lw - 12.0f;
        Clay_ElementData anchor_ed = Clay_GetElementData(anchor);
        float anchor_x = anchor_ed.found ? anchor_ed.boundingBox.x : 0.0f;
        float menu_off_x = 0.0f;
        if (lw > 0.0f && anchor_x + menu_w > lw - 6.0f) {
            menu_off_x = (lw - 6.0f) - (anchor_x + menu_w);
        }
        if (anchor_x + menu_off_x < 6.0f) {
            menu_off_x = 6.0f - anchor_x;
        }
        float menu_right = anchor_x + menu_off_x + menu_w;
        bool view_sub_inline = (lw > 0.0f && (menu_right + 2.0f + 210.0f > lw - 6.0f));
        bool help_sub_inline = (lw > 0.0f && (menu_right + 2.0f + 190.0f > lw - 6.0f));

        CLAY(CLAY_ID("ZCMenuPopup"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_FIXED(menu_w), CLAY_SIZING_FIT(28) },
                .padding = { 3, 3, 3, 3 },
                .childGap = 1
            },
            .backgroundColor = th->bar_bg,
            .cornerRadius = CLAY_CORNER_RADIUS(4),
            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = mpopup_bd },
            .floating = {
                .attachTo = CLAY_ATTACH_TO_ELEMENT_WITH_ID,
                .parentId = anchor.id,
                .attachPoints = { .element = CLAY_ATTACH_POINT_LEFT_TOP, .parent = CLAY_ATTACH_POINT_LEFT_BOTTOM },
                .offset = { menu_off_x, 1 },
                .zIndex = 50
            }
        }) {
            if (s_ui.open_menu == ZC_OPEN_MENU_FILE) {
                render_menu_item_ex(CLAY_ID("ZCMFileBrowse"),  "Select Game Folder...", "Ctrl+O", true, false, false, false);
                render_menu_item_ex(CLAY_ID("ZCMFilePatch"),   "Patch Zuma Deluxe",     "Ctrl+P", !s_ui.busy, false, false, false);
                render_menu_item_ex(CLAY_ID("ZCMFileRestore"), "Restore Original",      "Ctrl+R", !s_ui.busy, false, false, false);
                render_menu_item_ex(CLAY_ID("ZCMFileLaunch"),  "Launch Game",           "Ctrl+L", true, false, false, false);
                render_menu_sep(CLAY_ID("ZCMFileSep1"));
                render_menu_item_ex(CLAY_ID("ZCMFileExit"),    "Exit",                  "Alt+F4", true, false, false, false);
            } else if (s_ui.open_menu == ZC_OPEN_MENU_VIEW) {
                render_menu_item_sub(CLAY_ID("ZCMViewTheme"), "Theme", NULL, true, false, true, s_ui.show_view_theme_sub, view_sub_inline);
                if (view_sub_inline && s_ui.show_view_theme_sub) {
                    CLAY(CLAY_ID("ZCSubMenuPopup"), {
                        .layout = {
                            .layoutDirection = CLAY_TOP_TO_BOTTOM,
                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                            .padding = { 12, 4, 3, 3 },
                            .childGap = 1
                        },
                        .backgroundColor = sub_in_bg,
                        .cornerRadius = CLAY_CORNER_RADIUS(4),
                        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = sub_in_bd }
                    }) {
                        render_menu_item_ex(CLAY_ID("ZCMViewLight"),  "Light Mode",         NULL,     true, s_ui.theme_pref == ZC_THEME_PREF_LIGHT, false, false);
                        render_menu_item_ex(CLAY_ID("ZCMViewDark"),   "Dark Mode",          NULL,     true, s_ui.theme_pref == ZC_THEME_PREF_DARK, false, false);
                        render_menu_item_ex(CLAY_ID("ZCMViewSystem"), "Use System Default", NULL,     true, s_ui.theme_pref == ZC_THEME_PREF_SYSTEM, false, false);
                        render_menu_sep(CLAY_ID("ZCMThemeSep1"));
                        render_menu_item_ex(CLAY_ID("ZCMViewToggle"), "Toggle Theme",       "Ctrl+T", true, false, false, false);
                    }
                }
            } else if (s_ui.open_menu == ZC_OPEN_MENU_SETTINGS) {
                render_menu_item_ex(CLAY_ID("ZCMSetPrefs"),   "Preferences...",   "Ctrl+,",       true, false, false, false);
                render_menu_item_ex(CLAY_ID("ZCMSetPresets"), "Patch Presets...", "Ctrl+Shift+P", true, false, false, false);
            } else if (s_ui.open_menu == ZC_OPEN_MENU_HELP) {
                render_menu_item_ex(CLAY_ID("ZCMHelpKeys"),     "Keyboard Shortcuts...", "Ctrl+H", true, false, false, false);
                render_menu_sep(CLAY_ID("ZCMHelpSep1"));
                render_menu_item_ex(CLAY_ID("ZCMHelpCheckUpd"), "Check for Updates...", NULL, true, false, false, false);
                render_menu_item_sub(CLAY_ID("ZCMHelpAutoUpd"), "Auto-Update",          NULL, true, false, true, s_ui.show_help_autoupd_sub, help_sub_inline);
                if (help_sub_inline && s_ui.show_help_autoupd_sub) {
                    CLAY(CLAY_ID("ZCSubMenuPopup"), {
                        .layout = {
                            .layoutDirection = CLAY_TOP_TO_BOTTOM,
                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                            .padding = { 12, 4, 3, 3 },
                            .childGap = 1
                        },
                        .backgroundColor = sub_in_bg,
                        .cornerRadius = CLAY_CORNER_RADIUS(4),
                        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = sub_in_bd }
                    }) {
                        render_menu_item_ex(CLAY_ID("ZCMHelpAutoOff"), "Off",                  NULL, true, s_ui.auto_update_mode == 0, false, false);
                        render_menu_item_ex(CLAY_ID("ZCMHelpAutoAsk"), "Always Ask",           NULL, true, s_ui.auto_update_mode == 1, false, false);
                        render_menu_item_ex(CLAY_ID("ZCMHelpAutoOn"),  "Update Automatically", NULL, true, s_ui.auto_update_mode == 2, false, false);
                    }
                }
                render_menu_sep(CLAY_ID("ZCMHelpSep2"));
                render_menu_item_ex(CLAY_ID("ZCMHelpCoffee"),   "Buy Me a Coffee...",   NULL, true, false, false, false);
                render_menu_sep(CLAY_ID("ZCMHelpSep3"));
                render_menu_item_ex(CLAY_ID("ZCMHelpAbout"),
                                    s_ui.is_lite ? "About ZuCompleluxe Lite..." : "About ZuCompleluxe...",
                                    NULL, true, false, false, false);
            }
        }

        if (s_ui.open_menu == ZC_OPEN_MENU_VIEW && s_ui.show_view_theme_sub && !view_sub_inline) {
            CLAY(CLAY_ID("ZCSubMenuPopup"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_FIXED(210), CLAY_SIZING_FIT(28) },
                    .padding = { 3, 3, 3, 3 },
                    .childGap = 1
                },
                .backgroundColor = th->bar_bg,
                .cornerRadius = CLAY_CORNER_RADIUS(4),
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = mpopup_bd },
                .floating = {
                    .attachTo = CLAY_ATTACH_TO_ELEMENT_WITH_ID,
                    .parentId = CLAY_ID("ZCMViewTheme").id,
                    .attachPoints = { .element = CLAY_ATTACH_POINT_LEFT_TOP, .parent = CLAY_ATTACH_POINT_RIGHT_TOP },
                    .offset = { 2, -3 },
                    .zIndex = 55
                }
            }) {
                render_menu_item_ex(CLAY_ID("ZCMViewLight"),  "Light Mode",         NULL,     true, s_ui.theme_pref == ZC_THEME_PREF_LIGHT, false, false);
                render_menu_item_ex(CLAY_ID("ZCMViewDark"),   "Dark Mode",          NULL,     true, s_ui.theme_pref == ZC_THEME_PREF_DARK, false, false);
                render_menu_item_ex(CLAY_ID("ZCMViewSystem"), "Use System Default", NULL,     true, s_ui.theme_pref == ZC_THEME_PREF_SYSTEM, false, false);
                render_menu_sep(CLAY_ID("ZCMThemeSep1"));
                render_menu_item_ex(CLAY_ID("ZCMViewToggle"), "Toggle Theme",       "Ctrl+T", true, false, false, false);
            }
        } else if (s_ui.open_menu == ZC_OPEN_MENU_HELP && s_ui.show_help_autoupd_sub && !help_sub_inline) {
            CLAY(CLAY_ID("ZCSubMenuPopup"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_FIXED(190), CLAY_SIZING_FIT(28) },
                    .padding = { 3, 3, 3, 3 },
                    .childGap = 1
                },
                .backgroundColor = th->bar_bg,
                .cornerRadius = CLAY_CORNER_RADIUS(4),
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = mpopup_bd },
                .floating = {
                    .attachTo = CLAY_ATTACH_TO_ELEMENT_WITH_ID,
                    .parentId = CLAY_ID("ZCMHelpAutoUpd").id,
                    .attachPoints = { .element = CLAY_ATTACH_POINT_LEFT_TOP, .parent = CLAY_ATTACH_POINT_RIGHT_TOP },
                    .offset = { 2, -3 },
                    .zIndex = 55
                }
            }) {
                render_menu_item_ex(CLAY_ID("ZCMHelpAutoOff"), "Off",                  NULL, true, s_ui.auto_update_mode == 0, false, false);
                render_menu_item_ex(CLAY_ID("ZCMHelpAutoAsk"), "Always Ask",           NULL, true, s_ui.auto_update_mode == 1, false, false);
                render_menu_item_ex(CLAY_ID("ZCMHelpAutoOn"),  "Update Automatically", NULL, true, s_ui.auto_update_mode == 2, false, false);
            }
        }
    }

    /* Config Combo Dropdowns (1:1 Windows popup matching combobox width & hover colors) */
    bool dd_dark = (s_ui.theme == ZC_THEME_DARK);
    Clay_Color dd_bg  = dd_dark ? (Clay_Color){ 32, 36, 44, 255 }   : (Clay_Color){ 255, 255, 255, 255 };
    Clay_Color dd_bd  = dd_dark ? (Clay_Color){ 70, 78, 92, 255 }   : (Clay_Color){ 175, 182, 194, 255 };
    Clay_Color dd_sel = dd_dark ? (Clay_Color){ 45, 60, 85, 255 }   : (Clay_Color){ 215, 230, 252, 255 };
    Clay_Color dd_fg  = dd_dark ? (Clay_Color){ 225, 230, 240, 255 } : (Clay_Color){ 30, 35, 45, 255 };
    Clay_Color dd_sfg = dd_dark ? (Clay_Color){ 255, 255, 255, 255 } : (Clay_Color){ 10, 30, 60, 255 };

    if (s_ui.open_dropdown == ZC_DROPDOWN_RES) {
        Clay_ElementData cbed = Clay_GetElementData(CLAY_ID("ZCComboRes"));
        float dd_w = (cbed.found && cbed.boundingBox.width > 120.0f) ? cbed.boundingBox.width : 310.0f;
        CLAY(CLAY_ID("ZCDropdownPopup"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_FIXED(dd_w), CLAY_SIZING_FIT(24) },
                .padding = { 1, 1, 1, 1 },
                .childGap = 0
            },
            .backgroundColor = dd_bg,
            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = dd_bd },
            .floating = {
                .attachTo = CLAY_ATTACH_TO_ELEMENT_WITH_ID,
                .parentId = CLAY_ID("ZCComboRes").id,
                .attachPoints = { .element = CLAY_ATTACH_POINT_LEFT_TOP, .parent = CLAY_ATTACH_POINT_LEFT_BOTTOM },
                .offset = { 0, 1 },
                .zIndex = 60
            }
        }) {
            const char *res_items[3] = {
                "1. Vanilla Default (640x480) [Default]",
                "2. Zuma Compleluxe Standard (1200x675)",
                "3. Custom Resolution (Manual W x H)"
            };
            Clay_ElementId res_ids[3] = { CLAY_ID("ZCDDRes0"), CLAY_ID("ZCDDRes1"), CLAY_ID("ZCDDRes2") };
            int res_sel = (s_ui.res_preset == ZC_RES_1200x675) ? 1 : ((s_ui.res_preset == ZC_RES_CUSTOM) ? 2 : 0);
            for (int r = 0; r < 3; ++r) {
                bool hi = (r == res_sel) || is_hov_any(res_ids[r]);
                CLAY(res_ids[r], {
                    .layout = {
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(22) },
                        .padding = { 8, 8, 0, 0 },
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = hi ? dd_sel : (Clay_Color){ 0, 0, 0, 0 },
                    .clip = { .horizontal = true }
                }) {
                    CLAY_TEXT(cs(res_items[r]), {
                        .textColor = hi ? dd_sfg : dd_fg, .fontSize = 12, .fontId = ZC_FONT_REGULAR,
                        .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
            }
        }
    } else if (s_ui.open_dropdown == ZC_DROPDOWN_SPHERES) {
        Clay_ElementData cbed = Clay_GetElementData(CLAY_ID("ZCComboSpheres"));
        float dd_w = (cbed.found && cbed.boundingBox.width > 120.0f) ? cbed.boundingBox.width : 380.0f;
        CLAY(CLAY_ID("ZCDropdownPopup"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_FIXED(dd_w), CLAY_SIZING_FIT(24) },
                .padding = { 1, 1, 1, 1 },
                .childGap = 0
            },
            .backgroundColor = dd_bg,
            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = dd_bd },
            .floating = {
                .attachTo = CLAY_ATTACH_TO_ELEMENT_WITH_ID,
                .parentId = CLAY_ID("ZCComboSpheres").id,
                .attachPoints = { .element = CLAY_ATTACH_POINT_LEFT_TOP, .parent = CLAY_ATTACH_POINT_LEFT_BOTTOM },
                .offset = { 0, 1 },
                .zIndex = 60
            }
        }) {
            const char *sph_items[2] = {
                "1. Official Handcrafted Extra Spheres (High Quality GIF) [Default]",
                "2. Legacy Algorithmic Color Transformation (Palette LUT GIF)"
            };
            Clay_ElementId sph_ids[2] = { CLAY_ID("ZCDDSph0"), CLAY_ID("ZCDDSph1") };
            int sph_sel = s_ui.official_spheres ? 0 : 1;
            for (int r = 0; r < 2; ++r) {
                bool hi = (r == sph_sel) || is_hov_any(sph_ids[r]);
                CLAY(sph_ids[r], {
                    .layout = {
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(22) },
                        .padding = { 8, 8, 0, 0 },
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = hi ? dd_sel : (Clay_Color){ 0, 0, 0, 0 },
                    .clip = { .horizontal = true }
                }) {
                    CLAY_TEXT(cs(sph_items[r]), {
                        .textColor = hi ? dd_sfg : dd_fg, .fontSize = 12, .fontId = ZC_FONT_REGULAR,
                        .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
            }
        }
    }

    /* Modals (Android single-surface overlay; Linux renders each modal in its own native OS window) */
#ifdef ZC_MOBILE_UI
    if (s_ui.open_modal != ZC_MODAL_NONE) {
        float mw = lw - 24.0f;
        float max_mw = (s_ui.open_modal == ZC_MODAL_PRESETS) ? 500.0f
                     : ((s_ui.open_modal == ZC_MODAL_ABOUT || s_ui.open_modal == ZC_MODAL_PREFERENCES ||
                         s_ui.open_modal == ZC_MODAL_UPDATES || s_ui.open_modal == ZC_MODAL_SHORTCUTS ||
                         s_ui.open_modal == ZC_MODAL_SAFEGUARD || s_ui.open_modal == ZC_MODAL_GITHUB ||
                         s_ui.open_modal == ZC_MODAL_GITLAB) ? 480.0f : 420.0f);
        if (mw > max_mw) mw = max_mw;
        if (mw < 280.0f) mw = 280.0f;
        float max_mh = lh - 28.0f;
        if (max_mh < 240.0f) max_mh = 240.0f;
        float body_max_h = max_mh - 72.0f;

        CLAY(CLAY_ID("ZCModalOverlay"), {
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(lw), CLAY_SIZING_FIXED(lh) },
                .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
            },
            .backgroundColor = { 0, 0, 0, 165 },
            .floating = {
                .attachTo = CLAY_ATTACH_TO_ROOT,
                .zIndex = 100
            }
        }) {
            CLAY(CLAY_ID("ZCModalCard"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_FIXED(mw), CLAY_SIZING_FIT(0, max_mh) },
                    .padding = { 16, 16, 14, 14 },
                    .childGap = 8
                },
                .backgroundColor = th->card_bg,
                .cornerRadius = CLAY_CORNER_RADIUS(10),
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->text_accent_blue }
            }) {
                declare_modal_card_contents_unlocked(th, mw, body_max_h);
            }
        }
    }
#endif
}

static void declare_modal_card_contents_unlocked(const zc_palette_t *th, float mw, float body_max_h) {
#ifndef ZC_MOBILE_UI
                bool is_repo_fill = (s_ui.open_modal == ZC_MODAL_GITHUB || s_ui.open_modal == ZC_MODAL_GITLAB);
#else
                bool is_repo_fill = false;
#endif
                CLAY(CLAY_ID("ZCModalBody"), {
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { CLAY_SIZING_GROW(0), is_repo_fill ? CLAY_SIZING_GROW(0) : CLAY_SIZING_FIT(0, body_max_h) },
#ifdef ZC_MOBILE_UI
                        .childGap = 10
#else
                        .childGap = 12
#endif
                    },
                    .clip = { .vertical = !is_repo_fill, .childOffset = { 0, is_repo_fill ? 0.0f : -s_ui.modal_scroll_y } }
                }) {
                    if (s_ui.open_modal == ZC_MODAL_SAFEGUARD) {
                        bool dark = (s_ui.theme == ZC_THEME_DARK);
                        Clay_Color badge_col = dark ? (Clay_Color){ 229, 140, 30, 255 } : (Clay_Color){ 210, 120, 20, 255 };
                        bool sess_chk = s_ui.safe_chk_perm || s_ui.safe_chk_session;
                        CLAY(CLAY_ID("ZCSafeTopRow"), {
                            .layout = {
                                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() },
                                .padding = { 2, 2, 2, 0 },
                                .childGap = 16
                            }
                        }) {
                            CLAY(CLAY_ID("ZCSafeBadge"), {
                                .layout = {
                                    .sizing = { CLAY_SIZING_FIXED(36), CLAY_SIZING_FIXED(36) },
                                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                                },
                                .backgroundColor = badge_col,
                                .cornerRadius = CLAY_CORNER_RADIUS(18)
                            }) {
                                CLAY_TEXT(CLAY_STRING("!"), { .textColor = { 255, 255, 255, 255 }, .fontSize = 18, .fontId = ZC_FONT_BOLD });
                            }
                            CLAY(CLAY_ID("ZCSafeTextCol"), {
                                .layout = {
                                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() },
                                    .childGap = 8
                                }
                            }) {
                                CLAY_TEXT(cs(s_ui.safe_header), {
                                    .textColor = th->text_primary, .fontSize = 15, .fontId = ZC_FONT_BOLD,
                                    .wrapMode = CLAY_TEXT_WRAP_WORDS
                                });
                                CLAY_TEXT(cs(s_ui.safe_body), {
                                    .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR,
                                    .wrapMode = CLAY_TEXT_WRAP_WORDS
                                });
                                CLAY(CLAY_ID("ZCSafeChkStack"), {
                                    .layout = {
                                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() },
                                        .padding = { 0, 0, 6, 0 },
                                        .childGap = 4
                                    }
                                }) {
                                    render_pref_checkbox_ex_d(CLAY_ID("ZCSafeChkSess"), CLAY_ID("ZCSafeChkSessCb"),
                                                              "Don't show again this session",
                                                              sess_chk, 20.0f, 12, 0.0f, s_ui.safe_chk_perm);
                                    render_pref_checkbox_ex_d(CLAY_ID("ZCSafeChkPerm"), CLAY_ID("ZCSafeChkPermCb"),
                                                              "Never show this warning again",
                                                              s_ui.safe_chk_perm, 20.0f, 12, 0.0f, false);
                                }
                            }
                        }
                        CLAY(CLAY_ID("ZCSafeBtnRow"), {
                            .layout = {
                                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(42) },
                                .padding = { 0, 0, 12, 2 },
                                .childGap = 10,
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                            }
                        }) {
                            CLAY(CLAY_ID("ZCSafeBtnSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                            render_modal_btn_wh(CLAY_ID("ZCSafeBtnOk"), s_ui.safe_ok_lbl, 1, false, s_ui.safe_ok_w, 28.0f);
                            render_modal_btn_wh(CLAY_ID("ZCSafeBtnCancel"), s_ui.safe_cancel_lbl, 0, false, s_ui.safe_cancel_w, 28.0f);
                        }
                    } else if (s_ui.open_modal == ZC_MODAL_CONFIRM_RESTORE) {
                        CLAY_TEXT(CLAY_STRING("Restore Original Files"), { .textColor = th->text_accent_amber, .fontSize = 16, .fontId = ZC_FONT_BOLD });
                        CLAY_TEXT(CLAY_STRING("This will remove all deployed ZuCompleluxe patch files, sidecar DLLs, and modified assets, and restore your original vanilla Zuma.exe backup."),
                                  { .textColor = th->text_secondary, .fontSize = 13, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_WORDS });
                        render_pref_checkbox(CLAY_ID("ZCRestNoAsk"), CLAY_ID("ZCRestNoAskCb"), "Always confirm before restoring (uncheck to skip next time)", s_ui.pref_confirm_restore);
                        render_modal_btn(CLAY_ID("ZCRestConfirmBtn"), "Confirm Restore Original", 3, false);
                    } else if (s_ui.open_modal == ZC_MODAL_PREFERENCES) {
                        bool dark = (s_ui.theme == ZC_THEME_DARK);
                        Clay_Color inset_bg = dark ? (Clay_Color){ 20, 23, 30, 255 } : (Clay_Color){ 246, 249, 253, 255 };
                        Clay_Color combo_bg = dark ? (Clay_Color){ 32, 36, 44, 255 } : (Clay_Color){ 255, 255, 255, 255 };
                        Clay_Color combo_bd = dark ? (Clay_Color){ 62, 70, 86, 255 } : (Clay_Color){ 185, 195, 210, 255 };
                        static const char *s_theme_labels[3] = { "Light", "Dark", "System Default" };
                        static const char *s_upd_labels[3]   = { "Off (Manual)", "Ask on Launch", "Silent Check" };
                        int t_idx = (s_ui.pref_temp_theme >= 0 && s_ui.pref_temp_theme <= 2) ? (int)s_ui.pref_temp_theme : 2;
                        int u_idx = (s_ui.pref_temp_upd_mode >= 0 && s_ui.pref_temp_upd_mode <= 2) ? s_ui.pref_temp_upd_mode : 1;
                        int sg = (s_ui.pref_sel_safeguard >= 0 && s_ui.pref_sel_safeguard < ZC_SAFEGUARD_COUNT) ? s_ui.pref_sel_safeguard : 0;

                        static char s_pref_dir_txt[512];
                        snprintf(s_pref_dir_txt, sizeof(s_pref_dir_txt), "%s",
                                 s_ui.dir_path[0] ? s_ui.dir_path : "(Not selected - click Change...)");

                        CLAY(CLAY_ID("ZCPrefHeader"), {
                            .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() }, .padding = { 0, 0, 0, 2 }, .childGap = 3 }
                        }) {
                            CLAY_TEXT(CLAY_STRING("Settings & Preferences"), { .textColor = th->text_primary, .fontSize = 15, .fontId = ZC_FONT_BOLD });
                            CLAY_TEXT(CLAY_STRING("Configure patcher behavior, workspace appearance, update mode, and safeguards."),
                                      { .textColor = th->text_secondary, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                        }

                        /* Card 1: PATCHER & CONSOLE BEHAVIOR (1:1 zc_config.c:2645-2672 & 3044-3068) */
                        CLAY(CLAY_ID("ZCPrefCardBehavior"), {
                            .layout = {
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() },
                                .padding = { 12, 12, 10, 10 },
                                .childGap = 7
                            },
                            .backgroundColor = th->card_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(6),
                            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border }
                        }) {
                            CLAY_TEXT(CLAY_STRING("PATCHER & CONSOLE BEHAVIOR"), { .textColor = th->text_accent_blue, .fontSize = 11, .fontId = ZC_FONT_BOLD });
                            CLAY(CLAY_ID("ZCPrefBehSep"), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                                .backgroundColor = th->card_border
                            }) {}
                            CLAY(CLAY_ID("ZCPrefBeh1"), {
                                .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() }, .childGap = 1 }
                            }) {
                                render_pref_checkbox_ex(CLAY_ID("ZCPrefRemember"), CLAY_ID("ZCPrefRememberCb"),
                                                        "Remember last component, resolution & UI selections on startup",
                                                        s_ui.pref_temp_remember, 20.0f, 12, 0.0f);
                                CLAY(CLAY_ID("ZCPrefBeh1D"), { .layout = { .padding = { 22, 0, 0, 0 }, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(18) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                    CLAY_TEXT(CLAY_STRING("Restores components, resolution, sphere mode, and toggles on startup"),
                                              { .textColor = th->text_dim, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                                }
                            }
                            CLAY(CLAY_ID("ZCPrefBeh2"), {
                                .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() }, .childGap = 1 }
                            }) {
                                render_pref_checkbox_ex(CLAY_ID("ZCPrefAutoScroll"), CLAY_ID("ZCPrefAutoScrollCb"),
                                                        "Auto-scroll diagnostic console to bottom on new output",
                                                        s_ui.pref_temp_autoscroll, 20.0f, 12, 0.0f);
                                CLAY(CLAY_ID("ZCPrefBeh2D"), { .layout = { .padding = { 22, 0, 0, 0 }, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(18) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                    CLAY_TEXT(CLAY_STRING("Keeps diagnostic console scrolled to newest log lines during patching"),
                                              { .textColor = th->text_dim, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                                }
                            }
                            CLAY(CLAY_ID("ZCPrefBeh3"), {
                                .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() }, .childGap = 1 }
                            }) {
                                render_pref_checkbox_ex(CLAY_ID("ZCPrefMinLaunch"), CLAY_ID("ZCPrefMinLaunchCb"),
                                                        "Minimize patcher automatically when launching Zuma Deluxe",
                                                        s_ui.pref_temp_min_launch, 20.0f, 12, 0.0f);
                                CLAY(CLAY_ID("ZCPrefBeh3D"), { .layout = { .padding = { 22, 0, 0, 0 }, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(18) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                    CLAY_TEXT(CLAY_STRING("Minimizes the patcher automatically when Zuma Deluxe starts"),
                                              { .textColor = th->text_dim, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                                }
                            }
                        }

                        /* Card 2: WORKSPACE & ENVIRONMENT (1:1 zc_clay_ui.c:4691-4730) */
                        CLAY(CLAY_ID("ZCPrefCardWork"), {
                            .layout = {
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() },
                                .padding = { 12, 12, 10, 10 },
                                .childGap = 8
                            },
                            .backgroundColor = th->card_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(6),
                            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border }
                        }) {
                            CLAY_TEXT(CLAY_STRING("WORKSPACE & ENVIRONMENT"), { .textColor = th->text_accent_blue, .fontSize = 11, .fontId = ZC_FONT_BOLD });
                            CLAY(CLAY_ID("ZCPrefWorkSep"), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                                .backgroundColor = th->card_border
                            }) {}
                            bool one_row = (mw >= 470.0f);
                            CLAY(CLAY_ID("ZCPrefWorkRow1"), {
                                .layout = {
                                    .layoutDirection = one_row ? CLAY_LEFT_TO_RIGHT : CLAY_TOP_TO_BOTTOM,
                                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() },
                                    .childGap = 6,
                                    .childAlignment = one_row ? (Clay_ChildAlignment){ .y = CLAY_ALIGN_Y_CENTER } : (Clay_ChildAlignment){ .x = CLAY_ALIGN_X_LEFT }
                                }
                            }) {
                                CLAY(CLAY_ID("ZCPrefThemePart"), {
                                    .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { one_row ? CLAY_SIZING_FIT() : CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 6, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                                }) {
                                    CLAY(CLAY_ID("ZCPrefLblTheme"), { .layout = { .sizing = { CLAY_SIZING_FIXED(50), CLAY_SIZING_FIXED(24) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                        CLAY_TEXT(CLAY_STRING("Theme:"), { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                    }
                                    bool th_hov = (s_ui.pref_open_combo == 1) || is_hov_any(CLAY_ID("ZCPrefComboTheme"));
                                    CLAY(CLAY_ID("ZCPrefComboTheme"), {
                                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { one_row ? CLAY_SIZING_FIXED(132) : CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .padding = { 8, 8, 0, 0 }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                                        .backgroundColor = combo_bg,
                                        .cornerRadius = CLAY_CORNER_RADIUS(3),
                                        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th_hov ? th->text_accent_blue : combo_bd }
                                    }) {
                                        CLAY_TEXT(cs(s_theme_labels[t_idx]), { .textColor = th->text_primary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                                        CLAY(CLAY_ID("ZCPrefComboThemeSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                                        CLAY_TEXT(CLAY_STRING("v"), { .textColor = th->text_secondary, .fontSize = 11, .fontId = ZC_FONT_MONO_REGULAR });
                                    }
                                }
                                if (one_row) {
                                    CLAY(CLAY_ID("ZCPrefWorkGap1"), { .layout = { .sizing = { CLAY_SIZING_FIXED(8), CLAY_SIZING_FIXED(24) } } }) {}
                                }
                                CLAY(CLAY_ID("ZCPrefUpdPart"), {
                                    .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 6, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                                }) {
                                    CLAY(CLAY_ID("ZCPrefLblUpd"), { .layout = { .sizing = { CLAY_SIZING_FIXED(84), CLAY_SIZING_FIXED(24) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                        CLAY_TEXT(CLAY_STRING("Auto-Update:"), { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                    }
                                    bool up_hov = (s_ui.pref_open_combo == 2) || is_hov_any(CLAY_ID("ZCPrefComboUpd"));
                                    CLAY(CLAY_ID("ZCPrefComboUpd"), {
                                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .padding = { 8, 8, 0, 0 }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                                        .backgroundColor = combo_bg,
                                        .cornerRadius = CLAY_CORNER_RADIUS(3),
                                        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = up_hov ? th->text_accent_blue : combo_bd }
                                    }) {
                                        CLAY_TEXT(cs(s_upd_labels[u_idx]), { .textColor = th->text_primary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                                        CLAY(CLAY_ID("ZCPrefComboUpdSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                                        CLAY_TEXT(CLAY_STRING("v"), { .textColor = th->text_secondary, .fontSize = 11, .fontId = ZC_FONT_MONO_REGULAR });
                                    }
                                }
                            }

                            render_pref_checkbox_ex(CLAY_ID("ZCPrefAutoPreset"), CLAY_ID("ZCPrefAutoPresetCb"),
                                                    "Auto-apply last active patch preset on startup",
                                                    s_ui.pref_temp_auto_apply, 20.0f, 12, 0.0f);

                            CLAY(CLAY_ID("ZCPrefDirRow"), {
                                .layout = {
                                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) },
                                    .childGap = 8,
                                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                }
                            }) {
                                CLAY(CLAY_ID("ZCPrefLblDir"), { .layout = { .sizing = { CLAY_SIZING_FIXED(84), CLAY_SIZING_FIXED(20) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                    CLAY_TEXT(CLAY_STRING("Zuma Folder:"), { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                }
                                CLAY(CLAY_ID("ZCPrefTxtDir"), {
                                    .layout = {
                                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) },
                                        .padding = { 8, 8, 0, 0 },
                                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                    },
                                    .backgroundColor = inset_bg,
                                    .cornerRadius = CLAY_CORNER_RADIUS(3),
                                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border },
                                    .clip = { .horizontal = true }
                                }) {
                                    CLAY_TEXT(cs(s_pref_dir_txt), {
                                        .textColor = s_ui.dir_path[0] ? th->text_accent_green : th->text_dim,
                                        .fontSize = 11,
                                        .fontId = ZC_FONT_MONO_REGULAR,
                                        .wrapMode = CLAY_TEXT_WRAP_NONE
                                    });
                                }
                                render_modal_btn_wh(CLAY_ID("ZCPrefBtnChangeZuma"), "Change...", 0, false, 80.0f, 24.0f);
                            }
                        }

                        /* Card 3: NOTIFICATIONS & SAFEGUARDS (1:1 zc_clay_ui.c:4732-4773 & zc_config.c:2720-2750) */
                        CLAY(CLAY_ID("ZCPrefCardSafe"), {
                            .layout = {
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() },
                                .padding = { 12, 12, 10, 10 },
                                .childGap = 9
                            },
                            .backgroundColor = th->card_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(6),
                            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border }
                        }) {
                            CLAY_TEXT(CLAY_STRING("NOTIFICATIONS & SAFEGUARDS"), { .textColor = th->text_accent_blue, .fontSize = 11, .fontId = ZC_FONT_BOLD });
                            CLAY(CLAY_ID("ZCPrefSafeSep"), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                                .backgroundColor = th->card_border
                            }) {}
                            CLAY(CLAY_ID("ZCPrefSafeRow1"), {
                                .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 8, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                            }) {
                                CLAY(CLAY_ID("ZCPrefSafeLabel"), { .layout = { .sizing = { CLAY_SIZING_FIXED(98), CLAY_SIZING_FIXED(24) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                    CLAY_TEXT(CLAY_STRING("Safeguard Rule:"), { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                }
                                bool sg_hov = (s_ui.pref_open_combo == 3) || is_hov_any(CLAY_ID("ZCPrefComboSafe"));
                                CLAY(CLAY_ID("ZCPrefComboSafe"), {
                                    .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .padding = { 8, 8, 0, 0 }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                                    .backgroundColor = combo_bg,
                                    .cornerRadius = CLAY_CORNER_RADIUS(3),
                                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = sg_hov ? th->text_accent_blue : combo_bd },
                                    .clip = { .horizontal = true }
                                }) {
                                    CLAY_TEXT(cs(s_safeguard_names[sg]), { .textColor = th->text_primary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                                    CLAY(CLAY_ID("ZCPrefComboSafeSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                                    CLAY_TEXT(CLAY_STRING("v"), { .textColor = th->text_secondary, .fontSize = 11, .fontId = ZC_FONT_MONO_REGULAR });
                                }
                            }
                            CLAY(CLAY_ID("ZCPrefSafeRow2"), {
                                .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 10, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                            }) {
                                bool sg_perm = s_ui.pref_temp_warn_perm[sg];
                                bool sg_sess = sg_perm || s_ui.pref_temp_warn_sess[sg];
                                int muted_cnt = 0;
                                for (int k = 0; k < ZC_SAFEGUARD_COUNT; ++k) {
                                    if (s_ui.pref_temp_warn_sess[k] || s_ui.pref_temp_warn_perm[k]) muted_cnt++;
                                }
                                static char s_rst_lbl[32];
                                if (muted_cnt > 0) snprintf(s_rst_lbl, sizeof(s_rst_lbl), "Reset All (%d)", muted_cnt);
                                else               snprintf(s_rst_lbl, sizeof(s_rst_lbl), "Reset All");
                                render_pref_checkbox_ex_d(CLAY_ID("ZCPrefSafeChkSess"), CLAY_ID("ZCPrefSafeChkSessCb"),
                                                          "Mute this session", sg_sess, 20.0f, 12, 146.0f, sg_perm);
                                render_pref_checkbox_ex_d(CLAY_ID("ZCPrefSafeChkPerm"), CLAY_ID("ZCPrefSafeChkPermCb"),
                                                          "Mute permanently", sg_perm, 20.0f, 12, 146.0f, false);
                                render_modal_btn_wh(CLAY_ID("ZCPrefSafeBtnResetAll"), s_rst_lbl, 0, muted_cnt == 0, 0.0f, 24.0f);
                            }
                        }

                        /* Bottom Action Buttons (1:1 zc_clay_ui.c:4775-4810) */
                        CLAY(CLAY_ID("ZCPrefBottomRow"), {
                            .layout = {
                                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(30) },
                                .padding = { 0, 0, 1, 1 },
                                .childGap = 8,
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                            }
                        }) {
                            render_modal_btn_wh(CLAY_ID("ZCPrefResetDefaults"), "Reset Defaults", 0, false, 118.0f, 28.0f);
                            CLAY(CLAY_ID("ZCPrefBottomSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                            render_modal_btn_wh(CLAY_ID("ZCPrefBtnCancel"), "Cancel", 0, false, 86.0f, 28.0f);
                            render_modal_btn_wh(CLAY_ID("ZCPrefBtnSave"), "Save & Apply", 1, false, 110.0f, 28.0f);
                        }
                    } else if (s_ui.open_modal == ZC_MODAL_PRESETS) {
                        bool dark = (s_ui.theme == ZC_THEME_DARK);
                        Clay_Color inset_bg = dark ? (Clay_Color){ 20, 23, 30, 255 } : (Clay_Color){ 246, 249, 253, 255 };
                        Clay_Color field_bg = dark ? (Clay_Color){ 18, 21, 27, 255 } : (Clay_Color){ 255, 255, 255, 255 };
                        Clay_Color sel_bg   = dark ? (Clay_Color){ 34, 88, 152, 255 } : (Clay_Color){ 24, 90, 175, 255 };
                        Clay_Color hov_bg   = dark ? (Clay_Color){ 34, 40, 52, 255 } : (Clay_Color){ 230, 238, 250, 255 };
                        Clay_Color sel_fg   = (Clay_Color){ 255, 255, 255, 255 };
                        int max_presets = MAX_PRESETS;
                        bool has_sel = (s_ui.selected_preset >= 0 && s_ui.selected_preset < s_ui.preset_count);
                        const zc_preset_t *pr = &s_ui.preset_draft;
                        bool pr_full = (!s_ui.is_lite && pr->full_game_mode);
                        bool pr_off = pr->official_spheres;
                        int total_avail = count_available_comps_unlocked();
                        int checked_cnt = count_checked_comps_unlocked(pr->comp_checked);

                        static char s_pres_cnt[24];
                        static char s_pres_name[96];
                        static char s_pres_w[16];
                        static char s_pres_h[16];
                        static char s_pres_comp[48];
                        static char s_pres_foot[256];
                        snprintf(s_pres_cnt, sizeof(s_pres_cnt), "%d / %d", s_ui.preset_count, max_presets);
                        snprintf(s_pres_name, sizeof(s_pres_name), "%s",
                                 pr->name[0] ? pr->name : "Enter preset name...");
                        snprintf(s_pres_w, sizeof(s_pres_w), "%d", pr_full ? 1200 : (pr->width >= 480 ? pr->width : 640));
                        snprintf(s_pres_h, sizeof(s_pres_h), "%d", pr_full ? 675  : (pr->height >= 320 ? pr->height : 480));
                        snprintf(s_pres_comp, sizeof(s_pres_comp), "%d / %d active", checked_cnt, total_avail);
                        if (s_ui.preset_footer_note[0]) {
                            snprintf(s_pres_foot, sizeof(s_pres_foot), "%s", s_ui.preset_footer_note);
                        } else {
                            snprintf(s_pres_foot, sizeof(s_pres_foot), "Config: properties/zucomplexconf.ini");
                        }

                        CLAY(CLAY_ID("ZCPresetsHeader"), {
                            .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() }, .padding = { 0, 0, 0, 2 }, .childGap = 3 }
                        }) {
                            CLAY_TEXT(CLAY_STRING("Patch Presets"), { .textColor = th->text_primary, .fontSize = 15, .fontId = ZC_FONT_BOLD });
                            CLAY_TEXT(CLAY_STRING("Save, switch, or apply reusable resolution, sphere, and component presets."),
                                      { .textColor = th->text_secondary, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                        }

                        CLAY(CLAY_ID("ZCPresetsCard"), {
                            .layout = {
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() },
                                .padding = { 12, 12, 10, 12 },
                                .childGap = 9
                            },
                            .backgroundColor = th->card_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(6),
                            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border }
                        }) {
                            CLAY(CLAY_ID("ZCPresetsCardTop"), {
                                .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(16) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                            }) {
                                CLAY_TEXT(CLAY_STRING("SAVED PATCH PRESETS"), { .textColor = th->text_accent_blue, .fontSize = 11, .fontId = ZC_FONT_BOLD });
                                CLAY(CLAY_ID("ZCPresetsCardTopSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                                if (s_ui.preset_dirty && has_sel) {
                                    CLAY_TEXT(CLAY_STRING("* Unsaved changes"), { .textColor = th->text_accent_blue, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                                }
                            }
                            CLAY(CLAY_ID("ZCPresetsCardSep"), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                                .backgroundColor = th->card_border
                            }) {}

                            bool two_col = (mw >= 540.0f);
                            CLAY(CLAY_ID("ZCPresetsCols"), {
                                .layout = {
                                    .layoutDirection = two_col ? CLAY_LEFT_TO_RIGHT : CLAY_TOP_TO_BOTTOM,
                                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() },
                                    .childGap = 14
                                }
                            }) {
                                /* Left Column: Saved Presets List + New Preset Button */
                                CLAY(CLAY_ID("ZCPresetsLeft"), {
                                    .layout = {
                                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                        .sizing = { two_col ? CLAY_SIZING_FIXED(212) : CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() },
                                        .childGap = 8
                                    }
                                }) {
                                    CLAY(CLAY_ID("ZCPresetsListHdr"), {
                                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(18) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                                    }) {
                                        CLAY_TEXT(CLAY_STRING("Saved Presets"), { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                        CLAY(CLAY_ID("ZCPresetsListHdrSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                                        CLAY_TEXT(cs(s_pres_cnt), { .textColor = th->text_dim, .fontSize = 11, .fontId = ZC_FONT_MONO_REGULAR });
                                    }

                                    CLAY(CLAY_ID("ZCPresetsListBox"), {
                                        .layout = {
                                            .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(two_col ? 212 : 120) },
                                            .padding = { 4, 4, 4, 4 },
                                            .childGap = 2
                                        },
                                        .backgroundColor = inset_bg,
                                        .cornerRadius = CLAY_CORNER_RADIUS(4),
                                        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border },
                                        .clip = { .vertical = true }
                                    }) {
                                        if (s_ui.preset_count == 0) {
                                            CLAY(CLAY_ID("ZCPresetEmpty"), {
                                                .layout = {
                                                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                                                    .padding = { 8, 8, 8, 8 },
                                                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                                                }
                                            }) {
                                                CLAY_TEXT(CLAY_STRING("No presets saved.\nClick '+ New Preset' below."),
                                                          { .textColor = th->text_dim, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_WORDS, .textAlignment = CLAY_TEXT_ALIGN_CENTER });
                                            }
                                        } else {
                                            for (int p = 0; p < s_ui.preset_count; ++p) {
                                                bool is_sel = (s_ui.selected_preset == p);
                                                bool is_act = (s_ui.active_preset == p);
                                                bool is_hov = is_hov_any(CLAY_IDI("ZCPresetRow", p));
                                                Clay_Color rbg = is_sel ? sel_bg : (is_hov ? hov_bg : (Clay_Color){ 0, 0, 0, 0 });
                                                Clay_Color rbd = is_sel ? th->text_accent_blue : (is_hov ? th->btn_border : (Clay_Color){ 0, 0, 0, 0 });
                                                Clay_Color rfg = is_sel ? sel_fg : th->text_primary;
                                                CLAY(CLAY_IDI("ZCPresetRow", p), {
                                                    .layout = {
                                                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(26) },
                                                        .padding = { 8, 8, 0, 0 },
                                                        .childGap = 6,
                                                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                                    },
                                                    .backgroundColor = rbg,
                                                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                                                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = rbd }
                                                }) {
                                                    if (is_act) {
                                                        CLAY_TEXT(CLAY_STRING("*"), { .textColor = is_sel ? sel_fg : th->text_accent_green, .fontSize = 12, .fontId = ZC_FONT_BOLD });
                                                    }
                                                    CLAY(CLAY_IDI("ZCPresetNameBox", p), {
                                                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(18) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                                                        .clip = { .horizontal = true }
                                                    }) {
                                                        CLAY_TEXT(cs(s_ui.presets[p].name), {
                                                            .textColor = rfg,
                                                            .fontSize = 12,
                                                            .fontId = is_sel ? ZC_FONT_BOLD : ZC_FONT_REGULAR,
                                                            .wrapMode = CLAY_TEXT_WRAP_NONE
                                                        });
                                                    }
                                                }
                                            }
                                        }
                                    }

                                    CLAY(CLAY_ID("ZCPresetCreateRow"), {
                                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(28) } }
                                    }) {
                                        render_modal_btn_wh(CLAY_ID("ZCPresetSaveBtn"), "+ New Preset", 2, s_ui.preset_count >= max_presets, 0.0f, 28.0f);
                                    }
                                }

                                /* Right Column: Preset Editor + Save Changes / Apply Preset / Delete Row */
                                CLAY(CLAY_ID("ZCPresetsRight"), {
                                    .layout = {
                                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() },
                                        .childGap = 8
                                    }
                                }) {
                                    CLAY(CLAY_ID("ZCPresetsEdHdr"), {
                                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(18) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                                    }) {
                                        CLAY_TEXT(cs(has_sel ? "Preset Configuration (Editable)" : "New Preset Configuration"),
                                                  { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                                    }

                                    CLAY(CLAY_ID("ZCPresetsEditorBox"), {
                                        .layout = {
                                            .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                            .sizing = { CLAY_SIZING_GROW(0), two_col ? CLAY_SIZING_FIXED(212) : CLAY_SIZING_FIT() },
                                            .padding = { 12, 12, 14, 14 },
                                            .childGap = 8
                                        },
                                        .backgroundColor = inset_bg,
                                        .cornerRadius = CLAY_CORNER_RADIUS(4),
                                        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border }
                                    }) {
                                        /* Row 1: Name */
                                        CLAY(CLAY_ID("ZCPresetsRowName"), {
                                            .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 8, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                                        }) {
                                            CLAY(CLAY_ID("ZCPresetsLblName"), { .layout = { .sizing = { CLAY_SIZING_FIXED(84), CLAY_SIZING_FIXED(20) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                                CLAY_TEXT(CLAY_STRING("Name:"), { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                            }
                                            bool name_hov = is_hov_any(CLAY_ID("ZCPresetRenBtn"));
                                            CLAY(CLAY_ID("ZCPresetRenBtn"), {
                                                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .padding = { 8, 8, 0, 0 }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                                                .backgroundColor = field_bg,
                                                .cornerRadius = CLAY_CORNER_RADIUS(4),
                                                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = name_hov ? th->text_accent_blue : th->btn_border },
                                                .clip = { .horizontal = true }
                                            }) {
                                                CLAY_TEXT(cs(s_pres_name), {
                                                    .textColor = pr->name[0] ? th->text_primary : th->text_dim,
                                                    .fontSize = 12,
                                                    .fontId = ZC_FONT_REGULAR,
                                                    .wrapMode = CLAY_TEXT_WRAP_NONE
                                                });
                                            }
                                        }

                                        /* Row 2: Mode */
                                        CLAY(CLAY_ID("ZCPresetsRowMode"), {
                                            .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 8, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                                        }) {
                                            CLAY(CLAY_ID("ZCPresetsLblMode"), { .layout = { .sizing = { CLAY_SIZING_FIXED(84), CLAY_SIZING_FIXED(20) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                                CLAY_TEXT(CLAY_STRING("Mode:"), { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                            }
                                            CLAY(CLAY_ID("ZCPresetsModeGroup"), {
                                                .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 6 }
                                            }) {
                                                render_modal_btn_wh(CLAY_ID("ZCPresetMode0"), "Patch-Only", (!pr_full) ? 1 : 0, false, 0.0f, 24.0f);
                                                render_modal_btn_wh(CLAY_ID("ZCPresetMode1"), "Full-Game",  (pr_full) ? 1 : 0, s_ui.is_lite, 0.0f, 24.0f);
                                            }
                                        }

                                        /* Row 3: Resolution */
                                        CLAY(CLAY_ID("ZCPresetsRowRes"), {
                                            .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 8, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                                        }) {
                                            CLAY(CLAY_ID("ZCPresetsLblRes"), { .layout = { .sizing = { CLAY_SIZING_FIXED(84), CLAY_SIZING_FIXED(20) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                                CLAY_TEXT(CLAY_STRING("Resolution:"), { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                            }
                                            CLAY(CLAY_ID("ZCPresetsResGroup"), {
                                                .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 6 }
                                            }) {
                                                int rpres = pr->res_preset;
                                                render_modal_btn_wh(CLAY_ID("ZCPresetRes0"), "640x480",  (!pr_full && rpres == 0) ? 1 : 0, pr_full, 0.0f, 24.0f);
                                                render_modal_btn_wh(CLAY_ID("ZCPresetRes1"), "1200x675", (!pr_full && rpres == 1) ? 1 : 0, pr_full, 0.0f, 24.0f);
                                                render_modal_btn_wh(CLAY_ID("ZCPresetRes2"), "Custom",   (!pr_full && rpres == 2) ? 1 : 0, pr_full, 0.0f, 24.0f);
                                            }
                                        }

                                        /* Row 4: Size (W x H) */
                                        CLAY(CLAY_ID("ZCPresetsRowSize"), {
                                            .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 8, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                                        }) {
                                            CLAY(CLAY_ID("ZCPresetsLblSize"), { .layout = { .sizing = { CLAY_SIZING_FIXED(84), CLAY_SIZING_FIXED(20) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                                CLAY_TEXT(CLAY_STRING("Size (W x H):"), { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                            }
                                            CLAY(CLAY_ID("ZCPresetsSizeGroup"), {
                                                .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 4, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                                            }) {
                                                bool size_on = !pr_full;
                                                CLAY(CLAY_ID("ZCPresetEditW"), {
                                                    .layout = { .sizing = { CLAY_SIZING_FIXED(66), CLAY_SIZING_FIXED(24) }, .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER } },
                                                    .backgroundColor = size_on ? field_bg : th->bar_bg,
                                                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                                                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = (size_on && is_hov_any(CLAY_ID("ZCPresetEditW"))) ? th->text_accent_blue : th->btn_border }
                                                }) {
                                                    CLAY_TEXT(cs(s_pres_w), { .textColor = size_on ? th->text_primary : th->text_dim, .fontSize = 12, .fontId = ZC_FONT_MONO_REGULAR });
                                                }
                                                CLAY(CLAY_ID("ZCPresetLblX"), { .layout = { .sizing = { CLAY_SIZING_FIXED(14), CLAY_SIZING_FIXED(24) }, .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER } } }) {
                                                    CLAY_TEXT(CLAY_STRING("x"), { .textColor = th->text_dim, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                                }
                                                CLAY(CLAY_ID("ZCPresetEditH"), {
                                                    .layout = { .sizing = { CLAY_SIZING_FIXED(66), CLAY_SIZING_FIXED(24) }, .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER } },
                                                    .backgroundColor = size_on ? field_bg : th->bar_bg,
                                                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                                                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = (size_on && is_hov_any(CLAY_ID("ZCPresetEditH"))) ? th->text_accent_blue : th->btn_border }
                                                }) {
                                                    CLAY_TEXT(cs(s_pres_h), { .textColor = size_on ? th->text_primary : th->text_dim, .fontSize = 12, .fontId = ZC_FONT_MONO_REGULAR });
                                                }
                                                CLAY_TEXT(cs(pr_full ? "Fixed" : "px"), { .textColor = th->text_dim, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                            }
                                        }

                                        /* Row 5: Ball Spheres */
                                        CLAY(CLAY_ID("ZCPresetsRowSph"), {
                                            .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 8, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                                        }) {
                                            CLAY(CLAY_ID("ZCPresetsLblSph"), { .layout = { .sizing = { CLAY_SIZING_FIXED(84), CLAY_SIZING_FIXED(20) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                                CLAY_TEXT(CLAY_STRING("Ball Spheres:"), { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                            }
                                            CLAY(CLAY_ID("ZCPresetsSphGroup"), {
                                                .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 6 }
                                            }) {
                                                render_modal_btn_wh(CLAY_ID("ZCPresetSph0"), "Official", (!pr_full && pr_off) ? 1 : 0, pr_full, 0.0f, 24.0f);
                                                render_modal_btn_wh(CLAY_ID("ZCPresetSph1"), "Legacy",   (!pr_full && !pr_off) ? 1 : 0, pr_full, 0.0f, 24.0f);
                                            }
                                        }

                                        /* Row 6: Components */
                                        CLAY(CLAY_ID("ZCPresetsRowComp"), {
                                            .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childGap = 8, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                                        }) {
                                            CLAY(CLAY_ID("ZCPresetsLblComp"), { .layout = { .sizing = { CLAY_SIZING_FIXED(84), CLAY_SIZING_FIXED(20) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                                CLAY_TEXT(CLAY_STRING("Components:"), { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                            }
                                            CLAY(CLAY_ID("ZCPresetsValComp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(20) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                                CLAY_TEXT(cs(s_pres_comp), { .textColor = th->text_primary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                                            }
                                            render_modal_btn_wh(CLAY_ID("ZCPresetOverBtn"), "Sync Main", 0, false, 88.0f, 24.0f);
                                        }
                                    }

                                    CLAY(CLAY_ID("ZCPresetsEdActRow"), {
                                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(28) }, .childGap = 8 }
                                    }) {
                                        render_modal_btn_wh(CLAY_ID("ZCPresetBtnSaveChanges"), "Save Changes", 0, !has_sel, 0.0f, 28.0f);
                                        render_modal_btn_wh(CLAY_ID("ZCPresetApplyBtn"), "Apply Preset", 1, !has_sel, 0.0f, 28.0f);
                                        render_modal_btn_wh(CLAY_ID("ZCPresetDelBtn"), "Delete", 3, !has_sel, 78.0f, 28.0f);
                                    }
                                }
                            }
                        }

                        /* Bottom Footer (Config Path / Note | Close) */
                        CLAY(CLAY_ID("ZCPresetsFooterRow"), {
                            .layout = {
                                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(30) },
                                .padding = { 0, 0, 1, 1 },
                                .childGap = 12,
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                            }
                        }) {
                            CLAY(CLAY_ID("ZCPresetsFooterTxt"), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(20) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                                .clip = { .horizontal = true }
                            }) {
                                CLAY_TEXT(cs(s_pres_foot), { .textColor = th->text_dim, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                            }
#ifndef ZC_MOBILE_UI
                            render_modal_btn_wh(CLAY_ID("ZCModalClose"), "Close", 0, false, 96.0f, 28.0f);
#endif
                        }
                    } else if (s_ui.open_modal == ZC_MODAL_SHORTCUTS) {
                        bool sc_dark = (s_ui.theme == ZC_THEME_DARK);
                        Clay_Color sc_card_bg = sc_dark ? (Clay_Color){ 26, 32, 44, 255 } : (Clay_Color){ 255, 255, 255, 255 };
                        Clay_Color sc_card_bd = sc_dark ? (Clay_Color){ 45, 55, 75, 255 } : (Clay_Color){ 218, 224, 233, 255 };
                        Clay_Color sc_sep_col = sc_dark ? (Clay_Color){ 38, 48, 66, 255 } : (Clay_Color){ 230, 235, 242, 255 };
                        Clay_Color sc_alt_col = sc_dark ? (Clay_Color){ 31, 38, 52, 255 } : (Clay_Color){ 247, 249, 252, 255 };
                        Clay_Color sc_bdg_bg  = sc_dark ? (Clay_Color){ 36, 44, 60, 255 } : (Clay_Color){ 230, 236, 245, 255 };
                        Clay_Color sc_bdg_bd  = sc_dark ? (Clay_Color){ 62, 78, 104, 255 } : (Clay_Color){ 195, 206, 222, 255 };
                        Clay_Color sc_bdg_fg  = sc_dark ? (Clay_Color){ 140, 195, 255, 255 } : (Clay_Color){ 20, 90, 190, 255 };

                        static const char *s_sc_titles[3] = {
                            "FILE & PATCHING ACTIONS",
                            "SETTINGS & APPEARANCE",
                            "RESOLUTION & CONSOLE NAVIGATION"
                        };
                        static const int s_sc_counts[3] = { 5, 4, 4 };
                        static const struct { const char *desc; const char *key; } s_sc_items[3][5] = {
                            {
                                { "Select Game Folder (Browse)", "Ctrl + O" },
                                { "Patch Zuma Deluxe Executable", "Ctrl + P" },
                                { "Restore Vanilla Game Files", "Ctrl + R" },
                                { "Launch Patched Zuma Deluxe", "Ctrl + L" },
                                { "Exit Application", "Alt + F4" }
                            },
                            {
                                { "Open Settings & Preferences", "Ctrl + ," },
                                { "Open Patch Presets", "Ctrl + Shift + P" },
                                { "Toggle Dark / Light Theme", "Ctrl + T" },
                                { "Keyboard Shortcuts Dialog", "Ctrl + H" }
                            },
                            {
                                { "Switch Custom Res Width / Height", "Tab" },
                                { "Cancel / Deselect Input Field", "Esc" },
                                { "Commit Custom Resolution", "Enter" },
                                { "Scroll Diagnostic Console", "Wheel / Shift+Wheel" }
                            }
                        };

                        CLAY(CLAY_ID("ZCSCHeader"), {
                            .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() }, .padding = { 0, 0, 0, 2 }, .childGap = 3 }
                        }) {
                            CLAY_TEXT(CLAY_STRING("Keyboard Shortcuts"), { .textColor = th->text_accent_blue, .fontSize = 18, .fontId = ZC_FONT_BOLD });
                            CLAY_TEXT(CLAY_STRING("One function, one shortcut - unified controls for Zuma Deluxe modding"),
                                      { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                        }

                        for (int c = 0; c < 3; ++c) {
                            CLAY(CLAY_IDI("ZCSCCard", c), {
                                .layout = {
                                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() },
                                    .padding = { 10, 10, 8, 8 },
                                    .childGap = 1
                                },
                                .backgroundColor = sc_card_bg,
                                .cornerRadius = CLAY_CORNER_RADIUS(8),
                                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = sc_card_bd }
                            }) {
                                CLAY_TEXT(cs(s_sc_titles[c]), { .textColor = th->text_accent_blue, .fontSize = 11, .fontId = ZC_FONT_BOLD });
                                CLAY(CLAY_IDI("ZCSCSep", c), {
                                    .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                                    .backgroundColor = sc_sep_col
                                }) {}
                                for (int r = 0; r < s_sc_counts[c]; ++r) {
                                    int ruid = c * 10 + r;
                                    CLAY(CLAY_IDI("ZCSCRow", ruid), {
                                        .layout = {
                                            .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(22) },
                                            .padding = { 4, 4, 0, 0 },
                                            .childGap = 8,
                                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                        },
                                        .backgroundColor = (r % 2 == 1) ? sc_alt_col : (Clay_Color){ 0, 0, 0, 0 },
                                        .cornerRadius = CLAY_CORNER_RADIUS(3)
                                    }) {
                                        CLAY_TEXT(cs(s_sc_items[c][r].desc), { .textColor = th->text_primary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                                        CLAY(CLAY_IDI("ZCSCRowSp", ruid), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                                        CLAY(CLAY_IDI("ZCSCKey", ruid), {
                                            .layout = {
                                                .sizing = { CLAY_SIZING_FIXED(158), CLAY_SIZING_FIXED(20) },
                                                .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                                            },
                                            .backgroundColor = sc_bdg_bg,
                                            .cornerRadius = CLAY_CORNER_RADIUS(6),
                                            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = sc_bdg_bd }
                                        }) {
                                            CLAY_TEXT(cs(s_sc_items[c][r].key), { .textColor = sc_bdg_fg, .fontSize = 11, .fontId = ZC_FONT_MONO_BOLD, .wrapMode = CLAY_TEXT_WRAP_NONE });
                                        }
                                    }
                                }
                            }
                        }

#ifdef ZC_MOBILE_UI
                        CLAY_TEXT(CLAY_STRING("Press Ctrl+H or Esc to close this dialog"), {
                            .textColor = th->text_secondary, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE
                        });
#else
                        CLAY(CLAY_ID("ZCSCCloseRow"), {
                            .layout = {
                                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(30) },
                                .padding = { 0, 0, 1, 1 },
                                .childGap = 12,
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                            }
                        }) {
                            CLAY_TEXT(CLAY_STRING("Press Ctrl+H or Esc to close this dialog"), {
                                .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE
                            });
                            CLAY(CLAY_ID("ZCSCCloseSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                            render_modal_btn_wh(CLAY_ID("ZCModalClose"), "Close", 0, false, 96.0f, 28.0f);
                        }
#endif
                    } else if (s_ui.open_modal == ZC_MODAL_ABOUT) {
                        const char *a_desc = s_ui.is_lite
                            ? "A native modding utility for patching custom resolutions, 12-ball colors, multi-path (4-10 curves), priority layers & Affinity blend modes, and custom maps into Zuma Deluxe."
                            : "A native modding utility for patching custom resolutions, extra color expansion spheres, WebP/RGBA assets, and custom level features into Zuma Deluxe.";
                        const char *a_lbls[6] = {
                            "Target Game:", "UI Layout Engine:", "Display & Media:",
                            "Engine Expansion:", "Software License:", "Copyright:"
                        };
                        const char *a_vals[6] = {
                            "PopCap Zuma Deluxe (1.0 / 1.1.0.0)",
                            "Clay UI by Nic Barker (zlib License)",
                            s_ui.is_lite
                                ? "Any W x H Resolution, Dynamic Widescreen UI Layout, 32-bit RGBA"
                                : "Any W x H Resolution, Universal WebP Loader & Player, Stacked Overlays, 32-bit RGBA",
                            s_ui.is_lite
                                ? "18 Active DLLs: zumadllchecker, zumaextracolor (12-Ball Colors), zumaextracurve (4-10 Curves), zumapriority, zumablends (33 Affinity Blends), zumacustommap, zumacplxcredit, zumatestingkit, zumadisplay, zumareshandler, zumapathattr, zumaextraoption, zumacolorblind, zumaerrorreport, zumaextraskin, zumacustompath, zumacolorramp, zumaachievement.\n(Omitted in Lite: zumawebploader, zumawebpplayer, zumaoverlay, zumatransition)"
                                : "22 Active DLLs: zumadllchecker, zumaextracolor, zumaextracurve, zumapriority, zumablends (33 Affinity Blends), zumacustommap, zumacplxcredit, zumatestingkit, zumadisplay, zumareshandler, zumapathattr, zumawebploader, zumawebpplayer, zumaoverlay, zumatransition, zumaextraoption, zumacolorblind, zumaerrorreport, zumaextraskin, zumacustompath, zumacolorramp, zumaachievement",
                            "GPLv3 License (Copyleft Open Source)",
                            "Copyright (c) 2026 Rizky Bayuu. All rights reserved."
                        };
#ifdef ZC_MOBILE_UI
                        CLAY_TEXT(cs(s_ui.is_lite ? "ZuCompleluxe Lite" : "ZuCompleluxe"),
                                  { .textColor = th->text_accent_blue, .fontSize = 17, .fontId = ZC_FONT_BOLD });
                        CLAY_TEXT(CLAY_STRING("Zuma Deluxe Modding & Expansion Patcher"),
                                  { .textColor = th->text_primary, .fontSize = 12, .fontId = ZC_FONT_BOLD });
                        CLAY_TEXT(CLAY_STRING("Version v0.9.3"),
                                  { .textColor = th->text_accent_green, .fontSize = 11, .fontId = ZC_FONT_MONO_BOLD });
                        CLAY_TEXT(cs(a_desc), { .textColor = th->text_secondary, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_WORDS });
                        CLAY(CLAY_ID("ZCAboutCard"), {
                            .layout = {
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                .padding = { 10, 10, 8, 8 },
                                .childGap = 5
                            },
                            .backgroundColor = th->bar_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(6),
                            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border }
                        }) {
                            CLAY_TEXT(CLAY_STRING("SOFTWARE INFORMATION"), {
                                .textColor = th->text_accent_blue, .fontSize = 11, .fontId = ZC_FONT_BOLD
                            });
                            CLAY(CLAY_ID("ZCAboutSep"), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                                .backgroundColor = th->card_border
                            }) {}
                            CLAY(CLAY_ID("ZCAboutDevRow"), {
                                .layout = {
                                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                    .childGap = 2
                                }
                            }) {
                                CLAY_TEXT(CLAY_STRING("Author / Creator:"), { .textColor = th->text_secondary, .fontSize = 11, .fontId = ZC_FONT_BOLD });
                                CLAY(CLAY_ID("ZCAboutDevVal"), {
                                    .layout = {
                                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                        .childGap = 6,
                                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                    }
                                }) {
                                    CLAY_TEXT(CLAY_STRING("Rizky Bayuu"), {
                                        .textColor = th->text_primary, .fontSize = 11, .fontId = ZC_FONT_REGULAR
                                    });
                                    CLAY(CLAY_ID("ZCAboutDevGh"), {
                                        .layout = { .sizing = { CLAY_SIZING_FIXED(20), CLAY_SIZING_FIXED(20) } },
                                        .backgroundColor = th->btn_bg,
                                        .cornerRadius = CLAY_CORNER_RADIUS(4)
                                    }) {
                                        CLAY(CLAY_ID("ZCAboutDevGhIcon"), {
                                            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) } },
                                            .custom = { .customData = (void *)(uintptr_t)((s_ui.theme == ZC_THEME_DARK) ? 3 : 5) }
                                        }) {}
                                    }
                                    CLAY(CLAY_ID("ZCAboutDevGl"), {
                                        .layout = { .sizing = { CLAY_SIZING_FIXED(20), CLAY_SIZING_FIXED(20) } },
                                        .backgroundColor = th->btn_bg,
                                        .cornerRadius = CLAY_CORNER_RADIUS(4)
                                    }) {
                                        CLAY(CLAY_ID("ZCAboutDevGlIcon"), {
                                            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) } },
                                            .custom = { .customData = (void *)(uintptr_t)4 }
                                        }) {}
                                    }
                                }
                            }
                            for (int ar = 0; ar < 6; ++ar) {
                                render_about_row(ar + 1, a_lbls[ar], a_vals[ar]);
                            }
                        }
                        CLAY(CLAY_ID("ZCAboutBtns1"), {
                            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_MODAL_BTN_H) }, .childGap = 6 }
                        }) {
                            render_modal_btn(CLAY_ID("ZCAboutUpdBtn"), "Check for Updates", 1, false);
                            render_modal_btn(CLAY_ID("ZCAboutCoffeeBtn"), "Buy Me a Coffee", 4, false);
                        }
                        CLAY(CLAY_ID("ZCAboutBtns2"), {
                            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_MODAL_BTN_H) }, .childGap = 6 }
                        }) {
                            render_modal_btn(CLAY_ID("ZCAboutGhBtn"), "GitHub", 0, false);
                            render_modal_btn(CLAY_ID("ZCAboutGlBtn"), "GitLab", 0, false);
                        }
#else
                        /* Exact Windows 580px About Dialog Parity */
                        CLAY(CLAY_ID("ZCAboutHeaderRow"), {
                            .layout = {
                                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(58) },
                                .childGap = 12,
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                            }
                        }) {
                            CLAY(CLAY_ID("ZCAboutIcon"), {
                                .layout = { .sizing = { CLAY_SIZING_FIXED(48), CLAY_SIZING_FIXED(48) } },
                                .custom = { .customData = (void *)(uintptr_t)6 }
                            }) {}
                            CLAY(CLAY_ID("ZCAboutHdrStack"), {
                                .layout = {
                                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                    .childGap = 2
                                }
                            }) {
                                CLAY_TEXT(cs(s_ui.is_lite ? "ZuCompleluxe Lite" : "ZuCompleluxe"),
                                          { .textColor = th->text_accent_blue, .fontSize = 17, .fontId = ZC_FONT_BOLD });
                                CLAY_TEXT(CLAY_STRING("Zuma Deluxe Modding & Expansion Patcher"),
                                          { .textColor = th->text_primary, .fontSize = 12, .fontId = ZC_FONT_BOLD });
                                CLAY_TEXT(CLAY_STRING("Version v0.9.3"),
                                          { .textColor = th->text_accent_green, .fontSize = 11, .fontId = ZC_FONT_MONO_BOLD });
                            }
                        }
                        CLAY_TEXT(cs(a_desc), { .textColor = th->text_secondary, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_WORDS });
                        CLAY(CLAY_ID("ZCAboutCard"), {
                            .layout = {
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                .padding = { 12, 12, 10, 10 },
                                .childGap = 5
                            },
                            .backgroundColor = th->card_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(6),
                            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border }
                        }) {
                            CLAY_TEXT(CLAY_STRING("SOFTWARE INFORMATION"), {
                                .textColor = th->text_accent_blue, .fontSize = 11, .fontId = ZC_FONT_BOLD
                            });
                            CLAY(CLAY_ID("ZCAboutSep"), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                                .backgroundColor = th->card_border
                            }) {}
                            CLAY(CLAY_ID("ZCAboutDevRow"), {
                                .layout = {
                                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(20) },
                                    .childGap = 4,
                                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                }
                            }) {
                                CLAY(CLAY_ID("ZCAboutDevLbl"), { .layout = { .sizing = { CLAY_SIZING_FIXED(116), CLAY_SIZING_FIXED(19) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                                    CLAY_TEXT(CLAY_STRING("Author / Creator:"), { .textColor = th->text_secondary, .fontSize = 11, .fontId = ZC_FONT_BOLD });
                                }
                                CLAY_TEXT(CLAY_STRING("Rizky Bayuu"), {
                                    .textColor = th->text_primary, .fontSize = 11, .fontId = ZC_FONT_REGULAR
                                });
                                CLAY(CLAY_ID("ZCAboutDevGh"), {
                                    .layout = { .sizing = { CLAY_SIZING_FIXED(20), CLAY_SIZING_FIXED(20) } }
                                }) {
                                    CLAY(CLAY_ID("ZCAboutDevGhIcon"), {
                                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) } },
                                        .custom = { .customData = (void *)(uintptr_t)((s_ui.theme == ZC_THEME_DARK) ? 3 : 5) }
                                    }) {}
                                }
                                CLAY(CLAY_ID("ZCAboutDevGl"), {
                                    .layout = { .sizing = { CLAY_SIZING_FIXED(20), CLAY_SIZING_FIXED(20) } }
                                }) {
                                    CLAY(CLAY_ID("ZCAboutDevGlIcon"), {
                                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) } },
                                        .custom = { .customData = (void *)(uintptr_t)4 }
                                    }) {}
                                }
                            }
                            for (int ar = 0; ar < 6; ++ar) {
                                CLAY(CLAY_IDI("ZCAboutRowD", ar), {
                                    .layout = {
                                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                        .childGap = 4,
                                        .childAlignment = { .y = CLAY_ALIGN_Y_TOP }
                                    }
                                }) {
                                    CLAY(CLAY_IDI("ZCAboutLblD", ar), { .layout = { .sizing = { CLAY_SIZING_FIXED(116), CLAY_SIZING_FIT(0) } } }) {
                                        CLAY_TEXT(cs(a_lbls[ar]), { .textColor = th->text_secondary, .fontSize = 11, .fontId = ZC_FONT_BOLD });
                                    }
                                    CLAY(CLAY_IDI("ZCAboutValD", ar), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } } }) {
                                        CLAY_TEXT(cs(a_vals[ar]), { .textColor = th->text_primary, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_WORDS });
                                    }
                                }
                            }
                        }
                        /* Single 5-button horizontal bottom row matching Windows zc_clay_ui.c & zc_update.c */
                        CLAY(CLAY_ID("ZCAboutBottomBar"), {
                            .layout = {
                                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(32) },
                                .padding = { 0, 0, 1, 1 },
                                .childGap = 8,
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                            }
                        }) {
                            render_modal_btn_w(CLAY_ID("ZCAboutUpdBtn"), "Check for Updates", 1, false, 134);
                            render_modal_btn_w(CLAY_ID("ZCAboutCoffeeBtn"), "Buy Me a Coffee", 4, false, 126);
                            CLAY(CLAY_ID("ZCAboutBtnSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(30) } } }) {}
                            render_modal_btn_w(CLAY_ID("ZCAboutGhBtn"), "GitHub", 0, false, 68);
                            render_modal_btn_w(CLAY_ID("ZCAboutGlBtn"), "GitLab", 0, false, 68);
                            render_modal_btn_w(CLAY_ID("ZCModalClose"), "Close", 0, false, 68);
                        }
#endif
                    } else if (s_ui.open_modal == ZC_MODAL_GITHUB || s_ui.open_modal == ZC_MODAL_GITLAB) {
                        int prov = (s_ui.open_modal == ZC_MODAL_GITLAB) ? 1 : 0;
                        bool conn = s_ui.repo_ui[prov].connected;
                        bool busy = s_ui.repo_ui[prov].busy;
                        /* 1:1 Windows Connect to GitHub / GitLab layout (src/app/zc_clay_ui.c:L5194-5301 & zc_update.c:L4690-4775) */
                        bool r_dark = (s_ui.theme == ZC_THEME_DARK);
                        int r_mode = s_ui.repo_ui[prov].mode;
#ifdef ZC_MOBILE_UI
                        bool r_android = true;
                        bool r_narrow = (mw < 460.0f);
                        s_ui.caret_anim_t += 0.016f;
#else
                        bool r_android = false;
                        bool r_narrow = false;
#endif
                        Clay_Color r_card_bg = r_dark ? (Clay_Color){ 26, 32, 44, 255 } : (Clay_Color){ 255, 255, 255, 255 };
                        Clay_Color r_card_bd = r_dark ? (Clay_Color){ 48, 58, 78, 255 } : (Clay_Color){ 212, 220, 232, 255 };
                        Clay_Color st_col = th->text_primary;
                        if (r_mode == ZC_REPO_UI_CONNECTED && conn) {
                            st_col = (!s_ui.repo_ui[prov].repo_checked || s_ui.repo_ui[prov].repo_ok)
                                ? th->text_accent_green : th->text_accent_amber;
                        }

                        CLAY(CLAY_ID("ZCRepoHeader"), {
                            .layout = {
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT() },
                                .childGap = 4
                            }
                        }) {
                            CLAY(CLAY_ID("ZCRepoTitleWrap"), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(24) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                            }) {
                                CLAY_TEXT(cs(prov == 1 ? "Connect to GitLab" : "Connect to GitHub"),
                                          { .textColor = th->text_accent_blue, .fontSize = 16, .fontId = ZC_FONT_BOLD });
                            }
                            CLAY(CLAY_ID("ZCRepoSubWrap"), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), r_android ? CLAY_SIZING_FIT() : CLAY_SIZING_FIXED(18) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                            }) {
                                CLAY_TEXT(cs(prov == 1
                                             ? "Save a GitLab login session for Full beta-tester updates."
                                             : "Save a GitHub login session for Full beta-tester updates."),
                                          { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = r_android ? CLAY_TEXT_WRAP_WORDS : CLAY_TEXT_WRAP_NONE });
                            }
                        }

                        CLAY(CLAY_ID("ZCRepoCard"), {
                            .layout = {
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .sizing = { CLAY_SIZING_GROW(0), r_android ? CLAY_SIZING_FIT(0) : CLAY_SIZING_GROW(0) },
                                .padding = r_android ? (Clay_Padding){ 12, 12, 10, 10 } : (Clay_Padding){ 16, 16, 14, 14 },
                                .childGap = 8
                            },
                            .backgroundColor = r_card_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(8),
                            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = r_card_bd }
                        }) {
                            CLAY(CLAY_ID("ZCRepoStatusRow"), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), r_android ? CLAY_SIZING_FIT() : CLAY_SIZING_FIXED(22) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                                .clip = { .horizontal = !r_android }
                            }) {
                                CLAY_TEXT(cs(s_ui.repo_ui[prov].status_line), {
                                    .textColor = st_col, .fontSize = 13, .fontId = ZC_FONT_BOLD, .wrapMode = r_android ? CLAY_TEXT_WRAP_WORDS : CLAY_TEXT_WRAP_NONE
                                });
                            }
                            CLAY(CLAY_ID("ZCRepoDetailRow"), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), r_android ? CLAY_SIZING_FIT() : CLAY_SIZING_GROW(0) } }
                            }) {
                                CLAY_TEXT(cs(s_ui.repo_ui[prov].detail_line), {
                                    .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_WORDS
                                });
                            }

                            if (r_mode == ZC_REPO_UI_DEVICE_WAIT) {
                                Clay_Color code_bg = r_dark ? (Clay_Color){ 36, 44, 60, 255 } : (Clay_Color){ 235, 242, 252, 255 };
                                CLAY(CLAY_ID("ZCRepoCodeRow"), {
                                    .layout = {
                                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(34) },
                                        .childGap = 8,
                                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                    }
                                }) {
                                    CLAY(CLAY_ID("ZCRepoCodeLbl"), {
                                        .layout = { .sizing = { CLAY_SIZING_FIXED(48), CLAY_SIZING_FIXED(34) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                                    }) {
                                        CLAY_TEXT(CLAY_STRING("Code:"), { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                    }
                                    CLAY(CLAY_ID("ZCRepoCodeBox"), {
                                        .layout = {
                                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(34) },
                                            .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                                        },
                                        .backgroundColor = code_bg,
                                        .cornerRadius = CLAY_CORNER_RADIUS(6),
                                        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = r_card_bd }
                                    }) {
                                        CLAY_TEXT(cs(s_ui.repo_ui[prov].user_code[0] ? s_ui.repo_ui[prov].user_code : "----"), {
                                            .textColor = th->text_accent_blue, .fontSize = 16, .fontId = ZC_FONT_BOLD, .wrapMode = CLAY_TEXT_WRAP_NONE
                                        });
                                    }
                                }
                            } else if (r_mode == ZC_REPO_UI_TOKEN_INPUT) {
                                size_t tlen = strlen(s_ui.repo_ui[prov].token_input);
                                size_t mlen = (tlen > 96) ? 96 : tlen;
                                for (size_t i = 0; i < mlen; ++i) s_ui.str_repo_tok_masked[i] = '*';
                                s_ui.str_repo_tok_masked[mlen] = '\0';
                                bool caret_on = (((int)(s_ui.caret_anim_t * 2.0f) % 2) == 0);

                                Clay_Color tbox_bg = r_dark ? (Clay_Color){ 15, 18, 24, 255 } : (Clay_Color){ 255, 255, 255, 255 };
                                CLAY(CLAY_ID("ZCRepoTokenRow"), {
                                    .layout = {
                                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(r_android ? 30 : 26) },
                                        .childGap = 8,
                                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                    }
                                }) {
                                    if (!r_narrow) {
                                        CLAY(CLAY_ID("ZCRepoTokenLbl"), {
                                            .layout = { .sizing = { CLAY_SIZING_FIXED(48), CLAY_SIZING_FIXED(r_android ? 30 : 26) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                                        }) {
                                            CLAY_TEXT(CLAY_STRING("Token:"), { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR });
                                        }
                                    }
                                    CLAY(CLAY_ID("ZCRepoTokenBox"), {
                                        .layout = {
                                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(r_android ? 30 : 26) },
                                            .padding = { 9, 9, 0, 0 },
                                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                        },
                                        .backgroundColor = tbox_bg,
                                        .cornerRadius = CLAY_CORNER_RADIUS(4),
                                        .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->text_accent_blue },
                                        .clip = { .horizontal = true }
                                    }) {
                                        if (tlen > 0) {
                                            CLAY(CLAY_ID("ZCRepoTokTxt"), {
                                                .layout = {
                                                    .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) },
                                                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                                }
                                            }) {
                                                CLAY_TEXT(cs(s_ui.str_repo_tok_masked), {
                                                    .textColor = th->text_primary, .fontSize = 12, .fontId = ZC_FONT_MONO_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE
                                                });
                                                if (caret_on) {
                                                    render_floating_caret(CLAY_ID("ZCRepoTokCaret"), true,
                                                                          1.0f, 14.0f, 105, th->text_accent_blue);
                                                }
                                            }
                                        } else {
                                            const char *ph = r_android
                                                ? "Tap to enter or Paste token..."
                                                : "Paste token (Ctrl+V or click Paste)...";
                                            CLAY_TEXT(cs(ph), {
                                                .textColor = th->text_dim, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE
                                            });
                                            if (caret_on) {
                                                render_floating_caret(CLAY_ID("ZCRepoTokCaret"), false,
                                                                      8.0f, 14.0f, 105, th->text_accent_blue);
                                            }
                                        }
                                    }
                                    render_modal_btn_wh(CLAY_ID("ZCRepoTokenPaste"), "Paste", 0, false, 60.0f, r_android ? 30.0f : 26.0f);
                                }
                            }
                        }

                        const char *lbl_pri = "Verify & Connect";
                        const char *lbl_sec = "Open Token Page";
                        const char *lbl_cls = "Close";
                        bool pri_dis = false, sec_dis = false;
                        if (r_mode == ZC_REPO_UI_BUSY || busy) {
                            lbl_pri = "Working...";
                            lbl_sec = "Wait...";
                            lbl_cls = "Cancel";
                            pri_dis = true;
                            sec_dis = true;
                        } else if (r_mode == ZC_REPO_UI_CONNECTED) {
                            lbl_pri = "Verify Access";
                            lbl_sec = "Disconnect";
                            lbl_cls = "Close";
                        }

                        CLAY(CLAY_ID("ZCRepoBtns"), {
                            .layout = {
                                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(r_android ? ZC_UI_MODAL_BTN_H : 30) },
                                .childGap = r_narrow ? 6 : 10,
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                            }
                        }) {
                            if (r_android) {
                                render_modal_btn(CLAY_ID("ZCRepoPriBtn"), lbl_pri, 1, pri_dis);
                                render_modal_btn(CLAY_ID("ZCRepoSecBtn"), lbl_sec, 0, sec_dis);
                                render_modal_btn(CLAY_ID("ZCRepoCloseBtn"), lbl_cls, 0, false);
                            } else {
                                render_modal_btn_wh(CLAY_ID("ZCRepoPriBtn"), lbl_pri, 1, pri_dis, 178.0f, 30.0f);
                                render_modal_btn_wh(CLAY_ID("ZCRepoSecBtn"), lbl_sec, 0, sec_dis, 0.0f, 30.0f);
                                render_modal_btn_wh(CLAY_ID("ZCRepoCloseBtn"), lbl_cls, 0, false, 96.0f, 30.0f);
                            }
                        }
                    } else if (s_ui.open_modal == ZC_MODAL_UPDATES) {
                        CLAY_TEXT(CLAY_STRING("Software Updates"), { .textColor = th->text_accent_blue, .fontSize = 16, .fontId = ZC_FONT_BOLD });
                        if (s_ui.upd_state == 3) {
                            snprintf(s_ui.str_upd_hdr, sizeof(s_ui.str_upd_hdr), "Update Available: %s",
                                     s_ui.upd_tag[0] ? s_ui.upd_tag : "New Release");
                        } else if (s_ui.upd_state == 2) {
                            snprintf(s_ui.str_upd_hdr, sizeof(s_ui.str_upd_hdr), "You are up to date (v0.9.3)");
                        } else if (s_ui.upd_state == 1) {
                            snprintf(s_ui.str_upd_hdr, sizeof(s_ui.str_upd_hdr), "Checking for Updates...");
                        } else if (s_ui.upd_state == 5) {
                            snprintf(s_ui.str_upd_hdr, sizeof(s_ui.str_upd_hdr), "Downloading Update (%d%%)...", s_ui.upd_progress_pct);
                        } else if (s_ui.upd_state == 4) {
                            snprintf(s_ui.str_upd_hdr, sizeof(s_ui.str_upd_hdr), "Rate Limit / Access Error");
                        } else {
                            snprintf(s_ui.str_upd_hdr, sizeof(s_ui.str_upd_hdr), "Check Release Servers");
                        }
                        Clay_Color u_col = (s_ui.upd_state == 3 || s_ui.upd_state == 2) ? th->text_accent_green
                            : ((s_ui.upd_state == 4) ? th->text_accent_amber
                                                     : ((s_ui.upd_state == 6) ? th->text_accent_red : th->text_primary));
                        CLAY(CLAY_ID("ZCUpdCard"), {
                            .layout = {
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                .padding = { 12, 12, 10, 10 },
                                .childGap = 6
                            },
                            .backgroundColor = th->card_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(6),
                            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border }
                        }) {
                            CLAY_TEXT(cs(s_ui.str_upd_hdr), {
                                .textColor = u_col, .fontSize = 13, .fontId = ZC_FONT_BOLD, .wrapMode = CLAY_TEXT_WRAP_WORDS
                            });
                            CLAY_TEXT(cs(s_ui.upd_status_msg), {
                                .textColor = th->text_secondary, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_WORDS
                            });
                            if (s_ui.upd_state == 3 && s_ui.upd_asset_name[0]) {
                                CLAY_TEXT(cs(s_ui.upd_asset_name), {
                                    .textColor = th->text_accent_blue, .fontSize = 11, .fontId = ZC_FONT_MONO_REGULAR, .wrapMode = CLAY_TEXT_WRAP_WORDS
                                });
                            }
                            if (s_ui.upd_state == 3 && s_ui.upd_notes[0]) {
                                CLAY_TEXT(cs(s_ui.upd_notes), {
                                    .textColor = th->text_primary, .fontSize = 11, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_WORDS
                                });
                            }
                        }
#ifdef ZC_MOBILE_UI
                        if (s_ui.upd_state == 3 && s_ui.upd_dl_url[0]) {
#ifdef __ANDROID__
                            render_modal_btn(CLAY_ID("ZCUpdDlBtn"), "Download Update APK", 1, false);
#else
                            render_modal_btn(CLAY_ID("ZCUpdDlBtn"), "Download Update IPA", 1, false);
#endif
                        }
                        CLAY(CLAY_ID("ZCUpdActBtns"), {
                            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_MODAL_BTN_H) }, .childGap = 6 }
                        }) {
                            render_modal_btn(CLAY_ID("ZCUpdCheckBtn"), s_ui.upd_state == 6 ? "Retry" : "Check Again",
                                             (s_ui.upd_state == 3) ? 0 : 1, (s_ui.upd_state == 1 || s_ui.upd_state == 5));
                            render_modal_btn(CLAY_ID("ZCUpdRelBtn"), "Open Releases", 0, false);
                        }
#else
                        /* Compact single bottom bar matching Windows notice / update dialogs */
                        CLAY(CLAY_ID("ZCUpdActBtns"), {
                            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_MODAL_BTN_H + 2) }, .padding = { 0, 0, 1, 1 }, .childGap = 8, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                        }) {
                            if (s_ui.upd_state == 3 && s_ui.upd_dl_url[0]) {
                                render_modal_btn_w(CLAY_ID("ZCUpdDlBtn"), "Download & Install", 1, false, 142);
                            } else {
                                render_modal_btn_w(CLAY_ID("ZCUpdCheckBtn"), s_ui.upd_state == 6 ? "Retry" : "Check Again",
                                                   1, (s_ui.upd_state == 1 || s_ui.upd_state == 5), 104);
                            }
                            render_modal_btn_w(CLAY_ID("ZCUpdRelBtn"), "Open Releases", 0, false, 108);
                            CLAY(CLAY_ID("ZCUpdActSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_MODAL_BTN_H) } } }) {}
                            render_modal_btn_w(CLAY_ID("ZCModalClose"), "Close", 0, false, 72);
                        }
#endif
                    } else if (s_ui.open_modal == ZC_MODAL_COFFEE) {
                        CLAY_TEXT(CLAY_STRING("Buy Me a Coffee"), { .textColor = th->text_accent_blue, .fontSize = 16, .fontId = ZC_FONT_BOLD });
                        CLAY_TEXT(CLAY_STRING("Support ongoing ZuCompleluxe development & multi-platform maintenance!"),
                                  { .textColor = th->text_secondary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_WORDS });
                        render_modal_btn(CLAY_ID("ZCCoffeeOpenBtn"), "Open Ko-fi Support Page", 4, false);
                    } else if (s_ui.open_modal == ZC_MODAL_TEXT_EDIT) {
                        CLAY_TEXT(cs(s_ui.text_edit_title[0] ? s_ui.text_edit_title : "Edit Value"),
                                  { .textColor = th->text_accent_blue, .fontSize = 15, .fontId = ZC_FONT_BOLD });
                        CLAY(CLAY_ID("ZCTextEditBox"), {
                            .layout = {
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_MODAL_BTN_H) },
                                .padding = { 10, 10, 0, 0 },
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                            },
                            .backgroundColor = th->bar_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CTRL),
                            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->text_accent_blue },
                            .clip = { .horizontal = true }
                        }) {
                            CLAY(CLAY_ID("ZCTextEditTxt"), {
                                .layout = {
                                    .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) },
                                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                }
                            }) {
                                CLAY_TEXT(cs(s_ui.text_edit_buf), {
                                    .textColor = th->text_primary, .fontSize = 12, .fontId = ZC_FONT_MONO_REGULAR,
                                    .wrapMode = CLAY_TEXT_WRAP_NONE
                                });
                                if (fmodf(s_ui.caret_anim_t, 1.0f) < 0.55f) {
                                    render_floating_caret(CLAY_ID("ZCTextEditCaret"), true,
                                                          s_ui.text_edit_buf[0] ? 1.0f : 0.0f, 14.0f, 105, th->text_accent_blue);
                                }
                            }
                        }
                        CLAY(CLAY_ID("ZCTextEditBtns"), {
                            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_MODAL_BTN_H) }, .childGap = 6 }
                        }) {
                            render_modal_btn(CLAY_ID("ZCTextEditOk"),     "Apply",  1, false);
                            render_modal_btn(CLAY_ID("ZCTextEditClr"),    "Clear",  0, false);
                            render_modal_btn(CLAY_ID("ZCTextEditCancel"), "Cancel", 0, false);
                        }
                    }
                }

#ifdef ZC_MOBILE_UI
                if (s_ui.open_modal != ZC_MODAL_GITHUB &&
                    s_ui.open_modal != ZC_MODAL_GITLAB &&
                    s_ui.open_modal != ZC_MODAL_PREFERENCES &&
                    s_ui.open_modal != ZC_MODAL_SAFEGUARD &&
                    s_ui.open_modal != ZC_MODAL_TEXT_EDIT) {
                    render_modal_btn(CLAY_ID("ZCModalClose"), "Close", 0, false);
                }
#else
                if (s_ui.open_modal != ZC_MODAL_ABOUT &&
                    s_ui.open_modal != ZC_MODAL_PREFERENCES &&
                    s_ui.open_modal != ZC_MODAL_PRESETS &&
                    s_ui.open_modal != ZC_MODAL_SHORTCUTS &&
                    s_ui.open_modal != ZC_MODAL_SAFEGUARD &&
                    s_ui.open_modal != ZC_MODAL_UPDATES &&
                    s_ui.open_modal != ZC_MODAL_GITHUB &&
                    s_ui.open_modal != ZC_MODAL_GITLAB &&
                    s_ui.open_modal != ZC_MODAL_TEXT_EDIT) {
                    CLAY(CLAY_ID("ZCModalCloseRow"), {
                        .layout = {
                            .layoutDirection = CLAY_LEFT_TO_RIGHT,
                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_MODAL_BTN_H + 2) },
                            .padding = { 0, 0, 1, 1 },
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        }
                    }) {
                        CLAY(CLAY_ID("ZCModalCloseSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                        render_modal_btn_w(CLAY_ID("ZCModalClose"), "Close", 0, false, 84);
                    }
                }
#endif

            if (s_ui.open_modal == ZC_MODAL_PREFERENCES && s_ui.pref_open_combo != 0) {
                bool cdark = (s_ui.theme == ZC_THEME_DARK);
                Clay_Color c_bg = cdark ? (Clay_Color){ 32, 36, 44, 255 } : (Clay_Color){ 255, 255, 255, 255 };
                Clay_Color c_bd = th->text_accent_blue;
                Clay_Color c_sel = cdark ? (Clay_Color){ 45, 72, 112, 255 } : (Clay_Color){ 220, 234, 252, 255 };
                Clay_Color c_sfg = cdark ? (Clay_Color){ 255, 255, 255, 255 } : (Clay_Color){ 15, 35, 65, 255 };
                Clay_ElementId p_anc = (s_ui.pref_open_combo == 1) ? CLAY_ID("ZCPrefComboTheme")
                                     : ((s_ui.pref_open_combo == 2) ? CLAY_ID("ZCPrefComboUpd") : CLAY_ID("ZCPrefComboSafe"));
                Clay_ElementData p_ed = Clay_GetElementData(p_anc);
                float pop_w = (p_ed.found && p_ed.boundingBox.width > 40.0f) ? p_ed.boundingBox.width : 160.0f;
                bool open_up = (s_ui.pref_open_combo == 3);
                CLAY(CLAY_ID("ZCPrefComboPopup"), {
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { CLAY_SIZING_FIXED(pop_w), CLAY_SIZING_FIT() },
                        .padding = { 2, 2, 2, 2 },
                        .childGap = 1
                    },
                    .backgroundColor = c_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = c_bd },
                    .floating = {
                        .attachTo = CLAY_ATTACH_TO_ELEMENT_WITH_ID,
                        .parentId = p_anc.id,
                        .attachPoints = open_up
                            ? (Clay_FloatingAttachPoints){ .element = CLAY_ATTACH_POINT_LEFT_BOTTOM, .parent = CLAY_ATTACH_POINT_LEFT_TOP }
                            : (Clay_FloatingAttachPoints){ .element = CLAY_ATTACH_POINT_LEFT_TOP,    .parent = CLAY_ATTACH_POINT_LEFT_BOTTOM },
                        .offset = { 0, open_up ? -2.0f : 2.0f },
                        .zIndex = 120
                    }
                }) {
                    if (s_ui.pref_open_combo == 1) {
                        static const char *t_opts[3] = { "Light", "Dark", "System Default" };
                        for (int t = 0; t < 3; ++t) {
                            bool hi = ((int)s_ui.pref_temp_theme == t) || is_hov_any(CLAY_IDI("ZCPrefThemeOpt", t));
                            CLAY(CLAY_IDI("ZCPrefThemeOpt", t), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(22) }, .padding = { 8, 8, 0, 0 }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                                .backgroundColor = hi ? c_sel : (Clay_Color){ 0, 0, 0, 0 }
                            }) {
                                CLAY_TEXT(cs(t_opts[t]), { .textColor = hi ? c_sfg : th->text_primary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                            }
                        }
                    } else if (s_ui.pref_open_combo == 2) {
                        static const char *u_opts[3] = { "Off (Manual)", "Ask on Launch", "Silent Check" };
                        for (int u = 0; u < 3; ++u) {
                            bool hi = (s_ui.pref_temp_upd_mode == u) || is_hov_any(CLAY_IDI("ZCPrefUpdOpt", u));
                            CLAY(CLAY_IDI("ZCPrefUpdOpt", u), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(22) }, .padding = { 8, 8, 0, 0 }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                                .backgroundColor = hi ? c_sel : (Clay_Color){ 0, 0, 0, 0 }
                            }) {
                                CLAY_TEXT(cs(u_opts[u]), { .textColor = hi ? c_sfg : th->text_primary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                            }
                        }
                    } else {
                        for (int k = 0; k < ZC_SAFEGUARD_COUNT; ++k) {
                            bool hi = (s_ui.pref_sel_safeguard == k) || is_hov_any(CLAY_IDI("ZCPrefSafeOpt", k));
                            CLAY(CLAY_IDI("ZCPrefSafeOpt", k), {
                                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(22) }, .padding = { 8, 8, 0, 0 }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                                .backgroundColor = hi ? c_sel : (Clay_Color){ 0, 0, 0, 0 },
                                .clip = { .horizontal = true }
                            }) {
                                CLAY_TEXT(cs(s_safeguard_names[k]), { .textColor = hi ? c_sfg : th->text_primary, .fontSize = 12, .fontId = ZC_FONT_REGULAR, .wrapMode = CLAY_TEXT_WRAP_NONE });
                            }
                        }
                    }
                }
            }
}

static void invoke_host_action(const zc_pending_action_t *act,
                               const zc_patcher_host_cbs_t *cbs_copy,
                               char *copy_text_snap) {
    if (!act || !cbs_copy) {
        free(copy_text_snap);
        return;
    }
    switch (act->kind) {
        case ZC_ACT_BROWSE:
            if (cbs_copy->on_browse_folder) cbs_copy->on_browse_folder();
            break;
        case ZC_ACT_TEXT_EDIT:
            if (cbs_copy->on_request_text_edit) {
                cbs_copy->on_request_text_edit(act->target_id, act->title, act->init_val, act->numeric);
            } else {
                zc_patcher_app_begin_inline_text_edit(act->target_id, act->title, act->init_val, act->numeric);
            }
            break;
        case ZC_ACT_PATCH:
            if (cbs_copy->on_start_patch) cbs_copy->on_start_patch();
            break;
        case ZC_ACT_RESTORE:
            if (cbs_copy->on_start_restore) cbs_copy->on_start_restore();
            break;
        case ZC_ACT_LAUNCH:
            if (cbs_copy->on_launch_game) cbs_copy->on_launch_game();
            break;
        case ZC_ACT_QUIT_GAME:
            if (cbs_copy->on_quit_game) cbs_copy->on_quit_game();
            break;
        case ZC_ACT_PERMS:
            if (cbs_copy->on_request_permissions) cbs_copy->on_request_permissions();
            break;
        case ZC_ACT_OPEN_URL:
            if (cbs_copy->on_open_url) cbs_copy->on_open_url(act->url);
            break;
        case ZC_ACT_EXIT:
            if (cbs_copy->on_exit_app) cbs_copy->on_exit_app();
            break;
        case ZC_ACT_COPY_LOG:
            if (cbs_copy->on_copy_text) {
                cbs_copy->on_copy_text(copy_text_snap ? copy_text_snap : "",
                                       "Diagnostic console copied to clipboard");
            }
            free(copy_text_snap);
            break;
        case ZC_ACT_REPO_AUTH:
            if (cbs_copy->on_repo_auth_action) {
                cbs_copy->on_repo_auth_action(act->provider, act->sub_action);
            }
            break;
        case ZC_ACT_REPO_TOKEN_SUBMIT:
            if (cbs_copy->on_repo_token_submitted) {
                cbs_copy->on_repo_token_submitted(act->provider, act->text);
            }
            break;
        case ZC_ACT_CHECK_UPDATES:
            if (cbs_copy->on_check_updates) cbs_copy->on_check_updates(act->is_manual);
            break;
        case ZC_ACT_DOWNLOAD_UPDATE:
            if (cbs_copy->on_download_update) {
                cbs_copy->on_download_update(act->provider, act->url, act->asset_name);
            }
            break;
        default:
            free(copy_text_snap);
            break;
    }
}

void zc_patcher_app_draw_frame(float dt_sec) {
    pthread_mutex_lock(&s_lock);
    if (!s_ui.initialized) {
        pthread_mutex_unlock(&s_lock);
        return;
    }

    float step_dt = (dt_sec > 0.0f && dt_sec < 0.5f) ? dt_sec : 0.016f;
    s_ui.caret_anim_t += step_dt;
    if (s_ui.copy_feedback_timer > 0.0f) {
        s_ui.copy_feedback_timer -= step_dt;
        if (s_ui.copy_feedback_timer < 0.0f) s_ui.copy_feedback_timer = 0.0f;
    }

    const zc_palette_t *th = pal();
    if (!zc_clay_gles_begin_frame(th->workspace_bg.r / 255.0f,
                                  th->workspace_bg.g / 255.0f,
                                  th->workspace_bg.b / 255.0f)) {
        pthread_mutex_unlock(&s_lock);
        return;
    }

    float lw = zc_clay_gles_logical_w();
    float lh = zc_clay_gles_logical_h();
#ifdef ZC_MOBILE_UI
    bool portrait = (lw < lh * 0.92f) || (lw < 760.0f);
    bool is_wide_layout = !portrait;
    float stacked_cfg_h = 548.0f;
#else
    bool portrait = false;
    bool is_wide_layout = (lw >= 1040.0f);
    float stacked_cfg_h = 380.0f;
    if (!is_wide_layout) {
        float avail_h = lh - ZC_UI_MENU_BAR_H - ZC_UI_TOOLBAR_H - 58.0f - 46.0f - 14.0f;
        stacked_cfg_h = floorf(avail_h * 0.65f);
        if (stacked_cfg_h < 285.0f) stacked_cfg_h = 285.0f;
        if (avail_h - 10.0f - stacked_cfg_h < 115.0f) {
            stacked_cfg_h = avail_h - 10.0f - 115.0f;
            if (stacked_cfg_h < 250.0f) stacked_cfg_h = 250.0f;
        }
    }
#endif

    Clay_BeginLayout();

    CLAY(CLAY_ID("ZCRoot"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED(lw), CLAY_SIZING_FIXED(lh) }
        },
        .backgroundColor = th->workspace_bg
    }) {
        /* 1. Top Menu Bar (File / View / Settings / Help - Exact Windows Menu Parity) */
        bool dark_menu = (s_ui.theme == ZC_THEME_DARK);
        CLAY(CLAY_ID("ZCMenuBar"), {
            .layout = {
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_MENU_BAR_H) },
                .padding = { 6, 6, 0, 0 },
                .childGap = 2,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            },
            .backgroundColor = th->bar_bg
#ifdef ZC_MOBILE_UI
            , .border = { .width = { .bottom = 1 }, .color = th->bar_border }
#endif
        }) {
            const char *m_lbls[4] = { "File", "View", "Settings", "Help" };
            Clay_ElementId m_ids[4] = {
                CLAY_ID("ZCMenuBtnFile"), CLAY_ID("ZCMenuBtnView"),
                CLAY_ID("ZCMenuBtnSettings"), CLAY_ID("ZCMenuBtnHelp")
            };
            for (int m = 0; m < 4; ++m) {
                bool active = ((int)s_ui.open_menu == m + 1);
                bool hov_m = (s_ui.open_modal == ZC_MODAL_NONE && s_ui.has_hover &&
                              pt_in_elem(m_ids[m], s_ui.hover_lx, s_ui.hover_ly));
                bool hilite = (active || hov_m);
                Clay_Color m_bg = hilite ? (dark_menu ? (Clay_Color){ 38, 54, 82, 255 } : (Clay_Color){ 220, 232, 250, 255 })
                                         : (Clay_Color){ 0, 0, 0, 0 };
                Clay_Color m_bd = hilite ? (dark_menu ? (Clay_Color){ 70, 110, 180, 255 } : (Clay_Color){ 140, 180, 235, 255 })
                                         : (Clay_Color){ 0, 0, 0, 0 };
                CLAY(m_ids[m], {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIT(36), CLAY_SIZING_FIXED(ZC_UI_MENU_BTN_H) },
                        .padding = { 8, 8, 0, 0 },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = m_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(2),
                    .border = hilite ? (Clay_BorderElementConfig){ .width = CLAY_BORDER_OUTSIDE(1), .color = m_bd }
                                     : (Clay_BorderElementConfig){0}
                }) {
                    CLAY_TEXT(cs(m_lbls[m]), {
                        .textColor = hilite ? (dark_menu ? (Clay_Color){ 255, 255, 255, 255 } : (Clay_Color){ 10, 20, 40, 255 })
                                            : th->text_primary,
                        .fontSize = 13, .fontId = ZC_FONT_REGULAR
                    });
                }
            }
        }

        /* 2. Sub-Toolbar: Segmented Switch (Patch-Only | Full-Game) + Hint (or Android Theme Toggle) */
        bool dark_win = (s_ui.theme == ZC_THEME_DARK);
        CLAY(CLAY_ID("ZCToolbar"), {
            .layout = {
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(ZC_UI_TOOLBAR_H) },
#ifdef ZC_MOBILE_UI
                .padding = { 12, 12, 0, 0 },
                .childGap = 10,
#else
                .padding = { 8, 8, 5, 9 },
                .childGap = 16,
#endif
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            },
            .backgroundColor = th->bar_bg,
            .border = { .width = { .bottom = 1 }, .color = th->bar_border }
        }) {
            CLAY(CLAY_ID("ZCSegWrap"), {
                .layout = {
                    .sizing = { CLAY_SIZING_FIT(ZC_UI_SEG_WRAP_W), CLAY_SIZING_FIXED(ZC_UI_TB_BTN_H) },
#ifdef ZC_MOBILE_UI
                    .childGap = 2
#else
                    .childGap = 0
#endif
                },
#ifdef ZC_MOBILE_UI
                .backgroundColor = th->workspace_bg,
                .cornerRadius = CLAY_CORNER_RADIUS(5),
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border }
#endif
            }) {
                bool p_on = !s_ui.full_game_mode;
                bool f_on = s_ui.full_game_mode;
#ifndef ZC_MOBILE_UI
                Clay_Color active_fg = dark_win ? (Clay_Color){ 18, 20, 24, 255 } : (Clay_Color){ 255, 255, 255, 255 };
                bool hov_p = !p_on && is_hov_main(CLAY_ID("ZCSegPatchOnly"));
                bool hov_f = !f_on && is_hov_main(CLAY_ID("ZCSegFullGame"));
                Clay_Color seg_inact_bg = dark_win ? (Clay_Color){ 36, 40, 48, 255 } : (Clay_Color){ 236, 240, 246, 255 };
                Clay_Color seg_hov_bg   = dark_win ? (Clay_Color){ 45, 52, 65, 255 } : (Clay_Color){ 222, 228, 238, 255 };
#endif

                CLAY(CLAY_ID("ZCSegPatchOnly"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIXED(ZC_UI_SEG_BTN_W), CLAY_SIZING_GROW(0) },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
#ifdef ZC_MOBILE_UI
                    .backgroundColor = p_on ? th->card_bg : (Clay_Color){0,0,0,0},
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = p_on ? (Clay_BorderElementConfig){ .width = CLAY_BORDER_OUTSIDE(1), .color = th->text_accent_blue }
                                   : (Clay_BorderElementConfig){0}
                }) {
                    CLAY_TEXT(CLAY_STRING("Patch-Only"), {
                        .textColor = p_on ? th->text_accent_blue : th->text_secondary,
                        .fontSize = 13, .fontId = p_on ? ZC_FONT_BOLD : ZC_FONT_REGULAR
                    });
#else
                    .backgroundColor = p_on ? th->text_accent_blue : (hov_p ? seg_hov_bg : seg_inact_bg),
                    .cornerRadius = CLAY_CORNER_RADIUS(0),
                    .border = p_on ? (Clay_BorderElementConfig){0}
                                   : (Clay_BorderElementConfig){ .width = { .left = 1, .top = 1, .bottom = 1 }, .color = th->btn_border }
                }) {
                    CLAY_TEXT(CLAY_STRING("Patch-Only"), {
                        .textColor = p_on ? active_fg : (hov_p ? th->text_primary : th->text_secondary),
                        .fontSize = 13, .fontId = p_on ? ZC_FONT_BOLD : ZC_FONT_REGULAR
                    });
#endif
                }
                CLAY(CLAY_ID("ZCSegFullGame"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIXED(ZC_UI_SEG_BTN_W), CLAY_SIZING_GROW(0) },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
#ifdef ZC_MOBILE_UI
                    .backgroundColor = f_on ? th->card_bg : (Clay_Color){0,0,0,0},
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = f_on ? (Clay_BorderElementConfig){ .width = CLAY_BORDER_OUTSIDE(1), .color = th->text_accent_blue }
                                   : (Clay_BorderElementConfig){0}
                }) {
                    CLAY_TEXT(CLAY_STRING("Full-Game"), {
                        .textColor = f_on ? th->text_accent_blue : th->text_secondary,
                        .fontSize = 13, .fontId = f_on ? ZC_FONT_BOLD : ZC_FONT_REGULAR
                    });
#else
                    .backgroundColor = f_on ? th->text_accent_blue : (hov_f ? seg_hov_bg : seg_inact_bg),
                    .cornerRadius = CLAY_CORNER_RADIUS(0),
                    .border = f_on ? (Clay_BorderElementConfig){0}
                                   : (Clay_BorderElementConfig){ .width = { .right = 1, .top = 1, .bottom = 1 }, .color = th->btn_border }
                }) {
                    CLAY_TEXT(CLAY_STRING("Full-Game"), {
                        .textColor = f_on ? active_fg : (hov_f ? th->text_primary : th->text_secondary),
                        .fontSize = 13, .fontId = f_on ? ZC_FONT_BOLD : ZC_FONT_REGULAR
                    });
#endif
                }
            }
#ifdef ZC_MOBILE_UI
            CLAY(CLAY_ID("ZCTbSp"), { .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
            CLAY(CLAY_ID("ZCBtnTheme"), {
                .layout = {
                    .sizing = { CLAY_SIZING_FIT(84), CLAY_SIZING_FIXED(ZC_UI_TB_BTN_H) },
                    .padding = { 10, 10, 0, 0 },
                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                },
                .backgroundColor = th->btn_bg,
                .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_CTRL),
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->btn_border }
            }) {
                CLAY_TEXT(cs(s_ui.theme == ZC_THEME_DARK ? "Light Theme" : "Dark Theme"), {
                    .textColor = th->btn_text, .fontSize = 13, .fontId = ZC_FONT_REGULAR
                });
            }
#else
            CLAY(CLAY_ID("ZCTbHint"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                .clip = { .horizontal = true }
            }) {
                const char *tb_hint = s_ui.full_game_mode
                    ? "Full-Game: Standard 1200x675 experience with bundled Compleluxe assets"
                    : "Patch-Only: Freely customize resolutions, ball spheres, and select individual patch components";
                CLAY_TEXT(cs(tb_hint), {
                    .textColor = th->text_dim, .fontSize = 12, .fontId = ZC_FONT_REGULAR,
                    .wrapMode = CLAY_TEXT_WRAP_NONE
                });
            }
#endif
        }

        /* 3. Header Banner (Matches Windows ZuCompleluxe header) */
        CLAY(CLAY_ID("ZCHeader"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(40) },
#ifdef ZC_MOBILE_UI
                .padding = { 12, 12, 6, 4 },
#else
                .padding = { 18, 18, 12, 6 },
#endif
                .childGap = 2
            }
        }) {
            CLAY(CLAY_ID("ZCHdrTitleRow"), {
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(22) },
                    .childGap = 8,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY_TEXT(cs(s_ui.is_lite ? "ZuCompleluxe Lite" : "ZuCompleluxe"), {
                    .textColor = th->text_primary, .fontSize = 18, .fontId = ZC_FONT_TITLE_BOLD
                });
                CLAY(CLAY_ID("ZCVerBadge"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIT(44), CLAY_SIZING_FIXED(18) },
                        .padding = { 6, 6, 0, 0 },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = dark_win ? (Clay_Color){ 45, 52, 65, 255 } : (Clay_Color){ 218, 224, 235, 255 },
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = th->card_border }
                }) {
                    CLAY_TEXT(CLAY_STRING("v0.9.3"), {
                        .textColor = th->text_accent_blue, .fontSize = 12, .fontId = ZC_FONT_MONO_BOLD, .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
            }
            CLAY_TEXT(CLAY_STRING("Zuma Deluxe Modding & Expansion Patcher"), {
                .textColor = th->text_secondary, .fontSize = 13, .fontId = ZC_FONT_REGULAR
            });
        }

        /* Permission Warning Bar if Android Files / Install Unknown Apps not yet granted */
        if (!s_ui.has_all_files_perm || !s_ui.has_install_perm) {
            snprintf(s_ui.str_perm_banner, sizeof(s_ui.str_perm_banner),
                     !s_ui.has_all_files_perm
                         ? "Storage access required: tap Grant Permissions to enable All Files Access."
                         : "Package install permission required: tap Grant Permissions for Install Unknown Apps.");
            CLAY(CLAY_ID("ZCPermBar"), {
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(34) },
                    .padding = { 12, 12, 4, 4 },
                    .childGap = 8,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                },
                .backgroundColor = th->bar_bg
            }) {
                CLAY(CLAY_ID("ZCPermTxtWrap"), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } }
                }) {
                    CLAY_TEXT(cs(s_ui.str_perm_banner), {
                        .textColor = th->text_accent_amber, .fontSize = 11, .fontId = ZC_FONT_REGULAR,
                        .wrapMode = CLAY_TEXT_WRAP_WORDS
                    });
                }
                CLAY(CLAY_ID("ZCBtnGrantPerm"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIT(128), CLAY_SIZING_FIXED(28) },
                        .padding = { 10, 10, 0, 0 },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = th->text_accent_amber,
                    .cornerRadius = CLAY_CORNER_RADIUS(4)
                }) {
                    CLAY_TEXT(CLAY_STRING("Grant Permissions"), {
                        .textColor = { 20, 22, 26, 255 }, .fontSize = 11, .fontId = ZC_FONT_BOLD
                    });
                }
            }
        }

        /* 4. Main Workspace (Scrollable vertically in Portrait; Stacked <1040px / Side-by-Side >=1040px on Desktop) */
        CLAY(CLAY_ID("ZCRootScroll"), {
            .layout = {
                .layoutDirection = (portrait || !is_wide_layout) ? CLAY_TOP_TO_BOTTOM : CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
#ifdef ZC_MOBILE_UI
                .padding = { 12, 12, 6, 8 },
                .childGap = 10
#else
                .padding = { 18, 18, 4, 10 },
                .childGap = is_wide_layout ? 12 : 10
#endif
            },
            .clip = { .vertical = portrait, .childOffset = { 0, portrait ? -s_ui.root_scroll_y : 0.0f } }
        }) {
            build_config_card(portrait, is_wide_layout, stacked_cfg_h);
            build_console_card(portrait);
        }

        /* 5. Footer Status + Action Buttons */
        Clay_Color led_col = (s_ui.status_led == 1) ? th->text_accent_green :
                             (s_ui.status_led == 2) ? th->text_accent_blue :
                             (s_ui.status_led == 3) ? th->text_accent_red : th->text_dim;
        bool half_op = (s_ui.is_game_running && !s_ui.busy);
        Clay_Color rst_bg, rst_bd, rst_fg, pat_bg, pat_bd, pat_fg;
        compute_btn_colors(CLAY_ID("ZCBtnRestore"), false, s_ui.busy, half_op, th, dark_win, &rst_bg, &rst_bd, &rst_fg);
        compute_btn_colors(CLAY_ID("ZCBtnPatch"),   true,  s_ui.busy, half_op, th, dark_win, &pat_bg, &pat_bd, &pat_fg);

        bool can_launch = (s_ui.dir_status.valid || s_ui.is_game_running) && !s_ui.busy;
        bool l_hov = can_launch && is_hov_main(CLAY_ID("ZCBtnLaunch"));
        bool l_prs = l_hov && s_ui.pointer_down;
        Clay_Color l_bg, l_bd, l_fg;
        if (!can_launch) {
            l_bg = th->card_bg;
            l_bd = th->btn_border;
            l_fg = th->text_dim;
        } else if (s_ui.is_game_running) {
            if (dark_win) {
                l_bg = l_prs ? (Clay_Color){ 205, 65, 65, 255 } : (l_hov ? (Clay_Color){ 252, 125, 125, 255 } : th->text_accent_red);
            } else {
                l_bg = l_prs ? (Clay_Color){ 150, 22, 22, 255 } : (l_hov ? (Clay_Color){ 190, 35, 35, 255 } : th->text_accent_red);
            }
            l_bd = l_bg;
            l_fg = dark_win ? (Clay_Color){ 12, 15, 20, 255 } : (Clay_Color){ 255, 255, 255, 255 };
        } else {
            if (dark_win) {
                l_bg = l_prs ? (Clay_Color){ 115, 165, 90, 255 } : (l_hov ? (Clay_Color){ 170, 212, 140, 255 } : th->text_accent_green);
            } else {
                l_bg = l_prs ? (Clay_Color){ 16, 100, 38, 255 } : (l_hov ? (Clay_Color){ 28, 150, 62, 255 } : th->text_accent_green);
            }
            l_bd = l_bg;
            l_fg = dark_win ? (Clay_Color){ 12, 15, 20, 255 } : (Clay_Color){ 255, 255, 255, 255 };
        }

        CLAY(CLAY_ID("ZCFooter"), {
            .layout = {
                .layoutDirection = portrait ? CLAY_TOP_TO_BOTTOM : CLAY_LEFT_TO_RIGHT,
#ifdef ZC_MOBILE_UI
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(50) },
                .padding = { 12, 12, 8, 10 },
#else
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(46) },
                .padding = { 18, 18, 0, 18 },
#endif
                .childGap = 8,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            },
#ifdef ZC_MOBILE_UI
            .backgroundColor = th->bar_bg,
            .border = { .width = { .top = 1 }, .color = th->bar_border }
#else
            .backgroundColor = th->workspace_bg
#endif
        }) {
            CLAY(CLAY_ID("ZCStatusArea"), {
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(20) },
                    .childGap = 7,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                },
                .clip = { .horizontal = !portrait }
            }) {
                CLAY(CLAY_ID("ZCStatusLed"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(7), CLAY_SIZING_FIXED(7) } },
                    .backgroundColor = led_col,
                    .cornerRadius = CLAY_CORNER_RADIUS(3.5f)
                }) {}
                CLAY_TEXT(cs(s_ui.status_text), {
                    .textColor = led_col, .fontSize = 13, .fontId = ZC_FONT_REGULAR,
                    .wrapMode = portrait ? CLAY_TEXT_WRAP_WORDS : CLAY_TEXT_WRAP_NONE
                });
            }

            CLAY(CLAY_ID("ZCFootBtns"), {
                .layout = {
                    .sizing = { portrait ? CLAY_SIZING_GROW(0) : CLAY_SIZING_FIXED(382), CLAY_SIZING_FIXED(ZC_UI_FOOTER_BTN_H) },
                    .childGap = 8,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("ZCBtnRestore"), {
                    .layout = {
                        .sizing = { portrait ? CLAY_SIZING_GROW(0) : CLAY_SIZING_FIXED(116), CLAY_SIZING_GROW(0) },
                        .padding = { 8, 8, 0, 0 },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = rst_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_BTN),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = rst_bd }
                }) {
                    CLAY_TEXT(CLAY_STRING("Restore Original"), {
                        .textColor = rst_fg, .fontSize = 13, .fontId = ZC_FONT_REGULAR,
                        .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
                CLAY(CLAY_ID("ZCBtnLaunch"), {
                    .layout = {
                        .sizing = { portrait ? CLAY_SIZING_GROW(0) : CLAY_SIZING_FIXED(108), CLAY_SIZING_GROW(0) },
                        .padding = { 8, 8, 0, 0 },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = l_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_BTN),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = l_bd }
                }) {
                    CLAY_TEXT(cs(s_ui.is_game_running ? "Quit Game" : "Launch Game"), {
                        .textColor = l_fg, .fontSize = 13, .fontId = ZC_FONT_BOLD,
                        .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
                CLAY(CLAY_ID("ZCBtnPatch"), {
                    .layout = {
                        .sizing = { portrait ? CLAY_SIZING_GROW(0) : CLAY_SIZING_FIXED(142), CLAY_SIZING_GROW(0) },
                        .padding = { 10, 10, 0, 0 },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = pat_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(ZC_UI_RAD_BTN),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = pat_bd }
                }) {
                    CLAY_TEXT(cs(s_ui.busy ? "Patching..." : "Patch Zuma Deluxe"), {
                        .textColor = pat_fg,
                        .fontSize = 13, .fontId = ZC_FONT_BOLD,
                        .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
            }
        }
    }

    build_floating_menus_and_modals();

    Clay_RenderCommandArray cmds = Clay_EndLayout(step_dt);

    Clay_ScrollContainerData csd = Clay_GetScrollContainerData(CLAY_ID("ZCCompBox"));
    if (csd.found) {
        s_ui.comp_view_h    = csd.scrollContainerDimensions.height;
        s_ui.comp_content_h = csd.contentDimensions.height;
    }
    Clay_ScrollContainerData lsd = Clay_GetScrollContainerData(CLAY_ID("ZCConsoleBox"));
    if (lsd.found) {
        s_ui.console_view_w    = lsd.scrollContainerDimensions.width;
        s_ui.console_view_h    = lsd.scrollContainerDimensions.height;
        s_ui.console_content_h = lsd.contentDimensions.height;
    }
    if (portrait) {
        Clay_ScrollContainerData rsd = Clay_GetScrollContainerData(CLAY_ID("ZCRootScroll"));
        if (rsd.found) {
            s_ui.root_view_h    = rsd.scrollContainerDimensions.height;
            s_ui.root_content_h = rsd.contentDimensions.height;
        }
    } else {
        s_ui.root_view_h    = 0.0f;
        s_ui.root_content_h = 0.0f;
        s_ui.root_scroll_y  = 0.0f;
    }
#ifdef ZC_MOBILE_UI
    if (s_ui.open_modal != ZC_MODAL_NONE) {
        Clay_ScrollContainerData msd = Clay_GetScrollContainerData(CLAY_ID("ZCModalBody"));
        if (msd.found) {
            s_ui.modal_view_h    = msd.scrollContainerDimensions.height;
            s_ui.modal_content_h = msd.contentDimensions.height;
        }
    } else {
        s_ui.modal_view_h    = 0.0f;
        s_ui.modal_content_h = 0.0f;
        s_ui.modal_scroll_y  = 0.0f;
    }
#else
    if (s_ui.open_modal == ZC_MODAL_NONE) {
        s_ui.modal_view_h    = 0.0f;
        s_ui.modal_content_h = 0.0f;
        s_ui.modal_scroll_y  = 0.0f;
    }
#endif
    clamp_scrolls_unlocked();

    zc_pending_action_t act;
    memset(&act, 0, sizeof(act));
#ifdef ZC_MOBILE_UI
    bool handle_click_here = s_ui.has_pending_click;
#else
    bool handle_click_here = (s_ui.has_pending_click && s_ui.open_modal == ZC_MODAL_NONE);
#endif
    if (handle_click_here) {
        s_ui.has_pending_click = false;
        dispatch_click_unlocked(s_ui.click_lx, s_ui.click_ly, &act);
    }

    if (act.kind == ZC_ACT_COPY_LOG) {
        size_t cap = (size_t)(s_ui.log_count > 0 ? s_ui.log_count : 1) * (MAX_LOG_LEN + 2) + 16;
        char *buf = (char *)realloc(s_copy_log_buf, cap);
        if (buf) {
            s_copy_log_buf = buf;
            size_t pos = 0;
            for (int i = 0; i < s_ui.log_count; ++i) {
                int n = snprintf(buf + pos, cap - pos, "%s\n", s_ui.logs[i]);
                if (n > 0) pos += (size_t)n;
            }
            buf[pos] = '\0';
        }
    }

    zc_clay_gles_render_commands(cmds);
    zc_clay_gles_end_frame();
    zc_patcher_host_cbs_t cbs_copy = s_ui.cbs;
    char *copy_text_snap = (act.kind == ZC_ACT_COPY_LOG && s_copy_log_buf) ? strdup(s_copy_log_buf) : NULL;
    pthread_mutex_unlock(&s_lock);

    invoke_host_action(&act, &cbs_copy, copy_text_snap);
}

#ifndef ZC_MOBILE_UI
bool zc_patcher_app_get_modal_spec(int *out_modal_kind, char *out_title, size_t title_sz,
                                   int *out_w, int *out_h) {
    pthread_mutex_lock(&s_lock);
    if (!s_ui.initialized || s_ui.open_modal == ZC_MODAL_NONE) {
        pthread_mutex_unlock(&s_lock);
        return false;
    }
    int kind = (int)s_ui.open_modal;
    const char *ttl = "Notice";
    int w = 480;
    int h = 240;
    switch (s_ui.open_modal) {
        case ZC_MODAL_SAFEGUARD:
            ttl = s_ui.safe_title[0] ? s_ui.safe_title : "Confirm";
            w = 520;
            h = 220;
            break;
        case ZC_MODAL_CONFIRM_RESTORE:
            ttl = "Restore Original Files";
            w = 480;
            h = 220;
            break;
        case ZC_MODAL_PREFERENCES:
            ttl = "Settings & Preferences";
            w = 576;
            h = 580;
            break;
        case ZC_MODAL_PRESETS:
            ttl = "Patch Presets";
            w = 640;
            h = 520;
            break;
        case ZC_MODAL_SHORTCUTS:
            ttl = "Keyboard Shortcuts";
            w = 540;
            h = 500;
            break;
        case ZC_MODAL_ABOUT:
            ttl = s_ui.is_lite ? "About ZuCompleluxe Lite" : "About ZuCompleluxe";
            w = 580;
            h = 520;
            break;
        case ZC_MODAL_GITHUB:
            ttl = "Connect to GitHub";
            w = 540;
            h = 300;
            break;
        case ZC_MODAL_GITLAB:
            ttl = "Connect to GitLab";
            w = 540;
            h = 300;
            break;
        case ZC_MODAL_UPDATES:
            ttl = "Software Updates";
            w = 540;
            h = 280;
            break;
        case ZC_MODAL_COFFEE:
            ttl = "Buy Me a Coffee";
            w = 480;
            h = 220;
            break;
        case ZC_MODAL_TEXT_EDIT:
            ttl = s_ui.text_edit_title[0] ? s_ui.text_edit_title : "Edit Value";
            w = 480;
            h = 180;
            break;
        default:
            break;
    }
    if (out_modal_kind) *out_modal_kind = kind;
    if (out_title && title_sz > 0) snprintf(out_title, title_sz, "%s", ttl);
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    pthread_mutex_unlock(&s_lock);
    return true;
}

int zc_patcher_app_measure_modal_height(int modal_w, int max_win_h) {
    pthread_mutex_lock(&s_lock);
    if (!s_ui.initialized || s_ui.open_modal == ZC_MODAL_NONE) {
        pthread_mutex_unlock(&s_lock);
        return 240;
    }
    if (s_ui.open_modal == ZC_MODAL_GITHUB || s_ui.open_modal == ZC_MODAL_GITLAB) {
        int h = (max_win_h >= 300) ? 300 : max_win_h;
        pthread_mutex_unlock(&s_lock);
        return h;
    }
    const zc_palette_t *th = pal();
    float lw = (modal_w >= 280) ? (float)modal_w : 480.0f;
    float max_mh = (max_win_h >= 240) ? (float)max_win_h : 680.0f;
    bool self_footer = (s_ui.open_modal == ZC_MODAL_ABOUT ||
                        s_ui.open_modal == ZC_MODAL_PREFERENCES ||
                        s_ui.open_modal == ZC_MODAL_PRESETS ||
                        s_ui.open_modal == ZC_MODAL_SHORTCUTS ||
                        s_ui.open_modal == ZC_MODAL_SAFEGUARD ||
                        s_ui.open_modal == ZC_MODAL_UPDATES ||
                        s_ui.open_modal == ZC_MODAL_GITHUB ||
                        s_ui.open_modal == ZC_MODAL_GITLAB ||
                        s_ui.open_modal == ZC_MODAL_TEXT_EDIT);
    float body_max_h = max_mh - (self_footer ? 36.0f : 72.0f);
    if (body_max_h < 140.0f) body_max_h = 140.0f;

    float prev_lw = zc_clay_gles_logical_w();
    float prev_lh = zc_clay_gles_logical_h();
    Clay_SetLayoutDimensions((Clay_Dimensions){ lw, max_mh });
    Clay_BeginLayout();
    CLAY(CLAY_ID("ZCModalWinRoot"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED(lw), CLAY_SIZING_FIXED(max_mh) }
        },
        .backgroundColor = th->bar_bg
    }) {
        CLAY(CLAY_ID("ZCModalCard"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0, max_mh) },
                .padding = { 18, 18, 16, 16 },
                .childGap = 10
            },
            .backgroundColor = th->bar_bg
        }) {
            declare_modal_card_contents_unlocked(th, lw, body_max_h);
        }
    }
    Clay_EndLayout(0.0f);

    Clay_ElementData card_ed = Clay_GetElementData(CLAY_ID("ZCModalCard"));
    Clay_ScrollContainerData msd = Clay_GetScrollContainerData(CLAY_ID("ZCModalBody"));
    float extra_h = 32.0f + (self_footer ? 0.0f : (10.0f + (float)(ZC_UI_MODAL_BTN_H + 2)));
    float raw_h = (msd.found && msd.contentDimensions.height > 10.0f)
                ? (msd.contentDimensions.height + extra_h + 2.0f)
                : (card_ed.found ? card_ed.boundingBox.height : 240.0f);
    int out_h = (int)ceilf(raw_h);
    if (out_h < 140) out_h = 140;
    if (out_h > (int)max_mh) out_h = (int)max_mh;
    if (prev_lw > 10.0f && prev_lh > 10.0f) {
        Clay_SetLayoutDimensions((Clay_Dimensions){ prev_lw, prev_lh });
    }
    pthread_mutex_unlock(&s_lock);
    return out_h;
}

void zc_patcher_app_draw_modal_frame(float dt_sec, int max_win_h, int *out_measured_h) {
    if (out_measured_h) *out_measured_h = 0;
    pthread_mutex_lock(&s_lock);
    if (!s_ui.initialized || s_ui.open_modal == ZC_MODAL_NONE) {
        pthread_mutex_unlock(&s_lock);
        return;
    }

    float step_dt = (dt_sec > 0.0f && dt_sec < 0.5f) ? dt_sec : 0.016f;
    const zc_palette_t *th = pal();
    if (!zc_clay_gles_begin_frame(th->bar_bg.r / 255.0f,
                                  th->bar_bg.g / 255.0f,
                                  th->bar_bg.b / 255.0f)) {
        pthread_mutex_unlock(&s_lock);
        return;
    }

    float lw = zc_clay_gles_logical_w();
    float lh = zc_clay_gles_logical_h();
    float max_mh = (max_win_h >= 240) ? (float)max_win_h : 640.0f;
    bool self_footer = (s_ui.open_modal == ZC_MODAL_ABOUT ||
                        s_ui.open_modal == ZC_MODAL_PREFERENCES ||
                        s_ui.open_modal == ZC_MODAL_PRESETS ||
                        s_ui.open_modal == ZC_MODAL_SHORTCUTS ||
                        s_ui.open_modal == ZC_MODAL_SAFEGUARD ||
                        s_ui.open_modal == ZC_MODAL_UPDATES ||
                        s_ui.open_modal == ZC_MODAL_GITHUB ||
                        s_ui.open_modal == ZC_MODAL_GITLAB ||
                        s_ui.open_modal == ZC_MODAL_TEXT_EDIT);
    float body_max_h = max_mh - (self_footer ? 36.0f : 72.0f);
    if (body_max_h < 140.0f) body_max_h = 140.0f;

    Clay_BeginLayout();

    bool is_repo_modal = (s_ui.open_modal == ZC_MODAL_GITHUB || s_ui.open_modal == ZC_MODAL_GITLAB);
    if (is_repo_modal) {
        s_ui.caret_anim_t += step_dt;
    }
    CLAY(CLAY_ID("ZCModalWinRoot"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED(lw), CLAY_SIZING_FIXED(lh) }
        },
        .backgroundColor = th->bar_bg
    }) {
        CLAY(CLAY_ID("ZCModalCard"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), is_repo_modal ? CLAY_SIZING_GROW(0) : CLAY_SIZING_FIT(0, max_mh) },
                .padding = is_repo_modal ? (Clay_Padding){ 22, 22, 18, 18 } : (Clay_Padding){ 18, 18, 16, 16 },
                .childGap = is_repo_modal ? 12 : 10
            },
            .backgroundColor = th->bar_bg
        }) {
            declare_modal_card_contents_unlocked(th, lw, body_max_h);
        }
    }

    Clay_RenderCommandArray cmds = Clay_EndLayout(step_dt);

    Clay_ElementData card_ed = Clay_GetElementData(CLAY_ID("ZCModalCard"));
    Clay_ScrollContainerData msd = Clay_GetScrollContainerData(CLAY_ID("ZCModalBody"));
    if (msd.found) {
        s_ui.modal_view_h    = msd.scrollContainerDimensions.height;
        s_ui.modal_content_h = msd.contentDimensions.height;
    }
    if (out_measured_h) {
        if (is_repo_modal) {
            *out_measured_h = (max_mh >= 300.0f) ? 300 : (int)max_mh;
        } else {
            float extra_h = 32.0f + (self_footer ? 0.0f : (10.0f + (float)(ZC_UI_MODAL_BTN_H + 2)));
            float raw_h = (msd.found && msd.contentDimensions.height > 10.0f)
                        ? (msd.contentDimensions.height + extra_h + 2.0f)
                        : (card_ed.found ? card_ed.boundingBox.height : 240.0f);
            int mh = (int)ceilf(raw_h);
            if (mh < 120) mh = 120;
            if (mh > (int)max_mh) mh = (int)max_mh;
            *out_measured_h = mh;
        }
    }
    clamp_scrolls_unlocked();

    zc_pending_action_t act;
    memset(&act, 0, sizeof(act));
    if (s_ui.has_pending_click) {
        s_ui.has_pending_click = false;
        dispatch_click_unlocked(s_ui.click_lx, s_ui.click_ly, &act);
    }

    zc_clay_gles_render_commands(cmds);
    zc_clay_gles_end_frame();
    zc_patcher_host_cbs_t cbs_copy = s_ui.cbs;
    pthread_mutex_unlock(&s_lock);

    invoke_host_action(&act, &cbs_copy, NULL);
}
#endif

void zc_patcher_app_begin_inline_text_edit(int target_id, const char *title,
                                            const char *initial_value, bool numeric_only) {
    pthread_mutex_lock(&s_lock);
    s_ui.text_edit_target = target_id;
    s_ui.text_edit_numeric = numeric_only;
    snprintf(s_ui.text_edit_title, sizeof(s_ui.text_edit_title), "%s",
             (title && title[0]) ? title : "Edit Value");
    snprintf(s_ui.text_edit_buf, sizeof(s_ui.text_edit_buf), "%s",
             initial_value ? initial_value : "");
    s_ui.open_menu = ZC_OPEN_MENU_NONE;
    s_ui.open_dropdown = ZC_DROPDOWN_NONE;
    s_ui.open_modal = ZC_MODAL_TEXT_EDIT;
    s_ui.modal_scroll_y = 0.0f;
    s_ui.ui_dirty = true;
    pthread_mutex_unlock(&s_lock);
}

bool zc_patcher_app_is_text_edit_active(void) {
    pthread_mutex_lock(&s_lock);
    bool act = (s_ui.open_modal == ZC_MODAL_TEXT_EDIT);
    if (s_ui.open_modal == ZC_MODAL_GITHUB || s_ui.open_modal == ZC_MODAL_GITLAB) {
        int prov = (s_ui.open_modal == ZC_MODAL_GITLAB) ? 1 : 0;
        if (s_ui.repo_ui[prov].mode == ZC_REPO_UI_TOKEN_INPUT) act = true;
    }
    pthread_mutex_unlock(&s_lock);
    return act;
}

bool zc_patcher_app_is_inline_wh_editing(void) {
    pthread_mutex_lock(&s_lock);
    bool act = (s_ui.inline_wh_target != 0 && s_ui.open_modal == ZC_MODAL_NONE);
    pthread_mutex_unlock(&s_lock);
    return act;
}

void zc_patcher_app_on_text_input(const char *utf8) {
    if (!utf8 || !utf8[0]) return;
    pthread_mutex_lock(&s_lock);
    if (s_ui.open_modal == ZC_MODAL_TEXT_EDIT) {
        size_t cur = strlen(s_ui.text_edit_buf);
        for (const char *p = utf8; *p && cur + 1 < sizeof(s_ui.text_edit_buf); ++p) {
            unsigned char ch = (unsigned char)*p;
            if (s_ui.text_edit_numeric) {
                if (ch >= '0' && ch <= '9') s_ui.text_edit_buf[cur++] = (char)ch;
            } else if (ch >= 32 && ch != 127) {
                s_ui.text_edit_buf[cur++] = (char)ch;
            }
        }
        s_ui.text_edit_buf[cur] = '\0';
    } else if ((s_ui.open_modal == ZC_MODAL_GITHUB || s_ui.open_modal == ZC_MODAL_GITLAB)) {
        int prov = (s_ui.open_modal == ZC_MODAL_GITLAB) ? 1 : 0;
        if (s_ui.repo_ui[prov].mode == ZC_REPO_UI_TOKEN_INPUT) {
            size_t cur = strlen(s_ui.repo_ui[prov].token_input);
            for (const char *p = utf8; *p && cur + 1 < sizeof(s_ui.repo_ui[prov].token_input); ++p) {
                unsigned char ch = (unsigned char)*p;
                if (ch > 32 && ch != 127) {
                    s_ui.repo_ui[prov].token_input[cur++] = (char)ch;
                }
            }
            s_ui.repo_ui[prov].token_input[cur] = '\0';
            s_ui.caret_anim_t = 0.0f;
        }
    } else if (s_ui.inline_wh_target != 0) {
        size_t cur = strlen(s_ui.inline_wh_buf);
        size_t max_len = (s_ui.inline_wh_target == 3) ? 48u : 4u;
        if (max_len >= sizeof(s_ui.inline_wh_buf) && s_ui.inline_wh_target == 3) {
            /* Note: inline_wh_buf is 16 bytes? Let's keep AppName within inline_wh_buf or resize! */
        }
        for (const char *p = utf8; *p && cur + 1 < sizeof(s_ui.inline_wh_buf) && cur < max_len; ++p) {
            unsigned char ch = (unsigned char)*p;
            if (s_ui.inline_wh_target == 3) {
                if (ch >= 32 && ch != 127 && ch != '/' && ch != '\\') {
                    s_ui.inline_wh_buf[cur++] = (char)ch;
                }
            } else {
                if (ch >= '0' && ch <= '9') s_ui.inline_wh_buf[cur++] = (char)ch;
            }
        }
        s_ui.inline_wh_buf[cur] = '\0';
    }
    pthread_mutex_unlock(&s_lock);
}

void zc_patcher_app_on_text_key(int key_kind) {
    int confirm_tgt = 0;
    char confirm_buf[512] = {0};
    bool submit_repo_tok = false;
    bool cancel_repo_tok = false;
    int repo_prov = 0;
    void (*repo_submit_fn)(int, const char *) = NULL;
    void (*repo_act_fn)(int, int) = NULL;
    pthread_mutex_lock(&s_lock);
    if (s_ui.open_modal == ZC_MODAL_TEXT_EDIT) {
        if (key_kind == 1) { /* Backspace */
            size_t len = strlen(s_ui.text_edit_buf);
            if (len > 0) s_ui.text_edit_buf[len - 1] = '\0';
        } else if (key_kind == 4) { /* Clear */
            s_ui.text_edit_buf[0] = '\0';
        } else if (key_kind == 3) { /* Escape */
            int tgt = s_ui.text_edit_target;
            bool back_presets = (tgt == ZC_TEXT_TARGET_PRESET_NAME || tgt == ZC_TEXT_TARGET_PRESET_RENAME ||
                                 tgt == ZC_TEXT_TARGET_PRESET_W || tgt == ZC_TEXT_TARGET_PRESET_H);
            s_ui.open_modal = back_presets ? ZC_MODAL_PRESETS : ZC_MODAL_NONE;
            s_ui.text_edit_target = ZC_TEXT_TARGET_NONE;
        } else if (key_kind == 2) { /* Confirm */
            confirm_tgt = s_ui.text_edit_target;
            snprintf(confirm_buf, sizeof(confirm_buf), "%s", s_ui.text_edit_buf);
            s_ui.open_modal = ZC_MODAL_NONE;
            s_ui.text_edit_target = ZC_TEXT_TARGET_NONE;
        }
    } else if ((s_ui.open_modal == ZC_MODAL_GITHUB || s_ui.open_modal == ZC_MODAL_GITLAB)) {
        int prov = (s_ui.open_modal == ZC_MODAL_GITLAB) ? 1 : 0;
        if (s_ui.repo_ui[prov].mode == ZC_REPO_UI_TOKEN_INPUT) {
            if (key_kind == 1) { /* Backspace */
                size_t len = strlen(s_ui.repo_ui[prov].token_input);
                if (len > 0) s_ui.repo_ui[prov].token_input[len - 1] = '\0';
                s_ui.caret_anim_t = 0.0f;
            } else if (key_kind == 4) { /* Clear */
                memset(s_ui.repo_ui[prov].token_input, 0, sizeof(s_ui.repo_ui[prov].token_input));
                s_ui.caret_anim_t = 0.0f;
            } else if (key_kind == 3) { /* Escape -> Close modal */
                memset(s_ui.repo_ui[prov].token_input, 0, sizeof(s_ui.repo_ui[prov].token_input));
                s_ui.open_modal = ZC_MODAL_NONE;
            } else if (key_kind == 2) { /* Enter -> Verify & Connect */
                snprintf(confirm_buf, sizeof(confirm_buf), "%s", s_ui.repo_ui[prov].token_input);
                char *start = confirm_buf;
                while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') start++;
                if (!start[0]) {
                    const char *pn = (prov == 1) ? "GitLab" : "GitHub";
                    const char *sc = (prov == 1) ? "read_api" : "repo";
                    snprintf(s_ui.repo_ui[prov].status_line, sizeof(s_ui.repo_ui[prov].status_line), "Token Required");
                    snprintf(s_ui.repo_ui[prov].detail_line, sizeof(s_ui.repo_ui[prov].detail_line),
                             "Paste a %s Personal Access Token (%s scope) into the field below before clicking Verify & Connect.",
                             pn, sc);
                } else {
                    submit_repo_tok = true;
                    repo_prov = prov;
                    repo_submit_fn = s_ui.cbs.on_repo_token_submitted;
                    memmove(confirm_buf, start, strlen(start) + 1);
                }
            }
        }
    } else if (s_ui.inline_wh_target != 0) {
        if (key_kind == 1) { /* Backspace */
            size_t len = strlen(s_ui.inline_wh_buf);
            if (len > 0) s_ui.inline_wh_buf[len - 1] = '\0';
        } else if (key_kind == 4) { /* Clear */
            s_ui.inline_wh_buf[0] = '\0';
        } else if (key_kind == 3) { /* Escape */
            commit_inline_wh_unlocked(false);
        } else if (key_kind == 2) { /* Enter */
            commit_inline_wh_unlocked(true);
        } else if (key_kind == 5) { /* Tab */
            int prev_t = s_ui.inline_wh_target;
            commit_inline_wh_unlocked(true);
            if (prev_t == 1 && !s_ui.full_game_mode) {
                s_ui.inline_wh_target = 2;
                snprintf(s_ui.inline_wh_buf, sizeof(s_ui.inline_wh_buf), "%d", s_ui.custom_h);
                s_ui.caret_anim_t = 0.0f;
            }
        }
    }
    pthread_mutex_unlock(&s_lock);
    if (confirm_tgt > 0) {
        zc_patcher_app_apply_text_edit(confirm_tgt, confirm_buf);
    } else if (submit_repo_tok && repo_submit_fn) {
        repo_submit_fn(repo_prov, confirm_buf);
    } else if (cancel_repo_tok && repo_act_fn) {
        repo_act_fn(repo_prov, ZC_REPO_ACT_CANCEL_FLOW);
    }
    memset(confirm_buf, 0, sizeof(confirm_buf));
}
