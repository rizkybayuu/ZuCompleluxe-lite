#include "zuma_linux_error_ui.h"
#include "../android/patcher/jni/zc_clay_gles.h"
#include "../common/zc_edition_caps.h"
#include "zc_font_atlas_ft.h"

#include <SDL2/SDL.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ZER_WIN_W       656
#define ZER_WIN_H       540
#define ZER_MAX_LINES   256
#define ZER_LINE_CAP    512

#ifndef ZUCOMPLELUXE_VERSION
#define ZUCOMPLELUXE_VERSION "v0.9.0.1"
#endif

typedef struct {
    /* Outer Anchor: zumadllchecker.dll (Checker palette) */
    Clay_Color bg;
    Clay_Color hdr_bg;
    Clay_Color border;
    Clay_Color text_pri;
    Clay_Color text_sec;
    Clay_Color text_dim;
    Clay_Color error;
    Clay_Color success;
    Clay_Color badge_bg;
    Clay_Color badge_bd;
    Clay_Color badge_fg;
    Clay_Color btn_def_bg;
    Clay_Color btn_hov_bg;
    Clay_Color btn_down_bg;
    Clay_Color btn_def_bd;
    Clay_Color btn_hov_bd;
    Clay_Color btn_pri_bd;
    Clay_Color btn_pri_hov_bd;
    Clay_Color btn_txt;
    /* Inner Log Viewport: 1:1 DIAGNOSTIC CONSOLE (zc_patcher_clay_app.c) */
    Clay_Color con_bg;
    Clay_Color con_bd;
    Clay_Color con_red;
    Clay_Color con_green;
    Clay_Color con_amber;
    Clay_Color con_blue;
    Clay_Color con_sec;
    Clay_Color sb_track_bg;
    Clay_Color sb_thumb;
    Clay_Color sb_thumb_hov;
} ZerPalette;

static Clay_Color zer_rgb(uint8_t r, uint8_t g, uint8_t b) {
    return (Clay_Color){ (float)r, (float)g, (float)b, 255.0f };
}

static Clay_String zer_cs(const char *s) {
    return (Clay_String){ .isStaticallyAllocated = false, .length = s ? (int32_t)strlen(s) : 0, .chars = s ? s : "" };
}

static bool zer_pt_hit(Clay_ElementId id, float x, float y) {
    Clay_ElementData ed = Clay_GetElementData(id);
    if (!ed.found) return false;
    Clay_BoundingBox b = ed.boundingBox;
    return (x >= b.x && x <= b.x + b.width && y >= b.y && y <= b.y + b.height);
}

static bool zer_detect_dark(void) {
    const char *ovr = getenv("ZC_ERROR_UI_THEME");
    if (ovr) {
        if (strcasecmp(ovr, "light") == 0) return false;
        if (strcasecmp(ovr, "dark") == 0)  return true;
    }
    const char *gtk = getenv("GTK_THEME");
    if (gtk) {
        if (strcasestr(gtk, "dark") != NULL)  return true;
        if (strcasestr(gtk, "light") != NULL) return false;
    }
#if defined(__APPLE__)
    FILE *mp = popen("defaults read -g AppleInterfaceStyle 2>/dev/null", "r");
    if (mp) {
        char out[128] = {0};
        if (fgets(out, sizeof(out), mp) != NULL) {
            pclose(mp);
            return (strcasestr(out, "Dark") != NULL);
        }
        pclose(mp);
    }
    return false;
#else
    FILE *pp = popen("gsettings get org.gnome.desktop.interface color-scheme 2>/dev/null", "r");
    if (pp) {
        char out[128] = {0};
        if (fgets(out, sizeof(out), pp) != NULL) {
            pclose(pp);
            if (strstr(out, "prefer-dark") != NULL) return true;
            if (strstr(out, "prefer-light") != NULL) return false;
        } else {
            pclose(pp);
        }
    }
    return true;
#endif
}

static void zer_init_palette(bool dark, ZerPalette *p) {
    if (dark) {
        p->bg             = zer_rgb(32,  32,  36);
        p->hdr_bg         = zer_rgb(38,  38,  44);
        p->border         = zer_rgb(65,  65,  72);
        p->text_pri       = zer_rgb(235, 235, 240);
        p->text_sec       = zer_rgb(160, 160, 168);
        p->text_dim       = zer_rgb(130, 130, 138);
        p->error          = zer_rgb(248, 113, 113);
        p->success        = zer_rgb(74,  222, 128);
        p->badge_bg       = zer_rgb(45,  25,  25);
        p->badge_bd       = zer_rgb(160, 45,  45);
        p->badge_fg       = zer_rgb(239, 68,  68);
        p->btn_def_bg     = zer_rgb(45,  45,  48);
        p->btn_hov_bg     = zer_rgb(55,  55,  60);
        p->btn_down_bg    = zer_rgb(35,  35,  38);
        p->btn_def_bd     = zer_rgb(75,  75,  82);
        p->btn_hov_bd     = zer_rgb(100, 100, 108);
        p->btn_pri_bd     = zer_rgb(0,   120, 215);
        p->btn_pri_hov_bd = zer_rgb(30,  144, 255);
        p->btn_txt        = zer_rgb(240, 240, 245);
        /* 1:1 DIAGNOSTIC CONSOLE (Dark) */
        p->con_bg         = zer_rgb(18,  20,  25);
        p->con_bd         = zer_rgb(42,  48,  60);
        p->con_red        = zer_rgb(224, 108, 117);
        p->con_green      = zer_rgb(152, 195, 121);
        p->con_amber      = zer_rgb(229, 192, 123);
        p->con_blue       = zer_rgb(97,  175, 239);
        p->con_sec        = zer_rgb(160, 168, 182);
        p->sb_track_bg    = zer_rgb(25,  28,  35);
        p->sb_thumb       = zer_rgb(65,  75,  90);
        p->sb_thumb_hov   = zer_rgb(95,  105, 125);
    } else {
        p->bg             = zer_rgb(240, 240, 240);
        p->hdr_bg         = zer_rgb(255, 255, 255);
        p->border         = zer_rgb(180, 180, 185);
        p->text_pri       = zer_rgb(20,  20,  20);
        p->text_sec       = zer_rgb(105, 105, 112);
        p->text_dim       = zer_rgb(130, 130, 135);
        p->error          = zer_rgb(220, 38,  38);
        p->success        = zer_rgb(22,  128, 61);
        p->badge_bg       = zer_rgb(254, 242, 242);
        p->badge_bd       = zer_rgb(239, 68,  68);
        p->badge_fg       = zer_rgb(220, 38,  38);
        p->btn_def_bg     = zer_rgb(240, 240, 243);
        p->btn_hov_bg     = zer_rgb(229, 231, 236);
        p->btn_down_bg    = zer_rgb(204, 206, 212);
        p->btn_def_bd     = zer_rgb(180, 180, 185);
        p->btn_hov_bd     = zer_rgb(160, 160, 165);
        p->btn_pri_bd     = zer_rgb(0,   102, 204);
        p->btn_pri_hov_bd = zer_rgb(0,   102, 204);
        p->btn_txt        = zer_rgb(20,  20,  25);
        /* 1:1 DIAGNOSTIC CONSOLE (Light) */
        p->con_bg         = zer_rgb(244, 246, 250);
        p->con_bd         = zer_rgb(218, 222, 230);
        p->con_red        = zer_rgb(185, 45,  40);
        p->con_green      = zer_rgb(22,  125, 50);
        p->con_amber      = zer_rgb(175, 110, 10);
        p->con_blue       = zer_rgb(24,  90,  175);
        p->con_sec        = zer_rgb(85,  92,  105);
        p->sb_track_bg    = zer_rgb(232, 236, 242);
        p->sb_thumb       = zer_rgb(175, 182, 195);
        p->sb_thumb_hov   = zer_rgb(140, 148, 160);
    }
}

static Clay_Color zer_log_line_color(const char *s, const ZerPalette *th) {
    if (!s) return th->con_sec;
    if (strstr(s, "[ERROR]") || strstr(s, "ERROR") || strstr(s, "Fatal") ||
        strstr(s, "Error:") || strstr(s, "Exception") || strstr(s, "Failed")) {
        return th->con_red;
    }
    if (strstr(s, "[SUCCESS]") || strstr(s, "[OK]") || strstr(s, "[PASS]") ||
        strstr(s, "[READY]") || strstr(s, "Loaded DLLs")) {
        return th->con_green;
    }
    if (strstr(s, "[WARN]") || strstr(s, "Missing APIs")) {
        return th->con_amber;
    }
    if (strstr(s, "[PATCH]") || strstr(s, "[ANALYZE]") || strstr(s, "[VERIFY]") ||
        strstr(s, "[INFO]") || strstr(s, "Guest CPU State:") ||
        strstr(s, "Runtime Stats:") || strstr(s, "Edition:") || strstr(s, "Platform:")) {
        return th->con_blue;
    }
    return th->con_sec;
}

static void zer_declare_group_title(int idx, const char *title, const ZerPalette *p) {
    CLAY(CLAY_IDI("ZER_GroupTitle", idx), {
        .layout = { .padding = { 4, 4, 0, 0 } },
        .backgroundColor = p->bg,
        .floating = {
            .attachTo = CLAY_ATTACH_TO_PARENT,
            .attachPoints = { .element = CLAY_ATTACH_POINT_LEFT_TOP, .parent = CLAY_ATTACH_POINT_LEFT_TOP },
            .offset = { 10.0f, -8.0f },
            .zIndex = 2,
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH
        }
    }) {
        CLAY_TEXT(zer_cs(title), {
            .fontId = ZC_FONT_BOLD, .fontSize = 12,
            .textColor = p->text_pri, .wrapMode = CLAY_TEXT_WRAP_NONE
        });
    }
}

static void zer_declare_summary_row(int idx, const char *label, const char *value,
                                    Clay_Color val_col, bool bold_val, const ZerPalette *p) {
    CLAY(CLAY_IDI("ZER_SumRow", idx), {
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
            .childGap = 6,
            .childAlignment = { .y = CLAY_ALIGN_Y_TOP }
        }
    }) {
        CLAY(CLAY_IDI("ZER_SumLbl", idx), {
            .layout = { .sizing = { CLAY_SIZING_FIXED(66), CLAY_SIZING_FIT(0) } }
        }) {
            CLAY_TEXT(zer_cs(label), {
                .fontId = ZC_FONT_REGULAR, .fontSize = 12,
                .textColor = p->text_sec, .wrapMode = CLAY_TEXT_WRAP_NONE
            });
        }
        CLAY(CLAY_IDI("ZER_SumVal", idx), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } }
        }) {
            CLAY_TEXT(zer_cs(value), {
                .fontId = bold_val ? ZC_FONT_BOLD : ZC_FONT_REGULAR, .fontSize = 12,
                .textColor = val_col, .wrapMode = CLAY_TEXT_WRAP_WORDS
            });
        }
    }
}

static size_t zer_url_encoded_char_len(unsigned char ch) {
    if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
        (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '~' || ch == ' ') {
        return 1u;
    }
    return 3u;
}

static size_t zer_url_encoded_len(const char *s) {
    size_t total = 0u;
    if (!s) return 0u;
    for (size_t i = 0u; s[i]; ++i) {
        total += zer_url_encoded_char_len((unsigned char)s[i]);
    }
    return total;
}

static void zer_url_encode(const char *src, char *dst, size_t cap) {
    static const char hex[] = "0123456789ABCDEF";
    size_t j = 0;
    if (!src || !dst || cap < 4) return;
    for (size_t i = 0; src[i] && j + 4 < cap; ++i) {
        unsigned char ch = (unsigned char)src[i];
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            dst[j++] = (char)ch;
        } else if (ch == ' ') {
            dst[j++] = '+';
        } else {
            dst[j++] = '%';
            dst[j++] = hex[(ch >> 4) & 0xF];
            dst[j++] = hex[ch & 0xF];
        }
    }
    dst[j] = '\0';
}

static bool zer_open_issue_url(const char *title, const char *summary,
                               const char *report_text, int is_lite, bool is_github) {
    const size_t max_url_bytes = 7600u;
    const char *base_url = is_github
        ? (is_lite ? "https://github.com/rizkybayuu/ZuCompleluxe-lite/issues/new"
                   : "https://github.com/rizkybayuu/ZuCompleluxe/issues/new")
        : (is_lite ? "https://gitlab.com/rizkybayuu/ZuCompleluxe-lite/-/issues/new"
                   : "https://gitlab.com/rizkybayuu/ZuCompleluxe/-/issues/new");
    const char *q_prefix = is_github ? "?title=" : "?issue[title]=";
    const char *q_mid    = is_github ? "&body="  : "&issue[description]=";
    const char *ed_str = is_lite ? ("ZuCompleluxe Lite " ZUCOMPLELUXE_VERSION)
                                 : ("ZuCompleluxe " ZUCOMPLELUXE_VERSION);
    const char *src_report = report_text ? report_text : "";

    char raw_t[200];
    snprintf(raw_t, sizeof(raw_t), "[Crash Report] %s (%s)", (title && title[0]) ? title : "Fatal Error", ed_str);

    char et[640];
    zer_url_encode(raw_t, et, sizeof(et));

    char md_head[768];
    snprintf(md_head, sizeof(md_head),
             "### Environment\n- **Edition**: %s\n- **Platform**: " ZC_PLATFORM_ARCH_NAME "\n\n"
             "### Summary\n%s\n\n### Crash Log (`crash.txt`)\n```\n",
             ed_str, summary ? summary : "");
    const char *md_tail = "\n```\n";

    size_t url_fixed = strlen(base_url) + strlen(q_prefix) + strlen(et) + strlen(q_mid)
                     + zer_url_encoded_len(md_head) + zer_url_encoded_len(md_tail);
    size_t avail_enc = (max_url_bytes > url_fixed) ? (max_url_bytes - url_fixed) : 0u;

    const char *trunc_notice = "\n... (truncated due to URL limit - full crash.txt copied to clipboard)";
    size_t raw_len = strlen(src_report);
    bool was_truncated = false;

    if (zer_url_encoded_len(src_report) > avail_enc) {
        was_truncated = true;
        size_t notice_enc = zer_url_encoded_len(trunc_notice);
        size_t report_budget = (avail_enc > notice_enc) ? (avail_enc - notice_enc) : 0u;
        size_t enc = 0u;
        raw_len = 0u;
        while (src_report[raw_len]) {
            size_t cl = zer_url_encoded_char_len((unsigned char)src_report[raw_len]);
            if (enc + cl > report_budget) break;
            enc += cl;
            raw_len++;
        }
        while (raw_len > 0u && ((unsigned char)src_report[raw_len] & 0xC0u) == 0x80u) {
            raw_len--;
        }
        size_t search_start = (raw_len > 120u) ? (raw_len - 120u) : 0u;
        for (size_t k = raw_len; k > search_start; --k) {
            if (src_report[k - 1u] == '\n') {
                raw_len = k - 1u;
                break;
            }
        }
    }

    size_t raw_d_cap = strlen(md_head) + raw_len + (was_truncated ? strlen(trunc_notice) : 0u) + strlen(md_tail) + 1u;
    size_t ed_cap = max_url_bytes + 512u;
    size_t url_cap = strlen(base_url) + strlen(q_prefix) + strlen(et) + strlen(q_mid) + ed_cap + 64u;

    char *raw_d = (char *)malloc(raw_d_cap);
    char *ed    = (char *)malloc(ed_cap);
    char *url   = (char *)malloc(url_cap);
    if (!raw_d || !ed || !url) {
        free(raw_d);
        free(ed);
        free(url);
        return false;
    }

    snprintf(raw_d, raw_d_cap, "%s%.*s%s%s",
             md_head,
             (int)raw_len, src_report,
             was_truncated ? trunc_notice : "",
             md_tail);

    zer_url_encode(raw_d, ed, ed_cap);
    snprintf(url, url_cap, "%s%s%s%s%s", base_url, q_prefix, et, q_mid, ed);

    pid_t pid = fork();
    if (pid == 0) {
#if defined(__APPLE__)
        const char *argv[] = { "open", url, NULL };
        execvp("open", (char *const *)argv);
#else
        const char *argv[] = { "xdg-open", url, NULL };
        execvp("xdg-open", (char *const *)argv);
#endif
        _exit(127);
    }

    free(raw_d);
    free(ed);
    free(url);
    return was_truncated;
}

void zc_linux_show_error_report(const char *title, const char *summary,
                                const char *crash_path, const char *report_text,
                                int is_lite) {
    const char *use_title   = (title && title[0]) ? title : "Fatal Error";
    const char *use_summary = (summary && summary[0]) ? summary : "An unexpected error occurred.";
    const char *use_path    = (crash_path && crash_path[0]) ? crash_path : "crash.txt";
    const char *use_report  = (report_text && report_text[0]) ? report_text : use_summary;
    const char *ed_badge    = is_lite ? ("ZuCompleluxe Lite " ZUCOMPLELUXE_VERSION)
                                      : ("ZuCompleluxe " ZUCOMPLELUXE_VERSION);

    char (*lines)[ZER_LINE_CAP] = (char (*)[ZER_LINE_CAP])calloc(ZER_MAX_LINES, sizeof(*lines));
    int line_cnt = 0;
    if (lines) {
        const char *p = use_report;
        while (*p && line_cnt < ZER_MAX_LINES) {
            const char *nl = strchr(p, '\n');
            size_t len = nl ? (size_t)(nl - p) : strlen(p);
            if (len > 0 && p[len - 1] == '\r') len--;
            if (len >= sizeof(lines[0])) len = sizeof(lines[0]) - 1;
            memcpy(lines[line_cnt], p, len);
            lines[line_cnt][len] = '\0';
            line_cnt++;
            if (!nl) break;
            p = nl + 1;
        }
    }

    bool is_dark = zer_detect_dark();
    ZerPalette pal;
    zer_init_palette(is_dark, &pal);

    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
    if ((SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO) == 0u) {
        if (SDL_Init(SDL_INIT_VIDEO) != 0) { free(lines); return; }
    }

#if defined(__APPLE__)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#endif
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    Uint32 wflags = SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN;
    SDL_Window *win = SDL_CreateWindow(
        "Zuma Deluxe - Error Reporter",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        ZER_WIN_W, ZER_WIN_H, wflags);
    if (!win) { free(lines); return; }

    SDL_GLContext gl_ctx = SDL_GL_CreateContext(win);
    if (!gl_ctx) {
        SDL_DestroyWindow(win);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
        win = SDL_CreateWindow(
            "Zuma Deluxe - Error Reporter",
            SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
            ZER_WIN_W, ZER_WIN_H, wflags);
        gl_ctx = win ? SDL_GL_CreateContext(win) : NULL;
    }
    if (!gl_ctx || !zc_clay_gles_init_sdl(win, gl_ctx)) {
        if (gl_ctx) SDL_GL_DeleteContext(gl_ctx);
        if (win) SDL_DestroyWindow(win);
        free(lines);
        return;
    }
    if (zc_font_atlas_init_error_ft(getenv("ZC_FONT_DIR")) != 0) {
        zc_font_atlas_init_checker_ft();
    }
    SDL_SetWindowMinimumSize(win, 520, 420);
    {
        int dw = ZER_WIN_W, dh = ZER_WIN_H, ww = ZER_WIN_W, wh = ZER_WIN_H;
        SDL_GL_GetDrawableSize(win, &dw, &dh);
        SDL_GetWindowSize(win, &ww, &wh);
        float dens = (ww > 0 && dw > 0) ? ((float)dw / (float)ww) : 1.0f;
        zc_clay_gles_resize(dw, dh, dens);
    }

    SDL_Cursor *cur_arrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
    SDL_Cursor *cur_hand  = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);
    bool last_hand = false;

    float ptr_x = -1.0f, ptr_y = -1.0f;
    bool ptr_down = false;
    float scroll_x = 0.0f, scroll_y = 0.0f;
    float view_w = 0.0f, view_h = 0.0f;
    float content_w = 0.0f, content_h = 0.0f;
    float v_track_h = 0.0f, h_track_w = 0.0f;
    bool drag_v = false, drag_h = false, drag_pan = false, pan_moved = false;
    float drag_start_m = 0.0f, drag_start_s = 0.0f;
    float pan_last_x = 0.0f, pan_last_y = 0.0f;
    uint32_t copied_until_ms = 0;
    int frame_no = 0;
    int followup_frames = 2;
    bool done = false;

    while (!done) {
        int ww = ZER_WIN_W, wh = ZER_WIN_H, dw = ZER_WIN_W, dh = ZER_WIN_H;
        SDL_GetWindowSize(win, &ww, &wh);
        SDL_GL_GetDrawableSize(win, &dw, &dh);
        float sx = (ww > 0 && dw > 0) ? ((float)dw / (float)ww) : 1.0f;
        float sy = (wh > 0 && dh > 0) ? ((float)dh / (float)wh) : 1.0f;
        float sc = zc_clay_gles_ui_scale();
        if (sc < 0.5f) sc = 1.0f;

        bool clicked = false;
        float click_x = 0.0f, click_y = 0.0f;
        float wheel_vx = 0.0f, wheel_vy = 0.0f;

        float max_sx = (content_w > view_w && view_w > 0.0f) ? (content_w - view_w) : 0.0f;
        float max_sy = (content_h > view_h && view_h > 0.0f) ? (content_h - view_h) : 0.0f;
        float v_thumb_h = (content_h > view_h && v_track_h > 0.0f)
                              ? fmaxf(24.0f, v_track_h * (view_h / content_h))
                              : (v_track_h > 0.0f ? v_track_h : 60.0f);
        if (v_track_h > 0.0f && v_thumb_h > v_track_h) v_thumb_h = v_track_h;
        float h_thumb_w = (content_w > view_w && h_track_w > 0.0f)
                              ? fmaxf(28.0f, h_track_w * (view_w / content_w))
                              : (h_track_w > 0.0f ? h_track_w : 80.0f);
        if (h_track_w > 0.0f && h_thumb_w > h_track_w) h_thumb_w = h_track_w;

        SDL_Event ev;
        bool have_ev = (SDL_PollEvent(&ev) != 0);
        if (!have_ev && followup_frames <= 0 && !drag_v && !drag_h && !drag_pan) {
            if (!SDL_WaitEventTimeout(&ev, copied_until_ms ? 100 : 250)) {
                if (copied_until_ms != 0 && (int32_t)(SDL_GetTicks() - copied_until_ms) >= 0) {
                    copied_until_ms = 0;
                    followup_frames = 1;
                } else {
                    continue;
                }
            } else {
                have_ev = true;
            }
        }
        while (have_ev) {
            if (followup_frames < 1) followup_frames = 1;
            switch (ev.type) {
                case SDL_QUIT: done = true; break;
                case SDL_WINDOWEVENT:
                    if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                        ev.window.event == SDL_WINDOWEVENT_RESIZED) {
                        int ndw = ZER_WIN_W, ndh = ZER_WIN_H, nww = ZER_WIN_W, nwh = ZER_WIN_H;
                        SDL_GL_GetDrawableSize(win, &ndw, &ndh);
                        SDL_GetWindowSize(win, &nww, &nwh);
                        float dens = (nww > 0 && ndw > 0) ? ((float)ndw / (float)nww) : 1.0f;
                        zc_clay_gles_resize(ndw, ndh, dens);
                    }
                    break;
                case SDL_MOUSEMOTION:
                    ptr_x = ((float)ev.motion.x * sx) / sc;
                    ptr_y = ((float)ev.motion.y * sy) / sc;
                    if (drag_v && max_sy > 0.0f && v_track_h > v_thumb_h) {
                        float span = v_track_h - v_thumb_h;
                        scroll_y = drag_start_s + ((ptr_y - drag_start_m) / span) * max_sy;
                    }
                    if (drag_h && max_sx > 0.0f && h_track_w > h_thumb_w) {
                        float span = h_track_w - h_thumb_w;
                        scroll_x = drag_start_s + ((ptr_x - drag_start_m) / span) * max_sx;
                    }
                    if (drag_pan) {
                        float dx = ptr_x - pan_last_x;
                        float dy = ptr_y - pan_last_y;
                        if (fabsf(dx) > 0.5f || fabsf(dy) > 0.5f) pan_moved = true;
                        scroll_x -= dx;
                        scroll_y -= dy;
                        pan_last_x = ptr_x;
                        pan_last_y = ptr_y;
                    }
                    break;
                case SDL_MOUSEBUTTONDOWN:
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        ptr_down = true;
                        ptr_x = ((float)ev.button.x * sx) / sc;
                        ptr_y = ((float)ev.button.y * sy) / sc;
                        if (zer_pt_hit(CLAY_ID("ZCConVSBThumb"), ptr_x, ptr_y)) {
                            drag_v = true;
                            drag_start_m = ptr_y;
                            drag_start_s = scroll_y;
                        } else if (zer_pt_hit(CLAY_ID("ZCConVSBTrack"), ptr_x, ptr_y) && max_sy > 0.0f) {
                            Clay_ElementData ed = Clay_GetElementData(CLAY_ID("ZCConVSBTrack"));
                            float rel = (ptr_y - ed.boundingBox.y - v_thumb_h * 0.5f);
                            float span = fmaxf(1.0f, ed.boundingBox.height - v_thumb_h);
                            scroll_y = (rel / span) * max_sy;
                            drag_v = true;
                            drag_start_m = ptr_y;
                            drag_start_s = scroll_y;
                        } else if (zer_pt_hit(CLAY_ID("ZCConHSBThumb"), ptr_x, ptr_y)) {
                            drag_h = true;
                            drag_start_m = ptr_x;
                            drag_start_s = scroll_x;
                        } else if (zer_pt_hit(CLAY_ID("ZCConHSBTrack"), ptr_x, ptr_y) && max_sx > 0.0f) {
                            Clay_ElementData ed = Clay_GetElementData(CLAY_ID("ZCConHSBTrack"));
                            float rel = (ptr_x - ed.boundingBox.x - h_thumb_w * 0.5f);
                            float span = fmaxf(1.0f, ed.boundingBox.width - h_thumb_w);
                            scroll_x = (rel / span) * max_sx;
                            drag_h = true;
                            drag_start_m = ptr_x;
                            drag_start_s = scroll_x;
                        } else if (zer_pt_hit(CLAY_ID("ZCConsoleBox"), ptr_x, ptr_y)) {
                            drag_pan = true;
                            pan_moved = false;
                            pan_last_x = ptr_x;
                            pan_last_y = ptr_y;
                        }
                    }
                    break;
                case SDL_MOUSEBUTTONUP:
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        bool was_dragging = drag_v || drag_h || pan_moved;
                        ptr_down = false;
                        drag_v = false;
                        drag_h = false;
                        drag_pan = false;
                        pan_moved = false;
                        if (!was_dragging) {
                            clicked = true;
                            click_x = ((float)ev.button.x * sx) / sc;
                            click_y = ((float)ev.button.y * sy) / sc;
                        }
                    }
                    break;
                case SDL_MOUSEWHEEL: {
                    SDL_Keymod mods = SDL_GetModState();
                    if (mods & KMOD_SHIFT) {
                        wheel_vx -= (float)ev.wheel.y * 36.0f;
                    } else {
                        wheel_vy -= (float)ev.wheel.y * 32.0f;
                    }
                    wheel_vx += (float)ev.wheel.x * 36.0f;
                    break;
                }
                case SDL_KEYDOWN:
                    switch (ev.key.keysym.sym) {
                        case SDLK_ESCAPE:
                        case SDLK_RETURN:
                            done = true;
                            break;
                        case SDLK_UP:       scroll_y -= 28.0f; break;
                        case SDLK_DOWN:     scroll_y += 28.0f; break;
                        case SDLK_LEFT:     scroll_x -= 36.0f; break;
                        case SDLK_RIGHT:    scroll_x += 36.0f; break;
                        case SDLK_PAGEUP:   scroll_y -= fmaxf(60.0f, view_h * 0.85f); break;
                        case SDLK_PAGEDOWN: scroll_y += fmaxf(60.0f, view_h * 0.85f); break;
                        case SDLK_HOME:     scroll_x = 0.0f; scroll_y = 0.0f; break;
                        case SDLK_END:      scroll_y = max_sy; break;
                        default: break;
                    }
                    break;
                default: break;
            }
            have_ev = (SDL_PollEvent(&ev) != 0);
        }
        if (done) break;

        scroll_x += wheel_vx;
        scroll_y += wheel_vy;
        if (scroll_x < 0.0f) scroll_x = 0.0f;
        if (scroll_x > max_sx) scroll_x = max_sx;
        if (scroll_y < 0.0f) scroll_y = 0.0f;
        if (scroll_y > max_sy) scroll_y = max_sy;

        float v_thumb_y = (max_sy > 0.5f && v_track_h > v_thumb_h)
                              ? ((v_track_h - v_thumb_h) * (scroll_y / max_sy))
                              : 0.0f;
        float h_thumb_x = (max_sx > 0.5f && h_track_w > h_thumb_w)
                              ? ((h_track_w - h_thumb_w) * (scroll_x / max_sx))
                              : 0.0f;

        bool copy_hov     = zer_pt_hit(CLAY_ID("ZER_BtnCopy"), ptr_x, ptr_y);
        bool gh_hov       = zer_pt_hit(CLAY_ID("ZER_BtnGitHub"), ptr_x, ptr_y);
        bool gl_hov       = zer_pt_hit(CLAY_ID("ZER_BtnGitLab"), ptr_x, ptr_y);
        bool close_hov    = zer_pt_hit(CLAY_ID("ZER_BtnClose"), ptr_x, ptr_y);
        bool v_thumb_hov  = drag_v || zer_pt_hit(CLAY_ID("ZCConVSBThumb"), ptr_x, ptr_y);
        bool h_thumb_hov  = drag_h || zer_pt_hit(CLAY_ID("ZCConHSBThumb"), ptr_x, ptr_y);
        bool any_hand     = copy_hov || gh_hov || gl_hov || close_hov;
        if (any_hand != last_hand) {
            SDL_SetCursor(any_hand ? cur_hand : cur_arrow);
            last_hand = any_hand;
        }

        if (!zc_clay_gles_begin_frame(pal.bg.r / 255.0f, pal.bg.g / 255.0f, pal.bg.b / 255.0f)) continue;
        float lw = zc_clay_gles_logical_w();
        float lh = zc_clay_gles_logical_h();

        Clay_SetLayoutDimensions((Clay_Dimensions){ lw, lh });
        Clay_SetPointerState((Clay_Vector2){ ptr_x, ptr_y }, ptr_down);
        Clay_BeginLayout();
        bool just_copied = (copied_until_ms != 0 && SDL_GetTicks() < copied_until_ms);

        CLAY(CLAY_ID("ZER_Root"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_FIXED(lw), CLAY_SIZING_FIXED(lh) },
                .padding = { 16, 16, 12, 14 },
                .childGap = 12
            },
            .backgroundColor = pal.bg
        }) {
            /* 1. Checker Header Banner Strip */
            CLAY(CLAY_ID("ZER_HdrBanner"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .padding = { 12, 12, 9, 9 },
                    .childGap = 10,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                },
                .backgroundColor = pal.hdr_bg,
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = pal.border }
            }) {
                CLAY(CLAY_ID("ZER_Icon"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIXED(28), CLAY_SIZING_FIXED(28) },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = pal.error,
                    .cornerRadius = CLAY_CORNER_RADIUS(14)
                }) {
                    CLAY_TEXT(CLAY_STRING("!"), {
                        .fontId = ZC_FONT_BOLD, .fontSize = 15,
                        .textColor = zer_rgb(255, 255, 255), .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
                CLAY_AUTO_ID({
                    .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childGap = 2 }
                }) {
                    CLAY_TEXT(CLAY_STRING("Zuma Deluxe - Fatal Error"), {
                        .fontId = ZC_FONT_TITLE_BOLD, .fontSize = 15, .textColor = pal.text_pri, .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                    CLAY_TEXT(CLAY_STRING("Crash log written to crash.txt. Copy report or file an issue below."), {
                        .fontId = ZC_FONT_REGULAR, .fontSize = 12, .textColor = pal.text_sec, .wrapMode = CLAY_TEXT_WRAP_WORDS
                    });
                }
                CLAY(CLAY_ID("ZER_EdBadge"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIXED(22) },
                        .padding = { 7, 7, 0, 0 },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = pal.badge_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = pal.badge_bd }
                }) {
                    CLAY_TEXT(zer_cs(ed_badge), {
                        .fontId = ZC_FONT_BOLD, .fontSize = 11, .textColor = pal.badge_fg, .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
            }

            /* 2. Classic Checker GroupBox: Crash & Fault Summary (balanced per-line rows) */
            CLAY(CLAY_ID("ZER_GroupSummary"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .padding = { 14, 14, 14, 10 },
                    .childGap = 3
                },
                .backgroundColor = pal.bg,
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = pal.border }
            }) {
                zer_declare_group_title(0, "Crash & Fault Summary", &pal);
                zer_declare_summary_row(0, "Error:",     use_title,   pal.error,    true,  &pal);
                zer_declare_summary_row(1, "Summary:",   use_summary, pal.text_pri, false, &pal);
                zer_declare_summary_row(2, "Saved Log:", use_path,    pal.text_sec, false, &pal);
            }

            /* 3. Classic Checker GroupBox wrapping 1:1 DIAGNOSTIC CONSOLE */
            CLAY(CLAY_ID("ZER_GroupDiag"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .padding = { 12, 12, 14, 10 }
                },
                .backgroundColor = pal.bg,
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = pal.border }
            }) {
                zer_declare_group_title(1, "Diagnostic Report (crash.txt)", &pal);

                CLAY(CLAY_ID("ZCConsoleFrame"), {
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                        .padding = { 6, 6, 5, 5 },
                        .childGap = 3
                    },
                    .backgroundColor = pal.con_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = pal.con_bd }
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
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) }
                            },
                            .clip = {
                                .horizontal = true,
                                .vertical = true,
                                .childOffset = { -scroll_x, -scroll_y }
                            }
                        }) {
                            CLAY(CLAY_ID("ZCConsoleInner"), {
                                .layout = {
                                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                    .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) },
                                    .padding = { 2, 6, 1, 2 },
                                    .childGap = 2
                                }
                            }) {
                                for (int i = 0; i < line_cnt; ++i) {
                                    CLAY(CLAY_IDI("ZCLogLine", i), {
                                        .layout = {
                                            .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIXED(16) },
                                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                        }
                                    }) {
                                        CLAY_TEXT(zer_cs(lines[i][0] ? lines[i] : " "), {
                                            .textColor = zer_log_line_color(lines[i], &pal),
                                            .fontSize = 12, .fontId = ZC_FONT_MONO_REGULAR,
                                            .wrapMode = CLAY_TEXT_WRAP_NONE
                                        });
                                    }
                                }
                            }
                        }

                        /* Console Vertical Scrollbar (6px 1:1 Diagnostic Console) */
                        CLAY(CLAY_ID("ZCConVSBTrack"), {
                            .layout = {
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .sizing = { CLAY_SIZING_FIXED(6), CLAY_SIZING_GROW(0) }
                            },
                            .backgroundColor = pal.sb_track_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(3),
                            .clip = { .vertical = true, .horizontal = true }
                        }) {
                            if (v_thumb_y > 0.5f) {
                                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(6), CLAY_SIZING_FIXED(v_thumb_y) } } }) {}
                            }
                            CLAY(CLAY_ID("ZCConVSBThumb"), {
                                .layout = { .sizing = { CLAY_SIZING_FIXED(6), CLAY_SIZING_FIXED(v_thumb_h) } },
                                .backgroundColor = v_thumb_hov ? pal.sb_thumb_hov : pal.sb_thumb,
                                .cornerRadius = CLAY_CORNER_RADIUS(3)
                            }) {}
                        }
                    }

                    /* Console Horizontal Scrollbar (6px 1:1 Diagnostic Console) */
                    CLAY(CLAY_ID("ZCConHSBRow"), {
                        .layout = {
                            .layoutDirection = CLAY_LEFT_TO_RIGHT,
                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(6) },
                            .childGap = 4
                        }
                    }) {
                        CLAY(CLAY_ID("ZCConHSBTrack"), {
                            .layout = {
                                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(6) }
                            },
                            .backgroundColor = pal.sb_track_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(3),
                            .clip = { .vertical = true, .horizontal = true }
                        }) {
                            if (h_thumb_x > 0.5f) {
                                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(h_thumb_x), CLAY_SIZING_FIXED(6) } } }) {}
                            }
                            CLAY(CLAY_ID("ZCConHSBThumb"), {
                                .layout = { .sizing = { CLAY_SIZING_FIXED(h_thumb_w), CLAY_SIZING_FIXED(6) } },
                                .backgroundColor = h_thumb_hov ? pal.sb_thumb_hov : pal.sb_thumb,
                                .cornerRadius = CLAY_CORNER_RADIUS(3)
                            }) {}
                        }
                        CLAY(CLAY_ID("ZCConSBCorner"), {
                            .layout = { .sizing = { CLAY_SIZING_FIXED(6), CLAY_SIZING_FIXED(6) } },
                            .backgroundColor = pal.sb_track_bg,
                            .cornerRadius = CLAY_CORNER_RADIUS(2)
                        }) {}
                    }
                }
            }

            /* 4. Classic Checker Footer Buttons */
            CLAY(CLAY_ID("ZER_Footer"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(26) },
                    .childGap = 8,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                Clay_Color cpy_bg = (ptr_down && copy_hov) ? pal.btn_down_bg : (copy_hov ? pal.btn_hov_bg : pal.btn_def_bg);
                Clay_Color cpy_bd = (ptr_down && copy_hov) ? pal.btn_hov_bd  : (copy_hov ? pal.btn_hov_bd : pal.btn_def_bd);
                Clay_Color gh_bg  = (ptr_down && gh_hov)   ? pal.btn_down_bg : (gh_hov   ? pal.btn_hov_bg : pal.btn_def_bg);
                Clay_Color gh_bd  = (gh_hov && !ptr_down)  ? pal.btn_pri_hov_bd : pal.btn_pri_bd;
                Clay_Color gl_bg  = (ptr_down && gl_hov)   ? pal.btn_down_bg : (gl_hov   ? pal.btn_hov_bg : pal.btn_def_bg);
                Clay_Color gl_bd  = (gl_hov && !ptr_down)  ? pal.btn_pri_hov_bd : pal.btn_pri_bd;
                Clay_Color cls_bg = (ptr_down && close_hov)? pal.btn_down_bg : (close_hov? pal.btn_hov_bg : pal.btn_def_bg);
                Clay_Color cls_bd = (ptr_down && close_hov)? pal.btn_hov_bd  : (close_hov? pal.btn_hov_bd : pal.btn_def_bd);

                CLAY(CLAY_ID("ZER_BtnCopy"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(104), CLAY_SIZING_FIXED(26) }, .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER } },
                    .backgroundColor = cpy_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = cpy_bd }
                }) {
                    CLAY_TEXT(just_copied ? CLAY_STRING("Copied!") : CLAY_STRING("Copy Report"), {
                        .fontId = ZC_FONT_BOLD, .fontSize = 12,
                        .textColor = just_copied ? pal.success : pal.btn_txt,
                        .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
                CLAY(CLAY_ID("ZER_BtnGitHub"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(134), CLAY_SIZING_FIXED(26) }, .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER } },
                    .backgroundColor = gh_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = gh_bd }
                }) {
                    CLAY_TEXT(CLAY_STRING("Report on GitHub"), {
                        .fontId = ZC_FONT_BOLD, .fontSize = 12, .textColor = pal.btn_txt, .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
                CLAY(CLAY_ID("ZER_BtnGitLab"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(132), CLAY_SIZING_FIXED(26) }, .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER } },
                    .backgroundColor = gl_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = gl_bd }
                }) {
                    CLAY_TEXT(CLAY_STRING("Report on GitLab"), {
                        .fontId = ZC_FONT_BOLD, .fontSize = 12, .textColor = pal.btn_txt, .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
                CLAY(CLAY_ID("ZER_BtnClose"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(74), CLAY_SIZING_FIXED(26) }, .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER } },
                    .backgroundColor = cls_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = cls_bd }
                }) {
                    CLAY_TEXT(CLAY_STRING("Close"), {
                        .fontId = ZC_FONT_BOLD, .fontSize = 12, .textColor = pal.btn_txt, .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
            }
        }

        Clay_RenderCommandArray cmds = Clay_EndLayout(0.016f);
        {
            Clay_ElementData edV  = Clay_GetElementData(CLAY_ID("ZCConsoleBox"));
            Clay_ElementData edI  = Clay_GetElementData(CLAY_ID("ZCConsoleInner"));
            Clay_ElementData edVT = Clay_GetElementData(CLAY_ID("ZCConVSBTrack"));
            Clay_ElementData edHT = Clay_GetElementData(CLAY_ID("ZCConHSBTrack"));
            if (edV.found)  { view_w = edV.boundingBox.width; view_h = edV.boundingBox.height; }
            if (edI.found)  { content_w = edI.boundingBox.width; content_h = edI.boundingBox.height; }
            if (edVT.found) { v_track_h = edVT.boundingBox.height; }
            if (edHT.found) { h_track_w = edHT.boundingBox.width; }
        }

        if (clicked) {
            if (zer_pt_hit(CLAY_ID("ZER_BtnCopy"), click_x, click_y)) {
                SDL_SetClipboardText(use_report);
                copied_until_ms = SDL_GetTicks() + 2000u;
            } else if (zer_pt_hit(CLAY_ID("ZER_BtnGitHub"), click_x, click_y)) {
                if (zer_open_issue_url(use_title, use_summary, use_report, is_lite, true)) {
                    SDL_SetClipboardText(use_report);
                    copied_until_ms = SDL_GetTicks() + 2000u;
                }
            } else if (zer_pt_hit(CLAY_ID("ZER_BtnGitLab"), click_x, click_y)) {
                if (zer_open_issue_url(use_title, use_summary, use_report, is_lite, false)) {
                    SDL_SetClipboardText(use_report);
                    copied_until_ms = SDL_GetTicks() + 2000u;
                }
            } else if (zer_pt_hit(CLAY_ID("ZER_BtnClose"), click_x, click_y)) {
                done = true;
            }
        }

        zc_clay_gles_render_commands(cmds);
        const char *cap_ppm = getenv("ZC_ERROR_UI_CAPTURE_PPM");
        if (cap_ppm && cap_ppm[0] && frame_no == 1) {
            glFinish();
            int cap_w = dw, cap_h = dh;
            if (cap_w > 0 && cap_h > 0) {
                uint8_t *rgba = (uint8_t *)malloc((size_t)cap_w * (size_t)cap_h * 4u);
                if (rgba) {
                    glReadPixels(0, 0, cap_w, cap_h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
                    FILE *pf = fopen(cap_ppm, "wb");
                    if (pf) {
                        fprintf(pf, "P6\n%d %d\n255\n", cap_w, cap_h);
                        uint8_t *row_rgb = (uint8_t *)malloc((size_t)cap_w * 3u);
                        if (row_rgb) {
                            for (int y = cap_h - 1; y >= 0; --y) {
                                const uint8_t *src = rgba + (size_t)y * (size_t)cap_w * 4u;
                                for (int x = 0; x < cap_w; ++x) {
                                    row_rgb[x * 3 + 0] = src[x * 4 + 0];
                                    row_rgb[x * 3 + 1] = src[x * 4 + 1];
                                    row_rgb[x * 3 + 2] = src[x * 4 + 2];
                                }
                                fwrite(row_rgb, 1, (size_t)cap_w * 3u, pf);
                            }
                            free(row_rgb);
                        }
                        fclose(pf);
                    }
                    free(rgba);
                }
            }
            done = true;
        }
        zc_clay_gles_end_frame();
        if (frame_no == 0 && !(cap_ppm && cap_ppm[0])) {
            SDL_ShowWindow(win);
            SDL_RaiseWindow(win);
        }
        if (clicked) {
            followup_frames = 1;
        } else if (followup_frames > 0) {
            followup_frames--;
        }
        frame_no++;
    }

    if (cur_arrow) SDL_FreeCursor(cur_arrow);
    if (cur_hand)  SDL_FreeCursor(cur_hand);
    zc_clay_gles_shutdown();
    SDL_GL_DeleteContext(gl_ctx);
    SDL_DestroyWindow(win);
    free(lines);
}
