#include "zc_asset_patcher.h"
#include "zc_resource.h"
#include "zc_image_scaler.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

static bool create_dir_if_missing(const char *path) {
    char tmp[MAX_PATH];
    strncpy(tmp, path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '\\' || *p == '/') {
            char c = *p;
            *p = '\0';
            CreateDirectoryA(tmp, NULL);
            *p = c;
        }
    }
    CreateDirectoryA(tmp, NULL);
    return (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES);
}

static bool get_gif_dimensions(const char *filepath, int *out_w, int *out_h) {
    if (!filepath) return false;
    FILE *f = fopen(filepath, "rb");
    if (!f) return false;
    unsigned char buf[10];
    if (fread(buf, 1, 10, f) == 10 && memcmp(buf, "GIF", 3) == 0) {
        if (out_w) *out_w = buf[6] | (buf[7] << 8);
        if (out_h) *out_h = buf[8] | (buf[9] << 8);
        fclose(f);
        return true;
    }
    fclose(f);
    return false;
}

static int detect_dynamic_ball_rows(const char *img_dir, const char *ball_path, const char *alphagrid_name, int fallback_rows) {
    if (!img_dir || !ball_path) return fallback_rows;
    char ball_file[MAX_PATH], alpha_file[MAX_PATH];
    snprintf(ball_file, sizeof(ball_file), "%s\\%s.gif", img_dir, ball_path);
    snprintf(alpha_file, sizeof(alpha_file), "%s\\%s.gif", img_dir, alphagrid_name ? alphagrid_name : "_ballalpha");

    int bw = 0, bh = 0, aw = 0, ah = 0;
    if (!get_gif_dimensions(ball_file, &bw, &bh) || bw <= 0 || bh <= 0) {
        return fallback_rows;
    }

    int frame_h = bw;
    if (alphagrid_name && get_gif_dimensions(alpha_file, &aw, &ah) && ah > 0) {
        frame_h = ah;
    }

    if (frame_h > 0 && bh >= frame_h) {
        return bh / frame_h;
    }
    return fallback_rows;
}

/* Append formatted text into a bounded buffer. */
static void append_xml_fmt(char *buf, size_t cap, size_t *pos, const char *fmt, ...) {
    if (!buf || !pos || *pos >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *pos, cap - *pos, fmt, ap);
    va_end(ap);
    if (n > 0) {
        size_t adv = (size_t)n;
        if (*pos + adv >= cap) *pos = cap - 1;
        else *pos += adv;
    }
}

bool zc_asset_patch_xml_and_media(
    const char *target_zuma_dir,
    bool is_lite,
    bool official_spheres,
    const bool *comp_checked,
    bool full_game_mode,
    bool allow_customres,
    int target_w,
    int target_h,
    zc_log_fn logger
) {
    if (!target_zuma_dir) return false;

    char prop_dir[MAX_PATH];
    char img_dir[MAX_PATH];
    snprintf(prop_dir, sizeof(prop_dir), "%s\\properties", target_zuma_dir);
    snprintf(img_dir, sizeof(img_dir), "%s\\images", target_zuma_dir);
    create_dir_if_missing(prop_dir);
    create_dir_if_missing(img_dir);

    bool legacy_alg_patch_only = (!full_game_mode && !official_spheres);
    if (legacy_alg_patch_only) {
        allow_customres = false;
    }

    /* 1. Extract remaining embedded media, balls, and layout.xml */
    zc_resource_extract_assets(target_zuma_dir, is_lite, official_spheres || full_game_mode, comp_checked, logger);

    /* 2. Procedurally synthesize PopCap-derived media & derived visual assets (skipped in Legacy Algorithmic Patch-Only) */
    if (!legacy_alg_patch_only) {
        zc_generate_procedural_retail_assets(target_zuma_dir, comp_checked, logger);
        zc_generate_dialog_button_locked(target_zuma_dir, logger);
        zc_generate_advtemple5_tut(target_zuma_dir, logger);
        zc_generate_badotz_extra(target_zuma_dir, logger);
        zc_generate_powerups(target_zuma_dir, comp_checked, logger);
    } else if (logger) {
        logger("  [INFO] Patch-Only Legacy Algorithmic Mode: skipping synthetic image generation (pure RAM synthesis active).");
    }

    /* If resources_extra is not checked, skip generating it */
    if (comp_checked && !comp_checked[13 /* ZC_COMP_PROP_EXTRA_RES */]) {
        return true;
    }

    /* 3. Inspect vanilla properties\resources.xml read-only solely for WHITE_BALL alphagrid/rows defaults */
    char white_alpha[64] = "_ballalpha";
    int white_rows = 50;
    char res_xml_path[MAX_PATH];
    snprintf(res_xml_path, sizeof(res_xml_path), "%s\\resources.xml", prop_dir);
    FILE *f_in = fopen(res_xml_path, "rb");
    if (!f_in) {
        if (logger) logger("  [ERROR] properties\\resources.xml not found!");
        return false;
    }
    fseek(f_in, 0, SEEK_END);
    long xml_sz = ftell(f_in);
    fseek(f_in, 0, SEEK_SET);
    if (xml_sz > 0 && xml_sz < 4 * 1024 * 1024) {
        char *base_xml = (char *)malloc((size_t)xml_sz + 1);
        if (base_xml) {
            size_t rd = fread(base_xml, 1, (size_t)xml_sz, f_in);
            base_xml[rd] = '\0';
            char *p_white = strstr(base_xml, "<Image id=\"WHITE_BALL\"");
            if (p_white) {
                char *p_end = strstr(p_white, "/>");
                char tag_buf[512];
                size_t tag_sz = p_end ? (size_t)(p_end - p_white + 2) : 128;
                if (tag_sz >= sizeof(tag_buf)) tag_sz = sizeof(tag_buf) - 1;
                memcpy(tag_buf, p_white, tag_sz);
                tag_buf[tag_sz] = '\0';
                char *pa = strstr(tag_buf, "alphagrid=");
                if (pa) {
                    if (pa[10] == '"') sscanf(pa + 11, "%63[^\"]", white_alpha);
                    else sscanf(pa + 10, "%63s", white_alpha);
                }
                char *pr = strstr(tag_buf, "rows=");
                if (pr) {
                    white_rows = atoi(pr[5] == '"' ? pr + 6 : pr + 5);
                    if (white_rows <= 0) white_rows = 50;
                }
            }
            free(base_xml);
        }
    }
    fclose(f_in);

    /* 4. Emit clean delta-only properties\resources_extra.xml (merged atop vanilla resources.xml at runtime) */
    bool inc_dlg_locked = (!comp_checked || comp_checked[48]);
    bool inc_temple5    = (!comp_checked || comp_checked[46]);
    bool inc_door5      = (!comp_checked || comp_checked[45]);
    bool inc_tut5       = (!comp_checked || comp_checked[47]);
    bool inc_help_back  = (!comp_checked || comp_checked[49]);
    bool inc_help_front = (!comp_checked || comp_checked[50]);
    bool inc_tut_m      = (!comp_checked || comp_checked[51]);
    bool inc_mm_comp    = (full_game_mode && zc_fullgame_is_overridden_customres("mmbutton"));
    bool inc_extracolor = (!comp_checked || comp_checked[1]);
    bool inc_powerups   = (inc_extracolor && (!comp_checked || comp_checked[44]));

    char *out_xml = (char *)malloc(16384);
    if (!out_xml) return false;
    out_xml[0] = '\0';
    size_t pos = 0;

    append_xml_fmt(out_xml, 16384, &pos,
        "<?xml version=\"1.0\"?>\r\n"
        "<!-- ZuCompleluxe delta-only extra manifest (merged atop vanilla properties\\resources.xml at runtime) -->\r\n"
        "<ResourceManifest>\r\n");

    if (inc_dlg_locked) {
        append_xml_fmt(out_xml, 16384, &pos,
            "\r\n<Resources id=\"Register\">\r\n"
            "<SetDefaults path=\"images\" idprefix=\"IMAGE_\" />\r\n"
            "<Image id=\"DIALOG_BUTTON_LOCKED\"\t\tpath=\"DialogButtonLocked\" requires=\"zumatestingkit.dll\" />\r\n"
            "</Resources>\r\n");
    }

    if (inc_help_front || inc_help_back || inc_tut_m || inc_tut5) {
        append_xml_fmt(out_xml, 16384, &pos,
            "\r\n<Resources id=\"HelpScreen\">\r\n"
            "<SetDefaults path=\"images\" idprefix=\"IMAGE_\" />\r\n");
        if (inc_help_front)
            append_xml_fmt(out_xml, 16384, &pos,
                "<Image id=\"HELP_FRONT_DEV\"\t\t\t\tpath=\"helpfront_dev\" requires=\"zumatestingkit.dll\" />\r\n");
        if (inc_help_back)
            append_xml_fmt(out_xml, 16384, &pos,
                "<Image id=\"HELP_BACK_DEV\"\t\t\t\tpath=\"helpback_dev\" requires=\"zumatestingkit.dll\" />\r\n");
        if (inc_tut_m)
            append_xml_fmt(out_xml, 16384, &pos,
                "<Image id=\"TUT_MOUSE_M\"\t\t\t\t\tpath=\"tut_mouse_m\" cols=\"2\" requires=\"zumatestingkit.dll\" />\r\n");
        if (inc_tut5)
            append_xml_fmt(out_xml, 16384, &pos,
                "<Image id=\"TUT_TEMPLE5\"\t\t\t\t\tpath=\"advtemple5_tut\" requires=\"zumatestingkit.dll\" />\r\n");
        append_xml_fmt(out_xml, 16384, &pos, "</Resources>\r\n");
    }

    if (inc_mm_comp) {
        append_xml_fmt(out_xml, 16384, &pos,
            "\r\n<Resources id=\"MainMenu\">\r\n"
            "<SetDefaults path=\"images\" idprefix=\"IMAGE_\" />\r\n"
            "<Image id=\"MM_BUTTON\"\t\t\t\t\tpath=\"mmbutton\" cols=\"7\" requires=\"zumareshandler.dll\" />\r\n"
            "<Image id=\"MM_BUTTON_TRIGGER\"\t\t\tpath=\"mmbutton_trigger\" cols=\"3\" requires=\"zumareshandler.dll\" />\r\n"
            "</Resources>\r\n");
    }

    if (inc_temple5 || inc_door5) {
        append_xml_fmt(out_xml, 16384, &pos,
            "\r\n<Resources id=\"AdventureScreen\">\r\n"
            "<SetDefaults path=\"images\" idprefix=\"IMAGE_\" />\r\n");
        if (inc_temple5)
            append_xml_fmt(out_xml, 16384, &pos,
                "<Image id=\"ADVTEMPLE5\"\t\t\t\t\tpath=\"advtemple5\" alphaimage=\"_advtemple5\" requires=\"zumatestingkit.dll\" />\r\n");
        if (inc_door5)
            append_xml_fmt(out_xml, 16384, &pos,
                "<Image id=\"ADVDOOR5\"\t\t\t\t\tpath=\"advdoor5\" cols=\"3\" requires=\"zumatestingkit.dll\" />\r\n");
        append_xml_fmt(out_xml, 16384, &pos, "</Resources>\r\n");
    }

    if (inc_extracolor) {
        int rows_orange = detect_dynamic_ball_rows(img_dir, "baBallOrange", white_alpha, white_rows);
        int rows_navy   = detect_dynamic_ball_rows(img_dir, "baBallNavy",   white_alpha, white_rows);
        int rows_cyan   = detect_dynamic_ball_rows(img_dir, "baBallCyan",   white_alpha, white_rows);
        int rows_black  = detect_dynamic_ball_rows(img_dir, "baBallBlack",  white_alpha, white_rows);
        int rows_cream  = detect_dynamic_ball_rows(img_dir, "baBallCream",  white_alpha, white_rows);
        int rows_brown  = detect_dynamic_ball_rows(img_dir, "baBallBrown",  white_alpha, white_rows);

        append_xml_fmt(out_xml, 16384, &pos,
            "\r\n<Resources id=\"LoadingThread\" requires=\"zumaextracolor.dll\">\r\n"
            "<SetDefaults path=\"images\" idprefix=\"IMAGE_\" />\r\n"
            "<Image id=\"ORANGE_BALL\"\t\t\t\t\tpath=\"baBallOrange\" alphagrid=\"%s\" rows=\"%d\" />\r\n"
            "<Image id=\"NAVY_BALL\"\t\t\t\t\tpath=\"baBallNavy\" alphagrid=\"%s\" rows=\"%d\" />\r\n"
            "<Image id=\"CYAN_BALL\"\t\t\t\t\tpath=\"baBallCyan\" alphagrid=\"%s\" rows=\"%d\" />\r\n"
            "<Image id=\"BLACK_BALL\"\t\t\t\t\tpath=\"baBallBlack\" alphagrid=\"%s\" rows=\"%d\" />\r\n"
            "<Image id=\"CREAM_BALL\"\t\t\t\t\tpath=\"baBallCream\" alphagrid=\"%s\" rows=\"%d\" />\r\n"
            "<Image id=\"BROWN_BALL\"\t\t\t\t\tpath=\"baBallBrown\" alphagrid=\"%s\" rows=\"%d\" alias=\"BALL_END\" />\r\n"
            "<Image id=\"NEXT_BALL\"\t\t\t\t\tpath=\"baDotz_extra\" cols=\"12\" />\r\n",
            white_alpha, rows_orange,
            white_alpha, rows_navy,
            white_alpha, rows_cyan,
            white_alpha, rows_black,
            white_alpha, rows_cream,
            white_alpha, rows_brown);

        if (inc_powerups) {
            append_xml_fmt(out_xml, 16384, &pos,
                "\r\n"
                "<Image id=\"ORANGE_ACCURACY\"\t\t\t\tpath=\"baAccuracyOrange\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"NAVY_ACCURACY\"\t\t\t\tpath=\"baAccuracyNavy\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"CYAN_ACCURACY\"\t\t\t\tpath=\"baAccuracyCyan\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"BLACK_ACCURACY\"\t\t\t\tpath=\"baAccuracyBlack\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"CREAM_ACCURACY\"\t\t\t\tpath=\"baAccuracyCream\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"BROWN_ACCURACY\"\t\t\t\tpath=\"baAccuracyBrown\" alphaimage=\"_ballalpha\" />\r\n"
                "\r\n"
                "<Image id=\"ORANGE_BACKWARDS\"\t\t\t\tpath=\"baBackwardsOrange\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"NAVY_BACKWARDS\"\t\t\t\tpath=\"baBackwardsNavy\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"CYAN_BACKWARDS\"\t\t\t\tpath=\"baBackwardsCyan\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"BLACK_BACKWARDS\"\t\t\t\tpath=\"baBackwardsBlack\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"CREAM_BACKWARDS\"\t\t\t\tpath=\"baBackwardsCream\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"BROWN_BACKWARDS\"\t\t\t\tpath=\"baBackwardsBrown\" alphaimage=\"_ballalpha\" />\r\n"
                "\r\n"
                "<Image id=\"ORANGE_SLOW\"\t\t\t\t\tpath=\"baSlowOrange\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"NAVY_SLOW\"\t\t\t\t\tpath=\"baSlowNavy\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"CYAN_SLOW\"\t\t\t\t\tpath=\"baSlowCyan\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"BLACK_SLOW\"\t\t\t\t\tpath=\"baSlowBlack\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"CREAM_SLOW\"\t\t\t\t\tpath=\"baSlowCream\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"BROWN_SLOW\"\t\t\t\t\tpath=\"baSlowBrown\" alphaimage=\"_ballalpha\" />\r\n"
                "\r\n"
                "<Image id=\"ORANGE_BOMB\"\t\t\t\t\tpath=\"baBombOrange\" alphaimage=\"_baBomb\" />\r\n"
                "<Image id=\"NAVY_BOMB\"\t\t\t\t\tpath=\"baBombNavy\" alphaimage=\"_baBomb\" />\r\n"
                "<Image id=\"CYAN_BOMB\"\t\t\t\t\tpath=\"baBombCyan\" alphaimage=\"_baBomb\" />\r\n"
                "<Image id=\"BLACK_BOMB\"\t\t\t\t\tpath=\"baBombBlack\" alphaimage=\"_baBomb\" />\r\n"
                "<Image id=\"CREAM_BOMB\"\t\t\t\t\tpath=\"baBombCream\" alphaimage=\"_baBomb\" />\r\n"
                "<Image id=\"BROWN_BOMB\"\t\t\t\t\tpath=\"baBombBrown\" alphaimage=\"_baBomb\" />\r\n"
                "\r\n"
                "<Image id=\"ORANGE_LIGHT\"\t\t\t\tpath=\"baLightOrange\" alphaimage=\"_baLight\" />\r\n"
                "<Image id=\"NAVY_LIGHT\"\t\t\t\t\tpath=\"baLightNavy\" alphaimage=\"_baLight\" />\r\n"
                "<Image id=\"CYAN_LIGHT\"\t\t\t\t\tpath=\"baLightCyan\" alphaimage=\"_baLight\" />\r\n"
                "<Image id=\"BLACK_LIGHT\"\t\t\t\t\tpath=\"baLightBlack\" alphaimage=\"_baLight\" />\r\n"
                "<Image id=\"CREAM_LIGHT\"\t\t\t\t\tpath=\"baLightCream\" alphaimage=\"_baLight\" />\r\n"
                "<Image id=\"BROWN_LIGHT\"\t\t\t\t\tpath=\"baLightBrown\" alphaimage=\"_baLight\" />\r\n");
        }
        append_xml_fmt(out_xml, 16384, &pos, "</Resources>\r\n");
    }

    append_xml_fmt(out_xml, 16384, &pos, "\r\n</ResourceManifest>\r\n");

    /* 5. Write delta-only properties/resources_extra.xml */
    char extra_xml_path[MAX_PATH];
    snprintf(extra_xml_path, sizeof(extra_xml_path), "%s\\resources_extra.xml", prop_dir);
    FILE *f_out = fopen(extra_xml_path, "wb");
    if (f_out) {
        fwrite(out_xml, 1, pos, f_out);
        fclose(f_out);
        if (logger) {
            char log_buf[256];
            snprintf(log_buf, sizeof(log_buf), "  [OK] Generated delta-only properties\\resources_extra.xml (%s)",
                     is_lite ? "Lite Edition: optional extra/override entries" : "Full Edition: optional extra/override entries");
            logger(log_buf);
        }
    }
    free(out_xml);

    return true;
}

bool zc_asset_patch_custom_resolution(
    const char *target_zuma_dir,
    int width,
    int height,
    const bool *comp_checked,
    bool full_game_mode,
    zc_log_fn logger
) {
    if (!target_zuma_dir) return false;
    if (width == 640 && height == 480) {
        if (logger) logger("  [INFO] Target is 640x480 vanilla default. Custom resolution assets omitted.");
        return true;
    }

    char custom_dir[MAX_PATH];
    snprintf(custom_dir, sizeof(custom_dir), "%s\\imagescustomres", target_zuma_dir);
    create_dir_if_missing(custom_dir);

    char log_buf[256];
    snprintf(log_buf, sizeof(log_buf), "  [*] Generating high-resolution viewport assets for %dx%d...", width, height);
    if (logger) logger(log_buf);

    /* 1. Procedurally assemble seamless widescreen menubar (unless overridden by Full-Game imagescustomres/) */
    if ((!comp_checked || comp_checked[109 /* menubar.jpg & _menubar.gif */]) &&
        !(full_game_mode && zc_fullgame_is_overridden_customres("menubar"))) {
        zc_generate_custom_menubar(target_zuma_dir, width, height, logger);
    }

    /* 2. Procedurally scale all UI buttons, frames, and backgrounds */
    bool any_customres = false;
    if (!comp_checked) {
        any_customres = true;
    } else {
        for (int i = 54; i <= 123; ++i) {
            if (comp_checked[i]) {
                any_customres = true;
                break;
            }
        }
    }
    if (any_customres) {
        zc_generate_scaled_ui_assets(target_zuma_dir, width, height, full_game_mode, logger);
    }

    return true;
}

/* ========================================================================= */
/* Dynamic Patcher Layout.xml Extraction & Populated Generation             */
/* ========================================================================= */

static const unsigned char *zc_find_pat(const unsigned char *data, size_t data_len, const char *pat_str) {
    unsigned char pat[128];
    char mask[128];
    size_t pat_len = 0;
    const char *p = pat_str;
    while (*p && pat_len < sizeof(pat)) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (*p == '?') {
            pat[pat_len] = 0;
            mask[pat_len] = '?';
            while (*p == '?') p++;
        } else {
            char hex[3] = {p[0], p[1], 0};
            pat[pat_len] = (unsigned char)strtoul(hex, NULL, 16);
            mask[pat_len] = 'x';
            p += 2;
        }
        pat_len++;
    }
    if (pat_len == 0 || data_len < pat_len) return NULL;
    for (size_t i = 0; i <= data_len - pat_len; ++i) {
        bool match = true;
        for (size_t j = 0; j < pat_len; ++j) {
            if (mask[j] == 'x' && data[i + j] != pat[j]) {
                match = false;
                break;
            }
        }
        if (match) return data + i;
    }
    return NULL;
}

struct ZC_EngineCoords {
    int adv_temple1_x, adv_temple1_y;
    int adv_temple2_x, adv_temple2_y;
    int adv_temple3_x, adv_temple3_y;
    int adv_temple4_x, adv_temple4_y;
    int adv_temple5_x, adv_temple5_y;
    int adv_middle_x, adv_middle_y;
    int adv_btn_mm_x, adv_btn_mm_y;
    int adv_btn_play_x, adv_btn_play_y;
    int gaunt_btn_back_x, gaunt_btn_back_y;
    int gaunt_btn_play_x, gaunt_btn_play_y;
    int gaunt_btn_next_x, gaunt_btn_next_y;
    int gaunt_btn_mm_x, gaunt_btn_mm_y;
    int gaunt_btn_surv_x, gaunt_btn_surv_y;
    int gaunt_btn_prac_x, gaunt_btn_prac_y;
    int gaunt_doors[4][2];
    int help_done_x, help_done_w, help_cb_x;
    int mg_back_x, mg_back_y;
    int mm_btn1_x, mm_btn1_y;
    int mm_btn2_x, mm_btn2_y;
    int mm_btn3_x, mm_btn3_y;
    int mm_btn4_x, mm_btn4_y;
    int mm_btn5_x, mm_btn5_y;
    int mm_hat_x, mm_hat_y;
    int mm_eyes_x, mm_eyes_y;
    int frog_eyes_offset_x, frog_eyes_offset_y, frog_eyes_rot_x, frog_eyes_rot_y;
    int frog_tongue_offset_x, frog_tongue_offset_y, frog_tongue_rot_x, frog_tongue_rot_y, frog_tongue_rest_len;
    int frog_next_ball_offset_x, frog_next_ball_offset_y, frog_next_ball_rot_x, frog_next_ball_rot_y;
    int frog_mouth_ball_offset_x, frog_mouth_ball_offset_y;
    int frog_body_bottom_offset_x, frog_body_bottom_offset_y, frog_body_bottom_rot_x, frog_body_bottom_rot_y;
    int frog_body_top_offset_x, frog_body_top_offset_y, frog_body_top_rot_x, frog_body_top_rot_y;
};

struct ZC_AdvDoorBase {
    int id;
    int doorX, doorY, frogX, frogY;
};

static const struct ZC_AdvDoorBase s_zc_adv_doors[13] = {
    {0, 226, 300, 256, 361},
    {1, 296, 270, 327, 364},
    {2, 366, 300, 398, 360},
    {3, 0,   164, 56,  218},
    {4, 69,  159, 116, 201},
    {5, 120, 155, 167, 188},
    {6, 452, 154, 462, 188},
    {7, 509, 154, 521, 192},
    {8, 568, 154, 584, 196},
    {9, 220, 35,  248, 86},
    {10, 291, 35, 324, 86},
    {11, 369, 35, 408, 85},
    {12, 291, 176, 323, 201}
};

struct ZC_GauntDoorBase {
    int id;
    int x, y;
};

static const struct ZC_GauntDoorBase s_zc_gaunt_doors[4] = {
    {0, 209, 179},
    {1, 232, 129},
    {2, 249, 82},
    {3, 265, 28}
};

bool zc_generate_populated_layout_xml(
    const char *target_zuma_dir,
    int target_w,
    int target_h,
    zc_log_fn logger
) {
    if (!target_zuma_dir) return false;

    // Detect target resolution if unspecified
    if (target_w <= 0 || target_h <= 0) {
        target_w = 640;
        target_h = 480;
        char exe_chk[MAX_PATH];
        snprintf(exe_chk, sizeof(exe_chk), "%s\\Zuma.exe", target_zuma_dir);
        FILE *f_res = fopen(exe_chk, "rb");
        if (f_res) {
            fseek(f_res, 0, SEEK_END);
            long sz_res = ftell(f_res);
            fseek(f_res, 0, SEEK_SET);
            if (sz_res > 0x1000) {
                unsigned char *res_buf = (unsigned char *)malloc(sz_res);
                if (res_buf) {
                    if (fread(res_buf, 1, sz_res, f_res) == (size_t)sz_res) {
                        for (long i = 0; i <= sz_res - 40; ++i) {
                            if (memcmp(res_buf + i, ".zres\0\0\0", 8) == 0) {
                                DWORD raw_ptr = *(DWORD *)(res_buf + i + 20);
                                if (raw_ptr > 0 && raw_ptr + 0x50 <= (DWORD)sz_res) {
                                    DWORD magic = *(DWORD *)(res_buf + raw_ptr);
                                    if (magic == 0x53455A52) { // 'RZES'
                                        int w = *(int *)(res_buf + raw_ptr + 0x48);
                                        int h = *(int *)(res_buf + raw_ptr + 0x4C);
                                        if (w >= 320 && h >= 240) {
                                            target_w = w;
                                            target_h = h;
                                        }
                                    }
                                }
                                break;
                            }
                        }
                    }
                    free(res_buf);
                }
            }
            fclose(f_res);
        }
        if (target_w == 640 && target_h == 480) {
            char custom_test[MAX_PATH];
            snprintf(custom_test, sizeof(custom_test), "%s\\imagescustomres\\mmscreen.jpg", target_zuma_dir);
            if (GetFileAttributesA(custom_test) != INVALID_FILE_ATTRIBUTES) {
                target_w = 1200;
                target_h = 675;
            }
        }
    }

    target_w = target_w < 320 ? 320 : target_w;
    target_h = target_h < 240 ? 240 : target_h;
    double scale_w = (double)target_w / 640.0;
    double scale_h = (double)target_h / 480.0;
    double scale = scale_w < scale_h ? scale_w : scale_h;

    // Default canonical engine coordinates
    struct ZC_EngineCoords coords;
    coords.adv_temple1_x = 0;   coords.adv_temple1_y = 188;
    coords.adv_temple2_x = 0;   coords.adv_temple2_y = 112;
    coords.adv_temple3_x = 395; coords.adv_temple3_y = 125;
    coords.adv_temple4_x = 174; coords.adv_temple4_y = 1;
    coords.adv_temple5_x = 126; coords.adv_temple5_y = 148;
    coords.adv_middle_x  = 0;   coords.adv_middle_y  = 72;
    coords.adv_btn_mm_x  = 0;   coords.adv_btn_mm_y  = 438;
    coords.adv_btn_play_x= 542; coords.adv_btn_play_y= 441;
    coords.gaunt_btn_back_x= 177; coords.gaunt_btn_back_y= 444;
    coords.gaunt_btn_play_x= 277; coords.gaunt_btn_play_y= 444;
    coords.gaunt_btn_next_x= 390; coords.gaunt_btn_next_y= 444;
    coords.gaunt_btn_mm_x  = 10;  coords.gaunt_btn_mm_y  = 422;
    coords.gaunt_btn_surv_x= 506; coords.gaunt_btn_surv_y= 413;
    coords.gaunt_btn_prac_x= 505; coords.gaunt_btn_prac_y= 446;
    for (int i = 0; i < 4; ++i) {
        coords.gaunt_doors[i][0] = s_zc_gaunt_doors[i].x;
        coords.gaunt_doors[i][1] = s_zc_gaunt_doors[i].y;
    }
    coords.help_done_x     = 480; coords.help_done_w     = 150; coords.help_cb_x = 10;
    coords.mg_back_x       = 164; coords.mg_back_y       = 445;
    coords.mm_btn1_x       = 452; coords.mm_btn1_y       = 64;
    coords.mm_btn2_x       = 436; coords.mm_btn2_y       = 153;
    coords.mm_btn3_x       = 418; coords.mm_btn3_y       = 236;
    coords.mm_btn4_x       = 394; coords.mm_btn4_y       = 305;
    coords.mm_btn5_x       = 496; coords.mm_btn5_y       = 315;
    coords.mm_hat_x        = 188; coords.mm_hat_y        = 247;
    coords.mm_eyes_x       = 191; coords.mm_eyes_y       = 331;
    coords.frog_eyes_offset_x = -29; coords.frog_eyes_offset_y = -12;
    coords.frog_eyes_rot_x = 29;     coords.frog_eyes_rot_y = 12;
    coords.frog_tongue_offset_x = -16; coords.frog_tongue_offset_y = -3;
    coords.frog_tongue_rot_x = 16;     coords.frog_tongue_rot_y = 3;
    coords.frog_tongue_rest_len = 37;
    coords.frog_next_ball_offset_x = -7; coords.frog_next_ball_offset_y = -32;
    coords.frog_next_ball_rot_x = 7;     coords.frog_next_ball_rot_y = 32;
    coords.frog_mouth_ball_offset_x = 1; coords.frog_mouth_ball_offset_y = 25;
    coords.frog_body_bottom_offset_x = -54; coords.frog_body_bottom_offset_y = -54;
    coords.frog_body_bottom_rot_x = 54;     coords.frog_body_bottom_rot_y = 54;
    coords.frog_body_top_offset_x = -23;    coords.frog_body_top_offset_y = -42;
    coords.frog_body_top_rot_x = 23;        coords.frog_body_top_rot_y = 42;

    // Scan Zuma.exe or Zuma.exe.bak for engine coordinates
    char exe_path[MAX_PATH];
    snprintf(exe_path, sizeof(exe_path), "%s\\Zuma.exe", target_zuma_dir);
    FILE *f_exe = fopen(exe_path, "rb");
    if (!f_exe) {
        snprintf(exe_path, sizeof(exe_path), "%s\\Zuma.exe.bak", target_zuma_dir);
        f_exe = fopen(exe_path, "rb");
    }
    if (f_exe) {
        fseek(f_exe, 0, SEEK_END);
        long sz = ftell(f_exe);
        fseek(f_exe, 0, SEEK_SET);
        if (sz > 0x1000) {
            unsigned char *buf = (unsigned char *)malloc(sz);
            if (buf) {
                if (fread(buf, 1, sz, f_exe) == (size_t)sz) {
                    const unsigned char *p = zc_find_pat(buf, sz, "55 8B EC A1 ?? ?? ?? ?? 56 57 8B 7D 08 68 ?? ?? ?? ?? 6A ?? 8B F1 50 8B CF E8");
                    if (p) {
                        coords.adv_temple1_y = *(const int32_t *)(p + 14);
                        coords.adv_temple1_x = (signed char)*(p + 19);
                    }
                    p = zc_find_pat(buf, sz, "83 7B 64 03 6A ?? 6A ?? 7D");
                    if (p) {
                        coords.adv_temple2_y = (signed char)*(p + 5);
                        coords.adv_temple2_x = (signed char)*(p + 7);
                    }
                    p = zc_find_pat(buf, sz, "83 7B 64 06 6A ?? 68 ?? ?? ?? ?? 7D");
                    if (p) {
                        coords.adv_temple3_y = (signed char)*(p + 5);
                        coords.adv_temple3_x = *(const int32_t *)(p + 7);
                    }
                    p = zc_find_pat(buf, sz, "83 7E 64 09 0F 8C ?? ?? ?? ?? A1 ?? ?? ?? ?? 8B 7D 08 6A ?? 68 ?? ?? ?? ?? 50 8B CF E8");
                    if (p) {
                        coords.adv_temple4_y = (signed char)*(p + 19);
                        coords.adv_temple4_x = *(const int32_t *)(p + 21);
                    }
                    p = zc_find_pat(buf, sz, "6A 48 6A 00 51 8B CF E8");
                    if (p) {
                        coords.adv_middle_y = (signed char)*(p + 1);
                        coords.adv_middle_x = (signed char)*(p + 3);
                    }
                    p = zc_find_pat(buf, sz, "8D 87 B6 01 00 00 50 53 FF 52 34");
                    if (p) {
                        coords.adv_btn_mm_y   = *(const int32_t *)(p + 2);
                        coords.adv_btn_play_y = *(const int32_t *)(p + 26);
                        coords.adv_btn_play_x = *(const int32_t *)(p + 33);
                    }
                    p = zc_find_pat(buf, sz, "8B 4E 60 8B 41 14 8B 11 50 8B 41 10 50 8D 83");
                    if (p) {
                        coords.gaunt_btn_back_y = *(const int32_t *)(p + 15);
                        coords.gaunt_btn_back_x = *(const int32_t *)(p + 22);
                        coords.gaunt_btn_play_y = *(const int32_t *)(p + 45);
                        coords.gaunt_btn_play_x = *(const int32_t *)(p + 52);
                        coords.gaunt_btn_next_y = *(const int32_t *)(p + 75);
                        coords.gaunt_btn_next_x = *(const int32_t *)(p + 82);
                        coords.gaunt_btn_mm_y   = *(const int32_t *)(p + 105);
                        coords.gaunt_btn_mm_x   = (signed char)*(p + 112);
                        coords.gaunt_btn_surv_y = *(const int32_t *)(p + 132);
                        coords.gaunt_btn_surv_x = *(const int32_t *)(p + 139);
                        coords.gaunt_btn_prac_y = *(const int32_t *)(p + 162);
                        coords.gaunt_btn_prac_x = *(const int32_t *)(p + 169);
                    }
                    p = zc_find_pat(buf, sz, "89 86 90 00 00 00 33 C0 8D 7D 8C C7 85 6C FF FF FF ?? ?? ?? ?? C7 85 70 FF FF FF ?? ?? ?? ?? C7 85 74 FF FF FF ?? ?? ?? ?? C7 85 78 FF FF FF ?? ?? ?? ?? C7 85 7C FF FF FF ?? ?? ?? ?? C7 45 80 ?? ?? ?? ?? C7 45 84 ?? ?? ?? ?? C7 45 88 ?? ?? ?? ??");
                    if (p) {
                        static const int gd_offs[4][2] = { {17, 27}, {37, 47}, {57, 64}, {71, 78} };
                        for (int i = 0; i < 4; ++i) {
                            coords.gaunt_doors[i][0] = *(const int32_t *)(p + gd_offs[i][0]);
                            coords.gaunt_doors[i][1] = *(const int32_t *)(p + gd_offs[i][1]);
                        }
                    }
                    p = zc_find_pat(buf, sz, "8B 4E 74 8B 41 14 8B 11 50 2B F8 68 ?? ?? ?? ?? 83 C7 ?? 57 81 C3 ?? ?? ?? ?? 53 FF 52 34");
                    if (p) {
                        coords.help_done_w = *(const int32_t *)(p + 12);
                        coords.help_done_x = 640 + *(const int32_t *)(p + 22);
                    }
                    p = zc_find_pat(buf, sz, "8B 4E 60 68 DC 00 00 00 03 D8 03 FA 83 C0 ??");
                    if (p) {
                        coords.help_cb_x = (signed char)*(p + 14);
                    }
                    p = zc_find_pat(buf, sz, "81 C7 BD 01 00 00 57 81 C3 A4 00 00 00 53");
                    if (p) {
                        coords.mg_back_y = *(const int32_t *)(p + 2);
                        coords.mg_back_x = *(const int32_t *)(p + 9);
                    }
                    p = zc_find_pat(buf, sz, "6A 40 68 C4 01 00 00");
                    if (p) {
                        coords.mm_btn1_y = p[1];
                        coords.mm_btn1_x = *(const int32_t *)(p + 3);
                    }
                    p = zc_find_pat(buf, sz, "68 99 00 00 00 68 B4 01 00 00");
                    if (p) {
                        coords.mm_btn2_y = *(const int32_t *)(p + 1);
                        coords.mm_btn2_x = *(const int32_t *)(p + 6);
                    }
                    p = zc_find_pat(buf, sz, "68 EC 00 00 00 68 A2 01 00 00");
                    if (p) {
                        coords.mm_btn3_y = *(const int32_t *)(p + 1);
                        coords.mm_btn3_x = *(const int32_t *)(p + 6);
                    }
                    p = zc_find_pat(buf, sz, "68 31 01 00 00 68 8A 01 00 00");
                    if (p) {
                        coords.mm_btn4_y = *(const int32_t *)(p + 1);
                        coords.mm_btn4_x = *(const int32_t *)(p + 6);
                    }
                    p = zc_find_pat(buf, sz, "68 3B 01 00 00 68 F0 01 00 00");
                    if (p) {
                        coords.mm_btn5_y = *(const int32_t *)(p + 1);
                        coords.mm_btn5_x = *(const int32_t *)(p + 6);
                    }
                    p = zc_find_pat(buf, sz, "F7 00 00 00 68 BC 00 00 00 51 8B CE");
                    if (p) {
                        coords.mm_hat_y = *(const int32_t *)p;
                        coords.mm_hat_x = *(const int32_t *)(p + 5);
                    }
                    p = zc_find_pat(buf, sz, "BF 00 00 00 B9 4B");
                    if (p) {
                        coords.mm_eyes_x = *(const int32_t *)p;
                        coords.mm_eyes_y = *(const int32_t *)(p + 5);
                    }
                    p = zc_find_pat(buf, sz, "55 8B EC 83 EC 18 53 56 57 6A 00 8B F1");
                    if (p && (size_t)((p - buf) + 0x200) <= (size_t)sz) {
                        if (p[0x1C] == 0x6A && p[0x1E] == 0x6A &&
                            p[0x29] == 0x83 && p[0x2A] == 0xEB &&
                            p[0x30] == 0x83 && p[0x31] == 0xEF) {
                            int bot_ry = (int)(signed char)p[0x1D];
                            int bot_rx = (int)(signed char)p[0x1F];
                            int bot_oy = -(int)(signed char)p[0x2B];
                            int bot_ox = -(int)(signed char)p[0x32];
                            coords.frog_body_bottom_rot_y = bot_ry;
                            coords.frog_body_bottom_rot_x = bot_rx;
                            coords.frog_body_bottom_offset_y = bot_oy;
                            coords.frog_body_bottom_offset_x = bot_ox;

                            if (p[0x8D] == 0xB8 && p[0x9E] == 0xB8 && p[0xAE] == 0xBA &&
                                p[0xB6] == 0x6A && p[0xC1] == 0x8D && p[0xC2] == 0x47) {
                                int tongue_eax = *(const int32_t *)(p + 0x8E);
                                int tongue_rest = *(const int32_t *)(p + 0x9F);
                                int tongue_edx = *(const int32_t *)(p + 0xAF);
                                coords.frog_tongue_offset_y = bot_oy + tongue_eax;
                                coords.frog_tongue_rest_len = tongue_rest;
                                coords.frog_tongue_rot_y = tongue_edx - tongue_eax;
                                coords.frog_tongue_rot_x = (int)(signed char)p[0xB7];
                                coords.frog_tongue_offset_x = bot_ox + (int)(signed char)p[0xC3];
                            }
                            if (p[0x128] == 0x6A && p[0x12A] == 0x6A &&
                                p[0x132] == 0x8D && p[0x133] == 0x43 &&
                                p[0x13C] == 0x8D && p[0x13D] == 0x57) {
                                coords.frog_next_ball_rot_y = (int)(signed char)p[0x129];
                                coords.frog_next_ball_rot_x = (int)(signed char)p[0x12B];
                                coords.frog_next_ball_offset_y = bot_oy + (int)(signed char)p[0x134];
                                coords.frog_next_ball_offset_x = bot_ox + (int)(signed char)p[0x13E];
                            }
                            if (p[0x16A] == 0x6A && p[0x16C] == 0x6A &&
                                p[0x174] == 0x8D && p[0x175] == 0x43 &&
                                p[0x178] == 0x8D && p[0x179] == 0x4F) {
                                coords.frog_body_top_rot_y = (int)(signed char)p[0x16B];
                                coords.frog_body_top_rot_x = (int)(signed char)p[0x16D];
                                coords.frog_body_top_offset_y = bot_oy + (int)(signed char)p[0x176];
                                coords.frog_body_top_offset_x = bot_ox + (int)(signed char)p[0x17A];
                            }
                            if (p[0x1EA] == 0x6A && p[0x1EC] == 0x6A &&
                                p[0x1F1] == 0x83 && p[0x1F2] == 0xC3 &&
                                p[0x1FB] == 0x83 && p[0x1FC] == 0xC7) {
                                coords.frog_eyes_rot_y = (int)(signed char)p[0x1EB];
                                coords.frog_eyes_rot_x = (int)(signed char)p[0x1ED];
                                coords.frog_eyes_offset_y = bot_oy + (int)(signed char)p[0x1F3];
                                coords.frog_eyes_offset_x = bot_ox + (int)(signed char)p[0x1FD];
                            }
                        }
                    }
                    p = zc_find_pat(buf, sz, "55 8B EC 83 EC 10 56 8B F1 8B 56 2C 85 D2");
                    if (p && (size_t)((p - buf) + 0x35) <= (size_t)sz) {
                        if (p[0x20] == 0x8D && p[0x21] == 0x41) {
                            coords.frog_mouth_ball_offset_y = (int)(signed char)p[0x22];
                        }
                        if (p[0x31] == 0x40) coords.frog_mouth_ball_offset_x = 1;
                        else if (p[0x31] == 0x48) coords.frog_mouth_ball_offset_x = -1;
                        else if (p[0x31] == 0x90) coords.frog_mouth_ball_offset_x = 0;
                    }
                }
                free(buf);
            }
        }
        fclose(f_exe);
    }

    char prop_dir[MAX_PATH];
    snprintf(prop_dir, sizeof(prop_dir), "%s\\properties", target_zuma_dir);
    create_dir_if_missing(prop_dir);
    char dst_layout[MAX_PATH];
    snprintf(dst_layout, sizeof(dst_layout), "%s\\layout.xml", prop_dir);

    FILE *f_out = fopen(dst_layout, "wb");
    if (!f_out) {
        if (logger) logger("  [ERROR] Failed to open properties\\layout.xml for writing!");
        return false;
    }

#define ZC_SC(v) ((int)((double)(v) * scale + ((v) >= 0 ? 0.5 : -0.5)))

    int delta_x = (target_w - 640) / 2;
    int delta_y = (target_h - 480) / 2;
    int stage_cx = target_w / 2;
    int stage_text_y = 150 + delta_y;
    int complete_cy = 250 + delta_y;
    int frog_bx = stage_cx - (int)(170.0 * scale_w + 0.5);
    int frog_cx = stage_cx + (int)(180.0 * scale_w + 0.5);
    int frog_dx = stage_cx;
    int frog_y = complete_cy;
    int frog_target_x = stage_cx;
    int frog_target_y = 200 + delta_y;
    int help_bottom_y = target_h - 48;
    if (help_bottom_y < 0) help_bottom_y = 0;

    fprintf(f_out, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n");
    fprintf(f_out, "<!--\r\n");
    fprintf(f_out, "  =============================================================================  \r\n");
    fprintf(f_out, "  ZuCompleluxe UI Layout Configuration (properties/layout.xml)\r\n");
    fprintf(f_out, "  Generated automatically from Zuma.exe engine extraction scaled for %dx%d\r\n", target_w, target_h);
    fprintf(f_out, "  Resolution Scale Factor: %.5f (1:1 Direct Pixel Mapping)\r\n", scale);
    fprintf(f_out, "  All values are pure direct pixels without runtime multipliers.\r\n");
    fprintf(f_out, "  Element Visibility: Set visible=\"false\" on supported tags to hide them completely.\r\n");
    fprintf(f_out, "  =============================================================================  \r\n");
    fprintf(f_out, "-->\r\n");
    fprintf(f_out, "<Layout>\r\n");

    /* 1. Adventure Map Temples */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 1. Adventure Map Temples Background Graphics                          -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <AdventureTemples>\r\n");
    fprintf(f_out, "        <AdvBack x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(0), ZC_SC(0));
    fprintf(f_out, "        <Temple1 x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.adv_temple1_x), ZC_SC(coords.adv_temple1_y));
    fprintf(f_out, "        <Temple2 x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.adv_temple2_x), ZC_SC(coords.adv_temple2_y));
    fprintf(f_out, "        <Temple2V x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.adv_temple2_x), ZC_SC(coords.adv_temple2_y));
    fprintf(f_out, "        <Temple3 x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.adv_temple3_x), ZC_SC(coords.adv_temple3_y));
    fprintf(f_out, "        <Temple3V x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.adv_temple3_x), ZC_SC(coords.adv_temple3_y));
    fprintf(f_out, "        <Temple4 x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.adv_temple4_x), ZC_SC(coords.adv_temple4_y));
    fprintf(f_out, "        <!-- Secret Temple 5: The Void (Stage 13) -->\r\n");
    fprintf(f_out, "        <Temple5 x=\"%d\" y=\"%d\" />\r\n", ZC_SC(coords.adv_temple5_x), ZC_SC(coords.adv_temple5_y));
    fprintf(f_out, "        <Middle x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.adv_middle_x), ZC_SC(coords.adv_middle_y));
    fprintf(f_out, "    </AdventureTemples>\r\n\r\n");

    /* 2. Adventure Map Doors */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 2. Adventure Map Doors (id: 0..12)                                    -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <AdventureDoors>\r\n");
    fprintf(f_out, "        <!-- Temple 1 Doors (Quetzalcoatl: Stages 1..3) -->\r\n");
    for (int i = 0; i < 13; ++i) {
        if (i == 3) {
            fprintf(f_out, "        <!-- Temple 2 Doors (Popocatepetl: Stages 4..6) -->\r\n");
        } else if (i == 6) {
            fprintf(f_out, "        <!-- Temple 3 Doors (Centeotl: Stages 7..9) -->\r\n");
        } else if (i == 9) {
            fprintf(f_out, "        <!-- Temple 4 Doors (Sun God: Stages 10..12) -->\r\n");
        } else if (i == 12) {
            fprintf(f_out, "        <!-- Secret Temple 5 Door (The Void: Stage 13) -->\r\n");
        }
        fprintf(f_out, "        <Door id=\"%d\" doorX=\"%d\" doorY=\"%d\" frogX=\"%d\" frogY=\"%d\" />\r\n",
                s_zc_adv_doors[i].id,
                ZC_SC(s_zc_adv_doors[i].doorX), ZC_SC(s_zc_adv_doors[i].doorY),
                ZC_SC(s_zc_adv_doors[i].frogX), ZC_SC(s_zc_adv_doors[i].frogY));
    }
    fprintf(f_out, "    </AdventureDoors>\r\n\r\n");

    /* 3. Adventure Navigation Buttons */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 3. Adventure Navigation Buttons                                       -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <AdventureButtons>\r\n");
    fprintf(f_out, "        <MainMenu x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.adv_btn_mm_x), ZC_SC(coords.adv_btn_mm_y));
    fprintf(f_out, "        <Play x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.adv_btn_play_x), ZC_SC(coords.adv_btn_play_y));
    fprintf(f_out, "    </AdventureButtons>\r\n\r\n");

    /* 4. Adventure Screen UI Labels & Stats */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 4. Adventure Screen UI Labels & Stats                                 -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <AdventureLabels>\r\n");
    fprintf(f_out, "        <AdventureTitle x=\"%d\" y=\"%d\" />\r\n", ZC_SC(0), ZC_SC(0));
    fprintf(f_out, "        <HighscoreTitle x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(456), ZC_SC(0));
    fprintf(f_out, "        <BottomBox x=\"%d\" y=\"%d\" />\r\n", ZC_SC(289), ZC_SC(382));
    fprintf(f_out, "        <StageNum x=\"%d\" y=\"%d\" />\r\n", ZC_SC(344), ZC_SC(396));
    fprintf(f_out, "        <StageText y=\"%d\" centerX=\"%d\" />\r\n", ZC_SC(422), ZC_SC(326));
    fprintf(f_out, "        <Subtitle y=\"%d\" centerX=\"%d\" />\r\n", ZC_SC(456), ZC_SC(326));
    fprintf(f_out, "        <HighscoreScores x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(575), ZC_SC(70));
    fprintf(f_out, "        <HighscoreDate x=\"%d\" />\r\n", ZC_SC(567));
    fprintf(f_out, "        <HighscoreNames x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(470), ZC_SC(70));
    fprintf(f_out, "        <HighscoreRow spacing=\"%d\" />\r\n", ZC_SC(18));
    fprintf(f_out, "        <InfoBox x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" lineSpacing=\"%d\" />\r\n",
            ZC_SC(20), ZC_SC(60), ZC_SC(150), ZC_SC(100), ZC_SC(14));
    fprintf(f_out, "        <!-- Secret Stage 13 Banner Typography (Unified with BottomBox, StageNum, StageText, Subtitle) -->\r\n");
    fprintf(f_out, "        <Stage13Badge x=\"%d\" y=\"%d\" />\r\n", ZC_SC(289), ZC_SC(382));
    fprintf(f_out, "        <Stage13Num x=\"%d\" y=\"%d\" />\r\n", ZC_SC(344), ZC_SC(396));
    fprintf(f_out, "        <Stage13Title y=\"%d\" centerX=\"%d\" />\r\n", ZC_SC(422), ZC_SC(326));
    fprintf(f_out, "        <Stage13Subtitle y=\"%d\" centerX=\"%d\" />\r\n", ZC_SC(456), ZC_SC(326));
    fprintf(f_out, "    </AdventureLabels>\r\n\r\n");

    /* 5. Gauntlet Map Doors */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 5. Gauntlet Map Doors (id: 0..3)                                      -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <GauntletDoors>\r\n");
    for (int i = 0; i < 4; ++i) {
        fprintf(f_out, "        <Door id=\"%d\" x=\"%d\" y=\"%d\" />\r\n",
                s_zc_gaunt_doors[i].id, ZC_SC(coords.gaunt_doors[i][0]), ZC_SC(coords.gaunt_doors[i][1]));
    }
    fprintf(f_out, "    </GauntletDoors>\r\n\r\n");

    /* 6. Gauntlet Navigation Buttons */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 6. Gauntlet Navigation Buttons                                        -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <GauntletButtons>\r\n");
    fprintf(f_out, "        <Back x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.gaunt_btn_back_x), ZC_SC(coords.gaunt_btn_back_y));
    fprintf(f_out, "        <Play x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.gaunt_btn_play_x), ZC_SC(coords.gaunt_btn_play_y));
    fprintf(f_out, "        <Next x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.gaunt_btn_next_x), ZC_SC(coords.gaunt_btn_next_y));
    fprintf(f_out, "        <MainMenu x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.gaunt_btn_mm_x), ZC_SC(coords.gaunt_btn_mm_y));
    fprintf(f_out, "        <Survival x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.gaunt_btn_surv_x), ZC_SC(coords.gaunt_btn_surv_y));
    fprintf(f_out, "        <Practice x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.gaunt_btn_prac_x), ZC_SC(coords.gaunt_btn_prac_y));
    fprintf(f_out, "        <SkinSwitcher x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" visible=\"true\" />\r\n",
            ZC_SC(coords.gaunt_btn_mm_x), ZC_SC(coords.gaunt_btn_mm_y - 30), ZC_SC(141), ZC_SC(24));
    fprintf(f_out, "    </GauntletButtons>\r\n\r\n");

    /* 7. Gauntlet Screen UI Labels & Stats */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 7. Gauntlet Screen UI Labels & Stats                                  -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <GauntletLabels>\r\n");
    fprintf(f_out, "        <GauntletTitle x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(0), ZC_SC(0));
    fprintf(f_out, "        <DoorFrame x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" />\r\n",
            ZC_SC(170), ZC_SC(220), ZC_SC(320), ZC_SC(240));
    fprintf(f_out, "        <HighscoreTitle x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(434), ZC_SC(0));
    fprintf(f_out, "        <DoorName x=\"%d\" y=\"%d\" />\r\n", ZC_SC(170), ZC_SC(427));
    fprintf(f_out, "        <PracticeText x=\"%d\" y=\"%d\" />\r\n", ZC_SC(150), ZC_SC(260));
    fprintf(f_out, "        <CustomMapTag x=\"%d\" y=\"%d\" />\r\n", ZC_SC(190), ZC_SC(260));
    fprintf(f_out, "        <Gem x=\"%d\" y=\"%d\" />\r\n", ZC_SC(560), ZC_SC(220));
    fprintf(f_out, "        <HighscoreScores x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(575), ZC_SC(70));
    fprintf(f_out, "        <HighscoreNames x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(445), ZC_SC(70));
    fprintf(f_out, "        <HighscoreRow spacing=\"%d\" />\r\n", ZC_SC(18));
    fprintf(f_out, "        <HighscoreClip w=\"%d\" />\r\n", ZC_SC(567));
    fprintf(f_out, "        <InfoBox x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" lineSpacing=\"%d\" />\r\n",
            ZC_SC(20), ZC_SC(60), ZC_SC(150), ZC_SC(100), ZC_SC(14));
    fprintf(f_out, "    </GauntletLabels>\r\n\r\n");

    /* 8. Main Menu Screen Components */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 8. Main Menu Screen Components                                        -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <MainMenu>\r\n");
    fprintf(f_out, "        <MMSky visible=\"true\" />\r\n");
    fprintf(f_out, "        <AdventureBtn x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.mm_btn1_x), ZC_SC(coords.mm_btn1_y));
    fprintf(f_out, "        <GauntletBtn x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.mm_btn2_x), ZC_SC(coords.mm_btn2_y));
    fprintf(f_out, "        <OptionsBtn x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.mm_btn3_x), ZC_SC(coords.mm_btn3_y));
    fprintf(f_out, "        <MoreGamesBtn x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.mm_btn4_x), ZC_SC(coords.mm_btn4_y));
    fprintf(f_out, "        <QuitBtn x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.mm_btn5_x), ZC_SC(coords.mm_btn5_y));
    fprintf(f_out, "        <TrophiesBtn x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" visible=\"true\" />\r\n", ZC_SC(8), ZC_SC(288), ZC_SC(128), ZC_SC(192));
    fprintf(f_out, "        <WelcomeText y=\"%d\" visible=\"true\" />\r\n", ZC_SC(2));
    fprintf(f_out, "        <UserSwitchText y=\"%d\" visible=\"true\" />\r\n", ZC_SC(43));
    fprintf(f_out, "        <FrogEyes x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.mm_eyes_x), ZC_SC(coords.mm_eyes_y));
    fprintf(f_out, "        <Hat x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.mm_hat_x), ZC_SC(coords.mm_hat_y));
    fprintf(f_out, "        <Sun x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(-135), ZC_SC(-140));
    fprintf(f_out, "        <MMSun x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(0), ZC_SC(0));
    fprintf(f_out, "        <EyeRay1 x=\"%d\" y=\"%d\" />\r\n", ZC_SC(29), ZC_SC(25));
    fprintf(f_out, "        <EyeRay2 x=\"%d\" y=\"%d\" />\r\n", ZC_SC(87), ZC_SC(16));
    fprintf(f_out, "        <EyeIdle1 x=\"%d\" y=\"%d\" />\r\n", ZC_SC(219), ZC_SC(368));
    fprintf(f_out, "        <EyeIdle2 x=\"%d\" y=\"%d\" />\r\n", ZC_SC(276), ZC_SC(355));
    fprintf(f_out, "    </MainMenu>\r\n\r\n");

    /* 9. More Games Screen Thumbnails & Navigation */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 9. More Games Screen Thumbnails & Navigation                          -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <MoreGames>\r\n");
    fprintf(f_out, "        <Thumb0 x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" visible=\"true\" />\r\n",
            ZC_SC(58), ZC_SC(107), ZC_SC(250), ZC_SC(150));
    fprintf(f_out, "        <Thumb1 x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" visible=\"true\" />\r\n",
            ZC_SC(330), ZC_SC(107), ZC_SC(250), ZC_SC(150));
    fprintf(f_out, "        <Thumb2 x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" visible=\"true\" />\r\n",
            ZC_SC(58), ZC_SC(277), ZC_SC(250), ZC_SC(150));
    fprintf(f_out, "        <Thumb3 x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" visible=\"true\" />\r\n",
            ZC_SC(330), ZC_SC(277), ZC_SC(250), ZC_SC(150));
    fprintf(f_out, "        <BackBtn x=\"%d\" y=\"%d\" visible=\"true\" />\r\n", ZC_SC(coords.mg_back_x), ZC_SC(coords.mg_back_y));
    fprintf(f_out, "    </MoreGames>\r\n\r\n");

    /* 10. Initial Loading Screen Components */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 10. Initial Loading Screen Components                                 -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <LoadingScreen>\r\n");
    fprintf(f_out, "        <LoadingBar x=\"%d\" y=\"%d\" />\r\n", ZC_SC(128), ZC_SC(349));
    fprintf(f_out, "        <ClickToPlay y=\"%d\" />\r\n", ZC_SC(430));
    fprintf(f_out, "    </LoadingScreen>\r\n\r\n");

    /* 11. In-Game HUD & Menubar Typography */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 11. In-Game HUD & Menubar Typography                                  -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <InGameHUD>\r\n");
    fprintf(f_out, "        <LevelBanner offsetX=\"%d\" offsetY=\"%d\" />\r\n", ZC_SC(40), ZC_SC(40));
    fprintf(f_out, "        <LivesBanner centerX=\"%d\" centerY=\"%d\" />\r\n", ZC_SC(320), ZC_SC(240));
    fprintf(f_out, "        <Menubar livesX=\"%d\" stageCX=\"%d\" scoreRX=\"%d\" zumaX=\"%d\" menuX=\"%d\" />\r\n",
            ZC_SC(28), ZC_SC(200), ZC_SC(360), ZC_SC(409), ZC_SC(540));
    fprintf(f_out, "        <LivesPos x=\"%d\" y=\"%d\" spacing=\"%d\" />\r\n", ZC_SC(28), ZC_SC(6), ZC_SC(26));
    fprintf(f_out, "        <StageName centerX=\"%d\" y=\"%d\" font=\"Cancun12\" color=\"#FFF000\" />\r\n",
            ZC_SC(200), ZC_SC(8));
    fprintf(f_out, "        <ScoreText rightX=\"%d\" y=\"%d\" font=\"Cancun12\" color=\"#FFF000\" />\r\n",
            ZC_SC(360), ZC_SC(8));
    fprintf(f_out, "        <ProgressBar x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" />\r\n",
            ZC_SC(409), ZC_SC(2), ZC_SC(178), ZC_SC(24));
    fprintf(f_out, "        <MenuBtn x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" />\r\n",
            ZC_SC(540), ZC_SC(4), ZC_SC(67), ZC_SC(27));
    fprintf(f_out, "        <MenubarMargins top=\"50\" bottom=\"100\" left=\"200\" right=\"150\" />\r\n");
    fprintf(f_out, "    </InGameHUD>\r\n\r\n");

    /* 12. Stage Complete Banner & Frog Animation */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 12. Stage Complete Banner & Frog Animation                            -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <StageComplete>\r\n");
    fprintf(f_out, "        <StageText x=\"%d\" y=\"%d\" align=\"top-center\" />\r\n", stage_cx, stage_text_y);
    fprintf(f_out, "        <CompleteText x=\"%d\" y=\"%d\" align=\"center\" />\r\n", stage_cx, complete_cy);
    fprintf(f_out, "        <FrogWriting y=\"%d\" align=\"top-center\" />\r\n", complete_cy);
    fprintf(f_out, "        <FrogWaypoints bx=\"%d\" cx=\"%d\" dx=\"%d\" y=\"%d\" align=\"center\" />\r\n",
            frog_bx, frog_cx, frog_dx, frog_y);
    fprintf(f_out, "        <FrogTarget x=\"%d\" y=\"%d\" align=\"center\" />\r\n", frog_target_x, frog_target_y);
    fprintf(f_out, "    </StageComplete>\r\n\r\n");

    /* 13. Temple Cleared / Congratulations Dialog Box */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 13. Temple Cleared / Congratulations Dialog Box                       -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <TempleCleared>\r\n");
    fprintf(f_out, "        <ContinueBtn x=\"%d\" y=\"%d\" align=\"center\" />\r\n", 410 + delta_x, 450 + delta_y);
    fprintf(f_out, "        <Title x=\"%d\" y=\"120\" align=\"center\" />\r\n", stage_cx);
    fprintf(f_out, "        <TikiHead x=\"%d\" y=\"%d\" align=\"center\" />\r\n", 50 + delta_x, 160 + delta_y);
    fprintf(f_out, "        <DialogText x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" align=\"center\" />\r\n",
            220 + delta_x, 180 + delta_y, ZC_SC(380), ZC_SC(150));
    fprintf(f_out, "        <FrogMedallion x=\"%d\" y=\"%d\" align=\"center\" />\r\n", 120 + delta_x, 290 + delta_y);
    fprintf(f_out, "        <FrogReply x=\"%d\" y=\"%d\" align=\"center\" />\r\n", 220 + delta_x, 350 + delta_y);
    fprintf(f_out, "    </TempleCleared>\r\n\r\n");

    /* 14. End Credits Screen Layout */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 14. End Credits Screen Layout                                         -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <CreditsScreen>\r\n");
    fprintf(f_out, "        <!-- Distance in pixels from right screen edge for Whatever button (130 px = 10 px margin) -->\r\n");
    fprintf(f_out, "        <WhateverBtn offsetX=\"130\" />\r\n");
    fprintf(f_out, "        <!-- Center X coordinate for scrolling credit text lines (dead center: %d) -->\r\n", stage_cx);
    fprintf(f_out, "        <CreditsText centerX=\"%d\" />\r\n", stage_cx);
    fprintf(f_out, "        <!-- Starting Y coordinate where credits roll up onto the display -->\r\n");
    fprintf(f_out, "        <ScrollStart y=\"%d\" />\r\n", target_h + 20);
    fprintf(f_out, "    </CreditsScreen>\r\n\r\n");

    /* 15. Help & Instructions Screen Elements */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 15. Help & Instructions Screen Elements                               -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <HelpScreen>\r\n");
    fprintf(f_out, "        <HelpBack x=\"%d\" y=\"%d\" />\r\n", ZC_SC(11), ZC_SC(51));
    fprintf(f_out, "        <Skull x=\"%d\" y=\"%d\" />\r\n", ZC_SC(65), ZC_SC(20));
    fprintf(f_out, "        <Coin x=\"%d\" y=\"%d\" />\r\n", ZC_SC(282), ZC_SC(45));
    fprintf(f_out, "        <Frog x=\"%d\" y=\"%d\" />\r\n", ZC_SC(500), ZC_SC(65));
    fprintf(f_out, "        <TopText1 x=\"%d\" y=\"%d\" />\r\n", ZC_SC(30), ZC_SC(40));
    fprintf(f_out, "        <TopText2 x=\"%d\" y=\"%d\" />\r\n", ZC_SC(8), ZC_SC(40));
    fprintf(f_out, "        <SwapClick x=\"%d\" y=\"%d\" />\r\n", ZC_SC(560), ZC_SC(55));
    fprintf(f_out, "        <SwapMouse x=\"%d\" y=\"%d\" />\r\n", ZC_SC(580), ZC_SC(60));
    fprintf(f_out, "        <BallTarget x=\"%d\" y=\"%d\" />\r\n", ZC_SC(240), ZC_SC(160));
    fprintf(f_out, "        <DontShowCheckbox x=\"%d\" y=\"%d\" />\r\n", ZC_SC(coords.help_cb_x), help_bottom_y);
    fprintf(f_out, "        <DoneBtn x=\"%d\" y=\"%d\" w=\"%d\" h=\"48\" />\r\n",
            ZC_SC(coords.help_done_x), help_bottom_y, ZC_SC(coords.help_done_w));
    fprintf(f_out, "        <DevTemple5 x=\"%d\" y=\"%d\" />\r\n", ZC_SC(225), ZC_SC(114));
    fprintf(f_out, "        <DevMouseM x=\"%d\" y=\"%d\" />\r\n", ZC_SC(465), ZC_SC(145));
    fprintf(f_out, "    </HelpScreen>\r\n\r\n");

    /* 16. Universal Modal & In-Game Dialog Windows */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 16. Universal Modal & In-Game Dialog Windows                          -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <Dialogs>\r\n");
    fprintf(f_out, "        <Dialog minTop=\"%d\" align=\"center\" />\r\n", ZC_SC(10));
    fprintf(f_out, "        <DevDialog width=\"%d\" minTop=\"%d\" align=\"center\" />\r\n", ZC_SC(380), ZC_SC(10));
    fprintf(f_out, "    </Dialogs>\r\n\r\n");

    /* 17. DevTester Help Screen & Testing Kit Cheats Layout */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 17. DevTester Help Screen & Testing Kit Cheats Layout                 -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <DevHelpScreen>\r\n");
    fprintf(f_out, "        <HeaderTitle x=\"%d\" y=\"%d\" />\r\n", ZC_SC(320), ZC_SC(28));
    fprintf(f_out, "        <HeaderSubtitle x=\"%d\" y=\"%d\" />\r\n", ZC_SC(320), ZC_SC(78));
    fprintf(f_out, "        <Columns col1X=\"%d\" col2X=\"%d\" />\r\n", ZC_SC(162), ZC_SC(478));
    fprintf(f_out, "        <AdvHeader y=\"%d\" />\r\n", ZC_SC(108));
    fprintf(f_out, "        <Temple5Preview x=\"%d\" y=\"%d\" />\r\n", ZC_SC(67), ZC_SC(114));
    fprintf(f_out, "        <AdvBullets x=\"%d\" y=\"%d\" spacing=\"%d\" />\r\n", ZC_SC(30), ZC_SC(206), ZC_SC(18));
    fprintf(f_out, "        <GauntHeader y=\"%d\" />\r\n", ZC_SC(108));
    fprintf(f_out, "        <GauntBullets x=\"%d\" y=\"%d\" spacing=\"%d\" />\r\n", ZC_SC(343), ZC_SC(132), ZC_SC(21));
    fprintf(f_out, "        <CheatHeader y=\"%d\" />\r\n", ZC_SC(282));
    fprintf(f_out, "        <CheatBullets x=\"%d\" y=\"%d\" spacing=\"%d\" />\r\n", ZC_SC(30), ZC_SC(304), ZC_SC(18));
    fprintf(f_out, "        <DemoBalls x=\"%d\" y=\"%d\" spacing=\"32\" />\r\n", ZC_SC(478), ZC_SC(295));
    fprintf(f_out, "        <DemoMouse x=\"%d\" y=\"%d\" />\r\n", ZC_SC(508), ZC_SC(350));
    fprintf(f_out, "        <DemoClick x=\"%d\" y=\"%d\" />\r\n", ZC_SC(458), ZC_SC(362));
    fprintf(f_out, "        <DemoClear x=\"%d\" y=\"%d\" />\r\n", ZC_SC(478), ZC_SC(303));
    fprintf(f_out, "        <DevDialog width=\"%d\" minTop=\"%d\" />\r\n", ZC_SC(380), ZC_SC(10));
    fprintf(f_out, "    </DevHelpScreen>\r\n\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 18. In-Game Frog Shooter Components & Offsets (1:1 Unscaled Pixels)  -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <FrogShooter>\r\n");
    fprintf(f_out, "        <Eyes offsetX=\"%d\" offsetY=\"%d\" rotCenterX=\"%d\" rotCenterY=\"%d\" />\r\n",
            coords.frog_eyes_offset_x, coords.frog_eyes_offset_y, coords.frog_eyes_rot_x, coords.frog_eyes_rot_y);
    fprintf(f_out, "        <Tongue offsetX=\"%d\" offsetY=\"%d\" rotCenterX=\"%d\" rotCenterY=\"%d\" restLen=\"%d\" />\r\n",
            coords.frog_tongue_offset_x, coords.frog_tongue_offset_y, coords.frog_tongue_rot_x, coords.frog_tongue_rot_y, coords.frog_tongue_rest_len);
    fprintf(f_out, "        <NextBall offsetX=\"%d\" offsetY=\"%d\" rotCenterX=\"%d\" rotCenterY=\"%d\" />\r\n",
            coords.frog_next_ball_offset_x, coords.frog_next_ball_offset_y, coords.frog_next_ball_rot_x, coords.frog_next_ball_rot_y);
    fprintf(f_out, "        <MouthBall offsetX=\"%d\" offsetY=\"%d\" />\r\n",
            coords.frog_mouth_ball_offset_x, coords.frog_mouth_ball_offset_y);
    fprintf(f_out, "        <BodyBottom offsetX=\"%d\" offsetY=\"%d\" rotCenterX=\"%d\" rotCenterY=\"%d\" />\r\n",
            coords.frog_body_bottom_offset_x, coords.frog_body_bottom_offset_y, coords.frog_body_bottom_rot_x, coords.frog_body_bottom_rot_y);
    fprintf(f_out, "        <BodyTop offsetX=\"%d\" offsetY=\"%d\" rotCenterX=\"%d\" rotCenterY=\"%d\" />\r\n",
            coords.frog_body_top_offset_x, coords.frog_body_top_offset_y, coords.frog_body_top_rot_x, coords.frog_body_top_rot_y);
    fprintf(f_out, "    </FrogShooter>\r\n\r\n");

    /* 19. Achievements Screen Layout (Canonical 640x480, Dynamic N-Column) */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 19. Achievements Screen Layout (Canonical 640x480, Dynamic N-Column)  -->\r\n");
    fprintf(f_out, "    <!-- Freely editable: change columns=\"2\" to \"3\" etc. for Full-Game grids.  -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <AchievementsScreen space=\"640x480\">\r\n");
    fprintf(f_out, "        <BackButton x=\"8\" y=\"2\" w=\"93\" h=\"33\" visible=\"true\" />\r\n");
    fprintf(f_out, "        <RewardsButton x=\"539\" y=\"2\" w=\"93\" h=\"33\" visible=\"true\" />\r\n");
    fprintf(f_out, "        <ProgressBar x=\"46\" y=\"64\" w=\"548\" h=\"22\" visible=\"true\" />\r\n");
    fprintf(f_out, "        <ContentMask enabled=\"true\" />\r\n");
    fprintf(f_out, "        <Viewport x=\"15\" y=\"86\" w=\"609\" h=\"376\" />\r\n");
    fprintf(f_out, "        <Scrollbar x=\"604\" y=\"92\" w=\"8\" h=\"346\" visible=\"true\" />\r\n");
    fprintf(f_out, "        <Grid x=\"30\" w=\"562\" columns=\"2\" colGap=\"18\" topPad=\"16\" bottomPad=\"16\" rowGap=\"16\" itemH=\"56\" iconSize=\"40\" frameSize=\"44\" pipSize=\"8\" pipGap=\"2\" pipOffsetY=\"4\" textOffsetX=\"52\" titleScale=\"0.94\" descScale=\"0.92\" badgeScale=\"0.85\" titleDy=\"-1\" desc1Dy=\"16\" desc2Dy=\"29\" badgeDy=\"44\" dividerDy=\"8\" />\r\n");
    fprintf(f_out, "        <Toast w=\"210\" h=\"36\" marginX=\"10\" topY=\"34\" bottomY=\"434\" adaptiveMode=\"quadrant\" lockOnSpawn=\"true\" idleAlpha=\"0.45\" hoverAlpha=\"1.0\" closeBtn=\"true\" pauseOnHover=\"true\" durationMs=\"4000\" visible=\"true\" />\r\n");
    fprintf(f_out, "    </AchievementsScreen>\r\n\r\n");

    /* 20. Rewards & Unlockables Screen Layout (Canonical 640x480) */
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <!-- 20. Rewards & Unlockables Screen Layout (Canonical 640x480)           -->\r\n");
    fprintf(f_out, "    <!-- ===================================================================== -->\r\n");
    fprintf(f_out, "    <RewardsScreen space=\"640x480\">\r\n");
    fprintf(f_out, "        <BackButton x=\"8\" y=\"2\" w=\"93\" h=\"33\" visible=\"true\" />\r\n");
    fprintf(f_out, "        <CardButton x=\"539\" y=\"2\" w=\"93\" h=\"33\" visible=\"true\" />\r\n");
    fprintf(f_out, "        <ProgressBar x=\"46\" y=\"64\" w=\"548\" h=\"22\" visible=\"true\" />\r\n");
    fprintf(f_out, "        <ContentMask enabled=\"true\" />\r\n");
    fprintf(f_out, "        <Viewport x=\"15\" y=\"86\" w=\"609\" h=\"376\" />\r\n");
    fprintf(f_out, "        <Scrollbar x=\"604\" y=\"92\" w=\"8\" h=\"346\" visible=\"true\" />\r\n");
    fprintf(f_out, "        <Grid x=\"30\" w=\"562\" columns=\"2\" colGap=\"18\" topPad=\"16\" bottomPad=\"16\" rowGap=\"14\" itemH=\"62\" iconSize=\"40\" frameSize=\"44\" textOffsetX=\"52\" />\r\n");
    fprintf(f_out, "    </RewardsScreen>\r\n");
    fprintf(f_out, "</Layout>\r\n");

#undef ZC_SC

    fclose(f_out);

    char log_buf[256];
    snprintf(log_buf, sizeof(log_buf), "  [OK] Generated populated properties\\layout.xml scaled for %dx%d (scale=%.5f) from Zuma.exe engine.",
             target_w, target_h, scale);
    if (logger) logger(log_buf);

    return true;
}
