/* =========================================================================
 * zumapathattr.dll - Curve Engine & Teleport Driver for Zuma Deluxe
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite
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
 *      portal-safe perpendiculars, smoothed rotations, and physical arc-length
 *      tables (`arc_dist`) per curve.
 *   4. Explicit Teleport Snap Hook
 *      Snaps ball position across portal jump points instantly in 1 frame,
 *      guided purely by explicit flag (cmp byte ptr [edi+34], 0), and records
 *      clump-compensated cumulative physical arc distance per ball.
 *   5. Clump-Aware Physical Rolling Hook (Ball::DrawNormal)
 *      Replaces raw waypoint index rolling with physical cumulative arc-length
 *      (`1.0 cel / px`) so tight clumps do not overspin and loose clumps do
 *      not under-roll (matching Zuma.exe 1:1 on normal 32px spacing).
 *
 * Note: Curve/Ball/Shadow/Sparkle Priority 0..20 is handled independently
 *       by zumapriority.dll.
 * ========================================================================= */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include "zuma_hook_util.h"
#include "zuma_conf_path.h"

#define THISCALL __attribute__((thiscall))

static void LogF(const char *fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    OutputDebugStringA(buf);

    char logpath[MAX_PATH];
    if (zuma_get_game_dir(logpath, MAX_PATH) &&
        strlen(logpath) + sizeof("\\zumatest.log") <= MAX_PATH) {
        strcat(logpath, "\\zumatest.log");
    } else {
        strcpy(logpath, "zumatest.log");
    }
    if (GetFileAttributesA(logpath) != INVALID_FILE_ATTRIBUTES || GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES) {
        FILE *f = fopen(logpath, "a");
        if (!f) f = fopen("zumatest.log", "a");
        if (f) {
            fprintf(f, "[%lu]%s\n", (unsigned long)GetTickCount(), buf);
            fclose(f);
        }
    }
}

__declspec(dllexport) BOOL __cdecl ZPA_IsActive(void) {
    return TRUE;
}

__declspec(dllexport) BOOL __cdecl ZTP_IsActive(void) {
    return TRUE;
}

#define ZTP_MAGIC_PAD 0x5A50u

static void *s_orig_loadend_target    = NULL;
static void *s_orig_destructor_target = NULL;
static void *s_orig_setpos            = NULL;
static void *s_snap_ret               = NULL;

typedef size_t (__cdecl *ZumaFreadFn)(void *dst, size_t elem_size, size_t count, void *zuma_file);
typedef void (THISCALL *ZumaVecPushFn)(void *vec, const void *proto);
static ZumaVecPushFn s_fnPush  = NULL;
static ZumaFreadFn   s_fnFread = NULL;

static unsigned char *s_pTypo     = NULL;
static unsigned char *s_pLoadEnd  = NULL;
static unsigned char *s_pPostCopy = NULL;
static unsigned char *s_pSetWp    = NULL;
static unsigned char *s_pBallRoll = NULL;
static void          *s_ball_roll_ret = NULL;

static unsigned char s_orig_typo[7];
static unsigned char s_orig_snap[64];
static int           s_snap_patch_len = 42;
static unsigned char s_orig_loadend[5];
static unsigned char s_orig_postcopy[5];
static unsigned char s_orig_ball_roll[8];
static bool s_hooks_installed = false;

static const float kHalf = 0.5f;

#pragma pack(push, 1)
typedef struct {
    float   x;
    float   y;
    uint8_t have_perpendicular;
    uint8_t have_avg_rotation;
    uint8_t _pad_a[2];
    float   perp_x;
    float   perp_y;
    float   perp_z;
    float   rotation;
    float   avg_rotation;
    uint8_t in_tunnel;
    uint8_t priority;
    uint8_t is_teleport;
    uint8_t _pad_b;
} ZumaWayPoint;
#pragma pack(pop)

typedef char ZumaWayPoint_SizeAssert[(sizeof(ZumaWayPoint) == 36) ? 1 : -1];

/* Per-curve physical arc-length table & 4-way set-associative Ball -> arc cache */
#define MAX_TRACKED_CURVES 32
#define BALL_ARC_SETS      512  /* power of 2 */
#define BALL_ARC_WAYS      4

typedef struct {
    const void         *pCurve;
    const ZumaWayPoint *wp_start;
    size_t              count;
    float              *arc_dist;
} CurveArcSlot;

typedef struct {
    const void *ball;
    float       wp_pos;
    float       arc_dist;
    uint32_t    last_portal_ms;
} BallArcEntry;

static CurveArcSlot s_curve_arcs[MAX_TRACKED_CURVES];
static const CurveArcSlot *s_last_arc_slot = NULL;
static uint32_t     s_curve_arc_next = 0;
static BallArcEntry s_ball_arc_cache[BALL_ARC_SETS][BALL_ARC_WAYS];
static uint8_t      s_ball_arc_rr[BALL_ARC_SETS];

static inline uint32_t HashBallPtr(const void *ball) {
    uintptr_t v = (uintptr_t)ball;
    v ^= v >> 13;
    v *= 0x9E3779B1u;
    return (uint32_t)((v >> 4) & (BALL_ARC_SETS - 1u));
}

static void BuildCurveArcDistTable(const void *pCurve, const ZumaWayPoint *wp, size_t wp_count) {
    if (!pCurve) return;
    int slot_idx = -1;
    for (int i = 0; i < MAX_TRACKED_CURVES; i++) {
        if (s_curve_arcs[i].pCurve == pCurve) {
            slot_idx = i;
            break;
        }
    }
    if (slot_idx < 0) {
        for (int i = 0; i < MAX_TRACKED_CURVES; i++) {
            if (s_curve_arcs[i].pCurve == NULL) {
                slot_idx = i;
                break;
            }
        }
    }
    if (slot_idx < 0) {
        slot_idx = (int)(s_curve_arc_next++ % MAX_TRACKED_CURVES);
    }

    CurveArcSlot *slot = &s_curve_arcs[slot_idx];
    if (slot->arc_dist) {
        free(slot->arc_dist);
        slot->arc_dist = NULL;
    }
    slot->pCurve = NULL;
    slot->wp_start = NULL;
    slot->count = 0;

    if (!wp || wp_count == 0u) return;
    float *arr = (float *)malloc(wp_count * sizeof(float));
    if (!arr) return;

    arr[0] = 0.0f;
    for (size_t i = 1u; i < wp_count; i++) {
        if (wp[i - 1u].is_teleport != 0) {
            /* Portal jump produces zero physical rolling travel */
            arr[i] = arr[i - 1u];
        } else {
            float dx = wp[i].x - wp[i - 1u].x;
            float dy = wp[i].y - wp[i - 1u].y;
            arr[i] = arr[i - 1u] + sqrtf(dx * dx + dy * dy);
        }
    }

    slot->pCurve = pCurve;
    slot->wp_start = wp;
    slot->count = wp_count;
    slot->arc_dist = arr;

    /* Reset ball cache whenever a curve initializes so recycled Ball* pointers never reuse old level state */
    s_last_arc_slot = NULL;
    memset(s_ball_arc_cache, 0, sizeof(s_ball_arc_cache));
    memset(s_ball_arc_rr, 0, sizeof(s_ball_arc_rr));
}

static void FreeAllCurveArcTables(void) {
    s_last_arc_slot = NULL;
    for (int i = 0; i < MAX_TRACKED_CURVES; i++) {
        if (s_curve_arcs[i].arc_dist) {
            free(s_curve_arcs[i].arc_dist);
            s_curve_arcs[i].arc_dist = NULL;
        }
        s_curve_arcs[i].pCurve = NULL;
        s_curve_arcs[i].wp_start = NULL;
        s_curve_arcs[i].count = 0;
    }
    memset(s_ball_arc_cache, 0, sizeof(s_ball_arc_cache));
    memset(s_ball_arc_rr, 0, sizeof(s_ball_arc_rr));
}

static void __cdecl RecordBallArcDist(
    const void *pCurve,
    const void *ball,
    float wp_pos,
    const ZumaWayPoint *wp0,
    const ZumaWayPoint *wp1,
    float frac
) {
    if (!ball || !wp0) return;

    const CurveArcSlot *slot = s_last_arc_slot;
    if (!(slot && slot->arc_dist && slot->wp_start &&
          (!pCurve || slot->pCurve == pCurve) &&
          wp0 >= slot->wp_start && (size_t)(wp0 - slot->wp_start) < slot->count)) {
        slot = NULL;
        if (pCurve) {
            for (int i = 0; i < MAX_TRACKED_CURVES; i++) {
                const CurveArcSlot *s = &s_curve_arcs[i];
                if (s->pCurve == pCurve && s->arc_dist && s->wp_start &&
                    wp0 >= s->wp_start && (size_t)(wp0 - s->wp_start) < s->count) {
                    slot = s;
                    break;
                }
            }
        }
        if (!slot) {
            for (int i = 0; i < MAX_TRACKED_CURVES; i++) {
                const CurveArcSlot *s = &s_curve_arcs[i];
                if (s->arc_dist && s->wp_start &&
                    wp0 >= s->wp_start && (size_t)(wp0 - s->wp_start) < s->count) {
                    slot = s;
                    break;
                }
            }
        }
        if (!slot) return;
        s_last_arc_slot = slot;
    }

    size_t i0 = (size_t)(wp0 - slot->wp_start);
    size_t i1 = (wp1 && wp1 >= slot->wp_start && (size_t)(wp1 - slot->wp_start) < slot->count)
              ? (size_t)(wp1 - slot->wp_start)
              : i0;

    int just_teleported = 0;
    float arc;
    if (wp_pos < 0.0f) {
        arc = wp_pos;
    } else if (i0 + 1u >= slot->count) {
        arc = slot->arc_dist[slot->count - 1u] + (wp_pos - (float)(slot->count - 1u));
    } else if (wp0->is_teleport != 0) {
        arc = (frac <= 0.5f) ? slot->arc_dist[i0] : slot->arc_dist[i1];
        if (frac > 0.5f) just_teleported = 1;
    } else {
        float f = frac;
        if (f < 0.0f) f = 0.0f;
        if (f > 1.0f) f = 1.0f;
        arc = slot->arc_dist[i0] + (slot->arc_dist[i1] - slot->arc_dist[i0]) * f;
    }

    uint32_t now_ms = just_teleported ? GetTickCount() : 0u;
    uint32_t set = HashBallPtr(ball);
    int empty_way = -1;
    for (int w = 0; w < BALL_ARC_WAYS; w++) {
        if (s_ball_arc_cache[set][w].ball == ball) {
            s_ball_arc_cache[set][w].wp_pos = wp_pos;
            s_ball_arc_cache[set][w].arc_dist = arc;
            if (just_teleported) s_ball_arc_cache[set][w].last_portal_ms = now_ms;
            return;
        }
        if (s_ball_arc_cache[set][w].ball == NULL && empty_way < 0) {
            empty_way = w;
        }
    }

    int way = (empty_way >= 0) ? empty_way : (int)(s_ball_arc_rr[set]++ & (BALL_ARC_WAYS - 1u));
    s_ball_arc_cache[set][way].ball = ball;
    s_ball_arc_cache[set][way].wp_pos = wp_pos;
    s_ball_arc_cache[set][way].arc_dist = arc;
    s_ball_arc_cache[set][way].last_portal_ms = now_ms;
}

__declspec(dllexport) int __cdecl ZPA_WasBallRecentlyTeleported(const void *ball, uint32_t window_ms) {
    if (!ball) return 0;
    uint32_t now = GetTickCount();
    uint32_t set = HashBallPtr(ball);
    for (int w = 0; w < BALL_ARC_WAYS; w++) {
        const BallArcEntry *e = &s_ball_arc_cache[set][w];
        if (e->ball == ball && e->last_portal_ms != 0u) {
            return ((uint32_t)(now - e->last_portal_ms) <= window_ms) ? 1 : 0;
        }
    }
    return 0;
}

static int __cdecl ComputeBallRollIndex(const void *ball) {
    if (!ball) return 0;
    float cur_wp = *(const float *)((const uint8_t *)ball + 0x0C);
    uint32_t set = HashBallPtr(ball);
    for (int w = 0; w < BALL_ARC_WAYS; w++) {
        const BallArcEntry *e = &s_ball_arc_cache[set][w];
        if (e->ball == ball && e->wp_pos == cur_wp) {
            return (int)e->arc_dist;
        }
    }
    return (int)cur_wp;
}

/* Hook 4: WayPointMgr::SetWayPoint Teleport Snap + Arc-Dist Recorder */
__attribute__((naked)) static void Hook_TeleportSnap(void) {
    __asm__ __volatile__(
        "pushl -4(%%ebp)\n\t"
        "pushl -8(%%ebp)\n\t"
        "pushl %%edi\n\t"
        "pushl 12(%%ebp)\n\t"
        "pushl 8(%%ebp)\n\t"
        "pushl %%esi\n\t"
        "movl %[fn_arc], %%eax\n\t"
        "call *%%eax\n\t"
        "addl $24, %%esp\n\t"
        "movl -8(%%ebp), %%eax\n\t"
        "subl $8, %%esp\n\t"
        "cmpb $0, 34(%%edi)\n\t"
        "je 1f\n\t"
        "flds -4(%%ebp)\n\t"
        "fcoms %[half]\n\t"
        "fnstsw %%ax\n\t"
        "sahf\n\t"
        "fstp %%st(0)\n\t"
        "ja 2f\n\t"
        "flds 4(%%edi)\n\t"
        "fstps 4(%%esp)\n\t"
        "flds (%%edi)\n\t"
        "fstps (%%esp)\n\t"
        "jmp 3f\n\t"
        "2:\n\t"
        "movl -8(%%ebp), %%eax\n\t"
        "flds 4(%%eax)\n\t"
        "fstps 4(%%esp)\n\t"
        "flds (%%eax)\n\t"
        "fstps (%%esp)\n\t"
        "movl -8(%%ebp), %%edi\n\t"
        "jmp 3f\n\t"
        "1:\n\t"
        "movl -8(%%ebp), %%eax\n\t"
        "flds 4(%%eax)\n\t"
        "fsubs 4(%%edi)\n\t"
        "fmuls -4(%%ebp)\n\t"
        "fadds 4(%%edi)\n\t"
        "fstps 4(%%esp)\n\t"
        "flds (%%eax)\n\t"
        "fsubs (%%edi)\n\t"
        "fmuls -4(%%ebp)\n\t"
        "fadds (%%edi)\n\t"
        "fstps (%%esp)\n\t"
        "3:\n\t"
        "movl 8(%%ebp), %%ecx\n\t"
        "call *%[fn_setpos]\n\t"
        "jmp *%[fn_ret]\n\t"
        :
        : [half] "m" (kHalf),
          [fn_arc] "i" (RecordBallArcDist),
          [fn_setpos] "m" (s_orig_setpos),
          [fn_ret] "m" (s_snap_ret)
        : "memory"
    );
}

/* Hook 5: Ball::DrawNormal Physical Arc-Length Rolling Hook (0x00403E6A) */
__attribute__((naked)) static void Hook_BallDrawNormalRoll(void) {
    __asm__ __volatile__(
        "pushl %%ecx\n\t"
        "pushl %%edx\n\t"
        "pushl %%esi\n\t"
        "movl %[fn], %%eax\n\t"
        "call *%%eax\n\t"
        "addl $4, %%esp\n\t"
        "popl %%edx\n\t"
        "popl %%ecx\n\t"
        "jmp *%[fn_ret]\n\t"
        :
        : [fn] "i" (ComputeBallRollIndex),
          [fn_ret] "m" (s_ball_roll_ret)
        : "memory"
    );
}

/* Hook 2: Hybrid ZPV1 Trailer Parser */
typedef struct {
    float x;
    float y;
    uint8_t priority;
    uint8_t in_tunnel;
    uint8_t pad[2];
} ZumaPathPoint;

static void __cdecl ZPV1_TryOverride(void *reader, void *curve_data) {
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

__attribute__((naked)) static void Hook_CurveLoadEnd_VC80(void) {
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
        : [fn] "i" (ZPV1_TryOverride),
          [fn_ret] "m" (s_orig_loadend_target)
        : "memory"
    );
}

/* Hook 3: CurvePostCopy Hook */
static void ComputeWayPointPerp(ZumaWayPoint *wp, size_t wp_count, size_t k) {
    if (k >= wp_count || wp[k].have_perpendicular) return;

    float vx = 1.0f, vy = 0.0f;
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
    float nx = 1.0f, ny = 0.0f;
    if (len > 1e-6f) { nx = vx / len; ny = vy / len; }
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
    for (size_t i = 0; i < wp_count; i++) wp[i].is_teleport = 0;

    if (cd_start && cd_end && cd_end > cd_start) {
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

    BuildCurveArcDistTable(pCurve, wp, wp_count);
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

__attribute__((naked)) static void Hook_CurvePostCopy_VC80(void) {
    __asm__ __volatile__(
        "pushl %%ecx\n\t"
        "leal -4(%%esi), %%eax\n\t"
        "pushl %%eax\n\t"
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

static ZHU_Hook s_hk_wp_calc_perp;
static ZHU_Hook s_hk_wp_calc_avg_rot;
static ZHU_Hook s_hk_wp_get_perp;
static ZHU_Hook s_hk_wp_get_rot;
static volatile LONG s_wp_guard_logged = 0;

typedef void  (THISCALL *ZpaCalcPerpFn)(void *self, int idx);
typedef void  (THISCALL *ZpaCalcAvgRotFn)(void *self, int idx);
typedef void *(THISCALL *ZpaGetPerpFn)(void *self, float *out_vec3, float dist);
typedef float (THISCALL *ZpaGetRotFn)(void *self, int idx);

static inline int zpa_wp_bounds(const void *wpm, ZumaWayPoint **out_begin) {
    static const void *s_cached_wpm[2] = { NULL, NULL };
    if (!wpm || (uintptr_t)wpm < 0x10000u) {
        if (out_begin) *out_begin = NULL;
        return 0;
    }
    if (wpm != s_cached_wpm[0] && wpm != s_cached_wpm[1]) {
        if (IsBadReadPtr(wpm, 0x10u)) {
            if (out_begin) *out_begin = NULL;
            return 0;
        }
        s_cached_wpm[1] = s_cached_wpm[0];
        s_cached_wpm[0] = wpm;
    }
    uint8_t *beg = *(uint8_t *const *)((const uint8_t *)wpm + 0x08u);
    uint8_t *end = *(uint8_t *const *)((const uint8_t *)wpm + 0x0Cu);
    if (out_begin) *out_begin = (ZumaWayPoint *)beg;
    if (!beg || !end || end <= beg) return 0;
    return (int)((size_t)(end - beg) / sizeof(ZumaWayPoint));
}

static void THISCALL hk_WayPointMgr_CalcPerp(void *self, int idx) {
    ZumaWayPoint *wp = NULL;
    int count = zpa_wp_bounds(self, &wp);
    if (!wp || count <= 0 || idx < 0 || idx >= count) {
        if (InterlockedCompareExchange(&s_wp_guard_logged, 1, 0) == 0) {
            LogF("[ZPA] Guarded WayPointMgr::CalcPerp empty/OOB (idx=%d count=%d)", idx, count);
        }
        return;
    }
    if (wp[idx].have_perpendicular != 0u) return;
    if (count == 1 && idx == 0) {
        wp[0].perp_x = 0.0f;
        wp[0].perp_y = 1.0f;
        wp[0].perp_z = 0.0f;
        wp[0].rotation = 0.0f;
        wp[0].have_perpendicular = 1u;
        return;
    }
    ZpaCalcPerpFn orig = (ZpaCalcPerpFn)(uintptr_t)s_hk_wp_calc_perp.trampoline;
    if (orig) orig(self, idx);
}

static void THISCALL hk_WayPointMgr_CalcAvgRotation(void *self, int idx) {
    ZumaWayPoint *wp = NULL;
    int count = zpa_wp_bounds(self, &wp);
    if (!wp || count <= 0 || idx < 0 || idx >= count) return;
    if (wp[idx].have_avg_rotation != 0u) return;
    ZpaCalcAvgRotFn orig = (ZpaCalcAvgRotFn)(uintptr_t)s_hk_wp_calc_avg_rot.trampoline;
    if (orig) orig(self, idx);
}

static void *THISCALL hk_WayPointMgr_GetPerp(void *self, float *out_vec3, float dist) {
    ZumaWayPoint *wp = NULL;
    int count = zpa_wp_bounds(self, &wp);
    if (!wp || count <= 0) {
        if (out_vec3) {
            out_vec3[0] = 0.0f;
            out_vec3[1] = 1.0f;
            out_vec3[2] = 0.0f;
        }
        return out_vec3;
    }
    ZpaGetPerpFn orig = (ZpaGetPerpFn)(uintptr_t)s_hk_wp_get_perp.trampoline;
    return orig ? orig(self, out_vec3, dist) : out_vec3;
}

static float THISCALL hk_WayPointMgr_GetRotation(void *self, int idx) {
    ZumaWayPoint *wp = NULL;
    int count = zpa_wp_bounds(self, &wp);
    if (!wp || count <= 0) return 0.0f;
    ZpaGetRotFn orig = (ZpaGetRotFn)(uintptr_t)s_hk_wp_get_rot.trampoline;
    return orig ? orig(self, idx) : 0.0f;
}

static void InstallWayPointEmptyGuards(int vc80) {
    if (vc80) return;
    void *p_calc_perp = zhu_find_unique_pattern(
        "55 8B EC 83 EC 18 8B 51 08 56 57 8B 7D 08 8D 04 FF 8D 34 82 8A 46 08",
        "WayPointMgr::CalcPerp", LogF);
    void *p_calc_avg = zhu_find_unique_pattern(
        "55 8B EC 83 EC 08 53 56 8B 75 08 57 8B F9 8B 4F 08 8D 04 F6 8D 1C 81 8A 43 09",
        "WayPointMgr::CalcAvgRotation", LogF);
    void *p_get_perp = zhu_find_unique_pattern(
        "55 8B EC D9 45 0C 53 56 57 8B F1 E8 ?? ?? ?? ?? 8B F8 85 FF 7D 02 33 FF 8B 46 08",
        "WayPointMgr::GetPerp", LogF);
    void *p_get_rot = zhu_find_unique_pattern(
        "55 8B EC 56 8B 75 08 85 F6 57 7D 02 33 F6 8B 41 08 85 C0 75 04 33 D2 EB 16",
        "WayPointMgr::GetRotation", LogF);
    if (p_calc_perp) {
        zhu_install_trampoline(&s_hk_wp_calc_perp, p_calc_perp, 6,
                               (void *)(uintptr_t)hk_WayPointMgr_CalcPerp, "WayPointMgr::CalcPerp", LogF);
    }
    if (p_calc_avg) {
        zhu_install_trampoline(&s_hk_wp_calc_avg_rot, p_calc_avg, 6,
                               (void *)(uintptr_t)hk_WayPointMgr_CalcAvgRotation, "WayPointMgr::CalcAvgRotation", LogF);
    }
    if (p_get_perp) {
        zhu_install_trampoline(&s_hk_wp_get_perp, p_get_perp, 6,
                               (void *)(uintptr_t)hk_WayPointMgr_GetPerp, "WayPointMgr::GetPerp", LogF);
    }
    if (p_get_rot) {
        zhu_install_trampoline(&s_hk_wp_get_rot, p_get_rot, 7,
                               (void *)(uintptr_t)hk_WayPointMgr_GetRotation, "WayPointMgr::GetRotation", LogF);
    }
    LogF("[ZPA] WayPointMgr empty/OOB guards active: CalcPerp=%p CalcAvgRot=%p GetPerp=%p GetRot=%p",
         p_calc_perp, p_calc_avg, p_get_perp, p_get_rot);
}

static void InstallPathAttrHooks(void) {
    int vc80 = zuma_abi_is_vc80();
    InstallWayPointEmptyGuards(vc80);
    unsigned char *pTypo = NULL;
    unsigned char *pLoadEnd = NULL;
    unsigned char *pPostCopy = NULL;
    unsigned char *pSetWp = NULL;
    void *fnLoadEndHook = (void *)Hook_CurveLoadEnd;
    void *fnPostCopyHook = (void *)Hook_CurvePostCopy;

    if (vc80) {
        void *pMatch2 = zhu_find_unique_pattern("8D 4D BC C7 45 FC FF FF FF FF E8 ?? ?? ?? ?? B0 01 E9", "CurveLoadEnd(VC80)", LogF);
        if (!pMatch2) return;
        pLoadEnd = (unsigned char *)pMatch2 + 10;
        fnLoadEndHook = (void *)Hook_CurveLoadEnd_VC80;

        void *pMatch3 = zhu_find_unique_pattern("8D 4D 80 C6 45 FC 00 E8 ?? ?? ?? ?? 83 7D EC 10", "CurvePostCopy(VC80)", LogF);
        if (!pMatch3) return;
        pPostCopy = (unsigned char *)pMatch3 + 7;
        fnPostCopyHook = (void *)Hook_CurvePostCopy_VC80;

        void *pMatch4 = zhu_find_unique_pattern("DA 65 FC 53 D9 5D FC E8 ?? ?? ?? ?? 8B 45 F8 D9 40 04 8B 4D 08 D8 67 04 83 EC 08", "SetWayPointSnap(VC80)", LogF);
        if (!pMatch4) return;
        pSetWp = (unsigned char *)pMatch4 + 12;
        s_snap_patch_len = 61;

        s_orig_loadend_target    = (void *)((char *)pLoadEnd + 5 + *(int32_t *)(pLoadEnd + 1));
        s_orig_destructor_target = (void *)((char *)pPostCopy + 5 + *(int32_t *)(pPostCopy + 1));
        s_orig_setpos            = (void *)((char *)(pSetWp + 56) + 5 + *(int32_t *)(pSetWp + 57));
        s_snap_ret               = (void *)((char *)pSetWp + 61);

        void *pPush = zhu_find_first_pattern("C6 45 98 00 C6 45 99 00 E8 ?? ?? ?? ?? 8B CB E8", "CurveVecPush(VC80)", LogF);
        if (pPush) {
            unsigned char *pCall = (unsigned char *)pPush + 8;
            s_fnPush = (ZumaVecPushFn)(pCall + 5 + *(int32_t *)(pCall + 1));
        }

        void *pFreadCall = zhu_find_unique_pattern("8B 45 08 56 8B 75 0C 56 6A 01 50 E8 ?? ?? ?? ?? 83 C4 10 3B C6", "Buffer::ReadBytes->fread(VC80)", LogF);
        if (pFreadCall) {
            unsigned char *pCall = (unsigned char *)pFreadCall + 11;
            s_fnFread = (ZumaFreadFn)(pCall + 5 + *(int32_t *)(pCall + 1));
        }
    } else {
        pTypo = (unsigned char *)zhu_find_unique_pattern("83 3D ?? ?? ?? ?? 02 7D 65 33 FF", "CurveVersionTypo", LogF);
        if (!pTypo) return;

        void *pMatch2 = zhu_find_unique_pattern("8D 4D AC C7 45 FC FF FF FF FF E8 ?? ?? ?? ?? B0 01 E9", "CurveLoadEnd", LogF);
        if (!pMatch2) return;
        pLoadEnd = (unsigned char *)pMatch2 + 10;

        void *pMatch3 = zhu_find_unique_pattern("8D 8D 54 FF FF FF C6 45 FC 00 E8 ?? ?? ?? ?? 83 7D E4 10", "CurvePostCopy", LogF);
        if (!pMatch3) return;
        pPostCopy = (unsigned char *)pMatch3 + 10;

        void *pMatch4 = zhu_find_unique_pattern("D8 6D 0C D9 5D FC E8 ?? ?? ?? ?? 8B 45 F8 D9 40 04 8B 4D 08 D8 67 04 83 EC 08", "SetWayPointSnap", LogF);
        if (!pMatch4) return;
        pSetWp = (unsigned char *)pMatch4 + 11;
        s_snap_patch_len = 42;

        s_orig_loadend_target    = (void *)((char *)pLoadEnd + 5 + *(int32_t *)(pLoadEnd + 1));
        s_orig_destructor_target = (void *)((char *)pPostCopy + 5 + *(int32_t *)(pPostCopy + 1));
        s_orig_setpos            = (void *)((char *)(pSetWp + 37) + 5 + *(int32_t *)(pSetWp + 38));
        s_snap_ret               = (void *)((char *)pSetWp + 42);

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

        void *pFreadCall = zhu_find_unique_pattern("50 56 6A 01 52 E8 ?? ?? ?? ??", "Buffer::ReadBytes->fread", LogF);
        if (pFreadCall) {
            unsigned char *pCall = (unsigned char *)pFreadCall + 5;
            s_fnFread = (ZumaFreadFn)(pCall + 5 + *(int32_t *)(pCall + 1));
        }
    }

    const unsigned char fixed_typo[7] = { 0x8B, 0x45, 0xE8, 0x83, 0x78, 0x14, 0x02 };

    DWORD old = 0;
    if (pTypo && VirtualProtect(pTypo, sizeof(fixed_typo), PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_typo, pTypo, sizeof(fixed_typo));
        memcpy(pTypo, fixed_typo, sizeof(fixed_typo));
        VirtualProtect(pTypo, sizeof(fixed_typo), old, &old);
        s_pTypo = pTypo;
    }
    if (s_orig_loadend_target && VirtualProtect(pLoadEnd, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_loadend, pLoadEnd, 5);
        unsigned char call_bytes[5] = { 0xE8 };
        DWORD rel = (DWORD)(uintptr_t)fnLoadEndHook - ((DWORD)pLoadEnd + 5);
        memcpy(&call_bytes[1], &rel, 4);
        memcpy(pLoadEnd, call_bytes, 5);
        VirtualProtect(pLoadEnd, 5, old, &old);
        s_pLoadEnd = pLoadEnd;
    }
    if (s_orig_destructor_target && VirtualProtect(pPostCopy, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_postcopy, pPostCopy, 5);
        unsigned char call_bytes[5] = { 0xE8 };
        DWORD rel = (DWORD)(uintptr_t)fnPostCopyHook - ((DWORD)pPostCopy + 5);
        memcpy(&call_bytes[1], &rel, 4);
        memcpy(pPostCopy, call_bytes, 5);
        VirtualProtect(pPostCopy, 5, old, &old);
        s_pPostCopy = pPostCopy;
    }
    if (s_orig_setpos && s_snap_ret && VirtualProtect(pSetWp, (SIZE_T)s_snap_patch_len, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_orig_snap, pSetWp, (SIZE_T)s_snap_patch_len);
        unsigned char hook_bytes[64];
        memset(hook_bytes, 0x90, (SIZE_T)s_snap_patch_len);
        hook_bytes[0] = 0xE9;
        DWORD rel = (DWORD)Hook_TeleportSnap - ((DWORD)pSetWp + 5);
        memcpy(&hook_bytes[1], &rel, 4);
        memcpy(pSetWp, hook_bytes, (SIZE_T)s_snap_patch_len);
        VirtualProtect(pSetWp, (SIZE_T)s_snap_patch_len, old, &old);
        s_pSetWp = pSetWp;
    }

    void *pMatch5 = zhu_find_unique_pattern(
        vc80 ? "D9 46 0C E8 ?? ?? ?? ?? 03 46 50 8B 0D"
             : "D9 46 0C E8 ?? ?? ?? ?? 03 46 4C 99 F7 7F 0C",
        vc80 ? "BallDrawNormalRoll(VC80)" : "BallDrawNormalRoll", LogF);
    if (pMatch5) {
        unsigned char *pBallRoll = (unsigned char *)pMatch5;
        s_ball_roll_ret = (void *)(pBallRoll + 8);
        if (VirtualProtect(pBallRoll, 8, PAGE_EXECUTE_READWRITE, &old)) {
            memcpy(s_orig_ball_roll, pBallRoll, 8);
            unsigned char hook_roll[8];
            memset(hook_roll, 0x90, sizeof(hook_roll));
            hook_roll[0] = 0xE9;
            DWORD rel = (DWORD)Hook_BallDrawNormalRoll - ((DWORD)pBallRoll + 5);
            memcpy(&hook_roll[1], &rel, 4);
            memcpy(pBallRoll, hook_roll, sizeof(hook_roll));
            VirtualProtect(pBallRoll, 8, old, &old);
            s_pBallRoll = pBallRoll;
            LogF("[zumapathattr] Clump-aware physical rolling hook installed @ 0x%p", pBallRoll);
        }
    }

    s_hooks_installed = true;
    LogF("[zumapathattr] Core curve & teleport subsystem initialized.");
}

static void UninstallPathAttrHooks(void) {
    if (!s_hooks_installed) return;
    DWORD old = 0;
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
    if (s_pSetWp && VirtualProtect(s_pSetWp, (SIZE_T)s_snap_patch_len, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pSetWp, s_orig_snap, (SIZE_T)s_snap_patch_len);
        VirtualProtect(s_pSetWp, (SIZE_T)s_snap_patch_len, old, &old);
    }
    if (s_pBallRoll && VirtualProtect(s_pBallRoll, 8, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pBallRoll, s_orig_ball_roll, 8);
        VirtualProtect(s_pBallRoll, 8, old, &old);
    }
    zhu_uninstall_trampoline(&s_hk_wp_get_rot);
    zhu_uninstall_trampoline(&s_hk_wp_get_perp);
    zhu_uninstall_trampoline(&s_hk_wp_calc_avg_rot);
    zhu_uninstall_trampoline(&s_hk_wp_calc_perp);
    FreeAllCurveArcTables();
    s_hooks_installed = false;
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD reason, LPVOID lpvReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        InstallPathAttrHooks();
    } else if (reason == DLL_PROCESS_DETACH) {
        if (lpvReserved == NULL) UninstallPathAttrHooks();
    }
    return TRUE;
}
