#include "zc_vfs.h"
#include "zc_edition_caps.h"
#include "zc_curv.h"

#include <ctype.h>
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define ZC_VFS_MAX_CACHED_DIRS 512

typedef struct {
    char    name[256];
    char    lower[256];
    uint8_t is_dir; /* 1 = dir, 0 = regular/other, 2 = unknown */
} ZcVfsFileEntry;

typedef struct {
    char            dir_path[1024];
    int             exists;
    ZcVfsFileEntry *items;
    size_t          count;
} ZcVfsDirEntry;

static pthread_mutex_t g_vfs_mtx = PTHREAD_MUTEX_INITIALIZER;
static ZcVfsDirEntry   g_vfs_dirs[ZC_VFS_MAX_CACHED_DIRS];
static size_t          g_vfs_dir_count = 0;

static void ascii_tolower_copy(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    size_t i = 0;
    for (; i + 1 < cap && src[i]; ++i) {
        dst[i] = (char)tolower((unsigned char)src[i]);
    }
    dst[i] = '\0';
}

static int cmp_vfs_file_entry(const void *a, const void *b) {
    const ZcVfsFileEntry *ea = (const ZcVfsFileEntry *)a;
    const ZcVfsFileEntry *eb = (const ZcVfsFileEntry *)b;
    int c = strcmp(ea->lower, eb->lower);
    if (c != 0) return c;
    return strcmp(ea->name, eb->name);
}

static void clear_vfs_cache_locked(void) {
    for (size_t i = 0; i < g_vfs_dir_count; ++i) {
        free(g_vfs_dirs[i].items);
        g_vfs_dirs[i].items = NULL;
        g_vfs_dirs[i].count = 0;
    }
    g_vfs_dir_count = 0;
}

void zc_vfs_invalidate_cache(void) {
    pthread_mutex_lock(&g_vfs_mtx);
    clear_vfs_cache_locked();
    pthread_mutex_unlock(&g_vfs_mtx);
}

static int is_dir_path(const char *p) {
    struct stat st;
    return p && stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static const ZcVfsDirEntry *get_or_load_dir_locked(const char *dir_path) {
    for (size_t i = 0; i < g_vfs_dir_count; ++i) {
        if (strcmp(g_vfs_dirs[i].dir_path, dir_path) == 0) {
            return &g_vfs_dirs[i];
        }
    }
    if (g_vfs_dir_count >= ZC_VFS_MAX_CACHED_DIRS) {
        clear_vfs_cache_locked();
    }
    ZcVfsDirEntry *slot = &g_vfs_dirs[g_vfs_dir_count++];
    memset(slot, 0, sizeof(*slot));
    snprintf(slot->dir_path, sizeof(slot->dir_path), "%s", dir_path);

    DIR *d = opendir(dir_path);
    if (!d) {
        slot->exists = 0;
        return slot;
    }
    slot->exists = 1;

    size_t cap = 32;
    ZcVfsFileEntry *arr = (ZcVfsFileEntry *)malloc(cap * sizeof(ZcVfsFileEntry));
    size_t n = 0;
    struct dirent *ent;
    while (arr && (ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.' &&
            (ent->d_name[1] == '\0' || (ent->d_name[1] == '.' && ent->d_name[2] == '\0'))) {
            continue;
        }
        if (n >= cap) {
            size_t ncap = cap * 2u;
            ZcVfsFileEntry *tmp = (ZcVfsFileEntry *)realloc(arr, ncap * sizeof(ZcVfsFileEntry));
            if (!tmp) break;
            arr = tmp;
            cap = ncap;
        }
        ZcVfsFileEntry *fe = &arr[n++];
        snprintf(fe->name, sizeof(fe->name), "%s", ent->d_name);
        ascii_tolower_copy(fe->lower, sizeof(fe->lower), fe->name);
        if (ent->d_type == DT_DIR) {
            fe->is_dir = 1;
        } else if (ent->d_type == DT_REG) {
            fe->is_dir = 0;
        } else {
            char full[1280];
            struct stat st;
            snprintf(full, sizeof(full), "%s/%s", dir_path, fe->name);
            if (stat(full, &st) == 0) {
                fe->is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
            } else {
                fe->is_dir = 2;
            }
        }
    }
    closedir(d);

    if (arr && n > 1) {
        qsort(arr, n, sizeof(ZcVfsFileEntry), cmp_vfs_file_entry);
    }
    slot->items = arr;
    slot->count = n;
    return slot;
}

static int find_entry_ci_cached(const char *dir_path, const char *name, char *matched, size_t cap,
                                uint8_t *out_is_dir, int *out_dir_exists) {
    char key[256];
    ascii_tolower_copy(key, sizeof(key), name);

    pthread_mutex_lock(&g_vfs_mtx);
    const ZcVfsDirEntry *dir = get_or_load_dir_locked(dir_path);
    if (out_dir_exists) *out_dir_exists = dir ? dir->exists : 0;
    if (!dir || !dir->exists || dir->count == 0 || !dir->items) {
        pthread_mutex_unlock(&g_vfs_mtx);
        return 0;
    }

    size_t lo = 0, hi = dir->count;
    int found = 0;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        int c = strcmp(key, dir->items[mid].lower);
        if (c == 0) {
            /* If multiple case-variants share the same folded key, prefer exact
             * match first, then lowercase match, rather than middle-index luck. */
            size_t s = mid, e = mid;
            while (s > 0 && strcmp(key, dir->items[s - 1u].lower) == 0) s--;
            while (e + 1u < dir->count && strcmp(key, dir->items[e + 1u].lower) == 0) e++;
            size_t pick = s;
            for (size_t k = s; k <= e; ++k) {
                if (strcmp(dir->items[k].name, name) == 0) {
                    pick = k;
                    break;
                }
                if (strcmp(dir->items[k].name, key) == 0) {
                    pick = k;
                }
            }
            snprintf(matched, cap, "%s", dir->items[pick].name);
            if (out_is_dir) *out_is_dir = dir->items[pick].is_dir;
            found = 1;
            break;
        }
        if (c < 0) hi = mid;
        else lo = mid + 1u;
    }
    pthread_mutex_unlock(&g_vfs_mtx);
    return found;
}

static int resolve_vfs_path_internal(const char *root_dir, const char *rel_path, int want_dir,
                                     char *out_abs, size_t out_cap) {
    if (!root_dir || !out_abs || out_cap < 4) return 0;

    char cur[1024];
    snprintf(cur, sizeof(cur), "%s", root_dir);
    size_t clen = strlen(cur);
    while (clen > 1 && (cur[clen - 1] == '/' || cur[clen - 1] == '\\')) {
        cur[--clen] = '\0';
    }

    char rel_copy[512];
    snprintf(rel_copy, sizeof(rel_copy), "%s", rel_path ? rel_path : "");
    for (char *p = rel_copy; *p; ++p) {
        if (*p == '\\') *p = '/';
    }

    char *cursor = rel_copy;
    while (*cursor == '/') cursor++;
    if (!*cursor) {
        if (!want_dir) return 0;
        if (!is_dir_path(cur)) return 0;
        snprintf(out_abs, out_cap, "%s", cur);
        return 1;
    }

    uint8_t last_is_dir = 2;
    while (*cursor) {
        char *slash = strchr(cursor, '/');
        char seg[256];
        if (slash) {
            size_t len = (size_t)(slash - cursor);
            if (len == 0) { cursor = slash + 1; continue; }
            if (len >= sizeof(seg)) len = sizeof(seg) - 1;
            memcpy(seg, cursor, len);
            seg[len] = '\0';
            cursor = slash + 1;
            while (*cursor == '/') cursor++;
        } else {
            snprintf(seg, sizeof(seg), "%s", cursor);
            cursor += strlen(cursor);
        }

        if (strcmp(seg, ".") == 0) {
            last_is_dir = 1;
            continue;
        }
        char matched[256];
        uint8_t is_dir = 2;
        if (!find_entry_ci_cached(cur, seg, matched, sizeof(matched), &is_dir, NULL)) {
            return 0;
        }
        last_is_dir = is_dir;
        if (*cursor && is_dir == 0) return 0;

        size_t cur_len = strlen(cur);
        if (cur_len + 1 + strlen(matched) + 1 > sizeof(cur)) return 0;
        cur[cur_len] = '/';
        strcpy(cur + cur_len + 1, matched);
    }

    if (want_dir) {
        if (last_is_dir == 0) return 0;
        if (last_is_dir == 2 && !is_dir_path(cur)) return 0;
    } else {
        if (last_is_dir == 1) return 0;
        if (last_is_dir == 2) {
            struct stat st;
            if (stat(cur, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
        }
    }
    snprintf(out_abs, out_cap, "%s", cur);
    return 1;
}

int zc_vfs_resolve_file(const char *root_dir, const char *rel_path, char *out_abs, size_t out_cap) {
    if (!rel_path || !*rel_path) return 0;
    return resolve_vfs_path_internal(root_dir, rel_path, 0, out_abs, out_cap);
}

int zc_vfs_resolve_dir(const char *root_dir, const char *rel_dir, char *out_abs, size_t out_cap) {
    return resolve_vfs_path_internal(root_dir, rel_dir, 1, out_abs, out_cap);
}

static int try_image_with_exts(const char *root_dir, const char *dir_rel, const char *stem, char *out_abs, size_t out_cap) {
#if ZC_HAS_WEBP
    static const char *const kExts[] = { ".webp", ".png", ".jpg", ".jpeg", ".gif" };
#else
    static const char *const kExts[] = { ".png", ".jpg", ".jpeg", ".gif" };
#endif
    char rel[512];
    /* First try exact stem in case an extension is already included */
    if (strchr(stem, '.')) {
        if (dir_rel && dir_rel[0]) snprintf(rel, sizeof(rel), "%s/%s", dir_rel, stem);
        else snprintf(rel, sizeof(rel), "%s", stem);
        if (zc_vfs_resolve_file(root_dir, rel, out_abs, out_cap)) return 1;
    }
    for (size_t i = 0; i < sizeof(kExts) / sizeof(kExts[0]); ++i) {
        if (dir_rel && dir_rel[0]) snprintf(rel, sizeof(rel), "%s/%s%s", dir_rel, stem, kExts[i]);
        else snprintf(rel, sizeof(rel), "%s%s", stem, kExts[i]);
        if (zc_vfs_resolve_file(root_dir, rel, out_abs, out_cap)) return 1;
    }
    return 0;
}

int zc_vfs_resolve_image(const char *root_dir, const char *subdir, const char *stem, char *out_abs, size_t out_cap) {
    if (!root_dir || !stem || !stem[0]) return 0;

    if (subdir && subdir[0]) {
        if (strcasecmp(subdir, "images") == 0) {
            if (try_image_with_exts(root_dir, "imagescustomres", stem, out_abs, out_cap)) return 1;
        }
        if (try_image_with_exts(root_dir, subdir, stem, out_abs, out_cap)) return 1;
    }
    if (try_image_with_exts(root_dir, "imagescustomres", stem, out_abs, out_cap)) return 1;
    if (try_image_with_exts(root_dir, "images", stem, out_abs, out_cap)) return 1;
    return 0;
}

int zc_pak_probe(const char *pak_path, int *out_entry_count) {
    if (out_entry_count) *out_entry_count = 0;
    FILE *f = fopen(pak_path, "rb");
    if (!f) return 0;

    uint8_t hdr[8];
    if (fread(hdr, 1, 8, f) != 8) {
        fclose(f);
        return 0;
    }
    for (int i = 0; i < 8; ++i) hdr[i] ^= 0xF7u;

    uint32_t magic = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 8) | ((uint32_t)hdr[2] << 16) | ((uint32_t)hdr[3] << 24);
    if (magic != 0xBAC04AC0u) {
        fclose(f);
        return 0;
    }

    int count = 0;
    for (;;) {
        uint8_t flag = 0;
        if (fread(&flag, 1, 1, f) != 1) break;
        flag ^= 0xF7u;
        if (flag & 0x80u) break;

        uint8_t nlen = 0;
        if (fread(&nlen, 1, 1, f) != 1) break;
        nlen ^= 0xF7u;

        if (fseek(f, (long)nlen + 12L, SEEK_CUR) != 0) break;
        count++;
        if (count > 20000) break;
    }

    fclose(f);
    if (out_entry_count) *out_entry_count = count;
    return count > 0;
}

void zc_vfs_validate_pc_dir(const char *root_dir, ZcPcDirReport *out) {
    memset(out, 0, sizeof(*out));
    if (!root_dir || !root_dir[0] || !is_dir_path(root_dir)) return;
    out->dir_exists = 1;

    DIR *d = opendir(root_dir);
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            size_t len = strlen(ent->d_name);
            if (len > 4 && strcasecmp(ent->d_name + len - 4, ".exe") == 0) {
                char full[1024];
                snprintf(full, sizeof(full), "%s/%s", root_dir, ent->d_name);
                struct stat st;
                if (stat(full, &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= 300 * 1024) {
                    if (!out->has_exe || strcasecmp(ent->d_name, "Zuma.exe") == 0) {
                        out->has_exe = 1;
                        snprintf(out->exe_name, sizeof(out->exe_name), "%s", ent->d_name);
                    }
                }
            }
        }
        closedir(d);
    }

    char abs[1024];
    if (zc_vfs_resolve_file(root_dir, "levels/levels.xml", abs, sizeof(abs))) {
        out->has_levels_xml = 1;
        ZcLevelList *list = (ZcLevelList *)calloc(1, sizeof(ZcLevelList));
        if (list) {
            if (zc_levels_parse(abs, list)) {
                out->level_count = list->count;
            }
            free(list);
        }
    }
    if (zc_vfs_resolve_file(root_dir, "main.pak", abs, sizeof(abs))) {
        out->has_main_pak = zc_pak_probe(abs, &out->pak_entries);
    }
    out->has_resources_xml = zc_vfs_resolve_file(root_dir, "properties/resources.xml", abs, sizeof(abs));
    out->has_music_mo3 = zc_vfs_resolve_file(root_dir, "music/zuma.mo3", abs, sizeof(abs));
    out->has_zumatest_log = zc_vfs_resolve_file(root_dir, "zumatest.log", abs, sizeof(abs));

    out->is_valid = out->dir_exists && out->has_exe && (out->has_levels_xml || out->has_main_pak);
}

void zc_vfs_format_report(const ZcPcDirReport *rep, char *out_buf, size_t out_cap) {
    if (!rep || !out_buf || out_cap == 0) return;
    if (!rep->dir_exists) {
        snprintf(out_buf, out_cap, "Directory not found or unreadable.\nCheck path and All Files Access permission.");
        return;
    }
    snprintf(out_buf, out_cap,
        "Edition       : %s\n"
        "Capabilities  : max %d curves | %d ball colors | WebP=%s\n"
        "PC Executable : %s\n"
        "levels.xml    : %s (%d levels parsed)\n"
        "main.pak      : %s (%d entries)\n"
        "resources.xml : %s\n"
        "music/zuma.mo3: %s\n"
        "zumatest.log  : %s\n"
        "Validation    : %s",
        ZC_EDITION_NAME,
        ZC_MAX_CURVES, ZC_MAX_COLORS, ZC_HAS_WEBP ? "ON" : "OFF",
        rep->has_exe ? rep->exe_name : "MISSING (>=300KB .exe required)",
        rep->has_levels_xml ? "FOUND" : "MISSING", rep->level_count,
        rep->has_main_pak ? "FOUND" : "none (using loose files)", rep->pak_entries,
        rep->has_resources_xml ? "FOUND" : "missing",
#ifdef __ANDROID__
        rep->has_music_mo3 ? "FOUND (libopenmpt + AAudio ready)" : "missing",
#else
        rep->has_music_mo3 ? "FOUND (libopenmpt + SDL2 Audio ready)" : "missing",
#endif
        rep->has_zumatest_log ? "ACTIVE (DevTester mode detected)" : "inactive",
        rep->is_valid ? "READY TO LAUNCH" : "INVALID PC ZUMA FOLDER");
}
