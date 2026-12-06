/* zumacustompath.c - Relative Forward/Backward Level Asset Path Resolver
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite (Full & Lite Edition compatible)
 *
 * Architecture:
 *   - 100% AOB dynamic resolution (zero hardcoded virtual addresses)
 *   - ZERO static imports from any sibling sidecar DLL
 *   - Hooks LevelParser::FixFileName (FUN_0040a4c0) cleanly via 6-byte trampoline
 *   - Supports XML-valid relative forward/backward paths across id, dir, image,
 *     curve, curve1..N, <Sprite>, <Cutout>, <BackgroundAlpha>, and <Variant>:
 *       * bare ("bg")              -> <baseDir>/bg
 *       * "./sub/bg"               -> <baseDir>/sub/bg
 *       * "../shared/bg"           -> parent-relative, canonicalized
 *       * "../../custom/bg"        -> multi-step backward, clamped at game root
 *       * "/custom/bg" or "@/..."  -> anchored at game root (Zuma.exe directory)
 *       * "levels/..." / "images/" -> backward-compatible legacy root prefixes
 *       * "sub/bg"                 -> probes <baseDir>/sub/bg first, then root sub/bg
 *   - Hard security clamp: '..' never escapes above the game root folder,
 *     and Windows drive prefixes (e.g. "C:") are stripped/neutralized.
 */
#define ZCP_BUILD
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include "zumacustompath.h"
#include "zuma_hook_util.h"
#include "zuma_conf_path.h"

#define ZCP_MAX_SEGS       64
#define ZCP_MAX_XML_LEVELS 512

typedef int (__cdecl *ZcpIsModuleEnabledFn)(const char *dll_name);
typedef void *(__attribute__((thiscall)) *ZcpStdStrAssignFn)(void *msvc_str, const char *src, uint32_t len);
typedef void *(__attribute__((thiscall)) *ZcpFixFileNameFn)(void *parser_this, void *out_str, const void *in_str);

typedef struct {
    char id[128];
    char dir[256];
} ZcpXmlLevelEntry;

static CRITICAL_SECTION  g_cs;
static volatile LONG     g_cs_inited      = 0;
static volatile LONG     g_hooks_inited   = 0;
static int               g_active         = 0;
static ZHU_Hook          g_hkFixFileName  = {0};
static ZcpFixFileNameFn  g_origFixFileName = NULL;
static ZcpStdStrAssignFn g_fnStdStrAssign = NULL;

static ZcpXmlLevelEntry *g_xml_levels     = NULL;
static int               g_xml_count      = 0;
static int               g_xml_loaded     = 0;

static void ensure_cs(void)
{
    if (InterlockedCompareExchange(&g_cs_inited, 1, 0) == 0) {
        InitializeCriticalSection(&g_cs);
    }
}

static void logf_(const char *fmt, ...)
{
    char logpath[MAX_PATH] = {0};
    char gdir[MAX_PATH] = {0};
    if (zuma_get_game_dir(gdir, sizeof(gdir)) && gdir[0]) {
        snprintf(logpath, sizeof(logpath), "%s\\zumatest.log", gdir);
    } else {
        snprintf(logpath, sizeof(logpath), "zumatest.log");
    }
    if (GetFileAttributesA(logpath) == INVALID_FILE_ATTRIBUTES) return;
    FILE *f = fopen(logpath, "a");
    if (!f) return;
    fprintf(f, "[%8lu][CustomPath] ", (unsigned long)GetTickCount());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

static int zcp_starts_with_ci(const char *s, const char *prefix)
{
    if (!s || !prefix) return 0;
    size_t plen = strlen(prefix);
    return _strnicmp(s, prefix, plen) == 0;
}

static void zcp_norm_slashes(const char *src, char *dst, size_t cap)
{
    if (!dst || cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    while (src[i] && i + 1 < cap) {
        dst[i] = (src[i] == '\\') ? '/' : src[i];
        i++;
    }
    dst[i] = '\0';
}

/* Strip leading drive prefixes ("C:", "C:/") and leading slashes */
static const char *zcp_strip_root_prefix(const char *s)
{
    if (!s) return "";
    if (((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z')) && s[1] == ':') {
        s += 2;
    }
    while (*s == '/') s++;
    return s;
}

/* Canonicalize path relative to game root, clamping any '..' at depth 0 */
static int zcp_canonicalize_rel(const char *in_path, char *out, int cap, int trailing_slash)
{
    if (!out || cap <= 0) return 0;
    out[0] = '\0';
    if (!in_path || !in_path[0]) return 0;

    char work[1024];
    zcp_norm_slashes(in_path, work, sizeof(work));
    const char *p = zcp_strip_root_prefix(work);

    char work2[1024];
    snprintf(work2, sizeof(work2), "%s", p);
    work2[sizeof(work2) - 1] = '\0';

    char *segs[ZCP_MAX_SEGS];
    int top = 0;
    char *cur = work2;
    while (*cur) {
        while (*cur == '/') cur++;
        if (!*cur) break;
        char *slash = strchr(cur, '/');
        if (slash) *slash = '\0';

        if (strcmp(cur, ".") == 0 || cur[0] == '\0') {
            /* skip */
        } else if (strcmp(cur, "..") == 0) {
            if (top > 0) top--;
            /* else clamped cleanly at game root */
        } else if (top == 0 && strlen(cur) >= 2 && isalpha((unsigned char)cur[0]) && cur[1] == ':') {
            /* drop stray drive token */
        } else {
            if (top < ZCP_MAX_SEGS) {
                segs[top++] = cur;
            }
        }
        if (!slash) break;
        cur = slash + 1;
    }

    if (top == 0) return 0;

    int pos = 0;
    for (int i = 0; i < top; i++) {
        size_t slen = strlen(segs[i]);
        if (i > 0) {
            if (pos + 1 >= cap) return 0;
            out[pos++] = '/';
        }
        if (pos + (int)slen >= cap) return 0;
        memcpy(out + pos, segs[i], slen);
        pos += (int)slen;
    }
    if (trailing_slash) {
        if (pos + 1 >= cap) return 0;
        out[pos++] = '/';
    }
    out[pos] = '\0';
    return pos > 0 ? 1 : 0;
}

static int zcp_has_known_root_prefix(const char *s)
{
    return zcp_starts_with_ci(s, "levels/") ||
           zcp_starts_with_ci(s, "images/") ||
           zcp_starts_with_ci(s, "imagescustomres/") ||
           zcp_starts_with_ci(s, "transitions/") ||
           zcp_starts_with_ci(s, "music/") ||
           zcp_starts_with_ci(s, "sounds/");
}

static int zcp_dir_exists(const char *path)
{
    if (!path || !path[0]) return 0;
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", path);
    tmp[sizeof(tmp) - 1] = '\0';
    size_t len = strlen(tmp);
    while (len > 0 && (tmp[len - 1] == '/' || tmp[len - 1] == '\\')) {
        tmp[--len] = '\0';
    }
    if (len == 0) return 0;
    DWORD attr = GetFileAttributesA(tmp);
    return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
}

static int zcp_probe_asset_exists(const char *stem_or_file)
{
    if (!stem_or_file || !stem_or_file[0]) return 0;
    DWORD attr = GetFileAttributesA(stem_or_file);
    if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) return 1;

    static const char *const kExts[] = { ".webp", ".png", ".jpg", ".gif", ".dat", ".jpeg", ".tga" };
    char cand[600];
    for (size_t i = 0; i < sizeof(kExts) / sizeof(kExts[0]); i++) {
        snprintf(cand, sizeof(cand), "%s%s", stem_or_file, kExts[i]);
        cand[sizeof(cand) - 1] = '\0';
        attr = GetFileAttributesA(cand);
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) return 1;
    }
    return 0;
}

/* Lightweight attribute scanner for <Graphics id="..." dir="..."> in levels/levels.xml */
static int zcp_extract_xml_attr(const char *tag, size_t tag_len, const char *attr_name, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    size_t alen = strlen(attr_name);
    for (size_t i = 0; i + alen + 2 < tag_len; i++) {
        if (i > 0 && !isspace((unsigned char)tag[i - 1])) continue;
        if (_strnicmp(tag + i, attr_name, alen) != 0) continue;
        size_t j = i + alen;
        while (j < tag_len && isspace((unsigned char)tag[j])) j++;
        if (j >= tag_len || tag[j] != '=') continue;
        j++;
        while (j < tag_len && isspace((unsigned char)tag[j])) j++;
        if (j >= tag_len || (tag[j] != '"' && tag[j] != '\'')) continue;
        char q = tag[j++];
        size_t start = j;
        while (j < tag_len && tag[j] != q) j++;
        size_t vlen = j - start;
        if (vlen >= cap) vlen = cap - 1;
        memcpy(out, tag + start, vlen);
        out[vlen] = '\0';
        return 1;
    }
    return 0;
}

static void zcp_ensure_xml_cache(void)
{
    ensure_cs();
    EnterCriticalSection(&g_cs);
    if (g_xml_loaded) {
        LeaveCriticalSection(&g_cs);
        return;
    }
    g_xml_loaded = 1;

    char xml_path[MAX_PATH] = {0};
    char gdir[MAX_PATH] = {0};
    if (zuma_get_game_dir(gdir, sizeof(gdir)) && gdir[0]) {
        snprintf(xml_path, sizeof(xml_path), "%s\\levels\\levels.xml", gdir);
    } else {
        snprintf(xml_path, sizeof(xml_path), "levels/levels.xml");
    }
    FILE *f = fopen(xml_path, "rb");
    if (!f && strcmp(xml_path, "levels/levels.xml") != 0) {
        f = fopen("levels/levels.xml", "rb");
    }
    if (!f) {
        LeaveCriticalSection(&g_cs);
        return;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 16 * 1024 * 1024) {
        fclose(f);
        LeaveCriticalSection(&g_cs);
        return;
    }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        LeaveCriticalSection(&g_cs);
        return;
    }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[rd] = '\0';

    g_xml_levels = (ZcpXmlLevelEntry *)calloc(ZCP_MAX_XML_LEVELS, sizeof(ZcpXmlLevelEntry));
    if (g_xml_levels) {
        const char *p = buf;
        while (*p && g_xml_count < ZCP_MAX_XML_LEVELS) {
            const char *lt = strchr(p, '<');
            if (!lt) break;
            if (strncmp(lt, "<!--", 4) == 0) {
                const char *ce = strstr(lt + 4, "-->");
                p = ce ? ce + 3 : lt + 4;
                continue;
            }
            const char *gt = strchr(lt, '>');
            if (!gt) break;
            size_t tlen = (size_t)(gt - lt);
            if (tlen > 9 && _strnicmp(lt + 1, "Graphics", 8) == 0 && isspace((unsigned char)lt[9])) {
                char id_buf[128] = {0};
                char dir_buf[256] = {0};
                if (zcp_extract_xml_attr(lt, tlen, "id", id_buf, sizeof(id_buf)) && id_buf[0]) {
                    if (zcp_extract_xml_attr(lt, tlen, "dir", dir_buf, sizeof(dir_buf)) && dir_buf[0]) {
                        snprintf(g_xml_levels[g_xml_count].id, sizeof(g_xml_levels[g_xml_count].id), "%s", id_buf);
                        snprintf(g_xml_levels[g_xml_count].dir, sizeof(g_xml_levels[g_xml_count].dir), "%s", dir_buf);
                        g_xml_count++;
                    }
                }
            }
            p = gt + 1;
        }
    }
    free(buf);
    LeaveCriticalSection(&g_cs);
}

static const char *zcp_lookup_xml_dir(const char *level_id)
{
    if (!level_id || !level_id[0]) return NULL;
    zcp_ensure_xml_cache();
    if (!g_xml_levels || g_xml_count <= 0) return NULL;
    for (int i = 0; i < g_xml_count; i++) {
        if (_stricmp(g_xml_levels[i].id, level_id) == 0) {
            return g_xml_levels[i].dir;
        }
    }
    return NULL;
}

ZCP_API int __cdecl ZCP_ResolveBaseDir(const char *level_id, const char *dir_attr, char *out, int cap)
{
    if (!out || cap <= 0) return 0;
    out[0] = '\0';

    char norm[512];
    char joined[768];

    if (dir_attr && dir_attr[0]) {
        zcp_norm_slashes(dir_attr, norm, sizeof(norm));
        if (norm[0] == '/') {
            return zcp_canonicalize_rel(norm + 1, out, cap, 1);
        }
        if (norm[0] == '@' && norm[1] == '/') {
            return zcp_canonicalize_rel(norm + 2, out, cap, 1);
        }
        if (zcp_has_known_root_prefix(norm)) {
            return zcp_canonicalize_rel(norm, out, cap, 1);
        }
        if (zcp_starts_with_ci(norm, "./") || zcp_starts_with_ci(norm, "../") ||
            strcmp(norm, ".") == 0 || strcmp(norm, "..") == 0) {
            char cand_lev[512] = {0};
            char cand_root[512] = {0};
            snprintf(joined, sizeof(joined), "levels/%s", norm);
            joined[sizeof(joined) - 1] = '\0';
            zcp_canonicalize_rel(joined, cand_lev, sizeof(cand_lev), 1);
            zcp_canonicalize_rel(norm, cand_root, sizeof(cand_root), 1);
            if (cand_lev[0] && zcp_dir_exists(cand_lev)) {
                snprintf(out, (size_t)cap, "%s", cand_lev);
                return 1;
            }
            if (cand_root[0] && zcp_dir_exists(cand_root)) {
                snprintf(out, (size_t)cap, "%s", cand_root);
                return 1;
            }
            if (cand_lev[0]) {
                snprintf(out, (size_t)cap, "%s", cand_lev);
                return 1;
            }
            if (cand_root[0]) {
                snprintf(out, (size_t)cap, "%s", cand_root);
                return 1;
            }
            return 0;
        }
        /* Plain dir attribute (e.g. "world1/longrange" or "custom_root"):
         * prefer levels/<dir> if that directory exists, else root <dir>. */
        char cand_lev[512] = {0};
        char cand_root[512] = {0};
        snprintf(joined, sizeof(joined), "levels/%s", norm);
        joined[sizeof(joined) - 1] = '\0';
        zcp_canonicalize_rel(joined, cand_lev, sizeof(cand_lev), 1);
        zcp_canonicalize_rel(norm, cand_root, sizeof(cand_root), 1);
        if (cand_lev[0] && zcp_dir_exists(cand_lev)) {
            snprintf(out, (size_t)cap, "%s", cand_lev);
            return 1;
        }
        if (cand_root[0]) {
            snprintf(out, (size_t)cap, "%s", cand_root);
            return 1;
        }
        return 0;
    }

    if (!level_id || !level_id[0]) return 0;
    zcp_norm_slashes(level_id, norm, sizeof(norm));
    if (norm[0] == '/') {
        return zcp_canonicalize_rel(norm + 1, out, cap, 1);
    }
    if (norm[0] == '@' && norm[1] == '/') {
        return zcp_canonicalize_rel(norm + 2, out, cap, 1);
    }
    if (zcp_has_known_root_prefix(norm)) {
        return zcp_canonicalize_rel(norm, out, cap, 1);
    }
    snprintf(joined, sizeof(joined), "levels/%s", norm);
    joined[sizeof(joined) - 1] = '\0';
    return zcp_canonicalize_rel(joined, out, cap, 1);
}

ZCP_API int __cdecl ZCP_ResolveAsset(const char *base_dir_or_id, const char *raw_attr, char *out, int cap)
{
    if (!out || cap <= 0) return 0;
    out[0] = '\0';
    if (!raw_attr || !raw_attr[0]) return 0;

    char norm_raw[512];
    zcp_norm_slashes(raw_attr, norm_raw, sizeof(norm_raw));

    /* 1. Root-anchored (/..., @/..., or stripped Windows drive prefix X:...) */
    if (norm_raw[0] == '/') {
        return zcp_canonicalize_rel(norm_raw + 1, out, cap, 0);
    }
    if (norm_raw[0] == '@' && norm_raw[1] == '/') {
        return zcp_canonicalize_rel(norm_raw + 2, out, cap, 0);
    }
    if (isalpha((unsigned char)norm_raw[0]) && norm_raw[1] == ':') {
        return zcp_canonicalize_rel(norm_raw + 2, out, cap, 0);
    }

    /* Resolve active base directory */
    char base[512] = {0};
    if (base_dir_or_id && base_dir_or_id[0]) {
        size_t blen = strlen(base_dir_or_id);
        char last_ch = base_dir_or_id[blen - 1];
        if (last_ch == '/' || last_ch == '\\') {
            ZCP_ResolveBaseDir(NULL, base_dir_or_id, base, sizeof(base));
        } else {
            const char *xml_dir = zcp_lookup_xml_dir(base_dir_or_id);
            ZCP_ResolveBaseDir(base_dir_or_id, xml_dir, base, sizeof(base));
        }
    }

    /* 2. Explicit relative traversal (./ or ../) */
    if (zcp_starts_with_ci(norm_raw, "./") || zcp_starts_with_ci(norm_raw, "../") ||
        strcmp(norm_raw, ".") == 0 || strcmp(norm_raw, "..") == 0) {
        char joined[1024];
        snprintf(joined, sizeof(joined), "%s%s", base, norm_raw);
        joined[sizeof(joined) - 1] = '\0';
        return zcp_canonicalize_rel(joined, out, cap, 0);
    }

    /* 3. Known root game asset directory prefixes (backward-compatible) */
    if (zcp_has_known_root_prefix(norm_raw)) {
        return zcp_canonicalize_rel(norm_raw, out, cap, 0);
    }

    /* 4. Bare filename without slash: join directly with base */
    if (!strchr(norm_raw, '/')) {
        char joined[1024];
        snprintf(joined, sizeof(joined), "%s%s", base, norm_raw);
        joined[sizeof(joined) - 1] = '\0';
        return zcp_canonicalize_rel(joined, out, cap, 0);
    }

    /* 5. Subpath containing '/' without explicit prefix (e.g. "sub/bg" or "pack/bg"):
     * probe base-relative first, then root-relative, defaulting to base-relative. */
    char cand_rel[512] = {0};
    char cand_root[512] = {0};
    char joined[1024];
    snprintf(joined, sizeof(joined), "%s%s", base, norm_raw);
    joined[sizeof(joined) - 1] = '\0';
    zcp_canonicalize_rel(joined, cand_rel, sizeof(cand_rel), 0);
    zcp_canonicalize_rel(norm_raw, cand_root, sizeof(cand_root), 0);

    if (cand_rel[0] && zcp_probe_asset_exists(cand_rel)) {
        snprintf(out, (size_t)cap, "%s", cand_rel);
        return 1;
    }
    if (cand_root[0] && zcp_probe_asset_exists(cand_root)) {
        snprintf(out, (size_t)cap, "%s", cand_root);
        return 1;
    }
    if (cand_rel[0]) {
        snprintf(out, (size_t)cap, "%s", cand_rel);
        return 1;
    }
    if (cand_root[0]) {
        snprintf(out, (size_t)cap, "%s", cand_root);
        return 1;
    }
    return 0;
}

ZCP_API int __cdecl ZCP_SanitizeThumbId(const char *level_id, char *out, int cap)
{
    if (!out || cap <= 0) return 0;
    out[0] = '\0';
    if (!level_id || !level_id[0]) return 0;

    if (!strchr(level_id, '/') && !strchr(level_id, '\\') &&
        !strchr(level_id, ':') && !strstr(level_id, "..")) {
        snprintf(out, (size_t)cap, "%s", level_id);
        out[cap - 1] = '\0';
        return 1;
    }

    char base[512];
    if (!ZCP_ResolveBaseDir(level_id, NULL, base, sizeof(base)) || !base[0]) {
        return 0;
    }
    size_t len = strlen(base);
    while (len > 0 && base[len - 1] == '/') base[--len] = '\0';
    if (len == 0) return 0;

    int pos = 0;
    for (size_t i = 0; i < len && pos + 1 < cap; i++) {
        char c = base[i];
        out[pos++] = (c == '/' || c == '\\' || c == ':') ? '_' : c;
    }
    out[pos] = '\0';
    return pos > 0 ? 1 : 0;
}

/* ------------------------------ Engine Hook ------------------------------ */

static int should_activate(void)
{
    HMODULE hZdc = GetModuleHandleA("zumadllchecker.dll");
    if (hZdc) {
        ZcpIsModuleEnabledFn fn = (ZcpIsModuleEnabledFn)(uintptr_t)GetProcAddress(hZdc, "ZDC_IsModuleEnabled");
        if (fn && !fn("zumacustompath.dll")) return 0;
    }
    char conf[MAX_PATH];
    zuma_conf_resolve_read(conf, sizeof(conf));
    if (conf[0] && GetPrivateProfileIntA("Sidecars", "zumacustompath.dll", 1, conf) == 0) {
        return 0;
    }
    return 1;
}

static void * __attribute__((thiscall)) hk_FixFileName(void *parser_this, void *out_str, const void *in_str)
{
    char base_dir[512] = {0};
    char raw_attr[512] = {0};
    char resolved[512] = {0};

    if (parser_this && !IsBadReadPtr((const uint8_t *)parser_this + 0x38, 0x1C)) {
        zhu_read_msvc_string((const uint8_t *)parser_this + 0x38, base_dir, sizeof(base_dir));
    }
    if (in_str && zhu_read_msvc_string(in_str, raw_attr, sizeof(raw_attr)) &&
        g_fnStdStrAssign && out_str &&
        ZCP_ResolveAsset(base_dir, raw_attr, resolved, sizeof(resolved))) {
        /* Zero-init uninitialized sret std::string before calling assign */
        memset(out_str, 0, 0x1C);
        *(uint32_t *)((uint8_t *)out_str + 0x18) = 15U;
        g_fnStdStrAssign(out_str, resolved, (uint32_t)strlen(resolved));
        return out_str;
    }

    return g_origFixFileName ? g_origFixFileName(parser_this, out_str, in_str) : out_str;
}

static void init_hooks(void)
{
    if (InterlockedCompareExchange(&g_hooks_inited, 1, 0) != 0) return;

    if (!should_activate()) {
        g_active = 0;
        logf_("zumacustompath.dll disabled in config/checker — skipping hooks");
        return;
    }

    g_fnStdStrAssign = (ZcpStdStrAssignFn)(uintptr_t)zhu_get_str_assign(logf_);

    void *pFix = zhu_find_unique_pattern(
        "55 8B EC 83 EC 08 56 57 8B 7D 0C 6A 01 6A 00 8D 45 FC 8B F1 50 8B CF C7 45 F8 00 00 00 00 C6 45 FC 2F E8 ?? ?? ?? ?? 83 F8 FF 75 ?? 6A 01 6A 00 8D 4D ?? 51 8B CF C6 45 ?? 5C E8",
        "LevelParser::FixFileName", logf_);

    if (pFix && g_fnStdStrAssign &&
        zhu_install_trampoline(&g_hkFixFileName, pFix, 6, (void *)hk_FixFileName, "LevelParser::FixFileName", logf_)) {
        g_origFixFileName = (ZcpFixFileNameFn)g_hkFixFileName.trampoline;
        g_active = 1;
        logf_("zumacustompath.dll initialized (FixFileName=%p, assign=%p)", pFix, g_fnStdStrAssign);
    } else {
        g_active = 0;
        logf_("zumacustompath.dll FAILED to resolve FixFileName/assign — hooks inactive");
    }
}

ZCP_API int __cdecl ZCP_IsActive(void)
{
    init_hooks();
    return g_active;
}

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hInst);
        ensure_cs();
        init_hooks();
    } else if (reason == DLL_PROCESS_DETACH) {
        zhu_uninstall_trampoline(&g_hkFixFileName);
        if (g_xml_levels) {
            free(g_xml_levels);
            g_xml_levels = NULL;
        }
    }
    return TRUE;
}
