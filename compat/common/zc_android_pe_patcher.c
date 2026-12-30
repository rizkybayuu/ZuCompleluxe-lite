#include "zc_android_pe_patcher.h"
#include "zc_android_image_scaler.h"

#include "zc_pe_core.h"
#include "zc_pe_upx.h"
#include "zc_site_resolver.h"
#include "zc_pe_stages.h"
#include "zc_pe_verifier.h"
#include "../../src/zuma_abi.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define ZC_PATH_MAX 1024
#define ZC_MANIFEST_FILES ".zc_deployed_manifest.txt"
#define ZC_MANIFEST_DIRS  ".zc_created_dirs.txt"
#define ZC_BACKED_LEVEL_DIRS ".zc_backed_level_dirs.txt"
#define ZC_FULLGAME_MARKER   ".fullgame_deployed"

static void zc_and_default_log(const char *msg) {
    if (msg) {
        fprintf(stderr, "%s\n", msg);
    }
}

static bool path_exists_ci_entry(const char *dir, const char *wanted, char *out_actual, size_t out_sz, bool *out_is_dir) {
    if (out_is_dir) *out_is_dir = false;
    if (!dir || !wanted || !*wanted) return false;

    char direct[ZC_PATH_MAX];
    snprintf(direct, sizeof(direct), "%s/%s", dir, wanted);
    struct stat st;
    if (stat(direct, &st) == 0) {
        if (out_actual && out_sz > 0) snprintf(out_actual, out_sz, "%s", wanted);
        if (out_is_dir) *out_is_dir = S_ISDIR(st.st_mode);
        return true;
    }

    DIR *d = opendir(dir);
    if (!d) return false;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (strcasecmp(ent->d_name, wanted) == 0) {
            snprintf(direct, sizeof(direct), "%s/%s", dir, ent->d_name);
            if (stat(direct, &st) == 0) {
                if (out_actual && out_sz > 0) snprintf(out_actual, out_sz, "%s", ent->d_name);
                if (out_is_dir) *out_is_dir = S_ISDIR(st.st_mode);
                closedir(d);
                return true;
            }
        }
    }
    closedir(d);
    return false;
}

/* Resolves slash-separated rel_path case-insensitively under base_dir.
 * Existing prefix segments adopt actual on-disk casing so mixed-case folders
 * (e.g., levels/Blackswirley) are matched instead of duplicated on POSIX/ext4.
 */
static bool resolve_rel_path_ci(const char *base_dir, const char *rel_path,
                                char *out_resolved, size_t out_sz, bool *out_is_dir) {
    if (out_is_dir) *out_is_dir = false;
    if (!base_dir || !rel_path || !*rel_path || !out_resolved || out_sz == 0) return false;

    out_resolved[0] = '\0';
    char work[ZC_PATH_MAX];
    snprintf(work, sizeof(work), "%s", rel_path);

    char cur_dir[ZC_PATH_MAX];
    snprintf(cur_dir, sizeof(cur_dir), "%s", base_dir);

    bool still_exists = true;
    char *p = work;
    while (*p == '/') p++;

    while (*p) {
        char *sl = strchr(p, '/');
        if (sl) *sl = '\0';

        if (*p && strcmp(p, ".") != 0) {
            char matched[256] = {0};
            bool is_dir = false;
            if (still_exists && path_exists_ci_entry(cur_dir, p, matched, sizeof(matched), &is_dir)) {
                size_t cur_len = strlen(out_resolved);
                snprintf(out_resolved + cur_len, out_sz - cur_len, "%s%s",
                         cur_len > 0 ? "/" : "", matched);
                size_t dir_len = strlen(cur_dir);
                snprintf(cur_dir + dir_len, sizeof(cur_dir) - dir_len, "/%s", matched);
                if (sl && !is_dir) {
                    still_exists = false;
                } else if (!sl && out_is_dir) {
                    *out_is_dir = is_dir;
                }
            } else {
                still_exists = false;
                size_t cur_len = strlen(out_resolved);
                snprintf(out_resolved + cur_len, out_sz - cur_len, "%s%s",
                         cur_len > 0 ? "/" : "", p);
                if (sl) {
                    size_t rest_len = strlen(out_resolved);
                    snprintf(out_resolved + rest_len, out_sz - rest_len, "/%s", sl + 1);
                    while (strlen(out_resolved) > 0 && out_resolved[strlen(out_resolved) - 1] == '/') {
                        out_resolved[strlen(out_resolved) - 1] = '\0';
                    }
                    break;
                }
            }
        }
        if (!sl) break;
        p = sl + 1;
        while (*p == '/') p++;
    }
    return still_exists && out_resolved[0] != '\0';
}

static bool is_valid_pe32_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    IMAGE_DOS_HEADER dos;
    if (fread(&dos, sizeof(dos), 1, f) != 1 || dos.e_magic != IMAGE_DOS_SIGNATURE) {
        fclose(f);
        return false;
    }
    if (dos.e_lfanew <= 0 || fseek(f, dos.e_lfanew, SEEK_SET) != 0) {
        fclose(f);
        return false;
    }
    DWORD sig = 0;
    IMAGE_FILE_HEADER fh;
    if (fread(&sig, sizeof(sig), 1, f) != 1 || sig != IMAGE_NT_SIGNATURE ||
        fread(&fh, sizeof(fh), 1, f) != 1 || fh.Machine != 0x014C) {
        fclose(f);
        return false;
    }
    fclose(f);
    return true;
}

static bool mkdir_p(const char *path) {
    char tmp[ZC_PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t len = strlen(tmp);
    while (len > 1 && tmp[len - 1] == '/') {
        tmp[--len] = '\0';
    }
    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0775) != 0 && errno != EEXIST) {
                /* ignore intermediate mount points */
            }
            *p = '/';
        }
    }
    struct stat st;
    if (stat(tmp, &st) == 0 && S_ISDIR(st.st_mode)) return true;
    return (mkdir(tmp, 0775) == 0 || errno == EEXIST);
}

static bool ensure_parent_dir(const char *file_path) {
    char parent[ZC_PATH_MAX];
    snprintf(parent, sizeof(parent), "%s", file_path);
    char *sl = strrchr(parent, '/');
    if (!sl || sl == parent) return true;
    *sl = '\0';
    return mkdir_p(parent);
}

static bool copy_file_atomic_posix(const char *src, const char *dst) {
    if (!src || !dst || !*src || !*dst) return false;
    if (!ensure_parent_dir(dst)) return false;

    FILE *fi = fopen(src, "rb");
    if (!fi) return false;

    char tmp[ZC_PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s.zc_tmp.%ld", dst, (long)getpid());
    FILE *fo = fopen(tmp, "wb");
    if (!fo) {
        fclose(fi);
        return false;
    }

    uint8_t buf[65536];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof(buf), fi)) > 0) {
        if (fwrite(buf, 1, n, fo) != n) {
            ok = false;
            break;
        }
    }
    if (ferror(fi)) ok = false;
    if (fflush(fo) != 0) ok = false;
    if (fclose(fo) != 0) ok = false;
    fclose(fi);

    if (!ok) {
        unlink(tmp);
        return false;
    }
    if (rename(tmp, dst) != 0) {
        unlink(tmp);
        return false;
    }
    return true;
}

static bool remove_dir_recursive_posix(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return false;
    if (!S_ISDIR(st.st_mode)) {
        return unlink(path) == 0;
    }
    DIR *d = opendir(path);
    if (!d) return false;
    struct dirent *ent;
    char child[ZC_PATH_MAX];
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
        remove_dir_recursive_posix(child);
    }
    closedir(d);
    return rmdir(path) == 0;
}

typedef struct {
    char **items;
    size_t count;
    size_t cap;
} ZcStrList;

static void zc_strlist_free(ZcStrList *lst) {
    if (!lst) return;
    for (size_t i = 0; i < lst->count; ++i) {
        free(lst->items[i]);
    }
    free(lst->items);
    lst->items = NULL;
    lst->count = 0;
    lst->cap = 0;
}

static bool zc_strlist_contains_ci(const ZcStrList *lst, const char *s) {
    if (!lst || !s) return false;
    for (size_t i = 0; i < lst->count; ++i) {
        if (strcasecmp(lst->items[i], s) == 0) return true;
    }
    return false;
}

static bool zc_strlist_add_unique(ZcStrList *lst, const char *s) {
    if (!lst || !s || !*s) return false;
    if (zc_strlist_contains_ci(lst, s)) return true;
    if (lst->count == lst->cap) {
        size_t ncap = lst->cap ? lst->cap * 2 : 64;
        char **ni = (char **)realloc(lst->items, ncap * sizeof(char *));
        if (!ni) return false;
        lst->items = ni;
        lst->cap = ncap;
    }
    lst->items[lst->count] = strdup(s);
    if (!lst->items[lst->count]) return false;
    lst->count++;
    return true;
}

static void zc_strlist_load(const char *path, ZcStrList *lst) {
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char line[ZC_PATH_MAX];
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        if (len > 0) {
            zc_strlist_add_unique(lst, line);
        }
    }
    fclose(f);
}

static bool zc_strlist_append_line(const char *path, ZcStrList *cache, const char *entry) {
    if (!entry || !*entry) return true;
    if (cache && zc_strlist_contains_ci(cache, entry)) return true;
    if (!ensure_parent_dir(path)) return false;
    FILE *f = fopen(path, "ab");
    if (!f) return false;
    bool ok = (fprintf(f, "%s\n", entry) > 0);
    if (fclose(f) != 0) ok = false;
    if (ok && cache) {
        zc_strlist_add_unique(cache, entry);
    }
    return ok;
}

typedef struct {
    const char *target_dir;
    const char *bak_dir;
    char        manifest_files_path[ZC_PATH_MAX];
    char        manifest_dirs_path[ZC_PATH_MAX];
    ZcStrList   deployed_files;
    ZcStrList   created_dirs;
} ZcBakCtx;

static void zc_bak_ctx_init(ZcBakCtx *ctx, const char *target_dir, const char *bak_dir) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->target_dir = target_dir;
    ctx->bak_dir = bak_dir;
    snprintf(ctx->manifest_files_path, sizeof(ctx->manifest_files_path), "%s/%s", bak_dir, ZC_MANIFEST_FILES);
    snprintf(ctx->manifest_dirs_path, sizeof(ctx->manifest_dirs_path), "%s/%s", bak_dir, ZC_MANIFEST_DIRS);
    zc_strlist_load(ctx->manifest_files_path, &ctx->deployed_files);
    zc_strlist_load(ctx->manifest_dirs_path, &ctx->created_dirs);
}

static void zc_bak_ctx_free(ZcBakCtx *ctx) {
    zc_strlist_free(&ctx->deployed_files);
    zc_strlist_free(&ctx->created_dirs);
}

static bool has_bak_entry(const char *bak_dir, const char *rel_path, char *out_bak_rel, size_t out_sz, bool *out_is_dir) {
    char tmp_rel[ZC_PATH_MAX];
    bool ok = resolve_rel_path_ci(bak_dir, rel_path, tmp_rel, sizeof(tmp_rel), out_is_dir);
    if (ok && out_bak_rel && out_sz > 0) {
        snprintf(out_bak_rel, out_sz, "%s", tmp_rel);
    }
    return ok;
}

/* Creates target_dir/<resolved_rel_dir>, logging any newly created dirs in bak/.zc_created_dirs.txt */
static bool mkdir_p_tracked(ZcBakCtx *ctx, const char *resolved_rel_dir) {
    if (!ctx || !resolved_rel_dir || !*resolved_rel_dir) return true;
    char work[ZC_PATH_MAX];
    snprintf(work, sizeof(work), "%s", resolved_rel_dir);

    char cur_abs[ZC_PATH_MAX], cur_rel[ZC_PATH_MAX];
    snprintf(cur_abs, sizeof(cur_abs), "%s", ctx->target_dir);
    cur_rel[0] = '\0';

    char *p = work;
    while (*p == '/') p++;
    while (*p) {
        char *sl = strchr(p, '/');
        if (sl) *sl = '\0';
        if (*p && strcmp(p, ".") != 0) {
            char existing[256] = {0};
            bool is_dir = false;
            if (path_exists_ci_entry(cur_abs, p, existing, sizeof(existing), &is_dir)) {
                size_t al = strlen(cur_abs), rl = strlen(cur_rel);
                snprintf(cur_abs + al, sizeof(cur_abs) - al, "/%s", existing);
                snprintf(cur_rel + rl, sizeof(cur_rel) - rl, "%s%s", rl > 0 ? "/" : "", existing);
                if (!is_dir) return false;
            } else {
                size_t al = strlen(cur_abs), rl = strlen(cur_rel);
                snprintf(cur_abs + al, sizeof(cur_abs) - al, "/%s", p);
                snprintf(cur_rel + rl, sizeof(cur_rel) - rl, "%s%s", rl > 0 ? "/" : "", p);
                if (mkdir(cur_abs, 0775) != 0 && errno != EEXIST) {
                    return false;
                }
                zc_strlist_append_line(ctx->manifest_dirs_path, &ctx->created_dirs, cur_rel);
            }
        }
        if (!sl) break;
        p = sl + 1;
        while (*p == '/') p++;
    }
    return true;
}

static bool backup_existing_file_once(ZcBakCtx *ctx, const char *resolved_rel, bool move_instead) {
    if (!ctx || !resolved_rel || !*resolved_rel) return false;
    if (zc_strlist_contains_ci(&ctx->deployed_files, resolved_rel)) {
        return true; /* Created earlier in this patch, not an original file */
    }
    bool bak_is_dir = false;
    if (has_bak_entry(ctx->bak_dir, resolved_rel, NULL, 0, &bak_is_dir) && !bak_is_dir) {
        return true; /* Immutable backup already exists */
    }

    char src_abs[ZC_PATH_MAX], bak_abs[ZC_PATH_MAX];
    snprintf(src_abs, sizeof(src_abs), "%s/%s", ctx->target_dir, resolved_rel);
    struct stat st;
    if (stat(src_abs, &st) != 0 || !S_ISREG(st.st_mode)) {
        return true;
    }

    snprintf(bak_abs, sizeof(bak_abs), "%s/%s", ctx->bak_dir, resolved_rel);
    if (!ensure_parent_dir(bak_abs)) return false;

    if (move_instead) {
        if (rename(src_abs, bak_abs) == 0) return true;
        if (!copy_file_atomic_posix(src_abs, bak_abs)) return false;
        unlink(src_abs);
        return true;
    }
    return copy_file_atomic_posix(src_abs, bak_abs);
}

/* Prepares <target_dir>/<rel_path> for writing/overwriting:
 *  - If pre-existing original file -> immutable backup into bak/
 *  - If brand new -> ensure parent dir via mkdir_p_tracked + record in .zc_deployed_manifest.txt
 */
static bool prepare_deploy_target_path(ZcBakCtx *ctx, const char *rel_path,
                                       char *out_resolved_rel, size_t out_sz) {
    char resolved[ZC_PATH_MAX];
    bool is_dir = false;
    bool exists = resolve_rel_path_ci(ctx->target_dir, rel_path, resolved, sizeof(resolved), &is_dir);
    if (out_resolved_rel && out_sz > 0) {
        snprintf(out_resolved_rel, out_sz, "%s", resolved);
    }

    if (exists) {
        if (is_dir) return false;
        if (!backup_existing_file_once(ctx, resolved, false)) return false;
        return true;
    }

    /* New file: ensure parent directory exists and track both dir & file creation */
    char parent_rel[ZC_PATH_MAX];
    snprintf(parent_rel, sizeof(parent_rel), "%s", resolved);
    char *sl = strrchr(parent_rel, '/');
    if (sl) {
        *sl = '\0';
        if (!mkdir_p_tracked(ctx, parent_rel)) return false;
    }
    return zc_strlist_append_line(ctx->manifest_files_path, &ctx->deployed_files, resolved);
}

static bool has_ci_ext(const char *path, const char *ext) {
    if (!path || !ext) return false;
    size_t lp = strlen(path), le = strlen(ext);
    return lp >= le && strcasecmp(path + lp - le, ext) == 0;
}

static bool zc_file_has_native_alpha_posix(const char *path) {
    if (!path) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;

    uint8_t hdr[64];
    size_t n = fread(hdr, 1, sizeof(hdr), f);

    if (has_ci_ext(path, ".png")) {
        if (n < 33) { fclose(f); return false; }
        static const uint8_t png_sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
        if (memcmp(hdr, png_sig, 8) != 0) { fclose(f); return false; }
        if (memcmp(hdr + 12, "IHDR", 4) == 0 && (hdr[25] == 4 || hdr[25] == 6)) {
            fclose(f);
            return true;
        }
        /* Scan chunks for tRNS before IDAT */
        if (fseek(f, 8, SEEK_SET) == 0) {
            uint8_t ch[8];
            while (fread(ch, 1, 8, f) == 8) {
                uint32_t clen = ((uint32_t)ch[0] << 24) | ((uint32_t)ch[1] << 16) |
                                ((uint32_t)ch[2] << 8) | (uint32_t)ch[3];
                if (memcmp(ch + 4, "tRNS", 4) == 0) {
                    fclose(f);
                    return true;
                }
                if (memcmp(ch + 4, "IDAT", 4) == 0 || memcmp(ch + 4, "IEND", 4) == 0) {
                    break;
                }
                if (clen > 64u * 1024u * 1024u || fseek(f, (long)clen + 4L, SEEK_CUR) != 0) break;
            }
        }
        fclose(f);
        return false;
    }

    if (has_ci_ext(path, ".webp")) {
        fclose(f);
        if (n < 24 || memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WEBPVP8", 7) != 0) {
            return false;
        }
        if (hdr[15] == 'L') return true;
        if (hdr[15] == 'X') return (hdr[20] & 0x10) != 0;
        return false;
    }

    fclose(f);
    return false;
}

static bool backup_native_alpha_legacy_masks(ZcBakCtx *ctx, const char *src_file, const char *resolved_target_rel) {
    if (!has_ci_ext(resolved_target_rel, ".png") && !has_ci_ext(resolved_target_rel, ".webp")) {
        return true;
    }
    if (!zc_file_has_native_alpha_posix(src_file)) {
        return true;
    }

    char dir_rel[ZC_PATH_MAX] = {0};
    char base[256] = {0};
    const char *sl = strrchr(resolved_target_rel, '/');
    if (sl) {
        size_t dl = (size_t)(sl - resolved_target_rel);
        if (dl >= sizeof(dir_rel)) dl = sizeof(dir_rel) - 1;
        memcpy(dir_rel, resolved_target_rel, dl);
        dir_rel[dl] = '\0';
        snprintf(base, sizeof(base), "%s", sl + 1);
    } else {
        snprintf(base, sizeof(base), "%s", resolved_target_rel);
    }

    char *dot = strrchr(base, '.');
    if (!dot || dot == base) return true;
    *dot = '\0';

    static const char *const exts[5] = { ".gif", ".jpg", ".jpeg", ".png", ".bmp" };
    char abs_dir[ZC_PATH_MAX];
    if (dir_rel[0]) {
        snprintf(abs_dir, sizeof(abs_dir), "%s/%s", ctx->target_dir, dir_rel);
    } else {
        snprintf(abs_dir, sizeof(abs_dir), "%s", ctx->target_dir);
    }

    for (int mode = 0; mode < 2; ++mode) {
        for (size_t e = 0; e < 5; ++e) {
            char cand[300], actual[256];
            bool is_dir = false;
            if (mode == 0) snprintf(cand, sizeof(cand), "_%s%s", base, exts[e]);
            else           snprintf(cand, sizeof(cand), "%s_%s", base, exts[e]);

            if (path_exists_ci_entry(abs_dir, cand, actual, sizeof(actual), &is_dir) && !is_dir) {
                char mask_rel[ZC_PATH_MAX];
                if (dir_rel[0]) snprintf(mask_rel, sizeof(mask_rel), "%s/%s", dir_rel, actual);
                else            snprintf(mask_rel, sizeof(mask_rel), "%s", actual);
                if (!backup_existing_file_once(ctx, mask_rel, true)) {
                    return false;
                }
            }
        }
    }
    return true;
}

static bool is_img_ext_posix(const char *name) {
    return has_ci_ext(name, ".webp") || has_ci_ext(name, ".png") ||
           has_ci_ext(name, ".jpg")  || has_ci_ext(name, ".jpeg") ||
           has_ci_ext(name, ".gif");
}

static void extract_img_stem_lc_posix(const char *name, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!name || !*name) return;
    const char *dot = strrchr(name, '.');
    size_t len = (dot && dot != name) ? (size_t)(dot - name) : strlen(name);
    if (len >= cap) len = cap - 1;
    for (size_t i = 0; i < len; ++i) {
        out[i] = (char)tolower((unsigned char)name[i]);
    }
    out[len] = '\0';
}

/* Removes or backs up any case-insensitive sibling file in abs_dir whose name
 * differs in case from keep_name (prevents POSIX duplicate case-variants), and
 * when ctx != NULL + keep_name is an image, also backs up/removes any pre-existing
 * image sharing the same stem across extensions (.webp/.png/.jpg/.jpeg/.gif). */
static bool remove_ci_sibling_files(ZcBakCtx *ctx, const char *abs_dir, const char *rel_dir, const char *keep_name) {
    if (!abs_dir || !keep_name || !*keep_name) return true;
    DIR *d = opendir(abs_dir);
    if (!d) return true;

    char keep_stem[128] = {0};
    if (ctx && is_img_ext_posix(keep_name)) {
        extract_img_stem_lc_posix(keep_name, keep_stem, sizeof(keep_stem));
    }

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (strcmp(ent->d_name, keep_name) == 0) continue;

        bool is_case_dup = (strcasecmp(ent->d_name, keep_name) == 0);
        bool is_stem_conflict = false;
        if (!is_case_dup && ctx && keep_stem[0] && is_img_ext_posix(ent->d_name)) {
            char cand_stem[128];
            extract_img_stem_lc_posix(ent->d_name, cand_stem, sizeof(cand_stem));
            if (cand_stem[0] && strcasecmp(cand_stem, keep_stem) == 0) {
                is_stem_conflict = true;
            }
        }
        if (!is_case_dup && !is_stem_conflict) continue;

        char sib_abs[ZC_PATH_MAX];
        snprintf(sib_abs, sizeof(sib_abs), "%s/%s", abs_dir, ent->d_name);
        struct stat st;
        if (stat(sib_abs, &st) == 0 && S_ISREG(st.st_mode)) {
            char sib_rel[ZC_PATH_MAX];
            if (rel_dir && rel_dir[0]) snprintf(sib_rel, sizeof(sib_rel), "%s/%s", rel_dir, ent->d_name);
            else                       snprintf(sib_rel, sizeof(sib_rel), "%s", ent->d_name);
            if (!is_case_dup && ctx && zc_strlist_contains_ci(&ctx->deployed_files, sib_rel)) {
                /* Preserve same-patch dual-format image pairs (e.g. overlay.png + overlay.webp). */
                continue;
            }
            if (ctx) {
                if (!backup_existing_file_once(ctx, sib_rel, true)) {
                    closedir(d);
                    return false;
                }
            }
            if (stat(sib_abs, &st) == 0 && S_ISREG(st.st_mode)) {
                unlink(sib_abs);
            }
        }
    }
    closedir(d);
    return true;
}

/* Prepares <target_dir>/<rel_path> using canonical leaf filename while resolving
 * parent directory case-insensitively and cleaning/backing up differing-case siblings. */
static bool prepare_deploy_target_exact_leaf(ZcBakCtx *ctx, const char *rel_path,
                                             char *out_resolved_rel, size_t out_sz) {
    char parent_in[ZC_PATH_MAX] = {0};
    char leaf[256] = {0};
    const char *sl = strrchr(rel_path, '/');
    if (sl) {
        size_t pl = (size_t)(sl - rel_path);
        if (pl >= sizeof(parent_in)) pl = sizeof(parent_in) - 1;
        memcpy(parent_in, rel_path, pl);
        parent_in[pl] = '\0';
        snprintf(leaf, sizeof(leaf), "%s", sl + 1);
    } else {
        snprintf(leaf, sizeof(leaf), "%s", rel_path);
    }

    char parent_resolved[ZC_PATH_MAX] = {0};
    if (parent_in[0]) {
        bool p_is_dir = false;
        if (resolve_rel_path_ci(ctx->target_dir, parent_in, parent_resolved, sizeof(parent_resolved), &p_is_dir)) {
            if (!p_is_dir) return false;
        } else {
            if (!mkdir_p_tracked(ctx, parent_resolved)) return false;
        }
    }

    char abs_dir[ZC_PATH_MAX];
    if (parent_resolved[0]) snprintf(abs_dir, sizeof(abs_dir), "%s/%s", ctx->target_dir, parent_resolved);
    else                    snprintf(abs_dir, sizeof(abs_dir), "%s", ctx->target_dir);

    if (!remove_ci_sibling_files(ctx, abs_dir, parent_resolved, leaf)) return false;

    char exact_rel[ZC_PATH_MAX];
    if (parent_resolved[0]) snprintf(exact_rel, sizeof(exact_rel), "%s/%s", parent_resolved, leaf);
    else                    snprintf(exact_rel, sizeof(exact_rel), "%s", leaf);

    if (out_resolved_rel && out_sz > 0) {
        snprintf(out_resolved_rel, out_sz, "%s", exact_rel);
    }

    char exact_abs[ZC_PATH_MAX];
    snprintf(exact_abs, sizeof(exact_abs), "%s/%s", ctx->target_dir, exact_rel);
    struct stat st;
    if (stat(exact_abs, &st) == 0) {
        if (S_ISDIR(st.st_mode)) return false;
        return backup_existing_file_once(ctx, exact_rel, false);
    }
    return zc_strlist_append_line(ctx->manifest_files_path, &ctx->deployed_files, exact_rel);
}

static bool backup_dir_contents_recursive_once(ZcBakCtx *ctx, const char *rel_dir) {
    char abs_dir[ZC_PATH_MAX];
    snprintf(abs_dir, sizeof(abs_dir), "%s/%s", ctx->target_dir, rel_dir);
    DIR *d = opendir(abs_dir);
    if (!d) return true;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char child_rel[ZC_PATH_MAX], child_abs[ZC_PATH_MAX];
        snprintf(child_rel, sizeof(child_rel), "%s/%s", rel_dir, ent->d_name);
        snprintf(child_abs, sizeof(child_abs), "%s/%s", abs_dir, ent->d_name);
        struct stat st;
        if (stat(child_abs, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (!backup_dir_contents_recursive_once(ctx, child_rel)) {
                closedir(d);
                return false;
            }
        } else if (S_ISREG(st.st_mode)) {
            if (!backup_existing_file_once(ctx, child_rel, false)) {
                closedir(d);
                return false;
            }
        }
    }
    closedir(d);
    return true;
}

/* Windows-parity whole-level-subdir backup & clean removal before deploying full-game levels/.
 * Prevents vanilla mixed-case files (e.g. Targetglyph.jpg, Blackswirley/) from lingering. */
static bool prepare_fullgame_level_subdirs(ZcBakCtx *ctx, const char *src_full_game_dir) {
    if (!ctx || !src_full_game_dir || !src_full_game_dir[0]) return true;
    char src_levels[ZC_PATH_MAX];
    snprintf(src_levels, sizeof(src_levels), "%s/levels", src_full_game_dir);
    DIR *sd = opendir(src_levels);
    if (!sd) return true;

    char backed_list_path[ZC_PATH_MAX], fg_marker_path[ZC_PATH_MAX];
    snprintf(backed_list_path, sizeof(backed_list_path), "%s/%s", ctx->bak_dir, ZC_BACKED_LEVEL_DIRS);
    snprintf(fg_marker_path, sizeof(fg_marker_path), "%s/%s", ctx->bak_dir, ZC_FULLGAME_MARKER);
    ZcStrList backed_cache = {0};
    zc_strlist_load(backed_list_path, &backed_cache);

    ensure_parent_dir(fg_marker_path);
    FILE *fm = fopen(fg_marker_path, "wb");
    if (fm) {
        fprintf(fm, "1\n");
        fclose(fm);
    }

    char tgt_levels_actual[256] = "levels";
    bool tl_is_dir = false;
    bool tl_exists = path_exists_ci_entry(ctx->target_dir, "levels", tgt_levels_actual,
                                          sizeof(tgt_levels_actual), &tl_is_dir) && tl_is_dir;
    char tgt_levels_abs[ZC_PATH_MAX];
    snprintf(tgt_levels_abs, sizeof(tgt_levels_abs), "%s/%s", ctx->target_dir, tgt_levels_actual);

    bool ok = true;
    struct dirent *ent;
    while ((ent = readdir(sd)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (strcasecmp(ent->d_name, "cached_thumbnails") == 0 ||
            strcasecmp(ent->d_name, "perm_thumbnails") == 0) {
            continue;
        }
        char sub_src[ZC_PATH_MAX];
        snprintf(sub_src, sizeof(sub_src), "%s/%s", src_levels, ent->d_name);
        struct stat st;
        if (stat(sub_src, &st) != 0 || !S_ISDIR(st.st_mode)) continue;

        zc_strlist_append_line(backed_list_path, &backed_cache, ent->d_name);

        if (!tl_exists) continue;

        char matched_dirs[8][256];
        int match_cnt = 0;
        DIR *td = opendir(tgt_levels_abs);
        if (td) {
            struct dirent *te;
            while ((te = readdir(td)) != NULL) {
                if (strcmp(te->d_name, ".") == 0 || strcmp(te->d_name, "..") == 0) continue;
                if (strcasecmp(te->d_name, ent->d_name) == 0 && match_cnt < 8) {
                    char check_abs[ZC_PATH_MAX];
                    snprintf(check_abs, sizeof(check_abs), "%s/%s", tgt_levels_abs, te->d_name);
                    struct stat tst;
                    if (stat(check_abs, &tst) == 0 && S_ISDIR(tst.st_mode)) {
                        snprintf(matched_dirs[match_cnt++], 256, "%s", te->d_name);
                    }
                }
            }
            closedir(td);
        }

        if (match_cnt == 0) continue;

        char bak_rel[ZC_PATH_MAX];
        snprintf(bak_rel, sizeof(bak_rel), "levels/%s", ent->d_name);
        if (!has_bak_entry(ctx->bak_dir, bak_rel, NULL, 0, NULL)) {
            int pick = 0;
            for (int m = 0; m < match_cnt; ++m) {
                if (strcmp(matched_dirs[m], ent->d_name) != 0) {
                    pick = m;
                    break;
                }
            }
            char rel_dir[ZC_PATH_MAX];
            snprintf(rel_dir, sizeof(rel_dir), "%s/%s", tgt_levels_actual, matched_dirs[pick]);
            if (!backup_dir_contents_recursive_once(ctx, rel_dir)) {
                ok = false;
                break;
            }
        }

        for (int m = 0; m < match_cnt; ++m) {
            char rm_abs[ZC_PATH_MAX];
            snprintf(rm_abs, sizeof(rm_abs), "%s/%s", tgt_levels_abs, matched_dirs[m]);
            remove_dir_recursive_posix(rm_abs);
        }
    }

    closedir(sd);
    zc_strlist_free(&backed_cache);
    return ok;
}

static bool copy_dir_recursive_tracked(ZcBakCtx *ctx, const char *src_root, const char *rel_prefix,
                                       int *copied_count, bool *out_err) {
    char src_dir[ZC_PATH_MAX];
    if (rel_prefix && rel_prefix[0]) snprintf(src_dir, sizeof(src_dir), "%s/%s", src_root, rel_prefix);
    else                              snprintf(src_dir, sizeof(src_dir), "%s", src_root);

    DIR *d = opendir(src_dir);
    if (!d) return false;

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;

        char child_rel[ZC_PATH_MAX], child_src[ZC_PATH_MAX];
        if (rel_prefix && rel_prefix[0]) snprintf(child_rel, sizeof(child_rel), "%s/%s", rel_prefix, ent->d_name);
        else                              snprintf(child_rel, sizeof(child_rel), "%s", ent->d_name);
        snprintf(child_src, sizeof(child_src), "%s/%s", src_dir, ent->d_name);

        struct stat st;
        if (stat(child_src, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (!copy_dir_recursive_tracked(ctx, src_root, child_rel, copied_count, out_err)) {
                closedir(d);
                return false;
            }
        } else if (S_ISREG(st.st_mode)) {
            char resolved_rel[ZC_PATH_MAX];
            if (!prepare_deploy_target_exact_leaf(ctx, child_rel, resolved_rel, sizeof(resolved_rel))) {
                if (out_err) *out_err = true;
                closedir(d);
                return false;
            }
            if (!backup_native_alpha_legacy_masks(ctx, child_src, resolved_rel)) {
                if (out_err) *out_err = true;
                closedir(d);
                return false;
            }
            char dst_abs[ZC_PATH_MAX];
            snprintf(dst_abs, sizeof(dst_abs), "%s/%s", ctx->target_dir, resolved_rel);
            if (!copy_file_atomic_posix(child_src, dst_abs)) {
                if (out_err) *out_err = true;
                closedir(d);
                return false;
            }
            if (copied_count) (*copied_count)++;
        }
    }
    closedir(d);
    return true;
}

static void record_dir_files_in_manifest(ZcBakCtx *ctx, const char *rel_dir) {
    char abs_dir[ZC_PATH_MAX];
    snprintf(abs_dir, sizeof(abs_dir), "%s/%s", ctx->target_dir, rel_dir);
    DIR *d = opendir(abs_dir);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char child_rel[ZC_PATH_MAX], child_abs[ZC_PATH_MAX];
        snprintf(child_rel, sizeof(child_rel), "%s/%s", rel_dir, ent->d_name);
        snprintf(child_abs, sizeof(child_abs), "%s/%s", abs_dir, ent->d_name);
        struct stat st;
        if (stat(child_abs, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            record_dir_files_in_manifest(ctx, child_rel);
        } else if (S_ISREG(st.st_mode)) {
            if (!has_bak_entry(ctx->bak_dir, child_rel, NULL, 0, NULL)) {
                zc_strlist_append_line(ctx->manifest_files_path, &ctx->deployed_files, child_rel);
            }
        }
    }
    closedir(d);
}

static bool backup_untracked_dir_files_once(ZcBakCtx *ctx, const char *rel_dir) {
    char abs_dir[ZC_PATH_MAX];
    snprintf(abs_dir, sizeof(abs_dir), "%s/%s", ctx->target_dir, rel_dir);
    DIR *d = opendir(abs_dir);
    if (!d) return true;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char child_rel[ZC_PATH_MAX], child_abs[ZC_PATH_MAX];
        snprintf(child_rel, sizeof(child_rel), "%s/%s", rel_dir, ent->d_name);
        snprintf(child_abs, sizeof(child_abs), "%s/%s", abs_dir, ent->d_name);
        struct stat st;
        if (stat(child_abs, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (!backup_untracked_dir_files_once(ctx, child_rel)) {
                closedir(d);
                return false;
            }
        } else if (S_ISREG(st.st_mode)) {
            if (!backup_existing_file_once(ctx, child_rel, false)) {
                closedir(d);
                return false;
            }
        }
    }
    closedir(d);
    return true;
}

static bool is_bak_root_meta_or_exe(const char *rel_path) {
    if (!rel_path || !*rel_path) return true;
    if (strcasecmp(rel_path, ZC_MANIFEST_FILES) == 0 ||
        strcasecmp(rel_path, ZC_MANIFEST_DIRS) == 0 ||
        strcasecmp(rel_path, ".zc_backed_level_dirs.txt") == 0 ||
        strcasecmp(rel_path, ".fullgame_deployed") == 0 ||
        strcasecmp(rel_path, "Zuma.exe") == 0 ||
        strcasecmp(rel_path, "PopCapGame1.exe") == 0) {
        return true;
    }
    return false;
}

static void restore_bak_tree_recursive(const char *bak_root, const char *rel_prefix,
                                       const char *target_root, bool prune_restored_bak,
                                       int *restored_cnt, int *err_cnt, zc_android_log_fn logger) {
    char cur_bak[ZC_PATH_MAX];
    if (rel_prefix && rel_prefix[0]) snprintf(cur_bak, sizeof(cur_bak), "%s/%s", bak_root, rel_prefix);
    else                              snprintf(cur_bak, sizeof(cur_bak), "%s", bak_root);

    DIR *d = opendir(cur_bak);
    if (!d) return;

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;

        char child_rel[ZC_PATH_MAX], child_bak[ZC_PATH_MAX];
        if (rel_prefix && rel_prefix[0]) snprintf(child_rel, sizeof(child_rel), "%s/%s", rel_prefix, ent->d_name);
        else                              snprintf(child_rel, sizeof(child_rel), "%s", ent->d_name);

        if ((!rel_prefix || !rel_prefix[0]) && is_bak_root_meta_or_exe(child_rel)) {
            continue;
        }
        snprintf(child_bak, sizeof(child_bak), "%s/%s", cur_bak, ent->d_name);

        struct stat st;
        if (stat(child_bak, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            restore_bak_tree_recursive(bak_root, child_rel, target_root, prune_restored_bak,
                                       restored_cnt, err_cnt, logger);
            if (prune_restored_bak && *err_cnt == 0) {
                rmdir(child_bak);
            }
        } else if (S_ISREG(st.st_mode)) {
            char dst_abs[ZC_PATH_MAX], dst_parent[ZC_PATH_MAX];
            snprintf(dst_abs, sizeof(dst_abs), "%s/%s", target_root, child_rel);
            snprintf(dst_parent, sizeof(dst_parent), "%s", dst_abs);
            char *sl_p = strrchr(dst_parent, '/');
            if (sl_p) {
                *sl_p = '\0';
                remove_ci_sibling_files(NULL, dst_parent, NULL, ent->d_name);
            }
            if (!copy_file_atomic_posix(child_bak, dst_abs)) {
                if (err_cnt) (*err_cnt)++;
                if (logger) {
                    char msg[ZC_PATH_MAX + 64];
                    snprintf(msg, sizeof(msg), "[ERROR] Failed to restore backed-up file: %s", child_rel);
                    logger(msg);
                }
            } else {
                if (restored_cnt) (*restored_cnt)++;
                if (prune_restored_bak) {
                    unlink(child_bak);
                }
            }
        }
    }
    closedir(d);
}

static int cmp_str_desc_len(const void *a, const void *b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    size_t la = strlen(sa), lb = strlen(sb);
    if (la > lb) return -1;
    if (la < lb) return 1;
    return strcmp(sb, sa);
}

static const char *const k_legacy_rm_xmls[4] = {
    "properties/resources_extra.xml",
    "properties/layout.xml",
    "properties/overlay.xml",
    "properties/transitions.xml"
};

static const char *const k_sidecar_dlls[24] = {
    "zumadllchecker.dll", "zumacustommap.dll", "zumacplxcredit.dll",
    "zumatestingkit.dll", "zumadisplay.dll", "zumareshandler.dll",
    "zumapriority.dll", "zumablends.dll", "zumapathattr.dll",
    "zumaextraoption.dll", "zumacolorblind.dll", "zumaerrorreport.dll",
    "zumaextraskin.dll", "zumacustompath.dll", "zumacolorramp.dll",
    "zumaachievement.dll",
    "zumaextraadv.dll",
    "zumapopup.dll",
    "zumawebploader.dll", "zumawebpplayer.dll", "zumaoverlay.dll",
    "zumatransition.dll", "zumaextracurve.dll", "zumaextracolor.dll"
};

static const char *const k_ach_cleanup_images[] = {
    "ach_screen_bg.jpg", "ach_rewards_bg.jpg", "ach_content_mask.png", "ach_border_overlay.png",
    "ach_toast_bg.png", "ach_btn_back_3state.png", "ach_btn_rewards_3state.png", "ach_btn_card_3state.png",
    "ach_mm_trophies_6x3_sheet.jpg", "_ach_mm_trophies_6x3_sheet.jpg", "ach_mm_trophies_6x3_sheet.png",
    "ach_card_trophies_6x1_sheet.jpg", "_ach_card_trophies_6x1_sheet.jpg", "ach_card_trophies_6x1_sheet.png",
    "ach_icons_atlas_40.png", "ach_icons_atlas_locked_40.png",
    "ach_tile_frames_44.png", "ach_tier_pips_8.png",
    "ach_reward_icons_40.jpg", "_ach_reward_icons_40.jpg", "ach_reward_icons_40.png",
    "ach_reward_icons_locked_40.jpg", "_ach_reward_icons_locked_40.jpg", "ach_reward_icons_locked_40.png",
    "ach_frog_emerald.jpg", "_ach_frog_emerald.jpg", "ach_frog_emerald_top.jpg", "_ach_frog_emerald_top.jpg",
    "ach_frog_emerald_tongue.jpg", "_ach_frog_emerald_tongue.jpg", "ach_frog_emerald_eyeblink.jpg", "_ach_frog_emerald_eyeblink.jpg",
    "ach_frog_obsidian.jpg", "_ach_frog_obsidian.jpg", "ach_frog_obsidian_top.jpg", "_ach_frog_obsidian_top.jpg",
    "ach_frog_obsidian_tongue.jpg", "_ach_frog_obsidian_tongue.jpg", "ach_frog_obsidian_eyeblink.jpg", "_ach_frog_obsidian_eyeblink.jpg",
    "ach_frog_sungod.jpg", "_ach_frog_sungod.jpg", "ach_frog_sungod_top.jpg", "_ach_frog_sungod_top.jpg",
    "ach_frog_sungod_tongue.jpg", "_ach_frog_sungod_tongue.jpg", "ach_frog_sungod_eyeblink.jpg", "_ach_frog_sungod_eyeblink.jpg",
    "ach_frog_cosmic.jpg", "_ach_frog_cosmic.jpg", "ach_frog_cosmic_top.jpg", "_ach_frog_cosmic_top.jpg",
    "ach_frog_cosmic_tongue.jpg", "_ach_frog_cosmic_tongue.jpg", "ach_frog_cosmic_eyeblink.jpg", "_ach_frog_cosmic_eyeblink.jpg",
    "ach_frog_prismatic.jpg", "_ach_frog_prismatic.jpg", "ach_frog_prismatic_top.jpg", "_ach_frog_prismatic_top.jpg",
    "ach_frog_prismatic_tongue.jpg", "_ach_frog_prismatic_tongue.jpg", "ach_frog_prismatic_eyeblink.jpg", "_ach_frog_prismatic_eyeblink.jpg",
    "ach_frog_emerald.png", "ach_frog_emerald_top.png", "ach_frog_emerald_tongue.png", "ach_frog_emerald_eyeblink.png",
    "ach_frog_obsidian.png", "ach_frog_obsidian_top.png", "ach_frog_obsidian_tongue.png", "ach_frog_obsidian_eyeblink.png",
    "ach_frog_sungod.png", "ach_frog_sungod_top.png", "ach_frog_sungod_tongue.png", "ach_frog_sungod_eyeblink.png",
    "ach_frog_cosmic.png", "ach_frog_cosmic_top.png", "ach_frog_cosmic_tongue.png", "ach_frog_cosmic_eyeblink.png",
    "ach_frog_prismatic.png", "ach_frog_prismatic_top.png", "ach_frog_prismatic_tongue.png", "ach_frog_prismatic_eyeblink.png"
};

static const char *const k_legacy_dlls[6] = {
    "zumawebpbg.dll", "zumawebpsprite.dll", "zumapriolayer.dll", "zumablindcolor.dll",
    "zumaextravar.dll", "zumaextrapath.dll"
};

/* Reverts deployed patch assets, sidecars, and manifests back to vanilla using <dir>/bak/.
 * When keep_exe_bak_only == true (pre-repatch reset), removes non-exe backups AFTER
 * restoring them cleanly to target_dir so bak/Zuma.exe stays intact.
 */
static bool restore_assets_from_bak_internal(const char *dir_path, const char *bak_dir,
                                             bool keep_exe_bak_only, int *out_err_cnt,
                                             zc_android_log_fn logger) {
    int err_cnt = 0;
    int restored_cnt = 0;
    int unlinked_cnt = 0;

    char files_manifest[ZC_PATH_MAX], dirs_manifest[ZC_PATH_MAX];
    snprintf(files_manifest, sizeof(files_manifest), "%s/%s", bak_dir, ZC_MANIFEST_FILES);
    snprintf(dirs_manifest, sizeof(dirs_manifest), "%s/%s", bak_dir, ZC_MANIFEST_DIRS);

    ZcStrList deployed_files = {0}, created_dirs = {0};
    zc_strlist_load(files_manifest, &deployed_files);
    zc_strlist_load(dirs_manifest, &created_dirs);

    /* 1. Unlink files created during the patch */
    for (size_t i = 0; i < deployed_files.count; ++i) {
        if (has_bak_entry(bak_dir, deployed_files.items[i], NULL, 0, NULL)) {
            continue;
        }
        char abs_p[ZC_PATH_MAX];
        snprintf(abs_p, sizeof(abs_p), "%s/%s", dir_path, deployed_files.items[i]);
        if (unlink(abs_p) == 0) unlinked_cnt++;
    }

    /* 2. Remove legacy un-manifested mod XMLs unless backed up in bak/ */
    for (size_t i = 0; i < 4; ++i) {
        if (!has_bak_entry(bak_dir, k_legacy_rm_xmls[i], NULL, 0, NULL)) {
            char resolved[ZC_PATH_MAX];
            bool is_dir = false;
            if (resolve_rel_path_ci(dir_path, k_legacy_rm_xmls[i], resolved, sizeof(resolved), &is_dir) && !is_dir) {
                char abs_p[ZC_PATH_MAX];
                snprintf(abs_p, sizeof(abs_p), "%s/%s", dir_path, resolved);
                if (unlink(abs_p) == 0) unlinked_cnt++;
            }
        }
    }

    /* 3. Legacy properties/resources.xml.bak fallback */
    char xml_bak[ZC_PATH_MAX], xml_dst[ZC_PATH_MAX];
    snprintf(xml_bak, sizeof(xml_bak), "%s/properties/resources.xml.bak", dir_path);
    snprintf(xml_dst, sizeof(xml_dst), "%s/properties/resources.xml", dir_path);
    struct stat fst;
    if (stat(xml_bak, &fst) == 0 && S_ISREG(fst.st_mode)) {
        if (copy_file_atomic_posix(xml_bak, xml_dst)) {
            unlink(xml_bak);
            restored_cnt++;
        } else {
            err_cnt++;
        }
    }

    /* 3b. Windows-parity Full-Game level subdir wipe before restoring vanilla bak/levels/
     * (ensures lowercase blackswirley/ or targetglyph.jpg is completely cleared). */
    {
        ZcStrList backed_levels = {0};
        char backed_list_p[ZC_PATH_MAX];
        snprintf(backed_list_p, sizeof(backed_list_p), "%s/%s", bak_dir, ZC_BACKED_LEVEL_DIRS);
        zc_strlist_load(backed_list_p, &backed_levels);

        char bak_lvl_actual[128] = {0};
        bool bl_is_dir = false;
        if (path_exists_ci_entry(bak_dir, "levels", bak_lvl_actual, sizeof(bak_lvl_actual), &bl_is_dir) && bl_is_dir) {
            char bak_lvl_abs[ZC_PATH_MAX];
            snprintf(bak_lvl_abs, sizeof(bak_lvl_abs), "%s/%s", bak_dir, bak_lvl_actual);
            DIR *bd = opendir(bak_lvl_abs);
            if (bd) {
                struct dirent *be;
                while ((be = readdir(bd)) != NULL) {
                    if (strcmp(be->d_name, ".") == 0 || strcmp(be->d_name, "..") == 0) continue;
                    if (strcasecmp(be->d_name, "cached_thumbnails") == 0 ||
                        strcasecmp(be->d_name, "perm_thumbnails") == 0) continue;
                    char sub_b[ZC_PATH_MAX];
                    snprintf(sub_b, sizeof(sub_b), "%s/%s", bak_lvl_abs, be->d_name);
                    struct stat bst;
                    if (stat(sub_b, &bst) == 0 && S_ISDIR(bst.st_mode)) {
                        zc_strlist_add_unique(&backed_levels, be->d_name);
                    }
                }
                closedir(bd);
            }
        }

        if (backed_levels.count > 0) {
            char tgt_lvl_actual[128] = {0};
            bool tl_is_dir = false;
            if (path_exists_ci_entry(dir_path, "levels", tgt_lvl_actual, sizeof(tgt_lvl_actual), &tl_is_dir) && tl_is_dir) {
                char tgt_lvl_abs[ZC_PATH_MAX];
                snprintf(tgt_lvl_abs, sizeof(tgt_lvl_abs), "%s/%s", dir_path, tgt_lvl_actual);
                DIR *td = opendir(tgt_lvl_abs);
                if (td) {
                    struct dirent *te;
                    while ((te = readdir(td)) != NULL) {
                        if (strcmp(te->d_name, ".") == 0 || strcmp(te->d_name, "..") == 0) continue;
                        if (zc_strlist_contains_ci(&backed_levels, te->d_name)) {
                            char rm_sub[ZC_PATH_MAX];
                            snprintf(rm_sub, sizeof(rm_sub), "%s/%s", tgt_lvl_abs, te->d_name);
                            struct stat tst;
                            if (stat(rm_sub, &tst) == 0 && S_ISDIR(tst.st_mode)) {
                                remove_dir_recursive_posix(rm_sub);
                            }
                        }
                    }
                    closedir(td);
                }
            }
        }
        zc_strlist_free(&backed_levels);
    }

    /* 4. Restore every original backed-up asset file from bak/ */
    restore_bak_tree_recursive(bak_dir, "", dir_path, keep_exe_bak_only, &restored_cnt, &err_cnt, logger);

    /* 5. Clean up sidecar DLLs in modules/ unless present in bak/modules/ */
    char mod_actual[128] = {0};
    bool mod_is_dir = false;
    if (path_exists_ci_entry(dir_path, "modules", mod_actual, sizeof(mod_actual), &mod_is_dir) && mod_is_dir) {
        for (size_t i = 0; i < sizeof(k_sidecar_dlls) / sizeof(k_sidecar_dlls[0]); ++i) {
            char rel_dll[256];
            snprintf(rel_dll, sizeof(rel_dll), "%s/%s", mod_actual, k_sidecar_dlls[i]);
            if (!has_bak_entry(bak_dir, rel_dll, NULL, 0, NULL)) {
                char abs_dll[ZC_PATH_MAX];
                snprintf(abs_dll, sizeof(abs_dll), "%s/%s", dir_path, rel_dll);
                unlink(abs_dll);
            }
        }
        for (size_t i = 0; i < sizeof(k_legacy_dlls) / sizeof(k_legacy_dlls[0]); ++i) {
            char rel_dll[256];
            snprintf(rel_dll, sizeof(rel_dll), "%s/%s", mod_actual, k_legacy_dlls[i]);
            if (!has_bak_entry(bak_dir, rel_dll, NULL, 0, NULL)) {
                char abs_dll[ZC_PATH_MAX];
                snprintf(abs_dll, sizeof(abs_dll), "%s/%s", dir_path, rel_dll);
                unlink(abs_dll);
            }
        }
        char mod_abs[ZC_PATH_MAX];
        snprintf(mod_abs, sizeof(mod_abs), "%s/%s", dir_path, mod_actual);
        rmdir(mod_abs);
    }

    /* 5b. Clean up procedurally synthesized Achievement UI textures unless backed up in bak/ */
    char img_actual[128] = {0};
    bool img_is_dir = false;
    if (path_exists_ci_entry(dir_path, "images", img_actual, sizeof(img_actual), &img_is_dir) && img_is_dir) {
        for (size_t i = 0; i < sizeof(k_ach_cleanup_images) / sizeof(k_ach_cleanup_images[0]); ++i) {
            char rel_img[256];
            snprintf(rel_img, sizeof(rel_img), "%s/%s", img_actual, k_ach_cleanup_images[i]);
            if (!has_bak_entry(bak_dir, rel_img, NULL, 0, NULL)) {
                char abs_img[ZC_PATH_MAX];
                snprintf(abs_img, sizeof(abs_img), "%s/%s", dir_path, rel_img);
                unlink(abs_img);
            }
        }
    }

    /* 6. Clean up legacy un-manifested imagescustomres/ if no bak/imagescustomres exists */
    if (!has_bak_entry(bak_dir, "imagescustomres", NULL, 0, NULL)) {
        char custom_actual[128] = {0};
        bool custom_is_dir = false;
        if (path_exists_ci_entry(dir_path, "imagescustomres", custom_actual, sizeof(custom_actual), &custom_is_dir) && custom_is_dir) {
            char custom_abs[ZC_PATH_MAX];
            snprintf(custom_abs, sizeof(custom_abs), "%s/%s", dir_path, custom_actual);
            remove_dir_recursive_posix(custom_abs);
        }
    }

    /* 7. Remove tracked created directories deepest-first (only if now empty) */
    if (created_dirs.count > 0) {
        qsort(created_dirs.items, created_dirs.count, sizeof(char *), cmp_str_desc_len);
        for (size_t i = 0; i < created_dirs.count; ++i) {
            char abs_d[ZC_PATH_MAX];
            snprintf(abs_d, sizeof(abs_d), "%s/%s", dir_path, created_dirs.items[i]);
            rmdir(abs_d);
        }
    }

    /* 8. Remove runtime marker files if present */
    const char *extra_markers[2] = { "zc_android_patch.cfg", ".unpacked_v08" };
    for (size_t i = 0; i < 2; ++i) {
        char mp[ZC_PATH_MAX];
        snprintf(mp, sizeof(mp), "%s/%s", dir_path, extra_markers[i]);
        unlink(mp);
    }

    if (keep_exe_bak_only && err_cnt == 0) {
        unlink(files_manifest);
        unlink(dirs_manifest);
        char fg_flag[ZC_PATH_MAX], lvl_flag[ZC_PATH_MAX];
        snprintf(fg_flag, sizeof(fg_flag), "%s/.fullgame_deployed", bak_dir);
        snprintf(lvl_flag, sizeof(lvl_flag), "%s/.zc_backed_level_dirs.txt", bak_dir);
        unlink(fg_flag);
        unlink(lvl_flag);
    }

    zc_strlist_free(&deployed_files);
    zc_strlist_free(&created_dirs);

    if (out_err_cnt) *out_err_cnt = err_cnt;
    if (logger && (restored_cnt > 0 || unlinked_cnt > 0)) {
        char msg[256];
        snprintf(msg, sizeof(msg), "[RESTORE] Restored %d backed-up asset(s), cleaned %d patch file(s).",
                 restored_cnt, unlinked_cnt);
        logger(msg);
    }
    return err_cnt == 0;
}

static void inspect_pe_patch_state(const char *exe_path, bool *out_patched, bool *out_lite, int *out_w, int *out_h) {
    *out_patched = false;
    *out_lite = false;
    *out_w = 640;
    *out_h = 480;
    zc_pe_t pe;
    if (!zc_pe_load(exe_path, &pe)) return;
    size_t cont_off = 0, cont_len = 0;
    if (zuma_slice_popcap_container_pe(pe.data, pe.size, &cont_off, &cont_len) && cont_off > 0) {
        zc_pe_t inner_pe;
        if (zc_pe_load_memory(pe.data + cont_off, cont_len, &inner_pe)) {
            zc_pe_free(&pe);
            pe = inner_pe;
        }
    }
    const IMAGE_SECTION_HEADER *zdata = zc_pe_find_section(&pe, ".zdata");
    const IMAGE_SECTION_HEADER *zres = zc_pe_find_section(&pe, ".zres");
    if (zdata || zres) {
        *out_patched = true;
    }
    if (zdata && zdata->PointerToRawData + 64 <= pe.size) {
        const uint8_t *zd = pe.data + zdata->PointerToRawData;
        /* Lite omits WebP modules (zumawebploader/zumawebpplayer/zumaoverlay/zumatransition) */
        bool has_webp_loader = false;
        for (DWORD off = 0; off + 18 <= zdata->SizeOfRawData && zdata->PointerToRawData + off + 18 <= pe.size; ++off) {
            if (memcmp(zd + off, "zumawebploader.dll", 18) == 0) {
                has_webp_loader = true;
                break;
            }
        }
        *out_lite = !has_webp_loader;
    }
    bool got_zres_dim = false;
    if (zdata && zdata->SizeOfRawData >= 0x1850 && zdata->PointerToRawData + 0x1850 <= pe.size) {
        const uint8_t *zt = pe.data + zdata->PointerToRawData + 0x1800;
        uint32_t magic = 0;
        memcpy(&magic, zt, 4);
        if (magic == 0x53455A52U) { /* 'RZES' */
            int32_t w = 0, h = 0;
            memcpy(&w, zt + 0x48, 4);
            memcpy(&h, zt + 0x4C, 4);
            if (w >= 320 && h >= 240 && w <= 16384 && h <= 16384) {
                *out_w = w;
                *out_h = h;
                got_zres_dim = true;
            }
        }
    }
    if (!got_zres_dim && zres && zres->PointerToRawData + 0x50 <= pe.size) {
        const uint8_t *zr = pe.data + zres->PointerToRawData;
        uint32_t magic = 0;
        memcpy(&magic, zr, 4);
        if (magic == 0x53455A52U) { /* 'RZES' */
            int32_t w = 0, h = 0;
            memcpy(&w, zr + 0x48, 4);
            memcpy(&h, zr + 0x4C, 4);
            if (w >= 320 && h >= 240 && w <= 16384 && h <= 16384) {
                *out_w = w;
                *out_h = h;
            }
        }
    }
    zc_pe_free(&pe);
}

bool zc_android_inspect_zuma_dir(const char *dir_path, zc_android_dir_status_t *out_status) {
    if (!out_status) return false;
    memset(out_status, 0, sizeof(*out_status));
    out_status->patched_w = 640;
    out_status->patched_h = 480;
    if (!dir_path || !*dir_path) return false;

    bool is_dir = false;
    out_status->has_images     = path_exists_ci_entry(dir_path, "images", NULL, 0, &is_dir) && is_dir;
    out_status->has_sounds     = path_exists_ci_entry(dir_path, "sounds", NULL, 0, &is_dir) && is_dir;
    out_status->has_properties = path_exists_ci_entry(dir_path, "properties", NULL, 0, &is_dir) && is_dir;
    out_status->has_levels     = path_exists_ci_entry(dir_path, "levels", NULL, 0, &is_dir) && is_dir;

    char actual_exe[128] = {0};
    if (path_exists_ci_entry(dir_path, "Zuma.exe", actual_exe, sizeof(actual_exe), &is_dir) && !is_dir) {
        char full[ZC_PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", dir_path, actual_exe);
        if (is_valid_pe32_file(full)) {
            out_status->has_exe = true;
            snprintf(out_status->exe_name, sizeof(out_status->exe_name), "%s", actual_exe);
        }
    } else if (path_exists_ci_entry(dir_path, "PopCapGame1.exe", actual_exe, sizeof(actual_exe), &is_dir) && !is_dir) {
        char full[ZC_PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", dir_path, actual_exe);
        if (is_valid_pe32_file(full)) {
            out_status->has_exe = true;
            snprintf(out_status->exe_name, sizeof(out_status->exe_name), "%s", actual_exe);
        }
    } else {
        DIR *d = opendir(dir_path);
        if (d) {
            struct dirent *ent;
            while ((ent = readdir(d)) != NULL) {
                size_t l = strlen(ent->d_name);
                if (l > 4 && strcasecmp(ent->d_name + l - 4, ".exe") == 0) {
                    char full[ZC_PATH_MAX];
                    snprintf(full, sizeof(full), "%s/%s", dir_path, ent->d_name);
                    if (is_valid_pe32_file(full)) {
                        out_status->has_exe = true;
                        snprintf(out_status->exe_name, sizeof(out_status->exe_name), "%s", ent->d_name);
                        break;
                    }
                }
            }
            closedir(d);
        }
    }

    char bak_path[ZC_PATH_MAX], bak_exe_path[ZC_PATH_MAX], old_bak_path[ZC_PATH_MAX];
    snprintf(bak_path, sizeof(bak_path), "%s/bak/Zuma.exe", dir_path);
    snprintf(bak_exe_path, sizeof(bak_exe_path), "%s/bak/%s", dir_path,
             out_status->exe_name[0] ? out_status->exe_name : "Zuma.exe");
    snprintf(old_bak_path, sizeof(old_bak_path), "%s/modules/bak/Zuma.exe", dir_path);
    struct stat st;
    out_status->has_backup = (stat(bak_path, &st) == 0 && S_ISREG(st.st_mode)) ||
                             (stat(bak_exe_path, &st) == 0 && S_ISREG(st.st_mode)) ||
                             (stat(old_bak_path, &st) == 0 && S_ISREG(st.st_mode));

    if (out_status->has_exe) {
        char exe_full[ZC_PATH_MAX];
        snprintf(exe_full, sizeof(exe_full), "%s/%s", dir_path, out_status->exe_name);
        inspect_pe_patch_state(exe_full, &out_status->is_patched, &out_status->is_lite_patched,
                               &out_status->patched_w, &out_status->patched_h);
    }

    char mod_dir[ZC_PATH_MAX];
    if (path_exists_ci_entry(dir_path, "modules", actual_exe, sizeof(actual_exe), &is_dir) && is_dir) {
        out_status->has_modules_dir = true;
        snprintf(mod_dir, sizeof(mod_dir), "%s/%s", dir_path, actual_exe);
        DIR *md = opendir(mod_dir);
        if (md) {
            struct dirent *me;
            while ((me = readdir(md)) != NULL) {
                size_t l = strlen(me->d_name);
                if (l > 4 && strcasecmp(me->d_name + l - 4, ".dll") == 0) {
                    out_status->module_count++;
                }
            }
            closedir(md);
        }
    }

    char fg_chk[ZC_PATH_MAX];
    if (path_exists_ci_entry(dir_path, "properties", actual_exe, sizeof(actual_exe), &is_dir) && is_dir) {
        snprintf(fg_chk, sizeof(fg_chk), "%s/%s/resources_extra.xml", dir_path, actual_exe);
        if (stat(fg_chk, &st) == 0) {
            out_status->is_full_game_assets = true;
        }
    }

    out_status->valid = (out_status->has_images && out_status->has_sounds &&
                         out_status->has_properties && out_status->has_exe);
    return out_status->valid;
}

static bool generate_layout_xml_file(const char *dir_path, int target_w, int target_h, zc_android_log_fn logger) {
    char prop_dir[ZC_PATH_MAX], layout_path[ZC_PATH_MAX];
    char prop_actual[128] = "properties";
    bool is_dir = false;
    path_exists_ci_entry(dir_path, "properties", prop_actual, sizeof(prop_actual), &is_dir);
    snprintf(prop_dir, sizeof(prop_dir), "%s/%s", dir_path, prop_actual);
    mkdir_p(prop_dir);
    snprintf(layout_path, sizeof(layout_path), "%s/layout.xml", prop_dir);

    int w = target_w >= 320 ? target_w : 640;
    int h = target_h >= 240 ? target_h : 480;
    double sw = (double)w / 640.0;
    double sh = (double)h / 480.0;
    double scale = (sw < sh) ? sw : sh;
    int board_offset_x = (w - (int)(640.0 * scale + 0.5)) / 2;
    int board_offset_y = (h - (int)(480.0 * scale + 0.5)) / 2;

    FILE *f = fopen(layout_path, "wb");
    if (!f) return false;
    fprintf(f,
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
            "<Layout width=\"%d\" height=\"%d\" scale=\"%.6f\" boardOffsetX=\"%d\" boardOffsetY=\"%d\">\n"
            "    <MainMenu>\n"
            "        <PlayBtn x=\"452\" y=\"64\" />\n"
            "        <GauntletBtn x=\"436\" y=\"153\" />\n"
            "        <OptionsBtn x=\"418\" y=\"236\" />\n"
            "        <MoreGamesBtn x=\"394\" y=\"305\" />\n"
            "        <QuitBtn x=\"496\" y=\"315\" />\n"
            "    </MainMenu>\n"
            "    <AdventureScreen>\n"
            "        <MainMenuBtn x=\"0\" y=\"438\" />\n"
            "        <PlayBtn x=\"542\" y=\"441\" />\n"
            "    </AdventureScreen>\n"
            "    <GauntletScreen>\n"
            "        <BackBtn x=\"177\" y=\"444\" />\n"
            "        <PlayBtn x=\"277\" y=\"444\" />\n"
            "        <NextBtn x=\"390\" y=\"444\" />\n"
            "        <MainMenuBtn x=\"10\" y=\"422\" />\n"
            "        <SurvivalBtn x=\"506\" y=\"413\" />\n"
            "        <PracticeBtn x=\"505\" y=\"446\" />\n"
            "    </GauntletScreen>\n"
            "</Layout>\n",
            w, h, scale, board_offset_x, board_offset_y);
    fclose(f);
    if (logger) {
        char log_buf[256];
        snprintf(log_buf, sizeof(log_buf), "  [OK] Generated properties/layout.xml for %dx%d (scale %.3f).", w, h, scale);
        logger(log_buf);
    }
    return true;
}

static bool prepare_generated_assets_backups(ZcBakCtx *ctx, const zc_android_patch_opts_t *opts) {
    char dummy_res[ZC_PATH_MAX];
    const char *const static_gen_files[5] = {
        "images/DialogButtonLocked.jpg",
        "images/_Dialogbuttonlocked.gif",
        "images/advtemple5_tut.jpg",
        "images/baDotz_extra.gif",
        "properties/resources_extra.xml"
    };
    for (size_t i = 0; i < 5; ++i) {
        if (!prepare_deploy_target_path(ctx, static_gen_files[i], dummy_res, sizeof(dummy_res))) {
            return false;
        }
    }

    static const struct {
        const char *rel_path;
        int comp_idx;
    } proc_media[8] = {
        { "images/advdoor5.jpg",       45 },
        { "images/advtemple5.jpg",     46 },
        { "images/_advtemple5.gif",    46 },
        { "images/helpback_dev.jpg",   49 },
        { "images/helpfront_dev.jpg",  50 },
        { "images/_helpfront_dev.gif", 50 },
        { "images/tut_mouse_m.jpg",    51 },
        { "images/outscreen.jpg",      53 }
    };
    for (size_t i = 0; i < 8; ++i) {
        if (opts->comp_checked && !opts->comp_checked[proc_media[i].comp_idx]) continue;
        if (!prepare_deploy_target_path(ctx, proc_media[i].rel_path, dummy_res, sizeof(dummy_res))) {
            return false;
        }
    }

    {
        static const char *const dst_cols[6] = { "Orange", "Navy", "Cyan", "Black", "Cream", "Brown" };
        static const char *const pwr_types[5] = { "Accuracy", "Backwards", "Bomb", "Light", "Slow" };
        static const int comp_map[6][5] = {
            { 24, 29, 34, 39, 44 }, { 23, 28, 33, 38, 43 }, { 22, 27, 32, 37, 42 },
            { 20, 25, 30, 35, 40 }, { 21, 26, 31, 36, 41 }, { 125, 126, 127, 128, 129 }
        };
        for (int p = 0; p < 6; ++p) {
            for (int t = 0; t < 5; ++t) {
                int cidx = comp_map[p][t];
                if (opts->comp_checked && !opts->comp_checked[cidx]) continue;
                char rel_p[256];
                snprintf(rel_p, sizeof(rel_p), "images/ba%s%s.gif", pwr_types[t], dst_cols[p]);
                if (!prepare_deploy_target_path(ctx, rel_p, dummy_res, sizeof(dummy_res))) {
                    return false;
                }
            }
        }
    }
    return true;
}

bool zc_android_patch_game(const zc_android_patch_opts_t *opts, zc_android_patch_result_t *out_result) {
    if (out_result) memset(out_result, 0, sizeof(*out_result));
    if (!opts || !opts->target_dir || !opts->target_dir[0]) {
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "No target Zuma directory specified.");
        return false;
    }
    zc_android_log_fn logger = opts->logger ? opts->logger : zc_and_default_log;

    zc_android_dir_status_t st_info;
    if (!zc_android_inspect_zuma_dir(opts->target_dir, &st_info) || !st_info.has_exe) {
        const char *msg = "Invalid Zuma Deluxe directory (missing Zuma.exe or images/sounds/properties).";
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", msg);
        logger("[ERROR] Invalid Zuma Deluxe directory or executable not found.");
        return false;
    }

    char target_exe_path[ZC_PATH_MAX];
    snprintf(target_exe_path, sizeof(target_exe_path), "%s/%s", opts->target_dir, st_info.exe_name);

    int target_w = opts->width >= 480 ? opts->width : 480;
    int target_h = opts->height >= 320 ? opts->height : 320;

    char log_buf[512];
    snprintf(log_buf, sizeof(log_buf), "[PATCH] Starting Zuma Deluxe patching (%dx%d, %s)...",
             target_w, target_h, opts->is_lite ? "Lite" : "Full");
    logger(log_buf);

    /* 1. Immutable vanilla backup in <dir>/bak/Zuma.exe */
    char bak_dir[ZC_PATH_MAX], bak_path[ZC_PATH_MAX], old_bak_path[ZC_PATH_MAX];
    snprintf(bak_dir, sizeof(bak_dir), "%s/bak", opts->target_dir);
    snprintf(bak_path, sizeof(bak_path), "%s/bak/Zuma.exe", opts->target_dir);
    snprintf(old_bak_path, sizeof(old_bak_path), "%s/modules/bak/Zuma.exe", opts->target_dir);
    if (!mkdir_p(bak_dir)) {
        const char *err = "Failed to create bak/ directory for vanilla backups.";
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
        logger("[ERROR] Failed to create bak/ directory.");
        return false;
    }

    struct stat fst;
    if (stat(bak_path, &fst) != 0) {
        if (stat(old_bak_path, &fst) == 0 && is_valid_pe32_file(old_bak_path)) {
            if (!copy_file_atomic_posix(old_bak_path, bak_path)) {
                const char *err = "Failed to migrate existing backup from modules/bak/Zuma.exe to bak/Zuma.exe.";
                if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
                logger("[ERROR] Failed to migrate existing backup to bak/Zuma.exe.");
                return false;
            }
            logger("[BACKUP] Migrated existing backup from modules/bak/Zuma.exe to root bak/Zuma.exe.");
        } else {
            if (st_info.is_patched) {
                const char *err = "Target executable is already patched with ZuCompleluxe, and no backup was found in bak/Zuma.exe!";
                if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
                logger("[ERROR] Cannot create vanilla backup from an already patched executable.");
                return false;
            }
            logger("[BACKUP] Creating immutable original backup in bak/Zuma.exe...");
            if (!copy_file_atomic_posix(target_exe_path, bak_path)) {
                snprintf(log_buf, sizeof(log_buf),
                         "Failed to copy original executable to bak/Zuma.exe (errno %d: %s).",
                         errno, strerror(errno));
                if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", log_buf);
                logger("[ERROR] Failed to write bak/Zuma.exe. Check storage write permissions.");
                return false;
            }
        }
    } else {
        if (!is_valid_pe32_file(bak_path)) {
            const char *err = "Existing backup bak/Zuma.exe is corrupted or invalid.";
            if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
            logger("[ERROR] bak/Zuma.exe failed PE validation.");
            return false;
        }
        logger("[BACKUP] Verified existing immutable backup in bak/Zuma.exe.");
    }

    /* 2. Load vanilla PE from bak/Zuma.exe, unpack UPX if compressed, resolve dynamic sites */
    zc_pe_t pe;
    if (!zc_pe_load(bak_path, &pe)) {
        const char *err = "Failed to parse PE structure of bak/Zuma.exe.";
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
        logger("[ERROR] Failed to parse PE structure of bak/Zuma.exe.");
        return false;
    }

    uint8_t *container_prefix = NULL;
    size_t container_prefix_len = 0;
    bool has_container = zc_pe_extract_container_envelope(pe.data, pe.size, &container_prefix, &container_prefix_len);

    bool was_upx = false;
    if (!zc_pe_ensure_unpacked(&pe, logger, &was_upx)) {
        const char *err = "Failed to unpack UPX-compressed vanilla executable.";
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
        logger("[ERROR] UPX unpacking failed on vanilla executable.");
        free(container_prefix);
        zc_pe_free(&pe);
        return false;
    }

    char stage_err[512] = {0};
    zc_resolved_sites_t sites;
    logger("[ANALYZE] Scanning vanilla executable for dynamic engine signatures...");
    if (!zc_resolve_all_sites(&pe, opts->is_lite, &sites, stage_err, sizeof(stage_err))) {
        if (out_result) {
            snprintf(out_result->message, sizeof(out_result->message), "%s",
                     stage_err[0] ? stage_err : "Dynamic site resolution failed.");
        }
        snprintf(log_buf, sizeof(log_buf), "[ERROR] Signature scan failed: %.240s", stage_err);
        logger(log_buf);
        free(container_prefix);
        zc_pe_free(&pe);
        return false;
    }
    snprintf(log_buf, sizeof(log_buf), "  [OK] Resolved engine sites (GARR=%d, zumares_imp=%d, OEP=0x%08X)",
             sites.has_garr ? 1 : 0, sites.has_zumares_import ? 1 : 0, (unsigned int)sites.oep_crt);
    logger(log_buf);

    bool zumares_is_dir = false;
    bool has_zumares_file = path_exists_ci_entry(opts->target_dir, "zumares.dll", NULL, 0, &zumares_is_dir) && !zumares_is_dir;

    /* 3. Apply all ZuCompleluxe dynamic PE stages & CustomRes */
    logger("[BUILD] Dynamically assembling ZuCompleluxe PE stages...");
    if (!zc_pe_apply_all_stages(&pe, &sites, opts->is_lite, has_zumares_file, target_w, target_h,
                                logger, stage_err, sizeof(stage_err))) {
        if (out_result) {
            snprintf(out_result->message, sizeof(out_result->message), "%s",
                     stage_err[0] ? stage_err : "Dynamic PE patching failed.");
        }
        snprintf(log_buf, sizeof(log_buf), "[ERROR] Stage patching failed: %.240s", stage_err);
        logger(log_buf);
        free(container_prefix);
        zc_pe_free(&pe);
        return false;
    }

    /* 4. Recalculate Microsoft PE checksum */
    zc_pe_update_checksum(&pe);
    uint32_t new_checksum = pe.nt->OptionalHeader.CheckSum;
    snprintf(log_buf, sizeof(log_buf), "  [OK] PE Checksum recalculated: 0x%08X", (unsigned int)new_checksum);
    logger(log_buf);

    uint8_t *wrapped_buf = NULL;
    size_t wrapped_len = 0;
    const uint8_t *write_ptr = pe.data;
    size_t write_sz = pe.size;
    if (has_container) {
        if (!zc_pe_rewrap_container(container_prefix, container_prefix_len, &pe, &wrapped_buf, &wrapped_len)) {
            free(container_prefix);
            zc_pe_free(&pe);
            logger("[ERROR] Failed to re-wrap patched inner PE32 into Steam DRM container.");
            return false;
        }
        write_ptr = wrapped_buf;
        write_sz = wrapped_len;
        logger("  [OK] Re-wrapped patched engine PE32 inside preserved Steam DRM container.");
    }
    free(container_prefix);
    container_prefix = NULL;

    /* 5. Atomic write to target exe */
    char tmp_dst[ZC_PATH_MAX];
    snprintf(tmp_dst, sizeof(tmp_dst), "%s/%s.tmp_patch", opts->target_dir, st_info.exe_name);
    FILE *fo = fopen(tmp_dst, "wb");
    if (!fo) {
        snprintf(log_buf, sizeof(log_buf), "Failed to create temporary patched file (errno %d: %s).",
                 errno, strerror(errno));
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", log_buf);
        logger("[ERROR] Failed to write patched PE binary to storage.");
        free(wrapped_buf);
        zc_pe_free(&pe);
        return false;
    }
    bool write_ok = (fwrite(write_ptr, 1, write_sz, fo) == write_sz);
    if (fflush(fo) != 0) write_ok = false;
    if (fclose(fo) != 0) write_ok = false;
    free(wrapped_buf);
    wrapped_buf = NULL;
    zc_pe_free(&pe);

    if (!write_ok || rename(tmp_dst, target_exe_path) != 0) {
        unlink(tmp_dst);
        const char *err = "Failed to replace target Zuma.exe atomically.";
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
        logger("[ERROR] Failed to replace Zuma.exe with patched binary.");
        return false;
    }

    snprintf(log_buf, sizeof(log_buf), "  [OK] Patched %s deployed successfully.", st_info.exe_name);
    logger(log_buf);

    /* 6. Reset prior patch assets if re-patching, then back up all conflicts before deploying */
    char prev_manifest[ZC_PATH_MAX];
    snprintf(prev_manifest, sizeof(prev_manifest), "%s/%s", bak_dir, ZC_MANIFEST_FILES);
    if (stat(prev_manifest, &fst) == 0 ||
        has_bak_entry(bak_dir, "images", NULL, 0, NULL) ||
        has_bak_entry(bak_dir, "properties", NULL, 0, NULL) ||
        has_bak_entry(bak_dir, "levels", NULL, 0, NULL) ||
        st_info.is_full_game_assets) {
        logger("[CLEANUP] Resetting previous patch assets to vanilla before deploying new configuration...");
        int rst_errs = 0;
        if (!restore_assets_from_bak_internal(opts->target_dir, bak_dir, true, &rst_errs, logger)) {
            const char *err = "Failed to roll back previous patch assets cleanly before re-patching.";
            if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
            logger("[ERROR] Failed to restore prior backed-up assets during re-patch.");
            return false;
        }
    }

    ZcBakCtx bak_ctx;
    zc_bak_ctx_init(&bak_ctx, opts->target_dir, bak_dir);

    logger("[ASSETS] Backing up original assets and deploying XML definitions & visual configuration...");
    bool legacy_alg_patch_only = (!opts->full_game_mode && !opts->official_spheres);
    bool allow_customres = (target_w != 640 || target_h != 480) && !legacy_alg_patch_only;

    if (opts->assets_root_dir && opts->assets_root_dir[0]) {
        char src_patch_only[ZC_PATH_MAX];
        snprintf(src_patch_only, sizeof(src_patch_only), "%s/patch-only", opts->assets_root_dir);
        if (stat(src_patch_only, &fst) == 0 && S_ISDIR(fst.st_mode)) {
            int copied = 0;
            bool copy_err = false;
            const char *dst_sub = legacy_alg_patch_only ? "properties" : "";
            if (!copy_dir_recursive_tracked(&bak_ctx, src_patch_only, dst_sub, &copied, &copy_err) || copy_err) {
                zc_bak_ctx_free(&bak_ctx);
                const char *err = "Failed to back up original assets or deploy patch-only assets.";
                if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
                logger("[ERROR] Patch-only asset backup/deploy failed.");
                return false;
            }
            if (copied > 0) {
                snprintf(log_buf, sizeof(log_buf), "  [OK] Deployed %d patch-only asset file(s)%s.",
                         copied, legacy_alg_patch_only ? " (properties only; Legacy Algorithmic mode)" : "");
                logger(log_buf);
            }
        }
        /* Windows parity (zc_resource.c:233-237): replicate tut_mouse_r_.jpg -> tut_mouse_m_.jpg */
        if (!legacy_alg_patch_only && (!opts->comp_checked || opts->comp_checked[51])) {
            char src_mr_rel[ZC_PATH_MAX];
            bool mr_is_dir = false;
            if (resolve_rel_path_ci(opts->target_dir, "images/tut_mouse_r_.jpg", src_mr_rel, sizeof(src_mr_rel), &mr_is_dir) && !mr_is_dir) {
                char dst_mm_rel[ZC_PATH_MAX];
                if (prepare_deploy_target_exact_leaf(&bak_ctx, "images/tut_mouse_m_.jpg", dst_mm_rel, sizeof(dst_mm_rel))) {
                    char src_mr_abs[ZC_PATH_MAX], dst_mm_abs[ZC_PATH_MAX];
                    snprintf(src_mr_abs, sizeof(src_mr_abs), "%s/%s", opts->target_dir, src_mr_rel);
                    snprintf(dst_mm_abs, sizeof(dst_mm_abs), "%s/%s", opts->target_dir, dst_mm_rel);
                    copy_file_atomic_posix(src_mr_abs, dst_mm_abs);
                }
            }
        }
        if (opts->full_game_mode) {
            char src_full_game[ZC_PATH_MAX];
            snprintf(src_full_game, sizeof(src_full_game), "%s/full-game", opts->assets_root_dir);
            if (stat(src_full_game, &fst) == 0 && S_ISDIR(fst.st_mode)) {
                if (!prepare_fullgame_level_subdirs(&bak_ctx, src_full_game)) {
                    zc_bak_ctx_free(&bak_ctx);
                    const char *err = "Failed to back up or clean original level subdirectories.";
                    if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
                    logger("[ERROR] Full-Game level directory backup/cleanup failed.");
                    return false;
                }
                int copied_fg = 0;
                bool copy_err = false;
                if (!copy_dir_recursive_tracked(&bak_ctx, src_full_game, "", &copied_fg, &copy_err) || copy_err) {
                    zc_bak_ctx_free(&bak_ctx);
                    const char *err = "Failed to back up original assets or deploy Full-Game assets.";
                    if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
                    logger("[ERROR] Full-Game asset backup/deploy failed.");
                    return false;
                }
                if (copied_fg > 0) {
                    snprintf(log_buf, sizeof(log_buf), "  [OK] Deployed %d Full-Game level/asset file(s).", copied_fg);
                    logger(log_buf);
                }
            }
        }
    }

    if (!prepare_generated_assets_backups(&bak_ctx, opts)) {
        zc_bak_ctx_free(&bak_ctx);
        const char *err = "Failed to prepare backups for generated visual assets.";
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
        logger("[ERROR] Failed to prepare backups before asset generation.");
        return false;
    }

    if (!legacy_alg_patch_only) {
        zc_android_generate_procedural_retail_assets(opts->target_dir, opts->comp_checked, logger);
        zc_android_generate_dialog_button_locked(opts->target_dir, logger);
        zc_android_generate_advtemple5_tut(opts->target_dir, logger);
        zc_android_generate_badotz_extra(opts->target_dir, logger);
        zc_android_generate_powerups(opts->target_dir, opts->comp_checked, logger);
    } else {
        logger("  [INFO] Patch-Only Legacy Algorithmic Mode: skipping synthetic image generation (pure RAM synthesis active).");
    }

    zc_android_generate_resources_extra_xml(
        opts->target_dir, opts->is_lite, opts->full_game_mode,
        target_w, target_h, opts->comp_checked, logger);

    if (allow_customres) {
        logger("[SCALER] Generating procedural custom-resolution UI assets (imagescustomres/)...");
        char custom_actual[128] = {0};
        bool custom_is_dir = false;
        if (path_exists_ci_entry(opts->target_dir, "imagescustomres", custom_actual, sizeof(custom_actual), &custom_is_dir) && custom_is_dir) {
            if (!backup_untracked_dir_files_once(&bak_ctx, custom_actual)) {
                zc_bak_ctx_free(&bak_ctx);
                if (out_result) snprintf(out_result->message, sizeof(out_result->message), "Failed to back up existing imagescustomres/ files.");
                return false;
            }
        } else {
            if (!mkdir_p_tracked(&bak_ctx, "imagescustomres")) {
                zc_bak_ctx_free(&bak_ctx);
                if (out_result) snprintf(out_result->message, sizeof(out_result->message), "Failed to create imagescustomres/ directory.");
                return false;
            }
        }
        zc_android_generate_custom_menubar(opts->target_dir, target_w, target_h, logger);
        zc_android_generate_scaled_ui_assets(
            opts->target_dir, target_w, target_h, opts->full_game_mode, logger);
        record_dir_files_in_manifest(&bak_ctx, "imagescustomres");
    } else {
        char custom_actual[128] = {0};
        bool custom_is_dir = false;
        if (path_exists_ci_entry(opts->target_dir, "imagescustomres", custom_actual, sizeof(custom_actual), &custom_is_dir) && custom_is_dir) {
            char custom_dir[ZC_PATH_MAX];
            snprintf(custom_dir, sizeof(custom_dir), "%s/%s", opts->target_dir, custom_actual);
            remove_dir_recursive_posix(custom_dir);
            logger("[CLEANUP] Removed imagescustomres/ directory (native 640x480 uses original images/).");
        }
    }

    if (!opts->full_game_mode) {
        char dummy_res[ZC_PATH_MAX];
        if (!prepare_deploy_target_path(&bak_ctx, "properties/layout.xml", dummy_res, sizeof(dummy_res))) {
            zc_bak_ctx_free(&bak_ctx);
            if (out_result) snprintf(out_result->message, sizeof(out_result->message), "Failed to back up properties/layout.xml.");
            return false;
        }
        if (!zc_android_generate_populated_layout_xml(opts->target_dir, target_exe_path, target_w, target_h, logger)) {
            generate_layout_xml_file(opts->target_dir, target_w, target_h, logger);
        }
    } else {
        logger("  [OK] Preserved Full-Game properties/layout.xml (fixed hardcoded Full-Game layout).");
    }

    /* Deploy bundled sidecar DLLs from assets_root_dir/modules/ into <target_dir>/modules/ */
    static const struct {
        const char *name;
        bool full_only;
        int comp_idx;
    } sidecars[] = {
        { "zumadllchecker.dll",  false, 0   },
        { "zumacustommap.dll",   false, 4   },
        { "zumacplxcredit.dll",  false, 5   },
        { "zumatestingkit.dll",  false, 6   },
        { "zumadisplay.dll",     false, 7   },
        { "zumareshandler.dll",  false, 8   },
        { "zumapriority.dll",    false, 3   },
        { "zumablends.dll",      false, 131 },
        { "zumapathattr.dll",    false, 9   },
        { "zumaextraoption.dll", false, 135 },
        { "zumacolorblind.dll",  false, 136 },
        { "zumaerrorreport.dll", false, 140 },
        { "zumaextraskin.dll",   false, 141 },
        { "zumacustompath.dll",  false, 142 },
        { "zumacolorramp.dll",   false, 143 },
        { "zumaachievement.dll", false, 144 },
        { "zumaextraadv.dll", false, 145 },
        { "zumapopup.dll",    false, 146 },
        { "zumawebploader.dll",  true,  10  },
        { "zumawebpplayer.dll",  true,  11  },
        { "zumaoverlay.dll",     true,  130 },
        { "zumatransition.dll",  true,  133 },
        { "zumaextracurve.dll",  false, 2   },
        { "zumaextracolor.dll",  false, 1   },
    };

    if (opts->assets_root_dir && opts->assets_root_dir[0]) {
        char src_mod_root[ZC_PATH_MAX];
        snprintf(src_mod_root, sizeof(src_mod_root), "%s/modules", opts->assets_root_dir);
        if (stat(src_mod_root, &fst) == 0 && S_ISDIR(fst.st_mode)) {
            if (!mkdir_p_tracked(&bak_ctx, "modules")) {
                zc_bak_ctx_free(&bak_ctx);
                if (out_result) snprintf(out_result->message, sizeof(out_result->message), "Failed to create modules/ directory.");
                return false;
            }
            for (size_t i = 0; i < sizeof(k_legacy_dlls) / sizeof(k_legacy_dlls[0]); ++i) {
                char leg[ZC_PATH_MAX];
                snprintf(leg, sizeof(leg), "%s/modules/%s", opts->target_dir, k_legacy_dlls[i]);
                unlink(leg);
            }
            int deployed_dlls = 0;
            for (size_t i = 0; i < sizeof(sidecars) / sizeof(sidecars[0]); ++i) {
                char src_dll[ZC_PATH_MAX], rel_dll[256], resolved_dll[ZC_PATH_MAX], dst_dll[ZC_PATH_MAX];
                snprintf(src_dll, sizeof(src_dll), "%s/%s", src_mod_root, sidecars[i].name);
                snprintf(rel_dll, sizeof(rel_dll), "modules/%s", sidecars[i].name);
                snprintf(dst_dll, sizeof(dst_dll), "%s/%s", opts->target_dir, rel_dll);

                if (opts->is_lite && sidecars[i].full_only) {
                    unlink(dst_dll);
                    continue;
                }
                if (sidecars[i].comp_idx > 0 && opts->comp_checked && !opts->comp_checked[sidecars[i].comp_idx]) {
                    unlink(dst_dll);
                    continue;
                }
                if (stat(src_dll, &fst) != 0 || !S_ISREG(fst.st_mode)) {
                    continue;
                }
                if (!prepare_deploy_target_path(&bak_ctx, rel_dll, resolved_dll, sizeof(resolved_dll))) {
                    zc_bak_ctx_free(&bak_ctx);
                    if (out_result) snprintf(out_result->message, sizeof(out_result->message), "Failed to back up modules/%s.", sidecars[i].name);
                    return false;
                }
                snprintf(dst_dll, sizeof(dst_dll), "%s/%s", opts->target_dir, resolved_dll);
                if (copy_file_atomic_posix(src_dll, dst_dll)) {
                    deployed_dlls++;
                }
            }
            snprintf(log_buf, sizeof(log_buf), "  [OK] Deployed %d sidecar DLL module(s) to modules/.", deployed_dlls);
            logger(log_buf);
        }
    }

    zc_bak_ctx_free(&bak_ctx);

    zc_android_dir_status_t post_st;
    zc_android_inspect_zuma_dir(opts->target_dir, &post_st);
    if (post_st.module_count > 0) {
        snprintf(log_buf, sizeof(log_buf), "  [OK] Verified %d sidecar DLL module(s) in modules/.", post_st.module_count);
        logger(log_buf);
    } else {
        logger("[WARN] No Windows modules/*.dll sidecars found in folder.");
    }

    /* 7. Verify patched PE integrity against unpacked vanilla PE */
    logger("[VERIFY] Running full PE architecture & security verification...");
    zc_pe_t verified_pe, vanilla_pe;
    bool v_ok = zc_pe_load(target_exe_path, &verified_pe);
    bool b_ok = zc_pe_load(bak_path, &vanilla_pe);
    if (v_ok && b_ok) {
        if (has_container) {
            zc_pe_ensure_unpacked(&verified_pe, NULL, NULL);
        }
        if (was_upx || has_container) {
            zc_pe_ensure_unpacked(&vanilla_pe, NULL, NULL);
        }
        zc_verify_result_t vres;
        memset(&vres, 0, sizeof(vres));
        if (zc_verify_pe_integrity(&verified_pe, &vanilla_pe, opts->is_lite, &vres, logger)) {
            logger("[SUCCESS] PE Architecture Verification: 100% Passed!");
        } else {
            snprintf(log_buf, sizeof(log_buf), "[WARNING] Verification reported %d issue(s): %.220s",
                     vres.error_count, vres.error_log);
            logger(log_buf);
        }
    }
    if (v_ok) zc_pe_free(&verified_pe);
    if (b_ok) zc_pe_free(&vanilla_pe);

    if (out_result) {
        out_result->success = true;
        out_result->patched_checksum = new_checksum;
        out_result->patched_w = target_w;
        out_result->patched_h = target_h;
        snprintf(out_result->exe_path, sizeof(out_result->exe_path), "%s", target_exe_path);
        snprintf(out_result->message, sizeof(out_result->message),
                 "Zuma Deluxe successfully patched (%dx%d %s) with valid PE checksum 0x%08X!",
                 target_w, target_h, opts->is_lite ? "Lite" : "Full", (unsigned int)new_checksum);
    }

    logger("[SUCCESS] Zuma Deluxe successfully patched and ready to play!");
    return true;
}

bool zc_android_restore_game(const char *dir_path, zc_android_log_fn logger, char *err_buf, size_t err_buf_sz) {
    if (!logger) logger = zc_and_default_log;
    if (err_buf && err_buf_sz > 0) err_buf[0] = '\0';

    if (!dir_path || !*dir_path) {
        if (err_buf) snprintf(err_buf, err_buf_sz, "No target Zuma directory specified.");
        return false;
    }

    zc_android_dir_status_t st_info;
    zc_android_inspect_zuma_dir(dir_path, &st_info);
    const char *exe_name = st_info.exe_name[0] ? st_info.exe_name : "Zuma.exe";

    char bak_dir[ZC_PATH_MAX], bak_path[ZC_PATH_MAX], bak_exe_path[ZC_PATH_MAX], old_bak_path[ZC_PATH_MAX], target_exe[ZC_PATH_MAX];
    snprintf(bak_dir, sizeof(bak_dir), "%s/bak", dir_path);
    snprintf(bak_path, sizeof(bak_path), "%s/bak/Zuma.exe", dir_path);
    snprintf(bak_exe_path, sizeof(bak_exe_path), "%s/bak/%s", dir_path, exe_name);
    snprintf(old_bak_path, sizeof(old_bak_path), "%s/modules/bak/Zuma.exe", dir_path);
    snprintf(target_exe, sizeof(target_exe), "%s/%s", dir_path, exe_name);

    const char *use_bak = NULL;
    if (is_valid_pe32_file(bak_path)) {
        use_bak = bak_path;
    } else if (is_valid_pe32_file(bak_exe_path)) {
        use_bak = bak_exe_path;
    } else if (is_valid_pe32_file(old_bak_path)) {
        use_bak = old_bak_path;
    } else {
        const char *msg = "Original backup not found or invalid in bak/Zuma.exe. Cannot restore.";
        if (err_buf) snprintf(err_buf, err_buf_sz, "%s", msg);
        logger("[ERROR] Original backup not found or invalid in bak/Zuma.exe.");
        return false;
    }

    logger("[RESTORE] Restoring original Zuma.exe atomically from backup...");
    if (!copy_file_atomic_posix(use_bak, target_exe)) {
        const char *msg = "Failed to restore Zuma.exe from backup.";
        if (err_buf) snprintf(err_buf, err_buf_sz, "%s", msg);
        logger("[ERROR] Failed to restore Zuma.exe from backup (bak/ preserved).");
        return false;
    }

    struct stat fst;
    if (stat(bak_dir, &fst) == 0 && S_ISDIR(fst.st_mode)) {
        int asset_errs = 0;
        if (!restore_assets_from_bak_internal(dir_path, bak_dir, false, &asset_errs, logger) || asset_errs > 0) {
            const char *msg = "Partial restore failure while restoring backed-up assets; bak/ preserved for safety.";
            if (err_buf) snprintf(err_buf, err_buf_sz, "%s", msg);
            logger("[ERROR] Restore encountered file errors; bak/ preserved for recovery.");
            return false;
        }
        remove_dir_recursive_posix(bak_dir);
    } else {
        int asset_errs = 0;
        restore_assets_from_bak_internal(dir_path, bak_dir, false, &asset_errs, logger);
    }

    char old_bak_dir[ZC_PATH_MAX];
    snprintf(old_bak_dir, sizeof(old_bak_dir), "%s/modules/bak", dir_path);
    if (stat(old_bak_dir, &fst) == 0 && S_ISDIR(fst.st_mode)) {
        remove_dir_recursive_posix(old_bak_dir);
    }
    char mod_dir[ZC_PATH_MAX];
    snprintf(mod_dir, sizeof(mod_dir), "%s/modules", dir_path);
    rmdir(mod_dir);

    logger("[SUCCESS] Zuma Deluxe restored to authentic original state!");
    return true;
}
