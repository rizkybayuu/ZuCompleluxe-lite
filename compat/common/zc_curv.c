#include "zc_curv.h"
#include "zc_edition_caps.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ZC_MAX_CURV_POINTS 2000000u

static int rd_bytes(FILE *f, void *buf, size_t n) {
    return fread(buf, 1, n, f) == n;
}

void zc_curv_free(ZcCurv *c) {
    if (!c) return;
    free(c->pts);
    memset(c, 0, sizeof(*c));
}

int zc_curv_load(const char *abs_path, ZcCurv *out) {
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(abs_path, "rb");
    if (!f) return 0;

    char magic[4];
    uint32_t ver = 0, n = 0;
    int is_small = 0, has_tunnels = 1, ok = 0;

    if (!rd_bytes(f, magic, 4) || memcmp(magic, "CURV", 4) != 0) goto done;
    if (!rd_bytes(f, &ver, 4)) goto done;
    if (ver > 2) {
        uint8_t a = 0, b = 0;
        if (!rd_bytes(f, &a, 1) || !rd_bytes(f, &b, 1)) goto done;
        is_small = (a != 0);
        has_tunnels = (b != 0);
    }
    if (!is_small) {
        uint32_t et = 0, bs = 0;
        if (!rd_bytes(f, &et, 4) || !rd_bytes(f, &bs, 4) || bs > (1u << 24)) goto done;
        if (fseek(f, (long)bs, SEEK_CUR) != 0) goto done;
    }
    if (!rd_bytes(f, &n, 4) || n == 0 || n > ZC_MAX_CURV_POINTS) goto done;

    out->pts = (ZcCurvPoint *)calloc(n, sizeof(ZcCurvPoint));
    if (!out->pts) goto done;

    double ox = 0.0, oy = 0.0;
    float total_arc = 0.0f;

    for (uint32_t i = 0; i < n; ++i) {
        double x = 0.0, y = 0.0;
        if (i == 0 || ver <= 1) {
            float fx = 0.0f, fy = 0.0f;
            if (!rd_bytes(f, &fx, 4) || !rd_bytes(f, &fy, 4)) goto done;
            x = fx;
            y = fy;
        } else {
            int8_t dx = 0, dy = 0;
            if (!rd_bytes(f, &dx, 1) || !rd_bytes(f, &dy, 1)) goto done;
            x = ox + (double)dx * 0.01;
            y = oy + (double)dy * 0.01;
        }

        uint8_t t = 0, p = 0;
        if (ver <= 1 || has_tunnels) {
            if (!rd_bytes(f, &t, 1) || !rd_bytes(f, &p, 1)) goto done;
        }
        if (p > 4) p = 4;

        if (i > 0) {
            float ddx = (float)(x - ox);
            float ddy = (float)(y - oy);
            float step = sqrtf(ddx * ddx + ddy * ddy);
            /* Skip portal teleport discontinuities (> 48px single step) so rolling speed stays uniform */
            if (step < 48.0f) {
                total_arc += step;
            }
        }

        out->pts[i].x = (float)x;
        out->pts[i].y = (float)y;
        out->pts[i].arc_dist = total_arc;
        out->pts[i].in_tunnel = t;
        out->pts[i].priority = p;
        ox = x;
        oy = y;
    }

    out->version = ver;
    out->count = n;
    out->total_arc = total_arc;
    ok = 1;

done:
    fclose(f);
    if (!ok) zc_curv_free(out);
    return ok;
}

int zc_curv_sample_at_dist(const ZcCurv *c, float dist, float *out_x, float *out_y, uint8_t *out_tunnel) {
    if (!c || !c->pts || c->count == 0) return 0;
    if (dist <= 0.0f) {
        if (out_x) *out_x = c->pts[0].x;
        if (out_y) *out_y = c->pts[0].y;
        if (out_tunnel) *out_tunnel = c->pts[0].in_tunnel;
        return 1;
    }
    if (dist >= c->total_arc) {
        uint32_t last = c->count - 1;
        if (out_x) *out_x = c->pts[last].x;
        if (out_y) *out_y = c->pts[last].y;
        if (out_tunnel) *out_tunnel = c->pts[last].in_tunnel;
        return 1;
    }

    uint32_t lo = 0, hi = c->count - 1;
    while (lo + 1 < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (c->pts[mid].arc_dist <= dist) lo = mid;
        else hi = mid;
    }

    float d0 = c->pts[lo].arc_dist;
    float d1 = c->pts[hi].arc_dist;
    float t = (d1 > d0 + 1e-5f) ? (dist - d0) / (d1 - d0) : 0.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;

    if (out_x) *out_x = c->pts[lo].x + (c->pts[hi].x - c->pts[lo].x) * t;
    if (out_y) *out_y = c->pts[lo].y + (c->pts[hi].y - c->pts[lo].y) * t;
    if (out_tunnel) *out_tunnel = c->pts[lo].in_tunnel;
    return 1;
}

static int extract_xml_attr(const char *tag, const char *attr, char *out, size_t cap) {
    size_t alen = strlen(attr);
    const char *p = tag;
    while (*p) {
        if ((p == tag || isspace((unsigned char)p[-1])) && strncmp(p, attr, alen) == 0) {
            const char *q = p + alen;
            while (*q && isspace((unsigned char)*q)) q++;
            if (*q == '=') {
                q++;
                while (*q && isspace((unsigned char)*q)) q++;
                if (*q == '"' || *q == '\'') {
                    char quote = *q++;
                    const char *end = strchr(q, quote);
                    if (!end) return 0;
                    size_t vlen = (size_t)(end - q);
                    if (vlen >= cap) vlen = cap - 1;
                    memcpy(out, q, vlen);
                    out[vlen] = '\0';
                    return 1;
                }
            }
        }
        p++;
    }
    return 0;
}

int zc_levels_parse(const char *levels_xml_path, ZcLevelList *out) {
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(levels_xml_path, "rb");
    if (!f) return 0;

    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    long sz = ftell(f);
    if (sz <= 0 || sz > 4 * 1024 * 1024) { fclose(f); return 0; }
    rewind(f);

    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return 0; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[rd] = '\0';

    const char *p = buf;
    while (*p && out->count < ZC_MAX_LEVELS) {
        const char *tag = strstr(p, "<Graphics");
        if (!tag) break;
        if (!isspace((unsigned char)tag[9]) && tag[9] != '>') {
            p = tag + 9;
            continue;
        }
        const char *end = strchr(tag, '>');
        if (!end) break;

        size_t tlen = (size_t)(end - tag + 1);
        char *copy = (char *)malloc(tlen + 1);
        if (!copy) break;
        memcpy(copy, tag, tlen);
        copy[tlen] = '\0';

        ZcLevelDesc desc;
        memset(&desc, 0, sizeof(desc));
        desc.gx = 320;
        desc.gy = 240;

        if (extract_xml_attr(copy, "id", desc.id, sizeof(desc.id))) {
            if (!extract_xml_attr(copy, "dispname", desc.dispname, sizeof(desc.dispname))) {
                snprintf(desc.dispname, sizeof(desc.dispname), "%s", desc.id);
            }
            if (!extract_xml_attr(copy, "image", desc.image, sizeof(desc.image))) {
                snprintf(desc.image, sizeof(desc.image), "%s", desc.id);
            }

            char tmp[32];
            if (extract_xml_attr(copy, "gx", tmp, sizeof(tmp))) desc.gx = atoi(tmp);
            if (extract_xml_attr(copy, "gy", tmp, sizeof(tmp))) desc.gy = atoi(tmp);

            for (int c = 1; c <= ZC_MAX_CURVES && desc.num_curves < ZC_MAX_CURVES_CAP; ++c) {
                char key[16];
                if (c == 1) snprintf(key, sizeof(key), "curve");
                else snprintf(key, sizeof(key), "curve%d", c);
                char cname[96];
                if (extract_xml_attr(copy, key, cname, sizeof(cname)) && cname[0]) {
                    snprintf(desc.curves[desc.num_curves++], 96, "%s", cname);
                }
            }

            if (desc.num_curves > 0) {
                int dup = 0;
                for (int k = 0; k < out->count; ++k) {
                    if (strcmp(out->levels[k].id, desc.id) == 0) { dup = 1; break; }
                }
                if (!dup) {
                    out->levels[out->count++] = desc;
                }
            }
        }

        free(copy);
        p = end + 1;
    }

    free(buf);
    return out->count > 0;
}
