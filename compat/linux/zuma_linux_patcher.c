#include "../android/patcher/jni/zc_comp_metas.h"
#include "../common/zc_android_pe_patcher.h"
#include "../common/zc_edition_caps.h"
#include "../common/zc_ico_extract.h"
#include "../common/zc_platform.h"
#include "../native_runtime/zc_aot_compiler.h"
#if defined(__APPLE__)
#include "../native_runtime/zc_elf_emit.h"
#include "../macos/zc_macos_app_builder.h"
#include <libproc.h>
#else
#include "zc_zuma_appimage_builder.h"
#endif

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static void console_logger(const char *msg) {
    if (msg && msg[0]) {
        printf("%s\n", msg);
        fflush(stdout);
    }
}

static int file_exists_reg(const char *path) {
    struct stat st;
    return (path && path[0] && stat(path, &st) == 0 && S_ISREG(st.st_mode));
}

static int dir_exists_p(const char *path) {
    struct stat st;
    return (path && path[0] && stat(path, &st) == 0 && S_ISDIR(st.st_mode));
}

static void mkdir_p(const char *path) {
    if (!path || !path[0]) return;
    char tmp[1152];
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

static int copy_file_bin(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) return -1;
    FILE *out = fopen(dst, "wb");
    if (!out) {
        fclose(in);
        return -2;
    }
    uint8_t buf[16384];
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
    return err;
}

static void get_self_dir(char *out, size_t out_sz) {
    char linkbuf[1024];
    if (zc_get_self_exe_path(linkbuf, sizeof(linkbuf))) {
        char *sl = strrchr(linkbuf, '/');
        if (sl) {
            *sl = '\0';
            snprintf(out, out_sz, "%s", linkbuf);
            return;
        }
    }
    snprintf(out, out_sz, ".");
}

static void resolve_abs_dir(const char *in, char *out, size_t out_sz) {
    if (!realpath(in, out)) {
        snprintf(out, out_sz, "%s", in);
    }
    size_t len = strlen(out);
    while (len > 1 && out[len - 1] == '/') {
        out[--len] = '\0';
    }
}

static bool is_pid_alive_non_zombie(pid_t pid) {
    if (pid <= 1) return false;
    if (kill(pid, 0) != 0 && errno != EPERM) return false;
#if defined(__APPLE__)
    return true;
#else
    char stat_path[64], buf[512];
    snprintf(stat_path, sizeof(stat_path), "/proc/%d/stat", (int)pid);
    int fd = open(stat_path, O_RDONLY);
    if (fd < 0) return false;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return false;
    buf[n] = '\0';
    char *rp = strrchr(buf, ')');
    if (!rp || rp[1] != ' ' || rp[2] == '\0') return true;
    return (rp[2] != 'Z' && rp[2] != 'X');
#endif
}

static bool is_zuma_runner_pid(pid_t pid) {
#if defined(__APPLE__)
    char ppath[PROC_PIDPATHINFO_MAXSIZE] = {0};
    if (proc_pidpath(pid, ppath, sizeof(ppath)) > 0) {
        const char *sl = strrchr(ppath, '/');
        const char *base = sl ? (sl + 1) : ppath;
        if (strncmp(base, "zucompleluxe-runner", 19) == 0) return true;
    }
    return false;
#else
    char pbuf[64], comm[128] = {0};
    snprintf(pbuf, sizeof(pbuf), "/proc/%d/comm", (int)pid);
    int fd = open(pbuf, O_RDONLY);
    if (fd >= 0) {
        ssize_t n = read(fd, comm, sizeof(comm) - 1);
        close(fd);
        if (n > 0) {
            comm[n] = '\0';
            char *nl = strpbrk(comm, "\r\n");
            if (nl) *nl = '\0';
            if (strcmp(comm, "zucompleluxe-runner") == 0 ||
                strcmp(comm, "zucompleluxe-ru") == 0) {
                return true;
            }
        }
    }
    snprintf(pbuf, sizeof(pbuf), "/proc/%d/exe", (int)pid);
    char exe_link[PATH_MAX];
    ssize_t el = readlink(pbuf, exe_link, sizeof(exe_link) - 1);
    if (el > 0) {
        exe_link[el] = '\0';
        const char *sl = strrchr(exe_link, '/');
        const char *base = sl ? (sl + 1) : exe_link;
        if (strncmp(base, "zucompleluxe-runner", 19) == 0) return true;
    }
    return false;
#endif
}

static bool runner_pid_matches_dir(pid_t pid, const char *real_dir) {
#if defined(__APPLE__)
    (void)pid; (void)real_dir;
    return false;
#else
    char pbuf[96];

    snprintf(pbuf, sizeof(pbuf), "/proc/%d/cmdline", (int)pid);
    int fd = open(pbuf, O_RDONLY);
    if (fd >= 0) {
        char buf[4096];
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n > 0) {
            buf[n] = '\0';
            ssize_t off = 0;
            while (off < n) {
                const char *arg = buf + off;
                size_t alen = strlen(arg);
                if (arg[0] == '/') {
                    char rarg[PATH_MAX];
                    resolve_abs_dir(arg, rarg, sizeof(rarg));
                    if (strcmp(rarg, real_dir) == 0) return true;
                }
                off += (ssize_t)alen + 1;
            }
        }
    }

    snprintf(pbuf, sizeof(pbuf), "/proc/%d/environ", (int)pid);
    fd = open(pbuf, O_RDONLY);
    if (fd >= 0) {
        char buf[8192];
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n > 0) {
            buf[n] = '\0';
            ssize_t off = 0;
            while (off < n) {
                const char *kv = buf + off;
                size_t klen = strlen(kv);
                if (strncmp(kv, "APPIMAGE=", 9) == 0) {
                    char copy[PATH_MAX];
                    snprintf(copy, sizeof(copy), "%s", kv + 9);
                    char *sl = strrchr(copy, '/');
                    if (sl) {
                        if (sl == copy) copy[1] = '\0';
                        else *sl = '\0';
                        char rdir[PATH_MAX];
                        resolve_abs_dir(copy, rdir, sizeof(rdir));
                        if (strcmp(rdir, real_dir) == 0) return true;
                    }
                } else if (strncmp(kv, "ZC_GAME_DIR=", 12) == 0) {
                    char rdir[PATH_MAX];
                    resolve_abs_dir(kv + 12, rdir, sizeof(rdir));
                    if (strcmp(rdir, real_dir) == 0) return true;
                }
                off += (ssize_t)klen + 1;
            }
        }
    }

    snprintf(pbuf, sizeof(pbuf), "/proc/%d/cwd", (int)pid);
    char cwd_link[PATH_MAX];
    ssize_t clen = readlink(pbuf, cwd_link, sizeof(cwd_link) - 1);
    if (clen > 0) {
        cwd_link[clen] = '\0';
        char rcwd[PATH_MAX];
        resolve_abs_dir(cwd_link, rcwd, sizeof(rcwd));
        if (strcmp(rcwd, real_dir) == 0) return true;
    }

    size_t dlen = strlen(real_dir);
    snprintf(pbuf, sizeof(pbuf), "/proc/%d/maps", (int)pid);
    FILE *mfp = fopen(pbuf, "r");
    if (mfp) {
        char line[1024];
        while (fgets(line, sizeof(line), mfp)) {
            char *sl = strchr(line, '/');
            if (sl) {
                size_t ll = strlen(sl);
                while (ll > 0 && (sl[ll - 1] == '\n' || sl[ll - 1] == '\r')) sl[--ll] = '\0';
                if (strncmp(sl, real_dir, dlen) == 0 && (sl[dlen] == '/' || sl[dlen] == '\0')) {
                    fclose(mfp);
                    return true;
                }
            }
        }
        fclose(mfp);
    }
    return false;
#endif
}

static int kill_running_zuma_for_dir(const char *game_dir) {
#if defined(__APPLE__)
    (void)game_dir;
    return 0;
#else
    char real_dir[PATH_MAX];
    resolve_abs_dir(game_dir, real_dir, sizeof(real_dir));
    DIR *proc = opendir("/proc");
    if (!proc) return 1;

    pid_t pids[16];
    int cnt = 0;
    pid_t self = getpid();
    struct dirent *de;
    while ((de = readdir(proc)) != NULL && cnt < 16) {
        if (!isdigit((unsigned char)de->d_name[0])) continue;
        bool all_digits = true;
        for (const char *q = de->d_name; *q; ++q) {
            if (!isdigit((unsigned char)*q)) { all_digits = false; break; }
        }
        if (!all_digits) continue;
        pid_t pid = (pid_t)atoi(de->d_name);
        if (pid <= 1 || pid == self) continue;
        if (!is_pid_alive_non_zombie(pid)) continue;
        if (!is_zuma_runner_pid(pid)) continue;
        if (runner_pid_matches_dir(pid, real_dir)) {
            pids[cnt++] = pid;
        }
    }
    closedir(proc);

    if (cnt == 0) return 0;

    for (int i = 0; i < cnt; ++i) {
        printf("[ROOT] Stopping active Zuma process (PID %d)...\n", (int)pids[i]);
        fflush(stdout);
        kill(pids[i], SIGTERM);
    }

    bool any_alive = false;
    for (int step = 0; step < 80; ++step) {
        any_alive = false;
        for (int i = 0; i < cnt; ++i) {
            if (is_pid_alive_non_zombie(pids[i])) {
                any_alive = true;
                break;
            }
        }
        if (!any_alive) break;
        usleep(25000);
    }

    if (any_alive) {
        for (int i = 0; i < cnt; ++i) {
            if (is_pid_alive_non_zombie(pids[i])) kill(pids[i], SIGKILL);
        }
        for (int step = 0; step < 20; ++step) {
            any_alive = false;
            for (int i = 0; i < cnt; ++i) {
                if (is_pid_alive_non_zombie(pids[i])) {
                    any_alive = true;
                    break;
                }
            }
            if (!any_alive) break;
            usleep(25000);
        }
    }
    return any_alive ? 1 : 0;
#endif
}

static void sync_target_zucomplexconf(const char *game_dir, const bool comp[ZC_ANDROID_COMP_COUNT]) {
    static const struct {
        int         comp_idx;
        const char *dll_name;
    } k_sidecar_map[] = {
        {   1, "zumaextracolor.dll"  },
        {   2, "zumaextracurve.dll"  },
        {   3, "zumapriority.dll"    },
        {   4, "zumacustommap.dll"   },
        {   5, "zumacplxcredit.dll"  },
        {   6, "zumatestingkit.dll"  },
        {   7, "zumadisplay.dll"     },
        {   8, "zumareshandler.dll"  },
        {   9, "zumapathattr.dll"    },
        {  10, "zumawebploader.dll"  },
        {  11, "zumawebpplayer.dll"  },
        { 130, "zumaoverlay.dll"     },
        { 131, "zumablends.dll"      },
        { 133, "zumatransition.dll"  },
        { 135, "zumaextraoption.dll" },
        { 136, "zumacolorblind.dll"  },
        { 140, "zumaerrorreport.dll" },
        { 141, "zumaextraskin.dll"   },
        { 142, "zumacustompath.dll"  },
        { 143, "zumacolorramp.dll"   },
        { 144, "zumaachievement.dll" },
        { 145, "zumaextraadv.dll"    },
        { 146, "zumapopup.dll"       }
    };
    if (!game_dir || !game_dir[0] || !comp) return;
    char prop_dir[1152], inf_path[1200], legacy_inf[1200];
    snprintf(prop_dir, sizeof(prop_dir), "%s/properties", game_dir);
    mkdir_p(prop_dir);
    snprintf(inf_path, sizeof(inf_path), "%s/zucomplexconf.ini", prop_dir);
    snprintf(legacy_inf, sizeof(legacy_inf), "%s/zucomplexconf.inf", prop_dir);
    if (!file_exists_reg(inf_path) && file_exists_reg(legacy_inf)) {
        (void)rename(legacy_inf, inf_path);
    }

    const int MAX_PRESERVE = 4096;
    char (*kept)[1024] = calloc((size_t)MAX_PRESERVE, 1024);
    int kept_cnt = 0;
    if (kept) {
        FILE *rf = fopen(inf_path, "rb");
        if (rf) {
            char raw[1024];
            bool skip_sec = false;
            while (fgets(raw, sizeof(raw), rf)) {
                size_t l = strlen(raw);
                while (l > 0 && (raw[l - 1] == '\n' || raw[l - 1] == '\r')) raw[--l] = '\0';
                char *tr = raw;
                while (*tr == ' ' || *tr == '\t') tr++;
                if (tr[0] == '[') {
                    char *rb = strchr(tr, ']');
                    if (rb) {
                        char sec[64] = {0};
                        size_t sl = (size_t)(rb - (tr + 1));
                        if (sl >= sizeof(sec)) sl = sizeof(sec) - 1;
                        memcpy(sec, tr + 1, sl);
                        sec[sl] = '\0';
                        skip_sec = (strcasecmp(sec, "Sidecars") == 0);
                    }
                }
                if (!skip_sec && kept_cnt < MAX_PRESERVE) {
                    snprintf(kept[kept_cnt++], 1024, "%s", raw);
                }
            }
            fclose(rf);
        }
    }

    FILE *wf = fopen(inf_path, "wb");
    if (!wf) {
        free(kept);
        return;
    }
    while (kept_cnt > 0 && kept[kept_cnt - 1][0] == '\0') kept_cnt--;
    for (int i = 0; i < kept_cnt; ++i) {
        fprintf(wf, "%s\n", kept[i]);
    }
    if (kept_cnt > 0) fprintf(wf, "\n");
    free(kept);

    fprintf(wf, "[Sidecars]\n");
    for (size_t i = 0; i < sizeof(k_sidecar_map) / sizeof(k_sidecar_map[0]); ++i) {
        int idx = k_sidecar_map[i].comp_idx;
        if (idx >= 0 && idx < ZC_ANDROID_COMP_COUNT) {
            fprintf(wf, "%s=%d\n", k_sidecar_map[i].dll_name, comp[idx] ? 1 : 0);
        }
    }
    fclose(wf);
}

static int find_ci_file(const char *dir, const char *wanted, char *out_path, size_t out_sz) {
    char direct[1152];
    snprintf(direct, sizeof(direct), "%s/%s", dir, wanted);
    if (file_exists_reg(direct)) {
        snprintf(out_path, out_sz, "%s", direct);
        return 1;
    }
    DIR *dp = opendir(dir);
    if (!dp) return 0;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (strcasecmp(de->d_name, wanted) == 0) {
            snprintf(direct, sizeof(direct), "%s/%s", dir, de->d_name);
            if (file_exists_reg(direct)) {
                snprintf(out_path, out_sz, "%s", direct);
                closedir(dp);
                return 1;
            }
        }
    }
    closedir(dp);
    return 0;
}

static void make_slug(const char *name, char *out, size_t out_sz) {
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
    if (j == 0) {
        snprintf(out, out_sz, "zuma-deluxe");
    } else {
        out[j] = '\0';
    }
}

static const char *find_default_assets_dir(const char *self_dir, char *buf, size_t buf_sz) {
    const char *appdir = getenv("ZC_APPDIR");
    if (!appdir || !appdir[0]) appdir = getenv("APPDIR");
    if (appdir && appdir[0]) {
        snprintf(buf, buf_sz, "%s/usr/share/zucompleluxe/assets", appdir);
        char mod_probe[1200];
        snprintf(mod_probe, sizeof(mod_probe), "%s/modules", buf);
        if (dir_exists_p(mod_probe)) {
            return buf;
        }
    }

    const char *rel_candidates[] = {
        "%s/../Resources/assets",
        "%s/../share/zucompleluxe/assets",
        "%s/assets",
        "%s/../assets",
        "%s/../../assets",
        "assets"
    };
    for (size_t i = 0; i < sizeof(rel_candidates) / sizeof(rel_candidates[0]); ++i) {
        if (strcmp(rel_candidates[i], "assets") == 0) {
            snprintf(buf, buf_sz, "%s", rel_candidates[i]);
        } else {
            snprintf(buf, buf_sz, rel_candidates[i], self_dir);
        }
        char mod_probe[1200];
        snprintf(mod_probe, sizeof(mod_probe), "%s/modules", buf);
        if (dir_exists_p(mod_probe)) {
            return buf;
        }
    }
    buf[0] = '\0';
    return NULL;
}

static void print_usage(const char *prog) {
    printf("ZuCompleluxe Native " ZC_PLATFORM_NAME " Patcher (%s)\n\n", ZC_EDITION_NAME);
    printf("Usage:\n");
    printf("  %s info <game_dir>\n", prog);
    printf("  %s patch <game_dir> [options]\n", prog);
    printf("  %s aot <game_dir> [--exe <path>] [--out <path>]\n", prog);
    printf("  %s restore <game_dir> [--name \"<App Name>\"] [--kill-first]\n", prog);
    printf("  %s kill-game <game_dir>\n", prog);
    printf("  %s replace-self <src_tmp> <dst_exe>\n\n", prog);
    printf("Patch Options:\n");
    printf("  --full-game              Enable HD Full-Game asset deployment (Full edition only)\n");
    printf("  --patch-only             Patch Zuma.exe + sidecars only (no Full-Game levels/bundles)\n");
    printf("  --res <WxH>              Target resolution (min 480x320, default: 1200x675)\n");
    printf("  --official-spheres       Enable official Deluxe sphere textures\n");
    printf("  --comp-mask <0xHEX>      Bitmask (bits 0..63) overriding first 64 component toggles\n");
    printf("  --comp-mask-bits <BITS>  0/1 string overriding all %d component toggles\n", ZC_ANDROID_COMP_COUNT);
    printf("  --assets-dir <dir>       Path to staged assets/ (modules/, patch-only/, full-game/)\n");
    printf("  --runner <path>          Explicit path to zucompleluxe-runner\n");
#if defined(__APPLE__)
    printf("  --name \"<App Name>\"      Display name for .app bundle launcher (default: Zuma Deluxe)\n");
#else
    printf("  --name \"<App Name>\"      Display name for .AppImage / .desktop launcher (default: Zuma Deluxe)\n");
    printf("  --install-desktop        Install XDG .desktop entry & hicolor icon in ~/.local/share\n");
#endif
    printf("  --kill-first             Terminate active Zuma runner for <game_dir> before operation\n");
#if defined(__APPLE__)
    printf("  --skip-aot               Skip compiling .zcaot bundle during patch\n");
#else
    printf("  --skip-aot               Skip compiling libzuma_aot.so during patch\n");
#endif
}

static int cmd_info(const char *dir_arg) {
    char game_dir[1024];
    resolve_abs_dir(dir_arg, game_dir, sizeof(game_dir));
    zc_android_dir_status_t st;
    if (!zc_android_inspect_zuma_dir(game_dir, &st) || !st.valid) {
        fprintf(stderr, "[ERROR] Invalid Zuma Deluxe directory: %s\n", game_dir);
        return 1;
    }

    char aot_path[1152];
    aot_path[0] = '\0';
#if defined(__APPLE__)
    char exe_path[1152];
    snprintf(exe_path, sizeof(exe_path), "%s/%s", game_dir, st.exe_name[0] ? st.exe_name : "Zuma.exe");
    uint8_t digest[32];
    if (zc_sha256_file(exe_path, digest) == 0) {
        char h16[17];
        for (int i = 0; i < 8; ++i) snprintf(h16 + i * 2, 3, "%02x", digest[i]);
        h16[16] = '\0';
        const char *home = getenv("HOME");
        if (home && home[0]) {
            snprintf(aot_path, sizeof(aot_path), "%s/Library/Caches/ZuCompleluxe/aot/zuma_%s_%s.zcaot",
                     home, ZC_ARCH_NAME, h16);
        }
    }
#else
    snprintf(aot_path, sizeof(aot_path), "%s/libzuma_aot.so", game_dir);
#endif
    struct stat ast;
    int has_aot = (aot_path[0] && stat(aot_path, &ast) == 0 && S_ISREG(ast.st_mode));

    printf("Directory    : %s\n", game_dir);
    printf("Executable   : %s\n", st.exe_name[0] ? st.exe_name : "missing");
    printf("Status       : %s\n", st.is_patched ? "PATCHED" : "Vanilla Retail");
    if (st.is_patched) {
        printf("Patched Res  : %dx%d\n", st.patched_w, st.patched_h);
        printf("Mode         : %s (%s)\n",
               st.is_full_game_assets ? "Full-Game" : "Patch-Only",
               st.is_lite_patched ? "Lite" : "Full");
    }
    printf("Backup (bak) : %s\n", st.has_backup ? "present" : "none");
    printf("Sidecars     : %d DLL(s) in modules/\n", st.module_count);
#if defined(__APPLE__)
    if (has_aot) {
        printf("AOT Bundle   : %s (%lld KB)\n", aot_path, (long long)((ast.st_size + 1023) / 1024));
    } else {
        printf("AOT Bundle   : not compiled yet (will be built on patch or first run)\n");
    }
#else
    if (has_aot) {
        printf("AOT ELF64    : %s (%lld KB)\n", aot_path, (long long)((ast.st_size + 1023) / 1024));
    } else {
        printf("AOT ELF64    : not compiled yet (will be built on patch or first run)\n");
    }
#endif
    return 0;
}

static int cmd_aot(int argc, char **argv) {
    if (argc < 3) {
        print_usage(argv[0]);
        return 1;
    }
    char game_dir[1024];
    resolve_abs_dir(argv[2], game_dir, sizeof(game_dir));

    const char *arg_exe = NULL;
    const char *arg_out = NULL;
    for (int i = 3; i < argc; ++i) {
        if (strcmp(argv[i], "--exe") == 0 && i + 1 < argc) arg_exe = argv[++i];
        else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) arg_out = argv[++i];
        else {
            fprintf(stderr, "Unknown aot option: %s\n", argv[i]);
            return 1;
        }
    }

    char exe_path[1152] = {0};
    if (arg_exe && arg_exe[0]) {
        snprintf(exe_path, sizeof(exe_path), "%s", arg_exe);
    } else if (!find_ci_file(game_dir, "Zuma.exe", exe_path, sizeof(exe_path))) {
        fprintf(stderr, "[ERROR] Zuma.exe not found in %s\n", game_dir);
        return 1;
    }

    char out_elf[1152];
    if (arg_out && arg_out[0]) {
        snprintf(out_elf, sizeof(out_elf), "%s", arg_out);
    } else {
        snprintf(out_elf, sizeof(out_elf), "%s/libzuma_aot.so", game_dir);
    }

    ZcAotCompileStats st = {0};
    char err[256] = {0};
#if defined(__APPLE__)
#if defined(__aarch64__)
    const uint32_t mac_arch = ZC_AOT_ARCH_ARM64;
    const char *mac_arch_str = "arm64-v8a";
#else
    const uint32_t mac_arch = ZC_AOT_ARCH_X86_64;
    const char *mac_arch_str = "x86_64";
#endif
    printf("[AOT] Compiling %s -> %s (%s .zcaot)...\n", exe_path, out_elf, mac_arch_str);
    if (zc_aot_compile_pe_to_bundle(exe_path, mac_arch, out_elf, &st, err, sizeof(err)) != 0) {
        fprintf(stderr, "[ERROR] AOT bundle compile failed: %s\n", err[0] ? err : "unknown error");
        return 2;
    }
    printf("[AOT] Success: %u blocks, %u insns in %u ms\n", st.block_count, st.insn_count, st.elapsed_ms);
#else
    printf("[AOT] Compiling %s -> %s (x86_64 ELF64)...\n", exe_path, out_elf);
    if (zc_aot_compile_pe_to_elf(exe_path, ZC_AOT_ARCH_X86_64, out_elf, &st, err, sizeof(err)) != 0) {
        fprintf(stderr, "[ERROR] AOT compile failed: %s\n", err[0] ? err : "unknown error");
        return 2;
    }
    printf("[AOT] Success: %u blocks, %u insns, %u KB ELF in %u ms (0 runtime JIT / 0 RWX)\n",
           st.block_count, st.insn_count, (st.elf_bytes + 1023u) / 1024u, st.elapsed_ms);
#endif
    return 0;
}

static int cmd_restore(int argc, char **argv) {
    if (argc < 3) {
        print_usage(argv[0]);
        return 1;
    }
    char game_dir[1024];
    resolve_abs_dir(argv[2], game_dir, sizeof(game_dir));

    const char *app_name = "Zuma Deluxe";
    bool kill_first = false;
    for (int i = 3; i < argc; ++i) {
        if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) {
            app_name = argv[++i];
        } else if (strcmp(argv[i], "--kill-first") == 0) {
            kill_first = true;
        } else {
            fprintf(stderr, "Unknown restore option: %s\n", argv[i]);
            return 1;
        }
    }

    if (kill_first) {
        if (kill_running_zuma_for_dir(game_dir) != 0) {
            fprintf(stderr, "[ERROR] Could not terminate active Zuma process before restore.\n");
            return 1;
        }
    }

    char err[256] = {0};
    if (!zc_android_restore_game(game_dir, console_logger, err, sizeof(err))) {
        fprintf(stderr, "[ERROR] Restore failed: %s\n", err[0] ? err : "unknown error");
        return 1;
    }

    static const char *const kLinuxArtifacts[] = {
        "Zuma.AppImage",
        "libzuma_aot.so",
        "zuma_icon.png",
        "Play_Zuma_Linux.sh"
    };
    for (size_t i = 0; i < sizeof(kLinuxArtifacts) / sizeof(kLinuxArtifacts[0]); ++i) {
        char p[1152];
        snprintf(p, sizeof(p), "%s/%s", game_dir, kLinuxArtifacts[i]);
        if (unlink(p) == 0) {
#if defined(__APPLE__)
            printf("[RESTORE] Removed legacy artifact %s\n", kLinuxArtifacts[i]);
#else
            printf("[RESTORE] Removed Linux artifact %s\n", kLinuxArtifacts[i]);
#endif
        }
    }
#if defined(__APPLE__)
    zc_macos_cleanup_game_app(game_dir, app_name);
    printf("[RESTORE] Original Zuma.exe restored cleanly.\n");
#else
    zc_linux_cleanup_game_appimage_mirrors(game_dir, app_name);
    printf("[RESTORE] Original Zuma.exe restored cleanly.\n");
#endif
    return 0;
}

static int cmd_kill_game(const char *dir_arg) {
    char game_dir[1024];
    resolve_abs_dir(dir_arg, game_dir, sizeof(game_dir));
    if (kill_running_zuma_for_dir(game_dir) == 0) {
        printf("[SUCCESS] Zuma Deluxe process terminated.\n");
        return 0;
    }
    fprintf(stderr, "[ERROR] Failed to terminate active Zuma.exe process.\n");
    return 1;
}

static int cmd_replace_self(const char *src_tmp, const char *dst_exe) {
    if (!src_tmp || !src_tmp[0] || !dst_exe || !dst_exe[0]) {
        fprintf(stderr, "[ERROR] Usage: replace-self <src_tmp> <dst_exe>\n");
        return 1;
    }

    struct stat src_st;
    if (lstat(src_tmp, &src_st) != 0 || !S_ISREG(src_st.st_mode)) {
        fprintf(stderr, "[ERROR] Refused non-regular or symlink update file: %s\n", src_tmp);
        return 1;
    }
    if (src_st.st_size < (off_t)(512 * 1024) || src_st.st_size > (off_t)(512LL * 1024 * 1024)) {
        fprintf(stderr, "[ERROR] Update file size out of safe bounds (%lld bytes).\n", (long long)src_st.st_size);
        return 1;
    }

    FILE *vf = fopen(src_tmp, "rb");
    if (!vf) {
        fprintf(stderr, "[ERROR] Cannot open staged update file: %s (%s)\n", src_tmp, strerror(errno));
        return 1;
    }
    uint8_t hdr[64] = {0};
    size_t nr = fread(hdr, 1, sizeof(hdr), vf);
    fclose(vf);
    uint16_t etype = (nr >= 64) ? (uint16_t)(hdr[16] | ((uint16_t)hdr[17] << 8)) : 0;
    uint16_t emach = (nr >= 64) ? (uint16_t)(hdr[18] | ((uint16_t)hdr[19] << 8)) : 0;
    uint64_t ephoff = 0;
    if (nr >= 64) {
        for (int i = 0; i < 8; ++i) ephoff |= ((uint64_t)hdr[32 + i] << (8 * i));
    }
    uint16_t ephnum = (nr >= 64) ? (uint16_t)(hdr[56] | ((uint16_t)hdr[57] << 8)) : 0;
    if (nr < 64 || hdr[0] != 0x7F || hdr[1] != 'E' || hdr[2] != 'L' || hdr[3] != 'F' ||
        hdr[4] != 2 || hdr[5] != 1 || (etype != 2 && etype != 3) || emach != 0x3E ||
        ephoff < 64 || ephoff >= (uint64_t)src_st.st_size || ephnum == 0 || ephnum > 64) {
        fprintf(stderr, "[ERROR] Integrity check failed: %s is not a valid ELF64 x86_64 binary.\n", src_tmp);
        return 1;
    }
    size_t dlen = strlen(dst_exe);
    if (dlen >= 9 && strcasecmp(dst_exe + dlen - 9, ".AppImage") == 0) {
        if (hdr[8] != 'A' || hdr[9] != 'I' || hdr[10] != 0x02) {
            fprintf(stderr, "[ERROR] Integrity check failed: missing AppImage Type-2 magic (AI\\x02).\n");
            return 1;
        }
    }

    struct stat dst_st;
    bool have_dst_st = (stat(dst_exe, &dst_st) == 0);

    char tmp_new[1300], tmp_old[1300];
    snprintf(tmp_new, sizeof(tmp_new), "%s.new", dst_exe);
    snprintf(tmp_old, sizeof(tmp_old), "%s.old", dst_exe);
    unlink(tmp_new);
    unlink(tmp_old);

    if (copy_file_bin(src_tmp, tmp_new) != 0) {
        unlink(tmp_new);
        fprintf(stderr, "[ERROR] Failed copying update into %s (%s)\n", tmp_new, strerror(errno));
        return 2;
    }
    chmod(tmp_new, 0755);
    if (have_dst_st) {
        (void)chown(tmp_new, dst_st.st_uid, dst_st.st_gid);
    }

    if (have_dst_st && rename(dst_exe, tmp_old) != 0) {
        unlink(tmp_new);
        fprintf(stderr, "[ERROR] Atomic swap failed backing up %s (%s)\n", dst_exe, strerror(errno));
        return 3;
    }
    if (rename(tmp_new, dst_exe) != 0) {
        if (have_dst_st) rename(tmp_old, dst_exe);
        unlink(tmp_new);
        fprintf(stderr, "[ERROR] Atomic replacement failed for %s (%s)\n", dst_exe, strerror(errno));
        return 4;
    }

    unlink(src_tmp);
    if (have_dst_st) unlink(tmp_old);
    printf("[UPDATE] Replaced %s atomically.\n", dst_exe);
    return 0;
}

static int cmd_patch(int argc, char **argv) {
    if (argc < 3) {
        print_usage(argv[0]);
        return 1;
    }

    char game_dir[1024];
    resolve_abs_dir(argv[2], game_dir, sizeof(game_dir));

    bool is_lite = (ZUCOMPLELUXE_EDITION_LITE != 0);
    bool full_game_mode = !is_lite;
    bool official_spheres = false;
    bool skip_aot = false;
    bool install_desktop = false;
    bool kill_first = false;
    bool has_comp_mask = false;
    uint64_t comp_mask = 0ULL;
    const char *comp_mask_bits = NULL;
    int width = 1200;
    int height = 675;
    const char *arg_assets = NULL;
    const char *arg_runner = NULL;
    const char *app_name = "Zuma Deluxe";

    for (int i = 3; i < argc; ++i) {
        const char *a = argv[i];
        if (strcmp(a, "--full-game") == 0) {
            if (is_lite) {
                fprintf(stderr, "[WARN] Lite edition disables Full-Game deployment; forcing --patch-only\n");
                full_game_mode = false;
            } else {
                full_game_mode = true;
            }
        } else if (strcmp(a, "--patch-only") == 0) {
            full_game_mode = false;
        } else if (strcmp(a, "--res") == 0 && i + 1 < argc) {
            int rw = 0, rh = 0;
            if (sscanf(argv[++i], "%dx%d", &rw, &rh) != 2 || rw < 480 || rh < 320) {
                fprintf(stderr, "[ERROR] Invalid --res WxH (min 480x320): %s\n", argv[i]);
                return 1;
            }
            width = rw;
            height = rh;
        } else if (strcmp(a, "--official-spheres") == 0) {
            official_spheres = true;
        } else if (strcmp(a, "--skip-aot") == 0) {
            skip_aot = true;
        } else if (strcmp(a, "--install-desktop") == 0) {
            install_desktop = true;
        } else if (strcmp(a, "--kill-first") == 0) {
            kill_first = true;
        } else if (strcmp(a, "--comp-mask") == 0 && i + 1 < argc) {
            comp_mask = strtoull(argv[++i], NULL, 0);
            has_comp_mask = true;
        } else if (strcmp(a, "--comp-mask-bits") == 0 && i + 1 < argc) {
            comp_mask_bits = argv[++i];
        } else if (strcmp(a, "--assets-dir") == 0 && i + 1 < argc) {
            arg_assets = argv[++i];
        } else if (strcmp(a, "--runner") == 0 && i + 1 < argc) {
            arg_runner = argv[++i];
        } else if (strcmp(a, "--name") == 0 && i + 1 < argc) {
            app_name = argv[++i];
        } else {
            fprintf(stderr, "Unknown patch option: %s\n", a);
            print_usage(argv[0]);
            return 1;
        }
    }

    if (kill_first) {
        if (kill_running_zuma_for_dir(game_dir) != 0) {
            fprintf(stderr, "[ERROR] Could not terminate active Zuma process before patching.\n");
            return 1;
        }
    }

    char self_dir[1024];
    get_self_dir(self_dir, sizeof(self_dir));

    char detected_assets[1024] = {0};
    const char *assets_dir = arg_assets;
    if (!assets_dir || !assets_dir[0]) {
        assets_dir = find_default_assets_dir(self_dir, detected_assets, sizeof(detected_assets));
    }
    if (assets_dir) {
        printf("[ASSETS] Using staged runtime assets: %s\n", assets_dir);
    } else {
        printf("[WARN] No staged assets/ directory found; DLLs/XML assets will not be copied.\n");
    }

    bool comp_checked[ZC_ANDROID_COMP_COUNT];
    size_t bits_len = comp_mask_bits ? strlen(comp_mask_bits) : 0;
    for (int i = 0; i < ZC_ANDROID_COMP_COUNT; ++i) {
        if (is_lite && g_comp_metas[i].omitted_in_lite) {
            comp_checked[i] = false;
        } else if (comp_mask_bits && (size_t)i < bits_len) {
            comp_checked[i] = (comp_mask_bits[i] == '1');
        } else if (has_comp_mask && i < 64) {
            comp_checked[i] = ((comp_mask >> i) & 1ULL) != 0ULL;
        } else {
            comp_checked[i] = true;
        }
    }

    zc_android_patch_opts_t opts = {
        .target_dir       = game_dir,
        .assets_root_dir  = assets_dir,
        .is_lite          = is_lite,
        .full_game_mode   = full_game_mode,
        .official_spheres = official_spheres,
        .width            = width,
        .height           = height,
        .comp_checked     = comp_checked,
        .logger           = console_logger
    };

    zc_android_patch_result_t res;
    memset(&res, 0, sizeof(res));
    if (!zc_android_patch_game(&opts, &res)) {
        fprintf(stderr, "[ERROR] Patch failed: %s\n", res.message[0] ? res.message : "unknown error");
        return 2;
    }
    sync_target_zucomplexconf(game_dir, comp_checked);

#if defined(__APPLE__)
    /* 1. Ahead-of-Time Binary Translation -> .zcaot raw bundle inside ~/Library/Caches/ZuCompleluxe/aot/ */
    char aot_path[1152] = {0};
    if (!skip_aot) {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            char d0[1152], d1[1152], d2[1152];
            snprintf(d0, sizeof(d0), "%s/Library/Caches", home);
            mkdir_p(d0);
            snprintf(d1, sizeof(d1), "%s/Library/Caches/ZuCompleluxe", home);
            mkdir_p(d1);
            snprintf(d2, sizeof(d2), "%s/Library/Caches/ZuCompleluxe/aot", home);
            mkdir_p(d2);
            uint8_t sha[32];
            if (zc_sha256_file(res.exe_path, sha) == 0) {
                char hex16[17];
                for (int k = 0; k < 8; ++k) snprintf(hex16 + k * 2, 3, "%02x", sha[k]);
                hex16[16] = '\0';
#if defined(__aarch64__)
                const uint32_t mac_arch = ZC_AOT_ARCH_ARM64;
                const char *mac_arch_str = "arm64-v8a";
#else
                const uint32_t mac_arch = ZC_AOT_ARCH_X86_64;
                const char *mac_arch_str = "x86_64";
#endif
                snprintf(aot_path, sizeof(aot_path), "%s/zuma_%s_%s.zcaot", d2, mac_arch_str, hex16);
                ZcAotCompileStats st = {0};
                char err[256] = {0};
                printf("[AOT] Compiling %s -> %s (%s .zcaot)...\n", res.exe_path, aot_path, mac_arch_str);
                if (zc_aot_compile_pe_to_bundle(res.exe_path, mac_arch, aot_path, &st, err, sizeof(err)) != 0) {
                    fprintf(stderr, "[WARN] AOT bundle skipped/failed (%s); runner will fallback to interpreter.\n",
                            err[0] ? err : "unknown error");
                    aot_path[0] = '\0';
                } else {
                    printf("[AOT] Translated Zuma.exe -> .zcaot (%u blocks, %u insns in %u ms).\n",
                           st.block_count, st.insn_count, st.elapsed_ms);
                }
            }
        }
    }
#else
    /* 1. Ahead-of-Time Binary Translation -> libzuma_aot.so (x86_64 W^X ELF64) */
    char aot_path[1152] = {0};
    if (!skip_aot) {
        snprintf(aot_path, sizeof(aot_path), "%s/libzuma_aot.so", game_dir);
        ZcAotCompileStats st = {0};
        char err[256] = {0};
        printf("[AOT] Compiling %s -> %s (x86_64 ELF64)...\n", res.exe_path, aot_path);
        if (zc_aot_compile_pe_to_elf(res.exe_path, ZC_AOT_ARCH_X86_64, aot_path, &st, err, sizeof(err)) != 0) {
            fprintf(stderr, "[ERROR] AOT compile failed: %s\n", err[0] ? err : "unknown error");
            return 3;
        }
        chmod(aot_path, 0755);
        printf("[AOT] Translated Zuma.exe -> libzuma_aot.so (%u blocks, %u insns, %u KB ELF in %u ms, 0 runtime JIT / 0 RWX).\n",
               st.block_count, st.insn_count, (st.elf_bytes + 1023u) / 1024u, st.elapsed_ms);
    }
#endif

    /* 2. Extract authentic RT_ICON PNG -> <game_dir>/zuma_icon.png */
    char icon_path[1152];
    snprintf(icon_path, sizeof(icon_path), "%s/zuma_icon.png", game_dir);
    ZcExtractedPngInfo icon_info = {0};
    if (zc_pe_icon_to_png(res.exe_path, icon_path, 0, &icon_info) == 0) {
        printf("[ICON] Extracted Zuma.exe RT_ICON (%ux%u, %zu bytes) -> %s\n",
               icon_info.width, icon_info.height, icon_info.png_bytes, icon_path);
    } else {
        printf("[WARN] Could not extract RT_ICON from %s\n", res.exe_path);
    }

#if defined(__APPLE__)
    (void)arg_runner; (void)install_desktop;
    char app_out[1280] = {0};
    if (zc_macos_build_game_app(game_dir, self_dir, app_name,
                                file_exists_reg(icon_path) ? icon_path : NULL,
                                console_logger, app_out, sizeof(app_out)) != 0) {
        fprintf(stderr, "[WARN] Failed building %s.app launcher in %s\n", app_name, game_dir);
    }
#else
    /* 3. Build standalone native Zuma.AppImage inside <game_dir>/Zuma.AppImage */
    (void)arg_runner;
    char appimage_out[1280] = {0};
    char exec_path[1280] = {0};
    if (zc_linux_build_game_appimage(
            game_dir, self_dir, app_name,
            aot_path[0] ? aot_path : NULL,
            file_exists_reg(icon_path) ? icon_path : NULL,
            console_logger,
            appimage_out, sizeof(appimage_out),
            exec_path, sizeof(exec_path)) != 0) {
        fprintf(stderr, "[ERROR] Failed building standalone Zuma.AppImage in %s\n", game_dir);
        return 4;
    }
    if (appimage_out[0]) chmod(appimage_out, 0755);
    if (exec_path[0]) chmod(exec_path, 0755);

    /* Clean up legacy Play_Zuma_Linux.sh and stale zumaextravar.dll / zumaextrapath.dll if upgrading from earlier build */
    {
        char legacy_sh[1152], legacy_ev[1152], legacy_ep[1152];
        snprintf(legacy_sh, sizeof(legacy_sh), "%s/Play_Zuma_Linux.sh", game_dir);
        unlink(legacy_sh);
        snprintf(legacy_ev, sizeof(legacy_ev), "%s/modules/zumaextravar.dll", game_dir);
        unlink(legacy_ev);
        snprintf(legacy_ep, sizeof(legacy_ep), "%s/modules/zumaextrapath.dll", game_dir);
        unlink(legacy_ep);
    }

    /* 4. Optional XDG .desktop entry installation */
    if (install_desktop) {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            char slug[128];
            make_slug(app_name, slug, sizeof(slug));

            char app_dir[1152], icon_dir[1152], desktop_file[1280], installed_icon[1280];
            snprintf(app_dir, sizeof(app_dir), "%s/.local/share/applications", home);
            snprintf(icon_dir, sizeof(icon_dir), "%s/.local/share/icons/hicolor/256x256/apps", home);
            mkdir_p(app_dir);
            mkdir_p(icon_dir);

            snprintf(installed_icon, sizeof(installed_icon), "%s/zucompleluxe-%s.png", icon_dir, slug);
            if (file_exists_reg(icon_path)) {
                copy_file_bin(icon_path, installed_icon);
            }

            int fuse_ok = (access("/dev/fuse", R_OK | W_OK) == 0);
            snprintf(desktop_file, sizeof(desktop_file), "%s/zucompleluxe-%s.desktop", app_dir, slug);
            FILE *df = fopen(desktop_file, "w");
            if (df) {
                fprintf(df,
                        "[Desktop Entry]\n"
                        "Type=Application\n"
                        "Name=%s\n"
                        "Comment=Zuma Deluxe powered by ZuCompleluxe Native Linux x86_64\n"
                        "Exec=%s\"%s\"\n"
                        "Path=%s\n"
                        "Icon=%s\n"
                        "Terminal=false\n"
                        "Categories=Game;ArcadeGame;\n",
                        app_name,
                        fuse_ok ? "" : "env APPIMAGE_EXTRACT_AND_RUN=1 ",
                        exec_path[0] ? exec_path : appimage_out,
                        game_dir,
                        file_exists_reg(installed_icon) ? installed_icon : "applications-games");
                fclose(df);
                chmod(desktop_file, 0755);
                printf("[DESKTOP] Installed launcher: %s\n", desktop_file);
            }
        }
    }
#endif

    printf("[DONE] %s (%dx%d, checksum=0x%08X)\n",
           res.message, res.patched_w, res.patched_h, res.patched_checksum);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        print_usage(argv[0]);
        return (argc < 2) ? 1 : 0;
    }

    const char *cmd = argv[1];
    if (strcmp(cmd, "info") == 0) {
        if (argc < 3) {
            print_usage(argv[0]);
            return 1;
        }
        return cmd_info(argv[2]);
    } else if (strcmp(cmd, "patch") == 0) {
        return cmd_patch(argc, argv);
    } else if (strcmp(cmd, "aot") == 0) {
        return cmd_aot(argc, argv);
    } else if (strcmp(cmd, "restore") == 0) {
        if (argc < 3) {
            print_usage(argv[0]);
            return 1;
        }
        return cmd_restore(argc, argv);
    } else if (strcmp(cmd, "kill-game") == 0) {
        if (argc < 3) {
            print_usage(argv[0]);
            return 1;
        }
        return cmd_kill_game(argv[2]);
    } else if (strcmp(cmd, "replace-self") == 0) {
        if (argc < 4) {
            print_usage(argv[0]);
            return 1;
        }
        return cmd_replace_self(argv[2], argv[3]);
    }

    fprintf(stderr, "Unknown subcommand: %s\n", cmd);
    print_usage(argv[0]);
    return 1;
}
