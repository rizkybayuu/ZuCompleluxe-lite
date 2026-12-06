/* zumaextraoption.c - Extended In-Game Options & Adaptive 3-D Visual Acceleration Sidecar
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite (Full & Lite Edition compatible)
 *
 * Architecture:
 *   - 100% AOB dynamic resolution (zero hardcoded virtual addresses)
 *   - Upgrades PopCap's legacy "3-D Hardware Acceleration" checkbox (ID 4) to adaptive
 *     "3-D Visual Acceleration" ([ExtraOptions] Visual3D=1):
 *       * Forces DirectDraw to stay stably in 32-bit/16-bit system RAM canvas
 *         (dd_iface->mIs3D = 0), eliminating D3D7 Test3D >4 GB VRAM rejections,
 *         single-pixel alpha errors, registry HKLM failures, and WDDM lock stalls.
 *       * Replaces DDImage::BltRotated & MemoryImage::BltRotated with a CPUID-dispatched
 *         (SSE2 + pre-SSE2 scalar fixed-point) 2x2 bilinear software renderer supporting
 *         colorize tinting and DRAWMODE_ADDITIVE alongside srcRect frame clamping.
 *       * Selectively unlocks rolling balls, ball shadows, bomb float coords, powerup
 *         rotation+glow, exploding ball rotation, coin shadows, skull rotation, floating
 *         text filtering, spinning menu sunbursts, and shadow+rotated+scaled frog zoom
 *         without letting SexyApp engine calls dereference NULL mD3DInterface.
 *   - Extends OptionsDialog directly below "3-D Visual Acceleration" with a
 *     side-by-side aligned row ("Animated WebP" left ID 9, "Colorblind Mode"
 *     right ID 10) at equal PopCap vertical row spacing in a 432px centered frame.
 *   - Reads & persists [ExtraOptions] (Visual3D, AnimatedWebP, ColorblindMode) in
 *     <ZumaDir>\properties\zucomplexconf.ini shared with zumadllchecker.dll & ZuCompleluxe.exe.
 *   - Checkbox toggles are staged inside OptionsDialog and only committed/persisted when
 *     ZumaApp::FinishOptionsDialog(saveSettings != 0) runs (Done / Back to Game).
 *   - Backing Module Lock Policy:
 *       * Only zumawebpplayer.dll (Animated WebP) and zumacolorblind.dll (Colorblind Mode)
 *         govern those checkboxes; "3-D Visual Acceleration" is always powered locally
 *         by zumaextraoption.dll itself.
 *       * When a backing DLL is omitted (e.g. Lite Edition or missing) or unchecked in
 *         zumadllchecker.dll, its Options checkbox is locked non-clickable while STRICTLY
 *         PRESERVING its stored true/false value in zucomplexconf.ini and visually displaying
 *         that preserved state in a dynamically color-transformed locked stone-gray graphic
 *         (matching DialogButtonLocked.jpg, zero baked assets required).
 */
#define ZEO_BUILD
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include "zumaextraoption.h"
#include "zuma_hook_util.h"
#include "zuma_conf_path.h"
#include "zuma_rotator.h"

#define ZEO_CB_ID_WEBP        9
#define ZEO_CB_ID_COLORBLIND 10
#define ZEO_LAY_TOP_PAD    0
#define ZEO_RIGHT_COL_PAD 120
#define ZEO_OPT_MIN_WIDTH 432

/* ------------------------------ Typedefs ------------------------------ */

typedef void *(__attribute__((thiscall)) *ZeoOptCtorFn)(void *dlg, char in_game);
typedef void  (__attribute__((thiscall)) *ZeoOptDtorFn)(void *dlg);
typedef void  (__attribute__((thiscall)) *ZeoOptMgrFn)(void *dlg, void *mgr);
typedef void  (__attribute__((thiscall)) *ZeoOptResizeFn)(void *dlg, int x, int y, int w, int h);
typedef void  (__attribute__((thiscall)) *ZeoOptDrawFn)(void *dlg, void *g);
typedef void  (__attribute__((thiscall)) *ZeoCbCheckedFn)(void *listener_this, int id, char checked);
typedef void  (__attribute__((thiscall)) *ZeoFinishOptFn)(void *app, char save_settings);

typedef void *(__cdecl *ZeoMakeCheckboxFn)(int id, int listener_ptr);
typedef void  (__cdecl *ZeoDrawCbTextFn)(void *g, void *msvc_str, void *cb);
typedef void  (__attribute__((thiscall)) *ZeoWidgetLayoutFn)(void *widget, int flags, void *rel, int lpad, int tpad, int wpad, int hpad);
typedef void  (__attribute__((thiscall)) *ZeoWidgetMoveFn)(void *widget, int x, int y);
typedef void  (__attribute__((thiscall)) *ZeoMgrWidgetFn)(void *mgr, void *widget);
typedef void  (__attribute__((thiscall)) *ZeoSetColorFn)(void *g, const int rgba[4]);
typedef void *(__cdecl *ZeoOpNewFn)(size_t bytes);
typedef void *(__attribute__((thiscall)) *ZeoDDImgCtorFn)(void *self, void *dd_iface);
typedef void  (__attribute__((thiscall)) *ZeoImgCreateFn)(void *img, int w, int h);
typedef void  (__attribute__((thiscall)) *ZeoScalarDtorFn)(void *self, int flags);

typedef int   (__cdecl *ZdcIsModuleEnabledFn)(const char *dll_name);
typedef void  (__cdecl *ZwpSetGlobalEnabledFn)(int enabled);
typedef void  (__cdecl *ZcbSetEnabledFn)(int enabled);

typedef uint8_t (__attribute__((thiscall)) *ZeoIs3DAccelFn)(void *app);
typedef int     (__attribute__((thiscall)) *ZeoDDInitFn)(void *dd_iface, HWND hwnd, int *param2);
typedef void    (__attribute__((thiscall)) *ZeoSet3DAccelFn)(void *app, char enable, char reinit);
typedef void    (__attribute__((thiscall)) *ZeoBltRotatedFn)(
    void *dst, void *src, float dst_x, float dst_y,
    const int *src_rect, const int *clip_rect, const int *color, int draw_mode,
    double angle, int rot_cx, int rot_cy);
typedef void    (__attribute__((thiscall)) *ZeoBltRotatedVC80Fn)(
    void *dst, void *src, float dst_x, float dst_y,
    const int *src_rect, const int *clip_rect, const int *color, int draw_mode,
    double angle, float rot_cx, float rot_cy);
typedef void    (__attribute__((thiscall)) *ZeoStretchBltFn)(
    void *dst, void *src, const int *dst_rect, const double *src_rect,
    const int *color, int draw_mode, uint8_t fast_stretch);
typedef void    (__attribute__((thiscall)) *ZeoStretchBltVC80Fn)(
    void *dst, void *src, const int *dst_rect, const int *src_rect, const int *clip_rect,
    const int *color, int draw_mode, uint8_t fast_stretch);
typedef void    (__attribute__((thiscall)) *ZeoGunDrawScaledFn)(void *gun, void *g, float scale);

/* ------------------------------ Logging ------------------------------ */

static int s_log_count = 0;

static void logf_(const char *fmt, ...)
{
    if (s_log_count >= 120) return;
    char logpath[MAX_PATH];
    DWORD len = GetModuleFileNameA(NULL, logpath, MAX_PATH);
    FILE *f = NULL;
    if (len > 0 && len < MAX_PATH) {
        char *sl = strrchr(logpath, '\\');
        if (sl && (size_t)(sl + 1 - logpath) + sizeof("zumatest.log") <= MAX_PATH) {
            strcpy(sl + 1, "zumatest.log");
            if (GetFileAttributesA(logpath) != INVALID_FILE_ATTRIBUTES) f = fopen(logpath, "a");
        }
    }
    if (!f && GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES) {
        f = fopen("zumatest.log", "a");
    }
    if (!f) return;
    s_log_count++;
    fprintf(f, "[%8lu][ExtraOpt] ", (unsigned long)GetTickCount());
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

/* ------------------------------ Config & Backing Module Sync ------------------------------ */

static int s_webp_avail          = 0;
static int s_colorblind_avail    = 0;
static int s_visual3d_enabled    = 1;
static int s_webp_checked        = 1;
static int s_colorblind_checked  = 0;
static int s_pending_visual3d    = 1;
static int s_pending_webp        = 1;
static int s_pending_colorblind  = 0;

static void get_conf_inf_path(char *out, size_t cap, int ensure_dir)
{
    if (!out || cap < 8) return;
    if (ensure_dir) {
        zuma_conf_resolve_write(out, cap);
    } else {
        zuma_conf_resolve_read(out, cap);
    }
}

static int query_backing_module_available(const char *dll_name)
{
    HMODULE hMod = GetModuleHandleA(dll_name);
    if (!hMod) return 0;

    HMODULE hZdc = GetModuleHandleA("zumadllchecker.dll");
    if (hZdc) {
        ZdcIsModuleEnabledFn fn = (ZdcIsModuleEnabledFn)(uintptr_t)GetProcAddress(hZdc, "ZDC_IsModuleEnabled");
        if (fn && !fn(dll_name)) return 0;
    }
    return 1;
}

static void refresh_config_and_push_targets(int push_to_modules)
{
    char inf_path[MAX_PATH];
    get_conf_inf_path(inf_path, sizeof(inf_path), 0);

    s_webp_avail       = query_backing_module_available("zumawebpplayer.dll");
    s_colorblind_avail = query_backing_module_available("zumacolorblind.dll");

    /* Read saved [ExtraOptions] values WITHOUT resetting them when backing modules are locked. */
    s_visual3d_enabled = (GetPrivateProfileIntA("ExtraOptions", "Visual3D", 1, inf_path) != 0) ? 1 : 0;
    s_webp_checked = (GetPrivateProfileIntA("ExtraOptions", "AnimatedWebP", 1, inf_path) != 0) ? 1 : 0;
    int cb_ini = (int)GetPrivateProfileIntA("ExtraOptions", "ColorblindMode", -1, inf_path);
    if (cb_ini == -1) {
        cb_ini = (int)GetPrivateProfileIntA("ExtraOptions", "BlindcolorMode", 0, inf_path);
    }
    s_colorblind_checked = (cb_ini != 0) ? 1 : 0;
    s_pending_visual3d   = s_visual3d_enabled;
    s_pending_webp       = s_webp_checked;
    s_pending_colorblind = s_colorblind_checked;

    if (push_to_modules) {
        if (s_webp_avail) {
            HMODULE hZwp = GetModuleHandleA("zumawebpplayer.dll");
            ZwpSetGlobalEnabledFn fn = hZwp ? (ZwpSetGlobalEnabledFn)(uintptr_t)GetProcAddress(hZwp, "ZWP_SetGlobalEnabled") : NULL;
            if (fn) fn(s_webp_checked);
        }
        if (s_colorblind_avail) {
            HMODULE hZcb = GetModuleHandleA("zumacolorblind.dll");
            ZcbSetEnabledFn fn = hZcb ? (ZcbSetEnabledFn)(uintptr_t)GetProcAddress(hZcb, "ZCB_SetEnabled") : NULL;
            if (fn) fn(s_colorblind_checked);
        }
    }

    logf_("RefreshConfig(push=%d): visual3d=%d, webp_avail=%d webp_val=%d, colorblind_avail=%d colorblind_val=%d",
          push_to_modules, s_visual3d_enabled, s_webp_avail, s_webp_checked, s_colorblind_avail, s_colorblind_checked);
}

static void save_extra_option_key(const char *key, int val)
{
    char inf_path[MAX_PATH];
    get_conf_inf_path(inf_path, sizeof(inf_path), 1);
    BOOL ok = WritePrivateProfileStringA("ExtraOptions", key, val ? "1" : "0", inf_path);
    if (strcmp(key, "ColorblindMode") == 0) {
        WritePrivateProfileStringA("ExtraOptions", "BlindcolorMode", NULL, inf_path);
    }
    WritePrivateProfileStringA(NULL, NULL, NULL, inf_path);
    logf_("[ExtraOpt] Saved %s=%d to %s (ok=%d)", key, val ? 1 : 0, inf_path, ok ? 1 : 0);
}

int ZEO_API __cdecl ZEO_IsActive(void)
{
    return 1;
}

int ZEO_API __cdecl ZEO_IsVisual3DEnabled(void)
{
    return s_visual3d_enabled ? 1 : 0;
}

uintptr_t ZEO_BlitterDetours[10] = { 0 };

/* ------------------------------ Resolved Zuma Functions & Hooks ------------------------------ */

static ZeoMakeCheckboxFn  s_fn_make_cb       = NULL;
static ZeoDrawCbTextFn    s_fn_draw_cb_text  = NULL;
static ZeoWidgetLayoutFn  s_fn_widget_layout = NULL;
static ZeoMgrWidgetFn     s_fn_mgr_add       = NULL;
static ZeoMgrWidgetFn     s_fn_mgr_rem       = NULL;
static ZeoSetColorFn      s_fn_set_color     = NULL;
static ZeoOpNewFn         s_fn_op_new        = NULL;
static ZeoDDImgCtorFn     s_fn_dd_ctor       = NULL;
static void             **s_p_img_sliver     = NULL; /* DAT_005480bc */
static void             **s_p_img_cap        = NULL; /* DAT_00547e34 */

static ZHU_Hook s_hk_opt_ctor;
static ZHU_Hook s_hk_opt_dtor;
static ZHU_Hook s_hk_opt_add;
static ZHU_Hook s_hk_opt_rem;
static ZHU_Hook s_hk_opt_resize;
static ZHU_Hook s_hk_opt_draw;
static ZHU_Hook s_hk_opt_cb_checked;
static ZHU_Hook s_hk_finish_opt;
static ZHU_Hook s_hk_draw_cb_text;
static ZHU_Hook s_hk_is3d;
static ZHU_Hook s_hk_dd_init;
static ZHU_Hook s_hk_set3d;
static ZHU_Hook s_hk_dd_bltrot;
static ZHU_Hook s_hk_mem_bltrot;
static ZHU_Hook s_hk_dd_stretch;
static ZHU_Hook s_hk_mem_stretch;
static ZHU_Hook s_hk_gun_scaled;

static uintptr_t s_game_visual_lo = 0;
static uintptr_t s_game_visual_hi = 0;
static uintptr_t s_gun_scaled_lo  = 0;

/* Active OptionsDialog state (only one OptionsDialog is open at a time) */
static void *s_cur_dlg   = NULL;
static void *s_cb_webp   = NULL;
static void *s_cb_colorblind  = NULL;

/* ------------------------------ Dynamic Locked Checkbox Color Transformer ------------------------------ */
/* Generates an in-memory grayed+translucent stone clone matching DialogButtonLocked.jpg
 * from any live PopCap image (checkbutton, checkboxsliver, checkboxcap) with zero baked assets. */
typedef struct ZeoLockedClone {
    void *src_img;
    void *dst_img;
} ZeoLockedClone;

static ZeoLockedClone s_clone_cb     = { NULL, NULL };
static ZeoLockedClone s_clone_sliver = { NULL, NULL };
static ZeoLockedClone s_clone_cap    = { NULL, NULL };

static void destroy_dd_image(void **p_img)
{
    if (!p_img || !*p_img) return;
    void *img = *p_img;
    *p_img = NULL;
    if (!IsBadReadPtr(img, sizeof(void *))) {
        void **vt = *(void ***)img;
        if (vt && !IsBadReadPtr(vt, sizeof(void *))) {
            ZeoScalarDtorFn dtor = (ZeoScalarDtorFn)(uintptr_t)vt[0];
            if (dtor && !IsBadCodePtr((FARPROC)(uintptr_t)dtor)) {
                dtor(img, 1);
            }
        }
    }
}

static void *create_locked_gray_image(void *src_img)
{
    if (!src_img || IsBadReadPtr(src_img, 0x40)) return NULL;
    void **p_app = zhu_get_app_ptr(logf_);
    if (!p_app || IsBadReadPtr(p_app, sizeof(void *)) || !*p_app) return NULL;
    void *app = *p_app;
    void *dd_iface = zhu_app_dd_iface(app);
    if (!dd_iface || !s_fn_op_new || !s_fn_dd_ctor) return NULL;

    const int vc80 = zuma_abi_is_vc80();
    int w = zhu_img_width(src_img);
    int h = zhu_img_height(src_img);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return NULL;

    uint32_t *src_bits = zhu_img_get_bits(src_img);
    if (!src_bits || IsBadReadPtr(src_bits, (size_t)w * (size_t)h * 4u)) return NULL;

    void *raw = s_fn_op_new(vc80 ? 0xE0u : 0xC0u);
    if (!raw) return NULL;
    void *dst_img = s_fn_dd_ctor(raw, dd_iface);
    if (!dst_img) return NULL;

    void **vt = *(void ***)dst_img;
    const int create_slot = vc80 ? 30 : 21;
    if (!vt || IsBadReadPtr(vt, (size_t)(create_slot + 1) * sizeof(void *))) return NULL;
    ZeoImgCreateFn fn_create = (ZeoImgCreateFn)(uintptr_t)vt[create_slot]; /* Create(w, h) */
    if (!fn_create || IsBadCodePtr((FARPROC)(uintptr_t)fn_create)) {
        destroy_dd_image(&dst_img);
        return NULL;
    }
    fn_create(dst_img, w, h);

    uint32_t *dst_bits = zhu_img_get_bits(dst_img);
    if (!dst_bits || IsBadWritePtr(dst_bits, (size_t)w * (size_t)h * 4u)) {
        destroy_dd_image(&dst_img);
        return NULL;
    }

    int count = w * h;
    for (int i = 0; i < count; i++) {
        uint32_t px = src_bits[i];
        uint32_t a  = (px >> 24) & 0xFF;
        if (a == 0) {
            dst_bits[i] = 0;
            continue;
        }
        uint32_t r = (px >> 16) & 0xFF;
        uint32_t g = (px >>  8) & 0xFF;
        uint32_t b =  px        & 0xFF;

        /* DialogButtonLocked.jpg neutral stone-gray + magenta/gold highlight lift */
        uint32_t luma = (84u * r + 108u * g + 64u * b) >> 8;
        uint32_t max_rb = (r > b) ? r : b;
        if (max_rb > g + 30u) {
            luma = (luma * 3u + max_rb) >> 2;
        }
        uint32_t gray = (luma * 215u + 1020u) / 255u;
        if (gray > 255u) gray = 255u;
        uint32_t a_locked = (a * 212u) / 255u; /* Subtle dimmed opacity while locked */
        dst_bits[i] = (a_locked << 24) | (gray << 16) | (gray << 8) | gray;
    }

    const uint32_t flags_base = vc80 ? 0x50u : 0x2Cu;
    *((uint8_t *)dst_img + flags_base + 0u) = 1; /* mForcedMode */
    *((uint8_t *)dst_img + flags_base + 1u) = 1; /* mHasTrans   */
    *((uint8_t *)dst_img + flags_base + 2u) = 1; /* mHasAlpha   */
    zhu_img_bits_changed(dst_img);
    return dst_img;
}

static void *get_locked_clone(ZeoLockedClone *cache, void *src_img)
{
    if (!cache || !src_img) return NULL;
    if (cache->src_img == src_img && cache->dst_img && !IsBadReadPtr(cache->dst_img, 0x40)) {
        return cache->dst_img;
    }
    destroy_dd_image(&cache->dst_img);
    cache->src_img = src_img;
    cache->dst_img = create_locked_gray_image(src_img);
    return cache->dst_img;
}

static void apply_checkbox_lock_style(void *cb, int avail, int saved_checked)
{
    const int vc80 = zuma_abi_is_vc80();
    if (!cb || IsBadReadPtr(cb, vc80 ? 0xF4u : 0x90u)) return;
    /* Preserve stored true/false state without resetting to false */
    *((uint8_t *)cb + (vc80 ? 0x90u : 0x60u)) = saved_checked ? 1 : 0;

    if (!avail) {
        const uint32_t uimg_off = vc80 ? 0x94u : 0x64u;
        void *orig_img = *(void **)((uint8_t *)cb + uimg_off);
        void *locked_img = get_locked_clone(&s_clone_cb, orig_img);
        if (locked_img) {
            *(void **)((uint8_t *)cb + uimg_off)      = locked_img; /* mUncheckedImage */
            *(void **)((uint8_t *)cb + uimg_off + 4u) = locked_img; /* mCheckedImage   */
        }
        *((uint8_t *)cb + (vc80 ? 0x55u : 0x1Au)) = 0;  /* mMouseVisible = false (non-interactive) */
        *((uint8_t *)cb + (vc80 ? 0x56u : 0x1Du)) = 1;  /* mDisabled     = true  */
        *((uint8_t *)cb + (vc80 ? 0x5Au : 0x22u)) = 0;  /* mDoFinger     = false (no hand cursor)  */
        *(int *)((uint8_t *)cb + (vc80 ? 0xECu : 0x8Cu)) = -1; /* disable click SFX */
    }
}

/* ------------------------------ OptionsDialog Hook Detours ------------------------------ */

static void destroy_extra_checkboxes(void)
{
    if (s_cb_webp) {
        void *cb = s_cb_webp;
        s_cb_webp = NULL;
        if (!IsBadReadPtr(cb, sizeof(void *))) {
            void **vt = *(void ***)cb;
            if (vt && !IsBadReadPtr(vt, sizeof(void *))) {
                ZeoScalarDtorFn dtor = (ZeoScalarDtorFn)(uintptr_t)vt[0];
                if (dtor && !IsBadCodePtr((FARPROC)(uintptr_t)dtor)) dtor(cb, 1);
            }
        }
    }
    if (s_cb_colorblind) {
        void *cb = s_cb_colorblind;
        s_cb_colorblind = NULL;
        if (!IsBadReadPtr(cb, sizeof(void *))) {
            void **vt = *(void ***)cb;
            if (vt && !IsBadReadPtr(vt, sizeof(void *))) {
                ZeoScalarDtorFn dtor = (ZeoScalarDtorFn)(uintptr_t)vt[0];
                if (dtor && !IsBadCodePtr((FARPROC)(uintptr_t)dtor)) dtor(cb, 1);
            }
        }
    }
    s_cur_dlg = NULL;
}

static void * __attribute__((thiscall)) hk_OptionsDialog_Ctor(void *dlg, char in_game)
{
    ZeoOptCtorFn orig = (ZeoOptCtorFn)(uintptr_t)s_hk_opt_ctor.trampoline;
    void *ret = orig ? orig(dlg, in_game) : dlg;
    if (!dlg || !s_fn_make_cb) return ret;

    refresh_config_and_push_targets(0);

    const int vc80 = zuma_abi_is_vc80();
    destroy_extra_checkboxes();
    s_cur_dlg = dlg;
    int listener_ptr = (int)((uintptr_t)dlg + (vc80 ? 0x158u : 0x118u));

    s_cb_webp       = s_fn_make_cb(ZEO_CB_ID_WEBP,       listener_ptr);
    s_cb_colorblind = s_fn_make_cb(ZEO_CB_ID_COLORBLIND, listener_ptr);

    apply_checkbox_lock_style(s_cb_webp,       s_webp_avail,       s_pending_webp);
    apply_checkbox_lock_style(s_cb_colorblind, s_colorblind_avail, s_pending_colorblind);

    /* Expand OptionsDialog mExtraHeight so GetPreferredHeight makes room for 1 side-by-side row */
    void *cb_3d = *(void **)((uint8_t *)dlg + (vc80 ? 0x16Cu : 0x12Cu));
    const uint32_t chk_off = vc80 ? 0x90u : 0x60u;
    if (cb_3d && !IsBadWritePtr((uint8_t *)cb_3d + chk_off, 1)) {
        *((uint8_t *)cb_3d + chk_off) = s_visual3d_enabled ? 1 : 0;
    }
    int cb_h = (cb_3d && !IsBadReadPtr(cb_3d, vc80 ? 0x44u : 0x20u))
               ? *(const int *)((const uint8_t *)cb_3d + (vc80 ? 0x3Cu : 0x14u)) : 46;
    if (cb_h <= 0) cb_h = 46;
    *(int *)((uint8_t *)dlg + (vc80 ? 0x184u : 0x144u)) += cb_h;

    return ret;
}

static void zeo_mgr_widget_call(void *mgr, ZeoMgrWidgetFn direct_fn, int vt_slot, void *w)
{
    if (!mgr || !w) return;
    if (direct_fn) {
        direct_fn(mgr, w);
        return;
    }
    void **vt = *(void ***)mgr;
    if (vt && !IsBadReadPtr(vt, (size_t)(vt_slot + 1) * sizeof(void *))) {
        ZeoMgrWidgetFn vfn = (ZeoMgrWidgetFn)(uintptr_t)vt[vt_slot];
        if (vfn && !IsBadCodePtr((FARPROC)(uintptr_t)vfn)) vfn(mgr, w);
    }
}

static void __attribute__((thiscall)) hk_OptionsDialog_Dtor(void *dlg)
{
    if (dlg == s_cur_dlg) {
        destroy_extra_checkboxes();
    }
    ZeoOptDtorFn orig = (ZeoOptDtorFn)(uintptr_t)s_hk_opt_dtor.trampoline;
    if (orig) orig(dlg);
}

static void __attribute__((thiscall)) hk_OptionsDialog_AddedToManager(void *dlg, void *mgr)
{
    ZeoOptMgrFn orig = (ZeoOptMgrFn)(uintptr_t)s_hk_opt_add.trampoline;
    if (orig) orig(dlg, mgr);
    if (dlg == s_cur_dlg && mgr) {
        zeo_mgr_widget_call(mgr, s_fn_mgr_add, 3, s_cb_webp);
        zeo_mgr_widget_call(mgr, s_fn_mgr_add, 3, s_cb_colorblind);
    }
}

static void __attribute__((thiscall)) hk_OptionsDialog_RemovedFromManager(void *dlg, void *mgr)
{
    ZeoOptMgrFn orig = (ZeoOptMgrFn)(uintptr_t)s_hk_opt_rem.trampoline;
    if (orig) orig(dlg, mgr);
    if (dlg == s_cur_dlg && mgr) {
        zeo_mgr_widget_call(mgr, s_fn_mgr_rem, 4, s_cb_webp);
        zeo_mgr_widget_call(mgr, s_fn_mgr_rem, 4, s_cb_colorblind);
    }
}

static void shift_widget_y(void *w, int dy)
{
    const int vc80 = zuma_abi_is_vc80();
    if (!w || dy == 0 || IsBadReadPtr(w, vc80 ? 0x40u : 0x20u)) return;
    void **vt = *(void ***)w;
    const int move_slot = vc80 ? 41 : 14;
    if (!vt || IsBadReadPtr(vt, (size_t)(move_slot + 1) * sizeof(void *))) return;
    ZeoWidgetMoveFn fn_move = (ZeoWidgetMoveFn)(uintptr_t)vt[move_slot]; /* Widget::Move(x, y) */
    if (!fn_move || IsBadCodePtr((FARPROC)(uintptr_t)fn_move)) return;
    int cur_x = *(const int *)((const uint8_t *)w + (vc80 ? 0x30u : 0x08u));
    int cur_y = *(const int *)((const uint8_t *)w + (vc80 ? 0x34u : 0x0Cu));
    fn_move(w, cur_x, cur_y + dy);
}

static void __attribute__((thiscall)) hk_OptionsDialog_Resize(void *dlg, int x, int y, int w, int h)
{
    if (dlg == s_cur_dlg && w > 0 && w < ZEO_OPT_MIN_WIDTH) {
        int dw = ZEO_OPT_MIN_WIDTH - w;
        x -= dw / 2;
        w = ZEO_OPT_MIN_WIDTH;
    }

    ZeoOptResizeFn orig = (ZeoOptResizeFn)(uintptr_t)s_hk_opt_resize.trampoline;
    if (orig) orig(dlg, x, y, w, h);

    if (dlg != s_cur_dlg || !s_fn_widget_layout || !s_cb_webp || !s_cb_colorblind) return;
    const int vc80 = zuma_abi_is_vc80();
    void *cb_fs     = *(void **)((uint8_t *)dlg + (vc80 ? 0x164u : 0x124u));
    void *cb_cursor = *(void **)((uint8_t *)dlg + (vc80 ? 0x168u : 0x128u));
    void *cb_3d     = *(void **)((uint8_t *)dlg + (vc80 ? 0x16Cu : 0x12Cu));
    if (!cb_3d || IsBadReadPtr(cb_3d, vc80 ? 0x44u : 0x20u)) return;

    /* Align Custom Cursors on Row 1 right column so it matches Colorblind Mode below */
    if (cb_fs && cb_cursor && !IsBadReadPtr(cb_fs, vc80 ? 0x44u : 0x20u) && !IsBadReadPtr(cb_cursor, vc80 ? 0x44u : 0x20u)) {
        s_fn_widget_layout(cb_cursor, 0x4400, cb_fs, ZEO_RIGHT_COL_PAD, 0, 0, 0);
    }

    /* Place Animated WebP + Colorblind Mode side by side with equal 46px vertical spacing (tpad = 0) */
    s_fn_widget_layout(s_cb_webp,       0x1200, cb_3d,     0,                 ZEO_LAY_TOP_PAD, 0, 0);
    s_fn_widget_layout(s_cb_colorblind, 0x4400, s_cb_webp, ZEO_RIGHT_COL_PAD, 0,               0, 0);

    const uint32_t y_off = vc80 ? 0x34u : 0x0Cu;
    const uint32_t h_off = vc80 ? 0x3Cu : 0x14u;
    int old_bottom = *(const int *)((const uint8_t *)cb_3d + y_off) + *(const int *)((const uint8_t *)cb_3d + h_off);
    int new_bottom = *(const int *)((const uint8_t *)s_cb_webp + y_off) + *(const int *)((const uint8_t *)s_cb_webp + h_off);
    int dy = new_bottom - old_bottom;
    if (dy != 0) {
        const uint32_t btn_base = vc80 ? 0x170u : 0x130u;
        shift_widget_y(*(void **)((uint8_t *)dlg + btn_base + 0x00u), dy); /* Help              */
        shift_widget_y(*(void **)((uint8_t *)dlg + btn_base + 0x04u), dy); /* Register          */
        shift_widget_y(*(void **)((uint8_t *)dlg + btn_base + 0x08u), dy); /* Check For Updates */
        shift_widget_y(*(void **)((uint8_t *)dlg + btn_base + 0x0Cu), dy); /* Back To Main Menu */
    }
}

static void draw_extra_checkbox_label(void *dlg, void *g, void *cb, const char *base_label, int is_avail)
{
    if (!dlg || !g || !cb || !base_label || !s_fn_draw_cb_text) return;

    const int vc80 = zuma_abi_is_vc80();
    ZHU_MsvcString ms_label;
    zhu_init_temp_msvc_string(&ms_label, base_label);

    /* Apply custom resolution offset (matches zumareshandler.dll's hk_draw_checkbox cleanly) */
    int gx = 0, gy = 0;
    zhu_gfx_trans_xy(g, &gx, &gy);
    const uint32_t x_off = vc80 ? 0x30u : 0x08u;
    const uint32_t y_off = vc80 ? 0x34u : 0x0Cu;
    int xo = gx - *(const int *)((const uint8_t *)dlg + x_off);
    int yo = gy - *(const int *)((const uint8_t *)dlg + y_off);
    int *px = (int *)((uint8_t *)cb + x_off);
    int *py = (int *)((uint8_t *)cb + y_off);
    *px += xo;
    *py += yo;

    void *orig_sliver = NULL;
    void *orig_cap    = NULL;
    int   swapped_ul  = 0;

    if (!is_avail) {
        if (s_fn_set_color) {
            static const int k_locked_gray[4] = { 142, 142, 142, 220 };
            s_fn_set_color(g, k_locked_gray);
        }
        if (s_p_img_sliver && !IsBadWritePtr(s_p_img_sliver, sizeof(void *)) && *s_p_img_sliver) {
            orig_sliver = *s_p_img_sliver;
            void *l_sliver = get_locked_clone(&s_clone_sliver, orig_sliver);
            if (l_sliver) {
                *s_p_img_sliver = l_sliver;
                swapped_ul = 1;
            }
        }
        if (s_p_img_cap && !IsBadWritePtr(s_p_img_cap, sizeof(void *)) && *s_p_img_cap) {
            orig_cap = *s_p_img_cap;
            void *l_cap = get_locked_clone(&s_clone_cap, orig_cap);
            if (l_cap) {
                *s_p_img_cap = l_cap;
                swapped_ul |= 2;
            }
        }
    } else if (s_fn_set_color) {
        const void *colors = *(void * const *)((const uint8_t *)dlg + (vc80 ? 0x60u : 0x2Cu));
        if (colors && !IsBadReadPtr((const uint8_t *)colors + 0x10, 16)) {
            s_fn_set_color(g, (const int *)((const uint8_t *)colors + 0x10));
        }
    }

    s_fn_draw_cb_text(g, &ms_label, cb);

    if (swapped_ul & 1) *s_p_img_sliver = orig_sliver;
    if (swapped_ul & 2) *s_p_img_cap    = orig_cap;
    *px -= xo;
    *py -= yo;
}

static void __cdecl hk_DrawCheckboxText(void *g, void *msvc_str, void *cb)
{
    ZeoDrawCbTextFn orig = (ZeoDrawCbTextFn)(uintptr_t)s_hk_draw_cb_text.trampoline;
    if (!orig) return;

    void *use_str = msvc_str;
    ZHU_MsvcString ms_v3d;
    const uint32_t cb3d_off = zuma_abi_is_vc80() ? 0x16Cu : 0x12Cu;
    if (s_cur_dlg && !IsBadReadPtr((const uint8_t *)s_cur_dlg + cb3d_off, sizeof(void *))) {
        void *cb_3d = *(void * const *)((const uint8_t *)s_cur_dlg + cb3d_off);
        if (cb && cb == cb_3d) {
            zhu_init_temp_msvc_string(&ms_v3d, "    3-D Visual Acceleration            ");
            use_str = &ms_v3d;
        }
    }
    orig(g, use_str, cb);
}

static void __attribute__((thiscall)) hk_OptionsDialog_Draw(void *dlg, void *g)
{
    ZeoOptDrawFn orig = (ZeoOptDrawFn)(uintptr_t)s_hk_opt_draw.trampoline;
    if (orig) orig(dlg, g);

    if (dlg != s_cur_dlg) return;
    draw_extra_checkbox_label(dlg, g, s_cb_webp,       "Animated WebP",   s_webp_avail);
    draw_extra_checkbox_label(dlg, g, s_cb_colorblind, "Colorblind Mode", s_colorblind_avail);
}

static void __attribute__((thiscall)) hk_OptionsDialog_CheckboxChecked(void *listener_this, int id, char checked)
{
    const uint32_t chk_off = zuma_abi_is_vc80() ? 0x90u : 0x60u;
    if (id == 4) {
        s_pending_visual3d = (checked != 0) ? 1 : 0;
        logf_("Staged Visual3D -> %d (pending apply, D3D7 Test3D bypassed)", s_pending_visual3d);
        return;
    }

    if (id == ZEO_CB_ID_WEBP) {
        if (!s_webp_avail) {
            if (s_cb_webp) *((uint8_t *)s_cb_webp + chk_off) = s_webp_checked ? 1 : 0;
            return;
        }
        s_pending_webp = (checked != 0) ? 1 : 0;
        logf_("Staged AnimatedWebP -> %d (pending apply)", s_pending_webp);
        return;
    }

    if (id == ZEO_CB_ID_COLORBLIND) {
        if (!s_colorblind_avail) {
            if (s_cb_colorblind) *((uint8_t *)s_cb_colorblind + chk_off) = s_colorblind_checked ? 1 : 0;
            return;
        }
        s_pending_colorblind = (checked != 0) ? 1 : 0;
        logf_("Staged ColorblindMode -> %d (pending apply)", s_pending_colorblind);
        return;
    }

    ZeoCbCheckedFn orig = (ZeoCbCheckedFn)(uintptr_t)s_hk_opt_cb_checked.trampoline;
    if (orig) orig(listener_this, id, checked);
}

static void __attribute__((thiscall)) hk_FinishOptionsDialog(void *app, char save_settings)
{
    const int vc80 = zuma_abi_is_vc80();
    const uint32_t cb3d_off = vc80 ? 0x16Cu : 0x12Cu;
    const uint32_t chk_off  = vc80 ? 0x90u  : 0x60u;

    int commit = (save_settings != 0 && s_cur_dlg != NULL);
    int apply_visual3d   = s_visual3d_enabled;
    int apply_webp       = s_webp_checked;
    int apply_colorblind = s_colorblind_checked;

    /* Capture staged checkbox state BEFORE orig(app, save_settings) destroys OptionsDialog */
    if (commit) {
        void *cb_3d = !IsBadReadPtr((const uint8_t *)s_cur_dlg + cb3d_off, sizeof(void *))
                    ? *(void * const *)((const uint8_t *)s_cur_dlg + cb3d_off) : NULL;
        if (cb_3d && !IsBadWritePtr((uint8_t *)cb_3d + chk_off, 1)) {
            apply_visual3d = (*((const uint8_t *)cb_3d + chk_off) != 0) ? 1 : 0;
            /* Always force underlying DirectDraw mIs3D = 0 inside vanilla commit */
            *((uint8_t *)cb_3d + chk_off) = 0;
        } else {
            apply_visual3d = s_pending_visual3d;
        }
        if (s_webp_avail) {
            apply_webp = (s_cb_webp && !IsBadReadPtr((const uint8_t *)s_cb_webp + chk_off, 1))
                       ? (*((const uint8_t *)s_cb_webp + chk_off) != 0 ? 1 : 0)
                       : s_pending_webp;
        }
        if (s_colorblind_avail) {
            apply_colorblind = (s_cb_colorblind && !IsBadReadPtr((const uint8_t *)s_cb_colorblind + chk_off, 1))
                             ? (*((const uint8_t *)s_cb_colorblind + chk_off) != 0 ? 1 : 0)
                             : s_pending_colorblind;
        }
    }

    ZeoFinishOptFn orig = (ZeoFinishOptFn)(uintptr_t)s_hk_finish_opt.trampoline;
    if (orig) orig(app, save_settings);

    if (commit) {
        if (apply_visual3d != s_visual3d_enabled) {
            s_visual3d_enabled = apply_visual3d;
            s_pending_visual3d = apply_visual3d;
            save_extra_option_key("Visual3D", s_visual3d_enabled);
            logf_("Applied Visual3D -> %d", s_visual3d_enabled);
        }
        if (s_webp_avail) {
            int changed = (apply_webp != s_webp_checked);
            s_webp_checked = apply_webp;
            s_pending_webp = apply_webp;
            if (changed) {
                HMODULE hZwp = GetModuleHandleA("zumawebpplayer.dll");
                ZwpSetGlobalEnabledFn fn = hZwp ? (ZwpSetGlobalEnabledFn)(uintptr_t)GetProcAddress(hZwp, "ZWP_SetGlobalEnabled") : NULL;
                if (fn) fn(s_webp_checked);
                save_extra_option_key("AnimatedWebP", s_webp_checked);
                logf_("Applied AnimatedWebP -> %d", s_webp_checked);
            }
        }
        if (s_colorblind_avail) {
            int changed = (apply_colorblind != s_colorblind_checked);
            s_colorblind_checked = apply_colorblind;
            s_pending_colorblind = apply_colorblind;
            if (changed) {
                HMODULE hZcb = GetModuleHandleA("zumacolorblind.dll");
                ZcbSetEnabledFn fn = hZcb ? (ZcbSetEnabledFn)(uintptr_t)GetProcAddress(hZcb, "ZCB_SetEnabled") : NULL;
                if (fn) fn(s_colorblind_checked);
                save_extra_option_key("ColorblindMode", s_colorblind_checked);
                logf_("Applied ColorblindMode -> %d", s_colorblind_checked);
            }
        }
    }
}

/* ------------------------------ Adaptive 3-D Visual Acceleration Hooks ------------------------------ */

static int __attribute__((thiscall)) hk_DDInterface_Init(void *dd_iface, HWND hwnd, int *param2)
{
    const uint32_t is3d_off = zuma_abi_is_vc80() ? 0x38u : 0x10u;
    if (dd_iface && !IsBadWritePtr((uint8_t *)dd_iface + is3d_off, 1)) {
        *((uint8_t *)dd_iface + is3d_off) = 0; /* Always keep DirectDraw surface in fast 2D RAM mode */
    }
    ZeoDDInitFn orig = (ZeoDDInitFn)(uintptr_t)s_hk_dd_init.trampoline;
    int rc = orig ? orig(dd_iface, hwnd, param2) : 0;
    if (dd_iface && !IsBadWritePtr((uint8_t *)dd_iface + is3d_off, 1)) {
        *((uint8_t *)dd_iface + is3d_off) = 0;
    }
    return rc;
}

static void __attribute__((thiscall)) hk_Set3DAccelerated(void *app, char enable, char reinit)
{
    (void)enable;
    ZeoSet3DAccelFn orig = (ZeoSet3DAccelFn)(uintptr_t)s_hk_set3d.trampoline;
    if (orig) orig(app, 0, reinit);
    if (app) {
        void *dd_iface = zhu_app_dd_iface(app);
        const uint32_t is3d_off = zuma_abi_is_vc80() ? 0x38u : 0x10u;
        if (dd_iface && !IsBadWritePtr((uint8_t *)dd_iface + is3d_off, 1)) {
            *((uint8_t *)dd_iface + is3d_off) = 0;
        }
    }
}

static uint8_t __attribute__((thiscall)) hk_Is3DAccelerated(void *app)
{
    uintptr_t ret = (uintptr_t)__builtin_return_address(0);
    if (s_visual3d_enabled && s_game_visual_hi && ret >= s_game_visual_lo && ret < s_game_visual_hi) {
        /* Guard vanilla Gun::DrawScaled from calling D3DInterface::BltTransformed with NULL mD3DInterface */
        if (s_gun_scaled_lo && ret >= s_gun_scaled_lo && ret < s_gun_scaled_lo + 0x1E0) {
            return 0;
        }
        return 1;
    }
    ZeoIs3DAccelFn orig = (ZeoIs3DAccelFn)(uintptr_t)s_hk_is3d.trampoline;
    return orig ? orig(app) : 0;
}

static void __attribute__((thiscall)) hk_DDImage_BltRotated(
    void *dst, void *src, float dst_x, float dst_y,
    const int *src_rect, const int *clip_rect, const int *color, int draw_mode,
    double angle, int rot_cx, int rot_cy)
{
    if (!dst || !src) return;
    if (zr_blt_rotated_scaled_to_dd(dst, src, dst_x, dst_y, src_rect, clip_rect,
                                    color, draw_mode, angle, rot_cx, rot_cy, 1.0f)) {
        return;
    }
    ZeoBltRotatedFn orig = (ZeoBltRotatedFn)(uintptr_t)s_hk_dd_bltrot.trampoline;
    if (orig) orig(dst, src, dst_x, dst_y, src_rect, clip_rect, color, draw_mode, angle, rot_cx, rot_cy);
}

static void __attribute__((thiscall)) hk_DDImage_BltRotated_VC80(
    void *dst, void *src, float dst_x, float dst_y,
    const int *src_rect, const int *clip_rect, const int *color, int draw_mode,
    double angle, float rot_cx, float rot_cy)
{
    if (!dst || !src) return;
    if (zr_blt_rotated_scaled_to_dd(dst, src, dst_x, dst_y, src_rect, clip_rect,
                                    color, draw_mode, angle, (int)lroundf(rot_cx), (int)lroundf(rot_cy), 1.0f)) {
        return;
    }
    ZeoBltRotatedVC80Fn orig = (ZeoBltRotatedVC80Fn)(uintptr_t)s_hk_dd_bltrot.trampoline;
    if (orig) orig(dst, src, dst_x, dst_y, src_rect, clip_rect, color, draw_mode, angle, rot_cx, rot_cy);
}

static void __attribute__((thiscall)) hk_MemoryImage_BltRotated(
    void *dst, void *src, float dst_x, float dst_y,
    const int *src_rect, const int *clip_rect, const int *color, int draw_mode,
    double angle, int rot_cx, int rot_cy)
{
    if (!dst || !src) return;
    zr_blt_rotated_scaled_to_mem(dst, src, dst_x, dst_y, src_rect, clip_rect,
                                 color, draw_mode, angle, rot_cx, rot_cy, 1.0f);
}

static void __attribute__((thiscall)) hk_MemoryImage_BltRotated_VC80(
    void *dst, void *src, float dst_x, float dst_y,
    const int *src_rect, const int *clip_rect, const int *color, int draw_mode,
    double angle, float rot_cx, float rot_cy)
{
    if (!dst || !src) return;
    zr_blt_rotated_scaled_to_mem(dst, src, dst_x, dst_y, src_rect, clip_rect,
                                 color, draw_mode, angle, (int)lroundf(rot_cx), (int)lroundf(rot_cy), 1.0f);
}

static int eo_clip_stretch_vc80(const int dst_rect[4], const int src_rect[4], const int *clip_rect,
                                int out_dst[4], double out_src[4])
{
    if (!dst_rect || !src_rect || dst_rect[2] <= 0 || dst_rect[3] <= 0 || src_rect[2] <= 0 || src_rect[3] <= 0) {
        return 0;
    }
    int dx = dst_rect[0], dy = dst_rect[1], dw = dst_rect[2], dh = dst_rect[3];
    double sx = (double)src_rect[0], sy = (double)src_rect[1];
    double sw = (double)src_rect[2], sh = (double)src_rect[3];
    if (clip_rect) {
        int cx0 = clip_rect[0], cy0 = clip_rect[1];
        int cx1 = cx0 + clip_rect[2], cy1 = cy0 + clip_rect[3];
        int nx0 = (dx > cx0) ? dx : cx0;
        int ny0 = (dy > cy0) ? dy : cy0;
        int nx1 = ((dx + dw) < cx1) ? (dx + dw) : cx1;
        int ny1 = ((dy + dh) < cy1) ? (dy + dh) : cy1;
        if (nx1 <= nx0 || ny1 <= ny0) return 0;
        if (nx0 != dx || nx1 != dx + dw) {
            double scale_x = sw / (double)dw;
            sx += (double)(nx0 - dx) * scale_x;
            sw = (double)(nx1 - nx0) * scale_x;
            dx = nx0;
            dw = nx1 - nx0;
        }
        if (ny0 != dy || ny1 != dy + dh) {
            double scale_y = sh / (double)dh;
            sy += (double)(ny0 - dy) * scale_y;
            sh = (double)(ny1 - ny0) * scale_y;
            dy = ny0;
            dh = ny1 - ny0;
        }
    }
    out_dst[0] = dx; out_dst[1] = dy; out_dst[2] = dw; out_dst[3] = dh;
    out_src[0] = sx; out_src[1] = sy; out_src[2] = sw; out_src[3] = sh;
    return 1;
}

static void __attribute__((thiscall)) hk_DDImage_StretchBlt(
    void *dst, void *src, const int *dst_rect, const double *src_rect,
    const int *color, int draw_mode, uint8_t fast_stretch)
{
    if (!dst || !src || !dst_rect || !src_rect) return;
    if (zr_stretch_blt_to_dd(dst, src, dst_rect, src_rect, color, draw_mode, fast_stretch != 0)) {
        return;
    }
    ZeoStretchBltFn orig = (ZeoStretchBltFn)(uintptr_t)s_hk_dd_stretch.trampoline;
    if (orig) orig(dst, src, dst_rect, src_rect, color, draw_mode, fast_stretch);
}

static void __attribute__((thiscall)) hk_DDImage_StretchBlt_VC80(
    void *dst, void *src, const int *dst_rect, const int *src_rect, const int *clip_rect,
    const int *color, int draw_mode, uint8_t fast_stretch)
{
    if (!dst || !src || !dst_rect || !src_rect) return;
    int cdst[4];
    double dsrc[4];
    if (!eo_clip_stretch_vc80(dst_rect, src_rect, clip_rect, cdst, dsrc)) return;
    if (zr_stretch_blt_to_dd(dst, src, cdst, dsrc, color, draw_mode, fast_stretch != 0)) {
        return;
    }
    ZeoStretchBltVC80Fn orig = (ZeoStretchBltVC80Fn)(uintptr_t)s_hk_dd_stretch.trampoline;
    if (orig) orig(dst, src, dst_rect, src_rect, clip_rect, color, draw_mode, fast_stretch);
}

static void __attribute__((thiscall)) hk_MemoryImage_StretchBlt(
    void *dst, void *src, const int *dst_rect, const double *src_rect,
    const int *color, int draw_mode, uint8_t fast_stretch)
{
    if (!dst || !src || !dst_rect || !src_rect) return;
    zr_stretch_blt_to_mem(dst, src, dst_rect, src_rect, color, draw_mode, fast_stretch != 0);
}

static void __attribute__((thiscall)) hk_MemoryImage_StretchBlt_VC80(
    void *dst, void *src, const int *dst_rect, const int *src_rect, const int *clip_rect,
    const int *color, int draw_mode, uint8_t fast_stretch)
{
    if (!dst || !src || !dst_rect || !src_rect) return;
    int cdst[4];
    double dsrc[4];
    if (!eo_clip_stretch_vc80(dst_rect, src_rect, clip_rect, cdst, dsrc)) return;
    zr_stretch_blt_to_mem(dst, src, cdst, dsrc, color, draw_mode, fast_stretch != 0);
}

static void __attribute__((thiscall)) hk_Gun_DrawScaled(void *gun, void *g, float scale)
{
    const int vc80 = zuma_abi_is_vc80();
    ZeoGunDrawScaledFn orig = (ZeoGunDrawScaledFn)(uintptr_t)s_hk_gun_scaled.trampoline;
    if (!gun || !g || scale <= 0.001f || IsBadReadPtr(gun, 0x58) || IsBadReadPtr(g, vc80 ? 0x30u : 0x20u)) {
        if (orig) orig(gun, g, scale);
        return;
    }

    void *baked_img = *(void * const *)((const uint8_t *)gun + 0x4C);
    void *dst_img   = *(void * const *)((const uint8_t *)g + 0x04);
    float cur_angle   = *(const float *)((const uint8_t *)gun + 0x04);
    float baked_angle = *(const float *)((const uint8_t *)gun + 0x50);
    int need_rot = (fabsf(cur_angle - baked_angle) > 0.005f) ? 1 : 0;

    if (!baked_img || !dst_img || (!s_visual3d_enabled && !need_rot)) {
        if (orig) orig(gun, g, scale);
        return;
    }

    int sw = zhu_img_width(baked_img);
    int sh = zhu_img_height(baked_img);
    if (sw <= 0 || sh <= 0) return;

    int src_rect[4] = { 0, 0, sw, sh };
    int cx = sw / 2;
    int cy = sh / 2;
    const int *clip_rect = zhu_gfx_clip_rect(g);
    int gx_i = 0, gy_i = 0;
    zhu_gfx_trans_xy(g, &gx_i, &gy_i);
    float gx = (float)gx_i, gy = (float)gy_i;
    float px = gx + (float)(*(const int *)((const uint8_t *)gun + 0x08) - cx);
    float py = gy + (float)(*(const int *)((const uint8_t *)gun + 0x0C) - cy);
    double rot = (double)(cur_angle - baked_angle);
    int is_dd = zhu_is_ddimage(dst_img, logf_);

    if (s_visual3d_enabled) {
        static const int shadow_color[4] = { 0, 0, 0, 0x60 };
        float sh_x = px - (scale - 1.0f) * 50.0f;
        float sh_y = py + (scale - 1.0f) * 100.0f;
        if (is_dd) {
            zr_blt_rotated_scaled_to_dd(dst_img, baked_img, sh_x, sh_y, src_rect, clip_rect,
                                        shadow_color, 0, rot, cx, cy, scale);
        } else {
            zr_blt_rotated_scaled_to_mem(dst_img, baked_img, sh_x, sh_y, src_rect, clip_rect,
                                         shadow_color, 0, rot, cx, cy, scale);
        }
    }

    static const int white_color[4] = { 255, 255, 255, 255 };
    if (is_dd) {
        zr_blt_rotated_scaled_to_dd(dst_img, baked_img, px, py, src_rect, clip_rect,
                                    white_color, 0, rot, cx, cy, scale);
    } else {
        zr_blt_rotated_scaled_to_mem(dst_img, baked_img, px, py, src_rect, clip_rect,
                                     white_color, 0, rot, cx, cy, scale);
    }
}

/* ------------------------------ Initialization ------------------------------ */

static void *resolve_rel_call(const uint8_t *call_insn)
{
    if (!call_insn || call_insn[0] != 0xE8) return NULL;
    int32_t rel = 0;
    memcpy(&rel, call_insn + 1, 4);
    return (void *)(call_insn + 5 + (intptr_t)rel);
}

static void init_hooks(void)
{
    const int vc80 = zuma_abi_is_vc80();
    const int is_stm = zuma_abi_is_steam();
    const uint32_t ed = zuma_abi_edition();

    s_fn_op_new        = (ZeoOpNewFn)(uintptr_t)zhu_get_operator_new(logf_);
    s_fn_dd_ctor       = (ZeoDDImgCtorFn)(uintptr_t)zhu_get_ddimage_ctor(logf_);
    if (!vc80) {
        s_fn_make_cb   = (ZeoMakeCheckboxFn)(uintptr_t)zhu_find_unique_pattern(
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 51 53 56 8B 35",
            "MakeCheckbox", logf_);
    }
    s_fn_draw_cb_text  = (ZeoDrawCbTextFn)(uintptr_t)zhu_find_unique_pattern(
        vc80
        ? "55 8B EC 83 EC 14 53 8B 5D 08 56 57 8B 7D 10 8B 47 38 03 47 30"
        : "55 8B EC 83 EC 14 8B 45 10 8B 50 08 53 56",
        "DrawCheckboxText", logf_);
    s_fn_widget_layout = (ZeoWidgetLayoutFn)(uintptr_t)zhu_find_unique_pattern(
        vc80
        ? "83 EC 18 8B 44 24 20 8B D1 3B 42 14 8B 48 30"
        : "55 8B EC 83 EC 18 8B 45 0C 8B D1 8B 48 10",
        "Widget::Layout", logf_);
    if (!vc80) {
        s_fn_mgr_add = (ZeoMgrWidgetFn)(uintptr_t)zhu_find_unique_pattern(
            "55 8B EC 56 8B F1 8B 4E 34 8B C1 85 C0 74 02 8B 00 3B C1 57 74 12",
            "WidgetManager::AddWidget", logf_);
        s_fn_mgr_rem = (ZeoMgrWidgetFn)(uintptr_t)zhu_find_unique_pattern(
            "55 8B EC 56 57 8B F9 8B 47 34 8B C8 85 C9 75 04 33 F6 EB 02 8B 31 3B F0",
            "WidgetManager::RemoveWidget", logf_);
    }
    s_fn_set_color     = (ZeoSetColorFn)(uintptr_t)zhu_find_unique_pattern(
        vc80
        ? "8B 44 24 04 8B 10 89 51 30 8B 50 04 89 51 34"
        : "55 8B EC 8B 45 08 8B 10 83 C1 20 89 11",
        "Graphics::SetColor", logf_);

    if (s_fn_draw_cb_text) {
        const uint8_t *dcb = (const uint8_t *)s_fn_draw_cb_text;
        if (vc80) {
            const uint8_t *sliv = zhu_find_pattern_in_range(dcb + 0x48, 0x38, "8B 1D ?? ?? ?? 00 83 EE 05");
            if (sliv) s_p_img_sliver = *(void ***)(sliv + 2);
            const uint8_t *cap = zhu_find_pattern_in_range(dcb + 0x98, 0x48, "8B 15 ?? ?? ?? 00 83 C0 1D");
            if (cap) s_p_img_cap = *(void ***)(cap + 2);
        } else {
            const uint8_t *sliv = zhu_find_pattern_in_range(dcb + 0x35, 0x30, "8B 15 ?? ?? ?? 00 83 C3 05");
            if (sliv) s_p_img_sliver = *(void ***)(sliv + 2);
            const uint8_t *cap = zhu_find_pattern_in_range(dcb + 0x90, 0x40, "8B 15 ?? ?? ?? 00 83 C1 1D");
            if (cap) s_p_img_cap = *(void ***)(cap + 2);
        }
    }

    uint8_t *p_ctor = (uint8_t *)zhu_find_unique_pattern(
        vc80
        ? "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 78 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B F1 89 75 EC 33 DB 38 5D 08 BA"
        : "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 78 8A 45 08 53 56 33 DB",
        "OptionsDialog::Ctor", logf_);
    void *p_cb_chk = NULL;
    if (!vc80) {
        p_cb_chk = zhu_find_unique_pattern(
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC FC 00 00 00 8B 45",
            "OptionsDialog::CheckboxChecked", logf_);
    }

    if (p_ctor) {
        zhu_install_trampoline(&s_hk_opt_ctor, p_ctor, 5,
                               (void *)(uintptr_t)hk_OptionsDialog_Ctor, "OptionsDialog::Ctor", logf_);

        if (vc80) {
            const uint8_t *vt_store = zhu_find_pattern_in_range(p_ctor + 0x120, 0xA0, "C7 06 ?? ?? ?? 00 C7 86 88 00 00 00");
            if (vt_store) {
                uintptr_t *vtbl = *(uintptr_t **)(vt_store + 2);
                if (vtbl && !IsBadReadPtr(vtbl, 42 * sizeof(void *))) {
                    void *p_add    = (void *)vtbl[20];
                    void *p_rem    = (void *)vtbl[21];
                    void *p_draw   = (void *)vtbl[26];
                    void *p_resize = (void *)vtbl[40];
                    void *p_dtor   = NULL;
                    const uint8_t *sdel = (const uint8_t *)vtbl[0];
                    const uint8_t *ecall = zhu_find_pattern_in_range(sdel, 0x20, "E8 ?? ?? ?? ??");
                    if (ecall) p_dtor = resolve_rel_call(ecall);

                    if (p_dtor)   zhu_install_trampoline(&s_hk_opt_dtor,   p_dtor,   5, (void *)(uintptr_t)hk_OptionsDialog_Dtor,               "OptionsDialog::Dtor",   logf_);
                    if (p_add)    zhu_install_trampoline(&s_hk_opt_add,    p_add,    7, (void *)(uintptr_t)hk_OptionsDialog_AddedToManager,     "OptionsDialog::AddMgr", logf_);
                    if (p_rem)    zhu_install_trampoline(&s_hk_opt_rem,    p_rem,    7, (void *)(uintptr_t)hk_OptionsDialog_RemovedFromManager, "OptionsDialog::RemMgr", logf_);
                    if (p_resize) zhu_install_trampoline(&s_hk_opt_resize, p_resize, 6, (void *)(uintptr_t)hk_OptionsDialog_Resize,             "OptionsDialog::Resize", logf_);
                    if (p_draw)   zhu_install_trampoline(&s_hk_opt_draw,   p_draw,   5, (void *)(uintptr_t)hk_OptionsDialog_Draw,               "OptionsDialog::Draw",   logf_);
                }
                if (vt_store[26] == 0xC7 && vt_store[27] == 0x07) {
                    uintptr_t *cbl_vt = *(uintptr_t **)(vt_store + 28);
                    if (cbl_vt && !IsBadReadPtr(cbl_vt, sizeof(void *))) {
                        p_cb_chk = (void *)cbl_vt[0];
                    }
                }
            }
            const uint8_t *mk_hit = zhu_find_pattern_in_range(p_ctor + 0x240, 0x90, "89 86 64 01 00 00 E8");
            if (mk_hit) s_fn_make_cb = (ZeoMakeCheckboxFn)(uintptr_t)resolve_rel_call(mk_hit + 6);
        } else {
            const uint8_t *vt_store = zhu_find_pattern_in_range(p_ctor + 0x100, 0x120, "C7 06 ?? ?? ?? 00 C7 46 58");
            if (vt_store) {
                uintptr_t *vtbl = *(uintptr_t **)(vt_store + 2);
                if (vtbl && !IsBadReadPtr(vtbl, 0x48)) {
                    void *p_add    = (void *)vtbl[1];
                    void *p_rem    = (void *)vtbl[2];
                    void *p_resize = (void *)vtbl[13];
                    void *p_draw   = (void *)vtbl[16];
                    void *p_dtor   = NULL;
                    const uint8_t *sdel = (const uint8_t *)vtbl[0];
                    const uint8_t *ecall = zhu_find_pattern_in_range(sdel, 0x20, "E8 ?? ?? ?? ??");
                    if (ecall) p_dtor = resolve_rel_call(ecall);

                    if (p_dtor)   zhu_install_trampoline(&s_hk_opt_dtor,   p_dtor,   5, (void *)(uintptr_t)hk_OptionsDialog_Dtor,               "OptionsDialog::Dtor",   logf_);
                    if (p_add)    zhu_install_trampoline(&s_hk_opt_add,    p_add,    5, (void *)(uintptr_t)hk_OptionsDialog_AddedToManager,     "OptionsDialog::AddMgr", logf_);
                    if (p_rem)    zhu_install_trampoline(&s_hk_opt_rem,    p_rem,    5, (void *)(uintptr_t)hk_OptionsDialog_RemovedFromManager, "OptionsDialog::RemMgr", logf_);
                    if (p_resize) zhu_install_trampoline(&s_hk_opt_resize, p_resize, 6, (void *)(uintptr_t)hk_OptionsDialog_Resize,             "OptionsDialog::Resize", logf_);
                    if (p_draw)   zhu_install_trampoline(&s_hk_opt_draw,   p_draw,   5, (void *)(uintptr_t)hk_OptionsDialog_Draw,               "OptionsDialog::Draw",   logf_);
                }
            }
        }
    }

    if (p_cb_chk) {
        zhu_install_trampoline(&s_hk_opt_cb_checked, p_cb_chk, 5,
                               (void *)(uintptr_t)hk_OptionsDialog_CheckboxChecked, "OptionsDialog::CheckboxChecked", logf_);
    }

    void *p_finish_opt = zhu_find_unique_pattern(
        vc80
        ? "55 8B EC 51 56 8B F1 8B 06 8B 90 ?? 01 00 00 57 6A 00 FF D2 8B F8 85 FF"
        : "55 8B EC 51 56 57 8B F1 8B 06 6A 00 FF 90 D8 00 00 00 8B F8 85 FF 74 ?? 8A 45 08 84 C0",
        "ZumaApp::FinishOptionsDialog", logf_);
    if (p_finish_opt) {
        zhu_install_trampoline(&s_hk_finish_opt, p_finish_opt, vc80 ? 5 : 6,
                               (void *)(uintptr_t)hk_FinishOptionsDialog, "ZumaApp::FinishOptionsDialog", logf_);
    }

    if (s_fn_draw_cb_text) {
        zhu_install_trampoline(&s_hk_draw_cb_text, (void *)(uintptr_t)s_fn_draw_cb_text, 6,
                               (void *)(uintptr_t)hk_DrawCheckboxText, "DrawCheckboxText", logf_);
    }

    void *p_rot_pivot = NULL;
    if (vc80) {
        static const char *const k_rot_pats[] = {
            "55 8B EC 83 E4 C0 8B C1 D9 40 08 83 EC 34",
            "8B C1 D9 40 08 83 EC 10 D8 44 24 18"
        };
        p_rot_pivot = zhu_find_first_pattern_any(k_rot_pats, 2, "Graphics::DrawImageRotatedPivot", logf_);
    } else {
        p_rot_pivot = zhu_find_unique_pattern(
            "55 8B EC 83 EC 10 8B C1 DB 40 08 53 56 8B 75 24",
            "Graphics::DrawImageRotatedPivot", logf_);
    }
    void *p_gun_scaled = zhu_find_unique_pattern(
        vc80
        ? "55 8B EC 83 EC 50 53 56 8B F1 8B 5E 4C 8B 4B 24 8B C1 99 2B C2 57 8B F8"
        : "55 8B EC 83 EC 50 53 56 8B F1 8B 5E 4C 8B 4B 04 8B C1 99 2B C2 57 8B F8",
        "Gun::DrawScaled", logf_);
    void *p_dd_init = NULL;
    if (vc80) {
        static const char *const k_dd_init_pats[] = {
            /* Steam VC80 DDInterface::Init @ 0x00401B90 (ret 8) */
            "6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 24 01 00 00 53 55 56 57",
            /* PopCap/GDrive VC80 DDInterface::Init @ 0x004797D0 (ret 8) */
            "6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 2C 01 00 00 53 55 56 57 A1 ?? ?? ?? ?? 33 C4 50 8D 84 24 40 01 00 00 64 A3 00 00 00 00 8B F1 8D 5E 3C"
        };
        p_dd_init = zhu_find_first_pattern_any(k_dd_init_pats, 2, "DDInterface::Init", logf_);
    } else {
        p_dd_init = zhu_find_unique_pattern(
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC 14 01 00 00 53 56",
            "DDInterface::Init", logf_);
    }
    void *p_set3d = zhu_find_unique_pattern(
        vc80
        ? "8B 44 24 04 ?? 8B ?? 38 ?? 70 03 00 00 74"
        : "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 70 53 8A 5D 08 56",
        "SexyAppBase::Set3DAccelerated", logf_);
    void *p_is3d = zhu_find_unique_pattern(
        vc80
        ? "8B 81 6C 03 00 00 8A 40 38 C3"
        : "8B 81 1C 03 00 00 8A 40 10 C3",
        "SexyAppBase::Is3DAccelerated", logf_);

    void *p_dd_bltrot = NULL, *p_mem_bltrot = NULL, *p_dd_stretch = NULL, *p_mem_stretch = NULL;
    int dd_rot_steal = 9, mem_rot_steal = 9, dd_st_steal = 5, mem_st_steal = 6;
    if (vc80) {
        uintptr_t dd_vt_addr = 0;
        zhu_get_ddimage_dtor_and_vtbl(NULL, &dd_vt_addr, logf_);
        if (dd_vt_addr && !IsBadReadPtr((const void *)dd_vt_addr, 13 * sizeof(void *))) {
            p_dd_bltrot  = ((void **)dd_vt_addr)[11];
            p_dd_stretch = ((void **)dd_vt_addr)[12];
            dd_rot_steal = 6;
            if (p_dd_stretch && !IsBadReadPtr(p_dd_stretch, 1)) {
                dd_st_steal = (((const uint8_t *)p_dd_stretch)[0] == 0x6A) ? 7 : 6;
            }
        }
        if (s_fn_dd_ctor && !IsBadReadPtr((const void *)s_fn_dd_ctor, 0x38)) {
            const uint8_t *dc = (const uint8_t *)(uintptr_t)s_fn_dd_ctor;
            const uint8_t *mi_call = zhu_find_pattern_in_range(dc + 0x15, 0x24, "E8 ?? ?? ?? ??");
            if (mi_call) {
                const uint8_t *mi_ctor = (const uint8_t *)resolve_rel_call(mi_call);
                if (mi_ctor && !IsBadReadPtr(mi_ctor, 0x50)) {
                    const uint8_t *mvt_ins = zhu_find_pattern_in_range(mi_ctor, 0x50, "C7 06 ?? ?? ?? 00");
                    if (mvt_ins) {
                        void **mi_vt = *(void ***)(mvt_ins + 2);
                        if (mi_vt && !IsBadReadPtr(mi_vt, 13 * sizeof(void *))) {
                            p_mem_bltrot  = mi_vt[11];
                            p_mem_stretch = mi_vt[12];
                            mem_rot_steal = 6;
                            if (p_mem_stretch && !IsBadReadPtr(p_mem_stretch, 1)) {
                                mem_st_steal = (((const uint8_t *)p_mem_stretch)[0] == 0x83) ? 5 : 6;
                            }
                        }
                    }
                }
            }
        }
    } else {
        p_dd_bltrot = zhu_find_unique_pattern(
            "55 8B EC 81 EC A4 00 00 00 53 56 8B F1 8A 46 4C 84 C0 57 89 75 DC 0F 85 FA 14 00 00",
            "DDImage::BltRotated", logf_);
        p_mem_bltrot = zhu_find_unique_pattern(
            "55 8B EC 81 EC 80 00 00 00 8B 45 30 53 8B 5D 14 56 8B 75 08 57 50 8B 45 28 8B F9 8B 4D 2C",
            "MemoryImage::BltRotated", logf_);
        p_dd_stretch = zhu_find_unique_pattern(
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC 20 01 00 00 53 56",
            "DDImage::StretchBlt", logf_);
        if (!p_dd_stretch) {
            uintptr_t dd_vt_addr = 0;
            zhu_get_ddimage_dtor_and_vtbl(NULL, &dd_vt_addr, logf_);
            if (dd_vt_addr && !IsBadReadPtr((const void *)dd_vt_addr, 10 * sizeof(void *))) {
                void *cand = ((void **)dd_vt_addr)[9];
                if (cand && !IsBadReadPtr(cand, 5)) {
                    const uint8_t *b = (const uint8_t *)cand;
                    if ((b[0] == 0x55 && b[1] == 0x8B && b[2] == 0xEC && b[3] == 0x6A && b[4] == 0xFF) ||
                        b[0] == 0xE9) {
                        p_dd_stretch = cand;
                    }
                }
            }
        }
        p_mem_stretch = zhu_find_unique_pattern(
            "55 8B EC 8A 45 1C 84 C0 74 1D 8B 45 18 8B 55 14 50 8B 45 10 52 8B 55 0C",
            "MemoryImage::StretchBlt", logf_);
    }

    uintptr_t exe_base = (uintptr_t)GetModuleHandleA(NULL);
    if (is_stm) {
        s_game_visual_lo = p_gun_scaled ? ((uintptr_t)p_gun_scaled - 0x5000u) : 0u;
        s_game_visual_hi = p_finish_opt ? ((uintptr_t)p_finish_opt + 0x8000u) : 0u;
    } else if (ed == ZUMA_ED_VC80_POPCAP) {
        s_game_visual_lo = exe_base + 0x1000u;
        s_game_visual_hi = s_fn_set_color ? (uintptr_t)s_fn_set_color : 0u;
    } else {
        s_game_visual_lo = exe_base + 0x1000u;
        s_game_visual_hi = p_rot_pivot ? (uintptr_t)p_rot_pivot : 0u;
    }
    s_gun_scaled_lo  = (uintptr_t)p_gun_scaled;

    /* Install hooks safely: keep DirectDraw mIs3D = 0 before enabling Visual3D & blitter hooks */
    if (p_dd_init) {
        zhu_install_trampoline(&s_hk_dd_init, p_dd_init, vc80 ? 7 : 5,
                               (void *)(uintptr_t)hk_DDInterface_Init, "DDInterface::Init", logf_);
    }
    if (p_set3d) {
        zhu_install_trampoline(&s_hk_set3d, p_set3d, 5,
                               (void *)(uintptr_t)hk_Set3DAccelerated, "SexyAppBase::Set3DAccelerated", logf_);
    }
    if (p_dd_bltrot) {
        zhu_install_trampoline(&s_hk_dd_bltrot, p_dd_bltrot, dd_rot_steal,
                               vc80 ? (void *)(uintptr_t)hk_DDImage_BltRotated_VC80 : (void *)(uintptr_t)hk_DDImage_BltRotated,
                               "DDImage::BltRotated", logf_);
    }
    if (p_mem_bltrot) {
        zhu_install_trampoline(&s_hk_mem_bltrot, p_mem_bltrot, mem_rot_steal,
                               vc80 ? (void *)(uintptr_t)hk_MemoryImage_BltRotated_VC80 : (void *)(uintptr_t)hk_MemoryImage_BltRotated,
                               "MemoryImage::BltRotated", logf_);
    }
    if (p_dd_stretch) {
        zhu_install_trampoline(&s_hk_dd_stretch, p_dd_stretch, dd_st_steal,
                               vc80 ? (void *)(uintptr_t)hk_DDImage_StretchBlt_VC80 : (void *)(uintptr_t)hk_DDImage_StretchBlt,
                               "DDImage::StretchBlt", logf_);
    }
    if (p_mem_stretch) {
        zhu_install_trampoline(&s_hk_mem_stretch, p_mem_stretch, mem_st_steal,
                               vc80 ? (void *)(uintptr_t)hk_MemoryImage_StretchBlt_VC80 : (void *)(uintptr_t)hk_MemoryImage_StretchBlt,
                               "MemoryImage::StretchBlt", logf_);
    }
    if (p_gun_scaled) {
        zhu_install_trampoline(&s_hk_gun_scaled, p_gun_scaled, 6,
                               (void *)(uintptr_t)hk_Gun_DrawScaled, "Gun::DrawScaled", logf_);
    }
    if (p_is3d && s_game_visual_hi > s_game_visual_lo) {
        zhu_install_trampoline(&s_hk_is3d, p_is3d, 6,
                               (void *)(uintptr_t)hk_Is3DAccelerated, "SexyAppBase::Is3DAccelerated", logf_);
    }

    ZEO_BlitterDetours[0] = (uintptr_t)hk_DDImage_BltRotated;
    ZEO_BlitterDetours[1] = (uintptr_t)hk_MemoryImage_BltRotated;
    ZEO_BlitterDetours[2] = (uintptr_t)hk_DDImage_StretchBlt;
    ZEO_BlitterDetours[3] = (uintptr_t)hk_MemoryImage_StretchBlt;
    ZEO_BlitterDetours[4] = (uintptr_t)hk_Gun_DrawScaled;
    ZEO_BlitterDetours[5] = (uintptr_t)hk_DDImage_BltRotated_VC80;
    ZEO_BlitterDetours[6] = (uintptr_t)hk_MemoryImage_BltRotated_VC80;
    ZEO_BlitterDetours[7] = (uintptr_t)hk_DDImage_StretchBlt_VC80;
    ZEO_BlitterDetours[8] = (uintptr_t)hk_MemoryImage_StretchBlt_VC80;
    ZEO_BlitterDetours[9] = 0u;

    refresh_config_and_push_targets(1);
    logf_("zumaextraoption.dll active (Visual3D=%d, SIMD=%s)",
          s_visual3d_enabled, zr_has_sse2() ? "SSE2" : "ScalarFixedPoint");
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        init_hooks();
    } else if (reason == DLL_PROCESS_DETACH && reserved == NULL) {
        zhu_uninstall_trampoline(&s_hk_is3d);
        zhu_uninstall_trampoline(&s_hk_gun_scaled);
        zhu_uninstall_trampoline(&s_hk_mem_stretch);
        zhu_uninstall_trampoline(&s_hk_dd_stretch);
        zhu_uninstall_trampoline(&s_hk_mem_bltrot);
        zhu_uninstall_trampoline(&s_hk_dd_bltrot);
        zhu_uninstall_trampoline(&s_hk_set3d);
        zhu_uninstall_trampoline(&s_hk_dd_init);
        zhu_uninstall_trampoline(&s_hk_draw_cb_text);
        zhu_uninstall_trampoline(&s_hk_finish_opt);
        zhu_uninstall_trampoline(&s_hk_opt_cb_checked);
        zhu_uninstall_trampoline(&s_hk_opt_draw);
        zhu_uninstall_trampoline(&s_hk_opt_resize);
        zhu_uninstall_trampoline(&s_hk_opt_rem);
        zhu_uninstall_trampoline(&s_hk_opt_add);
        zhu_uninstall_trampoline(&s_hk_opt_dtor);
        zhu_uninstall_trampoline(&s_hk_opt_ctor);
        destroy_dd_image(&s_clone_cb.dst_img);
        destroy_dd_image(&s_clone_sliver.dst_img);
        destroy_dd_image(&s_clone_cap.dst_img);
    }
    return TRUE;
}
