/* =========================================================================
 * zumapathattr.dll - Curve Engine, Teleport Subsystem & Priority 0..20 Layer Engine
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite (v0.6.2+)
 *
 * Responsibilities:
 *   1. PopCap Curve Version 1 Typo Fix
 *      Restores PopCap's native float32 reader in memory by comparing
 *      this->mVersion [ebp-18h]+14h instead of the global version variable.
 *   2. Hybrid ZPV1 Trailer Parser Hook
 *      Reads optional 'ZPV1' unconstrained float32 waypoint trailer at EOF,
 *      marking departure portal waypoints with ZPV1_FLAG_TELEPORT (0x80).
 *   3. CurvePostCopy Hook
 *      Transfers explicit teleport flags from CurveData (offset 10) to
 *      WayPointMgr's 36-byte WayPoint struct (offset 34 / 0x22) and pre-computes
 *      portal-safe perpendiculars & smoothed rotations.
 *   4. Explicit Teleport Snap Hook
 *      Snaps ball position across portal jump points instantly in 1 frame,
 *      guided purely by explicit flag (cmp byte ptr [edi+34], 0).
 *   5. BallDrawer Priority 0..20 Extension (ZPA_BallDrawerExt)
 *      Expands Zuma Deluxe's BallDrawer to 21 layers (0..20) with 1024 balls
 *      and 1024 shadows each, intercepting Reset, PushBall, PushShadow, and Draw.
 *   6. Full Z-Order Interleaving & Export ZPA_DrawLayerBalls
 *      Draws layer balls after cutouts, ensuring Ball p rolls over Cutout p
 *      and under Cutout p+1.
 *   7. SparkleMgr Anti-Corruption Hook
 *      Clamps path sparkles (FUN_00411a20) to prevent heap overflow into mPopAnims.
 *   8. Offscreen Layer Buffer Clamp
 *      Clamps HoleMgr::GetLayerBuffer (0x00402B08) to prevent out-of-bounds reads.
 *   9. Board::Draw Loop Extension
 *      Extends active gameplay loop from 5 to 10 so layers 0..9 render before Frog.
 *
 * NOTE: Resolves 100% of hook sites and call targets via semantic unique attributes
 *       (AOB signature scanning) rather than rigid hardcoded virtual addresses.
 * ========================================================================= */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#define THISCALL __attribute__((thiscall))

/* Log function */
static void LogF(const char *fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    OutputDebugStringA(buf);

    char logpath[MAX_PATH];
    GetModuleFileNameA(NULL, logpath, MAX_PATH);
    char *p = strrchr(logpath, '\\');
    if (p) *(p + 1) = 0;
    strcat(logpath, "zumatest.log");
    if (GetFileAttributesA(logpath) != INVALID_FILE_ATTRIBUTES || GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES) {
        FILE *f = fopen(logpath, "a");
        if (!f) f = fopen("zumatest.log", "a");
        if (f) {
            DWORD ms = GetTickCount();
            fprintf(f, "[%lu]%s\n", (unsigned long)ms, buf);
            fclose(f);
        }
    }
}

/* Status exports */
__declspec(dllexport) BOOL __cdecl ZPA_IsActive(void) {
    return TRUE;
}

__declspec(dllexport) BOOL __cdecl ZTP_IsActive(void) {
    return TRUE;
}

#define ZTP_MAGIC_PAD 0x5A50u

/* Dynamic targets resolved 100% via unique attribute pattern scanning */
static void *s_orig_loadend_target    = NULL;
static void *s_orig_destructor_target = NULL;
static void *s_orig_setpos            = NULL;
static void *s_snap_ret               = NULL;
static void *s_sparkle_add_ret        = NULL;
static void *s_layer_buf_ret          = NULL;
static void *s_sparkle_update_ret     = NULL;

typedef size_t (__cdecl *ZumaFreadFn)(void *dst, size_t elem_size, size_t count, void *zuma_file);
typedef void (THISCALL *ZumaVecPushFn)(void *vec, const void *proto);
static ZumaVecPushFn s_fnPush         = NULL;
static ZumaFreadFn s_fnFread          = NULL;

typedef void (THISCALL *DrawXmlFn)(void *self, void *g, int prio);
typedef void (THISCALL *DrawBallLayerFn)(void *self, void *g, int prio);
typedef void (THISCALL *BallDrawShadowFn)(void *this_ball, void *graphics);
typedef void (THISCALL *BallDrawFn)(void *this_ball, void *graphics);

static DrawXmlFn s_fnXmlDraw                 = NULL;
static DrawBallLayerFn s_fnCurveDrawBallLayer = NULL;
static BallDrawShadowFn s_fnDrawShadow       = NULL;
typedef void (THISCALL *GraphicsDrawImageCelFn)(void *g, void *img, int x, int y, int cel);
static GraphicsDrawImageCelFn s_fnDrawImageCel = NULL;
static void **s_pSparkleImg                  = NULL;

/* Hook location pointers and backup bytes for safe unhooking */
static unsigned char *s_pTypo         = NULL;
static unsigned char *s_pLoadEnd      = NULL;
static unsigned char *s_pPostCopy     = NULL;
static unsigned char *s_pSetWp        = NULL;
static unsigned char *s_pReset        = NULL;
static unsigned char *s_pPushBall     = NULL;
static unsigned char *s_pPushShadow   = NULL;
static unsigned char *s_pDraw         = NULL;
static unsigned char *s_pSparkleAdd   = NULL;
static unsigned char *s_pLayerBuf     = NULL;
static unsigned char *s_pLoopByte     = NULL;
static unsigned char *s_pDrawHoles    = NULL;
static unsigned char *s_pSparkleUpdate= NULL;
static unsigned char *s_pS1LoopByte   = NULL;

static unsigned char s_orig_typo[7];
static unsigned char s_orig_snap[42];
static unsigned char s_orig_loadend[5];
static unsigned char s_orig_postcopy[5];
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
static void *s_pCurveHolesRealRet     = NULL;
static bool s_hooks_installed         = false;

/* Constant for 50% threshold in teleport snap */
static const float kHalf = 0.5f;

/* -------------------------------------------------------------------------
 * BallDrawer Priority 0..20 Extension Engine
 * ------------------------------------------------------------------------- */
#define ZPA_MAX_PRIO 20
#define ZPA_NUM_LAYERS 21 /* 0..20 */
#define ZPA_MAX_BALLS_PER_LAYER 1024

typedef struct {
    uint32_t ball_counts[ZPA_NUM_LAYERS];
    uint32_t shadow_counts[ZPA_NUM_LAYERS];
    void *balls[ZPA_NUM_LAYERS][ZPA_MAX_BALLS_PER_LAYER];
    void *shadows[ZPA_NUM_LAYERS][ZPA_MAX_BALLS_PER_LAYER];
} ZPA_BallDrawerExt;

static ZPA_BallDrawerExt g_ext_drawer;

#define ZPA_MAX_EXT_SPARKLES 1024

typedef struct {
    float x, y;
    float vx, vy;
    int timer;     /* counts up from -delay */
    int life;      /* frames to live once active */
    int color;     /* 0xRRGGBB or 0xAARRGGBB */
    int cel;       /* image cel */
    int active;    /* 1 if alive */
} ExtSparkle;

static ExtSparkle g_ext_sparkles[ZPA_NUM_LAYERS][ZPA_MAX_EXT_SPARKLES];
static uint32_t   g_ext_sparkle_counts[ZPA_NUM_LAYERS];

static void ClearExtSparkles(void) {
    memset(g_ext_sparkle_counts, 0, sizeof(g_ext_sparkle_counts));
    memset(g_ext_sparkles, 0, sizeof(g_ext_sparkles));
}

static void __cdecl ClearExtDrawer(ZPA_BallDrawerExt *drawer) {
    if (!drawer) return;
    memset(drawer->ball_counts, 0, sizeof(drawer->ball_counts));
    memset(drawer->shadow_counts, 0, sizeof(drawer->shadow_counts));
    ClearExtSparkles();
}

static void __cdecl AddExtSparkle(float x, float y, float vx, float vy, int prio, int life, int delay, int color) {
    if (prio < 0 || prio > ZPA_MAX_PRIO) return;
    uint32_t cnt = g_ext_sparkle_counts[prio];
    if (cnt >= ZPA_MAX_EXT_SPARKLES) return;

    void *img = s_pSparkleImg ? *s_pSparkleImg : NULL;
    int cols = (img && !IsBadReadPtr(img, 0x20)) ? *(int *)((char *)img + 0x10) : 15;
    if (cols <= 0) cols = 15;

    if (life <= 0) {
        life = cols * 2;
    }

    if (img && !IsBadReadPtr(img, 0x20)) {
        int w = *(int *)((char *)img + 4);
        int h = *(int *)((char *)img + 8);
        int cel_w = w / cols;
        x -= (float)(cel_w / 2);
        y -= (float)(h / 2);
    }

    ExtSparkle *s = &g_ext_sparkles[prio][cnt];
    s->x = x;
    s->y = y;
    s->vx = vx;
    s->vy = vy;
    s->timer = -delay;
    s->life = life;
    s->color = color;
    s->cel = 0;
    s->active = 1;
    g_ext_sparkle_counts[prio] = cnt + 1;
}

static void __cdecl UpdateExtSparkles(void) {
    void *img = s_pSparkleImg ? *s_pSparkleImg : NULL;
    int cols = (img && !IsBadReadPtr(img, 0x20)) ? *(int *)((char *)img + 0x10) : 15;
    if (cols <= 0) cols = 15;

    for (int pri = 5; pri <= ZPA_MAX_PRIO; pri++) {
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
            if (s->timer >= s->life) {
                continue;
            }
            s->cel = (s->timer / 2) % cols;
            s->x += s->vx;
            s->y += s->vy;
            g_ext_sparkles[pri][write_idx++] = *s;
        }
        g_ext_sparkle_counts[pri] = write_idx;
    }
}

static void __cdecl DrawExtSparkles(void *graphics, int prio) {
    if (!graphics || prio < 5 || prio > ZPA_MAX_PRIO) return;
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

        int ix = (int)roundf(s->x);
        int iy = (int)roundf(s->y);
        s_fnDrawImageCel(graphics, img, ix, iy, s->cel);
    }

    memcpy((char *)graphics + 0x20, prev_color, 16);
    *(uint8_t *)((char *)graphics + 0x48) = prev_colorize;
    *(int *)((char *)graphics + 0x44) = prev_mode;
}

static void __cdecl AddExtBall(void *ball, int prio, void *vanilla_drawer) {
    if (!ball) return;
    if (prio < 0) prio = 0;
    if (prio > ZPA_MAX_PRIO) prio = ZPA_MAX_PRIO;
    if (g_ext_drawer.ball_counts[prio] < ZPA_MAX_BALLS_PER_LAYER) {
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
    if (prio > ZPA_MAX_PRIO) prio = ZPA_MAX_PRIO;
    if (g_ext_drawer.shadow_counts[prio] < ZPA_MAX_BALLS_PER_LAYER) {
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
    if (!ball || !g) return;
    uintptr_t b = (uintptr_t)ball;
    if (b < 0x00010000 || b >= 0x7FFE0000) return;
    void **vtable = *(void ***)ball;
    uintptr_t vt = (uintptr_t)vtable;
    if (vt < 0x00400000 || vt >= 0x7FFE0000) return;
    uintptr_t fn = (uintptr_t)vtable[1];
    if (fn < 0x00400000 || fn >= 0x7FFE0000) return;
    ((BallDrawFn)fn)(ball, g);
}

static inline void DrawSingleShadow(void *ball, void *g) {
    if (!ball || !g || !s_fnDrawShadow) return;
    uintptr_t b = (uintptr_t)ball;
    if (b < 0x00010000 || b >= 0x7FFE0000) return;
    s_fnDrawShadow(ball, g);
}

static void __cdecl DrawExtDrawer(void *graphics, void *holemgr, void *curvemgr) {
    if (!graphics) return;

    /* If zumapriolayer.dll is active, it handles layers 10..20 via ZPL_DrawHigh after Frog.
     * So BallDrawer::Draw only renders low layers 0..9 before Frog!
     * If zumapriolayer.dll is absent, render all 0..20 here.
     */
    int max_prio = 20;
    if (GetModuleHandleA("zumapriolayer.dll")) {
        max_prio = 9;
    }

    for (int pri = 0; pri <= max_prio; pri++) {
        /* 1. Cutouts/Sprites for this layer */
        if (holemgr && s_fnXmlDraw) {
            s_fnXmlDraw(holemgr, graphics, pri);
        }
        /* 2. Sparkles for this layer (Hook 12 handles vanilla 0..4 and ext 5..9) */
        if (pri >= 5) {
            DrawExtSparkles(graphics, pri);
        } else if (curvemgr && s_fnCurveDrawBallLayer) {
            s_fnCurveDrawBallLayer(curvemgr, graphics, pri);
        }
        /* 3. Shadows */
        for (uint32_t i = 0; i < g_ext_drawer.shadow_counts[pri]; i++) {
            void *ball = g_ext_drawer.shadows[pri][i];
            DrawSingleShadow(ball, graphics);
        }
        /* 4. Balls */
        for (uint32_t i = 0; i < g_ext_drawer.ball_counts[pri]; i++) {
            void *ball = g_ext_drawer.balls[pri][i];
            DrawSingleBall(ball, graphics);
        }
    }
}

/* Interleaving Export: called by ZPL_DrawHigh in zumapriolayer.dll for layers 10..20 */
__declspec(dllexport) void __stdcall ZPA_DrawLayerBalls(void *graphics, void *sparklemgr, int pri) {
    if (!graphics || pri < 0 || pri > ZPA_MAX_PRIO) return;

    /* 1. Sparkles for layer pri */
    if (pri >= 5) {
        DrawExtSparkles(graphics, pri);
    } else if (sparklemgr && s_fnCurveDrawBallLayer) {
        s_fnCurveDrawBallLayer(sparklemgr, graphics, pri);
    }

    /* 2. Shadows for layer pri */
    for (uint32_t i = 0; i < g_ext_drawer.shadow_counts[pri]; i++) {
        void *ball = g_ext_drawer.shadows[pri][i];
        DrawSingleShadow(ball, graphics);
    }
    /* 2. Balls for layer pri */
    for (uint32_t i = 0; i < g_ext_drawer.ball_counts[pri]; i++) {
        void *ball = g_ext_drawer.balls[pri][i];
        DrawSingleBall(ball, graphics);
    }
}

/* -------------------------------------------------------------------------
 * Semantic Unique Attribute Scanner (AOB Pattern Matcher across .text)
 * ------------------------------------------------------------------------- */
static void *FindPattern(const char *pattern) {
    char *base = (char *)GetModuleHandleA(NULL);
    if (!base) return NULL;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return NULL;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return NULL;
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

static void *s_fn_clear_ext         = (void *)ClearExtDrawer;
static void *s_fn_add_ball          = (void *)AddExtBall;
static void *s_fn_add_shadow        = (void *)AddExtShadow;
static void *s_fn_draw_ext          = (void *)DrawExtDrawer;
static void *s_fn_add_sparkle       = (void *)AddExtSparkle;
static void *s_fn_update_sparkles   = (void *)UpdateExtSparkles;
static void *s_fn_draw_ext_sparkles = (void *)DrawExtSparkles;

/* -------------------------------------------------------------------------
 * Naked Assembly Hooks for BallDrawer, Sparkles, and Layer Buffers
 * ------------------------------------------------------------------------- */
__attribute__((naked)) static void Hook_BallDrawerReset(void) {
    __asm__ __volatile__(
        /* Clear g_ext_drawer */
        "pushl %%ecx\n\t"
        "movl %[ext], %%eax\n\t"
        "pushl %%eax\n\t"
        "call *%[clear_ext]\n\t"
        "addl $4, %%esp\n\t"
        "popl %%ecx\n\t"
        /* Also clear vanilla drawer fields 0..4 */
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
        "pushl %%ecx\n\t"             /* Save ECX (this: vanilla BallDrawer*) */
        "movl 0x08(%%ebp), %%edx\n\t" /* ball */
        "movl 0x0C(%%ebp), %%eax\n\t" /* prio */
        /* AddExtBall(ball, prio, vanilla_drawer) */
        "pushl %%ecx\n\t"             /* arg3: vanilla_drawer */
        "pushl %%eax\n\t"             /* arg2: prio */
        "pushl %%edx\n\t"             /* arg1: ball */
        "call *%[add_ext_ball]\n\t"
        "addl $12, %%esp\n\t"
        "popl %%ecx\n\t"              /* Restore ECX (this: vanilla BallDrawer*) */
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
        "pushl %%ecx\n\t"             /* Save ECX (this: vanilla BallDrawer*) */
        "movl 0x08(%%ebp), %%edx\n\t" /* ball */
        "movl 0x0C(%%ebp), %%eax\n\t" /* prio */
        /* AddExtShadow(ball, prio, vanilla_drawer) */
        "pushl %%ecx\n\t"             /* arg3: vanilla_drawer */
        "pushl %%eax\n\t"             /* arg2: prio */
        "pushl %%edx\n\t"             /* arg1: ball */
        "call *%[add_ext_shadow]\n\t"
        "addl $12, %%esp\n\t"
        "popl %%ecx\n\t"              /* Restore ECX (this: vanilla BallDrawer*) */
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
        "pushl %%ecx\n\t"             /* Save ECX (this: BallDrawer*) */
        "movl 0x10(%%ebp), %%eax\n\t" /* arg3: curvemgr */
        "movl 0x0C(%%ebp), %%edx\n\t" /* arg2: holemgr */
        "movl 0x08(%%ebp), %%ecx\n\t" /* arg1: graphics */
        "pushl %%eax\n\t"
        "pushl %%edx\n\t"
        "pushl %%ecx\n\t"
        "call *%[draw_ext]\n\t"
        "addl $12, %%esp\n\t"
        "popl %%ecx\n\t"              /* Restore ECX */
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
        "movl 0x18(%%ebp), %%eax\n\t" /* prio */
        "cmpl $5, %%eax\n\t"
        "jl 1f\n\t"
        /* prio >= 5: store in g_ext_sparkles without touching vanilla memory */
        "pushl %%ecx\n\t"             /* save this */
        "pushl 0x24(%%ebp)\n\t"       /* color */
        "pushl 0x20(%%ebp)\n\t"       /* delay */
        "pushl 0x1C(%%ebp)\n\t"       /* life */
        "pushl 0x18(%%ebp)\n\t"       /* prio */
        "pushl 0x14(%%ebp)\n\t"       /* vy */
        "pushl 0x10(%%ebp)\n\t"       /* vx */
        "pushl 0x0C(%%ebp)\n\t"       /* y */
        "pushl 0x08(%%ebp)\n\t"       /* x */
        "call *%[add_ext_sparkle]\n\t"
        "addl $32, %%esp\n\t"
        "popl %%ecx\n\t"              /* restore this */
        "popl %%ebp\n\t"
        "ret $0x20\n\t"
        "1:\n\t"
        /* prio < 5: finish stolen bytes from 0x00411A20 */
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
        /* Check prio at [esp + 8] */
        "movl 0x08(%%esp), %%eax\n\t"
        "testl %%eax, %%eax\n\t"
        "jl 1f\n\t"
        "cmpl $5, %%eax\n\t"
        "jge 2f\n\t"
        /* In bounds (prio 0..4): stolen bytes (55 8B EC 83 EC 10) then jump back */
        "pushl %%ebp\n\t"
        "movl %%esp, %%ebp\n\t"
        "subl $0x10, %%esp\n\t"
        "jmp *%[ret_addr]\n\t"
        "2:\n\t"
        /* Extended bounds (prio 5..20): call DrawExtSparkles(graphics, prio) */
        "cmpl $20, %%eax\n\t"
        "jg 1f\n\t"
        "pushl %%ecx\n\t"             /* save this */
        "pushl %%eax\n\t"             /* arg2: prio */
        "movl 0x0C(%%esp), %%edx\n\t" /* arg1: graphics */
        "pushl %%edx\n\t"
        "call *%[fn_draw_ext_sparkles]\n\t"
        "addl $8, %%esp\n\t"
        "popl %%ecx\n\t"              /* restore this */
        "ret $8\n\t"
        "1:\n\t"
        /* Out of bounds (< 0 or > 20): return immediately cleaning 8 bytes of stack */
        "ret $8\n\t"
        :
        : [ret_addr] "m" (s_pCurveHolesRealRet),
          [fn_draw_ext_sparkles] "m" (s_fn_draw_ext_sparkles)
        : "memory"
    );
}

__attribute__((naked)) static void Hook_SparkleUpdate(void) {
    __asm__ __volatile__(
        "pushl %%ecx\n\t"             /* save this (SparkleMgr*) */
        "call *%[fn_update]\n\t"      /* update g_ext_sparkles */
        "popl %%ecx\n\t"              /* restore this */
        /* Stolen bytes from 0x00406BC0 (55 8B EC 83 EC 08): */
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

/* -------------------------------------------------------------------------
 * Hook 4: WayPointMgr::SetWayPoint Teleport Snap Hook
 * ------------------------------------------------------------------------- */
__attribute__((naked)) static void Hook_TeleportSnap(void) {
    __asm__ __volatile__(
        "movl -8(%%ebp), %%eax\n\t"        /* eax = p1 */
        "subl $8, %%esp\n\t"               /* allocate 8 bytes for x and y args */
        "cmpb $0, 34(%%edi)\n\t"           /* Check explicit ZPV1_FLAG_TELEPORT at offset 0x22 */
        "je 1f\n\t"                        /* If flag == 0: smooth linear interpolation */
        /* Explicit Teleport Portal Snap */
        "flds -4(%%ebp)\n\t"               /* st0 = frac */
        "fcoms %[half]\n\t"
        "fnstsw %%ax\n\t"
        "sahf\n\t"
        "fstp %%st(0)\n\t"                 /* pop frac */
        "ja 2f\n\t"                        /* If frac > 0.5: snap to p1 (exit portal) */
        /* Snap to p0 (entrance portal) */
        "flds 4(%%edi)\n\t"
        "fstps 4(%%esp)\n\t"               /* push p0.y */
        "flds (%%edi)\n\t"
        "fstps (%%esp)\n\t"                /* push p0.x */
        "jmp 3f\n\t"
        /* Snap to p1 (exit portal) */
        "2:\n\t"
        "movl -8(%%ebp), %%eax\n\t"
        "flds 4(%%eax)\n\t"
        "fstps 4(%%esp)\n\t"               /* push p1.y */
        "flds (%%eax)\n\t"
        "fstps (%%esp)\n\t"                /* push p1.x */
        "movl -8(%%ebp), %%edi\n\t"        /* update edi = p1 for ball angle at SetWayPoint */
        "jmp 3f\n\t"
        /* Normal smooth linear interpolation */
        "1:\n\t"
        "movl -8(%%ebp), %%eax\n\t"
        "flds 4(%%eax)\n\t"
        "fsubs 4(%%edi)\n\t"               /* dy = p1.y - p0.y */
        "fmuls -4(%%ebp)\n\t"              /* dy * frac */
        "fadds 4(%%edi)\n\t"               /* p0.y + dy*frac */
        "fstps 4(%%esp)\n\t"
        "flds (%%eax)\n\t"
        "fsubs (%%edi)\n\t"                /* dx = p1.x - p0.x */
        "fmuls -4(%%ebp)\n\t"              /* dx * frac */
        "fadds (%%edi)\n\t"                /* p0.x + dx*frac */
        "fstps (%%esp)\n\t"
        /* Call Ball::SetPos (dynamically resolved) and return */
        "3:\n\t"
        "movl 8(%%ebp), %%ecx\n\t"         /* ecx = ball */
        "call *%[fn_setpos]\n\t"
        "jmp *%[fn_ret]\n\t"
        :
        : [half] "m" (kHalf),
          [fn_setpos] "m" (s_orig_setpos),
          [fn_ret] "m" (s_snap_ret)
        : "memory"
    );
}

/* -------------------------------------------------------------------------
 * Hook 2: Hybrid ZPV1 Trailer Parser
 * ------------------------------------------------------------------------- */
typedef struct {
    float x;
    float y;
    uint8_t priority;
    uint8_t in_tunnel;
    uint8_t pad[2];
} ZumaPathPoint;

static void __cdecl ZPV1_TryOverride(void *reader, void *curve_data) {
    /* Critical Anti-Stack-Garbage: Zero out pad[0..1] in CurveData's 12-byte waypoint buffer
     * for all curves (Vanilla and modded) before any early return! */
    if (curve_data) {
        char *cd_start = *(char **)((char *)curve_data + 0x04);
        char *cd_end   = *(char **)((char *)curve_data + 0x08);
        if (cd_start && cd_end && cd_end > cd_start) {
            size_t cd_count = (size_t)(cd_end - cd_start) / 12u;
            for (size_t i = 0; i < cd_count; i++) {
                *(uint16_t *)(cd_start + i * 12u + 10u) = 0;
            }
        }
    }

    if (!reader || !curve_data) return;

    const uint8_t *mem_ptr = *(const uint8_t **)((char *)reader + 0x08);
    void *zuma_file        = *(void **)((char *)reader + 0x04);
    ZumaFreadFn fnFread    = s_fnFread;
    ZumaVecPushFn fnPush   = s_fnPush;
    if (!fnPush) return;

    uint8_t hdr[8];
    const uint8_t *payload = NULL;
    uint8_t *alloc_buf = NULL;
    uint32_t pt_count = 0;

    if (mem_ptr) {
        uint32_t mem_len = *(uint32_t *)((char *)reader + 0x0C);
        uint32_t mem_pos = *(uint32_t *)((char *)reader + 0x10);
        if (mem_pos + 8u > mem_len) return;
        if (memcmp(mem_ptr, "ZPV1", 4) != 0) return;
        memcpy(&pt_count, mem_ptr + 4, 4);
        if (pt_count < 2u || pt_count > 500000u) return;
        size_t need = (size_t)pt_count * 10u;
        if (mem_pos + 8u + need > mem_len) return;
        payload = mem_ptr + 8;
        *(const uint8_t **)((char *)reader + 0x08) = mem_ptr + 8u + need;
        *(uint32_t *)((char *)reader + 0x10) = mem_pos + 8u + (uint32_t)need;
    } else if (zuma_file && fnFread) {
        if (fnFread(hdr, 1, 8, zuma_file) != 8) return;
        if (memcmp(hdr, "ZPV1", 4) != 0) return;
        memcpy(&pt_count, hdr + 4, 4);
        if (pt_count < 2u || pt_count > 500000u) return;
        size_t need = (size_t)pt_count * 10u;
        alloc_buf = (uint8_t *)malloc(need);
        if (!alloc_buf) return;
        if (fnFread(alloc_buf, 1, need, zuma_file) != need) {
            free(alloc_buf);
            return;
        }
        payload = alloc_buf;
    } else {
        return;
    }

    /* Reset CurveData::mPointList (_Mylast = _Myfirst) and reload exact unconstrained float32 waypoints */
    *(char **)((char *)curve_data + 0x08) = *(char **)((char *)curve_data + 0x04);
    const uint8_t *p = payload;
    for (uint32_t i = 0; i < pt_count; i++) {
        ZumaPathPoint proto;
        memcpy(&proto.x, p, 4);
        memcpy(&proto.y, p + 4, 4);
        uint8_t tun  = p[8];
        uint8_t prio = p[9];
        p += 10;
        proto.priority  = prio;
        proto.in_tunnel = (tun & 0x01);
        uint16_t magic  = (tun & 0x80) ? ZTP_MAGIC_PAD : 0;
        memcpy(proto.pad, &magic, 2);
        fnPush(curve_data, &proto);
        char *end_ptr = *(char **)((char *)curve_data + 0x08);
        if (end_ptr) {
            memcpy(end_ptr - 12, &proto.x, 4);
            memcpy(end_ptr - 8,  &proto.y, 4);
            *(uint8_t *)(end_ptr - 4)  = proto.priority;
            *(uint8_t *)(end_ptr - 3)  = proto.in_tunnel;
            *(uint16_t *)(end_ptr - 2) = magic;
        }
    }

    if (alloc_buf) free(alloc_buf);
    LogF("[zumapathattr] Applied ZPV1 float32 waypoint trailer (%u points)", (unsigned)pt_count);
}

__attribute__((naked)) static void Hook_CurveLoadEnd(void) {
    __asm__ __volatile__(
        "pushl %%ecx\n\t"
        "pushl -0x18(%%ebp)\n\t"
        "pushl %%ecx\n\t"
        "movl %[fn], %%eax\n\t"
        "call *%%eax\n\t"
        "addl $8, %%esp\n\t"
        "popl %%ecx\n\t"
        "jmp *%[fn_ret]\n\t"
        :
        : [fn] "i" (ZPV1_TryOverride),
          [fn_ret] "m" (s_orig_loadend_target)
        : "memory"
    );
}

/* -------------------------------------------------------------------------
 * Hook 3: CurvePostCopy Hook
 * ------------------------------------------------------------------------- */
#pragma pack(push, 1)
typedef struct {
    float   x;                  /* +0x00 */
    float   y;                  /* +0x04 */
    uint8_t have_perpendicular; /* +0x08 */
    uint8_t have_avg_rotation;  /* +0x09 */
    uint8_t _pad_a[2];          /* +0x0A */
    float   perp_x;             /* +0x0C */
    float   perp_y;             /* +0x10 */
    float   perp_z;             /* +0x14 */
    float   rotation;           /* +0x18 */
    float   avg_rotation;       /* +0x1C */
    uint8_t in_tunnel;          /* +0x20 */
    uint8_t priority;           /* +0x21 */
    uint8_t is_teleport;        /* +0x22 (pad[0]) */
    uint8_t _pad_b;             /* +0x23 (pad[1]) */
} ZumaWayPoint;
#pragma pack(pop)

typedef char ZumaWayPoint_SizeAssert[(sizeof(ZumaWayPoint) == 36) ? 1 : -1];

static void ComputeWayPointPerp(ZumaWayPoint *wp, size_t wp_count, size_t k) {
    if (k >= wp_count || wp[k].have_perpendicular) return;

    float vx = 1.0f;
    float vy = 0.0f;

    if (!wp[k].is_teleport && (k + 1u < wp_count)) {
        vx = wp[k + 1u].y - wp[k].y;
        vy = wp[k].x - wp[k + 1u].x;
    } else if (k > 0u && !wp[k - 1u].is_teleport) {
        vx = wp[k].y - wp[k - 1u].y;
        vy = wp[k - 1u].x - wp[k].x;
    } else if ((k + 2u < wp_count) && !wp[k + 1u].is_teleport) {
        vx = wp[k + 2u].y - wp[k + 1u].y;
        vy = wp[k + 1u].x - wp[k + 2u].x;
    }

    float len = sqrtf(vx * vx + vy * vy);
    float nx = 1.0f;
    float ny = 0.0f;
    if (len > 1e-6f) {
        nx = vx / len;
        ny = vy / len;
    }

    if (nx > 1.0f) nx = 1.0f;
    if (nx < -1.0f) nx = -1.0f;

    float rot = acosf(nx);
    if (ny > 0.0f) rot = -rot;
    if (rot < 0.0f) rot += 6.2831802f;

    wp[k].perp_x = nx;
    wp[k].perp_y = ny;
    wp[k].perp_z = 0.0f;
    wp[k].rotation = rot;
    wp[k].have_perpendicular = 1;
}

static void ComputePortalSafeAvgRotation(ZumaWayPoint *wp, size_t wp_count, size_t k) {
    if (k >= wp_count) return;

    ComputeWayPointPerp(wp, wp_count, k);
    wp[k].avg_rotation = wp[k].rotation;
    wp[k].have_avg_rotation = 1;

    size_t w0 = k;
    for (size_t step = 0; step < 10u && w0 > 0u; step++) {
        if (wp[w0 - 1u].is_teleport) break;
        w0--;
    }

    size_t w1 = k;
    for (size_t step = 0; step < 10u && (w1 + 1u < wp_count); step++) {
        if (wp[w1].is_teleport) break;
        w1++;
    }

    if (w1 <= w0) return;

    ComputeWayPointPerp(wp, wp_count, w0);
    for (size_t m = w0 + 1u; m < w1; m++) {
        ComputeWayPointPerp(wp, wp_count, m);
        float dr = wp[m].rotation - wp[m - 1u].rotation;
        while (dr > 3.14159265f)  dr -= 6.2831853f;
        while (dr < -3.14159265f) dr += 6.2831853f;

        if (dr > 0.1f || dr < -0.1f) {
            float mix = 1.0f - (float)(m - w0) / (float)(w1 - w0);
            wp[k].avg_rotation = wp[w0].rotation + mix * dr;
            break;
        }
    }
}

static void __cdecl CopyTeleportFlags(void *pCurveData, void *pCurve) {
    if (!pCurveData || !pCurve) return;
    char *cd_start = *(char **)((char *)pCurveData + 0x04);
    char *cd_end   = *(char **)((char *)pCurveData + 0x08);
    char *wp_start = *(char **)((char *)pCurve + 0x08);
    char *wp_end   = *(char **)((char *)pCurve + 0x0C);
    if (!wp_start || !wp_end || wp_end <= wp_start) return;

    ZumaWayPoint *wp = (ZumaWayPoint *)wp_start;
    size_t wp_count = (size_t)(wp_end - wp_start) / sizeof(ZumaWayPoint);
    for (size_t i = 0; i < wp_count; i++) {
        wp[i].is_teleport = 0;
    }

    if (!cd_start || !cd_end || cd_end <= cd_start) return;
    size_t cd_count = (size_t)(cd_end - cd_start) / 12u;
    size_t n = (cd_count < wp_count) ? cd_count : wp_count;

    bool any_teleport = false;
    for (size_t i = 0; i < n; i++) {
        uint16_t magic = *(const uint16_t *)(cd_start + i * 12u + 10u);
        if (magic == ZTP_MAGIC_PAD) {
            wp[i].is_teleport = 1;
            any_teleport = true;
        }
    }

    if (any_teleport && wp_count >= 2u) {
        for (size_t i = 0; i < n; i++) {
            if (!wp[i].is_teleport) continue;
            size_t start_k = (i >= 10u) ? (i - 10u) : 0u;
            size_t end_k   = (i + 11u < wp_count) ? (i + 11u) : (wp_count - 1u);
            for (size_t k = start_k; k <= end_k; k++) {
                ComputePortalSafeAvgRotation(wp, wp_count, k);
            }
        }
    }
}

__attribute__((naked)) static void Hook_CurvePostCopy(void) {
    __asm__ __volatile__(
        "pushl %%ecx\n\t"
        "pushl %%ebx\n\t"
        "pushl %%ecx\n\t"
        "movl %[fn], %%eax\n\t"
        "call *%%eax\n\t"
        "addl $8, %%esp\n\t"
        "popl %%ecx\n\t"
        "jmp *%[fn_ret]\n\t"
        :
        : [fn] "i" (CopyTeleportFlags),
          [fn_ret] "m" (s_orig_destructor_target)
        : "memory"
    );
}

/* -------------------------------------------------------------------------
 * Hook Installation & Cleanup
 * ------------------------------------------------------------------------- */
static void InstallPathAttrHooks(void) {
    char *base = (char *)GetModuleHandleA(NULL);
    if (!base) return;

    /* 1. PopCap Curve Version 1 Typo */
    unsigned char *pTypo = (unsigned char *)FindPattern("83 3D ?? ?? ?? ?? 02 7D 65 33 FF");
    if (!pTypo) {
        LogF("[zumapathattr] Signature pTypo not found.");
        return;
    }

    /* 2. CurveLoadEnd (ZPV1) */
    void *pMatch2 = FindPattern("8D 4D AC C7 45 FC FF FF FF FF E8 ?? ?? ?? ?? B0 01 E9");
    if (!pMatch2) {
        LogF("[zumapathattr] Signature pLoadEnd not found.");
        return;
    }
    unsigned char *pLoadEnd = (unsigned char *)pMatch2 + 10;

    /* 3. CurvePostCopy */
    void *pMatch3 = FindPattern("8D 8D 54 FF FF FF C6 45 FC 00 E8 ?? ?? ?? ?? 83 7D E4 10");
    if (!pMatch3) {
        LogF("[zumapathattr] Signature pPostCopy not found.");
        return;
    }
    unsigned char *pPostCopy = (unsigned char *)pMatch3 + 10;

    /* 4. SetWayPoint Teleport Snap */
    void *pMatch4 = FindPattern("D8 6D 0C D9 5D FC E8 ?? ?? ?? ?? 8B 45 F8 D9 40 04 8B 4D 08 D8 67 04 83 EC 08");
    if (!pMatch4) {
        LogF("[zumapathattr] Signature pSetWp not found.");
        return;
    }
    unsigned char *pSetWp = (unsigned char *)pMatch4 + 11;

    /* 5. BallDrawer::Reset */
    unsigned char *pReset = (unsigned char *)FindPattern("33 D2 33 C0 89 14 81 89 54 81 14 40 83 F8 05 7C F3 C3");

    /* 6. BallDrawer::PushBall */
    unsigned char *pPushBall = (unsigned char *)FindPattern("55 8B EC 8B 45 0C 8B 14 81 56 8D 72 01 89 34 81 C1 E0 0A 03 C2 8B 55 08");
    if (!pPushBall) {
        pPushBall = (unsigned char *)FindPattern("55 8B EC 8B 45 0C 83 F8 ?? 76 ?? 6A ?? 58 8B 14 81");
    }

    /* 7. BallDrawer::PushShadow */
    unsigned char *pPushShadow = (unsigned char *)FindPattern("55 8B EC 8B 45 0C 8B 54 81 14 56 8D 72 01 89 74 81 14 C1 E0 0A 03 C2 8B");
    if (!pPushShadow) {
        pPushShadow = (unsigned char *)FindPattern("55 8B EC 8B 45 0C 83 F8 ?? 76 ?? 6A ?? 58 8B 54 81 14");
    }
    /* 8. BallDrawer::Draw */
    unsigned char *pDraw = (unsigned char *)FindPattern("55 8B EC 83 EC 08 53 56 8B F1 8D 46 28 57 8B 7D 08 89 75 F8 33 DB 89 45");

    /* 9. SparkleMgr::AddSparkle */
    unsigned char *pSparkleAdd = (unsigned char *)FindPattern("55 8B EC 83 EC 20 8B 45 18 53 56 8D 04 40 8D 34 81 57 8B 7E 10 8B 57 04");

    /* 10. HoleMgr::GetLayerBuffer */
    unsigned char *pLayerBuf = (unsigned char *)FindPattern("8B 44 BE 0C 85 C0");

    /* 11. Board::Draw loop limit */
    unsigned char *pLoop = (unsigned char *)FindPattern("8B 57 04 8B 4A 7C 56 53");

    const unsigned char fixed_typo[7] = { 0x8B, 0x45, 0xE8, 0x83, 0x78, 0x14, 0x02 };

    /* Dynamically resolve callee targets and return points from the matched opcodes */
    s_orig_loadend_target    = (void *)((char *)pLoadEnd + 5 + *(int32_t *)(pLoadEnd + 1));
    s_orig_destructor_target = (void *)((char *)pPostCopy + 5 + *(int32_t *)(pPostCopy + 1));
    s_orig_setpos            = (void *)((char *)(pSetWp + 37) + 5 + *(int32_t *)(pSetWp + 38));
    s_snap_ret               = (void *)((char *)pSetWp + 42);

    /* Dynamically resolve ZumaVecPushFn from instruction sequence after pTypo */
    for (int offset = 0; offset <= 64; ++offset) {
        unsigned char *p = pTypo + offset;
        if (p[0] == 0xC6 && p[1] == 0x45 && p[2] == 0xCC && p[3] == 0x00 &&
            p[4] == 0xC6 && p[5] == 0x45 && p[6] == 0xCD && p[7] == 0x00 &&
            p[8] == 0xE8) {
            unsigned char *pCall = p + 8;
            s_fnPush = (ZumaVecPushFn)(pCall + 5 + *(int32_t *)(pCall + 1));
            break;
        }
    }

    /* Dynamically resolve ZumaFreadFn from call site inside Buffer::ReadBytes */
    void *pFreadCall = FindPattern("50 56 6A 01 52 E8 ?? ?? ?? ??");
    if (pFreadCall) {
        unsigned char *pCall = (unsigned char *)pFreadCall + 5;
        s_fnFread = (ZumaFreadFn)(pCall + 5 + *(int32_t *)(pCall + 1));
    }

    /* Dynamically resolve helpers from pDraw (BallDrawer::Draw) */
    if (pDraw) {
        s_fnXmlDraw = (DrawXmlFn)((char *)pDraw + 0x25 + 5 + *(int32_t *)((char *)pDraw + 0x25 + 1));
        s_fnCurveDrawBallLayer = (DrawBallLayerFn)((char *)pDraw + 0x2F + 5 + *(int32_t *)((char *)pDraw + 0x2F + 1));
        s_fnDrawShadow = (BallDrawShadowFn)((char *)pDraw + 0x4B + 5 + *(int32_t *)((char *)pDraw + 0x4B + 1));
        LogF("[zumapathattr] Resolved pDraw targets: xml_draw=%p curve_ball_layer=%p draw_shadow=%p",
             s_fnXmlDraw, s_fnCurveDrawBallLayer, s_fnDrawShadow);
    }

    if (pSparkleAdd) {
        s_sparkle_add_ret = (void *)(pSparkleAdd + 11);
    }
    if (pLayerBuf) {
        s_layer_buf_ret = (void *)(pLayerBuf + 6);
    }

    DWORD old;

    /* 1. PopCap Curve Version 1 Typo Fix */
    if (pTypo && VirtualProtect(pTypo, sizeof(fixed_typo), PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_typo, pTypo, sizeof(fixed_typo));
        memcpy(pTypo, fixed_typo, sizeof(fixed_typo));
        VirtualProtect(pTypo, sizeof(fixed_typo), old, &old);
        s_pTypo = pTypo;
        LogF("[zumapathattr] Patched PopCap Curve Version 1 typo at %p", pTypo);
    }

    /* 2. CurveData::Load Hybrid ZPV1 Trailer Hook */
    if (pLoadEnd && s_orig_loadend_target && VirtualProtect(pLoadEnd, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_loadend, pLoadEnd, 5);
        unsigned char call_bytes[5];
        call_bytes[0] = 0xE8;
        DWORD rel = (DWORD)Hook_CurveLoadEnd - ((DWORD)pLoadEnd + 5);
        memcpy(&call_bytes[1], &rel, 4);
        memcpy(pLoadEnd, call_bytes, 5);
        VirtualProtect(pLoadEnd, 5, old, &old);
        s_pLoadEnd = pLoadEnd;
        LogF("[zumapathattr] Installed Hybrid ZPV1 Curve Hook at %p", pLoadEnd);
    }

    /* 3. Curve::Load Post-Copy Flag Hook */
    if (pPostCopy && s_orig_destructor_target && VirtualProtect(pPostCopy, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_postcopy, pPostCopy, 5);
        unsigned char call_bytes[5];
        call_bytes[0] = 0xE8;
        DWORD rel = (DWORD)Hook_CurvePostCopy - ((DWORD)pPostCopy + 5);
        memcpy(&call_bytes[1], &rel, 4);
        memcpy(pPostCopy, call_bytes, 5);
        VirtualProtect(pPostCopy, 5, old, &old);
        s_pPostCopy = pPostCopy;
        LogF("[zumapathattr] Installed CurvePostCopy Hook at %p", pPostCopy);
    }

    /* 4. WayPointMgr::SetWayPoint Teleport Snap Hook */
    if (pSetWp && s_orig_setpos && s_snap_ret && VirtualProtect(pSetWp, 42, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_snap, pSetWp, 42);
        unsigned char hook_bytes[42];
        memset(hook_bytes, 0x90, sizeof(hook_bytes));
        hook_bytes[0] = 0xE9;
        DWORD rel = (DWORD)Hook_TeleportSnap - ((DWORD)pSetWp + 5);
        memcpy(&hook_bytes[1], &rel, 4);
        memcpy(pSetWp, hook_bytes, sizeof(hook_bytes));
        VirtualProtect(pSetWp, 42, old, &old);
        s_pSetWp = pSetWp;
        LogF("[zumapathattr] Installed Explicit Teleport Snap Hook at %p", pSetWp);
    }

    /* 5. BallDrawer::Reset Hook */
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
        LogF("[zumapathattr] Installed BallDrawer::Reset Hook at %p", pReset);
    }

    /* 6. BallDrawer::PushBall Hook */
    if (pPushBall && VirtualProtect(pPushBall, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_pushball, pPushBall, 5);
        unsigned char jmp_bytes[5];
        jmp_bytes[0] = 0xE9;
        DWORD rel = (DWORD)Hook_BallDrawerPushBall - ((DWORD)pPushBall + 5);
        memcpy(&jmp_bytes[1], &rel, 4);
        memcpy(pPushBall, jmp_bytes, 5);
        VirtualProtect(pPushBall, 5, old, &old);
        s_pPushBall = pPushBall;
        LogF("[zumapathattr] Installed BallDrawer::PushBall Hook at %p", pPushBall);
    }

    /* 7. BallDrawer::PushShadow Hook */
    if (pPushShadow && VirtualProtect(pPushShadow, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_pushshadow, pPushShadow, 5);
        unsigned char jmp_bytes[5];
        jmp_bytes[0] = 0xE9;
        DWORD rel = (DWORD)Hook_BallDrawerPushShadow - ((DWORD)pPushShadow + 5);
        memcpy(&jmp_bytes[1], &rel, 4);
        memcpy(pPushShadow, jmp_bytes, 5);
        VirtualProtect(pPushShadow, 5, old, &old);
        s_pPushShadow = pPushShadow;
        LogF("[zumapathattr] Installed BallDrawer::PushShadow Hook at %p", pPushShadow);
    }

    /* 8. BallDrawer::Draw Hook */
    if (pDraw && VirtualProtect(pDraw, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_draw, pDraw, 5);
        unsigned char jmp_bytes[5];
        jmp_bytes[0] = 0xE9;
        DWORD rel = (DWORD)Hook_BallDrawerDraw - ((DWORD)pDraw + 5);
        memcpy(&jmp_bytes[1], &rel, 4);
        memcpy(pDraw, jmp_bytes, 5);
        VirtualProtect(pDraw, 5, old, &old);
        s_pDraw = pDraw;
        LogF("[zumapathattr] Installed BallDrawer::Draw Hook at %p", pDraw);
    }

    /* 9. SparkleMgr::AddSparkle Clamp Hook */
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
        LogF("[zumapathattr] Installed SparkleMgr::AddSparkle clamp hook at %p", pSparkleAdd);
    }

    /* 10. HoleMgr::GetLayerBuffer Clamp Hook */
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
        LogF("[zumapathattr] Installed HoleMgr::GetLayerBuffer clamp hook at %p", pLayerBuf);
    }

    /* 11. Board::Draw loop limit patch (5 -> 10) */
    if (pLoop && pLoop[14] == 0x83 && pLoop[15] == 0xFE && pLoop[16] == 0x05) {
        if (VirtualProtect(pLoop + 16, 1, PAGE_EXECUTE_READWRITE, &old)) {
            s_orig_loop_byte = pLoop[16];
            pLoop[16] = 0x0A; /* cmp esi, 10 */
            VirtualProtect(pLoop + 16, 1, old, &old);
            s_pLoopByte = pLoop + 16;
            LogF("[zumapathattr] Patched Board::Draw loop limit from 5 to 10 at %p", pLoop + 16);
        }
    }

    /* 12. CurveMgr::DrawHoles bounds clamp hook (blocks prio >= 5 heap corruption/crash) */
    unsigned char *pDrawHoles = (unsigned char *)FindPattern("55 8B EC 83 EC 10 53 56 57 8B 7D 08 8B F1 6A 01 8B CF");
    if (!pDrawHoles && s_fnCurveDrawBallLayer) {
        unsigned char *pThunk = (unsigned char *)s_fnCurveDrawBallLayer;
        if (pThunk[4] == 0xE9) {
            pDrawHoles = pThunk + 4 + 5 + *(int32_t *)(pThunk + 5);
        }
    }
    if (pDrawHoles && memcmp(pDrawHoles, "\x55\x8B\xEC\x83\xEC\x10", 6) == 0) {
        s_pCurveHolesRealRet = (void *)(pDrawHoles + 6);
        for (int i = 0; i < 140; i++) {
            if (pDrawHoles[i] == 0x8B && pDrawHoles[i+1] == 0x0D) {
                s_pSparkleImg = *(void ***)(pDrawHoles + i + 2);
            }
            if (pDrawHoles[i] == 0x8B && pDrawHoles[i+1] == 0xCF && pDrawHoles[i+2] == 0xE8 && s_pSparkleImg) {
                int32_t rel = *(int32_t *)(pDrawHoles + i + 3);
                s_fnDrawImageCel = (GraphicsDrawImageCelFn)(pDrawHoles + i + 7 + rel);
                break;
            }
        }
        LogF("[zumapathattr] Resolved sparkle drawer: img_ptr=%p fn_draw_cel=%p",
             s_pSparkleImg, s_fnDrawImageCel);
        if (VirtualProtect(pDrawHoles, 6, PAGE_EXECUTE_READWRITE, &old)) {
            memcpy(s_orig_drawholes, pDrawHoles, 6);
            unsigned char jmp_bytes[6];
            jmp_bytes[0] = 0xE9;
            DWORD rel = (DWORD)Hook_CurveMgrDrawHolesReal - ((DWORD)pDrawHoles + 5);
            memcpy(&jmp_bytes[1], &rel, 4);
            jmp_bytes[5] = 0x90;
            memcpy(pDrawHoles, jmp_bytes, 6);
            VirtualProtect(pDrawHoles, 6, old, &old);
            s_pDrawHoles = pDrawHoles;
            LogF("[zumapathattr] Installed CurveMgr::DrawHoles clamp hook at %p", pDrawHoles);
        }
    }

    /* 13. SparkleMgr::Update hook (updates ext sparkles 5..20 every frame) */
    unsigned char *pSparkleUpdate = (unsigned char *)FindPattern("55 8B EC 83 EC 08 53 56 57 89 4D F8 8D 79 10 C7 45 FC 06 00 00 00");
    if (pSparkleUpdate && VirtualProtect(pSparkleUpdate, 6, PAGE_EXECUTE_READWRITE, &old)) {
        s_sparkle_update_ret = (void *)(pSparkleUpdate + 6);
        memcpy(s_orig_sparkleupdate, pSparkleUpdate, 6);
        unsigned char jmp_bytes[6];
        jmp_bytes[0] = 0xE9;
        DWORD rel = (DWORD)Hook_SparkleUpdate - ((DWORD)pSparkleUpdate + 5);
        memcpy(&jmp_bytes[1], &rel, 4);
        jmp_bytes[5] = 0x90;
        memcpy(pSparkleUpdate, jmp_bytes, 6);
        VirtualProtect(pSparkleUpdate, 6, old, &old);
        s_pSparkleUpdate = pSparkleUpdate;
        LogF("[zumapathattr] Installed SparkleMgr::Update hook at %p", pSparkleUpdate);
    }

    /* 14. State 1 Intro loop limit patch (5 -> 10) */
    unsigned char *pS1Loop = (unsigned char *)FindPattern("8B 4F 04 8B 49 74 56 53 ?? ?? ?? ?? ?? 8B 57 04 8B 4A 7C 56 53 ?? ?? ?? ?? ?? 46 83 FE 05");
    if (pS1Loop && pS1Loop[27] == 0x05) {
        if (VirtualProtect(pS1Loop + 27, 1, PAGE_EXECUTE_READWRITE, &old)) {
            s_orig_s1_loop_byte = pS1Loop[27];
            pS1Loop[27] = 0x0A; /* cmp esi, 10 */
            VirtualProtect(pS1Loop + 27, 1, old, &old);
            s_pS1LoopByte = pS1Loop + 27;
            LogF("[zumapathattr] Patched State 1 Intro loop limit from 5 to 10 at %p", pS1Loop + 27);
        }
    }

    s_hooks_installed = true;
    LogF("[zumapathattr] Core curve, teleport, and priority 0..20 subsystem initialized.");
}

static void UninstallPathAttrHooks(void) {
    if (!s_hooks_installed) return;

    DWORD old;
    if (s_pTypo && VirtualProtect(s_pTypo, sizeof(s_orig_typo), PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pTypo, s_orig_typo, sizeof(s_orig_typo));
        VirtualProtect(s_pTypo, sizeof(s_orig_typo), old, &old);
    }
    if (s_pLoadEnd && VirtualProtect(s_pLoadEnd, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pLoadEnd, s_orig_loadend, 5);
        VirtualProtect(s_pLoadEnd, 5, old, &old);
    }
    if (s_pPostCopy && VirtualProtect(s_pPostCopy, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pPostCopy, s_orig_postcopy, 5);
        VirtualProtect(s_pPostCopy, 5, old, &old);
    }
    if (s_pSetWp && VirtualProtect(s_pSetWp, 42, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pSetWp, s_orig_snap, 42);
        VirtualProtect(s_pSetWp, 42, old, &old);
    }
    if (s_pReset && VirtualProtect(s_pReset, 18, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pReset, s_orig_reset, 18);
        VirtualProtect(s_pReset, 18, old, &old);
    }
    if (s_pPushBall && VirtualProtect(s_pPushBall, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pPushBall, s_orig_pushball, 5);
        VirtualProtect(s_pPushBall, 5, old, &old);
    }
    if (s_pPushShadow && VirtualProtect(s_pPushShadow, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pPushShadow, s_orig_pushshadow, 5);
        VirtualProtect(s_pPushShadow, 5, old, &old);
    }
    if (s_pDraw && VirtualProtect(s_pDraw, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pDraw, s_orig_draw, 5);
        VirtualProtect(s_pDraw, 5, old, &old);
    }
    if (s_pSparkleAdd && VirtualProtect(s_pSparkleAdd, 11, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pSparkleAdd, s_orig_sparkleadd, 11);
        VirtualProtect(s_pSparkleAdd, 11, old, &old);
    }
    if (s_pLayerBuf && VirtualProtect(s_pLayerBuf, 6, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pLayerBuf, s_orig_layerbuf, 6);
        VirtualProtect(s_pLayerBuf, 6, old, &old);
    }
    if (s_pLoopByte && VirtualProtect(s_pLoopByte, 1, PAGE_EXECUTE_READWRITE, &old)) {
        *s_pLoopByte = s_orig_loop_byte;
        VirtualProtect(s_pLoopByte, 1, old, &old);
    }
    if (s_pDrawHoles && VirtualProtect(s_pDrawHoles, 6, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pDrawHoles, s_orig_drawholes, 6);
        VirtualProtect(s_pDrawHoles, 6, old, &old);
    }
    if (s_pSparkleUpdate && VirtualProtect(s_pSparkleUpdate, 6, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pSparkleUpdate, s_orig_sparkleupdate, 6);
        VirtualProtect(s_pSparkleUpdate, 6, old, &old);
    }
    if (s_pS1LoopByte && VirtualProtect(s_pS1LoopByte, 1, PAGE_EXECUTE_READWRITE, &old)) {
        *s_pS1LoopByte = s_orig_s1_loop_byte;
        VirtualProtect(s_pS1LoopByte, 1, old, &old);
    }

    s_hooks_installed = false;
    LogF("[zumapathattr] Core curve, teleport, and priority 0..20 subsystem uninstalled cleanly.");
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD reason, LPVOID lpvReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        InstallPathAttrHooks();
    } else if (reason == DLL_PROCESS_DETACH) {
        if (lpvReserved == NULL) {
            UninstallPathAttrHooks();
        }
    }
    return TRUE;
}
