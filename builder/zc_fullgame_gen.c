/* Build-time adaptive assets/full-game/ scanner, manifest generator, and WebP->PNG converter.
 * Zero Python runtime required; compiles cleanly with MinGW gcc + zlib (+ libwebp when available).
 */
#ifdef _WIN32
#include <windows.h>
typedef FILETIME FGMtime;
#else
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define _stricmp strcasecmp
typedef time_t FGMtime;
#endif
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <ctype.h>
#include <zlib.h>

#ifdef ZC_HAS_WEBP
#include "zumawebp_player.h"
#endif

#define FULLGAME_ROOT       "assets/full-game"
#define LITE_CONVERT_ROOT   ".build/lite_fullgame"
#define FULLGAME_RES_BASE   2400

typedef struct {
    char rel_path[768];   /* Normalized relative path inside assets/full-game (forward slashes) */
    char disk_path[1024]; /* Path relative to repo root for windres */
    char domain[128];     /* First path component (e.g. "levels", "imagescustomres") */
    char sub_dir[128];    /* Second component if path has >= 2 slashes, else "" */
    char stem[128];       /* Lowercased base filename without extension */
    bool is_image;
    bool is_webp;
    FGMtime mtime;
} FGEntry;

static FGEntry *g_entries = NULL;
static size_t g_entry_count = 0;
static size_t g_entry_cap = 0;

static void str_tolower_copy(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    size_t i = 0;
    for (; src && src[i] && i + 1 < cap; ++i) {
        dst[i] = (char)tolower((unsigned char)src[i]);
    }
    dst[i] = '\0';
}

static bool has_ext_ci(const char *path, const char *ext) {
    if (!path || !ext) return false;
    size_t lp = strlen(path);
    size_t le = strlen(ext);
    return (lp >= le && _stricmp(path + lp - le, ext) == 0);
}

static bool is_image_path(const char *path) {
    return has_ext_ci(path, ".webp") || has_ext_ci(path, ".png") ||
           has_ext_ci(path, ".jpg")  || has_ext_ci(path, ".jpeg") ||
           has_ext_ci(path, ".gif");
}

static bool is_ignored_file(const char *name) {
    if (!name || !*name) return true;
    if (name[0] == '.') return true;
    if (_stricmp(name, "Thumbs.db") == 0) return true;
    if (_stricmp(name, "desktop.ini") == 0) return true;
    return false;
}

static bool ensure_dir_recursive(const char *dir_path) {
    if (!dir_path || !*dir_path) return false;
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", dir_path);
#ifdef _WIN32
    for (char *p = tmp; *p; ++p) {
        if (*p == '/') *p = '\\';
    }
    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '\\') {
            *p = '\0';
            CreateDirectoryA(tmp, NULL);
            *p = '\\';
        }
    }
    CreateDirectoryA(tmp, NULL);
    DWORD attr = GetFileAttributesA(tmp);
    return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
#else
    for (char *p = tmp; *p; ++p) {
        if (*p == '\\') *p = '/';
    }
    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
    struct stat st;
    return (stat(tmp, &st) == 0 && S_ISDIR(st.st_mode));
#endif
}

static void ensure_parent_dir(const char *file_path) {
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", file_path);
#ifdef _WIN32
    for (char *p = tmp; *p; ++p) {
        if (*p == '/') *p = '\\';
    }
    char *sl = strrchr(tmp, '\\');
#else
    for (char *p = tmp; *p; ++p) {
        if (*p == '\\') *p = '/';
    }
    char *sl = strrchr(tmp, '/');
#endif
    if (sl) {
        *sl = '\0';
        ensure_dir_recursive(tmp);
    }
}

#ifdef ZC_HAS_WEBP
/* ------------------------------ Pure-C RGBA PNG Encoder (-lz) ------------------------------ */

static void wr_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v);
}

static bool write_png_chunk(FILE *fp, const char type[4], const uint8_t *data, uint32_t len) {
    uint8_t hdr[8];
    wr_be32(hdr, len);
    memcpy(hdr + 4, type, 4);
    if (fwrite(hdr, 1, 8, fp) != 8) return false;
    if (len > 0 && fwrite(data, 1, len, fp) != len) return false;

    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, (const Bytef *)type, 4);
    if (len > 0) crc = crc32(crc, (const Bytef *)data, len);
    uint8_t crc_buf[4];
    wr_be32(crc_buf, (uint32_t)crc);
    return (fwrite(crc_buf, 1, 4, fp) == 4);
}

static bool write_rgba_png_from_bgra(const char *out_path, int w, int h, const uint32_t *bgra) {
    if (!out_path || w <= 0 || h <= 0 || !bgra) return false;
    size_t row_bytes = 1u + (size_t)w * 4u;
    size_t raw_sz = row_bytes * (size_t)h;
    uint8_t *raw = (uint8_t *)malloc(raw_sz);
    if (!raw) return false;

    for (int y = 0; y < h; ++y) {
        uint8_t *dst = raw + (size_t)y * row_bytes;
        const uint32_t *src = bgra + (size_t)y * (size_t)w;
        dst[0] = 0; /* Filter type 0: None */
        for (int x = 0; x < w; ++x) {
            uint32_t px = src[x];
            dst[1 + x * 4 + 0] = (uint8_t)((px >> 16) & 0xFF); /* R */
            dst[1 + x * 4 + 1] = (uint8_t)((px >> 8)  & 0xFF); /* G */
            dst[1 + x * 4 + 2] = (uint8_t)( px        & 0xFF); /* B */
            dst[1 + x * 4 + 3] = (uint8_t)((px >> 24) & 0xFF); /* A */
        }
    }

    uLongf comp_cap = compressBound((uLong)raw_sz);
    uint8_t *comp = (uint8_t *)malloc((size_t)comp_cap);
    if (!comp) { free(raw); return false; }

    uLongf comp_len = comp_cap;
    int zrc = compress2(comp, &comp_len, raw, (uLong)raw_sz, 6);
    free(raw);
    if (zrc != Z_OK) { free(comp); return false; }

    ensure_parent_dir(out_path);
    FILE *fp = fopen(out_path, "wb");
    if (!fp) { free(comp); return false; }

    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    uint8_t ihdr[13];
    wr_be32(ihdr + 0, (uint32_t)w);
    wr_be32(ihdr + 4, (uint32_t)h);
    ihdr[8]  = 8; /* Bit depth */
    ihdr[9]  = 6; /* Color type: RGBA */
    ihdr[10] = 0; /* Compression */
    ihdr[11] = 0; /* Filter */
    ihdr[12] = 0; /* Interlace */

    bool ok = (fwrite(sig, 1, 8, fp) == 8) &&
              write_png_chunk(fp, "IHDR", ihdr, 13) &&
              write_png_chunk(fp, "IDAT", comp, (uint32_t)comp_len) &&
              write_png_chunk(fp, "IEND", NULL, 0);

    fclose(fp);
    free(comp);
#ifdef _WIN32
    if (!ok) DeleteFileA(out_path);
#else
    if (!ok) unlink(out_path);
#endif
    return ok;
}
#endif /* ZC_HAS_WEBP */

static bool convert_webp_to_png(const char *in_webp, const char *out_png) {
#ifdef ZC_HAS_WEBP
    WebpPlayer *p = wp_open(in_webp);
    if (!p) {
        fprintf(stderr, "[ERROR] Failed to open WebP %s: %s\n", in_webp, wp_last_error());
        return false;
    }
    wp_update(p, 0);
    int w = wp_width(p);
    int h = wp_height(p);
    const uint32_t *pix = wp_pixels(p);
    bool ok = write_rgba_png_from_bgra(out_png, w, h, pix);
    wp_close(p);
    return ok;
#else
    ensure_parent_dir(out_png);
    char cmd[1200];
    snprintf(cmd, sizeof(cmd), "ffmpeg -y -loglevel error -i \"%s\" -vframes 1 \"%s\"", in_webp, out_png);
#ifdef _WIN32
    if (system(cmd) == 0 && GetFileAttributesA(out_png) != INVALID_FILE_ATTRIBUTES) {
        return true;
    }
#else
    if (system(cmd) == 0 && access(out_png, F_OK) == 0) {
        return true;
    }
#endif
    fprintf(stderr, "[ERROR] WebP conversion unavailable (built without libwebp) for: %s\n", in_webp);
    return false;
#endif
}

/* ------------------------------ Recursive Directory Scanner ------------------------------ */

static void parse_entry_metadata(FGEntry *e) {
    char norm[768];
    snprintf(norm, sizeof(norm), "%s", e->rel_path);
    const char *sl1 = strchr(norm, '/');
    if (sl1) {
        size_t dlen = (size_t)(sl1 - norm);
        if (dlen >= sizeof(e->domain)) dlen = sizeof(e->domain) - 1;
        memcpy(e->domain, norm, dlen);
        e->domain[dlen] = '\0';

        const char *rest = sl1 + 1;
        const char *sl2 = strchr(rest, '/');
        if (sl2) {
            size_t slen = (size_t)(sl2 - rest);
            if (slen >= sizeof(e->sub_dir)) slen = sizeof(e->sub_dir) - 1;
            memcpy(e->sub_dir, rest, slen);
            e->sub_dir[slen] = '\0';
        } else {
            e->sub_dir[0] = '\0';
        }
    } else {
        snprintf(e->domain, sizeof(e->domain), "%s", "");
        e->sub_dir[0] = '\0';
    }

    const char *last_sl = strrchr(norm, '/');
    const char *base = last_sl ? (last_sl + 1) : norm;
    const char *dot = strrchr(base, '.');
    size_t blen = dot ? (size_t)(dot - base) : strlen(base);
    char raw_stem[128];
    if (blen >= sizeof(raw_stem)) blen = sizeof(raw_stem) - 1;
    memcpy(raw_stem, base, blen);
    raw_stem[blen] = '\0';
    str_tolower_copy(e->stem, sizeof(e->stem), raw_stem);

    e->is_image = is_image_path(e->rel_path);
    e->is_webp = has_ext_ci(e->rel_path, ".webp");
}

static void add_entry(const char *rel_path, const char *disk_path, FGMtime mtime) {
    if (g_entry_count >= g_entry_cap) {
        size_t new_cap = g_entry_cap ? g_entry_cap * 2 : 256;
        FGEntry *tmp = (FGEntry *)realloc(g_entries, new_cap * sizeof(FGEntry));
        if (!tmp) { fprintf(stderr, "[ERROR] Out of memory\n"); exit(1); }
        g_entries = tmp;
        g_entry_cap = new_cap;
    }
    FGEntry *e = &g_entries[g_entry_count++];
    memset(e, 0, sizeof(*e));
    snprintf(e->rel_path, sizeof(e->rel_path), "%s", rel_path);
    snprintf(e->disk_path, sizeof(e->disk_path), "%s", disk_path);
    e->mtime = mtime;
    parse_entry_metadata(e);
}

static void scan_dir_recursive(const char *fs_root, const char *rel_prefix) {
#ifdef _WIN32
    char pattern[512];
    if (rel_prefix[0]) snprintf(pattern, sizeof(pattern), "%s/%s/*", fs_root, rel_prefix);
    else snprintf(pattern, sizeof(pattern), "%s/*", fs_root);

    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
        if (is_ignored_file(fd.cFileName)) continue;

        char rel[768];
        if (rel_prefix[0]) snprintf(rel, sizeof(rel), "%s/%s", rel_prefix, fd.cFileName);
        else snprintf(rel, sizeof(rel), "%s", fd.cFileName);

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            scan_dir_recursive(fs_root, rel);
        } else {
            char disk[1024];
            snprintf(disk, sizeof(disk), "%s/%s", fs_root, rel);
            add_entry(rel, disk, fd.ftLastWriteTime);
        }
    } while (FindNextFileA(h, &fd));

    FindClose(h);
#else
    char dir_path[768];
    if (rel_prefix[0]) snprintf(dir_path, sizeof(dir_path), "%s/%s", fs_root, rel_prefix);
    else snprintf(dir_path, sizeof(dir_path), "%s", fs_root);

    DIR *d = opendir(dir_path);
    if (!d) return;

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (is_ignored_file(ent->d_name)) continue;

        char rel[768];
        if (rel_prefix[0]) snprintf(rel, sizeof(rel), "%s/%s", rel_prefix, ent->d_name);
        else snprintf(rel, sizeof(rel), "%s", ent->d_name);

        char disk[1024];
        snprintf(disk, sizeof(disk), "%s/%s", fs_root, rel);

        struct stat st;
        if (stat(disk, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            scan_dir_recursive(fs_root, rel);
        } else {
            add_entry(rel, disk, st.st_mtime);
        }
    }
    closedir(d);
#endif
}

static int cmp_entries_ci(const void *a, const void *b) {
    const FGEntry *ea = (const FGEntry *)a;
    const FGEntry *eb = (const FGEntry *)b;
    return _stricmp(ea->rel_path, eb->rel_path);
}

static bool rel_path_exists(const char *rel_path) {
    for (size_t i = 0; i < g_entry_count; ++i) {
        if (_stricmp(g_entries[i].rel_path, rel_path) == 0) return true;
    }
    return false;
}

static bool file_is_up_to_date(const char *dst_path, FGMtime src_mtime) {
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExA(dst_path, GetFileExInfoStandard, &fad)) return false;
    return (CompareFileTime(&fad.ftLastWriteTime, &src_mtime) >= 0);
#else
    struct stat st;
    if (stat(dst_path, &st) != 0) return false;
    return (st.st_mtime >= src_mtime);
#endif
}

static void write_c_escaped(FILE *fp, const char *s) {
    fputc('"', fp);
    for (const char *p = s; *p; ++p) {
        if (*p == '\\' || *p == '"') fputc('\\', fp);
        fputc(*p, fp);
    }
    fputc('"', fp);
}

static int generate_manifest(bool is_lite) {
    scan_dir_recursive(FULLGAME_ROOT, "");
    if (g_entry_count > 1) {
        qsort(g_entries, g_entry_count, sizeof(FGEntry), cmp_entries_ci);
    }

    FGEntry *active = (FGEntry *)calloc(g_entry_count + 1, sizeof(FGEntry));
    size_t active_count = 0;
    int converted_cnt = 0;

    for (size_t i = 0; i < g_entry_count; ++i) {
        FGEntry cur = g_entries[i];
        if (!cur.domain[0]) continue; /* Ignore stray files outside domain subdirectories */
        if (is_lite && _stricmp(cur.sub_dir, "transitions") == 0) {
            /* zumatransition.dll is Full-only; skip transition video clips in Lite builds */
            continue;
        }

        if (is_lite && cur.is_webp) {
            /* Compute matching .png relative path */
            char png_rel[768];
            size_t len = strlen(cur.rel_path);
            snprintf(png_rel, sizeof(png_rel), "%.*s.png", (int)(len - 5), cur.rel_path);

            /* Prefer explicit .png already on disk beside the .webp */
            if (rel_path_exists(png_rel)) {
                continue;
            }

            /* Automatically convert .webp frame 0 -> .build/lite_fullgame/...png */
            char out_png[1024];
            snprintf(out_png, sizeof(out_png), "%s/%s", LITE_CONVERT_ROOT, png_rel);
            if (!file_is_up_to_date(out_png, cur.mtime)) {
                if (!convert_webp_to_png(cur.disk_path, out_png)) {
                    free(active);
                    return 1;
                }
                converted_cnt++;
            }
            snprintf(cur.rel_path, sizeof(cur.rel_path), "%s", png_rel);
            snprintf(cur.disk_path, sizeof(cur.disk_path), "%.*s", (int)(sizeof(cur.disk_path) - 1), out_png);
            cur.is_webp = false;
            parse_entry_metadata(&cur);
        }

        active[active_count++] = cur;
    }

    ensure_dir_recursive(".build");

    const char *rc_path  = is_lite ? ".build/fullgame_lite.rc"       : ".build/fullgame_full.rc";
    const char *inc_path = is_lite ? ".build/zc_fullgame_lite.inc"   : ".build/zc_fullgame_full.inc";

    FILE *f_rc = fopen(rc_path, "wb");
    FILE *f_inc = fopen(inc_path, "wb");
    if (!f_rc || !f_inc) {
        fprintf(stderr, "[ERROR] Failed to open generated manifest outputs\n");
        if (f_rc) fclose(f_rc);
        if (f_inc) fclose(f_inc);
        free(active);
        return 1;
    }

    fprintf(f_rc, "/* Auto-generated by zc_fullgame_gen (%s) - DO NOT EDIT */\n", is_lite ? "lite" : "full");
    fprintf(f_inc, "/* Auto-generated by zc_fullgame_gen (%s) - DO NOT EDIT */\n", is_lite ? "lite" : "full");
    fprintf(f_inc, "static const ZCFullGameItem ZC_FULLGAME_ITEMS[] = {\n");

    for (size_t i = 0; i < active_count; ++i) {
        int res_id = FULLGAME_RES_BASE + (int)i;
        fprintf(f_rc, "%d RCDATA ", res_id);
        write_c_escaped(f_rc, active[i].disk_path);
        fprintf(f_rc, "\n");

        fprintf(f_inc, "    { %d, ", res_id);
        write_c_escaped(f_inc, active[i].domain);
        fprintf(f_inc, ", ");
        write_c_escaped(f_inc, active[i].sub_dir);
        fprintf(f_inc, ", ");
        write_c_escaped(f_inc, active[i].rel_path);
        fprintf(f_inc, ", ");
        write_c_escaped(f_inc, active[i].stem);
        fprintf(f_inc, ", %s },\n", active[i].is_image ? "true" : "false");
    }

    if (active_count == 0) {
        fprintf(f_inc, "    { 0, NULL, NULL, NULL, NULL, false }\n");
    }
    fprintf(f_inc, "};\n");
    fprintf(f_inc, "static const size_t ZC_FULLGAME_ITEM_COUNT = %u;\n", (unsigned)active_count);

    fclose(f_rc);
    fclose(f_inc);
    free(active);

    printf("[OK] Adaptive full-game manifest (%s): %u item(s)%s\n",
           is_lite ? "lite" : "full", (unsigned)active_count,
           converted_cnt ? ", converted WebP->PNG automatically" : "");
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage:\n  %s full\n  %s lite\n  %s webp2png <in.webp> <out.png>\n",
                argv[0], argv[0], argv[0]);
        return 1;
    }
    if (strcmp(argv[1], "full") == 0) return generate_manifest(false);
    if (strcmp(argv[1], "lite") == 0) return generate_manifest(true);
    if (strcmp(argv[1], "webp2png") == 0 && argc >= 4) {
        return convert_webp_to_png(argv[2], argv[3]) ? 0 : 1;
    }
    fprintf(stderr, "[ERROR] Unknown mode: %s\n", argv[1]);
    return 1;
}
