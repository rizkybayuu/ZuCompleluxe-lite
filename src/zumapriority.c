/* zumapriority.c - Unified Priority 0..20 Layer & Earthquake Bake Engine
 *
 * Manages Priority 0..20 across:
 *   1. XML Sprites & Cutouts (<Sprite>, <Cutout>, Earthquake Bake)
 *   2. Curve Balls, Shadows, and Path Sparkles (BallDrawerExt & ExtSparkles)
 *
 * Modular hybrid DLL: zero hardcoded virtual addresses (100% AOB resolution).
 * Composes cleanly with zumablends.dll (33 Affinity blend modes) and
 * zumawebpplayer.dll (animated WebP sprites/cutouts).
 */
#define ZPR_BUILD
#include <windows.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdbool.h>
#include <math.h>
#include "zumapriority.h"
#include "zuma_hook_util.h"

#define THISCALL __attribute__((thiscall))

typedef void (THISCALL *ListCtorFn)(void *self);
typedef void (THISCALL *ListDtorFn)(void *self);
typedef void (THISCALL *DrawXmlFn)(void *self, void *g, int prio);
typedef void (THISCALL *DrawBallLayerFn)(void *self, void *g, int prio);
typedef void (THISCALL *BallDrawShadowFn)(void *this_ball, void *graphics);
typedef void (THISCALL *BallDrawFn)(void *this_ball, void *graphics);
typedef void (THISCALL *GraphicsDrawImageCelFn)(void *g, void *img, int x, int y, int cel);
typedef void (THISCALL *TransitionDrawGunFn)(void *tr, void *g);
typedef void (__stdcall *ZBLResetCacheFn)(void);

typedef struct Slot {
    uint32_t pad;
    uint32_t proxy;
    uint32_t head;
    uint32_t size;
} Slot;

typedef struct Set {
    void *holemgr;
    Slot  slot[ZPR_NSLOTS];
} Set;

typedef char zpr_static_assert_slot[(sizeof(Slot) == 16) ? 1 : -1];

#define ZPR_MAX_SETS 8
static Set g_sets[ZPR_MAX_SETS];
static int g_evict = 0;
static ZPR_Sites g_sites = {0};

static int s_level_log_count = 0;
static int s_logged_state_s1 = 0;
static int s_logged_state_s3 = 0;
static int s_logged_state_s4 = 0;
static int s_last_logged_state = -1;
static int s_state_change_count = 0;
static int s_draw_high_log_count[16] = {0};
static int s_draw_low_log_count[16] = {0};
static int s_draw_bake_log_count = 0;

static FILE *open_priority_log(void)
{
    char logpath[MAX_PATH];
    DWORD len = GetModuleFileNameA(NULL, logpath, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        char *slash = strrchr(logpath, '\\');
        if (slash && (size_t)(slash + 1 - logpath) + sizeof("zumatest.log") <= MAX_PATH) {
            strcpy(slash + 1, "zumatest.log");
            if (GetFileAttributesA(logpath) != INVALID_FILE_ATTRIBUTES) {
                return fopen(logpath, "a");
            }
        }
    }
    if (GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES) {
        return fopen("zumatest.log", "a");
    }
    return NULL;
}

static void logf_(const char *fmt, ...)
{
    if (s_level_log_count >= 50) return;
    FILE *f = open_priority_log();
    if (!f) return;
    s_level_log_count++;
    if (s_level_log_count == 50) {
        fprintf(f, "[%8lu][Priority] Level log line limit reached (50).\n", (unsigned long)GetTickCount());
        fclose(f);
        return;
    }
    fprintf(f, "[%8lu][Priority] ", (unsigned long)GetTickCount());
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

/* ------------------------------ Image/Cutout Set Lifecycle ------------------------------ */

static void ensure_sites_resolved(void)
{
    static int s_resolved = 0;
    if (s_resolved) return;
    s_resolved = 1;

    if (!g_sites.xml_draw) {
        void *p_xml_call = zhu_find_unique_pattern("8B 4D 0C 53 57 E8 ?? ?? ?? ?? 8B 4D 10 53 57 E8", "BallDrawer::Draw->xml_draw", logf_);
        if (p_xml_call) {
            int32_t rel = *(int32_t *)((char *)p_xml_call + 6);
            g_sites.xml_draw = (uint32_t)(uintptr_t)((char *)p_xml_call + 10 + rel);
        } else {
            void *p_xml = zhu_find_unique_pattern("55 8B EC 8B 45 0C 8D 04 40 8D 54 81 04 8B 45 08", "HoleMgr::DrawSpritesAndCutouts", logf_);
            if (p_xml) g_sites.xml_draw = (uint32_t)(uintptr_t)p_xml;
        }
    }

    const ZHU_GraphicsFns *gf = zhu_get_graphics_fns(logf_);
    if (!g_sites.draw_image && gf->draw_xy)         g_sites.draw_image    = (uint32_t)(uintptr_t)gf->draw_xy;
    if (!g_sites.set_draw_mode && gf->set_draw_mode) g_sites.set_draw_mode = (uint32_t)(uintptr_t)gf->set_draw_mode;

    if (!g_sites.list_ctor) {
        void *p_ctor = zhu_find_unique_pattern("56 8B F1 E8 B8 86 02 00 89 46 04 C7 46 08 00 00 00 00 8B C6 5E C3", "std::list::ctor", logf_);
        if (p_ctor) g_sites.list_ctor = (uint32_t)(uintptr_t)p_ctor;
    }

    if (!g_sites.list_dtor) {
        void *p_dtor = zhu_find_unique_pattern("55 8B EC 51 56 8B F1 8B 46 04 85 C0 75 04 33 C9 EB 02 8B 08 50 51 8D 45 FC 50 8B CE E8 8F EF FF FF", "std::list::dtor", logf_);
        if (p_dtor) {
            g_sites.list_dtor = (uint32_t)(uintptr_t)p_dtor;
            int32_t rel_erase = *(int32_t *)((char *)p_dtor + 0x1C + 1);
            g_sites.list_erase = (uint32_t)(uintptr_t)((char *)p_dtor + 0x1C + 5 + rel_erase);
        }
    }
}

static void set_create(Set *s, void *hm)
{
    ensure_sites_resolved();
    memset(s, 0, sizeof(*s));
    s->holemgr = hm;
    if (g_sites.list_ctor) {
        for (int i = 0; i < ZPR_NSLOTS; i++) {
            ((ListCtorFn)(uintptr_t)g_sites.list_ctor)(&s->slot[i].proxy);
        }
    }
    logf_("SetCreate: hm=%p", hm);
}

static void set_destroy(Set *s)
{
    if (!s || !s->holemgr) return;
    if (g_sites.list_dtor) {
        for (int i = 0; i < ZPR_NSLOTS; i++) {
            ((ListDtorFn)(uintptr_t)g_sites.list_dtor)(&s->slot[i].proxy);
        }
    }
    s->holemgr = NULL;
}

static void set_reset(Set *s)
{
    if (!s || !s->holemgr) return;
    if (g_sites.list_dtor && g_sites.list_ctor) {
        for (int i = 0; i < ZPR_NSLOTS; i++) {
            ((ListDtorFn)(uintptr_t)g_sites.list_dtor)(&s->slot[i].proxy);
            ((ListCtorFn)(uintptr_t)g_sites.list_ctor)(&s->slot[i].proxy);
        }
    }
}

static Set *find_set(void *hm, int create)
{
    if (!hm) return NULL;
    for (int i = 0; i < ZPR_MAX_SETS; i++) {
        if (g_sets[i].holemgr == hm) return &g_sets[i];
    }
    if (!create) return NULL;

    for (int i = 0; i < ZPR_MAX_SETS; i++) {
        if (!g_sets[i].holemgr) {
            set_create(&g_sets[i], hm);
            return &g_sets[i];
        }
    }

    int i = (g_evict++) % ZPR_MAX_SETS;
    set_destroy(&g_sets[i]);
    set_create(&g_sets[i], hm);
    return &g_sets[i];
}

static int has_zprio_section(void)
{
    static int s_checked = 0;
    static int s_has = 0;
    if (s_checked) return s_has;
    s_checked = 1;
    char *base = (char *)GetModuleHandleA(NULL);
    if (!base) return 0;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    for (WORD s = 0; s < nt->FileHeader.NumberOfSections; s++) {
        if (memcmp(sec[s].Name, ".zprio", 6) == 0) {
            s_has = 1;
            break;
        }
    }
    return s_has;
}

/* ------------------------------ Curve / BallDrawer / Sparkle 0..20 Engine ------------------------------ */

#define ZPR_MAX_BALLS_PER_LAYER 1024
#define ZPR_MAX_EXT_SPARKLES    1024
#define ZPR_NUM_LAYERS          21 /* 0..20 */

typedef struct {
    uint32_t ball_counts[ZPR_NUM_LAYERS];
    uint32_t shadow_counts[ZPR_NUM_LAYERS];
    void *balls[ZPR_NUM_LAYERS][ZPR_MAX_BALLS_PER_LAYER];
    void *shadows[ZPR_NUM_LAYERS][ZPR_MAX_BALLS_PER_LAYER];
} ZPR_BallDrawerExt;

typedef struct {
    float x, y;
    float vx, vy;
    int timer;
    int life;
    int color;
    int cel;
    int active;
} ExtSparkle;

static ZPR_BallDrawerExt g_ext_drawer;
static ExtSparkle g_ext_sparkles[ZPR_NUM_LAYERS][ZPR_MAX_EXT_SPARKLES];
static uint32_t   g_ext_sparkle_counts[ZPR_NUM_LAYERS];

static DrawBallLayerFn       s_fnCurveDrawBallLayer = NULL;
static BallDrawShadowFn      s_fnDrawShadow         = NULL;
static GraphicsDrawImageCelFn s_fnDrawImageCel      = NULL;
static void                **s_pSparkleImg          = NULL;

static void *s_sparkle_add_ret    = NULL;
static void *s_layer_buf_ret      = NULL;
static void *s_pCurveHolesRealRet = NULL;
static void *s_sparkle_update_ret = NULL;

static unsigned char *s_pReset         = NULL;
static unsigned char *s_pPushBall      = NULL;
static unsigned char *s_pPushShadow    = NULL;
static unsigned char *s_pDraw          = NULL;
static unsigned char *s_pSparkleAdd    = NULL;
static unsigned char *s_pLayerBuf      = NULL;
static unsigned char *s_pLoopByte      = NULL;
static unsigned char *s_pDrawHoles     = NULL;
static unsigned char *s_pSparkleUpdate = NULL;
static unsigned char *s_pS1LoopByte    = NULL;

static unsigned char s_orig_reset[18];
static unsigned char s_orig_pushball[5];
static unsigned char s_orig_pushshadow[5];
static unsigned char s_orig_draw[5];
static unsigned char s_orig_sparkleadd[11];
static unsigned char s_orig_layerbuf[6];
static unsigned char s_orig_drawholes[6];
static unsigned char s_orig_sparkleupdate[6];
static unsigned char s_orig_loop_byte = 0;
static unsigned char s_orig_s1_loop_byte = 0;
static bool s_curve_hooks_installed = false;

static void                *s_state5_revealed_hm     = NULL;
static TransitionDrawGunFn  s_fnState2OrigDrawGun    = NULL;
static TransitionDrawGunFn  s_fnState5OrigDrawGun    = NULL;
static TransitionDrawGunFn  s_fnState6OrigDrawFade   = NULL;
static unsigned char       *s_pState2Call            = NULL;
static unsigned char       *s_pState5Call            = NULL;
static unsigned char       *s_pState6Call            = NULL;
static unsigned char        s_orig_state2_call[5];
static unsigned char        s_orig_state5_call[5];
static unsigned char        s_orig_state6_call[5];

static void ClearExtSparkles(void) {
    memset(g_ext_sparkle_counts, 0, sizeof(g_ext_sparkle_counts));
    memset(g_ext_sparkles, 0, sizeof(g_ext_sparkles));
}

static void __cdecl ClearExtDrawer(ZPR_BallDrawerExt *drawer) {
    if (!drawer) return;
    memset(drawer->ball_counts, 0, sizeof(drawer->ball_counts));
    memset(drawer->shadow_counts, 0, sizeof(drawer->shadow_counts));
    ClearExtSparkles();
}

static void __cdecl AddExtSparkle(float x, float y, float vx, float vy, int prio, int life, int delay, int color) {
    if (prio < 0 || prio > ZPR_PRI_MAX) return;
    uint32_t cnt = g_ext_sparkle_counts[prio];
    if (cnt >= ZPR_MAX_EXT_SPARKLES) return;

    void *img = s_pSparkleImg ? *s_pSparkleImg : NULL;
    int cols = (img && !IsBadReadPtr(img, 0x20)) ? *(int *)((char *)img + 0x10) : 15;
    if (cols <= 0) cols = 15;
    if (life <= 0) life = cols * 2;

    if (img && !IsBadReadPtr(img, 0x20)) {
        int w = *(int *)((char *)img + 4);
        int h = *(int *)((char *)img + 8);
        x -= (float)((w / cols) / 2);
        y -= (float)(h / 2);
    }

    ExtSparkle *s = &g_ext_sparkles[prio][cnt];
    s->x = x; s->y = y; s->vx = vx; s->vy = vy;
    s->timer = -delay; s->life = life; s->color = color;
    s->cel = 0; s->active = 1;
    g_ext_sparkle_counts[prio] = cnt + 1;
}

static void __cdecl UpdateExtSparkles(void) {
    void *img = s_pSparkleImg ? *s_pSparkleImg : NULL;
    int cols = (img && !IsBadReadPtr(img, 0x20)) ? *(int *)((char *)img + 0x10) : 15;
    if (cols <= 0) cols = 15;

    for (int pri = ZPR_PRI_MIN; pri <= ZPR_PRI_MAX; pri++) {
        uint32_t count = g_ext_sparkle_counts[pri];
        if (count == 0) continue;
        uint32_t write_idx = 0;
        for (uint32_t i = 0; i < count; i++) {
            ExtSparkle *s = &g_ext_sparkles[pri][i];
            if (!s->active) continue;
            s->timer++;
            if (s->timer < 0) {
                g_ext_sparkles[pri][write_idx++] = *s;
                continue;
            }
            if (s->timer >= s->life) continue;
            s->cel = (s->timer / 2) % cols;
            s->x += s->vx;
            s->y += s->vy;
            g_ext_sparkles[pri][write_idx++] = *s;
        }
        g_ext_sparkle_counts[pri] = write_idx;
    }
}

static void __cdecl DrawExtSparkles(void *graphics, int prio) {
    if (!graphics || prio < ZPR_PRI_MIN || prio > ZPR_PRI_MAX) return;
    uint32_t count = g_ext_sparkle_counts[prio];
    if (count == 0) return;

    void *img = s_pSparkleImg ? *s_pSparkleImg : NULL;
    if (!img || !s_fnDrawImageCel) return;

    int prev_mode = *(int *)((char *)graphics + 0x44);
    *(int *)((char *)graphics + 0x44) = 1;

    uint8_t prev_colorize = *(uint8_t *)((char *)graphics + 0x48);
    *(uint8_t *)((char *)graphics + 0x48) = 1;

    uint32_t prev_color[4];
    memcpy(prev_color, (char *)graphics + 0x20, 16);

    for (uint32_t i = 0; i < count; i++) {
        ExtSparkle *s = &g_ext_sparkles[prio][i];
        if (!s->active || s->timer < 0) continue;

        uint32_t c = (uint32_t)s->color;
        uint32_t col[4];
        col[0] = (c >> 16) & 0xFF;
        col[1] = (c >> 8) & 0xFF;
        col[2] = c & 0xFF;
        col[3] = (c >> 24) ? ((c >> 24) & 0xFF) : 0xFF;
        memcpy((char *)graphics + 0x20, col, 16);

        s_fnDrawImageCel(graphics, img, (int)roundf(s->x), (int)roundf(s->y), s->cel);
    }

    memcpy((char *)graphics + 0x20, prev_color, 16);
    *(uint8_t *)((char *)graphics + 0x48) = prev_colorize;
    *(int *)((char *)graphics + 0x44) = prev_mode;
}

static void __cdecl AddExtBall(void *ball, int prio, void *vanilla_drawer) {
    if (!ball) return;
    if (prio < 0) prio = 0;
    if (prio > ZPR_PRI_MAX) prio = ZPR_PRI_MAX;
    if (g_ext_drawer.ball_counts[prio] < ZPR_MAX_BALLS_PER_LAYER) {
        g_ext_drawer.balls[prio][g_ext_drawer.ball_counts[prio]++] = ball;
    }
    if (vanilla_drawer && prio >= 0 && prio < 5) {
        uint32_t *counts = (uint32_t *)vanilla_drawer;
        uint32_t cnt = counts[prio];
        if (cnt < 1024) {
            counts[prio] = cnt + 1;
            void **balls = (void **)((char *)vanilla_drawer + 0x28);
            balls[prio * 1024 + cnt] = ball;
        }
    }
}

static void __cdecl AddExtShadow(void *ball, int prio, void *vanilla_drawer) {
    if (!ball) return;
    if (prio < 0) prio = 0;
    if (prio > ZPR_PRI_MAX) prio = ZPR_PRI_MAX;
    if (g_ext_drawer.shadow_counts[prio] < ZPR_MAX_BALLS_PER_LAYER) {
        g_ext_drawer.shadows[prio][g_ext_drawer.shadow_counts[prio]++] = ball;
    }
    if (vanilla_drawer && prio >= 0 && prio < 5) {
        uint32_t *counts = (uint32_t *)((char *)vanilla_drawer + 0x14);
        uint32_t cnt = counts[prio];
        if (cnt < 1024) {
            counts[prio] = cnt + 1;
            void **shadows = (void **)((char *)vanilla_drawer + 0x5028);
            shadows[prio * 1024 + cnt] = ball;
        }
    }
}

static inline void DrawSingleBall(void *ball, void *g) {
    if ((uintptr_t)ball < 0x10000u || !g) return;
    void **vtable = *(void ***)ball;
    if ((uintptr_t)vtable < 0x10000u) return;
    static void **s_cached_ball_vt = NULL;
    static BallDrawFn s_cached_ball_draw_fn = NULL;
    if (vtable == s_cached_ball_vt && s_cached_ball_draw_fn) {
        s_cached_ball_draw_fn(ball, g);
        return;
    }
    if (IsBadReadPtr(vtable, 8)) return;
    void *fn = vtable[1];
    if (!fn || IsBadCodePtr((FARPROC)fn)) return;
    s_cached_ball_vt = vtable;
    s_cached_ball_draw_fn = (BallDrawFn)fn;
    ((BallDrawFn)fn)(ball, g);
}

static inline void DrawSingleShadow(void *ball, void *g) {
    if ((uintptr_t)ball < 0x10000u || !g || !s_fnDrawShadow) return;
    s_fnDrawShadow(ball, g);
}

static void draw_layer_balls_internal(void *graphics, void *sparklemgr, int pri) {
    if (!graphics || pri < 0 || pri > ZPR_PRI_MAX) return;
    if (pri >= 5) {
        DrawExtSparkles(graphics, pri);
    } else if (sparklemgr && s_fnCurveDrawBallLayer) {
        s_fnCurveDrawBallLayer(sparklemgr, graphics, pri);
    }
    for (uint32_t i = 0; i < g_ext_drawer.shadow_counts[pri]; i++) {
        DrawSingleShadow(g_ext_drawer.shadows[pri][i], graphics);
    }
    for (uint32_t i = 0; i < g_ext_drawer.ball_counts[pri]; i++) {
        DrawSingleBall(g_ext_drawer.balls[pri][i], graphics);
    }
}

static void __cdecl DrawExtDrawer(void *graphics, void *holemgr, void *curvemgr) {
    if (!graphics) return;
    ensure_sites_resolved();
    DrawXmlFn fn_xml = (DrawXmlFn)(uintptr_t)g_sites.xml_draw;

    int max_prio = has_zprio_section() ? 9 : ZPR_PRI_MAX;

    for (int pri = 0; pri <= max_prio; pri++) {
        if (holemgr && fn_xml) {
            fn_xml(holemgr, graphics, pri);
        }
        draw_layer_balls_internal(graphics, curvemgr, pri);
    }
}

static void *s_fn_clear_ext         = (void *)ClearExtDrawer;
static void *s_fn_add_ball          = (void *)AddExtBall;
static void *s_fn_add_shadow        = (void *)AddExtShadow;
static void *s_fn_draw_ext          = (void *)DrawExtDrawer;
static void *s_fn_add_sparkle       = (void *)AddExtSparkle;
static void *s_fn_update_sparkles   = (void *)UpdateExtSparkles;
static void *s_fn_draw_ext_sparkles = (void *)DrawExtSparkles;

__attribute__((naked)) static void Hook_BallDrawerReset(void) {
    __asm__ __volatile__(
        "pushl %%ecx\n\t"
        "movl %[ext], %%eax\n\t"
        "pushl %%eax\n\t"
        "call *%[clear_ext]\n\t"
        "addl $4, %%esp\n\t"
        "popl %%ecx\n\t"
        "xorl %%edx, %%edx\n\t"
        "xorl %%eax, %%eax\n\t"
        "1:\n\t"
        "movl %%edx, (%%ecx, %%eax, 4)\n\t"
        "movl %%edx, 0x14(%%ecx, %%eax, 4)\n\t"
        "incl %%eax\n\t"
        "cmpl $5, %%eax\n\t"
        "jl 1b\n\t"
        "ret\n\t"
        :
        : [ext] "r" (&g_ext_drawer),
          [clear_ext] "m" (s_fn_clear_ext)
        : "memory"
    );
}

__attribute__((naked)) static void Hook_BallDrawerPushBall(void) {
    __asm__ __volatile__(
        "pushl %%ebp\n\t"
        "movl %%esp, %%ebp\n\t"
        "pushl %%ebx\n\t"
        "pushl %%esi\n\t"
        "pushl %%edi\n\t"
        "pushl %%ecx\n\t"
        "movl 0x08(%%ebp), %%edx\n\t"
        "movl 0x0C(%%ebp), %%eax\n\t"
        "pushl %%ecx\n\t"
        "pushl %%eax\n\t"
        "pushl %%edx\n\t"
        "call *%[add_ext_ball]\n\t"
        "addl $12, %%esp\n\t"
        "popl %%ecx\n\t"
        "popl %%edi\n\t"
        "popl %%esi\n\t"
        "popl %%ebx\n\t"
        "popl %%ebp\n\t"
        "ret $8\n\t"
        :
        : [add_ext_ball] "m" (s_fn_add_ball)
        : "memory"
    );
}

__attribute__((naked)) static void Hook_BallDrawerPushShadow(void) {
    __asm__ __volatile__(
        "pushl %%ebp\n\t"
        "movl %%esp, %%ebp\n\t"
        "pushl %%ebx\n\t"
        "pushl %%esi\n\t"
        "pushl %%edi\n\t"
        "pushl %%ecx\n\t"
        "movl 0x08(%%ebp), %%edx\n\t"
        "movl 0x0C(%%ebp), %%eax\n\t"
        "pushl %%ecx\n\t"
        "pushl %%eax\n\t"
        "pushl %%edx\n\t"
        "call *%[add_ext_shadow]\n\t"
        "addl $12, %%esp\n\t"
        "popl %%ecx\n\t"
        "popl %%edi\n\t"
        "popl %%esi\n\t"
        "popl %%ebx\n\t"
        "popl %%ebp\n\t"
        "ret $8\n\t"
        :
        : [add_ext_shadow] "m" (s_fn_add_shadow)
        : "memory"
    );
}

__attribute__((naked)) static void Hook_BallDrawerDraw(void) {
    __asm__ __volatile__(
        "pushl %%ebp\n\t"
        "movl %%esp, %%ebp\n\t"
        "pushl %%ebx\n\t"
        "pushl %%esi\n\t"
        "pushl %%edi\n\t"
        "pushl %%ecx\n\t"
        "movl 0x10(%%ebp), %%eax\n\t"
        "movl 0x0C(%%ebp), %%edx\n\t"
        "movl 0x08(%%ebp), %%ecx\n\t"
        "pushl %%eax\n\t"
        "pushl %%edx\n\t"
        "pushl %%ecx\n\t"
        "call *%[draw_ext]\n\t"
        "addl $12, %%esp\n\t"
        "popl %%ecx\n\t"
        "popl %%edi\n\t"
        "popl %%esi\n\t"
        "popl %%ebx\n\t"
        "popl %%ebp\n\t"
        "ret $12\n\t"
        :
        : [draw_ext] "m" (s_fn_draw_ext)
        : "memory"
    );
}

__attribute__((naked)) static void Hook_SparkleAdd(void) {
    __asm__ __volatile__(
        "pushl %%ebp\n\t"
        "movl %%esp, %%ebp\n\t"
        "movl 0x18(%%ebp), %%eax\n\t"
        "cmpl $5, %%eax\n\t"
        "jl 1f\n\t"
        "pushl %%ecx\n\t"
        "pushl 0x24(%%ebp)\n\t"
        "pushl 0x20(%%ebp)\n\t"
        "pushl 0x1C(%%ebp)\n\t"
        "pushl 0x18(%%ebp)\n\t"
        "pushl 0x14(%%ebp)\n\t"
        "pushl 0x10(%%ebp)\n\t"
        "pushl 0x0C(%%ebp)\n\t"
        "pushl 0x08(%%ebp)\n\t"
        "call *%[add_ext_sparkle]\n\t"
        "addl $32, %%esp\n\t"
        "popl %%ecx\n\t"
        "popl %%ebp\n\t"
        "ret $0x20\n\t"
        "1:\n\t"
        "subl $0x20, %%esp\n\t"
        "pushl %%ebx\n\t"
        "pushl %%esi\n\t"
        "jmp *%[ret_addr]\n\t"
        :
        : [add_ext_sparkle] "m" (s_fn_add_sparkle),
          [ret_addr] "m" (s_sparkle_add_ret)
        : "memory"
    );
}

__attribute__((naked)) static void Hook_LayerBufferClamp(void) {
    __asm__ __volatile__(
        "cmpl $4, %%edi\n\t"
        "jle 1f\n\t"
        "movl $4, %%edi\n\t"
        "1:\n\t"
        "movl 0x0C(%%esi, %%edi, 4), %%eax\n\t"
        "testl %%eax, %%eax\n\t"
        "jmp *%[ret_addr]\n\t"
        :
        : [ret_addr] "m" (s_layer_buf_ret)
        : "memory"
    );
}

__attribute__((naked)) static void Hook_CurveMgrDrawHolesReal(void) {
    __asm__ __volatile__(
        "movl 0x08(%%esp), %%eax\n\t"
        "testl %%eax, %%eax\n\t"
        "jl 1f\n\t"
        "cmpl $5, %%eax\n\t"
        "jge 2f\n\t"
        "pushl %%ebp\n\t"
        "movl %%esp, %%ebp\n\t"
        "subl $0x10, %%esp\n\t"
        "jmp *%[ret_addr]\n\t"
        "2:\n\t"
        "cmpl $20, %%eax\n\t"
        "jg 1f\n\t"
        "pushl %%ecx\n\t"
        "pushl %%eax\n\t"
        "movl 0x0C(%%esp), %%edx\n\t"
        "pushl %%edx\n\t"
        "call *%[fn_draw_ext_sparkles]\n\t"
        "addl $8, %%esp\n\t"
        "popl %%ecx\n\t"
        "ret $8\n\t"
        "1:\n\t"
        "ret $8\n\t"
        :
        : [ret_addr] "m" (s_pCurveHolesRealRet),
          [fn_draw_ext_sparkles] "m" (s_fn_draw_ext_sparkles)
        : "memory"
    );
}

__attribute__((naked)) static void Hook_SparkleUpdate(void) {
    __asm__ __volatile__(
        "pushl %%ecx\n\t"
        "call *%[fn_update]\n\t"
        "popl %%ecx\n\t"
        "pushl %%ebp\n\t"
        "movl %%esp, %%ebp\n\t"
        "subl $8, %%esp\n\t"
        "jmp *%[ret_addr]\n\t"
        :
        : [fn_update] "m" (s_fn_update_sparkles),
          [ret_addr] "m" (s_sparkle_update_ret)
        : "memory"
    );
}

static int zpr_smoothstep_u8(int cur, int total, int fade_in) {
    if (total <= 0) return fade_in ? 255 : 0;
    if (cur <= 0)   return fade_in ? 0 : 255;
    if (cur >= total) return fade_in ? 255 : 0;
    float t = (float)cur / (float)total;
    float s = t * t * (3.0f - 2.0f * t);
    float v = fade_in ? s : (1.0f - s);
    int a = (int)(255.0f * v + 0.5f);
    if (a < 0) a = 0;
    if (a > 255) a = 255;
    return a;
}

static void draw_high_xml_overlays_alpha(void *hm, void *graphics, int alpha) {
    if (!hm || !graphics || alpha <= 0) return;
    if (alpha > 255) alpha = 255;
    ensure_sites_resolved();
    Set *s = find_set(hm, 0);
    DrawXmlFn fn = (DrawXmlFn)(uintptr_t)g_sites.xml_draw;
    if (!s || !fn) return;

    int saved_c[4] = {255, 255, 255, 255};
    uint8_t saved_col = 0;
    int can_tint = (alpha < 255 && !IsBadWritePtr(graphics, 0x4C));
    if (can_tint) {
        saved_c[0] = *(int *)((uint8_t *)graphics + 0x20);
        saved_c[1] = *(int *)((uint8_t *)graphics + 0x24);
        saved_c[2] = *(int *)((uint8_t *)graphics + 0x28);
        saved_c[3] = *(int *)((uint8_t *)graphics + 0x2C);
        saved_col  = *(uint8_t *)((uint8_t *)graphics + 0x48);

        *(int *)((uint8_t *)graphics + 0x20) = 255;
        *(int *)((uint8_t *)graphics + 0x24) = 255;
        *(int *)((uint8_t *)graphics + 0x28) = 255;
        *(int *)((uint8_t *)graphics + 0x2C) = alpha;
        *(uint8_t *)((uint8_t *)graphics + 0x48) = 1;
    }

    for (int pri = 10; pri <= ZPR_PRI_MAX; pri++) {
        int idx = pri - ZPR_PRI_MIN;
        if (idx >= 0 && idx < ZPR_NSLOTS && s->slot[idx].size > 0) {
            fn(hm, graphics, pri);
        }
    }

    if (can_tint) {
        *(int *)((uint8_t *)graphics + 0x20) = saved_c[0];
        *(int *)((uint8_t *)graphics + 0x24) = saved_c[1];
        *(int *)((uint8_t *)graphics + 0x28) = saved_c[2];
        *(int *)((uint8_t *)graphics + 0x2C) = saved_c[3];
        *(uint8_t *)((uint8_t *)graphics + 0x48) = saved_col;
    }
}

static void THISCALL hk_State2DrawGun(void *tr, void *g) {
    if (s_fnState2OrigDrawGun) {
        s_fnState2OrigDrawGun(tr, g);
    }
    if (tr && !IsBadReadPtr(tr, 0x64) && *(int *)((uint8_t *)tr + 0x60) == 2) {
        s_state5_revealed_hm = NULL;
        void *board = *(void **)((uint8_t *)tr + 4);
        void *hm = (board && !IsBadReadPtr(board, 0x78)) ? *(void **)((uint8_t *)board + 0x74) : NULL;
        int count = *(int *)((uint8_t *)tr + 0x44);
        int wait_max = *(int *)((uint8_t *)tr + 0x40);
        int fade_dur = (wait_max > 0 && wait_max < 90) ? wait_max : 90;
        if (hm && count < fade_dur) {
            draw_high_xml_overlays_alpha(hm, g, zpr_smoothstep_u8(count, fade_dur, 0));
        }
    }
}

static void THISCALL hk_State5DrawGun(void *tr, void *g) {
    if (s_fnState5OrigDrawGun) {
        s_fnState5OrigDrawGun(tr, g);
    }
    if (tr && !IsBadReadPtr(tr, 0x64) && *(int *)((uint8_t *)tr + 0x60) == 5 &&
        *(uint8_t *)((uint8_t *)tr + 0x5D) == 0) {
        void *board = *(void **)((uint8_t *)tr + 4);
        if (board && !IsBadReadPtr(board, 0x1A4) && *(int *)((uint8_t *)board + 0x1A0) != 1) {
            void *next_hm = *(void **)((uint8_t *)board + 0x78);
            if (next_hm) {
                s_state5_revealed_hm = next_hm;
                int count = *(int *)((uint8_t *)tr + 0x44);
                if (count > 85) {
                    int alpha = (count >= 235) ? 255 : zpr_smoothstep_u8(count - 85, 150, 1);
                    draw_high_xml_overlays_alpha(next_hm, g, alpha);
                }
            }
        }
    }
}

static void THISCALL hk_State6DrawFade(void *tr, void *g) {
    if (tr && !IsBadReadPtr(tr, 0x64) && *(int *)((uint8_t *)tr + 0x60) == 6) {
        s_state5_revealed_hm = NULL;
        void *board = *(void **)((uint8_t *)tr + 4);
        void *hm = (board && !IsBadReadPtr(board, 0x78)) ? *(void **)((uint8_t *)board + 0x74) : NULL;
        int count = *(int *)((uint8_t *)tr + 0x44);
        if (hm && count < 90) {
            draw_high_xml_overlays_alpha(hm, g, zpr_smoothstep_u8(count, 90, 0));
        }
    }
    if (s_fnState6OrigDrawFade) {
        s_fnState6OrigDrawFade(tr, g);
    }
}

static unsigned char *ZPR_ResolveBallDrawerTuple(unsigned char **pReset, unsigned char **pPushBall, unsigned char **pPushShadow) {
    if (*pPushBall == NULL) {
        *pPushBall = (unsigned char *)zhu_find_unique_pattern(
            "55 8B EC 8B 45 0C 83 F8 04 76 03 6A 04 58 8B 14 81 56 8D 72 01 89 34 81",
            "BallDrawer::PushBall (.zprio)", logf_);
    }
    if (*pPushShadow == NULL) {
        *pPushShadow = (unsigned char *)zhu_find_unique_pattern(
            "55 8B EC 8B 45 0C 83 F8 04 76 03 6A 04 58 8B 54 81 14 56 8D 72 01 89 74 81 14",
            "BallDrawer::PushShadow (.zprio)", logf_);
    }
    unsigned char *pDraw = (unsigned char *)zhu_find_unique_pattern(
        "55 8B EC 83 EC 08 53 56 8B F1 8D 46 28 57 8B 7D 08 89 75 F8 33 DB 89 45",
        "BallDrawer::Draw", logf_);
    if (!*pReset || !*pPushBall || !*pPushShadow || !pDraw) {
        logf_("InstallCurvePriorityHooks ABORTED: incomplete BallDrawer tuple (reset=%p push_ball=%p push_shadow=%p draw=%p)",
              *pReset, *pPushBall, *pPushShadow, pDraw);
        *pReset = NULL;
        *pPushBall = NULL;
        *pPushShadow = NULL;
        return NULL;
    }
    return pDraw;
}

static void InstallCurvePriorityHooks(void) {
    unsigned char *pReset = (unsigned char *)zhu_find_unique_pattern("33 D2 33 C0 89 14 81 89 54 81 14 40 83 F8 05 7C F3 C3", "BallDrawer::Reset", logf_);
    unsigned char *pPushBall = (unsigned char *)zhu_find_unique_pattern("55 8B EC 8B 45 0C 8B 14 81 56 8D 72 01 89 34 81 C1 E0 0A 03 C2 8B 55 08", "BallDrawer::PushBall", logf_);
    unsigned char *pPushShadow = (unsigned char *)zhu_find_unique_pattern("55 8B EC 8B 45 0C 8B 54 81 14 56 8D 72 01 89 74 81 14 C1 E0 0A 03 C2 8B", "BallDrawer::PushShadow", logf_);
    unsigned char *pDraw = ZPR_ResolveBallDrawerTuple(&pReset, &pPushBall, &pPushShadow);
    unsigned char *pSparkleAdd = (unsigned char *)zhu_find_unique_pattern("55 8B EC 83 EC 20 8B 45 18 53 56 8D 04 40 8D 34 81 57 8B 7E 10 8B 57 04", "SparkleMgr::AddSparkle", logf_);
    unsigned char *pLayerBuf = (unsigned char *)zhu_find_unique_pattern("8B 44 BE 0C 85 C0", "HoleMgr::GetLayerBuffer", logf_);
    unsigned char *pLoop = (unsigned char *)zhu_find_unique_pattern("8B 57 04 8B 4A 7C 56 53", "Board::DrawLoopLimit", logf_);

    if (pDraw) {
        s_fnCurveDrawBallLayer = (DrawBallLayerFn)((char *)pDraw + 0x2F + 5 + *(int32_t *)((char *)pDraw + 0x2F + 1));
        s_fnDrawShadow = (BallDrawShadowFn)((char *)pDraw + 0x4B + 5 + *(int32_t *)((char *)pDraw + 0x4B + 1));
    }
    if (pSparkleAdd) s_sparkle_add_ret = (void *)(pSparkleAdd + 11);
    if (pLayerBuf) s_layer_buf_ret = (void *)(pLayerBuf + 6);

    DWORD old = 0;

    if (pReset && VirtualProtect(pReset, 18, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_reset, pReset, 18);
        unsigned char jmp_bytes[18];
        memset(jmp_bytes, 0x90, sizeof(jmp_bytes));
        jmp_bytes[0] = 0xE9;
        DWORD rel = (DWORD)Hook_BallDrawerReset - ((DWORD)pReset + 5);
        memcpy(&jmp_bytes[1], &rel, 4);
        memcpy(pReset, jmp_bytes, 18);
        VirtualProtect(pReset, 18, old, &old);
        s_pReset = pReset;
    }

    if (pPushBall && VirtualProtect(pPushBall, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_pushball, pPushBall, 5);
        unsigned char jmp_bytes[5] = { 0xE9 };
        DWORD rel = (DWORD)Hook_BallDrawerPushBall - ((DWORD)pPushBall + 5);
        memcpy(&jmp_bytes[1], &rel, 4);
        memcpy(pPushBall, jmp_bytes, 5);
        VirtualProtect(pPushBall, 5, old, &old);
        s_pPushBall = pPushBall;
    }

    if (pPushShadow && VirtualProtect(pPushShadow, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_pushshadow, pPushShadow, 5);
        unsigned char jmp_bytes[5] = { 0xE9 };
        DWORD rel = (DWORD)Hook_BallDrawerPushShadow - ((DWORD)pPushShadow + 5);
        memcpy(&jmp_bytes[1], &rel, 4);
        memcpy(pPushShadow, jmp_bytes, 5);
        VirtualProtect(pPushShadow, 5, old, &old);
        s_pPushShadow = pPushShadow;
    }

    if (pDraw && VirtualProtect(pDraw, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_draw, pDraw, 5);
        unsigned char jmp_bytes[5] = { 0xE9 };
        DWORD rel = (DWORD)Hook_BallDrawerDraw - ((DWORD)pDraw + 5);
        memcpy(&jmp_bytes[1], &rel, 4);
        memcpy(pDraw, jmp_bytes, 5);
        VirtualProtect(pDraw, 5, old, &old);
        s_pDraw = pDraw;
    }

    if (pSparkleAdd && s_sparkle_add_ret && VirtualProtect(pSparkleAdd, 11, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_sparkleadd, pSparkleAdd, 11);
        unsigned char jmp_bytes[11];
        memset(jmp_bytes, 0x90, sizeof(jmp_bytes));
        jmp_bytes[0] = 0xE9;
        DWORD rel = (DWORD)Hook_SparkleAdd - ((DWORD)pSparkleAdd + 5);
        memcpy(&jmp_bytes[1], &rel, 4);
        memcpy(pSparkleAdd, jmp_bytes, 11);
        VirtualProtect(pSparkleAdd, 11, old, &old);
        s_pSparkleAdd = pSparkleAdd;
    }

    if (pLayerBuf && s_layer_buf_ret && VirtualProtect(pLayerBuf, 6, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_layerbuf, pLayerBuf, 6);
        unsigned char jmp_bytes[6];
        memset(jmp_bytes, 0x90, sizeof(jmp_bytes));
        jmp_bytes[0] = 0xE9;
        DWORD rel = (DWORD)Hook_LayerBufferClamp - ((DWORD)pLayerBuf + 5);
        memcpy(&jmp_bytes[1], &rel, 4);
        memcpy(pLayerBuf, jmp_bytes, 6);
        VirtualProtect(pLayerBuf, 6, old, &old);
        s_pLayerBuf = pLayerBuf;
    }

    if (pLoop && pLoop[14] == 0x83 && pLoop[15] == 0xFE && pLoop[16] == 0x05) {
        if (VirtualProtect(pLoop + 16, 1, PAGE_EXECUTE_READWRITE, &old)) {
            s_orig_loop_byte = pLoop[16];
            pLoop[16] = 0x0A;
            VirtualProtect(pLoop + 16, 1, old, &old);
            s_pLoopByte = pLoop + 16;
        }
    }

    unsigned char *pDrawHoles = (unsigned char *)zhu_find_unique_pattern("55 8B EC 83 EC 10 53 56 57 8B 7D 08 8B F1 6A 01 8B CF", "CurveMgr::DrawHoles", logf_);
    if (!pDrawHoles && s_fnCurveDrawBallLayer) {
        unsigned char *pThunk = (unsigned char *)s_fnCurveDrawBallLayer;
        if (pThunk[4] == 0xE9) {
            pDrawHoles = pThunk + 4 + 5 + *(int32_t *)(pThunk + 5);
        }
    }
    if (pDrawHoles && memcmp(pDrawHoles, "\x55\x8B\xEC\x83\xEC\x10", 6) == 0) {
        s_pCurveHolesRealRet = (void *)(pDrawHoles + 6);
        for (int i = 0; i < 140; i++) {
            if (pDrawHoles[i] == 0x8B && pDrawHoles[i + 1] == 0x0D) {
                s_pSparkleImg = *(void ***)(pDrawHoles + i + 2);
            }
            if (pDrawHoles[i] == 0x8B && pDrawHoles[i + 1] == 0xCF && pDrawHoles[i + 2] == 0xE8 && s_pSparkleImg) {
                int32_t rel = *(int32_t *)(pDrawHoles + i + 3);
                s_fnDrawImageCel = (GraphicsDrawImageCelFn)(pDrawHoles + i + 7 + rel);
                break;
            }
        }
        if (VirtualProtect(pDrawHoles, 6, PAGE_EXECUTE_READWRITE, &old)) {
            memcpy(s_orig_drawholes, pDrawHoles, 6);
            unsigned char jmp_bytes[6] = { 0xE9, 0, 0, 0, 0, 0x90 };
            DWORD rel = (DWORD)Hook_CurveMgrDrawHolesReal - ((DWORD)pDrawHoles + 5);
            memcpy(&jmp_bytes[1], &rel, 4);
            memcpy(pDrawHoles, jmp_bytes, 6);
            VirtualProtect(pDrawHoles, 6, old, &old);
            s_pDrawHoles = pDrawHoles;
        }
    }

    unsigned char *pSparkleUpdate = (unsigned char *)zhu_find_unique_pattern("55 8B EC 83 EC 08 53 56 57 89 4D F8 8D 79 10 C7 45 FC 06 00 00 00", "SparkleMgr::Update", logf_);
    if (pSparkleUpdate && VirtualProtect(pSparkleUpdate, 6, PAGE_EXECUTE_READWRITE, &old)) {
        s_sparkle_update_ret = (void *)(pSparkleUpdate + 6);
        memcpy(s_orig_sparkleupdate, pSparkleUpdate, 6);
        unsigned char jmp_bytes[6] = { 0xE9, 0, 0, 0, 0, 0x90 };
        DWORD rel = (DWORD)Hook_SparkleUpdate - ((DWORD)pSparkleUpdate + 5);
        memcpy(&jmp_bytes[1], &rel, 4);
        memcpy(pSparkleUpdate, jmp_bytes, 6);
        VirtualProtect(pSparkleUpdate, 6, old, &old);
        s_pSparkleUpdate = pSparkleUpdate;
    }

    unsigned char *pS1Loop = (unsigned char *)zhu_find_unique_pattern("8B 4F 04 8B 49 74 56 53 ?? ?? ?? ?? ?? 8B 57 04 8B 4A 7C 56 53 ?? ?? ?? ?? ?? 46 83 FE 05", "State1IntroLoopLimit", logf_);
    if (pS1Loop && pS1Loop[29] == 0x05) {
        if (VirtualProtect(pS1Loop + 29, 1, PAGE_EXECUTE_READWRITE, &old)) {
            s_orig_s1_loop_byte = pS1Loop[29];
            pS1Loop[29] = 0x0A;
            VirtualProtect(pS1Loop + 29, 1, old, &old);
            s_pS1LoopByte = pS1Loop + 29;
        }
    }

    unsigned char *pState2Draw = (unsigned char *)zhu_find_unique_pattern(
        "55 8B EC 56 8B F1 8B 46 04 8B 48 74 57 8B 7D 08 57 E8 ?? ?? ?? ?? 57 8B CE E8 ?? ?? ?? ?? 57 8B CE E8 ?? ?? ?? ?? 8B 4E 04 8B 49 7C 6A 00 57 E8 ?? ?? ?? ?? 57 8B CE E8",
        "Transition::DrawState2", logf_);
    if (pState2Draw && pState2Draw[0x37] == 0xE8) {
        unsigned char *callSite = pState2Draw + 0x37;
        if (VirtualProtect(callSite, 5, PAGE_EXECUTE_READWRITE, &old)) {
            memcpy(s_orig_state2_call, callSite, 5);
            int32_t orig_rel = *(int32_t *)(callSite + 1);
            s_fnState2OrigDrawGun = (TransitionDrawGunFn)(callSite + 5 + orig_rel);
            int32_t new_rel = (int32_t)((uintptr_t)hk_State2DrawGun - ((uintptr_t)callSite + 5));
            *(int32_t *)(callSite + 1) = new_rel;
            VirtualProtect(callSite, 5, old, &old);
            FlushInstructionCache(GetCurrentProcess(), callSite, 5);
            s_pState2Call = callSite;
            logf_("Hooked State 2 Overlay Fade-Out (after DrawGun) @ %p -> %p (orig=%p)", callSite, hk_State2DrawGun, s_fnState2OrigDrawGun);
        }
    }

    unsigned char *pState5Draw = (unsigned char *)zhu_find_unique_pattern(
        "56 8B CF E8 ?? ?? ?? ?? 8B 57 04 8B 4A 7C 6A 00 56 E8 ?? ?? ?? ?? 56 8B CF E8 ?? ?? ?? ?? 8B 47 04 8B 48 7C 6A 04 56 E8",
        "Transition::DrawState5DrawGun", logf_);
    if (pState5Draw && pState5Draw[0x19] == 0xE8) {
        unsigned char *callSite = pState5Draw + 0x19;
        if (VirtualProtect(callSite, 5, PAGE_EXECUTE_READWRITE, &old)) {
            memcpy(s_orig_state5_call, callSite, 5);
            int32_t orig_rel = *(int32_t *)(callSite + 1);
            s_fnState5OrigDrawGun = (TransitionDrawGunFn)(callSite + 5 + orig_rel);
            int32_t new_rel = (int32_t)((uintptr_t)hk_State5DrawGun - ((uintptr_t)callSite + 5));
            *(int32_t *)(callSite + 1) = new_rel;
            VirtualProtect(callSite, 5, old, &old);
            FlushInstructionCache(GetCurrentProcess(), callSite, 5);
            s_pState5Call = callSite;
            logf_("Hooked State 5 Overlay Fade-In (after DrawGun) @ %p -> %p (orig=%p)", callSite, hk_State5DrawGun, s_fnState5OrigDrawGun);
        }
    }

    unsigned char *pState6Draw = (unsigned char *)zhu_find_unique_pattern(
        "6A 00 8B CF E8 ?? ?? ?? ?? 6A 00 8B CF E8 ?? ?? ?? ?? 57 8B CE E8 ?? ?? ?? ?? 8B 4E 04 8B 49 7C 6A 04 57 E8",
        "Transition::DrawState6DrawFade", logf_);
    if (pState6Draw && pState6Draw[0x15] == 0xE8) {
        unsigned char *callSite = pState6Draw + 0x15;
        if (VirtualProtect(callSite, 5, PAGE_EXECUTE_READWRITE, &old)) {
            memcpy(s_orig_state6_call, callSite, 5);
            int32_t orig_rel = *(int32_t *)(callSite + 1);
            s_fnState6OrigDrawFade = (TransitionDrawGunFn)(callSite + 5 + orig_rel);
            int32_t new_rel = (int32_t)((uintptr_t)hk_State6DrawFade - ((uintptr_t)callSite + 5));
            *(int32_t *)(callSite + 1) = new_rel;
            VirtualProtect(callSite, 5, old, &old);
            FlushInstructionCache(GetCurrentProcess(), callSite, 5);
            s_pState6Call = callSite;
            logf_("Hooked State 6 Overlay Fade-Out (before DrawFade) @ %p -> %p (orig=%p)", callSite, hk_State6DrawFade, s_fnState6OrigDrawFade);
        }
    }

    s_curve_hooks_installed = true;
    logf_("Priority 0..20 (Images + Curves/Balls/Sparkles) initialized.");
}

static void UninstallCurvePriorityHooks(void) {
    if (!s_curve_hooks_installed) return;
    DWORD old = 0;
    if (s_pReset && VirtualProtect(s_pReset, 18, PAGE_EXECUTE_READWRITE, &old)) { memcpy(s_pReset, s_orig_reset, 18); VirtualProtect(s_pReset, 18, old, &old); }
    if (s_pPushBall && VirtualProtect(s_pPushBall, 5, PAGE_EXECUTE_READWRITE, &old)) { memcpy(s_pPushBall, s_orig_pushball, 5); VirtualProtect(s_pPushBall, 5, old, &old); }
    if (s_pPushShadow && VirtualProtect(s_pPushShadow, 5, PAGE_EXECUTE_READWRITE, &old)) { memcpy(s_pPushShadow, s_orig_pushshadow, 5); VirtualProtect(s_pPushShadow, 5, old, &old); }
    if (s_pDraw && VirtualProtect(s_pDraw, 5, PAGE_EXECUTE_READWRITE, &old)) { memcpy(s_pDraw, s_orig_draw, 5); VirtualProtect(s_pDraw, 5, old, &old); }
    if (s_pSparkleAdd && VirtualProtect(s_pSparkleAdd, 11, PAGE_EXECUTE_READWRITE, &old)) { memcpy(s_pSparkleAdd, s_orig_sparkleadd, 11); VirtualProtect(s_pSparkleAdd, 11, old, &old); }
    if (s_pLayerBuf && VirtualProtect(s_pLayerBuf, 6, PAGE_EXECUTE_READWRITE, &old)) { memcpy(s_pLayerBuf, s_orig_layerbuf, 6); VirtualProtect(s_pLayerBuf, 6, old, &old); }
    if (s_pLoopByte && VirtualProtect(s_pLoopByte, 1, PAGE_EXECUTE_READWRITE, &old)) { *s_pLoopByte = s_orig_loop_byte; VirtualProtect(s_pLoopByte, 1, old, &old); }
    if (s_pDrawHoles && VirtualProtect(s_pDrawHoles, 6, PAGE_EXECUTE_READWRITE, &old)) { memcpy(s_pDrawHoles, s_orig_drawholes, 6); VirtualProtect(s_pDrawHoles, 6, old, &old); }
    if (s_pSparkleUpdate && VirtualProtect(s_pSparkleUpdate, 6, PAGE_EXECUTE_READWRITE, &old)) { memcpy(s_pSparkleUpdate, s_orig_sparkleupdate, 6); VirtualProtect(s_pSparkleUpdate, 6, old, &old); }
    if (s_pS1LoopByte && VirtualProtect(s_pS1LoopByte, 1, PAGE_EXECUTE_READWRITE, &old)) { *s_pS1LoopByte = s_orig_s1_loop_byte; VirtualProtect(s_pS1LoopByte, 1, old, &old); }
    if (s_pState2Call && VirtualProtect(s_pState2Call, 5, PAGE_EXECUTE_READWRITE, &old)) { memcpy(s_pState2Call, s_orig_state2_call, 5); VirtualProtect(s_pState2Call, 5, old, &old); FlushInstructionCache(GetCurrentProcess(), s_pState2Call, 5); }
    if (s_pState5Call && VirtualProtect(s_pState5Call, 5, PAGE_EXECUTE_READWRITE, &old)) { memcpy(s_pState5Call, s_orig_state5_call, 5); VirtualProtect(s_pState5Call, 5, old, &old); FlushInstructionCache(GetCurrentProcess(), s_pState5Call, 5); }
    if (s_pState6Call && VirtualProtect(s_pState6Call, 5, PAGE_EXECUTE_READWRITE, &old)) { memcpy(s_pState6Call, s_orig_state6_call, 5); VirtualProtect(s_pState6Call, 5, old, &old); FlushInstructionCache(GetCurrentProcess(), s_pState6Call, 5); }
    s_curve_hooks_installed = false;
}

/* ------------------------------ Public Exports ------------------------------ */

int ZPR_API ZPR_IsActive(void)
{
    return 1;
}

void ZPR_API ZPR_Init(const ZPR_Sites *sites)
{
    if (sites) {
        if (sites->list_ctor)     g_sites.list_ctor     = sites->list_ctor;
        if (sites->list_dtor)     g_sites.list_dtor     = sites->list_dtor;
        if (sites->list_erase)    g_sites.list_erase    = sites->list_erase;
        if (sites->xml_draw)      g_sites.xml_draw      = sites->xml_draw;
        if (sites->draw_image)    g_sites.draw_image    = sites->draw_image;
        if (sites->set_draw_mode) g_sites.set_draw_mode = sites->set_draw_mode;
    }
    ensure_sites_resolved();
}

void ZPR_API ZPR_OnStateDraw(int state)
{
    if (state != s_last_logged_state) {
        s_last_logged_state = state;
        if (s_state_change_count < 50) {
            s_state_change_count++;
            logf_("Dispatcher StateTransition -> mState=%d (#%d)", state, s_state_change_count);
        }
    }
}

static int get_board_state(void *level)
{
    if (!level || IsBadReadPtr(level, 0x88)) return -1;
    void *board = *(void **)((uint8_t *)level + 0x84);
    if (!board || IsBadReadPtr(board, 0x64)) return -1;
    return *(int *)((uint8_t *)board + 0x60);
}

static void check_log_state(void *level)
{
    int state = get_board_state(level);
    if (state < 0) return;
    void *board = *(void **)((uint8_t *)level + 0x84);
    if (state == 1 && !s_logged_state_s1)      { s_logged_state_s1 = 1; logf_("StateEnter: State 1 (Intro) Board=%p", board); }
    else if (state == 3 && !s_logged_state_s3) { s_logged_state_s3 = 1; logf_("StateEnter: State 3 (Stage Complete) Board=%p", board); }
    else if (state == 4 && !s_logged_state_s4) { s_logged_state_s4 = 1; logf_("StateEnter: State 4 (Pause) Board=%p", board); }
}

void ZPR_API ZPR_OnLoadBegin(void *holemgr)
{
    if (s_state5_revealed_hm == holemgr) s_state5_revealed_hm = NULL;
    s_level_log_count = 0;
    s_logged_state_s1 = 0;
    s_logged_state_s3 = 0;
    s_logged_state_s4 = 0;
    s_last_logged_state = -1;
    s_state_change_count = 0;
    memset(s_draw_high_log_count, 0, sizeof(s_draw_high_log_count));
    memset(s_draw_low_log_count, 0, sizeof(s_draw_low_log_count));
    s_draw_bake_log_count = 0;

    HMODULE hBlends = GetModuleHandleA("zumablends.dll");
    if (hBlends) {
        ZBLResetCacheFn fn = (ZBLResetCacheFn)(uintptr_t)GetProcAddress(hBlends, "ZBL_ResetLevelCache");
        if (!fn) fn = (ZBLResetCacheFn)(uintptr_t)GetProcAddress(hBlends, "ZBL_ResetLevelCache@0");
        if (fn) fn();
    }

    Set *s = find_set(holemgr, 0);
    if (s) {
        logf_("OnLoadBegin: reset hm=%p", holemgr);
        set_reset(s);
    }
}

void ZPR_API ZPR_OnHoleMgrDestroy(void *holemgr)
{
    if (s_state5_revealed_hm == holemgr) s_state5_revealed_hm = NULL;
    Set *s = find_set(holemgr, 0);
    if (s) {
        logf_("OnHoleMgrDestroy: hm=%p", holemgr);
        set_destroy(s);
    }
}

void *ZPR_API ZPR_GetListBase(void *holemgr, int pri)
{
    if (!holemgr) return NULL;
    if (pri > ZPR_PRI_MAX) pri = ZPR_PRI_MAX;
    if (pri < ZPR_PRI_MIN) pri = ZPR_PRI_MIN;
    Set *s = find_set(holemgr, 1);
    if (!s) return NULL;
    return &s->slot[pri - ZPR_PRI_MIN];
}

void ZPR_API ZPR_DrawHigh(void *level, void *graphics)
{
    int st = get_board_state(level);
    int st_idx = (st >= 0 && st < 16) ? st : 15;
    if (st >= 3) return;
    if (!level || !graphics) {
        if (s_draw_high_log_count[st_idx] < 3) s_draw_high_log_count[st_idx]++;
        return;
    }

    ensure_sites_resolved();
    check_log_state(level);
    void *hm = *(void **)((uint8_t *)level + 0x74);
    if (!hm) return;
    Set *s = find_set(hm, 0);
    DrawXmlFn fn = (DrawXmlFn)(uintptr_t)g_sites.xml_draw;
    void *sm = *(void **)((uint8_t *)level + 0x7C);

    int overlay_alpha = 255;
    if (st == 0) {
        if (s_state5_revealed_hm == hm) s_state5_revealed_hm = NULL;
    } else if (st == 1) {
        if (hm == s_state5_revealed_hm) {
            overlay_alpha = 255;
        } else {
            void *tr = *(void **)((uint8_t *)level + 0x84);
            if (tr && !IsBadReadPtr(tr, 0x48)) {
                int count = *(int *)((uint8_t *)tr + 0x44);
                overlay_alpha = (count >= 75) ? 255 : zpr_smoothstep_u8(count, 75, 1);
            }
        }
    }

    int saved_c[4] = {255, 255, 255, 255};
    uint8_t saved_col = 0;
    int can_tint = (overlay_alpha > 0 && overlay_alpha < 255 && !IsBadWritePtr(graphics, 0x4C));
    if (can_tint) {
        saved_c[0] = *(int *)((uint8_t *)graphics + 0x20);
        saved_c[1] = *(int *)((uint8_t *)graphics + 0x24);
        saved_c[2] = *(int *)((uint8_t *)graphics + 0x28);
        saved_c[3] = *(int *)((uint8_t *)graphics + 0x2C);
        saved_col  = *(uint8_t *)((uint8_t *)graphics + 0x48);
    }

    for (int pri = 10; pri <= ZPR_PRI_MAX; pri++) {
        int idx = pri - ZPR_PRI_MIN;
        if (overlay_alpha > 0 && s && idx >= 0 && idx < ZPR_NSLOTS && s->slot[idx].size > 0 && fn) {
            if (can_tint) {
                *(int *)((uint8_t *)graphics + 0x20) = 255;
                *(int *)((uint8_t *)graphics + 0x24) = 255;
                *(int *)((uint8_t *)graphics + 0x28) = 255;
                *(int *)((uint8_t *)graphics + 0x2C) = overlay_alpha;
                *(uint8_t *)((uint8_t *)graphics + 0x48) = 1;
            }
            fn(hm, graphics, pri);
            if (can_tint) {
                *(int *)((uint8_t *)graphics + 0x20) = saved_c[0];
                *(int *)((uint8_t *)graphics + 0x24) = saved_c[1];
                *(int *)((uint8_t *)graphics + 0x28) = saved_c[2];
                *(int *)((uint8_t *)graphics + 0x2C) = saved_c[3];
                *(uint8_t *)((uint8_t *)graphics + 0x48) = saved_col;
            }
        }
        draw_layer_balls_internal(graphics, sm, pri);
    }
}

void ZPR_API ZPR_DrawLow(void *level, void *graphics)
{
    int st = get_board_state(level);
    if (st == 3 || st == 4 || st == 5 || st == 6) return;
    if (!level || !graphics) return;
    ensure_sites_resolved();
    DrawXmlFn fn = (DrawXmlFn)(uintptr_t)g_sites.xml_draw;
    if (!fn) return;
    check_log_state(level);
    void *hm = *(void **)((uint8_t *)level + 0x74);
    if (!hm) return;
    for (int k = 0; k < 10; k++) {
        fn(hm, graphics, k);
    }
}

void ZPR_API ZPR_DrawBake(void *holemgr, void *graphics)
{
    if (!holemgr || !graphics) return;
    ensure_sites_resolved();
    DrawXmlFn fn = (DrawXmlFn)(uintptr_t)g_sites.xml_draw;
    if (fn) {
        for (int k = 0; k < 10; k++) {
            fn(holemgr, graphics, k);
        }
    }
}

void ZPR_API ZPR_DrawLayerBalls(void *graphics, void *sparklemgr, int pri)
{
    draw_layer_balls_internal(graphics, sparklemgr, pri);
}

int ZPR_API ZPR_GetPriRange(int *lo, int *hi)
{
    if (lo) *lo = ZPR_PRI_MIN;
    if (hi) *hi = ZPR_PRI_MAX;
    return ZPR_NSLOTS;
}

void *ZPR_API ZPR_GetList(void *holemgr, int pri)
{
    Set *s = find_set(holemgr, 0);
    if (!s || pri < ZPR_PRI_MIN || pri > ZPR_PRI_MAX) return NULL;
    return &s->slot[pri - ZPR_PRI_MIN].proxy;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID r)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        ensure_sites_resolved();
        InstallCurvePriorityHooks();
    } else if (reason == DLL_PROCESS_DETACH) {
        if (r == NULL) UninstallCurvePriorityHooks();
        for (int i = 0; i < ZPR_MAX_SETS; i++) {
            if (g_sets[i].holemgr) set_destroy(&g_sets[i]);
        }
    }
    return TRUE;
}
