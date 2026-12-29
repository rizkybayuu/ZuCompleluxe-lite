/* zumaerrorreport.c - Hybrid Checker + DIAGNOSTIC CONSOLE Clay Error & Crash Reporter
 *
 * Replaces Zuma Deluxe's legacy SEH/MessageBox fatal error dialogs with an
 * adaptive Dark/Light Win32 + nicbarker/clay dialog anchored to zumadllchecker.dll's
 * GroupBox & button chrome, while rendering the inner diagnostic log viewport
 * 1:1 like DIAGNOSTIC CONSOLE (JetBrains Mono + syntax colors + 2-axis 6px scrollbars).
 * WinXP SP3+ ABI compatible.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CLAY_IMPLEMENTATION
#include "app/clay.h"
#include "zuma_conf_path.h"
#include "zumaerrorreport.h"

#ifndef ZUCOMPLELUXE_VERSION
#define ZUCOMPLELUXE_VERSION "v0.9.0.1"
#endif

#if defined(__GNUC__) && defined(__i386__)
#define ZER_ALIGN_STACK __attribute__((force_align_arg_pointer))
#else
#define ZER_ALIGN_STACK
#endif

#define ZER_CLIENT_W        656
#define ZER_CLIENT_H        540
#define ZER_MAX_LINES       256
#define ZER_LINE_CAP        512
#define ZER_LINE_H          16

#define IDR_FONT_JETBRAINS_REG 105
#define IDR_FONT_JETBRAINS_BLD 106
#define IDT_ZER_COPIED      1

#ifdef ZUCOMPLELUXE_LITE
#define ZER_GITHUB_NEW_ISSUE_URL "https://github.com/rizkybayuu/ZuCompleluxe-lite/issues/new"
#define ZER_GITLAB_NEW_ISSUE_URL "https://gitlab.com/rizkybayuu/ZuCompleluxe-lite/-/issues/new"
#define ZER_EDITION_LABEL        "ZuCompleluxe Lite " ZUCOMPLELUXE_VERSION
#else
#define ZER_GITHUB_NEW_ISSUE_URL "https://github.com/rizkybayuu/ZuCompleluxe/issues/new"
#define ZER_GITLAB_NEW_ISSUE_URL "https://gitlab.com/rizkybayuu/ZuCompleluxe/-/issues/new"
#define ZER_EDITION_LABEL        "ZuCompleluxe " ZUCOMPLELUXE_VERSION
#endif

enum {
    ZER_FONT_NORMAL = 0,
    ZER_FONT_BOLD,
    ZER_FONT_TITLE,
    ZER_FONT_MONO,
    ZER_FONT_MONO_BOLD,
    ZER_FONT_SMALL_BOLD,
    ZER_FONT_COUNT
};

typedef struct {
    /* Outer Anchor: zumadllchecker.dll */
    COLORREF bg;
    COLORREF hdr_bg;
    COLORREF border;
    COLORREF text_pri;
    COLORREF text_sec;
    COLORREF text_dim;
    COLORREF error;
    COLORREF success;
    COLORREF badge_bg;
    COLORREF badge_bd;
    COLORREF badge_fg;
    COLORREF btn_def_bg;
    COLORREF btn_hov_bg;
    COLORREF btn_down_bg;
    COLORREF btn_def_bd;
    COLORREF btn_hov_bd;
    COLORREF btn_pri_bd;
    COLORREF btn_pri_hov_bd;
    COLORREF btn_txt;
    /* Inner Viewport: 1:1 DIAGNOSTIC CONSOLE */
    COLORREF con_bg;
    COLORREF con_bd;
    COLORREF con_red;
    COLORREF con_green;
    COLORREF con_amber;
    COLORREF con_blue;
    COLORREF con_sec;
    COLORREF sb_track;
    COLORREF sb_thumb;
    COLORREF sb_thumb_hov;
} ZerWinPal;

static HINSTANCE g_hInst = NULL;
static HFONT     g_fonts[ZER_FONT_COUNT] = { NULL };
static HANDLE    g_font_mem[2] = { NULL, NULL };
static HDC       g_measure_dc = NULL;
static uint8_t  *g_clay_arena = NULL;
static bool      g_clay_ready = false;

static BOOL      g_isDarkMode = FALSE;
static HWND      g_hWndMain   = NULL;
static bool      g_justCopied = false;
static LONG      g_showing_dialog = 0;
static volatile LONG g_crash_handled = 0;

static char      g_title[160]      = "Fatal Error";
static char      g_summary[320]    = "An unexpected error occurred in Zuma Deluxe.";
static char      g_module_loc[160] = "Zuma.exe";
static char      g_crash_path[MAX_PATH] = "crash.txt";
static char      g_report_buf[16384];
static char    (*g_lines)[ZER_LINE_CAP] = NULL;
static int       g_line_cnt = 0;

/* Scroll & interaction state matching DIAGNOSTIC CONSOLE */
static int       g_scroll_line   = 0;
static int       g_max_scroll_l  = 0;
static int       g_vis_lines     = 10;
static int       g_scroll_x      = 0;
static int       g_max_scroll_x  = 0;
static int       g_view_w        = 300;
static bool      g_drag_v        = false;
static bool      g_drag_h        = false;
static bool      g_drag_pan      = false;
static bool      g_pan_moved     = false;
static bool      g_mouse_down    = false;
static int       g_pan_last_x    = 0;
static int       g_pan_last_y    = 0;
static int       g_pan_accum_y   = 0;
static int       g_drag_start_pt = 0;
static int       g_drag_start_val = 0;
static int       g_mouse_x       = -1;
static int       g_mouse_y       = -1;

static RECT      g_rc_con_frame  = {0};
static RECT      g_rc_v_track    = {0};
static RECT      g_rc_v_thumb    = {0};
static RECT      g_rc_h_track    = {0};
static RECT      g_rc_h_thumb    = {0};
static RECT      g_rc_btn_copy   = {0};
static RECT      g_rc_btn_github = {0};
static RECT      g_rc_btn_gitlab = {0};
static RECT      g_rc_btn_close  = {0};

typedef LPTOP_LEVEL_EXCEPTION_FILTER (WINAPI *fSetUnhandledExceptionFilter)(LPTOP_LEVEL_EXCEPTION_FILTER);
typedef int (WINAPI *fMessageBoxA)(HWND, LPCSTR, LPCSTR, UINT);

static fSetUnhandledExceptionFilter g_real_SetUEF    = NULL;
static fMessageBoxA                 g_real_MessageBoxA = NULL;
static int                          g_hooks_installed  = 0;

typedef int (__cdecl *ZdcIsModuleEnabledFn)(const char *);

/* ------------------------------ Helpers & Theme ------------------------------ */

static int zer_strcasestr_pos(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return -1;
    size_t nlen = strlen(needle);
    for (size_t i = 0; hay[i]; ++i) {
        size_t j = 0;
        while (j < nlen && hay[i + j]) {
            char a = hay[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a += ('a' - 'A');
            if (b >= 'A' && b <= 'Z') b += ('a' - 'A');
            if (a != b) break;
            ++j;
        }
        if (j == nlen) return (int)i;
    }
    return -1;
}

static bool zer_pt_in_rc(const RECT *rc, int x, int y) {
    return (x >= rc->left && x < rc->right && y >= rc->top && y < rc->bottom);
}

static bool zer_get_exe_dir(char *out, size_t cap) {
    if (!out || cap < 4) return false;
    zuma_get_game_dir(out, cap);
    if (!out[0]) {
        snprintf(out, cap, ".");
        return false;
    }
    return true;
}

static int zer_is_module_enabled(void) {
    HMODULE hZdc = GetModuleHandleA("zumadllchecker.dll");
    if (hZdc) {
        ZdcIsModuleEnabledFn fn = (ZdcIsModuleEnabledFn)(uintptr_t)GetProcAddress(hZdc, "ZDC_IsModuleEnabled");
        if (fn && !fn("zumaerrorreport.dll")) return 0;
    }
    char conf[MAX_PATH];
    zuma_conf_resolve_read(conf, sizeof(conf));
    if (conf[0] && GetFileAttributesA(conf) != INVALID_FILE_ATTRIBUTES) {
        if (GetPrivateProfileIntA("Sidecars", "zumaerrorreport.dll", 1, conf) == 0) {
            return 0;
        }
    }
    return 1;
}

static BOOL zer_detect_system_dark_mode(void) {
    HKEY hKey = NULL;
    DWORD val = 1, sz = sizeof(val);
    if (RegOpenKeyExA(HKEY_CURRENT_USER,
                      "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        if (RegQueryValueExA(hKey, "AppsUseLightTheme", NULL, NULL, (LPBYTE)&val, &sz) == ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return (val == 0) ? TRUE : FALSE;
        }
        RegCloseKey(hKey);
    }
    return FALSE;
}

static void zer_apply_dwm_titlebar(HWND hwnd, BOOL isDark) {
    typedef HRESULT (WINAPI *PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
    HMODULE hDwm = LoadLibraryA("dwmapi.dll");
    if (!hDwm) return;
    PFN_DwmSetWindowAttribute fn =
        (PFN_DwmSetWindowAttribute)(uintptr_t)GetProcAddress(hDwm, "DwmSetWindowAttribute");
    if (fn) {
        BOOL useDark = isDark;
        fn(hwnd, 20, &useDark, sizeof(useDark));
        fn(hwnd, 19, &useDark, sizeof(useDark));
    }
    FreeLibrary(hDwm);
}

static void zer_get_palette(BOOL dark, ZerWinPal *p) {
    if (dark) {
        p->bg             = RGB(32,  32,  36);
        p->hdr_bg         = RGB(38,  38,  44);
        p->border         = RGB(65,  65,  72);
        p->text_pri       = RGB(235, 235, 240);
        p->text_sec       = RGB(160, 160, 168);
        p->text_dim       = RGB(130, 130, 138);
        p->error          = RGB(248, 113, 113);
        p->success        = RGB(74,  222, 128);
        p->badge_bg       = RGB(45,  25,  25);
        p->badge_bd       = RGB(160, 45,  45);
        p->badge_fg       = RGB(239, 68,  68);
        p->btn_def_bg     = RGB(45,  45,  48);
        p->btn_hov_bg     = RGB(55,  55,  60);
        p->btn_down_bg    = RGB(35,  35,  38);
        p->btn_def_bd     = RGB(75,  75,  82);
        p->btn_hov_bd     = RGB(100, 100, 108);
        p->btn_pri_bd     = RGB(0,   120, 215);
        p->btn_pri_hov_bd = RGB(30,  144, 255);
        p->btn_txt        = RGB(240, 240, 245);
        /* 1:1 DIAGNOSTIC CONSOLE (Dark) */
        p->con_bg         = RGB(18,  20,  25);
        p->con_bd         = RGB(42,  48,  60);
        p->con_red        = RGB(224, 108, 117);
        p->con_green      = RGB(152, 195, 121);
        p->con_amber      = RGB(229, 192, 123);
        p->con_blue       = RGB(97,  175, 239);
        p->con_sec        = RGB(160, 168, 182);
        p->sb_track       = RGB(25,  28,  35);
        p->sb_thumb       = RGB(65,  75,  90);
        p->sb_thumb_hov   = RGB(95,  105, 125);
    } else {
        p->bg             = RGB(240, 240, 240);
        p->hdr_bg         = RGB(255, 255, 255);
        p->border         = RGB(180, 180, 185);
        p->text_pri       = RGB(20,  20,  20);
        p->text_sec       = RGB(105, 105, 112);
        p->text_dim       = RGB(130, 130, 135);
        p->error          = RGB(220, 38,  38);
        p->success        = RGB(22,  128, 61);
        p->badge_bg       = RGB(254, 242, 242);
        p->badge_bd       = RGB(239, 68,  68);
        p->badge_fg       = RGB(220, 38,  38);
        p->btn_def_bg     = RGB(240, 240, 243);
        p->btn_hov_bg     = RGB(229, 231, 236);
        p->btn_down_bg    = RGB(204, 206, 212);
        p->btn_def_bd     = RGB(180, 180, 185);
        p->btn_hov_bd     = RGB(160, 160, 165);
        p->btn_pri_bd     = RGB(0,   102, 204);
        p->btn_pri_hov_bd = RGB(0,   102, 204);
        p->btn_txt        = RGB(20,  20,  25);
        /* 1:1 DIAGNOSTIC CONSOLE (Light) */
        p->con_bg         = RGB(244, 246, 250);
        p->con_bd         = RGB(218, 222, 230);
        p->con_red        = RGB(185, 45,  40);
        p->con_green      = RGB(22,  125, 50);
        p->con_amber      = RGB(175, 110, 10);
        p->con_blue       = RGB(24,  90,  175);
        p->con_sec        = RGB(85,  92,  105);
        p->sb_track       = RGB(232, 236, 242);
        p->sb_thumb       = RGB(175, 182, 195);
        p->sb_thumb_hov   = RGB(140, 148, 160);
    }
}

static COLORREF zer_log_line_color(const char *s, const ZerWinPal *th) {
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

static void zer_split_report_lines(const char *report) {
    if (!g_lines) {
        g_lines = (char (*)[ZER_LINE_CAP])calloc(ZER_MAX_LINES, sizeof(*g_lines));
    }
    g_line_cnt = 0;
    if (!g_lines || !report) return;
    const char *p = report;
    while (*p && g_line_cnt < ZER_MAX_LINES) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len > 0 && p[len - 1] == '\r') len--;
        if (len >= ZER_LINE_CAP) len = ZER_LINE_CAP - 1;
        memcpy(g_lines[g_line_cnt], p, len);
        g_lines[g_line_cnt][len] = '\0';
        g_line_cnt++;
        if (!nl) break;
        p = nl + 1;
    }
}

static void zer_to_crlf(const char *src, char *dst, size_t cap) {
    size_t j = 0;
    if (!src || !dst || cap < 2) return;
    for (size_t i = 0; src[i] && j + 3 < cap; ++i) {
        if (src[i] == '\n' && (i == 0 || src[i - 1] != '\r')) {
            dst[j++] = '\r';
            dst[j++] = '\n';
        } else {
            dst[j++] = src[i];
        }
    }
    dst[j] = '\0';
}

static size_t zer_url_encoded_char_len(unsigned char c) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~' || c == ' ') {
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
        unsigned char c = (unsigned char)src[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            dst[j++] = (char)c;
        } else if (c == ' ') {
            dst[j++] = '+';
        } else {
            dst[j++] = '%';
            dst[j++] = hex[(c >> 4) & 0xF];
            dst[j++] = hex[c & 0xF];
        }
    }
    dst[j] = '\0';
}

static void zer_copy_to_clipboard(HWND hwnd, const char *text) {
    if (!text) return;
    char *crlf = (char *)malloc(24576);
    const char *use = text;
    if (crlf) {
        zer_to_crlf(text, crlf, 24576);
        use = crlf;
    }
    size_t len = strlen(use);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, len + 1);
    if (hMem) {
        void *ptr = GlobalLock(hMem);
        if (ptr) {
            memcpy(ptr, use, len + 1);
            GlobalUnlock(hMem);
            if (OpenClipboard(hwnd)) {
                EmptyClipboard();
                if (!SetClipboardData(CF_TEXT, hMem)) {
                    GlobalFree(hMem);
                }
                CloseClipboard();
                if (crlf) free(crlf);
                return;
            }
        }
        GlobalFree(hMem);
    }
    if (crlf) free(crlf);
}

static bool zer_open_issue_url(HWND hwnd, bool is_github) {
    DWORD os_maj = (DWORD)(GetVersion() & 0xFFu);
    size_t max_url_bytes = (os_maj < 6u) ? 2000u : 7600u;

    const char *base_url = is_github ? ZER_GITHUB_NEW_ISSUE_URL : ZER_GITLAB_NEW_ISSUE_URL;
    const char *q_prefix = is_github ? "?title=" : "?issue[title]=";
    const char *q_mid    = is_github ? "&body="  : "&issue[description]=";

    char raw_title[180];
    snprintf(raw_title, sizeof(raw_title), "[Crash Report] %s (%s)",
             g_title[0] ? g_title : "Fatal Error", ZER_EDITION_LABEL);

    char enc_title[600];
    zer_url_encode(raw_title, enc_title, sizeof(enc_title));

    char md_head[768];
    snprintf(md_head, sizeof(md_head),
             "### Environment\n"
             "- **Edition**: %s\n"
             "- **Platform**: Windows\n"
             "- **Module/Location**: `%s`\n\n"
             "### Summary\n%s\n\n"
             "### Crash Log (`crash.txt`)\n```\n",
             ZER_EDITION_LABEL,
             g_module_loc[0] ? g_module_loc : "Unknown",
             g_summary);
    const char *md_tail = "\n```\n";

    size_t url_fixed = strlen(base_url) + strlen(q_prefix) + strlen(enc_title) + strlen(q_mid)
                     + zer_url_encoded_len(md_head) + zer_url_encoded_len(md_tail);
    size_t avail_enc = (max_url_bytes > url_fixed) ? (max_url_bytes - url_fixed) : 0u;

    const char *trunc_notice = "\n... (truncated due to URL limit - full crash.txt copied to clipboard)";
    size_t report_full_len = strlen(g_report_buf);
    size_t raw_len = report_full_len;
    bool was_truncated = false;

    if (zer_url_encoded_len(g_report_buf) > avail_enc) {
        was_truncated = true;
        size_t notice_enc = zer_url_encoded_len(trunc_notice);
        size_t report_budget = (avail_enc > notice_enc) ? (avail_enc - notice_enc) : 0u;
        size_t enc = 0u;
        raw_len = 0u;
        while (g_report_buf[raw_len]) {
            size_t cl = zer_url_encoded_char_len((unsigned char)g_report_buf[raw_len]);
            if (enc + cl > report_budget) break;
            enc += cl;
            raw_len++;
        }
        while (raw_len > 0u && ((unsigned char)g_report_buf[raw_len] & 0xC0u) == 0x80u) {
            raw_len--;
        }
        size_t search_start = (raw_len > 120u) ? (raw_len - 120u) : 0u;
        for (size_t k = raw_len; k > search_start; --k) {
            if (g_report_buf[k - 1u] == '\n') {
                raw_len = k - 1u;
                break;
            }
        }
    }

    size_t head_len = strlen(md_head);
    size_t notice_len = was_truncated ? strlen(trunc_notice) : 0u;
    size_t tail_len = strlen(md_tail);
    size_t raw_desc_cap = head_len + raw_len + notice_len + tail_len + 1u;
    size_t enc_desc_cap = max_url_bytes + 512u;
    size_t url_cap = strlen(base_url) + strlen(q_prefix) + strlen(enc_title) + strlen(q_mid) + enc_desc_cap + 64u;

    char *raw_desc = (char *)malloc(raw_desc_cap);
    char *enc_desc = (char *)malloc(enc_desc_cap);
    char *url      = (char *)malloc(url_cap);
    if (!raw_desc || !enc_desc || !url) {
        free(raw_desc);
        free(enc_desc);
        free(url);
        return false;
    }

    snprintf(raw_desc, raw_desc_cap, "%s%.*s%s%s",
             md_head,
             (int)raw_len, g_report_buf,
             was_truncated ? trunc_notice : "",
             md_tail);

    zer_url_encode(raw_desc, enc_desc, enc_desc_cap);
    snprintf(url, url_cap, "%s%s%s%s%s",
             base_url, q_prefix, enc_title, q_mid, enc_desc);

    if (was_truncated && hwnd) {
        zer_copy_to_clipboard(hwnd, g_report_buf);
    }

    ShellExecuteA(NULL, "open", url, NULL, NULL, SW_SHOWNORMAL);

    free(raw_desc);
    free(enc_desc);
    free(url);
    return was_truncated;
}

static void zer_write_crash_file(const char *report) {
    char dir[MAX_PATH];
    zer_get_exe_dir(dir, sizeof(dir));
    snprintf(g_crash_path, sizeof(g_crash_path), "%s\\crash.txt", dir);
    FILE *fp = fopen(g_crash_path, "wb");
    if (fp) {
        fwrite(report, 1, strlen(report), fp);
        fclose(fp);
    }
}

/* ------------------------------ Embedded Fonts & Clay GDI ------------------------------ */

static void zer_load_font_rc(int res_id, int slot) {
    HMODULE mod = g_hInst ? g_hInst : GetModuleHandleA("zumaerrorreport.dll");
    if (!mod) return;
    HRSRC hr = FindResourceA(mod, MAKEINTRESOURCEA(res_id), RT_RCDATA);
    if (!hr) return;
    HGLOBAL hg = LoadResource(mod, hr);
    if (!hg) return;
    DWORD sz = SizeofResource(mod, hr);
    void *ptr = LockResource(hg);
    if (ptr && sz > 0) {
        DWORD n = 0;
        HANDLE h = AddFontMemResourceEx(ptr, sz, NULL, &n);
        if (h) g_font_mem[slot] = h;
    }
}

static void zer_ensure_fonts(void) {
    if (g_fonts[ZER_FONT_NORMAL]) return;
    zer_load_font_rc(IDR_FONT_JETBRAINS_REG, 0);
    zer_load_font_rc(IDR_FONT_JETBRAINS_BLD, 1);

    /* Outer Checker UI sans fonts matching zumadllchecker.dll */
    g_fonts[ZER_FONT_NORMAL] = CreateFontA(
        -12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_fonts[ZER_FONT_BOLD] = CreateFontA(
        -12, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_fonts[ZER_FONT_TITLE] = CreateFontA(
        -15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_fonts[ZER_FONT_MONO] = CreateFontA(
        -12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, "JetBrains Mono");
    g_fonts[ZER_FONT_MONO_BOLD] = CreateFontA(
        -12, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, "JetBrains Mono");
    g_fonts[ZER_FONT_SMALL_BOLD] = CreateFontA(
        -11, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
}

static void zer_destroy_fonts(void) {
    for (int i = 0; i < ZER_FONT_COUNT; ++i) {
        if (g_fonts[i]) {
            DeleteObject(g_fonts[i]);
            g_fonts[i] = NULL;
        }
    }
    for (int i = 0; i < 2; ++i) {
        if (g_font_mem[i]) {
            RemoveFontMemResourceEx(g_font_mem[i]);
            g_font_mem[i] = NULL;
        }
    }
    if (g_measure_dc) { DeleteDC(g_measure_dc); g_measure_dc = NULL; }
    if (g_clay_arena) {
        Clay_SetCurrentContext(NULL);
        free(g_clay_arena);
        g_clay_arena = NULL;
        g_clay_ready = false;
    }
    if (g_lines) {
        free(g_lines);
        g_lines = NULL;
        g_line_cnt = 0;
    }
}

static inline Clay_Color zer_clay_col(COLORREF col, uint8_t a) {
    return (Clay_Color){ (float)GetRValue(col), (float)GetGValue(col), (float)GetBValue(col), (float)a };
}

static inline Clay_String zer_clay_str(const char *s) {
    Clay_String str;
    str.isStaticallyAllocated = false;
    str.chars = (s != NULL) ? s : "";
    str.length = (s != NULL) ? (int32_t)strlen(s) : 0;
    return str;
}

static inline RECT zer_clay_rect(Clay_ElementId id, int dx, int dy, int dw, int dh) {
    Clay_ElementData d = Clay_GetElementData(id);
    if (d.found) {
        RECT r = {
            (int)(d.boundingBox.x + 0.5f),
            (int)(d.boundingBox.y + 0.5f),
            (int)(d.boundingBox.x + d.boundingBox.width + 0.5f),
            (int)(d.boundingBox.y + d.boundingBox.height + 0.5f)
        };
        return r;
    }
    RECT r = { dx, dy, dx + dw, dy + dh };
    return r;
}

static void zer_clay_err(Clay_ErrorData err) { (void)err; }

static Clay_Dimensions zer_measure_text(Clay_StringSlice text, Clay_TextElementConfig *cfg, void *ud) {
    (void)ud;
    zer_ensure_fonts();
    if (!g_measure_dc) g_measure_dc = CreateCompatibleDC(NULL);
    bool rel = false;
    HDC hdc = g_measure_dc;
    if (!hdc) { hdc = GetDC(NULL); rel = true; }

    uint16_t fid = (cfg && cfg->fontId < ZER_FONT_COUNT) ? cfg->fontId : ZER_FONT_NORMAL;
    HFONT f = g_fonts[fid] ? g_fonts[fid] : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HFONT oldF = (HFONT)SelectObject(hdc, f);
    RECT rc = { 0, 0, 0, 0 };
    if (text.length > 0 && text.chars) {
        DrawTextA(hdc, text.chars, (int)text.length, &rc, DT_CALCRECT | DT_NOPREFIX | DT_SINGLELINE);
    } else {
        DrawTextA(hdc, " ", 1, &rc, DT_CALCRECT | DT_NOPREFIX | DT_SINGLELINE);
        rc.right = rc.left;
    }
    SelectObject(hdc, oldF);
    if (rel) ReleaseDC(NULL, hdc);
    return (Clay_Dimensions){ (float)(rc.right - rc.left), (float)(rc.bottom - rc.top) };
}

static void zer_init_clay(void) {
    if (g_clay_ready) return;
    uint32_t minMem = Clay_MinMemorySize();
    size_t cap = (size_t)minMem + 512u * 1024u;
    g_clay_arena = (uint8_t *)malloc(cap);
    if (!g_clay_arena) return;
    memset(g_clay_arena, 0, cap);
    Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(cap, g_clay_arena);
    Clay_ErrorHandler eh = { zer_clay_err, NULL };
    Clay_Initialize(arena, (Clay_Dimensions){ (float)ZER_CLIENT_W, (float)ZER_CLIENT_H }, eh);
    Clay_SetMeasureTextFunction(zer_measure_text, NULL);
    g_clay_ready = true;
}

static void zer_render_clay_gdi(HDC hdc, Clay_RenderCommandArray cmds) {
    if (!hdc || cmds.length <= 0) return;
    for (int32_t i = 0; i < cmds.length; ++i) {
        Clay_RenderCommand *cmd = &cmds.internalArray[i];
        RECT rc = {
            (int)(cmd->boundingBox.x + 0.5f),
            (int)(cmd->boundingBox.y + 0.5f),
            (int)(cmd->boundingBox.x + cmd->boundingBox.width + 0.5f),
            (int)(cmd->boundingBox.y + cmd->boundingBox.height + 0.5f)
        };
        switch (cmd->commandType) {
        case CLAY_RENDER_COMMAND_TYPE_RECTANGLE: {
            if (cmd->renderData.rectangle.backgroundColor.a <= 0.5f) break;
            COLORREF col = RGB((BYTE)cmd->renderData.rectangle.backgroundColor.r,
                               (BYTE)cmd->renderData.rectangle.backgroundColor.g,
                               (BYTE)cmd->renderData.rectangle.backgroundColor.b);
            HBRUSH hBr = CreateSolidBrush(col);
            float rad = cmd->renderData.rectangle.cornerRadius.topLeft;
            if (rad > 0.0f) {
                HBRUSH oldBr = (HBRUSH)SelectObject(hdc, hBr);
                HPEN oldPen = (HPEN)SelectObject(hdc, GetStockObject(NULL_PEN));
                int d = (int)(rad * 2.0f + 0.5f);
                RoundRect(hdc, rc.left, rc.top, rc.right + 1, rc.bottom + 1, d, d);
                SelectObject(hdc, oldBr);
                SelectObject(hdc, oldPen);
            } else {
                FillRect(hdc, &rc, hBr);
            }
            DeleteObject(hBr);
            break;
        }
        case CLAY_RENDER_COMMAND_TYPE_BORDER: {
            COLORREF col = RGB((BYTE)cmd->renderData.border.color.r,
                               (BYTE)cmd->renderData.border.color.g,
                               (BYTE)cmd->renderData.border.color.b);
            int penW = (int)cmd->renderData.border.width.top;
            if (penW < 1) penW = 1;
            HPEN hPen = CreatePen(PS_SOLID, penW, col);
            HPEN oldPen = (HPEN)SelectObject(hdc, hPen);
            HBRUSH oldBr = (HBRUSH)SelectObject(hdc, GetStockObject(NULL_BRUSH));
            float rad = cmd->renderData.border.cornerRadius.topLeft;
            if (rad > 0.0f) {
                int d = (int)(rad * 2.0f + 0.5f);
                RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, d, d);
            } else {
                Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
            }
            SelectObject(hdc, oldBr);
            SelectObject(hdc, oldPen);
            DeleteObject(hPen);
            break;
        }
        case CLAY_RENDER_COMMAND_TYPE_TEXT: {
            COLORREF col = RGB((BYTE)cmd->renderData.text.textColor.r,
                               (BYTE)cmd->renderData.text.textColor.g,
                               (BYTE)cmd->renderData.text.textColor.b);
            uint16_t fid = (cmd->renderData.text.fontId < ZER_FONT_COUNT) ? cmd->renderData.text.fontId : ZER_FONT_NORMAL;
            HFONT font = g_fonts[fid] ? g_fonts[fid] : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, col);
            HFONT oldFont = (HFONT)SelectObject(hdc, font);
            DrawTextA(hdc, cmd->renderData.text.stringContents.chars,
                      (int)cmd->renderData.text.stringContents.length,
                      &rc, DT_LEFT | DT_TOP | DT_NOPREFIX | DT_SINGLELINE | DT_NOCLIP);
            SelectObject(hdc, oldFont);
            break;
        }
        case CLAY_RENDER_COMMAND_TYPE_SCISSOR_START: {
            HRGN rgn = CreateRectRgn(rc.left, rc.top, rc.right, rc.bottom);
            SelectClipRgn(hdc, rgn);
            DeleteObject(rgn);
            break;
        }
        case CLAY_RENDER_COMMAND_TYPE_SCISSOR_END:
            SelectClipRgn(hdc, NULL);
            break;
        default:
            break;
        }
    }
}

static void zer_draw_checker_btn(HDC hdc, const RECT *rc, const char *label,
                                 bool primary, bool hovered, bool down, const ZerWinPal *th) {
    COLORREF bg = (down && hovered) ? th->btn_down_bg : (hovered ? th->btn_hov_bg : th->btn_def_bg);
    COLORREF bd = primary
        ? ((hovered && !down) ? th->btn_pri_hov_bd : th->btn_pri_bd)
        : (hovered ? th->btn_hov_bd : th->btn_def_bd);
    COLORREF fg = (strcmp(label, "Copied!") == 0) ? th->success : th->btn_txt;

    HBRUSH hBr = CreateSolidBrush(bg);
    HPEN hPen = CreatePen(PS_SOLID, 1, bd);
    HBRUSH oldBr = (HBRUSH)SelectObject(hdc, hBr);
    HPEN oldPen = (HPEN)SelectObject(hdc, hPen);
    RoundRect(hdc, rc->left, rc->top, rc->right, rc->bottom, 8, 8);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(hBr);
    DeleteObject(hPen);

    HFONT hf = g_fonts[ZER_FONT_BOLD] ? g_fonts[ZER_FONT_BOLD] : g_fonts[ZER_FONT_NORMAL];
    HFONT oldF = (HFONT)SelectObject(hdc, hf);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, fg);
    RECT tr = *rc;
    DrawTextA(hdc, label, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(hdc, oldF);
}

static void zer_declare_group_title(int idx, const char *title, const ZerWinPal *th) {
    CLAY(CLAY_IDI("ZER_GroupTitle", idx), {
        .layout = { .padding = { .left = 4, .right = 4 } },
        .backgroundColor = zer_clay_col(th->bg, 255),
        .floating = {
            .attachTo = CLAY_ATTACH_TO_PARENT,
            .attachPoints = { .element = CLAY_ATTACH_POINT_LEFT_TOP, .parent = CLAY_ATTACH_POINT_LEFT_TOP },
            .offset = { 10.0f, -8.0f },
            .zIndex = 2,
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH
        }
    }) {
        CLAY_TEXT(zer_clay_str(title), CLAY_TEXT_CONFIG({
            .fontId = ZER_FONT_BOLD, .fontSize = 12,
            .textColor = zer_clay_col(th->text_pri, 255), .wrapMode = CLAY_TEXT_WRAP_NONE
        }));
    }
}

static void zer_declare_kv_row(const char *label, const char *value,
                               COLORREF colSec, COLORREF colVal, uint16_t valFont) {
    CLAY_AUTO_ID({
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
            .childGap = 6,
            .childAlignment = { .y = CLAY_ALIGN_Y_TOP }
        }
    }) {
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(66.0f), CLAY_SIZING_FIT(0) } } }) {
            CLAY_TEXT(zer_clay_str(label), CLAY_TEXT_CONFIG({
                .fontId = ZER_FONT_NORMAL, .fontSize = 12,
                .textColor = zer_clay_col(colSec, 255), .wrapMode = CLAY_TEXT_WRAP_NONE
            }));
        }
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } } }) {
            CLAY_TEXT(zer_clay_str(value), CLAY_TEXT_CONFIG({
                .fontId = valFont, .fontSize = 12,
                .textColor = zer_clay_col(colVal, 255), .wrapMode = CLAY_TEXT_WRAP_WORDS
            }));
        }
    }
}

static Clay_RenderCommandArray zer_build_clay_layout(int w, int h, const ZerWinPal *th) {
    zer_init_clay();
    Clay_SetLayoutDimensions((Clay_Dimensions){ (float)w, (float)h });
    Clay_BeginLayout();

    CLAY(CLAY_ID("ZER_Root"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED((float)w), CLAY_SIZING_FIXED((float)h) },
            .padding = { .left = 16, .right = 16, .top = 12, .bottom = 14 },
            .childGap = 12
        },
        .backgroundColor = zer_clay_col(th->bg, 255)
    }) {
        /* 1. Checker Header Banner Strip */
        CLAY(CLAY_ID("ZER_HdrBanner"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .padding = { .left = 12, .right = 12, .top = 9, .bottom = 9 },
                .childGap = 10,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            },
            .backgroundColor = zer_clay_col(th->hdr_bg, 255),
            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = zer_clay_col(th->border, 255) }
        }) {
            CLAY(CLAY_ID("ZER_IconCircle"), {
                .layout = {
                    .sizing = { CLAY_SIZING_FIXED(28), CLAY_SIZING_FIXED(28) },
                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                },
                .backgroundColor = zer_clay_col(th->error, 255),
                .cornerRadius = CLAY_CORNER_RADIUS(14)
            }) {
                CLAY_TEXT(CLAY_STRING("!"), CLAY_TEXT_CONFIG({
                    .fontId = ZER_FONT_TITLE, .fontSize = 15,
                    .textColor = (Clay_Color){ 255, 255, 255, 255 }, .wrapMode = CLAY_TEXT_WRAP_NONE
                }));
            }

            CLAY_AUTO_ID({
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childGap = 2
                }
            }) {
                CLAY_TEXT(CLAY_STRING("Zuma Deluxe - Fatal Error"), CLAY_TEXT_CONFIG({
                    .fontId = ZER_FONT_TITLE, .fontSize = 15,
                    .textColor = zer_clay_col(th->text_pri, 255), .wrapMode = CLAY_TEXT_WRAP_NONE
                }));
                CLAY_TEXT(CLAY_STRING("Crash log written to crash.txt. Copy report or file an issue below."), CLAY_TEXT_CONFIG({
                    .fontId = ZER_FONT_NORMAL, .fontSize = 12,
                    .textColor = zer_clay_col(th->text_sec, 255), .wrapMode = CLAY_TEXT_WRAP_WORDS
                }));
            }

            CLAY(CLAY_ID("ZER_EditionPill"), {
                .layout = {
                    .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIXED(22) },
                    .padding = { .left = 7, .right = 7 },
                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                },
                .backgroundColor = zer_clay_col(th->badge_bg, 255),
                .cornerRadius = CLAY_CORNER_RADIUS(4),
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = zer_clay_col(th->badge_bd, 255) }
            }) {
                CLAY_TEXT(zer_clay_str(ZER_EDITION_LABEL), CLAY_TEXT_CONFIG({
                    .fontId = ZER_FONT_SMALL_BOLD, .fontSize = 11,
                    .textColor = zer_clay_col(th->badge_fg, 255), .wrapMode = CLAY_TEXT_WRAP_NONE
                }));
            }
        }

        /* 2. Classic Checker GroupBox: Crash & Fault Summary (balanced per-line rows) */
        CLAY(CLAY_ID("ZER_GroupSummary"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .padding = { .left = 14, .right = 14, .top = 14, .bottom = 10 },
                .childGap = 3
            },
            .backgroundColor = zer_clay_col(th->bg, 255),
            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = zer_clay_col(th->border, 255) }
        }) {
            zer_declare_group_title(0, "Crash & Fault Summary", th);
            zer_declare_kv_row("Error:",     g_title,      th->text_sec, th->error,    ZER_FONT_BOLD);
            zer_declare_kv_row("Summary:",   g_summary,    th->text_sec, th->text_pri, ZER_FONT_NORMAL);
            zer_declare_kv_row("Location:",  g_module_loc, th->text_sec, th->text_sec, ZER_FONT_NORMAL);
            zer_declare_kv_row("Saved Log:", g_crash_path, th->text_sec, th->text_sec, ZER_FONT_NORMAL);
        }

        /* 3. Classic Checker GroupBox wrapping 1:1 DIAGNOSTIC CONSOLE viewport */
        CLAY(CLAY_ID("ZER_GroupDiag"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                .padding = { .left = 12, .right = 12, .top = 14, .bottom = 10 }
            },
            .backgroundColor = zer_clay_col(th->bg, 255),
            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = zer_clay_col(th->border, 255) }
        }) {
            zer_declare_group_title(1, "Diagnostic Report (crash.txt)", th);
            CLAY(CLAY_ID("ZCConsoleFrame"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) } },
                .backgroundColor = zer_clay_col(th->con_bg, 255),
                .cornerRadius = CLAY_CORNER_RADIUS(4),
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = zer_clay_col(th->con_bd, 255) }
            }) {}
        }

        /* 4. Classic Checker Footer Buttons */
        CLAY_AUTO_ID({
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(26) },
                .childGap = 8,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            CLAY(CLAY_ID("ZER_BtnCopy"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(104), CLAY_SIZING_FIXED(26) } }
            }) {}
            CLAY(CLAY_ID("ZER_BtnGitHub"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(134), CLAY_SIZING_FIXED(26) } }
            }) {}
            CLAY(CLAY_ID("ZER_BtnGitLab"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(132), CLAY_SIZING_FIXED(26) } }
            }) {}
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } } }) {}
            CLAY(CLAY_ID("ZER_BtnClose"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(74), CLAY_SIZING_FIXED(26) } }
            }) {}
        }
    }
    return Clay_EndLayout(0.016f);
}

static void zer_paint_console_contents(HDC mem, const RECT *rc_console_box, const ZerWinPal *th) {
    int log_view_left  = rc_console_box->left + 8;
    int log_view_right = rc_console_box->right - 14;
    int view_w = log_view_right - log_view_left;
    if (view_w < 16) view_w = 16;
    g_view_w = view_w;

    HFONT oldF = (HFONT)SelectObject(mem, g_fonts[ZER_FONT_MONO] ? g_fonts[ZER_FONT_MONO] : (HFONT)GetStockObject(SYSTEM_FIXED_FONT));
    int max_line_w = 0;
    for (int i = 0; i < g_line_cnt; ++i) {
        const char *l = g_lines[i];
        int llen = (int)strlen(l);
        if (llen <= 0) continue;
        SIZE sz = { 0, 0 };
        if (GetTextExtentPoint32A(mem, l, llen, &sz) && sz.cx > max_line_w) {
            max_line_w = sz.cx;
        }
    }

    g_max_scroll_x = (max_line_w > view_w) ? (max_line_w - view_w + 10) : 0;
    if (g_scroll_x > g_max_scroll_x) g_scroll_x = g_max_scroll_x;
    if (g_scroll_x < 0) g_scroll_x = 0;

    RECT rc_log_inner = {
        log_view_left,
        rc_console_box->top + 6,
        log_view_right,
        rc_console_box->bottom - 15
    };
    int max_vis = (rc_log_inner.bottom - rc_log_inner.top) / ZER_LINE_H;
    if (max_vis < 1) max_vis = 1;
    g_vis_lines = max_vis;

    g_max_scroll_l = g_line_cnt - max_vis;
    if (g_max_scroll_l < 0) g_max_scroll_l = 0;
    if (g_scroll_line > g_max_scroll_l) g_scroll_line = g_max_scroll_l;
    if (g_scroll_line < 0) g_scroll_line = 0;

    int saved_dc = SaveDC(mem);
    IntersectClipRect(mem, rc_log_inner.left, rc_log_inner.top, rc_log_inner.right, rc_log_inner.bottom);
    SetBkMode(mem, TRANSPARENT);
    int draw_y = rc_log_inner.top;
    for (int i = g_scroll_line; i < g_line_cnt && i < g_scroll_line + max_vis; ++i) {
        const char *l = g_lines[i];
        SetTextColor(mem, zer_log_line_color(l, th));
        TextOutA(mem, rc_log_inner.left - g_scroll_x, draw_y, l, (int)strlen(l));
        draw_y += ZER_LINE_H;
    }
    RestoreDC(mem, saved_dc);
    SelectObject(mem, oldF);

    /* Vertical 6px Scrollbar Track + Rounded Thumb (Right) */
    int tx = rc_console_box->right - 10;
    int ty = rc_console_box->top + 4;
    int tw = 6;
    int th_px = rc_console_box->bottom - rc_console_box->top - 16;
    if (th_px < 20) th_px = 20;
    g_rc_v_track = (RECT){ tx, ty, tx + tw, ty + th_px };

    HBRUSH br_tr = CreateSolidBrush(th->sb_track);
    FillRect(mem, &g_rc_v_track, br_tr);

    {
        float vratio = (g_line_cnt > max_vis && g_line_cnt > 0) ? ((float)max_vis / (float)g_line_cnt) : 1.0f;
        int thumb_h = (int)(th_px * vratio);
        if (thumb_h < 24) thumb_h = 24;
        if (thumb_h > th_px) thumb_h = th_px;
        int thumb_y = ty;
        if (g_max_scroll_l > 0) {
            thumb_y += (int)((float)g_scroll_line / (float)g_max_scroll_l * (th_px - thumb_h));
        }
        g_rc_v_thumb = (RECT){ tx, thumb_y, tx + tw, thumb_y + thumb_h };
        bool vhov = g_drag_v || zer_pt_in_rc(&g_rc_v_thumb, g_mouse_x, g_mouse_y);
        HBRUSH br_th = CreateSolidBrush(vhov ? th->sb_thumb_hov : th->sb_thumb);
        HBRUSH obr = (HBRUSH)SelectObject(mem, br_th);
        HPEN open = (HPEN)SelectObject(mem, GetStockObject(NULL_PEN));
        RoundRect(mem, g_rc_v_thumb.left, g_rc_v_thumb.top, g_rc_v_thumb.right, g_rc_v_thumb.bottom, 4, 4);
        SelectObject(mem, obr);
        SelectObject(mem, open);
        DeleteObject(br_th);
    }

    /* Horizontal 6px Scrollbar Track + Rounded Thumb (Bottom) */
    int hx = rc_console_box->left + 4;
    int hy = rc_console_box->bottom - 10;
    int hw = (rc_console_box->right - 14) - hx;
    int hh = 6;
    if (hw > 30) {
        g_rc_h_track = (RECT){ hx, hy, hx + hw, hy + hh };
        FillRect(mem, &g_rc_h_track, br_tr);

        int total_cw = view_w + g_max_scroll_x;
        float hratio = (total_cw > 0) ? ((float)view_w / (float)total_cw) : 1.0f;
        int thumb_w = (int)(hw * hratio);
        if (thumb_w < 28) thumb_w = 28;
        if (thumb_w > hw) thumb_w = hw;
        int thumb_x = hx;
        if (g_max_scroll_x > 0) {
            thumb_x += (int)((float)g_scroll_x / (float)g_max_scroll_x * (hw - thumb_w));
        }
        g_rc_h_thumb = (RECT){ thumb_x, hy, thumb_x + thumb_w, hy + hh };
        bool hhov = g_drag_h || zer_pt_in_rc(&g_rc_h_thumb, g_mouse_x, g_mouse_y);
        HBRUSH br_hth = CreateSolidBrush(hhov ? th->sb_thumb_hov : th->sb_thumb);
        HBRUSH obr = (HBRUSH)SelectObject(mem, br_hth);
        HPEN open = (HPEN)SelectObject(mem, GetStockObject(NULL_PEN));
        RoundRect(mem, g_rc_h_thumb.left, g_rc_h_thumb.top, g_rc_h_thumb.right, g_rc_h_thumb.bottom, 4, 4);
        SelectObject(mem, obr);
        SelectObject(mem, open);
        DeleteObject(br_hth);

        RECT corner = { tx, hy, tx + tw, hy + hh };
        FillRect(mem, &corner, br_tr);
    }
    DeleteObject(br_tr);
}

static LRESULT CALLBACK ZER_WndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
    case WM_CREATE:
        g_isDarkMode = zer_detect_system_dark_mode();
        zer_apply_dwm_titlebar(hwnd, g_isDarkMode);
        zer_ensure_fonts();
        return 0;

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lParam;
        mmi->ptMinTrackSize.x = 520;
        mmi->ptMinTrackSize.y = 420;
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_SIZE:
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;

    case WM_SETTINGCHANGE: {
        BOOL newTheme = zer_detect_system_dark_mode();
        if (newTheme != g_isDarkMode) {
            g_isDarkMode = newTheme;
            zer_apply_dwm_titlebar(hwnd, g_isDarkMode);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }

    case WM_TIMER:
        if (wParam == IDT_ZER_COPIED) {
            KillTimer(hwnd, IDT_ZER_COPIED);
            g_justCopied = false;
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        break;

    case WM_MOUSEMOVE: {
        g_mouse_x = (int)(short)LOWORD(lParam);
        g_mouse_y = (int)(short)HIWORD(lParam);
        if (g_drag_v && g_max_scroll_l > 0) {
            int span = (g_rc_v_track.bottom - g_rc_v_track.top) - (g_rc_v_thumb.bottom - g_rc_v_thumb.top);
            if (span > 0) {
                g_scroll_line = g_drag_start_val + ((g_mouse_y - g_drag_start_pt) * g_max_scroll_l) / span;
                if (g_scroll_line < 0) g_scroll_line = 0;
                if (g_scroll_line > g_max_scroll_l) g_scroll_line = g_max_scroll_l;
            }
        } else if (g_drag_h && g_max_scroll_x > 0) {
            int span = (g_rc_h_track.right - g_rc_h_track.left) - (g_rc_h_thumb.right - g_rc_h_thumb.left);
            if (span > 0) {
                g_scroll_x = g_drag_start_val + ((g_mouse_x - g_drag_start_pt) * g_max_scroll_x) / span;
                if (g_scroll_x < 0) g_scroll_x = 0;
                if (g_scroll_x > g_max_scroll_x) g_scroll_x = g_max_scroll_x;
            }
        } else if (g_drag_pan) {
            int dx = g_mouse_x - g_pan_last_x;
            int dy = g_mouse_y - g_pan_last_y;
            if (dx != 0 || dy != 0) g_pan_moved = true;
            if (g_max_scroll_x > 0 && dx != 0) {
                g_scroll_x -= dx;
                if (g_scroll_x < 0) g_scroll_x = 0;
                if (g_scroll_x > g_max_scroll_x) g_scroll_x = g_max_scroll_x;
            }
            if (g_max_scroll_l > 0 && dy != 0) {
                g_pan_accum_y += dy;
                while (g_pan_accum_y >= ZER_LINE_H) {
                    if (g_scroll_line > 0) g_scroll_line--;
                    g_pan_accum_y -= ZER_LINE_H;
                }
                while (g_pan_accum_y <= -ZER_LINE_H) {
                    if (g_scroll_line < g_max_scroll_l) g_scroll_line++;
                    g_pan_accum_y += ZER_LINE_H;
                }
            }
            g_pan_last_x = g_mouse_x;
            g_pan_last_y = g_mouse_y;
        }
        bool over_btn = zer_pt_in_rc(&g_rc_btn_copy, g_mouse_x, g_mouse_y)
                     || zer_pt_in_rc(&g_rc_btn_github, g_mouse_x, g_mouse_y)
                     || zer_pt_in_rc(&g_rc_btn_gitlab, g_mouse_x, g_mouse_y)
                     || zer_pt_in_rc(&g_rc_btn_close, g_mouse_x, g_mouse_y);
        SetCursor(LoadCursorA(NULL, over_btn ? IDC_HAND : IDC_ARROW));
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }

    case WM_LBUTTONDOWN: {
        int x = (int)(short)LOWORD(lParam);
        int y = (int)(short)HIWORD(lParam);
        g_mouse_x = x; g_mouse_y = y;
        g_mouse_down = true;
        SetFocus(hwnd);
        if (zer_pt_in_rc(&g_rc_v_thumb, x, y) && g_max_scroll_l > 0) {
            g_drag_v = true;
            g_drag_start_pt = y;
            g_drag_start_val = g_scroll_line;
            SetCapture(hwnd);
        } else if (zer_pt_in_rc(&g_rc_v_track, x, y) && g_max_scroll_l > 0) {
            if (y < g_rc_v_thumb.top) g_scroll_line -= g_vis_lines;
            else if (y > g_rc_v_thumb.bottom) g_scroll_line += g_vis_lines;
            if (g_scroll_line < 0) g_scroll_line = 0;
            if (g_scroll_line > g_max_scroll_l) g_scroll_line = g_max_scroll_l;
        } else if (zer_pt_in_rc(&g_rc_h_thumb, x, y) && g_max_scroll_x > 0) {
            g_drag_h = true;
            g_drag_start_pt = x;
            g_drag_start_val = g_scroll_x;
            SetCapture(hwnd);
        } else if (zer_pt_in_rc(&g_rc_h_track, x, y) && g_max_scroll_x > 0) {
            if (x < g_rc_h_thumb.left) g_scroll_x -= 120;
            else if (x > g_rc_h_thumb.right) g_scroll_x += 120;
            if (g_scroll_x < 0) g_scroll_x = 0;
            if (g_scroll_x > g_max_scroll_x) g_scroll_x = g_max_scroll_x;
        } else if (zer_pt_in_rc(&g_rc_con_frame, x, y)) {
            g_drag_pan = true;
            g_pan_moved = false;
            g_pan_last_x = x;
            g_pan_last_y = y;
            g_pan_accum_y = 0;
            SetCapture(hwnd);
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }

    case WM_LBUTTONUP: {
        int x = (int)(short)LOWORD(lParam);
        int y = (int)(short)HIWORD(lParam);
        bool was_drag = g_drag_v || g_drag_h || g_pan_moved;
        g_drag_v = false;
        g_drag_h = false;
        g_drag_pan = false;
        g_pan_moved = false;
        g_mouse_down = false;
        if (GetCapture() == hwnd) ReleaseCapture();
        if (!was_drag) {
            if (zer_pt_in_rc(&g_rc_btn_copy, x, y)) {
                zer_copy_to_clipboard(hwnd, g_report_buf);
                g_justCopied = true;
                SetTimer(hwnd, IDT_ZER_COPIED, 2000, NULL);
            } else if (zer_pt_in_rc(&g_rc_btn_github, x, y)) {
                if (zer_open_issue_url(hwnd, true)) {
                    g_justCopied = true;
                    SetTimer(hwnd, IDT_ZER_COPIED, 2000, NULL);
                }
            } else if (zer_pt_in_rc(&g_rc_btn_gitlab, x, y)) {
                if (zer_open_issue_url(hwnd, false)) {
                    g_justCopied = true;
                    SetTimer(hwnd, IDT_ZER_COPIED, 2000, NULL);
                }
            } else if (zer_pt_in_rc(&g_rc_btn_close, x, y)) {
                DestroyWindow(hwnd);
                return 0;
            }
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }

    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        int steps = (delta > 0) ? -3 : 3;
        if (GetKeyState(VK_SHIFT) & 0x8000) {
            g_scroll_x += steps * 24;
            if (g_scroll_x < 0) g_scroll_x = 0;
            if (g_scroll_x > g_max_scroll_x) g_scroll_x = g_max_scroll_x;
        } else {
            g_scroll_line += steps;
            if (g_scroll_line < 0) g_scroll_line = 0;
            if (g_scroll_line > g_max_scroll_l) g_scroll_line = g_max_scroll_l;
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }

    case 0x020E: { /* WM_MOUSEHWHEEL */
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        g_scroll_x += (delta > 0) ? 48 : -48;
        if (g_scroll_x < 0) g_scroll_x = 0;
        if (g_scroll_x > g_max_scroll_x) g_scroll_x = g_max_scroll_x;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }

    case WM_KEYDOWN: {
        switch (wParam) {
        case VK_ESCAPE:
        case VK_RETURN:
            DestroyWindow(hwnd);
            return 0;
        case VK_UP:    if (g_scroll_line > 0) g_scroll_line--; break;
        case VK_DOWN:  if (g_scroll_line < g_max_scroll_l) g_scroll_line++; break;
        case VK_LEFT:  g_scroll_x = (g_scroll_x > 48) ? (g_scroll_x - 48) : 0; break;
        case VK_RIGHT: g_scroll_x += 48; if (g_scroll_x > g_max_scroll_x) g_scroll_x = g_max_scroll_x; break;
        case VK_PRIOR: g_scroll_line = (g_scroll_line > g_vis_lines) ? (g_scroll_line - g_vis_lines) : 0; break;
        case VK_NEXT:  g_scroll_line += g_vis_lines; if (g_scroll_line > g_max_scroll_l) g_scroll_line = g_max_scroll_l; break;
        case VK_HOME:  g_scroll_line = 0; g_scroll_x = 0; break;
        case VK_END:   g_scroll_line = g_max_scroll_l; break;
        default: return 0;
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdcWindow = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w <= 0 || h <= 0) { EndPaint(hwnd, &ps); return 0; }

        HDC hdc = CreateCompatibleDC(hdcWindow);
        HBITMAP hbm = CreateCompatibleBitmap(hdcWindow, w, h);
        HBITMAP oldBm = (HBITMAP)SelectObject(hdc, hbm);

        ZerWinPal th;
        zer_get_palette(g_isDarkMode, &th);

        HBRUSH hBrBg = CreateSolidBrush(th.bg);
        FillRect(hdc, &rc, hBrBg);
        DeleteObject(hBrBg);

        Clay_RenderCommandArray cmds = zer_build_clay_layout(w, h, &th);
        zer_render_clay_gdi(hdc, cmds);

        g_rc_con_frame  = zer_clay_rect(CLAY_ID("ZCConsoleFrame"), 28, 224, w - 56, h - 278);
        g_rc_btn_copy   = zer_clay_rect(CLAY_ID("ZER_BtnCopy"),    16, h - 40, 104, 26);
        g_rc_btn_github = zer_clay_rect(CLAY_ID("ZER_BtnGitHub"),  128, h - 40, 134, 26);
        g_rc_btn_gitlab = zer_clay_rect(CLAY_ID("ZER_BtnGitLab"),  270, h - 40, 132, 26);
        g_rc_btn_close  = zer_clay_rect(CLAY_ID("ZER_BtnClose"),   w - 90, h - 40, 74, 26);

        zer_paint_console_contents(hdc, &g_rc_con_frame, &th);

        zer_draw_checker_btn(hdc, &g_rc_btn_copy, g_justCopied ? "Copied!" : "Copy Report", false,
                             zer_pt_in_rc(&g_rc_btn_copy, g_mouse_x, g_mouse_y), g_mouse_down, &th);
        zer_draw_checker_btn(hdc, &g_rc_btn_github, "Report on GitHub", true,
                             zer_pt_in_rc(&g_rc_btn_github, g_mouse_x, g_mouse_y), g_mouse_down, &th);
        zer_draw_checker_btn(hdc, &g_rc_btn_gitlab, "Report on GitLab", true,
                             zer_pt_in_rc(&g_rc_btn_gitlab, g_mouse_x, g_mouse_y), g_mouse_down, &th);
        zer_draw_checker_btn(hdc, &g_rc_btn_close, "Close", false,
                             zer_pt_in_rc(&g_rc_btn_close, g_mouse_x, g_mouse_y), g_mouse_down, &th);

        BitBlt(hdcWindow, 0, 0, w, h, hdc, 0, 0, SRCCOPY);
        SelectObject(hdc, oldBm);
        DeleteObject(hbm);
        DeleteDC(hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, uMsg, wParam, lParam);
}

static BOOL CALLBACK zer_hide_hwnd_cb(HWND hwnd, LPARAM lp) {
    (void)lp;
    if (IsWindowVisible(hwnd)) {
        ShowWindow(hwnd, SW_HIDE);
    }
    return TRUE;
}

static void zer_run_modal_dialog(void) {
    if (InterlockedCompareExchange(&g_showing_dialog, 1, 0) != 0) return;

    zer_write_crash_file(g_report_buf);
    zer_split_report_lines(g_report_buf);
    g_scroll_line = 0;
    g_scroll_x = 0;

    ReleaseCapture();
    ClipCursor(NULL);
    ShowCursor(TRUE);
    EnumThreadWindows(GetCurrentThreadId(), zer_hide_hwnd_cb, 0);
    {
        MSG qm;
        while (PeekMessageA(&qm, NULL, WM_QUIT, WM_QUIT, PM_REMOVE)) {}
    }

    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = ZER_WndProc;
    wc.hInstance = g_hInst ? g_hInst : GetModuleHandleA(NULL);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hIcon = LoadIconA(GetModuleHandleA(NULL), MAKEINTRESOURCEA(101));
    if (!wc.hIcon) wc.hIcon = LoadIconA(NULL, IDI_ERROR);
    wc.lpszClassName = "ZumaErrorReportClayWnd";
    RegisterClassA(&wc);

    RECT adj = { 0, 0, ZER_CLIENT_W, ZER_CLIENT_H };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    AdjustWindowRect(&adj, style, FALSE);
    int winW = adj.right - adj.left;
    int winH = adj.bottom - adj.top;
    int x = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    g_hWndMain = CreateWindowExA(
        WS_EX_TOPMOST, "ZumaErrorReportClayWnd", "Zuma Deluxe - Fatal Error",
        style | WS_VISIBLE, x, y, winW, winH,
        NULL, NULL, wc.hInstance, NULL);

    if (g_hWndMain) {
        ShowWindow(g_hWndMain, SW_SHOWNORMAL);
        UpdateWindow(g_hWndMain);
        SetForegroundWindow(g_hWndMain);
        MSG msg;
        while (GetMessageA(&msg, NULL, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    zer_destroy_fonts();
    InterlockedExchange(&g_showing_dialog, 0);
}

/* ------------------------------ Exception & Hook Capture ------------------------------ */

static const char *zer_exc_name(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:         return "Access Violation";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    return "Array Bounds Exceeded";
        case EXCEPTION_BREAKPOINT:               return "Breakpoint";
        case EXCEPTION_DATATYPE_MISALIGNMENT:    return "Datatype Misalignment";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO:       return "Float Divide by Zero";
        case EXCEPTION_FLT_INVALID_OPERATION:    return "Float Invalid Operation";
        case EXCEPTION_ILLEGAL_INSTRUCTION:      return "Illegal Instruction";
        case EXCEPTION_INT_DIVIDE_BY_ZERO:       return "Integer Divide by Zero";
        case EXCEPTION_PRIV_INSTRUCTION:         return "Privileged Instruction";
        case EXCEPTION_STACK_OVERFLOW:           return "Stack Overflow";
        default:                                 return "Unhandled Exception";
    }
}

static void zer_addr_desc(DWORD addr, char *out_mod, size_t mod_cap, char *out_line, size_t line_cap) {
    MEMORY_BASIC_INFORMATION mbi;
    snprintf(out_mod, mod_cap, "<unknown>");
    snprintf(out_line, line_cap, "0x%08lX", (unsigned long)addr);
    if (VirtualQuery((LPCVOID)(uintptr_t)addr, &mbi, sizeof(mbi)) && mbi.AllocationBase) {
        char path[MAX_PATH] = {0};
        if (GetModuleFileNameA((HMODULE)mbi.AllocationBase, path, sizeof(path))) {
            const char *base = strrchr(path, '\\');
            base = base ? base + 1 : path;
            DWORD rva = addr - (DWORD)(uintptr_t)mbi.AllocationBase;
            snprintf(out_mod, mod_cap, "%s", base);
            snprintf(out_line, line_cap, "%s+0x%08lX (0x%08lX)", base, (unsigned long)rva, (unsigned long)addr);
        }
    }
}

static void zer_format_seh_report(EXCEPTION_POINTERS *ep) {
    DWORD code = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
    DWORD addr = ep && ep->ExceptionRecord ? (DWORD)(uintptr_t)ep->ExceptionRecord->ExceptionAddress : 0;
    const char *ename = zer_exc_name(code);

    char mod_name[64], loc_line[128];
    zer_addr_desc(addr, mod_name, sizeof(mod_name), loc_line, sizeof(loc_line));

    snprintf(g_title, sizeof(g_title), "%s (0x%08lX)", ename, (unsigned long)code);
    snprintf(g_module_loc, sizeof(g_module_loc), "%s", loc_line);
    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2) {
        DWORD rw = (DWORD)ep->ExceptionRecord->ExceptionInformation[0];
        DWORD target = (DWORD)ep->ExceptionRecord->ExceptionInformation[1];
        snprintf(g_summary, sizeof(g_summary), "%s %s address 0x%08lX at %s.",
                 ename, (rw == 1) ? "writing" : "reading", (unsigned long)target, loc_line);
    } else {
        snprintf(g_summary, sizeof(g_summary), "%s at %s.", ename, loc_line);
    }

    size_t pos = 0;
    pos += (size_t)snprintf(g_report_buf + pos, sizeof(g_report_buf) - pos,
        "[ERROR] Exception: %s (code 0x%08lX) at %s (Thread %lu)\n"
        "Edition: %s\n"
        "Summary: %s\n\n",
        ename, (unsigned long)code, loc_line, (unsigned long)GetCurrentThreadId(),
        ZER_EDITION_LABEL, g_summary);

    if (ep && ep->ContextRecord) {
        CONTEXT *c = ep->ContextRecord;
        pos += (size_t)snprintf(g_report_buf + pos, sizeof(g_report_buf) - pos,
            "Guest CPU State:\n"
            "  EAX=%08lX  EBX=%08lX  ECX=%08lX  EDX=%08lX\n"
            "  ESI=%08lX  EDI=%08lX  EBP=%08lX  ESP=%08lX\n"
            "  EIP=%08lX  EFlags=%08lX\n\n",
            (unsigned long)c->Eax, (unsigned long)c->Ebx, (unsigned long)c->Ecx, (unsigned long)c->Edx,
            (unsigned long)c->Esi, (unsigned long)c->Edi, (unsigned long)c->Ebp, (unsigned long)c->Esp,
            (unsigned long)c->Eip, (unsigned long)c->EFlags);

        pos += (size_t)snprintf(g_report_buf + pos, sizeof(g_report_buf) - pos, "Stack Walk:\n");
        DWORD ebp = c->Ebp;
        for (int frame = 0; frame < 14 && ebp && pos + 160 < sizeof(g_report_buf); ++frame) {
            if (IsBadReadPtr((const void *)(uintptr_t)ebp, 8)) break;
            DWORD next_ebp = *(DWORD *)(uintptr_t)ebp;
            DWORD ret_addr = *(DWORD *)(uintptr_t)(ebp + 4);
            if (!ret_addr) break;
            char fm[64], fl[128];
            zer_addr_desc(ret_addr, fm, sizeof(fm), fl, sizeof(fl));
            pos += (size_t)snprintf(g_report_buf + pos, sizeof(g_report_buf) - pos, "  #%02d %s\n", frame, fl);
            if (next_ebp <= ebp) break;
            ebp = next_ebp;
        }
        pos += (size_t)snprintf(g_report_buf + pos, sizeof(g_report_buf) - pos, "\n");
    }

    SYSTEMTIME st;
    GetLocalTime(&st);
    snprintf(g_report_buf + pos, sizeof(g_report_buf) - pos,
        "Timestamp: %04d-%02d-%02d %02d:%02d:%02d\n",
        (int)st.wYear, (int)st.wMonth, (int)st.wDay,
        (int)st.wHour, (int)st.wMinute, (int)st.wSecond);
}

static LONG WINAPI ZER_ALIGN_STACK zer_unhandled_filter(EXCEPTION_POINTERS *ep) {
    if (!zer_is_module_enabled() && g_real_SetUEF) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (InterlockedCompareExchange(&g_crash_handled, 1, 0) != 0) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    zer_format_seh_report(ep);
    zer_run_modal_dialog();
    ExitProcess(1);
    return EXCEPTION_EXECUTE_HANDLER;
}

static LPTOP_LEVEL_EXCEPTION_FILTER WINAPI ZER_ALIGN_STACK hk_SetUnhandledExceptionFilter(
    LPTOP_LEVEL_EXCEPTION_FILTER lpFilter) {
    (void)lpFilter;
    if (g_real_SetUEF) {
        return g_real_SetUEF(zer_unhandled_filter);
    }
    return NULL;
}

static int WINAPI ZER_ALIGN_STACK hk_MessageBoxA(HWND hWnd, LPCSTR lpText, LPCSTR lpCaption, UINT uType) {
    const char *cap  = (lpCaption && lpCaption[0]) ? lpCaption : "";
    const char *text = (lpText && lpText[0]) ? lpText : "";

    bool is_fatal = ((uType & MB_ICONMASK) == MB_ICONERROR)
                 || zer_strcasestr_pos(cap, "Fatal") >= 0
                 || zer_strcasestr_pos(cap, "Error") >= 0
                 || zer_strcasestr_pos(cap, "Exception") >= 0
                 || zer_strcasestr_pos(text, "Fatal") >= 0
                 || zer_strcasestr_pos(text, "Exception") >= 0
                 || zer_strcasestr_pos(text, "Failed to") >= 0;

    if (is_fatal && zer_is_module_enabled()) {
        snprintf(g_title, sizeof(g_title), "%s", cap[0] ? cap : "Fatal Error");
        snprintf(g_summary, sizeof(g_summary), "%s", text[0] ? text : "Application reported a fatal error.");
        snprintf(g_module_loc, sizeof(g_module_loc), "Zuma.exe (MessageBoxA)");
        SYSTEMTIME st;
        GetLocalTime(&st);
        snprintf(g_report_buf, sizeof(g_report_buf),
            "[ERROR] Zuma Deluxe - Fatal Error Report\n"
            "Edition:   %s\n"
            "Platform:  Windows\n"
            "Timestamp: %04d-%02d-%02d %02d:%02d:%02d\n"
            "Error:     %s\n"
            "Summary:   %s\n",
            ZER_EDITION_LABEL,
            (int)st.wYear, (int)st.wMonth, (int)st.wDay,
            (int)st.wHour, (int)st.wMinute, (int)st.wSecond,
            g_title, g_summary);
        zer_run_modal_dialog();
        return IDOK;
    }

    if (g_real_MessageBoxA) {
        return g_real_MessageBoxA(hWnd, lpText, lpCaption, uType);
    }
    return IDOK;
}

static void zer_patch_iat_module(HMODULE hMod) {
    if (!hMod) return;
    BYTE *base = (BYTE *)(uintptr_t)hMod;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (!nt || nt->Signature != IMAGE_NT_SIGNATURE) return;
    IMAGE_DATA_DIRECTORY impDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!impDir.VirtualAddress || !impDir.Size) return;

    IMAGE_IMPORT_DESCRIPTOR *desc = (IMAGE_IMPORT_DESCRIPTOR *)(base + impDir.VirtualAddress);
    for (; desc->Name; ++desc) {
        const char *dllName = (const char *)(base + desc->Name);
        bool is_k32 = (_stricmp(dllName, "KERNEL32.dll") == 0);
        bool is_u32 = (_stricmp(dllName, "USER32.dll") == 0);
        if (!is_k32 && !is_u32) continue;

        IMAGE_THUNK_DATA *orig = (IMAGE_THUNK_DATA *)(base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
        IMAGE_THUNK_DATA *iat  = (IMAGE_THUNK_DATA *)(base + desc->FirstThunk);
        for (; orig->u1.AddressOfData; ++orig, ++iat) {
            if (IMAGE_SNAP_BY_ORDINAL(orig->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME *imp = (IMAGE_IMPORT_BY_NAME *)(base + orig->u1.AddressOfData);
            const char *fn = (const char *)imp->Name;
            void *hook_fn = NULL;
            if (is_k32 && strcmp(fn, "SetUnhandledExceptionFilter") == 0) {
                if (!g_real_SetUEF) g_real_SetUEF = (fSetUnhandledExceptionFilter)(uintptr_t)iat->u1.Function;
                hook_fn = (void *)(uintptr_t)hk_SetUnhandledExceptionFilter;
            } else if (is_u32 && strcmp(fn, "MessageBoxA") == 0) {
                if (!g_real_MessageBoxA) g_real_MessageBoxA = (fMessageBoxA)(uintptr_t)iat->u1.Function;
                hook_fn = (void *)(uintptr_t)hk_MessageBoxA;
            }
            if (hook_fn) {
                DWORD oldProt = 0;
                if (VirtualProtect(&iat->u1.Function, sizeof(DWORD), PAGE_READWRITE, &oldProt)) {
                    iat->u1.Function = (DWORD)(uintptr_t)hook_fn;
                    VirtualProtect(&iat->u1.Function, sizeof(DWORD), oldProt, &oldProt);
                }
            }
        }
    }
}

static void zer_install_hooks(void) {
    if (g_hooks_installed) return;
    g_hooks_installed = 1;

    HMODULE hK32 = GetModuleHandleA("KERNEL32.dll");
    HMODULE hU32 = GetModuleHandleA("USER32.dll");
    if (hK32 && !g_real_SetUEF) {
        g_real_SetUEF = (fSetUnhandledExceptionFilter)(uintptr_t)GetProcAddress(hK32, "SetUnhandledExceptionFilter");
    }
    if (hU32 && !g_real_MessageBoxA) {
        g_real_MessageBoxA = (fMessageBoxA)(uintptr_t)GetProcAddress(hU32, "MessageBoxA");
    }

    zer_patch_iat_module(GetModuleHandleA(NULL));
    if (zer_is_module_enabled()) {
        if (g_real_SetUEF) {
            g_real_SetUEF(zer_unhandled_filter);
        }
        if (hK32) {
            typedef BOOL (WINAPI *fGetProcUserModeExcPolicy)(LPDWORD);
            typedef BOOL (WINAPI *fSetProcUserModeExcPolicy)(DWORD);
            fGetProcUserModeExcPolicy pGetPol =
                (fGetProcUserModeExcPolicy)(uintptr_t)GetProcAddress(hK32, "GetProcessUserModeExceptionPolicy");
            fSetProcUserModeExcPolicy pSetPol =
                (fSetProcUserModeExcPolicy)(uintptr_t)GetProcAddress(hK32, "SetProcessUserModeExceptionPolicy");
            if (pGetPol && pSetPol) {
                DWORD flags = 0;
                if (pGetPol(&flags)) {
                    /* Clear PROCESS_CALLBACK_FILTER_ENABLED (0x1) so unhandled WOW64 WndProc
                       exceptions reach SetUnhandledExceptionFilter without catching handled
                       third-party exceptions (Bandicam/OBS/RTSS). */
                    pSetPol(flags & ~1UL);
                }
            }
        }
    }
}

/* ------------------------------ Exported API ------------------------------ */

int WINAPI ZER_ALIGN_STACK ZER_IsActive(void) {
    return zer_is_module_enabled();
}

void WINAPI ZER_ALIGN_STACK ZER_ShowReportA(const char *title, const char *summary, const char *details) {
    snprintf(g_title, sizeof(g_title), "%s", (title && title[0]) ? title : "Fatal Error");
    snprintf(g_summary, sizeof(g_summary), "%s", (summary && summary[0]) ? summary : "An unexpected error occurred.");
    snprintf(g_module_loc, sizeof(g_module_loc), "Zuma.exe");
    snprintf(g_report_buf, sizeof(g_report_buf),
        "[ERROR] Zuma Deluxe - Fatal Error Report\n"
        "Edition: %s\n"
        "Error:   %s\n"
        "Summary: %s\n\n%s\n",
        ZER_EDITION_LABEL, g_title, g_summary, (details && details[0]) ? details : "");
    zer_run_modal_dialog();
}

BOOL WINAPI ZER_ALIGN_STACK DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_hInst = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
        zer_install_hooks();
    }
    return TRUE;
}
