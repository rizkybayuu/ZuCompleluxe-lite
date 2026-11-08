/* =========================================================================
 * zumateleport.dll - Optional Sidecar DLL for Zuma Deluxe (ZuCompleluxe v0.6.2+)
 *
 * Dedicated Curve Engine Driver & Portal Teleportation Subsystem:
 *   1. PopCap Curve Version 1 Typo Fix
 *      Restores PopCap's native float32 reader in memory by comparing
 *      this->mVersion [ebp-18h]+14h instead of the global version variable.
 *   2. Hybrid ZPV1 Trailer Parser Hook
 *      Reads optional 'ZPV1' unconstrained float32 waypoint trailer at EOF,
 *      marking departure portal waypoints with ZPV1_FLAG_TELEPORT (0x80).
 *   3. CurvePostCopy Hook
 *      Transfers explicit teleport flags from CurveData (offset 10) to
 *      WayPointMgr's 36-byte WayPoint struct (offset 34 / 0x22).
 *   4. Explicit Teleport Snap Hook
 *      Snaps ball position across portal jump points instantly in 1 frame,
 *      guided purely by explicit flag (cmp byte ptr [edi+34], 0) without
 *      any magic distance thresholds, preserving ultra-smooth loose motion.
 *
 * NOTE: Resolves all hook sites and call targets via semantic unique attributes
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
}

/* Status export */
__declspec(dllexport) BOOL __cdecl ZTP_IsActive(void) {
    return TRUE;
}

#define ZTP_MAGIC_PAD 0x5A50u

/* Dynamic targets resolved 100% via unique attribute pattern scanning (no hardcoded addresses) */
static void *s_orig_loadend_target    = NULL;
static void *s_orig_destructor_target = NULL;
static void *s_orig_setpos            = NULL;
static void *s_snap_ret               = NULL;

typedef size_t (__cdecl *ZumaFreadFn)(void *dst, size_t elem_size, size_t count, void *zuma_file);
typedef void (THISCALL *ZumaVecPushFn)(void *vec, const void *proto);
static ZumaVecPushFn s_fnPush         = NULL;
static ZumaFreadFn s_fnFread          = NULL;

/* Hook location pointers and backup bytes for safe unhooking */
static unsigned char *s_pTypo         = NULL;
static unsigned char *s_pLoadEnd      = NULL;
static unsigned char *s_pPostCopy     = NULL;
static unsigned char *s_pSetWp        = NULL;

static unsigned char s_orig_typo[7];
static unsigned char s_orig_snap[42];
static unsigned char s_orig_loadend[5];
static unsigned char s_orig_postcopy[5];
static bool s_hooks_installed         = false;

/* Constant for 50% threshold in teleport snap */
static const float kHalf = 0.5f;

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

/* -------------------------------------------------------------------------
 * Hook 4: WayPointMgr::SetWayPoint Teleport Snap Hook
 * edi = current WayPoint* (p0, 36 bytes)
 * [ebp - 8] = next WayPoint* (p1, 36 bytes)
 * [ebp - 4] = frac (float)
 * [ebp + 8] = ball (Ball*)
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
            *(uint16_t *)(end_ptr - 2) = magic; /* store explicit teleport magic in 12-byte waypoint */
        }
    }

    if (alloc_buf) free(alloc_buf);
    LogF("[zumateleport] Applied ZPV1 float32 waypoint trailer (%u points)", (unsigned)pt_count);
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
 * Transfers teleport flag from CurveData (12 bytes) to WayPointMgr (36 bytes)
 * and pre-computes portal-safe perpendiculars & smoothed rotations around
 * every teleport jump so Zuma's +-10 waypoint rotation window never crosses
 * a portal chord and exit portal waypoints never have uninitialized 0.0 rad.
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
        /* Standard forward local tangent: wp[k] -> wp[k + 1] */
        vx = wp[k + 1u].y - wp[k].y;
        vy = wp[k].x - wp[k + 1u].x;
    } else if (k > 0u && !wp[k - 1u].is_teleport) {
        /* Portal entrance (or final point): use incoming local tangent wp[k - 1] -> wp[k] */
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

    /* Clamp +-10 smoothing window so it never crosses any teleport portal boundary */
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
            wp[i].is_teleport = 1; /* offset 0x22 (pad[0]) */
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
        "pushl %%ecx\n\t"               /* save ecx = pCurveData */
        "pushl %%ebx\n\t"               /* arg2 = pCurve (this) */
        "pushl %%ecx\n\t"               /* arg1 = pCurveData */
        "movl %[fn], %%eax\n\t"
        "call *%%eax\n\t"
        "addl $8, %%esp\n\t"
        "popl %%ecx\n\t"                /* restore ecx = pCurveData */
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
static void InstallTeleportHooks(void) {
    char *base = (char *)GetModuleHandleA(NULL);
    if (!base) return;

    /* Semantic Unique Attribute Scanning (AOB matching - strictly zero hardcoded addresses) */
    unsigned char *pTypo = (unsigned char *)FindPattern("83 3D ?? ?? ?? ?? 02 7D 65 33 FF");
    if (!pTypo) {
        LogF("[zumateleport] Signature pTypo not found. Skipping hook installation.");
        return;
    }

    void *pMatch2 = FindPattern("8D 4D AC C7 45 FC FF FF FF FF E8 ?? ?? ?? ?? B0 01 E9");
    if (!pMatch2) {
        LogF("[zumateleport] Signature pLoadEnd not found. Skipping hook installation.");
        return;
    }
    unsigned char *pLoadEnd = (unsigned char *)pMatch2 + 10;

    void *pMatch3 = FindPattern("8D 8D 54 FF FF FF C6 45 FC 00 E8 ?? ?? ?? ?? 83 7D E4 10");
    if (!pMatch3) {
        LogF("[zumateleport] Signature pPostCopy not found. Skipping hook installation.");
        return;
    }
    unsigned char *pPostCopy = (unsigned char *)pMatch3 + 10;

    void *pMatch4 = FindPattern("D8 6D 0C D9 5D FC E8 ?? ?? ?? ?? 8B 45 F8 D9 40 04 8B 4D 08 D8 67 04 83 EC 08");
    if (!pMatch4) {
        LogF("[zumateleport] Signature pSetWp not found. Skipping hook installation.");
        return;
    }
    unsigned char *pSetWp = (unsigned char *)pMatch4 + 11;

    const unsigned char vanilla_typo[2] = { 0x83, 0x3D };
    const unsigned char fixed_typo[7]   = { 0x8B, 0x45, 0xE8, 0x83, 0x78, 0x14, 0x02 };
    const unsigned char vanilla_end[1]  = { 0xE8 };
    const unsigned char vanilla_post[1] = { 0xE8 };
    const unsigned char vanilla_wp[6]   = { 0x8B, 0x45, 0xF8, 0xD9, 0x40, 0x04 };

    if (memcmp(pTypo, vanilla_typo, sizeof(vanilla_typo)) != 0 ||
        memcmp(pLoadEnd, vanilla_end, sizeof(vanilla_end)) != 0 ||
        memcmp(pPostCopy, vanilla_post, sizeof(vanilla_post)) != 0 ||
        memcmp(pSetWp, vanilla_wp, sizeof(vanilla_wp)) != 0) {
        LogF("[zumateleport] Target binary signatures do not match vanilla Zuma.exe opcodes. Skipping hook installation.");
        return;
    }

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

    if (!s_orig_loadend_target || !s_orig_destructor_target || !s_orig_setpos ||
        !s_snap_ret || !s_fnPush || !s_fnFread) {
        LogF("[zumateleport] Failed to dynamically resolve all required targets via semantic attributes. Skipping hook installation.");
        return;
    }

    /* Backup original bytes for safe unhooking */
    memcpy(s_orig_typo, pTypo, 7);
    memcpy(s_orig_loadend, pLoadEnd, 5);
    memcpy(s_orig_postcopy, pPostCopy, 5);
    memcpy(s_orig_snap, pSetWp, 42);

    DWORD old;
    /* 1. PopCap Curve Version 1 Typo Fix */
    if (VirtualProtect(pTypo, sizeof(fixed_typo), PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(pTypo, fixed_typo, sizeof(fixed_typo));
        VirtualProtect(pTypo, sizeof(fixed_typo), old, &old);
        LogF("[zumateleport] Patched PopCap Curve Version 1 typo at %p (AOB matched)", pTypo);
    }

    /* 2. CurveData::Load Hybrid ZPV1 Trailer Hook */
    if (VirtualProtect(pLoadEnd, 5, PAGE_EXECUTE_READWRITE, &old)) {
        unsigned char call_bytes[5];
        call_bytes[0] = 0xE8; /* CALL rel32 */
        DWORD rel = (DWORD)Hook_CurveLoadEnd - ((DWORD)pLoadEnd + 5);
        memcpy(&call_bytes[1], &rel, 4);
        memcpy(pLoadEnd, call_bytes, 5);
        VirtualProtect(pLoadEnd, 5, old, &old);
        LogF("[zumateleport] Installed Hybrid ZPV1 Curve Hook at %p -> %p (target=%p)", pLoadEnd, Hook_CurveLoadEnd, s_orig_loadend_target);
    }

    /* 3. Curve::Load Post-Copy Flag Hook */
    if (VirtualProtect(pPostCopy, 5, PAGE_EXECUTE_READWRITE, &old)) {
        unsigned char call_bytes[5];
        call_bytes[0] = 0xE8; /* CALL rel32 */
        DWORD rel = (DWORD)Hook_CurvePostCopy - ((DWORD)pPostCopy + 5);
        memcpy(&call_bytes[1], &rel, 4);
        memcpy(pPostCopy, call_bytes, 5);
        VirtualProtect(pPostCopy, 5, old, &old);
        LogF("[zumateleport] Installed CurvePostCopy Hook at %p -> %p (target=%p)", pPostCopy, Hook_CurvePostCopy, s_orig_destructor_target);
    }

    /* 4. WayPointMgr::SetWayPoint Teleport Snap Hook */
    if (VirtualProtect(pSetWp, 42, PAGE_EXECUTE_READWRITE, &old)) {
        unsigned char hook_bytes[42];
        memset(hook_bytes, 0x90, sizeof(hook_bytes));
        hook_bytes[0] = 0xE9; /* JMP rel32 */
        DWORD rel = (DWORD)Hook_TeleportSnap - ((DWORD)pSetWp + 5);
        memcpy(&hook_bytes[1], &rel, 4);
        memcpy(pSetWp, hook_bytes, sizeof(hook_bytes));
        VirtualProtect(pSetWp, 42, old, &old);
        LogF("[zumateleport] Installed Explicit Teleport Snap Hook at %p -> %p (setpos=%p, ret=%p)", pSetWp, Hook_TeleportSnap, s_orig_setpos, s_snap_ret);
    }

    s_pTypo = pTypo;
    s_pLoadEnd = pLoadEnd;
    s_pPostCopy = pPostCopy;
    s_pSetWp = pSetWp;
    s_hooks_installed = true;
    LogF("[zumateleport] Core curve subsystem successfully initialized.");
}

static void UninstallTeleportHooks(void) {
    if (!s_hooks_installed) return;

    DWORD old;
    if (s_pTypo && VirtualProtect(s_pTypo, 7, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(s_pTypo, s_orig_typo, 7);
        VirtualProtect(s_pTypo, 7, old, &old);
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

    s_hooks_installed = false;
    LogF("[zumateleport] Core curve subsystem uninstalled cleanly.");
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD reason, LPVOID lpvReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        InstallTeleportHooks();
    } else if (reason == DLL_PROCESS_DETACH) {
        if (lpvReserved == NULL) {
            UninstallTeleportHooks();
        }
    }
    return TRUE;
}
