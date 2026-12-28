/*
 * zumacolorramp.c - Dynamic Model A Color Ramp-Up & RAM Balancing Engine
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite (Cross-edition VC70 + VC80)
 *
 * Responsibilities:
 *   1. Smooth per-level dynamic color ramp-up tied to live Zuma Bar progress (0..100%),
 *      starting gently and reaching each stage's full color count by ~60..75% progress.
 *   2. Dynamic live scaling of CurveDesc.repeat (+0x30) and CurveDesc.single (+0x34)
 *      according to the active live ball color count (pairs/triples without walls).
 *   3. Gentle runtime CurveDesc compensation (speed, start, slowfactor, powerfreq)
 *      applied strictly in RAM at level setup for >= 8-color levels so both
 *      full-game and patch-only (vanilla levels.xml) play cleanly without modifying files.
 *   4. Inline trampoline on CurveMgr::AddPendingBalls (VC70 0x411350 / VC80 0x4DD5B0)
 *      plus optional delegation from zumaextracolor.dll!ZEC_ApplyColors.
 */
#define ZCR_BUILD
#ifndef ZCR_UNIT_TEST
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "zumacolorramp.h"
#ifndef ZCR_UNIT_TEST
#  include "zuma_abi.h"
#  include "zuma_conf_path.h"
#  include "zuma_hook_util.h"
#endif

/* LevelDesc & CurveDesc layout constants (identical across VC70 and VC80) */
#define ZCR_LEVEL_STAGE_OFF      0xA4u
#define ZCR_LEVEL_SUB_OFF        0xA8u
#define ZCR_LEVEL_CURVES_OFF     0xACu
#define ZCR_CURVEDESC_STRIDE     0x7Cu
#define ZCR_VANILLA_CURVES_MAX   3

#define ZCR_CD_SPEED_OFF         0x20u
#define ZCR_CD_START_OFF         0x24u
#define ZCR_CD_REPEAT_OFF        0x30u
#define ZCR_CD_SINGLE_OFF        0x34u
#define ZCR_CD_COLORS_OFF        0x38u
#define ZCR_CD_SLOWFACTOR_OFF    0x3Cu
#define ZCR_CD_SCORE_OFF         0x50u
#define ZCR_CD_BOMBFREQ_OFF      0x64u /* +0x64 bomb, +0x68 slow, +0x6C acc, +0x70 back */

/* CurveMgr offsets (identical across VC70 and VC80) */
#define ZCR_CM_BOARD_OFF         0x08u
#define ZCR_CM_LEVEL_OFF         0x10u
#define ZCR_CM_CDESC_OFF         0x14u

/* Board offsets (+ zuma_abi_widget_bias()) */
#define ZCR_BRD_NUMCURVES_OFF    0x8Cu
#define ZCR_BRD_SCORE_OFF        0xB8u
#define ZCR_BRD_GAMESTATE_OFF    0xC8u
#define ZCR_BRD_SCORETGT_OFF     0x134u
#define ZCR_BRD_SCOREBEGIN_OFF   0x138u
#define ZCR_BRD_TARGETBAR_OFF    0x144u
#define ZCR_BRD_ISPRACTICE_OFF   0x17Cu

#define ZCR_MAX_SLOTS            8
#define ZCR_MAX_COLORS           12
#define ZCR_VANILLA_MAX_COLORS   6

typedef struct ZcrRampStop {
    int pct;
    int colors;
} ZcrRampStop;

typedef struct ZcrRampSpec {
    int          valid;
    int          is_off;
    int          count;
    int          cap;
    ZcrRampStop *stops;
} ZcrRampSpec;

typedef struct ZcrXmlSettings {
    char       *id;
    float       speed;
    int         start;
    int         score;
    int         colors;
    int         has_speed;
    int         has_start;
    int         has_score;
    int         has_colors;
    int         rampbalance;
    ZcrRampSpec ramp;
} ZcrXmlSettings;

typedef struct ZcrXmlGfx {
    char *id;
    int   num_curves;
} ZcrXmlGfx;

typedef struct ZcrXmlStage {
    char **maps;
    char **diffs;
    int    map_count;
    int    diff_count;
} ZcrXmlStage;

typedef struct ZcrXmlLevel {
    char *id;
    char *graphics;
    char *progression;
} ZcrXmlLevel;

typedef struct ZcrXmlProg {
    char  *id;
    char **settings_ids;
    int    count;
} ZcrXmlProg;

typedef struct ZcrXmlDb {
    int             loaded;
    ZcrXmlSettings *settings;
    int             settings_count;
    int             settings_cap;
    ZcrXmlGfx      *gfx;
    int             gfx_count;
    int             gfx_cap;
    ZcrXmlStage    *stages;
    int             stage_count;
    int             stage_cap;
    ZcrXmlLevel    *levels;
    int             level_count;
    int             level_cap;
    ZcrXmlProg     *progs;
    int             prog_count;
    int             prog_cap;
} ZcrXmlDb;

typedef struct ZcrLevelSnapshot {
    uint8_t    *level;
    int         in_use;
    int         count;
    int         total_curves;
    int         stage;
    int         sub;
    int         stage_len;
    int         is_gauntlet;
    int         xml_colors;
    int         start_colors;
    int         peak_colors;
    int         peak_pct;
    int         last_applied_colors;
    int         is_dev_level;
    int         balance_enabled;
    int         is_layer1;
    ZcrRampSpec ramp;
    int         orig_repeat[ZCR_VANILLA_CURVES_MAX];
    int         orig_single[ZCR_VANILLA_CURVES_MAX];
    float       orig_speed[ZCR_VANILLA_CURVES_MAX];
    int         orig_start[ZCR_VANILLA_CURVES_MAX];
    float       orig_slowfactor[ZCR_VANILLA_CURVES_MAX];
    int         orig_score[ZCR_VANILLA_CURVES_MAX];
    int         orig_powerfreq[ZCR_VANILLA_CURVES_MAX][4];
} ZcrLevelSnapshot;

static int zcr_clamp_int(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static char zcr_tolower_ascii(char c)
{
    if (c >= 'A' && c <= 'Z') return (char)(c + ('a' - 'A'));
    return c;
}

static int zcr_strieq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        if (zcr_tolower_ascii(*a) != zcr_tolower_ascii(*b)) return 0;
        ++a;
        ++b;
    }
    return (*a == '\0' && *b == '\0');
}

static int zcr_is_space(char c)
{
    return (c == ' ' || c == '\t' || c == '\r' || c == '\n');
}

static char *zcr_strdup_n(const char *s, size_t n)
{
    char *p = (char *)malloc(n + 1u);
    if (!p) return NULL;
    if (n > 0) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static char *zcr_strdup(const char *s)
{
    return s ? zcr_strdup_n(s, strlen(s)) : NULL;
}

static void zcr_ramp_free(ZcrRampSpec *r)
{
    if (!r) return;
    free(r->stops);
    r->stops = NULL;
    r->cap = 0;
    r->count = 0;
    r->valid = 0;
    r->is_off = 0;
}

static int zcr_ramp_push_stop(ZcrRampSpec *r, int pct, int colors)
{
    if (!r) return 0;
    if (r->count >= r->cap) {
        int ncap = (r->cap <= 0) ? 8 : (r->cap * 2);
        ZcrRampStop *nptr = (ZcrRampStop *)realloc(r->stops, (size_t)ncap * sizeof(ZcrRampStop));
        if (!nptr) return 0;
        r->stops = nptr;
        r->cap = ncap;
    }
    r->stops[r->count].pct = pct;
    r->stops[r->count].colors = colors;
    r->count++;
    return 1;
}

static void zcr_ramp_finalize(ZcrRampSpec *r)
{
    int i, j;
    if (!r || r->count <= 0) return;
    /* Insertion sort ascending by pct, preserving later-written order for equal pct */
    for (i = 1; i < r->count; ++i) {
        ZcrRampStop key = r->stops[i];
        j = i - 1;
        while (j >= 0 && r->stops[j].pct > key.pct) {
            r->stops[j + 1] = r->stops[j];
            j--;
        }
        r->stops[j + 1] = key;
    }
    /* Collapse duplicate pct entries (later entry wins) */
    int out = 0;
    for (i = 0; i < r->count; ++i) {
        if (out > 0 && r->stops[out - 1].pct == r->stops[i].pct) {
            r->stops[out - 1].colors = r->stops[i].colors;
        } else {
            r->stops[out++] = r->stops[i];
        }
    }
    r->count = out;
}

static int zcr_ramp_clone_clamped(const ZcrRampSpec *src, int max_colors, ZcrRampSpec *dst)
{
    int limit = zcr_clamp_int(max_colors, 1, ZCR_MAX_COLORS);
    zcr_ramp_free(dst);
    if (!src || !src->valid) return 0;
    dst->valid = 1;
    dst->is_off = src->is_off;
    for (int i = 0; i < src->count; ++i) {
        int c = zcr_clamp_int(src->stops[i].colors, 1, limit);
        if (!zcr_ramp_push_stop(dst, src->stops[i].pct, c)) {
            zcr_ramp_free(dst);
            return 0;
        }
    }
    return 1;
}

static void zcr_ramp_summary(const ZcrRampSpec *r, int *out_start, int *out_peak, int *out_peak_pct)
{
    int start_c = 4;
    int peak_c = 4;
    int peak_pct = 0;
    if (r && r->valid && r->count > 0) {
        start_c = r->stops[0].colors;
        peak_c = start_c;
        peak_pct = r->stops[0].pct;
        for (int i = 1; i < r->count; ++i) {
            if (r->stops[i].colors > peak_c) {
                peak_c = r->stops[i].colors;
                peak_pct = r->stops[i].pct;
            }
        }
        if (peak_c == start_c) peak_pct = 0;
    }
    if (out_start)    *out_start = start_c;
    if (out_peak)     *out_peak = peak_c;
    if (out_peak_pct) *out_peak_pct = peak_pct;
}

static int zcr_parse_int_strict(const char *s, int *out_val, const char **out_end)
{
    if (!s) return 0;
    while (zcr_is_space(*s)) ++s;
    char *endp = NULL;
    long v = strtol(s, &endp, 10);
    if (endp == s) return 0;
    while (zcr_is_space(*endp)) ++endp;
    if (out_val) *out_val = (int)v;
    if (out_end) *out_end = endp;
    return 1;
}

/* Layer 1 parser: parses "4@0,5@35,6@70", "6..10@68", "off"/"flat", single "4".
 * Returns 1 if valid (stops parsed or is_off=1), 0 if empty/invalid. */
int zcr_parse_ramp_string(const char *str, int max_colors, ZcrRampSpec *out)
{
    int limit = zcr_clamp_int(max_colors, 1, ZCR_MAX_COLORS);
    zcr_ramp_free(out);
    if (!str) return 0;

    const char *p = str;
    while (zcr_is_space(*p)) ++p;
    if (!*p) return 0;

    size_t len = strlen(p);
    while (len > 0 && zcr_is_space(p[len - 1])) len--;
    char *trimmed = zcr_strdup_n(p, len);
    if (!trimmed) return 0;

    if (zcr_strieq(trimmed, "off") || zcr_strieq(trimmed, "flat") ||
        zcr_strieq(trimmed, "none") || zcr_strieq(trimmed, "disabled")) {
        free(trimmed);
        out->valid = 1;
        out->is_off = 1;
        return 1;
    }

    char *cur = trimmed;
    int parse_ok = 1;
    while (*cur) {
        while (zcr_is_space(*cur) || *cur == ',' || *cur == ';') ++cur;
        if (!*cur) break;

        char *sep = cur;
        while (*sep && *sep != ',' && *sep != ';') ++sep;
        char saved = *sep;
        *sep = '\0';

        char *tok = cur;
        size_t tlen = strlen(tok);
        while (tlen > 0 && zcr_is_space(tok[tlen - 1])) tok[--tlen] = '\0';

        char *dots = strstr(tok, "..");
        if (dots) {
            *dots = '\0';
            int a = 0, b = 0, p_end = 70;
            const char *endp = NULL;
            if (!zcr_parse_int_strict(tok, &a, &endp) || *endp != '\0') {
                parse_ok = 0;
                break;
            }
            const char *rhs = dots + 2;
            char *at = strchr((char *)rhs, '@');
            if (at) {
                *at = '\0';
                if (!zcr_parse_int_strict(rhs, &b, &endp) || *endp != '\0') {
                    parse_ok = 0;
                    break;
                }
                if (!zcr_parse_int_strict(at + 1, &p_end, &endp) || *endp != '\0') {
                    parse_ok = 0;
                    break;
                }
            } else {
                if (!zcr_parse_int_strict(rhs, &b, &endp) || *endp != '\0') {
                    parse_ok = 0;
                    break;
                }
                p_end = (a == b) ? 0 : 70;
            }
            p_end = zcr_clamp_int(p_end, 0, 100);
            int start_p = (out->count > 0) ? out->stops[out->count - 1].pct : 0;
            if (a == b || p_end <= start_p) {
                if (!zcr_ramp_push_stop(out, start_p, zcr_clamp_int(b, 1, limit))) {
                    parse_ok = 0;
                    break;
                }
            } else {
                int dir = (b > a) ? 1 : -1;
                int steps = (b > a) ? (b - a) : (a - b);
                int span = p_end - start_p;
                for (int i = 0; i <= steps; ++i) {
                    int pct_i = (i == 0) ? start_p : (start_p + (i * span + steps - 1) / steps);
                    int col_i = zcr_clamp_int(a + dir * i, 1, limit);
                    if (!zcr_ramp_push_stop(out, pct_i, col_i)) {
                        parse_ok = 0;
                        break;
                    }
                }
                if (!parse_ok) break;
            }
        } else {
            char *at = strchr(tok, '@');
            int c = 0, pct = 0;
            const char *endp = NULL;
            if (at) {
                *at = '\0';
                if (!zcr_parse_int_strict(tok, &c, &endp) || *endp != '\0' ||
                    !zcr_parse_int_strict(at + 1, &pct, &endp) || *endp != '\0') {
                    parse_ok = 0;
                    break;
                }
            } else {
                if (!zcr_parse_int_strict(tok, &c, &endp) || *endp != '\0') {
                    parse_ok = 0;
                    break;
                }
                pct = 0;
            }
            if (!zcr_ramp_push_stop(out, zcr_clamp_int(pct, 0, 100), zcr_clamp_int(c, 1, limit))) {
                parse_ok = 0;
                break;
            }
        }

        if (!saved) break;
        cur = sep + 1;
    }

    free(trimmed);
    if (!parse_ok || out->count <= 0) {
        zcr_ramp_free(out);
        return 0;
    }
    zcr_ramp_finalize(out);
    out->valid = 1;
    out->is_off = 0;
    return 1;
}

int zcr_eval_ramp(const ZcrRampSpec *ramp, int pct)
{
    if (!ramp || !ramp->valid || ramp->count <= 0) return 0;
    int p = zcr_clamp_int(pct, 0, 100);
    int ans = ramp->stops[0].colors;
    for (int i = 0; i < ramp->count; ++i) {
        if (p >= ramp->stops[i].pct) {
            ans = ramp->stops[i].colors;
        } else {
            break;
        }
    }
    return ans;
}

int zcr_eval_colors(int start_c, int peak_c, int peak_pct, int pct)
{
    if (peak_c <= start_c || peak_pct <= 0 || pct <= 0) return start_c;
    if (pct >= peak_pct) return peak_c;
    int steps = peak_c - start_c;
    int inc = (pct * steps) / peak_pct;
    return zcr_clamp_int(start_c + inc, start_c, peak_c);
}

static void zcr_build_linear_ramp(int start_c, int peak_c, int peak_pct, int max_colors, ZcrRampSpec *out)
{
    int limit = zcr_clamp_int(max_colors, 1, ZCR_MAX_COLORS);
    zcr_ramp_free(out);
    out->valid = 1;
    out->is_off = 0;
    start_c = zcr_clamp_int(start_c, 1, limit);
    peak_c = zcr_clamp_int(peak_c, start_c, limit);
    if (peak_c <= start_c || peak_pct <= 0) {
        zcr_ramp_push_stop(out, 0, peak_c);
        return;
    }
    int steps = peak_c - start_c;
    for (int i = 0; i <= steps; ++i) {
        int pct_i = (i == 0) ? 0 : (i * peak_pct + steps - 1) / steps;
        zcr_ramp_push_stop(out, zcr_clamp_int(pct_i, 0, 100), start_c + i);
    }
}

/* Layer 2 unbounded auto-ramp engine: supports arbitrary stage (0..N), sub (0..N),
 * stage_len (1..N), Gauntlet tiers, and arbitrary curve count (1P..10P+). */
void zcr_compute_default_profile(int stage, int sub, int stage_len, int is_gauntlet,
                                 int xml_colors, int total_curves, int max_colors,
                                 int *out_start, int *out_peak, int *out_peak_pct)
{
    int start_c = 4;
    int peak_c  = 4;
    int peak_pct = 0;
    int tc = (total_curves < 1) ? 1 : total_curves;
    int is_multi = (tc >= 2);
    int limit = zcr_clamp_int(max_colors, 1, ZCR_MAX_COLORS);

    if (xml_colors > 0) {
        peak_c = zcr_clamp_int(xml_colors, 1, limit);
        if (peak_c <= 4) {
            start_c = peak_c;
            peak_pct = 0;
        } else if (peak_c == 5) {
            start_c = 4;
            peak_pct = 35;
        } else if (peak_c == 6) {
            start_c = 5;
            peak_pct = 40;
        } else {
            start_c = peak_c - 3;
            if (start_c < 5) start_c = 5;
            peak_pct = is_multi ? 75 : 70;
        }
    } else if (is_gauntlet) {
        int tier = (stage < 0) ? 0 : stage;
        int s = (sub < 0) ? 0 : sub;
        (void)stage_len;
        int curve_relief = (tc >= 5) ? 2 : ((tc >= 3) ? 1 : 0);
        int curve_pct = is_multi ? zcr_clamp_int(3 + tc, 4, 10) : 0;

        if (tier == 0) {
            start_c = 4; peak_c = 4; peak_pct = 0;
        } else if (tier == 1) {
            peak_c = 6;
            if (s <= 2) { start_c = 4; peak_pct = 65; }
            else        { start_c = 5 - (curve_relief > 0 ? 1 : 0); peak_pct = 50; }
        } else if (tier == 2) {
            peak_c = 8;
            if (s <= 2) { start_c = 6; peak_pct = 68; }
            else        { start_c = 6; peak_pct = 55; }
            if (curve_relief > 0) start_c--;
            if (start_c < 5) start_c = 5;
        } else {
            /* Sun God (tier == 3) and any custom tier >= 4 scale unboundedly */
            if (tier == 3 && s <= 2) {
                peak_c = 10; start_c = 7; peak_pct = 68;
            } else if (tier == 3 && s <= 6) {
                peak_c = 10; start_c = 8; peak_pct = 60;
            } else if (tier == 3 && s <= 9) {
                peak_c = 12; start_c = 8; peak_pct = 68;
            } else if (tier == 3 && s <= 13) {
                peak_c = 12; start_c = 9; peak_pct = 60;
            } else {
                peak_c = 12; start_c = 10; peak_pct = 50;
            }
            if (curve_relief > 0) {
                start_c -= curve_relief;
                if (start_c < 6) start_c = 6;
            }
        }
        if (peak_pct > 0) {
            peak_pct = zcr_clamp_int(peak_pct + curve_pct, 30, 80);
        }
    } else {
        int st = (stage < 0) ? 0 : stage;
        int s  = (sub < 0) ? 0 : sub;
        int def_len = (st < 3) ? 5 : ((st < 6) ? 6 : ((st < 12) ? 7 : 8));
        int eff_len = (stage_len > 0) ? stage_len : def_len;
        if (s + 1 > eff_len) eff_len = s + 1;
        int sub_pct = (eff_len <= 1) ? 0 : zcr_clamp_int((s * 100) / (eff_len - 1), 0, 100);
        int multi_slot = is_multi;

        if (st <= 2) {
            start_c = 4; peak_c = 4; peak_pct = 0;
        } else if (st == 3) {
            peak_c = 6;
            if (multi_slot)          { start_c = 4; peak_pct = 75; }
            else if (sub_pct >= 80)  { start_c = 5; peak_pct = 50; }
            else if (sub_pct >= 35)  { start_c = 4; peak_pct = 65; }
            else                     { start_c = 4; peak_pct = 70; }
        } else if (st == 4) {
            peak_c = 6; start_c = 5;
            if (multi_slot)          peak_pct = 55;
            else if (sub_pct >= 80)  peak_pct = 35;
            else if (sub_pct >= 35)  peak_pct = 45;
            else                     peak_pct = 50;
        } else if (st == 5) {
            peak_c = 6;
            if (multi_slot)          { start_c = 5; peak_pct = 45; }
            else if (sub_pct >= 80)  { start_c = 6; peak_pct = 0;  }
            else                     { start_c = 5; peak_pct = 30; }
        } else if (st == 6) {
            peak_c = 8;
            if (multi_slot)          { start_c = 5; peak_pct = 75; }
            else if (sub_pct >= 75)  { start_c = 6; peak_pct = 65; }
            else if (sub_pct >= 30)  { start_c = 5; peak_pct = 70; }
            else                     { start_c = 5; peak_pct = 75; }
        } else if (st == 7) {
            peak_c = 8;
            if (multi_slot)          { start_c = 5; peak_pct = 75; }
            else if (sub_pct >= 75)  { start_c = 6; peak_pct = 60; }
            else if (sub_pct >= 30)  { start_c = 6; peak_pct = 65; }
            else                     { start_c = 6; peak_pct = 70; }
        } else if (st == 8) {
            peak_c = 8;
            if (multi_slot)          { start_c = 6; peak_pct = 65; }
            else if (sub_pct >= 75)  { start_c = 7; peak_pct = 45; }
            else if (sub_pct >= 30)  { start_c = 7; peak_pct = 50; }
            else                     { start_c = 6; peak_pct = 60; }
        } else if (st == 9) {
            peak_c = 10;
            if (multi_slot)          { start_c = 6; peak_pct = 72; }
            else if (sub_pct >= 75)  { start_c = 7; peak_pct = 63; }
            else if (sub_pct >= 30)  { start_c = 7; peak_pct = 66; }
            else                     { start_c = 6; peak_pct = 68; }
        } else if (st == 10) {
            peak_c = 10;
            if (multi_slot)          { start_c = 6; peak_pct = 72; }
            else if (sub_pct >= 75)  { start_c = 8; peak_pct = 60; }
            else if (sub_pct >= 30)  { start_c = 7; peak_pct = 60; }
            else                     { start_c = 7; peak_pct = 65; }
        } else if (st == 11) {
            peak_c = 10;
            if (multi_slot)          { start_c = 7; peak_pct = 68; }
            else if (sub_pct >= 75)  { start_c = 8; peak_pct = 50; }
            else if (sub_pct >= 30)  { start_c = 8; peak_pct = 55; }
            else                     { start_c = 7; peak_pct = 60; }
        } else if (st == 12) {
            /* Stage 13 Cosmic (13-1..13-N, 1P..8P+) */
            peak_c = 12;
            if (tc >= 5) {
                start_c = 6;
                peak_pct = zcr_clamp_int(73 + tc, 75, 80);
            } else {
                start_c = 7;
                peak_pct = 75;
            }
        } else {
            /* Stage 14+ (unbounded custom stages 14..100+ and unlimited curves) */
            int extra = st - 12;
            int curve_drop = (tc >= 6) ? 2 : ((tc >= 3) ? 1 : 0);
            int curve_pct  = (tc <= 1) ? 0 : zcr_clamp_int(3 + tc, 4, 10);
            int base_start = 7 + 1 + (extra - 1) / 2 + (sub_pct >= 60 ? 1 : 0);
            if (base_start > 10) base_start = 10;
            start_c = base_start - curve_drop;
            if (start_c < 6) start_c = 6;
            peak_c = 12;
            peak_pct = zcr_clamp_int(72 - extra * 2 - (sub_pct / 10) + curve_pct, 45, 80);
        }
    }

    if (peak_c > limit) peak_c = limit;
    if (peak_c < 1) peak_c = 1;
    if (start_c > peak_c) start_c = peak_c;
    if (start_c < 1) start_c = 1;
    if (start_c == peak_c) peak_pct = 0;

    if (out_start)    *out_start = start_c;
    if (out_peak)     *out_peak = peak_c;
    if (out_peak_pct) *out_peak_pct = peak_pct;
}

int zcr_auto_repeat(int active_colors, int orig_repeat, int total_curves)
{
    static const int k_base[7] = {
        /* 6 */ 0, /* 7 */ 45, /* 8 */ 50, /* 9 */ 54,
        /* 10 */ 58, /* 11 */ 61, /* 12 */ 64
    };
    static const int k_curve_bonus[7] = { 0, 0, 3, 5, 7, 9, 10 };
    if (active_colors <= 6) return orig_repeat;
    int idx = zcr_clamp_int(active_colors - 6, 1, 6);
    int cidx = zcr_clamp_int(total_curves, 1, 6);
    int target = k_base[idx] + k_curve_bonus[cidx];
    return (orig_repeat > target) ? orig_repeat : target;
}

int zcr_auto_single(int active_colors, int orig_single, int total_curves)
{
    static const int k_cap[7] = {
        /* 6 */ 10, /* 7 */ 7, /* 8 */ 6, /* 9 */ 5,
        /* 10 */ 5, /* 11 */ 4, /* 12 */ 4
    };
    if (active_colors <= 6) return orig_single;
    int idx = zcr_clamp_int(active_colors - 6, 1, 6);
    int cap = k_cap[idx];
    if (total_curves >= 6) cap -= 2;
    else if (total_curves >= 3) cap -= 1;
    if (cap < 3) cap = 3;
    if (orig_single > 0 && orig_single < cap) return orig_single;
    return cap;
}

/* ---- Dynamic (realloc-based, zero fixed bounds) levels.xml parser ---- */

static void zcr_free_str_array(char **arr, int n)
{
    if (!arr) return;
    for (int i = 0; i < n; ++i) free(arr[i]);
    free(arr);
}

void zcr_free_xml_db(ZcrXmlDb *db)
{
    if (!db) return;
    for (int i = 0; i < db->settings_count; ++i) {
        free(db->settings[i].id);
        zcr_ramp_free(&db->settings[i].ramp);
    }
    free(db->settings);
    for (int i = 0; i < db->gfx_count; ++i) {
        free(db->gfx[i].id);
    }
    free(db->gfx);
    for (int i = 0; i < db->stage_count; ++i) {
        zcr_free_str_array(db->stages[i].maps, db->stages[i].map_count);
        zcr_free_str_array(db->stages[i].diffs, db->stages[i].diff_count);
    }
    free(db->stages);
    for (int i = 0; i < db->level_count; ++i) {
        free(db->levels[i].id);
        free(db->levels[i].graphics);
        free(db->levels[i].progression);
    }
    free(db->levels);
    for (int i = 0; i < db->prog_count; ++i) {
        free(db->progs[i].id);
        zcr_free_str_array(db->progs[i].settings_ids, db->progs[i].count);
    }
    free(db->progs);
    memset(db, 0, sizeof(*db));
}

static int zcr_split_csv(const char *val, char ***out_arr, int *out_cnt)
{
    zcr_free_str_array(*out_arr, *out_cnt);
    *out_arr = NULL;
    *out_cnt = 0;
    if (!val || !*val) return 1;

    char **arr = NULL;
    int cnt = 0, cap = 0;
    const char *p = val;
    while (*p) {
        while (zcr_is_space(*p) || *p == ',') ++p;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != ',') ++p;
        const char *end = p;
        while (end > start && zcr_is_space(end[-1])) --end;
        if (end > start) {
            if (cnt >= cap) {
                int ncap = (cap == 0) ? 8 : (cap * 2);
                char **narr = (char **)realloc(arr, (size_t)ncap * sizeof(char *));
                if (!narr) {
                    zcr_free_str_array(arr, cnt);
                    return 0;
                }
                arr = narr;
                cap = ncap;
            }
            arr[cnt++] = zcr_strdup_n(start, (size_t)(end - start));
        }
        if (*p == ',') ++p;
    }
    *out_arr = arr;
    *out_cnt = cnt;
    return 1;
}

static ZcrXmlSettings *zcr_db_upsert_settings(ZcrXmlDb *db, const char *id)
{
    if (!db || !id || !*id) return NULL;
    for (int i = 0; i < db->settings_count; ++i) {
        if (zcr_strieq(db->settings[i].id, id)) return &db->settings[i];
    }
    if (db->settings_count >= db->settings_cap) {
        int ncap = (db->settings_cap == 0) ? 32 : (db->settings_cap * 2);
        ZcrXmlSettings *np = (ZcrXmlSettings *)realloc(db->settings, (size_t)ncap * sizeof(ZcrXmlSettings));
        if (!np) return NULL;
        db->settings = np;
        db->settings_cap = ncap;
    }
    ZcrXmlSettings *s = &db->settings[db->settings_count++];
    memset(s, 0, sizeof(*s));
    s->id = zcr_strdup(id);
    s->rampbalance = 1;
    return s;
}

static ZcrXmlGfx *zcr_db_add_gfx(ZcrXmlDb *db, const char *id, int curves)
{
    if (!db || !id || !*id) return NULL;
    for (int i = 0; i < db->gfx_count; ++i) {
        if (zcr_strieq(db->gfx[i].id, id)) {
            db->gfx[i].num_curves = curves;
            return &db->gfx[i];
        }
    }
    if (db->gfx_count >= db->gfx_cap) {
        int ncap = (db->gfx_cap == 0) ? 32 : (db->gfx_cap * 2);
        ZcrXmlGfx *np = (ZcrXmlGfx *)realloc(db->gfx, (size_t)ncap * sizeof(ZcrXmlGfx));
        if (!np) return NULL;
        db->gfx = np;
        db->gfx_cap = ncap;
    }
    ZcrXmlGfx *g = &db->gfx[db->gfx_count++];
    g->id = zcr_strdup(id);
    g->num_curves = curves;
    return g;
}

static ZcrXmlStage *zcr_db_ensure_stage(ZcrXmlDb *db, int idx0)
{
    if (!db || idx0 < 0) return NULL;
    if (idx0 >= db->stage_cap) {
        int ncap = (db->stage_cap == 0) ? 16 : db->stage_cap;
        while (ncap <= idx0) ncap *= 2;
        ZcrXmlStage *np = (ZcrXmlStage *)realloc(db->stages, (size_t)ncap * sizeof(ZcrXmlStage));
        if (!np) return NULL;
        memset(np + db->stage_cap, 0, (size_t)(ncap - db->stage_cap) * sizeof(ZcrXmlStage));
        db->stages = np;
        db->stage_cap = ncap;
    }
    if (idx0 >= db->stage_count) db->stage_count = idx0 + 1;
    return &db->stages[idx0];
}

static void zcr_db_add_level(ZcrXmlDb *db, const char *id, const char *gfx, const char *prog)
{
    if (!db || (!id && !gfx)) return;
    if (db->level_count >= db->level_cap) {
        int ncap = (db->level_cap == 0) ? 32 : (db->level_cap * 2);
        ZcrXmlLevel *np = (ZcrXmlLevel *)realloc(db->levels, (size_t)ncap * sizeof(ZcrXmlLevel));
        if (!np) return;
        db->levels = np;
        db->level_cap = ncap;
    }
    ZcrXmlLevel *l = &db->levels[db->level_count++];
    l->id = zcr_strdup(id ? id : gfx);
    l->graphics = zcr_strdup(gfx ? gfx : id);
    l->progression = zcr_strdup(prog ? prog : "");
}

static void zcr_db_add_prog(ZcrXmlDb *db, const char *id, const char *settings_csv)
{
    if (!db || !id || !*id) return;
    if (db->prog_count >= db->prog_cap) {
        int ncap = (db->prog_cap == 0) ? 16 : (db->prog_cap * 2);
        ZcrXmlProg *np = (ZcrXmlProg *)realloc(db->progs, (size_t)ncap * sizeof(ZcrXmlProg));
        if (!np) return;
        db->progs = np;
        db->prog_cap = ncap;
    }
    ZcrXmlProg *pr = &db->progs[db->prog_count++];
    pr->id = zcr_strdup(id);
    pr->settings_ids = NULL;
    pr->count = 0;
    zcr_split_csv(settings_csv, &pr->settings_ids, &pr->count);
}

static int zcr_is_curve_attr(const char *name)
{
    if (zcr_strieq(name, "curve")) return 1;
    if (zcr_tolower_ascii(name[0]) == 'c' && zcr_tolower_ascii(name[1]) == 'u' &&
        zcr_tolower_ascii(name[2]) == 'r' && zcr_tolower_ascii(name[3]) == 'v' &&
        zcr_tolower_ascii(name[4]) == 'e' && name[5] >= '0' && name[5] <= '9') {
        const char *p = name + 5;
        while (*p >= '0' && *p <= '9') ++p;
        return (*p == '\0');
    }
    return 0;
}

static int zcr_parse_indexed_attr(const char *name, const char *prefix, int *out_idx0)
{
    size_t plen = strlen(prefix);
    for (size_t i = 0; i < plen; ++i) {
        if (zcr_tolower_ascii(name[i]) != zcr_tolower_ascii(prefix[i])) return 0;
    }
    const char *p = name + plen;
    if (*p < '0' || *p > '9') return 0;
    int val = 0;
    while (*p >= '0' && *p <= '9') {
        val = val * 10 + (*p - '0');
        ++p;
    }
    if (*p != '\0' || val <= 0) return 0;
    *out_idx0 = val - 1;
    return 1;
}

typedef struct ZcrXmlAttr {
    char *key;
    char *val;
} ZcrXmlAttr;

static int zcr_parse_xml_buffer(const char *buf, size_t len, ZcrXmlDb *db)
{
    const char *p = buf;
    const char *end = buf + len;
    ZcrXmlAttr *attrs = NULL;
    int attrs_cap = 0;

    while (p < end) {
        const char *lt = (const char *)memchr(p, '<', (size_t)(end - p));
        if (!lt) break;
        p = lt + 1;
        if (p >= end) break;

        if (*p == '?') {
            const char *q = strstr(p, "?>");
            p = q ? (q + 2) : end;
            continue;
        }
        if (*p == '!') {
            if (p + 2 < end && p[1] == '-' && p[2] == '-') {
                const char *c = strstr(p + 3, "-->");
                p = c ? (c + 3) : end;
            } else {
                const char *gt = (const char *)memchr(p, '>', (size_t)(end - p));
                p = gt ? (gt + 1) : end;
            }
            continue;
        }
        if (*p == '/') {
            const char *gt = (const char *)memchr(p, '>', (size_t)(end - p));
            p = gt ? (gt + 1) : end;
            continue;
        }

        while (p < end && zcr_is_space(*p)) ++p;
        const char *tag_start = p;
        while (p < end && !zcr_is_space(*p) && *p != '>' && *p != '/') ++p;
        if (p == tag_start) continue;
        char *tag = zcr_strdup_n(tag_start, (size_t)(p - tag_start));

        int attr_count = 0;
        while (p < end) {
            while (p < end && zcr_is_space(*p)) ++p;
            if (p >= end || *p == '>' || *p == '/') break;

            const char *k_start = p;
            while (p < end && !zcr_is_space(*p) && *p != '=' && *p != '>' && *p != '/') ++p;
            if (p == k_start) break;
            size_t k_len = (size_t)(p - k_start);

            while (p < end && zcr_is_space(*p)) ++p;
            if (p < end && *p == '=') {
                ++p;
                while (p < end && zcr_is_space(*p)) ++p;
                const char *v_start = p;
                size_t v_len = 0;
                if (p < end && (*p == '"' || *p == '\'')) {
                    char q = *p++;
                    v_start = p;
                    while (p < end && *p != q) ++p;
                    v_len = (size_t)(p - v_start);
                    if (p < end && *p == q) ++p;
                } else {
                    v_start = p;
                    while (p < end && !zcr_is_space(*p) && *p != '>' && *p != '/') ++p;
                    v_len = (size_t)(p - v_start);
                }

                if (attr_count >= attrs_cap) {
                    int ncap = (attrs_cap == 0) ? 16 : (attrs_cap * 2);
                    ZcrXmlAttr *na = (ZcrXmlAttr *)realloc(attrs, (size_t)ncap * sizeof(ZcrXmlAttr));
                    if (!na) break;
                    attrs = na;
                    attrs_cap = ncap;
                }
                attrs[attr_count].key = zcr_strdup_n(k_start, k_len);
                attrs[attr_count].val = zcr_strdup_n(v_start, v_len);
                attr_count++;
            }
        }
        const char *gt = (const char *)memchr(p, '>', (size_t)(end - p));
        p = gt ? (gt + 1) : end;

        if (tag && zcr_strieq(tag, "Settings")) {
            const char *id = NULL;
            for (int i = 0; i < attr_count; ++i) {
                if (zcr_strieq(attrs[i].key, "id")) id = attrs[i].val;
            }
            ZcrXmlSettings *xs = zcr_db_upsert_settings(db, id);
            if (xs) {
                for (int i = 0; i < attr_count; ++i) {
                    const char *k = attrs[i].key;
                    const char *v = attrs[i].val;
                    if (!k || !v) continue;
                    if (zcr_strieq(k, "speed")) {
                        xs->speed = (float)atof(v);
                        xs->has_speed = 1;
                    } else if (zcr_strieq(k, "start")) {
                        xs->start = atoi(v);
                        xs->has_start = 1;
                    } else if (zcr_strieq(k, "score")) {
                        xs->score = atoi(v);
                        xs->has_score = 1;
                    } else if (zcr_strieq(k, "colors")) {
                        xs->colors = atoi(v);
                        xs->has_colors = 1;
                    } else if (zcr_strieq(k, "colorramp")) {
                        zcr_parse_ramp_string(v, ZCR_MAX_COLORS, &xs->ramp);
                    } else if (zcr_strieq(k, "rampbalance")) {
                        xs->rampbalance = (zcr_strieq(v, "off") || zcr_strieq(v, "0") ||
                                           zcr_strieq(v, "false") || zcr_strieq(v, "no")) ? 0 : 1;
                    }
                }
            }
        } else if (tag && zcr_strieq(tag, "Graphics")) {
            const char *id = NULL;
            int curves = 0;
            for (int i = 0; i < attr_count; ++i) {
                if (zcr_strieq(attrs[i].key, "id")) id = attrs[i].val;
                else if (zcr_is_curve_attr(attrs[i].key) && attrs[i].val && attrs[i].val[0]) curves++;
            }
            if (id) zcr_db_add_gfx(db, id, (curves > 0) ? curves : 1);
        } else if (tag && zcr_strieq(tag, "StageProgression")) {
            for (int i = 0; i < attr_count; ++i) {
                int idx0 = -1;
                if (zcr_parse_indexed_attr(attrs[i].key, "stage", &idx0)) {
                    ZcrXmlStage *st = zcr_db_ensure_stage(db, idx0);
                    if (st) zcr_split_csv(attrs[i].val, &st->maps, &st->map_count);
                } else if (zcr_parse_indexed_attr(attrs[i].key, "diffi", &idx0) ||
                           zcr_parse_indexed_attr(attrs[i].key, "diff", &idx0)) {
                    ZcrXmlStage *st = zcr_db_ensure_stage(db, idx0);
                    if (st) zcr_split_csv(attrs[i].val, &st->diffs, &st->diff_count);
                }
            }
        } else if (tag && zcr_strieq(tag, "Level")) {
            const char *id = NULL, *gfx = NULL, *prog = NULL;
            for (int i = 0; i < attr_count; ++i) {
                if (zcr_strieq(attrs[i].key, "id")) id = attrs[i].val;
                else if (zcr_strieq(attrs[i].key, "graphics")) gfx = attrs[i].val;
                else if (zcr_strieq(attrs[i].key, "progression")) prog = attrs[i].val;
            }
            if (id || gfx) zcr_db_add_level(db, id, gfx, prog);
        } else if (tag && zcr_strieq(tag, "LevelProgression")) {
            const char *id = NULL, *s = NULL;
            for (int i = 0; i < attr_count; ++i) {
                if (zcr_strieq(attrs[i].key, "id")) id = attrs[i].val;
                else if (zcr_strieq(attrs[i].key, "settings")) s = attrs[i].val;
            }
            if (id && s) zcr_db_add_prog(db, id, s);
        }

        for (int i = 0; i < attr_count; ++i) {
            free(attrs[i].key);
            free(attrs[i].val);
        }
        free(tag);
    }

    free(attrs);
    db->loaded = 1;
    return 1;
}

int zcr_load_xml_file(const char *path, ZcrXmlDb *db)
{
    if (!path || !db) return 0;
    zcr_free_xml_db(db);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 0;
    }
    long sz = ftell(f);
    if (sz <= 0 || sz > 32L * 1024L * 1024L) {
        fclose(f);
        return 0;
    }
    fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)sz + 1u);
    if (!buf) {
        fclose(f);
        return 0;
    }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[got] = '\0';

    int ok = zcr_parse_xml_buffer(buf, got, db);
    free(buf);
    return ok;
}

static ZcrXmlSettings *zcr_find_settings_by_id(const ZcrXmlDb *db, const char *id)
{
    if (!db || !id || !*id) return NULL;
    for (int i = 0; i < db->settings_count; ++i) {
        if (zcr_strieq(db->settings[i].id, id)) return &db->settings[i];
    }
    return NULL;
}

static ZcrXmlGfx *zcr_find_gfx_by_id(const ZcrXmlDb *db, const char *id)
{
    if (!db || !id || !*id) return NULL;
    for (int i = 0; i < db->gfx_count; ++i) {
        if (zcr_strieq(db->gfx[i].id, id)) return &db->gfx[i];
    }
    return NULL;
}

static ZcrXmlLevel *zcr_find_level_by_map(const ZcrXmlDb *db, const char *map_id)
{
    if (!db || !map_id || !*map_id) return NULL;
    for (int i = 0; i < db->level_count; ++i) {
        if (zcr_strieq(db->levels[i].graphics, map_id) ||
            zcr_strieq(db->levels[i].id, map_id)) {
            return &db->levels[i];
        }
    }
    return NULL;
}

static ZcrXmlProg *zcr_find_prog_by_id(const ZcrXmlDb *db, const char *prog_id)
{
    if (!db || !prog_id || !*prog_id) return NULL;
    for (int i = 0; i < db->prog_count; ++i) {
        if (zcr_strieq(db->progs[i].id, prog_id)) return &db->progs[i];
    }
    return NULL;
}

static ZcrXmlSettings *zcr_find_settings_for_level(const ZcrXmlDb *db, int stage, int sub,
                                                   int is_gauntlet, const char *map_id,
                                                   float orig_speed, int orig_start, int orig_score,
                                                   int *out_stage_len, int *out_gfx_curves)
{
    if (out_stage_len) *out_stage_len = 0;
    if (out_gfx_curves) *out_gfx_curves = 0;
    if (!db || !db->loaded) return NULL;

    const char *gfx_name = (map_id && *map_id) ? map_id : NULL;

    if (!is_gauntlet) {
        if (stage >= 0 && stage < db->stage_count) {
            const ZcrXmlStage *st = &db->stages[stage];
            if (out_stage_len) {
                *out_stage_len = (st->diff_count > st->map_count) ? st->diff_count : st->map_count;
            }
            if (!gfx_name && sub >= 0 && sub < st->map_count) {
                gfx_name = st->maps[sub];
            }
            if (gfx_name) {
                ZcrXmlGfx *g = zcr_find_gfx_by_id(db, gfx_name);
                if (g && out_gfx_curves) *out_gfx_curves = g->num_curves;
            }
            if (sub >= 0 && sub < st->diff_count) {
                ZcrXmlSettings *xs = zcr_find_settings_by_id(db, st->diffs[sub]);
                if (xs && !(zcr_strieq(xs->id, "dmylvl") && orig_score > 50)) {
                    return xs;
                }
            }
        } else if (gfx_name) {
            ZcrXmlGfx *g = zcr_find_gfx_by_id(db, gfx_name);
            if (g && out_gfx_curves) *out_gfx_curves = g->num_curves;
        }
        /* Stage 13 Cosmic or extended stages using lvl<stage+1><sub+1> (bypassing dmylvl) */
        if (stage >= 0 && sub >= 0) {
            char sid[32];
            snprintf(sid, sizeof(sid), "lvl%d%d", stage + 1, sub + 1);
            ZcrXmlSettings *xs = zcr_find_settings_by_id(db, sid);
            if (xs) return xs;
            if (stage >= 12) {
                snprintf(sid, sizeof(sid), "lvl%d1", stage + 1);
                xs = zcr_find_settings_by_id(db, sid);
                if (xs) return xs;
            }
        }
        return NULL;
    }

    /* Gauntlet / Practice mode: match map_id -> <Level> -> <LevelProgression> */
    if (gfx_name) {
        ZcrXmlGfx *g = zcr_find_gfx_by_id(db, gfx_name);
        if (g && out_gfx_curves) *out_gfx_curves = g->num_curves;

        ZcrXmlLevel *lvl = zcr_find_level_by_map(db, gfx_name);
        if (lvl) {
            if (lvl->graphics) {
                ZcrXmlGfx *g2 = zcr_find_gfx_by_id(db, lvl->graphics);
                if (g2 && out_gfx_curves && g2->num_curves > *out_gfx_curves) {
                    *out_gfx_curves = g2->num_curves;
                }
            }
            ZcrXmlProg *pr = zcr_find_prog_by_id(db, lvl->progression);
            if (pr && pr->count > 0) {
                if (out_stage_len) *out_stage_len = pr->count;
                ZcrXmlSettings *best = NULL;
                int best_dist = 1000000;
                for (int i = 0; i < pr->count; ++i) {
                    ZcrXmlSettings *cand = zcr_find_settings_by_id(db, pr->settings_ids[i]);
                    if (!cand) continue;
                    float ds = cand->speed - orig_speed;
                    if (ds < 0.0f) ds = -ds;
                    if ((!cand->has_score || cand->score == orig_score) &&
                        (!cand->has_start || cand->start == orig_start) &&
                        (!cand->has_speed || ds < 0.015f)) {
                        int dist = i - sub;
                        if (dist < 0) dist = -dist;
                        if (!best || dist < best_dist) {
                            best = cand;
                            best_dist = dist;
                        }
                    }
                }
                if (best) return best;
                if (sub >= 0 && sub < pr->count) {
                    return zcr_find_settings_by_id(db, pr->settings_ids[sub]);
                }
            }
        }
    }
    return NULL;
}

void zcr_compute_curve_settings(int peak_colors, int is_multi, int is_dev_level,
                                float orig_speed, int orig_start, float orig_sf,
                                const int orig_pf[4],
                                float *out_speed, int *out_start, float *out_sf,
                                int out_pf[4])
{
    float ns = orig_speed;
    int   nstart = orig_start;
    float nsf = orig_sf;
    int   i;

    for (i = 0; i < 4; ++i) out_pf[i] = orig_pf[i];

    if (!is_dev_level && peak_colors >= 8) {
        float mul = 1.0f;
        float cap = 1.0f;
        if      (peak_colors == 8)  { mul = 0.96f; cap = 0.86f; }
        else if (peak_colors == 9)  { mul = 0.94f; cap = 0.86f; }
        else if (peak_colors == 10) { mul = 0.92f; cap = 0.84f; }
        else if (peak_colors == 11) { mul = 0.90f; cap = 0.85f; }
        else                        { mul = 0.88f; cap = 0.86f; }

        if (orig_speed > 0.0f) {
            float s = orig_speed * mul;
            if (!is_multi && s > cap) s = cap;
            if (orig_speed >= 0.50f && s < 0.50f) s = 0.50f;
            if (s < orig_speed) ns = s;
        }

        int start_cap = (peak_colors >= 10)
            ? (is_multi ? 45 : 60)
            : (is_multi ? 48 : 64);
        if (orig_start > start_cap) {
            nstart = start_cap;
        }

        float sf_floor = (peak_colors >= 11) ? 3.5f : ((peak_colors >= 9) ? 3.2f : 0.0f);
        if (sf_floor > 0.0f && orig_sf > 0.0f && orig_sf < sf_floor) {
            nsf = sf_floor;
        }

        if (peak_colors >= 9) {
            float pmul = (peak_colors >= 11) ? 0.85f : 0.92f;
            int   pfloor = (peak_colors >= 11) ? 1400 : 1500;
            for (i = 0; i < 4; ++i) {
                int op = orig_pf[i];
                if (op > 0) {
                    int np = (int)(op * pmul + 0.5f);
                    if (op >= pfloor && np < pfloor) np = pfloor;
                    if (np < op) out_pf[i] = np;
                }
            }
        }
    }

    if (out_speed) *out_speed = ns;
    if (out_start) *out_start = nstart;
    if (out_sf)    *out_sf = nsf;
}

#ifndef ZCR_UNIT_TEST

/* ---- Runtime state, logging & Win32 hooking ---- */

typedef int  (__cdecl *ZcrIsModuleEnabledFn)(const char *dll_name);
typedef void (__cdecl *ZcrZepSyncFn)(void *level_desc);
typedef void (__attribute__((thiscall)) *ZcrAddPendingBallsFn)(void *curve_mgr);

static CRITICAL_SECTION       g_cs;
static LONG                   g_cs_inited = 0;
static LONG                   g_hooks_inited = 0;
static LONG                   g_post_checker_verified = 0;
static volatile int           g_active = 0;
static ZHU_Hook               g_hkAddPendingBalls;
static ZcrAddPendingBallsFn   g_origAddPendingBalls = NULL;

static ZcrLevelSnapshot       g_slots[ZCR_MAX_SLOTS];
static uint32_t               g_slot_next = 0;
static ZcrXmlDb               g_xml_db;
static int                    g_xml_loaded = 0;

static void ensure_cs(void)
{
    if (InterlockedCompareExchange(&g_cs_inited, 1, 0) == 0) {
        InitializeCriticalSection(&g_cs);
    } else {
        while (InterlockedCompareExchange(&g_cs_inited, 1, 1) == 0) {
            Sleep(0);
        }
    }
}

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

    fprintf(f, "[%8lu][ColorRamp] ", (unsigned long)GetTickCount());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

static int is_sidecar_enabled(const char *dll_name)
{
    HMODULE hZdc = GetModuleHandleA("zumadllchecker.dll");
    if (hZdc) {
        ZcrIsModuleEnabledFn fn = (ZcrIsModuleEnabledFn)(uintptr_t)GetProcAddress(hZdc, "ZDC_IsModuleEnabled");
        if (fn && !fn(dll_name)) return 0;
    }
    char conf[MAX_PATH] = {0};
    zuma_conf_resolve_read(conf, sizeof(conf));
    if (conf[0] && GetPrivateProfileIntA("Sidecars", dll_name, 1, conf) == 0) {
        return 0;
    }
    return 1;
}

static int zcr_get_max_colors(void)
{
    if (GetModuleHandleA("zumaextracolor.dll") == NULL) {
        return ZCR_VANILLA_MAX_COLORS;
    }
    if (!is_sidecar_enabled("zumaextracolor.dll")) {
        return ZCR_VANILLA_MAX_COLORS;
    }
    return ZCR_MAX_COLORS;
}

static void sync_extracurve_desc(uint8_t *level)
{
    static ZcrZepSyncFn s_pZepSync = NULL;
    static LONG         s_lookup = 0;
    if (!level) return;
    if (InterlockedCompareExchange(&s_lookup, 1, 0) == 0) {
        HMODULE hZep = GetModuleHandleA("zumaextracurve.dll");
        if (hZep) {
            s_pZepSync = (ZcrZepSyncFn)(uintptr_t)GetProcAddress(hZep, "ZEP_SyncLevelDesc");
        }
    }
    if (s_pZepSync) {
        s_pZepSync(level);
    }
}

static ZcrLevelSnapshot *find_slot_locked(const uint8_t *level)
{
    for (int i = 0; i < ZCR_MAX_SLOTS; ++i) {
        if (g_slots[i].in_use && g_slots[i].level == level) {
            return &g_slots[i];
        }
    }
    return NULL;
}

static void ensure_xml_loaded_locked(void)
{
    if (g_xml_loaded) return;
    g_xml_loaded = 1;

    char gdir[MAX_PATH] = {0};
    char path[MAX_PATH] = {0};
    zuma_get_game_dir(gdir, MAX_PATH);
    if (gdir[0] && strlen(gdir) + 24 < MAX_PATH) {
        snprintf(path, sizeof(path), "%s\\levels\\levels.xml", gdir);
        if (zcr_load_xml_file(path, &g_xml_db)) {
            logf_("XML DB loaded '%s' (settings=%d gfx=%d stages=%d levels=%d progs=%d)",
                  path, g_xml_db.settings_count, g_xml_db.gfx_count,
                  g_xml_db.stage_count, g_xml_db.level_count, g_xml_db.prog_count);
            return;
        }
    }
    if (zcr_load_xml_file("levels/levels.xml", &g_xml_db) ||
        zcr_load_xml_file("levels\\levels.xml", &g_xml_db)) {
        logf_("XML DB loaded fallback levels.xml (settings=%d gfx=%d stages=%d levels=%d progs=%d)",
              g_xml_db.settings_count, g_xml_db.gfx_count,
              g_xml_db.stage_count, g_xml_db.level_count, g_xml_db.prog_count);
    } else {
        logf_("levels.xml not found -- running pure Layer 2 unbounded auto-ramp");
    }
}

static void read_level_map_id(const uint8_t *level, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!level) return;
    uint32_t slen = *(const uint32_t *)(level + 0x18u);
    uint32_t scap = *(const uint32_t *)(level + 0x1Cu);
    if (slen == 0 || slen >= 128u || slen > scap) return;
    const char *src = (scap >= 16u)
        ? *(const char * const *)(level + 0x08u)
        : (const char *)(level + 0x08u);
    if (!src) return;
    size_t cp = (size_t)slen < (cap - 1u) ? (size_t)slen : (cap - 1u);
    memcpy(out, src, cp);
    out[cp] = '\0';
}

static ZcrLevelSnapshot *alloc_slot_locked(uint8_t *level)
{
    ZcrLevelSnapshot *slot = find_slot_locked(level);
    if (!slot) {
        for (int i = 0; i < ZCR_MAX_SLOTS; ++i) {
            if (!g_slots[i].in_use) {
                slot = &g_slots[i];
                break;
            }
        }
    }
    if (!slot) {
        slot = &g_slots[g_slot_next++ % ZCR_MAX_SLOTS];
    }
    zcr_ramp_free(&slot->ramp);
    memset(slot, 0, sizeof(*slot));
    slot->level = level;
    slot->in_use = 1;
    return slot;
}

static void capture_snapshot_locked(ZcrLevelSnapshot *s, uint8_t *level, int count,
                                    int is_gauntlet, int total_curves, int apply_settings)
{
    int c = zcr_clamp_int(count, 1, ZCR_VANILLA_CURVES_MAX);
    int stage = *(int *)(level + ZCR_LEVEL_STAGE_OFF);
    int sub   = *(int *)(level + ZCR_LEVEL_SUB_OFF);
    int dev = 0;

    s->level = level;
    s->in_use = 1;
    s->count = c;
    s->total_curves = (total_curves > c) ? total_curves : c;
    s->stage = stage;
    s->sub = sub;
    s->is_gauntlet = is_gauntlet ? 1 : 0;

    for (int i = 0; i < c; ++i) {
        uint8_t *cd = level + ZCR_LEVEL_CURVES_OFF + (size_t)i * ZCR_CURVEDESC_STRIDE;
        int score  = *(int *)(cd + ZCR_CD_SCORE_OFF);
        int repeat = *(int *)(cd + ZCR_CD_REPEAT_OFF);
        int single = *(int *)(cd + ZCR_CD_SINGLE_OFF);
        float spd  = *(float *)(cd + ZCR_CD_SPEED_OFF);
        int start  = *(int *)(cd + ZCR_CD_START_OFF);
        float sf   = *(float *)(cd + ZCR_CD_SLOWFACTOR_OFF);

        s->orig_repeat[i]     = repeat;
        s->orig_single[i]     = single;
        s->orig_speed[i]      = spd;
        s->orig_start[i]      = start;
        s->orig_slowfactor[i] = sf;
        s->orig_score[i]      = score;
        for (int f = 0; f < 4; ++f) {
            s->orig_powerfreq[i][f] = *(int *)(cd + ZCR_CD_BOMBFREQ_OFF + (size_t)f * 4u);
        }
        if ((score > 0 && score <= 50) || repeat >= 95) {
            dev = 1;
        }
    }
    s->is_dev_level = dev;

    ensure_xml_loaded_locked();
    char map_id[128] = {0};
    read_level_map_id(level, map_id, sizeof(map_id));

    int xml_stage_len = 0;
    int xml_gfx_curves = 0;
    const ZcrXmlSettings *xs = zcr_find_settings_for_level(
        &g_xml_db, stage, sub, s->is_gauntlet, map_id,
        s->orig_speed[0], s->orig_start[0], s->orig_score[0],
        &xml_stage_len, &xml_gfx_curves);

    if (xml_gfx_curves > s->total_curves) {
        s->total_curves = xml_gfx_curves;
    }
    s->stage_len = xml_stage_len;
    s->xml_colors = (xs && xs->has_colors) ? xs->colors : 0;
    s->balance_enabled = (!dev && (!xs || xs->rampbalance != 0)) ? 1 : 0;

    int max_c = zcr_get_max_colors();
    if (!dev && xs && xs->ramp.valid) {
        s->is_layer1 = 1;
        if (xs->ramp.is_off) {
            int fixed_c = zcr_clamp_int(s->xml_colors > 0 ? s->xml_colors : 4, 1, max_c);
            zcr_build_linear_ramp(fixed_c, fixed_c, 0, max_c, &s->ramp);
            s->ramp.is_off = 1;
        } else {
            zcr_ramp_clone_clamped(&xs->ramp, max_c, &s->ramp);
        }
        zcr_ramp_summary(&s->ramp, &s->start_colors, &s->peak_colors, &s->peak_pct);
    } else {
        s->is_layer1 = 0;
        zcr_compute_default_profile(stage, sub, s->stage_len, s->is_gauntlet,
                                    s->xml_colors, s->total_curves, max_c,
                                    &s->start_colors, &s->peak_colors, &s->peak_pct);
        if (dev) {
            s->start_colors = s->peak_colors;
            s->peak_pct = 0;
        }
        zcr_build_linear_ramp(s->start_colors, s->peak_colors, s->peak_pct, max_c, &s->ramp);
    }

    int is_multi = (s->total_curves >= 2);
    for (int i = 0; i < c; ++i) {
        uint8_t *cd = level + ZCR_LEVEL_CURVES_OFF + (size_t)i * ZCR_CURVEDESC_STRIDE;
        *(int *)(cd + ZCR_CD_COLORS_OFF) = s->start_colors;

        if (s->balance_enabled) {
            *(int *)(cd + ZCR_CD_REPEAT_OFF) = zcr_auto_repeat(s->start_colors, s->orig_repeat[i], s->total_curves);
            *(int *)(cd + ZCR_CD_SINGLE_OFF) = zcr_auto_single(s->start_colors, s->orig_single[i], s->total_curves);

            if (apply_settings) {
                float nspd = s->orig_speed[i];
                int   nstart = s->orig_start[i];
                float nsf = s->orig_slowfactor[i];
                int   npf[4];
                zcr_compute_curve_settings(s->peak_colors, is_multi, !s->balance_enabled,
                                           s->orig_speed[i], s->orig_start[i], s->orig_slowfactor[i],
                                           s->orig_powerfreq[i],
                                           &nspd, &nstart, &nsf, npf);
                *(float *)(cd + ZCR_CD_SPEED_OFF)      = nspd;
                *(int   *)(cd + ZCR_CD_START_OFF)      = nstart;
                *(float *)(cd + ZCR_CD_SLOWFACTOR_OFF) = nsf;
                for (int f = 0; f < 4; ++f) {
                    *(int *)(cd + ZCR_CD_BOMBFREQ_OFF + (size_t)f * 4u) = npf[f];
                }
            }
        }
    }

    s->last_applied_colors = s->start_colors;
}

static int zcr_is_chaos12_active(void)
{
    static HMODULE s_zac = NULL;
    typedef int (__cdecl *Fn)(void);
    static Fn s_fn = NULL;
    HMODULE h = GetModuleHandleA("zumaachievement.dll");
    if (h != s_zac) {
        s_zac = h;
        s_fn = h ? (Fn)(uintptr_t)GetProcAddress(h, "ZAC_IsChaos12Active") : NULL;
    }
    return (s_fn && s_fn() != 0) ? 1 : 0;
}

static int apply_colors_for_pct(ZcrLevelSnapshot *s, uint8_t *cdesc_cur, int pct)
{
    int active = s->ramp.valid
        ? zcr_eval_ramp(&s->ramp, pct)
        : zcr_eval_colors(s->start_colors, s->peak_colors, s->peak_pct, pct);
    int max_c  = zcr_get_max_colors();
    if (zcr_is_chaos12_active()) active = max_c;
    if (active < 1) active = 1;
    if (active > max_c) active = max_c;

    /* Keep whichever CurveDesc is currently spawning synchronized */
    if (cdesc_cur && !s->is_dev_level) {
        if (*(int *)(cdesc_cur + ZCR_CD_COLORS_OFF) != active) {
            *(int *)(cdesc_cur + ZCR_CD_COLORS_OFF) = active;
        }
        if (s->balance_enabled) {
            int cidx = 0;
            if (s->level) {
                ptrdiff_t diff = (ptrdiff_t)(cdesc_cur - (s->level + ZCR_LEVEL_CURVES_OFF));
                if (diff >= 0 && diff < (ptrdiff_t)(s->count * (int)ZCR_CURVEDESC_STRIDE) &&
                    (diff % (ptrdiff_t)ZCR_CURVEDESC_STRIDE) == 0) {
                    cidx = (int)(diff / (ptrdiff_t)ZCR_CURVEDESC_STRIDE);
                }
            }
            int want_rpt = zcr_auto_repeat(active, s->orig_repeat[cidx], s->total_curves);
            int want_sgl = zcr_auto_single(active, s->orig_single[cidx], s->total_curves);
            if (*(int *)(cdesc_cur + ZCR_CD_REPEAT_OFF) != want_rpt) {
                *(int *)(cdesc_cur + ZCR_CD_REPEAT_OFF) = want_rpt;
            }
            if (*(int *)(cdesc_cur + ZCR_CD_SINGLE_OFF) != want_sgl) {
                *(int *)(cdesc_cur + ZCR_CD_SINGLE_OFF) = want_sgl;
            }
        }
    }

    if (active != s->last_applied_colors) {
        for (int i = 0; i < s->count; ++i) {
            uint8_t *cd = s->level + ZCR_LEVEL_CURVES_OFF + (size_t)i * ZCR_CURVEDESC_STRIDE;
            *(int *)(cd + ZCR_CD_COLORS_OFF) = active;
            if (s->balance_enabled) {
                *(int *)(cd + ZCR_CD_REPEAT_OFF) = zcr_auto_repeat(active, s->orig_repeat[i], s->total_curves);
                *(int *)(cd + ZCR_CD_SINGLE_OFF) = zcr_auto_single(active, s->orig_single[i], s->total_curves);
            }
        }
        sync_extracurve_desc(s->level);
        s->last_applied_colors = active;
        logf_("%s Stage %d-%d (%dP, %s) pct=%d%% -> colors=%d/%d (repeat=%d, single=%d)",
              s->is_gauntlet ? "Gauntlet" : "Adventure",
              s->stage + 1, s->sub + 1, s->total_curves,
              s->is_layer1 ? "XML" : "Auto", pct, active, s->peak_colors,
              s->balance_enabled ? zcr_auto_repeat(active, s->orig_repeat[0], s->total_curves) : s->orig_repeat[0],
              s->balance_enabled ? zcr_auto_single(active, s->orig_single[0], s->total_curves) : s->orig_single[0]);
    }
    return active;
}

static int compute_board_pct(const uint8_t *board)
{
    uint32_t wb = zuma_abi_widget_bias();
    int game_state = *(const int *)(board + ZCR_BRD_GAMESTATE_OFF + wb);
    /* Only compute progress during Board::UpdatePlaying; during StartLevel (state != 1),
     * mLevelBeginScore / mScoreTarget have not been updated yet for the new level. */
    if (game_state != 1) return 0;

    int score_cur   = *(const int *)(board + ZCR_BRD_SCORE_OFF + wb);
    int score_tgt   = *(const int *)(board + ZCR_BRD_SCORETGT_OFF + wb);
    int score_begin = *(const int *)(board + ZCR_BRD_SCOREBEGIN_OFF + wb);
    if (score_tgt > score_begin) {
        int num = (score_cur - score_begin) * 100;
        int den = score_tgt - score_begin;
        return zcr_clamp_int(num / den, 0, 100);
    }
    int bar = *(const int *)(board + ZCR_BRD_TARGETBAR_OFF + wb);
    return zcr_clamp_int((bar * 100) / 256, 0, 100);
}

static void __attribute__((thiscall)) hk_AddPendingBalls(void *curve_mgr)
{
    if (g_active && curve_mgr) {
        if (InterlockedCompareExchange(&g_post_checker_verified, 1, 0) == 0) {
            if (!is_sidecar_enabled("zumacolorramp.dll")) {
                g_active = 0;
                logf_("zumacolorramp.dll disabled by DLL Checker/config at runtime -- bypassing");
            }
        }
    }
    if (g_active && curve_mgr) {
        uint8_t *cm    = (uint8_t *)curve_mgr;
        uint8_t *board = *(uint8_t **)(cm + ZCR_CM_BOARD_OFF);
        uint8_t *level = *(uint8_t **)(cm + ZCR_CM_LEVEL_OFF);
        uint8_t *cdesc = *(uint8_t **)(cm + ZCR_CM_CDESC_OFF);

        if (board && level && cdesc) {
            ensure_cs();
            EnterCriticalSection(&g_cs);
            ZcrLevelSnapshot *s = find_slot_locked(level);
            if (!s) {
                /* Lazy capture (e.g. saved game resume / vanilla path without ZEC_ApplyColors):
                 * preserve saved speed/start/powerfreq and enable live color + repeat/single ramp. */
                uint32_t wb = zuma_abi_widget_bias();
                int num_curves = *(int *)(board + ZCR_BRD_NUMCURVES_OFF + wb);
                int is_gauntlet = (*(int *)(board + ZCR_BRD_ISPRACTICE_OFF + wb) != 0) ? 1 : 0;
                int vc = zcr_clamp_int(num_curves, 1, ZCR_VANILLA_CURVES_MAX);
                s = alloc_slot_locked(level);
                capture_snapshot_locked(s, level, vc, is_gauntlet,
                                        num_curves > vc ? num_curves : vc, 0);
            } else {
                uint32_t wb = zuma_abi_widget_bias();
                int num_curves = *(int *)(board + ZCR_BRD_NUMCURVES_OFF + wb);
                if (num_curves > s->total_curves) {
                    s->total_curves = num_curves;
                }
            }
            int pct = compute_board_pct(board);
            apply_colors_for_pct(s, cdesc, pct);
            LeaveCriticalSection(&g_cs);
        }
    }

    if (g_origAddPendingBalls) {
        g_origAddPendingBalls(curve_mgr);
    }
}

static void *find_add_pending_balls(void)
{
    /* Unique across both VC70 (0x00411350) and VC80 Steam/PopCap (0x004DD5B0):
     * push ebp; mov ebp,esp; sub esp,0Ch; push ebx; push esi; push edi; push 68h/6Ch;
     * mov esi,ecx; call operator_new; add esp,4; test eax,eax; jz +0Ch */
    const char *pat = "55 8B EC 83 EC 0C 53 56 57 6A ?? 8B F1 E8 ?? ?? ?? ?? 83 C4 04 85 C0 74 0C";
    void *hit = zhu_find_unique_pattern(pat, "CurveMgr::AddPendingBalls", logf_);
    if (!hit) return NULL;

    /* Semantic verification within the function body:
     * idiv ecx (100) via `mov ecx, 64h; idiv ecx` (`B9 64 00 00 00 F7 F9`) and `cmp ebx, 0Ah` (`83 FB 0A`) */
    const uint8_t *p = (const uint8_t *)hit;
    if (!zhu_find_pattern_in_range(p, 0x160u, "B9 64 00 00 00 F7 F9") ||
        !zhu_find_pattern_in_range(p, 0x160u, "83 FB 0A")) {
        logf_("AddPendingBalls candidate @ %p failed semantic verification", hit);
        return NULL;
    }
    return hit;
}

static void init_hooks(void)
{
    if (InterlockedCompareExchange(&g_hooks_inited, 1, 0) != 0) return;

    if (!is_sidecar_enabled("zumacolorramp.dll")) {
        g_active = 0;
        logf_("zumacolorramp.dll disabled in config/checker -- skipping hooks");
        return;
    }

    void *pAdd = find_add_pending_balls();
    if (pAdd &&
        zhu_install_trampoline(&g_hkAddPendingBalls, pAdd, 6,
                               (void *)hk_AddPendingBalls,
                               "CurveMgr::AddPendingBalls", logf_)) {
        g_origAddPendingBalls = (ZcrAddPendingBallsFn)g_hkAddPendingBalls.trampoline;
        g_active = 1;
        logf_("zumacolorramp.dll initialized (AddPendingBalls=%p)", pAdd);
    } else {
        g_active = 0;
        logf_("zumacolorramp.dll FAILED to hook AddPendingBalls -- hooks inactive");
    }
}

ZCR_API int __cdecl ZCR_IsActive(void)
{
    init_hooks();
    return g_active;
}

ZCR_API int __cdecl ZCR_OnApplyLevel(uint8_t *level, int count, int isGauntlet)
{
    init_hooks();
    if (!g_active || !level || count <= 0) return 0;
    if (!is_sidecar_enabled("zumacolorramp.dll")) {
        g_active = 0;
        logf_("zumacolorramp.dll disabled by DLL Checker/config -- falling back to ZEC");
        return 0;
    }
    InterlockedExchange(&g_post_checker_verified, 1);

    ensure_cs();
    EnterCriticalSection(&g_cs);
    ZcrLevelSnapshot *s = alloc_slot_locked(level);
    capture_snapshot_locked(s, level, count, isGauntlet, count, 1);
    if (zcr_is_chaos12_active() && zcr_get_max_colors() >= ZCR_MAX_COLORS) {
        s->start_colors = ZCR_MAX_COLORS;
        s->peak_colors = ZCR_MAX_COLORS;
        s->peak_pct = 0;
        s->last_applied_colors = ZCR_MAX_COLORS;
        zcr_build_linear_ramp(ZCR_MAX_COLORS, ZCR_MAX_COLORS, 0, ZCR_MAX_COLORS, &s->ramp);
        for (int i = 0; i < count; ++i) {
            uint8_t *cd = level + ZCR_LEVEL_CURVES_OFF + (size_t)i * ZCR_CURVEDESC_STRIDE;
            *(int *)(cd + ZCR_CD_COLORS_OFF) = ZCR_MAX_COLORS;
        }
    }
    sync_extracurve_desc(level);

    int start_c  = s->start_colors;
    int peak_c   = s->peak_colors;
    int peak_pct = s->peak_pct;
    int dev      = s->is_dev_level;
    int bal      = s->balance_enabled;
    int layer1   = s->is_layer1;
    int tcurves  = s->total_curves;
    int st       = s->stage;
    int sb       = s->sub;
    int xml_c    = s->xml_colors;
    float spd0   = *(float *)(level + ZCR_LEVEL_CURVES_OFF + ZCR_CD_SPEED_OFF);
    int start0   = *(int   *)(level + ZCR_LEVEL_CURVES_OFF + ZCR_CD_START_OFF);
    int rpt0     = *(int   *)(level + ZCR_LEVEL_CURVES_OFF + ZCR_CD_REPEAT_OFF);
    int sgl0     = *(int   *)(level + ZCR_LEVEL_CURVES_OFF + ZCR_CD_SINGLE_OFF);
    LeaveCriticalSection(&g_cs);

    logf_("OnApplyLevel: %s Stage %d-%d (%dP, %s) xml=%d dev=%d bal=%d -> ramp %d..%d @%d%% (spd=%.2f start=%d rpt=%d sgl=%d)",
          isGauntlet ? "Gauntlet" : "Adventure", st + 1, sb + 1, tcurves,
          layer1 ? "XML" : "Auto", xml_c, dev, bal,
          start_c, peak_c, peak_pct, spd0, start0, rpt0, sgl0);
    return start_c;
}

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hInst);
        ensure_cs();
        init_hooks();
    } else if (reason == DLL_PROCESS_DETACH) {
        zhu_uninstall_trampoline(&g_hkAddPendingBalls);
        if (g_cs_inited) {
            EnterCriticalSection(&g_cs);
            for (int i = 0; i < ZCR_MAX_SLOTS; ++i) {
                zcr_ramp_free(&g_slots[i].ramp);
            }
            zcr_free_xml_db(&g_xml_db);
            g_xml_loaded = 0;
            LeaveCriticalSection(&g_cs);
        }
    }
    return TRUE;
}

#endif /* !ZCR_UNIT_TEST */
