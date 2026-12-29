#include "../android/patcher/jni/zc_clay_gles.h"
#include "../android/patcher/jni/zc_patcher_clay_app.h"
#include "../common/zc_android_pe_patcher.h"
#include "../common/zc_edition_caps.h"
#include "../common/zc_ico_extract.h"
#include "../common/zc_platform.h"
#include "../native_runtime/zc_aot_compiler.h"
#include "zc_font_atlas_ft.h"
#if defined(__APPLE__)
#include "../native_runtime/zc_elf_emit.h"
#include "../macos/zc_macos_bridge.h"
#include "../macos/zc_macos_app_builder.h"
#include "../macos/zc_macos_updater.h"
#include <libproc.h>
#else
#include "zc_linux_updater.h"
#include "zc_zuma_appimage_builder.h"
#endif

#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#if defined(__GLIBC__)
#include <malloc.h>
#endif
#include <png.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__APPLE__)
#define TAG "ZuMacOSGUI"
#else
#define TAG "ZuLinuxGUI"
#endif

static int zc_pipe_cloexec(int pfd[2]) {
#if defined(__APPLE__)
    if (pipe(pfd) != 0) return -1;
    fcntl(pfd[0], F_SETFD, FD_CLOEXEC);
    fcntl(pfd[1], F_SETFD, FD_CLOEXEC);
    return 0;
#else
    return pipe2(pfd, O_CLOEXEC);
#endif
}

static volatile int          g_running = 1;
static volatile sig_atomic_t g_raise_requested = 0;
static int                   g_gui_lock_fd = -1;
static SDL_Window           *g_win = NULL;
static SDL_Window           *g_modal_win = NULL;
static int                   g_modal_kind = 0;
static char                  g_modal_title[128] = {0};
static int                   g_modal_w = 0;
static int                   g_modal_h = 0;
static bool                  g_modal_positioned = false;
static bool                  g_main_win_dirty = true;
static bool                  g_modal_win_dirty = false;
static int                   g_main_warmup_frames = 2;
static int                   g_modal_warmup_frames = 0;
static char                  g_assets_dir[1152] = {0};
static char                  g_self_dir[1024] = {0};
static pid_t                 g_game_pid = 0;
static pid_t                 g_launch_pid = 0;
static uint64_t              g_launch_grace_until_ms = 0;
static uint64_t              g_last_game_poll_ms = 0;
static char                  g_last_polled_dir[512] = {0};
static pthread_mutex_t       g_browse_mtx = PTHREAD_MUTEX_INITIALIZER;
static volatile int          g_browse_open = 0;
static volatile int          g_elev_open = 0;
static char                  g_last_perm_warn_dir[512] = {0};
static bool                  g_browse_done = false;
static bool                  g_browse_need_inline = false;
static char                  g_browse_picked[1024] = {0};
static char                  g_browse_fallback_cur[512] = {0};
static volatile int          g_quit_game_busy = 0;
static volatile int          g_worker_busy = 0;
static SDL_Cursor           *g_sys_cursors[3] = { NULL, NULL, NULL };
static int                   g_last_cursor_type = -1;

static void on_sig_raise(int sig) {
    (void)sig;
    g_raise_requested = 1;
}

static void compute_window_scale(SDL_Window *win, float *out_sx, float *out_sy) {
    int ww = 1, wh = 1, dw = 1, dh = 1;
    if (win) {
        SDL_GetWindowSize(win, &ww, &wh);
        SDL_GL_GetDrawableSize(win, &dw, &dh);
    }
    if (out_sx) *out_sx = (ww > 0 && dw > 0) ? ((float)dw / (float)ww) : 1.0f;
    if (out_sy) *out_sy = (wh > 0 && dh > 0) ? ((float)dh / (float)wh) : 1.0f;
}

static int get_modal_max_height(SDL_Window *parent) {
    SDL_Rect usable = { 0, 0, 1280, 720 };
    int disp = parent ? SDL_GetWindowDisplayIndex(parent) : 0;
    if (disp < 0) disp = 0;
    if (SDL_GetDisplayUsableBounds(disp, &usable) != 0 || usable.h <= 0) {
        usable.h = 720;
    }
    int max_h = usable.h - 90;
    if (max_h < 320) max_h = 320;
    if (max_h > 760) max_h = 760;
    return max_h;
}

static void center_modal_on_parent(SDL_Window *modal, SDL_Window *parent, int mw, int mh) {
    if (!modal || !parent) return;
    int px = 0, py = 0, pw = 780, ph = 756;
    SDL_GetWindowPosition(parent, &px, &py);
    SDL_GetWindowSize(parent, &pw, &ph);
    int mx = px + (pw - mw) / 2;
    int my = py + (ph - mh) / 2;

    SDL_Rect usable = { 0, 0, 1920, 1080 };
    int disp = SDL_GetWindowDisplayIndex(parent);
    if (disp >= 0 && SDL_GetDisplayUsableBounds(disp, &usable) == 0 && usable.w > 0 && usable.h > 0) {
        if (mx < usable.x + 8) mx = usable.x + 8;
        if (my < usable.y + 28) my = usable.y + 28;
        if (mx + mw > usable.x + usable.w - 8) mx = usable.x + usable.w - mw - 8;
        if (my + mh > usable.y + usable.h - 8) my = usable.y + usable.h - mh - 8;
    }
    SDL_SetWindowPosition(modal, mx, my);
}

static void destroy_modal_window(void) {
    if (g_modal_win) {
        if (g_win) zc_clay_gles_set_sdl_window(g_win);
        SDL_DestroyWindow(g_modal_win);
        g_modal_win = NULL;
    }
    g_modal_kind = 0;
    g_modal_title[0] = '\0';
    g_modal_w = 0;
    g_modal_h = 0;
    g_modal_positioned = false;
    g_modal_win_dirty = false;
    g_modal_warmup_frames = 0;
    g_main_win_dirty = true;
    g_main_warmup_frames = 1;
}

static uint64_t now_ms_monotonic(void) {
    uint64_t freq = (uint64_t)SDL_GetPerformanceFrequency();
    if (freq == 0) return 0;
    return ((uint64_t)SDL_GetPerformanceCounter() * 1000u) / freq;
}

static int reg_exists(const char *p) {
    struct stat st;
    return (p && p[0] && stat(p, &st) == 0 && S_ISREG(st.st_mode));
}

static int dir_exists_p(const char *p) {
    struct stat st;
    return (p && p[0] && stat(p, &st) == 0 && S_ISDIR(st.st_mode));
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

static void resolve_self_dir(void) {
    char buf[1024];
    if (zc_get_self_exe_path(buf, sizeof(buf))) {
        char *sl = strrchr(buf, '/');
        if (sl) {
            *sl = '\0';
            snprintf(g_self_dir, sizeof(g_self_dir), "%s", buf);
            return;
        }
    }
    snprintf(g_self_dir, sizeof(g_self_dir), ".");
}

static void resolve_assets_dir(void) {
#if defined(__APPLE__)
    {
        char res_dir[1152] = {0};
        if (zc_macos_get_resources_dir(res_dir, sizeof(res_dir))) {
            char probe[1200], mod_probe[1280];
            snprintf(probe, sizeof(probe), "%s/assets", res_dir);
            snprintf(mod_probe, sizeof(mod_probe), "%s/modules", probe);
            if (dir_exists_p(mod_probe)) {
                snprintf(g_assets_dir, sizeof(g_assets_dir), "%s", probe);
                return;
            }
        }
    }
#endif
    const char *appdir = getenv("ZC_APPDIR");
    if (!appdir || !appdir[0]) appdir = getenv("APPDIR");
    if (appdir && appdir[0]) {
        char probe[1200];
        snprintf(probe, sizeof(probe), "%s/usr/share/zucompleluxe/assets", appdir);
        char mod_probe[1280];
        snprintf(mod_probe, sizeof(mod_probe), "%s/modules", probe);
        if (dir_exists_p(mod_probe)) {
            snprintf(g_assets_dir, sizeof(g_assets_dir), "%s", probe);
            return;
        }
    }
    const char *fmts[] = {
        "%s/../share/zucompleluxe/assets",
        "%s/assets",
        "%s/../assets",
        "%s/../../assets"
    };
    for (size_t i = 0; i < sizeof(fmts) / sizeof(fmts[0]); ++i) {
        char cand[1200], modp[1280];
        snprintf(cand, sizeof(cand), fmts[i], g_self_dir);
        snprintf(modp, sizeof(modp), "%s/modules", cand);
        if (dir_exists_p(modp)) {
            snprintf(g_assets_dir, sizeof(g_assets_dir), "%s", cand);
            return;
        }
    }
}

static int find_ci_file(const char *dir, const char *wanted, char *out, size_t out_sz) {
    char direct[1200];
    snprintf(direct, sizeof(direct), "%s/%s", dir, wanted);
    if (reg_exists(direct)) {
        snprintf(out, out_sz, "%s", direct);
        return 1;
    }
    DIR *dp = opendir(dir);
    if (!dp) return 0;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (strcasecmp(de->d_name, wanted) == 0) {
            snprintf(direct, sizeof(direct), "%s/%s", dir, de->d_name);
            if (reg_exists(direct)) {
                snprintf(out, out_sz, "%s", direct);
                closedir(dp);
                return 1;
            }
        }
    }
    closedir(dp);
    return 0;
}

static void gui_logger(const char *msg) {
    if (msg && msg[0]) {
        zc_patcher_app_log(msg);
    }
}

static void spawn_url(const char *url) {
    if (!url || !url[0]) return;
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) return;
#if defined(__APPLE__)
    zc_macos_open_url(url);
#else
    pid_t pid = fork();
    if (pid == 0) {
        const char *argv[] = {"xdg-open", url, NULL};
        execvp("xdg-open", (char *const *)argv);
        _exit(127);
    }
#endif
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
    if (j == 0) snprintf(out, out_sz, "zuma-deluxe");
    else out[j] = '\0';
}

static int copy_file_bin(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) return -1;
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); return -2; }
    uint8_t buf[16384];
    size_t n;
    int err = 0;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { err = -3; break; }
    }
    fclose(in);
    if (fclose(out) != 0) err = -4;
    return err;
}

/* ========================================================================= */
/* Window Icon Loader (PNG from AppDir / share / res/app*.ico)              */
/* ========================================================================= */

static void apply_png_icon(SDL_Window *win, const char *png_path) {
    FILE *fp = fopen(png_path, "rb");
    if (!fp) return;
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png ? png_create_info_struct(png) : NULL;
    if (!png || !info || setjmp(png_jmpbuf(png))) {
        if (png) png_destroy_read_struct(&png, info ? &info : NULL, NULL);
        fclose(fp);
        return;
    }
    png_init_io(png, fp);
    png_read_info(png, info);
    png_uint_32 w = png_get_image_width(png, info);
    png_uint_32 h = png_get_image_height(png, info);
    png_byte ct = png_get_color_type(png, info);
    png_byte bd = png_get_bit_depth(png, info);
    if (bd == 16) png_set_strip_16(png);
    if (ct == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (ct == PNG_COLOR_TYPE_GRAY && bd < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (ct == PNG_COLOR_TYPE_RGB || ct == PNG_COLOR_TYPE_GRAY || ct == PNG_COLOR_TYPE_PALETTE) {
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    }
    if (ct == PNG_COLOR_TYPE_GRAY || ct == PNG_COLOR_TYPE_GRAY_ALPHA) png_set_gray_to_rgb(png);
    png_read_update_info(png, info);
    if (w > 0 && h > 0 && w <= 512 && h <= 512) {
        uint8_t *rgba = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
        png_bytep *rows = (png_bytep *)malloc((size_t)h * sizeof(png_bytep));
        if (rgba && rows) {
            for (png_uint_32 y = 0; y < h; ++y) rows[y] = rgba + (size_t)y * (size_t)w * 4u;
            png_read_image(png, rows);
            zc_clay_gles_set_app_icon_rgba(rgba, (int)w, (int)h);
            SDL_Surface *surf = SDL_CreateRGBSurfaceFrom(
                rgba, (int)w, (int)h, 32, (int)w * 4,
                0x000000FFu, 0x0000FF00u, 0x00FF0000u, 0xFF000000u);
            if (surf) {
                SDL_SetWindowIcon(win, surf);
                SDL_FreeSurface(surf);
            }
        }
        free(rows);
        free(rgba);
    }
    png_destroy_read_struct(&png, &info, NULL);
    fclose(fp);
}

static void setup_patcher_icon(SDL_Window *win, bool is_lite) {
    char p[1200];
    const char *appdir = getenv("ZC_APPDIR");
    if (!appdir || !appdir[0]) appdir = getenv("APPDIR");
    if (appdir && appdir[0]) {
        snprintf(p, sizeof(p), "%s/zucompleluxe.png", appdir);
        if (reg_exists(p)) { apply_png_icon(win, p); return; }
    }
    snprintf(p, sizeof(p), "%s/zucompleluxe.png", g_self_dir);
    if (reg_exists(p)) { apply_png_icon(win, p); return; }

    const char *ico_name = is_lite ? "app_lite.ico" : "app.ico";
    const char *fmts[] = {
        "%s/../../res/%s",
        "%s/../../../res/%s",
        "%s/../../../../res/%s"
    };
    for (size_t i = 0; i < sizeof(fmts) / sizeof(fmts[0]); ++i) {
        snprintf(p, sizeof(p), fmts[i], g_self_dir, ico_name);
        if (reg_exists(p)) {
            char tmp_png[256];
            snprintf(tmp_png, sizeof(tmp_png), "/tmp/zc_patcher_ico_%d.png", (int)getpid());
            ZcExtractedPngInfo info = {0};
            if (zc_ico_file_to_png(p, tmp_png, 64, &info) == 0) {
                apply_png_icon(win, tmp_png);
                unlink(tmp_png);
            }
            return;
        }
    }
}

/* ========================================================================= */
/* Background Patch & Restore Workers                                        */
/* ========================================================================= */

static void play_alert_sound(bool is_warning) {
    if (zc_patcher_app_is_sound_muted()) return;
    pid_t pid = fork();
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) close(devnull);
        }
        const char *oga = is_warning
            ? "/usr/share/sounds/freedesktop/stereo/dialog-warning.oga"
            : "/usr/share/sounds/freedesktop/stereo/complete.oga";
        const char *cid = is_warning ? "dialog-warning" : "complete";
        if (access(oga, R_OK) == 0) {
            execlp("paplay", "paplay", oga, (char *)NULL);
            execlp("pw-play", "pw-play", oga, (char *)NULL);
        }
        execlp("canberra-gtk-play", "canberra-gtk-play", "-i", cid, (char *)NULL);
        _exit(0);
    }
}

static bool find_in_path(const char *cmd, char *out_abs, size_t cap);

static bool check_dir_writable_for_ops(const char *dir_path, int *out_errno) {
    if (out_errno) *out_errno = 0;
    if (!dir_path || !dir_path[0]) {
        if (out_errno) *out_errno = ENOENT;
        return false;
    }
    if (access(dir_path, W_OK | X_OK) != 0) {
        if (out_errno) *out_errno = errno;
        return false;
    }
    char probe[1280];
    snprintf(probe, sizeof(probe), "%s/.zc_wtest_%d", dir_path, (int)getpid());
    int fd = open(probe, O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (fd < 0) {
        if (out_errno) *out_errno = errno;
        return false;
    }
    close(fd);
    unlink(probe);

    char exe_probe[1280] = {0};
    if (find_ci_file(dir_path, "Zuma.exe", exe_probe, sizeof(exe_probe))) {
        if (access(exe_probe, W_OK) != 0) {
            if (out_errno) *out_errno = errno;
            return false;
        }
    }
    return true;
}

static void append_shell_quoted(char *dst, size_t cap, const char *arg) {
    size_t pos = strlen(dst);
    if (pos > 0 && pos + 1 < cap) dst[pos++] = ' ';
    if (pos + 1 < cap) dst[pos++] = '\'';
    for (const char *p = arg ? arg : ""; *p && pos + 5 < cap; ++p) {
        if (*p == '\'') {
            memcpy(dst + pos, "'\\''", 4);
            pos += 4;
        } else {
            dst[pos++] = *p;
        }
    }
    if (pos + 1 < cap) dst[pos++] = '\'';
    dst[pos] = '\0';
}

static void flush_elev_log_lines(char *carry, size_t *carry_len, const char *chunk, size_t chunk_len, bool *saw_auth_denied) {
    size_t clen = *carry_len;
    for (size_t i = 0; i < chunk_len; ++i) {
        char c = chunk[i];
        if (c == '\r') continue;
        if (c == '\n') {
            carry[clen] = '\0';
            if (clen > 0) {
                if (saw_auth_denied &&
                    (strstr(carry, "Not authorized") != NULL ||
                     strstr(carry, "dismissed") != NULL ||
                     strstr(carry, "Error executing command as another user") != NULL)) {
                    *saw_auth_denied = true;
                }
                zc_patcher_app_log(carry);
            }
            clen = 0;
        } else if (clen + 1 < 512) {
            carry[clen++] = c;
        } else {
            carry[clen] = '\0';
            zc_patcher_app_log(carry);
            carry[0] = c;
            clen = 1;
        }
    }
    *carry_len = clen;
}

static bool run_elevated_patcher(const char *action_name, const char *const *sub_argv, int sub_argc) {
    const char *act_title = "Patch";
    if (strcasecmp(action_name, "restore") == 0) act_title = "Restore";
    else if (strcasecmp(action_name, "stop game") == 0) act_title = "Stop Game";

    char log_line[512];
    if (strcasecmp(action_name, "stop game") == 0) {
        zc_patcher_app_log("[ROOT] Stopping a Root game process requires Root privileges.");
    } else {
        zc_patcher_app_log("[ROOT] Target folder requires Root privileges (Permission Denied).");
    }

    char elev_bin[1024] = {0};
    bool is_kdesu = false;
    if (!find_in_path("pkexec", elev_bin, sizeof(elev_bin))) {
        if (find_in_path("kdesu", elev_bin, sizeof(elev_bin))) {
            is_kdesu = true;
        } else {
            zc_patcher_app_log("[ERROR] No graphical root elevator (pkexec/kdesu) found. Run ZuCompleluxe with sudo/root or move the game folder to a writable location.");
            return false;
        }
    }

    const char *elev_name = strrchr(elev_bin, '/');
    elev_name = elev_name ? (elev_name + 1) : elev_bin;
    snprintf(log_line, sizeof(log_line), "[ROOT] Requesting Linux Root permission (%s) to %s...",
             elev_name, action_name);
    zc_patcher_app_log(log_line);

    const char *appimage_env = getenv("APPIMAGE");
    bool use_appimage = (appimage_env && appimage_env[0] && reg_exists(appimage_env));
    char patcher_bin[1152] = {0};
    if (!use_appimage) {
        snprintf(patcher_bin, sizeof(patcher_bin), "%s/zucompleluxe-patcher", g_self_dir);
        if (!reg_exists(patcher_bin)) {
            zc_patcher_app_log("[ERROR] Cannot locate zucompleluxe-patcher binary for elevated worker.");
            return false;
        }
    }

    int pfd[2];
    if (zc_pipe_cloexec(pfd) != 0) {
        zc_patcher_app_log("[ERROR] Failed creating elevated worker pipe.");
        return false;
    }

    __atomic_add_fetch(&g_elev_open, 1, __ATOMIC_ACQ_REL);
    pid_t pid = fork();
    if (pid < 0) {
        __atomic_sub_fetch(&g_elev_open, 1, __ATOMIC_ACQ_REL);
        close(pfd[0]);
        close(pfd[1]);
        zc_patcher_app_log("[ERROR] Failed spawning elevated worker process.");
        return false;
    }

    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[1]);
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            if (devnull > 2) close(devnull);
        }
        unsetenv("LD_LIBRARY_PATH");
        unsetenv("APPIMAGE");
        unsetenv("APPDIR");
        unsetenv("ZC_APPDIR");

        if (is_kdesu) {
            char cmd_buf[4096] = {0};
            if (use_appimage) {
                snprintf(cmd_buf, sizeof(cmd_buf), "APPIMAGE_EXTRACT_AND_RUN=1");
                append_shell_quoted(cmd_buf, sizeof(cmd_buf), appimage_env);
            } else {
                append_shell_quoted(cmd_buf, sizeof(cmd_buf), patcher_bin);
            }
            for (int i = 0; i < sub_argc; ++i) {
                append_shell_quoted(cmd_buf, sizeof(cmd_buf), sub_argv[i]);
            }
            const char *av[] = { elev_bin, "-t", "-c", cmd_buf, NULL };
            execv(elev_bin, (char *const *)av);
        } else {
            const char *av[48];
            int ai = 0;
            av[ai++] = elev_bin;
            if (use_appimage) {
                av[ai++] = "/usr/bin/env";
                av[ai++] = "APPIMAGE_EXTRACT_AND_RUN=1";
                av[ai++] = appimage_env;
            } else {
                av[ai++] = patcher_bin;
            }
            for (int i = 0; i < sub_argc && ai < 46; ++i) {
                av[ai++] = sub_argv[i];
            }
            av[ai] = NULL;
            execv(elev_bin, (char *const *)av);
        }
        _exit(127);
    }

    close(pfd[1]);
    int fl = fcntl(pfd[0], F_GETFL, 0);
    if (fl >= 0) fcntl(pfd[0], F_SETFL, fl | O_NONBLOCK);

    char carry[512];
    size_t carry_len = 0;
    int st = 0;
    bool reaped = false;
    bool saw_auth_denied = false;
    for (;;) {
        struct pollfd pf;
        pf.fd = pfd[0];
        pf.events = POLLIN | POLLHUP | POLLERR;
        pf.revents = 0;
        (void)poll(&pf, 1, 50);

        char chunk[512];
        ssize_t nr;
        while ((nr = read(pfd[0], chunk, sizeof(chunk))) > 0) {
            flush_elev_log_lines(carry, &carry_len, chunk, (size_t)nr, &saw_auth_denied);
        }

        if (!reaped) {
            pid_t wr = waitpid(pid, &st, WNOHANG);
            if (wr == pid) {
                reaped = true;
            } else if (wr < 0 && errno != EINTR) {
                reaped = true;
                st = 1 << 8;
            }
        }
        if (reaped) {
            while ((nr = read(pfd[0], chunk, sizeof(chunk))) > 0) {
                flush_elev_log_lines(carry, &carry_len, chunk, (size_t)nr, &saw_auth_denied);
            }
            break;
        }
    }
    close(pfd[0]);
    __atomic_sub_fetch(&g_elev_open, 1, __ATOMIC_ACQ_REL);

    if (carry_len > 0) {
        carry[carry_len] = '\0';
        if (strstr(carry, "Not authorized") != NULL ||
            strstr(carry, "dismissed") != NULL) {
            saw_auth_denied = true;
        }
        zc_patcher_app_log(carry);
    }

    int code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    if (code == 0) {
        snprintf(log_line, sizeof(log_line), "[ROOT] Elevated %s completed successfully.", action_name);
        zc_patcher_app_log(log_line);
        return true;
    }
    if (code == 126 || (code == 127 && saw_auth_denied) || (is_kdesu && code != 0)) {
        snprintf(log_line, sizeof(log_line),
                 "[ERROR] Root privileges were not granted (authentication cancelled). %s failed.",
                 act_title);
        zc_patcher_app_log(log_line);
        zc_patcher_app_log("[HINT] Enter your password at the authentication prompt when retrying, run ZuCompleluxe with sudo, or move the game folder to a writable location.");
    } else {
        snprintf(log_line, sizeof(log_line),
                 "[ERROR] Elevated %s failed (exit code %d).", action_name, code);
        zc_patcher_app_log(log_line);
    }
    return false;
}

static void install_user_desktop_shortcut(const char *dir_path, const char *app_name,
                                          const char *exec_path, const char *appimage_out,
                                          const char *icon_path) {
    const char *home = getenv("HOME");
    if (!home || !home[0] || (!exec_path[0] && !appimage_out[0])) return;
    char slug[128];
    make_slug(app_name, slug, sizeof(slug));
    char app_dir[1152], icon_dir[1152], desk_file[1280], inst_ico[1280];
    snprintf(app_dir, sizeof(app_dir), "%s/.local/share/applications", home);
    snprintf(icon_dir, sizeof(icon_dir), "%s/.local/share/icons/hicolor/256x256/apps", home);
    mkdir_p(app_dir);
    mkdir_p(icon_dir);
    snprintf(inst_ico, sizeof(inst_ico), "%s/zucompleluxe-%s.png", icon_dir, slug);
    if (icon_path && reg_exists(icon_path)) copy_file_bin(icon_path, inst_ico);
    int fuse_ok = (access("/dev/fuse", R_OK | W_OK) == 0);
    snprintf(desk_file, sizeof(desk_file), "%s/zucompleluxe-%s.desktop", app_dir, slug);
    FILE *df = fopen(desk_file, "w");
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
                dir_path,
                reg_exists(inst_ico) ? inst_ico : "applications-games");
        fclose(df);
        chmod(desk_file, 0755);
        char msg[256];
        snprintf(msg, sizeof(msg), "[LAUNCHER] Installed desktop launcher \"%s\".", app_name);
        zc_patcher_app_log(msg);
    }
}

static void *patch_worker_main(void *arg) {
    __atomic_add_fetch(&g_worker_busy, 1, __ATOMIC_ACQ_REL);
    bool need_elevated_kill = (arg != NULL);
    char dir_path[512] = {0};
    bool is_lite = false, full_game_mode = false, official_spheres = false;
    int target_w = 1200, target_h = 675;
    bool comp_checked[ZC_COMP_COUNT];
    zc_patcher_app_get_patch_params(dir_path, sizeof(dir_path),
                                    &is_lite, &full_game_mode, &official_spheres,
                                    &target_w, &target_h, comp_checked);

    char app_name[128] = {0};
    zc_patcher_app_get_app_name(app_name, sizeof(app_name));
    if (!app_name[0]) snprintf(app_name, sizeof(app_name), "Zuma Deluxe");

    int perr = 0;
    bool writable = check_dir_writable_for_ops(dir_path, &perr);
    bool need_root = (geteuid() != 0) &&
                     (need_elevated_kill || (!writable && (perr == EACCES || perr == EPERM)));

    if (need_root) {
        zc_patcher_app_set_busy(true, "Requesting Root permission to patch...");
        char res_buf[32];
        snprintf(res_buf, sizeof(res_buf), "%dx%d", target_w, target_h);
        char comp_bits[ZC_COMP_COUNT + 1];
        for (int i = 0; i < ZC_COMP_COUNT; ++i) {
            comp_bits[i] = comp_checked[i] ? '1' : '0';
        }
        comp_bits[ZC_COMP_COUNT] = '\0';

        const char *sub_argv[20];
        int ac = 0;
        sub_argv[ac++] = "patch";
        sub_argv[ac++] = dir_path;
        sub_argv[ac++] = full_game_mode ? "--full-game" : "--patch-only";
        sub_argv[ac++] = "--res";
        sub_argv[ac++] = res_buf;
        if (official_spheres) sub_argv[ac++] = "--official-spheres";
        sub_argv[ac++] = "--comp-mask-bits";
        sub_argv[ac++] = comp_bits;
        sub_argv[ac++] = "--name";
        sub_argv[ac++] = app_name;
        const char *appimage_env = getenv("APPIMAGE");
        bool running_appimage = (appimage_env && appimage_env[0] && reg_exists(appimage_env));
        if (!running_appimage && g_assets_dir[0]) {
            sub_argv[ac++] = "--assets-dir";
            sub_argv[ac++] = g_assets_dir;
        }
        if (need_elevated_kill) sub_argv[ac++] = "--kill-first";

        bool ok = run_elevated_patcher("patch", sub_argv, ac);
        if (ok) {
#if defined(__APPLE__)
            zc_patcher_app_set_folder(dir_path);
            zc_patcher_app_record_patched_version("v0.9.0.1");
#else
            char icon_path[1152], appimg_exec[1280] = {0};
            snprintf(icon_path, sizeof(icon_path), "%s/zuma_icon.png", dir_path);
            zc_linux_resolve_game_appimage(dir_path, app_name, appimg_exec, sizeof(appimg_exec));
            install_user_desktop_shortcut(dir_path, app_name, appimg_exec, appimg_exec, icon_path);
            zc_patcher_app_set_folder(dir_path);
            zc_patcher_app_record_patched_version("v0.9.0.1");
#endif
            zc_patcher_app_set_status(1, "Ready - ZuCompleluxe patch is active");
            play_alert_sound(false);
        } else {
            zc_patcher_app_set_status(3, "Root permission required to patch");
            play_alert_sound(true);
        }
        zc_patcher_app_set_busy(false, NULL);
        __atomic_sub_fetch(&g_worker_busy, 1, __ATOMIC_ACQ_REL);
        return NULL;
    }

    zc_patcher_app_set_busy(true, "Patching Zuma.exe...");

    zc_android_patch_opts_t opts = {
        .target_dir       = dir_path,
        .assets_root_dir  = g_assets_dir[0] ? g_assets_dir : NULL,
        .is_lite          = is_lite,
        .full_game_mode   = full_game_mode,
        .official_spheres = official_spheres,
        .width            = target_w,
        .height           = target_h,
        .comp_checked     = comp_checked,
        .logger           = gui_logger
    };
    zc_android_patch_result_t res;
    memset(&res, 0, sizeof(res));
    if (!zc_android_patch_game(&opts, &res)) {
        zc_patcher_app_set_status(3, res.message[0] ? res.message : "PE patching failed");
        play_alert_sound(true);
        zc_patcher_app_set_busy(false, NULL);
        __atomic_sub_fetch(&g_worker_busy, 1, __ATOMIC_ACQ_REL);
        return NULL;
    }

    zc_patcher_app_sync_target_conf();

#if defined(__APPLE__)
    /* 1. Compile W^X .zcaot bundle into ~/Library/Caches/ZuCompleluxe/aot/ */
    zc_patcher_app_set_busy(true, "Compiling native AOT cache...");
    char aot_path[1152] = {0};
    {
        char cache_dir[1024] = {0};
        if (zc_macos_get_cache_dir(cache_dir, sizeof(cache_dir))) {
            char aot_dir[1152];
            snprintf(aot_dir, sizeof(aot_dir), "%s/aot", cache_dir);
            mkdir_p(aot_dir);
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
                snprintf(aot_path, sizeof(aot_path), "%s/zuma_%s_%s.zcaot", aot_dir, mac_arch_str, hex16);
                ZcAotCompileStats st = {0};
                char err[256] = {0};
                if (zc_aot_compile_pe_to_bundle(res.exe_path, mac_arch, aot_path, &st, err, sizeof(err)) == 0) {
                    char msg[320];
                    snprintf(msg, sizeof(msg),
                             "[AOT] Translated Zuma.exe -> %s .zcaot (%u blocks, %u insns in %u ms).",
                             mac_arch_str, st.block_count, st.insn_count, st.elapsed_ms);
                    zc_patcher_app_log(msg);
                } else {
                    char msg[320];
                    snprintf(msg, sizeof(msg), "[WARN] AOT compilation skipped (%s); runner will fallback to interpreter.",
                             err[0] ? err : "unknown error");
                    zc_patcher_app_log(msg);
                }
            }
        }
    }

    /* 2. Extract authentic RT_ICON PNG */
    char icon_path[1152];
    snprintf(icon_path, sizeof(icon_path), "%s/zuma_icon.png", dir_path);
    ZcExtractedPngInfo icon_info = {0};
    if (zc_pe_icon_to_png(res.exe_path, icon_path, 0, &icon_info) == 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "[ICON] Extracted Zuma.exe RT_ICON (%ux%u, %zu bytes).",
                 icon_info.width, icon_info.height, icon_info.png_bytes);
        zc_patcher_app_log(msg);
    }

    /* 3. Build macOS <AppName>.app launcher inside game folder */
    zc_patcher_app_set_busy(true, "Packaging macOS game launcher...");
    char app_out[1280] = {0};
    zc_macos_build_game_app(dir_path, g_self_dir, app_name,
                            reg_exists(icon_path) ? icon_path : NULL,
                            gui_logger, app_out, sizeof(app_out));
#else
    /* 1. Compile W^X ELF64 AOT binary (libzuma_aot.so) inside game folder */
    zc_patcher_app_set_busy(true, "Compiling W^X ELF64 AOT module...");
    char aot_path[1152];
    snprintf(aot_path, sizeof(aot_path), "%s/libzuma_aot.so", dir_path);
    ZcAotCompileStats st = {0};
    char err[256] = {0};
    bool aot_ok = false;
    if (zc_aot_compile_pe_to_elf(res.exe_path, ZC_AOT_ARCH_X86_64, aot_path, &st, err, sizeof(err)) == 0) {
        chmod(aot_path, 0755);
        aot_ok = true;
        char msg[320];
        snprintf(msg, sizeof(msg),
                 "[AOT] Translated Zuma.exe -> libzuma_aot.so (%u blocks, %u insns, %u KB ELF in %u ms, 0 runtime JIT / 0 RWX).",
                 st.block_count, st.insn_count, (st.elf_bytes + 1023u) / 1024u, st.elapsed_ms);
        zc_patcher_app_log(msg);
    } else {
        char msg[320];
        snprintf(msg, sizeof(msg), "[WARN] AOT compilation failed (%s); runner will fallback to interpreter.",
                 err[0] ? err : "unknown error");
        zc_patcher_app_log(msg);
    }

    /* 2. Extract authentic RT_ICON PNG */
    char icon_path[1152];
    snprintf(icon_path, sizeof(icon_path), "%s/zuma_icon.png", dir_path);
    ZcExtractedPngInfo icon_info = {0};
    if (zc_pe_icon_to_png(res.exe_path, icon_path, 0, &icon_info) == 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "[ICON] Extracted Zuma.exe RT_ICON (%ux%u, %zu bytes).",
                 icon_info.width, icon_info.height, icon_info.png_bytes);
        zc_patcher_app_log(msg);
    }

    /* 3. Build standalone native Zuma.AppImage inside game folder */
    zc_patcher_app_set_busy(true, "Packaging standalone Zuma.AppImage...");

    char appimage_out[1280] = {0};
    char exec_path[1280] = {0};
    if (zc_linux_build_game_appimage(
            dir_path, g_self_dir, app_name,
            aot_ok ? aot_path : NULL,
            reg_exists(icon_path) ? icon_path : NULL,
            gui_logger,
            appimage_out, sizeof(appimage_out),
            exec_path, sizeof(exec_path)) != 0) {
        zc_patcher_app_log("[WARN] Standalone Zuma.AppImage build skipped; using direct runner fallback.");
    }

    /* Remove legacy Play_Zuma_Linux.sh if upgrading from earlier build */
    {
        char legacy_sh[1152];
        snprintf(legacy_sh, sizeof(legacy_sh), "%s/Play_Zuma_Linux.sh", dir_path);
        unlink(legacy_sh);
    }

    /* 4. Refresh XDG desktop shortcut in ~/.local/share/applications for chosen App Name */
    install_user_desktop_shortcut(dir_path, app_name, exec_path, appimage_out, icon_path);
#endif

    zc_patcher_app_set_folder(dir_path);
    zc_patcher_app_record_patched_version("v0.9.0.1");
    zc_patcher_app_set_status(1, "Ready - ZuCompleluxe patch is active");
    play_alert_sound(false);
    zc_patcher_app_set_busy(false, NULL);
    __atomic_sub_fetch(&g_worker_busy, 1, __ATOMIC_ACQ_REL);
    return NULL;
}

static void *restore_worker_main(void *arg) {
    __atomic_add_fetch(&g_worker_busy, 1, __ATOMIC_ACQ_REL);
    bool need_elevated_kill = (arg != NULL);
    char dir_path[512] = {0};
    char app_name[128] = {0};
    zc_patcher_app_get_patch_params(dir_path, sizeof(dir_path), NULL, NULL, NULL, NULL, NULL, NULL);
    zc_patcher_app_get_app_name(app_name, sizeof(app_name));
    if (!app_name[0]) snprintf(app_name, sizeof(app_name), "Zuma Deluxe");

    int perr = 0;
    bool writable = check_dir_writable_for_ops(dir_path, &perr);
    bool need_root = (geteuid() != 0) &&
                     (need_elevated_kill || (!writable && (perr == EACCES || perr == EPERM)));

    if (need_root) {
        zc_patcher_app_set_busy(true, "Requesting Root permission to restore...");
        const char *sub_argv[8];
        int ac = 0;
        sub_argv[ac++] = "restore";
        sub_argv[ac++] = dir_path;
        sub_argv[ac++] = "--name";
        sub_argv[ac++] = app_name;
        if (need_elevated_kill) sub_argv[ac++] = "--kill-first";

        bool ok = run_elevated_patcher("restore", sub_argv, ac);
        if (ok) {
#if defined(__APPLE__)
            zc_macos_cleanup_game_app(dir_path, app_name);
#else
            zc_linux_cleanup_game_appimage_mirrors(dir_path, app_name);
#endif
            zc_patcher_app_set_folder(dir_path);
            zc_patcher_app_set_status(2, "Original Zuma.exe restored cleanly");
            play_alert_sound(false);
        } else {
            zc_patcher_app_set_status(3, "Root permission required to restore");
            play_alert_sound(true);
        }
        zc_patcher_app_set_busy(false, NULL);
        __atomic_sub_fetch(&g_worker_busy, 1, __ATOMIC_ACQ_REL);
        return NULL;
    }

    zc_patcher_app_set_busy(true, "Restoring original Zuma.exe...");

    char err[256] = {0};
    bool ok = zc_android_restore_game(dir_path, gui_logger, err, sizeof(err));
    if (ok) {
        static const char *const kClean[] = {
            "Zuma.AppImage", "libzuma_aot.so", "zuma_icon.png", "Play_Zuma_Linux.sh"
        };
        for (size_t i = 0; i < sizeof(kClean) / sizeof(kClean[0]); ++i) {
            char p[1152];
            snprintf(p, sizeof(p), "%s/%s", dir_path, kClean[i]);
            unlink(p);
        }
#if defined(__APPLE__)
        zc_macos_cleanup_game_app(dir_path, app_name);
#else
        zc_linux_cleanup_game_appimage_mirrors(dir_path, app_name);
#endif
        zc_patcher_app_set_folder(dir_path);
        zc_patcher_app_set_status(2, "Original Zuma.exe restored cleanly");
        play_alert_sound(false);
    } else {
        zc_patcher_app_set_status(3, err[0] ? err : "Restore failed");
        play_alert_sound(true);
    }
    zc_patcher_app_set_busy(false, NULL);
    __atomic_sub_fetch(&g_worker_busy, 1, __ATOMIC_ACQ_REL);
    return NULL;
}

/* ========================================================================= */
/* Host Callbacks for Shared Clay App                                        */
/* ========================================================================= */

typedef struct {
    char          start_dir[512];
    char          cur_dir[512];
    unsigned long x11_win;
} BrowseWorkerArgs;

static bool find_in_path(const char *cmd, char *out_abs, size_t cap) {
    if (!cmd || !cmd[0] || !out_abs || cap == 0) return false;
    const char *path_env = getenv("PATH");
    if (!path_env || !path_env[0]) path_env = "/usr/local/bin:/usr/bin:/bin";
    char *copy = strdup(path_env);
    if (!copy) return false;

    bool found = false;
    char *saveptr = NULL;
    for (char *tok = strtok_r(copy, ":", &saveptr); tok; tok = strtok_r(NULL, ":", &saveptr)) {
        if (!tok[0]) continue;
        char cand[1280];
        snprintf(cand, sizeof(cand), "%s/%s", tok, cmd);
        if (access(cand, X_OK) == 0 && reg_exists(cand)) {
            snprintf(out_abs, cap, "%s", cand);
            found = true;
            break;
        }
    }
    free(copy);
    return found;
}

static bool run_picker_exec(int kind, const BrowseWorkerArgs *wa, const char *bin,
                            char *picked, size_t picked_cap, int *out_status) {
    picked[0] = '\0';
    *out_status = -1;

    int pfd[2];
    if (zc_pipe_cloexec(pfd) != 0) {
        return false;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return false;
    }
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[1]);
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) close(devnull);
        }
        /* Isolate host Qt6/GTK dialog from AppImage bundled libraries */
        unsetenv("LD_LIBRARY_PATH");
        unsetenv("APPIMAGE");
        unsetenv("APPDIR");
        unsetenv("ZC_APPDIR");

        if (kind == 1) {
            if (wa->x11_win != 0) {
                char xid_buf[32];
                snprintf(xid_buf, sizeof(xid_buf), "%lu", wa->x11_win);
                const char *av[] = {
                    bin, "--attach", xid_buf,
                    "--title", "Select Zuma Deluxe Folder",
                    "--getexistingdirectory", wa->start_dir, NULL
                };
                execv(bin, (char *const *)av);
            } else {
                const char *av[] = {
                    bin,
                    "--title", "Select Zuma Deluxe Folder",
                    "--getexistingdirectory", wa->start_dir, NULL
                };
                execv(bin, (char *const *)av);
            }
        } else {
            char fn_arg[600];
            snprintf(fn_arg, sizeof(fn_arg), "--filename=%s/", wa->start_dir);
            const char *av[] = {
                bin, "--file-selection", "--directory",
                "--title=Select Zuma Deluxe Folder", fn_arg, NULL
            };
            execv(bin, (char *const *)av);
        }
        _exit(127);
    }

    close(pfd[1]);
    int fl = fcntl(pfd[0], F_GETFL, 0);
    if (fl >= 0) fcntl(pfd[0], F_SETFL, fl | O_NONBLOCK);

    size_t pos = 0;
    int st = 0;
    bool reaped = false;
    for (;;) {
        struct pollfd pf;
        pf.fd = pfd[0];
        pf.events = POLLIN | POLLHUP | POLLERR;
        pf.revents = 0;
        (void)poll(&pf, 1, 50);

        for (;;) {
            if (pos + 1 >= picked_cap) {
                char drain[256];
                if (read(pfd[0], drain, sizeof(drain)) <= 0) break;
                continue;
            }
            ssize_t nr = read(pfd[0], picked + pos, picked_cap - 1 - pos);
            if (nr > 0) {
                pos += (size_t)nr;
            } else {
                break;
            }
        }

        if (!reaped) {
            pid_t wr = waitpid(pid, &st, WNOHANG);
            if (wr == pid) {
                reaped = true;
            } else if (wr < 0 && errno != EINTR) {
                reaped = true;
                st = 0;
            }
        }
        if (reaped) {
            /* Final non-blocking drain, then exit even if a detached grandchild inherited a pipe */
            for (;;) {
                if (pos + 1 >= picked_cap) break;
                ssize_t nr = read(pfd[0], picked + pos, picked_cap - 1 - pos);
                if (nr > 0) pos += (size_t)nr;
                else break;
            }
            break;
        }
        if (pf.revents & (POLLHUP | POLLERR | POLLNVAL)) {
            if (!reaped) {
                pid_t wr = waitpid(pid, &st, 0);
                if (wr == pid || wr < 0) reaped = true;
            }
            break;
        }
    }
    close(pfd[0]);

    picked[pos] = '\0';
    while (pos > 0 && (picked[pos - 1] == '\n' || picked[pos - 1] == '\r')) {
        picked[--pos] = '\0';
    }
    while (pos > 1 && picked[pos - 1] == '/') {
        picked[--pos] = '\0';
    }
    *out_status = st;
    return true;
}

static void *browse_worker_main(void *arg) {
    BrowseWorkerArgs *wa = (BrowseWorkerArgs *)arg;
    char kdialog_bin[1024] = {0};
    char zenity_bin[1024]  = {0};
    bool has_kd = find_in_path("kdialog", kdialog_bin, sizeof(kdialog_bin));
    bool has_zn = find_in_path("zenity",  zenity_bin,  sizeof(zenity_bin));

    const char *de = getenv("XDG_CURRENT_DESKTOP");
    bool prefer_kde = (de && strcasestr(de, "KDE") != NULL);

    int kinds[2] = { 0, 0 };
    const char *bins[2] = { NULL, NULL };
    int n_cands = 0;
    if (prefer_kde) {
        if (has_kd) { kinds[n_cands] = 1; bins[n_cands++] = kdialog_bin; }
        if (has_zn) { kinds[n_cands] = 2; bins[n_cands++] = zenity_bin;  }
    } else {
        if (has_zn) { kinds[n_cands] = 2; bins[n_cands++] = zenity_bin;  }
        if (has_kd) { kinds[n_cands] = 1; bins[n_cands++] = kdialog_bin; }
    }

    char picked[1024] = {0};
    bool user_cancelled = false;
    bool got_dir = false;
    bool need_inline = false;

#if defined(__APPLE__)
    int prc = zc_macos_pick_folder(wa->start_dir, "Select Zuma Deluxe Game Folder", picked, sizeof(picked));
    if (prc == 1 && picked[0] && dir_exists_p(picked)) {
        got_dir = true;
    } else if (prc == 0) {
        user_cancelled = true;
    } else {
        need_inline = true;
    }
#else
    for (int i = 0; i < n_cands; ++i) {
        int st = -1;
        if (!run_picker_exec(kinds[i], wa, bins[i], picked, sizeof(picked), &st)) {
            continue;
        }
        if (picked[0] && dir_exists_p(picked)) {
            got_dir = true;
            break;
        }
        if (WIFEXITED(st) && (WEXITSTATUS(st) == 0 || WEXITSTATUS(st) == 1)) {
            /* Clean user Cancel / Esc / Close -> do NOT open fallback picker */
            user_cancelled = true;
            break;
        }
    }
    if (!got_dir && !user_cancelled) {
        need_inline = true;
    }
#endif

    pthread_mutex_lock(&g_browse_mtx);
    if (got_dir) {
        snprintf(g_browse_picked, sizeof(g_browse_picked), "%s", picked);
    } else {
        g_browse_picked[0] = '\0';
    }
    if (need_inline) {
        snprintf(g_browse_fallback_cur, sizeof(g_browse_fallback_cur), "%s", wa->cur_dir);
    }
    g_browse_need_inline = need_inline;
    g_browse_done = true;
    pthread_mutex_unlock(&g_browse_mtx);

    free(wa);
    __atomic_store_n(&g_browse_open, 0, __ATOMIC_RELEASE);
    return NULL;
}

static void canonicalize_dir(const char *in, char *out, size_t cap);
static void canonicalize_parent_dir(const char *file_path, char *out, size_t cap);
static void resolve_launch_app_dir(char *out, size_t cap);

static void cb_browse_folder(void) {
    if (__atomic_exchange_n(&g_browse_open, 1, __ATOMIC_ACQ_REL) != 0) {
        return;
    }

    char dir_cur[512] = {0};
    zc_patcher_app_get_patch_params(dir_cur, sizeof(dir_cur), NULL, NULL, NULL, NULL, NULL, NULL);

    BrowseWorkerArgs *wa = (BrowseWorkerArgs *)calloc(1, sizeof(*wa));
    if (!wa) {
        __atomic_store_n(&g_browse_open, 0, __ATOMIC_RELEASE);
        zc_patcher_app_begin_inline_text_edit(ZC_TEXT_TARGET_DIR, "Game Folder Path", dir_cur, false);
        return;
    }

    snprintf(wa->cur_dir, sizeof(wa->cur_dir), "%s", dir_cur);
    if (dir_cur[0] && dir_exists_p(dir_cur)) {
        snprintf(wa->start_dir, sizeof(wa->start_dir), "%s", dir_cur);
    } else {
        resolve_launch_app_dir(wa->start_dir, sizeof(wa->start_dir));
        if (!wa->start_dir[0] || !dir_exists_p(wa->start_dir)) {
            if (!getcwd(wa->start_dir, sizeof(wa->start_dir)) || !wa->start_dir[0]) {
                snprintf(wa->start_dir, sizeof(wa->start_dir), "/");
            }
        }
    }

    wa->x11_win = 0;
#if defined(SDL_VIDEO_DRIVER_X11)
    if (g_win) {
        SDL_SysWMinfo wm_info;
        SDL_VERSION(&wm_info.version);
        if (SDL_GetWindowWMInfo(g_win, &wm_info) && wm_info.subsystem == SDL_SYSWM_X11) {
            wa->x11_win = (unsigned long)wm_info.info.x11.window;
        }
    }
#endif

    pthread_t th;
    if (pthread_create(&th, NULL, browse_worker_main, wa) == 0) {
        pthread_detach(th);
    } else {
        free(wa);
        __atomic_store_n(&g_browse_open, 0, __ATOMIC_RELEASE);
        zc_patcher_app_begin_inline_text_edit(ZC_TEXT_TARGET_DIR, "Game Folder Path", dir_cur, false);
    }
}

static int acquire_gui_single_instance_lock(const char *cfg_dir) {
    signal(SIGUSR1, on_sig_raise);
    char lock_path[1280];
    snprintf(lock_path, sizeof(lock_path), "%s/zucompleluxe.lock", cfg_dir);

    int fd = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0) return 1;

    const char *wait_env = getenv("ZC_RELAUNCH_WAIT");
    int max_tries = (wait_env && wait_env[0]) ? 100 : 1;
    int locked = 0;
    for (int t = 0; t < max_tries; ++t) {
        if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
            locked = 1;
            break;
        }
        if (errno != EWOULDBLOCK && errno != EAGAIN) {
            close(fd);
            return 1;
        }
        if (t + 1 < max_tries) usleep(50000);
    }

    if (!locked) {
        char buf[64] = {0};
        lseek(fd, 0, SEEK_SET);
        ssize_t nr = read(fd, buf, sizeof(buf) - 1);
        if (nr > 0) {
            pid_t existing_pid = (pid_t)atoi(buf);
            if (existing_pid > 1 && existing_pid != getpid() && kill(existing_pid, 0) == 0) {
                kill(existing_pid, SIGUSR1);
                fprintf(stderr, "[INFO] ZuCompleluxe is already running (PID %d). Focusing existing window.\n",
                        (int)existing_pid);
            } else {
                fprintf(stderr, "[INFO] ZuCompleluxe is already running. Skipping duplicate launch.\n");
            }
        }
        close(fd);
        return 0;
    }

    g_gui_lock_fd = fd;
    if (ftruncate(fd, 0) == 0) {
        lseek(fd, 0, SEEK_SET);
        dprintf(fd, "%d\n", (int)getpid());
    }
    return 1;
}

static void canonicalize_dir(const char *in, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!in || !in[0]) return;
    char tmp[PATH_MAX];
    if (realpath(in, tmp)) {
        snprintf(out, cap, "%s", tmp);
    } else {
        snprintf(out, cap, "%s", in);
    }
    size_t len = strlen(out);
    while (len > 1 && out[len - 1] == '/') {
        out[--len] = '\0';
    }
}

static void canonicalize_parent_dir(const char *file_path, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!file_path || !file_path[0]) return;
    char copy[1280];
    snprintf(copy, sizeof(copy), "%s", file_path);
    char *sl = strrchr(copy, '/');
    if (!sl) return;
    if (sl == copy) {
        copy[1] = '\0';
    } else {
        *sl = '\0';
    }
    canonicalize_dir(copy, out, cap);
}

static void resolve_launch_app_dir(char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    const char *appimage_path = getenv("APPIMAGE");
    if (appimage_path && appimage_path[0]) {
        canonicalize_parent_dir(appimage_path, out, cap);
        if (out[0] && dir_exists_p(out)) return;
        out[0] = '\0';
    }
    if (g_self_dir[0]) {
        canonicalize_dir(g_self_dir, out, cap);
        if (out[0] && dir_exists_p(out)) return;
        out[0] = '\0';
    }
    if (getcwd(out, cap)) {
        canonicalize_dir(out, out, cap);
        if (out[0] && dir_exists_p(out)) return;
    }
    snprintf(out, cap, ".");
}

static const char *path_base(const char *p) {
    if (!p) return "";
    const char *sl = strrchr(p, '/');
    return sl ? (sl + 1) : p;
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
    if (!rp || rp[1] != ' ' || !rp[2]) return false;
    char st = rp[2];
    return (st != 'Z' && st != 'X');
#endif
}

static bool is_zuma_runner_pid(pid_t pid) {
#if defined(__APPLE__)
    char ppath[PROC_PIDPATHINFO_MAXSIZE] = {0};
    if (proc_pidpath(pid, ppath, sizeof(ppath)) > 0) {
        if (strcmp(path_base(ppath), "zucompleluxe-runner") == 0) return true;
    }
    return false;
#else
    char pbuf[128], exe_link[PATH_MAX];
    snprintf(pbuf, sizeof(pbuf), "/proc/%d/exe", (int)pid);
    ssize_t elen = readlink(pbuf, exe_link, sizeof(exe_link) - 1);
    if (elen > 0) {
        exe_link[elen] = '\0';
        const char *b = path_base(exe_link);
        if (strcmp(b, "zucompleluxe-runner") == 0) return true;
    }

    snprintf(pbuf, sizeof(pbuf), "/proc/%d/comm", (int)pid);
    FILE *cfp = fopen(pbuf, "r");
    if (cfp) {
        char comm[64] = {0};
        if (fgets(comm, sizeof(comm), cfp) != NULL) {
            size_t l = strlen(comm);
            while (l > 0 && (comm[l - 1] == '\n' || comm[l - 1] == '\r')) comm[--l] = '\0';
            if (strcmp(comm, "zucompleluxe-ru") == 0 || strcmp(comm, "zucompleluxe-runner") == 0) {
                fclose(cfp);
                return true;
            }
        }
        fclose(cfp);
    }

    snprintf(pbuf, sizeof(pbuf), "/proc/%d/cmdline", (int)pid);
    int cfd = open(pbuf, O_RDONLY);
    if (cfd >= 0) {
        char cmd[512] = {0};
        ssize_t n = read(cfd, cmd, sizeof(cmd) - 1);
        close(cfd);
        if (n > 0) {
            cmd[n] = '\0';
            if (strcmp(path_base(cmd), "zucompleluxe-runner") == 0) return true;
        }
    }
    return false;
#endif
}

static bool path_equals_or_in_dir(const char *cand_path, const char *real_dir) {
    if (!cand_path || !cand_path[0] || !real_dir || !real_dir[0]) return false;
    char real_c[PATH_MAX];
    canonicalize_dir(cand_path, real_c, sizeof(real_c));
    if (strcmp(real_c, real_dir) == 0) return true;
    char parent[PATH_MAX];
    canonicalize_parent_dir(cand_path, parent, sizeof(parent));
    return (parent[0] && strcmp(parent, real_dir) == 0);
}

static bool runner_pid_matches_dir(pid_t pid, const char *real_dir) {
#if defined(__APPLE__)
    (void)pid; (void)real_dir;
    return false;
#else
    char pbuf[128];

    /* 1. /proc/<pid>/cmdline */
    snprintf(pbuf, sizeof(pbuf), "/proc/%d/cmdline", (int)pid);
    int fd = open(pbuf, O_RDONLY);
    if (fd >= 0) {
        char buf[4096];
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n > 0) {
            buf[n] = '\0';
            ssize_t off = 0;
            int argi = 0;
            while (off < n) {
                const char *arg = buf + off;
                size_t alen = strlen(arg);
                if (argi > 0 && arg[0] != '-' && path_equals_or_in_dir(arg, real_dir)) {
                    return true;
                }
                off += (ssize_t)alen + 1;
                argi++;
            }
        }
    }

    /* 2. /proc/<pid>/environ (APPIMAGE=<game_dir>/Zuma Deluxe.AppImage or ZC_GAME_DIR=) */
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
                    char pdir[PATH_MAX];
                    canonicalize_parent_dir(kv + 9, pdir, sizeof(pdir));
                    if (pdir[0] && strcmp(pdir, real_dir) == 0) return true;
                } else if (strncmp(kv, "ZC_GAME_DIR=", 12) == 0) {
                    char gdir[PATH_MAX];
                    canonicalize_dir(kv + 12, gdir, sizeof(gdir));
                    if (gdir[0] && strcmp(gdir, real_dir) == 0) return true;
                }
                off += (ssize_t)klen + 1;
            }
        }
    }

    /* 3. /proc/<pid>/cwd */
    snprintf(pbuf, sizeof(pbuf), "/proc/%d/cwd", (int)pid);
    char cwd_link[PATH_MAX];
    ssize_t clen = readlink(pbuf, cwd_link, sizeof(cwd_link) - 1);
    if (clen > 0) {
        cwd_link[clen] = '\0';
        char rcwd[PATH_MAX];
        canonicalize_dir(cwd_link, rcwd, sizeof(rcwd));
        if (strcmp(rcwd, real_dir) == 0) return true;
    }

    /* 4. /proc/<pid>/maps (catches <real_dir>/libzuma_aot.so even when launched with 0 args) */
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

    /* 5. /proc/<pid>/fd */
    snprintf(pbuf, sizeof(pbuf), "/proc/%d/fd", (int)pid);
    DIR *fdp = opendir(pbuf);
    if (fdp) {
        struct dirent *de;
        while ((de = readdir(fdp)) != NULL) {
            if (de->d_name[0] == '.') continue;
            char fpath[256], target[PATH_MAX];
            snprintf(fpath, sizeof(fpath), "%s/%s", pbuf, de->d_name);
            ssize_t tl = readlink(fpath, target, sizeof(target) - 1);
            if (tl > 0) {
                target[tl] = '\0';
                if (strncmp(target, real_dir, dlen) == 0 && (target[dlen] == '/' || target[dlen] == '\0')) {
                    closedir(fdp);
                    return true;
                }
            }
        }
        closedir(fdp);
    }

    return false;
#endif
}

static void add_unique_pid(pid_t pid, pid_t *out_pids, int *cnt, int max_pids) {
    if (pid <= 1 || *cnt >= max_pids) return;
    for (int i = 0; i < *cnt; ++i) {
        if (out_pids[i] == pid) return;
    }
    out_pids[(*cnt)++] = pid;
}

static int find_running_zuma_pids_for_dir(const char *dir_path, pid_t *out_pids, int max_pids) {
    if (!dir_path || !dir_path[0] || !out_pids || max_pids <= 0) return 0;
    char real_dir[PATH_MAX];
    canonicalize_dir(dir_path, real_dir, sizeof(real_dir));
    if (!real_dir[0]) return 0;

    int cnt = 0;

    /* Fast path: check single-instance runner lockfile */
    const char *home = getenv("HOME");
    char lock_cands[2][1280];
    int n_locks = 0;
    if (home && home[0]) {
        snprintf(lock_cands[n_locks++], sizeof(lock_cands[0]), "%s/.cache/ZuCompleluxe/zuma_runner.lock", home);
    }
    snprintf(lock_cands[n_locks++], sizeof(lock_cands[0]), "/tmp/zucompleluxe_runner_%u.lock", (unsigned)getuid());

    for (int i = 0; i < n_locks; ++i) {
        FILE *lfp = fopen(lock_cands[i], "r");
        if (!lfp) continue;
        char l1[64] = {0}, l2[1280] = {0};
        if (fgets(l1, sizeof(l1), lfp) != NULL) {
            pid_t lpid = (pid_t)atoi(l1);
            if (fgets(l2, sizeof(l2), lfp) != NULL) {
                size_t l = strlen(l2);
                while (l > 0 && (l2[l - 1] == '\n' || l2[l - 1] == '\r')) l2[--l] = '\0';
            }
            if (lpid > 1 && lpid != getpid() && is_pid_alive_non_zombie(lpid) && is_zuma_runner_pid(lpid)) {
                char real_lock_dir[PATH_MAX];
                canonicalize_dir(l2, real_lock_dir, sizeof(real_lock_dir));
                if (real_lock_dir[0] && strcmp(real_lock_dir, real_dir) == 0) {
                    add_unique_pid(lpid, out_pids, &cnt, max_pids);
                }
            }
        }
        fclose(lfp);
    }

    /* Full /proc scan: catches externally launched & older AppImage runners too */
    DIR *proc = opendir("/proc");
    if (proc) {
        pid_t self = getpid();
        struct dirent *de;
        while ((de = readdir(proc)) != NULL) {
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
                add_unique_pid(pid, out_pids, &cnt, max_pids);
            }
        }
        closedir(proc);
    }

    return cnt;
}

static void poll_running_game_status(bool force, bool is_startup) {
    if (__atomic_load_n(&g_browse_open, __ATOMIC_ACQUIRE) == 0 &&
        __atomic_load_n(&g_elev_open, __ATOMIC_ACQUIRE) == 0) {
        while (waitpid(-1, NULL, WNOHANG) > 0) {}
    }

    char dir_path[512] = {0};
    zc_patcher_app_get_patch_params(dir_path, sizeof(dir_path), NULL, NULL, NULL, NULL, NULL, NULL);
    bool dir_changed = (strcmp(dir_path, g_last_polled_dir) != 0);
    uint64_t now_ms = now_ms_monotonic();
    if (!force && !dir_changed && (now_ms - g_last_game_poll_ms) < 1500u) {
        return;
    }
    g_last_game_poll_ms = now_ms;
    snprintf(g_last_polled_dir, sizeof(g_last_polled_dir), "%s", dir_path);

    if ((dir_changed || is_startup) && geteuid() != 0 && dir_path[0] && dir_exists_p(dir_path)) {
        char exe_probe[1280] = {0};
        if (find_ci_file(dir_path, "Zuma.exe", exe_probe, sizeof(exe_probe)) &&
            strcmp(dir_path, g_last_perm_warn_dir) != 0) {
            snprintf(g_last_perm_warn_dir, sizeof(g_last_perm_warn_dir), "%s", dir_path);
            int perr = 0;
            if (!check_dir_writable_for_ops(dir_path, &perr)) {
                if (perr == EACCES || perr == EPERM) {
                    zc_patcher_app_log("  [WARN] Folder requires Root privileges to modify. Root permission (pkexec) will be requested when patching or restoring.");
                } else if (perr == EROFS) {
                    zc_patcher_app_log("  [WARN] Target folder is on a read-only filesystem.");
                }
            }
        }
    }

    pid_t pids[16];
    int n = find_running_zuma_pids_for_dir(dir_path, pids, 16);
    if (n > 0) {
        g_game_pid = pids[0];
        g_launch_grace_until_ms = 0;
        zc_patcher_app_set_game_running(true, (int)pids[0]);
        if (is_startup) {
            char msg[160];
            snprintf(msg, sizeof(msg), "[GAME] Active Zuma.exe process detected (PID %d).", (int)pids[0]);
            zc_patcher_app_log(msg);
        }
    } else if (g_launch_pid > 0 && now_ms < g_launch_grace_until_ms && is_pid_alive_non_zombie(g_launch_pid)) {
        zc_patcher_app_set_game_running(true, (int)g_launch_pid);
    } else {
        g_game_pid = 0;
        g_launch_pid = 0;
        g_launch_grace_until_ms = 0;
        zc_patcher_app_set_game_running(false, 0);
    }
}

static bool terminate_all_running_zuma_for_dir(const char *dir_path, bool *out_perm_denied) {
    if (out_perm_denied) *out_perm_denied = false;
    pid_t pids[16];
    int cnt = 0;
    pid_t found[16];
    int nf = find_running_zuma_pids_for_dir(dir_path, found, 16);
    for (int i = 0; i < nf; ++i) {
        add_unique_pid(found[i], pids, &cnt, 16);
    }
    if (g_game_pid > 1 && is_pid_alive_non_zombie(g_game_pid)) {
        add_unique_pid(g_game_pid, pids, &cnt, 16);
    }
    if (g_launch_pid > 1 && is_pid_alive_non_zombie(g_launch_pid)) {
        add_unique_pid(g_launch_pid, pids, &cnt, 16);
    }
    if (cnt == 0) {
        poll_running_game_status(true, false);
        return true;
    }

    bool denied = false;
    for (int i = 0; i < cnt; ++i) {
        if (kill(pids[i], SIGTERM) != 0 && errno == EPERM) {
            denied = true;
        }
    }

    if (!denied) {
        bool any_alive = false;
        for (int step = 0; step < 80; ++step) {
            any_alive = false;
            for (int i = 0; i < cnt; ++i) {
                waitpid(pids[i], NULL, WNOHANG);
                if (is_pid_alive_non_zombie(pids[i])) {
                    any_alive = true;
                }
            }
            if (!any_alive) break;
            usleep(25000);
        }

        if (any_alive) {
            for (int i = 0; i < cnt; ++i) {
                if (is_pid_alive_non_zombie(pids[i])) {
                    if (kill(pids[i], SIGKILL) != 0 && errno == EPERM) {
                        denied = true;
                    }
                }
            }
            for (int step = 0; step < 20; ++step) {
                any_alive = false;
                for (int i = 0; i < cnt; ++i) {
                    waitpid(pids[i], NULL, WNOHANG);
                    if (is_pid_alive_non_zombie(pids[i])) {
                        any_alive = true;
                    }
                }
                if (!any_alive) break;
                usleep(25000);
            }
        }
        if (out_perm_denied) *out_perm_denied = denied;
        if (!any_alive) {
            g_game_pid = 0;
            g_launch_pid = 0;
            g_launch_grace_until_ms = 0;
            poll_running_game_status(true, false);
            return true;
        }
        poll_running_game_status(true, false);
        return false;
    }

    if (out_perm_denied) *out_perm_denied = true;
    poll_running_game_status(true, false);
    return false;
}

static bool terminate_active_game_if_running(const char *action_tag, bool *out_need_elevated_kill) {
    if (out_need_elevated_kill) *out_need_elevated_kill = false;
    char dir_path[512] = {0};
    zc_patcher_app_get_patch_params(dir_path, sizeof(dir_path), NULL, NULL, NULL, NULL, NULL, NULL);
    poll_running_game_status(true, false);
    if (g_game_pid <= 0 && g_launch_pid <= 0) return true;

    char msg[160];
    snprintf(msg, sizeof(msg), "[%s] Terminating active Zuma process (PID %d)...",
             action_tag, (int)(g_game_pid > 0 ? g_game_pid : g_launch_pid));
    zc_patcher_app_log(msg);
    bool denied = false;
    if (terminate_all_running_zuma_for_dir(dir_path, &denied)) {
        return true;
    }
    if (denied && geteuid() != 0) {
        if (out_need_elevated_kill) *out_need_elevated_kill = true;
        zc_patcher_app_log("[ROOT] Active Zuma process is running as Root; will terminate via elevated worker.");
        return false;
    }
    return false;
}

static void cb_start_patch(void) {
    bool need_elevated_kill = false;
    if (!terminate_active_game_if_running("PATCH", &need_elevated_kill) && !need_elevated_kill) {
        zc_patcher_app_log("[ERROR] Could not terminate active Zuma process. Close it manually and retry.");
        return;
    }
    pthread_t th;
    if (pthread_create(&th, NULL, patch_worker_main, (void *)(uintptr_t)(need_elevated_kill ? 1 : 0)) == 0) {
        pthread_detach(th);
    }
}

static void cb_start_restore(void) {
    bool need_elevated_kill = false;
    if (!terminate_active_game_if_running("RESTORE", &need_elevated_kill) && !need_elevated_kill) {
        zc_patcher_app_log("[ERROR] Could not terminate active Zuma process. Close it manually and retry.");
        return;
    }
    pthread_t th;
    if (pthread_create(&th, NULL, restore_worker_main, (void *)(uintptr_t)(need_elevated_kill ? 1 : 0)) == 0) {
        pthread_detach(th);
    }
}

typedef struct {
    char target_bin[1280];
    char dir_path[512];
    bool is_appimage;
} ElevatedLaunchArgs;

static void *elevated_launch_worker_main(void *arg) {
    ElevatedLaunchArgs *la = (ElevatedLaunchArgs *)arg;
    if (!la) return NULL;

    char pkexec_bin[1024] = {0};
    if (!find_in_path("pkexec", pkexec_bin, sizeof(pkexec_bin))) {
        zc_patcher_app_log("[ERROR] Root elevator (pkexec) not found. Launch ZuCompleluxe with sudo to run the game from this folder.");
        free(la);
        return NULL;
    }

    const char *disp = getenv("DISPLAY");
    const char *xauth = getenv("XAUTHORITY");
    const char *xdg_rt = getenv("XDG_RUNTIME_DIR");
    const char *pulse = getenv("PULSE_SERVER");

    char env_disp[256] = {0}, env_xauth[512] = {0}, env_xdg[256] = {0}, env_pulse[256] = {0};
    const char *av[16];
    int ai = 0;
    av[ai++] = pkexec_bin;
    av[ai++] = "/usr/bin/env";
    if (disp && disp[0]) { snprintf(env_disp, sizeof(env_disp), "DISPLAY=%s", disp); av[ai++] = env_disp; }
    if (xauth && xauth[0]) { snprintf(env_xauth, sizeof(env_xauth), "XAUTHORITY=%s", xauth); av[ai++] = env_xauth; }
    if (xdg_rt && xdg_rt[0]) { snprintf(env_xdg, sizeof(env_xdg), "XDG_RUNTIME_DIR=%s", xdg_rt); av[ai++] = env_xdg; }
    if (pulse && pulse[0]) { snprintf(env_pulse, sizeof(env_pulse), "PULSE_SERVER=%s", pulse); av[ai++] = env_pulse; }
    if (la->is_appimage) av[ai++] = "APPIMAGE_EXTRACT_AND_RUN=1";
    av[ai++] = la->target_bin;
    av[ai++] = la->dir_path;
    av[ai] = NULL;

    __atomic_add_fetch(&g_elev_open, 1, __ATOMIC_ACQ_REL);
    pid_t pid = fork();
    if (pid == 0) {
        unsetenv("LD_LIBRARY_PATH");
        unsetenv("APPIMAGE");
        unsetenv("APPDIR");
        unsetenv("ZC_APPDIR");
        execv(pkexec_bin, (char *const *)av);
        _exit(127);
    }
    if (pid > 0) {
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        __atomic_sub_fetch(&g_elev_open, 1, __ATOMIC_ACQ_REL);
        int code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        if (code == 126 || code == 127) {
            zc_patcher_app_log("[ERROR] Root privileges were not granted (authentication cancelled). Failed to launch game.");
        } else if (code != 0) {
            char msg[200];
            snprintf(msg, sizeof(msg), "[GAME] Elevated game process exited (code %d).", code);
            zc_patcher_app_log(msg);
        }
    } else {
        __atomic_sub_fetch(&g_elev_open, 1, __ATOMIC_ACQ_REL);
    }
    free(la);
    return NULL;
}

static void cb_launch_game(void) {
    poll_running_game_status(true, false);
    if (g_game_pid > 0) {
        kill(g_game_pid, SIGUSR1);
        char msg[160];
        snprintf(msg, sizeof(msg), "[GAME] Zuma Deluxe is already running (PID %d).", (int)g_game_pid);
        zc_patcher_app_log(msg);
        return;
    }

    char dir_path[512] = {0};
    char app_name[128] = {0};
    zc_patcher_app_get_patch_params(dir_path, sizeof(dir_path), NULL, NULL, NULL, NULL, NULL, NULL);
    zc_patcher_app_get_app_name(app_name, sizeof(app_name));
    char exe_probe[1152] = {0};
    if (!dir_path[0] || !find_ci_file(dir_path, "Zuma.exe", exe_probe, sizeof(exe_probe))) {
        zc_patcher_app_log("[ERROR] Cannot launch: Zuma.exe not found in selected folder.");
        zc_patcher_app_set_status(3, "Zuma.exe not found");
        return;
    }

#if defined(__APPLE__)
    char appimg_cand[1280] = {0};
    const char *launch_appimg = NULL;
    (void)appimg_cand;
#else
    char appimg_cand[1280] = {0};
    const char *launch_appimg = NULL;
    if (zc_linux_resolve_game_appimage(dir_path, app_name, appimg_cand, sizeof(appimg_cand))) {
        launch_appimg = appimg_cand;
    }
#endif

    char runner_bin[1152];
    snprintf(runner_bin, sizeof(runner_bin), "%s/zucompleluxe-runner", g_self_dir);

    int perr = 0;
    bool dir_writable = check_dir_writable_for_ops(dir_path, &perr);
    if (geteuid() != 0 &&
        ((!dir_writable && (perr == EACCES || perr == EPERM)) ||
         (launch_appimg && access(launch_appimg, X_OK) != 0 && errno == EACCES))) {
        zc_patcher_app_log("[ROOT] Target folder requires Root privileges to launch cleanly.");
        zc_patcher_app_log("[ROOT] Requesting Linux Root permission (pkexec) to launch game...");
        ElevatedLaunchArgs *la = (ElevatedLaunchArgs *)calloc(1, sizeof(*la));
        if (la) {
            snprintf(la->target_bin, sizeof(la->target_bin), "%s",
                     launch_appimg ? launch_appimg : (reg_exists(runner_bin) ? runner_bin : "zucompleluxe-runner"));
            snprintf(la->dir_path, sizeof(la->dir_path), "%s", dir_path);
            la->is_appimage = (launch_appimg != NULL);
            pthread_t th;
            if (pthread_create(&th, NULL, elevated_launch_worker_main, la) == 0) {
                pthread_detach(th);
                if (zc_patcher_app_get_minimize_on_launch() && g_win) {
                    SDL_MinimizeWindow(g_win);
                }
            } else {
                free(la);
            }
        }
        return;
    }

    int fuse_ok = (access("/dev/fuse", R_OK | W_OK) == 0);
    pid_t pid = fork();
    if (pid == 0) {
        if (launch_appimg) {
            if (!fuse_ok) setenv("APPIMAGE_EXTRACT_AND_RUN", "1", 1);
            const char *argv[] = { launch_appimg, dir_path, NULL };
            execv(launch_appimg, (char *const *)argv);
        } else {
            const char *argv[] = {
                reg_exists(runner_bin) ? runner_bin : "zucompleluxe-runner",
                dir_path,
                NULL
            };
            execvp(argv[0], (char *const *)argv);
        }
        _exit(127);
    }
    if (pid > 0) {
        g_launch_pid = pid;
        g_game_pid = pid;
        g_launch_grace_until_ms = now_ms_monotonic() + 4000u;
        zc_patcher_app_set_game_running(true, (int)pid);
        const char *bname = launch_appimg ? strrchr(launch_appimg, '/') : NULL;
        char msg[640];
        snprintf(msg, sizeof(msg), "[GAME] Launched %s (PID %d, folder: %s).",
                 launch_appimg ? (bname ? bname + 1 : launch_appimg) : "zucompleluxe-runner",
                 (int)pid, dir_path);
        zc_patcher_app_log(msg);
        if (zc_patcher_app_get_minimize_on_launch() && g_win) {
            SDL_MinimizeWindow(g_win);
        }
    }
}

static void *quit_game_worker_main(void *arg) {
    char *dir_copy = (char *)arg;
    const char *d = dir_copy ? dir_copy : "";
    zc_patcher_app_log("[GAME] Stopping active Zuma.exe process...");
    bool perm_denied = false;
    if (terminate_all_running_zuma_for_dir(d, &perm_denied)) {
        zc_patcher_app_log("[SUCCESS] Zuma Deluxe process terminated.");
    } else if (perm_denied && geteuid() != 0) {
        const char *sub_argv[] = { "kill-game", d };
        if (run_elevated_patcher("stop game", sub_argv, 2)) {
            zc_patcher_app_log("[SUCCESS] Zuma Deluxe process terminated with Root privileges.");
        } else {
            zc_patcher_app_log("[ERROR] Failed to terminate active Zuma.exe process.");
        }
        poll_running_game_status(true, false);
    } else {
        zc_patcher_app_log("[ERROR] Failed to terminate active Zuma.exe process.");
    }
    free(dir_copy);
    __atomic_store_n(&g_quit_game_busy, 0, __ATOMIC_RELEASE);
    return NULL;
}

static void cb_quit_game(void) {
    if (__atomic_exchange_n(&g_quit_game_busy, 1, __ATOMIC_ACQ_REL) != 0) {
        return;
    }
    char dir_path[512] = {0};
    zc_patcher_app_get_patch_params(dir_path, sizeof(dir_path), NULL, NULL, NULL, NULL, NULL, NULL);
    char *dir_copy = strdup(dir_path);
    pthread_t th;
    if (pthread_create(&th, NULL, quit_game_worker_main, dir_copy) == 0) {
        pthread_detach(th);
    } else {
        free(dir_copy);
        __atomic_store_n(&g_quit_game_busy, 0, __ATOMIC_RELEASE);
    }
}

static void cb_open_url(const char *url) {
    spawn_url(url);
}

static void cb_exit_app(void) {
    g_running = 0;
}

static void cb_copy_text(const char *text, const char *toast_msg) {
    if (text) SDL_SetClipboardText(text);
    if (toast_msg && toast_msg[0]) {
        zc_patcher_app_log(toast_msg);
    }
}

static void cb_check_updates(bool is_manual) {
#if defined(__APPLE__)
    zc_macos_updater_check_async(is_manual);
#else
    zc_linux_updater_check_async(is_manual);
#endif
}

static void cb_download_update(int provider, const char *download_url, const char *asset_name) {
#if defined(__APPLE__)
    zc_macos_updater_download_async(provider, download_url, asset_name, cb_exit_app);
#else
    zc_linux_updater_download_async(provider, download_url, asset_name, cb_exit_app);
#endif
}

static int detect_system_dark_hint(void) {
#if defined(__APPLE__)
    return zc_macos_is_dark_mode() ? 1 : 0;
#else
    const char *gtk = getenv("GTK_THEME");
    if (gtk && (strcasestr(gtk, "dark") != NULL)) return 1;
    FILE *pp = popen("gsettings get org.gnome.desktop.interface color-scheme 2>/dev/null", "r");
    if (pp) {
        char out[128] = {0};
        if (fgets(out, sizeof(out), pp) != NULL) {
            pclose(pp);
            if (strstr(out, "prefer-dark") != NULL) return 1;
            if (strstr(out, "prefer-light") != NULL) return 0;
        } else {
            pclose(pp);
        }
    }
    return 1; /* Dark default matching Windows ZuCompleluxe */
#endif
}

int main(int argc, char **argv) {
#if defined(__GLIBC__)
    mallopt(M_ARENA_MAX, 2);
    mallopt(M_TRIM_THRESHOLD, 128 * 1024);
#endif
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("ZuCompleluxe Native " ZC_PLATFORM_NAME " Patcher GUI (%s)\n", ZC_EDITION_NAME);
            printf("Usage: %s [<initial_game_dir>]\n", argv[0]);
            return 0;
        }
        if (strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-v") == 0) {
            printf("%s\n", ZC_EDITION_NAME);
            return 0;
        }
    }

    resolve_self_dir();
    resolve_assets_dir();

    char user_state_dir[1152];
#if defined(__APPLE__)
    if (!zc_macos_get_config_dir(user_state_dir, sizeof(user_state_dir))) {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            snprintf(user_state_dir, sizeof(user_state_dir), "%s/Library/Application Support/ZuCompleluxe", home);
        } else {
            snprintf(user_state_dir, sizeof(user_state_dir), "/tmp/ZuCompleluxe");
        }
    }
#else
    const char *xdg_cfg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    if (xdg_cfg && xdg_cfg[0]) {
        snprintf(user_state_dir, sizeof(user_state_dir), "%s/ZuCompleluxe", xdg_cfg);
    } else if (home && home[0]) {
        snprintf(user_state_dir, sizeof(user_state_dir), "%s/.config/ZuCompleluxe", home);
    } else {
        snprintf(user_state_dir, sizeof(user_state_dir), "/tmp/ZuCompleluxe");
    }
#endif
    mkdir_p(user_state_dir);

    if (!acquire_gui_single_instance_lock(user_state_dir)) {
        return 0;
    }

    char cfg_dir[1152] = {0};
    {
        char launch_dir[1024] = {0};
        resolve_launch_app_dir(launch_dir, sizeof(launch_dir));
        bool portable_ok = false;
        if (launch_dir[0] && access(launch_dir, W_OK | X_OK) == 0) {
            char probe[1280];
            snprintf(probe, sizeof(probe), "%s/.zc_cfg_probe_%d", launch_dir, (int)getpid());
            int pfd = open(probe, O_CREAT | O_EXCL | O_WRONLY, 0600);
            if (pfd >= 0) {
                close(pfd);
                unlink(probe);
                portable_ok = true;
                char prop_d[1280] = {0};
                if (find_ci_file(launch_dir, "properties", prop_d, sizeof(prop_d))) {
                    char ini_f[1280] = {0};
                    if (find_ci_file(prop_d, "zucomplexconf.ini", ini_f, sizeof(ini_f)) &&
                        access(ini_f, W_OK) != 0) {
                        portable_ok = false;
                    }
                }
            }
        }
        snprintf(cfg_dir, sizeof(cfg_dir), "%s", portable_ok ? launch_dir : user_state_dir);
    }

    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "[ERROR] SDL_Init failed: %s\n", SDL_GetError());
        if (g_gui_lock_fd >= 0) { close(g_gui_lock_fd); g_gui_lock_fd = -1; }
        return 1;
    }

#if defined(__APPLE__)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#endif
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    const bool is_lite = (ZUCOMPLELUXE_EDITION_LITE != 0);
    int init_win_w = 780;
    int init_win_h = 756;
    const char *env_winsize = getenv("ZC_WINDOW_SIZE");
    if (env_winsize && env_winsize[0]) {
        int ew = 0, eh = 0;
        if (sscanf(env_winsize, "%dx%d", &ew, &eh) == 2 && ew >= 640 && eh >= 628) {
            init_win_w = ew;
            init_win_h = eh;
        }
    }
    Uint32 win_flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_SHOWN;
    g_win = SDL_CreateWindow(
        is_lite ? "ZuCompleluxe Lite" : "ZuCompleluxe",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        init_win_w, init_win_h, win_flags);
    if (!g_win) {
        fprintf(stderr, "[ERROR] SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 2;
    }
    SDL_SetWindowMinimumSize(g_win, 640, 628);
    setup_patcher_icon(g_win, is_lite);

    SDL_GLContext gl_ctx = SDL_GL_CreateContext(g_win);
    if (!gl_ctx) {
        /* Fallback to desktop GL 2.1 compatibility context if GLES2 ES profile unavailable */
        SDL_DestroyWindow(g_win);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
        g_win = SDL_CreateWindow(
            is_lite ? "ZuCompleluxe Lite" : "ZuCompleluxe",
            SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
            init_win_w, init_win_h, win_flags);
        SDL_SetWindowMinimumSize(g_win, 640, 628);
        setup_patcher_icon(g_win, is_lite);
        gl_ctx = g_win ? SDL_GL_CreateContext(g_win) : NULL;
    }
    if (!gl_ctx) {
        fprintf(stderr, "[ERROR] SDL_GL_CreateContext failed: %s\n", SDL_GetError());
        if (g_win) SDL_DestroyWindow(g_win);
        SDL_Quit();
        return 3;
    }
    SDL_GL_SetSwapInterval(1);

    if (!zc_clay_gles_init_sdl(g_win, gl_ctx)) {
        fprintf(stderr, "[ERROR] zc_clay_gles_init_sdl failed\n");
        SDL_GL_DeleteContext(gl_ctx);
        SDL_DestroyWindow(g_win);
        SDL_Quit();
        return 4;
    }

    if (zc_font_atlas_init_ft(NULL) != 0) {
        fprintf(stderr, "[WARN] FreeType2 font atlas load failed; fallback font sizing active\n");
    }

    char def_dir[1024] = {0};
    bool has_cli_dir = false;
    bool cli_auto_repatch = false;
    const char *cli_dir_arg = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--auto-repatch") == 0) {
            cli_auto_repatch = true;
        } else if (!cli_dir_arg && argv[i][0] != '-' && dir_exists_p(argv[i])) {
            cli_dir_arg = argv[i];
        }
    }
    if (cli_dir_arg) {
        canonicalize_dir(cli_dir_arg, def_dir, sizeof(def_dir));
        has_cli_dir = true;
    } else {
        char app_dir[1024] = {0};
        char cwd_dir[1024] = {0};
        char app_parent[1024] = {0};
        char probe[1280];
        resolve_launch_app_dir(app_dir, sizeof(app_dir));
        if (getcwd(cwd_dir, sizeof(cwd_dir))) {
            canonicalize_dir(cwd_dir, cwd_dir, sizeof(cwd_dir));
        }
        if (app_dir[0]) {
            canonicalize_parent_dir(app_dir, app_parent, sizeof(app_parent));
        }

        if (app_dir[0] && find_ci_file(app_dir, "Zuma.exe", probe, sizeof(probe))) {
            snprintf(def_dir, sizeof(def_dir), "%s", app_dir);
        } else if (cwd_dir[0] && find_ci_file(cwd_dir, "Zuma.exe", probe, sizeof(probe))) {
            snprintf(def_dir, sizeof(def_dir), "%s", cwd_dir);
        } else if (app_parent[0] && find_ci_file(app_parent, "Zuma.exe", probe, sizeof(probe))) {
            snprintf(def_dir, sizeof(def_dir), "%s", app_parent);
        } else if (app_dir[0] && dir_exists_p(app_dir)) {
            snprintf(def_dir, sizeof(def_dir), "%s", app_dir);
        } else if (cwd_dir[0] && dir_exists_p(cwd_dir)) {
            snprintf(def_dir, sizeof(def_dir), "%s", cwd_dir);
        } else {
            snprintf(def_dir, sizeof(def_dir), ".");
        }
    }

#if defined(__APPLE__)
    zc_macos_updater_cleanup_residuals(argv[0]);
#else
    zc_linux_updater_cleanup_residuals(argv[0]);
#endif

    zc_patcher_host_cbs_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_browse_folder        = cb_browse_folder;
    cbs.on_start_patch          = cb_start_patch;
    cbs.on_start_restore        = cb_start_restore;
    cbs.on_launch_game          = cb_launch_game;
    cbs.on_quit_game            = cb_quit_game;
    cbs.on_open_url             = cb_open_url;
    cbs.on_exit_app             = cb_exit_app;
    cbs.on_copy_text            = cb_copy_text;
    cbs.on_check_updates        = cb_check_updates;
    cbs.on_download_update      = cb_download_update;
    /* Leave on_request_text_edit = NULL so built-in Clay ZC_MODAL_TEXT_EDIT works everywhere */

    zc_patcher_app_init(is_lite, cfg_dir, def_dir, &cbs);
    if (has_cli_dir) {
        char cur_dir[1024] = {0};
        zc_patcher_app_get_patch_params(cur_dir, sizeof(cur_dir), NULL, NULL, NULL, NULL, NULL, NULL);
        if (strcmp(cur_dir, def_dir) != 0) {
            zc_patcher_app_set_folder(def_dir);
        }
    }
    poll_running_game_status(true, true);
    zc_patcher_app_set_permissions(true, true);
    zc_patcher_app_set_system_dark(detect_system_dark_hint() != 0);
#if defined(__APPLE__)
    zc_macos_updater_set_conf_dir(cfg_dir);
    zc_macos_updater_init(user_state_dir, is_lite, "v0.9.0.1");
    zc_macos_updater_set_host_cbs(cb_open_url, cb_copy_text, cb_exit_app);
    if (g_game_pid <= 0 && zc_patcher_app_consume_auto_repatch(cli_auto_repatch, "v0.9.0.1")) {
        cb_start_patch();
    }
    if (zc_patcher_app_get_auto_update_mode() > 0) {
        zc_macos_updater_check_async(false);
    }
#else
    zc_linux_updater_set_conf_dir(cfg_dir);
    zc_linux_updater_init(user_state_dir, is_lite, "v0.9.0.1");
    zc_linux_updater_set_host_cbs(cb_open_url, cb_copy_text, cb_exit_app);
    if (g_game_pid <= 0 && zc_patcher_app_consume_auto_repatch(cli_auto_repatch, "v0.9.0.1")) {
        cb_start_patch();
    }
    if (zc_patcher_app_get_auto_update_mode() > 0) {
        zc_linux_updater_check_async(false);
    }
#endif

    SDL_StartTextInput();
    Uint64 prev_ticks = SDL_GetPerformanceCounter();
    double freq = (double)SDL_GetPerformanceFrequency();
    bool left_down = false;

    while (g_running) {
        if (g_raise_requested) {
            g_raise_requested = 0;
            if (g_modal_win) {
                SDL_RaiseWindow(g_modal_win);
            } else {
                SDL_RestoreWindow(g_win);
                SDL_ShowWindow(g_win);
                SDL_RaiseWindow(g_win);
            }
        }

        Uint32 main_id = SDL_GetWindowID(g_win);
        Uint32 modal_id = g_modal_win ? SDL_GetWindowID(g_modal_win) : 0;
        float main_sx = 1.0f, main_sy = 1.0f;
        float modal_sx = 1.0f, modal_sy = 1.0f;
        compute_window_scale(g_win, &main_sx, &main_sy);
        if (g_modal_win) compute_window_scale(g_modal_win, &modal_sx, &modal_sy);

        bool browse_modal = (__atomic_load_n(&g_browse_open, __ATOMIC_ACQUIRE) != 0);
        if (browse_modal) {
            left_down = false;
        }

        bool active_work = (__atomic_load_n(&g_worker_busy, __ATOMIC_ACQUIRE) > 0) ||
                           browse_modal ||
                           (__atomic_load_n(&g_elev_open, __ATOMIC_ACQUIRE) > 0) ||
                           (__atomic_load_n(&g_quit_game_busy, __ATOMIC_ACQUIRE) != 0) ||
                           zc_patcher_app_is_text_edit_active() ||
                           zc_patcher_app_is_inline_wh_editing();
        bool anim_tick = zc_patcher_app_needs_anim_tick();
        if (zc_patcher_app_consume_dirty()) {
            g_main_win_dirty = true;
            if (g_modal_win) g_modal_win_dirty = true;
        }

        Uint32 wf = SDL_GetWindowFlags(g_win);
        bool bg_idle = !g_modal_win && !active_work && !anim_tick && !left_down &&
                       !g_main_win_dirty && g_main_warmup_frames <= 0 &&
                       ((wf & SDL_WINDOW_MINIMIZED) || !(wf & SDL_WINDOW_INPUT_FOCUS));

        SDL_Event ev;
        bool have_ev = false;
        if (bg_idle) {
            if (!SDL_WaitEventTimeout(&ev, 200)) {
                poll_running_game_status(false, false);
                if (zc_patcher_app_consume_dirty()) g_main_win_dirty = true;
                if (!g_main_win_dirty) continue;
            } else {
                have_ev = true;
                g_main_win_dirty = true;
            }
        } else {
            have_ev = (SDL_PollEvent(&ev) != 0);
            if (!have_ev && !left_down && !anim_tick && !g_main_win_dirty &&
                !(g_modal_win && g_modal_win_dirty) &&
                g_main_warmup_frames <= 0 && g_modal_warmup_frames <= 0) {
                if (!SDL_WaitEventTimeout(&ev, active_work ? 33 : 200)) {
                    poll_running_game_status(false, false);
                    if (zc_patcher_app_consume_dirty()) {
                        g_main_win_dirty = true;
                        if (g_modal_win) g_modal_win_dirty = true;
                    }
                    anim_tick = zc_patcher_app_needs_anim_tick();
                    if (!anim_tick && !g_main_win_dirty && !(g_modal_win && g_modal_win_dirty)) {
                        continue;
                    }
                } else {
                    have_ev = true;
                }
            }
        }

        while (have_ev) {
            if (browse_modal && ev.type != SDL_QUIT && ev.type != SDL_WINDOWEVENT) {
                have_ev = (SDL_PollEvent(&ev) != 0);
                continue;
            }
            if (g_modal_win) g_modal_win_dirty = true;
            else             g_main_win_dirty = true;
            switch (ev.type) {
                case SDL_QUIT:
                    if (!g_modal_win) {
                        g_running = 0;
                    }
                    break;
                case SDL_WINDOWEVENT:
                    if (ev.window.event == SDL_WINDOWEVENT_CLOSE) {
                        if (g_modal_win && ev.window.windowID == modal_id) {
                            left_down = false;
                            zc_patcher_app_on_back_pressed();
                        } else if (ev.window.windowID == main_id) {
                            if (g_modal_win) {
                                SDL_RaiseWindow(g_modal_win);
                            } else {
                                g_running = 0;
                            }
                        }
                    } else if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                               ev.window.event == SDL_WINDOWEVENT_RESIZED ||
                               ev.window.event == SDL_WINDOWEVENT_MAXIMIZED ||
                               ev.window.event == SDL_WINDOWEVENT_RESTORED ||
                               ev.window.event == SDL_WINDOWEVENT_EXPOSED ||
                               ev.window.event == SDL_WINDOWEVENT_SHOWN) {
                        if (ev.window.windowID == main_id) {
                            g_main_win_dirty = true;
                            if (g_main_warmup_frames < 2) g_main_warmup_frames = 2;
                            if (!g_modal_win) {
                                int ndw = 860, ndh = 740, nww = 860, nwh = 740;
                                SDL_GL_GetDrawableSize(g_win, &ndw, &ndh);
                                SDL_GetWindowSize(g_win, &nww, &nwh);
                                float dens = (nww > 0 && ndw > 0) ? ((float)ndw / (float)nww) : 1.0f;
                                zc_clay_gles_resize(ndw, ndh, dens);
                            }
                        } else if (g_modal_win && ev.window.windowID == modal_id) {
                            g_modal_win_dirty = true;
                            if (g_modal_warmup_frames < 2) g_modal_warmup_frames = 2;
                            int ndw = 480, ndh = 220, nww = 480, nwh = 220;
                            SDL_GL_GetDrawableSize(g_modal_win, &ndw, &ndh);
                            SDL_GetWindowSize(g_modal_win, &nww, &nwh);
                            float dens = (nww > 0 && ndw > 0) ? ((float)ndw / (float)nww) : 1.0f;
                            zc_clay_gles_resize(ndw, ndh, dens);
                        }
                    } else if (ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                        left_down = false;
                    }
                    break;
                case SDL_MOUSEMOTION: {
                    if (g_modal_win) {
                        if (ev.motion.windowID != modal_id) break;
                        float fx = (float)ev.motion.x * modal_sx;
                        float fy = (float)ev.motion.y * modal_sy;
                        if (left_down) zc_patcher_app_on_touch(2, fx, fy);
                        else           zc_patcher_app_on_mouse_move(fx, fy);
                    } else {
                        float fx = (float)ev.motion.x * main_sx;
                        float fy = (float)ev.motion.y * main_sy;
                        if (left_down) zc_patcher_app_on_touch(2, fx, fy);
                        else           zc_patcher_app_on_mouse_move(fx, fy);
                    }
                    break;
                }
                case SDL_MOUSEBUTTONDOWN:
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        if (g_modal_win) {
                            if (ev.button.windowID != modal_id) {
                                SDL_RaiseWindow(g_modal_win);
                                break;
                            }
                            left_down = true;
                            zc_patcher_app_on_touch(0,
                                                    (float)ev.button.x * modal_sx,
                                                    (float)ev.button.y * modal_sy);
                        } else {
                            left_down = true;
                            zc_patcher_app_on_touch(0,
                                                    (float)ev.button.x * main_sx,
                                                    (float)ev.button.y * main_sy);
                        }
                    }
                    break;
                case SDL_MOUSEBUTTONUP:
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        left_down = false;
                        if (g_modal_win) {
                            if (ev.button.windowID != modal_id) break;
                            zc_patcher_app_on_touch(1,
                                                    (float)ev.button.x * modal_sx,
                                                    (float)ev.button.y * modal_sy);
                        } else {
                            zc_patcher_app_on_touch(1,
                                                    (float)ev.button.x * main_sx,
                                                    (float)ev.button.y * main_sy);
                        }
                    }
                    break;
                case SDL_MOUSEWHEEL: {
                    if (g_modal_win && ev.wheel.windowID != modal_id) break;
                    int mx = 0, my = 0;
                    SDL_GetMouseState(&mx, &my);
                    float sx = g_modal_win ? modal_sx : main_sx;
                    float sy = g_modal_win ? modal_sy : main_sy;
                    float wx = (float)ev.wheel.x;
                    float wy = (float)ev.wheel.y;
                    if (ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
                        wx = -wx;
                        wy = -wy;
                    }
                    if ((SDL_GetModState() & KMOD_SHIFT) != 0 && wx == 0.0f && wy != 0.0f) {
                        wx = -wy;
                        wy = 0.0f;
                    }
                    zc_patcher_app_on_scroll((float)mx * sx, (float)my * sy, wx, wy);
                    break;
                }
                case SDL_TEXTINPUT:
                    if (zc_patcher_app_is_text_edit_active() || zc_patcher_app_is_inline_wh_editing()) {
                        zc_patcher_app_on_text_input(ev.text.text);
                    }
                    break;
                case SDL_KEYDOWN: {
                    SDL_Keycode sym = ev.key.keysym.sym;
                    Uint16 mod = ev.key.keysym.mod;
                    bool ctrl = (mod & KMOD_CTRL) != 0;
                    bool shift = (mod & KMOD_SHIFT) != 0;
                    if (zc_patcher_app_is_text_edit_active() || zc_patcher_app_is_inline_wh_editing()) {
                        if (sym == SDLK_BACKSPACE) zc_patcher_app_on_text_key(1);
                        else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) zc_patcher_app_on_text_key(2);
                        else if (sym == SDLK_ESCAPE) zc_patcher_app_on_text_key(3);
                        else if (sym == SDLK_TAB) zc_patcher_app_on_text_key(5);
                        else if (ctrl && sym == SDLK_u) zc_patcher_app_on_text_key(4);
                        else if (ctrl && sym == SDLK_v) {
                            char *clip = SDL_GetClipboardText();
                            if (clip) {
                                zc_patcher_app_on_text_input(clip);
                                SDL_free(clip);
                            }
                        }
                        break;
                    }
                    if (sym == SDLK_ESCAPE) {
                        zc_patcher_app_on_back_pressed();
                    } else if (!g_modal_win) {
                        if (ctrl && shift && sym == SDLK_p) {
                            zc_patcher_app_on_shortcut(7);
                        } else if (ctrl && sym == SDLK_o) {
                            zc_patcher_app_on_shortcut(1);
                        } else if (ctrl && sym == SDLK_p) {
                            zc_patcher_app_on_shortcut(2);
                        } else if (ctrl && sym == SDLK_r) {
                            zc_patcher_app_on_shortcut(3);
                        } else if (ctrl && sym == SDLK_l) {
                            zc_patcher_app_on_shortcut(4);
                        } else if (ctrl && sym == SDLK_t) {
                            zc_patcher_app_on_shortcut(5);
                        } else if (ctrl && sym == SDLK_COMMA) {
                            zc_patcher_app_on_shortcut(6);
                        } else if (ctrl && sym == SDLK_h) {
                            zc_patcher_app_on_shortcut(8);
                        }
                    }
                    break;
                }
                default: break;
            }
            have_ev = (SDL_PollEvent(&ev) != 0);
        }

        bool browse_just_closed = false;
        bool do_apply_browse = false;
        bool do_inline_browse = false;
        char picked_copy[1024] = {0};
        char fallback_copy[512] = {0};
        pthread_mutex_lock(&g_browse_mtx);
        if (g_browse_done) {
            g_browse_done = false;
            browse_just_closed = true;
            do_apply_browse = (g_browse_picked[0] != '\0');
            do_inline_browse = g_browse_need_inline;
            if (do_apply_browse) snprintf(picked_copy, sizeof(picked_copy), "%s", g_browse_picked);
            if (do_inline_browse) snprintf(fallback_copy, sizeof(fallback_copy), "%s", g_browse_fallback_cur);
            g_browse_picked[0] = '\0';
            g_browse_need_inline = false;
        }
        pthread_mutex_unlock(&g_browse_mtx);

        if (do_apply_browse) {
            zc_patcher_app_set_folder(picked_copy);
            poll_running_game_status(true, false);
        } else if (do_inline_browse) {
            zc_patcher_app_begin_inline_text_edit(ZC_TEXT_TARGET_DIR, "Game Folder Path", fallback_copy, false);
        }
        if (browse_just_closed && g_win && !g_modal_win) {
            SDL_RaiseWindow(g_win);
        }

        poll_running_game_status(false, false);

        bool beep_warn = false;
        if (zc_patcher_app_consume_pending_beep(&beep_warn)) {
            play_alert_sound(beep_warn);
        }

        int ctype = zc_patcher_app_get_cursor_type();
        if (ctype != g_last_cursor_type && ctype >= 0 && ctype <= 2) {
            SDL_SystemCursor scid = (ctype == 1) ? SDL_SYSTEM_CURSOR_HAND
                                  : (ctype == 2) ? SDL_SYSTEM_CURSOR_IBEAM
                                                 : SDL_SYSTEM_CURSOR_ARROW;
            if (!g_sys_cursors[ctype]) g_sys_cursors[ctype] = SDL_CreateSystemCursor(scid);
            if (g_sys_cursors[ctype]) SDL_SetCursor(g_sys_cursors[ctype]);
            g_last_cursor_type = ctype;
        }

        Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float)((double)(now - prev_ticks) / freq);
        prev_ticks = now;
        if (dt <= 0.0f || dt > 0.25f) dt = 0.016f;

        if (zc_patcher_app_consume_dirty()) {
            g_main_win_dirty = true;
            if (g_modal_win) g_modal_win_dirty = true;
        }
        anim_tick = zc_patcher_app_needs_anim_tick();

        int spec_kind = 0, spec_w = 0, spec_h = 0;
        char spec_title[128] = {0};
        bool want_modal = zc_patcher_app_get_modal_spec(&spec_kind, spec_title, sizeof(spec_title), &spec_w, &spec_h);
        if (want_modal) {
            int max_mh = get_modal_max_height(g_win);
            if (spec_h > max_mh) spec_h = max_mh;

            if (!g_modal_win || spec_kind != g_modal_kind || strcmp(spec_title, g_modal_title) != 0) {
                if (g_modal_win) {
                    destroy_modal_window();
                }
                left_down = false;
                zc_clay_gles_set_sdl_window(g_win);
                zc_patcher_app_draw_frame(dt);
                g_main_win_dirty = false;
                if (g_main_warmup_frames > 0) g_main_warmup_frames--;

                int exact_h = zc_patcher_app_measure_modal_height(spec_w, max_mh);
                if (exact_h > max_mh) exact_h = max_mh;

                int px = 0, py = 0, pw = 780, ph = 756;
                SDL_GetWindowPosition(g_win, &px, &py);
                SDL_GetWindowSize(g_win, &pw, &ph);
                int mx = px + (pw - spec_w) / 2;
                int my = py + (ph - exact_h) / 2;
                Uint32 mflags = SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN | SDL_WINDOW_ALLOW_HIGHDPI;
                g_modal_win = SDL_CreateWindow(spec_title, mx, my, spec_w, exact_h, mflags);
                if (g_modal_win) {
                    setup_patcher_icon(g_modal_win, is_lite);
                    SDL_SetWindowModalFor(g_modal_win, g_win);
                    g_modal_kind = spec_kind;
                    snprintf(g_modal_title, sizeof(g_modal_title), "%s", spec_title);
                    g_modal_w = spec_w;
                    g_modal_h = exact_h;
                    center_modal_on_parent(g_modal_win, g_win, g_modal_w, g_modal_h);
                    g_modal_positioned = true;
                    g_modal_win_dirty = true;
                    g_modal_warmup_frames = 2;
                    SDL_RaiseWindow(g_modal_win);
                    SDL_PumpEvents();
                }
            }

            if (g_modal_win) {
                if (g_main_win_dirty) {
                    zc_clay_gles_set_sdl_window(g_win);
                    zc_patcher_app_draw_frame(0.0f);
                    g_main_win_dirty = false;
                }

                if (g_modal_win_dirty || anim_tick || g_modal_warmup_frames > 0 || left_down) {
                    zc_clay_gles_set_sdl_window(g_modal_win);
                    int measured_h = 0;
                    zc_patcher_app_draw_modal_frame(dt, max_mh, &measured_h);
                    g_modal_win_dirty = false;
                    if (g_modal_warmup_frames > 0) g_modal_warmup_frames--;
                    if (measured_h >= 120 && abs(measured_h - g_modal_h) > 6) {
                        g_modal_h = measured_h;
                        SDL_SetWindowSize(g_modal_win, g_modal_w, g_modal_h);
                        zc_clay_gles_set_sdl_window(g_modal_win);
                        zc_patcher_app_draw_modal_frame(0.0f, max_mh, &measured_h);
                        g_modal_warmup_frames = 1;
                    }
                }

                if (!zc_patcher_app_get_modal_spec(NULL, NULL, 0, NULL, NULL)) {
                    left_down = false;
                    destroy_modal_window();
                    zc_clay_gles_set_sdl_window(g_win);
                    SDL_RaiseWindow(g_win);
                    zc_patcher_app_draw_frame(0.0f);
                    g_main_win_dirty = false;
                    g_main_warmup_frames = 1;
                }
            } else if (g_main_win_dirty || anim_tick || g_main_warmup_frames > 0 || left_down) {
                zc_clay_gles_set_sdl_window(g_win);
                zc_patcher_app_draw_frame(dt);
                g_main_win_dirty = false;
                if (g_main_warmup_frames > 0) g_main_warmup_frames--;
            }
        } else {
            if (g_modal_win) {
                left_down = false;
                destroy_modal_window();
                zc_clay_gles_set_sdl_window(g_win);
                SDL_RaiseWindow(g_win);
            }
            if (g_main_win_dirty || anim_tick || g_main_warmup_frames > 0 || left_down) {
                zc_clay_gles_set_sdl_window(g_win);
                zc_patcher_app_draw_frame(dt);
                g_main_win_dirty = false;
                if (g_main_warmup_frames > 0) g_main_warmup_frames--;
            }
        }
    }

    for (int i = 0; i < 3; ++i) {
        if (g_sys_cursors[i]) SDL_FreeCursor(g_sys_cursors[i]);
    }
    if (g_modal_win) {
        destroy_modal_window();
    }
    SDL_StopTextInput();
    zc_clay_gles_shutdown();
    SDL_GL_DeleteContext(gl_ctx);
    SDL_DestroyWindow(g_win);
    SDL_Quit();
    if (g_gui_lock_fd >= 0) {
        close(g_gui_lock_fd);
        g_gui_lock_fd = -1;
    }
    return 0;
}
