/* zuma_res_merger.h - Dual-Manifest Virtual XML Merger (KERNEL32 IAT Hook)
 *
 * Keeps vanilla properties\resources.xml untouched as the primary manifest and
 * transparently merges optional delta/override entries from
 * properties\resources_extra.xml in memory when Zuma.exe opens
 * properties\resources.xml for reading.
 *
 * Works identically across VC70 (PopCap 1.0, GameHouse, RealArcade) and VC80
 * (PopCap 1.1, Steam) without fragile .text string-pointer redirection or
 * hardcoded offsets.
 *
 * Define ZRM_HOST_UNIT_TEST before including to expose only the pure-C XML
 * merger (zrm_merge_manifests) without <windows.h>.
 */
#ifndef ZUMA_RES_MERGER_H
#define ZUMA_RES_MERGER_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

typedef int (*zrm_sidecar_check_fn)(const char *dll_name);
typedef int (*zrm_probe_ball_rows_fn)(const char *stem);
typedef int (*zrm_asset_exists_fn)(const char *stem);

/* ---- Dynamic string buffer helper ---- */
typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} ZrmBuf;

static int zrm_buf_reserve(ZrmBuf *b, size_t need)
{
    if (b->len + need + 1u <= b->cap) return 1;
    size_t ncap = b->cap ? b->cap * 2u : 16384u;
    while (ncap < b->len + need + 1u) ncap *= 2u;
    char *nd = (char *)realloc(b->data, ncap);
    if (!nd) return 0;
    b->data = nd;
    b->cap = ncap;
    return 1;
}

static int zrm_buf_append(ZrmBuf *b, const char *s, size_t n)
{
    if (!n) return 1;
    if (!zrm_buf_reserve(b, n)) return 0;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 1;
}

static int zrm_buf_append_str(ZrmBuf *b, const char *s)
{
    return s ? zrm_buf_append(b, s, strlen(s)) : 1;
}

/* ---- Portable ASCII helpers ---- */
static char zrm_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int zrm_is_space(char c)
{
    return (c == ' ' || c == '\t' || c == '\r' || c == '\n');
}

static int zrm_is_name_char(char c)
{
    return ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-' || c == ':');
}

static int zrm_streq_ci(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        if (zrm_lower(*a) != zrm_lower(*b)) return 0;
        ++a;
        ++b;
    }
    return (*a == '\0' && *b == '\0');
}

static int zrm_strneq_ci(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        if (zrm_lower(a[i]) != zrm_lower(b[i])) return 0;
    }
    return 1;
}

static char *zrm_strdup_n(const char *s, size_t n)
{
    char *p = (char *)malloc(n + 1u);
    if (!p) return NULL;
    if (n) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static char *zrm_strconcat(const char *a, const char *b)
{
    size_t la = a ? strlen(a) : 0u;
    size_t lb = b ? strlen(b) : 0u;
    char *p = (char *)malloc(la + lb + 1u);
    if (!p) return NULL;
    if (la) memcpy(p, a, la);
    if (lb) memcpy(p + la, b, lb);
    p[la + lb] = '\0';
    return p;
}

/* ---- Minimal PopCap XML tag & attribute parser ---- */
/* Finds closing '>' of a tag starting at '<', respecting quoted strings. */
static size_t zrm_find_tag_end(const char *xml, size_t len, size_t start)
{
    size_t p = start + 1u;
    char quote = 0;
    while (p < len) {
        char ch = xml[p];
        if (quote) {
            if (ch == quote) quote = 0;
        } else if (ch == '"' || ch == '\'') {
            quote = ch;
        } else if (ch == '>') {
            return p + 1u;
        }
        ++p;
    }
    return len;
}

/* Reads attribute value (quoted or PopCap-style unquoted like rows=50 />).
 * Returns 1 if attribute was found. Optionally returns span [out_attr_start, out_attr_end)
 * covering the attribute name=value within [tag, tag+tag_len). */
static int zrm_get_attr(
    const char *tag,
    size_t tag_len,
    const char *attr_name,
    char *out_val,
    size_t out_cap,
    size_t *out_attr_start,
    size_t *out_attr_end
)
{
    size_t alen = strlen(attr_name);
    size_t p = 1u; /* skip '<' */
    while (p < tag_len && zrm_is_name_char(tag[p])) ++p; /* skip element name */

    while (p < tag_len) {
        while (p < tag_len && zrm_is_space(tag[p])) ++p;
        if (p >= tag_len || tag[p] == '>' || tag[p] == '/') break;

        size_t ns = p;
        while (p < tag_len && zrm_is_name_char(tag[p])) ++p;
        size_t nl = p - ns;
        if (nl == 0u) { ++p; continue; }

        while (p < tag_len && zrm_is_space(tag[p])) ++p;
        if (p >= tag_len || tag[p] != '=') {
            continue;
        }
        ++p; /* skip '=' */
        while (p < tag_len && zrm_is_space(tag[p])) ++p;

        size_t vs = p, ve = p;
        if (p < tag_len && (tag[p] == '"' || tag[p] == '\'')) {
            char q = tag[p++];
            vs = p;
            while (p < tag_len && tag[p] != q) ++p;
            ve = p;
            if (p < tag_len && tag[p] == q) ++p;
        } else {
            vs = p;
            while (p < tag_len && !zrm_is_space(tag[p]) && tag[p] != '>') {
                if (tag[p] == '/' && p + 1u < tag_len && tag[p + 1u] == '>') break;
                ++p;
            }
            ve = p;
        }

        if (nl == alen && zrm_strneq_ci(tag + ns, attr_name, alen)) {
            if (out_val && out_cap > 0u) {
                size_t cl = ve - vs;
                if (cl >= out_cap) cl = out_cap - 1u;
                if (cl) memcpy(out_val, tag + vs, cl);
                out_val[cl] = '\0';
            }
            if (out_attr_start) *out_attr_start = ns;
            if (out_attr_end) *out_attr_end = p;
            return 1;
        }
    }
    return 0;
}

/* Strips an attribute (and surrounding extra spaces) from an XML tag. */
static char *zrm_strip_attr(const char *tag, size_t tag_len, const char *attr_name)
{
    size_t as = 0u, ae = 0u;
    if (!zrm_get_attr(tag, tag_len, attr_name, NULL, 0u, &as, &ae)) {
        return zrm_strdup_n(tag, tag_len);
    }
    while (as > 1u && (tag[as - 1u] == ' ' || tag[as - 1u] == '\t')) --as;
    size_t after = ae;
    while (after < tag_len && (tag[after] == ' ' || tag[after] == '\t')) ++after;
    int need_space = (after < tag_len && tag[after] != '/' && tag[after] != '>');

    char *out = (char *)malloc(tag_len + 2u);
    if (!out) return NULL;
    size_t pos = 0u;
    if (as) { memcpy(out, tag, as); pos += as; }
    if (need_space) out[pos++] = ' ';
    else if (after < tag_len && tag[after] == '/' && pos > 0u && out[pos - 1u] != ' ') out[pos++] = ' ';
    if (after < tag_len) {
        memcpy(out + pos, tag + after, tag_len - after);
        pos += (tag_len - after);
    }
    out[pos] = '\0';
    return out;
}

/* Strips requires="..." (and surrounding extra spaces) from an XML tag. */
static char *zrm_strip_requires_attr(const char *tag, size_t tag_len)
{
    return zrm_strip_attr(tag, tag_len, "requires");
}

/* Replaces an existing attribute value or inserts attr="val" before '/>' / '>'. */
static char *zrm_set_attr(const char *tag, size_t tag_len, const char *attr_name, const char *new_val)
{
    if (!tag || !attr_name || !new_val) return NULL;
    size_t alen = strlen(attr_name);
    size_t vlen = strlen(new_val);
    size_t as = 0u, ae = 0u;
    if (zrm_get_attr(tag, tag_len, attr_name, NULL, 0u, &as, &ae)) {
        size_t cap = tag_len + alen + vlen + 8u;
        char *out = (char *)malloc(cap);
        if (!out) return NULL;
        size_t pos = 0u;
        if (as) { memcpy(out, tag, as); pos += as; }
        pos += (size_t)snprintf(out + pos, cap - pos, "%s=\"%s\"", attr_name, new_val);
        if (ae < tag_len) {
            memcpy(out + pos, tag + ae, tag_len - ae);
            pos += (tag_len - ae);
        }
        out[pos] = '\0';
        return out;
    }
    size_t ins = tag_len;
    if (tag_len >= 2u && tag[tag_len - 2u] == '/' && tag[tag_len - 1u] == '>') ins = tag_len - 2u;
    else if (tag_len >= 1u && tag[tag_len - 1u] == '>') ins = tag_len - 1u;
    while (ins > 0u && (tag[ins - 1u] == ' ' || tag[ins - 1u] == '\t')) --ins;

    size_t cap = tag_len + alen + vlen + 10u;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    size_t pos = 0u;
    if (ins) { memcpy(out, tag, ins); pos += ins; }
    pos += (size_t)snprintf(out + pos, cap - pos, " %s=\"%s\" ", attr_name, new_val);
    if (tag_len >= 2u && tag[tag_len - 2u] == '/' && tag[tag_len - 1u] == '>') {
        out[pos++] = '/';
        out[pos++] = '>';
    } else if (tag_len >= 1u && tag[tag_len - 1u] == '>') {
        out[pos - 1u] = '>';
    }
    out[pos] = '\0';
    return out;
}

typedef struct {
    int  found;
    int  rows;
    int  has_alphagrid;
    char alphagrid[128];
} ZrmBaseBallMeta;

static int zrm_base_ball_index(const char *eff_id)
{
    if (!eff_id) return -1;
    if (zrm_streq_ci(eff_id, "IMAGE_BLUE_BALL")   || zrm_streq_ci(eff_id, "BLUE_BALL"))   return 0;
    if (zrm_streq_ci(eff_id, "IMAGE_YELLOW_BALL") || zrm_streq_ci(eff_id, "YELLOW_BALL")) return 1;
    if (zrm_streq_ci(eff_id, "IMAGE_RED_BALL")    || zrm_streq_ci(eff_id, "RED_BALL"))    return 2;
    if (zrm_streq_ci(eff_id, "IMAGE_GREEN_BALL")  || zrm_streq_ci(eff_id, "GREEN_BALL"))  return 3;
    if (zrm_streq_ci(eff_id, "IMAGE_PURPLE_BALL") || zrm_streq_ci(eff_id, "PURPLE_BALL")) return 4;
    if (zrm_streq_ci(eff_id, "IMAGE_WHITE_BALL")  || zrm_streq_ci(eff_id, "WHITE_BALL"))  return 5;
    return -1;
}

static int zrm_extra_ball_donor_index(const char *eff_id)
{
    if (!eff_id) return -1;
    if (zrm_streq_ci(eff_id, "IMAGE_ORANGE_BALL") || zrm_streq_ci(eff_id, "ORANGE_BALL")) return 0;
    if (zrm_streq_ci(eff_id, "IMAGE_NAVY_BALL")   || zrm_streq_ci(eff_id, "NAVY_BALL"))   return 1;
    if (zrm_streq_ci(eff_id, "IMAGE_CYAN_BALL")   || zrm_streq_ci(eff_id, "CYAN_BALL"))   return 2;
    if (zrm_streq_ci(eff_id, "IMAGE_BLACK_BALL")  || zrm_streq_ci(eff_id, "BLACK_BALL"))  return 3;
    if (zrm_streq_ci(eff_id, "IMAGE_CREAM_BALL")  || zrm_streq_ci(eff_id, "CREAM_BALL"))  return 5;
    if (zrm_streq_ci(eff_id, "IMAGE_BROWN_BALL")  || zrm_streq_ci(eff_id, "BROWN_BALL"))  return 3;
    return -1;
}

static int zrm_parse_tag_name(const char *tag, size_t tag_len, const char **out_name, size_t *out_len);

static void zrm_scan_base_balls(const char *base_xml, size_t base_len, ZrmBaseBallMeta meta[6])
{
    memset(meta, 0, 6u * sizeof(ZrmBaseBallMeta));
    size_t p = 0u;
    int in_group = 0;
    char cur_prefix[128] = {0};
    while (p < base_len) {
        if (base_xml[p] != '<') { ++p; continue; }
        if (p + 4u <= base_len && memcmp(base_xml + p, "<!--", 4u) == 0) {
            size_t q = p + 4u;
            while (q + 3u <= base_len && memcmp(base_xml + q, "-->", 3u) != 0) ++q;
            p = (q + 3u <= base_len) ? (q + 3u) : base_len;
            continue;
        }
        if (p + 2u <= base_len && (base_xml[p + 1u] == '?' || base_xml[p + 1u] == '!')) {
            p = zrm_find_tag_end(base_xml, base_len, p);
            continue;
        }
        size_t te = zrm_find_tag_end(base_xml, base_len, p);
        const char *tag = base_xml + p;
        size_t tlen = te - p;
        const char *tname = NULL;
        size_t nlen = 0u;
        int is_close = zrm_parse_tag_name(tag, tlen, &tname, &nlen);
        if (nlen == 9u && zrm_strneq_ci(tname, "Resources", 9u)) {
            in_group = !is_close;
            cur_prefix[0] = '\0';
        } else if (in_group && !is_close && nlen == 11u && zrm_strneq_ci(tname, "SetDefaults", 11u)) {
            char pv[128];
            if (zrm_get_attr(tag, tlen, "idprefix", pv, sizeof(pv), NULL, NULL)) {
                snprintf(cur_prefix, sizeof(cur_prefix), "%s", pv);
            }
        } else if (in_group && !is_close && nlen == 5u && zrm_strneq_ci(tname, "Image", 5u)) {
            char id_attr[256] = {0};
            if (zrm_get_attr(tag, tlen, "id", id_attr, sizeof(id_attr), NULL, NULL) && id_attr[0]) {
                char *eff = zrm_strconcat(cur_prefix, id_attr);
                int idx = zrm_base_ball_index(eff);
                if (idx >= 0) {
                    meta[idx].found = 1;
                    char rv[32] = {0};
                    if (zrm_get_attr(tag, tlen, "rows", rv, sizeof(rv), NULL, NULL) && rv[0]) {
                        int r = atoi(rv);
                        meta[idx].rows = (r > 0) ? r : 50;
                    } else {
                        meta[idx].rows = 50;
                    }
                    char av[128] = {0};
                    if (zrm_get_attr(tag, tlen, "alphagrid", av, sizeof(av), NULL, NULL) && av[0]) {
                        meta[idx].has_alphagrid = 1;
                        snprintf(meta[idx].alphagrid, sizeof(meta[idx].alphagrid), "%s", av);
                    } else {
                        meta[idx].has_alphagrid = 0;
                        meta[idx].alphagrid[0] = '\0';
                    }
                }
                free(eff);
            }
        }
        p = te;
    }
}

/* Checks comma-separated DLL list in requires="..." against callback. */
static int zrm_check_requires(const char *req_str, zrm_sidecar_check_fn is_active)
{
    if (!req_str || !req_str[0]) return 1;
    if (!is_active) return 1;
    const char *p = req_str;
    while (*p) {
        while (*p && (zrm_is_space(*p) || *p == ',')) ++p;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != ',') ++p;
        const char *e = p;
        while (e > s && zrm_is_space(e[-1])) --e;
        if (e > s) {
            char name[128];
            size_t n = (size_t)(e - s);
            if (n >= sizeof(name)) n = sizeof(name) - 1u;
            memcpy(name, s, n);
            name[n] = '\0';
            if (!is_active(name)) return 0;
        }
    }
    return 1;
}

/* Returns resource kind: 0=Image, 1=Sound, 2=Font, -1=other */
static int zrm_parse_res_kind(const char *tag_name, size_t nlen)
{
    if (nlen == 5u && zrm_strneq_ci(tag_name, "Image", 5u)) return 0;
    if (nlen == 5u && zrm_strneq_ci(tag_name, "Sound", 5u)) return 1;
    if (nlen == 4u && zrm_strneq_ci(tag_name, "Font", 4u))  return 2;
    return -1;
}

/* Reads element name starting right after '<'. Returns 1 if closing tag ('</...'). */
static int zrm_parse_tag_name(const char *tag, size_t tag_len, const char **out_name, size_t *out_len)
{
    size_t p = 1u;
    int is_close = 0;
    if (p < tag_len && tag[p] == '/') { is_close = 1; ++p; }
    while (p < tag_len && zrm_is_space(tag[p])) ++p;
    size_t s = p;
    while (p < tag_len && zrm_is_name_char(tag[p])) ++p;
    *out_name = tag + s;
    *out_len = p - s;
    return is_close;
}

static char *zrm_build_setdefaults_tag(const char *path_val, const char *prefix_val)
{
    char buf[512];
    int n = snprintf(buf, sizeof(buf), "<SetDefaults path=\"%s\" idprefix=\"%s\" />",
                     path_val ? path_val : "", prefix_val ? prefix_val : "");
    if (n < 0 || (size_t)n >= sizeof(buf)) return NULL;
    return zrm_strdup_n(buf, (size_t)n);
}

/* ---- Extra entry storage ---- */
typedef struct {
    char *group_id;
    int   kind;         /* 0=Image, 1=Sound, 2=Font */
    char *eff_id;       /* idprefix + id (may be NULL if no id attr) */
    char *sd_tag;       /* effective <SetDefaults path="..." idprefix="..." /> */
    char *clean_tag;    /* resource tag with requires="..." stripped */
    int   emitted;
} ZrmEntry;

typedef struct {
    ZrmEntry *items;
    size_t    count;
    size_t    cap;
} ZrmList;

static void zrm_list_free(ZrmList *l)
{
    for (size_t i = 0; i < l->count; ++i) {
        free(l->items[i].group_id);
        free(l->items[i].eff_id);
        free(l->items[i].sd_tag);
        free(l->items[i].clean_tag);
    }
    free(l->items);
    l->items = NULL;
    l->count = 0u;
    l->cap = 0u;
}

static int zrm_list_push(ZrmList *l, const char *group_id, int kind,
                         const char *eff_id, const char *sd_tag, const char *clean_tag)
{
    if (l->count >= l->cap) {
        size_t ncap = l->cap ? l->cap * 2u : 64u;
        ZrmEntry *ni = (ZrmEntry *)realloc(l->items, ncap * sizeof(ZrmEntry));
        if (!ni) return 0;
        l->items = ni;
        l->cap = ncap;
    }
    ZrmEntry *e = &l->items[l->count];
    e->group_id = zrm_strdup_n(group_id, strlen(group_id));
    e->kind = kind;
    e->eff_id = eff_id ? zrm_strdup_n(eff_id, strlen(eff_id)) : NULL;
    e->sd_tag = sd_tag ? zrm_strdup_n(sd_tag, strlen(sd_tag)) : NULL;
    e->clean_tag = zrm_strdup_n(clean_tag, strlen(clean_tag));
    e->emitted = 0;
    if (!e->group_id || !e->clean_tag) {
        free(e->group_id);
        free(e->eff_id);
        free(e->sd_tag);
        free(e->clean_tag);
        return 0;
    }
    l->count++;
    return 1;
}

static int zrm_has_matching_entry(const ZrmList *l, int kind, const char *eff_id)
{
    if (!eff_id || !eff_id[0]) return 0;
    for (size_t i = 0; i < l->count; ++i) {
        if (l->items[i].kind == kind && l->items[i].eff_id &&
            zrm_streq_ci(l->items[i].eff_id, eff_id)) {
            return 1;
        }
    }
    return 0;
}

/* Parse extra_xml into active filtered entries. Duplicates inside extra_xml keep the last one. */
static void zrm_parse_extra(const char *xml, size_t len, zrm_sidecar_check_fn is_active,
                            ZrmList *out_list, int *out_skipped)
{
    size_t p = 0u;
    int in_group = 0;
    int group_active = 0;
    char cur_group[128] = {0};
    char cur_path[256] = {0};
    char cur_prefix[128] = {0};
    int has_sd = 0;

    while (p < len) {
        if (xml[p] != '<') { ++p; continue; }

        /* Skip XML comments */
        if (p + 4u <= len && memcmp(xml + p, "<!--", 4u) == 0) {
            size_t q = p + 4u;
            while (q + 3u <= len) {
                if (memcmp(xml + q, "-->", 3u) == 0) { q += 3u; break; }
                ++q;
            }
            p = q;
            continue;
        }
        /* Skip XML declarations / PI */
        if (p + 2u <= len && (xml[p + 1u] == '?' || xml[p + 1u] == '!')) {
            p = zrm_find_tag_end(xml, len, p);
            continue;
        }

        size_t te = zrm_find_tag_end(xml, len, p);
        const char *tag = xml + p;
        size_t tlen = te - p;
        const char *tname = NULL;
        size_t nlen = 0u;
        int is_close = zrm_parse_tag_name(tag, tlen, &tname, &nlen);

        if (nlen == 9u && zrm_strneq_ci(tname, "Resources", 9u)) {
            if (is_close) {
                in_group = 0;
                group_active = 0;
                cur_group[0] = '\0';
                cur_path[0] = '\0';
                cur_prefix[0] = '\0';
                has_sd = 0;
            } else {
                in_group = 1;
                cur_group[0] = '\0';
                cur_path[0] = '\0';
                cur_prefix[0] = '\0';
                has_sd = 0;
                zrm_get_attr(tag, tlen, "id", cur_group, sizeof(cur_group), NULL, NULL);
                char req[256] = {0};
                if (zrm_get_attr(tag, tlen, "requires", req, sizeof(req), NULL, NULL)) {
                    group_active = zrm_check_requires(req, is_active);
                } else {
                    group_active = 1;
                }
            }
        } else if (in_group && !is_close && nlen == 11u && zrm_strneq_ci(tname, "SetDefaults", 11u)) {
            char pv[256];
            if (zrm_get_attr(tag, tlen, "path", pv, sizeof(pv), NULL, NULL)) {
                snprintf(cur_path, sizeof(cur_path), "%s", pv);
                has_sd = 1;
            }
            if (zrm_get_attr(tag, tlen, "idprefix", pv, sizeof(pv), NULL, NULL)) {
                snprintf(cur_prefix, sizeof(cur_prefix), "%s", pv);
                has_sd = 1;
            }
        } else if (in_group && !is_close) {
            int kind = zrm_parse_res_kind(tname, nlen);
            if (kind >= 0) {
                if (!group_active) {
                    if (out_skipped) (*out_skipped)++;
                } else {
                    char req[256] = {0};
                    int ok = 1;
                    if (zrm_get_attr(tag, tlen, "requires", req, sizeof(req), NULL, NULL)) {
                        ok = zrm_check_requires(req, is_active);
                    }
                    if (!ok) {
                        if (out_skipped) (*out_skipped)++;
                    } else if (cur_group[0]) {
                        char id_attr[256] = {0};
                        char *eff_id = NULL;
                        if (zrm_get_attr(tag, tlen, "id", id_attr, sizeof(id_attr), NULL, NULL) && id_attr[0]) {
                            eff_id = zrm_strconcat(cur_prefix, id_attr);
                        }
                        char *sd_tag = has_sd ? zrm_build_setdefaults_tag(cur_path, cur_prefix) : NULL;
                        char *clean = zrm_strip_requires_attr(tag, tlen);
                        if (clean) {
                            /* If extra_xml itself defines the same (kind, eff_id) twice, keep the later one. */
                            int replaced = 0;
                            if (eff_id) {
                                for (size_t i = 0; i < out_list->count; ++i) {
                                    ZrmEntry *ex = &out_list->items[i];
                                    if (ex->kind == kind && ex->eff_id && zrm_streq_ci(ex->eff_id, eff_id)) {
                                        free(ex->group_id);
                                        free(ex->sd_tag);
                                        free(ex->clean_tag);
                                        ex->group_id = zrm_strdup_n(cur_group, strlen(cur_group));
                                        ex->sd_tag = sd_tag;
                                        ex->clean_tag = clean;
                                        free(eff_id);
                                        sd_tag = NULL;
                                        clean = NULL;
                                        replaced = 1;
                                        break;
                                    }
                                }
                            }
                            if (!replaced) {
                                zrm_list_push(out_list, cur_group, kind, eff_id, sd_tag, clean);
                                free(eff_id);
                                free(sd_tag);
                                free(clean);
                            }
                        } else {
                            free(eff_id);
                            free(sd_tag);
                        }
                    }
                }
            }
        }
        p = te;
    }
}

static int zrm_is_mmbutton_id(const char *eff_id)
{
    if (!eff_id) return 0;
    return zrm_streq_ci(eff_id, "IMAGE_MM_BUTTON") ||
           zrm_streq_ci(eff_id, "IMAGE_MM_BUTTON_TRIGGER") ||
           zrm_streq_ci(eff_id, "MM_BUTTON") ||
           zrm_streq_ci(eff_id, "MM_BUTTON_TRIGGER");
}

static char *zrm_adapt_extra_ball_tag(
    const char *orig_tag,
    const ZrmBaseBallMeta *donor
)
{
    if (!orig_tag || !donor || !donor->found || donor->rows <= 0) return NULL;
    char rows_str[24];
    snprintf(rows_str, sizeof(rows_str), "%d", donor->rows);
    char *t1 = zrm_set_attr(orig_tag, strlen(orig_tag), "rows", rows_str);
    if (!t1) return NULL;
    char *t2 = NULL;
    if (donor->has_alphagrid && donor->alphagrid[0]) {
        t2 = zrm_set_attr(t1, strlen(t1), "alphagrid", donor->alphagrid);
    } else {
        t2 = zrm_strip_attr(t1, strlen(t1), "alphagrid");
    }
    free(t1);
    return t2;
}

/* Extended pure-C dual-manifest merger with dynamic extra-ball rows/alphagrid
 * synchronization and optional physical asset guarding. */
static char *zrm_merge_manifests_ex(
    const char *base_xml,
    size_t base_len,
    const char *extra_xml,
    size_t extra_len,
    zrm_sidecar_check_fn is_active,
    zrm_probe_ball_rows_fn probe_ball_rows,
    zrm_asset_exists_fn asset_exists,
    size_t *out_len,
    int *out_added,
    int *out_overridden,
    int *out_skipped
)
{
    if (out_len) *out_len = 0u;
    if (out_added) *out_added = 0;
    if (out_overridden) *out_overridden = 0;
    if (out_skipped) *out_skipped = 0;
    if (!base_xml || !base_len || !extra_xml || !extra_len) return NULL;

    ZrmBaseBallMeta base_balls[6];
    zrm_scan_base_balls(base_xml, base_len, base_balls);

    ZrmList extras = {0};
    int skipped = 0;
    zrm_parse_extra(extra_xml, extra_len, is_active, &extras, &skipped);

    int is_legacy_full_copy = (zrm_has_matching_entry(&extras, 0, "IMAGE_LOADING_SCREEN") ||
                               zrm_has_matching_entry(&extras, 0, "IMAGE_MM_BACK"));

    /* Guard MM_BUTTON* entries, protect mod base balls from legacy full-copy overrides,
     * and adapt extra-ball rows/alphagrid when synthesized in RAM */
    int has_extra_ball_end = 0;
    size_t keep = 0u;
    for (size_t i = 0; i < extras.count; ++i) {
        ZrmEntry *e = &extras.items[i];
        if (is_legacy_full_copy && e->kind == 0 && zrm_base_ball_index(e->eff_id) >= 0) {
            free(e->group_id); free(e->eff_id); free(e->sd_tag); free(e->clean_tag);
            skipped++;
            continue;
        }
        if (e->kind == 0 && zrm_is_mmbutton_id(e->eff_id) && asset_exists && !asset_exists("mmbutton")) {
            free(e->group_id); free(e->eff_id); free(e->sd_tag); free(e->clean_tag);
            skipped++;
            continue;
        }
        if (e->kind == 0 && e->eff_id && e->clean_tag) {
            int donor_idx = zrm_extra_ball_donor_index(e->eff_id);
            if (donor_idx >= 0 && base_balls[donor_idx].found) {
                char path_attr[128] = {0};
                zrm_get_attr(e->clean_tag, strlen(e->clean_tag), "path", path_attr, sizeof(path_attr), NULL, NULL);
                int pr = (probe_ball_rows && path_attr[0]) ? probe_ball_rows(path_attr) : -1;
                if (pr == 0) {
                    char *adapted = zrm_adapt_extra_ball_tag(e->clean_tag, &base_balls[donor_idx]);
                    if (adapted) {
                        free(e->clean_tag);
                        e->clean_tag = adapted;
                    }
                }
            }
            if (!zrm_streq_ci(e->eff_id, "IMAGE_WHITE_BALL") && !zrm_streq_ci(e->eff_id, "WHITE_BALL")) {
                char al[64] = {0};
                if (zrm_get_attr(e->clean_tag, strlen(e->clean_tag), "alias", al, sizeof(al), NULL, NULL) &&
                    zrm_streq_ci(al, "BALL_END")) {
                    has_extra_ball_end = 1;
                }
            }
        }
        if (keep != i) extras.items[keep] = *e;
        keep++;
    }
    extras.count = keep;

    if (out_skipped) *out_skipped = skipped;

    if (extras.count == 0u) {
        zrm_list_free(&extras);
        return NULL;
    }

    ZrmBuf out = {0};
    if (!zrm_buf_reserve(&out, base_len + extra_len + 1024u)) {
        zrm_list_free(&extras);
        return NULL;
    }

    size_t p = 0u;
    int in_group = 0;
    char cur_group[128] = {0};
    char cur_prefix[128] = {0};
    int added = 0;
    int overridden = 0;

    while (p < base_len) {
        if (base_xml[p] != '<') {
            size_t s = p;
            while (p < base_len && base_xml[p] != '<') ++p;
            if (!zrm_buf_append(&out, base_xml + s, p - s)) goto fail;
            continue;
        }

        /* Copy XML comments verbatim */
        if (p + 4u <= base_len && memcmp(base_xml + p, "<!--", 4u) == 0) {
            size_t q = p + 4u;
            while (q + 3u <= base_len) {
                if (memcmp(base_xml + q, "-->", 3u) == 0) { q += 3u; break; }
                ++q;
            }
            if (!zrm_buf_append(&out, base_xml + p, q - p)) goto fail;
            p = q;
            continue;
        }
        /* Copy XML declarations / PI verbatim */
        if (p + 2u <= base_len && (base_xml[p + 1u] == '?' || base_xml[p + 1u] == '!')) {
            size_t te = zrm_find_tag_end(base_xml, base_len, p);
            if (!zrm_buf_append(&out, base_xml + p, te - p)) goto fail;
            p = te;
            continue;
        }

        size_t te = zrm_find_tag_end(base_xml, base_len, p);
        const char *tag = base_xml + p;
        size_t tlen = te - p;
        const char *tname = NULL;
        size_t nlen = 0u;
        int is_close = zrm_parse_tag_name(tag, tlen, &tname, &nlen);

        if (nlen == 9u && zrm_strneq_ci(tname, "Resources", 9u)) {
            if (!is_close) {
                in_group = 1;
                cur_group[0] = '\0';
                cur_prefix[0] = '\0';
                zrm_get_attr(tag, tlen, "id", cur_group, sizeof(cur_group), NULL, NULL);
                if (!zrm_buf_append(&out, tag, tlen)) goto fail;
            } else {
                /* Emit all active extra entries belonging to cur_group right before </Resources> */
                if (cur_group[0]) {
                    const char *last_sd = NULL;
                    int grp_emitted = 0;
                    for (size_t i = 0; i < extras.count; ++i) {
                        ZrmEntry *e = &extras.items[i];
                        if (e->emitted || !zrm_streq_ci(e->group_id, cur_group)) continue;
                        if (e->sd_tag && (!last_sd || strcmp(last_sd, e->sd_tag) != 0)) {
                            if (!zrm_buf_append_str(&out, "\r\n") ||
                                !zrm_buf_append_str(&out, e->sd_tag)) goto fail;
                            last_sd = e->sd_tag;
                        }
                        if (!zrm_buf_append_str(&out, "\r\n") ||
                            !zrm_buf_append_str(&out, e->clean_tag)) goto fail;
                        e->emitted = 1;
                        grp_emitted++;
                        added++;
                    }
                    if (grp_emitted > 0) {
                        if (!zrm_buf_append_str(&out, "\r\n")) goto fail;
                    }
                }
                if (!zrm_buf_append(&out, tag, tlen)) goto fail;
                in_group = 0;
                cur_group[0] = '\0';
                cur_prefix[0] = '\0';
            }
        } else if (is_close && nlen == 16u && zrm_strneq_ci(tname, "ResourceManifest", 16u)) {
            /* Emit any brand-new resource groups from extra_xml not present in base_xml */
            for (size_t i = 0; i < extras.count; ++i) {
                if (extras.items[i].emitted) continue;
                const char *gid = extras.items[i].group_id;
                char hdr[192];
                snprintf(hdr, sizeof(hdr), "\r\n<Resources id=\"%s\">", gid);
                if (!zrm_buf_append_str(&out, hdr)) goto fail;
                const char *last_sd = NULL;
                for (size_t j = i; j < extras.count; ++j) {
                    ZrmEntry *e = &extras.items[j];
                    if (e->emitted || !zrm_streq_ci(e->group_id, gid)) continue;
                    if (e->sd_tag && (!last_sd || strcmp(last_sd, e->sd_tag) != 0)) {
                        if (!zrm_buf_append_str(&out, "\r\n") ||
                            !zrm_buf_append_str(&out, e->sd_tag)) goto fail;
                        last_sd = e->sd_tag;
                    }
                    if (!zrm_buf_append_str(&out, "\r\n") ||
                        !zrm_buf_append_str(&out, e->clean_tag)) goto fail;
                    e->emitted = 1;
                    added++;
                }
                if (!zrm_buf_append_str(&out, "\r\n</Resources>\r\n")) goto fail;
            }
            if (!zrm_buf_append(&out, tag, tlen)) goto fail;
        } else if (in_group && !is_close && nlen == 11u && zrm_strneq_ci(tname, "SetDefaults", 11u)) {
            char pv[128];
            if (zrm_get_attr(tag, tlen, "idprefix", pv, sizeof(pv), NULL, NULL)) {
                snprintf(cur_prefix, sizeof(cur_prefix), "%s", pv);
            }
            if (!zrm_buf_append(&out, tag, tlen)) goto fail;
        } else if (in_group && !is_close) {
            int kind = zrm_parse_res_kind(tname, nlen);
            if (kind >= 0) {
                char id_attr[256] = {0};
                int omit = 0;
                if (zrm_get_attr(tag, tlen, "id", id_attr, sizeof(id_attr), NULL, NULL) && id_attr[0]) {
                    char *eff_id = zrm_strconcat(cur_prefix, id_attr);
                    if (eff_id) {
                        if (zrm_has_matching_entry(&extras, kind, eff_id)) {
                            omit = 1;
                            overridden++;
                        } else if (kind == 0 && has_extra_ball_end &&
                                   (zrm_streq_ci(eff_id, "IMAGE_WHITE_BALL") || zrm_streq_ci(eff_id, "WHITE_BALL"))) {
                            char al[64] = {0};
                            if (zrm_get_attr(tag, tlen, "alias", al, sizeof(al), NULL, NULL) &&
                                zrm_streq_ci(al, "BALL_END")) {
                                char *stripped = zrm_strip_attr(tag, tlen, "alias");
                                if (stripped) {
                                    int app_ok = zrm_buf_append_str(&out, stripped);
                                    free(stripped);
                                    if (!app_ok) { free(eff_id); goto fail; }
                                    omit = 1;
                                }
                            }
                        }
                        free(eff_id);
                    }
                }
                if (!omit) {
                    if (!zrm_buf_append(&out, tag, tlen)) goto fail;
                }
            } else {
                if (!zrm_buf_append(&out, tag, tlen)) goto fail;
            }
        } else {
            if (!zrm_buf_append(&out, tag, tlen)) goto fail;
        }
        p = te;
    }

    zrm_list_free(&extras);
    if (out_len) *out_len = out.len;
    if (out_added) *out_added = added;
    if (out_overridden) *out_overridden = overridden;
    return out.data;

fail:
    free(out.data);
    zrm_list_free(&extras);
    return NULL;
}

static inline char *zrm_merge_manifests(
    const char *base_xml,
    size_t base_len,
    const char *extra_xml,
    size_t extra_len,
    zrm_sidecar_check_fn is_active,
    size_t *out_len,
    int *out_added,
    int *out_overridden,
    int *out_skipped
)
{
    return zrm_merge_manifests_ex(base_xml, base_len, extra_xml, extra_len,
                                  is_active, NULL, NULL,
                                  out_len, out_added, out_overridden, out_skipped);
}

#ifndef ZRM_HOST_UNIT_TEST
#include <windows.h>
#include "zuma_conf_path.h"

#if defined(__GNUC__) && defined(__i386__)
#define ZRM_ALIGN_STACK __attribute__((force_align_arg_pointer))
#else
#define ZRM_ALIGN_STACK
#endif

#define ZRM_HANDLE_MAGIC 0x5A435200u
#define ZRM_MAX_SLOTS    8

typedef HANDLE (WINAPI *fZrmCreateFileA)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
typedef HANDLE (WINAPI *fZrmCreateFileW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
typedef DWORD  (WINAPI *fZrmGetFileType)(HANDLE);
typedef DWORD  (WINAPI *fZrmGetFileSize)(HANDLE, LPDWORD);
typedef DWORD  (WINAPI *fZrmSetFilePointer)(HANDLE, LONG, PLONG, DWORD);
typedef BOOL   (WINAPI *fZrmReadFile)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
typedef BOOL   (WINAPI *fZrmFlushFileBuffers)(HANDLE);
typedef BOOL   (WINAPI *fZrmCloseHandle)(HANDLE);

static fZrmCreateFileA      g_zrm_real_CreateFileA      = NULL;
static fZrmCreateFileW      g_zrm_real_CreateFileW      = NULL;
static fZrmGetFileType      g_zrm_real_GetFileType      = NULL;
static fZrmGetFileSize      g_zrm_real_GetFileSize      = NULL;
static fZrmSetFilePointer   g_zrm_real_SetFilePointer   = NULL;
static fZrmReadFile         g_zrm_real_ReadFile         = NULL;
static fZrmFlushFileBuffers g_zrm_real_FlushFileBuffers = NULL;
static fZrmCloseHandle      g_zrm_real_CloseHandle      = NULL;

typedef struct {
    int    in_use;
    char  *buf;
    size_t len;
    size_t pos;
} ZrmVirtSlot;

static ZrmVirtSlot      g_zrm_slots[ZRM_MAX_SLOTS];
static CRITICAL_SECTION g_zrm_cs;
static int              g_zrm_cs_init = 0;
static int              g_zrm_installed = 0;
static char             g_zrm_tag[16] = "ZRM";
static void           (*g_zrm_log_fn)(const char *, ...) = NULL;

static void zrm_lock(void)
{
    if (!g_zrm_cs_init) {
        InitializeCriticalSection(&g_zrm_cs);
        g_zrm_cs_init = 1;
    }
    EnterCriticalSection(&g_zrm_cs);
}

static void zrm_unlock(void)
{
    if (g_zrm_cs_init) LeaveCriticalSection(&g_zrm_cs);
}

static int zrm_handle_slot(HANDLE h)
{
    uintptr_t v = (uintptr_t)h;
    if ((v & 0xFFFFFF00u) != ZRM_HANDLE_MAGIC) return -1;
    int idx = (int)(v & 0xFFu);
    if (idx < 0 || idx >= ZRM_MAX_SLOTS) return -1;
    return idx;
}

static int zrm_is_sidecar_active(const char *dll_name)
{
    if (!dll_name || !dll_name[0]) return 1;
    HMODULE hZdc = GetModuleHandleA("zumadllchecker.dll");
    if (hZdc) {
        typedef int (__cdecl *fn_zdc_enabled)(const char *);
        fn_zdc_enabled fn = (fn_zdc_enabled)GetProcAddress(hZdc, "ZDC_IsModuleEnabled");
        if (fn) return fn(dll_name) ? 1 : 0;
    }
    return GetModuleHandleA(dll_name) != NULL ? 1 : 0;
}

/* Match "properties\resources.xml" or "...\properties\resources.xml" (slash/case-insensitive). */
static int zrm_match_resources_xml_path(const char *path, char *out_extra, size_t extra_cap)
{
    if (!path || !path[0]) return 0;
    char norm[MAX_PATH];
    size_t len = strlen(path);
    if (len >= sizeof(norm)) return 0;
    for (size_t i = 0; i < len; ++i) {
        norm[i] = (path[i] == '/') ? '\\' : zrm_lower(path[i]);
    }
    norm[len] = '\0';

    static const char k_rel[] = "properties\\resources.xml";
    static const size_t k_rlen = sizeof(k_rel) - 1u;
    if (len < k_rlen) return 0;
    int matched = 0;
    if (len == k_rlen && memcmp(norm, k_rel, k_rlen) == 0) {
        matched = 1;
    } else if (len > k_rlen && norm[len - k_rlen - 1u] == '\\' &&
               memcmp(norm + len - k_rlen, k_rel, k_rlen) == 0) {
        matched = 1;
    }
    if (!matched) return 0;

    if (out_extra && extra_cap > 0u) {
        /* Preserve original prefix & separator style before "resources.xml" */
        static const char k_base[] = "resources.xml";
        static const char k_ext[]  = "resources_extra.xml";
        size_t base_off = len - (sizeof(k_base) - 1u);
        size_t need = base_off + (sizeof(k_ext) - 1u);
        if (need >= extra_cap) return 0;
        if (base_off) memcpy(out_extra, path, base_off);
        memcpy(out_extra + base_off, k_ext, sizeof(k_ext));
    }
    return 1;
}

static char *zrm_read_file_raw_a(const char *path, size_t *out_len)
{
    if (out_len) *out_len = 0u;
    if (!path || !path[0] || !g_zrm_real_CreateFileA) return NULL;
    HANDLE hf = g_zrm_real_CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                       NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return NULL;
    DWORD hi = 0u;
    DWORD sz = GetFileSize(hf, &hi);
    if (sz == INVALID_FILE_SIZE || hi != 0u || sz == 0u || sz > 16u * 1024u * 1024u) {
        CloseHandle(hf);
        return NULL;
    }
    char *buf = (char *)malloc((size_t)sz + 1u);
    if (!buf) { CloseHandle(hf); return NULL; }
    DWORD total = 0u, got = 0u;
    while (total < sz) {
        if (!ReadFile(hf, buf + total, sz - total, &got, NULL) || got == 0u) break;
        total += got;
    }
    CloseHandle(hf);
    if (total == 0u) { free(buf); return NULL; }
    buf[total] = '\0';
    if (out_len) *out_len = (size_t)total;
    return buf;
}

static int zrm_read_image_dims_win32(const char *path, int *out_w, int *out_h)
{
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!path || !path[0] || !g_zrm_real_CreateFileA) return 0;
    HANDLE hf = g_zrm_real_CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                       NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return 0;
    unsigned char buf[64];
    DWORD got = 0u;
    int ok = 0, w = 0, h = 0;
    if (ReadFile(hf, buf, 32u, &got, NULL) && got >= 10u) {
        if (memcmp(buf, "GIF8", 4) == 0) {
            w = (int)buf[6] | ((int)buf[7] << 8);
            h = (int)buf[8] | ((int)buf[9] << 8);
            ok = (w > 0 && h > 0);
        } else if (got >= 24u && buf[0] == 0x89u && buf[1] == 'P' && buf[2] == 'N' && buf[3] == 'G') {
            w = ((int)buf[16] << 24) | ((int)buf[17] << 16) | ((int)buf[18] << 8) | (int)buf[19];
            h = ((int)buf[20] << 24) | ((int)buf[21] << 16) | ((int)buf[22] << 8) | (int)buf[23];
            ok = (w > 0 && h > 0);
        } else if (got >= 30u && memcmp(buf, "RIFF", 4) == 0 && memcmp(buf + 8, "WEBP", 4) == 0) {
            if (memcmp(buf + 12, "VP8X", 4) == 0) {
                w = 1 + ((int)buf[24] | ((int)buf[25] << 8) | ((int)buf[26] << 16));
                h = 1 + ((int)buf[27] | ((int)buf[28] << 8) | ((int)buf[29] << 16));
                ok = (w > 0 && h > 0);
            } else if (memcmp(buf + 12, "VP8L", 4) == 0 && buf[20] == 0x2Fu) {
                uint32_t bits = (uint32_t)buf[21] | ((uint32_t)buf[22] << 8) |
                                ((uint32_t)buf[23] << 16) | ((uint32_t)buf[24] << 24);
                w = (int)(bits & 0x3FFFu) + 1;
                h = (int)((bits >> 14) & 0x3FFFu) + 1;
                ok = (w > 0 && h > 0);
            } else if (memcmp(buf + 12, "VP8 ", 4) == 0 && buf[23] == 0x9Du && buf[24] == 0x01u && buf[25] == 0x2Au) {
                w = ((int)buf[26] | ((int)buf[27] << 8)) & 0x3FFFu;
                h = ((int)buf[28] | ((int)buf[29] << 8)) & 0x3FFFu;
                ok = (w > 0 && h > 0);
            }
        } else if (buf[0] == 0xFFu && buf[1] == 0xD8u) {
            SetFilePointer(hf, 2, NULL, FILE_BEGIN);
            unsigned char seg[16];
            for (int iter = 0; iter < 128; ++iter) {
                unsigned char m = 0;
                if (!ReadFile(hf, &m, 1u, &got, NULL) || got != 1u) break;
                if (m != 0xFFu) continue;
                while (m == 0xFFu) {
                    if (!ReadFile(hf, &m, 1u, &got, NULL) || got != 1u) { m = 0; break; }
                }
                if (m == 0 || m == 0xD9u || m == 0xDAu) break;
                if (!ReadFile(hf, seg, 2u, &got, NULL) || got != 2u) break;
                unsigned int slen = ((unsigned int)seg[0] << 8) | (unsigned int)seg[1];
                if (slen < 2u) break;
                if (m == 0xC0u || m == 0xC1u || m == 0xC2u) {
                    if (ReadFile(hf, seg, 5u, &got, NULL) && got == 5u) {
                        h = ((int)seg[1] << 8) | (int)seg[2];
                        w = ((int)seg[3] << 8) | (int)seg[4];
                        ok = (w > 0 && h > 0);
                    }
                    break;
                }
                SetFilePointer(hf, (LONG)(slen - 2u), NULL, FILE_CURRENT);
            }
        }
    }
    CloseHandle(hf);
    if (ok) {
        if (out_w) *out_w = w;
        if (out_h) *out_h = h;
    }
    return ok;
}

static int zrm_find_image_file_win32(const char *stem, char *out_path, size_t out_cap)
{
    if (!stem || !stem[0] || !g_zrm_real_CreateFileA) return 0;
    static const char *const k_dirs[2] = { "imagescustomres", "images" };
    static const char *const k_exts[5] = { ".webp", ".png", ".jpg", ".jpeg", ".gif" };
    char gdir[MAX_PATH] = {0};
    zuma_get_game_dir(gdir, MAX_PATH);
    size_t gl = strlen(gdir);
    while (gl > 0u && (gdir[gl - 1u] == '\\' || gdir[gl - 1u] == '/')) gl--;

    for (int d = 0; d < 2; ++d) {
        for (int e = 0; e < 5; ++e) {
            char cand[MAX_PATH * 2];
            snprintf(cand, sizeof(cand), "%s\\%s%s", k_dirs[d], stem, k_exts[e]);
            DWORD attr = GetFileAttributesA(cand);
            if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                if (out_path && out_cap > 0u) snprintf(out_path, out_cap, "%s", cand);
                return 1;
            }
            if (gl > 0u) {
                snprintf(cand, sizeof(cand), "%.*s\\%s\\%s%s", (int)gl, gdir, k_dirs[d], stem, k_exts[e]);
                attr = GetFileAttributesA(cand);
                if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                    if (out_path && out_cap > 0u) snprintf(out_path, out_cap, "%s", cand);
                    return 1;
                }
            }
        }
    }
    return 0;
}

static int zrm_asset_exists_win32(const char *stem)
{
    return zrm_find_image_file_win32(stem, NULL, 0u);
}

static int zrm_probe_ball_rows_win32(const char *stem)
{
    char path[MAX_PATH * 2];
    if (!zrm_find_image_file_win32(stem, path, sizeof(path))) return 0;
    int w = 0, h = 0;
    if (!zrm_read_image_dims_win32(path, &w, &h) || w <= 0 || h <= 0) return -1;
    int rows = (h + (w / 2)) / w;
    return (rows > 0) ? rows : 1;
}

static HANDLE zrm_try_open_merged(const char *base_path, DWORD access, DWORD disp)
{
    if ((access & GENERIC_WRITE) != 0u || disp != OPEN_EXISTING) return INVALID_HANDLE_VALUE;
    char extra_path[MAX_PATH];
    if (!zrm_match_resources_xml_path(base_path, extra_path, sizeof(extra_path))) {
        return INVALID_HANDLE_VALUE;
    }

    size_t extra_len = 0u;
    char *extra_buf = zrm_read_file_raw_a(extra_path, &extra_len);
    if (!extra_buf) {
        char gdir[MAX_PATH] = {0};
        if (zuma_get_game_dir(gdir, MAX_PATH) && gdir[0]) {
            char alt[MAX_PATH];
            snprintf(alt, sizeof(alt), "%s\\properties\\resources_extra.xml", gdir);
            extra_buf = zrm_read_file_raw_a(alt, &extra_len);
        }
    }
    if (!extra_buf) return INVALID_HANDLE_VALUE;

    size_t base_len = 0u;
    char *base_buf = zrm_read_file_raw_a(base_path, &base_len);
    if (!base_buf) {
        free(extra_buf);
        return INVALID_HANDLE_VALUE;
    }

    size_t merged_len = 0u;
    int added = 0, overridden = 0, skipped = 0;
    char *merged = zrm_merge_manifests_ex(base_buf, base_len, extra_buf, extra_len,
                                          zrm_is_sidecar_active,
                                          zrm_probe_ball_rows_win32,
                                          zrm_asset_exists_win32,
                                          &merged_len, &added, &overridden, &skipped);
    free(base_buf);
    free(extra_buf);
    if (!merged || merged_len == 0u) {
        free(merged);
        if (g_zrm_log_fn) {
            g_zrm_log_fn("[%s] resources_extra.xml yielded 0 active entries (skipped=%d); using vanilla resources.xml",
                         g_zrm_tag, skipped);
        }
        return INVALID_HANDLE_VALUE;
    }

    zrm_lock();
    int slot = -1;
    for (int i = 0; i < ZRM_MAX_SLOTS; ++i) {
        if (!g_zrm_slots[i].in_use) { slot = i; break; }
    }
    if (slot < 0) {
        zrm_unlock();
        free(merged);
        return INVALID_HANDLE_VALUE;
    }
    g_zrm_slots[slot].in_use = 1;
    g_zrm_slots[slot].buf = merged;
    g_zrm_slots[slot].len = merged_len;
    g_zrm_slots[slot].pos = 0u;
    zrm_unlock();

    if (g_zrm_log_fn) {
        g_zrm_log_fn("[%s] Merged properties\\resources.xml + properties\\resources_extra.xml (added=%d, overridden=%d, skipped=%d, bytes=%u)",
                     g_zrm_tag, added, overridden, skipped, (unsigned)merged_len);
    }
    SetLastError(0u);
    return (HANDLE)(uintptr_t)(ZRM_HANDLE_MAGIC | (uint32_t)slot);
}

static ZRM_ALIGN_STACK HANDLE WINAPI hk_zrm_CreateFileA(
    LPCSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSA, DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes, HANDLE hTemplateFile
)
{
    if (lpFileName) {
        HANDLE vh = zrm_try_open_merged(lpFileName, dwDesiredAccess, dwCreationDisposition);
        if (vh != INVALID_HANDLE_VALUE) return vh;
    }
    return g_zrm_real_CreateFileA(lpFileName, dwDesiredAccess, dwShareMode,
                                  lpSA, dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
}

static ZRM_ALIGN_STACK HANDLE WINAPI hk_zrm_CreateFileW(
    LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSA, DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes, HANDLE hTemplateFile
)
{
    if (lpFileName) {
        char ascii[MAX_PATH];
        size_t i = 0u;
        while (lpFileName[i] && i + 1u < sizeof(ascii)) {
            ascii[i] = (lpFileName[i] < 128u) ? (char)lpFileName[i] : '?';
            ++i;
        }
        ascii[i] = '\0';
        HANDLE vh = zrm_try_open_merged(ascii, dwDesiredAccess, dwCreationDisposition);
        if (vh != INVALID_HANDLE_VALUE) return vh;
    }
    return g_zrm_real_CreateFileW(lpFileName, dwDesiredAccess, dwShareMode,
                                  lpSA, dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
}

static ZRM_ALIGN_STACK DWORD WINAPI hk_zrm_GetFileType(HANDLE hFile)
{
    int slot = zrm_handle_slot(hFile);
    if (slot >= 0) {
        zrm_lock();
        int ok = g_zrm_slots[slot].in_use;
        zrm_unlock();
        if (ok) return FILE_TYPE_DISK;
    }
    return g_zrm_real_GetFileType(hFile);
}

static ZRM_ALIGN_STACK DWORD WINAPI hk_zrm_GetFileSize(HANDLE hFile, LPDWORD lpFileSizeHigh)
{
    int slot = zrm_handle_slot(hFile);
    if (slot >= 0) {
        zrm_lock();
        if (g_zrm_slots[slot].in_use) {
            DWORD len = (DWORD)g_zrm_slots[slot].len;
            zrm_unlock();
            if (lpFileSizeHigh) *lpFileSizeHigh = 0u;
            SetLastError(0u);
            return len;
        }
        zrm_unlock();
    }
    return g_zrm_real_GetFileSize(hFile, lpFileSizeHigh);
}

static ZRM_ALIGN_STACK DWORD WINAPI hk_zrm_SetFilePointer(
    HANDLE hFile, LONG lDistanceToMove, PLONG lpDistanceToMoveHigh, DWORD dwMoveMethod
)
{
    int slot = zrm_handle_slot(hFile);
    if (slot >= 0) {
        zrm_lock();
        if (g_zrm_slots[slot].in_use) {
            long long base = 0;
            if (dwMoveMethod == FILE_BEGIN) base = 0;
            else if (dwMoveMethod == FILE_CURRENT) base = (long long)g_zrm_slots[slot].pos;
            else if (dwMoveMethod == FILE_END) base = (long long)g_zrm_slots[slot].len;
            else {
                zrm_unlock();
                SetLastError(ERROR_INVALID_PARAMETER);
                return INVALID_SET_FILE_POINTER;
            }
            long long npos = base + (long long)lDistanceToMove;
            if (npos < 0) npos = 0;
            if (npos > (long long)g_zrm_slots[slot].len) npos = (long long)g_zrm_slots[slot].len;
            g_zrm_slots[slot].pos = (size_t)npos;
            zrm_unlock();
            if (lpDistanceToMoveHigh) *lpDistanceToMoveHigh = 0;
            SetLastError(0u);
            return (DWORD)npos;
        }
        zrm_unlock();
    }
    return g_zrm_real_SetFilePointer(hFile, lDistanceToMove, lpDistanceToMoveHigh, dwMoveMethod);
}

static ZRM_ALIGN_STACK BOOL WINAPI hk_zrm_ReadFile(
    HANDLE hFile, LPVOID lpBuffer, DWORD nNumberOfBytesToRead,
    LPDWORD lpNumberOfBytesRead, LPOVERLAPPED lpOverlapped
)
{
    (void)lpOverlapped;
    int slot = zrm_handle_slot(hFile);
    if (slot >= 0) {
        zrm_lock();
        if (g_zrm_slots[slot].in_use) {
            size_t avail = (g_zrm_slots[slot].pos < g_zrm_slots[slot].len)
                ? (g_zrm_slots[slot].len - g_zrm_slots[slot].pos) : 0u;
            size_t take = (nNumberOfBytesToRead < avail) ? (size_t)nNumberOfBytesToRead : avail;
            if (take > 0u && lpBuffer) {
                memcpy(lpBuffer, g_zrm_slots[slot].buf + g_zrm_slots[slot].pos, take);
                g_zrm_slots[slot].pos += take;
            }
            zrm_unlock();
            if (lpNumberOfBytesRead) *lpNumberOfBytesRead = (DWORD)take;
            return TRUE;
        }
        zrm_unlock();
    }
    return g_zrm_real_ReadFile(hFile, lpBuffer, nNumberOfBytesToRead, lpNumberOfBytesRead, lpOverlapped);
}

static ZRM_ALIGN_STACK BOOL WINAPI hk_zrm_FlushFileBuffers(HANDLE hFile)
{
    int slot = zrm_handle_slot(hFile);
    if (slot >= 0) {
        zrm_lock();
        int ok = g_zrm_slots[slot].in_use;
        zrm_unlock();
        if (ok) return TRUE;
    }
    return g_zrm_real_FlushFileBuffers(hFile);
}

static ZRM_ALIGN_STACK BOOL WINAPI hk_zrm_CloseHandle(HANDLE hObject)
{
    int slot = zrm_handle_slot(hObject);
    if (slot >= 0) {
        zrm_lock();
        if (g_zrm_slots[slot].in_use) {
            char *buf = g_zrm_slots[slot].buf;
            g_zrm_slots[slot].in_use = 0;
            g_zrm_slots[slot].buf = NULL;
            g_zrm_slots[slot].len = 0u;
            g_zrm_slots[slot].pos = 0u;
            zrm_unlock();
            free(buf);
            return TRUE;
        }
        zrm_unlock();
    }
    return g_zrm_real_CloseHandle(hObject);
}

static inline int zuma_res_merger_is_installed(void)
{
    return g_zrm_installed;
}

static int zuma_install_res_merger_hook(const char *tag, void (*log_fn)(const char *, ...))
{
    if (g_zrm_installed) return 0;

    HMODULE hZdc = GetModuleHandleA("zumadllchecker.dll");
    if (hZdc) {
        typedef int (__cdecl *fn_zdc_rm)(void);
        fn_zdc_rm fn = (fn_zdc_rm)GetProcAddress(hZdc, "ZDC_IsResMergerInstalled");
        if (fn && fn()) return 0;
    }

    if (tag && tag[0]) snprintf(g_zrm_tag, sizeof(g_zrm_tag), "%s", tag);
    g_zrm_log_fn = log_fn;

    char *base = (char *)GetModuleHandleA(NULL);
    if (!base) return 0;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    DWORD impRVA = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!impRVA) return 0;

    HMODULE hK32 = GetModuleHandleA("kernel32.dll");
    FARPROC pCreateA = hK32 ? GetProcAddress(hK32, "CreateFileA")      : NULL;
    FARPROC pCreateW = hK32 ? GetProcAddress(hK32, "CreateFileW")      : NULL;
    FARPROC pGetType = hK32 ? GetProcAddress(hK32, "GetFileType")      : NULL;
    FARPROC pGetSize = hK32 ? GetProcAddress(hK32, "GetFileSize")      : NULL;
    FARPROC pSetPtr  = hK32 ? GetProcAddress(hK32, "SetFilePointer")   : NULL;
    FARPROC pRead    = hK32 ? GetProcAddress(hK32, "ReadFile")         : NULL;
    FARPROC pFlush   = hK32 ? GetProcAddress(hK32, "FlushFileBuffers") : NULL;
    FARPROC pClose   = hK32 ? GetProcAddress(hK32, "CloseHandle")      : NULL;

    int patched = 0;
    /* Walk ALL import descriptors (GameHouse & RealArcade VC70 have two kernel32.dll descriptors). */
    IMAGE_IMPORT_DESCRIPTOR *imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + impRVA);
    for (; imp->Name; imp++) {
        if (stricmp(base + imp->Name, "kernel32.dll") != 0) continue;
        IMAGE_THUNK_DATA *iat = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk);
        IMAGE_THUNK_DATA *oft = imp->OriginalFirstThunk ? (IMAGE_THUNK_DATA *)(base + imp->OriginalFirstThunk) : NULL;
        for (int idx = 0; iat[idx].u1.Function; idx++) {
            const char *fname = NULL;
            if (oft && !IMAGE_SNAP_BY_ORDINAL(oft[idx].u1.Ordinal)) {
                IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(base + oft[idx].u1.AddressOfData);
                fname = (const char *)ibn->Name;
            }
            FARPROC cur = (FARPROC)(uintptr_t)iat[idx].u1.Function;
            void *hook_fn = NULL;
            void **save_orig = NULL;
            if ((fname && strcmp(fname, "CreateFileA") == 0) || (pCreateA && cur == pCreateA)) {
                hook_fn = (void *)hk_zrm_CreateFileA;      save_orig = (void **)&g_zrm_real_CreateFileA;
            } else if ((fname && strcmp(fname, "CreateFileW") == 0) || (pCreateW && cur == pCreateW)) {
                hook_fn = (void *)hk_zrm_CreateFileW;      save_orig = (void **)&g_zrm_real_CreateFileW;
            } else if ((fname && strcmp(fname, "GetFileType") == 0) || (pGetType && cur == pGetType)) {
                hook_fn = (void *)hk_zrm_GetFileType;      save_orig = (void **)&g_zrm_real_GetFileType;
            } else if ((fname && strcmp(fname, "GetFileSize") == 0) || (pGetSize && cur == pGetSize)) {
                hook_fn = (void *)hk_zrm_GetFileSize;      save_orig = (void **)&g_zrm_real_GetFileSize;
            } else if ((fname && strcmp(fname, "SetFilePointer") == 0) || (pSetPtr && cur == pSetPtr)) {
                hook_fn = (void *)hk_zrm_SetFilePointer;   save_orig = (void **)&g_zrm_real_SetFilePointer;
            } else if ((fname && strcmp(fname, "ReadFile") == 0) || (pRead && cur == pRead)) {
                hook_fn = (void *)hk_zrm_ReadFile;         save_orig = (void **)&g_zrm_real_ReadFile;
            } else if ((fname && strcmp(fname, "FlushFileBuffers") == 0) || (pFlush && cur == pFlush)) {
                hook_fn = (void *)hk_zrm_FlushFileBuffers; save_orig = (void **)&g_zrm_real_FlushFileBuffers;
            } else if ((fname && strcmp(fname, "CloseHandle") == 0) || (pClose && cur == pClose)) {
                hook_fn = (void *)hk_zrm_CloseHandle;      save_orig = (void **)&g_zrm_real_CloseHandle;
            }
            if (hook_fn && cur != (FARPROC)hook_fn) {
                DWORD old = 0;
                if (VirtualProtect(&iat[idx].u1.Function, sizeof(void *), PAGE_EXECUTE_READWRITE, &old)) {
                    if (save_orig && !*save_orig) *save_orig = (void *)cur;
                    iat[idx].u1.Function = (DWORD)(uintptr_t)hook_fn;
                    VirtualProtect(&iat[idx].u1.Function, sizeof(void *), old, &old);
                    patched++;
                }
            }
        }
    }
    if (patched > 0) {
        g_zrm_installed = 1;
        if (log_fn) {
            log_fn("[%s] Installed dual-manifest XML merger IAT hooks (%d KERNEL32 slots: resources.xml + resources_extra.xml)",
                   g_zrm_tag, patched);
        }
    }
    return patched;
}
#endif /* ZRM_HOST_UNIT_TEST */

#endif /* ZUMA_RES_MERGER_H */
