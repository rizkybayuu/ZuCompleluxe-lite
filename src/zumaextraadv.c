/* zumaextraadv.c - Multi-StageProgression Extra Adventure Engine for ZuLuxer
 *
 * Enables multiple <StageProgression> elements in levels/levels.xml so the
 * primary progression holds all 22 official maps (eliminating [Custom Map]
 * tagging in Gauntlet) while 2nd+ <StageProgression id="..." name="..."> blocks
 * register standalone Extra Adventures (such as Spiral Edition).
 *
 * Architecture:
 *   - 100% dynamic resolution via string anchors, AOBs, zuma_abi.h, and live
 *     widget vtables (zero hardcoded VAs; VC70 & VC80 compatible).
 *   - Zero static imports from sibling sidecar DLLs.
 *   - Native LevelMgr::mStages vector swap (zero LevelDesc struct-size coupling).
 *   - Full per-profile isolation:
 *       * Progress (mMaxStage/mMaxLevel/mHasWon): userdata/extraadv.ini
 *         ("DevTester" unlocks all in RAM without writing disk).
 *       * Continue savegames: userdata/adv_<id>_<uid>.sav
 *       * High scores: "adventure_<id>" inside userdata/highscores.dat
 *   - Clicking Adventure on MainMenu opens a native Adventure Mode dialog
 *     (Normal / extra modes such as Spiral Edition / Cancel) whenever at least
 *     one extra <StageProgression> is present; AdventureScreen shows the active
 *     mode badge cleanly under IMAGE_ADVTITLE.
 */

#define ZUMAEXTRAADV_EXPORTS
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>

#include "zumaextraadv.h"
#include "zuma_abi.h"
#include "zuma_hook_util.h"
#include "zuma_conf_path.h"

#define ZEA_MAX_ADVS        12  /* [0] = Primary (Normal), [1..11] = Extra Adventures (2xN grid) */
#define ZEA_MAX_STAGES      13
#define ZEA_MAX_STAGE_SLOTS 16
#define ZEA_ID_LEN          48
#define ZEA_NAME_LEN        64
#define ZEA_DIALOG_ID       998

typedef struct {
    uint8_t raw[12]; /* _Myfirst, _Mylast, _Myend */
} ZeaStagesVec;

typedef struct {
    int x, y, w, h;
} ZeaRect;

typedef struct {
    char id[ZEA_ID_LEN];
    char name[ZEA_NAME_LEN];
    char upper_name[ZEA_NAME_LEN];
    int  stage_counts[ZEA_MAX_STAGES];
    char stage_boards[ZEA_MAX_STAGES][ZEA_MAX_STAGE_SLOTS][ZEA_ID_LEN];
    char stage_vars[ZEA_MAX_STAGES][ZEA_MAX_STAGE_SLOTS][ZEA_ID_LEN];
    ZeaStagesVec stages_vec;
    int  has_vec;
} ZeaAdvDef;

/* ------------------------------ Engine Function Types ------------------------------ */

typedef uint8_t (__attribute__((thiscall)) *ZeaParseStageFn)(void *levelMgr, void *pXmlElem, int stageIdx);
typedef void *  (__cdecl *ZeaGetSaveGameNameFn)(void *out_std_str, int isPractice, int userId);
typedef void *  (__cdecl *ZeaStrFormatFn)(void *out_std_str, const char *fmt, ...);
typedef void *  (__attribute__((thiscall)) *ZeaGetHighScoresFn)(void *mgr, const void *pTypeStr);
typedef uint8_t (__attribute__((thiscall)) *ZeaAddHighScoreFn)(void *mgr, const void *pTypeStr, const void *pEntry, int save);
typedef void    (__attribute__((thiscall)) *ZeaSaveDetailsFn)(void *pProf);
typedef uint8_t (__attribute__((thiscall)) *ZeaWmDrawScreenFn)(void *wm);
typedef void    (__attribute__((thiscall)) *ZeaWidgetDrawFn)(void *w, void *g);
typedef void    (__attribute__((thiscall)) *ZeaWidgetMouseMoveFn)(void *w, int x, int y);
typedef void    (__attribute__((thiscall)) *ZeaWidgetMouseLeaveFn)(void *w);
typedef void    (__attribute__((thiscall)) *ZeaWidgetMouseDownFn)(void *w, int x, int y, int clickCount);
typedef void    (__attribute__((thiscall)) *ZeaWidgetMouseUpFn)(void *w, int x, int y, int clickCount);
typedef void    (__attribute__((thiscall)) *ZeaWidgetResizeFn)(void *w, int x, int y, int width, int height);
typedef void    (__attribute__((thiscall)) *ZeaButtonDepressFn)(void *listener, int id);
typedef void    (__attribute__((thiscall)) *ZeaDoAdventureFn)(void *app, char checkSave, char showStartStage);
typedef void *  (__attribute__((thiscall)) *ZeaDoDialogFn)(void *app, int dialogId, int isModal, const void *title, const void *lines, const void *footer, int buttonMode);
typedef void    (__cdecl *ZeaSetupDialogFn)(void *dlg, int width);
typedef void    (__attribute__((thiscall)) *ZeaStrAssignFn)(void *str, const char *s, size_t n);
typedef void    (__cdecl *ZeaFreeFn)(void *p);
typedef void    (__attribute__((thiscall)) *ZeaDrawImgStretchFn)(void *g, void *img, const int *dstRect4, const int *srcRect4);
typedef void    (__attribute__((thiscall)) *ZeaSetColorFn)(void *g, const int *rgba4);
typedef void    (__attribute__((thiscall)) *ZeaSetFontFn)(void *g, void *font);
typedef void    (__attribute__((thiscall)) *ZeaDrawStringFn)(void *g, const void *msvc_str, int x, int y);
typedef void    (__attribute__((thiscall)) *ZeaFillRectFn)(void *g, int x, int y, int w, int h);
typedef void    (__attribute__((thiscall)) *ZeaSetCursorFn)(void *app, int cursor_num);
typedef void    (__attribute__((thiscall)) *ZeaMarkDirtyFn)(void *w);
typedef void    (__attribute__((thiscall)) *ZeaPlaySampleFn)(void *app, int snd_id);

/* ------------------------------ Globals ------------------------------ */

static CRITICAL_SECTION g_cs;
static volatile LONG g_cs_init = 0;
static volatile LONG g_active_flag = 0;
static int g_log_count = 0;

static ZeaAdvDef g_advs[ZEA_MAX_ADVS];
static int g_adv_count = 0;
static int g_xml_parsed = 0;

static void *g_level_mgr = NULL;
static uint32_t g_mstages_first_off = 0x7Cu;
static ZeaStagesVec g_normal_stages_vec;
static int g_has_normal_vec = 0;
static int g_parse_prog_count = 0;
static int g_capturing_extra_idx = 0;

static volatile LONG g_active_adv_idx = 0;

static int      g_has_saved_normal_prof = 0;
static void *   g_saved_normal_prof_ptr = NULL;
static int32_t  g_saved_normal_max_stage = 0;
static int32_t  g_saved_normal_max_level = 0;
static uint8_t  g_saved_normal_has_won = 0;

static void **g_ppApp = NULL;
static ZeaStrFormatFn      g_fnStrFormat      = NULL;
static ZeaDoAdventureFn    g_fnDoAdventure    = NULL;
static ZeaSetupDialogFn    g_fnSetupDialog    = NULL;
static ZeaStrAssignFn      g_fnStrAssign      = NULL;
static ZeaFreeFn           g_fnFree           = NULL;
static ZeaDrawImgStretchFn g_fnDrawImgStretch = NULL;
static ZeaSetColorFn       g_fnSetColor       = NULL;
static ZeaSetFontFn        g_fnSetFont        = NULL;
static ZeaDrawStringFn     g_fnDrawString     = NULL;
static ZeaFillRectFn       g_fnFillRect       = NULL;
static ZeaSetCursorFn      g_fnSetCursor      = NULL;

static void **g_ppFont10Outline   = NULL;
static void **g_ppFont10          = NULL;
static void **g_ppFont12          = NULL;
static void **g_ppFontDialog      = NULL;
static int *  g_pSoundButton1     = NULL;
static void **g_ppImgAdvTitle     = NULL;
static void **g_ppImgDialogButton = NULL;

static ZHU_Hook g_hkParseStage      = {0};
static ZHU_Hook g_hkGetSaveGameName = {0};
static ZHU_Hook g_hkGetHighScores   = {0};
static ZHU_Hook g_hkAddHighScore    = {0};
static ZHU_Hook g_hkSaveDetails     = {0};
static ZHU_Hook g_hkDrawScreen      = {0};

static ZeaParseStageFn      g_origParseStage      = NULL;
static ZeaGetSaveGameNameFn g_origGetSaveGameName = NULL;
static ZeaGetHighScoresFn   g_origGetHighScores   = NULL;
static ZeaAddHighScoreFn    g_origAddHighScore    = NULL;
static ZeaSaveDetailsFn     g_origSaveDetails     = NULL;

/* Live widget vtable patch slots for clean detach restore */
static void **g_mm_btndep_slot  = NULL; static ZeaButtonDepressFn    g_origMMButtonDepress  = NULL;
static void **g_adv_draw_slot   = NULL; static ZeaWidgetDrawFn       g_origAdvDraw          = NULL;
static void **g_dlg_draw_slot   = NULL; static ZeaWidgetDrawFn       g_origDlgDraw          = NULL;
static void **g_dlg_leave_slot  = NULL; static ZeaWidgetMouseLeaveFn g_origDlgMouseLeave    = NULL;
static void **g_dlg_move_slot   = NULL; static ZeaWidgetMouseMoveFn  g_origDlgMouseMove     = NULL;
static void **g_dlg_down_slot   = NULL; static ZeaWidgetMouseDownFn  g_origDlgMouseDown     = NULL;
static void **g_dlg_up_slot     = NULL; static ZeaWidgetMouseUpFn    g_origDlgMouseUp       = NULL;
static void **g_dlg_btndep_slot = NULL; static ZeaButtonDepressFn    g_origDlgButtonDepress = NULL;

static void *g_last_mm_ptr = NULL;
static void *g_active_adv_dlg = NULL;
static int   g_dlg_hover_idx = -1;
static int   g_dlg_down_idx  = -1;
static int   g_pending_launch_idx = -1;

/* ------------------------------ Logging & Sync ------------------------------ */

static void zea_log(const char *fmt, ...)
{
    if (g_log_count >= 200) return;
    char logpath[MAX_PATH];
    FILE *f = NULL;
    if (zuma_get_game_dir(logpath, MAX_PATH) &&
        strlen(logpath) + sizeof("\\zumatest.log") <= MAX_PATH) {
        strcat(logpath, "\\zumatest.log");
        if (GetFileAttributesA(logpath) != INVALID_FILE_ATTRIBUTES) {
            f = fopen(logpath, "a");
        }
    }
    if (!f && GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES) {
        f = fopen("zumatest.log", "a");
    }
    if (!f) {
        if (zuma_get_game_dir(logpath, MAX_PATH) &&
            strlen(logpath) + sizeof("\\zumaextraadv.log") <= MAX_PATH) {
            strcat(logpath, "\\zumaextraadv.log");
            f = fopen(logpath, "a");
        } else {
            f = fopen("zumaextraadv.log", "a");
        }
    }
    if (!f) return;
    g_log_count++;
    fprintf(f, "[%8lu][ExtraAdv] ", (unsigned long)GetTickCount());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

static void ensure_cs(void)
{
    if (g_cs_init == 2) return;
    if (InterlockedCompareExchange(&g_cs_init, 1, 0) == 0) {
        InitializeCriticalSection(&g_cs);
        InterlockedExchange(&g_cs_init, 2);
    } else {
        while (g_cs_init != 2) Sleep(0);
    }
}

static void safe_copy(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void trim_copy(const char *src, char *dst, size_t cap)
{
    if (!dst || cap == 0) return;
    dst[0] = '\0';
    if (!src) return;
    while (*src && isspace((unsigned char)*src)) src++;
    size_t n = strlen(src);
    while (n > 0 && isspace((unsigned char)src[n - 1])) n--;
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void norm_id_lower(const char *src, char *dst, size_t cap)
{
    if (!dst || cap == 0) return;
    dst[0] = '\0';
    if (!src) return;
    while (*src && isspace((unsigned char)*src)) src++;
    size_t o = 0;
    for (; src[0] && o + 1 < cap; src++) {
        unsigned char c = (unsigned char)*src;
        if (isalnum(c) || c == '_' || c == '-') {
            dst[o++] = (char)tolower(c);
        }
    }
    while (o > 0 && isspace((unsigned char)dst[o - 1])) o--;
    dst[o] = '\0';
}

static void to_upper_copy(const char *src, char *dst, size_t cap)
{
    if (!dst || cap == 0) return;
    size_t i = 0;
    for (; src && src[i] && i + 1 < cap; i++) {
        dst[i] = (char)toupper((unsigned char)src[i]);
    }
    dst[i] = '\0';
}

/* ------------------------------ PE / Memory Search Helpers ------------------------------ */

static const void *zea_memmem(const void *hay, size_t hlen, const void *needle, size_t nlen)
{
    if (!hay || !needle || nlen == 0 || hlen < nlen) return NULL;
    const uint8_t *h = (const uint8_t *)hay;
    const uint8_t *n = (const uint8_t *)needle;
    size_t lim = hlen - nlen;
    for (size_t i = 0; i <= lim; i++) {
        if (h[i] == n[0] && memcmp(h + i, n, nlen) == 0) return h + i;
    }
    return NULL;
}

typedef struct {
    const uint8_t *text_p;
    size_t text_s;
    const uint8_t *rdata_p;
    size_t rdata_s;
    uintptr_t data_lo;
    uintptr_t data_hi;
} ZeaPeSections;

static int zea_get_pe_sections(ZeaPeSections *out)
{
    memset(out, 0, sizeof(*out));
    uint8_t *base = (uint8_t *)GetModuleHandleA(NULL);
    if (!base) return 0;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return 0;
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    const IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        size_t sz = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
        if (memcmp(sec[i].Name, ".text", 5) == 0 && !out->text_p) {
            out->text_p = base + sec[i].VirtualAddress;
            out->text_s = sz;
        } else if (memcmp(sec[i].Name, ".rdata", 6) == 0 && !out->rdata_p) {
            out->rdata_p = base + sec[i].VirtualAddress;
            out->rdata_s = sz;
        } else if (memcmp(sec[i].Name, ".data", 5) == 0 && !out->data_lo) {
            out->data_lo = (uintptr_t)(base + sec[i].VirtualAddress);
            out->data_hi = out->data_lo + sz;
        }
    }
    return (out->text_p && out->rdata_p) ? 1 : 0;
}

static const uint8_t *find_rdata_str(const ZeaPeSections *pe, const char *str)
{
    if (!pe || !pe->rdata_p || !str) return NULL;
    return (const uint8_t *)zea_memmem(pe->rdata_p, pe->rdata_s, str, strlen(str) + 1);
}

static int find_str_push_refs(const ZeaPeSections *pe, const char *str, const uint8_t **out_refs, int max_refs)
{
    const uint8_t *sh = find_rdata_str(pe, str);
    if (!sh) return 0;
    uint32_t s_va = (uint32_t)(uintptr_t)sh;
    uint8_t pat[5] = { 0x68, 0, 0, 0, 0 };
    memcpy(pat + 1, &s_va, 4);
    int count = 0;
    size_t off = 0;
    while (count < max_refs && off + 5 <= pe->text_s) {
        const uint8_t *hit = (const uint8_t *)zea_memmem(pe->text_p + off, pe->text_s - off, pat, 5);
        if (!hit) break;
        out_refs[count++] = hit;
        off = (size_t)(hit - pe->text_p) + 5;
    }
    return count;
}

static uint8_t *scan_back_prologue(const ZeaPeSections *pe, const uint8_t *ref, size_t max_back, int require_seh)
{
    if (!pe || !ref || ref < pe->text_p) return NULL;
    size_t avail = (size_t)(ref - pe->text_p);
    if (max_back > avail) max_back = avail;
    for (size_t d = 1; d <= max_back; d++) {
        const uint8_t *p = ref - d;
        if (require_seh) {
            if (p + 6 <= ref && p[0] == 0x55 && p[1] == 0x8B && p[2] == 0xEC &&
                p[3] == 0x6A && p[4] == 0xFF && p[5] == 0x68) {
                return (uint8_t *)(uintptr_t)p;
            }
        } else {
            if (p + 3 <= ref && p[0] == 0x55 && p[1] == 0x8B && p[2] == 0xEC) {
                /* Prefer padded function start (prev byte 0xCC or 0x90 or 0xC3 or 0x00) */
                if (p == pe->text_p || p[-1] == 0xCC || p[-1] == 0x90 || p[-1] == 0xC3 ||
                    (p >= pe->text_p + 3 && p[-3] == 0xC2)) {
                    return (uint8_t *)(uintptr_t)p;
                }
            }
        }
    }
    if (require_seh) return scan_back_prologue(pe, ref, max_back, 0);
    return NULL;
}

static void *follow_rel32_call(const uint8_t *insn)
{
    if (!insn || (insn[0] != 0xE8 && insn[0] != 0xE9)) return NULL;
    int32_t rel = 0;
    memcpy(&rel, insn + 1, 4);
    return (void *)(uintptr_t)(insn + 5 + rel);
}

static void **resolve_res_global_ptr(const char *res_id)
{
    ZeaPeSections pe;
    if (!zea_get_pe_sections(&pe)) return NULL;
    const uint8_t *refs[4];
    int n = find_str_push_refs(&pe, res_id, refs, 4);
    for (int r = 0; r < n; r++) {
        const uint8_t *ph = refs[r];
        for (size_t i = 0; i < 96 && ph + i + 6 <= pe.text_p + pe.text_s; ++i) {
            uint32_t gva = 0;
            if (ph[i] == 0xA3) {
                memcpy(&gva, ph + i + 1, 4);
            } else if (ph[i] == 0x89 &&
                       (ph[i + 1] == 0x0D || ph[i + 1] == 0x15 || ph[i + 1] == 0x1D ||
                        ph[i + 1] == 0x2D || ph[i + 1] == 0x35 || ph[i + 1] == 0x3D)) {
                memcpy(&gva, ph + i + 2, 4);
            } else if (ph[i] == 0xE9) {
                /* Follow detour stub (e.g. .ztk hook wrapping `mov [IMAGE_DIALOG_BUTTON], eax`) */
                const uint8_t *dst = (const uint8_t *)follow_rel32_call(ph + i);
                if (dst && !IsBadReadPtr(dst, 6)) {
                    if (dst[0] == 0xA3) {
                        memcpy(&gva, dst + 1, 4);
                    } else if (dst[0] == 0x89 &&
                               (dst[1] == 0x0D || dst[1] == 0x15 || dst[1] == 0x1D ||
                                dst[1] == 0x2D || dst[1] == 0x35 || dst[1] == 0x3D)) {
                        memcpy(&gva, dst + 2, 4);
                    }
                }
            }
            if (gva && (!pe.data_lo || ((uintptr_t)gva >= pe.data_lo && (uintptr_t)gva + sizeof(void *) <= pe.data_hi))) {
                return (void **)(uintptr_t)gva;
            }
        }
    }
    return NULL;
}

/* ------------------------------ XML Pre-Parser ------------------------------ */

static int extract_xml_attr(const char *tag_start, const char *tag_end, const char *attr_name, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!tag_start || !tag_end || tag_end <= tag_start || !attr_name) return 0;

    size_t alen = strlen(attr_name);
    const char *p = tag_start;
    while (p < tag_end) {
        while (p < tag_end && isspace((unsigned char)*p)) p++;
        if (p >= tag_end) break;

        const char *kstart = p;
        while (p < tag_end && !isspace((unsigned char)*p) && *p != '=' && *p != '>' && *p != '/') p++;
        size_t klen = (size_t)(p - kstart);

        while (p < tag_end && isspace((unsigned char)*p)) p++;
        if (p < tag_end && *p == '=') {
            p++;
            while (p < tag_end && isspace((unsigned char)*p)) p++;
            if (p < tag_end && (*p == '"' || *p == '\'')) {
                char q = *p++;
                const char *vstart = p;
                while (p < tag_end && *p != q) p++;
                size_t vlen = (size_t)(p - vstart);
                if (p < tag_end && *p == q) p++;

                if (klen == alen && _strnicmp(kstart, attr_name, alen) == 0) {
                    if (vlen >= cap) vlen = cap - 1;
                    memcpy(out, vstart, vlen);
                    out[vlen] = '\0';
                    return 1;
                }
            }
        } else {
            if (p == kstart) p++;
        }
    }
    return 0;
}

static void split_csv_slots(const char *csv, char out_slots[][ZEA_ID_LEN], int max_slots, int *out_count, int norm_lower)
{
    int cnt = 0;
    const char *p = csv ? csv : "";
    while (cnt < max_slots) {
        const char *comma = strchr(p, ',');
        size_t len = comma ? (size_t)(comma - p) : strlen(p);
        char tmp[ZEA_ID_LEN];
        if (len >= sizeof(tmp)) len = sizeof(tmp) - 1;
        memcpy(tmp, p, len);
        tmp[len] = '\0';
        if (norm_lower) norm_id_lower(tmp, out_slots[cnt], ZEA_ID_LEN);
        else trim_copy(tmp, out_slots[cnt], ZEA_ID_LEN);
        cnt++;
        if (!comma) break;
        p = comma + 1;
    }
    if (out_count) *out_count = cnt;
}

static char *load_levels_xml_text(size_t *out_len)
{
    char path[MAX_PATH] = {0};
    char gdir[MAX_PATH] = {0};
    FILE *f = NULL;
    if (zuma_get_game_dir(gdir, MAX_PATH) && gdir[0]) {
        snprintf(path, sizeof(path), "%s\\levels\\levels.xml", gdir);
        f = fopen(path, "rb");
    }
    if (!f) f = fopen("levels\\levels.xml", "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 8 * 1024 * 1024) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)sz + 1u);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[rd] = '\0';
    if (out_len) *out_len = rd;
    return buf;
}

static int is_stage_prog_tag(const char *ts, size_t tlen)
{
    if (!ts || tlen < 16) return 0;
    if (_strnicmp(ts, "StageProgression", 16) != 0) return 0;
    if (tlen == 16) return 1;
    if (tlen > 18) return 0;
    for (size_t i = 16; i < tlen; ++i) {
        if (!isdigit((unsigned char)ts[i])) return 0;
    }
    return 1;
}

static void parse_extra_adv_xml_locked(void)
{
    if (g_xml_parsed) return;
    g_xml_parsed = 1;

    size_t xml_len = 0;
    char *buf = load_levels_xml_text(&xml_len);
    if (!buf) {
        zea_log("levels/levels.xml not found for metadata pre-parse");
        return;
    }

    /* Detect whether <AdventureMode>...</AdventureMode> wrapper exists (skipping comments). */
    int has_adv_wrapper = 0;
    {
        const char *s = buf;
        while (*s) {
            const char *lt = strchr(s, '<');
            if (!lt) break;
            if (strncmp(lt, "<!--", 4) == 0) {
                const char *ce = strstr(lt + 4, "-->");
                s = ce ? (ce + 3) : (lt + 4);
                continue;
            }
            const char *gt = strchr(lt + 1, '>');
            if (!gt) break;
            const char *ts = lt + 1;
            while (ts < gt && isspace((unsigned char)*ts)) ts++;
            const char *te = ts;
            while (te < gt && !isspace((unsigned char)*te) && *te != '/' && *te != '>') te++;
            if ((size_t)(te - ts) == 13 && _strnicmp(ts, "AdventureMode", 13) == 0) {
                has_adv_wrapper = 1;
                break;
            }
            s = gt + 1;
        }
    }

    int in_adv_wrapper = has_adv_wrapper ? 0 : 1;
    const char *p = buf;
    while (*p && g_adv_count < ZEA_MAX_ADVS) {
        const char *lt = strchr(p, '<');
        if (!lt) break;
        if (strncmp(lt, "<!--", 4) == 0) {
            const char *ce = strstr(lt + 4, "-->");
            p = ce ? (ce + 3) : (lt + 4);
            continue;
        }
        const char *gt = strchr(lt + 1, '>');
        if (!gt) break;
        p = gt + 1;

        const char *ts = lt + 1;
        while (ts < gt && isspace((unsigned char)*ts)) ts++;
        if (ts >= gt || *ts == '?' || *ts == '!') continue;

        int is_close = 0;
        if (*ts == '/') {
            is_close = 1;
            ts++;
            while (ts < gt && isspace((unsigned char)*ts)) ts++;
        }

        const char *te = ts;
        while (te < gt && !isspace((unsigned char)*te) && *te != '/' && *te != '>') te++;
        size_t tlen = (size_t)(te - ts);

        if (has_adv_wrapper && tlen == 13 && _strnicmp(ts, "AdventureMode", 13) == 0) {
            in_adv_wrapper = is_close ? 0 : 1;
            continue;
        }
        if (is_close || !in_adv_wrapper) continue;
        if (!is_stage_prog_tag(ts, tlen)) continue;

        ZeaAdvDef *def = &g_advs[g_adv_count];
        memset(def, 0, sizeof(*def));

        char raw_id[ZEA_ID_LEN] = {0};
        char raw_name[ZEA_NAME_LEN] = {0};
        extract_xml_attr(te, gt, "id", raw_id, sizeof(raw_id));
        extract_xml_attr(te, gt, "name", raw_name, sizeof(raw_name));

        if (g_adv_count == 0) {
            def->id[0] = '\0'; /* keep primary Normal save/highscore 100% vanilla-compatible */
            trim_copy(raw_name, def->name, sizeof(def->name));
            if (!def->name[0]) safe_copy(def->name, sizeof(def->name), "Normal");
            to_upper_copy(def->name, def->upper_name, sizeof(def->upper_name));
        } else {
            norm_id_lower(raw_id, def->id, sizeof(def->id));
            if (!def->id[0]) {
                snprintf(def->id, sizeof(def->id), "extra%d", g_adv_count);
            }
            trim_copy(raw_name, def->name, sizeof(def->name));
            if (!def->name[0]) {
                safe_copy(def->name, sizeof(def->name), def->id);
            }
            to_upper_copy(def->name, def->upper_name, sizeof(def->upper_name));
        }

        for (int st = 1; st <= ZEA_MAX_STAGES; st++) {
            char skey[16], vkey[16];
            char sbuf[1024] = {0}, vbuf[1024] = {0};
            snprintf(skey, sizeof(skey), "stage%d", st);
            snprintf(vkey, sizeof(vkey), "var%d", st);
            int sidx = st - 1;
            if (extract_xml_attr(te, gt, skey, sbuf, sizeof(sbuf)) && sbuf[0]) {
                int sc = 0;
                split_csv_slots(sbuf, def->stage_boards[sidx], ZEA_MAX_STAGE_SLOTS, &sc, 0);
                def->stage_counts[sidx] = sc;
                if (extract_xml_attr(te, gt, vkey, vbuf, sizeof(vbuf)) && vbuf[0]) {
                    int vc = 0;
                    split_csv_slots(vbuf, def->stage_vars[sidx], ZEA_MAX_STAGE_SLOTS, &vc, 1);
                }
            }
        }

        zea_log("Parsed %.*s[%d] (wrapper=%d): id='%s' name='%s' stage1_cnt=%d",
                (int)tlen, ts, g_adv_count, has_adv_wrapper, def->id, def->name, def->stage_counts[0]);
        g_adv_count++;
    }

    free(buf);
    zea_log("XML metadata ready: wrapper=%d total=%d (%d extra adventure(s))",
            has_adv_wrapper, g_adv_count, g_adv_count > 1 ? g_adv_count - 1 : 0);
}

/* ------------------------------ Profile / INI Persistence ------------------------------ */

static void get_extraadv_ini_path(char *out, size_t cap)
{
    if (!out || cap < 24) return;
    out[0] = '\0';
    char dir[MAX_PATH] = {0};
    if (zuma_get_game_dir(dir, MAX_PATH) && dir[0]) {
        char udir[MAX_PATH];
        snprintf(udir, sizeof(udir), "%s\\userdata", dir);
        CreateDirectoryA(udir, NULL);
        snprintf(out, cap, "%s\\userdata\\extraadv.ini", dir);
        return;
    }
    CreateDirectoryA("userdata", NULL);
    safe_copy(out, cap, "userdata\\extraadv.ini");
}

static void get_raw_profile_name(const void *pProf, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!pProf || IsBadReadPtr(pProf, 0x1C)) {
        safe_copy(out, cap, "Default");
        return;
    }
    uint32_t len = 0;
    const char *s = zuma_stdstr_cstr(pProf, &len);
    if (!s || len == 0 || IsBadReadPtr(s, len)) {
        safe_copy(out, cap, "Default");
        return;
    }
    if (len >= cap) len = (uint32_t)(cap - 1);
    memcpy(out, s, len);
    out[len] = '\0';
}

static void sanitize_profile_name(const void *pProf, char *out, size_t cap)
{
    char raw[64];
    get_raw_profile_name(pProf, raw, sizeof(raw));
    size_t i = 0;
    for (; raw[i] && i + 1 < cap; i++) {
        unsigned char c = (unsigned char)raw[i];
        out[i] = isalnum(c) ? raw[i] : '_';
    }
    out[i] = '\0';
    if (!out[0]) safe_copy(out, cap, "Default");
}

static int is_devtester(const void *pProf)
{
    char raw[64];
    get_raw_profile_name(pProf, raw, sizeof(raw));
    return (_stricmp(raw, "DevTester") == 0) ? 1 : 0;
}

static void flush_extra_progress_locked(int idx, const void *pProf)
{
    if (idx <= 0 || idx >= g_adv_count || !pProf || IsBadReadPtr(pProf, 0x40)) return;
    if (is_devtester(pProf)) return;

    char ini[MAX_PATH], prof[64], k_st[96], k_lv[96], k_wn[96], val[32];
    get_extraadv_ini_path(ini, sizeof(ini));
    sanitize_profile_name(pProf, prof, sizeof(prof));

    int32_t max_stage = *(const int32_t *)((const uint8_t *)pProf + 0x30);
    int32_t max_level = *(const int32_t *)((const uint8_t *)pProf + 0x34);
    uint8_t has_won   = *(const uint8_t *)((const uint8_t *)pProf + 0x39);

    snprintf(k_st, sizeof(k_st), "%s_MaxStage", prof);
    snprintf(k_lv, sizeof(k_lv), "%s_MaxLevel", prof);
    snprintf(k_wn, sizeof(k_wn), "%s_HasWon",   prof);

    snprintf(val, sizeof(val), "%d", (int)max_stage);
    WritePrivateProfileStringA(g_advs[idx].id, k_st, val, ini);
    snprintf(val, sizeof(val), "%d", (int)max_level);
    WritePrivateProfileStringA(g_advs[idx].id, k_lv, val, ini);
    snprintf(val, sizeof(val), "%u", (unsigned)(has_won ? 1 : 0));
    WritePrivateProfileStringA(g_advs[idx].id, k_wn, val, ini);
}

static void load_extra_progress_locked(int idx, const void *pProf, int32_t *out_st, int32_t *out_lv, uint8_t *out_won)
{
    *out_st = 0;
    *out_lv = 0;
    *out_won = 0;
    if (idx <= 0 || idx >= g_adv_count || !pProf) return;
    if (is_devtester(pProf)) {
        *out_st = 12;
        *out_lv = 99;
        *out_won = 1;
        return;
    }

    char ini[MAX_PATH], prof[64], k_st[96], k_lv[96], k_wn[96];
    get_extraadv_ini_path(ini, sizeof(ini));
    sanitize_profile_name(pProf, prof, sizeof(prof));
    snprintf(k_st, sizeof(k_st), "%s_MaxStage", prof);
    snprintf(k_lv, sizeof(k_lv), "%s_MaxLevel", prof);
    snprintf(k_wn, sizeof(k_wn), "%s_HasWon",   prof);

    *out_st  = (int32_t)GetPrivateProfileIntA(g_advs[idx].id, k_st, 0, ini);
    *out_lv  = (int32_t)GetPrivateProfileIntA(g_advs[idx].id, k_lv, 0, ini);
    *out_won = (uint8_t)(GetPrivateProfileIntA(g_advs[idx].id, k_wn, 0, ini) ? 1 : 0);
}

static void apply_stages_vec_locked(int idx)
{
    if (!g_level_mgr || !g_has_normal_vec) return;
    if (IsBadWritePtr((uint8_t *)g_level_mgr + g_mstages_first_off, 12)) return;
    if (idx == 0) {
        memcpy((uint8_t *)g_level_mgr + g_mstages_first_off, &g_normal_stages_vec, 12);
    } else if (idx > 0 && idx < g_adv_count && g_advs[idx].has_vec) {
        memcpy((uint8_t *)g_level_mgr + g_mstages_first_off, &g_advs[idx].stages_vec, 12);
    }
}

static int select_adventure_internal(int idx)
{
    ensure_cs();
    EnterCriticalSection(&g_cs);
    parse_extra_adv_xml_locked();

    if (idx < 0 || idx >= g_adv_count) {
        LeaveCriticalSection(&g_cs);
        return 0;
    }
    if (idx > 0 && !g_advs[idx].has_vec) {
        zea_log("ZEA_SelectAdventure(%d): stages_vec missing for '%s'", idx, g_advs[idx].id);
        LeaveCriticalSection(&g_cs);
        return 0;
    }

    void *app = (g_ppApp && !IsBadReadPtr(g_ppApp, sizeof(void *))) ? *g_ppApp : NULL;
    void *pProf = app ? zhu_app_profile(app) : NULL;

    int cur = (int)g_active_adv_idx;
    if (idx == cur) {
        apply_stages_vec_locked(idx);
        LeaveCriticalSection(&g_cs);
        return 1;
    }

    /* Leaving an Extra Adventure */
    if (cur > 0) {
        if (pProf && !IsBadWritePtr(pProf, 0x40)) {
            flush_extra_progress_locked(cur, pProf);
            if (g_has_saved_normal_prof && pProf == g_saved_normal_prof_ptr) {
                *(int32_t *)((uint8_t *)pProf + 0x30) = g_saved_normal_max_stage;
                *(int32_t *)((uint8_t *)pProf + 0x34) = g_saved_normal_max_level;
                *(uint8_t *)((uint8_t *)pProf + 0x39) = g_saved_normal_has_won;
            }
        }
        g_has_saved_normal_prof = 0;
        g_saved_normal_prof_ptr = NULL;
    }

    /* Entering an Extra Adventure */
    if (idx > 0 && pProf && !IsBadWritePtr(pProf, 0x40)) {
        g_saved_normal_prof_ptr  = pProf;
        g_saved_normal_max_stage = *(const int32_t *)((const uint8_t *)pProf + 0x30);
        g_saved_normal_max_level = *(const int32_t *)((const uint8_t *)pProf + 0x34);
        g_saved_normal_has_won   = *(const uint8_t *)((const uint8_t *)pProf + 0x39);
        g_has_saved_normal_prof  = 1;

        int32_t ex_st = 0, ex_lv = 0;
        uint8_t ex_won = 0;
        load_extra_progress_locked(idx, pProf, &ex_st, &ex_lv, &ex_won);
        *(int32_t *)((uint8_t *)pProf + 0x30) = ex_st;
        *(int32_t *)((uint8_t *)pProf + 0x34) = ex_lv;
        *(uint8_t *)((uint8_t *)pProf + 0x39) = ex_won;
    }

    apply_stages_vec_locked(idx);
    InterlockedExchange(&g_active_adv_idx, (LONG)idx);
    zea_log("Switched adventure: %d -> %d ('%s')", cur, idx, idx > 0 ? g_advs[idx].id : "normal");

    LeaveCriticalSection(&g_cs);
    return 1;
}

/* ------------------------------ Engine Hook Detours ------------------------------ */

static uint8_t __attribute__((thiscall)) hk_ParseStage(void *levelMgr, void *pXmlElem, int stageIdx)
{
    if (!levelMgr || !g_origParseStage) return 0;

    ensure_cs();
    EnterCriticalSection(&g_cs);
    parse_extra_adv_xml_locked();

    uint8_t *vec_ptr = (uint8_t *)levelMgr + g_mstages_first_off;
    void *myfirst = *(void **)vec_ptr;

    /* Reset capture state on a fresh LevelParser::DoParseLevels invocation */
    if (levelMgr != g_level_mgr || (stageIdx == 0 && myfirst == NULL)) {
        g_level_mgr = levelMgr;
        g_parse_prog_count = 0;
        g_capturing_extra_idx = 0;
        g_has_normal_vec = 0;
        memset(&g_normal_stages_vec, 0, sizeof(g_normal_stages_vec));
    }

    if (stageIdx == 0 && g_parse_prog_count >= 1) {
        if (!g_has_normal_vec) {
            memcpy(&g_normal_stages_vec, vec_ptr, 12);
            g_has_normal_vec = 1;
        }
        /* Clear vector header so Zuma allocates a brand-new stage list via its own heap */
        memset(vec_ptr, 0, 12);
        g_capturing_extra_idx = g_parse_prog_count;
    }
    int cap_idx = g_capturing_extra_idx;
    LeaveCriticalSection(&g_cs);

    uint8_t ok = g_origParseStage(levelMgr, pXmlElem, stageIdx);

    EnterCriticalSection(&g_cs);
    if (!ok) {
        if (cap_idx > 0 && g_has_normal_vec) {
            memcpy(vec_ptr, &g_normal_stages_vec, 12);
            g_capturing_extra_idx = 0;
        }
        zea_log("ParseStage failed (prog=%d stage=%d)", cap_idx, stageIdx);
        LeaveCriticalSection(&g_cs);
        return 0;
    }

    if (stageIdx == ZEA_MAX_STAGES - 1) {
        if (cap_idx == 0) {
            memcpy(&g_normal_stages_vec, vec_ptr, 12);
            g_has_normal_vec = 1;
            g_parse_prog_count = 1;
            uintptr_t b = 0, e = 0;
            memcpy(&b, &g_normal_stages_vec.raw[0], 4);
            memcpy(&e, &g_normal_stages_vec.raw[4], 4);
            zea_log("Captured Normal StageProgression vector: %u stages", (unsigned)((e >= b) ? (e - b) / 16u : 0u));
        } else {
            if (cap_idx < g_adv_count) {
                memcpy(&g_advs[cap_idx].stages_vec, vec_ptr, 12);
                g_advs[cap_idx].has_vec = 1;
                uintptr_t b = 0, e = 0;
                memcpy(&b, &g_advs[cap_idx].stages_vec.raw[0], 4);
                memcpy(&e, &g_advs[cap_idx].stages_vec.raw[4], 4);
                zea_log("Captured Extra StageProgression[%d] '%s': %u stages",
                        cap_idx, g_advs[cap_idx].id, (unsigned)((e >= b) ? (e - b) / 16u : 0u));
            }
            /* Restore Normal BEFORE DoParseLevels calls BuildBoardProgression! */
            if (g_has_normal_vec) {
                memcpy(vec_ptr, &g_normal_stages_vec, 12);
            }
            g_parse_prog_count = cap_idx + 1;
            g_capturing_extra_idx = 0;
        }
    }
    LeaveCriticalSection(&g_cs);
    return ok;
}

static void *__cdecl hk_GetSaveGameName(void *out_std_str, int isPractice, int userId)
{
    int idx = (int)g_active_adv_idx;
    if (idx > 0 && idx < g_adv_count && (isPractice & 0xFF) == 0 && g_fnStrFormat) {
        char prefix[80];
        snprintf(prefix, sizeof(prefix), "adv_%s_", g_advs[idx].id);
        g_fnStrFormat(out_std_str, "userdata/%s%d.sav", prefix, userId);
        return out_std_str;
    }
    return g_origGetSaveGameName ? g_origGetSaveGameName(out_std_str, isPractice, userId) : out_std_str;
}

static int is_adventure_hs_key(const void *pTypeStr)
{
    if (!pTypeStr || IsBadReadPtr(pTypeStr, 0x1C)) return 0;
    uint32_t len = 0;
    const char *s = zuma_stdstr_cstr(pTypeStr, &len);
    if (!s || len != 9 || IsBadReadPtr(s, 9)) return 0;
    return (_strnicmp(s, "adventure", 9) == 0) ? 1 : 0;
}

static void *__attribute__((thiscall)) hk_GetHighScores(void *mgr, const void *pTypeStr)
{
    int idx = (int)g_active_adv_idx;
    if (idx > 0 && idx < g_adv_count && is_adventure_hs_key(pTypeStr)) {
        char key[80];
        snprintf(key, sizeof(key), "adventure_%s", g_advs[idx].id);
        ZHU_MsvcString ms;
        zhu_init_temp_msvc_string(&ms, key);
        return g_origGetHighScores ? g_origGetHighScores(mgr, &ms) : NULL;
    }
    return g_origGetHighScores ? g_origGetHighScores(mgr, pTypeStr) : NULL;
}

static uint8_t __attribute__((thiscall)) hk_AddHighScore(void *mgr, const void *pTypeStr, const void *pEntry, int save)
{
    int idx = (int)g_active_adv_idx;
    if (idx > 0 && idx < g_adv_count && is_adventure_hs_key(pTypeStr)) {
        char key[80];
        snprintf(key, sizeof(key), "adventure_%s", g_advs[idx].id);
        ZHU_MsvcString ms;
        zhu_init_temp_msvc_string(&ms, key);
        return g_origAddHighScore ? g_origAddHighScore(mgr, &ms, pEntry, save) : 0;
    }
    return g_origAddHighScore ? g_origAddHighScore(mgr, pTypeStr, pEntry, save) : 0;
}

static void __attribute__((thiscall)) hk_SaveDetails(void *pProf)
{
    int idx = (int)g_active_adv_idx;
    if (idx > 0 && idx < g_adv_count && g_has_saved_normal_prof && pProf == g_saved_normal_prof_ptr &&
        pProf && !IsBadWritePtr(pProf, 0x40)) {
        ensure_cs();
        EnterCriticalSection(&g_cs);
        flush_extra_progress_locked(idx, pProf);

        int32_t ex_st  = *(const int32_t *)((const uint8_t *)pProf + 0x30);
        int32_t ex_lv  = *(const int32_t *)((const uint8_t *)pProf + 0x34);
        uint8_t ex_won = *(const uint8_t *)((const uint8_t *)pProf + 0x39);

        *(int32_t *)((uint8_t *)pProf + 0x30) = g_saved_normal_max_stage;
        *(int32_t *)((uint8_t *)pProf + 0x34) = g_saved_normal_max_level;
        *(uint8_t *)((uint8_t *)pProf + 0x39) = g_saved_normal_has_won;
        LeaveCriticalSection(&g_cs);

        if (g_origSaveDetails) g_origSaveDetails(pProf);

        *(int32_t *)((uint8_t *)pProf + 0x30) = ex_st;
        *(int32_t *)((uint8_t *)pProf + 0x34) = ex_lv;
        *(uint8_t *)((uint8_t *)pProf + 0x39) = ex_won;
        return;
    }
    if (g_origSaveDetails) g_origSaveDetails(pProf);
}

/* ------------------------------ Rendering & Input Helpers ------------------------------ */

static void *get_live_mm(void *app)
{
    if (!app || IsBadReadPtr(app, 0x10u)) return NULL;
    size_t off = zuma_abi_is_vc80() ? (0x5DCu + zuma_abi_app_bias()) : 0x5E8u;
    if (IsBadReadPtr((const uint8_t *)app + off, sizeof(void *))) return NULL;
    return *(void * const *)((const uint8_t *)app + off);
}

static void *get_live_adv(void *app)
{
    if (!app || IsBadReadPtr(app, 0x10u)) return NULL;
    size_t off = zuma_abi_is_vc80() ? (0x5E4u + zuma_abi_app_bias()) : 0x5F0u;
    if (IsBadReadPtr((const uint8_t *)app + off, sizeof(void *))) return NULL;
    return *(void * const *)((const uint8_t *)app + off);
}

static void mark_dirty(void *w)
{
    if (!w || IsBadReadPtr(w, sizeof(void *))) return;
    size_t slot = zuma_abi_is_vc80() ? (0x4Cu / 4u) : (0xACu / 4u);
    void **vt = *(void ***)w;
    if (!vt || IsBadReadPtr(vt, (slot + 1u) * sizeof(void *))) return;
    ZeaMarkDirtyFn fn = (ZeaMarkDirtyFn)(uintptr_t)vt[slot];
    if (fn && !IsBadCodePtr((FARPROC)(uintptr_t)fn)) fn(w);
}

static void play_button_click(void *app)
{
    if (!app || !g_pSoundButton1 || IsBadReadPtr(g_pSoundButton1, sizeof(int))) return;
    int sid = *g_pSoundButton1;
    if (sid < 0 || sid > 4096) return;
    void **vt = *(void ***)app;
    size_t slot = zuma_abi_is_vc80() ? (0xD8u / 4u) : (0x9Cu / 4u);
    if (!vt || IsBadReadPtr(vt + slot, sizeof(void *))) return;
    ZeaPlaySampleFn fn = (ZeaPlaySampleFn)(uintptr_t)vt[slot];
    if (fn && !IsBadCodePtr((FARPROC)(uintptr_t)fn)) fn(app, sid);
}

static void *pick_cancun_font(void)
{
    if (g_ppFont10Outline && *g_ppFont10Outline && !IsBadReadPtr(*g_ppFont10Outline, sizeof(void *))) {
        return *g_ppFont10Outline;
    }
    if (g_ppFont10 && *g_ppFont10 && !IsBadReadPtr(*g_ppFont10, sizeof(void *))) {
        return *g_ppFont10;
    }
    if (g_ppFont12 && *g_ppFont12 && !IsBadReadPtr(*g_ppFont12, sizeof(void *))) {
        return *g_ppFont12;
    }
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

static int font_height(void *font)
{
    if (!font || IsBadReadPtr(font, sizeof(void *))) return 12;
    void **vt = *(void ***)font;
    if (!vt || IsBadCodePtr((FARPROC)(uintptr_t)vt[0x10 / 4])) return 12;
    typedef int (__attribute__((thiscall)) *HFn)(void *);
    int h = ((HFn)vt[0x10 / 4])(font);
    return (h > 4 && h < 80) ? h : 12;
}

static int font_ascent(void *font)
{
    if (!font || IsBadReadPtr(font, sizeof(void *))) return 12;
    void **vt = *(void ***)font;
    if (!vt || IsBadCodePtr((FARPROC)(uintptr_t)vt[0x04 / 4])) return font_height(font);
    typedef int (__attribute__((thiscall)) *AFn)(void *);
    int a = ((AFn)vt[0x04 / 4])(font);
    return (a >= 6 && a <= 60) ? a : 12;
}

static int measure_dialog_btn_pill_mid_y(void *btn_img, int draw_h)
{
    static void *s_last_img = NULL;
    static int s_last_mid_y = 0;
    static int s_last_ih = 0;
    if (btn_img && !IsBadReadPtr(btn_img, zhu_img_min_bytes())) {
        int iw = zhu_img_width(btn_img);
        int ih = zhu_img_height(btn_img);
        if (iw >= 12 && ih >= 8) {
            if (btn_img == s_last_img && ih == s_last_ih && s_last_mid_y > 0) {
                return (s_last_mid_y * draw_h) / ih;
            }
            const uint32_t *bits = zhu_img_get_bits(btn_img);
            int cell_w = iw / 3;
            int x0 = cell_w / 4;
            int x1 = (cell_w * 3) / 4;
            if (bits && x1 > x0) {
                int span = x1 - x0;
                int thresh = span / 3;
                if (thresh < 1) thresh = 1;
                int y_top = -1, y_bot = -1;
                for (int y = 0; y < ih; y++) {
                    int cnt = 0;
                    const uint32_t *row = bits + (size_t)y * (size_t)iw;
                    for (int x = x0; x < x1; x++) {
                        if (((row[x] >> 24) & 0xFFu) >= 180u) cnt++;
                    }
                    if (cnt >= thresh) {
                        if (y_top < 0) y_top = y;
                        y_bot = y;
                    }
                }
                if (y_top >= 0 && y_bot >= y_top) {
                    s_last_img = btn_img;
                    s_last_ih = ih;
                    s_last_mid_y = (y_top + y_bot) / 2;
                    return (s_last_mid_y * draw_h) / ih;
                }
            }
        }
    }
    return (draw_h * 18) / 48;
}

static void draw_str_shadow(void *g, void *font, const char *txt, int x, int y, uint32_t rgb, int alpha)
{
    if (!g || !font || !txt || !txt[0] || !g_fnSetFont || !g_fnSetColor || !g_fnDrawString) return;
    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, txt);
    g_fnSetFont(g, font);

    int sh_col[4] = { 0x10, 0x08, 0x00, alpha };
    g_fnSetColor(g, sh_col);
    g_fnDrawString(g, &ms, x + 1, y + 1);

    int col[4] = { (int)((rgb >> 16) & 0xFFu), (int)((rgb >> 8) & 0xFFu), (int)(rgb & 0xFFu), alpha };
    g_fnSetColor(g, col);
    g_fnDrawString(g, &ms, x, y);
}

static int patch_vtable_slot(void **vt, size_t slot, void ***out_slot, void **out_orig, void *detour, const char *name);
static void open_adventure_mode_dialog(void *app);

static void zea_init_msvc_str(uint8_t *buf, const char *s)
{
    memset(buf, 0, 28);
    *(uint32_t *)(buf + 0x18) = 15u; /* _Myres = 15 (SSO) */
    if (!s) s = "";
    size_t len = strlen(s);
    if (g_fnStrAssign) {
        g_fnStrAssign(buf, s, len);
    } else {
        if (len > 15u) len = 15u;
        memcpy(buf + 0x04, s, len);
        buf[0x04 + len] = '\0';
        *(uint32_t *)(buf + 0x14) = (uint32_t)len;
    }
}

static void zea_free_msvc_str(uint8_t *buf)
{
    uint32_t cap = *(const uint32_t *)(buf + 0x18);
    if (cap >= 16u && g_fnFree) {
        void *heap = *(void * const *)(buf + 0x04);
        if (heap) g_fnFree(heap);
    }
    memset(buf, 0, 28);
    *(uint32_t *)(buf + 0x18) = 15u;
}

static void *pick_dialog_btn_font(void);

static const char *get_adv_btn_label(int i)
{
    if (i < 0 || i >= g_adv_count) return "";
    return (g_advs[i].upper_name[0]) ? g_advs[i].upper_name : ((i == 0) ? "NORMAL" : g_advs[i].id);
}

static int measure_adv_btn_pref_w(void *font, int i, int span_w)
{
    const char *label = get_adv_btn_label(i);
    int tw = (font && label && label[0]) ? font_str_w(font, label) : ((int)strlen(label) * 9);
    int w = tw + 38;
    if (w < 88) w = 88;
    if (w > span_w) w = span_w;
    return w;
}

static void pack_adaptive_rows(void *font, int count, int span_w, int gap_x,
                               int *pref_w, int *row_start, int *row_count, int *out_rows)
{
    int r = 0, cur_start = 0, cur_cnt = 0, cur_w = 0;
    for (int i = 0; i < count; i++) {
        int bw = measure_adv_btn_pref_w(font, i, span_w);
        pref_w[i] = bw;
        int need = (cur_cnt == 0) ? bw : (cur_w + gap_x + bw);
        if (cur_cnt > 0 && need > span_w) {
            row_start[r] = cur_start;
            row_count[r] = cur_cnt;
            r++;
            cur_start = i;
            cur_cnt = 1;
            cur_w = bw;
        } else {
            cur_cnt++;
            cur_w = need;
        }
    }
    if (cur_cnt > 0) {
        row_start[r] = cur_start;
        row_count[r] = cur_cnt;
        r++;
    }
    *out_rows = r;
}

static int compute_dlg_button_rects(void *dlg, ZeaRect *out_rects, int max_out)
{
    if (!dlg || !out_rects || g_adv_count <= 0 || max_out <= 0) return 0;
    const int vc80 = zuma_abi_is_vc80();
    const uint32_t w_off = vc80 ? 0x38u : 0x10u;
    const uint32_t h_off = vc80 ? 0x3Cu : 0x14u;
    if (IsBadReadPtr(dlg, h_off + 4u)) return 0;

    int dlg_w = *(const int *)((const uint8_t *)dlg + w_off);
    int dlg_h = *(const int *)((const uint8_t *)dlg + h_off);
    if (dlg_w < 160 || dlg_h < 100) return 0;

    int count = (g_adv_count < max_out) ? g_adv_count : max_out;
    if (count > ZEA_MAX_ADVS) count = ZEA_MAX_ADVS;
    /* Match native Cancel footer button inner horizontal margin */
    int margin_x = 34;
    int gap_x = 8;
    int gap_y = 4;
    int span_w = dlg_w - 2 * margin_x;
    if (span_w < 160) { margin_x = 20; span_w = dlg_w - 40; }

    int btn_h = 48; /* Exact 1:1 native IMAGE_DIALOG_BUTTON cell height */
    int pref_w[ZEA_MAX_ADVS], row_start[ZEA_MAX_ADVS], row_count[ZEA_MAX_ADVS];
    int rows = 0;
    pack_adaptive_rows(pick_dialog_btn_font(), count, span_w, gap_x, pref_w, row_start, row_count, &rows);
    if (rows <= 0) return 0;
    int total_h = rows * btn_h + (rows - 1) * gap_y;

    /* Center row(s) cleanly between "Choose your Adventure mode:" and the Cancel footer button */
    int top_limit = 96;
    int bot_limit = dlg_h - 68;
    int start_y = top_limit + (bot_limit - top_limit - total_h) / 2;
    if (start_y < 90) start_y = 90;

    for (int r = 0; r < rows; r++) {
        int s = row_start[r];
        int k = row_count[r];
        int sum_w = 0;
        for (int j = 0; j < k; j++) {
            sum_w += pref_w[s + j];
            if (j > 0) sum_w += gap_x;
        }
        int rx = (dlg_w - sum_w) / 2;
        int ry = start_y + r * (btn_h + gap_y);
        for (int j = 0; j < k; j++) {
            int idx = s + j;
            out_rects[idx].x = rx;
            out_rects[idx].y = ry;
            out_rects[idx].w = pref_w[idx];
            out_rects[idx].h = btn_h;
            rx += pref_w[idx] + gap_x;
        }
    }
    return count;
}

static int hit_test_dlg_mode_btn(void *dlg, int x, int y)
{
    ZeaRect rects[ZEA_MAX_ADVS];
    int n = compute_dlg_button_rects(dlg, rects, ZEA_MAX_ADVS);
    for (int i = 0; i < n; i++) {
        if (x >= rects[i].x && x < rects[i].x + rects[i].w &&
            y >= rects[i].y && y < rects[i].y + 36) {
            return i;
        }
    }
    return -1;
}

static void draw_3slice_dialog_button(void *g, void *img, int dx, int dy, int dw, int dh, int col)
{
    if (!g || !img || !g_fnDrawImgStretch || IsBadReadPtr(img, zhu_img_min_bytes())) return;
    int iw = zhu_img_width(img);
    int ih = zhu_img_height(img);
    if (iw < 12 || ih < 8) return;

    int cell_w = iw / 3;
    if (cell_w < 12) return;
    if (col < 0) col = 0;
    if (col > 2) col = 2;
    int sx0 = col * cell_w;

    int src_cap_l = (cell_w * 28) / 120;
    int src_cap_r = (cell_w * 32) / 120;
    if (src_cap_l < 4) src_cap_l = 4;
    if (src_cap_r < 4) src_cap_r = 4;
    int src_mid_w = cell_w - src_cap_l - src_cap_r;
    if (src_mid_w < 4) return;

    int dst_cap_l = (src_cap_l * dh) / ih;
    int dst_cap_r = (src_cap_r * dh) / ih;
    if (dst_cap_l + dst_cap_r >= dw - 4) {
        dst_cap_l = dw / 3;
        dst_cap_r = dw / 3;
    }
    int dst_mid_w = dw - dst_cap_l - dst_cap_r;

    int dst1[4] = { dx, dy, dst_cap_l, dh };
    int src1[4] = { sx0, 0, src_cap_l, ih };
    g_fnDrawImgStretch(g, img, dst1, src1);

    if (dst_mid_w > 0) {
        int dst2[4] = { dx + dst_cap_l, dy, dst_mid_w, dh };
        int src2[4] = { sx0 + src_cap_l, 0, src_mid_w, ih };
        g_fnDrawImgStretch(g, img, dst2, src2);
    }

    int dst3[4] = { dx + dst_cap_l + dst_mid_w, dy, dst_cap_r, dh };
    int src3[4] = { sx0 + src_cap_l + src_mid_w, 0, src_cap_r, ih };
    g_fnDrawImgStretch(g, img, dst3, src3);
}

static void *pick_dialog_btn_font(void)
{
    if (g_ppFontDialog && *g_ppFontDialog && !IsBadReadPtr(*g_ppFontDialog, sizeof(void *))) {
        return *g_ppFontDialog;
    }
    return pick_cancun_font();
}

static void dismiss_active_adv_dlg(void *dlg)
{
    if (!dlg) return;
    const uint32_t wb = zuma_abi_widget_bias();
    g_active_adv_dlg = NULL;
    g_dlg_hover_idx = -1;
    g_dlg_down_idx = -1;

    if (!IsBadReadPtr((uint8_t *)dlg + 0x58u + wb, sizeof(void *))) {
        void **bvt = *(void ***)((uint8_t *)dlg + 0x58u + wb);
        if (bvt && !IsBadReadPtr(bvt + 2, sizeof(void *))) {
            ZeaButtonDepressFn fn = g_origDlgButtonDepress
                ? g_origDlgButtonDepress
                : (ZeaButtonDepressFn)(uintptr_t)bvt[2];
            if (fn && !IsBadCodePtr((FARPROC)(uintptr_t)fn)) {
                fn((uint8_t *)dlg + 0x58u + wb, 2000 + ZEA_DIALOG_ID);
            }
        }
    }
}

/* ------------------------------ Live Widget Detours ------------------------------ */

static void __attribute__((thiscall)) hk_Dlg_Draw(void *dlg, void *g)
{
    if (g_origDlgDraw) g_origDlgDraw(dlg, g);
    if (!dlg || !g || dlg != g_active_adv_dlg) return;

    void *btn_img = (g_ppImgDialogButton && *g_ppImgDialogButton) ? *g_ppImgDialogButton : NULL;
    void *font = pick_dialog_btn_font();

    ZeaRect rects[ZEA_MAX_ADVS];
    int n = compute_dlg_button_rects(dlg, rects, ZEA_MAX_ADVS);

    for (int i = 0; i < n; i++) {
        int hover = (g_dlg_hover_idx == i);
        int down  = (g_dlg_down_idx == i && hover);
        int col   = down ? 2 : (hover ? 1 : 0);

        if (btn_img && g_fnDrawImgStretch) {
            draw_3slice_dialog_button(g, btn_img, rects[i].x, rects[i].y, rects[i].w, rects[i].h, col);
        } else if (g_fnFillRect && g_fnSetColor) {
            int bg[4] = { hover ? 90 : 60, hover ? 72 : 48, 30, 235 };
            g_fnSetColor(g, bg);
            g_fnFillRect(g, rects[i].x, rects[i].y, rects[i].w, rects[i].h);
        }

        const char *label = get_adv_btn_label(i);
        if (font && label && label[0] && g_fnSetFont && g_fnSetColor && g_fnDrawString) {
            ZHU_MsvcString ms;
            zhu_init_temp_msvc_string(&ms, label);
            g_fnSetFont(g, font);
            int tw = font_str_w(font, label);
            int tx = rects[i].x + (rects[i].w - tw) / 2 + (down ? 1 : 0);
            int pill_mid_y = measure_dialog_btn_pill_mid_y(btn_img, rects[i].h);
            int asc = font_ascent(font);
            int ty = rects[i].y + pill_mid_y + (asc / 2) - 1 + (down ? 1 : 0);
            int col_normal[4] = { 0xD5, 0xE5, 0x20, 255 };
            int col_hover[4]  = { 0xFF, 0xFF, 0xFF, 255 };
            g_fnSetColor(g, hover ? col_hover : col_normal);
            g_fnDrawString(g, &ms, tx, ty);
        }
    }

    if (g_fnSetColor) {
        int white[4] = { 255, 255, 255, 255 };
        g_fnSetColor(g, white);
    }
}

static void __attribute__((thiscall)) hk_Dlg_MouseMove(void *dlg, int x, int y)
{
    if (dlg == g_active_adv_dlg) {
        void *app = (g_ppApp && !IsBadReadPtr(g_ppApp, sizeof(void *))) ? *g_ppApp : NULL;
        int hit = hit_test_dlg_mode_btn(dlg, x, y);
        if (hit != g_dlg_hover_idx) {
            g_dlg_hover_idx = hit;
            if (g_fnSetCursor && app) g_fnSetCursor(app, hit >= 0 ? 1 : 0);
            mark_dirty(dlg);
        }
        if (g_origDlgMouseMove) g_origDlgMouseMove(dlg, x, y);
        if (hit >= 0 && g_fnSetCursor && app) g_fnSetCursor(app, 1);
        return;
    }
    if (g_origDlgMouseMove) g_origDlgMouseMove(dlg, x, y);
}

static void __attribute__((thiscall)) hk_Dlg_MouseLeave(void *dlg)
{
    if (dlg == g_active_adv_dlg && (g_dlg_hover_idx != -1 || g_dlg_down_idx != -1)) {
        g_dlg_hover_idx = -1;
        g_dlg_down_idx = -1;
        void *app = (g_ppApp && !IsBadReadPtr(g_ppApp, sizeof(void *))) ? *g_ppApp : NULL;
        if (g_fnSetCursor && app) g_fnSetCursor(app, 0);
        mark_dirty(dlg);
    }
    if (g_origDlgMouseLeave) g_origDlgMouseLeave(dlg);
}

static void __attribute__((thiscall)) hk_Dlg_MouseDown(void *dlg, int x, int y, int clickCount)
{
    if (dlg == g_active_adv_dlg) {
        int hit = hit_test_dlg_mode_btn(dlg, x, y);
        if (hit >= 0) {
            g_dlg_hover_idx = hit;
            g_dlg_down_idx = hit;
            mark_dirty(dlg);
            return;
        }
    }
    if (g_origDlgMouseDown) g_origDlgMouseDown(dlg, x, y, clickCount);
}

static void __attribute__((thiscall)) hk_Dlg_MouseUp(void *dlg, int x, int y, int clickCount)
{
    if (dlg == g_active_adv_dlg && g_dlg_down_idx >= 0) {
        int hit = hit_test_dlg_mode_btn(dlg, x, y);
        int chosen = (hit == g_dlg_down_idx) ? hit : -1;
        g_dlg_down_idx = -1;
        void *app = (g_ppApp && !IsBadReadPtr(g_ppApp, sizeof(void *))) ? *g_ppApp : NULL;
        if (chosen >= 0 && chosen < g_adv_count && app) {
            play_button_click(app);
            if (g_fnSetCursor) g_fnSetCursor(app, 0);
            zea_log("Adventure Mode dialog selected [%d] '%s'", chosen, (chosen == 0) ? "Normal" : g_advs[chosen].name);
            g_pending_launch_idx = chosen;
            dismiss_active_adv_dlg(dlg);
            return;
        }
        mark_dirty(dlg);
        return;
    }
    if (g_origDlgMouseUp) g_origDlgMouseUp(dlg, x, y, clickCount);
}

static void __attribute__((thiscall)) hk_Dlg_ButtonDepress(void *listener, int id)
{
    const uint32_t wb = zuma_abi_widget_bias();
    void *dlg = (uint8_t *)listener - (0x58u + wb);
    if (dlg == g_active_adv_dlg) {
        zea_log("Adventure Mode dialog dismissed via footer button (id=%d)", id);
        g_active_adv_dlg = NULL;
        g_dlg_hover_idx = -1;
        g_dlg_down_idx = -1;
        void *app = (g_ppApp && !IsBadReadPtr(g_ppApp, sizeof(void *))) ? *g_ppApp : NULL;
        if (g_fnSetCursor && app) g_fnSetCursor(app, 0);
    }
    if (g_origDlgButtonDepress) g_origDlgButtonDepress(listener, id);
}

static void center_adv_dialog(void *app, void *dlg, int width)
{
    if (!app || !dlg) return;
    if (g_fnSetupDialog) {
        g_fnSetupDialog(dlg, width);
    }

    const int vc80 = zuma_abi_is_vc80();
    int screen_w = 640, screen_h = 480;
    size_t off_w = vc80 ? 0xC0u : 0x5Cu;
    if (!IsBadReadPtr((uint8_t *)app + off_w, 8)) {
        int aw = *(const int *)((const uint8_t *)app + off_w);
        int ah = *(const int *)((const uint8_t *)app + off_w + 4u);
        if (aw > 0 && ah > 0) {
            screen_w = aw;
            screen_h = ah;
        }
    }

    size_t dlg_dim_off = vc80 ? 0x38u : 0x10u;
    if (IsBadReadPtr((uint8_t *)dlg + dlg_dim_off, 8)) return;
    int w = *(const int *)((const uint8_t *)dlg + dlg_dim_off);
    int h = *(const int *)((const uint8_t *)dlg + dlg_dim_off + 4u);
    if (w <= 0 || h <= 0) return;

    int xo = 0, yo = 0, cw = screen_w, ch = screen_h;
    if (screen_w * 3 > screen_h * 4) {
        float s = (float)screen_h / 480.0f;
        cw = (int)(640.0f * s + 0.5f);
        xo = (screen_w - cw) / 2;
    } else if (screen_w * 3 < screen_h * 4) {
        float s = (float)screen_w / 640.0f;
        ch = (int)(480.0f * s + 0.5f);
        yo = (screen_h - ch) / 2;
    }
    int cx = xo + (cw - w) / 2;
    int cy = yo + (ch - h) / 2;
    if (cy < 10) cy = 10;

    void **vt = *(void ***)dlg;
    if (vt) {
        size_t res_slot = vc80 ? 40u : (0x34u / 4u);
        if (!IsBadReadPtr(vt + res_slot, sizeof(void *))) {
            ZeaWidgetResizeFn fn_res = (ZeaWidgetResizeFn)(uintptr_t)vt[res_slot];
            if (fn_res && !IsBadCodePtr((FARPROC)(uintptr_t)fn_res)) {
                fn_res(dlg, cx, cy, w, h);
            }
        }
    }
}

static void open_adventure_mode_dialog(void *app)
{
    if (!app || g_active_adv_dlg) return;
    void **vt = *(void ***)app;
    if (!vt) return;
    size_t dodlg_slot = zuma_abi_is_steam() ? 71u : (zuma_abi_is_vc80() ? 72u : (size_t)(0xD4 / 4));
    if (IsBadReadPtr(vt + dodlg_slot, sizeof(void *))) return;
    ZeaDoDialogFn fn_do_dialog = (ZeaDoDialogFn)(uintptr_t)vt[dodlg_slot];
    if (!fn_do_dialog || IsBadCodePtr((FARPROC)(uintptr_t)fn_do_dialog)) return;

    char lines[256];
    snprintf(lines, sizeof(lines), "Choose your Adventure mode:\n");
    int pref_w[ZEA_MAX_ADVS], row_start[ZEA_MAX_ADVS], row_count[ZEA_MAX_ADVS];
    int rows = 1;
    pack_adaptive_rows(pick_dialog_btn_font(), g_adv_count, 380 - 68, 8, pref_w, row_start, row_count, &rows);
    int extra_lines = rows * 3 + 1;
    if (extra_lines < 4) extra_lines = 4;
    if (extra_lines > 24) extra_lines = 24;
    for (int i = 0; i < extra_lines; i++) {
        size_t l = strlen(lines);
        if (l + 2 < sizeof(lines)) {
            lines[l] = '\n';
            lines[l + 1] = '\0';
        }
    }

    uint8_t s_title[28], s_lines[28], s_footer[28];
    zea_init_msvc_str(s_title, "ADVENTURE MODE");
    zea_init_msvc_str(s_lines, lines);
    zea_init_msvc_str(s_footer, "Cancel");

    void *dlg = fn_do_dialog(app, ZEA_DIALOG_ID, 1, s_title, s_lines, s_footer, 3);

    zea_free_msvc_str(s_title);
    zea_free_msvc_str(s_lines);
    zea_free_msvc_str(s_footer);

    if (!dlg) {
        zea_log("ERROR: DoDialog returned NULL for Adventure Mode picker");
        return;
    }

    center_adv_dialog(app, dlg, 380);

    const int vc80 = zuma_abi_is_vc80();
    const uint32_t wb = zuma_abi_widget_bias();
    void **dvt = *(void ***)dlg;
    if (dvt) {
        size_t draw_slot  = vc80 ? 26u : 16u;
        size_t leave_slot = vc80 ? 51u : 24u;
        size_t move_slot  = vc80 ? 52u : 25u;
        size_t down_slot  = vc80 ? 54u : 26u;
        size_t up_slot    = vc80 ? 55u : 27u;
        patch_vtable_slot(dvt, draw_slot,  &g_dlg_draw_slot,  (void **)&g_origDlgDraw,       (void *)hk_Dlg_Draw,       "ZumaDialog::Draw");
        patch_vtable_slot(dvt, leave_slot, &g_dlg_leave_slot, (void **)&g_origDlgMouseLeave, (void *)hk_Dlg_MouseLeave, "ZumaDialog::MouseLeave");
        patch_vtable_slot(dvt, move_slot,  &g_dlg_move_slot,  (void **)&g_origDlgMouseMove,  (void *)hk_Dlg_MouseMove,  "ZumaDialog::MouseMove");
        patch_vtable_slot(dvt, down_slot,  &g_dlg_down_slot,  (void **)&g_origDlgMouseDown,  (void *)hk_Dlg_MouseDown,  "ZumaDialog::MouseDown");
        patch_vtable_slot(dvt, up_slot,    &g_dlg_up_slot,    (void **)&g_origDlgMouseUp,    (void *)hk_Dlg_MouseUp,    "ZumaDialog::MouseUp");
    }
    if (!IsBadReadPtr((uint8_t *)dlg + 0x58u + wb, sizeof(void *))) {
        void **bvt = *(void ***)((uint8_t *)dlg + 0x58u + wb);
        if (bvt) {
            patch_vtable_slot(bvt, 2u, &g_dlg_btndep_slot, (void **)&g_origDlgButtonDepress, (void *)hk_Dlg_ButtonDepress, "ZumaDialog::ButtonDepress");
        }
    }

    g_active_adv_dlg = dlg;
    g_dlg_hover_idx = -1;
    g_dlg_down_idx = -1;
    zea_log("Opened Adventure Mode dialog (%d modes) @ %p", g_adv_count, dlg);
}

static void __attribute__((thiscall)) hk_MainMenu_ButtonDepress(void *listener, int id)
{
    if (id == 0 && g_adv_count > 1 && !g_active_adv_dlg) {
        void *app = (g_ppApp && !IsBadReadPtr(g_ppApp, sizeof(void *))) ? *g_ppApp : NULL;
        if (app) {
            open_adventure_mode_dialog(app);
            return;
        }
    }
    if (g_active_adv_idx != 0) {
        zea_log("MainMenu::ButtonDepress(%d) -> restoring Normal Adventure", id);
        select_adventure_internal(0);
    }
    if (g_origMMButtonDepress) g_origMMButtonDepress(listener, id);
}

static void __attribute__((thiscall)) hk_AdvScreen_Draw(void *adv, void *g)
{
    if (g_origAdvDraw) g_origAdvDraw(adv, g);
    int idx = (int)g_active_adv_idx;
    if (!adv || !g || idx <= 0 || idx >= g_adv_count) return;

    void *font = pick_cancun_font();
    if (!font) return;

    const int vc80 = zuma_abi_is_vc80();
    const uint32_t w_off = vc80 ? 0x38u : 0x10u;
    const uint32_t h_off = vc80 ? 0x3Cu : 0x14u;
    int adv_w = !IsBadReadPtr(adv, h_off + 4u) ? *(const int *)((const uint8_t *)adv + w_off) : 640;
    int adv_h = !IsBadReadPtr(adv, h_off + 4u) ? *(const int *)((const uint8_t *)adv + h_off) : 480;
    if (adv_w <= 0) adv_w = 640;
    if (adv_h <= 0) adv_h = 480;

    double sx = (double)adv_w / 640.0;
    double sy = (double)adv_h / 480.0;
    int title_w = 185;
    int title_h = 73;
    if (g_ppImgAdvTitle && *g_ppImgAdvTitle && !IsBadReadPtr(*g_ppImgAdvTitle, zhu_img_min_bytes())) {
        int iw = zhu_img_width(*g_ppImgAdvTitle);
        int ih = zhu_img_height(*g_ppImgAdvTitle);
        if (iw > 32 && iw < 1024) title_w = iw;
        if (ih > 16 && ih < 512)  title_h = ih;
    }

    const char *badge = g_advs[idx].upper_name;
    int tw = font_str_w(font, badge);
    int fh = font_height(font);
    int tx = (int)((double)title_w * 0.5 * sx + 0.5) - tw / 2;
    if (tx < 10) tx = 10;
    int ty = (int)((double)title_h * sy + 0.5) + fh + 2;

    draw_str_shadow(g, font, badge, tx, ty, 0xFFE066u, 255);

    if (g_fnSetColor) {
        int white[4] = { 255, 255, 255, 255 };
        g_fnSetColor(g, white);
    }
}

/* ------------------------------ Vtable Patching Helpers ------------------------------ */

static int patch_vtable_slot(void **vt, size_t slot, void ***out_slot, void **out_orig, void *detour, const char *name)
{
    if (!vt || IsBadReadPtr(vt, (slot + 1u) * sizeof(void *))) return 0;
    if (*out_slot == &vt[slot] || vt[slot] == detour) return 1;
    DWORD old = 0;
    if (VirtualProtect(&vt[slot], sizeof(void *), PAGE_EXECUTE_READWRITE, &old)) {
        *out_orig = vt[slot];
        vt[slot] = detour;
        *out_slot = &vt[slot];
        VirtualProtect(&vt[slot], sizeof(void *), old, &old);
        zea_log("Hooked %s vtable @ %p (orig=%p)", name, &vt[slot], *out_orig);
        return 1;
    }
    return 0;
}

static void restore_vtable_slot(void ***p_slot, void **p_orig)
{
    if (!p_slot || !*p_slot || !p_orig || !*p_orig) return;
    DWORD old = 0;
    if (VirtualProtect(*p_slot, sizeof(void *), PAGE_EXECUTE_READWRITE, &old)) {
        **p_slot = *p_orig;
        VirtualProtect(*p_slot, sizeof(void *), old, &old);
    }
    *p_slot = NULL;
    *p_orig = NULL;
}

static void resolve_do_adventure_from_btndep(const uint8_t *fn)
{
    if (g_fnDoAdventure || !fn || IsBadReadPtr(fn, 0x60)) return;
    const uint8_t *p = (const uint8_t *)zhu_find_pattern_in_range(fn, 0x50, "6A 00 6A 01 E8");
    if (p) {
        g_fnDoAdventure = (ZeaDoAdventureFn)(uintptr_t)follow_rel32_call(p + 4);
        zea_log("Resolved ZumaApp::DoAdventure from ButtonDepress -> %p", (void *)(uintptr_t)g_fnDoAdventure);
        return;
    }
    /* VC80 fallback: push 0; push 1; call DoAdventure or mov ecx, app; push 0; push 1; call */
    for (size_t i = 0; i + 10 < 0x60; i++) {
        if (fn[i] == 0x6A && fn[i + 1] == 0x00 && fn[i + 2] == 0x6A && fn[i + 3] == 0x01) {
            for (size_t j = 4; j < 14 && i + j + 5 <= 0x60; j++) {
                if (fn[i + j] == 0xE8) {
                    g_fnDoAdventure = (ZeaDoAdventureFn)(uintptr_t)follow_rel32_call(fn + i + j);
                    zea_log("Resolved ZumaApp::DoAdventure (VC80 scan) -> %p", (void *)(uintptr_t)g_fnDoAdventure);
                    return;
                }
            }
        }
    }
}

static void on_drawscreen_tick(void *wm)
{
    (void)wm;
    void *app = (g_ppApp && !IsBadReadPtr(g_ppApp, sizeof(void *))) ? *g_ppApp : NULL;
    if (!app) return;

    const int vc80 = zuma_abi_is_vc80();
    const uint32_t wb = zuma_abi_widget_bias();

    void *mm  = get_live_mm(app);
    void *adv = get_live_adv(app);

    /* Deferred launch after Adventure Mode dialog dismissal (clean modal teardown) */
    if (g_pending_launch_idx >= 0) {
        int launch_idx = g_pending_launch_idx;
        g_pending_launch_idx = -1;
        if (select_adventure_internal(launch_idx) && g_fnDoAdventure) {
            zea_log("Launching Adventure [%d] '%s' after dialog selection",
                    launch_idx, (launch_idx == 0) ? "Normal" : g_advs[launch_idx].name);
            g_fnDoAdventure(app, 1, 0);
            return;
        }
        zea_log("ERROR: DoAdventure unavailable (fn=%p)", (void *)(uintptr_t)g_fnDoAdventure);
    }

    /* Entering MainMenu freshly -> ensure Normal Adventure is active */
    if (mm && !g_last_mm_ptr) {
        g_active_adv_dlg = NULL;
        g_dlg_hover_idx = -1;
        g_dlg_down_idx = -1;
        if (g_active_adv_idx != 0) {
            select_adventure_internal(0);
        }
    }
    if (!mm && g_active_adv_dlg) {
        g_active_adv_dlg = NULL;
        g_dlg_hover_idx = -1;
        g_dlg_down_idx = -1;
    }
    /* Safety: if active profile pointer changed while inside an Extra Adventure */
    if (g_active_adv_idx > 0 && g_has_saved_normal_prof && zhu_app_profile(app) != g_saved_normal_prof_ptr) {
        ensure_cs();
        EnterCriticalSection(&g_cs);
        g_has_saved_normal_prof = 0;
        g_saved_normal_prof_ptr = NULL;
        apply_stages_vec_locked(0);
        InterlockedExchange(&g_active_adv_idx, 0);
        LeaveCriticalSection(&g_cs);
        zea_log("Profile changed -> reset Extra Adventure to Normal");
    }
    g_last_mm_ptr = mm;

    if (mm && !IsBadReadPtr(mm, 0x60u + wb)) {
        void **bvt = *(void ***)((uint8_t *)mm + 0x58u + wb);
        if (bvt) {
            if (patch_vtable_slot(bvt, 2u, &g_mm_btndep_slot, (void **)&g_origMMButtonDepress, (void *)hk_MainMenu_ButtonDepress, "MainMenu::ButtonDepress")) {
                resolve_do_adventure_from_btndep((const uint8_t *)(uintptr_t)g_origMMButtonDepress);
            }
        }
    }

    if (adv && !IsBadReadPtr(adv, sizeof(void *))) {
        void **avt = *(void ***)adv;
        if (avt) {
            size_t draw_slot = vc80 ? 26u : 16u;
            patch_vtable_slot(avt, draw_slot, &g_adv_draw_slot, (void **)&g_origAdvDraw, (void *)hk_AdvScreen_Draw, "AdventureScreen::Draw");
        }
    }
}

static __attribute__((used)) uint8_t __attribute__((thiscall)) hk_DrawScreen(void *wm)
{
    on_drawscreen_tick(wm);
    ZeaWmDrawScreenFn orig = (ZeaWmDrawScreenFn)(uintptr_t)g_hkDrawScreen.trampoline;
    return orig ? orig(wm) : 0;
}

static void __stdcall zea_ds_tick_steam(void *wm) { on_drawscreen_tick(wm); }
static void (__stdcall *s_fn_ds_steam)(void *) = zea_ds_tick_steam;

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
          [tramp] "m" (g_hkDrawScreen.trampoline)
        : "memory"
    );
}

/* ------------------------------ Target Resolution & Init ------------------------------ */

static int should_activate(void)
{
    HMODULE hZdc = GetModuleHandleA("zumadllchecker.dll");
    if (hZdc) {
        typedef int (__cdecl *Fn)(const char *);
        Fn fn = (Fn)(uintptr_t)GetProcAddress(hZdc, "ZDC_IsModuleEnabled");
        if (fn && !fn("zumaextraadv.dll")) return 0;
    }
    char conf[MAX_PATH];
    zuma_conf_resolve_read(conf, sizeof(conf));
    if (conf[0] && GetPrivateProfileIntA("Sidecars", "zumaextraadv.dll", 1, conf) == 0) {
        return 0;
    }
    return 1;
}

static void *find_fillrect_ptr(void)
{
    if (!zuma_abi_is_vc80()) {
        return zhu_find_first_pattern(
            "55 8B EC 83 EC 20 56 8B F1 8B 46 2C 85 C0 74 44",
            "Graphics::FillRect", zea_log);
    }
    uint8_t *base = (uint8_t *)GetModuleHandleA(NULL);
    if (base) {
        IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
        if (dos->e_magic == IMAGE_DOS_SIGNATURE) {
            IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
            IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
            for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
                if (memcmp(sec[i].Name, ".zdata", 6) == 0) {
                    const uint8_t *zd = base + sec[i].VirtualAddress;
                    DWORD zsz = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
                    for (DWORD off = 0; off + 0x50u <= zsz; off += 4) {
                        uint32_t m = 0;
                        memcpy(&m, zd + off, 4);
                        if (m == 0x53455A52u) { /* 'ZRES' ZTable */
                            void *fr = NULL;
                            memcpy(&fr, zd + off + 0x10u, sizeof(void *));
                            if (fr) return fr;
                        }
                    }
                }
            }
        }
    }
    return zhu_find_first_pattern(
        "8B 44 24 04 8B 54 24 08 56 8B F1 8B 4E 04",
        "Graphics::FillRect", zea_log);
}

static void resolve_and_install_hooks(void)
{
    static volatile LONG s_inited = 0;
    if (InterlockedCompareExchange(&s_inited, 1, 0) != 0) return;

    if (!should_activate()) {
        zea_log("zumaextraadv.dll disabled in config/checker -- skipping all hooks");
        return;
    }

    ensure_cs();
    EnterCriticalSection(&g_cs);
    parse_extra_adv_xml_locked();
    LeaveCriticalSection(&g_cs);

    const int vc80 = zuma_abi_is_vc80();
    ZeaPeSections pe;
    int have_pe = zea_get_pe_sections(&pe);

    g_ppApp = zhu_get_app_ptr(zea_log);
    g_fnSetCursor = (ZeaSetCursorFn)(uintptr_t)zhu_get_app_set_cursor(zea_log);

    g_fnSetColor = (ZeaSetColorFn)(uintptr_t)zhu_find_unique_pattern(
        vc80 ? "8B 44 24 04 8B 10 89 51 30 8B 50 04 89 51 34"
             : "55 8B EC 8B 45 08 8B 10 83 C1 20 89 11 8B 50 04",
        "Graphics::SetColor", zea_log);
    g_fnSetFont = (ZeaSetFontFn)(uintptr_t)zhu_find_unique_pattern(
        vc80 ? "8B 44 24 04 89 41 40 C2 04 00"
             : "55 8B EC 8B 45 08 89 41 40 5D C2 04 00",
        "Graphics::SetFont", zea_log);
    g_fnDrawString = (ZeaDrawStringFn)(uintptr_t)zhu_find_unique_pattern(
        vc80 ? "8B C1 83 78 40 00 74 24 8B 48 40 8B 11 56 8D 70 20 56 8D 70 30"
             : "55 8B EC 8B C1 8B 48 40 85 C9 74 1C 8B 11 56 8D 70 10",
        "Graphics::DrawString", zea_log);
    g_fnFillRect = (ZeaFillRectFn)(uintptr_t)find_fillrect_ptr();

    const ZHU_GraphicsFns *gfns = zhu_get_graphics_fns(zea_log);
    if (gfns && gfns->draw_dst_src) {
        g_fnDrawImgStretch = (ZeaDrawImgStretchFn)(uintptr_t)gfns->draw_dst_src;
    } else if (!vc80) {
        g_fnDrawImgStretch = (ZeaDrawImgStretchFn)(uintptr_t)zhu_find_unique_pattern(
            "55 8B EC 83 EC 50 8B 45 0C 53 8B 18 56 8B F1",
            "Graphics::DrawImageStretch", zea_log);
    }

    g_fnSetupDialog = (ZeaSetupDialogFn)(uintptr_t)zhu_find_first_pattern(
        vc80 ? "55 8B EC 8B 0D ?? ?? ?? ?? 83 EC 10 53 56 8B 75 08"
             : "55 8B EC 83 EC 10 8B 0D ?? ?? ?? ?? 53 56 8B 75 08",
        "SetupDialog", zea_log);
    if (vc80) {
        g_fnStrAssign = (ZeaStrAssignFn)(uintptr_t)zhu_find_first_pattern(
            "53 55 56 8B F1 8B 4E 18 83 F9 10 8D 5E 04 72 04",
            "std::string::assign (VC80)", NULL);
        if (!g_fnStrAssign) {
            g_fnStrAssign = (ZeaStrAssignFn)(uintptr_t)zhu_find_first_pattern(
                "55 8B EC 53 56 8B F1 8B 4E 18 83 F9 10 57 8D 5E 04 72 04",
                "std::string::assign (VC80 alt)", zea_log);
        }
        if (have_pe) {
            const uint8_t *ud = zhu_find_pattern_in_range(pe.text_p, pe.text_s,
                "68 F8 00 00 00 89 5D 88 88 9D 78 FF FF FF C7 06");
            if (ud && ud >= pe.text_p + 24 && ud[-23] == 0xE8) {
                g_fnFree = (ZeaFreeFn)(uintptr_t)follow_rel32_call(ud - 23);
            }
        }
    } else {
        g_fnStrAssign = (ZeaStrAssignFn)(uintptr_t)zhu_find_first_pattern(
            "55 8B EC 53 8B D9 8B 53 18 83 FA 10 56 57 72 05",
            "std::string::assign (VC70)", zea_log);
        if (have_pe) {
            const uint8_t *fr = zhu_find_pattern_in_range(pe.text_p, pe.text_s,
                "83 7B 18 10 72 12 8B 43 04 50 E8");
            if (fr) {
                g_fnFree = (ZeaFreeFn)(uintptr_t)follow_rel32_call(fr + 10);
            }
        }
    }

    g_ppFont10Outline   = resolve_res_global_ptr("FONT_MAIN10OUTLINE");
    g_ppFont10          = resolve_res_global_ptr("FONT_MAIN10");
    g_ppFont12          = resolve_res_global_ptr("FONT_MAIN12");
    g_ppFontDialog      = resolve_res_global_ptr("FONT_DIALOG");
    g_pSoundButton1     = (int *)(uintptr_t)resolve_res_global_ptr("SOUND_BUTTON1");
    g_ppImgAdvTitle     = resolve_res_global_ptr("IMAGE_ADVTITLE");
    g_ppImgDialogButton = resolve_res_global_ptr("IMAGE_DIALOG_BUTTON");
    zea_log("Res globals: f10out=%p f10=%p f12=%p fDlg=%p btnSnd=%p advTitle=%p dlgBtn=%p setupDlg=%p strAssign=%p free=%p stretch=%p",
            g_ppFont10Outline, g_ppFont10, g_ppFont12, g_ppFontDialog, g_pSoundButton1, g_ppImgAdvTitle, g_ppImgDialogButton,
            (void *)(uintptr_t)g_fnSetupDialog, (void *)(uintptr_t)g_fnStrAssign,
            (void *)(uintptr_t)g_fnFree, (void *)(uintptr_t)g_fnDrawImgStretch);

    /* 1. LevelParser::ParseStage */
    uint8_t *pParseStage = NULL;
    if (have_pe) {
        const uint8_t *refs[4];
        if (find_str_push_refs(&pe, "StageProgression already defined.", refs, 4) > 0) {
            pParseStage = scan_back_prologue(&pe, refs[0], 0x200, 1);
        }
    }
    if (!pParseStage && !vc80) {
        pParseStage = (uint8_t *)zhu_find_unique_pattern(
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC A4 0A 00 00",
            "LevelParser::ParseStage", zea_log);
    }
    if (pParseStage) {
        const uint8_t *m_hit = zhu_find_pattern_in_range(pParseStage, 0x48, "8B 53 ?? 56 8D 4B ??");
        if (m_hit && m_hit[2] == (uint8_t)(m_hit[6] + 4)) {
            g_mstages_first_off = (uint32_t)m_hit[2];
        }
        size_t sl = zhu_calc_steal_len(pParseStage, 5);
        if (sl >= 5 && zhu_install_trampoline(&g_hkParseStage, pParseStage, sl, (void *)hk_ParseStage, "LevelParser::ParseStage", zea_log)) {
            g_origParseStage = (ZeaParseStageFn)(uintptr_t)g_hkParseStage.trampoline;
            zea_log("LevelParser::ParseStage hooked (mStages._Myfirst=+0x%X)", (unsigned)g_mstages_first_off);
        }
    } else {
        zea_log("ERROR: LevelParser::ParseStage not found");
    }

    /* 2. GetSaveGameName + Sexy::StrFormat */
    uint8_t *pSaveName = NULL;
    if (have_pe) {
        const uint8_t *refs[4];
        if (find_str_push_refs(&pe, "userdata/%s%d.sav", refs, 4) > 0) {
            pSaveName = scan_back_prologue(&pe, refs[0], 0x60, 0);
            for (size_t i = 5; i < 0x20 && refs[0] + i + 5 <= pe.text_p + pe.text_s; i++) {
                if (refs[0][i] == 0xE8) {
                    g_fnStrFormat = (ZeaStrFormatFn)(uintptr_t)follow_rel32_call(refs[0] + i);
                    zea_log("Resolved Sexy::StrFormat -> %p", (void *)(uintptr_t)g_fnStrFormat);
                    break;
                }
            }
        }
    }
    if (pSaveName && g_fnStrFormat) {
        size_t sl = zhu_calc_steal_len(pSaveName, 5);
        if (sl >= 5 && zhu_install_trampoline(&g_hkGetSaveGameName, pSaveName, sl, (void *)hk_GetSaveGameName, "GetSaveGameName", zea_log)) {
            g_origGetSaveGameName = (ZeaGetSaveGameNameFn)(uintptr_t)g_hkGetSaveGameName.trampoline;
        }
    } else {
        zea_log("WARN: GetSaveGameName/StrFormat not fully resolved (fn=%p fmt=%p)", pSaveName, g_fnStrFormat);
    }

    /* 3. HighScoreMgr::GetHighScores & AddHighScore */
    uint8_t *pGetHS = NULL, *pAddHS = NULL;
    if (have_pe) {
        uint32_t hs_off = 0x610u + zuma_abi_app_bias();
        uint8_t hs_b0 = (uint8_t)(hs_off & 0xFFu);
        uint8_t hs_b1 = (uint8_t)((hs_off >> 8) & 0xFFu);
        const uint8_t *refs[8];
        int nref = find_str_push_refs(&pe, "adventure", refs, 8);
        for (int r = 0; r < nref; r++) {
            const uint8_t *ph = refs[r];
            /* Pattern A: AdventureScreen::Ctor loads [reg + hs_off] early (< +0x50) then E8 GetHighScores */
            if (!pGetHS) {
                for (size_t i = 5; i < 0x50 && ph + i + 12 <= pe.text_p + pe.text_s; i++) {
                    if (ph[i] == 0x8B && (ph[i + 1] & 0xC0) == 0x80 &&
                        ph[i + 2] == hs_b0 && ph[i + 3] == hs_b1 && ph[i + 4] == 0x00 && ph[i + 5] == 0x00 &&
                        !(ph[i + 6] == 0x6A && ph[i + 7] == 0x01)) {
                        for (size_t j = 6; j < 20 && ph + i + j + 5 <= pe.text_p + pe.text_s; j++) {
                            if (ph[i + j] == 0xE8) {
                                pGetHS = (uint8_t *)follow_rel32_call(ph + i + j);
                                break;
                            }
                        }
                        break;
                    }
                }
            }
            /* Pattern B: Board::AddHighScore loads [reg + hs_off] later (>= +0x50 or push 1) then E8 AddHighScore */
            if (!pAddHS) {
                for (size_t i = 5; i < 0xC0 && ph + i + 18 <= pe.text_p + pe.text_s; i++) {
                    if (ph[i] == 0x8B && (ph[i + 1] & 0xC0) == 0x80 &&
                        ph[i + 2] == hs_b0 && ph[i + 3] == hs_b1 && ph[i + 4] == 0x00 && ph[i + 5] == 0x00) {
                        int looks_like_add = (i >= 0x50) || (ph[i + 6] == 0x6A && ph[i + 7] == 0x01);
                        if (!looks_like_add) continue;
                        for (size_t j = 6; j < 24 && ph + i + j + 5 <= pe.text_p + pe.text_s; j++) {
                            if (ph[i + j] == 0xE8) {
                                uint8_t *cand = (uint8_t *)follow_rel32_call(ph + i + j);
                                if (cand && cand != pGetHS) {
                                    pAddHS = cand;
                                    break;
                                }
                            }
                        }
                        if (pAddHS) break;
                    }
                }
            }
        }
    }
    if (!pGetHS && !vc80) {
        pGetHS = (uint8_t *)zhu_find_unique_pattern(
            "55 8B EC 5D 83 C1 04 E9 ?? ?? ?? ?? 90 90 90 90 55 8B EC 83 EC 10 53 56 8B D9 57",
            "HighScoreMgr::GetHighScores", zea_log);
        if (pGetHS && !pAddHS) pAddHS = pGetHS + 0x10;
    }
    if (pGetHS) {
        size_t sl = zhu_calc_steal_len(pGetHS, 5);
        if (sl >= 5 && zhu_install_trampoline(&g_hkGetHighScores, pGetHS, sl, (void *)hk_GetHighScores, "HighScoreMgr::GetHighScores", zea_log)) {
            g_origGetHighScores = (ZeaGetHighScoresFn)(uintptr_t)g_hkGetHighScores.trampoline;
        }
    }
    if (pAddHS) {
        size_t sl = zhu_calc_steal_len(pAddHS, 5);
        if (sl >= 5 && zhu_install_trampoline(&g_hkAddHighScore, pAddHS, sl, (void *)hk_AddHighScore, "HighScoreMgr::AddHighScore", zea_log)) {
            g_origAddHighScore = (ZeaAddHighScoreFn)(uintptr_t)g_hkAddHighScore.trampoline;
        }
    }

    /* 4. UserProfile::SaveDetails */
    uint8_t *pSaveDetails = NULL;
    if (have_pe) {
        const uint8_t *refs[8];
        int nref = find_str_push_refs(&pe, "userdata/user%d.dat", refs, 8);
        if (nref > 0) {
            /* Pick the ref whose enclosing function also pushes "userdata" (SaveDetails writes mkdir userdata) */
            const uint8_t *ud_refs[8];
            int n_ud = find_str_push_refs(&pe, "userdata", ud_refs, 8);
            for (int r = 0; r < nref && !pSaveDetails; r++) {
                uint8_t *cand = scan_back_prologue(&pe, refs[r], 0x120, 1);
                if (!cand) continue;
                for (int u = 0; u < n_ud; u++) {
                    if (ud_refs[u] > cand && ud_refs[u] < refs[r]) {
                        pSaveDetails = cand;
                        break;
                    }
                }
            }
            if (!pSaveDetails && nref >= 3) {
                pSaveDetails = scan_back_prologue(&pe, refs[2], 0x120, 1);
            }
        }
    }
    if (!pSaveDetails && !vc80) {
        const uint8_t *sp = (const uint8_t *)zhu_find_first_pattern(
            "8B 89 14 06 00 00 85 C9 74 05 E9",
            "ZumaApp::SaveProfile", zea_log);
        if (sp) pSaveDetails = (uint8_t *)follow_rel32_call(sp + 10);
    }
    if (pSaveDetails) {
        size_t sl = zhu_calc_steal_len(pSaveDetails, 5);
        if (sl >= 5 && zhu_install_trampoline(&g_hkSaveDetails, pSaveDetails, sl, (void *)hk_SaveDetails, "UserProfile::SaveDetails", zea_log)) {
            g_origSaveDetails = (ZeaSaveDetailsFn)(uintptr_t)g_hkSaveDetails.trampoline;
        }
    } else {
        zea_log("WARN: UserProfile::SaveDetails not found");
    }

    /* 5. WidgetManager::DrawScreen (drives live MainMenu & AdventureScreen vtable hooks) */
    void *pDrawScreen = zhu_get_widgetmgr_drawscreen(zea_log);
    if (pDrawScreen) {
        size_t sl = zhu_calc_steal_len(pDrawScreen, 5);
        void *detour = (zuma_abi_edition() == ZUMA_ED_VC80_STEAM)
            ? (void *)hk_DrawScreen_Steam
            : (void *)hk_DrawScreen;
        if (sl >= 5) {
            zhu_install_trampoline(&g_hkDrawScreen, pDrawScreen, sl, detour, "WidgetManager::DrawScreen", zea_log);
        }
    }

    if (g_origParseStage) {
        InterlockedExchange(&g_active_flag, 1);
    }
    zea_log("Init complete: active=%ld parse=%p save=%p hsGet=%p hsAdd=%p saveDet=%p ds=%p",
            (long)g_active_flag,
            (void *)(uintptr_t)g_origParseStage,
            (void *)(uintptr_t)g_origGetSaveGameName,
            (void *)(uintptr_t)g_origGetHighScores,
            (void *)(uintptr_t)g_origAddHighScore,
            (void *)(uintptr_t)g_origSaveDetails,
            g_hkDrawScreen.trampoline);
}

/* ------------------------------ Exported C API ------------------------------ */

int ZEA_API ZEA_IsActive(void)
{
    resolve_and_install_hooks();
    return (int)g_active_flag;
}

int ZEA_API ZEA_GetExtraCount(void)
{
    ensure_cs();
    EnterCriticalSection(&g_cs);
    parse_extra_adv_xml_locked();
    int n = (g_adv_count > 1) ? (g_adv_count - 1) : 0;
    LeaveCriticalSection(&g_cs);
    return n;
}

int ZEA_API ZEA_GetActiveIndex(void)
{
    return (int)g_active_adv_idx;
}

const char * ZEA_API ZEA_GetActiveAdventureId(void)
{
    int idx = (int)g_active_adv_idx;
    if (idx > 0 && idx < g_adv_count) return g_advs[idx].id;
    return "";
}

const char * ZEA_API ZEA_GetActiveAdventureName(void)
{
    int idx = (int)g_active_adv_idx;
    if (idx > 0 && idx < g_adv_count) return g_advs[idx].name;
    return "";
}

int ZEA_API ZEA_GetActiveAdventureVar(uint32_t level_num, const char *level_id, char *out, size_t cap)
{
    int idx = (int)g_active_adv_idx;
    if (idx <= 0 || idx >= g_adv_count) return 0;
    if (!out || cap == 0) return 1;
    out[0] = '\0';

    ensure_cs();
    EnterCriticalSection(&g_cs);
    const ZeaAdvDef *d = &g_advs[idx];
    uint32_t rem = level_num;
    for (int s = 0; s < ZEA_MAX_STAGES; s++) {
        int c = d->stage_counts[s];
        if (c <= 0) continue;
        if (rem < (uint32_t)c) {
            if (!level_id || !level_id[0] || _stricmp(d->stage_boards[s][rem], level_id) == 0) {
                safe_copy(out, cap, d->stage_vars[s][rem]);
            }
            break;
        }
        rem -= (uint32_t)c;
    }
    LeaveCriticalSection(&g_cs);
    return 1;
}

int ZEA_API ZEA_SelectAdventure(int idx)
{
    return select_adventure_internal(idx);
}

/* ------------------------------ Virtual levels.xml IAT Normalizer ------------------------------ */
/* Strips <AdventureMode> / </AdventureMode> and rewrites <StageProgression[0-9]+> -> <StageProgression>
 * purely in RAM so vanilla Zuma.exe parses multi-mode levels.xml with zero engine patches. */

#define ZEA_VIRT_SLOTS       4
#define ZEA_VIRT_HANDLE_BASE ((uintptr_t)0x7EA00001u)

typedef HANDLE (WINAPI *ZeaCreateFileAFn)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
typedef BOOL   (WINAPI *ZeaReadFileFn)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
typedef DWORD  (WINAPI *ZeaGetFileSizeFn)(HANDLE, LPDWORD);
typedef DWORD  (WINAPI *ZeaGetFileTypeFn)(HANDLE);
typedef DWORD  (WINAPI *ZeaSetFilePointerFn)(HANDLE, LONG, PLONG, DWORD);
typedef BOOL   (WINAPI *ZeaCloseHandleFn)(HANDLE);

typedef struct {
    int    used;
    char  *data;
    size_t len;
    size_t pos;
} ZeaVirtFile;

static ZeaVirtFile         g_zea_vfiles[ZEA_VIRT_SLOTS];
static ZeaCreateFileAFn    g_origCreateFileA    = NULL;
static ZeaReadFileFn       g_origReadFile       = NULL;
static ZeaGetFileSizeFn    g_origGetFileSize    = NULL;
static ZeaGetFileTypeFn    g_origGetFileType    = NULL;
static ZeaSetFilePointerFn g_origSetFilePointer = NULL;
static ZeaCloseHandleFn    g_origCloseHandle    = NULL;
static void              **g_iat_create_slot    = NULL;
static void              **g_iat_read_slot      = NULL;
static void              **g_iat_size_slot      = NULL;
static void              **g_iat_type_slot      = NULL;
static void              **g_iat_seek_slot      = NULL;
static void              **g_iat_close_slot     = NULL;
static int                 g_zea_iat_installed  = 0;

static int zea_vhandle_to_slot(HANDLE h)
{
    uintptr_t v = (uintptr_t)h;
    if (v >= ZEA_VIRT_HANDLE_BASE && v < ZEA_VIRT_HANDLE_BASE + ZEA_VIRT_SLOTS) {
        int s = (int)(v - ZEA_VIRT_HANDLE_BASE);
        return g_zea_vfiles[s].used ? s : -1;
    }
    return -1;
}

static int zea_is_levels_xml_path(LPCSTR path)
{
    if (!path || !path[0]) return 0;
    size_t n = strlen(path);
    if (n < 10) return 0;
    const char *tail = path + (n - 10);
    if (_stricmp(tail, "levels.xml") != 0) return 0;
    if (n == 10) return 1;
    char sep = path[n - 11];
    if (sep != '\\' && sep != '/') return 0;
    if (n >= 17) {
        const char *dir = path + (n - 17);
        if (_strnicmp(dir, "levels", 6) == 0 && (n == 17 || path[n - 18] == '\\' || path[n - 18] == '/')) {
            return 1;
        }
    }
    return 0;
}

static int zea_needs_xml_normalize(const char *buf, size_t len)
{
    const char *p = buf;
    const char *end = buf + len;
    while (p < end) {
        const char *lt = (const char *)memchr(p, '<', (size_t)(end - p));
        if (!lt) break;
        if ((size_t)(end - lt) >= 4 && memcmp(lt, "<!--", 4) == 0) {
            const char *ce = strstr(lt + 4, "-->");
            p = ce ? (ce + 3) : end;
            continue;
        }
        const char *ts = lt + 1;
        while (ts < end && isspace((unsigned char)*ts)) ts++;
        if (ts < end && *ts == '/') {
            ts++;
            while (ts < end && isspace((unsigned char)*ts)) ts++;
        }
        const char *te = ts;
        while (te < end && !isspace((unsigned char)*te) && *te != '/' && *te != '>') te++;
        size_t tl = (size_t)(te - ts);
        if (tl == 13 && _strnicmp(ts, "AdventureMode", 13) == 0) return 1;
        if (tl > 16 && is_stage_prog_tag(ts, tl)) return 1;
        p = (te > lt) ? te : (lt + 1);
    }
    return 0;
}

static char *zea_normalize_levels_xml(const char *src, size_t len, size_t *out_len)
{
    char *dst = (char *)malloc(len + 1u);
    if (!dst) return NULL;
    size_t o = 0;
    const char *p = src;
    const char *end = src + len;

    while (p < end) {
        const char *lt = (const char *)memchr(p, '<', (size_t)(end - p));
        if (!lt) {
            size_t rem = (size_t)(end - p);
            memcpy(dst + o, p, rem);
            o += rem;
            break;
        }
        if (lt > p) {
            size_t pre = (size_t)(lt - p);
            memcpy(dst + o, p, pre);
            o += pre;
        }
        if ((size_t)(end - lt) >= 4 && memcmp(lt, "<!--", 4) == 0) {
            const char *ce = strstr(lt + 4, "-->");
            const char *nxt = ce ? (ce + 3) : end;
            memcpy(dst + o, lt, (size_t)(nxt - lt));
            o += (size_t)(nxt - lt);
            p = nxt;
            continue;
        }
        const char *gt = (const char *)memchr(lt + 1, '>', (size_t)(end - (lt + 1)));
        if (!gt) {
            size_t rem = (size_t)(end - lt);
            memcpy(dst + o, lt, rem);
            o += rem;
            break;
        }
        const char *ts = lt + 1;
        while (ts < gt && isspace((unsigned char)*ts)) ts++;
        int is_close = 0;
        const char *name_s = ts;
        if (name_s < gt && *name_s == '/') {
            is_close = 1;
            name_s++;
            while (name_s < gt && isspace((unsigned char)*name_s)) name_s++;
        }
        const char *name_e = name_s;
        while (name_e < gt && !isspace((unsigned char)*name_e) && *name_e != '/' && *name_e != '>') name_e++;
        size_t tl = (size_t)(name_e - name_s);

        if (tl == 13 && _strnicmp(name_s, "AdventureMode", 13) == 0) {
            /* Strip <AdventureMode...> and </AdventureMode> wrapper tags completely. */
            p = gt + 1;
            continue;
        }
        if (tl > 16 && is_stage_prog_tag(name_s, tl)) {
            /* Rewrite <StageProgression2...> -> <StageProgression...> (preserving attributes). */
            (void)is_close;
            size_t head = (size_t)((name_s + 16) - lt);
            size_t tail = (size_t)((gt + 1) - name_e);
            memcpy(dst + o, lt, head);
            o += head;
            memcpy(dst + o, name_e, tail);
            o += tail;
            p = gt + 1;
            continue;
        }

        size_t tsz = (size_t)((gt + 1) - lt);
        memcpy(dst + o, lt, tsz);
        o += tsz;
        p = gt + 1;
    }
    dst[o] = '\0';
    *out_len = o;
    return dst;
}

static HANDLE WINAPI hk_ZeaCreateFileA(LPCSTR lpFileName, DWORD dwAccess, DWORD dwShare,
                                       LPSECURITY_ATTRIBUTES lpSA, DWORD dwDisp, DWORD dwFlags, HANDLE hTpl)
{
    HANDLE h = g_origCreateFileA(lpFileName, dwAccess, dwShare, lpSA, dwDisp, dwFlags, hTpl);
    if (h == INVALID_HANDLE_VALUE) return h;
    if ((dwAccess & GENERIC_WRITE) != 0 || !zea_is_levels_xml_path(lpFileName)) return h;

    DWORD hi = 0;
    DWORD sz = g_origGetFileSize ? g_origGetFileSize(h, &hi) : GetFileSize(h, &hi);
    if (sz == INVALID_FILE_SIZE || hi != 0 || sz == 0 || sz > 8u * 1024u * 1024u) return h;

    char *raw = (char *)malloc((size_t)sz + 1u);
    if (!raw) return h;
    DWORD rd = 0;
    BOOL ok = g_origReadFile ? g_origReadFile(h, raw, sz, &rd, NULL) : ReadFile(h, raw, sz, &rd, NULL);
    if (g_origSetFilePointer) g_origSetFilePointer(h, 0, NULL, FILE_BEGIN);
    else SetFilePointer(h, 0, NULL, FILE_BEGIN);
    if (!ok || rd == 0) { free(raw); return h; }
    raw[rd] = '\0';

    if (!zea_needs_xml_normalize(raw, rd)) {
        free(raw);
        return h;
    }

    size_t norm_len = 0;
    char *norm = zea_normalize_levels_xml(raw, rd, &norm_len);
    free(raw);
    if (!norm) return h;

    int slot = -1;
    ensure_cs();
    EnterCriticalSection(&g_cs);
    for (int i = 0; i < ZEA_VIRT_SLOTS; ++i) {
        if (!g_zea_vfiles[i].used) {
            g_zea_vfiles[i].used = 1;
            g_zea_vfiles[i].data = norm;
            g_zea_vfiles[i].len = norm_len;
            g_zea_vfiles[i].pos = 0;
            slot = i;
            break;
        }
    }
    LeaveCriticalSection(&g_cs);

    if (slot < 0) {
        free(norm);
        return h;
    }
    if (g_origCloseHandle) g_origCloseHandle(h);
    else CloseHandle(h);
    zea_log("Virtual levels.xml normalized (<AdventureMode>/<StageProgression2..N>): %u -> %u bytes (slot=%d)",
            (unsigned)rd, (unsigned)norm_len, slot);
    return (HANDLE)(ZEA_VIRT_HANDLE_BASE + (uintptr_t)slot);
}

static BOOL WINAPI hk_ZeaReadFile(HANDLE hFile, LPVOID lpBuf, DWORD nBytes, LPDWORD lpRead, LPOVERLAPPED lpOv)
{
    int slot = zea_vhandle_to_slot(hFile);
    if (slot < 0) return g_origReadFile(hFile, lpBuf, nBytes, lpRead, lpOv);
    if (!lpBuf) { if (lpRead) *lpRead = 0; return FALSE; }
    ZeaVirtFile *vf = &g_zea_vfiles[slot];
    size_t avail = (vf->pos < vf->len) ? (vf->len - vf->pos) : 0u;
    size_t take = (nBytes < avail) ? (size_t)nBytes : avail;
    if (take > 0) {
        memcpy(lpBuf, vf->data + vf->pos, take);
        vf->pos += take;
    }
    if (lpRead) *lpRead = (DWORD)take;
    return TRUE;
}

static DWORD WINAPI hk_ZeaGetFileSize(HANDLE hFile, LPDWORD lpHigh)
{
    int slot = zea_vhandle_to_slot(hFile);
    if (slot < 0) return g_origGetFileSize(hFile, lpHigh);
    if (lpHigh) *lpHigh = 0;
    return (DWORD)g_zea_vfiles[slot].len;
}

static DWORD WINAPI hk_ZeaGetFileType(HANDLE hFile)
{
    if (zea_vhandle_to_slot(hFile) >= 0) return FILE_TYPE_DISK;
    return g_origGetFileType ? g_origGetFileType(hFile) : GetFileType(hFile);
}

static DWORD WINAPI hk_ZeaSetFilePointer(HANDLE hFile, LONG lDist, PLONG lpHigh, DWORD dwMethod)
{
    int slot = zea_vhandle_to_slot(hFile);
    if (slot < 0) return g_origSetFilePointer(hFile, lDist, lpHigh, dwMethod);
    ZeaVirtFile *vf = &g_zea_vfiles[slot];
    long long base = 0;
    if (dwMethod == FILE_CURRENT) base = (long long)vf->pos;
    else if (dwMethod == FILE_END) base = (long long)vf->len;
    long long np = base + (long long)lDist;
    if (np < 0) np = 0;
    if (np > (long long)vf->len) np = (long long)vf->len;
    vf->pos = (size_t)np;
    if (lpHigh) *lpHigh = 0;
    return (DWORD)vf->pos;
}

static BOOL WINAPI hk_ZeaCloseHandle(HANDLE hFile)
{
    int slot = zea_vhandle_to_slot(hFile);
    if (slot < 0) return g_origCloseHandle(hFile);
    ensure_cs();
    EnterCriticalSection(&g_cs);
    free(g_zea_vfiles[slot].data);
    memset(&g_zea_vfiles[slot], 0, sizeof(g_zea_vfiles[slot]));
    LeaveCriticalSection(&g_cs);
    return TRUE;
}

static int zea_patch_iat_slot(void **slot, void *detour, void **out_orig)
{
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &old)) return 0;
    if (out_orig) *out_orig = *slot;
    *slot = detour;
    VirtualProtect(slot, sizeof(void *), old, &old);
    return 1;
}

static void zea_install_xml_iat_hooks(void)
{
    if (g_zea_iat_installed) return;
    HMODULE exe = GetModuleHandleA(NULL);
    if (!exe) return;
    uint8_t *base = (uint8_t *)exe;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    DWORD imp_rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!imp_rva) return;

    for (const IMAGE_IMPORT_DESCRIPTOR *imp = (const IMAGE_IMPORT_DESCRIPTOR *)(base + imp_rva);
         imp->Name; ++imp) {
        const char *dll = (const char *)(base + imp->Name);
        if (_stricmp(dll, "KERNEL32.DLL") != 0) continue;
        const IMAGE_THUNK_DATA *orig_t = (const IMAGE_THUNK_DATA *)(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        IMAGE_THUNK_DATA *iat_t = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk);
        for (; orig_t->u1.AddressOfData; ++orig_t, ++iat_t) {
            if (IMAGE_SNAP_BY_ORDINAL(orig_t->u1.Ordinal)) continue;
            const IMAGE_IMPORT_BY_NAME *ibn = (const IMAGE_IMPORT_BY_NAME *)(base + orig_t->u1.AddressOfData);
            const char *fn = (const char *)ibn->Name;
            void **slot = (void **)&iat_t->u1.Function;
            if (strcmp(fn, "CreateFileA") == 0 && !g_iat_create_slot) {
                g_iat_create_slot = slot;
                zea_patch_iat_slot(slot, (void *)hk_ZeaCreateFileA, (void **)&g_origCreateFileA);
            } else if (strcmp(fn, "ReadFile") == 0 && !g_iat_read_slot) {
                g_iat_read_slot = slot;
                zea_patch_iat_slot(slot, (void *)hk_ZeaReadFile, (void **)&g_origReadFile);
            } else if (strcmp(fn, "GetFileSize") == 0 && !g_iat_size_slot) {
                g_iat_size_slot = slot;
                zea_patch_iat_slot(slot, (void *)hk_ZeaGetFileSize, (void **)&g_origGetFileSize);
            } else if (strcmp(fn, "GetFileType") == 0 && !g_iat_type_slot) {
                g_iat_type_slot = slot;
                zea_patch_iat_slot(slot, (void *)hk_ZeaGetFileType, (void **)&g_origGetFileType);
            } else if (strcmp(fn, "SetFilePointer") == 0 && !g_iat_seek_slot) {
                g_iat_seek_slot = slot;
                zea_patch_iat_slot(slot, (void *)hk_ZeaSetFilePointer, (void **)&g_origSetFilePointer);
            } else if (strcmp(fn, "CloseHandle") == 0 && !g_iat_close_slot) {
                g_iat_close_slot = slot;
                zea_patch_iat_slot(slot, (void *)hk_ZeaCloseHandle, (void **)&g_origCloseHandle);
            }
        }
    }
    g_zea_iat_installed = 1;
}

static void zea_remove_xml_iat_hooks(void)
{
    if (!g_zea_iat_installed) return;
    if (g_iat_create_slot && g_origCreateFileA)    zea_patch_iat_slot(g_iat_create_slot, (void *)g_origCreateFileA, NULL);
    if (g_iat_read_slot   && g_origReadFile)       zea_patch_iat_slot(g_iat_read_slot,   (void *)g_origReadFile, NULL);
    if (g_iat_size_slot   && g_origGetFileSize)    zea_patch_iat_slot(g_iat_size_slot,   (void *)g_origGetFileSize, NULL);
    if (g_iat_type_slot   && g_origGetFileType)    zea_patch_iat_slot(g_iat_type_slot,   (void *)g_origGetFileType, NULL);
    if (g_iat_seek_slot   && g_origSetFilePointer) zea_patch_iat_slot(g_iat_seek_slot,   (void *)g_origSetFilePointer, NULL);
    if (g_iat_close_slot  && g_origCloseHandle)    zea_patch_iat_slot(g_iat_close_slot,  (void *)g_origCloseHandle, NULL);
    for (int i = 0; i < ZEA_VIRT_SLOTS; ++i) {
        free(g_zea_vfiles[i].data);
        memset(&g_zea_vfiles[i], 0, sizeof(g_zea_vfiles[i]));
    }
    g_zea_iat_installed = 0;
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved)
{
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        zea_install_xml_iat_hooks();
        resolve_and_install_hooks();
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        zea_remove_xml_iat_hooks();
        if (g_active_adv_idx != 0) {
            select_adventure_internal(0);
        } else if (g_level_mgr && g_has_normal_vec && !IsBadWritePtr((uint8_t *)g_level_mgr + g_mstages_first_off, 12)) {
            memcpy((uint8_t *)g_level_mgr + g_mstages_first_off, &g_normal_stages_vec, 12);
        }
        restore_vtable_slot(&g_mm_btndep_slot,  (void **)&g_origMMButtonDepress);
        restore_vtable_slot(&g_adv_draw_slot,   (void **)&g_origAdvDraw);
        restore_vtable_slot(&g_dlg_draw_slot,   (void **)&g_origDlgDraw);
        restore_vtable_slot(&g_dlg_leave_slot,  (void **)&g_origDlgMouseLeave);
        restore_vtable_slot(&g_dlg_move_slot,   (void **)&g_origDlgMouseMove);
        restore_vtable_slot(&g_dlg_down_slot,   (void **)&g_origDlgMouseDown);
        restore_vtable_slot(&g_dlg_up_slot,     (void **)&g_origDlgMouseUp);
        restore_vtable_slot(&g_dlg_btndep_slot, (void **)&g_origDlgButtonDepress);

        zhu_uninstall_trampoline(&g_hkParseStage);
        zhu_uninstall_trampoline(&g_hkGetSaveGameName);
        zhu_uninstall_trampoline(&g_hkGetHighScores);
        zhu_uninstall_trampoline(&g_hkAddHighScore);
        zhu_uninstall_trampoline(&g_hkSaveDetails);
        zhu_uninstall_trampoline(&g_hkDrawScreen);

        if (g_cs_init == 2) {
            DeleteCriticalSection(&g_cs);
            g_cs_init = 0;
        }
    }
    return TRUE;
}
