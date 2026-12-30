/* zumapopup.c - Pure-Retail Loading Screen Tips Popup Engine (v0.x.3)
 *
 * Implements Konsep A (Engine-Accurate Zuma Deluxe retail assets):
 *   - 3x3 1:1 tiled dialogbox.jpg + _dialogbox.gif (uniform frameScale=0.67 -> 162x162, 54x54 cells)
 *   - 1:1 sliced 3-state DialogButton.jpg (360x48, 3 cols of 120x48, jade green -> purple hover/press)
 *   - Uniform 11x11 procedural geometric symbols (<, >, X) with ivory-gold gradient + 1px shadow
 *   - Top-right ? TIPS button (FONT_DIALOG = Cancun10, #D5E520 / #FFFFFF) strictly mutually exclusive
 *   - Configurable via properties/layout.xml Section 21 <LoadingPopup> & properties/popuptips.txt
 *   - ZERO __thread / __emutls overhead; permanently exits once MainMenu or Board appears
 *   - Cross-edition VC70 (1.0.0.1 / GameHouse / RealArcade) + VC80 (PopCap 1.1 / Steam)
 */

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif

#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>

#include "zuma_abi.h"
#include "zuma_hook_util.h"
#include "zumapopup.h"

#define ZPP_STATE_DELAY   0
#define ZPP_STATE_VISIBLE 1
#define ZPP_STATE_HIDDEN  2

#define ZPP_MAX_TIPS      32
#define ZPP_TITLE_CAP     64
#define ZPP_BODY_CAP      224
#define ZPP_BTN_CAP_L     27
#define ZPP_BTN_CAP_R     20
#define ZPP_BTN_CELL_W    120
#define ZPP_BTN_CELL_H    48

typedef struct {
    char title[ZPP_TITLE_CAP];
    char body[ZPP_BODY_CAP];
    uint8_t priority; /* 0=all, 1=mobile-preferred, 2=desktop-preferred */
} ZppTip;

typedef struct {
    int   visible;
    int   random_order;
    int   delay_ms;
    int   duration_ms;
    int   pause_on_hover;

    /* Layout configured in XML (0 flags trigger aspect-aware built-in defaults) */
    int   has_panel;
    int   panel_x, panel_y, panel_w, panel_h;
    float frame_scale;

    int   header_visible;
    int   header_title_x, header_title_y;
    int   header_status_right_pad;
    int   header_divider_dy;

    int   medallion_visible;
    int   medallion_size;
    int   medallion_offset_x;

    int   body_line_gap;
    int   body_text_offset_x;

    int   prev_visible, prev_w, prev_h, prev_trim_v, prev_offset_x, prev_bottom_pad, prev_hit_slop;
    int   next_visible, next_w, next_h, next_trim_v, next_gap, next_hit_slop;
    int   close_visible, close_w, close_h, close_trim_v, close_right_pad, close_bottom_pad, close_hit_slop;

    int   timer_visible, timer_h, timer_gap;

    int   has_pill;
    int   pill_visible, pill_x, pill_y, pill_w, pill_h, pill_trim_v, pill_hit_slop;
} ZppConfig;

typedef void (__attribute__((thiscall)) *ZppDrawXYFn)(void *g, void *img, int x, int y);
typedef void (__attribute__((thiscall)) *ZppDrawSrcFn)(void *g, void *img, int x, int y, const int *src_rect);
typedef void (__attribute__((thiscall)) *ZppDrawDstSrcFn)(void *g, void *img, const int *dst_rect, const int *src_rect);
typedef void (__attribute__((thiscall)) *ZppSetDrawModeFn)(void *g, int mode);
typedef void (__attribute__((thiscall)) *ZppSetColorFn)(void *g, const int *rgba);
typedef void (__attribute__((thiscall)) *ZppSetFontFn)(void *g, void *font);
typedef void (__attribute__((thiscall)) *ZppSetColorizeFn)(void *g, int on);
typedef void (__attribute__((thiscall)) *ZppFillRectFn)(void *g, int x, int y, int w, int h);
typedef void (__attribute__((thiscall)) *ZppDrawStringFn)(void *g, const void *msvc_str, int x, int y);
typedef void (__attribute__((thiscall)) *ZppSetCursorFn)(void *app, int cursor_num);
typedef void (__attribute__((thiscall)) *ZppWidgetDrawFn)(void *w, void *g);
typedef void (__attribute__((thiscall)) *ZppMarkDirtyFn)(void *w);
typedef uint8_t (__attribute__((thiscall)) *ZppWmDrawScreenFn)(void *wm);

static volatile LONG g_active = 0;
static volatile LONG g_inited = 0;
static int g_dismissed_by_mainmenu = 0;
static int g_is_mobile = 0;
static int g_is_zuluxer = 0;

static void **g_ppApp = NULL;
static void *g_fnGetImage = NULL;
static ZppSetCursorFn   g_fnSetCursor   = NULL;
static ZppDrawXYFn      g_fnDrawXY      = NULL;
static ZppDrawSrcFn     g_fnDrawSrc     = NULL;
static ZppDrawDstSrcFn  g_fnDrawDstSrc  = NULL;
static ZppSetDrawModeFn g_fnSetDrawMode = NULL;
static ZppSetColorFn    g_fnSetColor    = NULL;
static ZppSetFontFn     g_fnSetFont     = NULL;
static ZppSetColorizeFn g_fnSetColorize = NULL;
static ZppFillRectFn    g_fnFillRect    = NULL;
static ZppDrawStringFn  g_fnDrawString  = NULL;

static void **g_ppFontDialog = NULL;
static void **g_ppFont10     = NULL;
static void **g_ppFont12     = NULL;
static void **g_ppFontPlain  = NULL;
static int   *g_pSoundBtn1   = NULL;

static ZHU_Hook g_hk_drawscreen;
static ZppWidgetDrawFn g_orig_loading_draw = NULL;
static void **g_loading_vt_slot = NULL;
static HWND g_hwnd = NULL;
static WNDPROC g_orig_wndproc = NULL;

static ZppConfig g_cfg;
static int g_cfg_loaded = 0;
static int g_cfg_for_wide = -1;

static ZppTip g_tips[ZPP_MAX_TIPS];
static int g_tip_count = 0;
static int g_tip_order[ZPP_MAX_TIPS];
static int g_tip_pos = 0;

static int g_state = ZPP_STATE_DELAY;
static DWORD g_loading_start_ms = 0;
static DWORD g_last_tick_ms = 0;
static DWORD g_last_dirty_ms = 0;
static int g_timer_elapsed_ms = 0;
static int g_hover_card = 0;
static int g_hover_btn = 0;   /* 0=none, 1=prev, 2=next, 3=close, 4=pill */
static int g_pressed_btn = 0; /* 0=none, 1=prev, 2=next, 3=close, 4=pill */

static RECT g_rc_card  = {0};
static RECT g_rc_prev  = {0};
static RECT g_rc_next  = {0};
static RECT g_rc_close = {0};
static RECT g_rc_pill  = {0};

static int   g_assets_tried = 0;
static void *g_img_box = NULL;
static int   g_box_cell_w = 54;
static int   g_box_cell_h = 54;
static float g_box_applied_scale = 0.0f;
static void *g_img_btn = NULL;
typedef struct ZppBtnMetrics {
    int valid;
    int cell_w, cell_h;
    int vis_x0, vis_x1, inner_x1;
    int vis_y0, vis_y1, shadow_y1;
} ZppBtnMetrics;
static ZppBtnMetrics g_btn_m = { 0, ZPP_BTN_CELL_W, ZPP_BTN_CELL_H, 11, 117, 117, 1, 38, 46 };
static void *g_img_icon = NULL;
static int   g_icon_is_strip = 0;

static void zpp_get_game_dir(char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    DWORD n = GetModuleFileNameA(NULL, out, (DWORD)(cap - 1));
    if (n == 0 || n >= cap) { out[0] = '\0'; return; }
    out[n] = '\0';
    for (int i = (int)n - 1; i >= 0; --i) {
        if (out[i] == '\\' || out[i] == '/') { out[i] = '\0'; break; }
    }
}

static void logf_(const char *fmt, ...)
{
    char gdir[MAX_PATH], logpath[MAX_PATH];
    zpp_get_game_dir(gdir, sizeof(gdir));
    FILE *f = NULL;
    if (gdir[0] && strlen(gdir) + 16 < sizeof(logpath)) {
        snprintf(logpath, sizeof(logpath), "%s\\zumatest.log", gdir);
        if (GetFileAttributesA(logpath) != INVALID_FILE_ATTRIBUTES) f = fopen(logpath, "a");
    }
    if (!f && GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES) {
        f = fopen("zumatest.log", "a");
    }
    if (!f) return;
    fprintf(f, "[%8lu][ZPP] ", (unsigned long)GetTickCount());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

static const void *zpp_memmem(const void *hay, size_t haylen, const void *needle, size_t nlen)
{
    if (!hay || !needle || nlen == 0 || haylen < nlen) return NULL;
    const uint8_t *h = (const uint8_t *)hay;
    const uint8_t *nd = (const uint8_t *)needle;
    for (size_t i = 0; i <= haylen - nlen; ++i) {
        if (h[i] == nd[0] && memcmp(h + i, nd, nlen) == 0) return h + i;
    }
    return NULL;
}

static void **resolve_res_global_ptr(const char *res_id)
{
    if (!res_id || !res_id[0]) return NULL;
    uint8_t *base = (uint8_t *)GetModuleHandleA(NULL);
    if (!base) return NULL;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return NULL;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return NULL;
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    const uint8_t *text_p = NULL, *rdata_p = NULL;
    size_t text_s = 0, rdata_s = 0;
    uintptr_t data_lo = 0, data_hi = 0;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (memcmp(sec[i].Name, ".text", 5) == 0) {
            text_p = base + sec[i].VirtualAddress;
            text_s = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
        } else if (memcmp(sec[i].Name, ".rdata", 6) == 0) {
            rdata_p = base + sec[i].VirtualAddress;
            rdata_s = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
        } else if (memcmp(sec[i].Name, ".data", 5) == 0) {
            data_lo = (uintptr_t)(base + sec[i].VirtualAddress);
            data_hi = data_lo + (sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData);
        }
    }
    if (!text_p || !rdata_p) return NULL;
    const uint8_t *sh = (const uint8_t *)zpp_memmem(rdata_p, rdata_s, res_id, strlen(res_id) + 1);
    if (!sh) return NULL;
    uint32_t s_va = (uint32_t)(uintptr_t)sh;
    uint8_t pat[5] = { 0x68, 0, 0, 0, 0 };
    memcpy(pat + 1, &s_va, 4);
    const uint8_t *ph = (const uint8_t *)zpp_memmem(text_p, text_s, pat, 5);
    if (!ph) return NULL;
    for (size_t i = 0; i < 96 && ph + i + 6 <= text_p + text_s; ++i) {
        uint32_t gva = 0;
        if (ph[i] == 0xA3) {
            memcpy(&gva, ph + i + 1, 4);
        } else if (ph[i] == 0x89 &&
                   (ph[i + 1] == 0x0D || ph[i + 1] == 0x15 || ph[i + 1] == 0x1D ||
                    ph[i + 1] == 0x2D || ph[i + 1] == 0x35 || ph[i + 1] == 0x3D)) {
            memcpy(&gva, ph + i + 2, 4);
        }
        if (gva && (!data_lo || ((uintptr_t)gva >= data_lo && (uintptr_t)gva + sizeof(void *) <= data_hi))) {
            return (void **)(uintptr_t)gva;
        }
    }
    return NULL;
}

static void *find_fillrect_ptr(void)
{
    if (!zuma_abi_is_vc80()) {
        return zhu_find_unique_pattern("55 8B EC 83 EC 20 56 8B F1 8B 46 2C 85 C0 74 44", "Graphics::FillRect", logf_);
    }
    uint8_t *base = (uint8_t *)GetModuleHandleA(NULL);
    if (!base) return NULL;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return NULL;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (memcmp(sec[i].Name, ".zdata", 6) == 0) {
            const uint8_t *zd = base + sec[i].VirtualAddress;
            DWORD zsz = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
            for (DWORD off = 0; off + 0x50 <= zsz; off += 4) {
                uint32_t m = 0;
                memcpy(&m, zd + off, 4);
                if (m == 0x53455A52u) {
                    void *fr = NULL;
                    memcpy(&fr, zd + off + 0x10u, sizeof(void *));
                    return fr;
                }
            }
        }
    }
    return NULL;
}

static void get_screen_dims(void *app, int *out_W, int *out_H)
{
    int W = 0, H = 0;
    HMODULE hZrh = GetModuleHandleA("zumareshandler.dll");
    if (!hZrh) hZrh = GetModuleHandleA("zumadisplay.dll");
    if (hZrh) {
        typedef void (__cdecl *GetDimFn)(int *, int *);
        GetDimFn fn = (GetDimFn)(uintptr_t)GetProcAddress(hZrh, "ZRH_GetDimensions");
        if (fn) fn(&W, &H);
    }
    if (W <= 0 || H <= 0) {
        W = zhu_app_screen_w(app);
        H = zhu_app_screen_h(app);
    }
    if (W < 320) W = 640;
    if (H < 240) H = 480;
    if (out_W) *out_W = W;
    if (out_H) *out_H = H;
}

static void set_default_config(int is_wide)
{
    memset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.visible        = 1;
    g_cfg.random_order   = 1;
    g_cfg.delay_ms       = 1500;
    g_cfg.duration_ms    = 7000;
    g_cfg.pause_on_hover = 1;

    g_cfg.frame_scale = 0.67f;
    if (is_wide) {
        g_cfg.panel_x = 249; g_cfg.panel_y = 322; g_cfg.panel_w = 702; g_cfg.panel_h = 150;
        g_cfg.medallion_size = 40;
        g_cfg.body_line_gap  = 20;
        g_cfg.next_gap       = -3;
        g_cfg.timer_h        = 6;
        g_cfg.timer_gap      = 16;
        g_cfg.pill_x = 1080; g_cfg.pill_y = 18;
    } else {
        g_cfg.panel_x = 77;  g_cfg.panel_y = 200; g_cfg.panel_w = 486; g_cfg.panel_h = 150;
        g_cfg.medallion_size = 32;
        g_cfg.body_line_gap  = 15;
        g_cfg.next_gap       = -4;
        g_cfg.timer_h        = 5;
        g_cfg.timer_gap      = 12;
        g_cfg.pill_x = 532; g_cfg.pill_y = 10;
    }

    g_cfg.header_visible          = 1;
    g_cfg.header_title_x          = 36;
    g_cfg.header_title_y          = 20;
    g_cfg.header_status_right_pad = 32;
    g_cfg.header_divider_dy       = 4;

    g_cfg.medallion_visible  = 1;
    g_cfg.medallion_offset_x = 30;
    g_cfg.body_text_offset_x = 12;

    g_cfg.prev_visible = 1; g_cfg.prev_w = 47; g_cfg.prev_h = 43; g_cfg.prev_trim_v = 5;
    g_cfg.prev_offset_x = 20; g_cfg.prev_bottom_pad = 24; g_cfg.prev_hit_slop = 8;

    g_cfg.next_visible = 1; g_cfg.next_w = 47; g_cfg.next_h = 43; g_cfg.next_trim_v = 5;
    g_cfg.next_hit_slop = 8;

    g_cfg.close_visible = 1; g_cfg.close_w = 47; g_cfg.close_h = 43; g_cfg.close_trim_v = 5;
    g_cfg.close_right_pad = 23; g_cfg.close_bottom_pad = 24; g_cfg.close_hit_slop = 8;

    g_cfg.timer_visible = 1;

    g_cfg.pill_visible = 1; g_cfg.pill_w = 96; g_cfg.pill_h = 43; g_cfg.pill_trim_v = 5;
    g_cfg.pill_hit_slop = 8;
}

static int xml_get_attr(const char *tag, const char *attr, char *out, size_t cap)
{
    if (!tag || !attr || !out || cap == 0) return 0;
    out[0] = '\0';
    size_t alen = strlen(attr);
    const char *p = tag;
    while (*p) {
        if (isspace((unsigned char)*p)) {
            while (isspace((unsigned char)*p)) p++;
            if (_strnicmp(p, attr, alen) == 0 && (p[alen] == '=' || isspace((unsigned char)p[alen]))) {
                p += alen;
                while (isspace((unsigned char)*p)) p++;
                if (*p != '=') continue;
                p++;
                while (isspace((unsigned char)*p)) p++;
                char q = *p;
                if (q == '"' || q == '\'') {
                    p++;
                    size_t n = 0;
                    while (*p && *p != q && n + 1 < cap) out[n++] = *p++;
                    out[n] = '\0';
                    return 1;
                }
            }
        }
        p++;
    }
    return 0;
}

static int xml_attr_int(const char *tag, const char *attr, int def_val)
{
    char buf[64];
    if (!xml_get_attr(tag, attr, buf, sizeof(buf))) return def_val;
    return atoi(buf);
}

static float xml_attr_float(const char *tag, const char *attr, float def_val)
{
    char buf[64];
    if (!xml_get_attr(tag, attr, buf, sizeof(buf))) return def_val;
    return (float)atof(buf);
}

static int xml_attr_bool(const char *tag, const char *attr, int def_val)
{
    char buf[32];
    if (!xml_get_attr(tag, attr, buf, sizeof(buf))) return def_val;
    if (_stricmp(buf, "false") == 0 || strcmp(buf, "0") == 0 || _stricmp(buf, "no") == 0) return 0;
    if (_stricmp(buf, "true") == 0  || strcmp(buf, "1") == 0 || _stricmp(buf, "yes") == 0) return 1;
    return def_val;
}

static char *read_text_file(const char *path, size_t *out_len)
{
    if (out_len) *out_len = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz <= 0 || sz > 512 * 1024) { fclose(f); return NULL; }
    fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[rd] = '\0';
    if (out_len) *out_len = rd;
    return buf;
}

static void load_layout_xml(int is_wide)
{
    set_default_config(is_wide);
    g_cfg_loaded = 1;
    g_cfg_for_wide = is_wide;

    char gdir[MAX_PATH], path[MAX_PATH];
    zpp_get_game_dir(gdir, sizeof(gdir));
    char *xml = read_text_file("properties\\layout.xml", NULL);
    if (!xml && gdir[0]) {
        snprintf(path, sizeof(path), "%s\\properties\\layout.xml", gdir);
        xml = read_text_file(path, NULL);
    }
    if (!xml) return;

    const char *p = xml;
    const char *sec_start = NULL;
    while ((p = strchr(p, '<')) != NULL) {
        if (_strnicmp(p, "<LoadingPopup", 13) == 0 && (isspace((unsigned char)p[13]) || p[13] == '>')) {
            sec_start = p;
            break;
        }
        p++;
    }
    if (!sec_start) { free(xml); return; }

    const char *sec_end = strstr(sec_start, "</LoadingPopup>");
    if (!sec_end) sec_end = strstr(sec_start, "</loadingpopup>");
    if (!sec_end) { free(xml); return; }

    int apply_geom = 1;
    {
        const char *gt0 = strchr(sec_start, '>');
        if (gt0 && gt0 < sec_end) {
            size_t t0len = (size_t)(gt0 - sec_start + 1);
            if (t0len >= 512) t0len = 511;
            char t0[512];
            memcpy(t0, sec_start, t0len);
            t0[t0len] = '\0';
            char sp[64] = {0};
            if (xml_get_attr(t0, "space", sp, sizeof(sp))) {
                int sw = 0, sh = 0;
                if (sscanf(sp, "%dx%d", &sw, &sh) == 2 && sw > 0 && sh > 0) {
                    int xml_wide = (sw * 3 > sh * 4) ? 1 : 0;
                    apply_geom = (xml_wide == is_wide) ? 1 : 0;
                }
            }
        }
    }

    const char *q = sec_start;
    while (q < sec_end) {
        const char *lt = strchr(q, '<');
        if (!lt || lt >= sec_end) break;
        const char *gt = strchr(lt, '>');
        if (!gt || gt > sec_end) break;
        size_t tlen = (size_t)(gt - lt + 1);
        if (tlen >= 512) tlen = 511;
        char tag[512];
        memcpy(tag, lt, tlen);
        tag[tlen] = '\0';

        if (_strnicmp(tag, "<LoadingPopup", 13) == 0 && (isspace((unsigned char)tag[13]) || tag[13] == '>')) {
            g_cfg.visible        = xml_attr_bool(tag, "visible", g_cfg.visible);
            g_cfg.random_order   = xml_attr_bool(tag, "random", g_cfg.random_order);
            g_cfg.delay_ms       = xml_attr_int(tag, "delayMs", g_cfg.delay_ms);
            g_cfg.duration_ms    = xml_attr_int(tag, "durationMs", g_cfg.duration_ms);
            g_cfg.pause_on_hover = xml_attr_bool(tag, "pauseOnHover", g_cfg.pause_on_hover);
            if (g_cfg.delay_ms < 0) g_cfg.delay_ms = 0;
            if (g_cfg.delay_ms > 10000) g_cfg.delay_ms = 10000;
            if (g_cfg.duration_ms < 1000) g_cfg.duration_ms = 1000;
            if (g_cfg.duration_ms > 60000) g_cfg.duration_ms = 60000;
        } else if (_strnicmp(tag, "<Panel", 6) == 0 && isspace((unsigned char)tag[6])) {
            g_cfg.frame_scale = xml_attr_float(tag, "frameScale", g_cfg.frame_scale);
            if (g_cfg.frame_scale < 0.35f) g_cfg.frame_scale = 0.35f;
            if (g_cfg.frame_scale > 1.0f)  g_cfg.frame_scale = 1.0f;
            if (apply_geom) {
                g_cfg.has_panel = 1;
                g_cfg.panel_x   = xml_attr_int(tag, "x", g_cfg.panel_x);
                g_cfg.panel_y   = xml_attr_int(tag, "y", g_cfg.panel_y);
                g_cfg.panel_w   = xml_attr_int(tag, "w", g_cfg.panel_w);
                g_cfg.panel_h   = xml_attr_int(tag, "h", g_cfg.panel_h);
            }
        } else if (_strnicmp(tag, "<Header", 7) == 0 && isspace((unsigned char)tag[7])) {
            g_cfg.header_visible          = xml_attr_bool(tag, "visible", g_cfg.header_visible);
            g_cfg.header_title_x          = xml_attr_int(tag, "titleX", g_cfg.header_title_x);
            g_cfg.header_title_y          = xml_attr_int(tag, "titleY", g_cfg.header_title_y);
            g_cfg.header_status_right_pad = xml_attr_int(tag, "statusRightPad", g_cfg.header_status_right_pad);
            g_cfg.header_divider_dy       = xml_attr_int(tag, "dividerDy", g_cfg.header_divider_dy);
        } else if (_strnicmp(tag, "<Medallion", 10) == 0 && isspace((unsigned char)tag[10])) {
            g_cfg.medallion_visible  = xml_attr_bool(tag, "visible", g_cfg.medallion_visible);
            g_cfg.medallion_offset_x = xml_attr_int(tag, "offsetX", g_cfg.medallion_offset_x);
            if (apply_geom) {
                g_cfg.medallion_size = xml_attr_int(tag, "size", g_cfg.medallion_size);
            }
        } else if (_strnicmp(tag, "<Body", 5) == 0 && isspace((unsigned char)tag[5])) {
            g_cfg.body_text_offset_x = xml_attr_int(tag, "textOffsetX", g_cfg.body_text_offset_x);
            if (apply_geom) {
                g_cfg.body_line_gap = xml_attr_int(tag, "lineGap", g_cfg.body_line_gap);
            }
        } else if (_strnicmp(tag, "<PrevButton", 11) == 0 && isspace((unsigned char)tag[11])) {
            g_cfg.prev_visible    = xml_attr_bool(tag, "visible", g_cfg.prev_visible);
            g_cfg.prev_w          = xml_attr_int(tag, "w", g_cfg.prev_w);
            g_cfg.prev_h          = xml_attr_int(tag, "h", g_cfg.prev_h);
            g_cfg.prev_trim_v     = xml_attr_int(tag, "trimV", g_cfg.prev_trim_v);
            g_cfg.prev_offset_x   = xml_attr_int(tag, "offsetX", g_cfg.prev_offset_x);
            g_cfg.prev_bottom_pad = xml_attr_int(tag, "bottomPad", g_cfg.prev_bottom_pad);
            g_cfg.prev_hit_slop   = xml_attr_int(tag, "hitSlop", g_cfg.prev_hit_slop);
        } else if (_strnicmp(tag, "<NextButton", 11) == 0 && isspace((unsigned char)tag[11])) {
            g_cfg.next_visible  = xml_attr_bool(tag, "visible", g_cfg.next_visible);
            g_cfg.next_w        = xml_attr_int(tag, "w", g_cfg.next_w);
            g_cfg.next_h        = xml_attr_int(tag, "h", g_cfg.next_h);
            g_cfg.next_trim_v   = xml_attr_int(tag, "trimV", g_cfg.next_trim_v);
            g_cfg.next_hit_slop = xml_attr_int(tag, "hitSlop", g_cfg.next_hit_slop);
            if (apply_geom) {
                g_cfg.next_gap = xml_attr_int(tag, "gap", g_cfg.next_gap);
            }
        } else if (_strnicmp(tag, "<CloseButton", 12) == 0 && isspace((unsigned char)tag[12])) {
            g_cfg.close_visible    = xml_attr_bool(tag, "visible", g_cfg.close_visible);
            g_cfg.close_w          = xml_attr_int(tag, "w", g_cfg.close_w);
            g_cfg.close_h          = xml_attr_int(tag, "h", g_cfg.close_h);
            g_cfg.close_trim_v     = xml_attr_int(tag, "trimV", g_cfg.close_trim_v);
            g_cfg.close_right_pad  = xml_attr_int(tag, "rightPad", g_cfg.close_right_pad);
            g_cfg.close_bottom_pad = xml_attr_int(tag, "bottomPad", g_cfg.close_bottom_pad);
            g_cfg.close_hit_slop   = xml_attr_int(tag, "hitSlop", g_cfg.close_hit_slop);
        } else if (_strnicmp(tag, "<TimerBar", 9) == 0 && isspace((unsigned char)tag[9])) {
            g_cfg.timer_visible = xml_attr_bool(tag, "visible", g_cfg.timer_visible);
            if (apply_geom) {
                g_cfg.timer_h   = xml_attr_int(tag, "h", g_cfg.timer_h);
                g_cfg.timer_gap = xml_attr_int(tag, "gap", g_cfg.timer_gap);
            }
        } else if (_strnicmp(tag, "<TipsPill", 9) == 0 && isspace((unsigned char)tag[9])) {
            g_cfg.pill_visible  = xml_attr_bool(tag, "visible", g_cfg.pill_visible);
            g_cfg.pill_w        = xml_attr_int(tag, "w", g_cfg.pill_w);
            g_cfg.pill_h        = xml_attr_int(tag, "h", g_cfg.pill_h);
            g_cfg.pill_trim_v   = xml_attr_int(tag, "trimV", g_cfg.pill_trim_v);
            g_cfg.pill_hit_slop = xml_attr_int(tag, "hitSlop", g_cfg.pill_hit_slop);
            if (apply_geom) {
                g_cfg.has_pill = 1;
                g_cfg.pill_x   = xml_attr_int(tag, "x", g_cfg.pill_x);
                g_cfg.pill_y   = xml_attr_int(tag, "y", g_cfg.pill_y);
            }
        }
        q = gt + 1;
    }
    free(xml);
    logf_("Loaded <LoadingPopup> (wide=%d visible=%d delay=%d dur=%d scale=%.2f panel=%d,%d %dx%d pill=%d,%d)",
          is_wide, g_cfg.visible, g_cfg.delay_ms, g_cfg.duration_ms, g_cfg.frame_scale,
          g_cfg.panel_x, g_cfg.panel_y, g_cfg.panel_w, g_cfg.panel_h, g_cfg.pill_x, g_cfg.pill_y);
}

static void detect_host_platform(void)
{
    char env[64] = {0};
    DWORD n = GetEnvironmentVariableA("ZUMA_HOST_PLATFORM", env, (DWORD)(sizeof(env) - 1));
    if (n > 0 && n < sizeof(env)) {
        env[n] = '\0';
        if (_stricmp(env, "android") == 0 || _stricmp(env, "ios") == 0) g_is_mobile = 1;
    }
#ifdef ZULUXER_BUILD
    g_is_zuluxer = 1;
#else
    if (GetModuleHandleA("zumaluxorport.dll") != NULL) g_is_zuluxer = 1;
#endif
}

static void add_tip(const char *title, const char *body, uint8_t prio)
{
    if (g_tip_count >= ZPP_MAX_TIPS) return;
    snprintf(g_tips[g_tip_count].title, ZPP_TITLE_CAP, "%s", title);
    snprintf(g_tips[g_tip_count].body,  ZPP_BODY_CAP,  "%s", body);
    g_tips[g_tip_count].priority = prio;
    g_tip_count++;
}

static uint32_t g_rng_state = 0x12345678u;
static uint32_t zpp_rand(void)
{
    uint32_t x = g_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng_state = x ? x : 0x9E3779B9u;
    return g_rng_state;
}

static void build_tip_deck(void)
{
    g_tip_count = 0;
    detect_host_platform();

    char gdir[MAX_PATH], path[MAX_PATH];
    zpp_get_game_dir(gdir, sizeof(gdir));
    char *txt = read_text_file("properties\\popuptips.txt", NULL);
    if (!txt && gdir[0]) {
        snprintf(path, sizeof(path), "%s\\properties\\popuptips.txt", gdir);
        txt = read_text_file(path, NULL);
    }
    if (txt) {
        char *line = txt;
        while (*line && g_tip_count < ZPP_MAX_TIPS) {
            char *nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            while (*line == ' ' || *line == '\t') line++;
            if (*line && *line != '#') {
                char *sep = strchr(line, '|');
                if (sep) {
                    *sep = '\0';
                    char *body = sep + 1;
                    while (*body == ' ' || *body == '\t') body++;
                    if (*body) add_tip(line, body, 0);
                } else {
                    add_tip("GAMEPLAY TIP", line, 0);
                }
            }
            if (!nl) break;
            line = nl + 1;
            while (*line == '\r' || *line == '\n') line++;
        }
        free(txt);
    }

    if (g_tip_count == 0) {
        add_tip("MULTIPLATFORM ZULAUNCHER",
                "Play Zuma on Windows, Linux, macOS, Android & iOS with mods and updates via ZuLauncher.", 0);
        add_tip("ANDROID & IOS CONTROLS",
                "Long-press (0.4s) or tap with 2 fingers to swap ball. Swipe with 2 fingers to scroll Achievements.", 1);
        add_tip("TOUCH DRAG & MIDDLE CLICK",
                "Quick double-tap and hold to drag. Long-press with 2 fingers (or 3-finger tap) for Middle-Click.", 1);
        add_tip("BACK BUTTON & PAUSE",
                "Press Android Back in-game to pause. In menus, Back sends ESC to close dialogs.", 1);
        add_tip("SCREEN RECORD & STREAMING",
                "Android & iOS Game Mode keep audio capture enabled. Avoid swiping the app away during first AOT load.", 1);
        if (g_is_zuluxer) {
            add_tip("LUXOR PYRAMID & 7 COLORS",
                    "ZuLuxer features 7-color Luxor spheres, Pyramid danger cover, and Spiral Edition.", 0);
        } else {
            add_tip("ACHIEVEMENTS & REWARDS",
                    "Open Trophies on Main Menu for 85 achievements, 22 rewards, and Trophy Card export.", 0);
        }
        add_tip("EXTRA ADVENTURE MODES",
                "Mods with multiple <StageProgression> entries unlock an Extra Adventure selector automatically.", 0);
        add_tip("COLORBLIND & 3D VISUALS",
                "Enable Colorblind symbols and Adaptive 3-D Visual Acceleration in Options for clearer visibility.", 0);
        add_tip("WIDESCREEN & LAYOUT.XML",
                "Customize resolutions, HUD positions, and popup coordinates anytime inside properties/layout.xml.", 0);
        add_tip("ZUPATHER MAP MAKER",
                "Create custom curves, paths, and stages visually with ZuPather on Windows, Linux, or macOS.", 0);
        add_tip("ISOLATED MOD OVERLAYS",
                "ZuLauncher keeps your vanilla Zuma folder clean by loading mods and patches from extras/ overlays.", 0);
        add_tip("DESKTOP SHORTCUTS",
                "Space pauses gameplay or swaps in menus. Press F11 to toggle fullscreen.", 2);
    }

    for (int i = 0; i < g_tip_count; ++i) g_tip_order[i] = i;
    if (g_cfg.random_order && g_tip_count > 1) {
        g_rng_state = GetTickCount() ^ (GetCurrentProcessId() << 13) ^ 0xA5A55A5Au;
        for (int i = g_tip_count - 1; i > 0; --i) {
            int j = (int)(zpp_rand() % (uint32_t)(i + 1));
            int tmp = g_tip_order[i];
            g_tip_order[i] = g_tip_order[j];
            g_tip_order[j] = tmp;
        }
        /* Prioritize platform-appropriate tip at slot 0 */
        uint8_t want_prio = g_is_mobile ? 1 : 2;
        if (g_tips[g_tip_order[0]].priority != want_prio) {
            for (int i = 1; i < g_tip_count; ++i) {
                if (g_tips[g_tip_order[i]].priority == want_prio) {
                    int tmp = g_tip_order[0];
                    g_tip_order[0] = g_tip_order[i];
                    g_tip_order[i] = tmp;
                    break;
                }
            }
        }
    }
    g_tip_pos = 0;
}

static void *load_sexy_image_stem(void *app, const char *stem)
{
    if (!app || !g_fnGetImage || !stem) return NULL;
    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, stem);
    void *img = zhu_call_sexy_get_image(g_fnGetImage, app, &ms, 1);
    if (!img || IsBadReadPtr(img, zhu_img_min_bytes())) return NULL;
    if (zhu_img_width(img) <= 0 || zhu_img_height(img) <= 0) return NULL;
    return img;
}

static void prescale_box_image(void *img, float scale)
{
    if (!img) return;
    int ow = zhu_img_width(img);
    int oh = zhu_img_height(img);
    if (ow < 60 || oh < 60 || ow > 1024 || oh > 1024) return;
    if (scale >= 0.99f) {
        g_box_cell_w = ow / 3;
        g_box_cell_h = oh / 3;
        g_box_applied_scale = 1.0f;
        return;
    }
    int sw = (int)(ow * scale + 0.5f);
    int sh = (int)(oh * scale + 0.5f);
    /* Force multiple of 3 for crisp 1:1 corner/edge tiling */
    sw = (sw / 3) * 3;
    sh = (sh / 3) * 3;
    if (sw < 48) sw = 48;
    if (sh < 48) sh = 48;

    uint32_t *bits = zhu_img_get_bits(img);
    if (!bits) {
        g_box_cell_w = ow / 3;
        g_box_cell_h = oh / 3;
        g_box_applied_scale = 1.0f;
        return;
    }

    uint32_t *tmp = (uint32_t *)malloc((size_t)sw * (size_t)sh * sizeof(uint32_t));
    if (!tmp) return;

    for (int y = 0; y < sh; ++y) {
        float sy = ((float)y + 0.5f) * (float)oh / (float)sh - 0.5f;
        if (sy < 0.0f) sy = 0.0f;
        int y0 = (int)sy;
        int y1 = (y0 + 1 < oh) ? y0 + 1 : oh - 1;
        float fy = sy - (float)y0;
        for (int x = 0; x < sw; ++x) {
            float sx = ((float)x + 0.5f) * (float)ow / (float)sw - 0.5f;
            if (sx < 0.0f) sx = 0.0f;
            int x0 = (int)sx;
            int x1 = (x0 + 1 < ow) ? x0 + 1 : ow - 1;
            float fx = sx - (float)x0;

            uint32_t p00 = bits[(size_t)y0 * (size_t)ow + (size_t)x0];
            uint32_t p10 = bits[(size_t)y0 * (size_t)ow + (size_t)x1];
            uint32_t p01 = bits[(size_t)y1 * (size_t)ow + (size_t)x0];
            uint32_t p11 = bits[(size_t)y1 * (size_t)ow + (size_t)x1];

            float w00 = (1.0f - fx) * (1.0f - fy);
            float w10 = fx * (1.0f - fy);
            float w01 = (1.0f - fx) * fy;
            float w11 = fx * fy;

            float a00 = (float)((p00 >> 24) & 0xFFu), a10 = (float)((p10 >> 24) & 0xFFu);
            float a01 = (float)((p01 >> 24) & 0xFFu), a11 = (float)((p11 >> 24) & 0xFFu);
            float a = a00 * w00 + a10 * w10 + a01 * w01 + a11 * w11;

            uint32_t out_px = 0;
            if (a > 0.5f) {
                float pr = ((p00 >> 16) & 0xFFu) * a00 * w00 + ((p10 >> 16) & 0xFFu) * a10 * w10
                         + ((p01 >> 16) & 0xFFu) * a01 * w01 + ((p11 >> 16) & 0xFFu) * a11 * w11;
                float pg = ((p00 >> 8)  & 0xFFu) * a00 * w00 + ((p10 >> 8)  & 0xFFu) * a10 * w10
                         + ((p01 >> 8)  & 0xFFu) * a01 * w01 + ((p11 >> 8)  & 0xFFu) * a11 * w11;
                float pb = (p00 & 0xFFu) * a00 * w00 + (p10 & 0xFFu) * a10 * w10
                         + (p01 & 0xFFu) * a01 * w01 + (p11 & 0xFFu) * a11 * w11;
                int ia = (int)(a + 0.5f); if (ia > 255) ia = 255;
                int ir = (int)(pr / a + 0.5f); if (ir > 255) ir = 255;
                int ig = (int)(pg / a + 0.5f); if (ig > 255) ig = 255;
                int ib = (int)(pb / a + 0.5f); if (ib > 255) ib = 255;
                out_px = ((uint32_t)ia << 24) | ((uint32_t)ir << 16) | ((uint32_t)ig << 8) | (uint32_t)ib;
            }
            tmp[(size_t)y * (size_t)sw + (size_t)x] = out_px;
        }
    }

    for (int y = 0; y < oh; ++y) {
        uint32_t *row = bits + (size_t)y * (size_t)ow;
        if (y < sh) {
            memcpy(row, tmp + (size_t)y * (size_t)sw, (size_t)sw * sizeof(uint32_t));
            if (ow > sw) memset(row + sw, 0, (size_t)(ow - sw) * sizeof(uint32_t));
        } else {
            memset(row, 0, (size_t)ow * sizeof(uint32_t));
        }
    }
    free(tmp);
    zhu_img_bits_changed(img);
    g_box_cell_w = sw / 3;
    g_box_cell_h = sh / 3;
    g_box_applied_scale = scale;
    logf_("Pre-scaled dialogbox %dx%d -> %dx%d (cell=%dx%d, scale=%.2f)",
          ow, oh, sw, sh, g_box_cell_w, g_box_cell_h, scale);
}

static void detect_btn_visual_bounds(void *img)
{
    if (!img || IsBadReadPtr(img, zhu_img_min_bytes())) return;
    int bw = zhu_img_width(img);
    int bh = zhu_img_height(img);
    int cell_w = (bw >= 300) ? (bw / 3) : ZPP_BTN_CELL_W;
    int cell_h = (bh > 0 && bh <= 96) ? bh : ZPP_BTN_CELL_H;

    g_btn_m.valid     = 0;
    g_btn_m.cell_w    = cell_w;
    g_btn_m.cell_h    = cell_h;
    g_btn_m.vis_x0    = 11;
    g_btn_m.vis_x1    = cell_w - 3;
    g_btn_m.inner_x1  = cell_w - 3;
    g_btn_m.vis_y0    = 1;
    g_btn_m.vis_y1    = (cell_h > 10) ? (cell_h - 10) : (cell_h - 1);
    g_btn_m.shadow_y1 = (cell_h > 2) ? (cell_h - 2) : (cell_h - 1);

    if (bw <= 0 || bh <= 0 || cell_w > bw || cell_h > bh) return;
    uint32_t *bits = zhu_img_get_bits(img);
    if (!bits) return;

    int x0 = cell_w, x1 = -1, y0 = cell_h, y1 = -1, sh_y1 = -1;
    for (int y = 0; y < cell_h; ++y) {
        const uint32_t *row = bits + (size_t)y * (size_t)bw;
        for (int x = 0; x < cell_w; ++x) {
            uint32_t a = (row[x] >> 24) & 0xFFu;
            if (a > 16u && y > sh_y1) sh_y1 = y;
            if (a > 200u) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
        }
    }

    if (x1 > x0 + 8 && y1 > y0 + 8) {
        int inner_x1 = x1;
        /* Detect detached right ornament bar (e.g. ZuLuxer vertical knot separated by gap) */
        int scan_lo = x1 - 12;
        if (scan_lo < x0 + 20) scan_lo = x0 + 20;
        int y_top_end = y0 + 3;
        if (y_top_end >= cell_h) y_top_end = cell_h - 1;
        for (int gx = x1 - 2; gx >= scan_lo && gx >= x1 - 10; --gx) {
            int gap = 1;
            for (int y = y0; y <= y_top_end; ++y) {
                uint32_t a = (bits[(size_t)y * (size_t)bw + (size_t)gx] >> 24) & 0xFFu;
                if (a >= 64u) { gap = 0; break; }
            }
            if (gap) {
                int right_solid = 0;
                for (int rx = gx + 1; rx <= x1; ++rx) {
                    for (int y = y0; y <= y1; ++y) {
                        uint32_t a = (bits[(size_t)y * (size_t)bw + (size_t)rx] >> 24) & 0xFFu;
                        if (a > 200u) { right_solid = 1; break; }
                    }
                    if (right_solid) break;
                }
                if (right_solid) {
                    inner_x1 = gx - 1;
                    break;
                }
            }
        }

        g_btn_m.valid     = 1;
        g_btn_m.vis_x0    = x0;
        g_btn_m.vis_x1    = x1;
        g_btn_m.inner_x1  = inner_x1;
        g_btn_m.vis_y0    = y0;
        g_btn_m.vis_y1    = y1;
        g_btn_m.shadow_y1 = (sh_y1 >= y1) ? sh_y1 : y1;
        logf_("Btn metrics: cell=%dx%d vis_x=[%d..%d] inner_x1=%d vis_y=[%d..%d] sh_y1=%d",
              cell_w, cell_h, x0, x1, inner_x1, y0, y1, g_btn_m.shadow_y1);
    }
}

static void ensure_assets_loaded(void *app)
{
    if (g_assets_tried || !app || !g_fnGetImage) return;
    g_assets_tried = 1;

    g_img_box = load_sexy_image_stem(app, "images\\dialogbox");
    if (g_img_box) prescale_box_image(g_img_box, g_cfg.frame_scale);

    g_img_btn = load_sexy_image_stem(app, "images\\DialogButton");
    if (!g_img_btn) g_img_btn = load_sexy_image_stem(app, "images\\Dialogbutton");
    if (g_img_btn) detect_btn_visual_bounds(g_img_btn);

    g_img_icon = load_sexy_image_stem(app, "images\\SMALLFROGonPAD");
    if (!g_img_icon) g_img_icon = load_sexy_image_stem(app, "images\\GauntSUNGEM");
    if (!g_img_icon) {
        g_img_icon = load_sexy_image_stem(app, "images\\COIN");
        if (g_img_icon) g_icon_is_strip = 1;
    }
    logf_("Assets loaded: box=%p(%dx%d) btn=%p icon=%p strip=%d",
          g_img_box, g_box_cell_w * 3, g_box_cell_h * 3, g_img_btn, g_img_icon, g_icon_is_strip);
}

/* ------------------------------ Drawing Helpers ------------------------------ */

static void fill_rgba(void *g, int x, int y, int w, int h, uint32_t rgb, int a)
{
    if (!g || !g_fnFillRect || !g_fnSetColor || w <= 0 || h <= 0) return;
    int col[4] = { (int)((rgb >> 16) & 0xFFu), (int)((rgb >> 8) & 0xFFu), (int)(rgb & 0xFFu), a };
    g_fnSetColor(g, col);
    g_fnFillRect(g, x, y, w, h);
}

static void draw_img_src_local(void *g, void *img, int dx, int dy, int sx, int sy, int sw, int sh)
{
    if (!g || !img || sw <= 0 || sh <= 0) return;
    if (g_fnDrawSrc) {
        int sr[4] = { sx, sy, sw, sh };
        g_fnDrawSrc(g, img, dx, dy, sr);
    } else if (g_fnDrawDstSrc) {
        int dr[4] = { dx, dy, sw, sh };
        int sr[4] = { sx, sy, sw, sh };
        g_fnDrawDstSrc(g, img, dr, sr);
    }
}

static void draw_img_stretch_local(void *g, void *img, int dx, int dy, int dw, int dh,
                                   int sx, int sy, int sw, int sh)
{
    if (!g || !img || !g_fnDrawDstSrc || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
    int dr[4] = { dx, dy, dw, dh };
    int sr[4] = { sx, sy, sw, sh };
    g_fnDrawDstSrc(g, img, dr, sr);
}

/* Engine-accurate 1:1 3x3 tiled dialogbox (zero stretching, zero dark backing rectangle) */
static void draw_dialog_box_tiled(void *g, int tx, int ty, int fx, int fy, int fw, int fh)
{
    if (!g_img_box || g_box_cell_w < 8 || g_box_cell_h < 8) {
        fill_rgba(g, fx - tx, fy - ty, fw, fh, 0x3D5236u, 240);
        return;
    }
    int cw = g_box_cell_w;
    int ch = g_box_cell_h;
    if (fw < cw * 2) fw = cw * 2;
    if (fh < ch * 2) fh = ch * 2;
    int lx = fx - tx;
    int ly = fy - ty;

    if (g_fnSetColorize) g_fnSetColorize(g, 0);
    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);

    /* Center interior 1:1 tiled */
    for (int cy = ch; cy < fh - ch; cy += ch) {
        int th = fh - ch - cy;
        if (th > ch) th = ch;
        for (int cx = cw; cx < fw - cw; cx += cw) {
            int tw = fw - cw - cx;
            if (tw > cw) tw = cw;
            draw_img_src_local(g, g_img_box, lx + cx, ly + cy, cw, ch, tw, th);
        }
    }
    /* Top & bottom edges 1:1 tiled */
    for (int cx = cw; cx < fw - cw; cx += cw) {
        int tw = fw - cw - cx;
        if (tw > cw) tw = cw;
        draw_img_src_local(g, g_img_box, lx + cx, ly,           cw, 0,      tw, ch);
        draw_img_src_local(g, g_img_box, lx + cx, ly + fh - ch, cw, ch * 2, tw, ch);
    }
    /* Left & right edges 1:1 tiled */
    for (int cy = ch; cy < fh - ch; cy += ch) {
        int th = fh - ch - cy;
        if (th > ch) th = ch;
        draw_img_src_local(g, g_img_box, lx,           ly + cy, 0,      ch, cw, th);
        draw_img_src_local(g, g_img_box, lx + fw - cw, ly + cy, cw * 2, ch, cw, th);
    }
    /* 4 corners 1:1 */
    draw_img_src_local(g, g_img_box, lx,           ly,           0,      0,      cw, ch);
    draw_img_src_local(g, g_img_box, lx + fw - cw, ly,           cw * 2, 0,      cw, ch);
    draw_img_src_local(g, g_img_box, lx,           ly + fh - ch, 0,      ch * 2, cw, ch);
    draw_img_src_local(g, g_img_box, lx + fw - cw, ly + fh - ch, cw * 2, ch * 2, cw, ch);
}

/* 1:1 sliced 3-state DialogButton (3x cell_w x cell_h) preserving compact borders & returning optical center */
static void draw_dialog_btn_sliced(void *g, int lx, int ly, int w, int h, int state, int trim_v,
                                   int *out_cx, int *out_cy)
{
    if (!g_img_btn) {
        uint32_t bg = (state == 0) ? 0x3F6A2Cu : (state == 1 ? 0x6A3A82u : 0x512A65u);
        fill_rgba(g, lx, ly, w, h, bg, 255);
        if (out_cx) *out_cx = lx + w / 2;
        if (out_cy) *out_cy = ly + h / 2;
        return;
    }
    if (state < 0 || state > 2) state = 0;

    int bw = zhu_img_width(g_img_btn);
    int bh = zhu_img_height(g_img_btn);
    int cell_w = g_btn_m.valid ? g_btn_m.cell_w : ((bw >= 300) ? (bw / 3) : ZPP_BTN_CELL_W);
    int cell_h = g_btn_m.valid ? g_btn_m.cell_h : ((bh > 0 && bh <= 96) ? bh : ZPP_BTN_CELL_H);
    int sx0 = state * cell_w;

    int vis_x0    = g_btn_m.vis_x0;
    int inner_x1  = g_btn_m.inner_x1;
    int vis_y0    = g_btn_m.vis_y0;
    int vis_y1    = g_btn_m.vis_y1;
    int shadow_y1 = g_btn_m.shadow_y1;
    if (vis_y0 < 0) vis_y0 = 0;
    if (vis_y1 >= cell_h) vis_y1 = cell_h - 1;
    if (vis_y1 < vis_y0) vis_y1 = vis_y0;
    if (shadow_y1 < vis_y1) shadow_y1 = vis_y1;
    if (shadow_y1 >= cell_h) shadow_y1 = cell_h - 1;

    int vis_h = vis_y1 - vis_y0 + 1;
    int draw_src_h = shadow_y1 + 1;
    if (draw_src_h < 1) draw_src_h = 1;
    if (draw_src_h > cell_h) draw_src_h = cell_h;

    int cap_l = ZPP_BTN_CAP_L;
    int cap_r = ZPP_BTN_CAP_R;
    if (cap_l + cap_r > w) {
        cap_l = w / 2;
        cap_r = w - cap_l;
    }
    int mid_w = w - cap_l - cap_r;
    int src_mid_x = sx0 + cap_l;
    int src_mid_w = cell_w - cap_l - cap_r;
    if (src_mid_w < 8) src_mid_w = 8;

    if (g_fnSetColorize) g_fnSetColorize(g, 0);
    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);

    int cy = ly + h / 2;
    if (vis_h <= 34 || trim_v <= 0) {
        /* Compact art (e.g. ZuLuxer vis_h=27) or no vertical trim: draw unchopped horizontal 3-slice */
        int sh = (h > 0 && draw_src_h > h) ? h : draw_src_h;
        if (sh > cell_h) sh = cell_h;
        int dy_top = ly + (h - vis_h) / 2 - vis_y0;
        if (h < sh) {
            dy_top = ly;
        } else {
            if (dy_top < ly) dy_top = ly;
            if (dy_top + sh > ly + h) dy_top = ly + h - sh;
        }
        draw_img_src_local(g, g_img_btn, lx, dy_top, sx0, 0, cap_l, sh);
        if (mid_w > 0) {
            for (int cx = 0; cx < mid_w; cx += src_mid_w) {
                int tw = mid_w - cx;
                if (tw > src_mid_w) tw = src_mid_w;
                draw_img_src_local(g, g_img_btn, lx + cap_l + cx, dy_top, src_mid_x, 0, tw, sh);
            }
        }
        draw_img_src_local(g, g_img_btn, lx + w - cap_r, dy_top, sx0 + cell_w - cap_r, 0, cap_r, sh);
        cy = dy_top + (vis_y0 + vis_y1) / 2;
    } else {
        /* Tall art (e.g. Vanilla/ZuCompleluxe vis_h=38): trim centered at solid visual midpoint */
        int eff_trim = trim_v;
        if (eff_trim > 10) eff_trim = 10;
        int max_trim = vis_h - 24;
        if (max_trim < 0) max_trim = 0;
        if (h > 0 && draw_src_h - eff_trim > h) {
            int need_trim = draw_src_h - h;
            if (need_trim > eff_trim) eff_trim = need_trim;
        }
        if (eff_trim > max_trim) eff_trim = max_trim;

        int vis_cy = (vis_y0 + vis_y1 + 1) / 2;
        int top_h = vis_cy - eff_trim / 2;
        int bot_sy = top_h + eff_trim;
        if (top_h < 1) { top_h = 1; bot_sy = 1 + eff_trim; }
        if (bot_sy > draw_src_h - 1) {
            bot_sy = draw_src_h - 1;
            top_h = bot_sy - eff_trim;
            if (top_h < 0) top_h = 0;
        }
        int bot_h = draw_src_h - bot_sy;
        int out_h = top_h + bot_h;
        int dy_top = ly + (h - out_h) / 2;
        if (dy_top < ly) dy_top = ly;
        int dy_bot = dy_top + top_h;

        /* Top band */
        draw_img_src_local(g, g_img_btn, lx, dy_top, sx0, 0, cap_l, top_h);
        if (mid_w > 0) {
            for (int cx = 0; cx < mid_w; cx += src_mid_w) {
                int tw = mid_w - cx;
                if (tw > src_mid_w) tw = src_mid_w;
                draw_img_src_local(g, g_img_btn, lx + cap_l + cx, dy_top, src_mid_x, 0, tw, top_h);
            }
        }
        draw_img_src_local(g, g_img_btn, lx + w - cap_r, dy_top, sx0 + cell_w - cap_r, 0, cap_r, top_h);

        /* Bottom band */
        draw_img_src_local(g, g_img_btn, lx, dy_bot, sx0, bot_sy, cap_l, bot_h);
        if (mid_w > 0) {
            for (int cx = 0; cx < mid_w; cx += src_mid_w) {
                int tw = mid_w - cx;
                if (tw > src_mid_w) tw = src_mid_w;
                draw_img_src_local(g, g_img_btn, lx + cap_l + cx, dy_bot, src_mid_x, bot_sy, tw, bot_h);
            }
        }
        draw_img_src_local(g, g_img_btn, lx + w - cap_r, dy_bot, sx0 + cell_w - cap_r, bot_sy, cap_r, bot_h);

        int drawn_vis_y1 = vis_y1 - eff_trim;
        if (drawn_vis_y1 < vis_y0) drawn_vis_y1 = vis_y0;
        cy = dy_top + (vis_y0 + drawn_vis_y1) / 2;
    }

    int solid_l = vis_x0;
    if (ZPP_BTN_CAP_L > 0 && cap_l < ZPP_BTN_CAP_L) {
        solid_l = (vis_x0 * cap_l) / ZPP_BTN_CAP_L;
    }
    int right_pad = cell_w - 1 - inner_x1;
    if (right_pad < 0) right_pad = 0;
    if (ZPP_BTN_CAP_R > 0 && cap_r < ZPP_BTN_CAP_R) {
        right_pad = (right_pad * cap_r) / ZPP_BTN_CAP_R;
    }
    int solid_r = w - 1 - right_pad;
    if (solid_r < solid_l) solid_r = solid_l;
    if (out_cx) *out_cx = lx + (solid_l + solid_r + 1) / 2;
    if (out_cy) *out_cy = cy;
}

static uint32_t lerp_rgb(uint32_t a, uint32_t b, int i, int max_i)
{
    if (max_i <= 0) return a;
    int r = (int)((a >> 16) & 0xFFu) + (((int)((b >> 16) & 0xFFu) - (int)((a >> 16) & 0xFFu)) * i) / max_i;
    int g = (int)((a >> 8)  & 0xFFu) + (((int)((b >> 8)  & 0xFFu) - (int)((a >> 8)  & 0xFFu)) * i) / max_i;
    int bl= (int)(a & 0xFFu)         + (((int)(b & 0xFFu)         - (int)(a & 0xFFu))         * i) / max_i;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

/* Uniform 11x11 procedural symbols: 0=left arrow, 1=right arrow, 2=symmetric cross */
static void draw_btn_symbol(void *g, int kind, int cx, int cy, int pressed)
{
    int x0 = cx - 5 + (pressed ? 1 : 0);
    int y0 = cy - 5 + (pressed ? 1 : 0);
    static const uint32_t c_top = 0xFFFCE0u;
    static const uint32_t c_bot = 0xC9A94Bu;
    static const uint32_t c_sh  = 0x0A1405u;

    /* Pass 1: sharp 1px shadow offset (+1, +1) */
    for (int r = 0; r < 11; ++r) {
        if (kind == 0) {
            int d = r < 5 ? (5 - r) : (r - 5);
            int start = d * 2 - 1;
            if (start < 0) start = 0;
            if (start < 11) fill_rgba(g, x0 + start + 1, y0 + r + 1, 11 - start, 1, c_sh, 220);
        } else if (kind == 1) {
            int d = r < 5 ? (5 - r) : (r - 5);
            int len = 11 - (d * 2 - 1);
            if (len > 11) len = 11;
            if (len > 0) fill_rgba(g, x0 + 1, y0 + r + 1, len, 1, c_sh, 220);
        } else {
            int s = (r - 1 >= 0) ? r - 1 : 0;
            int e = (r + 1 <= 10) ? r + 1 : 10;
            fill_rgba(g, x0 + s + 1, y0 + r + 1, e - s + 1, 1, c_sh, 220);
            int s2 = 10 - e;
            int e2 = 10 - s;
            fill_rgba(g, x0 + s2 + 1, y0 + r + 1, e2 - s2 + 1, 1, c_sh, 220);
        }
    }
    /* Pass 2: ivory-gold vertical gradient foreground */
    for (int r = 0; r < 11; ++r) {
        uint32_t col = lerp_rgb(c_top, c_bot, r, 10);
        if (kind == 0) {
            int d = r < 5 ? (5 - r) : (r - 5);
            int start = d * 2 - 1;
            if (start < 0) start = 0;
            if (start < 11) fill_rgba(g, x0 + start, y0 + r, 11 - start, 1, col, 255);
        } else if (kind == 1) {
            int d = r < 5 ? (5 - r) : (r - 5);
            int len = 11 - (d * 2 - 1);
            if (len > 11) len = 11;
            if (len > 0) fill_rgba(g, x0, y0 + r, len, 1, col, 255);
        } else {
            int s = (r - 1 >= 0) ? r - 1 : 0;
            int e = (r + 1 <= 10) ? r + 1 : 10;
            fill_rgba(g, x0 + s, y0 + r, e - s + 1, 1, col, 255);
            int s2 = 10 - e;
            int e2 = 10 - s;
            fill_rgba(g, x0 + s2, y0 + r, e2 - s2 + 1, 1, col, 255);
        }
    }
}

static void *pick_font(void **pp_pref)
{
    if (pp_pref && *pp_pref && !IsBadReadPtr(*pp_pref, sizeof(void *))) return *pp_pref;
    if (g_ppFont10 && *g_ppFont10 && !IsBadReadPtr(*g_ppFont10, sizeof(void *))) return *g_ppFont10;
    if (g_ppFontDialog && *g_ppFontDialog && !IsBadReadPtr(*g_ppFontDialog, sizeof(void *))) return *g_ppFontDialog;
    if (g_ppFont12 && *g_ppFont12 && !IsBadReadPtr(*g_ppFont12, sizeof(void *))) return *g_ppFont12;
    return NULL;
}

static int font_str_w(void *font, const char *txt)
{
    if (!font || !txt || !txt[0] || IsBadReadPtr(font, sizeof(void *))) return 0;
    void **vt = *(void ***)font;
    if (!vt || IsBadCodePtr((FARPROC)(uintptr_t)vt[0x1C / 4])) return 0;
    typedef int (__attribute__((thiscall)) *StrWFn)(void *, const void *);
    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, txt);
    return ((StrWFn)vt[0x1C / 4])(font, &ms);
}

static int font_ascent(void *font)
{
    if (!font || IsBadReadPtr(font, sizeof(void *))) return 10;
    void **vt = *(void ***)font;
    if (!vt || IsBadCodePtr((FARPROC)(uintptr_t)vt[0x08 / 4])) return 10;
    typedef int (__attribute__((thiscall)) *AscFn)(void *);
    int a = ((AscFn)vt[0x08 / 4])(font);
    return (a > 4 && a < 64) ? a : 10;
}

static void draw_str_shadow(void *g, void *font, const char *txt, int x, int y, uint32_t rgb, int alpha)
{
    if (!g || !font || !txt || !txt[0] || !g_fnSetFont || !g_fnSetColor || !g_fnDrawString) return;
    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, txt);
    g_fnSetFont(g, font);
    int sh[4] = { 10, 14, 6, (245 * alpha) / 255 };
    g_fnSetColor(g, sh);
    g_fnDrawString(g, &ms, x + 1, y + 1);
    int fg[4] = { (int)((rgb >> 16) & 0xFFu), (int)((rgb >> 8) & 0xFFu), (int)(rgb & 0xFFu), alpha };
    g_fnSetColor(g, fg);
    g_fnDrawString(g, &ms, x, y);
}

static void draw_wrapped_body(void *g, void *font, const char *text, int x, int y_base, int max_w, int line_gap, uint32_t rgb)
{
    if (!font || !text || !text[0] || max_w < 40) return;
    char lines[3][ZPP_BODY_CAP];
    int nlines = 0;
    const char *p = text;
    while (*p && nlines < 2) {
        while (*p == ' ') p++;
        if (!*p) break;
        char cur[ZPP_BODY_CAP] = "";
        int cur_len = 0;
        const char *best_end = p;
        const char *scan = p;
        while (*scan) {
            while (*scan == ' ') scan++;
            if (!*scan) break;
            const char *wstart = scan;
            while (*scan && *scan != ' ') scan++;
            int wlen = (int)(scan - wstart);
            char cand[ZPP_BODY_CAP];
            if (cur_len == 0) {
                int cpy = (wlen < ZPP_BODY_CAP - 1) ? wlen : ZPP_BODY_CAP - 1;
                memcpy(cand, wstart, (size_t)cpy);
                cand[cpy] = '\0';
            } else {
                snprintf(cand, sizeof(cand), "%s %.*s", cur, wlen, wstart);
            }
            if (cur_len > 0 && font_str_w(font, cand) > max_w) break;
            snprintf(cur, sizeof(cur), "%s", cand);
            cur_len = (int)strlen(cur);
            best_end = scan;
        }
        if (cur_len == 0) break;
        snprintf(lines[nlines++], ZPP_BODY_CAP, "%s", cur);
        p = best_end;
    }
    for (int i = 0; i < nlines; ++i) {
        draw_str_shadow(g, font, lines[i], x, y_base + i * line_gap, rgb, 255);
    }
}

static void compute_layout_rects(int W, int H)
{
    int is_wide = (W * 3 > H * 4) ? 1 : 0;
    if (!g_cfg_loaded || g_cfg_for_wide != is_wide) {
        load_layout_xml(is_wide);
    }

    int base_w = is_wide ? 1200 : 640;
    int base_h = is_wide ? 675  : 480;
    float sx = (float)W / (float)base_w;
    float sy = (float)H / (float)base_h;

    int pw = (int)(g_cfg.panel_w * sx + 0.5f);
    int ph = (int)(g_cfg.panel_h * sy + 0.5f);
    int px = (int)(g_cfg.panel_x * sx + 0.5f);
    int py = (int)(g_cfg.panel_y * sy + 0.5f);

    if (g_box_cell_w >= 8 && W == base_w && H == base_h) {
        /* Keep exact tile alignment on canonical 4:3 & 16:9 */
        pw = g_cfg.panel_w;
        ph = g_cfg.panel_h;
        px = g_cfg.panel_x;
        py = g_cfg.panel_y;
    }
    int fallback_used = 0;
    if (pw > W - 16) {
        fallback_used = 1;
        if (is_wide) {
            px = (int)(249 * sx + 0.5f); py = (int)(322 * sy + 0.5f);
            pw = (int)(702 * sx + 0.5f); ph = (int)(150 * sy + 0.5f);
        } else {
            px = (int)(77 * sx + 0.5f);  py = (int)(200 * sy + 0.5f);
            pw = (int)(486 * sx + 0.5f); ph = (int)(150 * sy + 0.5f);
        }
        if (pw > W - 8) pw = W - 8;
    }
    if (px < 4) px = 4;
    if (py < 4) py = 4;
    if (px + pw > W - 4) px = W - 4 - pw;
    if (py + ph > H - 4) py = H - 4 - ph;

    g_rc_card.left   = px;
    g_rc_card.top    = py;
    g_rc_card.right  = px + pw;
    g_rc_card.bottom = py + ph;

    /* Prev & Next on bottom-left; Close on bottom-right */
    int prx = px + g_cfg.prev_offset_x;
    int pry = py + ph - g_cfg.prev_bottom_pad - g_cfg.prev_h;
    g_rc_prev.left   = prx;
    g_rc_prev.top    = pry;
    g_rc_prev.right  = prx + g_cfg.prev_w;
    g_rc_prev.bottom = pry + g_cfg.prev_h;

    int nxx = g_rc_prev.right + g_cfg.next_gap;
    int nxy = pry;
    g_rc_next.left   = nxx;
    g_rc_next.top    = nxy;
    g_rc_next.right  = nxx + g_cfg.next_w;
    g_rc_next.bottom = nxy + g_cfg.next_h;

    int clx = px + pw - g_cfg.close_right_pad - g_cfg.close_w;
    int cly = py + ph - g_cfg.close_bottom_pad - g_cfg.close_h;
    g_rc_close.left   = clx;
    g_rc_close.top    = cly;
    g_rc_close.right  = clx + g_cfg.close_w;
    g_rc_close.bottom = cly + g_cfg.close_h;

    int plx = fallback_used
            ? (is_wide ? (int)(1080 * sx + 0.5f) : (int)(532 * sx + 0.5f))
            : (int)(g_cfg.pill_x * sx + 0.5f);
    int ply = fallback_used
            ? (is_wide ? (int)(18 * sy + 0.5f) : (int)(10 * sy + 0.5f))
            : (int)(g_cfg.pill_y * sy + 0.5f);
    if (!fallback_used && W == base_w && H == base_h) {
        plx = g_cfg.pill_x;
        ply = g_cfg.pill_y;
    }
    if (plx + g_cfg.pill_w > W - 4) plx = W - 4 - g_cfg.pill_w;
    if (ply < 4) ply = 4;
    g_rc_pill.left   = plx;
    g_rc_pill.top    = ply;
    g_rc_pill.right  = plx + g_cfg.pill_w;
    g_rc_pill.bottom = ply + g_cfg.pill_h;
}

static int pt_in_rect_slop(int x, int y, const RECT *r, int slop)
{
    return x >= r->left - slop && x < r->right + slop &&
           y >= r->top - slop  && y < r->bottom + slop;
}

static void play_button_click(void *app)
{
    if (!app || !g_pSoundBtn1 || IsBadReadPtr(app, sizeof(void *)) || IsBadReadPtr(g_pSoundBtn1, sizeof(int))) return;
    int sid = *g_pSoundBtn1;
    if (sid < 0 || sid > 4096) return;
    void **vt = *(void ***)app;
    size_t slot = zuma_abi_is_vc80() ? (0xD8u / 4u) : (0x9Cu / 4u);
    if (!vt || IsBadReadPtr(vt + slot, sizeof(void *))) return;
    typedef void (__attribute__((thiscall)) *PlayFn)(void *, int);
    PlayFn fn = (PlayFn)(uintptr_t)vt[slot];
    if (fn && !IsBadCodePtr((FARPROC)(uintptr_t)fn)) fn(app, sid);
}

static void mark_dirty(void *w)
{
    if (!w || IsBadReadPtr(w, sizeof(void *))) return;
    size_t slot = zuma_abi_is_vc80() ? (0x4Cu / 4u) : (0xACu / 4u);
    void **vt = *(void ***)w;
    if (!vt || IsBadReadPtr(vt, (slot + 1u) * sizeof(void *))) return;
    ZppMarkDirtyFn fn = (ZppMarkDirtyFn)(uintptr_t)vt[slot];
    if (fn && !IsBadCodePtr((FARPROC)(uintptr_t)fn)) fn(w);
}

static void *get_live_loading(void *app)
{
    if (!app || IsBadReadPtr(app, 0x10u)) return NULL;
    size_t off = zuma_abi_is_vc80() ? (0x5F0u + zuma_abi_app_bias()) : 0x5FCu;
    if (IsBadReadPtr((const uint8_t *)app + off, sizeof(void *))) return NULL;
    return *(void *const *)((const uint8_t *)app + off);
}

static void *get_live_mm(void *app)
{
    if (!app || IsBadReadPtr(app, 0x10u)) return NULL;
    size_t off = zuma_abi_is_vc80() ? (0x5DCu + zuma_abi_app_bias()) : 0x5E8u;
    if (IsBadReadPtr((const uint8_t *)app + off, sizeof(void *))) return NULL;
    return *(void *const *)((const uint8_t *)app + off);
}

static void client_to_game_fb(HWND hwnd, LPARAM lp, int W, int H, int *out_fx, int *out_fy)
{
    int mx = (int)(short)LOWORD(lp), my = (int)(short)HIWORD(lp);
    int fx = mx, fy = my;
    int handled_fs = 0;
    HMODULE hDisp = GetModuleHandleA("zumadisplay.dll");
    if (hDisp) {
        typedef void (__cdecl *S2GFn)(int, int, int *, int *);
        S2GFn fn = (S2GFn)(uintptr_t)GetProcAddress(hDisp, "ZDISP_ScreenToGameCoords");
        if (fn) {
            int tx0 = 0, ty0 = 0, tx1 = 1000, ty1 = 1000;
            fn(0, 0, &tx0, &ty0);
            fn(1000, 1000, &tx1, &ty1);
            if (tx0 != 0 || ty0 != 0 || tx1 != 1000 || ty1 != 1000) {
                fn(mx, my, &fx, &fy);
                handled_fs = 1;
            }
        }
    }
    if (!handled_fs && hwnd && IsWindow(hwnd)) {
        RECT cr;
        if (GetClientRect(hwnd, &cr) && cr.right > 0 && cr.bottom > 0 && (cr.right != W || cr.bottom != H)) {
            fx = (mx * W) / cr.right;
            fy = (my * H) / cr.bottom;
        }
    }
    if (out_fx) *out_fx = fx;
    if (out_fy) *out_fy = fy;
}

static void advance_tip(int delta)
{
    if (g_tip_count <= 0) return;
    g_tip_pos = (g_tip_pos + delta) % g_tip_count;
    if (g_tip_pos < 0) g_tip_pos += g_tip_count;
    g_timer_elapsed_ms = 0;
    g_last_tick_ms = GetTickCount();
}

static int hit_test_active_btn(int fx, int fy)
{
    if (g_state == ZPP_STATE_VISIBLE) {
        if (g_cfg.close_visible && pt_in_rect_slop(fx, fy, &g_rc_close, g_cfg.close_hit_slop)) return 3;
        if (g_cfg.prev_visible  && pt_in_rect_slop(fx, fy, &g_rc_prev,  g_cfg.prev_hit_slop))  return 1;
        if (g_cfg.next_visible  && pt_in_rect_slop(fx, fy, &g_rc_next,  g_cfg.next_hit_slop))  return 2;
    } else if (g_state == ZPP_STATE_HIDDEN) {
        if (g_cfg.pill_visible  && pt_in_rect_slop(fx, fy, &g_rc_pill,  g_cfg.pill_hit_slop))  return 4;
    }
    return 0;
}

static LRESULT CALLBACK hk_WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (g_dismissed_by_mainmenu || !g_cfg.visible || g_state == ZPP_STATE_DELAY) {
        return g_orig_wndproc ? CallWindowProcA(g_orig_wndproc, hwnd, msg, wp, lp)
                              : DefWindowProcA(hwnd, msg, wp, lp);
    }
    if (msg == WM_MOUSEMOVE || msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK) {
        void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
        void *loading = app ? get_live_loading(app) : NULL;
        if (!app || !loading || get_live_mm(app) || zhu_app_board(app)) {
            return g_orig_wndproc ? CallWindowProcA(g_orig_wndproc, hwnd, msg, wp, lp)
                                  : DefWindowProcA(hwnd, msg, wp, lp);
        }
        int W = 640, H = 480;
        get_screen_dims(app, &W, &H);
        compute_layout_rects(W, H);
        int fx = 0, fy = 0;
        client_to_game_fb(hwnd, lp, W, H, &fx, &fy);

        if (msg == WM_MOUSEMOVE) {
            int hb = hit_test_active_btn(fx, fy);
            int hc = (g_state == ZPP_STATE_VISIBLE && pt_in_rect_slop(fx, fy, &g_rc_card, 0)) ? 1 : 0;
            if (hb != g_hover_btn || hc != g_hover_card) {
                g_hover_btn = hb;
                g_hover_card = hc;
                if (g_fnSetCursor) g_fnSetCursor(app, hb ? 1 : 0);
                mark_dirty(loading);
            }
        } else if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
            int hb = hit_test_active_btn(fx, fy);
            if (hb != 0) {
                g_pressed_btn = hb;
                g_hover_btn = hb;
                play_button_click(app);
                mark_dirty(loading);
                return 0;
            }
            if (g_state == ZPP_STATE_VISIBLE && pt_in_rect_slop(fx, fy, &g_rc_card, 0)) {
                return 0;
            }
        } else if (msg == WM_LBUTTONUP) {
            if (g_pressed_btn != 0) {
                int pb = g_pressed_btn;
                g_pressed_btn = 0;
                int hb = hit_test_active_btn(fx, fy);
                if (hb == pb) {
                    if (pb == 1) {
                        advance_tip(-1);
                    } else if (pb == 2) {
                        advance_tip(1);
                    } else if (pb == 3) {
                        g_state = ZPP_STATE_HIDDEN;
                        g_hover_btn = 0;
                        g_hover_card = 0;
                        if (g_fnSetCursor) g_fnSetCursor(app, 0);
                    } else if (pb == 4) {
                        advance_tip(1);
                        g_state = ZPP_STATE_VISIBLE;
                        g_hover_btn = 0;
                        if (g_fnSetCursor) g_fnSetCursor(app, 0);
                    }
                }
                mark_dirty(loading);
                return 0;
            }
            if (g_state == ZPP_STATE_VISIBLE && pt_in_rect_slop(fx, fy, &g_rc_card, 0)) {
                return 0;
            }
        }
    }
    return g_orig_wndproc ? CallWindowProcA(g_orig_wndproc, hwnd, msg, wp, lp)
                          : DefWindowProcA(hwnd, msg, wp, lp);
}

static void __attribute__((thiscall)) hk_LoadingScreen_Draw(void *loading, void *g)
{
    if (g_orig_loading_draw) g_orig_loading_draw(loading, g);
    if (g_dismissed_by_mainmenu || !g_cfg.visible || g_state == ZPP_STATE_DELAY || !g) return;

    void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
    if (!app || get_live_mm(app) || zhu_app_board(app)) return;

    int W = 640, H = 480;
    get_screen_dims(app, &W, &H);
    compute_layout_rects(W, H);
    ensure_assets_loaded(app);

    int tx = 0, ty = 0;
    zhu_gfx_trans_xy(g, &tx, &ty);
    int *clip = (int *)zhu_gfx_clip_rect(g);
    int orig_clip[4];
    memcpy(orig_clip, clip, 16);
    /* Expand clip rect to full framebuffer so top-right ? TIPS renders unclipped on 16:9 */
    clip[0] = 0; clip[1] = 0; clip[2] = W; clip[3] = H;

    if (g_state == ZPP_STATE_HIDDEN) {
        if (g_cfg.pill_visible) {
            int plx = g_rc_pill.left - tx;
            int ply = g_rc_pill.top  - ty;
            int pst = (g_pressed_btn == 4) ? 2 : (g_hover_btn == 4 ? 1 : 0);
            int pcx = plx + g_cfg.pill_w / 2;
            int pcy = ply + g_cfg.pill_h / 2;
            draw_dialog_btn_sliced(g, plx, ply, g_cfg.pill_w, g_cfg.pill_h, pst, g_cfg.pill_trim_v, &pcx, &pcy);
            void *fnt = pick_font(g_ppFontDialog ? g_ppFontDialog : g_ppFont10);
            if (fnt) {
                const char *lbl = "? TIPS";
                int lw = font_str_w(fnt, lbl);
                int ox = pcx - lw / 2 + (pst == 2 ? 1 : 0);
                int oy = pcy + (font_ascent(fnt) * 2) / 5 + (pst == 2 ? 1 : 0);
                draw_str_shadow(g, fnt, lbl, ox, oy, pst == 0 ? 0xD5E520u : 0xFFFFFFu, 255);
            }
        }
        memcpy(clip, orig_clip, 16);
        return;
    }

    /* ZPP_STATE_VISIBLE: Popup card ONLY (strict mutual exclusion: NO ? TIPS button!) */
    int fx = g_rc_card.left, fy = g_rc_card.top;
    int fw = g_rc_card.right - g_rc_card.left;
    int fh = g_rc_card.bottom - g_rc_card.top;
    int lx = fx - tx, ly = fy - ty;

    draw_dialog_box_tiled(g, tx, ty, fx, fy, fw, fh);

    const ZppTip *tip = (g_tip_count > 0) ? &g_tips[g_tip_order[g_tip_pos]] : NULL;

    /* Header: gold title left + uniform <N>s right + divider line */
    void *fnt_hdr = pick_font(g_ppFont12 ? g_ppFont12 : g_ppFontDialog);
    void *fnt_st  = pick_font(g_ppFontDialog ? g_ppFontDialog : g_ppFont10);
    if (g_cfg.header_visible) {
        int hy = ly + g_cfg.header_title_y + font_ascent(fnt_hdr);
        if (tip && fnt_hdr) {
            draw_str_shadow(g, fnt_hdr, tip->title, lx + g_cfg.header_title_x, hy, 0xFFE14Du, 255);
        }
        if (fnt_st) {
            int rem_ms = g_cfg.duration_ms - g_timer_elapsed_ms;
            if (rem_ms < 0) rem_ms = 0;
            int rem_s = (rem_ms + 999) / 1000;
            if (rem_s < 1) rem_s = 1;
            char sbuf[16];
            snprintf(sbuf, sizeof(sbuf), "%ds", rem_s);
            int sw = font_str_w(fnt_st, sbuf);
            uint32_t scol = (g_cfg.pause_on_hover && g_hover_card) ? 0xFFE14Du : 0xD8E2B8u;
            draw_str_shadow(g, fnt_st, sbuf, lx + fw - g_cfg.header_status_right_pad - sw, hy, scol, 255);
        }
        int div_y = ly + g_cfg.header_title_y + font_ascent(fnt_hdr) + g_cfg.header_divider_dy + 3;
        fill_rgba(g, lx + 28, div_y, fw - 56, 1, 0xC8AD55u, 150);
        fill_rgba(g, lx + 28, div_y + 1, fw - 56, 1, 0x0A1405u, 120);
    }

    /* Medallion + body text */
    int body_x = lx + g_cfg.medallion_offset_x;
    int body_top = ly + (fh >= 140 ? 48 : 44);
    if (g_cfg.medallion_visible && g_img_icon) {
        int msz = g_cfg.medallion_size;
        int iw = zhu_img_width(g_img_icon);
        int ih = zhu_img_height(g_img_icon);
        int sh = g_icon_is_strip && ih > iw ? iw : ih;
        int my = body_top + (g_cfg.body_line_gap * 2 - msz) / 2 - 2;
        if (my < ly + 42) my = ly + 42;
        draw_img_stretch_local(g, g_img_icon, body_x, my, msz, msz, 0, 0, iw, sh);
        body_x += msz + g_cfg.body_text_offset_x;
    }
    if (tip) {
        void *fnt_body = (g_ppFontPlain && *g_ppFontPlain && !IsBadReadPtr(*g_ppFontPlain, sizeof(void *)))
                       ? *g_ppFontPlain : pick_font(g_ppFont10);
        int max_bw = (lx + fw - 30) - body_x;
        int baseline = body_top + font_ascent(fnt_body) + 2;
        draw_wrapped_body(g, fnt_body, tip->body, body_x, baseline, max_bw, g_cfg.body_line_gap, 0xF4F6E8u);
    }

    /* Buttons: all 3 square 3-state DialogButton + uniform 11x11 procedural symbols at exact optical center */
    int bar_cy = (g_rc_prev.top - ty) + g_cfg.prev_h / 2;
    int bar_cy_set = 0;
    if (g_cfg.prev_visible) {
        int st = (g_pressed_btn == 1) ? 2 : (g_hover_btn == 1 ? 1 : 0);
        int bcx = 0, bcy = 0;
        draw_dialog_btn_sliced(g, g_rc_prev.left - tx, g_rc_prev.top - ty, g_cfg.prev_w, g_cfg.prev_h, st, g_cfg.prev_trim_v, &bcx, &bcy);
        draw_btn_symbol(g, 0, bcx, bcy, st == 2);
        bar_cy = bcy;
        bar_cy_set = 1;
    }
    if (g_cfg.next_visible) {
        int st = (g_pressed_btn == 2) ? 2 : (g_hover_btn == 2 ? 1 : 0);
        int bcx = 0, bcy = 0;
        draw_dialog_btn_sliced(g, g_rc_next.left - tx, g_rc_next.top - ty, g_cfg.next_w, g_cfg.next_h, st, g_cfg.next_trim_v, &bcx, &bcy);
        draw_btn_symbol(g, 1, bcx, bcy, st == 2);
        if (!bar_cy_set) { bar_cy = bcy; bar_cy_set = 1; }
    }
    if (g_cfg.close_visible) {
        int st = (g_pressed_btn == 3) ? 2 : (g_hover_btn == 3 ? 1 : 0);
        int bcx = 0, bcy = 0;
        draw_dialog_btn_sliced(g, g_rc_close.left - tx, g_rc_close.top - ty, g_cfg.close_w, g_cfg.close_h, st, g_cfg.close_trim_v, &bcx, &bcy);
        draw_btn_symbol(g, 2, bcx, bcy, st == 2);
        if (!bar_cy_set) { bar_cy = bcy; bar_cy_set = 1; }
    }

    /* Gold timer progress bar spanning between Next and Close buttons */
    if (g_cfg.timer_visible && g_cfg.duration_ms > 0) {
        int bx0 = (g_cfg.next_visible ? g_rc_next.right : g_rc_card.left + 28) + g_cfg.timer_gap - tx;
        int bx1 = (g_cfg.close_visible ? g_rc_close.left : g_rc_card.right - 28) - g_cfg.timer_gap - tx;
        int bw = bx1 - bx0;
        if (bw > 24) {
            int bh = g_cfg.timer_h > 2 ? g_cfg.timer_h : 5;
            int by = bar_cy - bh / 2;
            fill_rgba(g, bx0 - 1, by - 1, bw + 2, bh + 2, 0x0A1405u, 220);
            fill_rgba(g, bx0, by, bw, bh, 0x16240Du, 235);
            float frac = 1.0f - (float)g_timer_elapsed_ms / (float)g_cfg.duration_ms;
            if (frac < 0.0f) frac = 0.0f;
            if (frac > 1.0f) frac = 1.0f;
            int fill_w = (int)(bw * frac + 0.5f);
            if (fill_w > 0) {
                fill_rgba(g, bx0, by, fill_w, bh, 0xE6C24Bu, 255);
                if (bh >= 4) fill_rgba(g, bx0, by, fill_w, 2, 0xFFE97Fu, 255);
            }
        }
    }

    memcpy(clip, orig_clip, 16);
}

static void hook_live_loading_draw(void *loading)
{
    if (!loading || IsBadReadPtr(loading, sizeof(void *))) return;
    void **vt = *(void ***)loading;
    size_t slot = zuma_abi_is_vc80() ? (0x68u / 4u) : (0x40u / 4u);
    if (!vt || IsBadReadPtr(vt, (slot + 1u) * sizeof(void *))) return;
    if (vt[slot] == (void *)(uintptr_t)hk_LoadingScreen_Draw) return;
    DWORD old = 0;
    if (!VirtualProtect(&vt[slot], sizeof(void *), PAGE_READWRITE, &old)) return;
    if (!g_orig_loading_draw) g_orig_loading_draw = (ZppWidgetDrawFn)vt[slot];
    g_loading_vt_slot = &vt[slot];
    vt[slot] = (void *)(uintptr_t)hk_LoadingScreen_Draw;
    VirtualProtect(&vt[slot], sizeof(void *), old, &old);
    logf_("Hooked LoadingScreen::Draw vtable slot %p (orig=%p)", &vt[slot], g_orig_loading_draw);
}

static void on_drawscreen_tick(void *wm)
{
    (void)wm;
    if (g_dismissed_by_mainmenu) return;
    void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
    if (!app) return;

    if (get_live_mm(app) || zhu_app_board(app)) {
        g_dismissed_by_mainmenu = 1;
        if (g_hover_btn && g_fnSetCursor) g_fnSetCursor(app, 0);
        g_hover_btn = 0;
        g_hover_card = 0;
        g_pressed_btn = 0;
        return;
    }

    if (!g_orig_wndproc) {
        HWND h = zhu_app_hwnd(app);
        if (h && IsWindow(h)) {
            g_hwnd = h;
            g_orig_wndproc = (WNDPROC)SetWindowLongA(h, GWL_WNDPROC, (LONG)(uintptr_t)hk_WndProc);
            logf_("Subclassed HWND %p (orig=%p)", h, g_orig_wndproc);
        }
    }

    void *loading = get_live_loading(app);
    if (!loading) return;

    int W = 640, H = 480;
    get_screen_dims(app, &W, &H);
    int is_wide = (W * 3 > H * 4) ? 1 : 0;
    if (!g_cfg_loaded || g_cfg_for_wide != is_wide) {
        load_layout_xml(is_wide);
    }
    if (!g_cfg.visible) return;
    if (g_tip_count == 0) build_tip_deck();

    hook_live_loading_draw(loading);

    DWORD now = GetTickCount();
    if (g_loading_start_ms == 0) {
        g_loading_start_ms = now;
        g_last_tick_ms = now;
        g_last_dirty_ms = now;
        g_state = (g_cfg.delay_ms <= 0) ? ZPP_STATE_VISIBLE : ZPP_STATE_DELAY;
        return;
    }

    if (g_state == ZPP_STATE_DELAY) {
        if ((int)(now - g_loading_start_ms) >= g_cfg.delay_ms) {
            g_state = ZPP_STATE_VISIBLE;
            g_timer_elapsed_ms = 0;
            g_last_tick_ms = now;
            g_last_dirty_ms = now;
            mark_dirty(loading);
        }
    } else if (g_state == ZPP_STATE_VISIBLE) {
        int dt = (int)(now - g_last_tick_ms);
        g_last_tick_ms = now;
        if (dt < 0) dt = 0;
        if (dt > 500) dt = 500;
        if (!(g_cfg.pause_on_hover && g_hover_card)) {
            g_timer_elapsed_ms += dt;
            if (g_timer_elapsed_ms >= g_cfg.duration_ms) {
                g_state = ZPP_STATE_HIDDEN;
                g_hover_btn = 0;
                g_hover_card = 0;
                g_pressed_btn = 0;
                if (g_fnSetCursor) g_fnSetCursor(app, 0);
                mark_dirty(loading);
                return;
            }
        }
        if ((int)(now - g_last_dirty_ms) >= 50) {
            g_last_dirty_ms = now;
            mark_dirty(loading);
        }
    }
}

static __attribute__((used)) uint8_t __attribute__((thiscall)) hk_DrawScreen(void *wm)
{
    on_drawscreen_tick(wm);
    ZppWmDrawScreenFn orig = (ZppWmDrawScreenFn)(uintptr_t)g_hk_drawscreen.trampoline;
    return orig ? orig(wm) : 0;
}

static void __stdcall zpp_ds_tick_steam(void *wm) { on_drawscreen_tick(wm); }
static void (__stdcall *s_fn_ds_steam)(void *) = zpp_ds_tick_steam;

__attribute__((naked)) static void hk_DrawScreen_Steam(void)
{
    __asm__ __volatile__(
        "pushl %%ecx\n\t"
        "pushl %%edx\n\t"
        "pushl %%edi\n\t"
        "call *%[fn]\n\t"
        "popl %%edx\n\t"
        "popl %%ecx\n\t"
        "jmp *%[tramp]\n\t"
        :
        : [fn] "m" (s_fn_ds_steam),
          [tramp] "m" (g_hk_drawscreen.trampoline)
        : "memory"
    );
}

static int should_activate(void)
{
    HMODULE hZdc = GetModuleHandleA("zumadllchecker.dll");
    if (hZdc) {
        typedef int (__cdecl *Fn)(const char *);
        Fn fn = (Fn)(uintptr_t)GetProcAddress(hZdc, "ZDC_IsModuleEnabled");
        if (fn && !fn("zumapopup.dll")) return 0;
    }
    char gdir[MAX_PATH], conf[MAX_PATH];
    zpp_get_game_dir(gdir, sizeof(gdir));
    if (gdir[0] && strlen(gdir) + 28 < sizeof(conf)) {
        snprintf(conf, sizeof(conf), "%s\\zucompleluxe_conf.inf", gdir);
        if (GetFileAttributesA(conf) != INVALID_FILE_ATTRIBUTES) {
            if (GetPrivateProfileIntA("Sidecars", "zumapopup.dll", 1, conf) == 0) return 0;
        }
    }
    return 1;
}

static void zpp_init(void)
{
    if (InterlockedCompareExchange(&g_inited, 1, 0) != 0) return;
    if (!should_activate()) {
        logf_("zumapopup.dll disabled in config/checker -- skipping hooks");
        return;
    }

    int vc80 = zuma_abi_is_vc80();
    g_ppApp       = zhu_get_app_ptr(logf_);
    g_fnGetImage  = zhu_get_sexy_get_image(logf_);
    g_fnSetCursor = (ZppSetCursorFn)(uintptr_t)zhu_get_app_set_cursor(logf_);

    const ZHU_GraphicsFns *gf = zhu_get_graphics_fns(logf_);
    if (gf) {
        g_fnDrawXY      = (ZppDrawXYFn)(uintptr_t)gf->draw_xy;
        g_fnDrawSrc     = (ZppDrawSrcFn)(uintptr_t)gf->draw_src;
        g_fnDrawDstSrc  = (ZppDrawDstSrcFn)(uintptr_t)gf->draw_dst_src;
        g_fnSetDrawMode = (ZppSetDrawModeFn)(uintptr_t)gf->set_draw_mode;
    }

    g_fnSetColor = (ZppSetColorFn)(uintptr_t)zhu_find_unique_pattern(
        vc80 ? "8B 44 24 04 8B 10 89 51 30 8B 50 04 89 51 34"
             : "55 8B EC 8B 45 08 8B 10 83 C1 20 89 11 8B 50 04",
        "Graphics::SetColor", logf_);
    g_fnSetFont = (ZppSetFontFn)(uintptr_t)zhu_find_unique_pattern(
        vc80 ? "8B 44 24 04 89 41 40 C2 04 00"
             : "55 8B EC 8B 45 08 89 41 40 5D C2 04 00",
        "Graphics::SetFont", logf_);
    g_fnSetColorize = (ZppSetColorizeFn)(uintptr_t)zhu_find_unique_pattern(
        vc80 ? "8A 44 24 04 88 41 48 C2 04 00"
             : "55 8B EC 8A 45 08 88 41 48 5D C2 04 00",
        "Graphics::SetColorizeImages", logf_);
    g_fnDrawString = (ZppDrawStringFn)(uintptr_t)zhu_find_unique_pattern(
        vc80 ? "8B C1 83 78 40 00 74 24 8B 48 40 8B 11 56 8D 70 20 56 8D 70 30"
             : "55 8B EC 8B C1 8B 48 40 85 C9 74 1C 8B 11 56 8D 70 10",
        "Graphics::DrawString", logf_);
    g_fnFillRect = (ZppFillRectFn)(uintptr_t)find_fillrect_ptr();

    g_ppFontDialog = resolve_res_global_ptr("FONT_DIALOG");
    g_ppFont10     = resolve_res_global_ptr("FONT_MAIN10");
    g_ppFont12     = resolve_res_global_ptr("FONT_MAIN12");
    g_ppFontPlain  = resolve_res_global_ptr("FONT_PLAIN");
    g_pSoundBtn1   = (int *)(uintptr_t)resolve_res_global_ptr("SOUND_BUTTON1");

    void *p_ds = zhu_get_widgetmgr_drawscreen(logf_);
    if (!p_ds) {
        logf_("WidgetManager::DrawScreen not resolved -- aborting zumapopup init");
        return;
    }
    int is_stm = (zuma_abi_edition() == ZUMA_ED_VC80_STEAM);
    if (zhu_install_trampoline(&g_hk_drawscreen, p_ds, 5,
                               is_stm ? (void *)(uintptr_t)hk_DrawScreen_Steam
                                      : (void *)(uintptr_t)hk_DrawScreen,
                               "WidgetManager::DrawScreen(ZPP)", logf_)) {
        InterlockedExchange(&g_active, 1);
        logf_("zumapopup.dll initialized (vc80=%d steam=%d)", vc80, is_stm);
    }
}

int __cdecl ZPP_IsActive(void)
{
    if (!g_inited) zpp_init();
    return (int)g_active;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        zpp_init();
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_loading_vt_slot && g_orig_loading_draw && !IsBadWritePtr(g_loading_vt_slot, sizeof(void *))) {
            DWORD old = 0;
            if (VirtualProtect(g_loading_vt_slot, sizeof(void *), PAGE_READWRITE, &old)) {
                *g_loading_vt_slot = (void *)(uintptr_t)g_orig_loading_draw;
                VirtualProtect(g_loading_vt_slot, sizeof(void *), old, &old);
            }
        }
        if (g_hwnd && g_orig_wndproc && IsWindow(g_hwnd) &&
            (WNDPROC)GetWindowLongA(g_hwnd, GWL_WNDPROC) == hk_WndProc) {
            SetWindowLongA(g_hwnd, GWL_WNDPROC, (LONG)(uintptr_t)g_orig_wndproc);
        }
        zhu_uninstall_trampoline(&g_hk_drawscreen);
    }
    return TRUE;
}
