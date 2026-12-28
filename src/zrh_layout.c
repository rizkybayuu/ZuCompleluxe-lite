#include "zrh_layout.h"

ZRH_LayoutConfig g_layout;

/* Logging function declaration from zumareshandler.dll.c */
void LogF(const char *fmt, ...);

void ZRH_InitLayoutDefaults(void) {
    /* Initialize all layout coordinate, dimension, and spacing fields to ZRH_COORD_AUTO (-999999).
     * This ensures that any omitted or blank attribute in layout.xml naturally inherits
     * dynamically from Zuma.exe engine defaults at runtime and is scaled adaptively. */
    int *pInt = (int *)&g_layout;
    size_t count = sizeof(g_layout) / sizeof(int);
    for (size_t i = 0; i < count; i++) {
        pInt[i] = ZRH_COORD_AUTO;
    }
    g_layout.valid = 1;

    /* Coordinate Spaces (0 = inherit default proportional canvas scaling) */
    g_layout.adv_temples_space_w = 0; g_layout.adv_temples_space_h = 0;
    g_layout.adv_doors_space_w   = 0; g_layout.adv_doors_space_h   = 0;
    g_layout.adv_buttons_space_w = 0; g_layout.adv_buttons_space_h = 0;
    g_layout.adv_labels_space_w  = 0; g_layout.adv_labels_space_h  = 0;
    g_layout.gaunt_doors_space_w   = 0; g_layout.gaunt_doors_space_h   = 0;
    g_layout.gaunt_buttons_space_w = 0; g_layout.gaunt_buttons_space_h = 0;
    g_layout.gaunt_labels_space_w  = 0; g_layout.gaunt_labels_space_h  = 0;
    g_layout.mm_space_w   = 0; g_layout.mm_space_h   = 0;
    g_layout.mg_space_w   = 0; g_layout.mg_space_h   = 0;
    g_layout.load_space_w = 0; g_layout.load_space_h = 0;
    g_layout.hud_space_w  = 0; g_layout.hud_space_h  = 0;

    /* Universal Dialog Alignment Defaults */
    g_layout.dialog_min_top = 10;
    g_layout.dialog_align   = 5;

    /* Alignments & Anchor Adjustments (1..9, 0 = default letterbox/pillarbox) */
    g_layout.adv_btn_mainmenu_align = 7;
    g_layout.adv_btn_play_align     = 9;
    g_layout.gaunt_btn_back_align     = 8;
    g_layout.gaunt_btn_play_align     = 8;
    g_layout.gaunt_btn_next_align     = 8;
    g_layout.gaunt_btn_mainmenu_align = 7;
    g_layout.gaunt_btn_survival_align = 9;
    g_layout.gaunt_btn_practice_align = 9;
    g_layout.hud_level_banner_align   = 9;
    g_layout.hud_lives_banner_align   = 5;
    g_layout.hud_menubar_align        = 2;
    g_layout.credits_whatever_align   = 9;
    g_layout.credits_text_align       = 2;
    g_layout.congrats_btn_align            = 5;
    g_layout.congrats_title_align          = 5;
    g_layout.congrats_tiki_align          = 5;
    g_layout.congrats_speech_align        = 5;
    g_layout.congrats_frog_medallion_align = 5;
    g_layout.congrats_frog_reply_align    = 5;

    /* Stage Complete Cutscene Alignments */
    g_layout.stage_complete_text_align          = 2;
    g_layout.stage_complete_banner_align        = 2;
    g_layout.stage_complete_frog_writing_align  = 2;
    g_layout.stage_complete_frog_target_align   = 5;
    g_layout.stage_complete_frog_waypoints_align= 5;

    /* DevTester HelpScreen (Tab 3) Alignments */
    g_layout.dev_help_title_align        = 2;
    g_layout.dev_help_subtitle_align     = 2;
    g_layout.dev_help_adv_header_align   = 2;
    g_layout.dev_help_temple5_align      = 2;
    g_layout.dev_help_adv_text_align     = 1;
    g_layout.dev_help_gaunt_header_align = 2;
    g_layout.dev_help_gaunt_text_align   = 1;
    g_layout.dev_help_cheat_header_align = 2;
    g_layout.dev_help_cheat_text_align   = 1;
    g_layout.dev_help_demo_balls_align   = 5;
    g_layout.dev_help_demo_mouse_align   = 5;
    g_layout.dev_help_demo_click_align   = 5;
    g_layout.dev_help_demo_clear_align   = 5;
    g_layout.dev_dialog_min_top          = 10;
    g_layout.dev_dialog_align            = 5;

    /* Element visibility defaults: all enabled (1) */
    g_layout.mm_sky_visible              = 1;
    g_layout.mm_btn1_visible             = 1;
    g_layout.mm_btn2_visible             = 1;
    g_layout.mm_btn3_visible             = 1;
    g_layout.mm_btn4_visible             = 1;
    g_layout.mm_btn5_visible             = 1;
    g_layout.mm_welcome_visible          = 1;
    g_layout.mm_user_switch_visible      = 1;
    g_layout.mm_eyes_visible             = 1;
    g_layout.mm_hat_visible              = 1;
    g_layout.mm_sun_visible              = 1;
    g_layout.mm_sun_face_visible         = 1;

    g_layout.adv_back_visible            = 1;
    g_layout.adv_temple1_visible         = 1;
    g_layout.adv_temple2_visible         = 1;
    g_layout.adv_temple2v_visible        = 1;
    g_layout.adv_temple3_visible         = 1;
    g_layout.adv_temple3v_visible        = 1;
    g_layout.adv_temple4_visible         = 1;
    g_layout.adv_middle_visible          = 1;
    g_layout.adv_btn_mainmenu_visible    = 1;
    g_layout.adv_btn_play_visible        = 1;
    g_layout.adv_hs_title_visible        = 1;
    g_layout.adv_hs_scores_visible       = 1;
    g_layout.adv_hs_names_visible        = 1;

    g_layout.gaunt_btn_practice_visible  = 1;
    g_layout.gaunt_btn_survival_visible  = 1;
    g_layout.gaunt_btn_back_visible      = 1;
    g_layout.gaunt_btn_mainmenu_visible  = 1;
    g_layout.gaunt_btn_next_visible      = 1;
    g_layout.gaunt_btn_play_visible      = 1;
    g_layout.gaunt_title_visible         = 1;
    g_layout.gaunt_hs_title_visible      = 1;
    g_layout.gaunt_hs_scores_visible     = 1;
    g_layout.gaunt_hs_names_visible      = 1;

    g_layout.mg_t0_visible               = 1;
    g_layout.mg_t1_visible               = 1;
    g_layout.mg_t2_visible               = 1;
    g_layout.mg_t3_visible               = 1;
    g_layout.mg_btn_back_visible         = 1;

    memset(g_layout.mm_composites, 0, sizeof(g_layout.mm_composites));
    g_layout.mm_composite_count = 0;

    g_layout.has_frog_shooter = false;
    g_layout.has_menubar_lives_x = false;
    g_layout.has_menubar_stage_cx = false;
    g_layout.has_menubar_score_rx = false;
    g_layout.has_menubar_zuma_x = false;
    g_layout.has_menubar_menu_x = false;
    g_layout.has_lives_banner_center_x = false;
    g_layout.has_lives_banner_center_y = false;
    g_layout.has_lives_y = false;
    g_layout.has_lives_spacing = false;
    g_layout.has_lives_overflow_y = false;
    g_layout.has_lives_label_y = false;
    g_layout.has_stage_y = false;
    g_layout.has_score_y = false;
    g_layout.has_zuma_y = false;
    g_layout.has_menu_y = false;
}

static int zrh_is_ident_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-';
}

/* Fast XML attribute parser */
static int parse_xml_attr_str(const char *tag_start, const char *tag_end, const char *attr_name, char *out_str, size_t max_len) {
    char p1[64], p2[64];
    snprintf(p1, sizeof(p1), "%s=\"", attr_name);
    snprintf(p2, sizeof(p2), "%s='", attr_name);

    const char *p = NULL;
    char quote = '"';
    size_t plen = strlen(p1);
    const char *scan = tag_start;
    while (scan < tag_end) {
        const char *m = strstr(scan, p1);
        if (!m || m >= tag_end) break;
        if (m == tag_start || !zrh_is_ident_char(m[-1])) { p = m; break; }
        scan = m + 1;
    }
    if (!p) {
        quote = '\'';
        plen = strlen(p2);
        scan = tag_start;
        while (scan < tag_end) {
            const char *m = strstr(scan, p2);
            if (!m || m >= tag_end) break;
            if (m == tag_start || !zrh_is_ident_char(m[-1])) { p = m; break; }
            scan = m + 1;
        }
    }
    if (p && p < tag_end) {
        p += plen;
        const char *end_val = strchr(p, quote);
        if (end_val && end_val <= tag_end) {
            size_t len = (size_t)(end_val - p);
            if (len >= max_len) len = max_len - 1;
            memcpy(out_str, p, len);
            out_str[len] = '\0';
            return 1;
        }
    }
    return 0;
}

static int parse_mm_target_slot(const char *name) {
    if (!name || !*name) return -1;
    if (_stricmp(name, "AdventureBtn") == 0 || _stricmp(name, "ArcadeBtn") == 0) return 0;
    if (_stricmp(name, "GauntletBtn") == 0) return 1;
    if (_stricmp(name, "OptionsBtn") == 0) return 2;
    if (_stricmp(name, "MoreGamesBtn") == 0 || _stricmp(name, "AboutBtn") == 0) return 3;
    if (_stricmp(name, "QuitBtn") == 0) return 4;
    return -1;
}

static int parse_xml_attr_align(const char *tag_start, const char *tag_end, const char *attr_name, int *out_align) {
    char str[32];
    if (parse_xml_attr_str(tag_start, tag_end, attr_name, str, sizeof(str))) {
        *out_align = ZRH_ParseAlignAttr(str);
        return 1;
    }
    return 0;
}

static int parse_xml_attr_bool(const char *tag_start, const char *tag_end, const char *attr_name, int *out_bool) {
    char str[32];
    if (parse_xml_attr_str(tag_start, tag_end, attr_name, str, sizeof(str))) {
        if (_stricmp(str, "false") == 0 || strcmp(str, "0") == 0 ||
            _stricmp(str, "no") == 0 || _stricmp(str, "off") == 0) {
            *out_bool = 0;
        } else if (_stricmp(str, "true") == 0 || strcmp(str, "1") == 0 ||
                   _stricmp(str, "yes") == 0 || _stricmp(str, "on") == 0) {
            *out_bool = 1;
        }
        return 1;
    }
    return 0;
}

static int parse_xml_attr(const char *tag_start, const char *tag_end, const char *attr_name, int *out_val) {
    char val_str[64];
    if (parse_xml_attr_str(tag_start, tag_end, attr_name, val_str, sizeof(val_str))) {
        const char *val_cur = val_str;
        while (*val_cur == ' ' || *val_cur == '\t') val_cur++;
        if (*val_cur == '\0') {
            return 0; /* Empty string attribute: leave value as ZRH_COORD_AUTO */
        }
        *out_val = atoi(val_cur);
        return 1;
    }
    return 0;
}

/* Finds tag by name inside section or buffer (skips XML comments) */
static const char *find_tag_start(const char *buf, const char *end, const char *tag_name, const char **out_tag_end) {
    char open_tag[64];
    snprintf(open_tag, sizeof(open_tag), "<%s", tag_name);
    size_t tag_len = strlen(open_tag);

    const char *p = buf;
    while (p < end) {
        const char *found = strstr(p, open_tag);
        if (!found || found >= end) return NULL;

        /* Skip if inside an XML comment <!-- ... --> */
        const char *cmt_open = strstr(p, "<!--");
        if (cmt_open && cmt_open < found) {
            const char *cmt_close = strstr(cmt_open + 4, "-->");
            if (!cmt_close || cmt_close >= end) return NULL;
            p = cmt_close + 3;
            continue;
        }

        /* Verify boundary after tag name (space, >, tab, newline) */
        char next = found[tag_len];
        if (next == ' ' || next == '\t' || next == '>' || next == '/' || next == '\r' || next == '\n') {
            const char *close_bracket = strchr(found, '>');
            if (close_bracket && close_bracket < end) {
                if (out_tag_end) *out_tag_end = close_bracket;
                return found;
            }
        }
        p = found + 1;
    }
    return NULL;
}

void ZRH_LoadLayoutXml(void) {
    char chosen_path[MAX_PATH] = {0};
    char test_path[MAX_PATH];
    FILE *f = NULL;

    /* Candidate 1: game_dir\properties\layout.xml (Steam -changedir= safe) */
    if (zuma_get_game_dir(test_path, MAX_PATH)) {
        size_t gl = strlen(test_path);
        if (gl + sizeof("\\properties\\layout.xml") <= MAX_PATH) {
            strcat(test_path, "\\properties\\layout.xml");
            f = fopen(test_path, "rb");
            if (f) strcpy(chosen_path, test_path);
        }
    }

    /* Candidate 2: dll_dir\..\properties\layout.xml */
    if (!f) {
        HMODULE hDll = GetModuleHandleA("zumareshandler.dll");
        if (hDll && GetModuleFileNameA(hDll, test_path, MAX_PATH)) {
            char *slash = strrchr(test_path, '\\');
            if (slash) *(slash + 1) = '\0';
            strcat(test_path, "..\\properties\\layout.xml");
            f = fopen(test_path, "rb");
            if (f) strcpy(chosen_path, test_path);
        }
    }

    /* Candidate 3: dll_dir\properties\layout.xml */
    if (!f) {
        HMODULE hDll = GetModuleHandleA("zumareshandler.dll");
        if (hDll && GetModuleFileNameA(hDll, test_path, MAX_PATH)) {
            char *slash = strrchr(test_path, '\\');
            if (slash) *(slash + 1) = '\0';
            strcat(test_path, "properties\\layout.xml");
            f = fopen(test_path, "rb");
            if (f) strcpy(chosen_path, test_path);
        }
    }

    if (f && chosen_path[0]) {
        LogF("[ZRES] layout.xml = %s", chosen_path);
    } else {
        LogF("[ZRES] [ERROR] properties/layout.xml not found across all search candidates (exe_dir, dll_dir\\.., dll_dir). Layout patching aborted!");
        return;
    }

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (sz <= 0 || sz > 2 * 1024 * 1024) {
        fclose(f);
        return;
    }

    char *buf = (char *)malloc(sz + 1);
    if (!buf) {
        fclose(f);
        return;
    }

    fread(buf, 1, sz, f);
    buf[sz] = 0;
    fclose(f);

    const char *buf_end = buf + sz;

    /* Parse Adventure Temples */
    const char *tend = NULL;
    const char *t = NULL;

    const char *adv_temples_sec = strstr(buf, "<AdventureTemples");
    const char *adv_temples_sec_end = adv_temples_sec ? strstr(adv_temples_sec, "</AdventureTemples>") : NULL;
    if (adv_temples_sec && adv_temples_sec_end) {
        const char *open_end = strchr(adv_temples_sec, '>');
        if (open_end && open_end < adv_temples_sec_end) {
            const char *sp = strstr(adv_temples_sec, "space=\"");
            if (!sp) sp = strstr(adv_temples_sec, "space='");
            if (sp && sp < open_end) {
                sscanf(sp + 7, "%dx%d", &g_layout.adv_temples_space_w, &g_layout.adv_temples_space_h);
            }
        }
    }

    if ((t = find_tag_start(buf, buf_end, "AdvBack", &tend)) != NULL) {
        parse_xml_attr(t, tend, "x", &g_layout.adv_back_x);
        parse_xml_attr(t, tend, "y", &g_layout.adv_back_y);
        parse_xml_attr_bool(t, tend, "visible", &g_layout.adv_back_visible);
    }
    if ((t = find_tag_start(buf, buf_end, "Temple1", &tend)) != NULL) {
        parse_xml_attr(t, tend, "x", &g_layout.adv_temple1_x);
        parse_xml_attr(t, tend, "y", &g_layout.adv_temple1_y);
        parse_xml_attr_bool(t, tend, "visible", &g_layout.adv_temple1_visible);
    }
    if ((t = find_tag_start(buf, buf_end, "Temple2", &tend)) != NULL) {
        parse_xml_attr(t, tend, "x", &g_layout.adv_temple2_x);
        parse_xml_attr(t, tend, "y", &g_layout.adv_temple2_y);
        parse_xml_attr_bool(t, tend, "visible", &g_layout.adv_temple2_visible);
    }
    if ((t = find_tag_start(buf, buf_end, "Temple2V", &tend)) != NULL) {
        parse_xml_attr(t, tend, "x", &g_layout.adv_temple2v_x);
        parse_xml_attr(t, tend, "y", &g_layout.adv_temple2v_y);
        parse_xml_attr_bool(t, tend, "visible", &g_layout.adv_temple2v_visible);
    } else {
        g_layout.adv_temple2v_x = g_layout.adv_temple2_x;
        g_layout.adv_temple2v_y = g_layout.adv_temple2_y;
        g_layout.adv_temple2v_visible = g_layout.adv_temple2_visible;
    }
    if ((t = find_tag_start(buf, buf_end, "Temple3", &tend)) != NULL) {
        parse_xml_attr(t, tend, "x", &g_layout.adv_temple3_x);
        parse_xml_attr(t, tend, "y", &g_layout.adv_temple3_y);
        parse_xml_attr_bool(t, tend, "visible", &g_layout.adv_temple3_visible);
    }
    if ((t = find_tag_start(buf, buf_end, "Temple3V", &tend)) != NULL) {
        parse_xml_attr(t, tend, "x", &g_layout.adv_temple3v_x);
        parse_xml_attr(t, tend, "y", &g_layout.adv_temple3v_y);
        parse_xml_attr_bool(t, tend, "visible", &g_layout.adv_temple3v_visible);
    } else {
        g_layout.adv_temple3v_x = g_layout.adv_temple3_x;
        g_layout.adv_temple3v_y = g_layout.adv_temple3_y;
        g_layout.adv_temple3v_visible = g_layout.adv_temple3_visible;
    }
    if ((t = find_tag_start(buf, buf_end, "Temple4", &tend)) != NULL) {
        parse_xml_attr(t, tend, "x", &g_layout.adv_temple4_x);
        parse_xml_attr(t, tend, "y", &g_layout.adv_temple4_y);
        parse_xml_attr_bool(t, tend, "visible", &g_layout.adv_temple4_visible);
    }
    if ((t = find_tag_start(buf, buf_end, "Temple5", &tend)) != NULL) {
        parse_xml_attr(t, tend, "x", &g_layout.adv_temple5_x);
        parse_xml_attr(t, tend, "y", &g_layout.adv_temple5_y);
    }
    if ((t = find_tag_start(buf, buf_end, "Middle", &tend)) != NULL) {
        parse_xml_attr(t, tend, "x", &g_layout.adv_middle_x);
        parse_xml_attr(t, tend, "y", &g_layout.adv_middle_y);
        parse_xml_attr_bool(t, tend, "visible", &g_layout.adv_middle_visible);
    }

    /* Parse Adventure Doors (supports both explicit doorX/frogX and legacy x1/x2) */
    const char *adv_doors_sec = strstr(buf, "<AdventureDoors");
    const char *adv_doors_sec_end = adv_doors_sec ? strstr(adv_doors_sec, "</AdventureDoors>") : NULL;
    if (adv_doors_sec && adv_doors_sec_end) {
        const char *open_end = strchr(adv_doors_sec, '>');
        if (open_end && open_end < adv_doors_sec_end) {
            const char *sp = strstr(adv_doors_sec, "space=\"");
            if (!sp) sp = strstr(adv_doors_sec, "space='");
            if (sp && sp < open_end) {
                sscanf(sp + 7, "%dx%d", &g_layout.adv_doors_space_w, &g_layout.adv_doors_space_h);
            }
        }
        const char *scan = adv_doors_sec;
        while ((scan = find_tag_start(scan, adv_doors_sec_end, "Door", &tend)) != NULL) {
            int id = -1;
            if (parse_xml_attr(scan, tend, "id", &id) && id >= 0 && id < 13) {
                int val;
                if (parse_xml_attr(scan, tend, "doorX", &val) || parse_xml_attr(scan, tend, "x1", &val))
                    g_layout.adv_doors[id].x1 = val;
                if (parse_xml_attr(scan, tend, "doorY", &val) || parse_xml_attr(scan, tend, "y1", &val))
                    g_layout.adv_doors[id].y1 = val;
                if (parse_xml_attr(scan, tend, "frogX", &val) || parse_xml_attr(scan, tend, "x2", &val))
                    g_layout.adv_doors[id].x2 = val;
                if (parse_xml_attr(scan, tend, "frogY", &val) || parse_xml_attr(scan, tend, "y2", &val))
                    g_layout.adv_doors[id].y2 = val;
            }
            scan = tend + 1;
        }
    }

    /* Parse Adventure Navigation Buttons */
    const char *adv_btn_sec = strstr(buf, "<AdventureButtons");
    const char *adv_btn_sec_end = adv_btn_sec ? strstr(adv_btn_sec, "</AdventureButtons>") : NULL;
    if (adv_btn_sec && adv_btn_sec_end) {
        const char *open_end = strchr(adv_btn_sec, '>');
        if (open_end && open_end < adv_btn_sec_end) {
            const char *sp = strstr(adv_btn_sec, "space=\"");
            if (!sp) sp = strstr(adv_btn_sec, "space='");
            if (sp && sp < open_end) {
                sscanf(sp + 7, "%dx%d", &g_layout.adv_buttons_space_w, &g_layout.adv_buttons_space_h);
            }
        }
        if ((t = find_tag_start(adv_btn_sec, adv_btn_sec_end, "MainMenu", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.adv_btn_mainmenu_x);
            parse_xml_attr(t, tend, "y", &g_layout.adv_btn_mainmenu_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.adv_btn_mainmenu_align);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.adv_btn_mainmenu_visible);
        }
        if ((t = find_tag_start(adv_btn_sec, adv_btn_sec_end, "Play", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.adv_btn_play_x);
            parse_xml_attr(t, tend, "y", &g_layout.adv_btn_play_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.adv_btn_play_align);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.adv_btn_play_visible);
        }
    }

    /* Parse Adventure Labels */
    const char *adv_lbl_sec = strstr(buf, "<AdventureLabels");
    const char *adv_lbl_sec_end = adv_lbl_sec ? strstr(adv_lbl_sec, "</AdventureLabels>") : NULL;
    if (adv_lbl_sec && adv_lbl_sec_end) {
        const char *open_end = strchr(adv_lbl_sec, '>');
        if (open_end && open_end < adv_lbl_sec_end) {
            const char *sp = strstr(adv_lbl_sec, "space=\"");
            if (!sp) sp = strstr(adv_lbl_sec, "space='");
            if (sp && sp < open_end) {
                sscanf(sp + 7, "%dx%d", &g_layout.adv_labels_space_w, &g_layout.adv_labels_space_h);
            }
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "AdventureTitle", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.adv_title_x);
            parse_xml_attr(t, tend, "y", &g_layout.adv_title_y);
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "HighscoreTitle", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.adv_hs_title_x);
            parse_xml_attr(t, tend, "y", &g_layout.adv_hs_title_y);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.adv_hs_title_visible);
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "BottomBox", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.adv_bottom_box_x);
            parse_xml_attr(t, tend, "y", &g_layout.adv_bottom_box_y);
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "StageNum", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.adv_stage_num_x);
            parse_xml_attr(t, tend, "y", &g_layout.adv_stage_num_y);
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "StageText", &tend)) != NULL) {
            parse_xml_attr(t, tend, "y", &g_layout.adv_stage_text_y);
            parse_xml_attr(t, tend, "centerX", &g_layout.adv_stage_center_x);
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "Subtitle", &tend)) != NULL) {
            parse_xml_attr(t, tend, "y", &g_layout.adv_subtitle_y);
            parse_xml_attr(t, tend, "centerX", &g_layout.adv_subtitle_center_x);
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "HighscoreScores", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.adv_hs_scores_x);
            parse_xml_attr(t, tend, "y", &g_layout.adv_hs_base_y);
            parse_xml_attr(t, tend, "baseY", &g_layout.adv_hs_base_y);
            parse_xml_attr(t, tend, "spacing", &g_layout.adv_hs_spacing);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.adv_hs_scores_visible);
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "HighscoreDate", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.adv_hs_date_x);
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "HighscoreNames", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.adv_hs_names_x);
            parse_xml_attr(t, tend, "y", &g_layout.adv_hs_base_y);
            parse_xml_attr(t, tend, "baseY", &g_layout.adv_hs_base_y);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.adv_hs_names_visible);
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "HighscoreRow", &tend)) != NULL) {
            parse_xml_attr(t, tend, "spacing", &g_layout.adv_hs_spacing);
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "InfoBox", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.adv_infobox_x);
            parse_xml_attr(t, tend, "y", &g_layout.adv_infobox_y);
            parse_xml_attr(t, tend, "w", &g_layout.adv_infobox_w);
            parse_xml_attr(t, tend, "h", &g_layout.adv_infobox_h);
            parse_xml_attr(t, tend, "lineSpacing", &g_layout.adv_infobox_line_spacing);
        }

        /* Stage 13 Banner elements (Unified with BottomBox, StageNum, StageText, Subtitle) */
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "Stage13Badge", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.adv_s13_badge_x);
            parse_xml_attr(t, tend, "y", &g_layout.adv_s13_badge_y);
        } else {
            g_layout.adv_s13_badge_x = g_layout.adv_bottom_box_x;
            g_layout.adv_s13_badge_y = g_layout.adv_bottom_box_y;
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "Stage13Num", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.adv_s13_num_x);
            parse_xml_attr(t, tend, "y", &g_layout.adv_s13_num_y);
        } else {
            g_layout.adv_s13_num_x = g_layout.adv_stage_num_x;
            g_layout.adv_s13_num_y = g_layout.adv_stage_num_y;
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "Stage13Title", &tend)) != NULL) {
            if (!parse_xml_attr(t, tend, "centerX", &g_layout.adv_s13_title_x)) {
                parse_xml_attr(t, tend, "x", &g_layout.adv_s13_title_x);
            }
            parse_xml_attr(t, tend, "y", &g_layout.adv_s13_title_y);
        } else {
            g_layout.adv_s13_title_x = g_layout.adv_stage_center_x;
            g_layout.adv_s13_title_y = g_layout.adv_stage_text_y;
        }
        if ((t = find_tag_start(adv_lbl_sec, adv_lbl_sec_end, "Stage13Subtitle", &tend)) != NULL) {
            if (!parse_xml_attr(t, tend, "centerX", &g_layout.adv_s13_sub_x)) {
                parse_xml_attr(t, tend, "x", &g_layout.adv_s13_sub_x);
            }
            parse_xml_attr(t, tend, "y", &g_layout.adv_s13_sub_y);
        } else {
            g_layout.adv_s13_sub_x = g_layout.adv_subtitle_center_x;
            g_layout.adv_s13_sub_y = g_layout.adv_subtitle_y;
        }
    }

    /* Parse Gauntlet Doors */
    const char *gaunt_doors_sec = strstr(buf, "<GauntletDoors");
    const char *gaunt_doors_sec_end = gaunt_doors_sec ? strstr(gaunt_doors_sec, "</GauntletDoors>") : NULL;
    if (gaunt_doors_sec && gaunt_doors_sec_end) {
        const char *open_end = strchr(gaunt_doors_sec, '>');
        if (open_end && open_end < gaunt_doors_sec_end) {
            const char *sp = strstr(gaunt_doors_sec, "space=\"");
            if (!sp) sp = strstr(gaunt_doors_sec, "space='");
            if (sp && sp < open_end) {
                sscanf(sp + 7, "%dx%d", &g_layout.gaunt_doors_space_w, &g_layout.gaunt_doors_space_h);
            }
        }
        const char *scan = gaunt_doors_sec;
        while ((scan = find_tag_start(scan, gaunt_doors_sec_end, "Door", &tend)) != NULL) {
            int id = -1;
            if (parse_xml_attr(scan, tend, "id", &id) && id >= 0 && id < 4) {
                parse_xml_attr(scan, tend, "x", &g_layout.gaunt_doors[id].x);
                parse_xml_attr(scan, tend, "y", &g_layout.gaunt_doors[id].y);
            }
            scan = tend + 1;
        }
    }

    /* Parse Gauntlet Navigation Buttons */
    const char *gaunt_btn_sec = strstr(buf, "<GauntletButtons");
    const char *gaunt_btn_sec_end = gaunt_btn_sec ? strstr(gaunt_btn_sec, "</GauntletButtons>") : NULL;
    if (gaunt_btn_sec && gaunt_btn_sec_end) {
        const char *open_end = strchr(gaunt_btn_sec, '>');
        if (open_end && open_end < gaunt_btn_sec_end) {
            const char *sp = strstr(gaunt_btn_sec, "space=\"");
            if (!sp) sp = strstr(gaunt_btn_sec, "space='");
            if (sp && sp < open_end) {
                sscanf(sp + 7, "%dx%d", &g_layout.gaunt_buttons_space_w, &g_layout.gaunt_buttons_space_h);
            }
        }
        if ((t = find_tag_start(gaunt_btn_sec, gaunt_btn_sec_end, "Practice", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_btn_practice_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_btn_practice_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.gaunt_btn_practice_align);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.gaunt_btn_practice_visible);
        }
        if ((t = find_tag_start(gaunt_btn_sec, gaunt_btn_sec_end, "Survival", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_btn_survival_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_btn_survival_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.gaunt_btn_survival_align);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.gaunt_btn_survival_visible);
        }
        if ((t = find_tag_start(gaunt_btn_sec, gaunt_btn_sec_end, "Back", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_btn_back_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_btn_back_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.gaunt_btn_back_align);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.gaunt_btn_back_visible);
        }
        if ((t = find_tag_start(gaunt_btn_sec, gaunt_btn_sec_end, "MainMenu", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_btn_mainmenu_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_btn_mainmenu_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.gaunt_btn_mainmenu_align);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.gaunt_btn_mainmenu_visible);
        }
        if ((t = find_tag_start(gaunt_btn_sec, gaunt_btn_sec_end, "Next", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_btn_next_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_btn_next_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.gaunt_btn_next_align);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.gaunt_btn_next_visible);
        }
        if ((t = find_tag_start(gaunt_btn_sec, gaunt_btn_sec_end, "Play", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_btn_play_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_btn_play_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.gaunt_btn_play_align);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.gaunt_btn_play_visible);
        }
    }

    /* Parse Gauntlet Labels */
    const char *gaunt_lbl_sec = strstr(buf, "<GauntletLabels");
    const char *gaunt_lbl_sec_end = gaunt_lbl_sec ? strstr(gaunt_lbl_sec, "</GauntletLabels>") : NULL;
    if (gaunt_lbl_sec && gaunt_lbl_sec_end) {
        const char *open_end = strchr(gaunt_lbl_sec, '>');
        if (open_end && open_end < gaunt_lbl_sec_end) {
            const char *sp = strstr(gaunt_lbl_sec, "space=\"");
            if (!sp) sp = strstr(gaunt_lbl_sec, "space='");
            if (sp && sp < open_end) {
                sscanf(sp + 7, "%dx%d", &g_layout.gaunt_labels_space_w, &g_layout.gaunt_labels_space_h);
            }
        }
        if ((t = find_tag_start(gaunt_lbl_sec, gaunt_lbl_sec_end, "DoorFrame", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_door_frame_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_door_frame_y);
            parse_xml_attr(t, tend, "w", &g_layout.gaunt_door_frame_w);
            parse_xml_attr(t, tend, "h", &g_layout.gaunt_door_frame_h);
        }
        if ((t = find_tag_start(gaunt_lbl_sec, gaunt_lbl_sec_end, "GauntletTitle", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_title_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_title_y);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.gaunt_title_visible);
        }
        if ((t = find_tag_start(gaunt_lbl_sec, gaunt_lbl_sec_end, "HighscoreTitle", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_hs_title_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_hs_title_y);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.gaunt_hs_title_visible);
        }
        if ((t = find_tag_start(gaunt_lbl_sec, gaunt_lbl_sec_end, "DoorName", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_door_name_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_door_name_y);
        }
        if ((t = find_tag_start(gaunt_lbl_sec, gaunt_lbl_sec_end, "PracticeText", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_practice_text_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_practice_text_y);
            parse_xml_attr(t, tend, "w", &g_layout.gaunt_practice_text_w);
        }
        if ((t = find_tag_start(gaunt_lbl_sec, gaunt_lbl_sec_end, "CustomMapTag", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_custom_map_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_custom_map_y);
        }
        if ((t = find_tag_start(gaunt_lbl_sec, gaunt_lbl_sec_end, "Gem", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_gem_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_gem_y);
        }
        if ((t = find_tag_start(gaunt_lbl_sec, gaunt_lbl_sec_end, "HighscoreScores", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_hs_scores_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_hs_base_y);
            parse_xml_attr(t, tend, "baseY", &g_layout.gaunt_hs_base_y);
            parse_xml_attr(t, tend, "spacing", &g_layout.gaunt_hs_spacing);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.gaunt_hs_scores_visible);
        }
        if ((t = find_tag_start(gaunt_lbl_sec, gaunt_lbl_sec_end, "HighscoreNames", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_hs_names_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_hs_base_y);
            parse_xml_attr(t, tend, "baseY", &g_layout.gaunt_hs_base_y);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.gaunt_hs_names_visible);
        }
        if ((t = find_tag_start(gaunt_lbl_sec, gaunt_lbl_sec_end, "HighscoreRow", &tend)) != NULL) {
            parse_xml_attr(t, tend, "spacing", &g_layout.gaunt_hs_spacing);
        }
        if ((t = find_tag_start(gaunt_lbl_sec, gaunt_lbl_sec_end, "HighscoreClip", &tend)) != NULL) {
            parse_xml_attr(t, tend, "w", &g_layout.gaunt_hs_clip_w);
        }
        if ((t = find_tag_start(gaunt_lbl_sec, gaunt_lbl_sec_end, "InfoBox", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.gaunt_infobox_x);
            parse_xml_attr(t, tend, "y", &g_layout.gaunt_infobox_y);
            parse_xml_attr(t, tend, "w", &g_layout.gaunt_infobox_w);
            parse_xml_attr(t, tend, "h", &g_layout.gaunt_infobox_h);
            parse_xml_attr(t, tend, "lineSpacing", &g_layout.gaunt_infobox_line_spacing);
        }
    }

    char sp_doors[32] = "canon";
    char sp_btn[32]   = "canon";
    char sp_lbl[32]   = "canon";
    if (g_layout.gaunt_doors_space_w > 0)
        snprintf(sp_doors, sizeof(sp_doors), "%dx%d", g_layout.gaunt_doors_space_w, g_layout.gaunt_doors_space_h);
    if (g_layout.gaunt_buttons_space_w > 0)
        snprintf(sp_btn, sizeof(sp_btn), "%dx%d", g_layout.gaunt_buttons_space_w, g_layout.gaunt_buttons_space_h);
    if (g_layout.gaunt_labels_space_w > 0)
        snprintf(sp_lbl, sizeof(sp_lbl), "%dx%d", g_layout.gaunt_labels_space_w, g_layout.gaunt_labels_space_h);
    LogF("[GAUNT_LAYOUT] space doors=%s buttons=%s labels=%s", sp_doors, sp_btn, sp_lbl);

    /* Parse Main Menu Buttons & Frog Elements (skip self-closing <MainMenu ... /> buttons in earlier sections) */
    const char *mm_sec = NULL;
    const char *mm_sec_end = strstr(buf, "</MainMenu>");
    if (mm_sec_end) {
        const char *scan = buf;
        while ((scan = strstr(scan, "<MainMenu")) != NULL && scan < mm_sec_end) {
            char next = scan[9];
            if (next == ' ' || next == '\t' || next == '>' || next == '\r' || next == '\n') {
                const char *gt = strchr(scan, '>');
                if (gt && gt < mm_sec_end && gt[-1] != '/') {
                    mm_sec = scan;
                    break;
                }
            }
            scan += 9;
        }
    }
    if (mm_sec && mm_sec_end) {
        /* Parse coordinate space attribute, e.g. space="1200x675" */
        const char *open_end = strchr(mm_sec, '>');
        const char *sp = strstr(mm_sec, "space=\"");
        if (!sp) sp = strstr(mm_sec, "space='");
        if (open_end && sp && sp < open_end) {
            sscanf(sp + 7, "%dx%d", &g_layout.mm_space_w, &g_layout.mm_space_h);
        }

        if ((t = find_tag_start(mm_sec, mm_sec_end, "MMSky", &tend)) != NULL) {
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mm_sky_visible);
        }
        /* Parse optional <CompositeButton ...> ... <Part ... /> ... </CompositeButton> blocks */
        {
            const char *cb_scan = mm_sec;
            while (g_layout.mm_composite_count < ZRH_MAX_COMPOSITE_BUTTONS &&
                   (t = find_tag_start(cb_scan, mm_sec_end, "CompositeButton", &tend)) != NULL) {
                const char *cb_close = strstr(tend, "</CompositeButton>");
                if (!cb_close || cb_close > mm_sec_end) {
                    cb_scan = tend + 1;
                    continue;
                }
                ZRH_CompositeButton cb;
                memset(&cb, 0, sizeof(cb));
                cb.visible = 1;
                cb.cols = 1;
                cb.trigger_cols = 1;
                cb.x = ZRH_COORD_AUTO;
                cb.y = ZRH_COORD_AUTO;
                cb.normal_idx = 1;

                parse_xml_attr_str(t, tend, "image", cb.image, sizeof(cb.image));
                parse_xml_attr(t, tend, "cols", &cb.cols);
                parse_xml_attr_str(t, tend, "trigger", cb.trigger, sizeof(cb.trigger));
                parse_xml_attr(t, tend, "triggerCols", &cb.trigger_cols);
                parse_xml_attr(t, tend, "x", &cb.x);
                parse_xml_attr(t, tend, "y", &cb.y);
                parse_xml_attr(t, tend, "normal", &cb.normal_idx);
                parse_xml_attr_bool(t, tend, "visible", &cb.visible);

                const char *p_scan = tend + 1;
                const char *pt = NULL, *ptend = NULL;
                while (cb.part_count < ZRH_MAX_COMPOSITE_PARTS &&
                       (pt = find_tag_start(p_scan, cb_close, "Part", &ptend)) != NULL) {
                    char target_str[64] = {0};
                    int trig_i = 0, hover_i = 0, down_i = 0;
                    parse_xml_attr_str(pt, ptend, "target", target_str, sizeof(target_str));
                    parse_xml_attr(pt, ptend, "trigger", &trig_i);
                    parse_xml_attr(pt, ptend, "hover", &hover_i);
                    parse_xml_attr(pt, ptend, "down", &down_i);
                    int slot = parse_mm_target_slot(target_str);
                    if (slot >= 0) {
                        ZRH_CompositePart *part = &cb.parts[cb.part_count++];
                        part->target_slot = slot;
                        part->trigger_idx = trig_i;
                        part->hover_idx   = hover_i;
                        part->down_idx    = down_i;
                    }
                    p_scan = ptend + 1;
                }

                if (cb.image[0] && cb.cols > 0 && cb.part_count > 0) {
                    cb.enabled = 1;
                    g_layout.mm_composites[g_layout.mm_composite_count++] = cb;
                    LogF("[ZRES_COMP] Composite #%d: image='%s' cols=%d trigger='%s' trigCols=%d pos=(%d,%d) normal=%d vis=%d parts=%d",
                         g_layout.mm_composite_count - 1, cb.image, cb.cols, cb.trigger, cb.trigger_cols,
                         cb.x, cb.y, cb.normal_idx, cb.visible, cb.part_count);
                }
                cb_scan = cb_close + 18;
            }
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "AdventureBtn", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_btn1_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_btn1_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.mm_btn1_align);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mm_btn1_visible);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "GauntletBtn", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_btn2_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_btn2_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.mm_btn2_align);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mm_btn2_visible);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "OptionsBtn", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_btn3_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_btn3_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.mm_btn3_align);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mm_btn3_visible);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "MoreGamesBtn", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_btn4_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_btn4_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.mm_btn4_align);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mm_btn4_visible);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "QuitBtn", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_btn5_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_btn5_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.mm_btn5_align);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mm_btn5_visible);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "FrogEyes", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_eyes_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_eyes_y);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mm_eyes_visible);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "Hat", &tend)) != NULL ||
            (t = find_tag_start(mm_sec, mm_sec_end, "EyeBlink", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_hat_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_hat_y);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mm_hat_visible);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "Sun", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_sun_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_sun_y);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mm_sun_visible);
        } else if ((t = find_tag_start(mm_sec, mm_sec_end, "Sun1", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_sun_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_sun_y);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mm_sun_visible);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "MMSun", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_sun_face_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_sun_face_y);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mm_sun_face_visible);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "EyeRay1", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_eye_ray1_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_eye_ray1_y);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "EyeRay2", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_eye_ray2_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_eye_ray2_y);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "EyeIdle1", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_eye_idle1_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_eye_idle1_y);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "EyeIdle2", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mm_eye_idle2_x);
            parse_xml_attr(t, tend, "y", &g_layout.mm_eye_idle2_y);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "WelcomeText", &tend)) != NULL) {
            parse_xml_attr(t, tend, "y", &g_layout.mm_welcome_y);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mm_welcome_visible);
        }
        if ((t = find_tag_start(mm_sec, mm_sec_end, "UserSwitchText", &tend)) != NULL) {
            parse_xml_attr(t, tend, "y", &g_layout.mm_user_switch_y);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mm_user_switch_visible);
        }
    }

    /* Parse More Games Screen */
    const char *mg_sec = strstr(buf, "<MoreGames ");
    if (!mg_sec) mg_sec = strstr(buf, "<MoreGames>");
    const char *mg_sec_end = mg_sec ? strstr(mg_sec, "</MoreGames>") : NULL;
    if (mg_sec && mg_sec_end) {
        /* Parse coordinate space attribute, e.g. space="1200x675" */
        const char *open_end = strchr(mg_sec, '>');
        const char *sp = strstr(mg_sec, "space=\"");
        if (!sp) sp = strstr(mg_sec, "space='");
        if (open_end && sp && sp < open_end) {
            sscanf(sp + 7, "%dx%d", &g_layout.mg_space_w, &g_layout.mg_space_h);
        }
        if ((t = find_tag_start(mg_sec, mg_sec_end, "Thumb0", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mg_t0_x);
            parse_xml_attr(t, tend, "y", &g_layout.mg_t0_y);
            parse_xml_attr(t, tend, "w", &g_layout.mg_t0_w);
            parse_xml_attr(t, tend, "h", &g_layout.mg_t0_h);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mg_t0_visible);
        }
        if ((t = find_tag_start(mg_sec, mg_sec_end, "Thumb1", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mg_t1_x);
            parse_xml_attr(t, tend, "y", &g_layout.mg_t1_y);
            parse_xml_attr(t, tend, "w", &g_layout.mg_t1_w);
            parse_xml_attr(t, tend, "h", &g_layout.mg_t1_h);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mg_t1_visible);
        }
        if ((t = find_tag_start(mg_sec, mg_sec_end, "Thumb2", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mg_t2_x);
            parse_xml_attr(t, tend, "y", &g_layout.mg_t2_y);
            parse_xml_attr(t, tend, "w", &g_layout.mg_t2_w);
            parse_xml_attr(t, tend, "h", &g_layout.mg_t2_h);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mg_t2_visible);
        }
        if ((t = find_tag_start(mg_sec, mg_sec_end, "Thumb3", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mg_t3_x);
            parse_xml_attr(t, tend, "y", &g_layout.mg_t3_y);
            parse_xml_attr(t, tend, "w", &g_layout.mg_t3_w);
            parse_xml_attr(t, tend, "h", &g_layout.mg_t3_h);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mg_t3_visible);
        }
        if ((t = find_tag_start(mg_sec, mg_sec_end, "BackBtn", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.mg_btn_back_x);
            parse_xml_attr(t, tend, "y", &g_layout.mg_btn_back_y);
            parse_xml_attr_bool(t, tend, "visible", &g_layout.mg_btn_back_visible);
        }
    }

    char sp_mg[32] = "canon";
    if (g_layout.mg_space_w > 0)
        snprintf(sp_mg, sizeof(sp_mg), "%dx%d", g_layout.mg_space_w, g_layout.mg_space_h);
    LogF("[MG_LAYOUT] space moregames=%s", sp_mg);

    /* Parse Loading Screen */
    const char *load_sec = strstr(buf, "<LoadingScreen");
    const char *load_sec_end = load_sec ? strstr(load_sec, "</LoadingScreen>") : NULL;
    if (load_sec && load_sec_end) {
        /* Parse coordinate space attribute, e.g. space="1200x675" */
        const char *open_end = strchr(load_sec, '>');
        const char *sp = strstr(load_sec, "space=\"");
        if (!sp) sp = strstr(load_sec, "space='");
        if (open_end && sp && sp < open_end) {
            sscanf(sp + 7, "%dx%d", &g_layout.load_space_w, &g_layout.load_space_h);
        }

        if ((t = find_tag_start(load_sec, load_sec_end, "LoadingBar", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.load_bar_x);
            parse_xml_attr(t, tend, "y", &g_layout.load_bar_y);
        }
        if ((t = find_tag_start(load_sec, load_sec_end, "ClickToPlay", &tend)) != NULL) {
            parse_xml_attr(t, tend, "y", &g_layout.load_click_play_y);
        }
    }

    /* Parse In-Game HUD & Banners */
    const char *hud_sec = strstr(buf, "<InGameHUD");
    const char *hud_sec_end = hud_sec ? strstr(hud_sec, "</InGameHUD>") : NULL;
    if (hud_sec && hud_sec_end) {
        /* Parse coordinate space attribute, e.g. space="1200x675" */
        const char *open_end = strchr(hud_sec, '>');
        const char *sp = strstr(hud_sec, "space=\"");
        if (!sp) sp = strstr(hud_sec, "space='");
        if (open_end && sp && sp < open_end) {
            sscanf(sp + 7, "%dx%d", &g_layout.hud_space_w, &g_layout.hud_space_h);
        }

        if ((t = find_tag_start(hud_sec, hud_sec_end, "LevelBanner", &tend)) != NULL) {
            parse_xml_attr(t, tend, "offsetX", &g_layout.hud_level_banner_offset_x);
            parse_xml_attr(t, tend, "offsetY", &g_layout.hud_level_banner_offset_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.hud_level_banner_align);
        }
        if ((t = find_tag_start(hud_sec, hud_sec_end, "LivesBanner", &tend)) != NULL) {
            if (parse_xml_attr(t, tend, "centerX", &g_layout.hud_lives_banner_center_x)) g_layout.has_lives_banner_center_x = true;
            if (parse_xml_attr(t, tend, "centerY", &g_layout.hud_lives_banner_center_y)) g_layout.has_lives_banner_center_y = true;
            parse_xml_attr_align(t, tend, "align", &g_layout.hud_lives_banner_align);
        }
        if ((t = find_tag_start(hud_sec, hud_sec_end, "Menubar", &tend)) != NULL) {
            if (parse_xml_attr(t, tend, "livesX",  &g_layout.hud_menubar_lives_x))  g_layout.has_menubar_lives_x = true;
            if (parse_xml_attr(t, tend, "stageCX", &g_layout.hud_menubar_stage_cx)) g_layout.has_menubar_stage_cx = true;
            if (parse_xml_attr(t, tend, "scoreRX", &g_layout.hud_menubar_score_rx)) g_layout.has_menubar_score_rx = true;
            if (parse_xml_attr(t, tend, "zumaX",   &g_layout.hud_menubar_zuma_x))   g_layout.has_menubar_zuma_x = true;
            if (parse_xml_attr(t, tend, "menuX",   &g_layout.hud_menubar_menu_x))   g_layout.has_menubar_menu_x = true;
            parse_xml_attr_align(t, tend, "align", &g_layout.hud_menubar_align);
        }
        if ((t = find_tag_start(hud_sec, hud_sec_end, "MenubarMargins", &tend)) != NULL) {
            parse_xml_attr(t, tend, "top",    &g_layout.hud_menubar_margin_top);
            parse_xml_attr(t, tend, "bottom", &g_layout.hud_menubar_margin_bottom);
            parse_xml_attr(t, tend, "left",   &g_layout.hud_menubar_margin_left);
            parse_xml_attr(t, tend, "right",  &g_layout.hud_menubar_margin_right);
        }
        if ((t = find_tag_start(hud_sec, hud_sec_end, "LivesPos", &tend)) != NULL) {
            if (parse_xml_attr(t, tend, "x", &g_layout.hud_menubar_lives_x)) g_layout.has_menubar_lives_x = true;
            if (parse_xml_attr(t, tend, "y", &g_layout.hud_lives_y)) g_layout.has_lives_y = true;
            if (parse_xml_attr(t, tend, "spacing", &g_layout.hud_lives_spacing)) g_layout.has_lives_spacing = true;
            if (parse_xml_attr(t, tend, "overflowY", &g_layout.hud_lives_overflow_y)) g_layout.has_lives_overflow_y = true;
            if (parse_xml_attr(t, tend, "labelY", &g_layout.hud_lives_label_y)) g_layout.has_lives_label_y = true;
        }
        if ((t = find_tag_start(hud_sec, hud_sec_end, "StageName", &tend)) != NULL) {
            if (parse_xml_attr(t, tend, "centerX", &g_layout.hud_menubar_stage_cx) ||
                parse_xml_attr(t, tend, "x", &g_layout.hud_menubar_stage_cx)) g_layout.has_menubar_stage_cx = true;
            if (parse_xml_attr(t, tend, "y", &g_layout.hud_stage_y)) g_layout.has_stage_y = true;
        }
        if ((t = find_tag_start(hud_sec, hud_sec_end, "ScoreText", &tend)) != NULL) {
            if (parse_xml_attr(t, tend, "rightX", &g_layout.hud_menubar_score_rx) ||
                parse_xml_attr(t, tend, "x", &g_layout.hud_menubar_score_rx)) g_layout.has_menubar_score_rx = true;
            if (parse_xml_attr(t, tend, "y", &g_layout.hud_score_y)) g_layout.has_score_y = true;
        }
        if ((t = find_tag_start(hud_sec, hud_sec_end, "ProgressBar", &tend)) != NULL) {
            if (parse_xml_attr(t, tend, "x", &g_layout.hud_menubar_zuma_x)) g_layout.has_menubar_zuma_x = true;
            if (parse_xml_attr(t, tend, "y", &g_layout.hud_zuma_y)) g_layout.has_zuma_y = true;
            parse_xml_attr(t, tend, "w", &g_layout.hud_zuma_w);
            parse_xml_attr(t, tend, "h", &g_layout.hud_zuma_h);
        }
        if ((t = find_tag_start(hud_sec, hud_sec_end, "MenuBtn", &tend)) != NULL) {
            if (parse_xml_attr(t, tend, "x", &g_layout.hud_menubar_menu_x)) g_layout.has_menubar_menu_x = true;
            if (parse_xml_attr(t, tend, "y", &g_layout.hud_menu_y)) g_layout.has_menu_y = true;
            parse_xml_attr(t, tend, "w", &g_layout.hud_menu_w);
            parse_xml_attr(t, tend, "h", &g_layout.hud_menu_h);
        }
    }

    /* Parse Stage Complete Cutscene */
    const char *sc_sec = strstr(buf, "<StageComplete");
    const char *sc_sec_end = sc_sec ? strstr(sc_sec, "</StageComplete>") : NULL;
    if (sc_sec && sc_sec_end) {
        if ((t = find_tag_start(sc_sec, sc_sec_end, "StageText", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.stage_complete_text_x);
            parse_xml_attr(t, tend, "y", &g_layout.stage_complete_text_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.stage_complete_text_align);
        }
        if ((t = find_tag_start(sc_sec, sc_sec_end, "CompleteText", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.stage_complete_banner_x);
            parse_xml_attr(t, tend, "y", &g_layout.stage_complete_banner_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.stage_complete_banner_align);
        }
        if ((t = find_tag_start(sc_sec, sc_sec_end, "FrogWriting", &tend)) != NULL) {
            parse_xml_attr(t, tend, "y", &g_layout.stage_complete_frog_writing_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.stage_complete_frog_writing_align);
        }
        if ((t = find_tag_start(sc_sec, sc_sec_end, "FrogTarget", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.stage_complete_frog_target_x);
            parse_xml_attr(t, tend, "y", &g_layout.stage_complete_frog_target_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.stage_complete_frog_target_align);
        }
        if ((t = find_tag_start(sc_sec, sc_sec_end, "FrogWaypoints", &tend)) != NULL) {
            parse_xml_attr(t, tend, "bx", &g_layout.stage_complete_frog_bx);
            parse_xml_attr(t, tend, "cx", &g_layout.stage_complete_frog_cx);
            parse_xml_attr(t, tend, "dx", &g_layout.stage_complete_frog_dx);
            parse_xml_attr(t, tend, "y", &g_layout.stage_complete_frog_waypoint_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.stage_complete_frog_waypoints_align);
        }
    }

    /* Parse Temple Cleared / Congratulations */
    const char *tc_sec = strstr(buf, "<TempleCleared");
    const char *tc_sec_end = tc_sec ? strstr(tc_sec, "</TempleCleared>") : NULL;
    if (tc_sec && tc_sec_end) {
        if ((t = find_tag_start(tc_sec, tc_sec_end, "ContinueBtn", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.congrats_btn_continue_x);
            parse_xml_attr(t, tend, "y", &g_layout.congrats_btn_continue_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.congrats_btn_align);
        }
        if ((t = find_tag_start(tc_sec, tc_sec_end, "Title", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.congrats_title_x);
            parse_xml_attr(t, tend, "y", &g_layout.congrats_title_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.congrats_title_align);
        }
        if ((t = find_tag_start(tc_sec, tc_sec_end, "TikiHead", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.congrats_tiki_x);
            parse_xml_attr(t, tend, "y", &g_layout.congrats_tiki_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.congrats_tiki_align);
        }
        if ((t = find_tag_start(tc_sec, tc_sec_end, "DialogText", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.congrats_speech_x);
            parse_xml_attr(t, tend, "y", &g_layout.congrats_speech_y);
            parse_xml_attr(t, tend, "width", &g_layout.congrats_speech_w);
            parse_xml_attr(t, tend, "height", &g_layout.congrats_speech_h);
            parse_xml_attr_align(t, tend, "align", &g_layout.congrats_speech_align);
        }
        if ((t = find_tag_start(tc_sec, tc_sec_end, "FrogMedallion", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.congrats_frog_medallion_x);
            parse_xml_attr(t, tend, "y", &g_layout.congrats_frog_medallion_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.congrats_frog_medallion_align);
        }
        if ((t = find_tag_start(tc_sec, tc_sec_end, "FrogReply", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.congrats_frog_reply_x);
            parse_xml_attr(t, tend, "y", &g_layout.congrats_frog_reply_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.congrats_frog_reply_align);
        }
    }

    /* Parse Credits Screen */
    const char *cred_sec = strstr(buf, "<CreditsScreen");
    const char *cred_sec_end = cred_sec ? strstr(cred_sec, "</CreditsScreen>") : NULL;
    if (cred_sec && cred_sec_end) {
        if ((t = find_tag_start(cred_sec, cred_sec_end, "WhateverBtn", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.credits_btn_whatever_x);
            parse_xml_attr(t, tend, "y", &g_layout.credits_btn_whatever_y);
            parse_xml_attr(t, tend, "offsetX", &g_layout.credits_btn_whatever_offset_x);
        }
        if ((t = find_tag_start(cred_sec, cred_sec_end, "CreditsText", &tend)) != NULL) {
            parse_xml_attr(t, tend, "centerX", &g_layout.credits_text_center_x);
        }
        if ((t = find_tag_start(cred_sec, cred_sec_end, "ScrollStart", &tend)) != NULL) {
            parse_xml_attr(t, tend, "y", &g_layout.credits_scroll_start_y);
        }
    }

    /* Parse Help Screen */
    const char *help_sec = strstr(buf, "<HelpScreen");
    const char *help_sec_end = help_sec ? strstr(help_sec, "</HelpScreen>") : NULL;
    if (help_sec && help_sec_end) {
        if ((t = find_tag_start(help_sec, help_sec_end, "HelpBack", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_back_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_back_y);
        }
        if ((t = find_tag_start(help_sec, help_sec_end, "Skull", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_skull_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_skull_y);
        }
        if ((t = find_tag_start(help_sec, help_sec_end, "Coin", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_coin_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_coin_y);
        }
        if ((t = find_tag_start(help_sec, help_sec_end, "Frog", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_frog_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_frog_y);
        }
        if ((t = find_tag_start(help_sec, help_sec_end, "TopText1", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_w1_top_text_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_w1_top_text_y);
        }
        if ((t = find_tag_start(help_sec, help_sec_end, "TopText2", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_w2_top_text_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_w2_top_text_y);
        }
        if ((t = find_tag_start(help_sec, help_sec_end, "SwapClick", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_swap_click_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_swap_click_y);
        }
        if ((t = find_tag_start(help_sec, help_sec_end, "SwapMouse", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_swap_mouse_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_swap_mouse_y);
        }
        if ((t = find_tag_start(help_sec, help_sec_end, "BallTarget", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_ball_target_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_ball_target_y);
        }
        if ((t = find_tag_start(help_sec, help_sec_end, "DevTemple5", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_dev_temple5_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_dev_temple5_y);
        }
        if ((t = find_tag_start(help_sec, help_sec_end, "DevMouseM", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_dev_mouse_m_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_dev_mouse_m_y);
        }
        if ((t = find_tag_start(help_sec, help_sec_end, "DontShowCheckbox", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_checkbox_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_checkbox_y);
        }
        if ((t = find_tag_start(help_sec, help_sec_end, "DoneBtn", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_done_btn_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_done_btn_y);
            parse_xml_attr(t, tend, "w", &g_layout.help_done_btn_w);
            parse_xml_attr(t, tend, "h", &g_layout.help_done_btn_h);
        }
    }

    /* Parse Universal Dialogs */
    const char *dlg_sec = strstr(buf, "<Dialogs");
    const char *dlg_sec_end = dlg_sec ? strstr(dlg_sec, "</Dialogs>") : NULL;
    if (dlg_sec && dlg_sec_end) {
        if ((t = find_tag_start(dlg_sec, dlg_sec_end, "Dialog", &tend)) != NULL) {
            parse_xml_attr(t, tend, "minTop", &g_layout.dialog_min_top);
            parse_xml_attr_align(t, tend, "align", &g_layout.dialog_align);
        }
    }

    /* Parse DevTester HelpScreen & Cheats */
    const char *dev_help_sec = strstr(buf, "<DevHelpScreen");
    const char *dev_help_sec_end = dev_help_sec ? strstr(dev_help_sec, "</DevHelpScreen>") : NULL;
    if (dev_help_sec && dev_help_sec_end) {
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "HeaderTitle", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.dev_help_title_x);
            parse_xml_attr(t, tend, "y", &g_layout.dev_help_title_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_help_title_align);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "HeaderSubtitle", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.dev_help_subtitle_x);
            parse_xml_attr(t, tend, "y", &g_layout.dev_help_subtitle_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_help_subtitle_align);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "Columns", &tend)) != NULL) {
            parse_xml_attr(t, tend, "col1X", &g_layout.dev_help_col1_x);
            parse_xml_attr(t, tend, "col2X", &g_layout.dev_help_col2_x);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "AdvHeader", &tend)) != NULL) {
            parse_xml_attr(t, tend, "y", &g_layout.dev_help_adv_header_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_help_adv_header_align);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "Temple5Preview", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.help_dev_temple5_x);
            parse_xml_attr(t, tend, "y", &g_layout.help_dev_temple5_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_help_temple5_align);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "AdvBullets", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.dev_help_adv_text_x);
            parse_xml_attr(t, tend, "y", &g_layout.dev_help_adv_text_y);
            parse_xml_attr(t, tend, "spacing", &g_layout.dev_help_adv_text_spacing);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_help_adv_text_align);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "GauntHeader", &tend)) != NULL) {
            parse_xml_attr(t, tend, "y", &g_layout.dev_help_gaunt_header_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_help_gaunt_header_align);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "GauntBullets", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.dev_help_gaunt_text_x);
            parse_xml_attr(t, tend, "y", &g_layout.dev_help_gaunt_text_y);
            parse_xml_attr(t, tend, "spacing", &g_layout.dev_help_gaunt_text_spacing);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_help_gaunt_text_align);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "CheatHeader", &tend)) != NULL) {
            parse_xml_attr(t, tend, "y", &g_layout.dev_help_cheat_header_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_help_cheat_header_align);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "CheatBullets", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.dev_help_cheat_text_x);
            parse_xml_attr(t, tend, "y", &g_layout.dev_help_cheat_text_y);
            parse_xml_attr(t, tend, "spacing", &g_layout.dev_help_cheat_text_spacing);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_help_cheat_text_align);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "DemoBalls", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.dev_help_demo_balls_x);
            parse_xml_attr(t, tend, "y", &g_layout.dev_help_demo_balls_y);
            parse_xml_attr(t, tend, "spacing", &g_layout.dev_help_demo_balls_spacing);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_help_demo_balls_align);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "DemoMouse", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.dev_help_demo_mouse_x);
            parse_xml_attr(t, tend, "y", &g_layout.dev_help_demo_mouse_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_help_demo_mouse_align);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "DemoClick", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.dev_help_demo_click_x);
            parse_xml_attr(t, tend, "y", &g_layout.dev_help_demo_click_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_help_demo_click_align);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "DemoClear", &tend)) != NULL) {
            parse_xml_attr(t, tend, "x", &g_layout.dev_help_demo_clear_x);
            parse_xml_attr(t, tend, "y", &g_layout.dev_help_demo_clear_y);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_help_demo_clear_align);
        }
        if ((t = find_tag_start(dev_help_sec, dev_help_sec_end, "DevDialog", &tend)) != NULL) {
            parse_xml_attr(t, tend, "width", &g_layout.dev_dialog_width);
            parse_xml_attr(t, tend, "minTop", &g_layout.dev_dialog_min_top);
            parse_xml_attr_align(t, tend, "align", &g_layout.dev_dialog_align);
        }
    }

    /* Parse In-Game Frog Shooter Components */
    const char *frog_sec = strstr(buf, "<FrogShooter");
    const char *frog_sec_end = frog_sec ? strstr(frog_sec, "</FrogShooter>") : NULL;
    if (frog_sec && frog_sec_end) {
        g_layout.has_frog_shooter = true;
        const char *t, *tend;
        if ((t = find_tag_start(frog_sec, frog_sec_end, "Eyes", &tend)) != NULL) {
            parse_xml_attr(t, tend, "offsetX", &g_layout.frog_eyes_offset_x);
            parse_xml_attr(t, tend, "offsetY", &g_layout.frog_eyes_offset_y);
            parse_xml_attr(t, tend, "rotCenterX", &g_layout.frog_eyes_rot_x);
            parse_xml_attr(t, tend, "rotCenterY", &g_layout.frog_eyes_rot_y);
        }
        if ((t = find_tag_start(frog_sec, frog_sec_end, "Tongue", &tend)) != NULL) {
            parse_xml_attr(t, tend, "offsetX", &g_layout.frog_tongue_offset_x);
            parse_xml_attr(t, tend, "offsetY", &g_layout.frog_tongue_offset_y);
            parse_xml_attr(t, tend, "rotCenterX", &g_layout.frog_tongue_rot_x);
            parse_xml_attr(t, tend, "rotCenterY", &g_layout.frog_tongue_rot_y);
            parse_xml_attr(t, tend, "restLen", &g_layout.frog_tongue_rest_len);
        }
        if ((t = find_tag_start(frog_sec, frog_sec_end, "NextBall", &tend)) != NULL) {
            parse_xml_attr(t, tend, "offsetX", &g_layout.frog_next_ball_offset_x);
            parse_xml_attr(t, tend, "offsetY", &g_layout.frog_next_ball_offset_y);
            parse_xml_attr(t, tend, "rotCenterX", &g_layout.frog_next_ball_rot_x);
            parse_xml_attr(t, tend, "rotCenterY", &g_layout.frog_next_ball_rot_y);
        }
        if ((t = find_tag_start(frog_sec, frog_sec_end, "MouthBall", &tend)) != NULL) {
            parse_xml_attr(t, tend, "offsetX", &g_layout.frog_mouth_ball_offset_x);
            parse_xml_attr(t, tend, "offsetY", &g_layout.frog_mouth_ball_offset_y);
        }
        if ((t = find_tag_start(frog_sec, frog_sec_end, "BodyBottom", &tend)) != NULL) {
            parse_xml_attr(t, tend, "offsetX", &g_layout.frog_body_bottom_offset_x);
            parse_xml_attr(t, tend, "offsetY", &g_layout.frog_body_bottom_offset_y);
            parse_xml_attr(t, tend, "rotCenterX", &g_layout.frog_body_bottom_rot_x);
            parse_xml_attr(t, tend, "rotCenterY", &g_layout.frog_body_bottom_rot_y);
        }
        if ((t = find_tag_start(frog_sec, frog_sec_end, "BodyTop", &tend)) != NULL) {
            parse_xml_attr(t, tend, "offsetX", &g_layout.frog_body_top_offset_x);
            parse_xml_attr(t, tend, "offsetY", &g_layout.frog_body_top_offset_y);
            parse_xml_attr(t, tend, "rotCenterX", &g_layout.frog_body_top_rot_x);
            parse_xml_attr(t, tend, "rotCenterY", &g_layout.frog_body_top_rot_y);
        }
    }

    {
        char hidden_buf[512];
        size_t pos = 0;
        int hidden_cnt = 0;
        const struct { const char *name; int vis; } vis_items[] = {
            { "MMSky", g_layout.mm_sky_visible },
            { "MainMenu.AdventureBtn", g_layout.mm_btn1_visible },
            { "MainMenu.GauntletBtn", g_layout.mm_btn2_visible },
            { "MainMenu.OptionsBtn", g_layout.mm_btn3_visible },
            { "MainMenu.MoreGamesBtn", g_layout.mm_btn4_visible },
            { "MainMenu.QuitBtn", g_layout.mm_btn5_visible },
            { "MainMenu.WelcomeText", g_layout.mm_welcome_visible },
            { "MainMenu.UserSwitchText", g_layout.mm_user_switch_visible },
            { "MainMenu.FrogEyes", g_layout.mm_eyes_visible },
            { "MainMenu.Hat", g_layout.mm_hat_visible },
            { "MainMenu.Sun", g_layout.mm_sun_visible },
            { "MainMenu.MMSun", g_layout.mm_sun_face_visible },
            { "AdvBack", g_layout.adv_back_visible },
            { "Temple1", g_layout.adv_temple1_visible },
            { "Temple2", g_layout.adv_temple2_visible },
            { "Temple2V", g_layout.adv_temple2v_visible },
            { "Temple3", g_layout.adv_temple3_visible },
            { "Temple3V", g_layout.adv_temple3v_visible },
            { "Temple4", g_layout.adv_temple4_visible },
            { "Middle", g_layout.adv_middle_visible },
            { "Adv.MainMenu", g_layout.adv_btn_mainmenu_visible },
            { "Adv.Play", g_layout.adv_btn_play_visible },
            { "Adv.HsTitle", g_layout.adv_hs_title_visible },
            { "Adv.HsScores", g_layout.adv_hs_scores_visible },
            { "Adv.HsNames", g_layout.adv_hs_names_visible },
            { "Gaunt.Practice", g_layout.gaunt_btn_practice_visible },
            { "Gaunt.Survival", g_layout.gaunt_btn_survival_visible },
            { "Gaunt.Back", g_layout.gaunt_btn_back_visible },
            { "Gaunt.MainMenu", g_layout.gaunt_btn_mainmenu_visible },
            { "Gaunt.Next", g_layout.gaunt_btn_next_visible },
            { "Gaunt.Play", g_layout.gaunt_btn_play_visible },
            { "Gaunt.Title", g_layout.gaunt_title_visible },
            { "Gaunt.HsTitle", g_layout.gaunt_hs_title_visible },
            { "Gaunt.HsScores", g_layout.gaunt_hs_scores_visible },
            { "Gaunt.HsNames", g_layout.gaunt_hs_names_visible },
            { "MoreGames.Thumb0", g_layout.mg_t0_visible },
            { "MoreGames.Thumb1", g_layout.mg_t1_visible },
            { "MoreGames.Thumb2", g_layout.mg_t2_visible },
            { "MoreGames.Thumb3", g_layout.mg_t3_visible },
            { "MoreGames.BackBtn", g_layout.mg_btn_back_visible }
        };
        hidden_buf[0] = '\0';
        for (size_t i = 0; i < sizeof(vis_items) / sizeof(vis_items[0]); i++) {
            if (!vis_items[i].vis) {
                int n = snprintf(hidden_buf + pos, sizeof(hidden_buf) - pos, "%s%s",
                                 hidden_cnt > 0 ? ", " : "", vis_items[i].name);
                if (n > 0 && pos + (size_t)n < sizeof(hidden_buf)) pos += (size_t)n;
                hidden_cnt++;
            }
        }
        if (hidden_cnt > 0) {
            LogF("[ZRES_VIS] Hidden elements (%d): %s", hidden_cnt, hidden_buf);
        }
    }

    free(buf);
    LogF("[ZRES] Successfully loaded and applied custom layout from properties/layout.xml.");
}

const ZRH_LayoutConfig* __cdecl ZRH_GetLayout(void) {
    return &g_layout;
}
