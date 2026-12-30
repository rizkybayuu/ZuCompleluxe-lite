/* zumareshandler.dll.c - Resolution and UI Layout Patcher for ZuCompleluxe.
 *
 * Responsibilities:
 *  - Dynamic AOB memory scanning and layout patching across 20+ game screens
 *  - Modal Dialog Universal Centering VTable hook
 *  - Gameplay board graphics clip rects and starfield bounds expansion
 *  - Synchronized Stone Menubar HUD margin patching
 *  - Coordinate translation export forwards to zumadisplay.dll
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdbool.h>
#include "zuma_hook_util.h"
#include "zuma_conf_path.h"
#include "zuma_res_merger.h"
#include "zc_proc_assets.h"

#ifndef TARGET_W
#define TARGET_W 800
#endif
#ifndef TARGET_H
#define TARGET_H 600
#endif
enum { ZRH_BUILD_TARGET_W = TARGET_W, ZRH_BUILD_TARGET_H = TARGET_H };  /* lock numeric -D value */
#undef TARGET_W
#undef TARGET_H
static int s_target_w = ZRH_BUILD_TARGET_W;   /* IMMUTABLE after ResolveTargetFromPE() */
static int s_target_h = ZRH_BUILD_TARGET_H;
#define TARGET_W s_target_w
#define TARGET_H s_target_h

#define MIN_TARGET_W 320
#define MIN_TARGET_H 240

#define LW 640
#define LH 480
#define FC __attribute__((fastcall))
#define THISCALL __attribute__((thiscall))

void LogF(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    OutputDebugStringA(buf);

    char logpath[MAX_PATH];
    if (zuma_get_game_dir(logpath, MAX_PATH) &&
        strlen(logpath) + sizeof("\\zumatest.log") <= MAX_PATH) {
        strcat(logpath, "\\zumatest.log");
    } else {
        strcpy(logpath, "zumatest.log");
    }

    if (GetFileAttributesA(logpath) == INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesA("zumatest.log") == INVALID_FILE_ATTRIBUTES) return;

    FILE *f = fopen(logpath, "a");
    if (!f) f = fopen("zumatest.log", "a");
    if (f) {
        if (buf[0] == '[')
            fprintf(f, "[%8lu]%s\n", (unsigned long)GetTickCount(), buf);
        else
            fprintf(f, "[%8lu][ResHandler] %s\n", (unsigned long)GetTickCount(), buf);
        fflush(f);
        fclose(f);
    }
}

#include "zrh_layout.h"
#include "zrh_layout.c"

static int g_W = ZRH_BUILD_TARGET_W, g_H = ZRH_BUILD_TARGET_H;

typedef struct {
    unsigned magic;                      /* 0x00 'ZRES' = 0x53455A52 */
    void *initdx, *ddinit, *gfxctor, *fillrect, *drawscreen;   /* 0x04..0x14 */
    void *volatile slot;                 /* 0x18 -> &ZApi; 0 = DLL not yet active */
    volatile unsigned tried;             /* 0x1C */
    float negx, negy;                    /* 0x20,0x24  projectile left/top clamp bounds (-Xoff,-Yoff) */
    int   rlim, blim;                    /* 0x28,0x2C  projectile right/bottom clamp bounds (W-Xoff, H-Yoff) */
    int   dminx, dmaxx, dminy, dmaxy;    /* 0x30..0x3C dialog drag clamp bounds */
    int   bw, bh;                        /* 0x40,0x44  Board size on creation (default 640x480) */
    uint32_t target_w, target_h;         /* 0x48,0x4C  Target custom resolution from PE */
} ZTable;

_Static_assert(sizeof(ZTable) == 0x50, "ZTable layout");
static ZTable *P = NULL;

typedef struct {
    void *hk_initdx, *hk_ddinit, *hk_rootgfx, *hk_drawscreen;  /* +0x00..0x0C */
    int dim[2];                                                /* +0x10 (H4)  */
    int off[2];                                                /* +0x18 (H6)  */
} ZApi;
static ZApi ZRES_Api;

typedef int   (FC *fInitDX)(void *app, void *edx);
typedef int   (FC *fDDInit)(void *dd, void *edx, HWND h, int win);
typedef void *(FC *fGfxCtor)(void *g, void *edx, void *img);
typedef void  (FC *fFill)(void *g, void *edx, int x, int y, int w, int h);
typedef unsigned char (FC *fDrawScreen)(void *wm, void *edx);

static inline int zrh_is_vc80(void) { return zuma_abi_is_vc80(); }
static inline int zrh_is_steam(void) {
    const ZumaAbiHeader *h = zuma_get_abi();
    return h && h->edition == ZUMA_ED_VC80_STEAM;
}
static inline uint32_t zrh_wb(void) { return zuma_abi_widget_bias(); }
static inline uint32_t zrh_ab(void) { return zuma_abi_app_bias(); }

#define APP_W(a)   (*(int *)((char *)(a) + (zrh_is_vc80() ? 0xC0 : 0x5C)))
#define APP_H(a)   (*(int *)((char *)(a) + (zrh_is_vc80() ? 0xC4 : 0x60)))

static inline void *zrh_app_board(const void *a) {
    if (!a) return NULL;
    return *(void * const *)((const char *)a + (zrh_is_vc80() ? (0x5D8u + zrh_ab()) : 0x5E4u));
}
static inline void *zrh_app_mm(const void *a) {
    if (!a) return NULL;
    return *(void * const *)((const char *)a + (zrh_is_vc80() ? (0x5DCu + zrh_ab()) : 0x5E8u));
}
static inline void *zrh_app_gaunt(const void *a) {
    if (!a) return NULL;
    return *(void * const *)((const char *)a + (zrh_is_vc80() ? (0x5E0u + zrh_ab()) : 0x5ECu));
}
static inline void *zrh_app_adv(const void *a) {
    if (!a) return NULL;
    return *(void * const *)((const char *)a + (zrh_is_vc80() ? (0x5E4u + zrh_ab()) : 0x5F0u));
}
static inline void *zrh_app_help(const void *a) {
    if (!a) return NULL;
    return *(void * const *)((const char *)a + (zrh_is_vc80() ? (0x5E8u + zrh_ab()) : 0x5F4u));
}
static inline void *zrh_app_moregames(const void *a) {
    if (!a) return NULL;
    return *(void * const *)((const char *)a + (zrh_is_vc80() ? (0x5ECu + zrh_ab()) : 0x5F8u));
}
static inline void *zrh_app_loading(const void *a) {
    if (!a) return NULL;
    return *(void * const *)((const char *)a + (zrh_is_vc80() ? (0x5F0u + zrh_ab()) : 0x5FCu));
}
static inline void *zrh_app_credits(const void *a) {
    if (!a) return NULL;
    return *(void * const *)((const char *)a + (zrh_is_vc80() ? (0x5F4u + zrh_ab()) : 0x600u));
}
static inline void *zrh_app_wm(const void *a) { return zhu_app_widget_mgr(a); }
static inline void *zrh_app_dialog_map_head(const void *a) {
    if (!a) return NULL;
    return *(void * const *)((const char *)a + (zrh_is_vc80() ? 0x328u : 0x2E4u));
}

static inline void *zrh_wm_app(const void *wm) {
    if (!wm) return NULL;
    return *(void * const *)((const char *)wm + (zrh_is_vc80() ? 0x5Cu : 0x0Cu));
}
static inline unsigned *zrh_wm_list_head(const void *wm) {
    if (!wm) return NULL;
    return *(unsigned * const *)((const char *)wm + (zrh_is_vc80() ? 0x08u : 0x34u));
}
static inline int *zrh_wm_w_ptr(void *wm) {
    return (int *)((char *)wm + (zrh_is_vc80() ? 0x38u : 0x1Cu));
}
static inline int *zrh_wm_h_ptr(void *wm) {
    return (int *)((char *)wm + (zrh_is_vc80() ? 0x3Cu : 0x20u));
}
static inline int *zrh_w_x_ptr(void *w) {
    return (int *)((char *)w + (zrh_is_vc80() ? 0x30u : 0x08u));
}
static inline int *zrh_w_y_ptr(void *w) {
    return (int *)((char *)w + (zrh_is_vc80() ? 0x34u : 0x0Cu));
}
static inline int *zrh_w_w_ptr(void *w) {
    return (int *)((char *)w + (zrh_is_vc80() ? 0x38u : 0x10u));
}
static inline int *zrh_w_h_ptr(void *w) {
    return (int *)((char *)w + (zrh_is_vc80() ? 0x3Cu : 0x14u));
}
static inline void *zrh_w_parent(const void *w) {
    if (!w) return NULL;
    return *(void * const *)((const char *)w + (zrh_is_vc80() ? 0x14u : 0x20u));
}

static inline int zrh_off_dirty(void)         { return zrh_is_vc80() ? 0x2C : 0x18; }
static inline int zrh_off_visible(void)       { return zrh_is_vc80() ? 0x54 : 0x19; }
static inline int zrh_off_mouse_visible(void) { return zrh_is_vc80() ? 0x55 : 0x1A; }
static inline int zrh_off_clip(void)          { return zrh_is_vc80() ? 0x41 : 0x1B; }
static inline int zrh_off_has_trans(void)     { return zrh_is_vc80() ? 0x5A : 0x1C; }
static inline int zrh_off_disabled(void)      { return zrh_is_vc80() ? 0x56 : 0x1D; }
static inline int zrh_off_is_down(void)       { return zrh_is_vc80() ? 0x58 : 0x1F; }
static inline int zrh_off_is_over(void)       { return zrh_is_vc80() ? 0x59 : 0x20; }

static inline size_t zrh_vt_set_visible(void)    { return zrh_is_vc80() ? (0x7Cu / 4u)  : (0x10u / 4u); }
static inline size_t zrh_vt_resize(void)         { return zrh_is_vc80() ? (0xA0u / 4u)  : (0x34u / 4u); }
static inline size_t zrh_vt_draw(void)           { return zrh_is_vc80() ? (0x68u / 4u)  : (0x40u / 4u); }
static inline size_t zrh_vt_mark_dirty(void)     { return zrh_is_vc80() ? (0x4Cu / 4u)  : (0xACu / 4u); }
static inline size_t zrh_vt_is_pt_vis(void)      { return zrh_is_vc80() ? (0xF0u / 4u)  : (0x78u / 4u); }
static inline size_t zrh_vt_write_centered(void) { return zrh_is_vc80() ? (0xF8u / 4u)  : (0x80u / 4u); }
static inline size_t zrh_vt_word_wrap(void)      { return zrh_is_vc80() ? (0x100u / 4u) : (0x88u / 4u); }

static inline int *zrh_gfx_clip(void *g) {
    return (int *)((char *)g + (zrh_is_vc80() ? 0x20u : 0x10u));
}
static inline int *zrh_gfx_color(void *g) {
    return (int *)((char *)g + (zrh_is_vc80() ? 0x30u : 0x20u));
}
static inline int zrh_gfx_get_trans_x(const void *g) {
    if (!g) return 0;
    return zrh_is_vc80() ? (int)(*(const float *)((const char *)g + 0x08))
                         : *(const int *)((const char *)g + 0x08);
}
static inline int zrh_gfx_get_trans_y(const void *g) {
    if (!g) return 0;
    return zrh_is_vc80() ? (int)(*(const float *)((const char *)g + 0x0C))
                         : *(const int *)((const char *)g + 0x0C);
}
static inline void zrh_gfx_set_trans(void *g, int tx, int ty) {
    if (!g) return;
    if (zrh_is_vc80()) {
        *(float *)((char *)g + 0x08) = (float)tx;
        *(float *)((char *)g + 0x0C) = (float)ty;
    } else {
        *(int *)((char *)g + 0x08) = tx;
        *(int *)((char *)g + 0x0C) = ty;
    }
}
static inline void zrh_gfx_add_trans(void *g, int dx, int dy) {
    if (!g) return;
    if (zrh_is_vc80()) {
        *(float *)((char *)g + 0x08) += (float)dx;
        *(float *)((char *)g + 0x0C) += (float)dy;
    } else {
        *(int *)((char *)g + 0x08) += dx;
        *(int *)((char *)g + 0x0C) += dy;
    }
}

static void Offsets(int W, int H, int *xo, int *yo, int *cw, int *ch)
{
    float sw = (float)W / (float)LW;
    float sh = (float)H / (float)LH;
    float s = sw < sh ? sw : sh;
    int c_w = (int)((float)LW * s + 0.5f);
    int c_h = (int)((float)LH * s + 0.5f);
    if (cw) *cw = c_w;
    if (ch) *ch = c_h;
    if (xo) *xo = (W - c_w) / 2;
    if (yo) *yo = (H - c_h) / 2;
}

static void SetCells(int W, int H)
{
    int xo, yo;
    Offsets(W, H, &xo, &yo, NULL, NULL);
    if (!P) return;
    P->negx  = xo ? -(float)xo : 0.0f;  P->negy = yo ? -(float)yo : 0.0f;
    P->rlim  = W - xo;       P->blim  = H - yo;
    P->dminx = -xo - 8;      P->dmaxx = W - xo + 8;
    P->dminy = -yo - 8;      P->dmaxy = H - yo + 8;
    P->bw = W;               P->bh = H;
}

static void ApplyMode(int windowed)
{
    (void)windowed;
    int W = TARGET_W < MIN_TARGET_W ? MIN_TARGET_W : TARGET_W;
    int H = TARGET_H < MIN_TARGET_H ? MIN_TARGET_H : TARGET_H;
    int xo, yo;
    g_W = W; g_H = H;
    Offsets(W, H, &xo, &yo, NULL, NULL);
    ZRES_Api.dim[0] = W;  ZRES_Api.dim[1] = H;
    ZRES_Api.off[0] = xo; ZRES_Api.off[1] = yo;
    SetCells(W, H);
}

static void InitResolutionState(void)
{
    g_W = TARGET_W < MIN_TARGET_W ? MIN_TARGET_W : TARGET_W;
    g_H = TARGET_H < MIN_TARGET_H ? MIN_TARGET_H : TARGET_H;
    ZRES_Api.dim[0] = g_W;
    ZRES_Api.dim[1] = g_H;
    Offsets(g_W, g_H, &ZRES_Api.off[0], &ZRES_Api.off[1], NULL, NULL);
    ZRH_InitLayoutDefaults();
    ZRH_LoadLayoutXml();
}

__declspec(dllexport) __attribute__((noinline, regparm(1))) void *ZRH_FindPattern(const char *pattern);
#define FindPattern ZRH_FindPattern
static void **GetAppPtr(void);

static void **GetAppPtr(void) {
    static void **s_app_ptr = NULL;
    if (s_app_ptr) return s_app_ptr;
    s_app_ptr = zhu_get_app_ptr(LogF);
    if (s_app_ptr) return s_app_ptr;
    void *p = FindPattern("A1 ?? ?? ?? ?? 8B 88 C0 04 00 00");
    if (p) s_app_ptr = *(void ***)((char *)p + 1);
    return s_app_ptr;
}

typedef void (THISCALL *fWidgetResize)(void *this, int x, int y, int w, int h);
static fWidgetResize g_orig_DialogVirtualResize = NULL;
static void THISCALL hk_dialog_virtual_resize(void *this, int x, int y, int w, int h);

static void **GetDialogResizeSlot(void) {
    static void **s_slot = NULL;
    if (s_slot) return s_slot;
    void *p = FindPattern("8A 45 28 84 C0 C7 45 FC 00 00 00 00 C7 06");
    if (p) {
        void **vt = *(void ***)((char *)p + 14);
        if (vt) s_slot = &vt[zrh_vt_resize()];
    }
    return s_slot;
}

static fWidgetResize GetDialogResizeFn(void) {
    static fWidgetResize s_fn = NULL;
    if (s_fn) return s_fn;
    if (zrh_is_vc80()) {
        if (g_orig_DialogVirtualResize) {
            s_fn = g_orig_DialogVirtualResize;
        } else {
            void **slot = GetDialogResizeSlot();
            if (slot && *slot && *slot != (void *)hk_dialog_virtual_resize) {
                s_fn = (fWidgetResize)*slot;
            }
        }
        return s_fn;
    }
    void *p = FindPattern("55 8B EC 8B 45 14 8B 55 0C 53 56 57 50 8B 45 08 8B F1 8B 4D 10 51 52 50 8B CE E8 ?? ?? ?? ?? 8B 4E 60 85 C9");
    if (p) s_fn = (fWidgetResize)p;
    return s_fn;
}

static void UpdateScreenOffsets(void *wm)
{
    void **app_ptr = GetAppPtr();
    void *app = wm ? zrh_wm_app(wm) : (app_ptr ? *app_ptr : NULL);
    void *board = zrh_app_board(app);
    void *help = zrh_app_help(app);
    void *credits = zrh_app_credits(app);

    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;

    if ((board != NULL && help == NULL) || credits != NULL) {
        /* In-game stage level & Credits: fulfill entire screen, top-left aligned at (0, 0) */
        ZRES_Api.off[0] = 0;
        ZRES_Api.off[1] = 0;
        if (P) {
            P->rlim  = W;
            P->blim  = H;
            P->negx  = 0.0f;
            P->negy  = 0.0f;
            P->dminx = -8;
            P->dmaxx = W + 8;
            P->dminy = -8;
            P->dmaxy = H + 8;
            P->bw    = W;
            P->bh    = H;
        }
    } else {
        /* Menus, Credits, or HelpScreen (Instruction Mode): 4:3 centered fit/letterbox */
        int xo = 0, yo = 0, cw = W, ch = H;
        Offsets(W, H, &xo, &yo, &cw, &ch);
        ZRES_Api.off[0] = xo;
        ZRES_Api.off[1] = yo;
        if (P) {
            P->rlim  = W - xo;
            P->blim  = H - yo;
            P->negx  = xo ? -(float)xo : 0.0f;
            P->negy  = yo ? -(float)yo : 0.0f;
            P->dminx = -xo - 8;
            P->dmaxx = W - xo + 8;
            P->dminy = -yo - 8;
            P->dmaxy = H - yo + 8;
            P->bw    = W;
            P->bh    = H;
        }
    }
}

static void FillBlack(unsigned char *g, int x, int y, int w, int h)
{
    if (w > 0 && h > 0 && P && P->fillrect) ((fFill)P->fillrect)(g, 0, x, y, w, h);
}

/* H1: InitDirectX (slot vtbl) */
static int FC hk_initdx(void *app, void *edx)
{
    int r;
    (void)edx;
    ApplyMode(1);
    APP_W(app) = g_W; APP_H(app) = g_H;
    r = ((fInitDX)P->initdx)(app, 0);
    return r;
}

typedef void (THISCALL *fMemCtor)(void *this, void *app);
static fMemCtor GetMemoryImageCtor(void) {
    static fMemCtor s_ctor = NULL;
    if (s_ctor) return s_ctor;
    if (zrh_is_vc80()) {
        const ZumaAbiHeader *abi = zuma_get_abi();
        if (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) && abi->ddimage_ctor_rva) {
            uint8_t *ddc = (uint8_t *)zhu_abi_rva_ptr(abi->ddimage_ctor_rva);
            if (ddc && !IsBadReadPtr(ddc, 0x50)) {
                for (int i = 0; i <= 0x48; ++i) {
                    if (ddc[i] == 0x8B && ddc[i + 1] == 0x47 && ddc[i + 2] == 0x2C &&
                        ddc[i + 3] == 0x50 && ddc[i + 4] == 0xE8) {
                        int32_t rel = *(const int32_t *)(ddc + i + 5);
                        s_ctor = (fMemCtor)(void *)(ddc + i + 9 + rel);
                        break;
                    }
                }
            }
        }
        return s_ctor;
    }
    void *p = FindPattern("8B 4D 08 33 C0 56 89 45 FC C7 06 ?? ?? ?? ?? 89 4E 40");
    if (p) s_ctor = (fMemCtor)((char *)p - 0x24);
    return s_ctor;
}

static void *CreateOutscreenTileFromSlice(void *app, const uint32_t *src_bits, int src_w, int x_off) {
    if (!app) return NULL;
    fMemCtor fnMemCtor = GetMemoryImageCtor();
    if (!fnMemCtor) return NULL;

    void *mem = malloc(0x80);
    if (!mem) return NULL;
    memset(mem, 0, 0x80);
    typedef void (THISCALL *fMemCreate)(void *this, int w, int h);

    fnMemCtor(mem, app);
    void **vt = *(void ***)mem;
    ((fMemCreate)vt[zrh_is_vc80() ? (0x78 / 4) : (0x54 / 4)])(mem, 160, 160);
    uint32_t *bits = zhu_img_get_bits(mem);

    if (bits) {
        if (src_bits && src_w >= x_off + 160) {
            for (int y = 0; y < 160; ++y) {
                const uint32_t *srow = src_bits + (size_t)y * (size_t)src_w + (size_t)x_off;
                uint32_t *drow = bits + (size_t)y * 160u;
                for (int x = 0; x < 160; ++x) {
                    drow[x] = 0xFF000000u | (srow[x] & 0x00FFFFFFu);
                }
            }
        } else {
            /* Deterministic dark basalt fallback when outscreen.jpg is absent or disabled */
            for (int y = 0; y < 160; ++y) {
                for (int x = 0; x < 160; ++x) {
                    uint32_t h = ((uint32_t)x * 374761393u + (uint32_t)y * 668265263u) ^ 0x5BF03635u;
                    h = (h ^ (h >> 13)) * 1274126177u;
                    int r_row = y % 40;
                    int ox = ((y / 40) & 1) ? ((x + 20) % 40) : (x % 40);
                    int seam = (r_row == 0 || r_row == 39 || ox == 0 || ox == 39);
                    uint32_t v = seam ? 18u : (42u + ((h >> 24) & 15u));
                    bits[(size_t)y * 160u + (size_t)x] = 0xFF000000u | (v << 16) | ((v + 4u) << 8) | v;
                }
            }
        }
    }
    zhu_img_bits_changed(mem);
    *(int *)((char *)mem + (zrh_is_vc80() ? 0x3C : 0x18)) += 1;
    *(char *)((char *)mem + (zrh_is_vc80() ? 0x51 : 0x3C)) = 1;
    return mem;
}

static uint8_t *zrh_copy_img_to_rgb(void *img, int *out_w, int *out_h) {
    if (!img || IsBadReadPtr(img, zhu_img_min_bytes())) return NULL;
    int w = zhu_img_width(img), h = zhu_img_height(img);
    const uint32_t *bits = zhu_img_get_bits(img);
    if (w <= 0 || h <= 0 || !bits) return NULL;
    size_t np = (size_t)w * (size_t)h;
    uint8_t *rgb = (uint8_t *)malloc(np * 3u);
    if (!rgb) return NULL;
    for (size_t i = 0; i < np; ++i) {
        uint32_t px = bits[i];
        rgb[i * 3u + 0] = (uint8_t)((px >> 16) & 0xFFu);
        rgb[i * 3u + 1] = (uint8_t)((px >>  8) & 0xFFu);
        rgb[i * 3u + 2] = (uint8_t)( px        & 0xFFu);
    }
    *out_w = w; *out_h = h;
    return rgb;
}

static uint8_t *zrh_copy_img_to_gray(void *img, int *out_w, int *out_h) {
    if (!img || IsBadReadPtr(img, zhu_img_min_bytes())) return NULL;
    int w = zhu_img_width(img), h = zhu_img_height(img);
    const uint32_t *bits = zhu_img_get_bits(img);
    if (w <= 0 || h <= 0 || !bits) return NULL;
    size_t np = (size_t)w * (size_t)h;
    uint8_t *g = (uint8_t *)malloc(np);
    if (!g) return NULL;
    for (size_t i = 0; i < np; ++i) {
        uint32_t px = bits[i];
        uint8_t a = (uint8_t)((px >> 24) & 0xFFu);
        uint8_t r = (uint8_t)((px >> 16) & 0xFFu);
        uint8_t gr = (uint8_t)((px >>  8) & 0xFFu);
        uint8_t b = (uint8_t)( px        & 0xFFu);
        g[i] = (a < 255u && r == 255u && gr == 255u && b == 255u) ? a : (uint8_t)((r * 77u + gr * 150u + b * 29u) >> 8);
    }
    *out_w = w; *out_h = h;
    return g;
}

static void *zrh_load_donor_img(void *fn_get_img, void *app, const char *stem, int look_alpha) {
    if (!fn_get_img || !app || !stem) return NULL;
    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, stem);
    return zhu_call_sexy_get_image(fn_get_img, app, &ms, look_alpha);
}

static void *s_pOutscreenTiles[3] = { NULL, NULL, NULL };
static bool InitOutscreenImagesForApp(void *app) {
    if (s_pOutscreenTiles[0] && !IsBadReadPtr(s_pOutscreenTiles[0], 0x20)) {
        return true;
    }
    s_pOutscreenTiles[0] = s_pOutscreenTiles[1] = s_pOutscreenTiles[2] = NULL;

    if (!app) {
        void **app_ptr = GetAppPtr();
        if (!app_ptr || !*app_ptr) return false;
        app = *app_ptr;
    }

    void *fn_get_img = zhu_get_sexy_get_image(LogF);
    void *loaded = NULL;
    int lw = 0, lh = 0;
    const uint32_t *src_bits = NULL;
    if (fn_get_img) {
        loaded = zrh_load_donor_img(fn_get_img, app, "images/outscreen", 0);
        if (loaded && !IsBadReadPtr(loaded, zhu_img_min_bytes())) {
            lw = zhu_img_width(loaded);
            lh = zhu_img_height(loaded);
            src_bits = zhu_img_get_bits(loaded);
        }
    }

    if (src_bits && lw >= 480 && lh >= 160) {
        s_pOutscreenTiles[0] = CreateOutscreenTileFromSlice(app, src_bits, lw, 0);
        s_pOutscreenTiles[1] = CreateOutscreenTileFromSlice(app, src_bits, lw, 160);
        s_pOutscreenTiles[2] = CreateOutscreenTileFromSlice(app, src_bits, lw, 320);
        if (s_pOutscreenTiles[0] && s_pOutscreenTiles[1] && s_pOutscreenTiles[2]) {
            LogF("[ZRES] InitOutscreenImages: loaded 3-theme 480x160 outscreen strip (%dx%d -> 3x160x160).", lw, lh);
            return true;
        }
    } else if (src_bits && lw >= 160 && lh >= 160) {
        s_pOutscreenTiles[0] = CreateOutscreenTileFromSlice(app, src_bits, lw, 0);
        s_pOutscreenTiles[1] = s_pOutscreenTiles[0];
        s_pOutscreenTiles[2] = s_pOutscreenTiles[0];
        if (s_pOutscreenTiles[0]) {
            LogF("[ZRES] InitOutscreenImages: loaded single 160x160 outscreen (%dx%d).", lw, lh);
            return true;
        }
    }

    /* Pure-math retail outscreen strip synthesis when images/outscreen is missing */
    if (fn_get_img) {
        int hb_w = 0, hb_h = 0, hf_w = 0, hf_h = 0, mb_w = 0, mb_h = 0, at_w = 0, at_h = 0, sy_w = 0, sy_h = 0;
        uint8_t *hb_rgb = zrh_copy_img_to_rgb(zrh_load_donor_img(fn_get_img, app, "images/helpback", 0), &hb_w, &hb_h);
        uint8_t *hf_rgb = zrh_copy_img_to_rgb(zrh_load_donor_img(fn_get_img, app, "images/helpfront", 0), &hf_w, &hf_h);
        uint8_t *mb_rgb = zrh_copy_img_to_rgb(zrh_load_donor_img(fn_get_img, app, "images/Menubar", 0), &mb_w, &mb_h);
        uint8_t *at_rgb = zrh_copy_img_to_rgb(zrh_load_donor_img(fn_get_img, app, "images/advtemple1", 0), &at_w, &at_h);
        uint8_t *sy_g   = zrh_copy_img_to_gray(zrh_load_donor_img(fn_get_img, app, "images/_baSymbol", 0), &sy_w, &sy_h);
        if (hb_rgb && hf_rgb && mb_rgb && at_rgb) {
            uint8_t *strip_rgb = (uint8_t *)malloc(480u * 160u * 3u);
            uint32_t *strip_argb = (uint32_t *)malloc(480u * 160u * sizeof(uint32_t));
            if (strip_rgb && strip_argb) {
                ZcProcImg i_hb  = { hb_w, hb_h, hb_rgb };
                ZcProcImg i_hf  = { hf_w, hf_h, hf_rgb };
                ZcProcImg i_mb  = { mb_w, mb_h, mb_rgb };
                ZcProcImg i_at1 = { at_w, at_h, at_rgb };
                ZcProcImg i_sym = { sy_w, sy_h, sy_g };
                if (zc_proc_generate_outscreen_strip(&i_hb, &i_hf, &i_mb, &i_at1,
                                                     (sy_g && sy_w >= 384 && sy_h >= 32) ? &i_sym : NULL,
                                                     strip_rgb)) {
                    for (size_t i = 0; i < 480u * 160u; ++i) {
                        strip_argb[i] = 0xFF000000u |
                            ((uint32_t)strip_rgb[i * 3u + 0] << 16) |
                            ((uint32_t)strip_rgb[i * 3u + 1] <<  8) |
                            (uint32_t)strip_rgb[i * 3u + 2];
                    }
                    s_pOutscreenTiles[0] = CreateOutscreenTileFromSlice(app, strip_argb, 480, 0);
                    s_pOutscreenTiles[1] = CreateOutscreenTileFromSlice(app, strip_argb, 480, 160);
                    s_pOutscreenTiles[2] = CreateOutscreenTileFromSlice(app, strip_argb, 480, 320);
                    if (s_pOutscreenTiles[0] && s_pOutscreenTiles[1] && s_pOutscreenTiles[2]) {
                        free(strip_rgb); free(strip_argb);
                        free(hb_rgb); free(hf_rgb); free(mb_rgb); free(at_rgb); free(sy_g);
                        LogF("[ZRES] InitOutscreenImages: synthesized 3-theme 480x160 outscreen strip from retail donors.");
                        return true;
                    }
                }
            }
            free(strip_rgb); free(strip_argb);
        }
        free(hb_rgb); free(hf_rgb); free(mb_rgb); free(at_rgb); free(sy_g);
    }

    s_pOutscreenTiles[0] = CreateOutscreenTileFromSlice(app, NULL, 0, 0);
    s_pOutscreenTiles[1] = s_pOutscreenTiles[0];
    s_pOutscreenTiles[2] = s_pOutscreenTiles[0];
    LogF("[ZRES] InitOutscreenImages: images/outscreen missing (%dx%d), using dark basalt fallback.", lw, lh);
    return s_pOutscreenTiles[0] != NULL;
}

static bool InitOutscreenImages(void) {
    return InitOutscreenImagesForApp(NULL);
}

#ifndef THISCALL
#define THISCALL __attribute__((thiscall))
#endif
typedef void (THISCALL *fWMResize)(void *wm, int width, int height);
typedef void (THISCALL *fDrawImage)(void *g, void *img, int x, int y);
typedef void (THISCALL *fDrawImageStretch)(void *g, void *img, const int *destRect, const int *srcRect);
typedef void (THISCALL *fDrawString)(void *g, void *str, int x, int y);
typedef void (THISCALL *fDrawStringWordWrap)(void *g, void *font, int *rect, void *str, int line_spacing, int max_lines);
static fWMResize         g_pfnWMResize = NULL;
static fDrawImage        g_pfnDrawImage = NULL;
static fDrawImageStretch g_pfnDrawImageStretch = NULL;
static fDrawString       g_pfnDrawString = NULL;

static void EnsureGraphicsFns(void) {
    const ZHU_GraphicsFns *gf = zhu_get_graphics_fns(LogF);
    if (!g_pfnDrawImage) {
        if (gf && gf->draw_xy) {
            g_pfnDrawImage = (fDrawImage)gf->draw_xy;
        } else if (!zrh_is_vc80()) {
            g_pfnDrawImage = (fDrawImage)FindPattern("55 8B EC 83 EC 20 53 56 8B F1 8B 5E 08 8B 56 0C");
        }
    }
    if (!g_pfnDrawImageStretch) {
        if (gf && gf->draw_dst_src) {
            g_pfnDrawImageStretch = (fDrawImageStretch)gf->draw_dst_src;
        } else if (!zrh_is_vc80()) {
            g_pfnDrawImageStretch = (fDrawImageStretch)FindPattern("55 8B EC 83 EC 50 8B 45 0C 53 8B 18 56 8B F1 8B 56 0C");
        }
    }
    if (!g_pfnDrawString) {
        g_pfnDrawString = (fDrawString)FindPattern(zrh_is_vc80()
            ? "8B C1 83 78 40 00 74 ?? 8B 48 40 8B 11 56 8D 70 20 56 8D 70 30"
            : "55 8B EC 8B C1 8B 48 40 85 C9 74 1C 8B 11 56 8D 70 10");
    }
    if (!g_pfnWMResize && !zrh_is_vc80()) {
        g_pfnWMResize = (fWMResize)FindPattern("55 8B EC 8B 45 08 56 8B F1 39 46 1C 8B 4D 0C");
    }
}

static void DrawOutscreenClippedRect(void *g, int rx, int ry, int rw, int rh) {
    if (rw <= 0 || rh <= 0) return;
    if (rx < 0) { rw += rx; rx = 0; }
    if (ry < 0) { rh += ry; ry = 0; }
    if (rw <= 0 || rh <= 0) return;

    int *clip = zrh_gfx_clip(g);
    clip[0] = rx;
    clip[1] = ry;
    clip[2] = rw;
    clip[3] = rh;

    int gx0 = (rx / 160) * 160;
    int gy0 = (ry / 160) * 160;
    for (int y = gy0; y < ry + rh; y += 160) {
        uint32_t ty = (uint32_t)(y / 160);
        for (int x = gx0; x < rx + rw; x += 160) {
            uint32_t tx = (uint32_t)(x / 160);
            uint32_t idx = ((tx * 73856093u) ^ (ty * 19349663u) ^ ((tx + 2u * ty) * 83492791u)) % 3u;
            void *tile = s_pOutscreenTiles[idx];
            if (tile) g_pfnDrawImage(g, tile, x, y);
        }
    }
}

static void DrawOutscreenBorders(void *g, int W, int H, int xo, int yo, int cw, int ch) {
    EnsureGraphicsFns();
    if (!g || !g_pfnDrawImage || !InitOutscreenImages()) return;

    /* Save original clip rect */
    int orig_clip[4];
    int *clip = zrh_gfx_clip(g);
    memcpy(orig_clip, clip, 16);

    /* Left, Right, Top, Bottom borders locked to unified 160x160 grid */
    if (xo > 0)          DrawOutscreenClippedRect(g, 0,       0,       xo,            H);
    if (W > xo + cw)     DrawOutscreenClippedRect(g, xo + cw, 0,       W - (xo + cw), H);
    if (yo > 0)          DrawOutscreenClippedRect(g, xo,      0,       cw,            yo);
    if (H > yo + ch)     DrawOutscreenClippedRect(g, xo,      yo + ch, cw,            H - (yo + ch));

    /* Restore original clip rect */
    memcpy(clip, orig_clip, 16);
}

static void **g_pImgLoadingScreen   = NULL; /* DAT_00547f1c (IMAGE_LOADING_SCREEN) */
static void **g_pImgMMBack          = NULL; /* DAT_00547e20 (IMAGE_MM_BACK) */
static void **g_pImgGauntScreen     = NULL; /* DAT_00547ee8 (IMAGE_GAUNTSCREEN) */
static void **g_pImgMoreGamesScreen = NULL; /* DAT_00547f94 (IMAGE_MOREGAMESSCREEN) */
static void **g_pImgAdvBack         = NULL; /* DAT_00547f4c (IMAGE_ADVBACK) */
static void **g_pImgAdvTemple1      = NULL; /* DAT_00547f20 (IMAGE_ADVTEMPLE1) */
static void **g_pImgHelpFront       = NULL; /* DAT_00548058 (IMAGE_HELP_FRONT) */
static void **g_pImgHelpBack        = NULL; /* DAT_00548044 (IMAGE_HELP_BACK) */
#define IMG_ADVTEMPLE1  (g_pImgAdvTemple1 ? *g_pImgAdvTemple1 : NULL)

/* H1b: DDInterface::Init (VC70: 3 call sites) / SexyAppBase::InitDDInterface (VC80: 3 call sites) */
static void NotifyDisplayOrCenterWindow(void *dd, HWND h, int win)
{
    HMODULE hDisp = GetModuleHandleA("zumadisplay.dll");
    if (!hDisp) hDisp = LoadLibraryA("modules\\zumadisplay.dll");
    if (hDisp) {
        typedef void (__cdecl *fZDISP_OnDDInit)(void *dd, HWND hwnd, int win, int w, int h);
        fZDISP_OnDDInit fn = (fZDISP_OnDDInit)GetProcAddress(hDisp, "ZDISP_OnDDInit");
        if (fn) fn(dd, h, win, g_W, g_H);
    } else if (h) {
        RECT rc = { 0, 0, g_W, g_H };
        AdjustWindowRect(&rc, (DWORD)GetWindowLongA(h, GWL_STYLE), FALSE);
        int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
        int wx = (sw - ww) / 2; if (wx < 0) wx = 0;
        int wy = (sh - wh) / 2; if (wy < 0) wy = 0;
        SetWindowPos(h, HWND_NOTOPMOST, wx, wy, ww, wh, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    }
}

static int FC hk_ddinit(void *dd, void *edx, HWND h, int win)
{
    void *app = *(void **)((char *)dd + 4);
    int r = 0;
    (void)edx;

    ApplyMode(1);
    APP_W(app) = g_W; APP_H(app) = g_H;

    r = ((fDDInit)P->ddinit)(dd, 0, h, 1);
    NotifyDisplayOrCenterWindow(dd, h, win);
    return r;
}

static int __cdecl hk_ddinit_vc80_c(void *app)
{
    int r = 0;
    ApplyMode(1);
    if (app) {
        APP_W(app) = g_W;
        APP_H(app) = g_H;
        *(unsigned char *)((char *)app + 0x344) = 1; /* mIsWindowed = true */
    }
    if (P && P->ddinit) {
        if (zrh_is_steam()) {
            __asm__ volatile (
                "call *%2"
                : "=a"(r)
                : "S"(app), "r"(P->ddinit)
                : "ecx", "edx", "cc", "memory"
            );
        } else {
            typedef int (THISCALL *fInitDD80)(void *app);
            r = ((fInitDD80)P->ddinit)(app);
        }
    }
    if (app) {
        HWND h = *(HWND *)((char *)app + 0x350);
        void *dd = *(void **)((char *)app + 0x36C);
        NotifyDisplayOrCenterWindow(dd, h, 1);
    }
    return r;
}

static int THISCALL hk_ddinit_gdr(void *app)
{
    return hk_ddinit_vc80_c(app);
}

static int (__cdecl * const s_fn_ddinit_vc80)(void *) = hk_ddinit_vc80_c;
__attribute__((naked)) static void hk_ddinit_stm(void)
{
    __asm__ __volatile__ (
        "pushl %%esi\n\t"
        "call *%[fn]\n\t"
        "addl $4, %%esp\n\t"
        "ret\n\t"
        :
        : [fn] "m" (s_fn_ddinit_vc80)
    );
}

static int IsWidgetVisibleInWM(void *wm, void *target_w) {
    if (!wm || !target_w) return 0;
    unsigned *sent = zrh_wm_list_head(wm);
    if (!sent) return 0;
    int off_vis = zrh_off_visible();
    int guard = 0;
    for (unsigned *nd = (unsigned *)sent[0]; nd && nd != sent && guard < 64; nd = (unsigned *)nd[0], guard++) {
        char *w = *(char **)(nd + 2);
        if (w == (char *)target_w) {
            return (w[off_vis] != 0); /* mVisible */
        }
    }
    return 0;
}

static int IsMoreGamesActive(void *app, void *wm) {
    if (!app) return 0;
    void *mg = zrh_app_moregames(app);
    if (!mg || IsBadReadPtr(mg, 0x70)) return 0;
    if (IsWidgetVisibleInWM(wm, mg)) return 1;
    if (*(unsigned char *)((char *)mg + zrh_off_visible()) != 0 && zrh_w_parent(mg) != NULL) return 1;
    return 0;
}

static void GetActiveBackdropClipBox(int W, int H, int cw, int ch, int *out_clip_xo, int *out_clip_yo, int *out_vis_w, int *out_vis_h) {
    int vis_w = cw;
    int vis_h = ch;
    void *bg_img = NULL;
    int is_adv = 0;
    const char *screen_name = "Default";

    void **app_ptr = GetAppPtr();
    void *app = (app_ptr && *app_ptr) ? *app_ptr : NULL;
    if (app) {
        void *wm      = zrh_app_wm(app);
        void *mm      = zrh_app_mm(app);
        void *gaunt   = zrh_app_gaunt(app);
        void *adv     = zrh_app_adv(app);
        void *help    = zrh_app_help(app);
        void *loading = zrh_app_loading(app);

        /* 0. Achievement / Rewards modal overlay: treat identically to HelpScreen (centered 4:3 + outscreen borders) */
        typedef int (__cdecl *fZACIsModalOpen)(void);
        typedef void *(__cdecl *fZACGetBackdrop)(void);
        static fZACIsModalOpen s_fnZacModal = NULL;
        static fZACGetBackdrop s_fnZacBg = NULL;
        static int s_zac_checked = 0;
        if (!s_zac_checked) {
            HMODULE hZac = GetModuleHandleA("zumaachievement.dll");
            if (hZac) {
                s_fnZacModal = (fZACIsModalOpen)GetProcAddress(hZac, "ZAC_IsModalOpen");
                s_fnZacBg    = (fZACGetBackdrop)GetProcAddress(hZac, "ZAC_GetActiveBackdrop");
                s_zac_checked = 1;
            }
        }
        int zac_modal_open = (s_fnZacModal && s_fnZacModal() != 0) ? 1 : 0;

        /* 1. Modal dialogs: Achievements/Rewards OR HelpScreen (Instruction) -> centered 4:3 + outscreen borders */
        if (zac_modal_open) {
            screen_name = "AchievementsModal";
            bg_img = s_fnZacBg ? s_fnZacBg() : NULL;
            /* Keep vis_w = cw, vis_h = ch unless modal backdrop itself is wider than cw */
        } else if (IsWidgetVisibleInWM(wm, help)) {
            screen_name = "HelpScreen";
            typedef void *(__cdecl *fZTKGetHelpBackdrop)(void);
            static fZTKGetHelpBackdrop s_fnZtkHelpBg = NULL;
            static int s_ztk_checked = 0;
            if (!s_ztk_checked) {
                HMODULE hZtk = GetModuleHandleA("zumatestingkit.dll");
                if (hZtk) {
                    s_fnZtkHelpBg = (fZTKGetHelpBackdrop)GetProcAddress(hZtk, "ZTK_GetActiveHelpBackdrop");
                }
                s_ztk_checked = 1;
            }
            if (s_fnZtkHelpBg) {
                bg_img = s_fnZtkHelpBg();
            }
            if (!bg_img) {
                void *hf = (g_pImgHelpFront && *g_pImgHelpFront) ? *g_pImgHelpFront : NULL;
                void *hb = (g_pImgHelpBack  && *g_pImgHelpBack)  ? *g_pImgHelpBack  : NULL;
                size_t img_sz = zhu_img_min_bytes();
                if (hf && !IsBadReadPtr(hf, img_sz)) bg_img = hf;
                if (hb && !IsBadReadPtr(hb, img_sz)) {
                    if (!bg_img) {
                        bg_img = hb;
                    } else {
                        int fw = zhu_img_width(bg_img);
                        int bw = zhu_img_width(hb);
                        if (bw > fw) bg_img = hb;
                    }
                }
            }
        } else if (IsMoreGamesActive(app, wm)) {
            if (g_pImgMoreGamesScreen && *g_pImgMoreGamesScreen) bg_img = *g_pImgMoreGamesScreen;
            screen_name = "MoreGames";
        } else if (IsWidgetVisibleInWM(wm, gaunt)) {
            if (g_pImgGauntScreen && *g_pImgGauntScreen) bg_img = *g_pImgGauntScreen;
            screen_name = "Gauntlet";
        } else if (IsWidgetVisibleInWM(wm, adv)) {
            if (g_pImgAdvBack && *g_pImgAdvBack) bg_img = *g_pImgAdvBack;
            is_adv = 1;
            screen_name = "Adventure";
        } else if (IsWidgetVisibleInWM(wm, mm)) {
            if (g_pImgMMBack && *g_pImgMMBack) bg_img = *g_pImgMMBack;
            screen_name = "MainMenu";
        } else if (IsWidgetVisibleInWM(wm, loading) || (loading && !mm && !adv && !gaunt)) {
            if (g_pImgLoadingScreen && *g_pImgLoadingScreen) bg_img = *g_pImgLoadingScreen;
            screen_name = "LoadingScreen";
        } else {
            /* Fallback heuristic during transitions before widgets are linked */
            if (IsMoreGamesActive(app, wm) && g_pImgMoreGamesScreen && *g_pImgMoreGamesScreen) {
                bg_img = *g_pImgMoreGamesScreen;
                screen_name = "MoreGames";
            } else if (loading && g_pImgLoadingScreen && *g_pImgLoadingScreen) {
                bg_img = *g_pImgLoadingScreen;
                screen_name = "LoadingScreen";
            } else if (mm && g_pImgMMBack && *g_pImgMMBack) {
                bg_img = *g_pImgMMBack;
                screen_name = "MainMenu";
            } else if (gaunt && g_pImgGauntScreen && *g_pImgGauntScreen) {
                bg_img = *g_pImgGauntScreen;
                screen_name = "Gauntlet";
            } else if (adv && g_pImgAdvBack && *g_pImgAdvBack) {
                bg_img = *g_pImgAdvBack;
                is_adv = 1;
                screen_name = "Adventure";
            }
        }

        int raw_w = 0, raw_h = 0;
        size_t img_sz = zhu_img_min_bytes();
        if (bg_img && !IsBadReadPtr(bg_img, img_sz)) {
            raw_w = zhu_img_width(bg_img);
            raw_h = zhu_img_height(bg_img);
            if (raw_w > 0 && raw_w <= 8192 && raw_h > 0 && raw_h <= 8192) {
                vis_w = (raw_w > W) ? W : raw_w;
                if (!is_adv) {
                    vis_h = (raw_h > H) ? H : raw_h;
                }
            } else {
                bg_img = NULL;
                raw_w = 0;
                raw_h = 0;
            }
            if (is_adv && IMG_ADVTEMPLE1 && !IsBadReadPtr(IMG_ADVTEMPLE1, img_sz)) {
                int t1_w = zhu_img_width(IMG_ADVTEMPLE1);
                if (t1_w > 0 && t1_w <= 8192 && t1_w < vis_w) {
                    vis_w = t1_w;
                }
            }
        }

        if (vis_w < cw) vis_w = cw;
        if (vis_w > W)  vis_w = W;
        if (vis_h < ch) vis_h = ch;
        if (vis_h > H)  vis_h = H;

        int cxo = (W - vis_w) / 2;
        int cyo = (H - vis_h) / 2;
        if (cxo < 0) cxo = 0;
        if (cyo < 0) cyo = 0;

        static const char *s_last_screen = NULL;
        static void *s_last_bg = NULL;
        static int s_last_vis_w = 0;
        if (bg_img != s_last_bg || vis_w != s_last_vis_w || screen_name != s_last_screen) {
            s_last_bg = bg_img;
            s_last_vis_w = vis_w;
            s_last_screen = screen_name;
            LogF("[ZRES_BACKDROP] Screen=%s bg_img=%p (%dx%d) -> vis=%dx%d clip_xo=%d clip_yo=%d outscreen_L=%d outscreen_R=%d",
                 screen_name, bg_img, raw_w, raw_h, vis_w, vis_h, cxo, cyo, cxo, W - (cxo + vis_w));
        }

        if (out_clip_xo) *out_clip_xo = cxo;
        if (out_clip_yo) *out_clip_yo = cyo;
        if (out_vis_w)   *out_vis_w   = vis_w;
        if (out_vis_h)   *out_vis_h   = vis_h;
    } else {
        if (out_clip_xo) *out_clip_xo = (W - cw) / 2;
        if (out_clip_yo) *out_clip_yo = (H - ch) / 2;
        if (out_vis_w)   *out_vis_w   = cw;
        if (out_vis_h)   *out_vis_h   = ch;
    }
}

/* H5: ctor Graphics root in DrawScreen */
static void *FC hk_rootgfx(void *g, void *edx, void *img)
{
    (void)edx;
    ((fGfxCtor)P->gfxctor)(g, 0, img);
    UpdateScreenOffsets(NULL);
    int W = ZRES_Api.dim[0], H = ZRES_Api.dim[1];
    int xo = ZRES_Api.off[0], yo = ZRES_Api.off[1];
    int cw = W - 2 * xo, ch = H - 2 * yo;

    /* Clamp against actual destination surface dimensions to prevent 2D software blitter overflows */
    if (img && !IsBadReadPtr(img, zhu_img_min_bytes())) {
        int img_w = zhu_img_width(img);
        int img_h = zhu_img_height(img);
        if (img_w > 0 && img_h > 0) {
            if (W > img_w) W = img_w;
            if (H > img_h) H = img_h;
            if (cw > img_w) cw = img_w;
            if (ch > img_h) ch = img_h;
            if (xo > (img_w - cw) / 2) xo = (img_w - cw) / 2;
            if (yo > (img_h - ch) / 2) yo = (img_h - ch) / 2;
            if (xo < 0) xo = 0;
            if (yo < 0) yo = 0;
        }
    }

    if (xo > 0 || yo > 0) {
        int clip_xo = xo, clip_yo = yo, vis_w = cw, vis_h = ch;
        GetActiveBackdropClipBox(W, H, cw, ch, &clip_xo, &clip_yo, &vis_w, &vis_h);
        if (clip_xo + vis_w > W) vis_w = W - clip_xo;
        if (clip_yo + vis_h > H) vis_h = H - clip_yo;

        /* Fill ONLY letterbox margins outside visible backdrop canvas (never wipe active game canvas!) */
        if (g) {
            int *col = zrh_gfx_color(g);
            col[0] = 0;
            col[1] = 0;
            col[2] = 0;
            col[3] = 255;
            if (clip_xo > 0) {
                FillBlack((unsigned char *)g, 0, 0, clip_xo, H);
            }
            if (W > clip_xo + vis_w) {
                FillBlack((unsigned char *)g, clip_xo + vis_w, 0, W - (clip_xo + vis_w), H);
            }
            if (clip_yo > 0) {
                FillBlack((unsigned char *)g, clip_xo, 0, vis_w, clip_yo);
            }
            if (H > clip_yo + vis_h) {
                FillBlack((unsigned char *)g, clip_xo, clip_yo + vis_h, vis_w, H - (clip_yo + vis_h));
            }
        }

        if (clip_xo > 0 || clip_yo > 0) {
            DrawOutscreenBorders(g, W, H, clip_xo, clip_yo, vis_w, vis_h);
        }
        zrh_gfx_add_trans(g, xo, yo);
        int *clip = zrh_gfx_clip(g);
        clip[0] = clip_xo;
        clip[1] = clip_yo;
        clip[2] = vis_w;
        clip[3] = vis_h;
    } else if (g) {
        /* Fullscreen board span without offset: ensure clip rect spans full W x H */
        zrh_gfx_set_trans(g, 0, 0);
        int *clip = zrh_gfx_clip(g);
        clip[0] = 0;
        clip[1] = 0;
        clip[2] = W;
        clip[3] = H;
    }
    return g;
}

typedef struct { char *w; int off; char old; } Saved;

#define MAX_WM_WIDGETS 256
#define MAX_DLG_WIDGETS 256
static void *g_dlg_widgets[MAX_DLG_WIDGETS];
static int g_dlg_widget_count = 0;

static int IsKnownTopLevelScreen(void *app, const void *w)
{
    if (!app || !w) return 0;
    return w == zrh_app_board(app)     ||
           w == zrh_app_mm(app)        ||
           w == zrh_app_gaunt(app)     ||
           w == zrh_app_adv(app)       ||
           w == zrh_app_help(app)      ||
           w == zrh_app_moregames(app) ||
           w == zrh_app_loading(app)   ||
           w == zrh_app_credits(app);
}

static int IsActivePopupDialogWidget(const void *w)
{
    if (!w) return 0;
    for (int i = 0; i < g_dlg_widget_count; i++) {
        if (g_dlg_widgets[i] == w) return 1;
    }
    return 0;
}

static int CollectPopupDialogRoots(void *app, void **roots, int max_roots)
{
    size_t map_min = zrh_is_vc80() ? 0x32Cu : 0x2E8u;
    if (!app || !roots || max_roots <= 0 || IsBadReadPtr(app, map_min)) return 0;
    void *head = zrh_app_dialog_map_head(app);
    if (!head || IsBadReadPtr(head, 0x18)) return 0;
    void *root = ((void **)head)[1];
    if (!root || root == head) return 0;

    void *stk[64];
    int sp = 0;
    int count = 0;
    stk[sp++] = root;
    int iter = 0;
    while (sp > 0 && iter++ < 128) {
        void *nd = stk[--sp];
        if (!nd || nd == head || IsBadReadPtr(nd, 0x18)) continue;
        if (*(unsigned char *)((char *)nd + 0x15) != 0) continue;

        void *dlg = ((void **)nd)[4];
        if (dlg && !IsBadReadPtr(dlg, 0x110 + zrh_wb()) && !IsKnownTopLevelScreen(app, dlg)) {
            int dup = 0;
            for (int k = 0; k < count; k++) {
                if (roots[k] == dlg) { dup = 1; break; }
            }
            if (!dup && count < max_roots) {
                roots[count++] = dlg;
            }
        }

        void *left = ((void **)nd)[0];
        void *right = ((void **)nd)[2];
        if (right && right != head && sp < 62) stk[sp++] = right;
        if (left && left != head && sp < 62) stk[sp++] = left;
    }
    return count;
}

static void CollectAndPromotePopupDialogs(void *wm)
{
    g_dlg_widget_count = 0;
    if (!wm || IsBadReadPtr(wm, zrh_is_vc80() ? 0x60u : 0x38u)) return;

    void **app_ptr = GetAppPtr();
    void *app = zrh_wm_app(wm);
    if (!app && app_ptr) app = *app_ptr;
    if (!app) return;

    void *roots[32];
    int n_roots = CollectPopupDialogRoots(app, roots, 32);
    if (n_roots == 0) return;

    unsigned *sent = zrh_wm_list_head(wm);
    if (!sent || IsBadReadPtr(sent, 8)) return;

    unsigned *nodes[MAX_WM_WIDGETS];
    void *widgets[MAX_WM_WIDGETS];
    unsigned char is_dlg[MAX_WM_WIDGETS];
    unsigned char is_root[MAX_WM_WIDGETS];
    int nw = 0;

    unsigned *nd = (unsigned *)sent[0];
    while (nd && nd != sent && nw < MAX_WM_WIDGETS) {
        if (IsBadReadPtr(nd, 12)) break;
        nodes[nw] = nd;
        widgets[nw] = (void *)nd[2];
        is_dlg[nw] = 0;
        is_root[nw] = 0;
        nw++;
        nd = (unsigned *)nd[0];
    }
    int truncated = (nd != sent);
    if (nw == 0) return;

    int off_vis = zrh_off_visible();
    uint32_t wb = zrh_wb();
    void *help = zrh_app_help(app);
    int help_idx = -1;
    if (help) {
        for (int i = 0; i < nw; i++) {
            if (widgets[i] == help && !IsBadReadPtr(widgets[i], (size_t)off_vis + 4u) &&
                ((char *)widgets[i])[off_vis] != 0) {
                help_idx = i;
                break;
            }
        }
    }

    for (int i = 0; i < nw; i++) {
        if (!widgets[i] || IsKnownTopLevelScreen(app, widgets[i])) continue;
        /* HelpScreen covers earlier dialogs (e.g. Options -> Help): never promote covered dialogs over HelpScreen. */
        if (help_idx >= 0 && i < help_idx) continue;
        for (int r = 0; r < n_roots; r++) {
            if (widgets[i] == roots[r]) {
                is_root[i] = 1;
                is_dlg[i] = 1;
                break;
            }
        }
    }

    int vc80 = zrh_is_vc80();
    for (int pass = 0; pass < 4; pass++) {
        int changed = 0;
        for (int i = 0; i < nw; i++) {
            if (!is_dlg[i]) continue;
            char *p = (char *)widgets[i];
            size_t max_off = 0;
            if (is_root[i]) {
                if (vc80 && !IsBadReadPtr(p, 0x184u)) max_off = 0x180u;
                else if (!IsBadReadPtr(p, 0x14Cu + wb)) max_off = 0x148u + wb;
                else if (!IsBadReadPtr(p, 0x110u + wb)) max_off = 0x10Cu + wb;
            } else {
                if (!IsBadReadPtr(p, 0x6Cu + wb)) max_off = 0x68u + wb;
            }
            for (size_t off = 0x5Cu + wb; off <= max_off; off += 4) {
                void *cand = *(void **)(p + off);
                if (!cand || cand == p) continue;
                for (int j = 0; j < nw; j++) {
                    if (help_idx >= 0 && j <= help_idx) continue;
                    if (!is_dlg[j] && widgets[j] == cand && !IsKnownTopLevelScreen(app, cand)) {
                        is_dlg[j] = 1;
                        changed = 1;
                    }
                }
            }
            size_t max_listener_off = vc80 ? 0x120u : (0xC4u + wb);
            for (int j = 0; j < nw; j++) {
                if (help_idx >= 0 && j <= help_idx) continue;
                if (is_dlg[j] || !widgets[j] || IsKnownTopLevelScreen(app, widgets[j])) continue;
                char *w = (char *)widgets[j];
                if (IsBadReadPtr(w, max_listener_off + 4u)) continue;
                for (size_t off = 0x58u + wb; off <= max_listener_off; off += 4) {
                    uintptr_t ptr = *(uintptr_t *)(w + off);
                    if (ptr == (uintptr_t)p || ptr == (uintptr_t)(p + 0x58u + wb) ||
                        (is_root[i] && (ptr == (uintptr_t)(p + 0x114u + wb) || ptr == (uintptr_t)(p + 0x118u + wb) ||
                                        (vc80 && (ptr == (uintptr_t)(p + 0x154u) || ptr == (uintptr_t)(p + 0x158u)))))) {
                        is_dlg[j] = 1;
                        changed = 1;
                        break;
                    }
                }
            }
        }
        if (!changed) break;
    }

    for (int i = 0; i < nw; i++) {
        if (is_dlg[i] && g_dlg_widget_count < MAX_DLG_WIDGETS) {
            g_dlg_widgets[g_dlg_widget_count++] = widgets[i];
        }
    }

    if (!truncated && g_dlg_widget_count > 0 && nw > 1) {
        unsigned *ordered[MAX_WM_WIDGETS];
        int no = 0;
        for (int i = 0; i < nw; i++) {
            if (!is_dlg[i]) ordered[no++] = nodes[i];
        }
        for (int i = 0; i < nw; i++) {
            if (is_dlg[i]) ordered[no++] = nodes[i];
        }
        if (no == nw && memcmp(ordered, nodes, (size_t)nw * sizeof(unsigned *)) != 0) {
            ordered[0][1] = (unsigned)sent;
            ordered[nw - 1][0] = (unsigned)sent;
            sent[0] = (unsigned)ordered[0];
            sent[1] = (unsigned)ordered[nw - 1];
            for (int i = 0; i < nw; i++) {
                if (i > 0) ordered[i][1] = (unsigned)ordered[i - 1];
                if (i + 1 < nw) ordered[i][0] = (unsigned)ordered[i + 1];
            }
        }
    }
}

typedef int  (__cdecl *fZAC_HasActiveToast)(void);
typedef void (__cdecl *fZAC_DrawGlobalToast)(void *g);
typedef int  (__cdecl *fZAC_DrawStyledWelcomeText)(void *g, const void *msvc_str, int x, int y);

static HMODULE                   s_zac_mod = NULL;
static fZAC_HasActiveToast       s_fnZacHasToast = NULL;
static fZAC_DrawGlobalToast      s_fnZacDrawToast = NULL;
static fZAC_DrawStyledWelcomeText s_fnZacWelcome = NULL;
static void *g_zac_toast_anchor = NULL;
static int   g_zac_toast_drawn_frame = 0;

static void zrh_ensure_zac_exports(void)
{
    HMODULE h = GetModuleHandleA("zumaachievement.dll");
    if (h != s_zac_mod) {
        s_zac_mod = h;
        s_fnZacHasToast  = h ? (fZAC_HasActiveToast)(uintptr_t)GetProcAddress(h, "ZAC_HasActiveToast") : NULL;
        s_fnZacDrawToast = h ? (fZAC_DrawGlobalToast)(uintptr_t)GetProcAddress(h, "ZAC_DrawGlobalToast") : NULL;
        s_fnZacWelcome   = h ? (fZAC_DrawStyledWelcomeText)(uintptr_t)GetProcAddress(h, "ZAC_DrawStyledWelcomeText") : NULL;
    }
}

static void FC hk_draw_widget_proxy(void *w, void *g)
{
    if (!w) return;
    typedef void (THISCALL *fWidgetDraw)(void *this, void *g);
    void **vt = *(void ***)w;
    fWidgetDraw fnDraw = vt ? (fWidgetDraw)vt[zrh_vt_draw()] : NULL;
    if (!fnDraw) return;

    int full_w = g_W > 0 ? g_W : TARGET_W;
    int full_h = g_H > 0 ? g_H : TARGET_H;
    if (g) {
        void *img = *(void **)((char *)g + 4);
        if (img && !IsBadReadPtr(img, zhu_img_min_bytes())) {
            int iw = zhu_img_width(img);
            int ih = zhu_img_height(img);
            if (iw > 0 && ih > 0) {
                full_w = iw;
                full_h = ih;
            }
        }
    }

    if (g && IsActivePopupDialogWidget(w)) {
        int saved_clip[4];
        int *clip = zrh_gfx_clip(g);
        memcpy(saved_clip, clip, sizeof(saved_clip));
        clip[0] = 0;
        clip[1] = 0;
        clip[2] = full_w;
        clip[3] = full_h;
        fnDraw(w, g);
        memcpy(clip, saved_clip, sizeof(saved_clip));
    } else {
        fnDraw(w, g);
    }

    if (g && w == g_zac_toast_anchor && !g_zac_toast_drawn_frame && s_fnZacDrawToast) {
        g_zac_toast_drawn_frame = 1;
        int saved_clip[4];
        int *clip = zrh_gfx_clip(g);
        memcpy(saved_clip, clip, sizeof(saved_clip));
        int saved_tx = zrh_gfx_get_trans_x(g);
        int saved_ty = zrh_gfx_get_trans_y(g);
        zrh_gfx_set_trans(g, 0, 0);
        clip[0] = 0;
        clip[1] = 0;
        clip[2] = full_w;
        clip[3] = full_h;
        s_fnZacDrawToast(g);
        zrh_gfx_set_trans(g, saved_tx, saved_ty);
        memcpy(clip, saved_clip, sizeof(saved_clip));
    }
}

static int Unclip(void *wm, Saved *sv, int max)
{
    unsigned *sent = zrh_wm_list_head(wm), *nd;
    int n = 0, guard = 0;
    if (!sent) return 0;
    int off_dirty = zrh_off_dirty();
    int off_vis   = zrh_off_visible();
    int off_clip  = zrh_off_clip();
    int off_trans = zrh_off_has_trans();
    for (nd = (unsigned *)sent[0]; nd && nd != sent && guard < MAX_WM_WIDGETS; nd = (unsigned *)nd[0], guard++) {
        char *w = *(char **)(nd + 2);
        if (!w) continue;
        /* 1. Ensure all visible widgets are marked dirty
              so screens (like LoadingScreen before cursor hovers Click to Play)
              are not skipped by DrawScreen! */
        if (w[off_vis]) {
            w[off_dirty] = 1;
        }
        /* 2. Temporarily disable mClip so WidgetManager doesn't force-clip
              root widgets to 900x675 (cw x ch) when backdrop > 900px */
        if (w[off_clip] && n < max) {
            sv[n].w = w; sv[n].off = off_clip; sv[n].old = w[off_clip]; w[off_clip] = 0; n++;
        }
        /* 3. Matikan sementara mHasTransparencies agar menggambar langsung ke root_gfx */
        if (w[off_trans] && n < max) {
            sv[n].w = w; sv[n].off = off_trans; sv[n].old = w[off_trans]; w[off_trans] = 0; n++;
        }
    }
    return n;
}



/* H7: unclip, call original DrawScreen, then restore flag */
static unsigned char hk_drawscreen_impl(void *wm)
{
    if (!zrh_is_vc80()) {
        if (!g_pfnWMResize) {
            g_pfnWMResize = (fWMResize)FindPattern("55 8B EC 8B 45 08 56 8B F1 39 46 1C 8B 4D 0C");
        }
        if (wm && g_pfnWMResize) {
            int cur_w = *zrh_wm_w_ptr(wm);
            int cur_h = *zrh_wm_h_ptr(wm);
            if (cur_w != g_W || cur_h != g_H) {
                g_pfnWMResize(wm, g_W, g_H);
            }
        }
    } else if (wm) {
        int *pw = zrh_wm_w_ptr(wm);
        int *ph = zrh_wm_h_ptr(wm);
        if (*pw != g_W || *ph != g_H) {
            *pw = g_W;
            *ph = g_H;
        }
    }

    UpdateScreenOffsets(wm);

    void **app_ptr = GetAppPtr();
    if (app_ptr && *app_ptr) {
        void *app = *app_ptr;
        void *board = zrh_app_board(app);
        if (board) {
            void **bvt = *(void ***)board;
            size_t slot_md = zrh_vt_mark_dirty();
            if (bvt && bvt[slot_md]) {
                typedef void (THISCALL *fMarkDirty)(void *this);
                ((fMarkDirty)bvt[slot_md])(board);
            }
        }
        typedef void (__cdecl *fZDISP_OnDrawScreen)(void *app);
        static fZDISP_OnDrawScreen s_fnDispOnDraw = NULL;
        static int s_disp_checked = 0;
        if (!s_disp_checked) {
            HMODULE hDisp = GetModuleHandleA("zumadisplay.dll");
            if (hDisp) {
                s_fnDispOnDraw = (fZDISP_OnDrawScreen)GetProcAddress(hDisp, "ZDISP_OnDrawScreen");
                s_disp_checked = 1;
            }
        }
        if (s_fnDispOnDraw) s_fnDispOnDraw(app);
    }

    static Saved sv[512];
    int n = 0, i;
    unsigned char r = 0;
    CollectAndPromotePopupDialogs(wm);
    n = Unclip(wm, sv, 512);
    zrh_ensure_zac_exports();
    g_zac_toast_anchor = NULL;
    g_zac_toast_drawn_frame = 0;
    if (s_fnZacHasToast && s_fnZacHasToast() && wm) {
        unsigned *sent = zrh_wm_list_head(wm), *nd;
        int guard = 0;
        int off_dirty = zrh_off_dirty();
        int off_vis   = zrh_off_visible();
        if (sent) {
            for (nd = (unsigned *)sent[0]; nd && nd != sent && guard < MAX_WM_WIDGETS; nd = (unsigned *)nd[0], guard++) {
                char *w = *(char **)(nd + 2);
                if (!w || !w[off_vis]) continue;
                w[off_dirty] = 1;
                g_zac_toast_anchor = w;
            }
        }
    }
    if (P && P->drawscreen) {
        if (zrh_is_steam()) {
            __asm__ volatile (
                "call *%2"
                : "=a"(r)
                : "D"(wm), "r"(P->drawscreen)
                : "ecx", "edx", "cc", "memory"
            );
        } else {
            r = ((fDrawScreen)P->drawscreen)(wm, 0);
        }
    }
    for (i = 0; i < n; i++) sv[i].w[sv[i].off] = sv[i].old;
    g_dlg_widget_count = 0;

    static int s_done_thumb_gen = 0;
    static int s_frame_count = 0;
    s_frame_count++;
    if (!s_done_thumb_gen && s_frame_count > 90) {
        s_done_thumb_gen = 1;
        if (!zrh_is_vc80() && GetFileAttributesA("gen_thumbs.flag") != INVALID_FILE_ATTRIBUTES) {
            DeleteFileA("gen_thumbs.flag");
            void **app_ptr = GetAppPtr();
            if (app_ptr && *app_ptr) {
                void *app = *app_ptr;
                LogF("[ZRES] gen_thumbs.flag detected: Triggering safe thumbnail generation with temporary Board...");
                void* pLevelMgr = zhu_app_level_mgr(app);
                if (pLevelMgr) {
                    char* pDescStart = *(char**)((char*)pLevelMgr + 0x2C);
                    char* pDescEnd   = *(char**)((char*)pLevelMgr + 0x30);
                    if (pDescStart && pDescEnd && pDescEnd > pDescStart) {
                        int totalLevels = (int)((pDescEnd - pDescStart) / 0x220);
                        LogF("[ZRES] LevelMgr has %d levels. Iterating to generate missing cached thumbnails...", totalLevels);
                        void *temp_board = malloc(0x400);
                        if (temp_board) {
                            memset(temp_board, 0, 0x400);
                            typedef void* (THISCALL *fBoardCtor)(void *board, void *app);
                            void *pBC = FindPattern("89 75 F0 E8 ?? ?? ?? ?? 33 DB C7 46 58 ?? ?? ?? ?? 89 5D FC C7 06");
                            if (pBC) ((fBoardCtor)((char *)pBC - 31))(temp_board, app);

                            typedef void (THISCALL *fCreateCachedThumb)(void *board);
                            void *pCT = FindPattern("8B 86 88 00 00 00 33 DB 3B C3 0F 85 ?? ?? ?? ?? 8B 86 FC 00 00 00 8D 48 64");
                            fCreateCachedThumb pfnCreateThumb = pCT ? (fCreateCachedThumb)((char *)pCT - 31) : NULL;

                            if (pfnCreateThumb) {
                                for (int i = 0; i < totalLevels; i++) {
                                    char *pDesc = pDescStart + i * 0x220;
                                    *(void **)((char *)temp_board + 0xfc) = pDesc;
                                    *(int *)((char *)temp_board + 0x88) = 0;
                                    pfnCreateThumb(temp_board);
                                }
                            }
                            LogF("[ZRES] All %d levels processed! Missing thumbnails generated successfully.", totalLevels);
                        }
                    }
                }
            }
        }
    }
    return r;
}

static unsigned char FC hk_drawscreen(void *wm, void *edx)
{
    (void)edx;
    return hk_drawscreen_impl(wm);
}

static unsigned char (* const s_fn_drawscreen_impl)(void *) = hk_drawscreen_impl;
__attribute__((naked)) static void hk_drawscreen_stm(void)
{
    __asm__ __volatile__ (
        "pushl %%edi\n\t"
        "call *%[fn]\n\t"
        "addl $4, %%esp\n\t"
        "ret\n\t"
        :
        : [fn] "m" (s_fn_drawscreen_impl)
    );
}

static int LoadTable(void)
{
    char *m = (char *)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER *d = (IMAGE_DOS_HEADER *)m;
    IMAGE_NT_HEADERS *n = (IMAGE_NT_HEADERS *)(m + d->e_lfanew);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(n);
    WORD i;
    for (i = 0; i < n->FileHeader.NumberOfSections; i++) {
        if (!memcmp(s[i].Name, ".zdata\0\0", 8) && s[i].Misc.VirtualSize >= 0x1850) {
            ZTable *cand = (ZTable *)(m + s[i].VirtualAddress + 0x1800);
            if (cand->magic == 0x53455A52) {
                P = cand;
                return 1;
            }
        }
    }
    /* Fallback for legacy .zres layout */
    for (i = 0; i < n->FileHeader.NumberOfSections; i++) {
        if (!memcmp(s[i].Name, ".zres\0\0\0", 8)) {
            P = (ZTable *)(m + s[i].VirtualAddress);
            if (P->magic != 0x53455A52) { P = 0; return 0; }
            return 1;
        }
    }
    return 0;
}

static void ResolveTargetFromPE(void) {
    if (P && P->target_w >= 480 && P->target_h >= 320) {
        s_target_w = (int)P->target_w;
        s_target_h = (int)P->target_h;
    }
    if (s_target_w != 640 || s_target_h != 480) {
        char gdir[MAX_PATH] = {0};
        zuma_get_game_dir(gdir, MAX_PATH);
        if (!zhu_has_customres_assets_in_dir(gdir)) {
            LogF("[ZRES] imagescustomres/ not present -> auto-fallback to native 640x480 (mod images/ only; PE target was %dx%d).",
                 s_target_w, s_target_h);
            s_target_w = 640;
            s_target_h = 480;
        }
    }
}

static void THISCALL hk_DrawHappyEnding(void *g, void *img, int x, int y)
{
    (void)x; (void)y;
    if (!g || !img) return;
    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;

    float sw = (float)W / 640.0f;
    float sh = (float)H / 480.0f;
    float scale = sw < sh ? sw : sh;
    int content_w = (int)(640.0f * scale + 0.5f);
    int content_h = (int)(480.0f * scale + 0.5f);
    int xo = (W - content_w) / 2;
    int yo = (H - content_h) / 2;

    FillBlack((unsigned char *)g, 0, 0, W, H);
    DrawOutscreenBorders(g, W, H, xo, yo, content_w, content_h);

    int img_w = zhu_img_width(img);
    int img_h = zhu_img_height(img);
    if (img_w <= 0 || img_h <= 0) return;

    if (g_pfnDrawImageStretch) {
        int dest[4] = { xo, yo, content_w, content_h };
        int src[4]  = { 0, 0, img_w, img_h };
        g_pfnDrawImageStretch(g, img, dest, src);
    } else if (g_pfnDrawImage) {
        g_pfnDrawImage(g, img, xo, yo);
    }
}

static int VerifyAndPatchDword(void *addr, DWORD expected_old, DWORD new_val, const char *name) {
    DWORD current = *(DWORD *)addr;
    if (current != expected_old) {
        LogF("[ZRES] VERIFY FAILED @ %p for %s: expected 0x%08X (%u), got 0x%08X (%u)", addr, name, expected_old, expected_old, current, current);
        return 0;
    }
    DWORD old_prot;
    VirtualProtect(addr, 4, PAGE_EXECUTE_READWRITE, &old_prot);
    *(DWORD *)addr = new_val;
    VirtualProtect(addr, 4, old_prot, &old_prot);
    LogF("[ZRES] Patched %s @ %p: %u -> %u", name, addr, expected_old, new_val);
    return 1;
}

static int VerifyAndPatchByte(void *addr, BYTE expected_old, BYTE new_val, const char *name) {
    BYTE current = *(BYTE *)addr;
    if (current != expected_old) {
        LogF("[ZRES] VERIFY FAILED @ %p for %s: expected 0x%02X (%u), got 0x%02X (%u)", addr, name, expected_old, expected_old, current, current);
        return 0;
    }
    DWORD old_prot;
    VirtualProtect(addr, 1, PAGE_EXECUTE_READWRITE, &old_prot);
    *(BYTE *)addr = new_val;
    VirtualProtect(addr, 1, old_prot, &old_prot);
    LogF("[ZRES] Patched %s @ %p: %u -> %u", name, addr, expected_old, new_val);
    return 1;
}

static int VerifyAndPatchBytes(void *addr, const unsigned char *expected, const unsigned char *replacement, size_t len, const char *name) {
    if (!addr) return 0;
    if (expected && memcmp(addr, expected, len) != 0) {
        LogF("[ZRES] VERIFY FAILED @ %p for %s (bytes mismatch)", addr, name);
        return 0;
    }
    DWORD old_prot;
    VirtualProtect(addr, len, PAGE_EXECUTE_READWRITE, &old_prot);
    memcpy(addr, replacement, len);
    VirtualProtect(addr, len, old_prot, &old_prot);
    LogF("[ZRES] Patched bytes for %s @ %p (len=%u)", name, addr, (unsigned)len);
    return 1;
}

static void *VerifyAndPatchCall(void *site, void *expected_target, void *new_target, const char *name) {
    if (!site) return NULL;
    BYTE op = *(BYTE *)site;
    if (op != 0xE8) {
        LogF("[ZRES] VERIFY FAILED @ %p for %s: opcode is 0x%02X (expected 0xE8)", site, name, op);
        return NULL;
    }
    DWORD rel = *(DWORD *)((char *)site + 1);
    void *current_tgt = (char *)site + 5 + (int)rel;
    if (expected_target && current_tgt != expected_target) {
        LogF("[ZRES] VERIFY FAILED @ %p for %s: target is %p (expected %p)", site, name, current_tgt, expected_target);
        return NULL;
    }
    if (!g_pfnDrawImage && strstr(name, "DrawImage")) {
        g_pfnDrawImage = (fDrawImage)current_tgt;
    }
    if (!g_pfnDrawString && strstr(name, "DrawString")) {
        g_pfnDrawString = (fDrawString)current_tgt;
    }
    DWORD old_prot;
    VirtualProtect((char *)site + 1, 4, PAGE_EXECUTE_READWRITE, &old_prot);
    *(DWORD *)((char *)site + 1) = (DWORD)((char *)new_target - ((char *)site + 5));
    VirtualProtect((char *)site + 1, 4, old_prot, &old_prot);
    LogF("[ZRES] Patched call %s @ %p -> %p (orig %p)", name, site, new_target, current_tgt);
    return current_tgt;
}

static void *g_pCodeCave = NULL;
static size_t g_codeCaveOffset = 0;

static void *AllocCodeCave(size_t size) {
    if (!g_pCodeCave) {
        g_pCodeCave = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        g_codeCaveOffset = 0;
    }
    if (!g_pCodeCave || g_codeCaveOffset + size > 4096) return NULL;
    void *ptr = (char *)g_pCodeCave + g_codeCaveOffset;
    g_codeCaveOffset += (size + 15) & ~15; /* 16-byte alignment */
    return ptr;
}

static int InstallCodeCave5(void *site, void *cave, const char *name) {
    DWORD old_prot;
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old_prot)) return 0;
    *(BYTE *)site = 0xE9;
    *(DWORD *)((char *)site + 1) = (DWORD)((char *)cave - ((char *)site + 5));
    VirtualProtect(site, 5, old_prot, &old_prot);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    LogF("[ZRES] Hooked %s (5-byte) @ %p -> cave %p", name, site, cave);
    return 1;
}

static int InstallCodeCave7(void *site, void *cave, const char *name) {
    DWORD old_prot;
    if (!VirtualProtect(site, 7, PAGE_EXECUTE_READWRITE, &old_prot)) return 0;
    *(BYTE *)site = 0xE9;
    *(DWORD *)((char *)site + 1) = (DWORD)((char *)cave - ((char *)site + 5));
    *(BYTE *)((char *)site + 5) = 0x90;
    *(BYTE *)((char *)site + 6) = 0x90;
    VirtualProtect(site, 7, old_prot, &old_prot);
    FlushInstructionCache(GetCurrentProcess(), site, 7);
    LogF("[ZRES] Hooked %s (7-byte) @ %p -> cave %p", name, site, cave);
    return 1;
}

static inline int ProjectLocalX(int xml_x, int ref_w, int ref_h, int run_w, int run_h) {
    if (ref_w <= 0 || ref_h <= 0) {
        float scale = ((float)run_w / 640.0f < (float)run_h / 480.0f) ? (float)run_w / 640.0f : (float)run_h / 480.0f;
        return (int)((float)xml_x * scale + (xml_x < 0 ? -0.5f : 0.5f));
    }
    float ref_scale = ((float)ref_w / 640.0f < (float)ref_h / 480.0f) ? (float)ref_w / 640.0f : (float)ref_h / 480.0f;
    float ref_xo    = ((float)ref_w - 640.0f * ref_scale) / 2.0f;
    float canon_x   = ((float)xml_x - ref_xo) / ref_scale;
    
    float run_scale = ((float)run_w / 640.0f < (float)run_h / 480.0f) ? (float)run_w / 640.0f : (float)run_h / 480.0f;
    return (int)(canon_x * run_scale + (canon_x < 0 ? -0.5f : 0.5f));
}

static inline int ProjectLocalY(int xml_y, int ref_w, int ref_h, int run_w, int run_h) {
    if (ref_w <= 0 || ref_h <= 0) {
        float scale = ((float)run_w / 640.0f < (float)run_h / 480.0f) ? (float)run_w / 640.0f : (float)run_h / 480.0f;
        return (int)((float)xml_y * scale + (xml_y < 0 ? -0.5f : 0.5f));
    }
    float ref_scale = ((float)ref_w / 640.0f < (float)ref_h / 480.0f) ? (float)ref_w / 640.0f : (float)ref_h / 480.0f;
    float ref_yo    = ((float)ref_h - 480.0f * ref_scale) / 2.0f;
    float canon_y   = ((float)xml_y - ref_yo) / ref_scale;
    
    float run_scale = ((float)run_w / 640.0f < (float)run_h / 480.0f) ? (float)run_w / 640.0f : (float)run_h / 480.0f;
    return (int)(canon_y * run_scale + (canon_y < 0 ? -0.5f : 0.5f));
}

static inline int ProjectScreenX(int xml_x, int ref_w, int ref_h, int run_w, int run_h) {
    if (ref_w <= 0 || ref_h <= 0) {
        float scale = ((float)run_w / 640.0f < (float)run_h / 480.0f) ? (float)run_w / 640.0f : (float)run_h / 480.0f;
        float xo = ((float)run_w - 640.0f * scale) / 2.0f;
        return (int)(xo + (float)xml_x * scale + (xml_x < 0 ? -0.5f : 0.5f));
    }
    float ref_scale = ((float)ref_w / 640.0f < (float)ref_h / 480.0f) ? (float)ref_w / 640.0f : (float)ref_h / 480.0f;
    float ref_xo    = ((float)ref_w - 640.0f * ref_scale) / 2.0f;
    float canon_x   = ((float)xml_x - ref_xo) / ref_scale;
    
    float run_scale = ((float)run_w / 640.0f < (float)run_h / 480.0f) ? (float)run_w / 640.0f : (float)run_h / 480.0f;
    float run_xo    = ((float)run_w - 640.0f * run_scale) / 2.0f;
    return (int)(run_xo + canon_x * run_scale + (canon_x < 0 ? -0.5f : 0.5f));
}

static inline int ProjectScreenY(int xml_y, int ref_w, int ref_h, int run_w, int run_h) {
    if (ref_w <= 0 || ref_h <= 0) {
        float scale = ((float)run_w / 640.0f < (float)run_h / 480.0f) ? (float)run_w / 640.0f : (float)run_h / 480.0f;
        float yo = ((float)run_h - 480.0f * scale) / 2.0f;
        return (int)(yo + (float)xml_y * scale + (xml_y < 0 ? -0.5f : 0.5f));
    }
    float ref_scale = ((float)ref_w / 640.0f < (float)ref_h / 480.0f) ? (float)ref_w / 640.0f : (float)ref_h / 480.0f;
    float ref_yo    = ((float)ref_h - 480.0f * ref_scale) / 2.0f;
    float canon_y   = ((float)xml_y - ref_yo) / ref_scale;
    
    float run_scale = ((float)run_w / 640.0f < (float)run_h / 480.0f) ? (float)run_w / 640.0f : (float)run_h / 480.0f;
    float run_yo    = ((float)run_h - 480.0f * run_scale) / 2.0f;
    return (int)(run_yo + canon_y * run_scale + (canon_y < 0 ? -0.5f : 0.5f));
}

static inline int SDIM_VAL(int v) {
    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;
    float sw = (float)W / 640.0f;
    float sh = (float)H / 480.0f;
    float scale = sw < sh ? sw : sh;
    return (int)((float)v * scale + 0.5f);
}

static inline int SX_VAL(int v) { return SDIM_VAL(v); }
static inline int SY_VAL(int v) { return SDIM_VAL(v); }
static inline int PARENT_LOCAL_X(int v) { return SDIM_VAL(v); }
static inline int PARENT_LOCAL_Y(int v) { return SDIM_VAL(v); }

/* Identical to 4:3 scaling behavior: Pure scaled coordinates without manual +xo/+yo */
/* ========================================================================= */
/* UNIVERSAL 1:1 PIXEL COORDINATE PROJECTION ARCHITECTURE                    */
/* ========================================================================= */
/* 
 * Mathematical Specification:
 * - If xml_val == ZRH_COORD_AUTO (omitted or blank in layout.xml):
 *   Naturally inherits dynamically from Zuma.exe engine defaults and scales adaptively:
 *   FinalCoord = SDIM_VAL(default_val) = (int)((float)default_val * scale + 0.5f)
 * - If xml_val != ZRH_COORD_AUTO (explicitly specified in layout.xml):
 *   FinalCoord = xml_val (exact 1:1 screen pixel coordinates without multiplier distortion)
 */
static inline int ProjectCoord1to1X(int xml_val, int default_val) {
    if (xml_val == ZRH_COORD_AUTO) {
        return SDIM_VAL(default_val);
    }
    return xml_val;
}

static inline int ProjectCoord1to1Y(int xml_val, int default_val) {
    if (xml_val == ZRH_COORD_AUTO) {
        return SDIM_VAL(default_val);
    }
    return xml_val;
}

static inline int ProjectCoord1to1Dim(int xml_val, int default_val) {
    if (xml_val == ZRH_COORD_AUTO) {
        return SDIM_VAL(default_val);
    }
    return xml_val;
}

/* Dedicated Element 1:1 Coordinate Helpers */
/* Dynamic Engine Defaults Extracted at Runtime from Zuma.exe Memory */
struct EngineDefaults {
    int initialized;
    /* Adventure Background & Temples */
    int adv_back_x, adv_back_y;
    int adv_temple1_x, adv_temple1_y;
    int adv_temple2_x, adv_temple2_y;
    int adv_temple2v_x, adv_temple2v_y;
    int adv_temple3_x, adv_temple3_y;
    int adv_temple3v_x, adv_temple3v_y;
    int adv_temple4_x, adv_temple4_y;
    int adv_temple5_x, adv_temple5_y;
    int adv_middle_x, adv_middle_y;
    /* Adventure Doors (0..12) */
    struct { int x1, y1, x2, y2; } adv_doors[13];
    /* Gauntlet Doors (0..3) */
    struct { int x, y; } gaunt_doors[4];
    /* Adventure Buttons */
    int adv_btn_mainmenu_x, adv_btn_mainmenu_y;
    int adv_btn_play_x, adv_btn_play_y;
    /* Adventure Labels & Typography */
    int adv_hs_title_x, adv_hs_title_y;
    int adv_bottom_box_x, adv_bottom_box_y;
    int adv_stage_num_x, adv_stage_num_y;
    int adv_stage_center_x, adv_stage_text_y;
    int adv_subtitle_center_x, adv_subtitle_y;
    int adv_hs_scores_x, adv_hs_date_x, adv_hs_names_x;
    int adv_hs_base_y, adv_hs_spacing;
    int adv_infobox_x, adv_infobox_y, adv_infobox_w, adv_infobox_h, adv_infobox_line_spacing;
    /* Gauntlet Buttons */
    int gaunt_btn_back_x, gaunt_btn_back_y;
    int gaunt_btn_play_x, gaunt_btn_play_y;
    int gaunt_btn_next_x, gaunt_btn_next_y;
    int gaunt_btn_mainmenu_x, gaunt_btn_mainmenu_y;
    int gaunt_btn_survival_x, gaunt_btn_survival_y;
    int gaunt_btn_practice_x, gaunt_btn_practice_y;
    /* Gauntlet Labels & Controls */
    int gaunt_title_x, gaunt_title_y;
    int gaunt_door_frame_x, gaunt_door_frame_y, gaunt_door_frame_w, gaunt_door_frame_h;
    int gaunt_hs_title_x, gaunt_hs_title_y;
    int gaunt_door_name_x, gaunt_door_name_y, gaunt_door_name_w, gaunt_door_name_h;
    int gaunt_practice_text_x, gaunt_practice_text_y, gaunt_practice_text_w, gaunt_practice_text_h;
    int gaunt_custom_map_tag_x, gaunt_custom_map_tag_y;
    int gaunt_gem_x, gaunt_gem_y;
    int gaunt_gem_sh_dx, gaunt_gem_sh_dy;
    int gaunt_hs_scores_x, gaunt_hs_names_x;
    int gaunt_hs_base_y, gaunt_hs_spacing;
    int gaunt_hs_clip_w;
    int gaunt_infobox_x, gaunt_infobox_y, gaunt_infobox_w, gaunt_infobox_h, gaunt_infobox_line_spacing;
    /* MainMenu */
    int mm_btn1_x, mm_btn1_y, mm_btn2_x, mm_btn2_y, mm_btn3_x, mm_btn3_y;
    int mm_btn4_x, mm_btn4_y, mm_btn5_x, mm_btn5_y;
    int mm_welcome_y, mm_user_switch_y;
    int mm_eyes_x, mm_eyes_y, mm_hat_x, mm_hat_y;
    int mm_sun_x, mm_sun_y, mm_sun_face_x, mm_sun_face_y;
    int mm_eye_ray1_x, mm_eye_ray1_y, mm_eye_ray2_x, mm_eye_ray2_y;
    int mm_eye_idle1_x, mm_eye_idle1_y, mm_eye_idle2_x, mm_eye_idle2_y;
    /* MoreGames */
    int mg_t0_x, mg_t0_y, mg_t0_w, mg_t0_h;
    int mg_t1_x, mg_t1_y, mg_t1_w, mg_t1_h;
    int mg_t2_x, mg_t2_y, mg_t2_w, mg_t2_h;
    int mg_t3_x, mg_t3_y, mg_t3_w, mg_t3_h;
    int mg_btn_back_x, mg_btn_back_y;
    /* LoadingScreen */
    int load_bar_x, load_bar_y, load_click_play_y;
};
static struct EngineDefaults g_eng;

/* Adventure Background & Temples */
static inline int AdvBackX(void)     { return ProjectCoord1to1X(g_layout.adv_back_x, g_eng.adv_back_x); }
static inline int AdvBackY(void)     { return ProjectCoord1to1Y(g_layout.adv_back_y, g_eng.adv_back_y); }
static inline int AdvTemple1X(void)  { return ProjectCoord1to1X(g_layout.adv_temple1_x, g_eng.adv_temple1_x); }
static inline int AdvTemple1Y(void)  { return ProjectCoord1to1Y(g_layout.adv_temple1_y, g_eng.adv_temple1_y); }
static inline int AdvTemple2X(void)  { return ProjectCoord1to1X(g_layout.adv_temple2_x, g_eng.adv_temple2_x); }
static inline int AdvTemple2Y(void)  { return ProjectCoord1to1Y(g_layout.adv_temple2_y, g_eng.adv_temple2_y); }
static inline int AdvTemple2VX(void) { return ProjectCoord1to1X(g_layout.adv_temple2v_x, g_eng.adv_temple2v_x); }
static inline int AdvTemple2VY(void) { return ProjectCoord1to1Y(g_layout.adv_temple2v_y, g_eng.adv_temple2v_y); }
static inline int AdvTemple3X(void)  { return ProjectCoord1to1X(g_layout.adv_temple3_x, g_eng.adv_temple3_x); }
static inline int AdvTemple3Y(void)  { return ProjectCoord1to1Y(g_layout.adv_temple3_y, g_eng.adv_temple3_y); }
static inline int AdvTemple3VX(void) { return ProjectCoord1to1X(g_layout.adv_temple3v_x, g_eng.adv_temple3v_x); }
static inline int AdvTemple3VY(void) { return ProjectCoord1to1Y(g_layout.adv_temple3v_y, g_eng.adv_temple3v_y); }
static inline int AdvTemple4X(void)  { return ProjectCoord1to1X(g_layout.adv_temple4_x, g_eng.adv_temple4_x); }
static inline int AdvTemple4Y(void)  { return ProjectCoord1to1Y(g_layout.adv_temple4_y, g_eng.adv_temple4_y); }
static inline int AdvTemple5X(void)  { return ProjectCoord1to1X(g_layout.adv_temple5_x, g_eng.adv_temple5_x); }
static inline int AdvTemple5Y(void)  { return ProjectCoord1to1Y(g_layout.adv_temple5_y, g_eng.adv_temple5_y); }
static inline int AdvMiddleX(void)   { return ProjectCoord1to1X(g_layout.adv_middle_x, g_eng.adv_middle_x); }
static inline int AdvMiddleY(void)   { return ProjectCoord1to1Y(g_layout.adv_middle_y, g_eng.adv_middle_y); }

/* Adventure Buttons */
static inline int AdvBtnMainMenuX(void) { return ProjectCoord1to1X(g_layout.adv_btn_mainmenu_x, g_eng.adv_btn_mainmenu_x); }
static inline int AdvBtnMainMenuY(void) { return ProjectCoord1to1Y(g_layout.adv_btn_mainmenu_y, g_eng.adv_btn_mainmenu_y); }
static inline int AdvBtnPlayX(void)     { return ProjectCoord1to1X(g_layout.adv_btn_play_x, g_eng.adv_btn_play_x); }
static inline int AdvBtnPlayY(void)     { return ProjectCoord1to1Y(g_layout.adv_btn_play_y, g_eng.adv_btn_play_y); }

/* Adventure Labels & Typography */
static inline int AdvHsTitleX(void)         { return ProjectCoord1to1X(g_layout.adv_hs_title_x, g_eng.adv_hs_title_x); }
static inline int AdvHsTitleY(void)         { return ProjectCoord1to1Y(g_layout.adv_hs_title_y, g_eng.adv_hs_title_y); }
static inline int AdvBottomBoxX(void)       { return ProjectCoord1to1X(g_layout.adv_bottom_box_x, g_eng.adv_bottom_box_x); }
static inline int AdvBottomBoxY(void)       { return ProjectCoord1to1Y(g_layout.adv_bottom_box_y, g_eng.adv_bottom_box_y); }
static inline int AdvStageNumX(void)        { return ProjectCoord1to1X(g_layout.adv_stage_num_x, g_eng.adv_stage_num_x); }
static inline int AdvStageNumY(void)        { return ProjectCoord1to1Y(g_layout.adv_stage_num_y, g_eng.adv_stage_num_y); }
static inline int AdvStageTextCenterX(void) { return ProjectCoord1to1X(g_layout.adv_stage_center_x, g_eng.adv_stage_center_x); }
static inline int AdvStageTextY(void)       { return ProjectCoord1to1Y(g_layout.adv_stage_text_y, g_eng.adv_stage_text_y); }
static inline int AdvSubtitleCenterX(void)  { return ProjectCoord1to1X(g_layout.adv_subtitle_center_x, g_eng.adv_subtitle_center_x); }
static inline int AdvSubtitleY(void)        { return ProjectCoord1to1Y(g_layout.adv_subtitle_y, g_eng.adv_subtitle_y); }
static inline int AdvHsScoresX(void)        { return ProjectCoord1to1X(g_layout.adv_hs_scores_x, g_eng.adv_hs_scores_x); }
static inline int AdvHsDateX(void)          { return ProjectCoord1to1X(g_layout.adv_hs_date_x, g_eng.adv_hs_date_x); }
static inline int AdvHsNamesX(void)         { return ProjectCoord1to1X(g_layout.adv_hs_names_x, g_eng.adv_hs_names_x); }
static inline int AdvHsBaseY(void)          { return ProjectCoord1to1Y(g_layout.adv_hs_base_y, g_eng.adv_hs_base_y); }
static inline int AdvHsSpacing(void)        { return ProjectCoord1to1Dim(g_layout.adv_hs_spacing, g_eng.adv_hs_spacing); }
static inline int AdvInfoBoxX(void)         { return ProjectCoord1to1X(g_layout.adv_infobox_x, g_eng.adv_infobox_x); }
static inline int AdvInfoBoxY(void)         { return ProjectCoord1to1Y(g_layout.adv_infobox_y, g_eng.adv_infobox_y); }
static inline int AdvInfoBoxW(void)         { return ProjectCoord1to1Dim(g_layout.adv_infobox_w, g_eng.adv_infobox_w); }
static inline int AdvInfoBoxH(void)         { return ProjectCoord1to1Dim(g_layout.adv_infobox_h, g_eng.adv_infobox_h); }
static inline int AdvInfoBoxLineSpacing(void) { return ProjectCoord1to1Dim(g_layout.adv_infobox_line_spacing, g_eng.adv_infobox_line_spacing); }

/* Gauntlet Buttons */
static inline int GauntBtnBackX(void)     { return ProjectCoord1to1X(g_layout.gaunt_btn_back_x, g_eng.gaunt_btn_back_x); }
static inline int GauntBtnBackY(void)     { return ProjectCoord1to1Y(g_layout.gaunt_btn_back_y, g_eng.gaunt_btn_back_y); }
static inline int GauntBtnPlayX(void)     { return ProjectCoord1to1X(g_layout.gaunt_btn_play_x, g_eng.gaunt_btn_play_x); }
static inline int GauntBtnPlayY(void)     { return ProjectCoord1to1Y(g_layout.gaunt_btn_play_y, g_eng.gaunt_btn_play_y); }
static inline int GauntBtnNextX(void)     { return ProjectCoord1to1X(g_layout.gaunt_btn_next_x, g_eng.gaunt_btn_next_x); }
static inline int GauntBtnNextY(void)     { return ProjectCoord1to1Y(g_layout.gaunt_btn_next_y, g_eng.gaunt_btn_next_y); }
static inline int GauntBtnMainMenuX(void) { return ProjectCoord1to1X(g_layout.gaunt_btn_mainmenu_x, g_eng.gaunt_btn_mainmenu_x); }
static inline int GauntBtnMainMenuY(void) { return ProjectCoord1to1Y(g_layout.gaunt_btn_mainmenu_y, g_eng.gaunt_btn_mainmenu_y); }
static inline int GauntBtnSurvivalX(void) { return ProjectCoord1to1X(g_layout.gaunt_btn_survival_x, g_eng.gaunt_btn_survival_x); }
static inline int GauntBtnSurvivalY(void) { return ProjectCoord1to1Y(g_layout.gaunt_btn_survival_y, g_eng.gaunt_btn_survival_y); }
static inline int GauntBtnPracticeX(void) { return ProjectCoord1to1X(g_layout.gaunt_btn_practice_x, g_eng.gaunt_btn_practice_x); }
static inline int GauntBtnPracticeY(void) { return ProjectCoord1to1Y(g_layout.gaunt_btn_practice_y, g_eng.gaunt_btn_practice_y); }

/* Gauntlet Labels & Controls */
static inline int GauntTitleX(void)       { return ProjectCoord1to1X(g_layout.gaunt_title_x, g_eng.gaunt_title_x); }
static inline int GauntTitleY(void)       { return ProjectCoord1to1Y(g_layout.gaunt_title_y, g_eng.gaunt_title_y); }
static inline int GauntDoorFrameX(void)   { return ProjectCoord1to1X(g_layout.gaunt_door_frame_x, g_eng.gaunt_door_frame_x); }
static inline int GauntDoorFrameY(void)   { return ProjectCoord1to1Y(g_layout.gaunt_door_frame_y, g_eng.gaunt_door_frame_y); }
static inline int GauntDoorFrameW(void)   { return ProjectCoord1to1Dim(g_layout.gaunt_door_frame_w, g_eng.gaunt_door_frame_w); }
static inline int GauntDoorFrameH(void)   { return ProjectCoord1to1Dim(g_layout.gaunt_door_frame_h, g_eng.gaunt_door_frame_h); }
static inline int GauntHsTitleX(void)     { return ProjectCoord1to1X(g_layout.gaunt_hs_title_x, g_eng.gaunt_hs_title_x); }
static inline int GauntHsTitleY(void)     { return ProjectCoord1to1Y(g_layout.gaunt_hs_title_y, g_eng.gaunt_hs_title_y); }
static inline int GauntDoorNameX(void)    { return ProjectCoord1to1X(g_layout.gaunt_door_name_x, g_eng.gaunt_door_name_x); }
static inline int GauntDoorNameY(void)    { return ProjectCoord1to1Y(g_layout.gaunt_door_name_y, g_eng.gaunt_door_name_y); }
static inline int GauntPracticeTextX(void){ return ProjectCoord1to1X(g_layout.gaunt_practice_text_x, g_eng.gaunt_practice_text_x); }
static inline int GauntPracticeTextY(void){ return ProjectCoord1to1Y(g_layout.gaunt_practice_text_y, g_eng.gaunt_practice_text_y); }
static inline int GauntPracticeTextW(void){ return ProjectCoord1to1Dim(g_layout.gaunt_practice_text_w, g_eng.gaunt_practice_text_w); }
static inline int GauntCustomMapTagX(void){ return ProjectCoord1to1X(g_layout.gaunt_custom_map_x, g_eng.gaunt_custom_map_tag_x); }
static inline int GauntCustomMapTagY(void){ return ProjectCoord1to1Y(g_layout.gaunt_custom_map_y, g_eng.gaunt_custom_map_tag_y); }
static inline int GauntGemX(void)         { return ProjectCoord1to1X(g_layout.gaunt_gem_x, g_eng.gaunt_gem_x); }
static inline int GauntGemY(void)         { return ProjectCoord1to1Y(g_layout.gaunt_gem_y, g_eng.gaunt_gem_y); }
static inline int GauntHsScoresX(void)    { return ProjectCoord1to1X(g_layout.gaunt_hs_scores_x, g_eng.gaunt_hs_scores_x); }
static inline int GauntHsNamesX(void)     { return ProjectCoord1to1X(g_layout.gaunt_hs_names_x, g_eng.gaunt_hs_names_x); }
static inline int GauntHsBaseY(void)      { return ProjectCoord1to1Y(g_layout.gaunt_hs_base_y, g_eng.gaunt_hs_base_y); }
static inline int GauntHsSpacing(void)    { return ProjectCoord1to1Dim(g_layout.gaunt_hs_spacing, g_eng.gaunt_hs_spacing); }
static inline int GauntHsClipW(void)      { return ProjectCoord1to1Dim(g_layout.gaunt_hs_clip_w, g_eng.gaunt_hs_clip_w); }
static inline int GauntInfoBoxX(void)     { return ProjectCoord1to1X(g_layout.gaunt_infobox_x, g_eng.gaunt_infobox_x); }
static inline int GauntInfoBoxY(void)     { return ProjectCoord1to1Y(g_layout.gaunt_infobox_y, g_eng.gaunt_infobox_y); }
static inline int GauntInfoBoxW(void)     { return ProjectCoord1to1Dim(g_layout.gaunt_infobox_w, g_eng.gaunt_infobox_w); }
static inline int GauntInfoBoxH(void)     { return ProjectCoord1to1Dim(g_layout.gaunt_infobox_h, g_eng.gaunt_infobox_h); }
static inline int GauntInfoBoxLineSpacing(void) { return ProjectCoord1to1Dim(g_layout.gaunt_infobox_line_spacing, g_eng.gaunt_infobox_line_spacing); }

/* MainMenu */
static inline int MainMenuSpaceX(int xml_x, int eng_x) {
    if (xml_x == ZRH_COORD_AUTO) return SDIM_VAL(eng_x);
    if (g_layout.mm_space_w > 0 && g_layout.mm_space_h > 0) {
        int W = g_W > 0 ? g_W : TARGET_W;
        int H = g_H > 0 ? g_H : TARGET_H;
        int xo = 0, yo = 0, cw = W, ch = H;
        Offsets(W, H, &xo, &yo, &cw, &ch);
        float sx = (float)W / (float)g_layout.mm_space_w;
        int screen_x = (int)((float)xml_x * sx + (xml_x < 0 ? -0.5f : 0.5f));
        return screen_x - xo;
    }
    return xml_x;
}
static inline int MainMenuSpaceY(int xml_y, int eng_y) {
    if (xml_y == ZRH_COORD_AUTO) return SDIM_VAL(eng_y);
    if (g_layout.mm_space_w > 0 && g_layout.mm_space_h > 0) {
        int W = g_W > 0 ? g_W : TARGET_W;
        int H = g_H > 0 ? g_H : TARGET_H;
        int xo = 0, yo = 0, cw = W, ch = H;
        Offsets(W, H, &xo, &yo, &cw, &ch);
        float sy = (float)H / (float)g_layout.mm_space_h;
        int screen_y = (int)((float)xml_y * sy + (xml_y < 0 ? -0.5f : 0.5f));
        return screen_y - yo;
    }
    return xml_y;
}
static inline int MainMenuBtn1X(void)     { return MainMenuSpaceX(g_layout.mm_btn1_x, g_eng.mm_btn1_x); }
static inline int MainMenuBtn1Y(void)     { return MainMenuSpaceY(g_layout.mm_btn1_y, g_eng.mm_btn1_y); }
static inline int MainMenuBtn2X(void)     { return MainMenuSpaceX(g_layout.mm_btn2_x, g_eng.mm_btn2_x); }
static inline int MainMenuBtn2Y(void)     { return MainMenuSpaceY(g_layout.mm_btn2_y, g_eng.mm_btn2_y); }
static inline int MainMenuBtn3X(void)     { return MainMenuSpaceX(g_layout.mm_btn3_x, g_eng.mm_btn3_x); }
static inline int MainMenuBtn3Y(void)     { return MainMenuSpaceY(g_layout.mm_btn3_y, g_eng.mm_btn3_y); }
static inline int MainMenuBtn4X(void)     { return MainMenuSpaceX(g_layout.mm_btn4_x, g_eng.mm_btn4_x); }
static inline int MainMenuBtn4Y(void)     { return MainMenuSpaceY(g_layout.mm_btn4_y, g_eng.mm_btn4_y); }
static inline int MainMenuBtn5X(void)     { return MainMenuSpaceX(g_layout.mm_btn5_x, g_eng.mm_btn5_x); }
static inline int MainMenuBtn5Y(void)     { return MainMenuSpaceY(g_layout.mm_btn5_y, g_eng.mm_btn5_y); }
static inline int MainMenuWelcomeY(void)  { return ProjectCoord1to1Y(g_layout.mm_welcome_y, g_eng.mm_welcome_y); }
static inline int MainMenuUserSwitchY(void) { return ProjectCoord1to1Y(g_layout.mm_user_switch_y, g_eng.mm_user_switch_y); }
static inline int MainMenuEyesX(void)     { return ProjectCoord1to1X(g_layout.mm_eyes_x, g_eng.mm_eyes_x); }
static inline int MainMenuEyesY(void)     { return ProjectCoord1to1Y(g_layout.mm_eyes_y, g_eng.mm_eyes_y); }
static inline int MainMenuHatX(void)      { return ProjectCoord1to1X(g_layout.mm_hat_x, g_eng.mm_hat_x); }
static inline int MainMenuHatY(void)      { return ProjectCoord1to1Y(g_layout.mm_hat_y, g_eng.mm_hat_y); }
static inline int MainMenuSunX(void)      { return ProjectCoord1to1X(g_layout.mm_sun_x, g_eng.mm_sun_x); }
static inline int MainMenuSunY(void)      { return ProjectCoord1to1Y(g_layout.mm_sun_y, g_eng.mm_sun_y); }
static inline int MainMenuMMSunX(void)    { return ProjectCoord1to1X(g_layout.mm_sun_face_x, g_eng.mm_sun_face_x); }
static inline int MainMenuMMSunY(void)    { return ProjectCoord1to1Y(g_layout.mm_sun_face_y, g_eng.mm_sun_face_y); }
static inline int MainMenuEyeRay1X(void)  { return ProjectCoord1to1X(g_layout.mm_eye_ray1_x, g_eng.mm_eye_ray1_x); }
static inline int MainMenuEyeRay1Y(void)  { return ProjectCoord1to1Y(g_layout.mm_eye_ray1_y, g_eng.mm_eye_ray1_y); }
static inline int MainMenuEyeRay2X(void)  { return ProjectCoord1to1X(g_layout.mm_eye_ray2_x, g_eng.mm_eye_ray2_x); }
static inline int MainMenuEyeRay2Y(void)  { return ProjectCoord1to1Y(g_layout.mm_eye_ray2_y, g_eng.mm_eye_ray2_y); }
static inline int MainMenuEyeIdle1X(void) { return ProjectCoord1to1X(g_layout.mm_eye_idle1_x, g_eng.mm_eye_idle1_x); }
static inline int MainMenuEyeIdle1Y(void) { return ProjectCoord1to1Y(g_layout.mm_eye_idle1_y, g_eng.mm_eye_idle1_y); }
static inline int MainMenuEyeIdle2X(void) { return ProjectCoord1to1X(g_layout.mm_eye_idle2_x, g_eng.mm_eye_idle2_x); }
static inline int MainMenuEyeIdle2Y(void) { return ProjectCoord1to1Y(g_layout.mm_eye_idle2_y, g_eng.mm_eye_idle2_y); }

/* MoreGames */
static inline int MoreGamesThumb0X(void)  { return ProjectCoord1to1X(g_layout.mg_t0_x, g_eng.mg_t0_x); }
static inline int MoreGamesThumb0Y(void)  { return ProjectCoord1to1Y(g_layout.mg_t0_y, g_eng.mg_t0_y); }
static inline int MoreGamesThumb0W(void)  { return ProjectCoord1to1Dim(g_layout.mg_t0_w, g_eng.mg_t0_w); }
static inline int MoreGamesThumb0H(void)  { return ProjectCoord1to1Dim(g_layout.mg_t0_h, g_eng.mg_t0_h); }
static inline int MoreGamesThumb1X(void)  { return ProjectCoord1to1X(g_layout.mg_t1_x, g_eng.mg_t1_x); }
static inline int MoreGamesThumb1Y(void)  { return ProjectCoord1to1Y(g_layout.mg_t1_y, g_eng.mg_t1_y); }
static inline int MoreGamesThumb1W(void)  { return ProjectCoord1to1Dim(g_layout.mg_t1_w, g_eng.mg_t1_w); }
static inline int MoreGamesThumb1H(void)  { return ProjectCoord1to1Dim(g_layout.mg_t1_h, g_eng.mg_t1_h); }
static inline int MoreGamesThumb2X(void)  { return ProjectCoord1to1X(g_layout.mg_t2_x, g_eng.mg_t2_x); }
static inline int MoreGamesThumb2Y(void)  { return ProjectCoord1to1Y(g_layout.mg_t2_y, g_eng.mg_t2_y); }
static inline int MoreGamesThumb2W(void)  { return ProjectCoord1to1Dim(g_layout.mg_t2_w, g_eng.mg_t2_w); }
static inline int MoreGamesThumb2H(void)  { return ProjectCoord1to1Dim(g_layout.mg_t2_h, g_eng.mg_t2_h); }
static inline int MoreGamesThumb3X(void)  { return ProjectCoord1to1X(g_layout.mg_t3_x, g_eng.mg_t3_x); }
static inline int MoreGamesThumb3Y(void)  { return ProjectCoord1to1Y(g_layout.mg_t3_y, g_eng.mg_t3_y); }
static inline int MoreGamesThumb3W(void)  { return ProjectCoord1to1Dim(g_layout.mg_t3_w, g_eng.mg_t3_w); }
static inline int MoreGamesThumb3H(void)  { return ProjectCoord1to1Dim(g_layout.mg_t3_h, g_eng.mg_t3_h); }
static inline int MoreGamesBtnBackX(void) { return ProjectCoord1to1X(g_layout.mg_btn_back_x, g_eng.mg_btn_back_x); }
static inline int MoreGamesBtnBackY(void) { return ProjectCoord1to1Y(g_layout.mg_btn_back_y, g_eng.mg_btn_back_y); }

/* LoadingScreen */
static inline int LoadingBarX(void)       { return ProjectCoord1to1X(g_layout.load_bar_x, g_eng.load_bar_x); }
static inline int LoadingBarY(void)       { return ProjectCoord1to1Y(g_layout.load_bar_y, g_eng.load_bar_y); }
static inline int LoadingClickPlayY(void) { return ProjectCoord1to1Y(g_layout.load_click_play_y, g_eng.load_click_play_y); }
/* Generic Fallback Wrappers (Smart 1:1 Routing) */
static inline int AdvTemplesX(int v) {
    if (v == g_eng.adv_temple1_x  || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple1_x))  return AdvTemple1X();
    if (v == g_eng.adv_temple2_x  || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple2_x))  return AdvTemple2X();
    if (v == g_eng.adv_temple2v_x || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple2v_x)) return AdvTemple2VX();
    if (v == g_eng.adv_temple3_x  || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple3_x))  return AdvTemple3X();
    if (v == g_eng.adv_temple3v_x || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple3v_x)) return AdvTemple3VX();
    if (v == g_eng.adv_temple4_x  || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple4_x))  return AdvTemple4X();
    if (v == g_eng.adv_temple5_x  || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple5_x))  return AdvTemple5X();
    if (v == g_eng.adv_middle_x   || (v != ZRH_COORD_AUTO && v == g_layout.adv_middle_x))   return AdvMiddleX();
    if (v == g_eng.adv_back_x     || (v != ZRH_COORD_AUTO && v == g_layout.adv_back_x))     return AdvBackX();
    return ProjectCoord1to1X(v, v);
}
static inline int AdvTemplesY(int v) {
    if (v == g_eng.adv_temple1_y  || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple1_y))  return AdvTemple1Y();
    if (v == g_eng.adv_temple2_y  || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple2_y))  return AdvTemple2Y();
    if (v == g_eng.adv_temple2v_y || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple2v_y)) return AdvTemple2VY();
    if (v == g_eng.adv_temple3_y  || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple3_y))  return AdvTemple3Y();
    if (v == g_eng.adv_temple3v_y || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple3v_y)) return AdvTemple3VY();
    if (v == g_eng.adv_temple4_y  || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple4_y))  return AdvTemple4Y();
    if (v == g_eng.adv_temple5_y  || (v != ZRH_COORD_AUTO && v == g_layout.adv_temple5_y))  return AdvTemple5Y();
    if (v == g_eng.adv_middle_y   || (v != ZRH_COORD_AUTO && v == g_layout.adv_middle_y))   return AdvMiddleY();
    if (v == g_eng.adv_back_y     || (v != ZRH_COORD_AUTO && v == g_layout.adv_back_y))     return AdvBackY();
    return ProjectCoord1to1Y(v, v);
}
static inline int AdvDoorsX(int v) { return ProjectCoord1to1X(v, v); }
static inline int AdvDoorsY(int v) { return ProjectCoord1to1Y(v, v); }
static inline int AdvButtonsX(int v) {
    if (v == g_eng.adv_btn_mainmenu_x || (v != ZRH_COORD_AUTO && v == g_layout.adv_btn_mainmenu_x)) return AdvBtnMainMenuX();
    if (v == g_eng.adv_btn_play_x     || (v != ZRH_COORD_AUTO && v == g_layout.adv_btn_play_x))     return AdvBtnPlayX();
    return ProjectCoord1to1X(v, v);
}
static inline int AdvButtonsY(int v) {
    if (v == g_eng.adv_btn_mainmenu_y || (v != ZRH_COORD_AUTO && v == g_layout.adv_btn_mainmenu_y)) return AdvBtnMainMenuY();
    if (v == g_eng.adv_btn_play_y     || (v != ZRH_COORD_AUTO && v == g_layout.adv_btn_play_y))     return AdvBtnPlayY();
    return ProjectCoord1to1Y(v, v);
}
static inline int AdvLabelsX(int v) {
    if (v != ZRH_COORD_AUTO) {
        if (v == g_layout.adv_hs_title_x) return AdvHsTitleX();
        if (v == g_layout.adv_bottom_box_x) return AdvBottomBoxX();
        if (v == g_layout.adv_stage_num_x) return AdvStageNumX();
        if (v == g_layout.adv_stage_center_x) return AdvStageTextCenterX();
        if (v == g_layout.adv_subtitle_center_x) return AdvSubtitleCenterX();
        if (v == g_layout.adv_hs_scores_x) return AdvHsScoresX();
        if (v == g_layout.adv_hs_date_x) return AdvHsDateX();
        if (v == g_layout.adv_hs_names_x) return AdvHsNamesX();
        if (v == g_layout.adv_infobox_x) return AdvInfoBoxX();
    }
    return ProjectCoord1to1X(v, v);
}
static inline int AdvLabelsY(int v) {
    if (v != ZRH_COORD_AUTO) {
        if (v == g_layout.adv_hs_title_y) return AdvHsTitleY();
        if (v == g_layout.adv_bottom_box_y) return AdvBottomBoxY();
        if (v == g_layout.adv_stage_num_y) return AdvStageNumY();
        if (v == g_layout.adv_stage_text_y) return AdvStageTextY();
        if (v == g_layout.adv_subtitle_y) return AdvSubtitleY();
        if (v == g_layout.adv_hs_base_y) return AdvHsBaseY();
        if (v == g_layout.adv_infobox_y) return AdvInfoBoxY();
    }
    return ProjectCoord1to1Y(v, v);
}
static inline int AdvLabelsDim(int v) {
    if (v != ZRH_COORD_AUTO) {
        if (v == g_layout.adv_infobox_w) return AdvInfoBoxW();
        if (v == g_layout.adv_infobox_h) return AdvInfoBoxH();
        if (v == g_layout.adv_infobox_line_spacing) return AdvInfoBoxLineSpacing();
        if (v == g_layout.adv_hs_spacing) return AdvHsSpacing();
    }
    return ProjectCoord1to1Dim(v, v);
}
static inline int GauntDoorsX(int v) { return ProjectCoord1to1X(v, v); }
static inline int GauntDoorsY(int v) { return ProjectCoord1to1Y(v, v); }
static inline int GauntButtonsX(int v) {
    if (v != ZRH_COORD_AUTO) {
        if (v == g_layout.gaunt_btn_back_x) return GauntBtnBackX();
        if (v == g_layout.gaunt_btn_play_x) return GauntBtnPlayX();
        if (v == g_layout.gaunt_btn_next_x) return GauntBtnNextX();
        if (v == g_layout.gaunt_btn_mainmenu_x) return GauntBtnMainMenuX();
        if (v == g_layout.gaunt_btn_survival_x) return GauntBtnSurvivalX();
        if (v == g_layout.gaunt_btn_practice_x) return GauntBtnPracticeX();
    }
    return ProjectCoord1to1X(v, v);
}
static inline int GauntButtonsY(int v) {
    if (v != ZRH_COORD_AUTO) {
        if (v == g_layout.gaunt_btn_back_y) return GauntBtnBackY();
        if (v == g_layout.gaunt_btn_play_y) return GauntBtnPlayY();
        if (v == g_layout.gaunt_btn_next_y) return GauntBtnNextY();
        if (v == g_layout.gaunt_btn_mainmenu_y) return GauntBtnMainMenuY();
        if (v == g_layout.gaunt_btn_survival_y) return GauntBtnSurvivalY();
        if (v == g_layout.gaunt_btn_practice_y) return GauntBtnPracticeY();
    }
    return ProjectCoord1to1Y(v, v);
}
static inline int GauntLabelsX(int v) {
    if (v != ZRH_COORD_AUTO) {
        if (v == g_layout.gaunt_title_x) return GauntTitleX();
        if (v == g_layout.gaunt_door_frame_x) return GauntDoorFrameX();
        if (v == g_layout.gaunt_hs_title_x) return GauntHsTitleX();
        if (v == g_layout.gaunt_door_name_x) return GauntDoorNameX();
        if (v == g_layout.gaunt_practice_text_x) return GauntPracticeTextX();
        if (v == g_layout.gaunt_custom_map_x) return GauntCustomMapTagX();
        if (v == g_layout.gaunt_gem_x) return GauntGemX();
        if (v == g_layout.gaunt_hs_scores_x) return GauntHsScoresX();
        if (v == g_layout.gaunt_hs_names_x) return GauntHsNamesX();
        if (v == g_layout.gaunt_infobox_x) return GauntInfoBoxX();
    }
    return ProjectCoord1to1X(v, v);
}
static inline int GauntLabelsY(int v) {
    if (v != ZRH_COORD_AUTO) {
        if (v == g_layout.gaunt_title_y) return GauntTitleY();
        if (v == g_layout.gaunt_door_frame_y) return GauntDoorFrameY();
        if (v == g_layout.gaunt_hs_title_y) return GauntHsTitleY();
        if (v == g_layout.gaunt_door_name_y) return GauntDoorNameY();
        if (v == g_layout.gaunt_practice_text_y) return GauntPracticeTextY();
        if (v == g_layout.gaunt_custom_map_y) return GauntCustomMapTagY();
        if (v == g_layout.gaunt_gem_y) return GauntGemY();
        if (v == g_layout.gaunt_hs_base_y) return GauntHsBaseY();
        if (v == g_layout.gaunt_infobox_y) return GauntInfoBoxY();
    }
    return ProjectCoord1to1Y(v, v);
}
static inline int GauntLabelsDim(int v) {
    if (v != ZRH_COORD_AUTO) {
        if (v == g_layout.gaunt_door_frame_w) return GauntDoorFrameW();
        if (v == g_layout.gaunt_door_frame_h) return GauntDoorFrameH();
        if (v == g_layout.gaunt_hs_spacing) return GauntHsSpacing();
        if (v == g_layout.gaunt_hs_clip_w) return GauntHsClipW();
        if (v == g_layout.gaunt_infobox_w) return GauntInfoBoxW();
        if (v == g_layout.gaunt_infobox_h) return GauntInfoBoxH();
        if (v == g_layout.gaunt_infobox_line_spacing) return GauntInfoBoxLineSpacing();
    }
    return ProjectCoord1to1Dim(v, v);
}
static inline int MoreGamesX(int v) {
    if (v != ZRH_COORD_AUTO) {
        if (v == g_layout.mg_t0_x) return MoreGamesThumb0X();
        if (v == g_layout.mg_t1_x) return MoreGamesThumb1X();
        if (v == g_layout.mg_t2_x) return MoreGamesThumb2X();
        if (v == g_layout.mg_t3_x) return MoreGamesThumb3X();
        if (v == g_layout.mg_btn_back_x) return MoreGamesBtnBackX();
    }
    return ProjectCoord1to1X(v, v);
}
static inline int MoreGamesY(int v) {
    if (v != ZRH_COORD_AUTO) {
        if (v == g_layout.mg_t0_y) return MoreGamesThumb0Y();
        if (v == g_layout.mg_t1_y) return MoreGamesThumb1Y();
        if (v == g_layout.mg_t2_y) return MoreGamesThumb2Y();
        if (v == g_layout.mg_t3_y) return MoreGamesThumb3Y();
        if (v == g_layout.mg_btn_back_y) return MoreGamesBtnBackY();
    }
    return ProjectCoord1to1Y(v, v);
}
static inline int MoreGamesDim(int v) {
    if (v != ZRH_COORD_AUTO) {
        if (v == g_layout.mg_t0_w) return MoreGamesThumb0W();
        if (v == g_layout.mg_t0_h) return MoreGamesThumb0H();
        if (v == g_layout.mg_t1_w) return MoreGamesThumb1W();
        if (v == g_layout.mg_t1_h) return MoreGamesThumb1H();
        if (v == g_layout.mg_t2_w) return MoreGamesThumb2W();
        if (v == g_layout.mg_t2_h) return MoreGamesThumb2H();
        if (v == g_layout.mg_t3_w) return MoreGamesThumb3W();
        if (v == g_layout.mg_t3_h) return MoreGamesThumb3H();
    }
    return ProjectCoord1to1Dim(v, v);
}

static inline void CheckGauntBounds(const char *name, int x, int y) {
    if (x < 0 || x > TARGET_W || y < 0 || y > TARGET_H) {
        LogF("[GAUNT_RUNTIME][WARN] %s out of bounds: x=%d y=%d", name, x, y);
    }
}

typedef void (THISCALL *fWidgetResize)(void *w, int x, int y, int width, int height);
typedef void (THISCALL *fWidgetSetVisible)(void *w, int visible);
typedef void (THISCALL *fAddWidget)(void *container, void *widget);
typedef void (THISCALL *fDrawImageRotated)(void *g, void *img, int x, int y, double rot, void *srcRect);
typedef void (THISCALL *fDrawDoors)(void *this, void *g, int start, int end);
typedef void (THISCALL *fSetDrawMode)(void *g, int mode);
typedef void *(THISCALL *fColorCtor)(void *color, int r, int g, int b, int a);
typedef void (THISCALL *fSetColor)(void *g, void *color);
typedef void (THISCALL *fTranslate)(void *g, int dx, int dy);

static fDrawDoors        g_pfnDrawDoors = NULL;
static fSetDrawMode      g_pfnSetDrawMode = NULL;
static fSetColor         g_pfnSetColor = NULL;
static fColorCtor        g_pfnColorCtor = NULL;
static fTranslate        g_pfnTranslate = NULL;
static fWidgetResize     g_pfnWidgetResize = NULL;
static fAddWidget        g_pfnAddWidget = NULL;
static fDrawImageRotated g_pfnDrawImageRotated = NULL;

static void ApplyWidgetVisibility(void *w, int visible) {
    if (!w || visible) return;
    (*(fWidgetSetVisible *)(*(void ***)w + zrh_vt_set_visible()))(w, 0);
    *(char *)((char *)w + zrh_off_visible()) = 0;       /* mVisible */
    *(char *)((char *)w + zrh_off_mouse_visible()) = 0; /* mMouseVisible */
}

/* g_pImgAdvTemple1 defined above */
static void **g_pImgAdvTemple2  = NULL;
static void **g_pImgAdvTemple2V = NULL;
static void **g_pImgAdvTemple3  = NULL;
static void **g_pImgAdvTemple3V = NULL;
static void **g_pImgAdvTemple4  = NULL;
static void **g_pImgAdvMiddle   = NULL;

#define DrawImg(g, img, x, y)                do { if (g_pfnDrawImage) g_pfnDrawImage((g), (img), (x), (y)); } while(0)
#define DrawDoors(this, g, s, e)             do { if (g_pfnDrawDoors) g_pfnDrawDoors((this), (g), (s), (e)); } while(0)
#define SetDrawMode(g, m)                    do { if (g_pfnSetDrawMode) g_pfnSetDrawMode((g), (m)); } while(0)
#define SetColor(g, c)                       do { if (g_pfnSetColor) g_pfnSetColor((g), (c)); } while(0)
#define ColorCtor(c, r, g, b, a)             (g_pfnColorCtor ? g_pfnColorCtor((c), (r), (g), (b), (a)) : (c))
#define TranslateG(g, dx, dy)                do { if (g_pfnTranslate) g_pfnTranslate((g), (dx), (dy)); } while(0)
#define WidgetResize(w, x, y, width, height) do { if (g_pfnWidgetResize) g_pfnWidgetResize((w), (x), (y), (width), (height)); } while(0)

/* IMG_ADVTEMPLE1 defined above */
#define IMG_ADVTEMPLE2  (g_pImgAdvTemple2  ? *g_pImgAdvTemple2  : NULL)
#define IMG_ADVTEMPLE2V (g_pImgAdvTemple2V ? *g_pImgAdvTemple2V : NULL)
#define IMG_ADVTEMPLE3  (g_pImgAdvTemple3  ? *g_pImgAdvTemple3  : NULL)
#define IMG_ADVTEMPLE3V (g_pImgAdvTemple3V ? *g_pImgAdvTemple3V : NULL)
#define IMG_ADVTEMPLE4  (g_pImgAdvTemple4  ? *g_pImgAdvTemple4  : NULL)
#define IMG_ADVMIDDLE   (g_pImgAdvMiddle   ? *g_pImgAdvMiddle   : NULL)

struct AdventureDoor {
    void *mImage;    // +0x00
    int   mX1;       // +0x04
    int   mY1;       // +0x08
    int   mCelW;     // +0x0C
    int   mCelH;     // +0x10
    int   mX2;       // +0x14
    int   mY2;       // +0x18
};

static void PopulateAdventureDoors(void *this) {
    if (!this) return;
    struct AdventureDoor *d = (struct AdventureDoor *)((char *)this + 0x68 + zrh_wb());

    for (int i = 0; i < 12; i++) {
        d[i].mX1 = ProjectCoord1to1X(g_layout.adv_doors[i].x1, g_eng.adv_doors[i].x1);
        d[i].mY1 = ProjectCoord1to1Y(g_layout.adv_doors[i].y1, g_eng.adv_doors[i].y1);
        d[i].mX2 = ProjectCoord1to1X(g_layout.adv_doors[i].x2, g_eng.adv_doors[i].x2);
        d[i].mY2 = ProjectCoord1to1Y(g_layout.adv_doors[i].y2, g_eng.adv_doors[i].y2);
    }

    static int s_logged_doors = 0;
    if (!s_logged_doors) {
        s_logged_doors = 1;
        for (int i = 0; i < 12; i++) {
            LogF("[ADV_RUNTIME] Door %d: x1=%d y1=%d x2=%d y2=%d", i, d[i].mX1, d[i].mY1, d[i].mX2, d[i].mY2);
        }
        LogF("[ADV_RUNTIME] Door 12: x1=%d y1=%d x2=%d y2=%d",
             ProjectCoord1to1X(g_layout.adv_doors[12].x1, g_eng.adv_doors[12].x1),
             ProjectCoord1to1Y(g_layout.adv_doors[12].y1, g_eng.adv_doors[12].y1),
             ProjectCoord1to1X(g_layout.adv_doors[12].x2, g_eng.adv_doors[12].x2),
             ProjectCoord1to1Y(g_layout.adv_doors[12].y2, g_eng.adv_doors[12].y2));
    }
}

struct GauntletDoor {
    void *mImage;    // +0x00
    int   mX;        // +0x04
    int   mY;        // +0x08
    int   mCelW;     // +0x0C
    int   mCelH;     // +0x10
};

static void PopulateGauntletDoors(void *this) {
    if (!this) return;
    struct GauntletDoor *gd = (struct GauntletDoor *)((char *)this + (zrh_is_vc80() ? 0xD0 : 0x9C));
    for (int i = 0; i < 4; i++) {
        gd[i].mX = ProjectCoord1to1X(g_layout.gaunt_doors[i].x, g_eng.gaunt_doors[i].x);
        gd[i].mY = ProjectCoord1to1Y(g_layout.gaunt_doors[i].y, g_eng.gaunt_doors[i].y);
    }
    static int s_logged_gaunt_doors = 0;
    if (!s_logged_gaunt_doors) {
        s_logged_gaunt_doors = 1;
        for (int i = 0; i < 4; i++) {
            char dname[32]; snprintf(dname, sizeof(dname), "Door %d", i);
            CheckGauntBounds(dname, gd[i].mX, gd[i].mY);
            LogF("[GAUNT_RUNTIME] Door %d: x=%d y=%d", i, gd[i].mX, gd[i].mY);
        }
    }
}

static void DrawCenteredScreenBackdrop(void *g, void *img, int base_x, int base_y, int center_y) {
    if (!g || !img) return;
    EnsureGraphicsFns();
    if (!g_pfnDrawImage) return;

    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;
    int xo = 0, yo = 0, cw = W, ch = H;
    Offsets(W, H, &xo, &yo, &cw, &ch);

    int img_w = zhu_img_width(img);
    int img_h = zhu_img_height(img);
    int dx = base_x;
    int dy = base_y;
    if (img_w > 0) {
        dx += ((W - img_w) / 2) - xo;
    }
    if (center_y && img_h > 0) {
        dy += ((H - img_h) / 2) - yo;
    }
    static void *s_last_drawn = NULL;
    if (img != s_last_drawn) {
        s_last_drawn = img;
        LogF("[ZRES_BACKDROP] DrawCentered: img=%p (%dx%d) local_draw=(%d,%d)",
             img, img_w, img_h, dx, dy);
    }
    g_pfnDrawImage(g, img, dx, dy);
}



static void THISCALL hk_DrawLoadingScreenBack(void *g, void *img, int x, int y) {
    (void)x; (void)y;
    DrawCenteredScreenBackdrop(g, img, 0, 0, 1);
}

static uint32_t g_mm_draw_gen = 0;

static void THISCALL hk_DrawMainMenuBack(void *g, void *img, int x, int y) {
    (void)x; (void)y;
    g_mm_draw_gen++;
    DrawCenteredScreenBackdrop(g, img, 0, 0, 1);
}

static void THISCALL hk_DrawGauntletScreenBack(void *g, void *img, int x, int y) {
    (void)x; (void)y;
    DrawCenteredScreenBackdrop(g, img, 0, 0, 1);
}

static void THISCALL hk_DrawMoreGamesScreenBack(void *g, void *img, int x, int y) {
    (void)x; (void)y;
    DrawCenteredScreenBackdrop(g, img, 0, 0, 1);
}

static void THISCALL hk_DrawHelpScreenFront(void *g, void *img, int x, int y) {
    (void)x; (void)y;
    DrawCenteredScreenBackdrop(g, img, 0, 0, 1);
}

static void THISCALL hk_DrawHelpScreenBack(void *g, void *img, int x, int y) {
    if (!g || !img) return;
    EnsureGraphicsFns();
    if (!g_pfnDrawImage) return;

    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;
    int xo = 0, yo = 0, cw = W, ch = H;
    Offsets(W, H, &xo, &yo, &cw, &ch);

    int img_w = zhu_img_width(img);
    if (img_w > cw) {
        DrawCenteredScreenBackdrop(g, img, 0, 0, 1);
        return;
    }
    g_pfnDrawImage(g, img, x, y);
}

static void DrawBoundedSkyTiledRange(void *g, void *img, int x, int y, int local_min_x, int local_max_x) {
    if (!g || !img) return;
    int sw = zhu_img_width(img);
    if (sw <= 0) return;
    EnsureGraphicsFns();
    if (!g_pfnDrawImage) return;

    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;
    int xo = 0, yo = 0, cw = W, ch = H;
    Offsets(W, H, &xo, &yo, &cw, &ch);

    if (local_min_x == 0 && local_max_x == 0) {
        local_min_x = -xo;
        local_max_x = cw + xo;
    }

    /* Save original clip rect */
    int orig_clip[4];
    int *clip = zrh_gfx_clip(g);
    memcpy(orig_clip, clip, 16);

    int trans_x = zrh_gfx_get_trans_x(g);

    int screen_x1 = trans_x + local_min_x;
    int screen_x2 = trans_x + local_max_x;
    int screen_y1 = orig_clip[1];
    int screen_y2 = orig_clip[1] + orig_clip[3];

    int clip_x1 = (orig_clip[0] > screen_x1) ? orig_clip[0] : screen_x1;
    int clip_y1 = (orig_clip[1] > screen_y1) ? orig_clip[1] : screen_y1;
    int clip_x2 = ((orig_clip[0] + orig_clip[2]) < screen_x2) ? (orig_clip[0] + orig_clip[2]) : screen_x2;
    int clip_y2 = ((orig_clip[1] + orig_clip[3]) < screen_y2) ? (orig_clip[1] + orig_clip[3]) : screen_y2;

    if (clip_x2 <= clip_x1 || clip_y2 <= clip_y1) return;

    clip[0] = clip_x1;
    clip[1] = clip_y1;
    clip[2] = clip_x2 - clip_x1;
    clip[3] = clip_y2 - clip_y1;

    /* Tile cleanly across the entire local range */
    int cur_x = x;
    while (cur_x > local_min_x) cur_x -= sw;
    while (cur_x < local_max_x) {
        g_pfnDrawImage(g, img, cur_x, y);
        cur_x += sw;
    }

    /* Restore original clip rect */
    memcpy(clip, orig_clip, 16);
}

static void THISCALL hk_DrawAdvSkyTiled(void *g, void *img, int x, int y) {
    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;
    int xo = 0, yo = 0, cw = W, ch = H;
    Offsets(W, H, &xo, &yo, &cw, &ch);

    int trans_x = zrh_gfx_get_trans_x(g);

    if (trans_x == 0) {
        /* Static Screen: Tile seamlessly across the entire widescreen canvas */
        DrawBoundedSkyTiledRange(g, img, x, y, -xo, cw + xo);
    } else {
        /* Sliding Transition: Strictly clamp to composite bounding box */
        int clip_xo = 0, clip_yo = 0, vis_w = cw, vis_h = ch;
        GetActiveBackdropClipBox(W, H, cw, ch, &clip_xo, &clip_yo, &vis_w, &vis_h);

        int min_x = AdvBackX() + ((W - vis_w) / 2 - xo);
        int max_x = min_x + vis_w;

        int t1_x = AdvTemple1X();
        if (t1_x < min_x) min_x = t1_x;
        int t2_x = AdvTemple2X();
        if (t2_x < min_x) min_x = t2_x;
        int t2v_x = AdvTemple2VX();
        if (t2v_x < min_x) min_x = t2v_x;
        int t4_x = AdvTemple4X();
        if (t4_x < min_x) min_x = t4_x;
        int t5_x = AdvTemple5X();
        if (t5_x < min_x) min_x = t5_x;
        int mid_x = AdvMiddleX();
        if (mid_x < min_x) min_x = mid_x;

        int t3_right = AdvTemple3X() + SDIM_VAL(245);
        if (t3_right > max_x) max_x = t3_right;
        int t3v_right = AdvTemple3VX() + SDIM_VAL(245);
        if (t3v_right > max_x) max_x = t3v_right;

        DrawBoundedSkyTiledRange(g, img, x, y, min_x, max_x);
    }
}

static void THISCALL hk_DrawMMSkyTiled(void *g, void *img, int x, int y) {
    if (!g_layout.mm_sky_visible) return;
    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;
    int xo = 0, yo = 0, cw = W, ch = H;
    Offsets(W, H, &xo, &yo, &cw, &ch);

    DrawBoundedSkyTiledRange(g, img, x, y, -xo, cw + xo);
}

static void THISCALL hk_DrawMMFrogEyes(void *g, void *img, int x, int y) {
    if (!g_layout.mm_eyes_visible) return;
    DrawImg(g, img, x, y);
}

static void THISCALL hk_DrawMMHat(void *g, void *img, int x, int y) {
    /* Gate both Hat/EyeBlink mask and Frog Brow overlay when either Eyes or Hat is hidden */
    if (!g_layout.mm_hat_visible || !g_layout.mm_eyes_visible) return;
    DrawImg(g, img, x, y);
}

static void THISCALL hk_DrawMMSun3D(void *g, void *img, int x, int y, double rot, void *srcRect) {
    if (!g_layout.mm_sun_visible) return;
    if (g_pfnDrawImageRotated) g_pfnDrawImageRotated(g, img, x, y, rot, srcRect);
}

static void THISCALL hk_DrawMMSun2D(void *g, void *img, int x, int y) {
    if (!g_layout.mm_sun_visible) return;
    DrawImg(g, img, x, y);
}

static void THISCALL hk_DrawMMSunFace(void *g, void *img, int x, int y) {
    if (!g_layout.mm_sun_face_visible) return;
    DrawImg(g, img, x, y);
}

static void THISCALL hk_DrawMMWelcomeText(void *g, void *str, int x, int y) {
    if (!g_layout.mm_welcome_visible) return;
    EnsureGraphicsFns();
    zrh_ensure_zac_exports();
    if (s_fnZacWelcome && s_fnZacWelcome(g, str, x, y)) return;
    if (g_pfnDrawString) g_pfnDrawString(g, str, x, y);
}

/* =========================================================================
 * Composite Multi-Target Button Engine (layout.xml <CompositeButton>)
 * Combines multiple ZumaButton widgets onto one multi-frame sheet driven by
 * a black/white trigger mask (e.g. mmbutton.png + mmbutton_trigger.jpg).
 * ========================================================================= */
typedef void *        (THISCALL *fSexyGetImage)(void *app, void *msvc_str);
typedef void          (THISCALL *fDrawImageSrcRect)(void *g, void *img, int x, int y, const int *srcRect);
typedef void *        (THISCALL *fZumaBtnDtor)(void *this, unsigned char flags);
typedef void          (THISCALL *fZumaBtnDraw)(void *this, void *g);
typedef unsigned char (THISCALL *fZumaBtnIsPointVisible)(void *this, int x, int y);

static fDrawImageSrcRect      g_pfnDrawImageSrcRect = NULL;
static fZumaBtnDtor           g_orig_ZumaBtnDtor = NULL;
static fZumaBtnDraw           g_orig_ZumaBtnDraw = NULL;
static fZumaBtnIsPointVisible g_orig_ZumaBtnIsPointVisible = NULL;
static int                    g_zumabtn_vt_hooked = 0;

typedef struct {
    int loaded;
    void *dd_img;
    void *trig_dd_img;
    int img_w, img_h;
    int cell_w, cell_h;
    uint8_t *trig_mask;
    int trig_w, trig_h;
    int trig_cell_w;
    void *member_widgets[ZRH_MAX_COMPOSITE_PARTS];
    uint32_t last_draw_gen;
    int last_draw_frame;
} ZRH_CompositeRuntime;

static ZRH_CompositeRuntime s_comp_rt[ZRH_MAX_COMPOSITE_BUTTONS];

static int FindCompositeMember(void *w, int *out_ci, int *out_pi) {
    if (!w) return 0;
    for (int ci = 0; ci < g_layout.mm_composite_count; ci++) {
        const ZRH_CompositeButton *comp = &g_layout.mm_composites[ci];
        if (!comp->enabled) continue;
        for (int pi = 0; pi < comp->part_count; pi++) {
            if (s_comp_rt[ci].member_widgets[pi] == w) {
                if (out_ci) *out_ci = ci;
                if (out_pi) *out_pi = pi;
                return 1;
            }
        }
    }
    return 0;
}

static void EnsureCompositeLoaded(int ci) {
    if (ci < 0 || ci >= g_layout.mm_composite_count) return;
    ZRH_CompositeRuntime *rt = &s_comp_rt[ci];
    if (rt->loaded) return;
    rt->loaded = 1;

    const ZRH_CompositeButton *comp = &g_layout.mm_composites[ci];
    void **app_ptr = GetAppPtr();
    void *app = (app_ptr && *app_ptr) ? *app_ptr : NULL;
    if (!app) {
        LogF("[ZRES_COMP] ERROR: app pointer unavailable for '%s'", comp->image);
        return;
    }

    fSexyGetImage fnGetImg = (fSexyGetImage)zhu_get_sexy_get_image(LogF);
    if (!g_pfnDrawImageSrcRect) {
        const ZHU_GraphicsFns *gfns = zhu_get_graphics_fns(LogF);
        if (gfns) g_pfnDrawImageSrcRect = (fDrawImageSrcRect)gfns->draw_src;
    }
    if (!fnGetImg || !g_pfnDrawImageSrcRect) {
        LogF("[ZRES_COMP] ERROR: missing engine fns (GetImage=%p DrawSrc=%p)", fnGetImg, g_pfnDrawImageSrcRect);
        return;
    }

    char img_path[128];
    if (strchr(comp->image, '/') || strchr(comp->image, '\\'))
        snprintf(img_path, sizeof(img_path), "%s", comp->image);
    else
        snprintf(img_path, sizeof(img_path), "images/%s", comp->image);

    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, img_path);
    rt->dd_img = zhu_call_sexy_get_image((void *)(uintptr_t)fnGetImg, app, &ms, 0);
    if (!rt->dd_img || IsBadReadPtr(rt->dd_img, zhu_img_min_bytes())) {
        LogF("[ZRES_COMP] ERROR: GetImage failed for '%s'", img_path);
        return;
    }
    rt->img_w  = zhu_img_width(rt->dd_img);
    rt->img_h  = zhu_img_height(rt->dd_img);
    rt->cell_w = (comp->cols > 0) ? (rt->img_w / comp->cols) : rt->img_w;
    rt->cell_h = rt->img_h;

    if (comp->trigger[0]) {
        char trig_path[128];
        if (strchr(comp->trigger, '/') || strchr(comp->trigger, '\\'))
            snprintf(trig_path, sizeof(trig_path), "%s", comp->trigger);
        else
            snprintf(trig_path, sizeof(trig_path), "images/%s", comp->trigger);

        zhu_init_temp_msvc_string(&ms, trig_path);
        rt->trig_dd_img = zhu_call_sexy_get_image((void *)(uintptr_t)fnGetImg, app, &ms, 0);
        if (rt->trig_dd_img && !IsBadReadPtr(rt->trig_dd_img, zhu_img_min_bytes())) {
            int tw = zhu_img_width(rt->trig_dd_img);
            int th = zhu_img_height(rt->trig_dd_img);
            uint32_t *bits = zhu_img_get_bits(rt->trig_dd_img);
            if (bits && tw > 0 && th > 0) {
                size_t total = (size_t)tw * (size_t)th;
                rt->trig_mask = (uint8_t *)malloc(total);
                if (rt->trig_mask) {
                    for (size_t i = 0; i < total; i++) {
                        uint32_t px = bits[i];
                        uint32_t r = (px >> 16) & 0xFF;
                        uint32_t g = (px >> 8) & 0xFF;
                        uint32_t b = px & 0xFF;
                        rt->trig_mask[i] = ((r + g + b) >= 384u) ? 1u : 0u;
                    }
                    rt->trig_w = tw;
                    rt->trig_h = th;
                    rt->trig_cell_w = (comp->trigger_cols > 0) ? (tw / comp->trigger_cols) : tw;
                }
            }
        }
    }

    LogF("[ZRES_COMP] Loaded '%s' (%dx%d -> cell %dx%d, cols=%d) + trigger '%s' (%dx%d -> cell %dx%d, cols=%d)",
         img_path, rt->img_w, rt->img_h, rt->cell_w, rt->cell_h, comp->cols,
         comp->trigger[0] ? comp->trigger : "(none)",
         rt->trig_w, rt->trig_h, rt->trig_cell_w, rt->trig_h, comp->trigger_cols);
}

static void * THISCALL hk_ZumaBtnDtor(void *this, unsigned char flags) {
    for (int ci = 0; ci < g_layout.mm_composite_count; ci++) {
        for (int pi = 0; pi < ZRH_MAX_COMPOSITE_PARTS; pi++) {
            if (s_comp_rt[ci].member_widgets[pi] == this) {
                s_comp_rt[ci].member_widgets[pi] = NULL;
            }
        }
    }
    return g_orig_ZumaBtnDtor ? g_orig_ZumaBtnDtor(this, flags) : this;
}

static void THISCALL hk_ZumaBtnDraw(void *this, void *g) {
    int ci = -1, pi = -1;
    if (!FindCompositeMember(this, &ci, &pi)) {
        if (g_orig_ZumaBtnDraw) g_orig_ZumaBtnDraw(this, g);
        return;
    }

    const ZRH_CompositeButton *comp = &g_layout.mm_composites[ci];
    ZRH_CompositeRuntime *rt = &s_comp_rt[ci];
    if (!comp->visible || !rt->dd_img || !g_pfnDrawImageSrcRect || rt->cell_w <= 0 || rt->cell_h <= 0) {
        return;
    }

    int frame = comp->normal_idx;
    if (frame < 1 || frame > comp->cols) frame = 1;

    int found_down = 0;
    int off_vis  = zrh_off_visible();
    int off_dis  = zrh_off_disabled();
    int off_over = zrh_off_is_over();
    int off_down = zrh_off_is_down();
    for (int p = 0; p < comp->part_count; p++) {
        void *mw = rt->member_widgets[p];
        if (!mw) continue;
        if (*(unsigned char *)((char *)mw + off_vis) == 0) continue;  /* mVisible */
        if (*(unsigned char *)((char *)mw + off_dis) != 0) continue;  /* mDisabled */
        int is_over = (*(unsigned char *)((char *)mw + off_over) != 0);
        int is_down = (*(unsigned char *)((char *)mw + off_down) != 0 && is_over);
        if (is_down && comp->parts[p].down_idx >= 1 && comp->parts[p].down_idx <= comp->cols) {
            frame = comp->parts[p].down_idx;
            found_down = 1;
            break;
        }
        if (!found_down && is_over && comp->parts[p].hover_idx >= 1 && comp->parts[p].hover_idx <= comp->cols) {
            frame = comp->parts[p].hover_idx;
        }
    }

    if (rt->last_draw_gen == g_mm_draw_gen && rt->last_draw_frame == frame) {
        return;
    }
    rt->last_draw_gen = g_mm_draw_gen;
    rt->last_draw_frame = frame;

    int sr[4] = { (frame - 1) * rt->cell_w, 0, rt->cell_w, rt->cell_h };
    g_pfnDrawImageSrcRect(g, rt->dd_img, 0, 0, sr);
}

static unsigned char THISCALL hk_ZumaBtnIsPointVisible(void *this, int x, int y) {
    int ci = -1, pi = -1;
    if (!FindCompositeMember(this, &ci, &pi)) {
        return g_orig_ZumaBtnIsPointVisible ? g_orig_ZumaBtnIsPointVisible(this, x, y) : 1;
    }

    const ZRH_CompositeButton *comp = &g_layout.mm_composites[ci];
    ZRH_CompositeRuntime *rt = &s_comp_rt[ci];
    if (!comp->visible || !rt->trig_mask || rt->cell_w <= 0 || rt->cell_h <= 0 ||
        rt->trig_cell_w <= 0 || rt->trig_h <= 0) {
        return 0;
    }
    if (x < 0 || y < 0 || x >= rt->cell_w || y >= rt->cell_h) return 0;

    int tc = comp->parts[pi].trigger_idx - 1;
    if (tc < 0 || tc >= comp->trigger_cols) return 0;

    int tx = tc * rt->trig_cell_w + (x * rt->trig_cell_w) / rt->cell_w;
    int ty = (y * rt->trig_h) / rt->cell_h;
    if (tx < 0 || tx >= rt->trig_w || ty < 0 || ty >= rt->trig_h) return 0;

    return rt->trig_mask[ty * rt->trig_w + tx] ? 1 : 0;
}

static void HookZumaButtonVTable(void *w) {
    if (g_zumabtn_vt_hooked || !w) return;
    void **vt = *(void ***)w;
    if (!vt) return;

    size_t slot_draw = zrh_vt_draw();
    size_t slot_hit  = zrh_vt_is_pt_vis();
    DWORD old_prot;
    if (VirtualProtect(vt, 0x100, PAGE_EXECUTE_READWRITE, &old_prot)) {
        g_orig_ZumaBtnDtor           = (fZumaBtnDtor)vt[0x00 / 4];
        g_orig_ZumaBtnDraw           = (fZumaBtnDraw)vt[slot_draw];
        g_orig_ZumaBtnIsPointVisible = (fZumaBtnIsPointVisible)vt[slot_hit];

        vt[0x00 / 4]  = (void *)hk_ZumaBtnDtor;
        vt[slot_draw] = (void *)hk_ZumaBtnDraw;
        vt[slot_hit]  = (void *)hk_ZumaBtnIsPointVisible;

        VirtualProtect(vt, 0x100, old_prot, &old_prot);
        g_zumabtn_vt_hooked = 1;
        LogF("[ZRES_COMP] Hooked ZumaButton vtable @ %p (dtor=%p draw=%p hit=%p)",
             vt, g_orig_ZumaBtnDtor, g_orig_ZumaBtnDraw, g_orig_ZumaBtnIsPointVisible);
    }
}

static void RegisterMMButtonForComposite(int slot, void *w) {
    if (!w || g_layout.mm_composite_count <= 0) return;
    for (int ci = 0; ci < g_layout.mm_composite_count; ci++) {
        const ZRH_CompositeButton *comp = &g_layout.mm_composites[ci];
        if (!comp->enabled) continue;
        for (int pi = 0; pi < comp->part_count; pi++) {
            if (comp->parts[pi].target_slot != slot) continue;
            EnsureCompositeLoaded(ci);
            ZRH_CompositeRuntime *rt = &s_comp_rt[ci];
            if (!rt->dd_img || rt->cell_w <= 0 || rt->cell_h <= 0) return;

            HookZumaButtonVTable(w);
            rt->member_widgets[pi] = w;
            rt->last_draw_gen = 0xFFFFFFFFu;
            rt->last_draw_frame = -1;

            int bx = (comp->x != ZRH_COORD_AUTO) ? MainMenuSpaceX(comp->x, 0) : *zrh_w_x_ptr(w);
            int by = (comp->y != ZRH_COORD_AUTO) ? MainMenuSpaceY(comp->y, 0) : *zrh_w_y_ptr(w);
            (*(fWidgetResize *)(*(void ***)w + zrh_vt_resize()))(w, bx, by, rt->cell_w, rt->cell_h);
            if (!comp->visible) {
                ApplyWidgetVisibility(w, 0);
            }
            LogF("[ZRES_COMP] Bound MainMenu slot %d (widget=%p) -> composite #%d part #%d rect=(%d,%d,%dx%d)",
                 slot, w, ci, pi, bx, by, rt->cell_w, rt->cell_h);
            return;
        }
    }
}

static void zrh_call_add_widget(void *container, void *w) {
    if (g_pfnAddWidget) g_pfnAddWidget(container, w);
    else if (container) ((fAddWidget)(*(void ***)container)[3])(container, w);
}

static void THISCALL hk_AddMMBtn1(void *container, void *w) {
    zrh_call_add_widget(container, w);
    ApplyWidgetVisibility(w, g_layout.mm_btn1_visible);
    RegisterMMButtonForComposite(0, w);
}
static void THISCALL hk_AddMMBtn2(void *container, void *w) {
    zrh_call_add_widget(container, w);
    ApplyWidgetVisibility(w, g_layout.mm_btn2_visible);
    RegisterMMButtonForComposite(1, w);
}
static void THISCALL hk_AddMMBtn3(void *container, void *w) {
    zrh_call_add_widget(container, w);
    ApplyWidgetVisibility(w, g_layout.mm_btn3_visible);
    RegisterMMButtonForComposite(2, w);
}
static void THISCALL hk_AddMMBtn4(void *container, void *w) {
    zrh_call_add_widget(container, w);
    ApplyWidgetVisibility(w, g_layout.mm_btn4_visible);
    RegisterMMButtonForComposite(3, w);
}
static void THISCALL hk_AddMMBtn5(void *container, void *w) {
    zrh_call_add_widget(container, w);
    ApplyWidgetVisibility(w, g_layout.mm_btn5_visible);
    RegisterMMButtonForComposite(4, w);
}
static void THISCALL hk_AddMMUserSwitch(void *container, void *w) {
    zrh_call_add_widget(container, w);
    ApplyWidgetVisibility(w, g_layout.mm_user_switch_visible);
}

static void THISCALL hk_DrawGauntSkyTiled(void *g, void *img, int x, int y) {
    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;
    int xo = 0, yo = 0, cw = W, ch = H;
    Offsets(W, H, &xo, &yo, &cw, &ch);

    DrawBoundedSkyTiledRange(g, img, x, y, -xo, cw + xo);
}

static void THISCALL hk_DrawSkyNoop(void *g, void *img, int x, int y) {
    (void)g; (void)img; (void)x; (void)y;
}
#define hk_DrawGauntSkyNoop hk_DrawSkyNoop

/* Adventure Background (advback.jpg) Draw Hook */
static void THISCALL hk_DrawAdventureBack(void *g, void *img, int x, int y) {
    (void)x; (void)y;
    static int s_logged_back = 0;
    if (!s_logged_back) {
        s_logged_back = 1;
        LogF("[ADV_RUNTIME] AdvBack: x=%d y=%d", AdvBackX(), AdvBackY());
    }
    if (!g_layout.adv_back_visible) return;
    DrawCenteredScreenBackdrop(g, img, AdvBackX(), AdvBackY(), 0);
}

/* Temple Draw Sidecar Hooks */
static void THISCALL hk_adv_draw_temple1(void *this, void *g) {
    PopulateAdventureDoors(this);
    static int s_logged_temples = 0;
    if (!s_logged_temples) {
        s_logged_temples = 1;
        LogF("[ADV_RUNTIME] AdvBack: x=%d y=%d", AdvBackX(), AdvBackY());
        LogF("[ADV_RUNTIME] Temple1: x=%d y=%d", AdvTemple1X(), AdvTemple1Y());
        LogF("[ADV_RUNTIME] Temple2: x=%d y=%d", AdvTemple2X(), AdvTemple2Y());
        LogF("[ADV_RUNTIME] Temple2V: x=%d y=%d", AdvTemple2VX(), AdvTemple2VY());
        LogF("[ADV_RUNTIME] Temple3: x=%d y=%d", AdvTemple3X(), AdvTemple3Y());
        LogF("[ADV_RUNTIME] Temple3V: x=%d y=%d", AdvTemple3VX(), AdvTemple3VY());
        LogF("[ADV_RUNTIME] Temple4: x=%d y=%d", AdvTemple4X(), AdvTemple4Y());
        LogF("[ADV_RUNTIME] Temple5: x=%d y=%d", AdvTemple5X(), AdvTemple5Y());
        LogF("[ADV_RUNTIME] Middle: x=%d y=%d", AdvMiddleX(), AdvMiddleY());
    }
    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;
    int xo = 0, yo = 0, cw = W, ch = H;
    Offsets(W, H, &xo, &yo, &cw, &ch);

    if (g_layout.adv_temple1_visible) {
        if (IMG_ADVTEMPLE1)
            DrawImg(g, IMG_ADVTEMPLE1, AdvTemple1X(), AdvTemple1Y());
        DrawDoors(this, g, 0, 3);
    }
}

static void THISCALL hk_adv_draw_temple2(void *this, void *g) {
    PopulateAdventureDoors(this);
    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;
    int xo = 0, yo = 0, cw = W, ch = H;
    Offsets(W, H, &xo, &yo, &cw, &ch);

    int unlock = *(int *)((char *)this + (zrh_is_vc80() ? 0x208 : 0x1D4));
    int stage  = *(int *)((char *)this + 0x64 + zrh_wb());
    if (unlock != 2) {
        if (stage < 3) {
            if (g_layout.adv_temple2v_visible && IMG_ADVTEMPLE2V) DrawImg(g, IMG_ADVTEMPLE2V, AdvTemple2VX(), AdvTemple2VY());
            return;
        }
        if (g_layout.adv_temple2_visible) {
            if (IMG_ADVTEMPLE2) DrawImg(g, IMG_ADVTEMPLE2, AdvTemple2X(), AdvTemple2Y());
            DrawDoors(this, g, 3, 6);
        }
        return;
    }
    int trans = *(int *)((char *)this + (zrh_is_vc80() ? 0x210 : 0x1DC));
    int alpha = (trans * 255) / 100;
    if (alpha < 0) alpha = 0;
    if (alpha > 255) alpha = 255;
    SetDrawMode(g, 1);
    int col[4];
    ColorCtor(col, 255, 255, 255, 255 - alpha);
    SetColor(g, col);
    if (g_layout.adv_temple2v_visible && IMG_ADVTEMPLE2V) DrawImg(g, IMG_ADVTEMPLE2V, AdvTemple2VX(), AdvTemple2VY());
    ColorCtor(col, 255, 255, 255, alpha);
    SetColor(g, col);
    if (g_layout.adv_temple2_visible) {
        if (IMG_ADVTEMPLE2) DrawImg(g, IMG_ADVTEMPLE2, AdvTemple2X(), AdvTemple2Y());
        DrawDoors(this, g, 3, 6);
    }
    SetDrawMode(g, 0);
}

static void THISCALL hk_adv_draw_temple3(void *this, void *g) {
    PopulateAdventureDoors(this);
    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;
    int xo = 0, yo = 0, cw = W, ch = H;
    Offsets(W, H, &xo, &yo, &cw, &ch);

    int unlock = *(int *)((char *)this + (zrh_is_vc80() ? 0x208 : 0x1D4));
    int stage  = *(int *)((char *)this + 0x64 + zrh_wb());
    if (unlock != 3) {
        if (stage < 6) {
            if (g_layout.adv_temple3v_visible && IMG_ADVTEMPLE3V) DrawImg(g, IMG_ADVTEMPLE3V, AdvTemple3VX(), AdvTemple3VY());
            return;
        }
        if (g_layout.adv_temple3_visible) {
            if (IMG_ADVTEMPLE3) DrawImg(g, IMG_ADVTEMPLE3, AdvTemple3X(), AdvTemple3Y());
            DrawDoors(this, g, 6, 9);
        }
        return;
    }
    int trans = *(int *)((char *)this + (zrh_is_vc80() ? 0x210 : 0x1DC));
    int alpha = (trans * 255) / 100;
    if (alpha < 0) alpha = 0;
    if (alpha > 255) alpha = 255;
    SetDrawMode(g, 1);
    int col[4];
    ColorCtor(col, 255, 255, 255, 255 - alpha);
    SetColor(g, col);
    if (g_layout.adv_temple3v_visible && IMG_ADVTEMPLE3V) DrawImg(g, IMG_ADVTEMPLE3V, AdvTemple3VX(), AdvTemple3VY());
    ColorCtor(col, 255, 255, 255, alpha);
    SetColor(g, col);
    if (g_layout.adv_temple3_visible) {
        if (IMG_ADVTEMPLE3) DrawImg(g, IMG_ADVTEMPLE3, AdvTemple3X(), AdvTemple3Y());
        DrawDoors(this, g, 6, 9);
    }
    SetDrawMode(g, 0);
}

static void THISCALL hk_adv_draw_temple4(void *this, void *g) {
    PopulateAdventureDoors(this);
    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;
    int xo = 0, yo = 0, cw = W, ch = H;
    Offsets(W, H, &xo, &yo, &cw, &ch);

    int unlock = *(int *)((char *)this + (zrh_is_vc80() ? 0x208 : 0x1D4));
    int stage  = *(int *)((char *)this + 0x64 + zrh_wb());
    if (unlock != 4) {
        if (stage < 9) return;
        if (g_layout.adv_temple4_visible) {
            if (IMG_ADVTEMPLE4) DrawImg(g, IMG_ADVTEMPLE4, AdvTemple4X(), AdvTemple4Y());
            DrawDoors(this, g, 9, 12);
        }
        if (g_layout.adv_middle_visible && IMG_ADVMIDDLE) DrawImg(g, IMG_ADVMIDDLE, AdvMiddleX(), AdvMiddleY());
        return;
    }
    int trans = *(int *)((char *)this + (zrh_is_vc80() ? 0x210 : 0x1DC));
    if (trans < 0) {
        if (g_layout.adv_middle_visible && IMG_ADVMIDDLE) DrawImg(g, IMG_ADVMIDDLE, AdvMiddleX(), AdvMiddleY());
        return;
    }
    int diff = 300 - trans;
    int shift = (int)((((unsigned long long)(diff * diff)) * 0x1B4E81B5ULL) >> 37);
    int transX = *(int *)((char *)this + (zrh_is_vc80() ? 0x204 : 0x1D0));
    TranslateG(g, transX, shift);
    if (g_layout.adv_temple4_visible) {
        if (IMG_ADVTEMPLE4) DrawImg(g, IMG_ADVTEMPLE4, AdvTemple4X(), AdvTemple4Y());
        DrawDoors(this, g, 9, 12);
    }
    TranslateG(g, -transX, -shift);
    if (g_layout.adv_middle_visible && IMG_ADVMIDDLE) DrawImg(g, IMG_ADVMIDDLE, AdvMiddleX(), AdvMiddleY());
}

static void THISCALL hk_moregames_resize(void *this, int x, int y, int w, int h) {
    WidgetResize(this, x, y, w, h);

    uint32_t wb = zrh_wb();
    void *t0 = *(void **)((char *)this + 0x5C + wb);
    void *t1 = *(void **)((char *)this + 0x60 + wb);
    void *t2 = *(void **)((char *)this + 0x64 + wb);
    void *t3 = *(void **)((char *)this + 0x68 + wb);
    void *btn = *(void **)((char *)this + 0x6C + wb);

    int t0_x = MoreGamesThumb0X();
    int t0_y = MoreGamesThumb0Y();
    int t0_w = MoreGamesThumb0W();
    int t0_h = MoreGamesThumb0H();

    int t1_x = MoreGamesThumb1X();
    int t1_y = MoreGamesThumb1Y();
    int t1_w = MoreGamesThumb1W();
    int t1_h = MoreGamesThumb1H();

    int t2_x = MoreGamesThumb2X();
    int t2_y = MoreGamesThumb2Y();
    int t2_w = MoreGamesThumb2W();
    int t2_h = MoreGamesThumb2H();

    int t3_x = MoreGamesThumb3X();
    int t3_y = MoreGamesThumb3Y();
    int t3_w = MoreGamesThumb3W();
    int t3_h = MoreGamesThumb3H();

    int btn_x = MoreGamesBtnBackX();
    int btn_y = MoreGamesBtnBackY();
    int bw = btn ? *zrh_w_w_ptr(btn) : 0;
    int bh = btn ? *zrh_w_h_ptr(btn) : 0;

    static int s_slide_call_cnt = 0;
    static int s_seen_negative_x = 0;
    static int s_logged_slide_final = 0;

    if (s_slide_call_cnt < 6) {
        s_slide_call_cnt++;
        LogF("[MG_RUNTIME] slide #%d x=%d t0=%d", s_slide_call_cnt, x, x + t0_x);
    }
    if (x < 0) {
        s_seen_negative_x = 1;
    }
    if (s_seen_negative_x && x >= 0 && !s_logged_slide_final) {
        s_logged_slide_final = 1;
        LogF("[MG_RUNTIME] slide final: x=%d t0=%d", x, x + t0_x);
        LogF("[MG_RUNTIME] MoreGamesScreen widget: x=%d y=%d w=%d h=%d", x, y, w, h);
        LogF("[MG_RUNTIME] Thumb0: x=%d y=%d w=%d h=%d", t0_x, t0_y, t0_w, t0_h);
        LogF("[MG_RUNTIME] Thumb1: x=%d y=%d w=%d h=%d", t1_x, t1_y, t1_w, t1_h);
        LogF("[MG_RUNTIME] Thumb2: x=%d y=%d w=%d h=%d", t2_x, t2_y, t2_w, t2_h);
        LogF("[MG_RUNTIME] Thumb3: x=%d y=%d w=%d h=%d", t3_x, t3_y, t3_w, t3_h);
        LogF("[MG_RUNTIME] BtnBack: x=%d y=%d w=%d h=%d", btn_x, btn_y, bw, bh);
    }

    size_t slot_res = zrh_vt_resize();
    if (t0)  { (*(fWidgetResize *)(*(void ***)t0  + slot_res))(t0,  x + t0_x,  y + t0_y,  t0_w, t0_h); ApplyWidgetVisibility(t0, g_layout.mg_t0_visible); }
    if (t1)  { (*(fWidgetResize *)(*(void ***)t1  + slot_res))(t1,  x + t1_x,  y + t1_y,  t1_w, t1_h); ApplyWidgetVisibility(t1, g_layout.mg_t1_visible); }
    if (t2)  { (*(fWidgetResize *)(*(void ***)t2  + slot_res))(t2,  x + t2_x,  y + t2_y,  t2_w, t2_h); ApplyWidgetVisibility(t2, g_layout.mg_t2_visible); }
    if (t3)  { (*(fWidgetResize *)(*(void ***)t3  + slot_res))(t3,  x + t3_x,  y + t3_y,  t3_w, t3_h); ApplyWidgetVisibility(t3, g_layout.mg_t3_visible); }
    if (btn) { (*(fWidgetResize *)(*(void ***)btn + slot_res))(btn, x + btn_x, y + btn_y, bw,   bh);   ApplyWidgetVisibility(btn, g_layout.mg_btn_back_visible); }
}

static inline int GetGauntletFrameW(void) {
    if (g_layout.gaunt_door_frame_w != ZRH_COORD_AUTO && g_layout.gaunt_door_frame_w > 0) {
        return GauntDoorFrameW();
    }
    return SDIM_VAL(320);
}

static inline int GetGauntletFrameH(void) {
    if (g_layout.gaunt_door_frame_h != ZRH_COORD_AUTO && g_layout.gaunt_door_frame_h > 0) {
        return GauntDoorFrameH();
    }
    return SDIM_VAL(240);
}

static void *s_pCachedGauntThumb = NULL;
static int   s_thumb_cw = 0, s_thumb_ch = 0;
static void *s_thumb_last_src = NULL;
static uint32_t s_thumb_last_sig = 0;

static void bilinear_stretch_crop(
    const uint32_t *src, int src_pitch, int sx0, int sy0, int sw, int sh,
    uint32_t *dst, int dw, int dh)
{
    for (int dy = 0; dy < dh; dy++) {
        uint64_t fy_num = ((uint64_t)dy * (uint64_t)(sh > 1 ? sh - 1 : 0)) << 16;
        int fy16 = (dh > 1) ? (int)(fy_num / (uint64_t)(dh - 1)) : 0;
        int iy = sy0 + (fy16 >> 16);
        int iy1 = (iy + 1 < sy0 + sh) ? iy + 1 : iy;
        int wy = fy16 & 0xFFFF;
        int iwy = 65536 - wy;
        const uint32_t *r0 = src + iy * src_pitch;
        const uint32_t *r1 = src + iy1 * src_pitch;
        uint32_t *drow = dst + dy * dw;
        for (int dx = 0; dx < dw; dx++) {
            uint64_t fx_num = ((uint64_t)dx * (uint64_t)(sw > 1 ? sw - 1 : 0)) << 16;
            int fx16 = (dw > 1) ? (int)(fx_num / (uint64_t)(dw - 1)) : 0;
            int ix = sx0 + (fx16 >> 16);
            int ix1 = (ix + 1 < sx0 + sw) ? ix + 1 : ix;
            int wx = fx16 & 0xFFFF;
            int iwx = 65536 - wx;
            uint32_t c00 = r0[ix], c10 = r0[ix1], c01 = r1[ix], c11 = r1[ix1];
            uint32_t w00 = (uint32_t)(((uint64_t)iwx * iwy) >> 16);
            uint32_t w10 = (uint32_t)(((uint64_t)wx  * iwy) >> 16);
            uint32_t w01 = (uint32_t)(((uint64_t)iwx * wy)  >> 16);
            uint32_t w11 = 65536u - w00 - w10 - w01;
            uint32_t r  = ((((c00 >> 16) & 0xFFu) * w00 + ((c10 >> 16) & 0xFFu) * w10 + ((c01 >> 16) & 0xFFu) * w01 + ((c11 >> 16) & 0xFFu) * w11) + 32768u) >> 16;
            uint32_t gr = ((((c00 >>  8) & 0xFFu) * w00 + ((c10 >>  8) & 0xFFu) * w10 + ((c01 >>  8) & 0xFFu) * w01 + ((c11 >>  8) & 0xFFu) * w11) + 32768u) >> 16;
            uint32_t b  = ((( c00        & 0xFFu) * w00 + ( c10        & 0xFFu) * w10 + ( c01        & 0xFFu) * w01 + ( c11        & 0xFFu) * w11) + 32768u) >> 16;
            drow[dx] = 0xFF000000u | (r << 16) | (gr << 8) | b;
        }
    }
}

static void *get_cached_scaled_gaunt_thumb(void *img, int img_w, int img_h, const int *src, int fw, int fh)
{
    void **src_vt = *(void ***)img;
    if (!src_vt || IsBadReadPtr(src_vt, 0x60)) return NULL;
    typedef void (THISCALL *fMemCreate)(void *this, int w, int h);

    uint32_t *sbits = zhu_img_get_bits(img);
    if (!sbits || IsBadReadPtr(sbits, (size_t)img_w * img_h * 4)) return NULL;

    uint32_t sig = zhu_memimg_bits_changed_count(img);
    int total = img_w * img_h;
    int step = total > 16 ? total / 16 : 1;
    for (int i = 0; i < total; i += step) sig = sig * 16777619u ^ sbits[i];

    if (s_pCachedGauntThumb && s_thumb_cw == fw && s_thumb_ch == fh &&
        s_thumb_last_src == img && s_thumb_last_sig == sig) {
        return s_pCachedGauntThumb;
    }

    if (!s_pCachedGauntThumb) {
        void **app_ptr = GetAppPtr();
        if (!app_ptr || !*app_ptr) return NULL;
        fMemCtor fnMemCtor = GetMemoryImageCtor();
        if (!fnMemCtor) return NULL;
        void *mem = malloc(0x80);
        if (!mem) return NULL;
        memset(mem, 0, 0x80);
        fnMemCtor(mem, *app_ptr);
        s_pCachedGauntThumb = mem;
    }

    void **tvt = *(void ***)s_pCachedGauntThumb;
    if (!tvt || IsBadReadPtr(tvt, 0x80)) return NULL;
    if (s_thumb_cw != fw || s_thumb_ch != fh) {
        ((fMemCreate)tvt[zrh_is_vc80() ? (0x78 / 4) : (0x54 / 4)])(s_pCachedGauntThumb, fw, fh);
        s_thumb_cw = fw;
        s_thumb_ch = fh;
    }
    uint32_t *dbits = zhu_img_get_bits(s_pCachedGauntThumb);
    if (!dbits) return NULL;

    bilinear_stretch_crop(sbits, img_w, src[0], src[1], src[2], src[3], dbits, fw, fh);
    *(char *)((char *)s_pCachedGauntThumb + (zrh_is_vc80() ? 0x51 : 0x3c)) = 0;
    *(char *)((char *)s_pCachedGauntThumb + (zrh_is_vc80() ? 0x52 : 0x3d)) = 0;
    zhu_img_bits_changed(s_pCachedGauntThumb);
    *(int *)((char *)s_pCachedGauntThumb + (zrh_is_vc80() ? 0x3C : 0x18)) += 1;

    s_thumb_last_src = img;
    s_thumb_last_sig = sig;
    return s_pCachedGauntThumb;
}

__declspec(dllexport) void * const ZRH_GauntletDimsAddrs[2] = {
    (void *)&g_layout.gaunt_door_frame_w,
    (void *)&g_layout.gaunt_door_frame_h
};

__declspec(dllexport) __attribute__((noinline)) void THISCALL ZRH_DrawGauntletThumbnail(void *g, void *img, int x, int y) {
    if (!g_pfnDrawImage || !g_pfnDrawImageStretch) EnsureGraphicsFns();
    if (!g || !img) return;
    int img_w = zhu_img_width(img);
    int img_h = zhu_img_height(img);
    if (img_w <= 0 || img_h <= 0) return;

    if (g_pfnDrawImageStretch) {
        int frame_w = GetGauntletFrameW();
    int frame_h = GetGauntletFrameH();
    static int s_logged_thumb_frame = 0;
    if (!s_logged_thumb_frame) {
        s_logged_thumb_frame = 1;
        LogF("[GAUNT_RUNTIME] GauntletThumbnail frame: %dx%d", frame_w, frame_h);
    }
    int dest[4] = { x, y, frame_w, frame_h };
        int src[4]  = { 0, 0, img_w, img_h };
        int dest_w  = dest[2];
        int dest_h  = dest[3];
        if (dest_w > 0 && dest_h > 0) {
            long long lhs = (long long)img_w * dest_h;
            long long rhs = (long long)dest_w * img_h;
            if (lhs > rhs) {
                /* Source image is wider than target frame: crop width symmetrically (aspect-fill) */
                int scw = (int)(((long long)img_h * dest_w) / dest_h);
                src[0] = (img_w - scw) / 2;
                src[1] = 0;
                src[2] = scw;
                src[3] = img_h;
            } else if (lhs < rhs) {
                /* Source image is taller than target frame: crop height symmetrically (aspect-fill) */
                int sch = (int)(((long long)img_w * dest_h) / dest_w);
                src[0] = 0;
                src[1] = (img_h - sch) / 2;
                src[2] = img_w;
                src[3] = sch;
            }
        }
        int *clip = zrh_gfx_clip(g);
        int cx = clip[0], cy = clip[1];
        int cw = clip[2], ch = clip[3];
        int tx = zrh_gfx_get_trans_x(g), ty = zrh_gfx_get_trans_y(g);
        static int s_logged_gaunt_thumb = 0;
        if (s_logged_gaunt_thumb < 2) {
            s_logged_gaunt_thumb++;
            LogF("[GAUNT_RUNTIME] GauntThumb: dest={%d,%d,%d,%d} src={%d,%d,%d,%d} clip={%d,%d,%d,%d} trans={%d,%d} img=%dx%d",
                 dest[0], dest[1], dest[2], dest[3], src[0], src[1], src[2], src[3], cx, cy, cw, ch, tx, ty, img_w, img_h);
        }
        void *cached = (frame_w > 0 && frame_h > 0) ? get_cached_scaled_gaunt_thumb(img, img_w, img_h, src, frame_w, frame_h) : NULL;
        if (cached) {
            DrawImg(g, cached, x, y);
        } else {
            g_pfnDrawImageStretch(g, img, dest, src);
        }
    } else {
        DrawImg(g, img, x, y);
    }
}

typedef void *(__stdcall *ZPRGetListFn)(void *holemgr, int pri);
typedef int (__cdecl *ZEPCheckHolePrioFn)(void *holemgr, int hole_idx, int pri);

static int DrawThumbSpritesAtPriority(void *level, void *gCanvas, int pri, ZPRGetListFn pfnZprGetList) {
    void *list_obj = NULL;
    if (pri >= 0 && pri <= 4) {
        list_obj = (char *)level + pri * 12 + 4;
    } else if (pri >= 5 && pri <= 9 && pfnZprGetList) {
        list_obj = pfnZprGetList(level, pri);
    }
    if (!list_obj || IsBadReadPtr(list_obj, 8)) return 0;
    void **head = *(void ***)((char *)list_obj + 4);
    if (!head || IsBadReadPtr(head, 8)) return 0;
    int drawn = 0;
    void **node = (void **)*head;
    int guard = 0;
    while (node && node != head && guard < 256) {
        if (IsBadReadPtr(node, 0x20)) break;
        int sx = *(int *)((char *)node + 0x0C);
        int sy = *(int *)((char *)node + 0x10);
        void *simg = *(void **)((char *)node + 0x1C);
        if (simg) {
            DrawImg(gCanvas, simg, sx, sy);
            drawn++;
        }
        node = (void **)*node;
        guard++;
    }
    return drawn;
}

typedef void * (__cdecl *fThumbStrConcat)(void *out_str, const char *prefix, const void *rhs_str);
typedef void * (THISCALL *fThumbGetImage)(void *app, const void *path_str);
typedef void   (__cdecl *fThumbZumaFree)(void *ptr);

static fThumbStrConcat s_pfnThumbStrConcat = NULL;
static void          **s_ppThumbApp        = NULL;
static fThumbGetImage  s_pfnThumbGetImage  = NULL;
static fThumbZumaFree  s_pfnThumbZumaFree  = NULL;

static void * __stdcall hk_GetLevelThumbnail(const void *pLevelIdStdStr) {
    if (!pLevelIdStdStr || !s_pfnThumbStrConcat || !s_ppThumbApp) {
        return NULL;
    }
    void *app = *s_ppThumbApp;
    if (!app) return NULL;

    void *fn_gi = (void *)(uintptr_t)s_pfnThumbGetImage;
    if (!fn_gi && zrh_is_vc80()) {
        void **vt = *(void ***)app;
        if (vt && !IsBadReadPtr(vt + (0x104u / 4u), sizeof(void *))) {
            fn_gi = vt[0x104u / 4u];
        }
    }
    if (!fn_gi) return NULL;

    char raw_id[256] = {0};
    char san_id[256] = {0};
    ZHU_MsvcString san_str;
    const void *effective_id_str = pLevelIdStdStr;
    if (zhu_read_msvc_string(pLevelIdStdStr, raw_id, sizeof(raw_id)) &&
        (strchr(raw_id, '/') || strchr(raw_id, '\\') || strstr(raw_id, "..")) &&
        zhu_zcp_sanitize_thumb_id(raw_id, san_id, (int)sizeof(san_id))) {
        zhu_init_temp_msvc_string(&san_str, san_id);
        effective_id_str = &san_str;
    }

    static const char *const kThumbTiers[3] = {
        "levels/perm_thumbnails/",
        "levels/zupather_thumbnails/",
        "levels/cached_thumbnails/"
    };

    const int commit_flag = zrh_is_vc80() ? 1 : 0;
    for (int i = 0; i < 3; ++i) {
        unsigned char tmp_str[32];
        memset(tmp_str, 0, sizeof(tmp_str));
        void *constructed = s_pfnThumbStrConcat(tmp_str, kThumbTiers[i], effective_id_str);
        void *img = zhu_call_sexy_get_image(fn_gi, app, constructed ? constructed : (const void *)tmp_str, commit_flag);

        /* MSVC 7.1/8.0 std::string cleanup: capacity at +0x18 >= 16 heap-allocates buffer at +0x04 */
        unsigned int cap = *(unsigned int *)(tmp_str + 0x18);
        if (cap >= 0x10U && s_pfnThumbZumaFree) {
            void *heap_buf = *(void **)(tmp_str + 0x04);
            if (heap_buf) s_pfnThumbZumaFree(heap_buf);
        }
        if (img) return img;
    }
    return NULL;
}

static void THISCALL hk_cached_thumbnail_scale(void *g, void *img, const int *destRect, const int *srcRect) {
    if (!g_pfnDrawImage || !g_pfnDrawImageStretch) EnsureGraphicsFns();
    if (!g || !img || !g_pfnDrawImageStretch) return;

    /* Render <Sprite> / <Cutout> layers (pri=0..9, excluding pri>=10 overlays & blend modes)
     * interleaved with rotated golden skull hole(s) onto canvas before downscaling to thumbnail */
    if (!zrh_is_vc80()) {
        void *caller_ebp = (char *)img + 0x100;
        char *level = *(char **)((char *)caller_ebp + 8);
        void *gCanvas = (void *)((char *)caller_ebp - 0x1B0);
        int num_holes = level ? *(int *)(level + 0x74) : 0;

        if (level && gCanvas) {
            typedef void (THISCALL *LevelDrawHoleFn)(void *level, void *g, int hole_idx);
            void *pDH = FindPattern("55 8B EC 83 EC 10 8B 45 0C 6B C0 38 56 8D B4 08 84 00 00 00");
            LevelDrawHoleFn pfnDrawHole = (LevelDrawHoleFn)pDH;

            HMODULE hZpr = GetModuleHandleA("zumapriority.dll");
            ZPRGetListFn pfnZprGetList = NULL;
            if (hZpr) {
                pfnZprGetList = (ZPRGetListFn)(uintptr_t)GetProcAddress(hZpr, "ZPR_GetList");
                if (!pfnZprGetList) pfnZprGetList = (ZPRGetListFn)(uintptr_t)GetProcAddress(hZpr, "ZPR_GetList@8");
            }

            HMODULE hZep = GetModuleHandleA("zumaextracurve.dll");
            ZEPCheckHolePrioFn pfnCheckHolePrio = hZep ? (ZEPCheckHolePrioFn)(uintptr_t)GetProcAddress(hZep, "ZEP_CheckHolePriority") : NULL;

            int max_pri = pfnZprGetList ? 9 : 4;
            uint32_t drawn_holes_mask = 0;
            int total_sprites = 0;

            for (int pri = 0; pri <= max_pri; pri++) {
                total_sprites += DrawThumbSpritesAtPriority(level, gCanvas, pri, pfnZprGetList);
                if (pfnDrawHole && num_holes > 0 && num_holes <= 32) {
                    for (int i = 0; i < num_holes; i++) {
                        int match = pfnCheckHolePrio ? (pfnCheckHolePrio(level, i, pri) != 0) : (pri == 0);
                        if (match) {
                            pfnDrawHole(level, gCanvas, i);
                            drawn_holes_mask |= (1u << i);
                        }
                    }
                }
            }
            if (pfnDrawHole && num_holes > 0 && num_holes <= 32) {
                for (int i = 0; i < num_holes; i++) {
                    if (!(drawn_holes_mask & (1u << i))) {
                        pfnDrawHole(level, gCanvas, i);
                    }
                }
            }
            LogF("[ZRES] hk_cached_thumbnail_scale: img=%p, level=%p, num_holes=%d, sprites_drawn=%d (max_pri=%d)",
                 img, level, num_holes, total_sprites, max_pri);
        }
    }

    int img_w = zhu_img_width(img);
    int img_h = zhu_img_height(img);
    int crop_src[4] = { 0, 0, img_w, img_h };
    if (srcRect) {
        crop_src[0] = srcRect[0];
        crop_src[1] = srcRect[1];
        crop_src[2] = srcRect[2];
        crop_src[3] = srcRect[3];
    }
    if (destRect && img_w > 0 && img_h > 0 && destRect[2] > 0 && destRect[3] > 0) {
        int dest_w = destRect[2];
        int dest_h = destRect[3];
        long long lhs = (long long)img_w * dest_h;
        long long rhs = (long long)dest_w * img_h;
        if (lhs > rhs) {
            /* Source canvas is wider than thumbnail target (e.g. 16:9 -> 4:3) */
            int scw = (int)(((long long)img_h * dest_w) / dest_h);
            crop_src[0] = (img_w - scw) / 2;
            crop_src[1] = 0;
            crop_src[2] = scw;
            crop_src[3] = img_h;
        } else if (lhs < rhs) {
            /* Source canvas is taller than thumbnail target */
            int sch = (int)(((long long)img_w * dest_h) / dest_w);
            crop_src[0] = 0;
            crop_src[1] = (img_h - sch) / 2;
            crop_src[2] = img_w;
            crop_src[3] = sch;
        }
    }
    g_pfnDrawImageStretch(g, img, destRect, crop_src);
}

static void THISCALL hk_draw_gauntlet_card(void *g, void *card_img, int x, int y) {
    if (!g_pfnDrawImage || !g_pfnDrawImageStretch) EnsureGraphicsFns();
    if (!g || !card_img) return;
    void *dest_img = *(void **)((char *)g + 4);
    if (!dest_img || !g_pfnDrawImageStretch) {
        DrawImg(g, card_img, x, y);
        return;
    }
    int dest_w = zhu_img_width(dest_img);
    int dest_h = zhu_img_height(dest_img);
    int src_w  = zhu_img_width(card_img);
    int src_h  = zhu_img_height(card_img);
    if (dest_w > 0 && dest_h > 0 && src_w > 0 && src_h > 0) {
        int destRect[4] = { 0, 0, dest_w, dest_h };
        int srcRect[4]  = { 0, 0, src_w,  src_h  };
        int *clip = zrh_gfx_clip(g);
        int cx = clip[0], cy = clip[1];
        int cw = clip[2], ch = clip[3];
        int tx = zrh_gfx_get_trans_x(g), ty = zrh_gfx_get_trans_y(g);
        LogF("[GAUNT_RUNTIME] GauntCard: dest_img=%dx%d card_img=%dx%d destRect={%d,%d,%d,%d} srcRect={%d,%d,%d,%d} clip={%d,%d,%d,%d} trans={%d,%d}",
             dest_w, dest_h, src_w, src_h, destRect[0], destRect[1], destRect[2], destRect[3], srcRect[0], srcRect[1], srcRect[2], srcRect[3], cx, cy, cw, ch, tx, ty);
        g_pfnDrawImageStretch(g, card_img, destRect, srcRect);
    } else {
        DrawImg(g, card_img, x, y);
    }
}

static void PatchCall6(void *site, void *new_target, const char *name) {
    if (!site) return;
    unsigned char expected[6] = { 0xFF, 0x92, 0x88, 0x00, 0x00, 0x00 };
    if (memcmp(site, expected, 6) != 0) {
        LogF("[ZRES] PatchCall6 mismatch @ %p for %s", site, name);
        return;
    }
    DWORD old_prot;
    VirtualProtect(site, 6, PAGE_EXECUTE_READWRITE, &old_prot);
    *(unsigned char *)site = 0xE8;
    *(DWORD *)((char *)site + 1) = (DWORD)((char *)new_target - ((char *)site + 5));
    *((unsigned char *)site + 5) = 0x90;
    VirtualProtect(site, 6, old_prot, &old_prot);
    LogF("[ZRES] Patched 6-byte virtual call %s @ %p -> %p", name, site, new_target);
}

/* 1. Gauntlet Title Image Hook */
static void THISCALL hk_DrawGauntletTitle(void *g, void *img, int x, int y) {
    int rx = GauntTitleX();
    int ry = GauntTitleY();
    static int s_logged_gaunt_title = 0;
    if (!s_logged_gaunt_title) {
        s_logged_gaunt_title = 1;
        LogF("[GAUNT_RUNTIME] GauntTitle: x=%d y=%d", rx, ry);
    }
    if (!g_layout.gaunt_title_visible) return;
    DrawImg(g, img, rx, ry);
}

/* 2. Gauntlet Highscore Title Image Hook */
static void THISCALL hk_DrawGauntletHsTitle(void *g, void *img, int x, int y) {
    int rx = GauntHsTitleX();
    int ry = GauntHsTitleY();
    static int s_logged_gaunt_hstitle = 0;
    if (!s_logged_gaunt_hstitle) {
        s_logged_gaunt_hstitle = 1;
        LogF("[GAUNT_RUNTIME] GauntHsTitle: x=%d y=%d", rx, ry);
    }
    if (!g_layout.gaunt_hs_title_visible) return;
    DrawImg(g, img, rx, ry);
}

/* 3. Adventure Highscore Title Image Hook */
static void THISCALL hk_DrawAdventureHsTitle(void *g, void *img, int x, int y) {
    int rx = AdvHsTitleX();
    int ry = AdvHsTitleY();
    static int s_logged_title = 0;
    if (!s_logged_title) {
        s_logged_title = 1;
        LogF("[ADV_RUNTIME] AdvHsTitle: x=%d y=%d", rx, ry);
    }
    if (!g_layout.adv_hs_title_visible) return;
    DrawImg(g, img, rx, ry);
}

/* 4. Gauntlet Highscore Scores DrawString Hook */
static void THISCALL hk_DrawGauntletScore(void *g, void *str, int x, int y) {
    EnsureGraphicsFns();
    int diff = (y >= 70) ? (y - 70) : 0;
    int base_y = GauntHsBaseY();
    int real_y;
    if (g_layout.gaunt_hs_spacing != ZRH_COORD_AUTO && g_layout.gaunt_hs_spacing > 0 && g_layout.gaunt_hs_spacing != 18) {
        int row = (diff + 7) / 14;
        real_y = base_y + row * GauntHsSpacing();
    } else {
        real_y = base_y + SDIM_VAL(diff);
    }

    int real_x;
    if (g_layout.gaunt_hs_scores_x != ZRH_COORD_AUTO && g_layout.gaunt_hs_scores_x != 575) {
        real_x = GauntHsScoresX();
    } else if (g_layout.gaunt_hs_title_x != ZRH_COORD_AUTO) {
        /* Adaptively align to the right edge of 'SCORES' on gaunthighscore.gif */
        real_x = GauntHsTitleX() + SDIM_VAL(185) - 44;
    } else {
        real_x = GauntHsScoresX();
    }
        static int s_logged_gaunt_score = 0;
    if (!s_logged_gaunt_score) {
        s_logged_gaunt_score = 1;
        LogF("[GAUNT_RUNTIME] GauntHsScore: x=%d y=%d", real_x, real_y);
    }
    if (!g_layout.gaunt_hs_scores_visible) return;
    if (g_pfnDrawString) g_pfnDrawString(g, str, real_x, real_y);
}

/* 5. Gauntlet Highscore Names DrawString Hook */
static void THISCALL hk_DrawGauntletName(void *g, void *str, int x, int y) {
    EnsureGraphicsFns();
    int diff = (y >= 70) ? (y - 70) : 0;
    int base_y = GauntHsBaseY();
    int real_y;
    if (g_layout.gaunt_hs_spacing != ZRH_COORD_AUTO && g_layout.gaunt_hs_spacing > 0 && g_layout.gaunt_hs_spacing != 18) {
        int row = (diff + 7) / 14;
        real_y = base_y + row * GauntHsSpacing();
    } else {
        real_y = base_y + SDIM_VAL(diff);
    }

    int real_x;
    if (g_layout.gaunt_hs_names_x != ZRH_COORD_AUTO && g_layout.gaunt_hs_names_x != 445) {
        real_x = GauntHsNamesX();
    } else if (g_layout.gaunt_hs_title_x != ZRH_COORD_AUTO) {
        /* Synchronously track Gauntlet Highscore Title */
        real_x = GauntHsTitleX() + SDIM_VAL(11);
    } else {
        real_x = GauntHsNamesX();
    }
        static int s_logged_gaunt_name = 0;
    if (!s_logged_gaunt_name) {
        s_logged_gaunt_name = 1;
        LogF("[GAUNT_RUNTIME] GauntHsName: x=%d y=%d", real_x, real_y);
    }
    if (!g_layout.gaunt_hs_names_visible) return;
    if (g_pfnDrawString) g_pfnDrawString(g, str, real_x, real_y);
}

/* 6. Adventure Highscore Scores DrawString Hook */
static void THISCALL hk_DrawAdventureScore(void *g, void *str, int x, int y) {
    EnsureGraphicsFns();
    int diff = (y >= 70) ? (y - 70) : 0;
    int base_y = AdvHsBaseY();
    int real_y;
    if (g_layout.adv_hs_spacing != ZRH_COORD_AUTO && g_layout.adv_hs_spacing > 0 && g_layout.adv_hs_spacing != 18) {
        int row = (diff + 7) / 14;
        real_y = base_y + row * AdvHsSpacing();
    } else {
        real_y = base_y + SDIM_VAL(diff);
    }

    int real_x;
    if (g_layout.adv_hs_scores_x != ZRH_COORD_AUTO && g_layout.adv_hs_scores_x != 575 && g_layout.adv_hs_scores_x != 959) {
        real_x = AdvHsScoresX();
    } else {
        /* Adaptively align to the right edge of 'SCORES' on advhighscore.gif */
        if (g_layout.adv_labels_space_w == 1200) {
            real_x = AdvHsTitleX() + 229 - 44;
        } else if (g_layout.adv_hs_title_x != ZRH_COORD_AUTO) {
            real_x = AdvHsTitleX() + SDIM_VAL(163) - 44;
        } else {
            real_x = AdvHsScoresX();
        }
    }
    static int s_logged_score = 0;
    if (!s_logged_score) {
        s_logged_score = 1;
        LogF("[ADV_RUNTIME] AdvHsScore: x=%d y=%d", real_x, real_y);
    }
    if (!g_layout.adv_hs_scores_visible) return;
    if (g_pfnDrawString) g_pfnDrawString(g, str, real_x, real_y);
}

/* 7. Adventure Highscore Names DrawString Hook */
static void THISCALL hk_DrawAdventureName(void *g, void *str, int x, int y) {
    EnsureGraphicsFns();
    int diff = (y >= 70) ? (y - 70) : 0;
    int base_y = AdvHsBaseY();
    int real_y;
    if (g_layout.adv_hs_spacing != ZRH_COORD_AUTO && g_layout.adv_hs_spacing > 0 && g_layout.adv_hs_spacing != 18) {
        int row = (diff + 7) / 14;
        real_y = base_y + row * AdvHsSpacing();
    } else {
        real_y = base_y + SDIM_VAL(diff);
    }

    int real_x;
    if (g_layout.adv_hs_names_x != ZRH_COORD_AUTO && g_layout.adv_hs_names_x != 470 && g_layout.adv_hs_names_x != 811) {
        real_x = AdvHsNamesX();
    } else {
        if (g_layout.adv_labels_space_w == 1200) {
            real_x = AdvHsTitleX() + 20;
        } else if (g_layout.adv_hs_title_x != ZRH_COORD_AUTO) {
            real_x = AdvHsTitleX() + SDIM_VAL(14);
        } else {
            real_x = AdvHsNamesX();
        }
    }
    static int s_logged_name = 0;
    if (!s_logged_name) {
        s_logged_name = 1;
        LogF("[ADV_RUNTIME] AdvHsName: x=%d y=%d", real_x, real_y);
    }
    if (!g_layout.adv_hs_names_visible) return;
    if (g_pfnDrawString) g_pfnDrawString(g, str, real_x, real_y);
}

/* 8. Gauntlet InfoBox DrawStringWordWrap Hook */
static void THISCALL hk_GauntletWordWrap(void *g, void *font, int *rect, void *str, int line_spacing, int max_lines) {
    if (rect) {
        rect[0] = GauntInfoBoxX();
        rect[1] = GauntInfoBoxY();
        rect[2] = (g_layout.gaunt_labels_space_w == 1200) ? 150 : GauntInfoBoxW(); /* keep canonical width so unscaled font wraps identically */
        rect[3] = GauntInfoBoxH();
    }
    int ls = (g_layout.gaunt_infobox_line_spacing != ZRH_COORD_AUTO && g_layout.gaunt_infobox_line_spacing > 0) ? GauntInfoBoxLineSpacing() : line_spacing;
    void **vtable = *(void ***)g;
    fDrawStringWordWrap orig = (fDrawStringWordWrap)(vtable[zrh_vt_word_wrap()]);
    orig(g, font, rect, str, ls, max_lines);
}

/* 9. Adventure InfoBox DrawStringWordWrap Hook */
static void THISCALL hk_AdventureWordWrap(void *g, void *font, int *rect, void *str, int line_spacing, int max_lines) {
    if (rect) {
        rect[0] = AdvInfoBoxX();
        rect[1] = AdvInfoBoxY();
        rect[2] = (g_layout.adv_labels_space_w == 1200) ? 150 : AdvInfoBoxW(); /* keep canonical width so unscaled font wraps identically */
        rect[3] = AdvInfoBoxH();
    }
    int ls = (g_layout.adv_infobox_line_spacing != ZRH_COORD_AUTO && g_layout.adv_infobox_line_spacing > 0) ? AdvInfoBoxLineSpacing() : line_spacing;
    static int s_logged_info = 0;
    if (!s_logged_info && rect) {
        s_logged_info = 1;
        LogF("[ADV_RUNTIME] AdvInfoBox: x=%d y=%d w=%d h=%d ls=%d", rect[0], rect[1], rect[2], rect[3], ls);
    }
    void **vtable = *(void ***)g;
    fDrawStringWordWrap orig = (fDrawStringWordWrap)(vtable[zrh_vt_word_wrap()]);
    orig(g, font, rect, str, ls, max_lines);
}

static void THISCALL hk_DrawHappyEnding(void *g, void *img, int x, int y);

static void THISCALL hk_gauntlet_resize(void *this, int x, int y, int w, int h) {
    WidgetResize(this, x, y, w, h);

    PopulateGauntletDoors(this);

    uint32_t wb = zrh_wb();
    void *btn_next     = *(void **)((char *)this + 0x5C + wb);
    void *btn_back     = *(void **)((char *)this + 0x60 + wb);
    void *btn_play     = *(void **)((char *)this + 0x64 + wb);
    void *btn_mainmenu = *(void **)((char *)this + 0x68 + wb);
    void *btn_practice = *(void **)((char *)this + 0x6C + wb);
    void *btn_survival = *(void **)((char *)this + 0x70 + wb);

    static int s_logged_gaunt_buttons = 0;
    if (!s_logged_gaunt_buttons) {
        s_logged_gaunt_buttons = 1;
        CheckGauntBounds("BtnBack", GauntBtnBackX(), GauntBtnBackY());
        CheckGauntBounds("BtnPlay", GauntBtnPlayX(), GauntBtnPlayY());
        CheckGauntBounds("BtnNext", GauntBtnNextX(), GauntBtnNextY());
        CheckGauntBounds("BtnMainMenu", GauntBtnMainMenuX(), GauntBtnMainMenuY());
        CheckGauntBounds("BtnSurvival", GauntBtnSurvivalX(), GauntBtnSurvivalY());
        CheckGauntBounds("BtnPractice", GauntBtnPracticeX(), GauntBtnPracticeY());
        LogF("[GAUNT_RUNTIME] BtnBack: x=%d y=%d", GauntBtnBackX(), GauntBtnBackY());
        LogF("[GAUNT_RUNTIME] BtnPlay: x=%d y=%d", GauntBtnPlayX(), GauntBtnPlayY());
        LogF("[GAUNT_RUNTIME] BtnNext: x=%d y=%d", GauntBtnNextX(), GauntBtnNextY());
        LogF("[GAUNT_RUNTIME] BtnMainMenu: x=%d y=%d", GauntBtnMainMenuX(), GauntBtnMainMenuY());
        LogF("[GAUNT_RUNTIME] BtnSurvival: x=%d y=%d", GauntBtnSurvivalX(), GauntBtnSurvivalY());
        LogF("[GAUNT_RUNTIME] BtnPractice: x=%d y=%d", GauntBtnPracticeX(), GauntBtnPracticeY());
    }

    size_t slot_res = zrh_vt_resize();
    if (btn_back) {
        (*(fWidgetResize *)(*(void ***)btn_back + slot_res))(btn_back, x + GauntBtnBackX(), y + GauntBtnBackY(), *zrh_w_w_ptr(btn_back), *zrh_w_h_ptr(btn_back));
        ApplyWidgetVisibility(btn_back, g_layout.gaunt_btn_back_visible);
    }
    if (btn_play) {
        (*(fWidgetResize *)(*(void ***)btn_play + slot_res))(btn_play, x + GauntBtnPlayX(), y + GauntBtnPlayY(), *zrh_w_w_ptr(btn_play), *zrh_w_h_ptr(btn_play));
        ApplyWidgetVisibility(btn_play, g_layout.gaunt_btn_play_visible);
    }
    if (btn_next) {
        (*(fWidgetResize *)(*(void ***)btn_next + slot_res))(btn_next, x + GauntBtnNextX(), y + GauntBtnNextY(), *zrh_w_w_ptr(btn_next), *zrh_w_h_ptr(btn_next));
        ApplyWidgetVisibility(btn_next, g_layout.gaunt_btn_next_visible);
    }
    if (btn_mainmenu) {
        (*(fWidgetResize *)(*(void ***)btn_mainmenu + slot_res))(btn_mainmenu, x + GauntBtnMainMenuX(), y + GauntBtnMainMenuY(), *zrh_w_w_ptr(btn_mainmenu), *zrh_w_h_ptr(btn_mainmenu));
        ApplyWidgetVisibility(btn_mainmenu, g_layout.gaunt_btn_mainmenu_visible);
    }
    if (btn_survival) {
        (*(fWidgetResize *)(*(void ***)btn_survival + slot_res))(btn_survival, x + GauntBtnSurvivalX(), y + GauntBtnSurvivalY(), *zrh_w_w_ptr(btn_survival), *zrh_w_h_ptr(btn_survival));
        ApplyWidgetVisibility(btn_survival, g_layout.gaunt_btn_survival_visible);
    }
    if (btn_practice) {
        (*(fWidgetResize *)(*(void ***)btn_practice + slot_res))(btn_practice, x + GauntBtnPracticeX(), y + GauntBtnPracticeY(), *zrh_w_w_ptr(btn_practice), *zrh_w_h_ptr(btn_practice));
        ApplyWidgetVisibility(btn_practice, g_layout.gaunt_btn_practice_visible);
    }
}

static void THISCALL hk_adventure_resize(void *this, int x, int y, int w, int h) {
    WidgetResize(this, x, y, w, h);

    PopulateAdventureDoors(this);

    uint32_t wb = zrh_wb();
    void *btn_mainmenu = *(void **)((char *)this + 0x5C + wb);
    void *btn_play     = *(void **)((char *)this + 0x60 + wb);

    static int s_logged_buttons = 0;
    if (!s_logged_buttons) {
        s_logged_buttons = 1;
        LogF("[ADV_RUNTIME] BtnMainMenu: x=%d y=%d", AdvBtnMainMenuX(), AdvBtnMainMenuY());
        LogF("[ADV_RUNTIME] BtnPlay: x=%d y=%d", AdvBtnPlayX(), AdvBtnPlayY());
    }

    char vis_mm = (x == 0 && g_layout.adv_btn_mainmenu_visible) ? 1 : 0;
    char vis_pl = (x == 0 && g_layout.adv_btn_play_visible) ? 1 : 0;
    size_t slot_res = zrh_vt_resize();
    int off_dirty = zrh_off_dirty();
    int off_vis   = zrh_off_visible();
    if (btn_mainmenu) {
        (*(fWidgetResize *)(*(void ***)btn_mainmenu + slot_res))(btn_mainmenu, x + AdvBtnMainMenuX(), y + AdvBtnMainMenuY(), *zrh_w_w_ptr(btn_mainmenu), *zrh_w_h_ptr(btn_mainmenu));
        *(char *)((char *)btn_mainmenu + off_dirty) = vis_mm;
        *(char *)((char *)btn_mainmenu + off_vis)   = vis_mm;
        if (!g_layout.adv_btn_mainmenu_visible) ApplyWidgetVisibility(btn_mainmenu, 0);
    }
    if (btn_play) {
        (*(fWidgetResize *)(*(void ***)btn_play + slot_res))(btn_play, x + AdvBtnPlayX(), y + AdvBtnPlayY(), *zrh_w_w_ptr(btn_play), *zrh_w_h_ptr(btn_play));
        *(char *)((char *)btn_play + off_dirty) = vis_pl;
        *(char *)((char *)btn_play + off_vis)   = vis_pl;
        if (!g_layout.adv_btn_play_visible) ApplyWidgetVisibility(btn_play, 0);
    }
}

static void GetActiveScreenOrigin(int W, int H, int *out_xo, int *out_yo) {
    void **app_ptr = GetAppPtr();
    void *app = (app_ptr && *app_ptr) ? *app_ptr : NULL;
    void *board = zrh_app_board(app);
    void *help = zrh_app_help(app);
    void *credits = zrh_app_credits(app);

    if ((board != NULL && help == NULL) || credits != NULL) {
        if (out_xo) *out_xo = 0;
        if (out_yo) *out_yo = 0;
    } else {
        int xo = 0, yo = 0;
        Offsets(W, H, &xo, &yo, NULL, NULL);
        if (out_xo) *out_xo = xo;
        if (out_yo) *out_yo = yo;
    }
}

static BYTE ClampPushInt8(int val, const char *name) {
    if (val < 0) {
        LogF("[HELP_LAYOUT][WARN] %s clamped from %d to 0", name, val);
        return 0;
    }
    if (val > 127) {
        LogF("[HELP_LAYOUT][WARN] %s clamped from %d to 127", name, val);
        return 127;
    }
    return (BYTE)val;
}

static DWORD FloatToDwordBits(float f) {
    DWORD dw = 0;
    memcpy(&dw, &f, sizeof(dw));
    return dw;
}

static void THISCALL hk_dialog_virtual_resize(void *this, int x, int y, int w, int h) {
    int is_dev_dlg = 0;
    if (this) {
        if (zrh_is_vc80()) {
            is_dev_dlg = (*(int *)((char *)this + 0x90) == 999 || *(int *)((char *)this + 0x13C) == 999);
        } else {
            is_dev_dlg = (*(int *)((char *)this + 0x100) == 999);
        }
    }
    if (is_dev_dlg) {
        int W = g_W > 0 ? g_W : TARGET_W;
        int H = g_H > 0 ? g_H : TARGET_H;
        int xo = 0, yo = 0;
        GetActiveScreenOrigin(W, H, &xo, &yo);

        x = (W - w) / 2 - xo;
        y = (H - h) / 2 - yo;
        if (w > 0 && w <= W) {
            if (x + xo < 0) x = -xo;
            if (x + xo + w > W) x = W - w - xo;
        }
        int raw_min_top = (g_layout.dev_dialog_min_top != ZRH_COORD_AUTO) ? g_layout.dev_dialog_min_top : 14;
        int min_top = raw_min_top - yo;
        if (h > 0 && h <= H && y + yo + h > H) y = H - h - yo;
        if (y < min_top) y = min_top;
    }
    if (g_orig_DialogVirtualResize) {
        g_orig_DialogVirtualResize(this, x, y, w, h);
    } else {
        { fWidgetResize fn = GetDialogResizeFn(); if (fn) fn(this, x, y, w, h); }
    }
}

static void THISCALL hk_setup_dialog_resize(void *this, int x, int y, int w, int h) {
    (void)x; (void)y;
    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;

    if (w > 0 && h > 0) {
        int xo = 0, yo = 0;
        GetActiveScreenOrigin(W, H, &xo, &yo);
        x = (W - w) / 2 - xo;
        y = (H - h) / 2 - yo;
        if (w <= W) {
            if (x + xo < 0) x = -xo;
            if (x + xo + w > W) x = W - w - xo;
        }
        int raw_min_top = (g_layout.dialog_min_top != ZRH_COORD_AUTO) ? g_layout.dialog_min_top : 14;
        int min_top = raw_min_top - yo;
        if (h <= H && y + yo + h > H) y = H - h - yo;
        if (y < min_top) y = min_top;
    }
    void **vt = *(void ***)this;
    fWidgetResize resize = (fWidgetResize)vt[zrh_vt_resize()];
    resize(this, x, y, w, h);
}

static fWidgetResize g_orig_LoadingScreenResize = NULL;
static void THISCALL hk_loading_screen_resize(void *this, int x, int y, int w, int h) {
    (void)x; (void)y; (void)w; (void)h;
    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;
    int xo = 0, yo = 0, cw = W, ch = H;
    Offsets(W, H, &xo, &yo, &cw, &ch);

    if (g_orig_LoadingScreenResize) {
        g_orig_LoadingScreenResize(this, 0, 0, cw, ch);
    }
}

static fWidgetResize g_orig_HelpResize = NULL;

typedef void (THISCALL *fBoardMouseDown)(void *this, int x, int y, int btnCount);
static fBoardMouseDown g_orig_BoardMouseDown = NULL;

static void THISCALL hk_board_mousedown(void *this, int x, int y, int btnCount) {
    /* VC80 ProcessDeferredMessages dispatches WM_MBUTTONDOWN with btnCount=+3 (or -3 on double-click),
     * which Board::MouseDown treats as >= 0 (fire ball). Suppress middle mouse clicks on Board so
     * VC80 matches VC70 behavior and DevVIP middle-click never fires a ball. */
    if (btnCount == 3 || btnCount == -3) return;
    void **app_ptr = GetAppPtr();
    void *app = (app_ptr && *app_ptr) ? *app_ptr : NULL;
    if (app && !IsBadReadPtr(app, zrh_is_vc80() ? (0x600u + zrh_ab()) : 0x5F8u) &&
        zrh_app_help(app) != NULL) {
        return;
    }
    if (g_orig_BoardMouseDown) g_orig_BoardMouseDown(this, x, y, btnCount);
}

typedef void (*fDrawCheckbox)(void *g, void *text, void *cb);
static fDrawCheckbox g_orig_DrawCheckbox = NULL;

static void hk_draw_checkbox(void *g, void *text, void *cb) {
    if (!cb || !g_orig_DrawCheckbox) return;
    int xo = ZRES_Api.off[0];
    int yo = ZRES_Api.off[1];
    if (xo == 0 && yo == 0) {
        g_orig_DrawCheckbox(g, text, cb);
        return;
    }

    int *px = zrh_w_x_ptr(cb);
    int *py = zrh_w_y_ptr(cb);
    *px += xo;
    *py += yo;

    g_orig_DrawCheckbox(g, text, cb);

    *px -= xo;
    *py -= yo;
}

static void THISCALL hk_help_resize(void *this, int x, int y, int w, int h) {
    (void)x; (void)y; (void)w; (void)h;
    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;

    int xo = 0, yo = 0, cw = W, ch = H;
    Offsets(W, H, &xo, &yo, &cw, &ch);
    float s = (float)ch / 480.0f;

    /* HelpScreen renders in the centered 4:3 region (WidgetManager applies ZRES_Api.off). */
    if (g_orig_HelpResize) {
        g_orig_HelpResize(this, 0, 0, cw, ch);
    }

    uint32_t wb = zrh_wb();
    size_t slot_res = zrh_vt_resize();

    /* Resize w4 background backing to full 4:3 content frame */
    void *w4 = *(void **)((char *)this + 0x6C + wb);
    if (w4) {
        void **vt = *(void ***)w4;
        ((fWidgetResize)vt[slot_res])(w4, 0, 0, cw, ch);
    }

    /* Align tutorial child widgets w1, w2, w3 with scaled helpfront cutouts */
    void *w1 = *(void **)((char *)this + 0x60 + wb);
    if (w1) {
        void **vt = *(void ***)w1;
        ((fWidgetResize)vt[slot_res])(w1,
            (int)(10.0f * s + 0.5f), (int)(25.0f * s + 0.5f),
            (int)(305.0f * s + 0.5f), (int)(220.0f * s + 0.5f));
    }

    void *w2 = *(void **)((char *)this + 0x64 + wb);
    if (w2) {
        void **vt = *(void ***)w2;
        ((fWidgetResize)vt[slot_res])(w2,
            (int)(325.0f * s + 0.5f), (int)(25.0f * s + 0.5f),
            (int)(305.0f * s + 0.5f), (int)(220.0f * s + 0.5f));
    }

    void *w3 = *(void **)((char *)this + 0x68 + wb);
    if (w3) {
        void **vt = *(void ***)w3;
        ((fWidgetResize)vt[slot_res])(w3,
            (int)(10.0f * s + 0.5f), (int)(255.0f * s + 0.5f),
            (int)(620.0f * s + 0.5f), (int)(160.0f * s + 0.5f));
    }

    /* Position Done button: DialogButton.jpg is unscaled 48px tall; clamp inside viewport */
    void *done_btn = *(void **)((char *)this + 0x74 + wb);
    int done_y = ch - 48;
    if (done_y < 0) done_y = 0;
    if (done_btn) {
        int btnH = *zrh_w_h_ptr(done_btn);
        if (btnH <= 0 || btnH > 48) btnH = 48;
        if (g_layout.help_done_btn_h != ZRH_COORD_AUTO &&
            g_layout.help_done_btn_h > 0 && g_layout.help_done_btn_h <= 48) {
            btnH = g_layout.help_done_btn_h;
        }
        int btnW = (g_layout.help_done_btn_w != ZRH_COORD_AUTO && g_layout.help_done_btn_w > 0)
                   ? g_layout.help_done_btn_w : (int)(150.0f * s + 0.5f);
        int btnX = (g_layout.help_done_btn_x != ZRH_COORD_AUTO && g_layout.help_done_btn_x >= 0)
                   ? g_layout.help_done_btn_x : (cw - btnW - (int)(10.0f * s + 0.5f));
        done_y = (g_layout.help_done_btn_y != ZRH_COORD_AUTO && g_layout.help_done_btn_y >= 0)
                 ? g_layout.help_done_btn_y : (ch - btnH);
        if (done_y + btnH > ch) done_y = ch - btnH;
        if (done_y < 0) done_y = 0;
        void **vt = *(void ***)done_btn;
        ((fWidgetResize)vt[slot_res])(done_btn, btnX, done_y, btnW, btnH);
    }

    /* Position "Don't show this screen at startup" checkbox */
    void *cb = *(void **)((char *)this + 0x70 + wb);
    if (cb) {
        int cbW = *zrh_w_w_ptr(cb);
        int cbH = *zrh_w_h_ptr(cb);
        int cbX = (g_layout.help_checkbox_x != ZRH_COORD_AUTO && g_layout.help_checkbox_x >= 0)
                  ? g_layout.help_checkbox_x : (int)(14.0f * s + 0.5f);
        int cbY = (g_layout.help_checkbox_y != ZRH_COORD_AUTO && g_layout.help_checkbox_y >= 0)
                  ? g_layout.help_checkbox_y : done_y;
        if (cbH > 0 && cbY + cbH > ch) cbY = ch - cbH;
        if (cbY < 0) cbY = 0;
        void **vt = *(void ***)cb;
        ((fWidgetResize)vt[slot_res])(cb, cbX, cbY, cbW, cbH);
    }
}

static void *FindPatternLiveRam(const char *pattern);
#undef FindPattern
__declspec(dllexport) __attribute__((noinline, regparm(1))) void *ZRH_FindPattern(const char *pattern) {
#define FindPattern ZRH_FindPattern
    return FindPatternLiveRam(pattern);
}

static void *FindPatternLiveRam(const char *pattern) {
    char *base = (char *)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);

    unsigned char pat_bytes[128];
    char pat_mask[128];
    size_t pat_len = 0;
    const char *p = pattern;
    while (*p && pat_len < 128) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (*p == '?') {
            pat_bytes[pat_len] = 0;
            pat_mask[pat_len] = '?';
            pat_len++;
            if (*(p + 1) == '?') p += 2;
            else p++;
        } else {
            char hex[3] = { p[0], p[1], 0 };
            pat_bytes[pat_len] = (unsigned char)strtoul(hex, NULL, 16);
            pat_mask[pat_len] = 'x';
            pat_len++;
            p += 2;
        }
    }
    if (pat_len == 0) return NULL;

    for (WORD s = 0; s < nt->FileHeader.NumberOfSections; s++) {
        if (!(sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        unsigned char *sec_data = (unsigned char *)(base + sec[s].VirtualAddress);
        DWORD sec_size = sec[s].Misc.VirtualSize;
        if (sec_size == 0) sec_size = sec[s].SizeOfRawData;
        if (sec_size < pat_len) continue;

        for (DWORD i = 0; i <= sec_size - pat_len; i++) {
            int found = 1;
            for (size_t j = 0; j < pat_len; j++) {
                if (pat_mask[j] == 'x' && sec_data[i + j] != pat_bytes[j]) {
                    found = 0;
                    break;
                }
            }
            if (found) return (void *)(sec_data + i);
        }
    }
    return NULL;
}

static void *FindVTableSlot(void *func_ptr) {
    char *base = (char *)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    unsigned char *rdata_data = NULL;
    DWORD rdata_size = 0;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (memcmp(sec[i].Name, ".rdata", 6) == 0) {
            rdata_data = (unsigned char *)(base + sec[i].VirtualAddress);
            rdata_size = sec[i].Misc.VirtualSize;
            break;
        }
    }
    if (!rdata_data || rdata_size < 4) return NULL;

    DWORD target = (DWORD)func_ptr;
    for (DWORD i = 0; i <= rdata_size - 4; i += 4) {
        if (*(DWORD *)(rdata_data + i) == target) {
            return (void *)(rdata_data + i);
        }
    }
    return NULL;
}

__attribute__((unused)) static float s_zero = 0.0f;
static float s_star_max_y = 0.0f;
static double g_vc80_star_kill_max_y = 0.0;
static double g_vc80_eye_idle[4];
static float  g_vc80_help_w2_shot_y = 0.0f;
static float  g_vc80_help_w2_shot_x = 0.0f;
static float  g_vc80_help_w2_reset_y = 0.0f;
static float  g_vc80_complete_sparkle_y = 0.0f;

static unsigned char s_trampoline_FillRect[16];
typedef void (THISCALL *fFillRect)(void *g, int x, int y, int w, int h);
static fFillRect g_orig_FillRect = (fFillRect)s_trampoline_FillRect;

static void THISCALL hk_FillRect(void *g, int x, int y, int w, int h) {
    int W = TARGET_W;
    int H = TARGET_H;

    /* Detect any fullscreen / near-fullscreen fill (covers vanilla screen 640x480 or content box) */
    if (x <= 0 && y <= 0 && w >= 500 && h >= 380) {
        if (g) {
            unsigned char saved_trans[8];
            int saved_clip[4];
            int *clip = zrh_gfx_clip(g);
            memcpy(saved_trans, (char *)g + 0x08, sizeof(saved_trans));
            memcpy(saved_clip, clip, sizeof(saved_clip));

            /* Fill whole window without translation and clipping restrictions */
            zrh_gfx_set_trans(g, 0, 0);
            clip[0] = 0;
            clip[1] = 0;
            clip[2] = W;
            clip[3] = H;

            g_orig_FillRect(g, 0, 0, W, H);

            /* Restore translation and clip */
            memcpy((char *)g + 0x08, saved_trans, sizeof(saved_trans));
            memcpy(clip, saved_clip, sizeof(saved_clip));
            return;
        }
    }
    g_orig_FillRect(g, x, y, w, h);
}

static void InstallFillRectHook(void) {
    static int s_done = 0;
    if (s_done) return;
    s_done = 1;
    void *target = zrh_is_vc80()
        ? ((P && P->fillrect) ? P->fillrect : NULL)
        : FindPattern("55 8B EC 83 EC 20 56 8B F1 8B 46 2C 85 C0 74 44");
    if (!target) return;
    const unsigned char *tp = (const unsigned char *)target;
    int ok_6 = (tp[0] == 0x55 && tp[1] == 0x8B && tp[2] == 0xEC && tp[3] == 0x83 && tp[4] == 0xEC) ||
               (tp[0] == 0x83 && tp[1] == 0xEC && tp[3] == 0x56 && tp[4] == 0x8B && tp[5] == 0xF1);
    if (!ok_6) {
        g_orig_FillRect = (fFillRect)target;
        LogF("[ZRES] InstallFillRectHook: unexpected prologue at %p; leaving unhooked", target);
        return;
    }
    DWORD old_prot;
    VirtualProtect(s_trampoline_FillRect, sizeof(s_trampoline_FillRect), PAGE_EXECUTE_READWRITE, &old_prot);
    memcpy(s_trampoline_FillRect, target, 6);
    s_trampoline_FillRect[6] = 0xE9;
    *(int *)(s_trampoline_FillRect + 7) = (int)((uintptr_t)target + 6 - ((uintptr_t)s_trampoline_FillRect + 11));

    VirtualProtect(target, 6, PAGE_EXECUTE_READWRITE, &old_prot);
    unsigned char *p = (unsigned char *)target;
    p[0] = 0xE9; /* jmp hk_FillRect */
    *(int *)(p + 1) = (int)((uintptr_t)hk_FillRect - ((uintptr_t)target + 5));
    p[5] = 0x90; /* nop */
    VirtualProtect(target, 6, old_prot, &old_prot);
    LogF("[ZRES] Hooked Graphics::FillRect @ %p -> %p", target, hk_FillRect);
}

typedef void (THISCALL *fGfxCtorSingle)(void *g, void *img);
static fGfxCtorSingle g_orig_LevelBgGfxCtor = NULL;

static void THISCALL hk_LevelBgGraphics(void *g, void *img) {
    if (g_orig_LevelBgGfxCtor) {
        g_orig_LevelBgGfxCtor(g, img);
    }
    if (g && (g_orig_FillRect != (fFillRect)s_trampoline_FillRect || s_trampoline_FillRect[0] != 0 || (P && P->fillrect))) {
        int w = img ? zhu_img_width(img)  : (g_W > 0 ? g_W : TARGET_W);
        int h = img ? zhu_img_height(img) : (g_H > 0 ? g_H : TARGET_H);
        if (w <= 0) w = TARGET_W;
        if (h <= 0) h = TARGET_H;

        /* Force pure opaque black color on graphics context */
        int *col = zrh_gfx_color(g);
        col[0] = 0;   /* Red */
        col[1] = 0;   /* Green */
        col[2] = 0;   /* Blue */
        col[3] = 255; /* Alpha */

        if (g_orig_FillRect == (fFillRect)s_trampoline_FillRect && s_trampoline_FillRect[0] == 0) {
            FillBlack((unsigned char *)g, 0, 0, w, h);
        } else {
            g_orig_FillRect(g, 0, 0, w, h);
        }
        LogF("[ZRES] hk_LevelBgGraphics: Pre-cleared mBackground (%p) to opaque black (%dx%d)", img, w, h);
    }
}

static void THISCALL hk_DrawCongratsTitle(void *board, void *g, int y, void *str) {
    (void)y;
    int W = g_W > 0 ? g_W : TARGET_W;
    int delta_x = (W - 640) / 2;
    int title_y = g_layout.congrats_title_y;
    if (title_y <= 0) title_y = 120;

    if (g) {
        zrh_gfx_add_trans(g, -delta_x, 0);
    }

    void **vt = *(void ***)board;
    typedef void (THISCALL *fDrawCentered)(void *b, void *gfx, int yy, void *s);
    fDrawCentered orig = (fDrawCentered)vt[zrh_vt_write_centered()];
    orig(board, g, title_y, str);

    if (g) {
        zrh_gfx_add_trans(g, delta_x, 0);
    }
}

static void * THISCALL hk_DrawCongratsTitle_vc80(void *board, void *out_rect, void *g, int y, void *str) {
    (void)y;
    int W = g_W > 0 ? g_W : TARGET_W;
    int delta_x = (W - 640) / 2;
    int title_y = g_layout.congrats_title_y;
    if (title_y <= 0) title_y = 120;

    if (g) {
        zrh_gfx_add_trans(g, -delta_x, 0);
    }

    void **vt = *(void ***)board;
    typedef void * (THISCALL *fDrawCenteredVc80)(void *b, void *out_r, void *gfx, int yy, void *s);
    fDrawCenteredVc80 orig = (fDrawCenteredVc80)vt[zrh_vt_write_centered()];
    void *res = orig(board, out_rect, g, title_y, str);

    if (g) {
        zrh_gfx_add_trans(g, delta_x, 0);
    }
    return res;
}

static void (THISCALL *g_orig_DrawCongratulations)(void *this, void *g) = NULL;

static void THISCALL hk_DrawCongratulations(void *this, void *g) {
    int W = g_W > 0 ? g_W : TARGET_W;
    int H = g_H > 0 ? g_H : TARGET_H;
    int delta_x = (W - 640) / 2;
    int delta_y = (H - 480) / 2;

    if (g) {
        zrh_gfx_add_trans(g, delta_x, delta_y);
    }

    if (g_orig_DrawCongratulations) g_orig_DrawCongratulations(this, g);

    if (g) {
        zrh_gfx_add_trans(g, -delta_x, -delta_y);
    }
}

/* ========================================================
   ZumaTestingKit Repositioning Wrapper (AdvTemple 5 / Stage 13)
   Compensates for +xo / +yo in ZTK when custom resolution is active.
   Zero modifications to zumatestingkit.dll.
   ======================================================== */
typedef void (__cdecl *fZTK_DrawTemple5)(void *mapScreen, void *graphics);
typedef int  (__cdecl *fZTK_CheckDoor5Hit)(void *mapScreen, int mouseX, int mouseY, int vanilla_hit);
typedef int  (__cdecl *fZTK_CheckDoor5Click)(void *mapScreen, int mouseX, int mouseY);
typedef void (__cdecl *fZTK_DrawStage13Banner)(void *mapScreen, void *graphics);

static fZTK_DrawTemple5        g_orig_ZTK_DrawTemple5 = NULL;
static fZTK_CheckDoor5Hit      g_orig_ZTK_CheckDoor5Hit = NULL;
static fZTK_CheckDoor5Click    g_orig_ZTK_CheckDoor5Click = NULL;
static fZTK_DrawStage13Banner  g_orig_ZTK_DrawStage13Banner = NULL;

static void __cdecl hk_ZTK_DrawTemple5(void *mapScreen, void *graphics) {
    if (g_orig_ZTK_DrawTemple5) g_orig_ZTK_DrawTemple5(mapScreen, graphics);
}

static void __cdecl hk_ZTK_DrawStage13Banner(void *mapScreen, void *graphics) {
    if (g_orig_ZTK_DrawStage13Banner) g_orig_ZTK_DrawStage13Banner(mapScreen, graphics);
}

static int __cdecl hk_ZTK_CheckDoor5Hit(void *mapScreen, int mouseX, int mouseY, int vanilla_hit) {
    if (!g_orig_ZTK_CheckDoor5Hit) return vanilla_hit;
    return g_orig_ZTK_CheckDoor5Hit(mapScreen, mouseX, mouseY, vanilla_hit);
}

static int __cdecl hk_ZTK_CheckDoor5Click(void *mapScreen, int mouseX, int mouseY) {
    if (!g_orig_ZTK_CheckDoor5Click) return 0;
    return g_orig_ZTK_CheckDoor5Click(mapScreen, mouseX, mouseY);
}

static void HookZTKIAT(void) {
    static int s_done = 0;
    if (s_done) return;
    HMODULE hZTK = GetModuleHandleA("zumatestingkit.dll");
    if (!hZTK) return;

    FARPROC pDrawTemple5   = GetProcAddress(hZTK, "ZTK_DrawTemple5");
    FARPROC pCheckDoor5Hit = GetProcAddress(hZTK, "ZTK_CheckDoor5Hit");
    FARPROC pCheckDoor5Clk = GetProcAddress(hZTK, "ZTK_CheckDoor5Click");
    FARPROC pDrawBanner    = GetProcAddress(hZTK, "ZTK_DrawStage13Banner");

    if (!pDrawTemple5 && !pCheckDoor5Hit && !pCheckDoor5Clk && !pDrawBanner) return;

    char *base = (char *)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt  = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    int hooked_count = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (memcmp(sec->Name, ".zdata\0\0", 8) == 0) {
            uintptr_t *ptr = (uintptr_t *)(base + sec->VirtualAddress);
            size_t count = sec->Misc.VirtualSize / sizeof(uintptr_t);
            for (size_t j = 0; j < count; j++) {
                DWORD old;
                if (ptr[j] == (uintptr_t)pDrawTemple5 && pDrawTemple5) {
                    VirtualProtect(&ptr[j], sizeof(uintptr_t), PAGE_EXECUTE_READWRITE, &old);
                    g_orig_ZTK_DrawTemple5 = (fZTK_DrawTemple5)ptr[j];
                    ptr[j] = (uintptr_t)hk_ZTK_DrawTemple5;
                    VirtualProtect(&ptr[j], sizeof(uintptr_t), old, &old);
                    LogF("[ZRES] Hooked ZTK_DrawTemple5 in IAT @ %p -> %p", &ptr[j], hk_ZTK_DrawTemple5);
                    hooked_count++;
                }
                else if (ptr[j] == (uintptr_t)pCheckDoor5Hit && pCheckDoor5Hit) {
                    VirtualProtect(&ptr[j], sizeof(uintptr_t), PAGE_EXECUTE_READWRITE, &old);
                    g_orig_ZTK_CheckDoor5Hit = (fZTK_CheckDoor5Hit)ptr[j];
                    ptr[j] = (uintptr_t)hk_ZTK_CheckDoor5Hit;
                    VirtualProtect(&ptr[j], sizeof(uintptr_t), old, &old);
                    LogF("[ZRES] Hooked ZTK_CheckDoor5Hit in IAT @ %p -> %p", &ptr[j], hk_ZTK_CheckDoor5Hit);
                    hooked_count++;
                }
                else if (ptr[j] == (uintptr_t)pCheckDoor5Clk && pCheckDoor5Clk) {
                    VirtualProtect(&ptr[j], sizeof(uintptr_t), PAGE_EXECUTE_READWRITE, &old);
                    g_orig_ZTK_CheckDoor5Click = (fZTK_CheckDoor5Click)ptr[j];
                    ptr[j] = (uintptr_t)hk_ZTK_CheckDoor5Click;
                    VirtualProtect(&ptr[j], sizeof(uintptr_t), old, &old);
                    LogF("[ZRES] Hooked ZTK_CheckDoor5Click in IAT @ %p -> %p", &ptr[j], hk_ZTK_CheckDoor5Click);
                    hooked_count++;
                }
                else if (ptr[j] == (uintptr_t)pDrawBanner && pDrawBanner) {
                    VirtualProtect(&ptr[j], sizeof(uintptr_t), PAGE_EXECUTE_READWRITE, &old);
                    g_orig_ZTK_DrawStage13Banner = (fZTK_DrawStage13Banner)ptr[j];
                    ptr[j] = (uintptr_t)hk_ZTK_DrawStage13Banner;
                    VirtualProtect(&ptr[j], sizeof(uintptr_t), old, &old);
                    LogF("[ZRES] Hooked ZTK_DrawStage13Banner in IAT @ %p -> %p", &ptr[j], hk_ZTK_DrawStage13Banner);
                    hooked_count++;
                }
            }
            if (hooked_count > 0) s_done = 1;
            break;
        }
    }
}


static void *g_pRedrawResume = NULL;
static void *g_pRedrawAbort  = NULL;

__attribute__((naked)) static void hk_safe_redraw_asm(void) {
    __asm__ volatile (
        ".intel_syntax noprefix\n\t"
        "cmp dword ptr [ebp - 0x24], 2\n\t"
        "je 1f\n\t"
        "mov eax, [esi + 0x2dc]\n\t"
        "test eax, eax\n\t"
        "jz 2f\n\t"
        "mov dword ptr [eax + 0x10], 0\n\t"
        "2:\n\t"
        "mov edx, [esi]\n\t"
        "mov ecx, esi\n\t"
        "call dword ptr [edx + 0x94]\n\t"
        "jmp dword ptr [%0]\n\t"
        "1:\n\t"
        "jmp dword ptr [%1]\n\t"
        ".att_syntax prefix\n\t"
        :
        : "m"(g_pRedrawResume), "m"(g_pRedrawAbort)
    );
}

/* Dual-manifest merging (properties\resources.xml + properties\resources_extra.xml)
 * is handled via KERNEL32 IAT virtual XML merger in zuma_res_merger.h. */

/* Dynamic Engine Extraction via Unique Bytecode Attributes (Zero Hardcoded Addresses) */
static void InitEngineDefaultsFromMemory(void) {
    if (g_eng.initialized) return;
    g_eng.initialized = 1;

    /* Initialize canonical 640x480 PopCap baselines as safe defaults */
    g_eng.adv_back_x = 0; g_eng.adv_back_y = 0;
    g_eng.adv_temple1_x = 0; g_eng.adv_temple1_y = 188;
    g_eng.adv_temple2_x = 0; g_eng.adv_temple2_y = 112;
    g_eng.adv_temple2v_x = 0; g_eng.adv_temple2v_y = 112;
    g_eng.adv_temple3_x = 395; g_eng.adv_temple3_y = 125;
    g_eng.adv_temple3v_x = 395; g_eng.adv_temple3v_y = 125;
    g_eng.adv_temple4_x = 174; g_eng.adv_temple4_y = 1;
    g_eng.adv_temple5_x = 126; g_eng.adv_temple5_y = 148;
    g_eng.adv_middle_x = 0; g_eng.adv_middle_y = 72;

    static const struct { int x1, y1, x2, y2; } s_canon_adv_doors[13] = {
        { 226, 300, 256, 361 }, /* Door 0 */
        { 296, 270, 327, 364 }, /* Door 1 */
        { 366, 300, 398, 360 }, /* Door 2 */
        {   0, 164,  56, 218 }, /* Door 3 */
        {  69, 159, 116, 201 }, /* Door 4 */
        { 120, 155, 167, 188 }, /* Door 5 */
        { 452, 154, 462, 188 }, /* Door 6 */
        { 509, 154, 521, 192 }, /* Door 7 */
        { 568, 154, 584, 196 }, /* Door 8 */
        { 220,  35, 248,  86 }, /* Door 9 */
        { 291,  35, 324,  86 }, /* Door 10 */
        { 369,  35, 408,  85 }, /* Door 11 */
        { 291, 176, 323, 201 }  /* Door 12 */
    };
    memcpy(g_eng.adv_doors, s_canon_adv_doors, sizeof(g_eng.adv_doors));

    static const struct { int x, y; } s_canon_gaunt_doors[4] = {
        { 209, 179 }, { 232, 129 }, { 249, 82 }, { 265, 28 }
    };
    memcpy(g_eng.gaunt_doors, s_canon_gaunt_doors, sizeof(g_eng.gaunt_doors));
    if (!zrh_is_vc80()) {
        void *pGauntDoors = FindPattern("89 86 90 00 00 00 33 C0 8D 7D 8C C7 85 6C FF FF FF ?? ?? ?? ?? C7 85 70 FF FF FF ?? ?? ?? ?? C7 85 74 FF FF FF ?? ?? ?? ?? C7 85 78 FF FF FF ?? ?? ?? ?? C7 85 7C FF FF FF ?? ?? ?? ?? C7 45 80 ?? ?? ?? ?? C7 45 84 ?? ?? ?? ?? C7 45 88 ?? ?? ?? ??");
        if (pGauntDoors) {
            const char *gd = (const char *)pGauntDoors;
            static const int gd_offs[4][2] = { {17, 27}, {37, 47}, {57, 64}, {71, 78} };
            for (int i = 0; i < 4; i++) {
                g_eng.gaunt_doors[i].x = *(const int *)(gd + gd_offs[i][0]);
                g_eng.gaunt_doors[i].y = *(const int *)(gd + gd_offs[i][1]);
            }
            LogF("[ENGINE_DEFAULTS] Dynamically extracted Gauntlet doors: d0=(%d,%d) d1=(%d,%d) d2=(%d,%d) d3=(%d,%d)",
                 g_eng.gaunt_doors[0].x, g_eng.gaunt_doors[0].y,
                 g_eng.gaunt_doors[1].x, g_eng.gaunt_doors[1].y,
                 g_eng.gaunt_doors[2].x, g_eng.gaunt_doors[2].y,
                 g_eng.gaunt_doors[3].x, g_eng.gaunt_doors[3].y);
        }
    }

    g_eng.adv_btn_mainmenu_x = 0;   g_eng.adv_btn_mainmenu_y = 438;
    g_eng.adv_btn_play_x     = 542; g_eng.adv_btn_play_y     = 441;
    g_eng.adv_hs_title_x     = 456; g_eng.adv_hs_title_y     = 0;
    g_eng.adv_bottom_box_x   = 289; g_eng.adv_bottom_box_y   = 382;
    g_eng.adv_stage_num_x    = 344; g_eng.adv_stage_num_y    = 396;
    g_eng.adv_stage_center_x = 326; g_eng.adv_stage_text_y   = 422;
    g_eng.adv_subtitle_center_x = 326; g_eng.adv_subtitle_y  = 450;
    g_eng.adv_hs_scores_x    = 575; g_eng.adv_hs_date_x      = 567; g_eng.adv_hs_names_x = 470;
    g_eng.adv_hs_base_y      = 70;  g_eng.adv_hs_spacing     = 18;
    g_eng.adv_infobox_x      = 20;  g_eng.adv_infobox_y      = 60;
    g_eng.adv_infobox_w      = 150; g_eng.adv_infobox_h      = 100; g_eng.adv_infobox_line_spacing = 14;

    g_eng.gaunt_btn_back_x     = 177; g_eng.gaunt_btn_back_y     = 444;
    g_eng.gaunt_btn_play_x     = 277; g_eng.gaunt_btn_play_y     = 444;
    g_eng.gaunt_btn_next_x     = 390; g_eng.gaunt_btn_next_y     = 444;
    g_eng.gaunt_btn_mainmenu_x = 10;  g_eng.gaunt_btn_mainmenu_y = 422;
    g_eng.gaunt_btn_survival_x = 506; g_eng.gaunt_btn_survival_y = 413;
    g_eng.gaunt_btn_practice_x = 505; g_eng.gaunt_btn_practice_y = 446;
    g_eng.gaunt_title_x        = 0;   g_eng.gaunt_title_y        = 0;
    g_eng.gaunt_door_frame_x   = 170; g_eng.gaunt_door_frame_y   = 220;
    g_eng.gaunt_door_frame_w   = 320; g_eng.gaunt_door_frame_h   = 240;
    g_eng.gaunt_hs_title_x     = 434; g_eng.gaunt_hs_title_y     = 0;
    g_eng.gaunt_door_name_x    = 170; g_eng.gaunt_door_name_y    = 427;
    g_eng.gaunt_practice_text_x= 150; g_eng.gaunt_practice_text_y= 260; g_eng.gaunt_practice_text_w = 320;
    g_eng.gaunt_custom_map_tag_x = 190; g_eng.gaunt_custom_map_tag_y = 260;
    g_eng.gaunt_gem_x          = 560; g_eng.gaunt_gem_y          = 220;
    g_eng.gaunt_hs_scores_x    = 575; g_eng.gaunt_hs_names_x     = 445;
    g_eng.gaunt_hs_base_y      = 70;  g_eng.gaunt_hs_spacing     = 18; g_eng.gaunt_hs_clip_w = 567;
    g_eng.gaunt_infobox_x      = 20;  g_eng.gaunt_infobox_y      = 60;
    g_eng.gaunt_infobox_w      = 150; g_eng.gaunt_infobox_h      = 100; g_eng.gaunt_infobox_line_spacing = 14;

    g_eng.mm_btn1_x = 452; g_eng.mm_btn1_y = 64;
    g_eng.mm_btn2_x = 436; g_eng.mm_btn2_y = 153;
    g_eng.mm_btn3_x = 418; g_eng.mm_btn3_y = 236;
    g_eng.mm_btn4_x = 394; g_eng.mm_btn4_y = 305;
    g_eng.mm_btn5_x = 496; g_eng.mm_btn5_y = 315;
    g_eng.mm_welcome_y = 2; g_eng.mm_user_switch_y = 43;
    g_eng.mm_eyes_x = 191; g_eng.mm_eyes_y = 331;
    g_eng.mm_hat_x  = 188; g_eng.mm_hat_y  = 247;
    g_eng.mm_sun_x  = -135; g_eng.mm_sun_y = -140;
    g_eng.mm_sun_face_x = 0; g_eng.mm_sun_face_y = 0;
    g_eng.mm_eye_ray1_x = 29; g_eng.mm_eye_ray1_y = 25;
    g_eng.mm_eye_ray2_x = 87; g_eng.mm_eye_ray2_y = 16;
    g_eng.mm_eye_idle1_x= 219; g_eng.mm_eye_idle1_y= 368;
    g_eng.mm_eye_idle2_x= 276; g_eng.mm_eye_idle2_y= 355;

    g_eng.mg_t0_x = 58;  g_eng.mg_t0_y = 107; g_eng.mg_t0_w = 250; g_eng.mg_t0_h = 150;
    g_eng.mg_t1_x = 330; g_eng.mg_t1_y = 107; g_eng.mg_t1_w = 250; g_eng.mg_t1_h = 150;
    g_eng.mg_t2_x = 58;  g_eng.mg_t2_y = 277; g_eng.mg_t2_w = 250; g_eng.mg_t2_h = 150;
    g_eng.mg_t3_x = 330; g_eng.mg_t3_y = 277; g_eng.mg_t3_w = 250; g_eng.mg_t3_h = 150;
    g_eng.mg_btn_back_x = 164; g_eng.mg_btn_back_y = 445;

    g_eng.load_bar_x = 128; g_eng.load_bar_y = 349; g_eng.load_click_play_y = 430;

    if (!zrh_is_vc80()) {
        /* 1. Temple 1 (FUN_004330e0) via unique pattern:
         * 55 8B EC A1 ?? ?? ?? ?? 56 57 8B 7D 08 68 ?? ?? ?? ?? 6A ?? 8B F1 50 8B CF E8 */
        void *pT1 = FindPattern("55 8B EC A1 ?? ?? ?? ?? 56 57 8B 7D 08 68 ?? ?? ?? ?? 6A ?? 8B F1 50 8B CF E8");
        if (pT1) {
            g_eng.adv_temple1_y = *(int *)((char *)pT1 + 14);
            g_eng.adv_temple1_x = *(signed char *)((char *)pT1 + 19);
            LogF("[ENGINE_DEFAULTS] Dynamically extracted Temple1: x=%d y=%d", g_eng.adv_temple1_x, g_eng.adv_temple1_y);
        }

        /* 2. Temple 2 & 2V (FUN_00433110) via unique pattern:
         * 83 7B 64 03 6A ?? 6A ?? 7D */
        void *pT2 = FindPattern("83 7B 64 03 6A ?? 6A ?? 7D");
        if (pT2) {
            g_eng.adv_temple2_y  = *(signed char *)((char *)pT2 + 5);
            g_eng.adv_temple2_x  = *(signed char *)((char *)pT2 + 7);
            g_eng.adv_temple2v_x = g_eng.adv_temple2_x;
            g_eng.adv_temple2v_y = g_eng.adv_temple2_y;
            LogF("[ENGINE_DEFAULTS] Dynamically extracted Temple2/2V: x=%d y=%d", g_eng.adv_temple2_x, g_eng.adv_temple2_y);
        }

        /* 3. Temple 3 & 3V (FUN_00433220) via unique pattern:
         * 83 7B 64 06 6A ?? 68 ?? ?? ?? ?? 7D */
        void *pT3 = FindPattern("83 7B 64 06 6A ?? 68 ?? ?? ?? ?? 7D");
        if (pT3) {
            g_eng.adv_temple3_y  = *(signed char *)((char *)pT3 + 5);
            g_eng.adv_temple3_x  = *(int *)((char *)pT3 + 7);
            g_eng.adv_temple3v_x = g_eng.adv_temple3_x;
            g_eng.adv_temple3v_y = g_eng.adv_temple3_y;
            LogF("[ENGINE_DEFAULTS] Dynamically extracted Temple3/3V: x=%d y=%d", g_eng.adv_temple3_x, g_eng.adv_temple3_y);
        }

        /* 4. Temple 4 (FUN_00433340) via unique pattern:
         * 83 7E 64 09 0F 8C ?? ?? ?? ?? A1 ?? ?? ?? ?? 8B 7D 08 6A ?? 68 ?? ?? ?? ?? 50 8B CF E8 */
        void *pT4 = FindPattern("83 7E 64 09 0F 8C ?? ?? ?? ?? A1 ?? ?? ?? ?? 8B 7D 08 6A ?? 68 ?? ?? ?? ?? 50 8B CF E8");
        if (pT4) {
            g_eng.adv_temple4_y = *(signed char *)((char *)pT4 + 19);
            g_eng.adv_temple4_x = *(int *)((char *)pT4 + 21);
            LogF("[ENGINE_DEFAULTS] Dynamically extracted Temple4: x=%d y=%d", g_eng.adv_temple4_x, g_eng.adv_temple4_y);
        }

        /* 5. Middle (FUN_00433340) via unique pattern:
         * 6A 48 6A 00 51 8B CF E8 */
        void *pMid = FindPattern("6A 48 6A 00 51 8B CF E8");
        if (pMid) {
            g_eng.adv_middle_y = *(signed char *)((char *)pMid + 1);
            g_eng.adv_middle_x = *(signed char *)((char *)pMid + 3);
            LogF("[ENGINE_DEFAULTS] Dynamically extracted Middle: x=%d y=%d", g_eng.adv_middle_x, g_eng.adv_middle_y);
        }

        /* 6. Adventure Buttons via unique pattern */
        void *pAdvBtns = FindPattern("8D 87 B6 01 00 00 50 53 FF 52 34");
        if (pAdvBtns) {
            char *base = (char *)pAdvBtns;
            g_eng.adv_btn_mainmenu_y = *(int *)(base + 2);
            g_eng.adv_btn_mainmenu_x = 0;
            g_eng.adv_btn_play_y     = *(int *)(base + 26);
            g_eng.adv_btn_play_x     = *(int *)(base + 33);
            LogF("[ENGINE_DEFAULTS] Dynamically extracted Adventure buttons: mm=(%d,%d) play=(%d,%d)",
                 g_eng.adv_btn_mainmenu_x, g_eng.adv_btn_mainmenu_y,
                 g_eng.adv_btn_play_x, g_eng.adv_btn_play_y);
        }

        /* 7. Gauntlet Buttons via unique pattern */
        void *pGauntBtns = FindPattern("8B 4E 60 8B 41 14 8B 11 50 8B 41 10 50 8D 83");
        if (pGauntBtns) {
            char *base = (char *)pGauntBtns;
            g_eng.gaunt_btn_back_y     = *(int *)(base + 15);
            g_eng.gaunt_btn_back_x     = *(int *)(base + 22);
            g_eng.gaunt_btn_play_y     = *(int *)(base + 45);
            g_eng.gaunt_btn_play_x     = *(int *)(base + 52);
            g_eng.gaunt_btn_next_y     = *(int *)(base + 75);
            g_eng.gaunt_btn_next_x     = *(int *)(base + 82);
            g_eng.gaunt_btn_mainmenu_y = *(int *)(base + 105);
            g_eng.gaunt_btn_mainmenu_x = (int)(signed char)base[112];
            g_eng.gaunt_btn_survival_y = *(int *)(base + 132);
            g_eng.gaunt_btn_survival_x = *(int *)(base + 139);
            g_eng.gaunt_btn_practice_y = *(int *)(base + 162);
            g_eng.gaunt_btn_practice_x = *(int *)(base + 169);
            LogF("[ENGINE_DEFAULTS] Dynamically extracted Gauntlet buttons: back=(%d,%d) play=(%d,%d) next=(%d,%d)",
                 g_eng.gaunt_btn_back_x, g_eng.gaunt_btn_back_y,
                 g_eng.gaunt_btn_play_x, g_eng.gaunt_btn_play_y,
                 g_eng.gaunt_btn_next_x, g_eng.gaunt_btn_next_y);
        }

        /* 8. More Games Back Button via unique pattern */
        void *pMgBack = FindPattern("81 C7 BD 01 00 00 57 81 C3 A4 00 00 00 53");
        if (pMgBack) {
            char *base = (char *)pMgBack;
            g_eng.mg_btn_back_y = *(int *)(base + 2);
            g_eng.mg_btn_back_x = *(int *)(base + 9);
            LogF("[ENGINE_DEFAULTS] Dynamically extracted More Games back button: (%d,%d)",
                 g_eng.mg_btn_back_x, g_eng.mg_btn_back_y);
        }
    }
}

static uintptr_t g_slow_stretch8_addr  = 0;
static uintptr_t g_slow_stretch32_addr = 0;

static void PatchMovEdxNop(void *site, int total_len, void *target_fn, const char *name) {
    if (!site || total_len < 5) return;
    DWORD old_prot = 0;
    if (VirtualProtect(site, (SIZE_T)total_len, PAGE_EXECUTE_READWRITE, &old_prot)) {
        BYTE *b = (BYTE *)site;
        b[0] = 0xBA;
        *(DWORD *)(b + 1) = (DWORD)(uintptr_t)target_fn;
        for (int i = 5; i < total_len; i++) b[i] = 0x90;
        VirtualProtect(site, (SIZE_T)total_len, old_prot, &old_prot);
        FlushInstructionCache(GetCurrentProcess(), site, (SIZE_T)total_len);
        LogF("[ZRES] Patched mov edx (%s) @ %p -> %p", name, site, target_fn);
    }
}

static void PatchImm8B4(void *site, int off, int len, const char *name, DWORD val) {
    if (!site || len < 5) return;
    DWORD old_prot = 0;
    BYTE *b = (BYTE *)site + off;
    if (VirtualProtect(b, (SIZE_T)len, PAGE_EXECUTE_READWRITE, &old_prot)) {
        b[0] = 0xBA;
        *(DWORD *)(b + 1) = val;
        for (int i = 5; i < len; i++) b[i] = 0x90;
        VirtualProtect(b, (SIZE_T)len, old_prot, &old_prot);
        FlushInstructionCache(GetCurrentProcess(), b, (SIZE_T)len);
        LogF("[GAUNT_RUNTIME] Patch %s (imm): %u", name, (unsigned)val);
    }
}

static void PatchVc80AddMM(void *site, int push_op, int total_len, void *hk_fn, const char *name) {
    if (!site || total_len < 8) return;
    DWORD old_prot = 0;
    if (VirtualProtect(site, (SIZE_T)total_len, PAGE_EXECUTE_READWRITE, &old_prot)) {
        BYTE *b = (BYTE *)site;
        b[0] = (BYTE)push_op;
        b[1] = 0x8B; b[2] = 0xCF; /* mov ecx, edi */
        b[3] = 0xE8;
        *(int *)(b + 4) = (int)((uintptr_t)hk_fn - ((uintptr_t)b + 8));
        for (int i = 8; i < total_len; i++) b[i] = 0x90;
        VirtualProtect(site, (SIZE_T)total_len, old_prot, &old_prot);
        FlushInstructionCache(GetCurrentProcess(), site, (SIZE_T)total_len);
        LogF("[ZRES] Hooked VC80 %s @ %p -> %p", name, site, hk_fn);
    }
}

static void PatchHookVTableResize(void *fn, fWidgetResize hk, const char *tag, const char *log_name) {
    if (!fn) return;
    void *slot = FindVTableSlot(fn);
    if (!slot) return;
    DWORD old_prot = 0;
    VirtualProtect(slot, 4, PAGE_EXECUTE_READWRITE, &old_prot);
    *(DWORD *)slot = (DWORD)hk;
    VirtualProtect(slot, 4, old_prot, &old_prot);
    LogF("[%s] Hooked %s VTable Resize @ %p -> %p", tag, log_name, slot, hk);
}

static void ApplyUIPatches(void) {
    InitEngineDefaultsFromMemory();

    static int s_ui_patched = 0;
    if (s_ui_patched) return;
    s_ui_patched = 1;

    zuma_install_res_merger_hook("ZRH", LogF);
    InstallFillRectHook();

    const int is_vc80 = zrh_is_vc80();

    if (!is_vc80) {
        void *pCrashLoc = FindPattern("83 7D DC 02 0F 84 C0 00 00 00 8B 86 DC 02 00 00 C7 40 10 00 00 00 00");
        if (pCrashLoc) {
            g_pRedrawResume = (void *)((char *)pCrashLoc + 33);
            g_pRedrawAbort  = (void *)((char *)pCrashLoc + 0xCA);
            DWORD old;
            if (VirtualProtect(pCrashLoc, 33, PAGE_EXECUTE_READWRITE, &old)) {
                unsigned char patch[33];
                memset(patch, 0x90, 33);
                patch[0] = 0xE9;
                *(DWORD *)(patch + 1) = (DWORD)((char *)hk_safe_redraw_asm - ((char *)pCrashLoc + 5));
                memcpy(pCrashLoc, patch, 33);
                VirtualProtect(pCrashLoc, 33, old, &old);
                FlushInstructionCache(GetCurrentProcess(), pCrashLoc, 33);
                LogF("[ResHandler] Hooked safe Redraw guard @ %p -> %p (resume=%p, abort=%p)",
                     pCrashLoc, hk_safe_redraw_asm, g_pRedrawResume, g_pRedrawAbort);
            }
        }
    }

    float sw = (float)TARGET_W / 640.0f;
    float sh = (float)TARGET_H / 480.0f;
    float scale = sw < sh ? sw : sh;
    int content_w = (int)(640.0f * scale + 0.5f);
    int content_h = (int)(480.0f * scale + 0.5f);

    /* Dynamic engine function resolution (O(1) via .zabi when available) */
    EnsureGraphicsFns();
    {
        const ZHU_GraphicsFns *gf = zhu_get_graphics_fns(LogF);
        if (gf) {
            if (!g_pfnDrawImage && gf->draw_xy)               g_pfnDrawImage        = (fDrawImage)gf->draw_xy;
            if (!g_pfnDrawImageStretch && gf->draw_dst_src)   g_pfnDrawImageStretch = (fDrawImageStretch)gf->draw_dst_src;
            if (!g_pfnDrawImageSrcRect && gf->draw_src)       g_pfnDrawImageSrcRect = (fDrawImageSrcRect)gf->draw_src;
            if (!g_pfnSetDrawMode && gf->set_draw_mode)       g_pfnSetDrawMode      = (fSetDrawMode)gf->set_draw_mode;
        }
    }
    if (!is_vc80) {
        g_pfnDrawDoors = (fDrawDoors)FindPattern("55 8B EC 8B 45 0C 53 8B D9 3B 45 10 57 8B F8 7D");
        if (!g_pfnSetDrawMode)
            g_pfnSetDrawMode = (fSetDrawMode)FindPattern("55 8B EC 8A 45 08 88 41 48 5D C2 04 00");
        g_pfnSetColor     = (fSetColor)FindPattern("55 8B EC 8B 45 08 8B 10 83 C1 20 89 11 8B 50 04");
        g_pfnColorCtor    = (fColorCtor)FindPattern("55 8B EC 8B 55 0C 8B C1 8B 4D 08 89 08 8B 4D 10 89 50 04 8B");
        g_pfnTranslate    = (fTranslate)FindPattern("55 8B EC 8B 45 08 8B 51 08 03 D0 8B 41 0C 89 51");
        g_pfnWidgetResize = (fWidgetResize)FindPattern("55 8B EC 53 8B 5D 14 56 8B F1 8B 46 08 57 8B 7D");
        if (!g_pfnWMResize)
            g_pfnWMResize = (fWMResize)FindPattern("55 8B EC 8B 45 08 56 8B F1 39 46 1C 8B 4D 0C");
    } else {
        g_pfnDrawDoors = (fDrawDoors)FindPattern("55 8B EC 53 57 8B 7D 0C 3B 7D 10 8B D9 7D 5E 8D 04 FD 00 00 00 00");
        g_pfnSetColor  = (fSetColor)FindPattern("8B 44 24 04 8B 10 89 51 30 8B 50 04 89 51 34 8B 50 08 89 51 38");
        g_pfnColorCtor = (fColorCtor)FindPattern("8B 54 24 08 8B C1 8B 4C 24 04 89 08 8B 4C 24 0C 89 50 04 8B 54 24 10 89 48 08 89 50 0C C2 10 00");
        g_pfnTranslate = (fTranslate)FindPattern("DB 44 24 04 D8 41 08 D9 59 08 DB 44 24 08 D8 41 0C D9 59 0C C2 08 00");
        unsigned char *wrb = (unsigned char *)FindPattern("39 7E 30 75 ?? 8B 44 24 ?? 39 46 34 75 ?? 39 6E 38 75 ?? 39 5E 3C");
        if (wrb) {
            for (int back = 1; back <= 0x20; back++) {
                if (wrb[-back] == 0xCC) {
                    g_pfnWidgetResize = (fWidgetResize)(wrb - back + 1);
                    break;
                }
            }
        }
    }

    LogF("[ZRES] Engine funcs: DrawImg=%p DrawDoors=%p SetDrawMode=%p SetColor=%p ColorCtor=%p Translate=%p WidgetResize=%p WMResize=%p DrawImgStretch=%p DrawStr=%p",
         g_pfnDrawImage, g_pfnDrawDoors, g_pfnSetDrawMode, g_pfnSetColor, g_pfnColorCtor, g_pfnTranslate, g_pfnWidgetResize, g_pfnWMResize, g_pfnDrawImageStretch, g_pfnDrawString);

    /* 1. LoadingScreen (loaderbar & "Click Here To Play!" button) - Space Project */
    void *pLoadBarY = FindPattern("5D 01 00 00 68 80 00 00 00");
    if (pLoadBarY) {
        g_eng.load_bar_y = *(DWORD *)pLoadBarY;
        VerifyAndPatchDword(pLoadBarY, g_eng.load_bar_y, LoadingBarY(), "LoadingBarY");
        void *pLoadBarX = (char *)pLoadBarY + 5;
        g_eng.load_bar_x = *(DWORD *)pLoadBarX;
        VerifyAndPatchDword(pLoadBarX, g_eng.load_bar_x, LoadingBarX(), "LoadingBarX");
    }

    void *pClickPlay = FindPattern("AE 01 00 00 03");
    if (pClickPlay) {
        g_eng.load_click_play_y = *(DWORD *)pClickPlay; VerifyAndPatchDword(pClickPlay, g_eng.load_click_play_y, LoadingClickPlayY(), "ClickToPlayY");
    }

    void *fnLoadResize = FindPattern("55 8B EC 8B 45 14 8B 55 0C 53 56 57 8B 7D 08 8B F1 8B 4D 10");
    if (fnLoadResize) {
        void *slot = FindVTableSlot(fnLoadResize);
        if (slot) {
            g_orig_LoadingScreenResize = (fWidgetResize)fnLoadResize;
            DWORD old_prot;
            VirtualProtect(slot, 4, PAGE_EXECUTE_READWRITE, &old_prot);
            *(DWORD *)slot = (DWORD)hk_loading_screen_resize;
            VirtualProtect(slot, 4, old_prot, &old_prot);
            LogF("[ZRES] Hooked LoadingScreen VTable Resize @ %p -> %p (orig=%p)", slot, hk_loading_screen_resize, g_orig_LoadingScreenResize);
        }
    }

    void *pLoadBackCall = FindPattern("A1 ?? ?? ?? ?? 8B 1D ?? ?? ?? ?? 6A 00 6A 00 50 8B CE E8");
    if (pLoadBackCall) {
        g_pImgLoadingScreen = *(void ***)((char *)pLoadBackCall + 1);
        VerifyAndPatchCall((char *)pLoadBackCall + 18, NULL, (void *)hk_DrawLoadingScreenBack, "LoadingScreenBackDrawImage");
    }

    /* 2. MainMenu (5 buttons) - Universal 1:1 Pixel Mapping */
    void *pBtn1Pattern = FindPattern("6A 40 68 C4 01 00 00");
    if (pBtn1Pattern) {
        g_eng.mm_btn1_y = *(unsigned char *)((char *)pBtn1Pattern + 1);
        g_eng.mm_btn1_x = *(DWORD *)((char *)pBtn1Pattern + 3);
        int b1_x = MainMenuBtn1X();
        int b1_y = MainMenuBtn1Y();
        void *pBtn1Cave = AllocCodeCave(16);
        if (pBtn1Cave) {
            BYTE *c = (BYTE *)pBtn1Cave;
            c[0] = 0x68; *(DWORD *)(c + 1) = (DWORD)b1_y;
            c[5] = 0x68; *(DWORD *)(c + 6) = (DWORD)b1_x;
            char *ret1 = (char *)pBtn1Pattern + 7; c[10] = 0xE9; *(DWORD *)(c + 11) = (DWORD)(ret1 - ((char *)c + 15));
            InstallCodeCave7(pBtn1Pattern, pBtn1Cave, "MainMenuBtn1Cave");
        }
    }

    void *pBtn2Y = FindPattern("99 00 00 00 68 B4");
    if (pBtn2Y) { g_eng.mm_btn2_y = *(DWORD *)pBtn2Y; VerifyAndPatchDword(pBtn2Y, g_eng.mm_btn2_y, MainMenuBtn2Y(), "MainMenuBtn2Y"); }

    void *pBtn2X = FindPattern("B4 01 00 00 56");
    if (pBtn2X) { g_eng.mm_btn2_x = *(DWORD *)pBtn2X; VerifyAndPatchDword(pBtn2X, g_eng.mm_btn2_x, MainMenuBtn2X(), "MainMenuBtn2X"); }

    void *pBtn3Y = FindPattern("EC 00 00 00 68 A2");
    if (pBtn3Y) { g_eng.mm_btn3_y = *(DWORD *)pBtn3Y; VerifyAndPatchDword(pBtn3Y, g_eng.mm_btn3_y, MainMenuBtn3Y(), "MainMenuBtn3Y"); }

    void *pBtn3X = FindPattern("A2 01 00 00 56");
    if (pBtn3X) { g_eng.mm_btn3_x = *(DWORD *)pBtn3X; VerifyAndPatchDword(pBtn3X, g_eng.mm_btn3_x, MainMenuBtn3X(), "MainMenuBtn3X"); }

    void *pBtn4Y = FindPattern("31 01 00 00 68 8A 01 00 00");
    if (pBtn4Y) { g_eng.mm_btn4_y = *(DWORD *)pBtn4Y; VerifyAndPatchDword(pBtn4Y, g_eng.mm_btn4_y, MainMenuBtn4Y(), "MainMenuBtn4Y"); }

    void *pBtn4X = FindPattern("8A 01 00 00 56");
    if (pBtn4X) { g_eng.mm_btn4_x = *(DWORD *)pBtn4X; VerifyAndPatchDword(pBtn4X, g_eng.mm_btn4_x, MainMenuBtn4X(), "MainMenuBtn4X"); }

    void *pBtn5Y = FindPattern("3B 01 00 00 68 F0 01 00 00");
    if (pBtn5Y) { g_eng.mm_btn5_y = *(DWORD *)pBtn5Y; VerifyAndPatchDword(pBtn5Y, g_eng.mm_btn5_y, MainMenuBtn5Y(), "MainMenuBtn5Y"); }

    void *pBtn5X = FindPattern("F0 01 00 00 56 6A");
    if (pBtn5X) {
        g_eng.mm_btn5_x = *(DWORD *)pBtn5X; VerifyAndPatchDword(pBtn5X, g_eng.mm_btn5_x, MainMenuBtn5X(), "MainMenuBtn5X");
        if (!is_vc80) {
            void *orig_add = VerifyAndPatchCall((char *)pBtn5X + 0x12, NULL, (void *)hk_AddMMBtn1, "MainMenuAddBtn1");
            if (orig_add && !g_pfnAddWidget) g_pfnAddWidget = (fAddWidget)orig_add;
            VerifyAndPatchCall((char *)pBtn5X + 0x1D, orig_add, (void *)hk_AddMMBtn2, "MainMenuAddBtn2");
            VerifyAndPatchCall((char *)pBtn5X + 0x28, orig_add, (void *)hk_AddMMBtn4, "MainMenuAddBtn4");
            VerifyAndPatchCall((char *)pBtn5X + 0x33, orig_add, (void *)hk_AddMMBtn3, "MainMenuAddBtn3");
            VerifyAndPatchCall((char *)pBtn5X + 0x3E, orig_add, (void *)hk_AddMMBtn5, "MainMenuAddBtn5");
            VerifyAndPatchCall((char *)pBtn5X + 0x49, orig_add, (void *)hk_AddMMUserSwitch, "MainMenuAddUserSwitch");
        }
    }
    if (is_vc80) {
        char *pMMAdd = (char *)FindPattern("8B 17 8B 86 8C 00 00 00 8B 52 0C 50 8B CF FF D2 8B 8E 90 00 00 00");
        if (pMMAdd) {
            PatchVc80AddMM(pMMAdd + 0x08, 0x50, 8,  (void *)hk_AddMMBtn1,       "MainMenuAddBtn1");
            PatchVc80AddMM(pMMAdd + 0x16, 0x51, 10, (void *)hk_AddMMBtn2,       "MainMenuAddBtn2");
            PatchVc80AddMM(pMMAdd + 0x26, 0x51, 10, (void *)hk_AddMMBtn4,       "MainMenuAddBtn4");
            PatchVc80AddMM(pMMAdd + 0x36, 0x51, 10, (void *)hk_AddMMBtn3,       "MainMenuAddBtn3");
            PatchVc80AddMM(pMMAdd + 0x46, 0x51, 10, (void *)hk_AddMMBtn5,       "MainMenuAddBtn5");
            PatchVc80AddMM(pMMAdd + 0x56, 0x51, 10, (void *)hk_AddMMUserSwitch, "MainMenuAddUserSwitch");
        }
    }

    /* 3. MainMenu Frog Head & Sun Offsets - Universal 1:1 Pixel Mapping */
    void *pEyesInit = FindPattern("BF 00 00 00 B9 4B");
    if (pEyesInit) {
        g_eng.mm_eyes_x = *(DWORD *)pEyesInit;
        g_eng.mm_eyes_y = *(DWORD *)((char *)pEyesInit + 5);
        VerifyAndPatchDword(pEyesInit, g_eng.mm_eyes_x, MainMenuEyesX(), "MainMenuEyesX");
        VerifyAndPatchDword((char *)pEyesInit + 5, g_eng.mm_eyes_y, MainMenuEyesY(), "MainMenuEyesY");
    }

    int sun_local_x = MainMenuSunX();
    int sun_local_y = MainMenuSunY();

    void *pSun3DPattern = FindPattern("6A C1 6A BB 50");
    if (pSun3DPattern) {
        void *pSun3DCave = AllocCodeCave(16);
        if (pSun3DCave) {
            BYTE *c = (BYTE *)pSun3DCave;
            c[0] = 0x68; *(DWORD *)(c + 1) = (DWORD)sun_local_y;
            c[5] = 0x68; *(DWORD *)(c + 6) = (DWORD)sun_local_x;
            c[10] = 0x50; /* push eax */
            char *ret3d = (char *)pSun3DPattern + 5; c[11] = 0xE9; *(DWORD *)(c + 12) = (DWORD)(ret3d - ((char *)c + 16));
            InstallCodeCave5(pSun3DPattern, pSun3DCave, "MainMenuSun3DCave");
        }
        void *orig_rot = VerifyAndPatchCall((char *)pSun3DPattern + 5, NULL, (void *)hk_DrawMMSun3D, "MainMenuSun3DRotated");
        if (orig_rot && !g_pfnDrawImageRotated) g_pfnDrawImageRotated = (fDrawImageRotated)orig_rot;
    }

    void *pSun2DPattern = FindPattern("6A C1 6A BB 51");
    if (pSun2DPattern) {
        void *pSun2DCave = AllocCodeCave(16);
        if (pSun2DCave) {
            BYTE *c = (BYTE *)pSun2DCave;
            c[0] = 0x68; *(DWORD *)(c + 1) = (DWORD)sun_local_y;
            c[5] = 0x68; *(DWORD *)(c + 6) = (DWORD)sun_local_x;
            c[10] = 0x51; /* push ecx */
            char *ret2d = (char *)pSun2DPattern + 5; c[11] = 0xE9; *(DWORD *)(c + 12) = (DWORD)(ret2d - ((char *)c + 16));
            InstallCodeCave5(pSun2DPattern, pSun2DCave, "MainMenuSun2DCave");
        }
        VerifyAndPatchCall((char *)pSun2DPattern + 7, (void *)g_pfnDrawImage, (void *)hk_DrawMMSun2D, "MainMenuSun2DDraw");
    }

    /* Hook IMAGE_MM_SUN (Aztec Sun Stone Face @ 0x00432060) decoupled from Sun via MMSun tag */
    int mmsun_local_x = MainMenuMMSunX();
    int mmsun_local_y = MainMenuMMSunY();

    void *pMMSunPattern = FindPattern("6A 02 6A 00 52 8B CE");
    if (pMMSunPattern) {
        void *pMMSunCave = AllocCodeCave(16);
        if (pMMSunCave) {
            BYTE *c = (BYTE *)pMMSunCave;
            c[0] = 0x68; *(DWORD *)(c + 1) = (DWORD)mmsun_local_y;
            c[5] = 0x68; *(DWORD *)(c + 6) = (DWORD)mmsun_local_x;
            c[10] = 0x52; /* push edx */
            char *retsun = (char *)pMMSunPattern + 5; c[11] = 0xE9; *(DWORD *)(c + 12) = (DWORD)(retsun - ((char *)c + 16));
            InstallCodeCave5(pMMSunPattern, pMMSunCave, "MainMenuSunFaceCave");
        }
        VerifyAndPatchCall((char *)pMMSunPattern + 7, (void *)g_pfnDrawImage, (void *)hk_DrawMMSunFace, "MainMenuSunFaceDraw");
    }

    /* 4. MainMenu Frog Eyes: Idle coordinates, Raycast starts, Eyelid Blink */
    if (!is_vc80) {
        void *pEyeIdle = FindPattern("C7 45 DC 00 60 6B 40 8B 55 DC 89 50 04");
        if (pEyeIdle) {
            int id1_x = MainMenuEyeIdle1X();
            int id1_y = MainMenuEyeIdle1Y();
            int id2_x = MainMenuEyeIdle2X();
            int id2_y = MainMenuEyeIdle2Y();
            double sc_eye1_x = (double)id1_x;
            double sc_eye1_y = (double)id1_y;
            double sc_eye2_x = (double)id2_x;
            double sc_eye2_y = (double)id2_y;
            DWORD hi_eye1_x = *(DWORD*)((char*)&sc_eye1_x + 4);
            DWORD hi_eye1_y = *(DWORD*)((char*)&sc_eye1_y + 4);
            DWORD hi_eye2_x = *(DWORD*)((char*)&sc_eye2_x + 4);
            DWORD hi_eye2_y = *(DWORD*)((char*)&sc_eye2_y + 4);
            VerifyAndPatchDword((char*)pEyeIdle + 3,    0x406B6000, hi_eye1_x, "EyeIdle1X");
            VerifyAndPatchDword((char*)pEyeIdle + 0x1D, 0x40770000, hi_eye1_y, "EyeIdle1Y");
            VerifyAndPatchDword((char*)pEyeIdle + 0x3C, 0x40714000, hi_eye2_x, "EyeIdle2X");
            VerifyAndPatchDword((char*)pEyeIdle + 0x53, 0x40763000, hi_eye2_y, "EyeIdle2Y");
        }
    } else {
        void *pEyeIdle = FindPattern("DD 05 ?? ?? ?? ?? DD 05 ?? ?? ?? ?? DD 9E B8 00 00 00 DD 9E C0 00 00 00 DD 05 ?? ?? ?? ?? DD 05 ?? ?? ?? ?? DD 9E C8 00 00 00 DD 9E D0 00 00 00");
        if (pEyeIdle) {
            g_vc80_eye_idle[0] = (double)MainMenuEyeIdle1Y(); /* loaded at +2  -> [esi+0xC0] */
            g_vc80_eye_idle[1] = (double)MainMenuEyeIdle1X(); /* loaded at +8  -> [esi+0xB8] */
            g_vc80_eye_idle[2] = (double)MainMenuEyeIdle2Y(); /* loaded at +26 -> [esi+0xD0] */
            g_vc80_eye_idle[3] = (double)MainMenuEyeIdle2X(); /* loaded at +32 -> [esi+0xC8] */
            DWORD old0 = *(DWORD *)((char *)pEyeIdle + 2);
            DWORD old1 = *(DWORD *)((char *)pEyeIdle + 8);
            DWORD old2 = *(DWORD *)((char *)pEyeIdle + 26);
            DWORD old3 = *(DWORD *)((char *)pEyeIdle + 32);
            VerifyAndPatchDword((char *)pEyeIdle + 2,  old0, (DWORD)(uintptr_t)&g_vc80_eye_idle[0], "EyeIdle1YPtr");
            VerifyAndPatchDword((char *)pEyeIdle + 8,  old1, (DWORD)(uintptr_t)&g_vc80_eye_idle[1], "EyeIdle1XPtr");
            VerifyAndPatchDword((char *)pEyeIdle + 26, old2, (DWORD)(uintptr_t)&g_vc80_eye_idle[2], "EyeIdle2YPtr");
            VerifyAndPatchDword((char *)pEyeIdle + 32, old3, (DWORD)(uintptr_t)&g_vc80_eye_idle[3], "EyeIdle2XPtr");
        }
    }

    void *pEyeRay = FindPattern("C7 45 F0 1D 00 00 00 C7 45 F4 19 00 00 00 C7 45 E0 57 00 00 00 C7 45 E4 10 00 00 00");
    if (pEyeRay) {
        int r1_x = MainMenuEyeRay1X();
        int r1_y = MainMenuEyeRay1Y();
        int r2_x = MainMenuEyeRay2X();
        int r2_y = MainMenuEyeRay2Y();
        VerifyAndPatchDword((char*)pEyeRay + 3,  29, (DWORD)r1_x, "EyeRay1X");
        VerifyAndPatchDword((char*)pEyeRay + 10, 25, (DWORD)r1_y, "EyeRay1Y");
        VerifyAndPatchDword((char*)pEyeRay + 17, 87, (DWORD)r2_x, "EyeRay2X");
        VerifyAndPatchDword((char*)pEyeRay + 24, 16, (DWORD)r2_y, "EyeRay2Y");
    }

    void *pHat = FindPattern("F7 00 00 00 68 BC 00 00 00 51 8B CE");
    if (pHat) {
        g_eng.mm_hat_y = *(DWORD *)pHat;
        g_eng.mm_hat_x = *(DWORD *)((char *)pHat + 5);
        VerifyAndPatchDword(pHat, g_eng.mm_hat_y, MainMenuHatY(), "MainMenuHatY");
        VerifyAndPatchDword((char*)pHat + 5, g_eng.mm_hat_x, MainMenuHatX(), "MainMenuHatX");
        VerifyAndPatchCall((char *)pHat + 12, (void *)g_pfnDrawImage, (void *)hk_DrawMMHat, "MainMenuHatDraw");
    }

    /* 5. MainMenu User and Welcome Centering */
    if (!is_vc80) {
        void *pUserCenter = FindPattern("80 02 00 00 2B C1 99 51 8B 4E 70 2B");
        if (pUserCenter) VerifyAndPatchDword(pUserCenter, 640, content_w, "MainMenuUserCenter");
    } else {
        void *pUserCenter = FindPattern("83 C0 14 50 B8 80 02 00 00 2B C7 99 2B C2");
        if (pUserCenter) VerifyAndPatchDword((char *)pUserCenter + 5, 640, content_w, "MainMenuUserCenter");
    }

    void *pWelcomeCenter = FindPattern("80 02 00 00 2B C8 8B C1 99");
    if (pWelcomeCenter) {
        VerifyAndPatchDword(pWelcomeCenter, 640, content_w, "MainMenuWelcomeCenter");
        VerifyAndPatchCall((char *)pWelcomeCenter + 0x14, (void *)g_pfnDrawString, (void *)hk_DrawMMWelcomeText, "MainMenuWelcomeDrawStr");
    }

    void *pMMBackCall = FindPattern("A1 ?? ?? ?? ?? 6A 00 6A 00 50 8B CE E8 ?? ?? ?? ?? 8B 1D");
    if (pMMBackCall) {
        g_pImgMMBack = *(void ***)((char *)pMMBackCall + 1);
        VerifyAndPatchCall((char *)pMMBackCall - 43, NULL, (void *)hk_DrawMMSkyTiled, "MMSkyTile1");
        VerifyAndPatchCall((char *)pMMBackCall - 26, NULL, (void *)hk_DrawSkyNoop, "MMSkyTile2");
        VerifyAndPatchCall((char *)pMMBackCall - 5, NULL, (void *)hk_DrawSkyNoop, "MMSkyTile3");
        VerifyAndPatchCall((char *)pMMBackCall + 12, NULL, (void *)hk_DrawMainMenuBack, "MainMenuBackDrawImage");
        VerifyAndPatchCall((char *)pMMBackCall + 0x4E, (void *)g_pfnDrawImage, (void *)hk_DrawMMFrogEyes, "MainMenuEyeLeftDraw");
        VerifyAndPatchCall((char *)pMMBackCall + 0x90, (void *)g_pfnDrawImage, (void *)hk_DrawMMFrogEyes, "MainMenuEyeRightDraw");
        VerifyAndPatchCall((char *)pMMBackCall + (is_vc80 ? 0xAC : 0xA9), (void *)g_pfnDrawImage, (void *)hk_DrawMMHat, "MainMenuEyeBrowDraw");
    }

    /* 6. AdventureScreen: VTable Resize hook + 4 Temple Call hooks + Draw Text & Plate */
    void *fnAdvResize = FindPattern(is_vc80
        ? "55 8B EC 8B 45 14 53 8B 5D 08 56 57 8B 7D 0C 8B F1 8B 4D 10 50 51 57 53 8B CE E8 ?? ?? ?? ?? 8B 46 10"
        : "55 8B EC 8B 45 14 53 8B 5D 08 56 57 8B 7D 0C 8B F1 8B 4D 10 50 51 57 53 8B CE E8 ?? ?? ?? ?? 8B 46 24");
    PatchHookVTableResize(fnAdvResize, hk_adventure_resize, "ZRES", "AdventureScreen");

    if (!is_vc80) {
        void *pAdvBackCall = FindPattern("A1 4C 7F 54 00 6A 00 6A 00 50 8B CE E8");
        if (!pAdvBackCall) {
            pAdvBackCall = FindPattern("A1 ?? ?? ?? ?? 6A 00 6A 00 50 8B CE E8 ?? ?? ?? ?? 8B 0D");
        }
        if (pAdvBackCall) {
            g_pImgAdvBack = *(void ***)((char *)pAdvBackCall + 1);
            VerifyAndPatchCall((char *)pAdvBackCall - 43, NULL, (void *)hk_DrawAdvSkyTiled, "AdvSkyTile1");
            VerifyAndPatchCall((char *)pAdvBackCall - 26, NULL, (void *)hk_DrawSkyNoop, "AdvSkyTile2");
            VerifyAndPatchCall((char *)pAdvBackCall - 5, NULL, (void *)hk_DrawSkyNoop, "AdvSkyTile3");
            VerifyAndPatchCall((char *)pAdvBackCall + 12, NULL, (void *)hk_DrawAdventureBack, "AdvBackDrawImage");
        }

        void *pCallT1 = FindPattern("E8 ?? ?? ?? ?? 8B 87 B8 01 00 00");
        if (pCallT1) {
            void *orig = VerifyAndPatchCall(pCallT1, NULL, (void *)hk_adv_draw_temple1, "AdvTemple1");
            if (orig && *(unsigned char *)orig == 0x55) {
                g_pImgAdvTemple1 = *(void ***)((char *)orig + 4);
            }
        }

        void *pCallT2 = FindPattern("E8 ?? ?? ?? ?? 8B 87 C8 01 00 00");
        if (pCallT2) {
            void *orig = VerifyAndPatchCall(pCallT2, NULL, (void *)hk_adv_draw_temple2, "AdvTemple2");
            if (orig && *(unsigned char *)orig == 0x55) {
                g_pImgAdvTemple2V = *(void ***)((char *)orig + 0x1E);
                g_pImgAdvTemple2  = *(void ***)((char *)orig + 0x35);
            }
        }

        void *pCallT3 = FindPattern("E8 ?? ?? ?? ?? 8B 8F CC 01 00 00");
        if (pCallT3) {
            void *orig = VerifyAndPatchCall(pCallT3, NULL, (void *)hk_adv_draw_temple3, "AdvTemple3");
            if (orig && *(unsigned char *)orig == 0x55) {
                g_pImgAdvTemple3V = *(void ***)((char *)orig + 0x21);
                g_pImgAdvTemple3  = *(void ***)((char *)orig + 0x38);
            }
        }

        void *pCallT4 = FindPattern("E8 ?? ?? ?? ?? E9 ?? ?? ?? ?? 90 6A 00");
        if (pCallT4) {
            void *orig = VerifyAndPatchCall(pCallT4, NULL, (void *)hk_adv_draw_temple4, "AdvTemple4");
            if (orig && *(unsigned char *)orig == 0x55) {
                g_pImgAdvTemple4  = *(void ***)((char *)orig + 0x1F);
                g_pImgAdvMiddle   = *(void ***)((char *)orig + 0x43);
            }
        }

        void *pAdvHsTitle = FindPattern("C8 01 00 00 52");
        if (pAdvHsTitle) {
            g_eng.adv_hs_title_x = *(DWORD *)pAdvHsTitle;
            DWORD val = AdvHsTitleX();
            VerifyAndPatchDword(pAdvHsTitle, g_eng.adv_hs_title_x, val, "AdvHighscoreTitleX");
            LogF("[ADV_RUNTIME] Patch AdvHighscoreTitleX: %u", val);
        }
    } else {
        char *pAdvBackCall = (char *)FindPattern("A1 ?? ?? ?? ?? 6A 00 6A 00 50 8B CE E8 ?? ?? ?? ?? 8B 0D ?? ?? ?? ?? 6A 00 6A 00 51 8B CE E8 ?? ?? ?? ?? 8B 15");
        if (pAdvBackCall) {
            g_pImgAdvBack = *(void ***)(pAdvBackCall + 1);
            VerifyAndPatchCall(pAdvBackCall - 43, NULL, (void *)hk_DrawAdvSkyTiled, "AdvSkyTile1");
            VerifyAndPatchCall(pAdvBackCall - 26, NULL, (void *)hk_DrawSkyNoop, "AdvSkyTile2");
            VerifyAndPatchCall(pAdvBackCall - 5, NULL, (void *)hk_DrawSkyNoop, "AdvSkyTile3");
            VerifyAndPatchCall(pAdvBackCall + 12, NULL, (void *)hk_DrawAdventureBack, "AdvBackDrawImage");

            g_eng.adv_hs_title_x = *(DWORD *)(pAdvBackCall + 0x2C);
            DWORD val_hs = AdvHsTitleX();
            VerifyAndPatchDword(pAdvBackCall + 0x2C, g_eng.adv_hs_title_x, val_hs, "AdvHighscoreTitleX");
            LogF("[ADV_RUNTIME] Patch AdvHighscoreTitleX: %u", val_hs);
            VerifyAndPatchCall(pAdvBackCall + 0x33, NULL, (void *)hk_DrawAdventureHsTitle, "AdvHsTitleDrawImage");
        }

        char *pAdvTemples = (char *)FindPattern("56 8B CF E8 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 6A 00 50 8B CE E8");
        if (pAdvTemples) {
            void *orig4 = VerifyAndPatchCall(pAdvTemples + 0x03, NULL, (void *)hk_adv_draw_temple4, "AdvTemple4");
            if (orig4 && *(unsigned char *)orig4 == 0x55) {
                g_pImgAdvTemple4  = *(void ***)((char *)orig4 + 0x24);
                g_pImgAdvMiddle   = *(void ***)((char *)orig4 + 0x48);
            }
            void *orig3 = VerifyAndPatchCall(pAdvTemples + 0x1B, NULL, (void *)hk_adv_draw_temple3, "AdvTemple3");
            if (orig3 && *(unsigned char *)orig3 == 0x55) {
                g_pImgAdvTemple3V = *(void ***)((char *)orig3 + 0x26);
                g_pImgAdvTemple3  = *(void ***)((char *)orig3 + 0x3D);
            }
            void *orig2 = VerifyAndPatchCall(pAdvTemples + 0x45, NULL, (void *)hk_adv_draw_temple2, "AdvTemple2");
            if (orig2 && *(unsigned char *)orig2 == 0x55) {
                g_pImgAdvTemple2V = *(void ***)((char *)orig2 + 0x23);
                g_pImgAdvTemple2  = *(void ***)((char *)orig2 + 0x3A);
            }
            void *orig1 = VerifyAndPatchCall(pAdvTemples + 0x6F, NULL, (void *)hk_adv_draw_temple1, "AdvTemple1");
            if (orig1 && *(unsigned char *)orig1 == 0x55) {
                g_pImgAdvTemple1  = *(void ***)((char *)orig1 + 0x04);
            }
        }
    }

    void *pAdvBottomBoxY = FindPattern("7E 01 00 00 68 21 01 00 00");
    if (pAdvBottomBoxY) {
        DWORD val_y = AdvBottomBoxY();
        DWORD val_x = AdvBottomBoxX();
        VerifyAndPatchDword(pAdvBottomBoxY, 382, val_y, "AdvBottomBoxY");
        VerifyAndPatchDword((char*)pAdvBottomBoxY + 5, 289, val_x, "AdvBottomBoxX");
        LogF("[ADV_RUNTIME] Patch AdvBottomBoxY: %u", val_y);
        LogF("[ADV_RUNTIME] Patch AdvBottomBoxX: %u", val_x);
    }

    void *pAdvStageNum = FindPattern("68 8C 01 00 00 68 58 01 00 00 8D 45");
    if (pAdvStageNum) {
        DWORD val_y = AdvStageNumY();
        DWORD val_x = AdvStageNumX();
        VerifyAndPatchDword((char*)pAdvStageNum + 1, 396, val_y, "AdvStageNumY");
        VerifyAndPatchDword((char*)pAdvStageNum + 6, 344, val_x, "AdvStageNumX");
        LogF("[ADV_RUNTIME] Patch AdvStageNumY: %u", val_y);
        LogF("[ADV_RUNTIME] Patch AdvStageNumX: %u", val_x);
    }

    if (!is_vc80) {
        void *pAdvStageTextY = FindPattern("A6 01 00 00 8D 85 58 FF FF");
        if (pAdvStageTextY) {
            g_eng.adv_stage_text_y = *(DWORD *)pAdvStageTextY;
            DWORD val = AdvStageTextY();
            VerifyAndPatchDword(pAdvStageTextY, g_eng.adv_stage_text_y, val, "AdvStageTextY");
            LogF("[ADV_RUNTIME] Patch AdvStageTextY: %u", val);
        }
    } else {
        void *pAdvStageTextY = FindPattern("68 A6 01 00 00 8D 8D 28 FF FF FF");
        if (pAdvStageTextY) {
            g_eng.adv_stage_text_y = *(DWORD *)((char *)pAdvStageTextY + 1);
            DWORD val = AdvStageTextY();
            VerifyAndPatchDword((char *)pAdvStageTextY + 1, g_eng.adv_stage_text_y, val, "AdvStageTextY");
            LogF("[ADV_RUNTIME] Patch AdvStageTextY: %u", val);
        }
    }

    void *pAdvStageCenterX = FindPattern(is_vc80
        ? "B9 46 01 00 00 2B C8 51 8D 55 98 52 8B CE E8"
        : "46 01 00 00 2B C8 51 8D 55 CC");
    if (pAdvStageCenterX) {
        char *px = is_vc80 ? ((char *)pAdvStageCenterX + 1) : (char *)pAdvStageCenterX;
        g_eng.adv_stage_center_x = *(DWORD *)px;
        DWORD val = AdvStageTextCenterX();
        VerifyAndPatchDword(px, g_eng.adv_stage_center_x, val, "AdvStageCenterX");
        LogF("[ADV_RUNTIME] Patch AdvStageCenterX: %u", val);
    }

    void *pAdvSubtitleY = FindPattern("C8 01 00 00 B9 46 01 00 00");
    if (pAdvSubtitleY) {
        DWORD val = AdvSubtitleY();
        VerifyAndPatchDword(pAdvSubtitleY, 456, val, "AdvSubtitleY");
        LogF("[ADV_RUNTIME] Patch AdvSubtitleY: %u", val);
    }

    void *pAdvSubtitleCenterX = FindPattern(is_vc80
        ? "68 ?? ?? ?? ?? B9 46 01 00 00 2B C8 51 8D 55 D4 52 8B CE E8"
        : "46 01 00 00 2B C8 51 8D 55 A0 52 8B CE E8");
    if (pAdvSubtitleCenterX) {
        char *px = is_vc80 ? ((char *)pAdvSubtitleCenterX + 6) : (char *)pAdvSubtitleCenterX;
        DWORD val = AdvSubtitleCenterX();
        VerifyAndPatchDword(px, 326, val, "AdvSubtitleCenterX");
        LogF("[ADV_RUNTIME] Patch AdvSubtitleCenterX: %u", val);
    }

    if (!is_vc80) {
        void *pAdvHsTitleCall = FindPattern("8B 15 90 80 54 00 6A 00 68 ?? ?? ?? ?? 52 8B CE E8");
        if (pAdvHsTitleCall) {
            VerifyAndPatchCall((char *)pAdvHsTitleCall + 16, NULL, (void *)hk_DrawAdventureHsTitle, "AdvHsTitleDrawImage");
        }

        void *pAdvHsScoresX = FindPattern("3F 02 00 00 53 8D 8D 00");
        if (pAdvHsScoresX) {
            g_eng.adv_hs_scores_x = *(DWORD *)pAdvHsScoresX;
            DWORD val = AdvHsScoresX();
            VerifyAndPatchDword(pAdvHsScoresX, g_eng.adv_hs_scores_x, val, "AdvHighscoreScoresX");
            LogF("[ADV_RUNTIME] Patch AdvHighscoreScoresX: %u", val);
        }

        void *pAdvScoreCall = FindPattern("83 C0 46 50 68 ?? ?? ?? ?? 53 8D 8D 00 FF FF FF E8");
        if (pAdvScoreCall) {
            VerifyAndPatchCall((char *)pAdvScoreCall + 16, NULL, (void *)hk_DrawAdventureScore, "AdvScoreDrawString");
        }

        void *pAdvHsDateX = FindPattern("37 02 00 00 6A 00 6A 00 8D 8D 00 FF FF FF");
        if (pAdvHsDateX) {
            g_eng.adv_hs_date_x = *(DWORD *)pAdvHsDateX;
            DWORD val = AdvHsDateX();
            VerifyAndPatchDword(pAdvHsDateX, g_eng.adv_hs_date_x, val, "AdvHighscoreDateX");
            LogF("[ADV_RUNTIME] Patch AdvHighscoreDateX: %u", val);
        }

        void *pAdvHsNamesX = FindPattern("D6 01 00 00 8D 43 0C 50 8D");
        if (pAdvHsNamesX) {
            g_eng.adv_hs_names_x = *(DWORD *)pAdvHsNamesX;
            DWORD val = AdvHsNamesX();
            VerifyAndPatchDword(pAdvHsNamesX, g_eng.adv_hs_names_x, val, "AdvHighscoreNamesX");
            LogF("[ADV_RUNTIME] Patch AdvHighscoreNamesX: %u", val);
        }

        void *pAdvNameCall = FindPattern("83 C0 46 50 68 ?? ?? ?? ?? 8D 43 0C 50 8D 8D 00 FF FF FF E8");
        if (pAdvNameCall) {
            VerifyAndPatchCall((char *)pAdvNameCall + 19, NULL, (void *)hk_DrawAdventureName, "AdvNameDrawString");
        }

        void *pAdvInfoBox = FindPattern("C7 45 90 14 00 00 00 C7 45 94 3C 00 00 00 C7 45 98 96 00 00 00 C7 45 9C 64 00 00 00 E8 ?? ?? ?? ?? 68 4C 53 28 00");
        if (pAdvInfoBox) {
            DWORD val_x = AdvInfoBoxX();
            DWORD val_y = AdvInfoBoxY();
            DWORD val_w = (DWORD)AdvInfoBoxW();
            DWORD val_h = AdvInfoBoxH();
            VerifyAndPatchDword((char*)pAdvInfoBox + 3,  20,  val_x, "AdvInfoBoxX");
            VerifyAndPatchDword((char*)pAdvInfoBox + 10, 60,  val_y, "AdvInfoBoxY");
            VerifyAndPatchDword((char*)pAdvInfoBox + 17, 150, val_w, "AdvInfoBoxW");
            VerifyAndPatchDword((char*)pAdvInfoBox + 24, 100, val_h, "AdvInfoBoxH");
            LogF("[ADV_RUNTIME] Patch AdvInfoBoxX: %u", val_x);
            LogF("[ADV_RUNTIME] Patch AdvInfoBoxY: %u", val_y);
            LogF("[ADV_RUNTIME] Patch AdvInfoBoxW: %u", val_w);
            LogF("[ADV_RUNTIME] Patch AdvInfoBoxH: %u", val_h);
        }

        void *pAdvInfoCall = FindPattern("56 8B CF FF 92 88 00 00 00 83 7D");
        if (pAdvInfoCall) {
            PatchCall6((char *)pAdvInfoCall + 3, (void *)hk_AdventureWordWrap, "AdvInfoWordWrap");
        }
    } else {
        char *pAdvScore = (char *)FindPattern("83 C0 46 50 8B 45 94 68 3F 02 00 00 50 8D 8D C0 FE FF FF E8");
        if (pAdvScore) {
            g_eng.adv_hs_scores_x = *(DWORD *)(pAdvScore + 8);
            DWORD val = AdvHsScoresX();
            VerifyAndPatchDword(pAdvScore + 8, g_eng.adv_hs_scores_x, val, "AdvHighscoreScoresX");
            LogF("[ADV_RUNTIME] Patch AdvHighscoreScoresX: %u", val);
            VerifyAndPatchCall(pAdvScore + 19, NULL, (void *)hk_DrawAdventureScore, "AdvScoreDrawString");
        }
        char *pAdvDate = (char *)FindPattern("68 E0 01 00 00 68 37 02 00 00 6A 00 6A 00 8D 8D C0 FE FF FF E8");
        if (pAdvDate) {
            VerifyAndPatchDword(pAdvDate + 1, 480, (DWORD)content_h, "AdvHighscoreClipH");
            g_eng.adv_hs_date_x = *(DWORD *)(pAdvDate + 6);
            DWORD val = AdvHsDateX();
            VerifyAndPatchDword(pAdvDate + 6, g_eng.adv_hs_date_x, val, "AdvHighscoreDateX");
            LogF("[ADV_RUNTIME] Patch AdvHighscoreDateX: %u", val);
        }
        void *pAdvWW = FindPattern("8B 17 8B 92 00 01 00 00 6A FF 6A 0E 8D 45 B8 50 8D 8D 74 FF FF FF");
        PatchMovEdxNop(pAdvWW, 8, (void *)hk_AdventureWordWrap, "AdvInfoWordWrap");

        char *pAdvName = (char *)FindPattern("8B 4D 94 83 C0 46 50 68 D6 01 00 00 51 8D 8D C0 FE FF FF E8");
        if (pAdvName) {
            g_eng.adv_hs_names_x = *(DWORD *)(pAdvName + 8);
            DWORD val = AdvHsNamesX();
            VerifyAndPatchDword(pAdvName + 8, g_eng.adv_hs_names_x, val, "AdvHighscoreNamesX");
            LogF("[ADV_RUNTIME] Patch AdvHighscoreNamesX: %u", val);
            VerifyAndPatchCall(pAdvName + 19, NULL, (void *)hk_DrawAdventureName, "AdvNameDrawString");
        }

        char *pAdvInfoBox = (char *)FindPattern("C7 85 74 FF FF FF 14 00 00 00 C7 85 78 FF FF FF 3C 00 00 00 C7 85 7C FF FF FF 96 00 00 00 C7 45 80 64 00 00 00 E8 ?? ?? ?? ?? 68 4C 53 28 00");
        if (pAdvInfoBox) {
            DWORD val_x = AdvInfoBoxX();
            DWORD val_y = AdvInfoBoxY();
            DWORD val_w = (DWORD)AdvInfoBoxW();
            DWORD val_h = AdvInfoBoxH();
            VerifyAndPatchDword(pAdvInfoBox + 6,  20,  val_x, "AdvInfoBoxX");
            VerifyAndPatchDword(pAdvInfoBox + 16, 60,  val_y, "AdvInfoBoxY");
            VerifyAndPatchDword(pAdvInfoBox + 26, 150, val_w, "AdvInfoBoxW");
            VerifyAndPatchDword(pAdvInfoBox + 33, 100, val_h, "AdvInfoBoxH");
            LogF("[ADV_RUNTIME] Patch AdvInfoBoxX: %u", val_x);
            LogF("[ADV_RUNTIME] Patch AdvInfoBoxY: %u", val_y);
            LogF("[ADV_RUNTIME] Patch AdvInfoBoxW: %u", val_w);
            LogF("[ADV_RUNTIME] Patch AdvInfoBoxH: %u", val_h);
        }
    }

    /* 7. GauntletScreen: VTable Resize hook + Draw coords + preview box */
    void *fnGauntResize = FindPattern(is_vc80
        ? "55 8B EC 8B 45 14 53 8B 5D 0C 56 57 8B 7D 08 8B F1 8B 4D 10 50 51 53 57 8B CE E8 ?? ?? ?? ?? 8B 8E 90 00 00 00"
        : "55 8B EC 8B 45 14 53 8B 5D 0C 56 57 8B 7D 08 8B F1 8B 4D 10 50 51 53 57 8B CE E8 ?? ?? ?? ?? 8B 4E 60");
    PatchHookVTableResize(fnGauntResize, hk_gauntlet_resize, "ZRES", "GauntletScreen");

    void *pGauntBackCall = FindPattern("8B 0D ?? ?? ?? ?? 6A 00 6A 00 51 8B CE E8 ?? ?? ?? ?? 8B 15 ?? ?? ?? ?? 6A 00 6A 00 52 8B CE E8");
    if (pGauntBackCall) {
        g_pImgGauntScreen = *(void ***)((char *)pGauntBackCall + 2);
        VerifyAndPatchCall((char *)pGauntBackCall - (is_vc80 ? 67 : 64), NULL, (void *)hk_DrawGauntSkyTiled, "GauntSkyTile1");
        VerifyAndPatchCall((char *)pGauntBackCall - (is_vc80 ? 50 : 47), NULL, (void *)hk_DrawGauntSkyNoop, "GauntSkyTile2");
        VerifyAndPatchCall((char *)pGauntBackCall - (is_vc80 ? 29 : 26), NULL, (void *)hk_DrawGauntSkyNoop, "GauntSkyTile3");
        VerifyAndPatchCall((char *)pGauntBackCall + 13, NULL, (void *)hk_DrawGauntletScreenBack, "GauntScreenBackDrawImage");
    }

    void *pGauntDoorFrameY = FindPattern("DC 00 00 00 68 AA 00 00 00");
    if (pGauntDoorFrameY) {
        DWORD val_df_y = GauntDoorFrameY();
        DWORD val_df_x = GauntDoorFrameX();
        VerifyAndPatchDword(pGauntDoorFrameY, 220, val_df_y, "GauntDoorFrameY");
        VerifyAndPatchDword((char*)pGauntDoorFrameY + 5, 170, val_df_x, "GauntDoorFrameX");
        LogF("[GAUNT_RUNTIME] Patch GauntDoorFrameY: %u", val_df_y);
        LogF("[GAUNT_RUNTIME] Patch GauntDoorFrameX: %u", val_df_x);

        unsigned char *call_site = (unsigned char *)pGauntDoorFrameY + 12;
        if (*call_site == 0xE8) {
            DWORD old_prot;
            VirtualProtect(call_site, 5, PAGE_EXECUTE_READWRITE, &old_prot);
            *(int *)(call_site + 1) = (int)((uintptr_t)ZRH_DrawGauntletThumbnail - ((uintptr_t)call_site + 5));
            VirtualProtect(call_site, 5, old_prot, &old_prot);
            LogF("[ZRES] Hooked GauntletScreen preview DrawImage @ %p -> %p", call_site, ZRH_DrawGauntletThumbnail);
        }
    }

    if (!is_vc80) {
        /* Hook GauntletScreen::UpdateThumbnail door overlay DrawImage (LOCKED and RANDOM cards) */
        void *pGauntDoorOverlay = FindPattern("8B 56 7C 57 57 52 8D 8D 2C FF FF FF E8");
        if (pGauntDoorOverlay) {
            unsigned char *call_site = (unsigned char *)pGauntDoorOverlay + 12;
            if (*call_site == 0xE8) {
                DWORD old_prot;
                VirtualProtect(call_site, 5, PAGE_EXECUTE_READWRITE, &old_prot);
                *(int *)(call_site + 1) = (int)((uintptr_t)hk_draw_gauntlet_card - ((uintptr_t)call_site + 5));
                VirtualProtect(call_site, 5, old_prot, &old_prot);
                LogF("[ZRES] Hooked GauntletScreen UpdateThumbnail door overlay DrawImage @ %p -> %p", call_site, hk_draw_gauntlet_card);
            }
        }
    } else {
        void *pGauntDoorOverlay = FindPattern("8B 86 AC 00 00 00 6A 00 6A 00 50 8D 8D EC FC FF FF E8");
        if (pGauntDoorOverlay) {
            unsigned char *call_site = (unsigned char *)pGauntDoorOverlay + 17;
            if (*call_site == 0xE8) {
                DWORD old_prot;
                VirtualProtect(call_site, 5, PAGE_EXECUTE_READWRITE, &old_prot);
                *(int *)(call_site + 1) = (int)((uintptr_t)hk_draw_gauntlet_card - ((uintptr_t)call_site + 5));
                VirtualProtect(call_site, 5, old_prot, &old_prot);
                FlushInstructionCache(GetCurrentProcess(), call_site, 5);
                LogF("[ZRES] Hooked GauntletScreen UpdateThumbnail door overlay DrawImage (VC80) @ %p -> %p", call_site, hk_draw_gauntlet_card);
            }
        }
    }

    void *pGauntHsTitleX = FindPattern("B2 01 00 00 50");
    if (pGauntHsTitleX) {
        g_eng.gaunt_hs_title_x = *(DWORD *)pGauntHsTitleX;
        DWORD val = GauntHsTitleX();
        VerifyAndPatchDword(pGauntHsTitleX, g_eng.gaunt_hs_title_x, val, "GauntHighscoreTitleX");
        LogF("[GAUNT_RUNTIME] Patch GauntHighscoreTitleX: %u", val);
    }

    if (!is_vc80) {
        void *pGauntDoorNameY = FindPattern("AB 01 00 00 8D 45 BC 50 8B");
        if (pGauntDoorNameY) {
            g_eng.gaunt_door_name_y = *(DWORD *)pGauntDoorNameY;
            DWORD val = GauntDoorNameY();
            VerifyAndPatchDword(pGauntDoorNameY, g_eng.gaunt_door_name_y, val, "GauntDoorNameY");
            LogF("[GAUNT_RUNTIME] Patch GauntDoorNameY: %u", val);
        }
    }

    void *pGauntDoorNameX = FindPattern("AA 00 00 00 50 8D");
    if (pGauntDoorNameX) {
        g_eng.gaunt_door_name_x = *(DWORD *)pGauntDoorNameX;
        DWORD val = GauntDoorNameX();
        VerifyAndPatchDword(pGauntDoorNameX, g_eng.gaunt_door_name_x, val, "GauntDoorNameX");
        LogF("[GAUNT_RUNTIME] Patch GauntDoorNameX: %u", val);
    }

    if (!is_vc80) {
        void *pGauntDoorNameW = FindPattern("8B 4F 74 8B 51 04 2B D0 8B C2 99");
        if (pGauntDoorNameW) {
            unsigned char expected[6] = { 0x8B, 0x4F, 0x74, 0x8B, 0x51, 0x04 };
            unsigned char repl[6]     = { 0xBA, 0, 0, 0, 0, 0x90 };
            DWORD frame_w = (DWORD)GetGauntletFrameW();
            *(DWORD *)(repl + 1) = frame_w;
            VerifyAndPatchBytes(pGauntDoorNameW, expected, repl, 6, "GauntDoorNameW");
            LogF("[GAUNT_RUNTIME] Patch GauntDoorNameW (imm): %u", frame_w);
        }

        void *pGauntPracticeY = FindPattern("04 01 00 00 8D 45 BC");
        if (pGauntPracticeY) {
            DWORD val = GauntPracticeTextY();
            VerifyAndPatchDword(pGauntPracticeY, 260, val, "GauntPracticeTextY");
            LogF("[GAUNT_RUNTIME] Patch GauntPracticeTextY: %u", val);
        }
    } else {
        char *pGDNW = (char *)FindPattern("8B 8F A4 00 00 00 8B 51 24 2B D0 8B C2 99");
        if (pGDNW) {
            g_eng.gaunt_door_name_y = *(DWORD *)(pGDNW - 12);
            DWORD val_y = GauntDoorNameY();
            VerifyAndPatchDword(pGDNW - 12, g_eng.gaunt_door_name_y, val_y, "GauntDoorNameY");
            LogF("[GAUNT_RUNTIME] Patch GauntDoorNameY: %u", val_y);
            PatchImm8B4(pGDNW, 0, 9, "GauntDoorNameW", (DWORD)GetGauntletFrameW());
        }
        char *pGPY = (char *)FindPattern("68 04 01 00 00 8D 45 D4 50 8B CB FF D2");
        if (pGPY) {
            DWORD val = GauntPracticeTextY();
            VerifyAndPatchDword(pGPY + 1, 260, val, "GauntPracticeTextY");
            LogF("[GAUNT_RUNTIME] Patch GauntPracticeTextY: %u", val);
        }
    }

    void *pGauntPracticeX = FindPattern("96 00 00 00 52 8D");
    if (pGauntPracticeX) {
        DWORD val = GauntPracticeTextX();
        VerifyAndPatchDword(pGauntPracticeX, 150, val, "GauntPracticeTextX");
        LogF("[GAUNT_RUNTIME] Patch GauntPracticeTextX: %u", val);
    }

    void *pGauntCustomMap = FindPattern("68 04 01 00 00 68 ?? ?? ?? ?? 8D 45 ?? 50 89 F1");
    if (pGauntCustomMap) {
        DWORD old_x = *(DWORD *)((char *)pGauntCustomMap + 6);
        DWORD val_y = (DWORD)GauntCustomMapTagY();
        DWORD val_x = (DWORD)GauntCustomMapTagX();
        VerifyAndPatchDword((char *)pGauntCustomMap + 1, 260, val_y, "GauntCustomMapTagY");
        VerifyAndPatchDword((char *)pGauntCustomMap + 6, old_x, val_x, "GauntCustomMapTagX");
        LogF("[GAUNT_RUNTIME] Patch GauntCustomMapTagY: %u", val_y);
        LogF("[GAUNT_RUNTIME] Patch GauntCustomMapTagX: %u", val_x);
    }

    if (!is_vc80) {
        void *pGauntPracticeW = FindPattern("8B 4F 74 8B 51 04 2B D0 81 C2");
        if (pGauntPracticeW) {
            unsigned char expected[6] = { 0x8B, 0x4F, 0x74, 0x8B, 0x51, 0x04 };
            unsigned char repl[6]     = { 0xBA, 0, 0, 0, 0, 0x90 };
            DWORD frame_w = (DWORD)GetGauntletFrameW();
            *(DWORD *)(repl + 1) = frame_w;
            VerifyAndPatchBytes(pGauntPracticeW, expected, repl, 6, "GauntPracticeTextW");
            LogF("[GAUNT_RUNTIME] Patch GauntPracticeTextW (imm): %u", frame_w);
        }

        void *pGauntGemY = FindPattern("DC 00 00 00 2B C3");
        if (pGauntGemY) {
            DWORD val = GauntGemY();
            VerifyAndPatchDword(pGauntGemY, 220, val, "GauntGemY");
            LogF("[GAUNT_RUNTIME] Patch GauntGemY: %u", val);
        }
    } else {
        void *pGauntPracticeW = FindPattern("8B 8F A4 00 00 00 8B 51 24 2B D0 81 C2");
        PatchImm8B4(pGauntPracticeW, 0, 9, "GauntPracticeTextW", (DWORD)GetGauntletFrameW());

        void *pGauntGemY = FindPattern("B8 DC 00 00 00 2B 41 28 50");
        if (pGauntGemY) {
            DWORD val = GauntGemY();
            VerifyAndPatchDword((char *)pGauntGemY + 1, 220, val, "GauntGemY");
            LogF("[GAUNT_RUNTIME] Patch GauntGemY: %u", val);
        }
    }

    void *pGauntGemX = FindPattern("30 02 00 00 2B D0");
    if (pGauntGemX) {
        DWORD val = GauntGemX();
        VerifyAndPatchDword(pGauntGemX, 560, val, "GauntGemX");
        LogF("[GAUNT_RUNTIME] Patch GauntGemX: %u", val);
    }

    void *pGauntGem3X = FindPattern("BB 30 02 00 00 2B D8");
    if (pGauntGem3X) {
        DWORD val = GauntGemX();
        VerifyAndPatchDword((char*)pGauntGem3X + 1, 560, val, "GauntGem3X");
        LogF("[GAUNT_RUNTIME] Patch GauntGem3X: %u", val);
    }

    void *pGauntGem3Y = FindPattern("B8 DC 00 00 00 2B C1");
    if (pGauntGem3Y) {
        DWORD val = GauntGemY();
        VerifyAndPatchDword((char*)pGauntGem3Y + 1, 220, val, "GauntGem3Y");
        LogF("[GAUNT_RUNTIME] Patch GauntGem3Y: %u", val);
    }

    if (!is_vc80) {
        void *pGauntGem2Y = FindPattern("BA DC 00 00 00 2B D3");
        if (pGauntGem2Y) {
            DWORD val = GauntGemY();
            VerifyAndPatchDword((char*)pGauntGem2Y + 1, 220, val, "GauntGem2Y");
            LogF("[GAUNT_RUNTIME] Patch GauntGem2Y: %u", val);
        }

        void *pGauntTitleCall = FindPattern("8B 15 DC 7E 54 00 6A 00 6A 00 52 8B CE E8");
        if (pGauntTitleCall) {
            VerifyAndPatchCall((char *)pGauntTitleCall + 13, NULL, (void *)hk_DrawGauntletTitle, "GauntTitleDrawImage");
        }
    } else {
        void *pGauntGem2Y = FindPattern("BA DC 00 00 00 2B 51 28 52 EB");
        if (pGauntGem2Y) {
            DWORD val = GauntGemY();
            VerifyAndPatchDword((char*)pGauntGem2Y + 1, 220, val, "GauntGem2Y");
            LogF("[GAUNT_RUNTIME] Patch GauntGem2Y: %u", val);
        }

        char *pGauntTitleCall = (char *)FindPattern("8B 15 ?? ?? ?? ?? 6A 00 6A 00 52 8B CE E8 ?? ?? ?? ?? A1 ?? ?? ?? ?? 6A 00 68 ?? ?? 00 00");
        if (pGauntTitleCall) {
            VerifyAndPatchCall(pGauntTitleCall + 13, NULL, (void *)hk_DrawGauntletTitle, "GauntTitleDrawImage");
        }
    }

    void *pGauntHsTitleCall = FindPattern("A1 ?? ?? ?? ?? 6A 00 68 ?? ?? ?? ?? 50 8B CE E8");
    if (pGauntHsTitleCall) {
        VerifyAndPatchCall((char *)pGauntHsTitleCall + 15, NULL, (void *)hk_DrawGauntletHsTitle, "GauntHsTitleDrawImage");
    }

    if (!is_vc80) {
        void *pGauntHsScoresX = FindPattern("3F 02 00 00 53 8D 8D 38");
        if (pGauntHsScoresX) {
            g_eng.gaunt_hs_scores_x = *(DWORD *)pGauntHsScoresX;
            DWORD val = GauntHsScoresX();
            VerifyAndPatchDword(pGauntHsScoresX, g_eng.gaunt_hs_scores_x, val, "GauntHighscoreScoresX");
            LogF("[GAUNT_RUNTIME] Patch GauntHighscoreScoresX: %u", val);
        }

        void *pGauntScoreCall = FindPattern("83 C0 46 50 68 ?? ?? ?? ?? 53 8D 8D 38 FF FF FF E8");
        if (pGauntScoreCall) {
            VerifyAndPatchCall((char *)pGauntScoreCall + 16, NULL, (void *)hk_DrawGauntletScore, "GauntScoreDrawString");
        }

        void *pGauntHsNamesX = FindPattern("BD 01 00 00 8D");
        if (pGauntHsNamesX) {
            g_eng.gaunt_hs_names_x = *(DWORD *)pGauntHsNamesX;
            DWORD val = GauntHsNamesX();
            VerifyAndPatchDword(pGauntHsNamesX, g_eng.gaunt_hs_names_x, val, "GauntHighscoreNamesX");
            LogF("[GAUNT_RUNTIME] Patch GauntHighscoreNamesX: %u", val);
        }

        void *pGauntNameCall = FindPattern("83 C0 46 50 68 ?? ?? ?? ?? 8D 43 0C 50 8D 8D 38 FF FF FF E8");
        if (pGauntNameCall) {
            VerifyAndPatchCall((char *)pGauntNameCall + 19, NULL, (void *)hk_DrawGauntletName, "GauntNameDrawString");
        }

        void *pGauntHsClipX = FindPattern("37 02 00 00 6A 00 6A 00 8D 8D 38 FF FF FF");
        if (pGauntHsClipX) {
            VerifyAndPatchDword((char*)pGauntHsClipX - 5, 480, (DWORD)content_h, "GauntHighscoreClipH");
            LogF("[GAUNT_RUNTIME] Patch GauntHighscoreClipH: %u", (DWORD)content_h);
            g_eng.gaunt_hs_clip_w = *(DWORD *)pGauntHsClipX;
            DWORD val_clip_w = GauntHsClipW();
            VerifyAndPatchDword(pGauntHsClipX, g_eng.gaunt_hs_clip_w, val_clip_w, "GauntHighscoreClipW");
            LogF("[GAUNT_RUNTIME] Patch GauntHighscoreClipW: %u", val_clip_w);
        }

        void *pGauntInfoBox = FindPattern("C7 45 90 14 00 00 00 C7 45 94 3C 00 00 00 C7 45 98 96 00 00 00 C7 45 9C 64 00 00 00 E8 ?? ?? ?? ?? 68 0A 01 5B 00");
        if (pGauntInfoBox) {
            DWORD val_ib_x = GauntInfoBoxX();
            DWORD val_ib_y = GauntInfoBoxY();
            DWORD val_ib_w = (DWORD)((g_layout.gaunt_labels_space_w == 1200) ? 150 : GauntInfoBoxW());
            DWORD val_ib_h = GauntInfoBoxH();
            VerifyAndPatchDword((char*)pGauntInfoBox + 3,  20,  val_ib_x, "GauntInfoBoxX");
            VerifyAndPatchDword((char*)pGauntInfoBox + 10, 60,  val_ib_y, "GauntInfoBoxY");
            VerifyAndPatchDword((char*)pGauntInfoBox + 17, 150, val_ib_w, "GauntInfoBoxW");
            VerifyAndPatchDword((char*)pGauntInfoBox + 24, 100, val_ib_h, "GauntInfoBoxH");
            LogF("[GAUNT_RUNTIME] Patch GauntInfoBoxX: %u", val_ib_x);
            LogF("[GAUNT_RUNTIME] Patch GauntInfoBoxY: %u", val_ib_y);
            LogF("[GAUNT_RUNTIME] Patch GauntInfoBoxW: %u", val_ib_w);
            LogF("[GAUNT_RUNTIME] Patch GauntInfoBoxH: %u", val_ib_h);
        }

        void *pGauntInfoCall = FindPattern("8B CF C6 45 FC 03 FF 92 88 00 00 00");
        if (pGauntInfoCall) {
            PatchCall6((char *)pGauntInfoCall + 6, (void *)hk_GauntletWordWrap, "GauntInfoWordWrap");
        }
    } else {
        char *pGS = (char *)FindPattern("83 C0 46 50 8B 45 CC 68 3F 02 00 00 50 8D 8D 1C FF FF FF E8");
        if (pGS) {
            g_eng.gaunt_hs_scores_x = *(DWORD *)(pGS + 8);
            DWORD val = GauntHsScoresX();
            VerifyAndPatchDword(pGS + 8, g_eng.gaunt_hs_scores_x, val, "GauntHighscoreScoresX");
            LogF("[GAUNT_RUNTIME] Patch GauntHighscoreScoresX: %u", val);
            VerifyAndPatchCall(pGS + 19, NULL, (void *)hk_DrawGauntletScore, "GauntScoreDrawString");
        }
        char *pGN = (char *)FindPattern("8B 4D CC 83 C0 46 50 68 BD 01 00 00 51 8D 8D 1C FF FF FF E8");
        if (pGN) {
            g_eng.gaunt_hs_names_x = *(DWORD *)(pGN + 8);
            DWORD val = GauntHsNamesX();
            VerifyAndPatchDword(pGN + 8, g_eng.gaunt_hs_names_x, val, "GauntHighscoreNamesX");
            LogF("[GAUNT_RUNTIME] Patch GauntHighscoreNamesX: %u", val);
            VerifyAndPatchCall(pGN + 19, NULL, (void *)hk_DrawGauntletName, "GauntNameDrawString");
        }
        char *pGC = (char *)FindPattern("68 E0 01 00 00 68 37 02 00 00 6A 00 6A 00 8D 8D 1C FF FF FF E8");
        if (pGC) {
            VerifyAndPatchDword(pGC + 1, 480, (DWORD)content_h, "GauntHighscoreClipH");
            LogF("[GAUNT_RUNTIME] Patch GauntHighscoreClipH: %u", (DWORD)content_h);
            g_eng.gaunt_hs_clip_w = *(DWORD *)(pGC + 6);
            DWORD val_clip_w = GauntHsClipW();
            VerifyAndPatchDword(pGC + 6, g_eng.gaunt_hs_clip_w, val_clip_w, "GauntHighscoreClipW");
            LogF("[GAUNT_RUNTIME] Patch GauntHighscoreClipW: %u", val_clip_w);
        }
        char *pGIB = (char *)FindPattern("C7 45 84 14 00 00 00 C7 45 88 3C 00 00 00 C7 45 8C 96 00 00 00 C7 45 90 64 00 00 00 E8 ?? ?? ?? ?? 68 0A 01 5B 00");
        if (pGIB) {
            DWORD val_ib_x = GauntInfoBoxX();
            DWORD val_ib_y = GauntInfoBoxY();
            DWORD val_ib_w = (DWORD)((g_layout.gaunt_labels_space_w == 1200) ? 150 : GauntInfoBoxW());
            DWORD val_ib_h = GauntInfoBoxH();
            VerifyAndPatchDword(pGIB + 3,  20,  val_ib_x, "GauntInfoBoxX");
            VerifyAndPatchDword(pGIB + 10, 60,  val_ib_y, "GauntInfoBoxY");
            VerifyAndPatchDword(pGIB + 17, 150, val_ib_w, "GauntInfoBoxW");
            VerifyAndPatchDword(pGIB + 24, 100, val_ib_h, "GauntInfoBoxH");
            LogF("[GAUNT_RUNTIME] Patch GauntInfoBoxX: %u", val_ib_x);
            LogF("[GAUNT_RUNTIME] Patch GauntInfoBoxY: %u", val_ib_y);
            LogF("[GAUNT_RUNTIME] Patch GauntInfoBoxW: %u", val_ib_w);
            LogF("[GAUNT_RUNTIME] Patch GauntInfoBoxH: %u", val_ib_h);
        }
        void *pGauntWW = FindPattern("8B 17 8B 92 00 01 00 00 6A FF 6A 0E 8D 45 94 50 8D 4D 84");
        PatchMovEdxNop(pGauntWW, 8, (void *)hk_GauntletWordWrap, "GauntInfoWordWrap");
    }

    /* 8. MoreGamesScreen: VTable Resize hook & Background Centering Hook */
    void *fnMoreGamesResize = FindPattern(is_vc80
        ? "55 8B EC 8B 45 14 53 8B 5D 08 56 57 8B 7D 0C 8B F1 8B 4D 10 50 51 57 53 8B CE E8 ?? ?? ?? ?? 8B 8E 8C 00 00 00"
        : "55 8B EC 8B 45 14 53 8B 5D 08 56 57 8B 7D 0C 8B F1 8B 4D 10 50 51 57 53 8B CE E8 ?? ?? ?? ?? 8B 4E 5C 8B 11 68 96 00 00 00 68 FA 00 00 00");
    PatchHookVTableResize(fnMoreGamesResize, hk_moregames_resize, "MG_RUNTIME", "MoreGamesScreen");

    void *pMGBackCall = FindPattern("A1 ?? ?? ?? ?? 6A 00 6A 00 50 8B CE E8 ?? ?? ?? ?? 5E 5D");
    if (pMGBackCall) {
        g_pImgMoreGamesScreen = *(void ***)((char *)pMGBackCall + 1);
        VerifyAndPatchCall((char *)pMGBackCall + 12, NULL, (void *)hk_DrawMoreGamesScreenBack, "MoreGamesBackDrawImage");
    }

    /* 8b. Force in-game MoreGamesScreen: patch ZumaApp::ShowMoreGames URL branch */
    if (!is_vc80) {
        void *pMGBranch = FindPattern("C7 45 CC 0F 00 00 00 89 5D C8 88 5D B8 74 1E 8B 16 53 8D 45");
        if (pMGBranch) {
            VerifyAndPatchByte((char *)pMGBranch + 13, 0x74, 0xEB, "ForceMoreGamesScreen");
        }
    } else {
        void *pMGBranch = FindPattern("39 5D E8 89 7D B0 89 5D AC 88 5D 9C 74 24 8B 16");
        if (pMGBranch) {
            VerifyAndPatchByte((char *)pMGBranch + 12, 0x74, 0xEB, "ForceMoreGamesScreen");
        }
    }

    /* 9. In-Game & Overlay Fill / Buffer Patches */
    /* 9a. Board pause darkening layer: FillRect(g, 0, 0, 640, 480) */
    void *pBoardPauseFill = FindPattern("68 E0 01 00 00 68 80 02 00 00 6A 00 6A 00 8B CB");
    if (pBoardPauseFill) {
        VerifyAndPatchDword((char*)pBoardPauseFill + 1, 480, TARGET_H, "BoardPauseFillH");
        VerifyAndPatchDword((char*)pBoardPauseFill + 6, 640, TARGET_W, "BoardPauseFillW");
    }

    if (!is_vc80) {
        /* 9a2. Fix pause screen turning black: clamp mPauseFadeCount and keep board marked dirty */
        void *pPauseFade = FindPattern("8B 86 D8 00 00 00 83 F8 32 7F");
        if (pPauseFade) {
            char *pJump = (char *)pPauseFade + 9;
            DWORD old_prot;
            VirtualProtect(pJump, 2, PAGE_EXECUTE_READWRITE, &old_prot);
            pJump[0] = (char)0x7D; /* jge */
            pJump[1] = (char)0x07; /* +7 to 0x421D8E (calls MarkDirty every frame) */
            VirtualProtect(pJump, 2, old_prot, &old_prot);
            LogF("[ZRES] Patched Board::Update pause fade loop @ %p (7F AC -> 7D 07)", pJump);
        }
    } else {
        /* 9a2. VC80 Fix pause screen turning black: mPauseFadeCount (+0x108) */
        unsigned char *pPauseFade = (unsigned char *)FindPattern(
            "8B 86 08 01 00 00 83 F8 32 7F AA 8B 16 83 C0 01 89 86 08 01 00 00 8B 42 44");
        if (pPauseFade) {
            static const unsigned char repl[13] = {
                0x8B, 0x16,                         /* mov edx, [esi]          */
                0x7D, 0x09,                         /* jge +9 (MarkDirty)      */
                0x83, 0xC0, 0x01,                   /* add eax, 1              */
                0x89, 0x86, 0x08, 0x01, 0x00, 0x00  /* mov [esi+0x108], eax    */
            };
            DWORD old_prot;
            VirtualProtect(pPauseFade + 9, sizeof(repl), PAGE_EXECUTE_READWRITE, &old_prot);
            memcpy(pPauseFade + 9, repl, sizeof(repl));
            VirtualProtect(pPauseFade + 9, sizeof(repl), old_prot, &old_prot);
            FlushInstructionCache(GetCurrentProcess(), pPauseFade + 9, sizeof(repl));
            LogF("[ZRES] Patched VC80 Board::Update pause fade loop @ %p", pPauseFade + 9);
        }
    }

    /* 9b. CurveDrawer buffer: Image::Create(640, 480) */
    if (!is_vc80) {
        void *pCurveDrawerBuf = FindPattern("68 E0 01 00 00 89 44 BE 20 8B 10 68 80 02 00 00");
        if (pCurveDrawerBuf) {
            VerifyAndPatchDword((char*)pCurveDrawerBuf + 1, 480, TARGET_H, "CurveDrawerBufferH");
            VerifyAndPatchDword((char*)pCurveDrawerBuf + 12, 640, TARGET_W, "CurveDrawerBufferW");
        }
        /* 9c. Level background image buffer: Image::Create(640, 480) */
        void *pLevelDefaultBg = FindPattern("68 E0 01 00 00 89 46 4C 8B 10 68 80 02 00 00");
        if (pLevelDefaultBg) {
            VerifyAndPatchDword((char*)pLevelDefaultBg + 1, 480, TARGET_H, "LevelDefaultBgH");
            VerifyAndPatchDword((char*)pLevelDefaultBg + 11, 640, TARGET_W, "LevelDefaultBgW");
        }
        /* 9c-1b. BackgroundAlpha transition canvas (e.g. riverbed quake1..8): Image::Create(640, 480) */
        void *pBgAlphaBuf = FindPattern("68 E0 01 00 00 68 80 02 00 00 8D 4D A8 89 5D FC E8");
        if (pBgAlphaBuf) {
            VerifyAndPatchDword((char*)pBgAlphaBuf + 1, 480, TARGET_H, "BgAlphaTransitionBufH");
            VerifyAndPatchDword((char*)pBgAlphaBuf + 6, 640, TARGET_W, "BgAlphaTransitionBufW");
        }
        /* 9c-2. Level background image buffer pre-clear: hook Graphics ctor in Level::Load */
        void *pLevelBgGfx = FindPattern("8B 43 4C 50 8D 8D 58 FF FF FF E8");
        if (pLevelBgGfx) {
            g_orig_LevelBgGfxCtor = (fGfxCtorSingle)VerifyAndPatchCall(
                (char *)pLevelBgGfx + 10, NULL, (void *)hk_LevelBgGraphics, "LevelBgGraphicsCtor");
        }
        /* 9d. Sky fill background: FillRect(g, 0, 0, content_w, content_h) */
        void *pSkyFill = FindPattern("8D 55 F0 52 8B CE E8 ?? ?? ?? ?? 68 E0 01 00 00 68 80 02 00 00 6A 00 6A 00 8B CE");
        if (pSkyFill) {
            VerifyAndPatchDword((char*)pSkyFill + 12, 480, (DWORD)content_h, "SkyFillH");
            VerifyAndPatchDword((char*)pSkyFill + 17, 640, (DWORD)content_w, "SkyFillW");
        }
        /* 9e. MainMenuOverlay resize (0, 0, content_w, content_h) */
        void *pMMOverlayResize = FindPattern("68 E0 01 00 00 68 80 02 00 00 51 89 46 58");
        if (pMMOverlayResize) {
            VerifyAndPatchDword((char*)pMMOverlayResize + 1, 480, (DWORD)content_h, "MainMenuOverlayResizeH");
            VerifyAndPatchDword((char*)pMMOverlayResize + 6, 640, (DWORD)content_w, "MainMenuOverlayResizeW");
        }
    } else {
        void *pCurveDrawerBuf = FindPattern("89 44 BE 20 8B 10 68 E0 01 00 00 8B C8 8B 42 78 68 80 02 00 00");
        if (pCurveDrawerBuf) {
            VerifyAndPatchDword((char*)pCurveDrawerBuf + 7, 480, TARGET_H, "CurveDrawerBufferH");
            VerifyAndPatchDword((char*)pCurveDrawerBuf + 17, 640, TARGET_W, "CurveDrawerBufferW");
        }
        void *pLevelDefaultBg = FindPattern("89 46 4C 8B 10 68 E0 01 00 00 8B C8 8B 42 78 68 80 02 00 00");
        if (pLevelDefaultBg) {
            VerifyAndPatchDword((char*)pLevelDefaultBg + 6, 480, TARGET_H, "LevelDefaultBgH");
            VerifyAndPatchDword((char*)pLevelDefaultBg + 16, 640, TARGET_W, "LevelDefaultBgW");
        }
        void *pBgAlphaBuf = FindPattern("68 E0 01 00 00 68 80 02 00 00 8D 4D 84 C7 45 FC 00 00 00 00 E8");
        if (pBgAlphaBuf) {
            VerifyAndPatchDword((char*)pBgAlphaBuf + 1, 480, TARGET_H, "BgAlphaTransitionBufH");
            VerifyAndPatchDword((char*)pBgAlphaBuf + 6, 640, TARGET_W, "BgAlphaTransitionBufW");
        }
        void *pMMOverlayResize = FindPattern("68 E0 01 00 00 68 80 02 00 00 51 89 86 88 00 00 00");
        if (pMMOverlayResize) {
            VerifyAndPatchDword((char*)pMMOverlayResize + 1, 480, (DWORD)content_h, "MainMenuOverlayResizeH");
            VerifyAndPatchDword((char*)pMMOverlayResize + 6, 640, (DWORD)content_w, "MainMenuOverlayResizeW");
        }
        /* 9c-2. Level background image buffer pre-clear: hook Graphics ctor in Level::Load */
        void *pLevelBgGfx = FindPattern("8B 46 4C 50 8D 8D 44 FF FF FF E8");
        if (pLevelBgGfx) {
            g_orig_LevelBgGfxCtor = (fGfxCtorSingle)VerifyAndPatchCall(
                (char *)pLevelBgGfx + 10, NULL, (void *)hk_LevelBgGraphics, "LevelBgGraphicsCtor");
        }
    }

    void *pMMOverlayFill = FindPattern("68 E0 01 00 00 68 80 02 00 00 6A 00 6A 00 8B CF");
    if (pMMOverlayFill) {
        VerifyAndPatchDword((char*)pMMOverlayFill + 1, 480, (DWORD)content_h, "MainMenuOverlayFillH");
        VerifyAndPatchDword((char*)pMMOverlayFill + 6, 640, (DWORD)content_w, "MainMenuOverlayFillW");
    }

    /* 9f. ScreenFade fill & LoadingScreen fill */
    void *pScreenFadeFill = FindPattern("8D 4D F0 E8 ?? ?? ?? ?? 8B 75 08 50 8B CE E8 ?? ?? ?? ?? 68 E0 01 00 00 68 80 02 00 00 6A 00 6A 00");
    if (pScreenFadeFill) {
        VerifyAndPatchDword((char*)pScreenFadeFill + 20, 480, (DWORD)TARGET_H, "ScreenFadeFillH");
        VerifyAndPatchDword((char*)pScreenFadeFill + 25, 640, (DWORD)TARGET_W, "ScreenFadeFillW");
    }

    void *pLoadingScreenFill = FindPattern("8D 45 F0 50 8B CE E8 ?? ?? ?? ?? 68 E0 01 00 00 68 80 02 00 00");
    if (pLoadingScreenFill) {
        VerifyAndPatchDword((char*)pLoadingScreenFill + 12, 480, (DWORD)TARGET_H, "LoadingScreenFillH");
        VerifyAndPatchDword((char*)pLoadingScreenFill + 17, 640, (DWORD)TARGET_W, "LoadingScreenFillW");
    }

    /* 9g. Floating Text & Floating Score Clamp (Match / Middle-Click / Combos) */
    if (!is_vc80) {
        void *pFloatingTextClamp = FindPattern("81 FA 58 02 00 00 89 75 0C 7E 0A B8 58 02 00 00");
        if (pFloatingTextClamp) {
            VerifyAndPatchDword((char*)pFloatingTextClamp + 2,  600, TARGET_W - 40, "FloatingTextClampMaxX_1");
            VerifyAndPatchDword((char*)pFloatingTextClamp + 12, 600, TARGET_W - 40, "FloatingTextClampMaxX_2");
            VerifyAndPatchDword((char*)pFloatingTextClamp + 25, 440, TARGET_H - 40, "FloatingTextClampMaxY_1");
            VerifyAndPatchDword((char*)pFloatingTextClamp + 32, 440, TARGET_H - 40, "FloatingTextClampMaxY_2");
        }
    } else {
        void *pFloatingTextClamp = FindPattern("3D 58 02 00 00 7E 0A B8 58 02 00 00 2B C1 89 45 0C 8D 0C 1E 81 F9 B8 01 00 00 7E 07 BB B8 01 00 00");
        if (pFloatingTextClamp) {
            VerifyAndPatchDword((char*)pFloatingTextClamp + 1,  600, TARGET_W - 40, "FloatingTextClampMaxX_1");
            VerifyAndPatchDword((char*)pFloatingTextClamp + 8,  600, TARGET_W - 40, "FloatingTextClampMaxX_2");
            VerifyAndPatchDword((char*)pFloatingTextClamp + 22, 440, TARGET_H - 40, "FloatingTextClampMaxY_1");
            VerifyAndPatchDword((char*)pFloatingTextClamp + 29, 440, TARGET_H - 40, "FloatingTextClampMaxY_2");
        }
    }

    /* 9h. Earthquake BackgroundAlpha Update Boundary Clamp (HoleMgr::UpdateEarthquake @ FUN_00405b30) */
    if (!is_vc80) {
        void *pEarthquakeUpdate = FindPattern("81 F9 76 02 00 00 7C 10 8B 56 0C");
        if (pEarthquakeUpdate) {
            VerifyAndPatchDword((char*)pEarthquakeUpdate + 2,  630, TARGET_W - 10, "EarthquakeBoundX_1");
            VerifyAndPatchDword((char*)pEarthquakeUpdate + 15, 640, TARGET_W,      "EarthquakeBoundX_2");
            VerifyAndPatchDword((char*)pEarthquakeUpdate + 46, 470, TARGET_H - 10, "EarthquakeBoundY_1");
            VerifyAndPatchDword((char*)pEarthquakeUpdate + 59, 480, TARGET_H,      "EarthquakeBoundY_2");

            /* Unclamp slide phase (frame > 100 / 0x64) so non-edge BackgroundAlpha pieces slide off-screen cleanly */
            unsigned char *site       = (unsigned char *)pEarthquakeUpdate - 0x17;
            unsigned char *resume_tgt = (unsigned char *)pEarthquakeUpdate - 0x12;
            unsigned char *skip_tgt   = (unsigned char *)pEarthquakeUpdate + 0x44;
            if (site[0] == 0x85 && site[1] == 0xFF && site[2] == 0x89 && site[3] == 0x46 && site[4] == 0x10 &&
                skip_tgt[0] == 0x8B && skip_tgt[1] == 0x45 && skip_tgt[2] == 0xF4) {
                void *pEqCave = AllocCodeCave(32);
                if (pEqCave) {
                    BYTE *c = (BYTE *)pEqCave;
                    c[0] = 0x89; c[1] = 0x46; c[2] = 0x10;                         /* mov [esi+0x10], eax */
                    c[3] = 0x83; c[4] = 0x7D; c[5] = 0x08; c[6] = 0x64;            /* cmp dword ptr [ebp+8], 0x64 */
                    c[7] = 0x0F; c[8] = 0x8F;                                      /* jg skip_tgt */
                    *(DWORD *)(c + 9) = (DWORD)((char *)skip_tgt - ((char *)c + 13));
                    c[13] = 0x85; c[14] = 0xFF;                                    /* test edi, edi */
                    c[15] = 0xE9;                                                  /* jmp resume_tgt */
                    *(DWORD *)(c + 16) = (DWORD)((char *)resume_tgt - ((char *)c + 20));
                    FlushInstructionCache(GetCurrentProcess(), c, 20);
                    InstallCodeCave5(site, pEqCave, "EarthquakeSlideUnclampCave");
                }
            } else {
                LogF("[ZRES] WARNING: EarthquakeSlideUnclampCave guard mismatch @ %p", pEarthquakeUpdate);
            }
        }
    } else {
        void *pEq = FindPattern("01 56 10 85 FF 7F 06 83 7E 0C 00 7D 1E 8B 56 1C 8B 42 24 8D 0C 38 81 F9 76 02 00 00");
        if (pEq) {
            /* Hook at pEq+3 (0x408C70 PopCap / 0x4D4BD0 Steam) — NOT pEq+0 — because
             * the slide-phase branch (frame > 100) jumps directly to pEq+3! */
            unsigned char *site        = (unsigned char *)pEq + 3;
            unsigned char *resume_tgt  = site + 8;   /* 7D 1E (jge clamp_x_store) */
            unsigned char *clamp_x_tgt = site + 10;  /* 8B 56 1C (mov edx, [esi+0x1c]) */
            unsigned char *skip_tgt    = (unsigned char *)pEq + 0x59;
            if (site[0] == 0x85 && site[1] == 0xFF &&
                site[2] == 0x7F && site[3] == 0x06 &&
                site[4] == 0x83 && site[5] == 0x7E && site[6] == 0x0C && site[7] == 0x00 &&
                resume_tgt[0] == 0x7D && resume_tgt[1] == 0x1E &&
                skip_tgt[0] == 0x8B && skip_tgt[1] == 0x45 && skip_tgt[2] == 0xFC &&
                skip_tgt[3] == 0x3B && skip_tgt[4] == 0x70 && skip_tgt[5] == 0x04) {
                void *pEqCave = AllocCodeCave(32);
                if (pEqCave) {
                    BYTE *c = (BYTE *)pEqCave;
                    c[0]  = 0x83; c[1]  = 0x7D; c[2]  = 0x08; c[3]  = 0x64;        /* cmp dword ptr [ebp+8], 0x64 */
                    c[4]  = 0x0F; c[5]  = 0x8F;                                    /* jg skip_tgt */
                    *(DWORD *)(c + 6) = (DWORD)((char *)skip_tgt - ((char *)c + 10));
                    c[10] = 0x85; c[11] = 0xFF;                                    /* test edi, edi */
                    c[12] = 0x0F; c[13] = 0x8F;                                    /* jg clamp_x_tgt */
                    *(DWORD *)(c + 14) = (DWORD)((char *)clamp_x_tgt - ((char *)c + 18));
                    c[18] = 0x83; c[19] = 0x7E; c[20] = 0x0C; c[21] = 0x00;        /* cmp dword ptr [esi+0x0c], 0 */
                    c[22] = 0xE9;                                                  /* jmp resume_tgt */
                    *(DWORD *)(c + 23) = (DWORD)((char *)resume_tgt - ((char *)c + 27));
                    FlushInstructionCache(GetCurrentProcess(), c, 27);

                    DWORD old_p = 0;
                    if (VirtualProtect(site, 8, PAGE_EXECUTE_READWRITE, &old_p)) {
                        site[0] = 0xE9;
                        *(DWORD *)(site + 1) = (DWORD)((char *)pEqCave - ((char *)site + 5));
                        site[5] = 0x90; site[6] = 0x90; site[7] = 0x90;
                        VirtualProtect(site, 8, old_p, &old_p);
                        FlushInstructionCache(GetCurrentProcess(), site, 8);
                        LogF("[ZRES] Hooked EarthquakeSlideUnclampCave (VC80, 8-byte) @ %p -> cave %p", site, pEqCave);
                    }
                }
            } else {
                LogF("[ZRES] WARNING: EarthquakeSlideUnclampCave (VC80) guard mismatch @ %p", pEq);
            }
        }
    }

    /* 9h-2. Fix MemoryImage::SlowStretchBlt (FUN_0044a750) Stacked Sprite-Sheet Row Over-Read (0x0044B86C)
       PopCap compared 0-based src row against (srcRect.y + srcRect.h - 1.0), failing on stacked sprites like
       30-frame IMAGE_COIN (srcRect.y >= 36) and indexing piVar9[allocated_rows] (+800 bytes past heap).
       Replace the FPU check on both 8-bit and 32-bit vertical stretch loops with an integer clamp against [ebp-4]. */
    if (!is_vc80) {
        void *pSlowStretch8 = FindPattern("DF E0 F6 C4 44 7A 04 8B C1 EB 10 8D 47 01");
        if (pSlowStretch8) {
            g_slow_stretch8_addr = (uintptr_t)pSlowStretch8;
            static const BYTE pat8[14] = {
                0x8D, 0x47, 0x01,       /* lea eax, [edi+1] */
                0x3B, 0x45, 0xFC,       /* cmp eax, [ebp-4] */
                0x72, 0x06,             /* jb  +6 (-> imul eax, [ebp+8]) */
                0x8B, 0xC1,             /* mov eax, ecx */
                0xEB, 0x0F,             /* jmp +15 (-> 0x44B835) */
                0x90, 0x90              /* nop; nop */
            };
            DWORD old_p = 0;
            if (VirtualProtect(pSlowStretch8, sizeof(pat8), PAGE_EXECUTE_READWRITE, &old_p)) {
                memcpy(pSlowStretch8, pat8, sizeof(pat8));
                VirtualProtect(pSlowStretch8, sizeof(pat8), old_p, &old_p);
                FlushInstructionCache(GetCurrentProcess(), pSlowStretch8, sizeof(pat8));
                LogF("[ZRES] Patched MemoryImage::SlowStretchBlt (8-bit vertical clamp) @ %p", pSlowStretch8);
            }
        }
        void *pSlowStretch32 = FindPattern("DF E0 F6 C4 44 7A 04 8B C1 EB 11 8B 45 E4 8B 75 F8 40");
        if (pSlowStretch32) {
            g_slow_stretch32_addr = (uintptr_t)pSlowStretch32;
            BYTE *pStrideWr = (BYTE *)pSlowStretch32 - 0x7A;
            BYTE *pStrideRd = (BYTE *)pSlowStretch32 + 0xA8;
            if (pStrideWr[0] == 0x89 && pStrideWr[1] == 0x5D && pStrideWr[2] == 0xFC &&
                pStrideRd[0] == 0x8B && pStrideRd[1] == 0x5D && pStrideRd[2] == 0xFC) {
                static const BYTE pat32[18] = {
                    0x8B, 0x45, 0xE4,       /* mov eax, [ebp-0x1c] */
                    0x40,                   /* inc eax */
                    0x3B, 0x45, 0xFC,       /* cmp eax, [ebp-4] */
                    0x72, 0x04,             /* jb  +4 (-> mov esi, [ebp-8]) */
                    0x8B, 0xC1,             /* mov eax, ecx */
                    0xEB, 0x0F,             /* jmp +15 (-> 0x44AEDD) */
                    0x8B, 0x75, 0xF8,       /* mov esi, [ebp-8] */
                    0x90, 0x90              /* nop; nop */
                };
                DWORD old_p = 0;
                if (VirtualProtect(pStrideWr, 3, PAGE_EXECUTE_READWRITE, &old_p)) {
                    pStrideWr[2] = 0xE0;
                    VirtualProtect(pStrideWr, 3, old_p, &old_p);
                    FlushInstructionCache(GetCurrentProcess(), pStrideWr, 3);
                }
                if (VirtualProtect(pStrideRd, 3, PAGE_EXECUTE_READWRITE, &old_p)) {
                    pStrideRd[2] = 0xE0;
                    VirtualProtect(pStrideRd, 3, old_p, &old_p);
                    FlushInstructionCache(GetCurrentProcess(), pStrideRd, 3);
                }
                if (VirtualProtect(pSlowStretch32, sizeof(pat32), PAGE_EXECUTE_READWRITE, &old_p)) {
                    memcpy(pSlowStretch32, pat32, sizeof(pat32));
                    VirtualProtect(pSlowStretch32, sizeof(pat32), old_p, &old_p);
                    FlushInstructionCache(GetCurrentProcess(), pSlowStretch32, sizeof(pat32));
                    LogF("[ZRES] Patched MemoryImage::SlowStretchBlt (32-bit vertical clamp + [ebp-0x20] stride) @ %p", pSlowStretch32);
                }
            } else {
                LogF("[ZRES] WARNING: SlowStretchBlt32 stride slot guard mismatch @ %p (%02X %02X %02X / %02X %02X %02X)",
                     pSlowStretch32, pStrideWr[0], pStrideWr[1], pStrideWr[2], pStrideRd[0], pStrideRd[1], pStrideRd[2]);
            }
        }
    }

    /* 9i. Board::Draw Graphics Clip Rects (Expanding in-game drawing bounds) */
    void *pBoardClip1 = FindPattern("68 E0 01 00 00 68 80 02 00 00 53 53 8B CE E8 ?? ?? ?? ?? 68 00 FF FF 00");
    if (pBoardClip1) {
        VerifyAndPatchDword((char*)pBoardClip1 + 1, 480, TARGET_H, "BoardClipRect1H");
        VerifyAndPatchDword((char*)pBoardClip1 + 6, 640, TARGET_W, "BoardClipRect1W");
    }

    void *pBoardClip2 = FindPattern("8B 75 08 8D 45 F0 50 8B CE E8 ?? ?? ?? ?? 68 E0 01 00 00 68 80 02 00 00 6A 00 6A 00 8B CE");
    if (pBoardClip2) {
        VerifyAndPatchDword((char*)pBoardClip2 + 15, 480, TARGET_H, "BoardClipRect2H");
        VerifyAndPatchDword((char*)pBoardClip2 + 20, 640, TARGET_W, "BoardClipRect2W");
    }

    void *pBoardClip3 = FindPattern(is_vc80
        ? "68 E0 01 00 00 68 80 02 00 00 6A 00 6A 00 8B CE E8 ?? ?? ?? ?? 5B 8B 47"
        : "68 E0 01 00 00 68 80 02 00 00 6A 00 8B CE 6A 00 E8 ?? ?? ?? ?? 5B 8B 4F 04");
    if (pBoardClip3) {
        VerifyAndPatchDword((char*)pBoardClip3 + 1, 480, TARGET_H, "BoardClipRect3H");
        VerifyAndPatchDword((char*)pBoardClip3 + 6, 640, TARGET_W, "BoardClipRect3W");
    }

    /* CutsceneMgr::DrawDarkenOverlay Fullscreen Rect (patch BEFORE BoardClipReset so VC80 doesn't double-match) */
    void *pDarkenOverlay = FindPattern("75 08 50 8B CE E8 ?? ?? ?? ?? 68 E0 01 00 00 68 80 02 00 00 6A 00 6A 00 8B CE");
    if (pDarkenOverlay) {
        VerifyAndPatchDword((char *)pDarkenOverlay + 11, 480, (DWORD)TARGET_H, "DarkenOverlayH");
        VerifyAndPatchDword((char *)pDarkenOverlay + 16, 640, (DWORD)TARGET_W, "DarkenOverlayW");
    }

    if (TARGET_W != 640 || TARGET_H != 480) {
        for (int pass = 0; pass < 2; pass++) {
            void *pBoardClipReset = FindPattern("68 E0 01 00 00 68 80 02 00 00 6A 00 6A 00 8B CE E8 ?? ?? ?? ?? 5E 8B E5 5D");
            if (!pBoardClipReset) break;
            VerifyAndPatchDword((char*)pBoardClipReset + 1, 480, TARGET_H, "BoardClipResetH");
            VerifyAndPatchDword((char*)pBoardClipReset + 6, 640, TARGET_W, "BoardClipResetW");
        }
    }

    /* 9j. Gauntlet Mode Level Banner (bottom-right text e.g. 'RABBIT 1') */
    void *pGauntLevelBanner = FindPattern(is_vc80
        ? "68 B8 01 00 00 57 FF D2 B9 58 02 00 00 2B C8"
        : "68 B8 01 00 00 57 FF 50 1C B9 58 02 00 00 2B C8");
    if (pGauntLevelBanner) {
        VerifyAndPatchDword((char*)pGauntLevelBanner + 1,  440, TARGET_H - g_layout.hud_level_banner_offset_y, "GauntLevelBannerY");
        VerifyAndPatchDword((char*)pGauntLevelBanner + (is_vc80 ? 9 : 10), 600, TARGET_W - g_layout.hud_level_banner_offset_x, "GauntLevelBannerX");
    }

    /* 9k. Stage Complete Sparkles / Particle Spread (600 / 640) */
    void *pStageCompleteSparkles = FindPattern(is_vc80
        ? "B9 58 02 00 00 F7 F9 51 83 EA 78 89 55 D0"
        : "B9 58 02 00 00 F7 F9 51 83 EA 78 89 55 EC");
    if (pStageCompleteSparkles) {
        VerifyAndPatchDword((char*)pStageCompleteSparkles + 1,  600, TARGET_H + 120, "StageCompleteSparklesH");
        VerifyAndPatchDword((char*)pStageCompleteSparkles + 27, 640, TARGET_W,       "StageCompleteSparklesW");
    }

    /* 9l. MainMenuOverlay Second ClipRect */
    void *pMMOverlayClip = FindPattern("68 E0 01 00 00 68 80 02 00 00 53 53 8B CF E8");
    if (pMMOverlayClip) {
        VerifyAndPatchDword((char*)pMMOverlayClip + 1, 480, (DWORD)content_h, "MainMenuOverlayClipH");
        VerifyAndPatchDword((char*)pMMOverlayClip + 6, 640, (DWORD)content_w, "MainMenuOverlayClipW");
    }

    /* 9m. Universal Dialog Box Dynamic Centering */
    if (!is_vc80) {
        void *pSetupDialogResize = FindPattern("8B C1 8B CE FF 50 34 8B 56 60");
        if (pSetupDialogResize) {
            DWORD old_prot;
            VirtualProtect(pSetupDialogResize, 7, PAGE_EXECUTE_READWRITE, &old_prot);
            unsigned char *p = (unsigned char *)pSetupDialogResize;
            p[0] = 0x8B; /* mov ecx, esi */
            p[1] = 0xCE;
            p[2] = 0xE8; /* call hk_setup_dialog_resize */
            *(int *)(p + 3) = (int)((uintptr_t)hk_setup_dialog_resize - ((uintptr_t)p + 7));
            VirtualProtect(pSetupDialogResize, 7, old_prot, &old_prot);
            LogF("[ResHandler] Hooked SetupDialog Resize @ %p -> %p", pSetupDialogResize, hk_setup_dialog_resize);
        }
    } else {
        unsigned char *pSetupDlg = (unsigned char *)FindPattern("53 D1 F8 57 50 8B 06 8B 90 A0 00 00 00 8B CE FF D2");
        if (pSetupDlg) {
            unsigned char *p = pSetupDlg + 5; /* 12 bytes: 8B 06 8B 90 A0 00 00 00 8B CE FF D2 */
            DWORD old_prot;
            VirtualProtect(p, 12, PAGE_EXECUTE_READWRITE, &old_prot);
            p[0] = 0x8B; p[1] = 0xCE; /* mov ecx, esi */
            p[2] = 0xE8;              /* call hk_setup_dialog_resize */
            *(int *)(p + 3) = (int)((uintptr_t)hk_setup_dialog_resize - ((uintptr_t)p + 7));
            memset(p + 7, 0x90, 5);
            VirtualProtect(p, 12, old_prot, &old_prot);
            FlushInstructionCache(GetCurrentProcess(), p, 12);
            LogF("[ResHandler] Hooked VC80 SetupDialog Resize @ %p -> %p", p, hk_setup_dialog_resize);
        }
    }

    /* 9m-ztk. TestingKit Dialog 999 Centering via Dialog VTable Resize slot */
    void **pDialogVTableSlot = GetDialogResizeSlot();
    if (pDialogVTableSlot && *pDialogVTableSlot) {
        DWORD old_prot;
        VirtualProtect(pDialogVTableSlot, sizeof(void *), PAGE_EXECUTE_READWRITE, &old_prot);
        g_orig_DialogVirtualResize = (fWidgetResize)*pDialogVTableSlot;
        *pDialogVTableSlot = (void *)hk_dialog_virtual_resize;
        VirtualProtect(pDialogVTableSlot, sizeof(void *), old_prot, &old_prot);
        LogF("[ResHandler] Hooked Dialog VTable Slot @ %p -> %p (targeting ZTK Dialog 999)", pDialogVTableSlot, hk_dialog_virtual_resize);
    }

    /* 9m-clip. Unclipped Rendering Over Outscreen for Popup DialogBoxes & Controls */
    static int s_draw_widget_hooked = 0;
    if (!s_draw_widget_hooked) {
        int patched_sites = 0;
        if (!is_vc80) {
            for (int pass = 0; pass < 2; pass++) {
                void *pWidgetDrawCall = FindPattern("8B 06 8D 4D 8C 51 8B CE FF 50 40 8B 56 0C 8B 46 08 F7 DA");
                if (!pWidgetDrawCall) break;
                unsigned char *p = (unsigned char *)pWidgetDrawCall;
                DWORD old_prot;
                VirtualProtect(p, 11, PAGE_EXECUTE_READWRITE, &old_prot);
                p[0] = 0x8D; p[1] = 0x55; p[2] = 0x8C; /* lea edx, [ebp-0x74] */
                p[3] = 0x8B; p[4] = 0xCE;             /* mov ecx, esi */
                p[5] = 0xE8;                          /* call hk_draw_widget_proxy */
                *(int *)(p + 6) = (int)((uintptr_t)hk_draw_widget_proxy - ((uintptr_t)p + 10));
                p[10] = 0x90;                         /* nop */
                VirtualProtect(p, 11, old_prot, &old_prot);
                LogF("[ZRES] Hooked DrawScreen Widget::Draw[%d] @ %p -> %p", pass, p, hk_draw_widget_proxy);
                patched_sites++;
            }
        } else {
            static const char *const k_stm_pats[2] = {
                "8B 16 8B 42 68 57 8B CE FF D0 8B 54 24 1C",
                "8B 06 8B 50 68 57 8B CE FF D2 E8"
            };
            for (int i = 0; i < 2; i++) {
                unsigned char *p = (unsigned char *)FindPattern(k_stm_pats[i]);
                if (!p) continue;
                DWORD old_prot;
                VirtualProtect(p, 10, PAGE_EXECUTE_READWRITE, &old_prot);
                p[0] = 0x8B; p[1] = 0xD7; /* mov edx, edi */
                p[2] = 0x8B; p[3] = 0xCE; /* mov ecx, esi */
                p[4] = 0xE8;
                *(int *)(p + 5) = (int)((uintptr_t)hk_draw_widget_proxy - ((uintptr_t)p + 9));
                p[9] = 0x90;
                VirtualProtect(p, 10, old_prot, &old_prot);
                FlushInstructionCache(GetCurrentProcess(), p, 10);
                LogF("[ZRES] Hooked VC80(STM) DrawScreen Widget::Draw[%d] @ %p -> %p", i, p, hk_draw_widget_proxy);
                patched_sites++;
            }
            if (patched_sites == 0) {
                for (int pass = 0; pass < 2; pass++) {
                    unsigned char *p = (unsigned char *)FindPattern("8B 55 00 8B 42 68 56 8B CD FF D0");
                    if (!p) break;
                    DWORD old_prot;
                    VirtualProtect(p, 11, PAGE_EXECUTE_READWRITE, &old_prot);
                    p[0] = 0x8B; p[1] = 0xD6; /* mov edx, esi */
                    p[2] = 0x8B; p[3] = 0xCD; /* mov ecx, ebp */
                    p[4] = 0xE8;
                    *(int *)(p + 5) = (int)((uintptr_t)hk_draw_widget_proxy - ((uintptr_t)p + 9));
                    p[9] = 0x90; p[10] = 0x90;
                    VirtualProtect(p, 11, old_prot, &old_prot);
                    FlushInstructionCache(GetCurrentProcess(), p, 11);
                    LogF("[ZRES] Hooked VC80(GDR) DrawScreen Widget::Draw[%d] @ %p -> %p", pass, p, hk_draw_widget_proxy);
                    patched_sites++;
                }
            }
        }
        if (patched_sites > 0) s_draw_widget_hooked = 1;
    }

    /* 9m2. Checkbox & Slider Track Text Alignment Hook (OptionsDialog & HelpScreen Checkboxes) */
    {
        char *cHelp = NULL, *cFull = NULL, *cCur = NULL, *c3D = NULL;
        if (!is_vc80) {
            void *p = FindPattern("8B 47 70 50 8D 4D C8 51 56 C7 45 FC 00 00 00 00 E8 ?? ?? ?? ?? 8B 45 E0 83 C4 0C");
            if (p) cHelp = (char *)p + 16;
            p = FindPattern("D8 51 57 C7 45 FC 02 00 00 00 E8 ?? ?? ?? ?? 8B 45 F0 83 C4 0C");
            if (p) cFull = (char *)p + 10;
            p = FindPattern("D8 51 57 C7 45 FC 03 00 00 00 E8 ?? ?? ?? ?? 8B 45 F0 89 5D FC");
            if (p) cCur = (char *)p + 10;
            p = FindPattern("BC 51 57 C7 45 FC 04 00 00 00 E8 ?? ?? ?? ?? 8B 45 D4 83 C4 0C");
            if (p) c3D = (char *)p + 10;
        } else {
            void *p = FindPattern("8B 87 A0 00 00 00 50 8D 4D C8 51 56 C7 45 FC 00 00 00 00 E8");
            if (p) cHelp = (char *)p + 19;
            p = FindPattern("8B 86 64 01 00 00 50 8D 4D D8 51 53 C7 45 FC 02 00 00 00 E8");
            if (p) cFull = (char *)p + 19;
            p = FindPattern("8B 86 68 01 00 00 50 8D 4D D8 51 53 C7 45 FC 03 00 00 00 E8");
            if (p) cCur = (char *)p + 19;
            p = FindPattern("8B 86 6C 01 00 00 50 8D 4D BC 51 53 C7 45 FC 04 00 00 00 E8");
            if (p) c3D = (char *)p + 19;
        }
        char *first_e8 = cFull ? cFull : (cHelp ? cHelp : (cCur ? cCur : c3D));
        if (first_e8 && (unsigned char)first_e8[0] == 0xE8) {
            void *pDrawCheckboxEntry = (void *)(first_e8 + 5 + *(int *)(first_e8 + 1));
            g_orig_DrawCheckbox = (fDrawCheckbox)pDrawCheckboxEntry;
            if (cHelp) VerifyAndPatchCall(cHelp, pDrawCheckboxEntry, (void *)hk_draw_checkbox, "DrawCheckboxHelp");
            if (cFull) VerifyAndPatchCall(cFull, pDrawCheckboxEntry, (void *)hk_draw_checkbox, "DrawCheckboxFullscreen");
            if (cCur)  VerifyAndPatchCall(cCur,  pDrawCheckboxEntry, (void *)hk_draw_checkbox, "DrawCheckboxCustomCursor");
            if (c3D)   VerifyAndPatchCall(c3D,   pDrawCheckboxEntry, (void *)hk_draw_checkbox, "DrawCheckbox3DAccel");
        }
    }

    /* 9n. HelpScreen (Instruction Screen & Dev Mode Instructions) Centering */
    if (!is_vc80) {
        void *pHelpResizeBody = FindPattern("8B 4E 60 68 DC 00 00 00 03 D8 03 FA 83 C0 0A 68 31 01 00 00 83 C2 19 89 45 14 8B 01 52 8B 55 14");
        if (pHelpResizeBody) {
            void *fnHelpResize = (char *)pHelpResizeBody - 0x2B;
            g_orig_HelpResize = (fWidgetResize)fnHelpResize;
            PatchHookVTableResize(fnHelpResize, hk_help_resize, "ZRES", "HelpScreen");
        }
    } else {
        void *fnHelpResize = FindPattern("55 8B EC 8B 45 14 8B 55 0C 53 56 57 50 8B 45 08 8B F1 8B 4D 10 51 52 50 8B CE E8 ?? ?? ?? ?? 8B 46 30 8B 5E 38");
        if (fnHelpResize) {
            g_orig_HelpResize = (fWidgetResize)fnHelpResize;
            PatchHookVTableResize(fnHelpResize, hk_help_resize, "ZRES", "HelpScreen");
        }
    }

    /* 9n2. Guard Board::MouseDown while HelpScreen is active (prevents premature unpause desync) */
    {
        void *pBoardMouseDown = FindPattern(is_vc80
            ? "55 8B EC 8B 45 08 53 8B 5D 10 56 57 8B 7D 0C 53 57 50 8B F1 E8 ?? ?? ?? ?? 83 BE FC 00 00 00 00 74 12 6A 00 6A 00"
            : "55 8B EC 8B 45 08 53 8B 5D 0C 56 57 8B 7D 10 57 53 50 8B F1 E8 ?? ?? ?? ?? 8B 86 CC 00 00 00 85 C0 74 12 6A 00 6A 00");
        if (pBoardMouseDown) {
            void *slot = FindVTableSlot(pBoardMouseDown);
            if (slot) {
                g_orig_BoardMouseDown = (fBoardMouseDown)pBoardMouseDown;
                DWORD old_prot;
                VirtualProtect(slot, 4, PAGE_EXECUTE_READWRITE, &old_prot);
                *(DWORD *)slot = (DWORD)hk_board_mousedown;
                VirtualProtect(slot, 4, old_prot, &old_prot);
                LogF("[ZRES] Hooked Board::MouseDown @ %p -> %p (orig=%p)", slot, hk_board_mousedown, g_orig_BoardMouseDown);
            }
        }
    }

    /* 9o. HelpScreen Background Image Draw & Centering */
    if (!is_vc80) {
        void *pHelpFrontCall = FindPattern("57 56 8B F9 E8 ?? ?? ?? ?? A1 ?? ?? ?? ?? 6A 00 6A 00 50 8B CE E8");
        if (pHelpFrontCall) {
            g_pImgHelpFront = *(void ***)((char *)pHelpFrontCall + 10);
            VerifyAndPatchCall((char *)pHelpFrontCall + 21, NULL, (void *)hk_DrawHelpScreenFront, "HelpScreenFrontDrawImage");
        } else {
            void *pHelpFrontJump = FindPattern("57 56 8B F9 E8 ?? ?? ?? ?? E9 ?? ?? ?? ?? 90 90 90");
            if (pHelpFrontJump) {
                char *cave_r = ((char *)pHelpFrontJump + 9) + 5 + *(int *)((char *)pHelpFrontJump + 10);
                if (!IsBadReadPtr(cave_r, 96)) {
                    for (int off = 0; off < 80; off++) {
                        unsigned char *b = (unsigned char *)(cave_r + off);
                        if (b[0] == 0xA1 && b[5] == 0x6A && b[6] == 0x00 && b[7] == 0x6A && b[8] == 0x00 &&
                            b[9] == 0x50 && b[10] == 0x8B && b[11] == 0xCE && b[12] == 0xE8) {
                            g_pImgHelpFront = *(void ***)(b + 1);
                            VerifyAndPatchCall((char *)(b + 12), NULL, (void *)hk_DrawHelpScreenFront, "HelpScreenFrontDrawImage");
                            break;
                        }
                    }
                }
            }
        }
    } else {
        void *pHelpFrontCall = FindPattern("8B F9 8B 75 08 56 E8 ?? ?? ?? ?? A1 ?? ?? ?? ?? 6A 00 6A 00 50 8B CE E8");
        if (pHelpFrontCall) {
            g_pImgHelpFront = *(void ***)((char *)pHelpFrontCall + 12);
            VerifyAndPatchCall((char *)pHelpFrontCall + 23, NULL, (void *)hk_DrawHelpScreenFront, "HelpScreenFrontDrawImage");
        } else {
            void *pHelpFrontJump = FindPattern("8B F9 8B 75 08 56 E8 ?? ?? ?? ?? E9 ?? ?? ?? ?? 90 90 90");
            if (pHelpFrontJump) {
                char *cave_r = ((char *)pHelpFrontJump + 11) + 5 + *(int *)((char *)pHelpFrontJump + 12);
                if (!IsBadReadPtr(cave_r, 96)) {
                    for (int off = 0; off < 80; off++) {
                        unsigned char *b = (unsigned char *)(cave_r + off);
                        if (b[0] == 0xA1 && b[5] == 0x6A && b[6] == 0x00 && b[7] == 0x6A && b[8] == 0x00 &&
                            b[9] == 0x50 && b[10] == 0x8B && b[11] == 0xCE && b[12] == 0xE8) {
                            g_pImgHelpFront = *(void ***)(b + 1);
                            VerifyAndPatchCall((char *)(b + 12), NULL, (void *)hk_DrawHelpScreenFront, "HelpScreenFrontDrawImage");
                            break;
                        }
                    }
                }
            }
        }
    }

    void *pHelpBack = FindPattern("8B 4D 08 6A 33 6A 0B 50");
    if (pHelpBack) {
        if (*((unsigned char *)pHelpBack - 5) == 0xA1) {
            g_pImgHelpBack = *(void ***)((char *)pHelpBack - 4);
        }
        if (g_layout.help_back_x != ZRH_COORD_AUTO && g_layout.help_back_y != ZRH_COORD_AUTO) {
            BYTE new_y = ClampPushInt8(g_layout.help_back_y, "HelpBackY");
            BYTE new_x = ClampPushInt8(g_layout.help_back_x, "HelpBackX");
            VerifyAndPatchByte((char *)pHelpBack + 4, 0x33, new_y, "HelpBackY");
            VerifyAndPatchByte((char *)pHelpBack + 6, 0x0B, new_x, "HelpBackX");
        }
        VerifyAndPatchCall((char *)pHelpBack + 8, NULL, (void *)hk_DrawHelpScreenBack, "HelpScreenBackDrawImage");
    }

    /* 9p. HelpScreen Compartments & Tutorial Dynamic Positions */
    {
        /* Skull Pos @ 0x4377D5 & 0x4377E7 (6A 14 6A 41) */
        void *pSkull1 = FindPattern("6A 14 6A 41 51 8B CE E8");
        if (pSkull1 && g_layout.help_skull_x != ZRH_COORD_AUTO && g_layout.help_skull_y != ZRH_COORD_AUTO) {
            VerifyAndPatchByte((char *)pSkull1 + 1, 0x14, ClampPushInt8(g_layout.help_skull_y, "HelpSkullY"), "HelpSkullY");
            VerifyAndPatchByte((char *)pSkull1 + 3, 0x41, ClampPushInt8(g_layout.help_skull_x, "HelpSkullX"), "HelpSkullX");
        }
        void *pSkullCover = FindPattern("6A 00 6A 14 6A 41 52 8B CE E8");
        if (pSkullCover && g_layout.help_skull_x != ZRH_COORD_AUTO && g_layout.help_skull_y != ZRH_COORD_AUTO) {
            VerifyAndPatchByte((char *)pSkullCover + 3, 0x14, ClampPushInt8(g_layout.help_skull_y, "HelpSkullCoverY"), "HelpSkullCoverY");
            VerifyAndPatchByte((char *)pSkullCover + 5, 0x41, ClampPushInt8(g_layout.help_skull_x, "HelpSkullCoverX"), "HelpSkullCoverX");
        }

        /* Coin Pos @ 0x4378B5 (6A 2D 68 1A 01 00 00) */
        void *pCoinPos = FindPattern("6A 2D 68 1A 01 00 00 52 E8");
        if (pCoinPos && g_layout.help_coin_x != ZRH_COORD_AUTO && g_layout.help_coin_y != ZRH_COORD_AUTO) {
            VerifyAndPatchByte((char *)pCoinPos + 1, 0x2D, ClampPushInt8(g_layout.help_coin_y, "HelpCoinY"), "HelpCoinY");
            VerifyAndPatchDword((char *)pCoinPos + 3, 282, (DWORD)g_layout.help_coin_x, "HelpCoinX");
        }

        /* Swap Frog Pos (6A 41 68 F4 01 00 00) */
        void *pFrogPos = FindPattern(is_vc80
            ? "6A 41 68 F4 01 00 00 E8 ?? ?? ?? ?? 8B 8F 88 00 00 00 56"
            : "6A 41 68 F4 01 00 00 E8 ?? ?? ?? ?? 8B 4F 58 56");
        if (pFrogPos && g_layout.help_frog_x != ZRH_COORD_AUTO && g_layout.help_frog_y != ZRH_COORD_AUTO) {
            VerifyAndPatchByte((char *)pFrogPos + 1, 0x41, ClampPushInt8(g_layout.help_frog_y, "HelpSwapFrogY"), "HelpSwapFrogY");
            VerifyAndPatchDword((char *)pFrogPos + 3, 500, (DWORD)g_layout.help_frog_x, "HelpSwapFrogX");
        }

        /* Swap Click Text (6A 37 68 30 02 00 00) */
        void *pSwapClick = FindPattern(is_vc80
            ? "6A 37 68 30 02 00 00 8D 45 A8 50 8B CE"
            : "6A 37 68 30 02 00 00 8D 55 A8 52 8B CE");
        if (pSwapClick && g_layout.help_swap_click_x != ZRH_COORD_AUTO && g_layout.help_swap_click_y != ZRH_COORD_AUTO) {
            VerifyAndPatchByte((char *)pSwapClick + 1, 0x37, ClampPushInt8(g_layout.help_swap_click_y, "HelpSwapClickY"), "HelpSwapClickY");
            VerifyAndPatchDword((char *)pSwapClick + 3, 560, (DWORD)g_layout.help_swap_click_x, "HelpSwapClickX");
        }
        /* Swap Mouse Icon (6A 3C 68 44 02 00 00) */
        void *pSwapMouse = FindPattern(is_vc80
            ? "6A 3C 68 44 02 00 00 50 8B CE"
            : "6A 3C 68 44 02 00 00 52 8B CE");
        if (pSwapMouse && g_layout.help_swap_mouse_x != ZRH_COORD_AUTO && g_layout.help_swap_mouse_y != ZRH_COORD_AUTO) {
            VerifyAndPatchByte((char *)pSwapMouse + 1, 0x3C, ClampPushInt8(g_layout.help_swap_mouse_y, "HelpSwapMouseY"), "HelpSwapMouseY");
            VerifyAndPatchDword((char *)pSwapMouse + 3, 580, (DWORD)g_layout.help_swap_mouse_x, "HelpSwapMouseX");
        }

        /* Widget1 Yellow Ball Target */
        if (!is_vc80) {
            void *pW1BallTarget = FindPattern("C7 46 60 A0 00 00 00 8B 4E 60 C7 46 5C F0 00 00 00");
            if (pW1BallTarget && g_layout.help_ball_target_x != ZRH_COORD_AUTO && g_layout.help_ball_target_y != ZRH_COORD_AUTO) {
                VerifyAndPatchDword((char *)pW1BallTarget + 3, 160, (DWORD)g_layout.help_ball_target_y, "HelpW1BallTargetY");
                VerifyAndPatchDword((char *)pW1BallTarget + 13, 240, (DWORD)g_layout.help_ball_target_x, "HelpW1BallTargetX");
            }
        } else {
            void *pW1BallTarget = FindPattern("C7 86 90 00 00 00 A0 00 00 00 8B 8E 90 00 00 00 C7 86 8C 00 00 00 F0 00 00 00");
            if (pW1BallTarget && g_layout.help_ball_target_x != ZRH_COORD_AUTO && g_layout.help_ball_target_y != ZRH_COORD_AUTO) {
                VerifyAndPatchDword((char *)pW1BallTarget + 6,  160, (DWORD)g_layout.help_ball_target_y, "HelpW1BallTargetY");
                VerifyAndPatchDword((char *)pW1BallTarget + 22, 240, (DWORD)g_layout.help_ball_target_x, "HelpW1BallTargetX");
            }
        }

        /* HelpScreen w1 & w2 Top Instruction Text Repositioning */
        void *pW1TopText = FindPattern(is_vc80
            ? "C7 45 BC 1E 00 00 00 C7 45 C0 28 00 00 00"
            : "C7 45 D4 1E 00 00 00 C7 45 D8 28 00 00 00");
        if (pW1TopText && g_layout.help_w1_top_text_x != ZRH_COORD_AUTO && g_layout.help_w1_top_text_y != ZRH_COORD_AUTO) {
            VerifyAndPatchDword((char *)pW1TopText + 3,  30, (DWORD)g_layout.help_w1_top_text_x, "HelpW1TopTextX");
            VerifyAndPatchDword((char *)pW1TopText + 10, 40, (DWORD)g_layout.help_w1_top_text_y, "HelpW1TopTextY");

            unsigned char *w1_sub = (unsigned char *)pW1TopText - (is_vc80 ? 9 : 6);
            if (w1_sub[0] == 0x83 && w1_sub[1] == 0xE9 && w1_sub[2] == 0x26) {
                int w1_x = (int)(10.0f * scale + 0.5f);
                int w1_w = (int)(305.0f * scale + 0.5f);
                int w1_max_right = (int)(294.0f * scale + 0.5f);
                int top_pad = w1_x + g_layout.help_w1_top_text_x + w1_w - w1_max_right;
                if (top_pad < 38) top_pad = 38;
                VerifyAndPatchByte((char *)w1_sub + 2, 0x26, ClampPushInt8(top_pad, "HelpW1TopTextPad"), "HelpW1TopTextPad");
            }

            unsigned char *w1_bot = (unsigned char *)pW1TopText + (is_vc80 ? 30 : 31);
            if (w1_bot[0] == 0x8B && w1_bot[1] == 0x43 && w1_bot[2] == (is_vc80 ? 0x38 : 0x10) &&
                w1_bot[3] == 0x83 && w1_bot[4] == 0xE8 && w1_bot[5] == 0x08) {
                int bot_pad = (int)(14.0f * scale + 0.5f);
                if (bot_pad < 8) bot_pad = 8;
                VerifyAndPatchByte((char *)w1_bot + 5, 0x08, ClampPushInt8(bot_pad, "HelpW1BotTextPad"), "HelpW1BotTextPad");
            }
        }

        void *pW2TopText = FindPattern("C7 45 E0 08 00 00 00 C7 45 E4 28 00 00 00");
        if (pW2TopText && g_layout.help_w2_top_text_x != ZRH_COORD_AUTO && g_layout.help_w2_top_text_y != ZRH_COORD_AUTO) {
            VerifyAndPatchDword((char *)pW2TopText + 3,  8,  (DWORD)g_layout.help_w2_top_text_x, "HelpW2TopTextX");
            VerifyAndPatchDword((char *)pW2TopText + 10, 40, (DWORD)g_layout.help_w2_top_text_y, "HelpW2TopTextY");
        }

        void *pW3Text1 = FindPattern("C7 45 E4 1E 00 00 00 89 5D E8 C7 45 EC A0 00 00 00");
        if (pW3Text1) {
            VerifyAndPatchDword((char *)pW3Text1 + 3,  30,  (DWORD)(30.0f  * scale + 0.5f), "HelpW3Text1X");
            VerifyAndPatchDword((char *)pW3Text1 + 13, 160, (DWORD)(160.0f * scale + 0.5f), "HelpW3Text1W");
        }
        void *pW3Text2 = FindPattern("C7 45 D4 DC 00 00 00 89 5D D8 C7 45 DC A0 00 00 00");
        if (pW3Text2) {
            VerifyAndPatchDword((char *)pW3Text2 + 3,  220, (DWORD)(220.0f * scale + 0.5f), "HelpW3Text2X");
            VerifyAndPatchDword((char *)pW3Text2 + 13, 160, (DWORD)(160.0f * scale + 0.5f), "HelpW3Text2W");
        }
        void *pW3Text3 = FindPattern("C7 45 C4 AE 01 00 00 C7 45 CC AA 00 00 00");
        if (pW3Text3) {
            VerifyAndPatchDword((char *)pW3Text3 + 3,  430, (DWORD)(430.0f * scale + 0.5f), "HelpW3Text3X");
            VerifyAndPatchDword((char *)pW3Text3 + 10, 170, (DWORD)(170.0f * scale + 0.5f), "HelpW3Text3W");
        }

        void *pW1FrogInit = FindPattern("8B 41 28 99 2B C2 D1 F8 83 C0 3C 50 8B 41 24 99 2B C2 D1 F8 83 C0 0A 50");
        if (pW1FrogInit) {
            VerifyAndPatchByte((char *)pW1FrogInit + 10, 0x3C, ClampPushInt8((int)(60.0f * scale + 0.5f), "HelpW1FrogOffsetY"), "HelpW1FrogOffsetY");
            VerifyAndPatchByte((char *)pW1FrogInit + 22, 0x0A, ClampPushInt8((int)(10.0f * scale + 0.5f), "HelpW1FrogOffsetX"), "HelpW1FrogOffsetX");
        }
        void *pW1StepTarget = FindPattern(is_vc80
            ? "83 FE 5A 0F 9F C0 83 E8 01 83 E0 5A 83 C0 5A 89 81 98 00 00 00"
            : "83 FE 5A 0F 9F C0 48 83 E0 5A 83 C0 5A 89 41 68");
        if (pW1StepTarget) {
            int toggle_y = (int)(90.0f * scale + 0.5f);
            if (toggle_y > 126) toggle_y = 126;
            BYTE ty = (BYTE)toggle_y;
            VerifyAndPatchByte((char *)pW1StepTarget + 2,  0x5A, ty, "HelpW1StepTargetCmp");
            VerifyAndPatchByte((char *)pW1StepTarget + (is_vc80 ? 11 : 9),  0x5A, ty, "HelpW1StepTargetDelta");
            VerifyAndPatchByte((char *)pW1StepTarget + (is_vc80 ? 14 : 12), 0x5A, ty, "HelpW1StepTargetBase");
        }

        /* w2 6-ball group & shot ball centering in scaled w2 box (0x433EEE..0x43424E) */
        {
            int w2_dx = (int)((305.0f * scale - 305.0f) * 0.44f + 0.5f);
            int w2_dy = (int)((220.0f * scale - 220.0f) * 0.34f + 0.5f);
            if (w2_dx != 0 || w2_dy != 0) {
                if (!is_vc80) {
                    void *pW2ShotInit = FindPattern("68 00 00 A0 41 33 FF 68 00 00 20 C1");
                    if (pW2ShotInit) {
                        VerifyAndPatchDword((char *)pW2ShotInit + 1, 0x41A00000U, FloatToDwordBits(20.0f + (float)w2_dy), "HelpW2ShotStartY");
                        VerifyAndPatchDword((char *)pW2ShotInit + 8, 0xC1200000U, FloatToDwordBits(-10.0f + (float)w2_dx), "HelpW2ShotStartX");
                    }
                    void *pW2ResetY = FindPattern("68 00 00 16 43 51 8B 0E");
                    if (pW2ResetY) {
                        VerifyAndPatchDword((char *)pW2ResetY + 1, 0x43160000U, FloatToDwordBits(150.0f + (float)w2_dy), "HelpW2ResetY");
                    }
                    void *pW2UpdRight = FindPattern("05 B0 00 00 00 89 45 F8");
                    if (pW2UpdRight) {
                        VerifyAndPatchDword((char *)pW2UpdRight + 1, 176, (DWORD)(176 + w2_dx), "HelpW2UpdRightX");
                    }
                } else {
                    void *pW2ShotInit = FindPattern("D9 05 ?? ?? ?? ?? 53 56 57 83 EC 08 D9 5C 24 04 8B F1 D9 05 ?? ?? ?? ?? 8B 8E 88 00 00 00");
                    if (pW2ShotInit) {
                        g_vc80_help_w2_shot_y = 20.0f + (float)w2_dy;
                        g_vc80_help_w2_shot_x = -10.0f + (float)w2_dx;
                        DWORD old_y = *(DWORD *)((char *)pW2ShotInit + 2);
                        DWORD old_x = *(DWORD *)((char *)pW2ShotInit + 20);
                        VerifyAndPatchDword((char *)pW2ShotInit + 2,  old_y, (DWORD)(uintptr_t)&g_vc80_help_w2_shot_y, "HelpW2ShotStartYPtr");
                        VerifyAndPatchDword((char *)pW2ShotInit + 20, old_x, (DWORD)(uintptr_t)&g_vc80_help_w2_shot_x, "HelpW2ShotStartXPtr");
                    }
                    void *pW2ResetY = FindPattern("D9 05 ?? ?? ?? ?? 8B 0E 83 EC 08 D9 5C 24 04 DB 45 FC D9 1C 24");
                    if (pW2ResetY) {
                        g_vc80_help_w2_reset_y = 150.0f + (float)w2_dy;
                        DWORD old_ry = *(DWORD *)((char *)pW2ResetY + 2);
                        VerifyAndPatchDword((char *)pW2ResetY + 2, old_ry, (DWORD)(uintptr_t)&g_vc80_help_w2_reset_y, "HelpW2ResetYPtr");
                    }
                    void *pW2UpdRight = FindPattern("81 C6 98 00 00 00 81 C1 B0 00 00 00 89 4D F8");
                    if (pW2UpdRight) {
                        VerifyAndPatchDword((char *)pW2UpdRight + 8, 176, (DWORD)(176 + w2_dx), "HelpW2UpdRightX");
                    }
                }
                void *pW2ResetStart = FindPattern("BF 50 00 00 00 8D 5D E4");
                if (pW2ResetStart) {
                    VerifyAndPatchDword((char *)pW2ResetStart + 1, 80, (DWORD)(80 + w2_dx), "HelpW2ResetStartX");
                }
                void *pW2ResetEnd = FindPattern("81 FF 10 01 00 00 89 51 08");
                if (pW2ResetEnd) {
                    VerifyAndPatchDword((char *)pW2ResetEnd + 2, 272, (DWORD)(272 + w2_dx), "HelpW2ResetEndX");
                }
                void *pW2UpdLeft = FindPattern(is_vc80
                    ? "B8 50 00 00 00 2B 45 F8 8B FB"
                    : "B8 50 00 00 00 2B C1 8B FB");
                if (pW2UpdLeft) {
                    VerifyAndPatchDword((char *)pW2UpdLeft + 1, 80, (DWORD)(80 + w2_dx), "HelpW2UpdLeftX");
                }
            }
        }
    }

    /* 9q. Stage Complete Cutscene Centering (Stage Text, Sparkles, Frog Waypoints, Complete Text) */
    float scale_w = (float)TARGET_W / 640.0f;
    DWORD stage_complete_cx = (DWORD)(TARGET_W / 2);
    int delta_y = (TARGET_H - 480) / 2;
    DWORD stage_complete_cy = (DWORD)(250 + delta_y);
    DWORD stage_text_y      = (DWORD)(150 + delta_y);

    if (g_layout.stage_complete_text_x != ZRH_COORD_AUTO && g_layout.stage_complete_text_x != 0 && g_layout.stage_complete_text_x != 320)
        stage_complete_cx = (DWORD)g_layout.stage_complete_text_x;
    if (g_layout.stage_complete_text_y != ZRH_COORD_AUTO && g_layout.stage_complete_text_y != 0 && g_layout.stage_complete_text_y != 150)
        stage_text_y = (DWORD)g_layout.stage_complete_text_y;
    if (g_layout.stage_complete_banner_y != ZRH_COORD_AUTO && g_layout.stage_complete_banner_y != 0 && g_layout.stage_complete_banner_y != 250)
        stage_complete_cy = (DWORD)g_layout.stage_complete_banner_y;

    float f_complete_cy     = (float)stage_complete_cy;

    DWORD frog_waypoint_b_x = stage_complete_cx - (DWORD)(170.0f * scale_w + 0.5f);
    DWORD frog_waypoint_c_x = stage_complete_cx + (DWORD)(180.0f * scale_w + 0.5f);
    DWORD frog_waypoint_d_x = stage_complete_cx;
    DWORD frog_waypoint_y   = stage_complete_cy;

    if (g_layout.stage_complete_frog_bx != ZRH_COORD_AUTO && g_layout.stage_complete_frog_bx != 0 && g_layout.stage_complete_frog_bx != 150)
        frog_waypoint_b_x = (DWORD)g_layout.stage_complete_frog_bx;
    if (g_layout.stage_complete_frog_cx != ZRH_COORD_AUTO && g_layout.stage_complete_frog_cx != 0 && g_layout.stage_complete_frog_cx != 500)
        frog_waypoint_c_x = (DWORD)g_layout.stage_complete_frog_cx;
    if (g_layout.stage_complete_frog_dx != ZRH_COORD_AUTO && g_layout.stage_complete_frog_dx != 0 && g_layout.stage_complete_frog_dx != 320)
        frog_waypoint_d_x = (DWORD)g_layout.stage_complete_frog_dx;
    if (g_layout.stage_complete_frog_waypoint_y != ZRH_COORD_AUTO && g_layout.stage_complete_frog_waypoint_y != 0 && g_layout.stage_complete_frog_waypoint_y != 250)
        frog_waypoint_y   = (DWORD)g_layout.stage_complete_frog_waypoint_y;

    if (!is_vc80) {
        /* "STAGE %d" Text Center X @ 0x428FA3 */
        void *pStageTextCX = FindPattern("D1 F8 BF 40 01 00 00 2B F8");
        if (pStageTextCX) {
            VerifyAndPatchDword((char *)pStageTextCX + 3, 320, stage_complete_cx, "StageCompleteStageTextCX");
        }

        /* "STAGE %d" Text Sparkles Y @ 0x429088 */
        void *pStageSparkleY = FindPattern("68 00 FF FF 00 68 96 00 00 00 57 52 8B CE");
        if (pStageSparkleY) {
            VerifyAndPatchDword((char *)pStageSparkleY + 6, 150, stage_text_y, "StageCompleteStageSparkleY");
        }

        /* "STAGE %d" Text Char Draw Y @ 0x4290D2 */
        void *pStageCharDrawY = FindPattern("8B 4A 7C 51 68 96 00 00 00 57 50");
        if (pStageCharDrawY) {
            VerifyAndPatchDword((char *)pStageCharDrawY + 5, 150, stage_text_y, "StageCompleteStageCharDrawY");
        }

        /* "STAGE %d" Text Init Waypoints Y @ 0x429009 & 0x42902D */
        void *pStageTextY1 = FindPattern("8D 81 FA 00 00 00 99 89 4D C8");
        if (pStageTextY1) {
            VerifyAndPatchDword((char *)pStageTextY1 + 2, 250, frog_waypoint_y, "StageCompleteStageTextY1");
        }
        void *pStageTextY2 = FindPattern("C7 45 C0 FA 00 00 00 E8 ?? ?? ?? ?? 8B 4D DC");
        if (pStageTextY2) {
            VerifyAndPatchDword((char *)pStageTextY2 + 3, 250, frog_waypoint_y, "StageCompleteStageTextY2");
        }
        void *pStageTextY3 = FindPattern("89 7D EC C7 45 E4 FA 00 00 00 FF 52 20");
        if (pStageTextY3) {
            VerifyAndPatchDword((char *)pStageTextY3 + 6, 250, frog_waypoint_y, "StageCompleteStageTextY3");
        }

        /* Frog Waypoints 3-step trajectory (X) @ 0x429199 */
        void *pFrogWaypointsX = FindPattern("C7 45 CC 96 00 00 00 C7 45 E0 F4 01 00 00 C7 45 C4 40 01 00 00");
        if (pFrogWaypointsX) {
            VerifyAndPatchDword((char *)pFrogWaypointsX + 3,  150, frog_waypoint_b_x, "StageCompleteFrogWaypointBX");
            VerifyAndPatchDword((char *)pFrogWaypointsX + 10, 500, frog_waypoint_c_x, "StageCompleteFrogWaypointCX");
            VerifyAndPatchDword((char *)pFrogWaypointsX + 17, 320, frog_waypoint_d_x, "StageCompleteFrogWaypointDX");
        }

        /* Frog Waypoints Baseline Y @ 0x42917A */
        void *pFrogWaypointY = FindPattern("B8 FA 00 00 00 03 C8 6A 14 8D 55 CC");
        if (pFrogWaypointY) {
            VerifyAndPatchDword((char *)pFrogWaypointY + 1, 250, frog_waypoint_y, "StageCompleteFrogWaypointY");
        }

        /* "COMPLETE" Sparkle X Center @ 0x429214 */
        void *pSparkleCX = FindPattern("D1 F9 B8 40 01 00 00 2B C1 33 FF 89 45 EC");
        if (pSparkleCX) {
            VerifyAndPatchDword((char *)pSparkleCX + 3, 320, stage_complete_cx, "StageCompleteSparkleCX");
        }

        /* "COMPLETE" Sparkle Float Y @ 0x4292A1 */
        void *pCompleteSparkleFloatY = FindPattern("03 D1 68 00 00 7A 43 51 8B 4E 04");
        if (pCompleteSparkleFloatY) {
            DWORD dw_float_y;
            memcpy(&dw_float_y, &f_complete_cy, sizeof(DWORD));
            VerifyAndPatchDword((char *)pCompleteSparkleFloatY + 3, 0x437A0000, dw_float_y, "StageCompleteSparkleFloatY");
        }

        /* "COMPLETE" Text Draw Center X & Y @ 0x426DBE & 0x426DC3 */
        void *pCompleteTextCX = FindPattern("68 FA 00 00 00 BA 40 01 00 00 2B D0 52");
        if (pCompleteTextCX) {
            VerifyAndPatchDword((char *)pCompleteTextCX + 1, 250, stage_complete_cy, "StageCompleteCompleteTextY");
            VerifyAndPatchDword((char *)pCompleteTextCX + 6, 320, stage_complete_cx, "StageCompleteCompleteTextCX");
        }

        /* Stage 13 Frog Zoom-out-to-0 Destination Centering @ 0x427712 */
        void *pFrogZoomTarget = FindPattern("B9 40 01 00 00 BB C8 00 00 00 89 4D F8 89 5D FC");
        if (pFrogZoomTarget) {
            DWORD zoom_x = stage_complete_cx;
            DWORD zoom_y = (DWORD)(200 + delta_y);
            if (g_layout.stage_complete_frog_target_x != ZRH_COORD_AUTO && g_layout.stage_complete_frog_target_x != 0 && g_layout.stage_complete_frog_target_x != 320)
                zoom_x = (DWORD)g_layout.stage_complete_frog_target_x;
            if (g_layout.stage_complete_frog_target_y != ZRH_COORD_AUTO && g_layout.stage_complete_frog_target_y != 0 && g_layout.stage_complete_frog_target_y != 200)
                zoom_y = (DWORD)g_layout.stage_complete_frog_target_y;
            VerifyAndPatchDword((char *)pFrogZoomTarget + 1, 320, zoom_x, "Stage13FrogZoomTargetX");
            VerifyAndPatchDword((char *)pFrogZoomTarget + 6, 200, zoom_y, "Stage13FrogZoomTargetY");
        }
    } else {
        void *pStageTextCX = FindPattern("D1 F8 BF 40 01 00 00 2B F8");
        if (pStageTextCX) {
            VerifyAndPatchDword((char *)pStageTextCX + 3, 320, stage_complete_cx, "StageCompleteStageTextCX");
        }
        void *pStageSparkleY = FindPattern("68 00 FF FF 00 68 96 00 00 00 57 50 8B CE");
        if (pStageSparkleY) {
            VerifyAndPatchDword((char *)pStageSparkleY + 6, 150, stage_text_y, "StageCompleteStageSparkleY");
        }
        void *pStageCharDrawY = FindPattern("68 96 00 00 00 57 50 E8 ?? ?? ?? ?? 83 C4 20");
        if (pStageCharDrawY) {
            VerifyAndPatchDword((char *)pStageCharDrawY + 1, 150, stage_text_y, "StageCompleteStageCharDrawY");
        }
        void *pStageTextY1 = FindPattern("05 FA 00 00 00 99 2B C2 8B 55 BC D1 F8");
        if (pStageTextY1) {
            VerifyAndPatchDword((char *)pStageTextY1 + 1, 250, frog_waypoint_y, "StageCompleteStageTextY1");
        }
        void *pStageTextY2 = FindPattern("89 7D A0 C7 45 A4 FA 00 00 00 E8");
        if (pStageTextY2) {
            VerifyAndPatchDword((char *)pStageTextY2 + 6, 250, frog_waypoint_y, "StageCompleteStageTextY2");
        }
        void *pStageTextY3 = FindPattern("89 7D D0 C7 45 C4 FA 00 00 00 FF D2");
        if (pStageTextY3) {
            VerifyAndPatchDword((char *)pStageTextY3 + 6, 250, frog_waypoint_y, "StageCompleteStageTextY3");
        }
        void *pFrogWaypointsX = FindPattern("C7 45 B0 96 00 00 00 C7 45 CC F4 01 00 00 C7 45 A8 40 01 00 00");
        if (pFrogWaypointsX) {
            VerifyAndPatchDword((char *)pFrogWaypointsX + 3,  150, frog_waypoint_b_x, "StageCompleteFrogWaypointBX");
            VerifyAndPatchDword((char *)pFrogWaypointsX + 10, 500, frog_waypoint_c_x, "StageCompleteFrogWaypointCX");
            VerifyAndPatchDword((char *)pFrogWaypointsX + 17, 320, frog_waypoint_d_x, "StageCompleteFrogWaypointDX");
        }
        void *pFrogWaypointY = FindPattern("B8 FA 00 00 00 03 C8 6A 14 8D 55 B0");
        if (pFrogWaypointY) {
            VerifyAndPatchDword((char *)pFrogWaypointY + 1, 250, frog_waypoint_y, "StageCompleteFrogWaypointY");
        }
        void *pSparkleCX = FindPattern("B8 40 01 00 00 2B C1 33 FF 89 45 C8");
        if (pSparkleCX) {
            VerifyAndPatchDword((char *)pSparkleCX + 1, 320, stage_complete_cx, "StageCompleteSparkleCX");
        }
        void *pCompleteSparkleFloatY = FindPattern("D9 EE D9 5C 24 08 D9 05 ?? ?? ?? ?? D9 5C 24 04 DB 45 D0 D9 1C 24 E8");
        if (pCompleteSparkleFloatY) {
            g_vc80_complete_sparkle_y = f_complete_cy;
            DWORD old_cy = *(DWORD *)((char *)pCompleteSparkleFloatY + 8);
            VerifyAndPatchDword((char *)pCompleteSparkleFloatY + 8, old_cy, (DWORD)(uintptr_t)&g_vc80_complete_sparkle_y, "StageCompleteSparkleFloatYPtr");
        }
        void *pCompleteTextCX = FindPattern("68 FA 00 00 00 B9 40 01 00 00 2B C8 51");
        if (pCompleteTextCX) {
            VerifyAndPatchDword((char *)pCompleteTextCX + 1, 250, stage_complete_cy, "StageCompleteCompleteTextY");
            VerifyAndPatchDword((char *)pCompleteTextCX + 6, 320, stage_complete_cx, "StageCompleteCompleteTextCX");
        }
        void *pFrogZoomTarget = FindPattern("74 10 B8 40 01 00 00 BF C8 00 00 00 89 45 F8 89 7D FC");
        if (pFrogZoomTarget) {
            DWORD zoom_x = stage_complete_cx;
            DWORD zoom_y = (DWORD)(200 + delta_y);
            if (g_layout.stage_complete_frog_target_x != ZRH_COORD_AUTO && g_layout.stage_complete_frog_target_x != 0 && g_layout.stage_complete_frog_target_x != 320)
                zoom_x = (DWORD)g_layout.stage_complete_frog_target_x;
            if (g_layout.stage_complete_frog_target_y != ZRH_COORD_AUTO && g_layout.stage_complete_frog_target_y != 0 && g_layout.stage_complete_frog_target_y != 200)
                zoom_y = (DWORD)g_layout.stage_complete_frog_target_y;
            VerifyAndPatchDword((char *)pFrogZoomTarget + 3, 320, zoom_x, "Stage13FrogZoomTargetX");
            VerifyAndPatchDword((char *)pFrogZoomTarget + 8, 200, zoom_y, "Stage13FrogZoomTargetY");
        }
    }

    /* 9r. Temple Cleared / Congratulations Dialog Centering Hook (Dead Center: Middle-Center) */
    int delta_x = (TARGET_W - 640) / 2;
    delta_y = (TARGET_H - 480) / 2;
    int btn_x = g_layout.congrats_btn_continue_x;
    int btn_y = g_layout.congrats_btn_continue_y;
    if (btn_x == ZRH_COORD_AUTO) btn_x = 410 + delta_x;
    else if (btn_x < 410) btn_x += delta_x;
    else if (g_layout.congrats_btn_align == 5 && btn_x == 410) btn_x += delta_x;

    if (btn_y == ZRH_COORD_AUTO) btn_y = 450 + delta_y;
    else if (btn_y < 450) btn_y += delta_y;
    else if (g_layout.congrats_btn_align == 5 && btn_y == 450) btn_y += delta_y;

    /* CONTINUE Button Position X & Y */
    if (!is_vc80) {
        void *pContinueBtn = FindPattern("57 68 9A 01 00 00 FF 52 34");
        if (pContinueBtn) {
            VerifyAndPatchDword((char *)pContinueBtn - 6, 450, (DWORD)btn_y, "TempleContinueBtnY");
            VerifyAndPatchDword((char *)pContinueBtn + 2, 410, (DWORD)btn_x, "TempleContinueBtnX");
        }
    } else {
        void *pContinueBtn = FindPattern("BF C2 01 00 00 2B F8 8B 82 A0 00 00 00 57 68 9A 01 00 00 FF D0");
        if (pContinueBtn) {
            VerifyAndPatchDword((char *)pContinueBtn + 1,  450, (DWORD)btn_y, "TempleContinueBtnY");
            VerifyAndPatchDword((char *)pContinueBtn + 15, 410, (DWORD)btn_x, "TempleContinueBtnX");
        }
    }

    /* Expand SetClipRect in CutsceneMgr::DrawCongratulations so it covers full target screen */
    void *pCongratsClip = FindPattern("68 E0 01 00 00 68 80 02 00 00 53 53 8B CE E8");
    if (pCongratsClip) {
        VerifyAndPatchDword((char *)pCongratsClip + 1, 480, (DWORD)TARGET_H, "CongratsClipH");
        VerifyAndPatchDword((char *)pCongratsClip + 6, 640, (DWORD)TARGET_W, "CongratsClipW");
    }

    /* Hook "CONGRATULATIONS!" title call so it centers across full screen */
    if (!is_vc80) {
        void *pCongratsTitle = FindPattern("6A 78 56 89 5D FC FF 92 80 00 00 00");
        if (pCongratsTitle) {
            if (g_layout.congrats_title_y != ZRH_COORD_AUTO && g_layout.congrats_title_y != 120) {
                VerifyAndPatchByte((char *)pCongratsTitle + 1, 0x78, (BYTE)g_layout.congrats_title_y, "CongratsTitleY");
            }
            unsigned char *call_site = (unsigned char *)pCongratsTitle + 6;
            DWORD old_prot;
            VirtualProtect(call_site, 6, PAGE_EXECUTE_READWRITE, &old_prot);
            call_site[0] = 0xE8; /* relative call */
            *(int *)(call_site + 1) = (int)((uintptr_t)hk_DrawCongratsTitle - ((uintptr_t)call_site + 5));
            call_site[5] = 0x90; /* NOP */
            VirtualProtect(call_site, 6, old_prot, &old_prot);
            LogF("[ZRES] Hooked Congrats Title Draw @ %p -> %p", call_site, hk_DrawCongratsTitle);
        }

        /* Hook CutsceneMgr::Draw switch case for congratulations @ 0x427340 */
        void *pCongratsCase = FindPattern("5D E9 ?? ?? ?? ?? 5D E9 ?? ?? ?? ?? 5D E9 4B FB FF FF");
        if (pCongratsCase) {
            void *pJmp = (char *)pCongratsCase + 13;
            int rel = *(int *)((char *)pJmp + 1);
            g_orig_DrawCongratulations = (void (THISCALL *)(void *, void *))((uintptr_t)pJmp + 5 + rel);
            DWORD old_prot;
            VirtualProtect(pJmp, 5, PAGE_EXECUTE_READWRITE, &old_prot);
            *(unsigned char *)pJmp = 0xE9;
            *(int *)((char *)pJmp + 1) = (int)((uintptr_t)hk_DrawCongratulations - ((uintptr_t)pJmp + 5));
            VirtualProtect(pJmp, 5, old_prot, &old_prot);
            LogF("[ZRES] Hooked Congrats Case JMP @ %p -> %p (orig=%p)", pJmp, hk_DrawCongratulations, g_orig_DrawCongratulations);
        }
    } else {
        char *pCongratsTitle = (char *)FindPattern("8B 92 F8 00 00 00 8D 45 B4 50 6A 78 56 8D 45 D0 50 89 5D FC FF D2");
        if (pCongratsTitle) {
            if (g_layout.congrats_title_y != ZRH_COORD_AUTO && g_layout.congrats_title_y != 120) {
                VerifyAndPatchByte(pCongratsTitle + 11, 0x78, (BYTE)g_layout.congrats_title_y, "CongratsTitleY");
            }
            PatchMovEdxNop(pCongratsTitle, 6, (void *)hk_DrawCongratsTitle_vc80, "CongratsTitleVc80");
        }
        char *pCongratsCase = (char *)FindPattern("FF 24 85 ?? ?? ?? ?? 5D E9 ?? ?? ?? ?? 5D E9 ?? ?? ?? ?? 5D E9");
        if (pCongratsCase) {
            void *pJmp = pCongratsCase + 20;
            int rel = *(int *)((char *)pJmp + 1);
            g_orig_DrawCongratulations = (void (THISCALL *)(void *, void *))((uintptr_t)pJmp + 5 + rel);
            DWORD old_prot;
            VirtualProtect(pJmp, 5, PAGE_EXECUTE_READWRITE, &old_prot);
            *(unsigned char *)pJmp = 0xE9;
            *(int *)((char *)pJmp + 1) = (int)((uintptr_t)hk_DrawCongratulations - ((uintptr_t)pJmp + 5));
            VirtualProtect(pJmp, 5, old_prot, &old_prot);
            LogF("[ZRES] Hooked VC80 Congrats Case JMP @ %p -> %p (orig=%p)", pJmp, hk_DrawCongratulations, g_orig_DrawCongratulations);
        }
    }

    /* 9s. Credits Screen Layout (Whatever Button, Credits Text Center X, Scroll Start Y, HappyEnding Fit) */
    {
        int whatever_x = 0;
        if (g_layout.credits_btn_whatever_x != ZRH_COORD_AUTO && g_layout.credits_btn_whatever_x > 0) {
            whatever_x = g_layout.credits_btn_whatever_x;
        } else {
            int whatever_offset = g_layout.credits_btn_whatever_offset_x;
            if (whatever_offset == ZRH_COORD_AUTO || whatever_offset <= 0) whatever_offset = 130;
            whatever_x = TARGET_W - whatever_offset;
        }
        if (!is_vc80) {
            void *pWhateverBtn = FindPattern("BB E0 01 00 00 2B D8 53 68 FE 01 00 00");
            if (pWhateverBtn) {
                VerifyAndPatchDword((char *)pWhateverBtn + 1, 480, (DWORD)TARGET_H, "CreditsWhateverBtnH");
                VerifyAndPatchDword((char *)pWhateverBtn + 9, 510, (DWORD)whatever_x, "CreditsWhateverBtnX");
            }
        } else {
            void *pWhateverBtn = FindPattern("BB E0 01 00 00 2B D8 8B 82 A0 00 00 00 53 68 FE 01 00 00 FF D0");
            if (pWhateverBtn) {
                VerifyAndPatchDword((char *)pWhateverBtn + 1,  480, (DWORD)TARGET_H, "CreditsWhateverBtnH");
                VerifyAndPatchDword((char *)pWhateverBtn + 15, 510, (DWORD)whatever_x, "CreditsWhateverBtnX");
            }
        }
    }

    void *pCreditsTextCX = FindPattern(is_vc80
        ? "FF D2 99 2B C2 D1 F8 B9 40 01 00 00 2B C8 51 8B 4D 08"
        : "FF 50 1C 8B 4D 08 99 2B C2 D1 F8 BA 40 01 00 00");
    if (pCreditsTextCX) {
        DWORD text_cx = (g_layout.credits_text_center_x == ZRH_COORD_AUTO || g_layout.credits_text_center_x == 320)
                        ? (DWORD)(TARGET_W / 2)
                        : (DWORD)g_layout.credits_text_center_x;
        VerifyAndPatchDword((char *)pCreditsTextCX + (is_vc80 ? 8 : 12), 320, text_cx, "CreditsTextCenterX");
    }

    void *pCreditsScrollStartY = FindPattern(is_vc80
        ? "88 5D FC C7 86 8C 00 00 00 E0 01 00 00"
        : "C6 45 FC 01 C7 46 5C E0 01 00 00");
    if (pCreditsScrollStartY) {
        DWORD scroll_y = (g_layout.credits_scroll_start_y == ZRH_COORD_AUTO || g_layout.credits_scroll_start_y == 480)
                         ? (DWORD)(TARGET_H + 20)
                         : (DWORD)g_layout.credits_scroll_start_y;
        VerifyAndPatchDword((char *)pCreditsScrollStartY + (is_vc80 ? 9 : 7), 480, scroll_y, "CreditsScrollStartY");
    }

    void *pCreditsScrollResetY = FindPattern(is_vc80
        ? "7D 0D 8B 4D E8 C7 81 8C 00 00 00 08 02 00 00"
        : "83 FF 9C 7D 0A 8B 4D ?? C7 41 5C 08 02 00 00");
    if (pCreditsScrollResetY) {
        VerifyAndPatchDword((char *)pCreditsScrollResetY + 11, 520, (DWORD)(TARGET_H + 20), "CreditsScrollResetY");
    }

    void *pHappyEndingCall = FindPattern(is_vc80
        ? "33 DB 3B C3 74 0C 53 53 50 8B CE E8"
        : "8B 47 74 33 DB 3B C3 74 0C 53 53 50 8B CE E8");
    if (pHappyEndingCall) {
        char *call_site = (char *)pHappyEndingCall + (is_vc80 ? 11 : 14);
        DWORD old_prot;
        VirtualProtect(call_site, 5, PAGE_EXECUTE_READWRITE, &old_prot);
        *(int *)(call_site + 1) = (int)((uintptr_t)hk_DrawHappyEnding - ((uintptr_t)call_site + 5));
        VirtualProtect(call_site, 5, old_prot, &old_prot);
        LogF("[ZRES] Hooked CreditsScreen HappyEnding DrawImage @ %p -> %p", call_site, hk_DrawHappyEnding);
    }

    /* 9t. Space Level (13-1) & In-Game Stone Menubar HUD Framing */
    s_star_max_y = (float)TARGET_H;

    if (!is_vc80) {
        /* Star Kill Threshold Y in Background::Update @ 0x41220a (Prevents stars from being deleted at Y=480) */
        void *pStarKillThreshold = FindPattern("8B 38 3B 7E 60 74 49 D9 47 10 D8 47 0C D9 57 0C D8 1D ?? ?? ?? ?? DF E0");
        if (pStarKillThreshold) {
            DWORD old_ptr = *(DWORD *)((char *)pStarKillThreshold + 18);
            VerifyAndPatchDword((char *)pStarKillThreshold + 18, old_ptr, (DWORD)&s_star_max_y, "StarKillMaxYPtr");
        }
    } else {
        void *pStarKill = FindPattern("D9 56 0C DC 1D ?? ?? ?? ?? DF E0 F6 C4 01 75");
        if (pStarKill) {
            g_vc80_star_kill_max_y = (double)TARGET_H;
            DWORD orig_ptr = *(DWORD *)((char *)pStarKill + 5);
            VerifyAndPatchDword((char *)pStarKill + 5, orig_ptr, (DWORD)(uintptr_t)&g_vc80_star_kill_max_y, "StarKillMaxYPtr");
        }
    }

    /* Board::Draw Background ClipRect (Prevents starfield from being clipped to 640x480) */
    void *pBoardBgClip = FindPattern(is_vc80
        ? "68 E0 01 00 00 68 80 02 00 00 8D 8D E0 FE FF FF C6 45 FC 05"
        : "68 E0 01 00 00 68 80 02 00 00 8D 8D 00 FF FF FF C6 45 FC 02");
    if (pBoardBgClip) {
        VerifyAndPatchDword((char *)pBoardBgClip + 1, 480, (DWORD)TARGET_H, "BoardBgClipH");
        VerifyAndPatchDword((char *)pBoardBgClip + 6, 640, (DWORD)TARGET_W, "BoardBgClipW");
    }

    if (!is_vc80) {
        /* Background Pre-render ClipRect @ 0x4125e1 */
        void *pBgInitClip = FindPattern("68 E0 01 00 00 68 80 02 00 00 8D 4D A8 89 5D FC");
        if (pBgInitClip) {
            VerifyAndPatchDword((char *)pBgInitClip + 1, 480, (DWORD)TARGET_H, "BgInitClipH");
            VerifyAndPatchDword((char *)pBgInitClip + 6, 640, (DWORD)TARGET_W, "BgInitClipW");
        }
    }

    void *pStarSpawnX = FindPattern("B9 80 02 00 00 F7 F9 89 55 08");
    if (pStarSpawnX) {
        VerifyAndPatchDword((char *)pStarSpawnX + 1, 640, (DWORD)TARGET_W, "StarSpawnX");
    }

    if (!is_vc80) {
        void *pStarSpawnY1 = FindPattern("E8 ?? ?? ?? ?? 99 B9 E0 01 00 00 F7 F9 8B CE 52 E8 EB FE FF FF");
        if (pStarSpawnY1) {
            VerifyAndPatchDword((char *)pStarSpawnY1 + 7, 480, (DWORD)TARGET_H, "StarSpawnY1");
        }

        void *pStarSpawnY2 = FindPattern("BF E8 03 00 00 E8 ?? ?? ?? ?? 99 B9 E0 01 00 00 F7 F9 8B CE 52 E8");
        if (pStarSpawnY2) {
            VerifyAndPatchDword((char *)pStarSpawnY2 + 12, 480, (DWORD)TARGET_H, "StarSpawnY2");
        }
    } else {
        void *pStarSpawnY1 = FindPattern("B9 E0 01 00 00 F7 F9 8B CF 52 E8 DB FE FF FF");
        if (pStarSpawnY1) {
            VerifyAndPatchDword((char *)pStarSpawnY1 + 1, 480, (DWORD)TARGET_H, "StarSpawnY1");
        }

        void *pStarSpawnY2 = FindPattern("B9 E0 01 00 00 F7 F9 8B CE 52 E8 4B F9 FF FF");
        if (pStarSpawnY2) {
            VerifyAndPatchDword((char *)pStarSpawnY2 + 1, 480, (DWORD)TARGET_H, "StarSpawnY2");
        }
    }

    void *pStarWrapX = FindPattern("81 F9 76 02 00 00 7C 10 8B 56 0C 03 D0 81 FA 80 02 00 00");
    if (pStarWrapX) {
        VerifyAndPatchDword((char *)pStarWrapX + 2, 630, (DWORD)(TARGET_W - 10), "StarWrapX_Threshold");
        VerifyAndPatchDword((char *)pStarWrapX + 15, 640, (DWORD)TARGET_W, "StarWrapX_Max");
    }

    void *pStarWrapY = FindPattern("81 F9 D6 01 00 00 7C 10 8B 56 10 03 D0 81 FA E0 01 00 00");
    if (pStarWrapY) {
        VerifyAndPatchDword((char *)pStarWrapY + 2, 470, (DWORD)(TARGET_H - 10), "StarWrapY_Threshold");
        VerifyAndPatchDword((char *)pStarWrapY + 15, 480, (DWORD)TARGET_H, "StarWrapY_Max");
    }

    if (!is_vc80) {
        void *pDrawStarsFill = FindPattern("8D 55 F0 52 8B CE E8 ?? ?? ?? ?? 68 E0 01 00 00 68 80 02 00 00");
        if (pDrawStarsFill) {
            VerifyAndPatchDword((char *)pDrawStarsFill + 12, 480, (DWORD)TARGET_H, "DrawStarsFillRectH");
            VerifyAndPatchDword((char *)pDrawStarsFill + 17, 640, (DWORD)TARGET_W, "DrawStarsFillRectW");
        }
    }

    void *pBoardDrawFill = FindPattern(is_vc80
        ? "68 E0 01 00 00 68 80 02 00 00 6A 00 6A 00 8D 8D 44 FF FF FF E8"
        : "8B CB E8 ?? ?? ?? ?? 68 E0 01 00 00 68 80 02 00 00");
    if (pBoardDrawFill) {
        VerifyAndPatchDword((char *)pBoardDrawFill + (is_vc80 ? 1 : 8),  480, (DWORD)TARGET_H, "BoardDrawFillRectH");
        VerifyAndPatchDword((char *)pBoardDrawFill + (is_vc80 ? 6 : 13), 640, (DWORD)TARGET_W, "BoardDrawFillRectW");
    }

    bool has_hud_space = (g_layout.hud_space_w > 0 && g_layout.hud_space_h > 0);

    void *pMenubarMargins = FindPattern(is_vc80
        ? "6A 64 6A 32 68 96 00 00 00 68 C8 00 00 00"
        : "8B 15 C0 7E 54 00 6A 64 6A 32 68 96 00 00 00 68 C8 00 00 00");
    if (pMenubarMargins) {
        int m_top    = g_layout.hud_menubar_margin_top;
        int m_bottom = g_layout.hud_menubar_margin_bottom;
        int m_right  = g_layout.hud_menubar_margin_right;
        int m_left   = g_layout.hud_menubar_margin_left;
        if (has_hud_space) {
            m_top    = ProjectLocalY(m_top,    g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
            m_bottom = ProjectLocalY(m_bottom, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
            m_right  = ProjectLocalX(m_right,  g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
            m_left   = ProjectLocalX(m_left,   g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        } else {
            m_top    = (int)((float)m_top    * scale + 0.5f);
            m_bottom = (int)((float)m_bottom * scale + 0.5f);
            m_right  = (int)((float)m_right  * scale + 0.5f);
            m_left   = (int)((float)m_left   * scale + 0.5f);
        }
        if (m_top < 0) m_top = 0;
        if (m_top > 127) m_top = 127;
        if (m_bottom < 0) m_bottom = 0;
        if (m_bottom > 127) m_bottom = 127;
        int mo = is_vc80 ? 0 : 6;
        VerifyAndPatchByte((char *)pMenubarMargins + mo + 1,  100, (BYTE)m_bottom, "MenubarMarginBottom");
        VerifyAndPatchByte((char *)pMenubarMargins + mo + 3,  50,  (BYTE)m_top,    "MenubarMarginTop");
        VerifyAndPatchDword((char *)pMenubarMargins + mo + 5, 150, (DWORD)m_right, "MenubarMarginRight");
        VerifyAndPatchDword((char *)pMenubarMargins + mo + 10, 200, (DWORD)m_left,  "MenubarMarginLeft");
    }

    /* Synchronized Menubar HUD Element Repositioning (TARGET_W >= 480) */
    int hud_w = TARGET_W < 480 ? 480 : TARGET_W;
    int lives_x = 28;
    int stage_cx = 200;
    int score_rx = 360;
    int zuma_x = 409;
    int menu_x = 540;

    if (TARGET_W == 640 && TARGET_H == 480) {
        /* Exact vanilla 640x480 HUD element coordinates */
        lives_x  = 28;
        stage_cx = 200;
        score_rx = 360;
        zuma_x   = 409;
        menu_x   = 540;
    } else if (hud_w >= 591) {
        int extra_w = hud_w - 800;
        int ba, bb, bc, bd;
        if (extra_w >= 0) {
            ba = (int)((float)extra_w * 0.15f + 0.5f);
            bb = (int)((float)extra_w * 0.35f + 0.5f);
            bc = (int)((float)extra_w * 0.35f + 0.5f);
            bd = extra_w - ba - bb - bc;
            ba += 30; bb += 77; bc += 57; bd += 45;
        } else {
            int s = -extra_w;
            int sha = (int)((float)s * (30.0f / 209.0f) + 0.5f);
            int shb = (int)((float)s * (77.0f / 209.0f) + 0.5f);
            int shc = (int)((float)s * (57.0f / 209.0f) + 0.5f);
            ba = (30 - sha > 0) ? (30 - sha) : 0;
            bb = (77 - shb > 0) ? (77 - shb) : 0;
            bc = (57 - shc > 0) ? (57 - shc) : 0;
            bd = (hud_w - 591) - ba - bb - bc;
            if (bd < 0) bd = 0;
        }

        int c1_w = 134;
        int c2_x = c1_w + ba;
        int c2_w = 109;
        int c3_x = c2_x + c2_w + bb;
        int c3_w = 113;
        int c4_x = c3_x + c3_w + bc;
        int c4_w = 113;
        int c5_x = c4_x + c4_w + bd;

        lives_x = 28;
        /* Red bar visual oval center is at c2_x + 66 (vanilla: 134+66=200, 800x600: 164+66=230) */
        stage_cx = c2_x + 66;
        score_rx = c3_x + 90;
        zuma_x = c4_x + 19;
        menu_x = c5_x + 22;
    } else {
        /* 480 <= hud_w < 591: Synchronized 1:1 with compact smoothstep s1..s5 top bar */
        int extra = hud_w - 479;
        int ba = extra / 4;
        int bb = extra / 4;
        int bc = extra / 4;
        int bd = extra - ba - bb - bc;
        int s2_x = 126 + ba - 7;
        int s3_x = s2_x + 76 + bb - 7;
        int s4_x = s3_x + 121 + bc - 7;
        int s5_x = s4_x + 76 + bd - 7;

        lives_x  = (hud_w <= 480) ? 26 : 28;
        stage_cx = s2_x + 35;
        score_rx = s3_x + 92;
        zuma_x   = s4_x + 10;
        menu_x   = s5_x + 8;
    }

    int hud_lives_y = 3, hud_lives_spacing = 26, hud_lives_overflow_y = 22, hud_lives_label_y = 20;
    int hud_stage_y = 15, hud_score_y = 17, hud_zuma_y = 2, hud_menu_y = 3;
    if (has_hud_space) {
        if (g_layout.has_menubar_lives_x)  lives_x  = ProjectScreenX(g_layout.hud_menubar_lives_x, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        if (g_layout.has_menubar_stage_cx) stage_cx = ProjectScreenX(g_layout.hud_menubar_stage_cx, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        if (g_layout.has_menubar_score_rx) score_rx = ProjectScreenX(g_layout.hud_menubar_score_rx, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        if (g_layout.has_menubar_zuma_x)   zuma_x   = ProjectScreenX(g_layout.hud_menubar_zuma_x, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        if (g_layout.has_menubar_menu_x)   menu_x   = ProjectScreenX(g_layout.hud_menubar_menu_x, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        if (g_layout.has_lives_y)          hud_lives_y = ProjectLocalY(g_layout.hud_lives_y, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        if (g_layout.has_lives_spacing)    hud_lives_spacing = ProjectLocalX(g_layout.hud_lives_spacing, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        if (g_layout.has_lives_overflow_y) hud_lives_overflow_y = ProjectLocalY(g_layout.hud_lives_overflow_y, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        else if (g_layout.has_lives_y)     hud_lives_overflow_y = 22 + (hud_lives_y - 3) * 2;
        if (g_layout.has_lives_label_y)    hud_lives_label_y = ProjectLocalY(g_layout.hud_lives_label_y, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        else if (g_layout.has_lives_y)     hud_lives_label_y = 20 + (hud_lives_y - 3);
        if (g_layout.has_stage_y)          hud_stage_y = ProjectLocalY(g_layout.hud_stage_y, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        if (g_layout.has_score_y)          hud_score_y = ProjectLocalY(g_layout.hud_score_y, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        if (g_layout.has_zuma_y)           hud_zuma_y = ProjectLocalY(g_layout.hud_zuma_y, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        if (g_layout.has_menu_y)           hud_menu_y = ProjectLocalY(g_layout.hud_menu_y, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H);
        LogF("[ZRES] InGameHUD space %dx%d projected to %dx%d: menu=(%d,%d) zuma=(%d,%d) score=(%d,%d) stage=(%d,%d) lives=(%d,%d sp=%d ov=%d lbl=%d)",
             g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H,
             menu_x, hud_menu_y, zuma_x, hud_zuma_y, score_rx, hud_score_y,
             stage_cx, hud_stage_y, lives_x, hud_lives_y, hud_lives_spacing,
             hud_lives_overflow_y, hud_lives_label_y);
    }

    #define CLAMP_IMM8(v) ((BYTE)((v) < 0 ? 0 : ((v) > 127 ? 127 : (v))))

    void *pInGameMenuBtnX = FindPattern("6A 03 68 1C 02 00 00");
    if (pInGameMenuBtnX) {
        VerifyAndPatchDword((char *)pInGameMenuBtnX + 3, 540, (DWORD)menu_x, "InGameMenuBtnX");
        if (has_hud_space && g_layout.has_menu_y) {
            VerifyAndPatchByte((char *)pInGameMenuBtnX + 1, 0x03, CLAMP_IMM8(hud_menu_y), "InGameMenuBtnY");
        }
    }

    void *pInGameZumaBarX = FindPattern("6A 02 68 99 01 00 00 33 DB");
    if (pInGameZumaBarX) {
        VerifyAndPatchDword((char *)pInGameZumaBarX + 3, 409, (DWORD)zuma_x, "InGameZumaBarDrawX");
        if (has_hud_space && g_layout.has_zuma_y) {
            VerifyAndPatchByte((char *)pInGameZumaBarX + 1, 0x02, CLAMP_IMM8(hud_zuma_y), "InGameZumaBarDrawY");
        }
    }

    if (!is_vc80) {
        void *pInGameZumaBarResizeX = FindPattern("BF C2 01 00 00 2B F8 57 68 9A 01 00 00");
        if (pInGameZumaBarResizeX) {
            VerifyAndPatchDword((char *)pInGameZumaBarResizeX + 9, 410, (DWORD)(zuma_x + 1), "InGameZumaBarResizeX");
        }
    }

    void *pInGameStageTextCX = FindPattern("B9 C8 00 00 00 2B C8 51");
    if (pInGameStageTextCX) {
        VerifyAndPatchDword((char *)pInGameStageTextCX + 1, 200, (DWORD)stage_cx, "InGameStageTextCX");
        if (has_hud_space && g_layout.has_stage_y) {
            unsigned char *ps = (unsigned char *)pInGameStageTextCX;
            for (int back = 4; back <= 24; back++) {
                if (ps[-back] == 0x6A && ps[-back + 1] == 0x0F) {
                    VerifyAndPatchByte(ps - back + 1, 0x0F, CLAMP_IMM8(hud_stage_y), "InGameStageTextY");
                    break;
                }
            }
        }
    }

    void *pInGameScoreTextRX = FindPattern("B9 68 01 00 00 2B C8 51");
    if (pInGameScoreTextRX) {
        VerifyAndPatchDword((char *)pInGameScoreTextRX + 1, 360, (DWORD)score_rx, "InGameScoreTextRX");
        if (has_hud_space && g_layout.has_score_y) {
            unsigned char *ps = (unsigned char *)pInGameScoreTextRX;
            for (int back = 4; back <= 24; back++) {
                if (ps[-back] == 0x6A && ps[-back + 1] == 0x11) {
                    VerifyAndPatchByte(ps - back + 1, 0x11, CLAMP_IMM8(hud_score_y), "InGameScoreTextY");
                    break;
                }
            }
        }
    }

    if (!is_vc80) {
        void *pInGameLivesStartX = FindPattern("C7 45 EC 1C 00 00 00");
        if (pInGameLivesStartX) {
            VerifyAndPatchDword((char *)pInGameLivesStartX + 3, 28, (DWORD)lives_x, "InGameLivesStartX");
            if (has_hud_space) {
                unsigned char *pl = (unsigned char *)pInGameLivesStartX;
                if (g_layout.has_lives_y) {
                    for (int fwd = 8; fwd <= 40; fwd++) {
                        if (pl[fwd] == 0x6A && pl[fwd + 1] == 0x03 && pl[fwd + 2] == 0x50 &&
                            pl[fwd + 3] == 0x51 && pl[fwd + 4] == 0x8B && pl[fwd + 5] == 0xCE &&
                            pl[fwd + 6] == 0xE8) {
                            VerifyAndPatchByte(pl + fwd + 1, 0x03, CLAMP_IMM8(hud_lives_y), "InGameLivesAnkhY");
                            break;
                        }
                    }
                }
                if (g_layout.has_lives_spacing) {
                    for (int fwd = 20; fwd <= 60; fwd++) {
                        if (pl[fwd] == 0x83 && pl[fwd + 1] == 0xC1 && pl[fwd + 2] == 0x1A) {
                            VerifyAndPatchByte(pl + fwd + 2, 0x1A, CLAMP_IMM8(hud_lives_spacing), "InGameLivesSpacing");
                            break;
                        }
                    }
                }
                if (g_layout.has_lives_overflow_y || g_layout.has_lives_y) {
                    for (int fwd = 60; fwd <= 160; fwd++) {
                        if (pl[fwd] == 0x6A && pl[fwd + 1] == 0x16 && pl[fwd + 2] == 0x83 &&
                            pl[fwd + 3] == 0xC1 && pl[fwd + 4] == 0x04 && pl[fwd + 5] == 0x51) {
                            VerifyAndPatchByte(pl + fwd + 1, 0x16, CLAMP_IMM8(hud_lives_overflow_y), "InGameLivesOverflowY");
                            break;
                        }
                    }
                }
                if (g_layout.has_lives_label_y || g_layout.has_lives_y) {
                    static const unsigned char k_lbl_pat[13] = {
                        0x8B, 0x13, 0x6A, 0x14, 0x8D, 0x45, 0xAC, 0x50, 0x8B, 0xCB, 0xFF, 0x52, 0x1C
                    };
                    int found_lbl = 0;
                    for (int back = 30; back <= 200; back++) {
                        if (memcmp(pl - back, k_lbl_pat, sizeof(k_lbl_pat)) == 0) {
                            VerifyAndPatchByte(pl - back + 3, 0x14, CLAMP_IMM8(hud_lives_label_y),
                                               found_lbl == 0 ? "InGameLivesLabelY_LastLife" : "InGameLivesLabelY_Practice");
                            found_lbl++;
                            if (found_lbl >= 2) break;
                        }
                    }
                }
            }
        }

        /* Adventure Mode Level Banner Position Clamp (LEVEL %d-%d) @ 0x4177f8 */
        void *pAdvLevelBanner = FindPattern("81 FA 58 02 00 00 89 75 0C 7E 0A B8 58 02 00 00 2B C1 89 45 0C 8D 04 3B 3D B8 01 00 00 7E 07 BF B8 01 00 00");
        if (pAdvLevelBanner) {
            VerifyAndPatchDword((char *)pAdvLevelBanner + 2,  600, (DWORD)(TARGET_W - g_layout.hud_level_banner_offset_x), "AdvLevelBannerMaxX_1");
            VerifyAndPatchDword((char *)pAdvLevelBanner + 12, 600, (DWORD)(TARGET_W - g_layout.hud_level_banner_offset_x), "AdvLevelBannerMaxX_2");
            VerifyAndPatchDword((char *)pAdvLevelBanner + 25, 440, (DWORD)(TARGET_H - g_layout.hud_level_banner_offset_y), "AdvLevelBannerMaxY_1");
            VerifyAndPatchDword((char *)pAdvLevelBanner + 32, 440, (DWORD)(TARGET_H - g_layout.hud_level_banner_offset_y), "AdvLevelBannerMaxY_2");
        }
    } else {
        void *pInGameLivesStartX = FindPattern("C7 45 90 1C 00 00 00");
        if (pInGameLivesStartX) {
            VerifyAndPatchDword((char *)pInGameLivesStartX + 3, 28, (DWORD)lives_x, "InGameLivesStartX");
            if (has_hud_space) {
                unsigned char *pl = (unsigned char *)pInGameLivesStartX;
                if (g_layout.has_lives_y) {
                    for (int fwd = 8; fwd <= 40; fwd++) {
                        if (pl[fwd] == 0x6A && pl[fwd + 1] == 0x03 && pl[fwd + 2] == 0x50 &&
                            pl[fwd + 3] == 0x51 && pl[fwd + 4] == 0x8B && pl[fwd + 5] == 0xCE &&
                            pl[fwd + 6] == 0xE8) {
                            VerifyAndPatchByte(pl + fwd + 1, 0x03, CLAMP_IMM8(hud_lives_y), "InGameLivesAnkhY");
                            break;
                        }
                    }
                }
                if (g_layout.has_lives_spacing) {
                    for (int fwd = 20; fwd <= 60; fwd++) {
                        if (pl[fwd] == 0x83 && pl[fwd + 1] == 0x45 && pl[fwd + 2] == 0x90 && pl[fwd + 3] == 0x1A) {
                            VerifyAndPatchByte(pl + fwd + 3, 0x1A, CLAMP_IMM8(hud_lives_spacing), "InGameLivesSpacing");
                            break;
                        }
                    }
                }
                if (g_layout.has_lives_overflow_y || g_layout.has_lives_y) {
                    for (int fwd = 60; fwd <= 160; fwd++) {
                        if (pl[fwd] == 0x6A && pl[fwd + 1] == 0x16 && pl[fwd + 2] == 0x83 &&
                            pl[fwd + 3] == 0xC1 && pl[fwd + 4] == 0x04 && pl[fwd + 5] == 0x51) {
                            VerifyAndPatchByte(pl + fwd + 1, 0x16, CLAMP_IMM8(hud_lives_overflow_y), "InGameLivesOverflowY");
                            break;
                        }
                    }
                }
                if (g_layout.has_lives_label_y || g_layout.has_lives_y) {
                    static const unsigned char k_lbl_pat_vc80[15] = {
                        0x8B, 0x13, 0x8B, 0x52, 0x1C, 0x6A, 0x14, 0x8D, 0x45, 0xD4, 0x50, 0x8B, 0xCB, 0xFF, 0xD2
                    };
                    int found_lbl = 0;
                    for (int back = 30; back <= 200; back++) {
                        if (memcmp(pl - back, k_lbl_pat_vc80, sizeof(k_lbl_pat_vc80)) == 0) {
                            VerifyAndPatchByte(pl - back + 6, 0x14, CLAMP_IMM8(hud_lives_label_y),
                                               found_lbl == 0 ? "InGameLivesLabelY_LastLife" : "InGameLivesLabelY_Practice");
                            found_lbl++;
                            if (found_lbl >= 2) break;
                        }
                    }
                }
            }
        }

        void *pAdvLevelBanner = FindPattern("3D 58 02 00 00 7E 0A B8 58 02 00 00 2B C1 89 45 0C 8D 0C 1E 81 F9 B8 01 00 00 7E 07 BB B8 01 00 00");
        if (pAdvLevelBanner) {
            VerifyAndPatchDword((char *)pAdvLevelBanner + 1,  600, (DWORD)(TARGET_W - g_layout.hud_level_banner_offset_x), "AdvLevelBannerMaxX_1");
            VerifyAndPatchDword((char *)pAdvLevelBanner + 8,  600, (DWORD)(TARGET_W - g_layout.hud_level_banner_offset_x), "AdvLevelBannerMaxX_2");
            VerifyAndPatchDword((char *)pAdvLevelBanner + 22, 440, (DWORD)(TARGET_H - g_layout.hud_level_banner_offset_y), "AdvLevelBannerMaxY_1");
            VerifyAndPatchDword((char *)pAdvLevelBanner + 29, 440, (DWORD)(TARGET_H - g_layout.hud_level_banner_offset_y), "AdvLevelBannerMaxY_2");
        }
    }
    #undef CLAMP_IMM8

    /* 9u. In-Game Lives Banner ("%d LIVES LEFT", "LAST LIFE!", "GAME OVER") Centering */
    void *pLivesBanner = FindPattern(is_vc80
        ? "68 F0 00 00 00 8D 4D D4 51 8B CF FF D2 99 2B C2 D1 F8 B9 40 01 00 00 2B C8 51"
        : "68 F0 00 00 00 8D 4D B0 51 8B CF FF 50 1C 99 2B C2 D1 F8 BA 40 01 00 00 2B D0 52");
    if (pLivesBanner) {
        DWORD target_lives_y = (has_hud_space && g_layout.has_lives_banner_center_y)
            ? (DWORD)ProjectScreenY(g_layout.hud_lives_banner_center_y, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H)
            : (DWORD)(TARGET_H / 2);
        DWORD target_lives_x = (has_hud_space && g_layout.has_lives_banner_center_x)
            ? (DWORD)ProjectScreenX(g_layout.hud_lives_banner_center_x, g_layout.hud_space_w, g_layout.hud_space_h, TARGET_W, TARGET_H)
            : (DWORD)(TARGET_W / 2);
        VerifyAndPatchDword((char *)pLivesBanner + 1,  240, target_lives_y, "LivesBannerCenterY");
        VerifyAndPatchDword((char *)pLivesBanner + (is_vc80 ? 19 : 20), 320, target_lives_x, "LivesBannerCenterX");
    }

    /* 9v. Cached Thumbnail Generation Aspect-Fill Blit Hook */
    if (!is_vc80) {
        void *pCachedThumbScale = FindPattern("8D 85 00 FF FF FF 50 8D 8D A8 FE FF FF 89 5D 98 89 5D 9C 89 5D 88 89 5D 8C E8");
        if (pCachedThumbScale) {
            VerifyAndPatchCall((char *)pCachedThumbScale + 25, (void *)g_pfnDrawImageStretch, (void *)hk_cached_thumbnail_scale, "CachedThumbnailScale");
        }
    } else {
        void *pCachedThumbScale = FindPattern("89 9D B8 FE FF FF 89 9D BC FE FF FF 89 9D A8 FE FF FF 89 9D AC FE FF FF E8");
        if (pCachedThumbScale) {
            VerifyAndPatchCall((char *)pCachedThumbScale + 24, (void *)g_pfnDrawImageStretch, (void *)hk_cached_thumbnail_scale, "CachedThumbnailScale");
        }
    }

    /* 9w. Force HoleMgr::DrawHole to always use rotated drawing (supporting curve tangent & skullrot in software/thumbnails) */
    void *pHoleRotCheck = FindPattern("84 C0 8B 7D 08 75 37 8B 46 10");
    if (pHoleRotCheck) {
        VerifyAndPatchByte((char *)pHoleRotCheck + 5, 0x75, 0xEB, "HoleMgr_ForceRotatedDraw");
    }

    if (!is_vc80) {
        /* 9w2. Hook LevelMgr::GetLevelThumbnail for 3-tier lookup priority:
         * perm_thumbnails/ -> zupather_thumbnails/ -> cached_thumbnails/ (then original fallback) */
        unsigned char *pThumbOrd = (unsigned char *)FindPattern("56 8D 45 D8 68 ?? ?? ?? ?? 50 E8");
        if (pThumbOrd &&
            pThumbOrd[0x0A] == 0xE8 && pThumbOrd[0x12] == 0x8B && pThumbOrd[0x13] == 0x0D &&
            pThumbOrd[0x20] == 0xE8 && pThumbOrd[0x38] == 0xE8 &&
            pThumbOrd[0x58] == 0x56 && pThumbOrd[0x59] == 0x8D && pThumbOrd[0x5A] == 0x55 &&
            pThumbOrd[0x5B] == 0xBC && pThumbOrd[0x5C] == 0x68 && pThumbOrd[0x61] == 0x52 && pThumbOrd[0x62] == 0xE8) {
            DWORD va_first = *(DWORD *)(pThumbOrd + 5);
            DWORD va_second = *(DWORD *)(pThumbOrd + 0x58 + 5);
            unsigned char *pThumbFn = pThumbOrd - 0x20;
            if (!IsBadReadPtr((const void *)(uintptr_t)va_first, 26) &&
                !IsBadReadPtr((const void *)(uintptr_t)va_second, 24) &&
                strncmp((const char *)(uintptr_t)va_first, "levels/cached_thumbnails/", 25) == 0 &&
                strncmp((const char *)(uintptr_t)va_second, "levels/perm_thumbnails/", 23) == 0 &&
                pThumbFn[0] == 0x55 && pThumbFn[1] == 0x8B && pThumbFn[2] == 0xEC) {
                s_pfnThumbStrConcat = (fThumbStrConcat)(pThumbOrd + 0x0F + *(int *)(pThumbOrd + 0x0B));
                s_ppThumbApp        = *(void ***)(pThumbOrd + 0x14);
                s_pfnThumbGetImage  = (fThumbGetImage)(pThumbOrd + 0x25 + *(int *)(pThumbOrd + 0x21));
                s_pfnThumbZumaFree  = (fThumbZumaFree)(pThumbOrd + 0x3D + *(int *)(pThumbOrd + 0x39));

                DWORD old_prot;
                if (VirtualProtect(pThumbFn, 5, PAGE_EXECUTE_READWRITE, &old_prot)) {
                    pThumbFn[0] = 0xE9;
                    *(int *)(pThumbFn + 1) = (int)((uintptr_t)hk_GetLevelThumbnail - ((uintptr_t)pThumbFn + 5));
                    VirtualProtect(pThumbFn, 5, old_prot, &old_prot);
                    FlushInstructionCache(GetCurrentProcess(), pThumbFn, 5);
                    LogF("[ZRES] Hooked LevelMgr::GetLevelThumbnail (%p -> %p): perm_thumbnails/ -> zupather_thumbnails/ -> cached_thumbnails/",
                         pThumbFn, hk_GetLevelThumbnail);
                }
            }
        }
    } else {
        /* 9w2 (VC80). Hook LevelMgr::GetLevelThumbnail for 3-tier lookup priority */
        unsigned char *pThumbOrd = (unsigned char *)FindPattern(
            "68 ?? ?? ?? ?? 50 8D 4D BC 51 C7 45 FC 00 00 00 00 E8 ?? ?? ?? ?? 8B 7D 08 57 50 8D 55 D8 52 C6 45 FC 01 E8");
        if (pThumbOrd &&
            pThumbOrd[0xB9] == 0xE8 && pThumbOrd[0x2B] == 0x8B && pThumbOrd[0x2C] == 0x0D &&
            pThumbOrd[0x52] == 0xE8 && pThumbOrd[0xFD] == 0x68) {
            DWORD va_first  = *(DWORD *)(pThumbOrd + 1);
            DWORD va_second = *(DWORD *)(pThumbOrd + 0xFE);
            unsigned char *pThumbFn = pThumbOrd - 0x31;
            if (!IsBadReadPtr((const void *)(uintptr_t)va_first, 26) &&
                !IsBadReadPtr((const void *)(uintptr_t)va_second, 24) &&
                strncmp((const char *)(uintptr_t)va_first, "levels/cached_thumbnails/", 25) == 0 &&
                strncmp((const char *)(uintptr_t)va_second, "levels/perm_thumbnails/", 23) == 0 &&
                pThumbFn[0] == 0x55 && pThumbFn[1] == 0x8B && pThumbFn[2] == 0xEC &&
                pThumbFn[3] == 0x6A && pThumbFn[4] == 0xFF) {
                s_pfnThumbStrConcat = (fThumbStrConcat)(pThumbOrd + 0xBE + *(int *)(pThumbOrd + 0xBA));
                s_ppThumbApp        = *(void ***)(pThumbOrd + 0x2D);
                s_pfnThumbGetImage  = (fThumbGetImage)zhu_get_sexy_get_image(LogF);
                s_pfnThumbZumaFree  = (fThumbZumaFree)(pThumbOrd + 0x57 + *(int *)(pThumbOrd + 0x53));

                DWORD old_prot;
                if (VirtualProtect(pThumbFn, 5, PAGE_EXECUTE_READWRITE, &old_prot)) {
                    pThumbFn[0] = 0xE9;
                    *(int *)(pThumbFn + 1) = (int)((uintptr_t)hk_GetLevelThumbnail - ((uintptr_t)pThumbFn + 5));
                    VirtualProtect(pThumbFn, 5, old_prot, &old_prot);
                    FlushInstructionCache(GetCurrentProcess(), pThumbFn, 5);
                    LogF("[ZRES] Hooked LevelMgr::GetLevelThumbnail (VC80) (%p -> %p): perm_thumbnails/ -> zupather_thumbnails/ -> cached_thumbnails/",
                         pThumbFn, hk_GetLevelThumbnail);
                }
            }
        }
    }

    if (!is_vc80) {
        /* 9x. DDImage::ReInit System Memory & Safety Patch */
        void *pCaps = FindPattern("1B C0 25 00 38 00 00 83 C7 14 05 00 08 00 00");
        if (pCaps) {
            char *pTarget = (char *)pCaps + 2;
            DWORD old;
            if (VirtualProtect(pTarget, 5, PAGE_EXECUTE_READWRITE, &old)) {
                pTarget[0] = (char)0x31;
                pTarget[1] = (char)0xC0;
                pTarget[2] = (char)0x90;
                pTarget[3] = (char)0x90;
                pTarget[4] = (char)0x90;
                VirtualProtect(pTarget, 5, old, &old);
                FlushInstructionCache(GetCurrentProcess(), pTarget, 5);
                LogF("[ZRES] Successfully forced DDSCAPS_SYSTEMMEMORY in DDImage::ReInit at %p", pTarget);
            }
        }
    } else {
        void *pCaps = FindPattern("1B C9 81 E1 00 38 00 00 83 C3 3C 81 C1 00 08 00 00");
        if (pCaps) {
            char *pTarget = (char *)pCaps + 2;
            DWORD old;
            if (VirtualProtect(pTarget, 6, PAGE_EXECUTE_READWRITE, &old)) {
                pTarget[0] = (char)0x31; /* xor ecx, ecx */
                pTarget[1] = (char)0xC9;
                pTarget[2] = (char)0x90;
                pTarget[3] = (char)0x90;
                pTarget[4] = (char)0x90;
                pTarget[5] = (char)0x90;
                VirtualProtect(pTarget, 6, old, &old);
                FlushInstructionCache(GetCurrentProcess(), pTarget, 6);
                LogF("[ZRES] Successfully forced DDSCAPS_SYSTEMMEMORY in DDImage::ReInit (VC80) at %p", pTarget);
            }
        }
    }

    if (!is_vc80) {
        /* 9y. In-Game Frog Shooter Components Layout & Offsets */
        if (g_layout.has_frog_shooter) {
        void *fnGunDraw = FindPattern("55 8B EC 83 EC 18 53 56 57 6A 00 8B F1");
        if (fnGunDraw) {
            /* Body Bottom: rotCenterY (+0x1D), rotCenterX (+0x1F), offsetY (+0x2B), offsetX (+0x32) */
            if (g_layout.frog_body_bottom_rot_y != 54 && g_layout.frog_body_bottom_rot_y != ZRH_COORD_AUTO)
                VerifyAndPatchByte((char *)fnGunDraw + 0x1D, 0x36, (BYTE)g_layout.frog_body_bottom_rot_y, "FrogBodyBottomRotY");
            if (g_layout.frog_body_bottom_rot_x != 54 && g_layout.frog_body_bottom_rot_x != ZRH_COORD_AUTO)
                VerifyAndPatchByte((char *)fnGunDraw + 0x1F, 0x36, (BYTE)g_layout.frog_body_bottom_rot_x, "FrogBodyBottomRotX");
            if (g_layout.frog_body_bottom_offset_y != -54 && g_layout.frog_body_bottom_offset_y != ZRH_COORD_AUTO)
                VerifyAndPatchByte((char *)fnGunDraw + 0x2B, 0x36, (BYTE)(-g_layout.frog_body_bottom_offset_y), "FrogBodyBottomOffsetY");
            if (g_layout.frog_body_bottom_offset_x != -54 && g_layout.frog_body_bottom_offset_x != ZRH_COORD_AUTO)
                VerifyAndPatchByte((char *)fnGunDraw + 0x32, 0x36, (BYTE)(-g_layout.frog_body_bottom_offset_x), "FrogBodyBottomOffsetX");

            /* Tongue: offsetY (+0x8E), restLen (+0x9F), rotCenterY base (+0xAF), rotCenterX (+0xB7), offsetX (+0xC3) */
            if (g_layout.frog_tongue_offset_y != ZRH_COORD_AUTO && g_layout.frog_body_bottom_offset_y != ZRH_COORD_AUTO) {
                int eax_val = g_layout.frog_tongue_offset_y - g_layout.frog_body_bottom_offset_y;
                if (eax_val != 51)
                    VerifyAndPatchDword((char *)fnGunDraw + 0x8E, 0x33, (DWORD)eax_val, "FrogTongueOffsetY");
                if (g_layout.frog_tongue_rot_y != ZRH_COORD_AUTO) {
                    int edx_val = g_layout.frog_tongue_rot_y + eax_val;
                    if (edx_val != 54)
                        VerifyAndPatchDword((char *)fnGunDraw + 0xAF, 0x36, (DWORD)edx_val, "FrogTongueRotY");
                }
            }
            if (g_layout.frog_tongue_rest_len != 37 && g_layout.frog_tongue_rest_len != ZRH_COORD_AUTO)
                VerifyAndPatchDword((char *)fnGunDraw + 0x9F, 0x25, (DWORD)g_layout.frog_tongue_rest_len, "FrogTongueRestLen");
            if (g_layout.frog_tongue_rot_x != 16 && g_layout.frog_tongue_rot_x != ZRH_COORD_AUTO)
                VerifyAndPatchByte((char *)fnGunDraw + 0xB7, 0x10, (BYTE)g_layout.frog_tongue_rot_x, "FrogTongueRotX");
            if (g_layout.frog_tongue_offset_x != -16 && g_layout.frog_tongue_offset_x != ZRH_COORD_AUTO && g_layout.frog_body_bottom_offset_x != ZRH_COORD_AUTO) {
                BYTE disp_x = (BYTE)(g_layout.frog_tongue_offset_x - g_layout.frog_body_bottom_offset_x);
                VerifyAndPatchByte((char *)fnGunDraw + 0xC3, 0x26, disp_x, "FrogTongueOffsetX");
            }

            /* Next Ball: rotCenterY (+0x129), rotCenterX (+0x12B), offsetY (+0x134), offsetX (+0x13E) */
            if (g_layout.frog_next_ball_rot_y != 32 && g_layout.frog_next_ball_rot_y != ZRH_COORD_AUTO)
                VerifyAndPatchByte((char *)fnGunDraw + 0x129, 0x20, (BYTE)g_layout.frog_next_ball_rot_y, "FrogNextBallRotY");
            if (g_layout.frog_next_ball_rot_x != 7 && g_layout.frog_next_ball_rot_x != ZRH_COORD_AUTO)
                VerifyAndPatchByte((char *)fnGunDraw + 0x12B, 0x07, (BYTE)g_layout.frog_next_ball_rot_x, "FrogNextBallRotX");
            if (g_layout.frog_next_ball_offset_y != -32 && g_layout.frog_next_ball_offset_y != ZRH_COORD_AUTO && g_layout.frog_body_bottom_offset_y != ZRH_COORD_AUTO) {
                BYTE disp_y = (BYTE)(g_layout.frog_next_ball_offset_y - g_layout.frog_body_bottom_offset_y);
                VerifyAndPatchByte((char *)fnGunDraw + 0x134, 0x16, disp_y, "FrogNextBallOffsetY");
            }
            if (g_layout.frog_next_ball_offset_x != -7 && g_layout.frog_next_ball_offset_x != ZRH_COORD_AUTO && g_layout.frog_body_bottom_offset_x != ZRH_COORD_AUTO) {
                BYTE disp_x = (BYTE)(g_layout.frog_next_ball_offset_x - g_layout.frog_body_bottom_offset_x);
                VerifyAndPatchByte((char *)fnGunDraw + 0x13E, 0x2F, disp_x, "FrogNextBallOffsetX");
            }

            /* Top Head: rotCenterY (+0x16B), rotCenterX (+0x16D), offsetY (+0x176), offsetX (+0x17A) */
            if (g_layout.frog_body_top_rot_y != 42 && g_layout.frog_body_top_rot_y != ZRH_COORD_AUTO)
                VerifyAndPatchByte((char *)fnGunDraw + 0x16B, 0x2A, (BYTE)g_layout.frog_body_top_rot_y, "FrogBodyTopRotY");
            if (g_layout.frog_body_top_rot_x != 23 && g_layout.frog_body_top_rot_x != ZRH_COORD_AUTO)
                VerifyAndPatchByte((char *)fnGunDraw + 0x16D, 0x17, (BYTE)g_layout.frog_body_top_rot_x, "FrogBodyTopRotX");
            if (g_layout.frog_body_top_offset_y != -42 && g_layout.frog_body_top_offset_y != ZRH_COORD_AUTO && g_layout.frog_body_bottom_offset_y != ZRH_COORD_AUTO) {
                BYTE disp_y = (BYTE)(g_layout.frog_body_top_offset_y - g_layout.frog_body_bottom_offset_y);
                VerifyAndPatchByte((char *)fnGunDraw + 0x176, 0x0C, disp_y, "FrogBodyTopOffsetY");
            }
            if (g_layout.frog_body_top_offset_x != -23 && g_layout.frog_body_top_offset_x != ZRH_COORD_AUTO && g_layout.frog_body_bottom_offset_x != ZRH_COORD_AUTO) {
                BYTE disp_x = (BYTE)(g_layout.frog_body_top_offset_x - g_layout.frog_body_bottom_offset_x);
                VerifyAndPatchByte((char *)fnGunDraw + 0x17A, 0x1F, disp_x, "FrogBodyTopOffsetX");
            }

            /* Eyes Blink: rotCenterY (+0x1EB), rotCenterX (+0x1ED), offsetY (+0x1F3), offsetX (+0x1FD) */
            if (g_layout.frog_eyes_rot_y != 12 && g_layout.frog_eyes_rot_y != ZRH_COORD_AUTO)
                VerifyAndPatchByte((char *)fnGunDraw + 0x1EB, 0x0C, (BYTE)g_layout.frog_eyes_rot_y, "FrogEyesRotY");
            if (g_layout.frog_eyes_rot_x != 29 && g_layout.frog_eyes_rot_x != ZRH_COORD_AUTO)
                VerifyAndPatchByte((char *)fnGunDraw + 0x1ED, 0x1D, (BYTE)g_layout.frog_eyes_rot_x, "FrogEyesRotX");
            if (g_layout.frog_eyes_offset_y != -12 && g_layout.frog_eyes_offset_y != ZRH_COORD_AUTO && g_layout.frog_body_bottom_offset_y != ZRH_COORD_AUTO) {
                BYTE add_y = (BYTE)(g_layout.frog_eyes_offset_y - g_layout.frog_body_bottom_offset_y);
                VerifyAndPatchByte((char *)fnGunDraw + 0x1F3, 0x2A, add_y, "FrogEyesOffsetY");
            }
            if (g_layout.frog_eyes_offset_x != -29 && g_layout.frog_eyes_offset_x != ZRH_COORD_AUTO && g_layout.frog_body_bottom_offset_x != ZRH_COORD_AUTO) {
                BYTE add_x = (BYTE)(g_layout.frog_eyes_offset_x - g_layout.frog_body_bottom_offset_x);
                VerifyAndPatchByte((char *)fnGunDraw + 0x1FD, 0x19, add_x, "FrogEyesOffsetX");
            }
            LogF("[ZRES] Hooked / Verified Gun::Draw frog offsets.");
        }

        void *fnGunUpdateBall = FindPattern("55 8B EC 83 EC 10 56 8B F1 8B 56 2C 85 D2");
        if (fnGunUpdateBall) {
            if (g_layout.frog_mouth_ball_offset_x == 0) {
                VerifyAndPatchByte((char *)fnGunUpdateBall + 0x31, 0x40, 0x90, "FrogMouthBallOffsetX_0");
            } else if (g_layout.frog_mouth_ball_offset_x == -1) {
                VerifyAndPatchByte((char *)fnGunUpdateBall + 0x31, 0x40, 0x48, "FrogMouthBallOffsetX_-1");
            } else if (g_layout.frog_mouth_ball_offset_x != 1 && g_layout.frog_mouth_ball_offset_x != ZRH_COORD_AUTO) {
                LogF("[ZRES][WARN] MouthBall offsetX=%d cannot fit single-byte op at +0x31 (supported: -1, 0, 1).",
                     g_layout.frog_mouth_ball_offset_x);
            }
            if (g_layout.frog_mouth_ball_offset_y != 25 && g_layout.frog_mouth_ball_offset_y != ZRH_COORD_AUTO) {
                VerifyAndPatchByte((char *)fnGunUpdateBall + 0x22, 0x19, (BYTE)g_layout.frog_mouth_ball_offset_y, "FrogMouthBallOffsetY");
            }
            LogF("[ZRES] Hooked / Verified Gun::UpdateBallPos mouth ball offsets.");
        }
        }
    }

    LogF("[ZRES] Applied all UI layout patches dynamically for %dx%d (scale=%.2f)", TARGET_W, TARGET_H, scale);
    HookZTKIAT();
}



/* Exports */
__declspec(dllexport) int __cdecl ZRH_IsActive(void) { return 1; }
__declspec(dllexport) int __cdecl ZRH_AdvTemplesX(int v) { return AdvTemplesX(v); }
__declspec(dllexport) int __cdecl ZRH_AdvTemplesY(int v) { return AdvTemplesY(v); }
__declspec(dllexport) int __cdecl ZRH_AdvDoorsX(int v)   { return AdvDoorsX(v); }
__declspec(dllexport) int __cdecl ZRH_AdvDoorsY(int v)   { return AdvDoorsY(v); }
__declspec(dllexport) int __cdecl ZRH_AdvLabelsX(int v)  { return AdvLabelsX(v); }
__declspec(dllexport) int __cdecl ZRH_AdvLabelsY(int v)  { return AdvLabelsY(v); }
__declspec(dllexport) int __cdecl ZRC_IsActive(void) { return 1; }
__declspec(dllexport) int __cdecl ZCR_IsActive(void) { return 1; }

__declspec(dllexport) void __cdecl ZRH_ScreenToGameCoords(int sx, int sy, int *gx, int *gy)
{
    int ox = ZRES_Api.off[0];
    int oy = ZRES_Api.off[1];
    if (gx) *gx = sx - ox;
    if (gy) *gy = sy - oy;
}

__declspec(dllexport) void __cdecl ZRH_GameToScreenCoords(int gx, int gy, int *sx, int *sy)
{
    int ox = ZRES_Api.off[0];
    int oy = ZRES_Api.off[1];
    if (sx) *sx = gx + ox;
    if (sy) *sy = gy + oy;
}

__declspec(dllexport) void __cdecl ZRH_DrawOutscreenBorders(void *g, int W, int H, int clip_xo, int clip_yo, int vis_w, int vis_h)
{
    if (!g || W <= 0 || H <= 0) return;
    int saved_clip[4];
    int *clip = zrh_gfx_clip(g);
    memcpy(saved_clip, clip, sizeof(saved_clip));
    int saved_tx = zrh_gfx_get_trans_x(g);
    int saved_ty = zrh_gfx_get_trans_y(g);
    zrh_gfx_set_trans(g, 0, 0);
    clip[0] = 0; clip[1] = 0; clip[2] = W; clip[3] = H;
    int *col = zrh_gfx_color(g);
    col[0] = 0; col[1] = 0; col[2] = 0; col[3] = 255;
    if (clip_xo > 0) FillBlack((unsigned char *)g, 0, 0, clip_xo, H);
    if (W > clip_xo + vis_w) FillBlack((unsigned char *)g, clip_xo + vis_w, 0, W - (clip_xo + vis_w), H);
    if (clip_yo > 0) FillBlack((unsigned char *)g, clip_xo, 0, vis_w, clip_yo);
    if (H > clip_yo + vis_h) FillBlack((unsigned char *)g, clip_xo, clip_yo + vis_h, vis_w, H - (clip_yo + vis_h));
    if (clip_xo > 0 || clip_yo > 0) {
        DrawOutscreenBorders(g, W, H, clip_xo, clip_yo, vis_w, vis_h);
    }
    zrh_gfx_set_trans(g, saved_tx, saved_ty);
    memcpy(clip, saved_clip, sizeof(saved_clip));
}

__declspec(dllexport) int __cdecl ZRH_IsFullscreen(void)
{
    HMODULE hDisp = GetModuleHandleA("zumadisplay.dll");
    typedef int (__cdecl *fn_ISFS)(void);
    fn_ISFS pfn = hDisp ? (fn_ISFS)GetProcAddress(hDisp, "ZDISP_IsFullscreen") : NULL;
    return pfn ? pfn() : 0;
}

__declspec(dllexport) void __cdecl ZRH_GetDimensions(int *w, int *h)
{
    if (w) *w = (g_W > 0) ? g_W : TARGET_W;
    if (h) *h = (g_H > 0) ? g_H : TARGET_H;
}

__declspec(dllexport) void __cdecl ZRH_ApplyPatches(void)
{
    InitResolutionState();
    ApplyUIPatches();
}

__declspec(dllexport) void __cdecl ZRH_PreloadAssets(void *app)
{
    InitOutscreenImagesForApp(app);
}

/* ========================================================
   File Redirection Hook: images/ -> imagescustomres/
   ======================================================== */
typedef HANDLE (WINAPI *fCreateFileA)(
    LPCSTR lpFileName,
    DWORD dwDesiredAccess,
    DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes,
    DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes,
    HANDLE hTemplateFile
);
static fCreateFileA g_real_CreateFileA = NULL;
static DWORD g_tls_bypass_redirect = TLS_OUT_OF_INDEXES;

__declspec(dllexport) void __cdecl ZRH_PushBypassImagesRedirect(void)
{
    if (g_tls_bypass_redirect == TLS_OUT_OF_INDEXES) {
        DWORD slot = TlsAlloc();
        if (slot != TLS_OUT_OF_INDEXES) {
            if (InterlockedCompareExchange((volatile LONG *)&g_tls_bypass_redirect, (LONG)slot, (LONG)TLS_OUT_OF_INDEXES) != (LONG)TLS_OUT_OF_INDEXES) {
                TlsFree(slot);
            }
        }
    }
    if (g_tls_bypass_redirect != TLS_OUT_OF_INDEXES) {
        uintptr_t depth = (uintptr_t)TlsGetValue(g_tls_bypass_redirect);
        TlsSetValue(g_tls_bypass_redirect, (LPVOID)(depth + 1u));
    }
}

__declspec(dllexport) void __cdecl ZRH_PopBypassImagesRedirect(void)
{
    if (g_tls_bypass_redirect != TLS_OUT_OF_INDEXES) {
        uintptr_t depth = (uintptr_t)TlsGetValue(g_tls_bypass_redirect);
        if (depth > 0u) {
            TlsSetValue(g_tls_bypass_redirect, (LPVOID)(depth - 1u));
        }
    }
}

static int IsKeyAsset(const char *name) {
    if (!name) return 0;
    return (strstr(name, "loadingscreen") != NULL ||
            strstr(name, "mmscreen") != NULL ||
            strstr(name, "gauntscreen") != NULL ||
            strstr(name, "advback") != NULL ||
            strstr(name, "advtemple") != NULL ||
            strstr(name, "advmiddle") != NULL ||
            strstr(name, "outscreen") != NULL);
}

static int zrh_is_img_ext_ci(const char *name) {
    if (!name) return 0;
    const char *dot = strrchr(name, '.');
    if (!dot) return 0;
    return (_stricmp(dot, ".webp") == 0 || _stricmp(dot, ".png") == 0 ||
            _stricmp(dot, ".jpg") == 0  || _stricmp(dot, ".jpeg") == 0 ||
            _stricmp(dot, ".gif") == 0);
}

static int zrh_file_has_native_alpha(const char *path) {
    if (!path || !*path || !g_real_CreateFileA) return 0;
    const char *dot = strrchr(path, '.');
    if (!dot) return 0;
    int is_png  = (_stricmp(dot, ".png") == 0);
    int is_webp = (_stricmp(dot, ".webp") == 0);
    if (!is_png && !is_webp) return 0;

    HANDLE hf = g_real_CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return 0;

    int has_alpha = 0;
    unsigned char buf[40];
    DWORD got = 0;
    if (is_png) {
        static const unsigned char png_sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
        if (ReadFile(hf, buf, 33, &got, NULL) && got == 33 &&
            memcmp(buf, png_sig, 8) == 0 && memcmp(buf + 12, "IHDR", 4) == 0) {
            unsigned char ctype = buf[25];
            if (ctype == 4 || ctype == 6) {
                has_alpha = 1;
            } else if (ctype == 0 || ctype == 2 || ctype == 3) {
                for (int i = 0; i < 64; i++) {
                    unsigned char ch[8];
                    if (!ReadFile(hf, ch, 8, &got, NULL) || got < 8) break;
                    DWORD clen = ((DWORD)ch[0] << 24) | ((DWORD)ch[1] << 16) |
                                 ((DWORD)ch[2] << 8)  | (DWORD)ch[3];
                    if (memcmp(ch + 4, "tRNS", 4) == 0) { has_alpha = 1; break; }
                    if (memcmp(ch + 4, "IDAT", 4) == 0 || memcmp(ch + 4, "IEND", 4) == 0) break;
                    if (clen > 64 * 1024 * 1024 ||
                        SetFilePointer(hf, (LONG)(clen + 4), NULL, FILE_CURRENT) == INVALID_SET_FILE_POINTER) break;
                }
            }
        }
    } else if (is_webp) {
        if (ReadFile(hf, buf, 30, &got, NULL) && got >= 25 &&
            memcmp(buf, "RIFF", 4) == 0 && memcmp(buf + 8, "WEBP", 4) == 0) {
            if (memcmp(buf + 12, "VP8X", 4) == 0) {
                has_alpha = ((buf[20] & 0x10) != 0);
            } else if (memcmp(buf + 12, "VP8L", 4) == 0 && buf[20] == 0x2F) {
                DWORD bits = (DWORD)buf[21] | ((DWORD)buf[22] << 8) |
                             ((DWORD)buf[23] << 16) | ((DWORD)buf[24] << 24);
                has_alpha = ((bits >> 28) & 1) != 0;
            }
        }
    }

    CloseHandle(hf);
    return has_alpha;
}

static int zrh_has_customres_sibling_ext(const char *rel_name, const char *prefix, int prefix_len) {
    if (!rel_name || !*rel_name || !zrh_is_img_ext_ci(rel_name)) return 0;

    const char *sl1 = strrchr(rel_name, '\\');
    const char *sl2 = strrchr(rel_name, '/');
    const char *sl = (sl1 && sl2) ? (sl1 > sl2 ? sl1 : sl2) : (sl1 ? sl1 : sl2);
    const char *dot = strrchr(rel_name, '.');
    if (!dot || dot == rel_name || (sl && dot <= sl + 1)) return 0;

    size_t stem_len = (size_t)(dot - rel_name);
    if (stem_len >= MAX_PATH) stem_len = MAX_PATH - 1;
    char stem[MAX_PATH];
    memcpy(stem, rel_name, stem_len);
    stem[stem_len] = '\0';

    static const char *const k_exts[] = { ".png", ".jpg", ".jpeg", ".gif", ".bmp", ".tga", ".jp2" };
    int has_webp_loader = (GetModuleHandleA("zumawebploader.dll") != NULL);
    char cand[MAX_PATH];

    for (size_t e = 0; e < sizeof(k_exts) / sizeof(k_exts[0]); e++) {
        if (prefix && prefix_len > 0) {
            snprintf(cand, sizeof(cand), "%.*s\\imagescustomres\\%s%s", prefix_len, prefix, stem, k_exts[e]);
        } else {
            snprintf(cand, sizeof(cand), "imagescustomres\\%s%s", stem, k_exts[e]);
        }
        DWORD attr = GetFileAttributesA(cand);
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            return 1;
        }
    }
    if (has_webp_loader) {
        if (prefix && prefix_len > 0) {
            snprintf(cand, sizeof(cand), "%.*s\\imagescustomres\\%s.webp", prefix_len, prefix, stem);
        } else {
            snprintf(cand, sizeof(cand), "imagescustomres\\%s.webp", stem);
        }
        DWORD attr = GetFileAttributesA(cand);
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            return 1;
        }
    }
    return 0;
}

static int zrh_should_suppress_legacy_mask(const char *rel_name, const char *prefix, int prefix_len) {
    if (!rel_name || !*rel_name) return 0;
    if (strchr(rel_name, '\\') || strchr(rel_name, '/')) return 0;
    if (!zrh_is_img_ext_ci(rel_name)) return 0;

    const char *dot = strrchr(rel_name, '.');
    if (!dot || dot == rel_name) return 0;

    char base_stem[128] = {0};
    if (rel_name[0] == '_' && (size_t)(dot - (rel_name + 1)) > 0) {
        size_t len = (size_t)(dot - (rel_name + 1));
        if (len >= sizeof(base_stem)) len = sizeof(base_stem) - 1;
        memcpy(base_stem, rel_name + 1, len);
        base_stem[len] = '\0';
    } else if (dot > rel_name + 1 && dot[-1] == '_') {
        size_t len = (size_t)((dot - 1) - rel_name);
        if (len >= sizeof(base_stem)) len = sizeof(base_stem) - 1;
        memcpy(base_stem, rel_name, len);
        base_stem[len] = '\0';
    } else {
        return 0;
    }

    static const char *const k_dirs[2] = { "imagescustomres", "images" };
    static const char *const k_exts[2] = { ".webp", ".png" };
    int has_webp_loader = (GetModuleHandleA("zumawebploader.dll") != NULL);
    char cand[MAX_PATH];
    for (int d = 0; d < 2; d++) {
        for (int e = 0; e < 2; e++) {
            if (prefix && prefix_len > 0) {
                snprintf(cand, sizeof(cand), "%.*s\\%s\\%s%s", prefix_len, prefix, k_dirs[d], base_stem, k_exts[e]);
            } else {
                snprintf(cand, sizeof(cand), "%s\\%s%s", k_dirs[d], base_stem, k_exts[e]);
            }
            DWORD attr = GetFileAttributesA(cand);
            if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                /* Opaque HD WebP overrides in imagescustomres/ (e.g. mmscreen.webp, loadingscreen.webp)
                 * must still suppress legacy 640x480 images/_<stem>.gif masks when zumawebploader.dll is active. */
                if ((d == 0 && e == 0 && has_webp_loader) || zrh_file_has_native_alpha(cand)) {
                    static int s_sup_log = 0;
                    if (s_sup_log < 32) {
                        s_sup_log++;
                        LogF("[ZRES_ALPHA] Suppressed legacy mask '%s' (override asset '%s')", rel_name, cand);
                    }
                    return 1;
                }
            }
        }
    }
    return 0;
}

static HANDLE WINAPI hk_CreateFileA(
    LPCSTR lpFileName,
    DWORD dwDesiredAccess,
    DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes,
    DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes,
    HANDLE hTemplateFile
) {
    int bypass = (g_tls_bypass_redirect != TLS_OUT_OF_INDEXES && TlsGetValue(g_tls_bypass_redirect) != NULL);
    if (lpFileName && g_real_CreateFileA && !bypass) {
        char redirected[MAX_PATH];
        const char *p = NULL;
        const char *rel_name = NULL;
        const char *prefix = NULL;
        int prefix_len = 0;
        if (strnicmp(lpFileName, "images\\", 7) == 0 || strnicmp(lpFileName, "images/", 7) == 0) {
            rel_name = lpFileName + 7;
            snprintf(redirected, sizeof(redirected), "imagescustomres\\%s", rel_name);
            p = redirected;
        } else if ((p = strstr(lpFileName, "\\images\\")) != NULL) {
            prefix = lpFileName;
            prefix_len = (int)(p - lpFileName);
            rel_name = p + 8;
            snprintf(redirected, sizeof(redirected), "%.*s\\imagescustomres\\%s", prefix_len, lpFileName, rel_name);
            p = redirected;
        } else if ((p = strstr(lpFileName, "/images/")) != NULL) {
            prefix = lpFileName;
            prefix_len = (int)(p - lpFileName);
            rel_name = p + 8;
            snprintf(redirected, sizeof(redirected), "%.*s/imagescustomres/%s", prefix_len, lpFileName, rel_name);
            p = redirected;
        }
        if (p) {
            DWORD attr = GetFileAttributesA(p);
            if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                if (IsKeyAsset(lpFileName)) {
                    LogF("[ZRES_FILE] REDIRECTED: '%s' -> '%s'", lpFileName, p);
                }
                return g_real_CreateFileA(p, dwDesiredAccess, dwShareMode,
                                         lpSecurityAttributes, dwCreationDisposition,
                                         dwFlagsAndAttributes, hTemplateFile);
            }
            /* Prevent vanilla images/<stem>.<ext1> (e.g. LoaderBar.gif) from shadowing an
             * HD override imagescustomres/<stem>.<ext2> (e.g. loaderbar.jpg / mmscreen.webp). */
            if (rel_name && zrh_has_customres_sibling_ext(rel_name, prefix, prefix_len)) {
                SetLastError(ERROR_FILE_NOT_FOUND);
                return INVALID_HANDLE_VALUE;
            }
            /* If no explicit mask exists in imagescustomres/, suppress legacy _<stem>.* / <stem>_.*
             * whenever a native-alpha PNG/WebP (or imagescustomres/<stem>.webp) exists for <stem>. */
            if (rel_name && zrh_should_suppress_legacy_mask(rel_name, prefix, prefix_len)) {
                SetLastError(ERROR_FILE_NOT_FOUND);
                return INVALID_HANDLE_VALUE;
            }
        }
        if (IsKeyAsset(lpFileName)) {
            LogF("[ZRES_FILE] FALLBACK: '%s' (not in imagescustomres)", lpFileName);
        }
    }
    return g_real_CreateFileA(lpFileName, dwDesiredAccess, dwShareMode,
                             lpSecurityAttributes, dwCreationDisposition,
                             dwFlagsAndAttributes, hTemplateFile);
}

static void InstallFileHook(void)
{
    char *base = (char *)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    DWORD impRVA = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!impRVA) return;

    FARPROC pTarget = GetProcAddress(GetModuleHandleA("kernel32.dll"), "CreateFileA");
    if (!pTarget) return;

    IMAGE_IMPORT_DESCRIPTOR *imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + impRVA);
    for (; imp->Name; imp++) {
        if (stricmp(base + imp->Name, "kernel32.dll") == 0) {
            IMAGE_THUNK_DATA *iat = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk);
            IMAGE_THUNK_DATA *oft = imp->OriginalFirstThunk ? (IMAGE_THUNK_DATA *)(base + imp->OriginalFirstThunk) : NULL;

            for (int idx = 0; iat[idx].u1.Function; idx++) {
                int match = 0;
                if ((FARPROC)iat[idx].u1.Function == pTarget) {
                    match = 1;
                } else if (oft && !IMAGE_SNAP_BY_ORDINAL(oft[idx].u1.Ordinal)) {
                    IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(base + oft[idx].u1.AddressOfData);
                    if (strcmp((char *)ibn->Name, "CreateFileA") == 0) {
                        match = 1;
                    }
                }

                if (match) {
                    DWORD old;
                    VirtualProtect(&iat[idx].u1.Function, sizeof(void *), PAGE_EXECUTE_READWRITE, &old);
                    g_real_CreateFileA = (fCreateFileA)iat[idx].u1.Function;
                    iat[idx].u1.Function = (DWORD)hk_CreateFileA;
                    VirtualProtect(&iat[idx].u1.Function, sizeof(void *), old, &old);
                    LogF("[ZRES] Hooked CreateFileA in IAT: %p (orig=%p)", &iat[idx].u1.Function, g_real_CreateFileA);
                    return;
                }
            }
        }
    }
    LogF("[ZRES] Warning: CreateFileA not found in IAT");
}

/* =========================================================================
 * Portable Registry IAT Hook (shared header zuma_portable_reg.h)
 * Redirects HKLM/HKCU\...\PopCap\Zuma -> properties\zucomplexconf.ini
 * ========================================================================= */
#include "zuma_portable_reg.h"

static LONG CALLBACK ZRES_VehHandler(PEXCEPTION_POINTERS ep)
{
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord) return EXCEPTION_CONTINUE_SEARCH;
    if (ep->ExceptionRecord->ExceptionCode != 0xC0000005) return EXCEPTION_CONTINUE_SEARCH;

    static int s_veh_log_count = 0;
    HMODULE exe = GetModuleHandleA(NULL);
    uintptr_t addr = (uintptr_t)ep->ExceptionRecord->ExceptionAddress;
    uintptr_t base = (uintptr_t)exe;
    uintptr_t ebp  = (uintptr_t)ep->ContextRecord->Ebp;

    if (!zrh_is_vc80()) {
        /* 1. DDImage::ReInit pixel copy loop (0x41B70 - 0x423B7) */
        if (addr >= base + 0x41B70 && addr <= base + 0x423B7) {
            if (s_veh_log_count < 3) {
                s_veh_log_count++;
                LogF("[ZRES-GUARD] Intercepted DDImage::ReInit overflow at %p (Zuma.exe+0x%lX, ecx=%p). Resuming cleanly at UnlockSurface.",
                 (void *)addr, (unsigned long)(addr - base), (void *)ep->ContextRecord->Ecx);
            }
            ep->ContextRecord->Eip = (DWORD)(base + 0x423B8);
            return EXCEPTION_CONTINUE_EXECUTION;
        }

        /* 2. Method 30: DDImage::NormalBlt (0x44460 - 0x46663) */
        if (addr >= base + 0x44460 && addr <= base + 0x46663) {
            if (s_veh_log_count < 3) {
                s_veh_log_count++;
                LogF("[ZRES-GUARD] Intercepted DDImage::NormalBlt overflow at %p (Zuma.exe+0x%lX, ecx=%p). Resuming cleanly at UnlockSurface.",
                 (void *)addr, (unsigned long)(addr - base), (void *)ep->ContextRecord->Ecx);
            }
            ep->ContextRecord->Esp = (DWORD)(ebp - 0xE4);
            ep->ContextRecord->Eip = (DWORD)(base + 0x46664);
            return EXCEPTION_CONTINUE_EXECUTION;
        }

        /* 3. Method 32: DDImage::BltRotated (0x42580 - 0x43375) */
        if (addr >= base + 0x42580 && addr <= base + 0x43375) {
            if (s_veh_log_count < 3) {
                s_veh_log_count++;
                LogF("[ZRES-GUARD] Intercepted DDImage::BltRotated overflow at %p (Zuma.exe+0x%lX, ecx=%p). Resuming cleanly at UnlockSurface.",
                 (void *)addr, (unsigned long)(addr - base), (void *)ep->ContextRecord->Ecx);
            }
            ep->ContextRecord->Esp = (DWORD)(ebp - 0x44);
            ep->ContextRecord->Eip = (DWORD)(base + 0x43376);
            return EXCEPTION_CONTINUE_EXECUTION;
        }

        /* 4. Method 33: DDImage::StretchBlt (0x43390 - 0x43C64) */
        if (addr >= base + 0x43390 && addr <= base + 0x43C64) {
            if (s_veh_log_count < 3) {
                s_veh_log_count++;
                LogF("[ZRES-GUARD] Intercepted DDImage::StretchBlt overflow at %p (Zuma.exe+0x%lX, ecx=%p). Resuming cleanly at UnlockSurface.",
                 (void *)addr, (unsigned long)(addr - base), (void *)ep->ContextRecord->Ecx);
            }
            ep->ContextRecord->Esp = (DWORD)(ebp - 0x54);
            ep->ContextRecord->Eip = (DWORD)(base + 0x43C65);
            return EXCEPTION_CONTINUE_EXECUTION;
        }

        /* 5. Method 28: DDImage::NormalFillRect (0x43CC0 - 0x44156) */
        if (addr >= base + 0x43CC0 && addr <= base + 0x44156) {
            if (s_veh_log_count < 3) {
                s_veh_log_count++;
                LogF("[ZRES-GUARD] Intercepted DDImage::NormalFillRect overflow at %p (Zuma.exe+0x%lX, ecx=%p). Resuming cleanly at UnlockSurface.",
                 (void *)addr, (unsigned long)(addr - base), (void *)ep->ContextRecord->Ecx);
            }
            if (!IsBadReadPtr((void *)(ebp - 0x14), 4)) {
                ep->ContextRecord->Ebx = *(DWORD *)(ebp - 0x14);
            }
            ep->ContextRecord->Esp = (DWORD)(ebp - 0x34);
            ep->ContextRecord->Eip = (DWORD)(base + 0x44157);
            return EXCEPTION_CONTINUE_EXECUTION;
        }

        /* 6. Method 29: DDImage::NormalDrawLine (0x44170 - 0x44444) */
        if (addr >= base + 0x44170 && addr <= base + 0x44444) {
            if (s_veh_log_count < 3) {
                s_veh_log_count++;
                LogF("[ZRES-GUARD] Intercepted DDImage::NormalDrawLine overflow at %p (Zuma.exe+0x%lX, ecx=%p). Resuming cleanly at UnlockSurface.",
                 (void *)addr, (unsigned long)(addr - base), (void *)ep->ContextRecord->Ecx);
            }
            if (!IsBadReadPtr((void *)(ebp - 0x2C), 4)) {
                ep->ContextRecord->Ebx = *(DWORD *)(ebp - 0x2C);
            }
            ep->ContextRecord->Esp = (DWORD)(ebp - 0x44);
            ep->ContextRecord->Eip = (DWORD)(base + 0x44445);
            return EXCEPTION_CONTINUE_EXECUTION;
        }

        /* 7. Method 31: DDImage::NormalBltMirror (0x46680 - 0x47746) */
        if (addr >= base + 0x46680 && addr <= base + 0x47746) {
            if (s_veh_log_count < 3) {
                s_veh_log_count++;
                LogF("[ZRES-GUARD] Intercepted DDImage::NormalBltMirror overflow at %p (Zuma.exe+0x%lX, ecx=%p). Resuming cleanly at UnlockSurface.",
                 (void *)addr, (unsigned long)(addr - base), (void *)ep->ContextRecord->Ecx);
            }
            if (!IsBadReadPtr((void *)(ebp - 0x0C), 4)) {
                ep->ContextRecord->Ebx = *(DWORD *)(ebp - 0x0C);
            }
            ep->ContextRecord->Esp = (DWORD)(ebp - 0x64);
            ep->ContextRecord->Eip = (DWORD)(base + 0x47747);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
    }

    /* 8. MemoryImage::SlowStretchBlt vertical row y+1 OOB clamp (32-bit + 8-bit safety net) */
    {
        uintptr_t s32 = g_slow_stretch32_addr ? g_slow_stretch32_addr : (!zrh_is_vc80() ? (base + 0x4AEC1) : 0);
        uintptr_t s8  = g_slow_stretch8_addr  ? g_slow_stretch8_addr  : (!zrh_is_vc80() ? (base + 0x4B81A) : 0);
        int is_slow_stretch_oob =
            ((s32 != 0 && (addr == s32 + 0x34 || addr == s32 + 0x44 || addr == s32 + 0x58 || addr == s32 + 0x73)) ||
             (s8  != 0 && (addr == s8  + 0x2E || addr == s8  + 0x3E || addr == s8  + 0x52 || addr == s8  + 0x6D)));
        if (is_slow_stretch_oob &&
            ep->ContextRecord->Eax != ep->ContextRecord->Ecx &&
            !IsBadReadPtr((const void *)(uintptr_t)ep->ContextRecord->Ecx, 8)) {
            if (s_veh_log_count < 3) {
                s_veh_log_count++;
                LogF("[ZRES-GUARD] Intercepted MemoryImage::SlowStretchBlt row y+1 OOB read at %p (Zuma.exe+0x%lX, eax=%p -> clamped to ecx=%p).",
                     (void *)addr, (unsigned long)(addr - base),
                     (void *)ep->ContextRecord->Eax, (void *)ep->ContextRecord->Ecx);
            }
            ep->ContextRecord->Eax = ep->ContextRecord->Ecx;
            return EXCEPTION_CONTINUE_EXECUTION;
        }
    }

    return EXCEPTION_CONTINUE_SEARCH;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    (void)h; (void)r;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        if (g_tls_bypass_redirect == TLS_OUT_OF_INDEXES) {
            g_tls_bypass_redirect = TlsAlloc();
        }
        AddVectoredExceptionHandler(1, ZRES_VehHandler);
        if (!LoadTable()) return TRUE;
        ResolveTargetFromPE();
        LogF("zumareshandler.dll loaded (Master Resolution Engine active: %dx%d)", TARGET_W, TARGET_H);
        InitResolutionState();
        zuma_install_portable_registry_hook("ZRES", LogF);
        if (TARGET_W != 640 || TARGET_H != 480) {
            InstallFileHook();
        }
        ApplyUIPatches();

        ZRES_Api.hk_initdx     = (void *)hk_initdx;
        ZRES_Api.hk_ddinit     = zrh_is_vc80() ? (zrh_is_steam() ? (void *)hk_ddinit_stm : (void *)hk_ddinit_gdr) : (void *)hk_ddinit;
        ZRES_Api.hk_rootgfx    = (void *)hk_rootgfx;
        ZRES_Api.hk_drawscreen = zrh_is_steam() ? (void *)hk_drawscreen_stm : (void *)hk_drawscreen;
        ZRES_Api.dim[0] = LW; ZRES_Api.dim[1] = LH;
        ZRES_Api.off[0] = 0;  ZRES_Api.off[1] = 0;
        SetCells(LW, LH);
        P->slot = &ZRES_Api;
    } else if (reason == DLL_PROCESS_DETACH) {
        if (P) P->slot = 0;
        if (r == NULL && g_tls_bypass_redirect != TLS_OUT_OF_INDEXES) {
            TlsFree(g_tls_bypass_redirect);
            g_tls_bypass_redirect = TLS_OUT_OF_INDEXES;
        }
    }
    return TRUE;
}
