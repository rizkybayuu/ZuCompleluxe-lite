#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include "zuma_abi.h"
#include "zuma_conf_path.h"
#include "zuma_hook_util.h"

/*
 * zumacplxcredit.dll - Exclusive Developer Credits & Interactive Link Sidecar for Zuma Deluxe v1.0.0.1
 *
 * Implements:
 * - Extended Credits table (70 entries total) terminating with:
 *     38: "ZuCompleluxe Project" (scaled Native Alien font, 66.67% scale)
 *     39: images/zumacompleluxelogo.png (centered logo banner)
 *     40..46: Project Lead / Software Developer / Reverse Engineer / Concept Designer /
 *             Level Designer / 3D Artist -> Rizky Bayuu "Lamp?x"
 *     47..51: 2D Concept Artist / UI Art Designer / Music Composer / Sound Designer -> RizyDr "OrbSlingers/MUZ"
 *     52..54: Sphere Set Designer / Colorblind Symbol Designer -> JCB Game Studios
 *     55..57: Sphere Set Tutorial Author -> exavity + interactive "Tutorial" button (Google Docs)
 *     58..65: Beta Testers (ordered by testing contribution: Alex Zuma, JCB Game Studios,
 *             Scavanger "Hostile", RizyDr "OrbSlingers/MUZ", p6t15, Baldi145, Aizad Md Saleh)
 *     66..68: Special Thanks To (Teal "Blitz", IMCurseDC)
 *     69: Interactive "GitHub" + "GitLab" side-by-side dialog buttons (IMAGE_DIALOG_BUTTON, 120x48)
 * - Interactive Buttons: normal (cel 0), hover with IDC_HAND cursor (cel 1), pressed (cel 2)
 * - Dynamic symbol resolution via .zdata configuration (zero hardcoded addresses)
 */

#define EXPORT __declspec(dllexport)

#ifdef ZUCOMPLELUXE_LITE
#define ZCC_GITHUB_URL  "https://github.com/rizkybayuu/ZuCompleluxe-lite"
#define ZCC_GITHUB_DESC "ZuCompleluxe Lite GitHub repository"
#define ZCC_GITLAB_URL  "https://gitlab.com/rizkybayuu/ZuCompleluxe-lite"
#define ZCC_GITLAB_DESC "ZuCompleluxe Lite GitLab repository"
#else
#define ZCC_GITHUB_URL  "https://github.com/rizkybayuu/ZuCompleluxe"
#define ZCC_GITHUB_DESC "ZuCompleluxe GitHub repository"
#define ZCC_GITLAB_URL  "https://gitlab.com/rizkybayuu/ZuCompleluxe"
#define ZCC_GITLAB_DESC "ZuCompleluxe GitLab repository"
#endif

#define ZCC_EXAVITY_DOC_URL  "https://docs.google.com/document/d/1r_KdqZQQsUdAmtNl4gLhT8th3Cg8yfGYHp8cUhTfJVI/"
#define ZCC_EXAVITY_DOC_DESC "exavity Sphere Set Tutorial Document"
#define ZCC_LOGO_SENTINEL    "__ZCC_LOGO__"

/* Logging to zumatest.log if present in game directory */
static void logf_(const char *fmt, ...)
{
    char gdir[MAX_PATH] = {0};
    char logpath[MAX_PATH] = {0};
    zuma_get_game_dir(gdir, MAX_PATH);
    FILE *f = NULL;
    if (gdir[0] && strlen(gdir) + 16 < MAX_PATH) {
        snprintf(logpath, sizeof(logpath), "%s\\zumatest.log", gdir);
        if (GetFileAttributesA(logpath) != INVALID_FILE_ATTRIBUTES) f = fopen(logpath, "a");
    }
    if (!f && GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES) {
        f = fopen("zumatest.log", "a");
    }
    if (!f) return;
    fprintf(f, "[%8lu][ZCC] ", (unsigned long)GetTickCount());
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

/* VEH crash catcher */
static LONG CALLBACK veh_(PEXCEPTION_POINTERS ep)
{
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code != 0xC0000005 && code != 0xC000001D && code != 0xC0000094 && code != 0xC00000FD &&
        code != 0xC0000096 && code != 0xC0000374 && code != 0xC0000409) return EXCEPTION_CONTINUE_SEARCH;
    MEMORY_BASIC_INFORMATION mbi;
    void *addr = ep->ExceptionRecord->ExceptionAddress;
    if (!VirtualQuery(addr, &mbi, sizeof mbi)) return EXCEPTION_CONTINUE_SEARCH;
    extern IMAGE_DOS_HEADER __ImageBase;
    HMODULE self = (HMODULE)&__ImageBase, exe = GetModuleHandleA(NULL);
    if (mbi.AllocationBase != (void *)self && mbi.AllocationBase != (void *)exe) return EXCEPTION_CONTINUE_SEARCH;

    /* Safe Guard: DirectDraw 2D software blitter overflow pass-through to Master ZRES Guard */
    if (code == 0xC0000005) {
        uintptr_t uaddr = (uintptr_t)addr;
        uintptr_t uexe  = (uintptr_t)exe;
        const ZumaAbiHeader *abi = zuma_get_abi();
        uintptr_t rva_lo = 0x41B70u, rva_hi = 0x47750u;
        if (abi && abi->edition == ZUMA_ED_VC80_STEAM)       { rva_lo = 0x0C000u; rva_hi = 0x1A000u; }
        else if (abi && abi->edition == ZUMA_ED_VC80_POPCAP) { rva_lo = 0x4FC00u; rva_hi = 0x64500u; }
        if (uaddr >= uexe + rva_lo && uaddr <= uexe + rva_hi) {
            return EXCEPTION_CONTINUE_SEARCH;
        }
    }
    static LONG n = 0;
    if (InterlockedIncrement(&n) > 6) return EXCEPTION_CONTINUE_SEARCH;
    logf_("CRASH code=%08lX addr=%p (%s+0x%lX)", (unsigned long)code, addr,
          mbi.AllocationBase == (void *)self ? "zumacplxcredit.dll" : "Zuma.exe",
          (unsigned long)((uint8_t *)addr - (uint8_t *)mbi.AllocationBase));
    logf_("CRASH regs eip=%08lX esp=%08lX ebp=%08lX eax=%08lX ecx=%08lX edx=%08lX esi=%08lX edi=%08lX",
          ep->ContextRecord->Eip, ep->ContextRecord->Esp, ep->ContextRecord->Ebp, ep->ContextRecord->Eax,
          ep->ContextRecord->Ecx, ep->ContextRecord->Edx, ep->ContextRecord->Esi, ep->ContextRecord->Edi);
    return EXCEPTION_CONTINUE_SEARCH;
}

/* Engine Configuration structure matching .zdata @ offset 0x400 */
#define ZEP_MAGIC 0x4350455A /* "ZEPC" */
#pragma pack(push, 1)
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t struct_size;
    uint32_t rva_curve_ctor;
    uint32_t rva_curvedesc_ctor;
    uint32_t rva_str_assign;
    uint32_t rva_curve_init;
    uint32_t rva_op_new;
    uint32_t rva_add_hole;
    uint32_t rva_set_percent;
    uint32_t rva_set_something;
    uint32_t sizeof_curve;
    uint32_t max_holes;
    uint32_t rva_draw_image_rect;    /* Graphics::DrawImage(rect) */
    uint32_t rva_img_dialog_button;  /* Pointer to IMAGE_DIALOG_BUTTON */
    uint32_t rva_font_title;         /* Pointer to FONT_TITLE */
    uint32_t rva_font_header;        /* Pointer to FONT_HEADER */
    uint32_t rva_font_name;          /* Pointer to FONT_NAME */
    uint32_t rva_credits_count;      /* Pointer to credits line count */
    uint32_t rva_credits_table_orig; /* Original credits table */
    uint32_t rva_zuma_app;           /* ZumaApp instance pointer */
    uint32_t rva_font_dialog;        /* Pointer to FONT_DIALOG */
    uint32_t rva_graphics_set_color; /* Graphics::SetColor */
} ZccEngineConfig;
#pragma pack(pop)

typedef void (__thiscall *DrawImageRectFn)(void *g, void *img, int x, int y, const void *srcRect);
typedef void (__thiscall *DrawImageFn)(void *g, void *img, const void *destRect, const void *srcRect);
typedef void *(__thiscall *SexyGetImgFn)(void *app, void *msvc_str);
typedef HINSTANCE (WINAPI *ShellExecuteAFn)(HWND, LPCSTR, LPCSTR, LPCSTR, LPCSTR, INT);

static DrawImageRectFn g_fn_draw_image_rect  = NULL;
static DrawImageFn     g_fn_draw_image       = NULL;
static ShellExecuteAFn g_fn_shellexecute     = NULL;

static void           **g_p_img_dialog_button = NULL;
static void           **g_p_font_title        = NULL;
static void           **g_p_font_header       = NULL;
static void           **g_p_font_name         = NULL;
static void           **g_p_font_dialog       = NULL;
static uint32_t        *g_p_credits_count     = NULL;
static void            *g_p_credits_table_orig= NULL;
static void           **g_p_zuma_app          = NULL;

static int              g_config_valid        = 0;
static int              g_init_attempted      = 0;

static int init_config_(void)
{
    if (g_init_attempted) return g_config_valid;
    g_init_attempted = 1;

    HMODULE base = GetModuleHandleA(NULL);
    if (!base) {
        logf_("Config error: GetModuleHandleA(NULL) failed");
        return 0;
    }
    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)((char *)base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;

    PIMAGE_SECTION_HEADER sec = IMAGE_FIRST_SECTION(nt);
    const ZccEngineConfig *cfg = NULL;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (memcmp(sec[i].Name, ".zdata", 6) == 0) {
            char *sec_data = (char *)base + sec[i].VirtualAddress;
            DWORD sec_size = sec[i].Misc.VirtualSize;
            for (DWORD off = 0; off + sizeof(ZccEngineConfig) <= sec_size; off += 4) {
                const ZccEngineConfig *cand = (const ZccEngineConfig *)(sec_data + off);
                if (cand->magic == ZEP_MAGIC) {
                    cfg = cand;
                    break;
                }
            }
            break;
        }
    }

    if (!cfg) {
        logf_("Config error: engine config magic not found in .zdata");
        return 0;
    }

    uintptr_t b = (uintptr_t)base;
    if (cfg->rva_draw_image_rect) {
        g_fn_draw_image_rect = (DrawImageRectFn)(b + cfg->rva_draw_image_rect);
    }
    const ZHU_GraphicsFns *gf = zhu_get_graphics_fns(logf_);
    if (gf && gf->draw_dst_src) {
        g_fn_draw_image = (DrawImageFn)gf->draw_dst_src;
        logf_("Resolved Graphics::DrawImage (dest, src) via AOB at %p", g_fn_draw_image);
    } else if (g_fn_draw_image_rect) {
        uint8_t *p = (uint8_t *)g_fn_draw_image_rect + 0xE0;
        if ((p[0] == 0x55 && p[1] == 0x8B && p[2] == 0xEC) || p[0] == 0xE9) {
            g_fn_draw_image = (DrawImageFn)p;
            logf_("Resolved Graphics::DrawImage (dest, src) at %p", g_fn_draw_image);
        }
    }
    if (cfg->rva_img_dialog_button)
        g_p_img_dialog_button = (void **)(b + cfg->rva_img_dialog_button);
    if (cfg->rva_font_title)
        g_p_font_title = (void **)(b + cfg->rva_font_title);
    if (cfg->rva_font_header)
        g_p_font_header = (void **)(b + cfg->rva_font_header);
    if (cfg->rva_font_name)
        g_p_font_name = (void **)(b + cfg->rva_font_name);
    if (cfg->rva_font_dialog)
        g_p_font_dialog = (void **)(b + cfg->rva_font_dialog);
    if (cfg->rva_credits_count)
        g_p_credits_count = (uint32_t *)(b + cfg->rva_credits_count);
    if (cfg->rva_credits_table_orig)
        g_p_credits_table_orig = (void *)(b + cfg->rva_credits_table_orig);
    if (cfg->rva_zuma_app)
        g_p_zuma_app = (void **)(b + cfg->rva_zuma_app);

    /* Patch CreditsScreen::Draw early line cutoff check so multi-line / tall custom elements (e.g. GitHub button)
       can smoothly scroll completely out of view without disappearing halfway */
    {
        uint8_t *cut_hit = (uint8_t *)zhu_find_unique_pattern(
            "0F 8D ?? ?? 00 00 3B C3 0F 8E ?? ?? 00 00",
            "CreditsScreen::Draw cutoff", logf_);
        if (cut_hit) {
            DWORD old_prot;
            if (VirtualProtect(cut_hit + 6, 8, PAGE_EXECUTE_READWRITE, &old_prot)) {
                memset(cut_hit + 6, 0x90, 8); /* 8x NOP */
                VirtualProtect(cut_hit + 6, 8, old_prot, &old_prot);
                logf_("Patched CreditsScreen::Draw early cutoff check at %p", cut_hit + 6);
            }
        }
    }

    logf_("Config loaded: title_font=%p, btn_img=%p, credits_count_ptr=%p",
          g_p_font_title, g_p_img_dialog_button, g_p_credits_count);
    g_config_valid = 1;
    return 1;
}

/* Credits Table Layout */
typedef struct {
    void *font;        /* +0x00 */
    const char *text;  /* +0x04 */
    int spacing;       /* +0x08 */
} ZccCreditEntry;

#define ZCC_CREDITS_TOTAL 70
#define ZCC_GITHUB_ENTRY_IDX (ZCC_CREDITS_TOTAL - 1)
static ZccCreditEntry g_extended_credits[ZCC_CREDITS_TOTAL];
static int g_credits_inited = 0;

typedef struct {
    const char *label;
    const char *url;
    const char *desc;
    RECT        rect;
    int         visible;
    int         is_down;
    int         is_over;
    int         was_foreground;
    int         ignore_click_until_up;
    int         prev_lbutton;
    DWORD       last_open_time;
    DWORD       last_seen_tick;
} ZccLinkButton;

#define ZCC_BTN_COUNT 3
static ZccLinkButton g_link_buttons[ZCC_BTN_COUNT] = {
    { "Tutorial", ZCC_EXAVITY_DOC_URL, ZCC_EXAVITY_DOC_DESC, {0,0,0,0}, 0, 0, 0, 0, 0, 0, 0, 0 },
    { "GitHub",   ZCC_GITHUB_URL,      ZCC_GITHUB_DESC,      {0,0,0,0}, 0, 0, 0, 0, 0, 0, 0, 0 },
    { "GitLab",   ZCC_GITLAB_URL,      ZCC_GITLAB_DESC,      {0,0,0,0}, 0, 0, 0, 0, 0, 0, 0, 0 }
};
static const char s_pair_suppressed_str[] = "";
static int s_any_btn_was_over = 0;

/* Glyph table for 66.67% scaled NativeAlien font: "ZuCompleluxe Project" */
typedef struct {
    int sx, sy, sw, sh;
    int ox, oy;
    int adv;
} ZccGlyph;

static const ZccGlyph s_zucompleluxe_glyphs[] = {
    /* 0: 'Z' */ {1069, 0, 29, 90, -2, 0, 28},
    /* 1: 'u' */ {1870, 0, 40, 90, -2, 0, 41},
    /* 2: 'c' (C mapped to c) */ {1175, 0, 43, 90, -3, 0, 40},
    /* 3: 'o' */ {1630, 0, 52, 90, -3, 0, 49},
    /* 4: 'm' (M mapped to m) */ {1546, 0, 43, 90, -2, 0, 46},
    /* 5: 'p' */ {1683, 0, 36, 90, -2, 0, 34},
    /* 6: 'l' */ {1514, 0, 31, 90, -2, 0, 30},
    /* 7: 'e' */ {1261, 0, 34, 90, -3, 0, 33},
    /* 8: 'l' */ {1514, 0, 31, 90, -2, 0, 30},
    /* 9: 'u' */ {1870, 0, 40, 90, -2, 0, 41},
    /* 10: 'x' */ {2017, 0, 36, 90, -2, 0, 35},
    /* 11: 'e' */ {1261, 0, 34, 90, -3, 0, 33},
    /* 12: ' ' */ {0, 0, 0, 0, 0, 0, 32},
    /* 13: 'P' */ {671, 0, 35, 90, -1, 0, 34},
    /* 14: 'r' */ {1757, 0, 41, 90, -3, 0, 39},
    /* 15: 'o' */ {1630, 0, 52, 90, -3, 0, 49},
    /* 16: 'j' */ {1432, 0, 40, 90, -3, 0, 38},
    /* 17: 'e' */ {1261, 0, 34, 90, -3, 0, 33},
    /* 18: 'c' */ {1175, 0, 43, 90, -3, 0, 40},
    /* 19: 't' */ {1839, 0, 30, 90, -3, 0, 27}
};
#define ZCC_GLYPHS_COUNT 20

static void *probe_alien_img_(uintptr_t ptr)
{
    size_t min_sz = zhu_img_min_bytes();
    if (ptr < 0x10000u || (ptr & 3u) != 0) return NULL;
    if (!IsBadReadPtr((void *)ptr, min_sz)) {
        if (zhu_img_width((const void *)ptr) == 2911 && zhu_img_height((const void *)ptr) == 90) {
            return (void *)ptr;
        }
        uintptr_t inner = *(const uintptr_t *)ptr;
        if (inner >= 0x10000u && (inner & 3u) == 0 && !IsBadReadPtr((void *)inner, min_sz)) {
            if (zhu_img_width((const void *)inner) == 2911 && zhu_img_height((const void *)inner) == 90) {
                return (void *)inner;
            }
        }
    }
    return NULL;
}

static void *get_native_alien_image_(void)
{
    static void *s_img = NULL;
    if (s_img) return s_img;
    if (!g_p_font_title || !*g_p_font_title) return NULL;

    uint8_t *font = (uint8_t *)(*g_p_font_title);
    /* ImageFont::mActiveLayerList starts at +0x30 on both VC70 and VC80; _Myhead is at +0x34 (+0x38 is _Mysize on VC80). */
    static const size_t k_list_head_offs[] = { 0x34u, 0x38u };
    for (size_t li = 0; li < sizeof(k_list_head_offs) / sizeof(k_list_head_offs[0]); li++) {
        void *head = *(void **)(font + k_list_head_offs[li]);
        if (head && (uintptr_t)head >= 0x10000 && !IsBadReadPtr(head, 4)) {
            void *node = *(void **)head;
            if (node && (uintptr_t)node >= 0x10000 && node != head && !IsBadReadPtr(node, 0x40)) {
                uint32_t *dwords = (uint32_t *)node;
                for (int i = 2; i < 32; i++) {
                    void *hit = probe_alien_img_((uintptr_t)dwords[i]);
                    if (hit) {
                        s_img = hit;
                        logf_("Located NativeAlien48 Image* at list+0x%X node+0x%X = %p (2911x90)",
                              (unsigned)k_list_head_offs[li], i * 4, s_img);
                        return s_img;
                    }
                }
            }
        }
    }

    /* Fallback: scan font structure */
    uint32_t *font_dwords = (uint32_t *)font;
    for (int i = 0; i < 64; i++) {
        void *hit = probe_alien_img_((uintptr_t)font_dwords[i]);
        if (hit) {
            s_img = hit;
            logf_("Located NativeAlien48 Image* at font offset 0x%X = %p (2911x90)", i * 4, s_img);
            return s_img;
        }
    }

    logf_("Warning: Could not locate NativeAlien48 Image* (2911x90)");
    return NULL;
}

static int get_credits_center_x_(void)
{
    int screenW = (g_p_zuma_app && *g_p_zuma_app) ? zhu_app_screen_w(*g_p_zuma_app) : 0;
    if (screenW <= 0) screenW = 640;
    return screenW / 2;
}

static int draw_scaled_zucompleluxe_project_(void *creditsScreen, void *g, int lineY)
{
    (void)creditsScreen;
    if (!g || !g_fn_draw_image) return 0;

    void *img = get_native_alien_image_();
    if (!img) return 0;

    /* Total scaled advance is 489 px; dynamically centered with credits text column */
    int cx = get_credits_center_x_();
    int curX = cx - 244;
    float scale = 2.0f / 3.0f;

    for (int i = 0; i < ZCC_GLYPHS_COUNT; i++) {
        const ZccGlyph *gl = &s_zucompleluxe_glyphs[i];
        int adv = (int)(gl->adv * scale + 0.5f);

        if (gl->sw > 0 && gl->sh > 0) {
            struct { int x, y, w, h; } srcRect;
            srcRect.x = gl->sx;
            srcRect.y = gl->sy;
            srcRect.w = gl->sw;
            srcRect.h = gl->sh;

            struct { int x, y, w, h; } destRect;
            destRect.x = curX + (int)(gl->ox * scale);
            destRect.y = lineY + (int)(gl->oy * scale);
            destRect.w = (int)(gl->sw * scale + 0.5f);
            destRect.h = (int)(gl->sh * scale + 0.5f);

            g_fn_draw_image(g, img, &destRect, &srcRect);
        }

        curX += adv;
    }
    return 1;
}

static void *load_zcc_logo_image_(void)
{
    static void *s_logo_img = NULL;
    static DWORD s_last_probe = 0;
    static int s_probed = 0;

    if (s_logo_img) {
        if (!IsBadReadPtr(s_logo_img, zhu_img_min_bytes())) return s_logo_img;
        s_logo_img = NULL;
    }

    DWORD now = GetTickCount();
    if (s_probed && (now - s_last_probe) < 1000u) return NULL;
    s_probed = 1;
    s_last_probe = now;

    void **p_app = zhu_get_app_ptr(logf_);
    void *fn = zhu_get_sexy_get_image(logf_);
    if (!p_app || IsBadReadPtr(p_app, sizeof(void *)) || !*p_app || !fn) return NULL;

    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, "images/zumacompleluxelogo");
    void *img = zhu_call_sexy_get_image(fn, *p_app, &ms, 1);
    size_t ta_off = zuma_abi_is_vc80() ? 0x51u : 0x2Du;
    if (img && !IsBadReadPtr(img, ta_off + 2u)) {
        *((uint8_t *)img + ta_off)      = 1; /* mHasTrans */
        *((uint8_t *)img + ta_off + 1u) = 1; /* mHasAlpha */
        s_logo_img = img;
        logf_("Loaded images/zumacompleluxelogo -> %p (%dx%d)",
              img, zhu_img_width(img), zhu_img_height(img));
    }
    return s_logo_img;
}

static void draw_zcc_logo_(void *g, int lineY)
{
    void *img = load_zcc_logo_image_();
    if (!g || !img || IsBadReadPtr(img, zhu_img_min_bytes())) {
        g_extended_credits[39].spacing = -33;
        return;
    }

    int imgW = zhu_img_width(img);
    int imgH = zhu_img_height(img);
    if (imgW <= 0 || imgH <= 0 || imgW > 4096 || imgH > 4096) {
        g_extended_credits[39].spacing = -33;
        return;
    }

    int cx = get_credits_center_x_();
    int drawW = imgW;
    int drawH = imgH;

    if (drawW <= 460 && drawH <= 200 && g_fn_draw_image_rect) {
        struct { int x, y, w, h; } srcRect = { 0, 0, imgW, imgH };
        g_fn_draw_image_rect(g, img, cx - drawW / 2, lineY, &srcRect);
    } else if (g_fn_draw_image) {
        if (drawW > 420) {
            drawH = (drawH * 420) / drawW;
            drawW = 420;
        }
        if (drawH > 190) {
            drawW = (drawW * 190) / drawH;
            drawH = 190;
        }
        struct { int x, y, w, h; } srcRect  = { 0, 0, imgW, imgH };
        struct { int x, y, w, h; } destRect = { cx - drawW / 2, lineY, drawW, drawH };
        g_fn_draw_image(g, img, &destRect, &srcRect);
    } else {
        g_extended_credits[39].spacing = -33;
        return;
    }

    /* Entry 39 uses FONT_HEADER (height 33); adjust spacing so Role 40 begins 20px below logo bottom. */
    g_extended_credits[39].spacing = drawH - 33 + 20;
}

static void open_link_url_(const char *url, const char *desc)
{
    if (!url || !url[0]) return;
    HWND hwnd = NULL;
    if (g_p_zuma_app && *g_p_zuma_app) {
        hwnd = zhu_app_hwnd(*g_p_zuma_app);
    }
    if (!hwnd) hwnd = GetActiveWindow();

    if (!g_fn_shellexecute) {
        HMODULE hShell = LoadLibraryA("shell32.dll");
        if (hShell) {
            g_fn_shellexecute = (ShellExecuteAFn)GetProcAddress(hShell, "ShellExecuteA");
        }
    }
    if (g_fn_shellexecute) {
        logf_("Opening %s in default browser...", desc ? desc : url);
        g_fn_shellexecute(hwnd, "open", url, NULL, NULL, SW_SHOWNORMAL);
        /* Keep game window intact (do not minimize), matching PopCap More Games button behavior */
    } else {
        logf_("Error: Failed to resolve ShellExecuteA from shell32.dll");
    }
}

/* ---------------------------------------------------------------- EXPORTS */

EXPORT void * __cdecl ZCC_GetCreditsTable(void)
{
    if (!init_config_()) return NULL;

    if (!g_credits_inited) {
        if (g_p_credits_table_orig) {
            memcpy(g_extended_credits, g_p_credits_table_orig, 38 * sizeof(ZccCreditEntry));
            /* Add spacing after original credits end (Tristan Monnastes) */
            g_extended_credits[37].spacing = 40;
        }

        void *f_title  = (g_p_font_title  && *g_p_font_title)  ? *g_p_font_title  : NULL;
        void *f_header = (g_p_font_header && *g_p_font_header) ? *g_p_font_header : NULL;
        void *f_name   = (g_p_font_name   && *g_p_font_name)   ? *g_p_font_name   : NULL;
        void *f_dialog = (g_p_font_dialog && *g_p_font_dialog) ? *g_p_font_dialog : NULL;

        /* 38..39: Title & Centered Logo */
        g_extended_credits[38] = (ZccCreditEntry){ f_title,  "ZuCompleluxe Project",      -20 };
        g_extended_credits[39] = (ZccCreditEntry){ f_header, ZCC_LOGO_SENTINEL,            166 };

        /* 40..46: Lead / Engineering / Design / Level / 3D Artist */
        g_extended_credits[40] = (ZccCreditEntry){ f_header, "Project Lead",                -4 };
        g_extended_credits[41] = (ZccCreditEntry){ f_header, "Software Developer",          -4 };
        g_extended_credits[42] = (ZccCreditEntry){ f_header, "Reverse Engineer",            -4 };
        g_extended_credits[43] = (ZccCreditEntry){ f_header, "Concept Designer",            -4 };
        g_extended_credits[44] = (ZccCreditEntry){ f_header, "Level Designer",              -4 };
        g_extended_credits[45] = (ZccCreditEntry){ f_header, "3D Artist",                    2 };
        g_extended_credits[46] = (ZccCreditEntry){ f_name,   "Rizky Bayuu \"Lamp?x\"",      28 };

        /* 47..51: 2D Concept, UI Art, Music & Sound */
        g_extended_credits[47] = (ZccCreditEntry){ f_header, "2D Concept Artist",           -4 };
        g_extended_credits[48] = (ZccCreditEntry){ f_header, "UI Art Designer",             -4 };
        g_extended_credits[49] = (ZccCreditEntry){ f_header, "Music Composer",              -4 };
        g_extended_credits[50] = (ZccCreditEntry){ f_header, "Sound Designer",               2 };
        g_extended_credits[51] = (ZccCreditEntry){ f_name,   "RizyDr \"OrbSlingers/MUZ\"",  28 };

        /* 52..54: Sphere Set & Colorblind Symbol Design */
        g_extended_credits[52] = (ZccCreditEntry){ f_header, "Sphere Set Designer",         -4 };
        g_extended_credits[53] = (ZccCreditEntry){ f_header, "Colorblind Symbol Designer",   2 };
        g_extended_credits[54] = (ZccCreditEntry){ f_name,   "JCB Game Studios",            28 };

        /* 55..57: Sphere Set Tutorial Author & Interactive Button */
        g_extended_credits[55] = (ZccCreditEntry){ f_header, "Sphere Set Tutorial Author",   2 };
        g_extended_credits[56] = (ZccCreditEntry){ f_name,   "exavity",                     16 };
        g_extended_credits[57] = (ZccCreditEntry){ f_dialog, "Tutorial",                    42 };

        /* 58..65: Beta Testers (ordered by testing contribution) */
        g_extended_credits[58] = (ZccCreditEntry){ f_header, "Beta Testers",                 2 };
        g_extended_credits[59] = (ZccCreditEntry){ f_name,   "Alex Zuma",                    0 };
        g_extended_credits[60] = (ZccCreditEntry){ f_name,   "JCB Game Studios",             0 };
        g_extended_credits[61] = (ZccCreditEntry){ f_name,   "Scavanger \"Hostile\"",        0 };
        g_extended_credits[62] = (ZccCreditEntry){ f_name,   "RizyDr \"OrbSlingers/MUZ\"",   0 };
        g_extended_credits[63] = (ZccCreditEntry){ f_name,   "p6t15",                        0 };
        g_extended_credits[64] = (ZccCreditEntry){ f_name,   "Baldi145",                     0 };
        g_extended_credits[65] = (ZccCreditEntry){ f_name,   "Aizad Md Saleh",              28 };

        /* 66..68: Special Thanks To */
        g_extended_credits[66] = (ZccCreditEntry){ f_header, "Special Thanks To",            2 };
        g_extended_credits[67] = (ZccCreditEntry){ f_name,   "Teal \"Blitz\"",               0 };
        g_extended_credits[68] = (ZccCreditEntry){ f_name,   "IMCurseDC",                   35 };

        /* 69: GitHub + GitLab Repository Buttons */
        g_extended_credits[ZCC_GITHUB_ENTRY_IDX] = (ZccCreditEntry){ f_dialog, "GitHub",    60 };

        g_credits_inited = 1;
        logf_("Extended credits table initialized (total entries: %d)", ZCC_CREDITS_TOTAL);
    }

    if (g_p_credits_count) {
        *g_p_credits_count = ZCC_CREDITS_TOTAL;
    }

    return (void *)(&g_extended_credits[0].text);
}

static void update_credits_button_cursor_(DWORD now)
{
    if (!g_p_zuma_app || !*g_p_zuma_app) return;
    int any_over = 0;
    for (int i = 0; i < ZCC_BTN_COUNT; i++) {
        if (g_link_buttons[i].visible && g_link_buttons[i].is_over &&
            (now - g_link_buttons[i].last_seen_tick) < 120u) {
            any_over = 1;
            break;
        }
    }
    typedef void (__attribute__((thiscall)) *fSetCursor)(void *app, int cursor);
    fSetCursor fn_set_cursor = (fSetCursor)(uintptr_t)zhu_get_app_set_cursor(logf_);
    if (!fn_set_cursor) return;
    if (any_over) {
        fn_set_cursor(*g_p_zuma_app, 1);
        s_any_btn_was_over = 1;
    } else if (s_any_btn_was_over) {
        fn_set_cursor(*g_p_zuma_app, 0);
        s_any_btn_was_over = 0;
    }
}

static void get_dialog_button_metrics_(int *out_cel_w, int *out_cel_h, int *out_vis_min_x, int *out_vis_max_x, int *out_vis_cx)
{
    static void *s_cached_img = NULL;
    static int   s_cel_w      = 120;
    static int   s_cel_h      = 48;
    static int   s_vis_min_x  = 11;
    static int   s_vis_max_x  = 117;
    static int   s_vis_cx     = 64;

    void *img = (g_p_img_dialog_button && *g_p_img_dialog_button) ? *g_p_img_dialog_button : NULL;
    if (img && img != s_cached_img && !IsBadReadPtr(img, zhu_img_min_bytes())) {
        int imgW = zhu_img_width(img);
        int imgH = zhu_img_height(img);
        int celW = (imgW >= 300) ? (imgW / 3) : 120;
        int celH = (imgH > 0 && imgH <= 512) ? imgH : 48;

        /* Fallback matches vanilla dialogbutton.jpg opaque frame [11..117] (visual center 64 inside 120px cel). */
        int minX = (11 * celW + 60) / 120;
        int maxX = (117 * celW + 60) / 120;
        int cx   = (64 * celW + 60) / 120;

        uint32_t *bits = zhu_img_get_bits(img);
        if (bits && imgW >= celW && celH > 0 && !IsBadReadPtr(bits, (size_t)imgW * (size_t)celH * 4u)) {
            int scanMin = celW;
            int scanMax = -1;
            for (int y = 0; y < celH; y++) {
                const uint32_t *row = bits + (size_t)y * (size_t)imgW;
                for (int x = 0; x < celW; x++) {
                    if ((row[x] >> 24) >= 128u) {
                        if (x < scanMin) scanMin = x;
                        if (x > scanMax) scanMax = x;
                    }
                }
            }
            if (scanMin <= scanMax) {
                minX = scanMin;
                maxX = scanMax;
                cx   = (scanMin + scanMax) / 2;
                s_cached_img = img;
                logf_("Measured IMAGE_DIALOG_BUTTON cel=%dx%d visibleX=[%d..%d] center=%d",
                      celW, celH, minX, maxX, cx);
            }
        }
        s_cel_w     = celW;
        s_cel_h     = celH;
        s_vis_min_x = minX;
        s_vis_max_x = maxX;
        s_vis_cx    = cx;
    }

    if (out_cel_w)     *out_cel_w     = s_cel_w;
    if (out_cel_h)     *out_cel_h     = s_cel_h;
    if (out_vis_min_x) *out_vis_min_x = s_vis_min_x;
    if (out_vis_max_x) *out_vis_max_x = s_vis_max_x;
    if (out_vis_cx)    *out_vis_cx    = s_vis_cx;
}

static void update_and_draw_single_button_(ZccLinkButton *btn, void *g, int btnX, int btnY, int btnW, int btnH, int visMinX, int visMaxX, int screenH)
{
    if (!btn) return;

    btn->rect.left   = btnX + visMinX;
    btn->rect.top    = btnY;
    btn->rect.right  = btnX + visMaxX + 1;
    btn->rect.bottom = btnY + btnH;
    btn->visible     = (btnY + btnH > 0 && btnY < screenH);
    btn->last_seen_tick = GetTickCount();

    int cel = 0; /* 0 = Normal, 1 = Hover, 2 = Pressed */
    DWORD now = btn->last_seen_tick;

    if (btn->visible) {
        HWND hwnd = NULL;
        if (g_p_zuma_app && *g_p_zuma_app) {
            hwnd = zhu_app_hwnd(*g_p_zuma_app);
        }
        if (!hwnd) hwnd = GetActiveWindow();

        void *app = (g_p_zuma_app && *g_p_zuma_app) ? *g_p_zuma_app : NULL;
        void *wm = zhu_app_widget_mgr(app);
        int mx = -1, my = -1;
        if (wm) {
            zhu_wm_mouse_xy(wm, &mx, &my);
        } else if (hwnd) {
            POINT pt;
            if (GetCursorPos(&pt) && ScreenToClient(hwnd, &pt)) {
                mx = pt.x;
                my = pt.y;
                HMODULE hMod = GetModuleHandleA("zumadisplay.dll");
                if (!hMod) hMod = GetModuleHandleA("zumareshandler.dll");
                if (hMod) {
                    typedef void (__cdecl *fn_S2G)(int, int, int *, int *);
                    fn_S2G pfn = (fn_S2G)GetProcAddress(hMod, "ZRH_ScreenToGameCoords");
                    if (pfn) pfn(mx, my, &mx, &my);
                }
            }
        }

        int is_foreground = (hwnd && GetForegroundWindow() == hwnd);
        if (!btn->was_foreground && is_foreground) {
            btn->ignore_click_until_up = 1;
            btn->is_down = 0;
        }
        btn->was_foreground = is_foreground;

        int is_lbutton_phys = (is_foreground && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0));
        if (!is_lbutton_phys) {
            btn->ignore_click_until_up = 0;
        }
        int is_lbutton_down = (is_lbutton_phys && !btn->ignore_click_until_up);
        int lbutton_just_down = (is_lbutton_down && !btn->prev_lbutton);
        int lbutton_just_up   = (!is_lbutton_down && btn->prev_lbutton);
        btn->prev_lbutton = is_lbutton_down;

        int is_over = (mx >= btn->rect.left && mx < btn->rect.right &&
                       my >= btn->rect.top  && my < btn->rect.bottom);
        btn->is_over = is_over;

        if (lbutton_just_down && is_over) {
            btn->is_down = 1;
        }

        if (btn->is_down) {
            if (is_lbutton_down) {
                cel = is_over ? 2 : 0;
            } else {
                btn->is_down = 0;
                if (is_over && lbutton_just_up) {
                    if (now - btn->last_open_time > 1500) {
                        btn->last_open_time = now;
                        btn->ignore_click_until_up = 1;
                        open_link_url_(btn->url, btn->desc);
                    }
                }
                cel = is_over ? 1 : 0;
            }
        } else {
            cel = is_over ? 1 : 0;
        }
    } else {
        btn->is_down = 0;
        btn->is_over = 0;
    }

    if (g_fn_draw_image_rect && g_p_img_dialog_button && *g_p_img_dialog_button) {
        void *img = *g_p_img_dialog_button;
        struct { int x, y, w, h; } srcRect;
        srcRect.x = cel * btnW;
        srcRect.y = 0;
        srcRect.w = btnW;
        srcRect.h = btnH;
        g_fn_draw_image_rect(g, img, btnX, btnY, &srcRect);
    }
}

static void draw_credit_button_label_(void *g, void *font, const char *label, int center_x, int lineY)
{
    if (!g || !font || !label || IsBadReadPtr(font, 0x30)) return;
    void **fvt = *(void ***)font;
    if (!fvt || IsBadReadPtr(fvt, 0x30)) return;

    typedef int  (__thiscall *FontAscentFn)(void *f);
    typedef int  (__thiscall *FontWidthFn)(void *f, const ZHU_MsvcString *s);
    typedef void (__thiscall *FontDrawStrFn)(void *f, void *gfx, int x, int y, const ZHU_MsvcString *s, const void *color, const void *clip);

    FontAscentFn  fn_ascent = (FontAscentFn)fvt[1];
    FontWidthFn   fn_width  = (FontWidthFn)fvt[7];
    FontDrawStrFn fn_draw   = (FontDrawStrFn)fvt[10];
    if (!fn_ascent || !fn_width || !fn_draw) return;

    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, label);
    int ascent = fn_ascent(font);
    int w = fn_width(font, &ms);
    fn_draw(font, g, center_x - w / 2, lineY + ascent, &ms, zhu_gfx_color_ptr(g), zhu_gfx_clip_rect(g));
}

static void handle_link_button_(ZccLinkButton *btn, void *creditsScreen, void *g, int lineY)
{
    (void)creditsScreen;
    if (!btn) return;

    int screenH = (g_p_zuma_app && *g_p_zuma_app) ? zhu_app_screen_h(*g_p_zuma_app) : 480;
    if (screenH <= 0) screenH = 480;

    int btnW = 120, btnH = 48, visMinX = 11, visMaxX = 117, visCx = 64;
    get_dialog_button_metrics_(&btnW, &btnH, &visMinX, &visMaxX, &visCx);

    int cx = get_credits_center_x_();
    int btnX = cx - visCx;
    int btnY = lineY - 11;

    update_and_draw_single_button_(btn, g, btnX, btnY, btnW, btnH, visMinX, visMaxX, screenH);
    update_credits_button_cursor_(GetTickCount());
}

static void handle_repo_pair_buttons_(void *g, void *font, int lineY)
{
    int screenH = (g_p_zuma_app && *g_p_zuma_app) ? zhu_app_screen_h(*g_p_zuma_app) : 480;
    if (screenH <= 0) screenH = 480;

    int btnW = 120, btnH = 48, visMinX = 11, visMaxX = 117, visCx = 64;
    get_dialog_button_metrics_(&btnW, &btnH, &visMinX, &visMaxX, &visCx);

    int visW = visMaxX - visMinX + 1;
    if (visW <= 0) visW = 107;
    int gap = 16;
    int pairW = visW * 2 + gap;
    int cx = get_credits_center_x_();
    int leftVisX = cx - pairW / 2;
    int rightVisX = leftVisX + visW + gap;
    int btnY = lineY - 11;

    update_and_draw_single_button_(&g_link_buttons[1], g, leftVisX - visMinX, btnY, btnW, btnH, visMinX, visMaxX, screenH);
    update_and_draw_single_button_(&g_link_buttons[2], g, rightVisX - visMinX, btnY, btnW, btnH, visMinX, visMaxX, screenH);
    update_credits_button_cursor_(GetTickCount());

    void *dlg_font = font ? font : ((g_p_font_dialog && *g_p_font_dialog) ? *g_p_font_dialog : NULL);
    draw_credit_button_label_(g, dlg_font, "GitHub", leftVisX + visW / 2, lineY);
    draw_credit_button_label_(g, dlg_font, "GitLab", rightVisX + visW / 2, lineY);
}

EXPORT void __cdecl ZCC_PreDrawCreditLine(void *creditsScreen, void *g, void *font, const char *text, int lineY)
{
    if (!text) return;

    if (strcmp(text, "ZuCompleluxe Project") == 0) {
        if (draw_scaled_zucompleluxe_project_(creditsScreen, g, lineY)) {
            g_extended_credits[38].text = "";
        }
    } else if (g_extended_credits[38].text[0] == '\0') {
        g_extended_credits[38].text = "ZuCompleluxe Project";
    }

    if (strcmp(text, ZCC_LOGO_SENTINEL) == 0) {
        draw_zcc_logo_(g, lineY);
        g_extended_credits[39].text = "";
    } else if (g_extended_credits[39].text[0] == '\0') {
        g_extended_credits[39].text = ZCC_LOGO_SENTINEL;
    }

    if (text == s_pair_suppressed_str || strcmp(text, "GitHub") == 0) {
        handle_repo_pair_buttons_(g, font, lineY);
        g_extended_credits[ZCC_GITHUB_ENTRY_IDX].text = s_pair_suppressed_str;
        return;
    } else if (g_extended_credits[ZCC_GITHUB_ENTRY_IDX].text == s_pair_suppressed_str) {
        g_extended_credits[ZCC_GITHUB_ENTRY_IDX].text = "GitHub";
    }

    if (strcmp(text, g_link_buttons[0].label) == 0) {
        handle_link_button_(&g_link_buttons[0], creditsScreen, g, lineY);
    }
}

EXPORT int __cdecl ZCC_OnMouseDown(void *widget, int x, int y)
{
    (void)widget;
    void *app = (g_p_zuma_app && *g_p_zuma_app) ? *g_p_zuma_app : NULL;
    void *wm = zhu_app_widget_mgr(app);
    int mx = x, my = y;
    if (wm) {
        zhu_wm_mouse_xy(wm, &mx, &my);
    }

    DWORD now = GetTickCount();
    for (int i = 0; i < ZCC_BTN_COUNT; i++) {
        ZccLinkButton *btn = &g_link_buttons[i];
        if (!btn->visible || (now - btn->last_seen_tick) >= 120u) continue;
        int hit = (x  >= btn->rect.left && x  < btn->rect.right && y  >= btn->rect.top && y  < btn->rect.bottom) ||
                  (mx >= btn->rect.left && mx < btn->rect.right && my >= btn->rect.top && my < btn->rect.bottom);
        if (hit) {
            btn->is_down = 1;
            return 1; /* Handled */
        }
    }
    return 0; /* Not handled */
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID res)
{
    (void)res;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        AddVectoredExceptionHandler(0, veh_);
        init_config_();
        logf_("zumacplxcredit.dll loaded");
    }
    return TRUE;
}
