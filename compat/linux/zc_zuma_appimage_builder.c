#include "zc_zuma_appimage_builder.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static void emit_log(zc_appimg_log_fn logger, const char *fmt, ...) {
    if (!logger || !fmt) return;
    char buf[1200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    logger(buf);
}

static int is_reg_file(const char *p) {
    struct stat st;
    return (p && p[0] && stat(p, &st) == 0 && S_ISREG(st.st_mode));
}

static int is_dir_path(const char *p) {
    struct stat st;
    return (p && p[0] && stat(p, &st) == 0 && S_ISDIR(st.st_mode));
}

static void mkdir_recursive(const char *path) {
    if (!path || !path[0]) return;
    char tmp[1280];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static void rm_rf_dir(const char *path) {
    if (!path || !path[0]) return;
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (!S_ISDIR(st.st_mode)) {
        unlink(path);
        return;
    }
    DIR *dp = opendir(path);
    if (dp) {
        struct dirent *de;
        while ((de = readdir(dp)) != NULL) {
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
            char sub[1400];
            snprintf(sub, sizeof(sub), "%s/%s", path, de->d_name);
            rm_rf_dir(sub);
        }
        closedir(dp);
    }
    rmdir(path);
}

static int copy_file_mode(const char *src, const char *dst, mode_t mode) {
    FILE *in = fopen(src, "rb");
    if (!in) return -1;
    FILE *out = fopen(dst, "wb");
    if (!out) {
        fclose(in);
        return -2;
    }
    uint8_t buf[65536];
    size_t n;
    int err = 0;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            err = -3;
            break;
        }
    }
    fclose(in);
    if (fclose(out) != 0) err = -4;
    if (err == 0 && mode != 0) {
        chmod(dst, mode);
    }
    return err;
}

static int copy_dir_contents(const char *src_dir, const char *dst_dir, mode_t file_mode) {
    DIR *dp = opendir(src_dir);
    if (!dp) return -1;
    mkdir_recursive(dst_dir);
    struct dirent *de;
    int copied = 0;
    while ((de = readdir(dp)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char sp[1400], dp_path[1400];
        snprintf(sp, sizeof(sp), "%s/%s", src_dir, de->d_name);
        snprintf(dp_path, sizeof(dp_path), "%s/%s", dst_dir, de->d_name);
        struct stat st;
        if (stat(sp, &st) == 0 && S_ISREG(st.st_mode)) {
            if (copy_file_mode(sp, dp_path, file_mode) == 0) {
                copied++;
            }
        }
    }
    closedir(dp);
    return copied;
}

static void slugify_name(const char *name, char *out, size_t out_sz) {
    size_t j = 0;
    for (size_t i = 0; name && name[i] && j + 1 < out_sz; ++i) {
        unsigned char ch = (unsigned char)name[i];
        if (isalnum(ch)) {
            out[j++] = (char)tolower(ch);
        } else if (j > 0 && out[j - 1] != '-') {
            out[j++] = '-';
        }
    }
    while (j > 0 && out[j - 1] == '-') j--;
    if (j == 0) snprintf(out, out_sz, "zuma-deluxe");
    else out[j] = '\0';
}

static int find_in_path(const char *cmd, char *out, size_t out_sz) {
    const char *path_env = getenv("PATH");
    if (!path_env || !cmd || !cmd[0]) return 0;
    char *dup = strdup(path_env);
    if (!dup) return 0;
    char *save = NULL;
    for (char *tok = strtok_r(dup, ":", &save); tok; tok = strtok_r(NULL, ":", &save)) {
        char cand[1280];
        snprintf(cand, sizeof(cand), "%s/%s", tok, cmd);
        if (access(cand, X_OK) == 0 && is_reg_file(cand)) {
            snprintf(out, out_sz, "%s", cand);
            free(dup);
            return 1;
        }
    }
    free(dup);
    return 0;
}

static int find_appimage_tool(const char *appdir, const char *self_dir,
                              const char *name, const char *appdir_sub,
                              char *out, size_t out_sz) {
    char cand[1280];
    if (appdir && appdir[0] && appdir_sub && appdir_sub[0]) {
        snprintf(cand, sizeof(cand), "%s/%s", appdir, appdir_sub);
        if (is_reg_file(cand)) {
            snprintf(out, out_sz, "%s", cand);
            return 1;
        }
    }
    if (self_dir && self_dir[0]) {
        const char *rels[] = {
            "%s/%s",
            "%s/../share/zucompleluxe/%s",
            "%s/../cache/%s",
            "%s/../../cache/%s"
        };
        for (size_t i = 0; i < sizeof(rels) / sizeof(rels[0]); ++i) {
            snprintf(cand, sizeof(cand), rels[i], self_dir, name);
            if (is_reg_file(cand)) {
                snprintf(out, out_sz, "%s", cand);
                return 1;
            }
        }
    }
    return find_in_path(name, out, out_sz);
}

static int is_safe_bundle_lib(const char *bname) {
    static const char *const kPrefixes[] = {
        "libwebp", "libsharpyuv", "libgif", "libopenmpt", "libmpg123",
        "libogg", "libvorbis", "libSDL2", "libfreetype", "libpng16",
        "libjpeg", "libturbojpeg", "libbz2", "libbrotli",
        "liblz4", "libzstd", "liblzo2", "liblzma"
    };
    for (size_t i = 0; i < sizeof(kPrefixes) / sizeof(kPrefixes[0]); ++i) {
        if (strncmp(bname, kPrefixes[i], strlen(kPrefixes[i])) == 0 && strstr(bname, ".so") != NULL) {
            return 1;
        }
    }
    return 0;
}

static void bundle_libs_from_ldd(const char *bin_path, const char *dst_lib_dir) {
    char cmd[1400];
    snprintf(cmd, sizeof(cmd), "ldd \"%s\" 2>/dev/null", bin_path);
    FILE *pp = popen(cmd, "r");
    if (!pp) return;
    char line[1024];
    while (fgets(line, sizeof(line), pp) != NULL) {
        const char *arrow = strstr(line, "=> ");
        if (!arrow) continue;
        const char *p = arrow + 3;
        if (*p != '/') continue;
        char libpath[1024];
        size_t i = 0;
        while (*p && !isspace((unsigned char)*p) && i + 1 < sizeof(libpath)) {
            libpath[i++] = *p++;
        }
        libpath[i] = '\0';
        const char *sl = strrchr(libpath, '/');
        const char *bname = sl ? (sl + 1) : libpath;
        if (is_safe_bundle_lib(bname) && is_reg_file(libpath)) {
            char dst[1400];
            snprintf(dst, sizeof(dst), "%s/%s", dst_lib_dir, bname);
            if (!is_reg_file(dst)) {
                copy_file_mode(libpath, dst, 0755);
            }
        }
    }
    pclose(pp);
}

static int run_mksquashfs(const char *mksquashfs_bin, const char *src_dir, const char *out_squash) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        const char *argv[] = {
            mksquashfs_bin,
            src_dir,
            out_squash,
            "-root-owned",
            "-noappend",
            "-comp",
            "gzip",
            "-quiet",
            NULL
        };
        execvp(mksquashfs_bin, (char *const *)argv);
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -2;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) return -3;
    return 0;
}

static int concat_two_files(const char *part1, const char *part2, const char *out_file, mode_t mode) {
    FILE *out = fopen(out_file, "wb");
    if (!out) return -1;
    const char *parts[2] = { part1, part2 };
    uint8_t buf[65536];
    int err = 0;
    for (int i = 0; i < 2 && err == 0; ++i) {
        FILE *in = fopen(parts[i], "rb");
        if (!in) {
            err = -2 - i;
            break;
        }
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
            if (fwrite(buf, 1, n, out) != n) {
                err = -4;
                break;
            }
        }
        fclose(in);
    }
    if (fclose(out) != 0 && err == 0) err = -5;
    if (err == 0 && mode != 0) chmod(out_file, mode);
    return err;
}

void zc_linux_sanitize_appimage_stem(const char *app_name, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", app_name ? app_name : "");

    /* Trim leading/trailing whitespace */
    size_t start = 0;
    while (tmp[start] && isspace((unsigned char)tmp[start])) start++;
    size_t len = strlen(tmp + start);
    while (len > 0 && isspace((unsigned char)tmp[start + len - 1])) len--;
    memmove(tmp, tmp + start, len);
    tmp[len] = '\0';

    /* Strip trailing case-insensitive ".appimage" if user typed it */
    if (len > 9 && strcasecmp(tmp + len - 9, ".appimage") == 0) {
        len -= 9;
        while (len > 0 && isspace((unsigned char)tmp[len - 1])) len--;
        tmp[len] = '\0';
    }

    /* Replace path separators and control chars with '_' */
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)tmp[i];
        if (c == '/' || c == '\\' || c < 32 || c == 127) {
            tmp[i] = '_';
        }
    }

    /* Collapse all-dot stems */
    int non_dot = 0;
    for (size_t i = 0; i < len; ++i) {
        if (tmp[i] != '.') { non_dot = 1; break; }
    }
    if (len == 0 || !non_dot) {
        snprintf(out, out_sz, "Zuma Deluxe");
    } else {
        snprintf(out, out_sz, "%s", tmp);
    }
}

static void read_tracked_appimage(const char *game_dir, char *out_name, size_t name_sz,
                                  char *out_mirror, size_t mirror_sz) {
    if (out_name && name_sz > 0) out_name[0] = '\0';
    if (out_mirror && mirror_sz > 0) out_mirror[0] = '\0';
    if (!game_dir || !game_dir[0]) return;
    char trk[1280];
    snprintf(trk, sizeof(trk), "%s/.zc_linux_appimage", game_dir);
    FILE *fp = fopen(trk, "r");
    if (!fp) return;
    char l1[512] = {0}, l2[1280] = {0};
    if (fgets(l1, sizeof(l1), fp)) {
        size_t n = strlen(l1);
        while (n > 0 && (l1[n - 1] == '\n' || l1[n - 1] == '\r')) l1[--n] = '\0';
        if (out_name && name_sz > 0 && !strchr(l1, '/') && !strchr(l1, '\\')) {
            snprintf(out_name, name_sz, "%s", l1);
        }
    }
    if (fgets(l2, sizeof(l2), fp)) {
        size_t n = strlen(l2);
        while (n > 0 && (l2[n - 1] == '\n' || l2[n - 1] == '\r')) l2[--n] = '\0';
        if (out_mirror && mirror_sz > 0 && l2[0] == '/') {
            snprintf(out_mirror, mirror_sz, "%s", l2);
        }
    }
    fclose(fp);
}

int zc_linux_build_game_appimage(
    const char *game_dir,
    const char *self_dir,
    const char *app_name,
    const char *aot_so_path,
    const char *icon_png_path,
    zc_appimg_log_fn logger,
    char *out_appimage_path,
    size_t out_appimage_sz,
    char *out_exec_path,
    size_t out_exec_sz)
{
    if (!game_dir || !game_dir[0]) return -1;
    char clean_stem[192];
    zc_linux_sanitize_appimage_stem(app_name, clean_stem, sizeof(clean_stem));
    const char *disp_name = clean_stem;

    char new_fname[256];
    snprintf(new_fname, sizeof(new_fname), "%s.AppImage", clean_stem);

    const char *appdir = getenv("ZC_APPDIR");
    if (!appdir || !appdir[0]) appdir = getenv("APPDIR");

    char runner_bin[1280] = {0};
    char mksquash_bin[1280] = {0};
    char runtime_bin[1280] = {0};

    if (!find_appimage_tool(appdir, self_dir, "zucompleluxe-runner", "usr/bin/zucompleluxe-runner",
                            runner_bin, sizeof(runner_bin))) {
        emit_log(logger, "[ERROR] Cannot find zucompleluxe-runner to build Zuma.AppImage.");
        return -2;
    }
    if (!find_appimage_tool(appdir, self_dir, "mksquashfs", "usr/bin/mksquashfs",
                            mksquash_bin, sizeof(mksquash_bin))) {
        emit_log(logger, "[ERROR] mksquashfs missing (install squashfs-tools or use full AppImage).");
        return -3;
    }
    if (!find_appimage_tool(appdir, self_dir, "runtime-x86_64", "usr/share/zucompleluxe/runtime-x86_64",
                            runtime_bin, sizeof(runtime_bin))) {
        emit_log(logger, "[ERROR] AppImage runtime-x86_64 missing; cannot package Zuma.AppImage.");
        return -4;
    }

    pid_t pid = getpid();
    char work_appdir[512], work_squash[512], work_appimage[512];
    snprintf(work_appdir,   sizeof(work_appdir),   "/tmp/zc_zuma_appdir_%d", (int)pid);
    snprintf(work_squash,   sizeof(work_squash),   "/tmp/zc_zuma_appdir_%d.squashfs", (int)pid);
    snprintf(work_appimage, sizeof(work_appimage), "/tmp/zc_zuma_built_%d.AppImage", (int)pid);

    rm_rf_dir(work_appdir);
    unlink(work_squash);
    unlink(work_appimage);

    char sub[1024];
    snprintf(sub, sizeof(sub), "%s/usr/bin", work_appdir);
    mkdir_recursive(sub);
    snprintf(sub, sizeof(sub), "%s/usr/lib", work_appdir);
    mkdir_recursive(sub);
    snprintf(sub, sizeof(sub), "%s/usr/share/zucompleluxe/fonts", work_appdir);
    mkdir_recursive(sub);

    /* 1. Copy runner binary */
    char dst_runner[1024];
    snprintf(dst_runner, sizeof(dst_runner), "%s/usr/bin/zucompleluxe-runner", work_appdir);
    if (copy_file_mode(runner_bin, dst_runner, 0755) != 0) {
        emit_log(logger, "[ERROR] Failed staging zucompleluxe-runner for Zuma.AppImage.");
        rm_rf_dir(work_appdir);
        return -5;
    }

    /* 2. Copy safe shared libraries */
    char dst_lib[1024];
    snprintf(dst_lib, sizeof(dst_lib), "%s/usr/lib", work_appdir);
    int copied_libs = 0;
    if (appdir && appdir[0]) {
        char src_lib[1280];
        snprintf(src_lib, sizeof(src_lib), "%s/usr/lib", appdir);
        if (is_dir_path(src_lib)) {
            int n = copy_dir_contents(src_lib, dst_lib, 0755);
            if (n > 0) copied_libs += n;
        }
    }
    if (copied_libs == 0) {
        bundle_libs_from_ldd(runner_bin, dst_lib);
        const char *openmpt_cands[] = {
            "/usr/lib/libopenmpt.so.0",
            "/usr/lib64/libopenmpt.so.0",
            "/usr/lib/x86_64-linux-gnu/libopenmpt.so.0"
        };
        for (size_t i = 0; i < sizeof(openmpt_cands) / sizeof(openmpt_cands[0]); ++i) {
            if (is_reg_file(openmpt_cands[i])) {
                char dst_ompt[1280];
                snprintf(dst_ompt, sizeof(dst_ompt), "%s/libopenmpt.so.0", dst_lib);
                copy_file_mode(openmpt_cands[i], dst_ompt, 0755);
                bundle_libs_from_ldd(openmpt_cands[i], dst_lib);
                break;
            }
        }
    }

    /* 3. Copy FreeType2 fonts */
    char dst_fonts[1024];
    snprintf(dst_fonts, sizeof(dst_fonts), "%s/usr/share/zucompleluxe/fonts", work_appdir);
    const char *font_cands[4] = { NULL, NULL, NULL, NULL };
    char fc0[1280] = {0}, fc1[1280] = {0}, fc2[1280] = {0}, fc3[1280] = {0};
    if (appdir && appdir[0]) {
        snprintf(fc0, sizeof(fc0), "%s/usr/share/zucompleluxe/fonts", appdir);
        font_cands[0] = fc0;
    }
    if (self_dir && self_dir[0]) {
        snprintf(fc1, sizeof(fc1), "%s/fonts", self_dir);
        snprintf(fc2, sizeof(fc2), "%s/../share/zucompleluxe/fonts", self_dir);
        snprintf(fc3, sizeof(fc3), "%s/../../../res/fonts", self_dir);
        font_cands[1] = fc1;
        font_cands[2] = fc2;
        font_cands[3] = fc3;
    }
    for (int i = 0; i < 4; ++i) {
        if (font_cands[i] && is_dir_path(font_cands[i])) {
            if (copy_dir_contents(font_cands[i], dst_fonts, 0644) > 0) break;
        }
    }

    /* 4. Embed precompiled AOT ELF64 inside AppImage (0755 inside squashfs, works even on NTFS!) */
    if (aot_so_path && aot_so_path[0] && is_reg_file(aot_so_path)) {
        char dst_aot[1024];
        snprintf(dst_aot, sizeof(dst_aot), "%s/usr/share/zucompleluxe/libzuma_aot.so", work_appdir);
        copy_file_mode(aot_so_path, dst_aot, 0755);
    }

    /* 5. Embed fallback game_dir.cfg in case user moves Zuma.AppImage to Desktop */
    {
        char cfg_p[1024];
        snprintf(cfg_p, sizeof(cfg_p), "%s/usr/share/zucompleluxe/game_dir.cfg", work_appdir);
        FILE *cf = fopen(cfg_p, "w");
        if (cf) {
            fprintf(cf, "game_dir=%s\n", game_dir);
            fclose(cf);
        }
    }

    /* 6. Icon (.DirIcon & zuma.png) */
    {
        char dst_png[1024], dst_dirico[1024];
        snprintf(dst_png, sizeof(dst_png), "%s/zuma.png", work_appdir);
        snprintf(dst_dirico, sizeof(dst_dirico), "%s/.DirIcon", work_appdir);
        const char *ico_src = NULL;
        char app_ico_fb[1280] = {0};
        if (icon_png_path && icon_png_path[0] && is_reg_file(icon_png_path)) {
            ico_src = icon_png_path;
        } else if (appdir && appdir[0]) {
            snprintf(app_ico_fb, sizeof(app_ico_fb), "%s/zucompleluxe.png", appdir);
            if (is_reg_file(app_ico_fb)) ico_src = app_ico_fb;
        }
        if (ico_src) {
            copy_file_mode(ico_src, dst_png, 0644);
            copy_file_mode(ico_src, dst_dirico, 0644);
        }
    }

    /* 7. zuma.desktop */
    {
        char dst_desk[1024];
        snprintf(dst_desk, sizeof(dst_desk), "%s/zuma.desktop", work_appdir);
        FILE *df = fopen(dst_desk, "w");
        if (df) {
            fprintf(df,
                    "[Desktop Entry]\n"
                    "Type=Application\n"
                    "Name=%s\n"
                    "Comment=Zuma Deluxe powered by ZuCompleluxe Native Linux x86_64\n"
                    "Exec=AppRun\n"
                    "Icon=zuma\n"
                    "Terminal=false\n"
                    "Categories=Game;ArcadeGame;\n"
                    "StartupNotify=true\n",
                    disp_name);
            fclose(df);
        }
    }

    /* 8. Standalone AppRun */
    {
        char dst_apprun[1024];
        snprintf(dst_apprun, sizeof(dst_apprun), "%s/AppRun", work_appdir);
        FILE *af = fopen(dst_apprun, "w");
        if (!af) {
            rm_rf_dir(work_appdir);
            return -6;
        }
        const char *env_bin = "/usr/bin/env";
        const char *sh_bin  = "bash";
        const char *ld_key  = "LD_LIBRARY_PATH";
        const char *run_bin = "usr/bin/zucompleluxe-runner";
        const char *cfg_rel = "usr/share/zucompleluxe/game_dir.cfg";
        const char *aot_rel = "usr/share/zucompleluxe/libzuma_aot.so";
        fprintf(af, "#!%s %s\nset -euo pipefail\n", env_bin, sh_bin);
        fprintf(af, "HERE=\"$(cd \"$(dirname \"${BASH_SOURCE[0]}\")\" && pwd)\"\n");
        fprintf(af, "export ZC_APPDIR=\"$HERE\"\n");
        fprintf(af, "export %s=\"$HERE/usr/lib${%s:+:$%s}\"\n\n", ld_key, ld_key, ld_key);
        fprintf(af, "find_zuma_exe() {\n"
                    "    local d=\"$1\"\n"
                    "    [ -d \"$d\" ] || return 1\n"
                    "    [ -f \"$d/Zuma.exe\" ] || [ -f \"$d/zuma.exe\" ] || [ -f \"$d/ZUMA.EXE\" ]\n"
                    "}\n\n");
        fprintf(af, "if [ $# -ge 1 ] && [ \"${1#-}\" = \"$1\" ] && [ -d \"$1\" ]; then\n"
                    "    exec \"$HERE/%s\" \"$@\"\n"
                    "fi\n\n", run_bin);
        fprintf(af, "TARGET_DIR=\"\"\n"
                    "if [ -n \"${APPIMAGE:-}\" ]; then\n"
                    "    APP_PARENT=\"$(cd \"$(dirname \"$APPIMAGE\")\" && pwd)\"\n"
                    "    if find_zuma_exe \"$APP_PARENT\"; then\n"
                    "        TARGET_DIR=\"$APP_PARENT\"\n"
                    "    fi\n"
                    "fi\n"
                    "if [ -z \"$TARGET_DIR\" ] && find_zuma_exe \"$PWD\"; then\n"
                    "    TARGET_DIR=\"$PWD\"\n"
                    "fi\n");
        fprintf(af, "if [ -z \"$TARGET_DIR\" ] && [ -f \"$HERE/%s\" ]; then\n"
                    "    CFG_DIR=\"$(sed -n 's/^game_dir=//p' \"$HERE/%s\" | head -n1)\"\n"
                    "    if [ -n \"$CFG_DIR\" ] && find_zuma_exe \"$CFG_DIR\"; then\n"
                    "        TARGET_DIR=\"$CFG_DIR\"\n"
                    "    fi\n"
                    "fi\n\n", cfg_rel, cfg_rel);
        fprintf(af, "if [ -z \"$TARGET_DIR\" ]; then\n"
                    "    echo \"[ERROR] Cannot locate Zuma.exe next to Zuma.AppImage or in configured folder.\" >&2\n"
                    "    exit 1\n"
                    "fi\n\n");
        fprintf(af, "EXTRA_ARGS=()\n"
                    "if [ -f \"$HERE/%s\" ]; then\n"
                    "    EXTRA_ARGS+=(--aot-dir \"$HERE/usr/share/zucompleluxe\")\n"
                    "fi\n\n", aot_rel);
        fprintf(af, "exec \"$HERE/%s\" \"$TARGET_DIR\" \"${EXTRA_ARGS[@]}\" \"$@\"\n", run_bin);
        fclose(af);
        chmod(dst_apprun, 0755);
    }

    /* 9. Build squashfs & concatenate runtime-x86_64 -> standalone Zuma.AppImage */
    if (run_mksquashfs(mksquash_bin, work_appdir, work_squash) != 0) {
        emit_log(logger, "[ERROR] mksquashfs failed while building Zuma.AppImage.");
        rm_rf_dir(work_appdir);
        unlink(work_squash);
        return -7;
    }
    if (concat_two_files(runtime_bin, work_squash, work_appimage, 0755) != 0) {
        emit_log(logger, "[ERROR] Failed assembling standalone Zuma.AppImage binary.");
        rm_rf_dir(work_appdir);
        unlink(work_squash);
        unlink(work_appimage);
        return -8;
    }

    /* 10. Clean up any previously renamed .AppImage tracked in .zc_linux_appimage */
    char prev_fname[512] = {0}, prev_mirror[1280] = {0};
    read_tracked_appimage(game_dir, prev_fname, sizeof(prev_fname), prev_mirror, sizeof(prev_mirror));
    if (prev_fname[0] && strcmp(prev_fname, new_fname) != 0) {
        char old_p[1280];
        snprintf(old_p, sizeof(old_p), "%s/%s", game_dir, prev_fname);
        if (unlink(old_p) == 0) {
            emit_log(logger, "[APPIMAGE] Removed previous %s", prev_fname);
        }
    }

    /* 11. Install to <game_dir>/<clean_stem>.AppImage */
    char final_path[1280];
    snprintf(final_path, sizeof(final_path), "%s/%s", game_dir, new_fname);
    if (copy_file_mode(work_appimage, final_path, 0755) != 0) {
        emit_log(logger, "[ERROR] Failed writing %s into target game folder.", new_fname);
        rm_rf_dir(work_appdir);
        unlink(work_squash);
        unlink(work_appimage);
        return -9;
    }

    struct stat fst;
    long long size_mb = (stat(final_path, &fst) == 0) ? (long long)((fst.st_size + 524288LL) / 1048576LL) : 0;
    emit_log(logger, "[APPIMAGE] Built standalone native %s (~%lld MB).", final_path, size_mb);

    char exec_path[1280];
    snprintf(exec_path, sizeof(exec_path), "%s", final_path);
    char new_mirror[1280] = {0};
    if (access(final_path, X_OK) != 0) {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            char apps_dir[1200];
            snprintf(apps_dir, sizeof(apps_dir), "%s/.local/share/ZuCompleluxe/apps", home);
            mkdir_recursive(apps_dir);
            snprintf(new_mirror, sizeof(new_mirror), "%s/%s", apps_dir, new_fname);
            if (copy_file_mode(work_appimage, new_mirror, 0755) == 0) {
                snprintf(exec_path, sizeof(exec_path), "%s", new_mirror);
                emit_log(logger, "[APPIMAGE] Game folder stripped +x (NTFS/FAT); mirrored executable -> %s",
                         exec_path);
            }
        }
    }
    if (prev_mirror[0] && strcmp(prev_mirror, new_mirror) != 0) {
        unlink(prev_mirror);
    }

    /* Persist tracking file .zc_linux_appimage */
    {
        char trk_p[1280];
        snprintf(trk_p, sizeof(trk_p), "%s/.zc_linux_appimage", game_dir);
        FILE *tfp = fopen(trk_p, "w");
        if (tfp) {
            fprintf(tfp, "%s\n%s\n", new_fname, new_mirror);
            fclose(tfp);
        }
    }

    if (out_appimage_path && out_appimage_sz > 0) {
        snprintf(out_appimage_path, out_appimage_sz, "%s", final_path);
    }
    if (out_exec_path && out_exec_sz > 0) {
        snprintf(out_exec_path, out_exec_sz, "%s", exec_path);
    }

    rm_rf_dir(work_appdir);
    unlink(work_squash);
    unlink(work_appimage);
    return 0;
}

int zc_linux_resolve_game_appimage(const char *game_dir, const char *app_name,
                                   char *out_exec_path, size_t out_exec_sz) {
    if (!game_dir || !game_dir[0] || !out_exec_path || out_exec_sz == 0) return 0;
    out_exec_path[0] = '\0';

    char stem[192];
    zc_linux_sanitize_appimage_stem(app_name, stem, sizeof(stem));
    char cand[1280];
    snprintf(cand, sizeof(cand), "%s/%s.AppImage", game_dir, stem);
    if (is_reg_file(cand) && access(cand, X_OK) == 0) {
        snprintf(out_exec_path, out_exec_sz, "%s", cand);
        return 1;
    }

    char trk_name[512] = {0}, trk_mirror[1280] = {0};
    read_tracked_appimage(game_dir, trk_name, sizeof(trk_name), trk_mirror, sizeof(trk_mirror));
    if (trk_name[0]) {
        snprintf(cand, sizeof(cand), "%s/%s", game_dir, trk_name);
        if (is_reg_file(cand) && access(cand, X_OK) == 0) {
            snprintf(out_exec_path, out_exec_sz, "%s", cand);
            return 1;
        }
    }
    if (trk_mirror[0] && is_reg_file(trk_mirror) && access(trk_mirror, X_OK) == 0) {
        snprintf(out_exec_path, out_exec_sz, "%s", trk_mirror);
        return 1;
    }

    const char *home = getenv("HOME");
    if (home && home[0]) {
        snprintf(cand, sizeof(cand), "%s/.local/share/ZuCompleluxe/apps/%s.AppImage", home, stem);
        if (is_reg_file(cand) && access(cand, X_OK) == 0) {
            snprintf(out_exec_path, out_exec_sz, "%s", cand);
            return 1;
        }
        char slug[128];
        slugify_name(stem, slug, sizeof(slug));
        snprintf(cand, sizeof(cand), "%s/.local/share/ZuCompleluxe/apps/Zuma-%s.AppImage", home, slug);
        if (is_reg_file(cand) && access(cand, X_OK) == 0) {
            snprintf(out_exec_path, out_exec_sz, "%s", cand);
            return 1;
        }
    }
    return 0;
}

void zc_linux_cleanup_game_appimage_mirrors(const char *game_dir, const char *app_name) {
    char stem[192];
    zc_linux_sanitize_appimage_stem(app_name, stem, sizeof(stem));

    if (game_dir && game_dir[0]) {
        char trk_name[512] = {0}, trk_mirror[1280] = {0};
        read_tracked_appimage(game_dir, trk_name, sizeof(trk_name), trk_mirror, sizeof(trk_mirror));
        if (trk_name[0]) {
            char p[1280];
            snprintf(p, sizeof(p), "%s/%s", game_dir, trk_name);
            unlink(p);
        }
        if (trk_mirror[0]) unlink(trk_mirror);

        char p[1280];
        snprintf(p, sizeof(p), "%s/%s.AppImage", game_dir, stem);
        unlink(p);
        snprintf(p, sizeof(p), "%s/Zuma Deluxe.AppImage", game_dir);
        unlink(p);
        snprintf(p, sizeof(p), "%s/Zuma.AppImage", game_dir);
        unlink(p);
        snprintf(p, sizeof(p), "%s/.zc_linux_appimage", game_dir);
        unlink(p);
    }

    const char *home = getenv("HOME");
    if (!home || !home[0]) return;
    char mirror_p[1280];
    snprintf(mirror_p, sizeof(mirror_p), "%s/.local/share/ZuCompleluxe/apps/%s.AppImage", home, stem);
    unlink(mirror_p);
    char slug[128];
    slugify_name(stem, slug, sizeof(slug));
    snprintf(mirror_p, sizeof(mirror_p), "%s/.local/share/ZuCompleluxe/apps/Zuma-%s.AppImage", home, slug);
    unlink(mirror_p);
}
