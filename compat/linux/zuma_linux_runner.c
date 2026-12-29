#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../android/jni/zc_audio_openmpt.h"
#include "../common/zc_edition_caps.h"
#include "../common/zc_ico_extract.h"
#include "../common/zc_platform.h"
#include "../native_runtime/zc_aot_compiler.h"
#include "../native_runtime/zc_aot_loader.h"
#include "../native_runtime/zc_elf_emit.h"
#include "../native_runtime/zc_native_blitter_inject.h"
#include "../native_runtime/zc_native_runner.h"
#if !defined(ZUCOMPLELUXE_EDITION_LITE) || !ZUCOMPLELUXE_EDITION_LITE
#include "../native_runtime/zc_native_webp_inject.h"
#endif
#include "../../src/zuma_abi.h"
#include "zuma_linux_checker_ui.h"
#include "zuma_linux_error_ui.h"

#include <SDL2/SDL.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#if defined(__GLIBC__)
#include <malloc.h>
#endif
#if defined(__x86_64__) || defined(__SSE2__)
#include <emmintrin.h>
#endif
#include <png.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__APPLE__)
#include "../macos/zc_macos_bridge.h"
#define TAG "ZuMacOSRunner"
#else
#define TAG "ZuLinuxRunner"
#endif

#if defined(__APPLE__)
static int macos_save_file_dialog(const char *suggested_name, const char *title,
                                  const char *def_ext, char *out_path, size_t out_cap, void *ud) {
    (void)ud;
    const char *home = getenv("HOME");
    return (zc_macos_save_file(home, suggested_name, title, def_ext, out_path, out_cap) == 1) ? 1 : 0;
}
#endif

static ZcNativeRunner   g_runner;
static pthread_mutex_t  g_runner_mtx = PTHREAD_MUTEX_INITIALIZER;
static volatile int     g_runner_ready = 0;
static volatile int          g_stop = 0;
static volatile sig_atomic_t g_raise_requested = 0;
static int                   g_runner_lock_fd = -1;
static volatile int          g_emu_exited = 0;
static volatile int          g_emu_exit_rc = 0;
static pthread_t             g_emu_thread;
static int                   g_emu_thread_started = 0;
static char                  g_aot_dir[1024] = {0};

static void on_sig_stop(int sig) {
    (void)sig;
    g_stop = 1;
    if (__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) {
        zc_native_runner_request_stop(&g_runner);
    }
}

static void on_sig_raise(int sig) {
    (void)sig;
    g_raise_requested = 1;
}

static int acquire_runner_single_instance_lock(const char *real_game_dir) {
    char lock_path[1280];
    const char *home = getenv("HOME");
    if (home && home[0]) {
        char d0[1152], d1[1152];
        snprintf(d0, sizeof(d0), "%s/.cache", home);
        mkdir(d0, 0755);
        snprintf(d1, sizeof(d1), "%s/.cache/ZuCompleluxe", home);
        mkdir(d1, 0755);
        snprintf(lock_path, sizeof(lock_path), "%s/zuma_runner.lock", d1);
    } else {
        snprintf(lock_path, sizeof(lock_path), "/tmp/zucompleluxe_runner_%u.lock", (unsigned)getuid());
    }

    int fd = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0) return 1; /* Fail open if filesystem prevents creating lockfile */

    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (errno == EWOULDBLOCK || errno == EAGAIN) {
            char buf[64] = {0};
            lseek(fd, 0, SEEK_SET);
            ssize_t nr = read(fd, buf, sizeof(buf) - 1);
            if (nr > 0) {
                pid_t existing_pid = (pid_t)atoi(buf);
                if (existing_pid > 1 && existing_pid != getpid() && kill(existing_pid, 0) == 0) {
                    kill(existing_pid, SIGUSR1);
                    fprintf(stderr, "[INFO] Zuma Deluxe is already running (PID %d). Focusing existing window.\n",
                            (int)existing_pid);
                } else {
                    fprintf(stderr, "[INFO] Zuma Deluxe is already running. Skipping duplicate launch.\n");
                }
            }
            close(fd);
            return 0;
        }
        close(fd);
        return 1;
    }

    g_runner_lock_fd = fd;
    if (ftruncate(fd, 0) == 0) {
        lseek(fd, 0, SEEK_SET);
        dprintf(fd, "%d\n%s\n", (int)getpid(), real_game_dir ? real_game_dir : "");
    }
    return 1;
}

/* ========================================================================= */
/* Audio Callback Bridge -> SDL2 + libopenmpt                                */
/* ========================================================================= */

static uint32_t on_music_load_file(const char *abs_path, int loop, void *ud) {
    (void)ud;
    return zc_audio_music_load_file(abs_path, loop, g_aot_dir);
}

static uint32_t on_music_load_mem(const void *data, size_t size, int loop, void *ud) {
    (void)ud;
    return zc_audio_music_load_mem(data, size, loop, g_aot_dir);
}

static void on_music_play_ex(uint32_t handle, int order, int row, int loop,
                             int update_flags, int reset, void *ud) {
    (void)ud;
    zc_audio_music_play_ex(handle, order, row, loop, update_flags, reset);
}

static void on_music_set_pos(uint32_t handle, int order, int row, void *ud) {
    (void)ud;
    zc_audio_music_set_pos(handle, order, row);
}

static void on_music_stop(uint32_t handle, void *ud) {
    (void)ud;
    zc_audio_music_stop(handle);
}

static void on_music_pause(uint32_t handle, void *ud) {
    (void)ud;
    zc_audio_music_pause(handle);
}

static void on_music_resume(uint32_t handle, void *ud) {
    (void)ud;
    zc_audio_music_resume(handle);
}

static void on_music_free(uint32_t handle, void *ud) {
    (void)ud;
    zc_audio_music_free(handle);
}

static void on_music_set_attrs(uint32_t handle, float vol01, int set_vol,
                               float pan, int set_pan, void *ud) {
    (void)ud;
    zc_audio_music_set_attrs(handle, vol01, set_vol, pan, set_pan);
}

static int on_music_is_active(uint32_t handle, void *ud) {
    (void)ud;
    return zc_audio_music_is_active(handle);
}

static void on_music_set_global_volume(float vol01, void *ud) {
    (void)ud;
    zc_audio_music_set_global_volume(vol01);
}

static void on_music_set_global_pause(int paused, void *ud) {
    (void)ud;
    zc_audio_music_set_global_pause(paused);
}

static int on_sfx_alloc_buf(void *ud) {
    (void)ud;
    return zc_audio_sfx_alloc_buf();
}

static void on_sfx_upload(int buf_id, const void *pcm, size_t bytes,
                          int rate, int ch, int bps, void *ud) {
    (void)ud;
    zc_audio_sfx_upload(buf_id, pcm, bytes, rate, ch, bps);
}

static int on_sfx_alloc_voice(int buf_id, int rate, void *ud) {
    (void)ud;
    return zc_audio_sfx_alloc_voice(buf_id, rate);
}

static void on_sfx_play(int voice_id, int loop, void *ud) {
    (void)ud;
    zc_audio_sfx_play(voice_id, loop);
}

static void on_sfx_stop(int voice_id, void *ud) {
    (void)ud;
    zc_audio_sfx_stop(voice_id);
}

static void on_sfx_set_pos(int voice_id, uint32_t frame_pos, void *ud) {
    (void)ud;
    zc_audio_sfx_set_pos(voice_id, frame_pos);
}

static void on_sfx_set_vol(int voice_id, float vol01, void *ud) {
    (void)ud;
    zc_audio_sfx_set_vol(voice_id, vol01);
}

static void on_sfx_set_pan(int voice_id, float pan, void *ud) {
    (void)ud;
    zc_audio_sfx_set_pan(voice_id, pan);
}

static void on_sfx_set_freq(int voice_id, int freq_hz, void *ud) {
    (void)ud;
    zc_audio_sfx_set_freq(voice_id, freq_hz);
}

static void on_sfx_release(int voice_id, void *ud) {
    (void)ud;
    zc_audio_sfx_release_voice(voice_id);
}

static int on_sfx_is_playing(int voice_id, void *ud) {
    (void)ud;
    return zc_audio_sfx_is_playing(voice_id);
}

/* ========================================================================= */
/* Path & Discovery Helpers                                                  */
/* ========================================================================= */

static int file_exists_reg(const char *path) {
    struct stat st;
    return (path && path[0] && stat(path, &st) == 0 && S_ISREG(st.st_mode));
}

static int dir_exists_p(const char *path) {
    struct stat st;
    return (path && path[0] && stat(path, &st) == 0 && S_ISDIR(st.st_mode));
}

static uint16_t rd_le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void read_pe_zres_dimensions(const char *exe_path, int *out_w, int *out_h) {
    int w = 640, h = 480;
    FILE *fp = (exe_path && exe_path[0]) ? fopen(exe_path, "rb") : NULL;
    if (fp) {
        if (fseek(fp, 0, SEEK_END) == 0) {
            long fsz = ftell(fp);
            if (fsz >= 0x100L && fsz <= 32L * 1024L * 1024L && fseek(fp, 0, SEEK_SET) == 0) {
                uint8_t *raw = (uint8_t *)malloc((size_t)fsz);
                if (raw && fread(raw, 1, (size_t)fsz, fp) == (size_t)fsz) {
                    size_t cont_off = 0, cont_len = (size_t)fsz;
                    zuma_slice_popcap_container_pe(raw, (size_t)fsz, &cont_off, &cont_len);
                    const uint8_t *hdr = raw + cont_off;
                    if (cont_len >= 0x40u && hdr[0] == 'M' && hdr[1] == 'Z') {
                        uint32_t lfa = rd_le32(hdr + 0x3Cu);
                        if ((size_t)lfa + 24u <= cont_len && memcmp(hdr + lfa, "PE\0\0", 4) == 0) {
                            uint16_t nsec = rd_le16(hdr + lfa + 6u);
                            uint16_t opt_sz = rd_le16(hdr + lfa + 20u);
                            uint32_t sec_off = lfa + 24u + opt_sz;
                            for (uint16_t i = 0; i < nsec && (size_t)sec_off + (size_t)i * 40u + 40u <= cont_len; ++i) {
                                const uint8_t *sh = hdr + sec_off + (uint32_t)i * 40u;
                                if (memcmp(sh, ".zdata\0\0", 8) == 0) {
                                    uint32_t raw_ptr = rd_le32(sh + 20u);
                                    uint32_t raw_sz  = rd_le32(sh + 16u);
                                    if (raw_sz >= 0x1850u && (size_t)raw_ptr + 0x1850u <= cont_len) {
                                        const uint8_t *zt = hdr + raw_ptr + 0x1800u;
                                        if (rd_le32(zt) == 0x53455A52u) { /* 'RZES' */
                                            int32_t zw = (int32_t)rd_le32(zt + 0x48u);
                                            int32_t zh = (int32_t)rd_le32(zt + 0x4Cu);
                                            if (zw >= 320 && zh >= 240 && zw <= 16384 && zh <= 16384) {
                                                w = zw;
                                                h = zh;
                                                break;
                                            }
                                        }
                                    }
                                } else if (memcmp(sh, ".zres", 5) == 0) {
                                    uint32_t raw_ptr = rd_le32(sh + 20u);
                                    uint32_t raw_sz  = rd_le32(sh + 16u);
                                    if (raw_sz >= 0x50u && (size_t)raw_ptr + 0x50u <= cont_len) {
                                        const uint8_t *zr = hdr + raw_ptr;
                                        if (rd_le32(zr) == 0x53455A52u) { /* 'RZES' */
                                            int32_t zw = (int32_t)rd_le32(zr + 0x48u);
                                            int32_t zh = (int32_t)rd_le32(zr + 0x4Cu);
                                            if (zw >= 320 && zh >= 240 && zw <= 16384 && zh <= 16384) {
                                                w = zw;
                                                h = zh;
                                            }
                                        }
                                    }
                                    break;
                                }
                            }
                        }
                    }
                }
                free(raw);
            }
        }
        fclose(fp);
    }
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
}

static void compute_fixed_window_size(int target_w, int target_h, int *out_w, int *out_h) {
    int w = (target_w >= 320) ? target_w : 640;
    int h = (target_h >= 240) ? target_h : 480;
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(0, &usable) == 0 && usable.w > 0 && usable.h > 0) {
        if (w > usable.w || h > usable.h) {
            float sx = (float)usable.w / (float)w;
            float sy = (float)usable.h / (float)h;
            float sc = (sx < sy) ? sx : sy;
            w = (int)((float)w * sc);
            h = (int)((float)h * sc);
            if (w < 320) w = 320;
            if (h < 240) h = 240;
        }
    }
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
}

static void apply_sdl_fullscreen(SDL_Window *win, int want_fs, int fixed_w, int fixed_h) {
    if (!win) return;
    if (want_fs) {
        SDL_SetWindowResizable(win, SDL_TRUE);
        SDL_SetWindowFullscreen(win, SDL_WINDOW_FULLSCREEN_DESKTOP);
    } else {
        SDL_SetWindowFullscreen(win, 0);
        SDL_SetWindowResizable(win, SDL_FALSE);
        SDL_SetWindowSize(win, fixed_w, fixed_h);
        SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
}

static int frame_has_non_black(const uint32_t *rgba, uint32_t w, uint32_t h) {
    if (!rgba || w == 0u || h == 0u) return 0;
    uint32_t n = w * h;
    for (uint32_t i = 0u; i < n; i += 7u) {
        if ((rgba[i] & 0x00FFFFFFu) != 0u) return 1;
    }
    return 0;
}

static void compute_aspect_dst_rect(int out_w, int out_h, uint32_t fw, uint32_t fh, SDL_Rect *dst) {
    if (out_w <= 0) out_w = 1;
    if (out_h <= 0) out_h = 1;
    if (fw == 0u || fh == 0u) {
        dst->x = 0; dst->y = 0; dst->w = out_w; dst->h = out_h;
        return;
    }
    float sx = (float)out_w / (float)fw;
    float sy = (float)out_h / (float)fh;
    float sc = (sx < sy) ? sx : sy;
    if (sc <= 0.0f) sc = 1.0f;
    dst->w = (int)((float)fw * sc + 0.5f);
    dst->h = (int)((float)fh * sc + 0.5f);
    if (dst->w <= 0) dst->w = 1;
    if (dst->h <= 0) dst->h = 1;
    dst->x = (out_w - dst->w) / 2;
    dst->y = (out_h - dst->h) / 2;
}

static void copy_abgr_row_to_bgra32(uint32_t *dst, const uint32_t *src, uint32_t n) {
    uint32_t x = 0u;
#if defined(__x86_64__) || defined(__SSE2__)
    const __m128i m_r = _mm_set1_epi32(0x000000FF);
    const __m128i m_g = _mm_set1_epi32(0x0000FF00);
    const __m128i m_b = _mm_set1_epi32(0x00FF0000);
    const __m128i m_a = _mm_set1_epi32((int)0xFF000000u);
    for (; x + 4u <= n; x += 4u) {
        __m128i v = _mm_loadu_si128((const __m128i *)(const void *)(src + x));
        __m128i rb = _mm_or_si128(
            _mm_slli_epi32(_mm_and_si128(v, m_r), 16),
            _mm_srli_epi32(_mm_and_si128(v, m_b), 16));
        __m128i ga = _mm_or_si128(_mm_and_si128(v, m_g), m_a);
        _mm_storeu_si128((__m128i *)(void *)(dst + x), _mm_or_si128(rb, ga));
    }
#endif
    for (; x < n; ++x) {
        uint32_t p = src[x];
        dst[x] = 0xFF000000u | ((p & 0x000000FFu) << 16) | (p & 0x0000FF00u) | ((p & 0x00FF0000u) >> 16);
    }
}

static void fill_surface_letterbox_bars(SDL_Surface *ws, const SDL_Rect *dst) {
    if (!ws || !dst) return;
    if (dst->y > 0) {
        SDL_Rect top = {0, 0, ws->w, dst->y};
        SDL_FillRect(ws, &top, 0u);
    }
    int bot_y = dst->y + dst->h;
    if (bot_y < ws->h) {
        SDL_Rect bot = {0, bot_y, ws->w, ws->h - bot_y};
        SDL_FillRect(ws, &bot, 0u);
    }
    if (dst->x > 0) {
        SDL_Rect left = {0, dst->y, dst->x, dst->h};
        SDL_FillRect(ws, &left, 0u);
    }
    int right_x = dst->x + dst->w;
    if (right_x < ws->w) {
        SDL_Rect right = {right_x, dst->y, ws->w - right_x, dst->h};
        SDL_FillRect(ws, &right, 0u);
    }
}

static int present_fb_to_window_surface(SDL_Window *win, SDL_Surface **p_ws,
                                        const uint32_t *fb_rgba, uint32_t fw, uint32_t fh) {
    if (!win || !p_ws) return -1;
    if (!*p_ws) *p_ws = SDL_GetWindowSurface(win);
    SDL_Surface *ws = *p_ws;
    if (!ws) return -1;

    if (!fb_rgba || fw == 0u || fh == 0u) {
        SDL_FillRect(ws, NULL, 0u);
        SDL_UpdateWindowSurface(win);
        return 0;
    }

    SDL_Rect dst;
    compute_aspect_dst_rect(ws->w, ws->h, fw, fh, &dst);
    fill_surface_letterbox_bars(ws, &dst);

    const uint32_t rmask = ws->format ? ws->format->Rmask : 0u;
    const uint32_t gmask = ws->format ? ws->format->Gmask : 0u;
    const uint32_t bmask = ws->format ? ws->format->Bmask : 0u;
    const uint8_t  bpp   = ws->format ? ws->format->BytesPerPixel : 0u;
    const int same_abgr  = (bpp == 4u && rmask == 0x000000FFu && gmask == 0x0000FF00u && bmask == 0x00FF0000u);
    const int is_bgra32  = (bpp == 4u && rmask == 0x00FF0000u && gmask == 0x0000FF00u && bmask == 0x000000FFu);

    if (!same_abgr && !is_bgra32) {
        SDL_Surface *src_surf = SDL_CreateRGBSurfaceFrom(
            (void *)(uintptr_t)fb_rgba, (int)fw, (int)fh, 32, (int)fw * 4,
            0x000000FFu, 0x0000FF00u, 0x00FF0000u, 0xFF000000u);
        if (src_surf) {
            SDL_SetSurfaceBlendMode(src_surf, SDL_BLENDMODE_NONE);
            SDL_Rect blt_dst = dst;
            SDL_BlitScaled(src_surf, NULL, ws, &blt_dst);
            SDL_FreeSurface(src_surf);
        }
        SDL_UpdateWindowSurface(win);
        return 0;
    }

    int need_lock = SDL_MUSTLOCK(ws);
    if (need_lock && SDL_LockSurface(ws) != 0) return -1;

    if (ws->pixels) {
        int x0 = dst.x < 0 ? 0 : dst.x;
        int y0 = dst.y < 0 ? 0 : dst.y;
        int x1 = (dst.x + dst.w > ws->w) ? ws->w : (dst.x + dst.w);
        int y1 = (dst.y + dst.h > ws->h) ? ws->h : (dst.y + dst.h);
        if (x1 > x0 && y1 > y0) {
            if (dst.w == (int)fw && dst.h == (int)fh) {
                uint32_t copy_w = (uint32_t)(x1 - x0);
                uint32_t src_x0 = (uint32_t)(x0 - dst.x);
                for (int dy = y0; dy < y1; ++dy) {
                    const uint32_t *srow = fb_rgba + (size_t)(dy - dst.y) * (size_t)fw + src_x0;
                    uint32_t *drow = (uint32_t *)(void *)((uint8_t *)ws->pixels + (size_t)dy * (size_t)ws->pitch) + x0;
                    if (same_abgr) {
                        memcpy(drow, srow, (size_t)copy_w * 4u);
                    } else {
                        copy_abgr_row_to_bgra32(drow, srow, copy_w);
                    }
                }
            } else {
                uint32_t copy_w = (uint32_t)(x1 - x0);
                int stack_lut[2048];
                int *xlut = (copy_w <= 2048u) ? stack_lut : (int *)malloc((size_t)copy_w * sizeof(int));
                if (xlut) {
                    for (uint32_t dx = 0u; dx < copy_w; ++dx) {
                        uint32_t sx = (uint32_t)(((uint64_t)((x0 - dst.x) + (int)dx) * fw) / (uint32_t)dst.w);
                        if (sx >= fw) sx = fw - 1u;
                        xlut[dx] = (int)sx;
                    }
                    for (int dy = y0; dy < y1; ++dy) {
                        uint32_t sy = (uint32_t)(((uint64_t)(dy - dst.y) * fh) / (uint32_t)dst.h);
                        if (sy >= fh) sy = fh - 1u;
                        const uint32_t *srow = fb_rgba + (size_t)sy * (size_t)fw;
                        uint32_t *drow = (uint32_t *)(void *)((uint8_t *)ws->pixels + (size_t)dy * (size_t)ws->pitch) + x0;
                        if (same_abgr) {
                            for (uint32_t dx = 0u; dx < copy_w; ++dx) drow[dx] = srow[xlut[dx]];
                        } else {
                            for (uint32_t dx = 0u; dx < copy_w; ++dx) {
                                uint32_t p = srow[xlut[dx]];
                                drow[dx] = 0xFF000000u | ((p & 0x000000FFu) << 16) |
                                           (p & 0x0000FF00u) | ((p & 0x00FF0000u) >> 16);
                            }
                        }
                    }
                    if (xlut != stack_lut) free(xlut);
                }
            }
        }
    }

    if (need_lock) SDL_UnlockSurface(ws);
    SDL_UpdateWindowSurface(win);
    return 0;
}

static int find_ci_entry(const char *dir, const char *wanted, char *out_path, size_t out_sz) {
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

static int try_read_cfg_game_dir(const char *cfg_path, char *out_dir, size_t out_sz) {
    FILE *fp = fopen(cfg_path, "r");
    if (!fp) return 0;
    char line[1024];
    int found = 0;
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' ||
                           line[len - 1] == ' '  || line[len - 1] == '\t')) {
            line[--len] = '\0';
        }
        if (strncmp(line, "game_dir=", 9) == 0 && line[9] != '\0') {
            snprintf(out_dir, out_sz, "%s", line + 9);
            found = dir_exists_p(out_dir);
            if (found) break;
        }
    }
    fclose(fp);
    return found;
}

static void spawn_xdg_open(const char *url) {
    if (!url || !url[0]) return;
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) {
        ZC_LOGW(TAG, "Ignoring non-HTTP URL launch request: %s", url);
        return;
    }
    pid_t pid = fork();
    if (pid == 0) {
#if defined(__APPLE__)
        const char *argv[] = {"open", url, NULL};
        execvp("open", (char *const *)argv);
#else
        const char *argv[] = {"xdg-open", url, NULL};
        execvp("xdg-open", (char *const *)argv);
#endif
        _exit(127);
    }
}

/* ========================================================================= */
/* Window Icon Loader (libpng + zc_pe_icon_to_png)                           */
/* ========================================================================= */

static void apply_window_icon(SDL_Window *win, const char *game_dir, const char *exe_path) {
    if (!win) return;
    char png_path[1200];
    volatile int is_temp = 0;
    snprintf(png_path, sizeof(png_path), "%s/zuma_icon.png", game_dir);
    if (!file_exists_reg(png_path)) {
        snprintf(png_path, sizeof(png_path), "/tmp/zc_linux_icon_%d.png", (int)getpid());
        ZcExtractedPngInfo info = {0};
        if (zc_pe_icon_to_png(exe_path, png_path, 64, &info) != 0) {
            return;
        }
        is_temp = 1;
    }

    FILE *fp = fopen(png_path, "rb");
    if (!fp) {
        if (is_temp) unlink(png_path);
        return;
    }
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png ? png_create_info_struct(png) : NULL;
    if (!png || !info || setjmp(png_jmpbuf(png))) {
        if (png) png_destroy_read_struct(&png, info ? &info : NULL, NULL);
        fclose(fp);
        if (is_temp) unlink(png_path);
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
    if (ct == PNG_COLOR_TYPE_GRAY || ct == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png);
    }
    png_read_update_info(png, info);

    if (w > 0 && h > 0 && w <= 512 && h <= 512) {
        uint8_t *rgba = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
        png_bytep *rows = (png_bytep *)malloc((size_t)h * sizeof(png_bytep));
        if (rgba && rows) {
            for (png_uint_32 y = 0; y < h; ++y) rows[y] = rgba + (size_t)y * (size_t)w * 4u;
            png_read_image(png, rows);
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
    if (is_temp) unlink(png_path);
}

/* ========================================================================= */
/* Keyboard Translation: SDL_Keycode / SDL_Scancode -> Win32 VK_*            */
/* ========================================================================= */

static uint32_t sdl_key_to_vk(SDL_Keycode sym, SDL_Scancode sc) {
    if (sym >= SDLK_a && sym <= SDLK_z) return (uint32_t)('A' + (sym - SDLK_a));
    if (sym >= SDLK_0 && sym <= SDLK_9) return (uint32_t)('0' + (sym - SDLK_0));
    if (sym >= SDLK_F1 && sym <= SDLK_F12) return 0x70u + (uint32_t)(sym - SDLK_F1);
    switch (sym) {
        case SDLK_BACKSPACE:    return 0x08u;
        case SDLK_TAB:          return 0x09u;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:     return 0x0Du;
        case SDLK_LSHIFT:
        case SDLK_RSHIFT:       return 0x10u;
        case SDLK_LCTRL:
        case SDLK_RCTRL:        return 0x11u;
        case SDLK_LALT:
        case SDLK_RALT:         return 0x12u;
        case SDLK_PAUSE:        return 0x13u;
        case SDLK_CAPSLOCK:     return 0x14u;
        case SDLK_ESCAPE:       return 0x1Bu;
        case SDLK_SPACE:        return 0x20u;
        case SDLK_PAGEUP:       return 0x21u;
        case SDLK_PAGEDOWN:     return 0x22u;
        case SDLK_END:          return 0x23u;
        case SDLK_HOME:         return 0x24u;
        case SDLK_LEFT:         return 0x25u;
        case SDLK_UP:           return 0x26u;
        case SDLK_RIGHT:        return 0x27u;
        case SDLK_DOWN:         return 0x28u;
        case SDLK_INSERT:       return 0x2Du;
        case SDLK_DELETE:       return 0x2Eu;
        case SDLK_SEMICOLON:    return 0xBAu;
        case SDLK_EQUALS:       return 0xBBu;
        case SDLK_COMMA:        return 0xBCu;
        case SDLK_MINUS:        return 0xBDu;
        case SDLK_PERIOD:       return 0xBEu;
        case SDLK_SLASH:        return 0xBFu;
        case SDLK_BACKQUOTE:    return 0xC0u;
        case SDLK_LEFTBRACKET:  return 0xDBu;
        case SDLK_BACKSLASH:    return 0xDCu;
        case SDLK_RIGHTBRACKET: return 0xDDu;
        case SDLK_QUOTE:        return 0xDEu;
        default: break;
    }
    if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9) {
        return 0x61u + (uint32_t)(sc - SDL_SCANCODE_KP_1);
    }
    if (sc == SDL_SCANCODE_KP_0) return 0x60u;
    return 0u;
}

/* ========================================================================= */
/* Headless PPM Frame Export                                                 */
/* ========================================================================= */

static int write_ppm_rgba(const char *path, const uint32_t *rgba, uint32_t w, uint32_t h) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;
    fprintf(fp, "P6\n%u %u\n255\n", w, h);
    for (uint32_t i = 0; i < w * h; ++i) {
        uint32_t p = rgba[i];
        uint8_t rgb[3] = {
            (uint8_t)(p & 0xFFu),
            (uint8_t)((p >> 8) & 0xFFu),
            (uint8_t)((p >> 16) & 0xFFu)
        };
        fwrite(rgb, 1, 3, fp);
    }
    fclose(fp);
    return 0;
}

/* ========================================================================= */
/* Emulation Thread & Synchronous Fault Capture                              */
/* ========================================================================= */

static _Thread_local sigjmp_buf g_emu_fault_jmp;
static _Thread_local volatile sig_atomic_t g_emu_fault_armed = 0;
static _Thread_local volatile sig_atomic_t g_emu_fault_sig = 0;
static _Thread_local volatile uintptr_t g_emu_fault_addr = 0;
static _Thread_local volatile int g_emu_fault_si_code = 0;

static void emu_fault_sigaction(int sig, siginfo_t *si, void *ucontext) {
    (void)ucontext;
    uintptr_t faddr = si ? (uintptr_t)si->si_addr : 0u;
    int fcode = si ? si->si_code : 0;
    if (g_emu_fault_armed) {
        g_emu_fault_armed = 0;
        g_emu_fault_sig = sig;
        g_emu_fault_addr = faddr;
        g_emu_fault_si_code = fcode;
        siglongjmp(g_emu_fault_jmp, 1);
    }
#if defined(__linux__) && !defined(__ANDROID__)
    {
        extern int zc_win32_native_try_worker_fault(int sig, uintptr_t addr, int si_code);
        if (zc_win32_native_try_worker_fault(sig, faddr, fcode)) {
            return;
        }
    }
#endif
    struct sigaction dfl;
    memset(&dfl, 0, sizeof(dfl));
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    sigaction(sig, &dfl, NULL);
    raise(sig);
}

static void install_emu_fault_handlers(void) {
    static int installed = 0;
    if (installed) return;
    installed = 1;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = emu_fault_sigaction;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS,  &sa, NULL);
    sigaction(SIGFPE,  &sa, NULL);
    sigaction(SIGILL,  &sa, NULL);
}

static void *emu_thread_main(void *arg) {
    (void)arg;
    stack_t ss, oss;
    memset(&ss, 0, sizeof(ss));
    memset(&oss, 0, sizeof(oss));
    void *alt_mem = calloc(1, 65536u);
    int altstack_ok = 0;
    if (alt_mem) {
        ss.ss_sp = alt_mem;
        ss.ss_size = 65536u;
        ss.ss_flags = 0;
        if (sigaltstack(&ss, &oss) == 0) {
            altstack_ok = 1;
        }
    }

    while (!g_stop) {
        int rc = 0;
        pthread_mutex_lock(&g_runner_mtx);
        if (__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) {
            if (sigsetjmp(g_emu_fault_jmp, 1) == 0) {
                g_emu_fault_armed = 1;
                rc = zc_native_runner_step(&g_runner, 4000000ULL);
                g_emu_fault_armed = 0;
            } else {
                g_emu_fault_armed = 0;
                int fsig = (int)g_emu_fault_sig;
                uintptr_t faddr = g_emu_fault_addr;
                int fcode = (int)g_emu_fault_si_code;

                const char *ftitle = "Fatal Native Fault";
                if (fsig == SIGSEGV)      ftitle = "Access Violation (SIGSEGV) (0xC0000005)";
                else if (fsig == SIGBUS)  ftitle = "Bus Error (SIGBUS)";
                else if (fsig == SIGFPE)  ftitle = "Arithmetic Exception (SIGFPE)";
                else if (fsig == SIGILL)  ftitle = "Illegal Instruction (SIGILL)";

                char fsummary[256];
                char fdetails[512];
                uintptr_t arena_base = (uintptr_t)g_runner.shim.arena.base;
                if (arena_base && faddr >= arena_base && faddr < arena_base + (uintptr_t)ZC_ARENA_SIZE) {
                    uint32_t guest_va = (uint32_t)(faddr - arena_base);
                    snprintf(fsummary, sizeof(fsummary),
                             "%s accessing unmapped/protected guest VA 0x%08X (EIP=0x%08X).",
                             ftitle, guest_va, g_runner.shim.main_cpu.eip);
                    snprintf(fdetails, sizeof(fdetails),
                             "Host signal=%d (si_code=%d) host_addr=0x%llX inside guest arena -> guest VA 0x%08X (last guest EIP=0x%08X).",
                             fsig, fcode, (unsigned long long)faddr, guest_va, g_runner.shim.main_cpu.eip);
                } else {
                    snprintf(fsummary, sizeof(fsummary),
                             "%s at host address 0x%llX (last guest EIP=0x%08X).",
                             ftitle, (unsigned long long)faddr, g_runner.shim.main_cpu.eip);
                    snprintf(fdetails, sizeof(fdetails),
                             "Host signal=%d (si_code=%d) host_addr=0x%llX (last guest EIP=0x%08X).",
                             fsig, fcode, (unsigned long long)faddr, g_runner.shim.main_cpu.eip);
                }

                snprintf(g_runner.shim.stats.last_halt_reason,
                         sizeof(g_runner.shim.stats.last_halt_reason),
                         "%s", fsummary);
                zc_win32_native_record_crash(&g_runner.shim, &g_runner.shim.main_cpu,
                                             ftitle, fsummary, fdetails);
                g_emu_exit_rc = -99;
                g_emu_exited = 1;
                rc = -99;
                pthread_mutex_unlock(&g_runner_mtx);
                break;
            }
            if (rc != 0) {
                g_emu_exit_rc = rc;
                g_emu_exited = 1;
                const char *halt_msg = g_runner.shim.stats.last_halt_reason[0]
                    ? g_runner.shim.stats.last_halt_reason
                    : "Execution halted";
                ZC_LOGI(TAG, "Guest stopped (rc=%d, code=%u): %s",
                        rc, g_runner.shim.stats.exit_code, halt_msg);
                if (rc != 2 && !g_runner.shim.crash_pending && !g_stop) {
                    zc_win32_native_record_crash(&g_runner.shim, &g_runner.shim.main_cpu,
                                                 "Fatal Runtime Error", halt_msg,
                                                 "Unexpected abnormal guest halt.");
                }
            }
        }
        pthread_mutex_unlock(&g_runner_mtx);
        if (rc != 0) break;
    }

    if (altstack_ok) {
        stack_t dis;
        memset(&dis, 0, sizeof(dis));
        dis.ss_flags = SS_DISABLE;
        sigaltstack(&dis, NULL);
    }
    free(alt_mem);
    return NULL;
}

static int should_show_checker(const char *game_dir) {
    char mod_dir[1152], dll_path[1280];
    snprintf(mod_dir, sizeof(mod_dir), "%s/modules", game_dir);
    if (!dir_exists_p(mod_dir)) {
        snprintf(mod_dir, sizeof(mod_dir), "%s/Modules", game_dir);
    }
    if (!dir_exists_p(mod_dir) ||
        !find_ci_entry(mod_dir, "zumadllchecker.dll", dll_path, sizeof(dll_path))) {
        return 0;
    }

    char props_dir[1152], conf_path[1280];
    snprintf(props_dir, sizeof(props_dir), "%s/properties", game_dir);
    if (!dir_exists_p(props_dir)) {
        snprintf(props_dir, sizeof(props_dir), "%s/Properties", game_dir);
    }
    if (dir_exists_p(props_dir) &&
        (find_ci_entry(props_dir, "zucomplexconf.ini", conf_path, sizeof(conf_path)) ||
         find_ci_entry(props_dir, "zucomplexconf.inf", conf_path, sizeof(conf_path)))) {
        FILE *fp = fopen(conf_path, "r");
        if (fp) {
            char line[512];
            int in_sidecars = 0;
            while (fgets(line, sizeof(line), fp)) {
                size_t len = strlen(line);
                while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' ||
                                   line[len - 1] == ' '  || line[len - 1] == '\t')) {
                    line[--len] = '\0';
                }
                char *p = line;
                while (*p == ' ' || *p == '\t') ++p;
                if (!*p || *p == ';' || *p == '#') continue;
                if (*p == '[') {
                    in_sidecars = (strcasecmp(p, "[Sidecars]") == 0);
                    continue;
                }
                if (in_sidecars) {
                    char *eq = strchr(p, '=');
                    if (eq) {
                        *eq = '\0';
                        char *k = p;
                        size_t kl = strlen(k);
                        while (kl > 0 && (k[kl - 1] == ' ' || k[kl - 1] == '\t')) k[--kl] = '\0';
                        char *v = eq + 1;
                        while (*v == ' ' || *v == '\t') ++v;
                        if (strcasecmp(k, "zumadllchecker.dll") == 0 && atoi(v) == 0) {
                            fclose(fp);
                            return 0;
                        }
                    }
                }
            }
            fclose(fp);
        }
    }
    return 1;
}

/* ========================================================================= */
/* Auto-Root Escalation for Protected / Root-Owned Game Directories          */
/* ========================================================================= */

static int find_in_path_runner(const char *cmd, char *out_abs, size_t cap) {
    if (!cmd || !cmd[0] || !out_abs || cap == 0) return 0;
    const char *path_env = getenv("PATH");
    if (!path_env || !path_env[0]) path_env = "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin";
    char *copy = strdup(path_env);
    if (!copy) return 0;
    char *save = NULL;
    for (char *tok = strtok_r(copy, ":", &save); tok; tok = strtok_r(NULL, ":", &save)) {
        char cand[1280];
        snprintf(cand, sizeof(cand), "%s/%s", tok, cmd);
        if (access(cand, X_OK) == 0) {
            snprintf(out_abs, cap, "%s", cand);
            free(copy);
            return 1;
        }
    }
    free(copy);
    return 0;
}

static int path_denied_for_write(const char *p, int mode) {
    if (!p || !p[0]) return 0;
    if (access(p, mode) != 0 && (errno == EACCES || errno == EPERM)) return 1;
    return 0;
}

static int game_dir_needs_root(const char *game_dir, const char *exe_path) {
    if (!game_dir || !game_dir[0] || geteuid() == 0) return 0;
    if (path_denied_for_write(game_dir, W_OK | X_OK)) return 1;
    if (exe_path && exe_path[0] && path_denied_for_write(exe_path, R_OK)) return 1;

    char probe[1280];
    snprintf(probe, sizeof(probe), "%s/.zc_run_wtest_%d", game_dir, (int)getpid());
    int fd = open(probe, O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (fd < 0) {
        if (errno == EACCES || errno == EPERM) return 1;
    } else {
        close(fd);
        unlink(probe);
    }

    char sub[1280] = {0};
    if (find_ci_entry(game_dir, "properties", sub, sizeof(sub)) && dir_exists_p(sub)) {
        if (path_denied_for_write(sub, W_OK | X_OK)) return 1;
        char ini[1408] = {0};
        if (find_ci_entry(sub, "zucomplexconf.ini", ini, sizeof(ini)) && path_denied_for_write(ini, W_OK)) return 1;
        if (find_ci_entry(sub, "zucomplexconf.inf", ini, sizeof(ini)) && path_denied_for_write(ini, W_OK)) return 1;
    }
    if (find_ci_entry(game_dir, "userdata", sub, sizeof(sub)) && dir_exists_p(sub)) {
        if (path_denied_for_write(sub, W_OK | X_OK)) return 1;
    }
    return 0;
}

static void maybe_auto_elevate_runner(int argc, char **argv, const char *game_dir, const char *exe_path) {
    if (geteuid() == 0 || getenv("ZC_RUNNER_ELEVATED") != NULL) return;
    if (!game_dir_needs_root(game_dir, exe_path)) return;

    char elev_bin[1024] = {0};
    int is_kdesu = 0;
    if (!find_in_path_runner("pkexec", elev_bin, sizeof(elev_bin))) {
        if (find_in_path_runner("kdesu", elev_bin, sizeof(elev_bin))) {
            is_kdesu = 1;
        } else {
            fprintf(stderr, "[WARN] Game directory %s requires root permissions, and neither pkexec nor kdesu was found.\n",
                    game_dir);
            return;
        }
    }

#if defined(__APPLE__)
    (void)argc; (void)argv; (void)game_dir; (void)exe_path;
    return;
#else
    const char *appimage_env = getenv("APPIMAGE");
    char target_bin[1280] = {0};
    if (appimage_env && appimage_env[0] && access(appimage_env, X_OK) == 0) {
        snprintf(target_bin, sizeof(target_bin), "%s", appimage_env);
    } else {
        if (!zc_get_self_exe_path(target_bin, sizeof(target_bin))) {
            snprintf(target_bin, sizeof(target_bin), "%s", argv[0]);
        }
    }

    const char *env_names[] = {
        "DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "XDG_RUNTIME_DIR",
        "PULSE_SERVER", "DBUS_SESSION_BUS_ADDRESS", NULL
    };
    char env_bufs[8][512];
    const char *av[64];
    int ai = 0;
    av[ai++] = elev_bin;
    if (is_kdesu) av[ai++] = "-t";
    av[ai++] = "/usr/bin/env";
    int eb = 0;
    for (int i = 0; env_names[i] && eb < 6; ++i) {
        const char *v = getenv(env_names[i]);
        if (v && v[0]) {
            snprintf(env_bufs[eb], sizeof(env_bufs[eb]), "%s=%s", env_names[i], v);
            av[ai++] = env_bufs[eb++];
        }
    }
    av[ai++] = "ZC_RUNNER_ELEVATED=1";
    if (appimage_env && appimage_env[0]) {
        av[ai++] = "APPIMAGE_EXTRACT_AND_RUN=1";
    }
    av[ai++] = target_bin;
    for (int i = 1; i < argc && ai + 1 < 64; ++i) {
        av[ai++] = argv[i];
    }
    av[ai] = NULL;

    ZC_LOGI(TAG, "Game directory %s requires root permissions; requesting %s elevation...",
            game_dir, is_kdesu ? "kdesu" : "pkexec");
    unsetenv("LD_LIBRARY_PATH");
    unsetenv("APPIMAGE");
    unsetenv("APPDIR");
    unsetenv("ZC_APPDIR");
    execv(elev_bin, (char *const *)av);
    fprintf(stderr, "[WARN] Elevation failed (%s); continuing unprivileged.\n", strerror(errno));
#endif
}

/* ========================================================================= */
/* CLI Usage                                                                 */
/* ========================================================================= */

static void print_usage(const char *prog) {
    printf("ZuCompleluxe Native " ZC_PLATFORM_NAME " Runner (%s)\n", ZC_EDITION_NAME);
#if defined(__APPLE__)
    printf("Zero Wine / Zero Rosetta — Static .zcaot Bundle + SDL2 + libopenmpt\n\n");
#else
    printf("Zero Wine / Zero Box64 — Static ELF64 AOT + SDL2 + libopenmpt\n\n");
#endif
    printf("Usage:\n");
    printf("  %s [<game_dir>] [options]\n\n", prog);
    printf("Options:\n");
    printf("  --exe <path>             Explicit path to patched Zuma.exe\n");
#if defined(__APPLE__)
    printf("  --aot-dir <dir>          Directory storing .zcaot AOT bundle (default: ~/Library/Caches/ZuCompleluxe/aot)\n");
    printf("  --fullscreen             Start in borderless desktop fullscreen (toggle: F11 / Alt+Enter)\n");
    printf("  --no-aot                 Disable .zcaot AOT bundle (use x86-32 interpreter fallback)\n");
#else
    printf("  --aot-dir <dir>          Directory storing libzuma_aot.so (default: <game_dir>)\n");
    printf("  --fullscreen             Start in borderless desktop fullscreen (toggle: F11 / Alt+Enter)\n");
    printf("  --no-aot                 Disable libzuma_aot.so (use x86-32 interpreter fallback)\n");
#endif
    printf("  --skip-checker           Skip Pre-Launch Module & Dependency Checker dialog\n");
    printf("  --headless-frames <N>    Run without display until N frames render, then exit\n");
    printf("  --timeout <sec>          Headless timeout in seconds (default: 120)\n");
    printf("  --dump-ppm <file.ppm>    Dump the last headless frame as RGB P6 PPM\n");
    printf("  --trace                  Trace Win32 shim API calls\n");
    printf("  --help                   Show this help text\n");
}

int main(int argc, char **argv) {
#if defined(__GLIBC__)
    mallopt(M_ARENA_MAX, 2);
    mallopt(M_TRIM_THRESHOLD, 128 * 1024);
#endif
    signal(SIGCHLD, SIG_IGN);
    signal(SIGINT,  on_sig_stop);
    signal(SIGTERM, on_sig_stop);
    signal(SIGUSR1, on_sig_raise);

    const char *arg_dir = NULL;
    const char *arg_exe = NULL;
    const char *arg_aot_dir = NULL;
    const char *dump_ppm = NULL;
    int start_fullscreen = 0;
    int disable_aot = 0;
    int skip_checker = 0;
    int headless_frames = 0;
    int headless_timeout_sec = 120;
    int trace_calls = 0;

    for (int i = 1; i < argc; ++i) {
        const char *a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else if (strcmp(a, "--exe") == 0 && i + 1 < argc) {
            arg_exe = argv[++i];
        } else if (strcmp(a, "--aot-dir") == 0 && i + 1 < argc) {
            arg_aot_dir = argv[++i];
        } else if (strcmp(a, "--fullscreen") == 0 || strcmp(a, "-f") == 0) {
            start_fullscreen = 1;
        } else if (strcmp(a, "--no-aot") == 0) {
            disable_aot = 1;
        } else if (strcmp(a, "--skip-checker") == 0) {
            skip_checker = 1;
        } else if (strcmp(a, "--headless-frames") == 0 && i + 1 < argc) {
            headless_frames = atoi(argv[++i]);
        } else if (strcmp(a, "--timeout") == 0 && i + 1 < argc) {
            headless_timeout_sec = atoi(argv[++i]);
            if (headless_timeout_sec < 1) headless_timeout_sec = 1;
        } else if (strcmp(a, "--dump-ppm") == 0 && i + 1 < argc) {
            dump_ppm = argv[++i];
        } else if (strcmp(a, "--trace") == 0) {
            trace_calls = 1;
        } else if (a[0] != '-' && !arg_dir) {
            arg_dir = a;
        } else {
            fprintf(stderr, "Unknown argument: %s\n", a);
            print_usage(argv[0]);
            return 1;
        }
    }

    char game_dir[1024] = {0};
    char exe_path[1152] = {0};

    if (arg_dir && arg_dir[0]) {
        snprintf(game_dir, sizeof(game_dir), "%s", arg_dir);
    } else if (arg_exe && arg_exe[0]) {
        snprintf(game_dir, sizeof(game_dir), "%s", arg_exe);
        char *sl = strrchr(game_dir, '/');
        if (sl) *sl = '\0';
        else snprintf(game_dir, sizeof(game_dir), ".");
    } else {
        char self_dir[1024];
        get_self_dir(self_dir, sizeof(self_dir));
        char probe[1152];
        int found_dir = 0;

        const char *appimage_env = getenv("APPIMAGE");
        if (appimage_env && appimage_env[0]) {
            char app_parent[1024];
            snprintf(app_parent, sizeof(app_parent), "%s", appimage_env);
            char *sl = strrchr(app_parent, '/');
            if (sl) {
                *sl = '\0';
                if (find_ci_entry(app_parent, "Zuma.exe", probe, sizeof(probe))) {
                    snprintf(game_dir, sizeof(game_dir), "%s", app_parent);
                    found_dir = 1;
                }
            }
        }
#if defined(__APPLE__)
        if (!find_ci_entry(game_dir, "Zuma.exe", probe, sizeof(probe))) {
            /* Look for ../Resources/assets or parent bundle */
        }
#endif
        if (!found_dir) {
            const char *zc_appdir = getenv("ZC_APPDIR");
            if (!zc_appdir || !zc_appdir[0]) zc_appdir = getenv("APPDIR");
            if (zc_appdir && zc_appdir[0]) {
                char cfg_p[1280];
                snprintf(cfg_p, sizeof(cfg_p), "%s/usr/share/zucompleluxe/game_dir.cfg", zc_appdir);
                FILE *cfp = fopen(cfg_p, "r");
                if (cfp) {
                    char line[1024];
                    while (fgets(line, sizeof(line), cfp)) {
                        if (strncmp(line, "game_dir=", 9) == 0) {
                            char *v = line + 9;
                            size_t n = strlen(v);
                            while (n > 0 && (v[n - 1] == '\n' || v[n - 1] == '\r')) v[--n] = '\0';
                            if (v[0] && find_ci_entry(v, "Zuma.exe", probe, sizeof(probe))) {
                                snprintf(game_dir, sizeof(game_dir), "%s", v);
                                found_dir = 1;
                                break;
                            }
                        }
                    }
                    fclose(cfp);
                }
            }
        }
        if (!found_dir) {
            char cfg[1152];
            snprintf(cfg, sizeof(cfg), "%s/zucompleluxe_linux.cfg", self_dir);
            if (try_read_cfg_game_dir(cfg, game_dir, sizeof(game_dir))) {
                found_dir = 1;
            }
        }
        if (!found_dir) {
            if (find_ci_entry(".", "Zuma.exe", probe, sizeof(probe))) {
                snprintf(game_dir, sizeof(game_dir), ".");
            } else if (find_ci_entry(self_dir, "Zuma.exe", probe, sizeof(probe))) {
                snprintf(game_dir, sizeof(game_dir), "%s", self_dir);
            } else {
                fprintf(stderr, "[ERROR] No <game_dir> specified and no Zuma.exe found in CWD or %s\n", self_dir);
                print_usage(argv[0]);
                return 1;
            }
        }
    }

    if (arg_exe && arg_exe[0]) {
        snprintf(exe_path, sizeof(exe_path), "%s", arg_exe);
    } else if (!find_ci_entry(game_dir, "Zuma.exe", exe_path, sizeof(exe_path))) {
        fprintf(stderr, "[ERROR] Zuma.exe not found in %s\n", game_dir);
        return 1;
    }

    if (!file_exists_reg(exe_path)) {
        fprintf(stderr, "[ERROR] Executable does not exist: %s\n", exe_path);
        return 1;
    }

    char real_game_dir[PATH_MAX];
    if (!realpath(game_dir, real_game_dir)) {
        snprintf(real_game_dir, sizeof(real_game_dir), "%s", game_dir);
    }
    if (headless_frames <= 0) {
        maybe_auto_elevate_runner(argc, argv, real_game_dir, exe_path);
        if (!acquire_runner_single_instance_lock(real_game_dir)) {
            return 0;
        }
    }

    snprintf(g_aot_dir, sizeof(g_aot_dir), "%s",
             (arg_aot_dir && arg_aot_dir[0]) ? arg_aot_dir : game_dir);

    /* Ensure up-to-date native AOT cache exists (ELF64 .so on Linux, W^X .zcaot bundle on macOS) */
    if (!disable_aot) {
#if defined(__APPLE__) && (defined(__aarch64__) || defined(__x86_64__))
        const char *home = getenv("HOME");
        if (home && home[0]) {
            char mac_cache[1152];
            snprintf(mac_cache, sizeof(mac_cache), "%s/Library/Caches", home);
            mkdir(mac_cache, 0755);
            snprintf(mac_cache, sizeof(mac_cache), "%s/Library/Caches/ZuCompleluxe", home);
            mkdir(mac_cache, 0755);
            snprintf(mac_cache, sizeof(mac_cache), "%s/Library/Caches/ZuCompleluxe/aot", home);
            mkdir(mac_cache, 0755);
            snprintf(g_aot_dir, sizeof(g_aot_dir), "%s", mac_cache);
        }
        zc_aot_loader_set_cache_dir(g_aot_dir);
        int pre_rc = zc_aot_loader_init(g_aot_dir, exe_path, 0u);
        zc_aot_loader_reset();
        if (pre_rc != 0 && g_aot_dir[0]) {
            uint8_t file_sha[32];
            if (zc_sha256_file(exe_path, file_sha) == 0) {
                char sha16[17];
                for (int i = 0; i < 8; ++i) snprintf(sha16 + i * 2, 3, "%02x", (unsigned)file_sha[i]);
                sha16[16] = '\0';
#if defined(__aarch64__)
                const uint32_t mac_arch = ZC_AOT_ARCH_ARM64;
                const char *mac_arch_str = "arm64-v8a";
#else
                const uint32_t mac_arch = ZC_AOT_ARCH_X86_64;
                const char *mac_arch_str = "x86_64";
#endif
                char bundle_path[1280];
                snprintf(bundle_path, sizeof(bundle_path), "%s/zuma_%s_%s.zcaot", g_aot_dir, mac_arch_str, sha16);
                ZcAotCompileStats st = {0};
                char err[256] = {0};
                ZC_LOGI(TAG, "Compiling macOS AOT bundle %s from %s ...", bundle_path, exe_path);
                if (zc_aot_compile_pe_to_bundle(exe_path, mac_arch, bundle_path, &st, err, sizeof(err)) == 0) {
                    if (zc_aot_loader_init(g_aot_dir, exe_path, 0u) == 0) {
                        zc_aot_loader_reset();
                        ZC_LOGI(TAG, "macOS AOT bundle ready: %u blocks, %u insns in %u ms",
                                st.block_count, st.insn_count, st.elapsed_ms);
                        pre_rc = 0;
                    } else {
                        zc_aot_loader_reset();
                    }
                } else {
                    ZC_LOGW(TAG, "macOS AOT compilation skipped/failed (%s) — interpreter fallback active", err);
                }
            }
        }
#else
        int pre_rc = zc_aot_loader_init(g_aot_dir, exe_path, 0u);
        zc_aot_loader_reset();
        if (pre_rc != 0) {
            const char *zc_appdir = getenv("ZC_APPDIR");
            if (!zc_appdir || !zc_appdir[0]) zc_appdir = getenv("APPDIR");
            if (zc_appdir && zc_appdir[0]) {
                char app_aot_dir[1152];
                snprintf(app_aot_dir, sizeof(app_aot_dir), "%s/usr/share/zucompleluxe", zc_appdir);
                if (zc_aot_loader_init(app_aot_dir, exe_path, 0u) == 0) {
                    zc_aot_loader_reset();
                    snprintf(g_aot_dir, sizeof(g_aot_dir), "%s", app_aot_dir);
                    pre_rc = 0;
                } else {
                    zc_aot_loader_reset();
                }
            }
        }
        if (pre_rc != 0) {
            char aot_so[1152];
            snprintf(aot_so, sizeof(aot_so), "%s/libzuma_aot.so", g_aot_dir);
            ZcAotCompileStats st = {0};
            char err[256] = {0};
            ZC_LOGI(TAG, "Compiling AOT ELF64 cache %s from %s ...", aot_so, exe_path);
            if (zc_aot_compile_pe_to_elf(exe_path, ZC_AOT_ARCH_X86_64, aot_so, &st, err, sizeof(err)) == 0) {
                chmod(aot_so, 0755);
                if (zc_aot_loader_init(g_aot_dir, exe_path, 0u) == 0) {
                    zc_aot_loader_reset();
                    ZC_LOGI(TAG, "AOT ELF64 ready: %u blocks, %u insns, %u KB in %u ms",
                            st.block_count, st.insn_count, (st.elf_bytes + 1023u) / 1024u, st.elapsed_ms);
                    pre_rc = 0;
                } else {
                    zc_aot_loader_reset();
                }
            } else {
                ZC_LOGW(TAG, "AOT compile failed (%s)", err[0] ? err : "unknown error");
            }
            /* Fallback: if target folder is NTFS/noexec, store executable ELF64 in ~/.cache/ZuCompleluxe/aot/<sha>/ */
            if (pre_rc != 0) {
                uint8_t sha[32];
                char hex[65];
                const char *home = getenv("HOME");
                if (home && home[0] && zc_sha256_file(exe_path, sha) == 0) {
                    for (int k = 0; k < 32; ++k) snprintf(hex + k * 2, 3, "%02x", sha[k]);
                    char cache_top[1024], cache_app[1024], cache_base[1024], cache_dir[1152], cache_so[1280];
                    snprintf(cache_top, sizeof(cache_top), "%s/.cache", home);
                    mkdir(cache_top, 0755);
                    snprintf(cache_app, sizeof(cache_app), "%s/.cache/ZuCompleluxe", home);
                    mkdir(cache_app, 0755);
                    snprintf(cache_base, sizeof(cache_base), "%s/.cache/ZuCompleluxe/aot", home);
                    mkdir(cache_base, 0755);
                    snprintf(cache_dir, sizeof(cache_dir), "%s/%s", cache_base, hex);
                    mkdir(cache_dir, 0755);
                    snprintf(cache_so, sizeof(cache_so), "%s/libzuma_aot.so", cache_dir);
                    if (zc_aot_loader_init(cache_dir, exe_path, 0u) == 0) {
                        zc_aot_loader_reset();
                        snprintf(g_aot_dir, sizeof(g_aot_dir), "%s", cache_dir);
                        pre_rc = 0;
                    } else {
                        zc_aot_loader_reset();
                        if (zc_aot_compile_pe_to_elf(exe_path, ZC_AOT_ARCH_X86_64, cache_so, &st, err, sizeof(err)) == 0) {
                            chmod(cache_so, 0755);
                            snprintf(g_aot_dir, sizeof(g_aot_dir), "%s", cache_dir);
                            ZC_LOGI(TAG, "AOT ELF64 cached in %s (%u blocks, %u ms)",
                                    cache_dir, st.block_count, st.elapsed_ms);
                        }
                    }
                }
            }
        }
#endif
    }

    /* Set up SDL2 video + audio before initializing runner so audio hooks can open mixer cleanly */
    if (headless_frames <= 0) {
        SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
            fprintf(stderr, "[ERROR] SDL_Init failed: %s\n", SDL_GetError());
            return 2;
        }
        if (!skip_checker && should_show_checker(game_dir)) {
            int run_ok = zc_linux_show_dll_checker(exe_path, game_dir, ZUCOMPLELUXE_EDITION_LITE != 0,
                                                   &g_stop, &g_raise_requested);
            SDL_GL_ResetAttributes();
            if (!run_ok) {
                SDL_Quit();
                if (g_runner_lock_fd >= 0) { close(g_runner_lock_fd); g_runner_lock_fd = -1; }
                return 0;
            }
        }
        zc_audio_engine_init(g_aot_dir);
    }

    if (!disable_aot) {
        zc_native_blitter_set_native_lib_dir(g_aot_dir);
        zc_native_runner_set_native_lib_dir(g_aot_dir);
    } else {
        zc_native_runner_set_native_lib_dir(NULL);
    }

    int init_rc = zc_native_runner_init(&g_runner, exe_path, game_dir, trace_calls);
    if (init_rc != 0) {
        fprintf(stderr, "[ERROR] zc_native_runner_init failed (rc=%d) for %s\n", init_rc, exe_path);
        if (headless_frames <= 0) {
            zc_audio_engine_shutdown();
            SDL_Quit();
        }
        return 3;
    }

    ZcNativeAudioCallbacks acb = {
        on_music_load_file,
        on_music_load_mem,
        on_music_play_ex,
        on_music_set_pos,
        on_music_stop,
        on_music_pause,
        on_music_resume,
        on_music_free,
        on_music_set_attrs,
        on_music_is_active,
        on_music_set_global_volume,
        on_music_set_global_pause,
        on_sfx_alloc_buf,
        on_sfx_upload,
        on_sfx_alloc_voice,
        on_sfx_play,
        on_sfx_stop,
        on_sfx_set_pos,
        on_sfx_set_vol,
        on_sfx_set_pan,
        on_sfx_set_freq,
        on_sfx_release,
        on_sfx_is_playing,
        NULL
    };
    zc_native_runner_set_audio_callbacks(&g_runner, &acb);
#if defined(__APPLE__)
    ZcNativeSaveDialogCallbacks scb = { macos_save_file_dialog, NULL, NULL };
    zc_native_runner_set_save_dialog_callbacks(&g_runner, &scb);
#endif
    zc_native_runner_set_initial_fullscreen(&g_runner, start_fullscreen);
    __atomic_store_n(&g_runner_ready, 1, __ATOMIC_RELEASE);

    install_emu_fault_handlers();
    if (pthread_create(&g_emu_thread, NULL, emu_thread_main, NULL) != 0) {
        fprintf(stderr, "[ERROR] Failed to start emulation thread\n");
        zc_native_runner_destroy(&g_runner);
        if (headless_frames <= 0) {
            zc_audio_engine_shutdown();
            SDL_Quit();
        }
        return 4;
    }
    g_emu_thread_started = 1;

    /* ===================================================================== */
    /* Headless Verification Mode (Zero Display Server Required)             */
    /* ===================================================================== */
    if (headless_frames > 0) {
        typedef struct AutoClickEvt { int frame; int x; int y; char btn; int release_frame; int sent; int released; } AutoClickEvt;
        AutoClickEvt clicks[32];
        int n_clicks = 0;
        const char *ac_env = getenv("ZC_AUTO_TEST_CLICKS");
        if (ac_env && ac_env[0]) {
            const char *p = ac_env;
            while (*p && n_clicks < 32) {
                int f = 0, cx = 0, cy = 0;
                char btn = 'L';
                int parsed = sscanf(p, "%d:%d,%d,%c", &f, &cx, &cy, &btn);
                if (parsed >= 3) {
                    clicks[n_clicks].frame = f;
                    clicks[n_clicks].x = cx;
                    clicks[n_clicks].y = cy;
                    clicks[n_clicks].btn = (parsed == 4) ? btn : 'L';
                    clicks[n_clicks].release_frame = f + 4;
                    clicks[n_clicks].sent = 0;
                    clicks[n_clicks].released = 0;
                    n_clicks++;
                }
                const char *semi = strchr(p, ';');
                if (!semi) break;
                p = semi + 1;
            }
        }

        uint32_t max_pixels = 1280u * 720u;
        uint32_t *frame_buf = (uint32_t *)malloc((size_t)max_pixels * sizeof(uint32_t));
        uint32_t fw = 0, fh = 0;
        uint64_t fid = (uint64_t)-1;
        uint64_t last_fid = (uint64_t)-1;
        double t0 = zc_time_now_sec();

        while (!g_stop && !g_emu_exited) {
            uint32_t sw = g_runner.shim.fb_w;
            uint32_t sh = g_runner.shim.fb_h;
            if (sw > 0u && sh > 0u && sw <= 2048u && sh <= 2048u) {
                uint32_t need_px = sw * sh;
                if (need_px > max_pixels) {
                    uint32_t *nb = (uint32_t *)realloc(frame_buf, (size_t)need_px * sizeof(uint32_t));
                    if (nb) {
                        frame_buf = nb;
                        max_pixels = need_px;
                    }
                }
            }
            int copy_rc = zc_native_runner_wait_copy_frame(&g_runner, frame_buf, max_pixels,
                                                           last_fid, 100u, &fw, &fh, &fid);
            if (copy_rc == 1) {
                last_fid = fid;
            }
            for (int ci = 0; ci < n_clicks; ++ci) {
                if (!clicks[ci].sent && g_runner.shim.frames_presented >= (uint64_t)clicks[ci].frame) {
                    clicks[ci].sent = 1;
                    zc_native_runner_push_mouse(&g_runner, clicks[ci].x, clicks[ci].y, 0x0200u, 0u);
                    if (clicks[ci].btn == 'M' || clicks[ci].btn == 'm') {
                        clicks[ci].release_frame = (int)g_runner.shim.frames_presented + 4;
                        zc_native_runner_push_mouse(&g_runner, clicks[ci].x, clicks[ci].y, 0x0207u, 0x0010u);
                    } else if (clicks[ci].btn == 'R' || clicks[ci].btn == 'r') {
                        zc_native_runner_push_mouse(&g_runner, clicks[ci].x, clicks[ci].y, 0x0204u, 0x0002u);
                        zc_native_runner_push_mouse(&g_runner, clicks[ci].x, clicks[ci].y, 0x0205u, 0u);
                        clicks[ci].released = 1;
                    } else {
                        zc_native_runner_push_mouse(&g_runner, clicks[ci].x, clicks[ci].y, 0x0201u, 0x0001u);
                        zc_native_runner_push_mouse(&g_runner, clicks[ci].x, clicks[ci].y, 0x0202u, 0u);
                        clicks[ci].released = 1;
                    }
                    printf("AUTO_CLICK frame=%llu btn=%c at=(%d,%d)\n",
                           (unsigned long long)g_runner.shim.frames_presented,
                           clicks[ci].btn, clicks[ci].x, clicks[ci].y);
                } else if (clicks[ci].sent && !clicks[ci].released &&
                           (clicks[ci].btn == 'M' || clicks[ci].btn == 'm') &&
                           g_runner.shim.frames_presented >= (uint64_t)clicks[ci].release_frame) {
                    clicks[ci].released = 1;
                    zc_native_runner_push_mouse(&g_runner, clicks[ci].x, clicks[ci].y, 0x0208u, 0u);
                }
            }
            if (g_runner.shim.frames_presented >= (uint64_t)headless_frames) {
                zc_native_runner_copy_frame(&g_runner, frame_buf, max_pixels, &fw, &fh, &fid);
                break;
            }
            if ((zc_time_now_sec() - t0) > (double)headless_timeout_sec) {
                fprintf(stderr, "[WARN] Headless timeout (%ds) reached (frames=%llu/%d)\n",
                        headless_timeout_sec,
                        (unsigned long long)g_runner.shim.frames_presented, headless_frames);
                break;
            }
        }

        double elapsed = zc_time_now_sec() - t0;
        uint64_t presented = g_runner.shim.frames_presented;
        uint32_t dlls = g_runner.shim.loaded_dll_count;
        uint64_t calls = g_runner.shim.stats.total_api_calls;
        uint64_t webps = g_runner.shim.webp_hijack_calls;
        int aot_on = zc_aot_loader_is_active();
        uint32_t aot_blks = zc_aot_loader_block_count();

        uint64_t non_black = 0;
        if (fw > 0 && fh > 0 && frame_buf) {
            for (uint32_t i = 0; i < fw * fh; ++i) {
                if ((frame_buf[i] & 0x00FFFFFFu) != 0u) non_black++;
            }
            if (dump_ppm && dump_ppm[0]) {
                if (write_ppm_rgba(dump_ppm, frame_buf, fw, fh) == 0) {
                    printf("PPM saved: %s (%ux%u)\n", dump_ppm, fw, fh);
                }
            }
        }

        printf("HEADLESS_SUMMARY elapsed=%.2fs frames=%llu size=%ux%u non_black=%llu dlls=%u aot=%d blocks=%u webp=%llu api_calls=%llu exited=%d\n",
               elapsed, (unsigned long long)presented, fw, fh, (unsigned long long)non_black,
               dlls, aot_on, aot_blks, (unsigned long long)webps, (unsigned long long)calls, g_emu_exited);

        free(frame_buf);
        g_stop = 1;
        zc_native_runner_request_stop(&g_runner);
        pthread_join(g_emu_thread, NULL);
        __atomic_store_n(&g_runner_ready, 0, __ATOMIC_RELEASE);
        zc_win32_native_dump_summary(&g_runner.shim);
        zc_native_runner_destroy(&g_runner);
        return (presented >= (uint64_t)headless_frames) ? 0 : 5;
    }

    /* ===================================================================== */
    /* Interactive Desktop SDL2 Host Loop                                    */
    /* ===================================================================== */
    int target_w = 640, target_h = 480;
    read_pe_zres_dimensions(exe_path, &target_w, &target_h);
    int fixed_w = target_w, fixed_h = target_h;
    compute_fixed_window_size(target_w, target_h, &fixed_w, &fixed_h);

    Uint32 win_flags = SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_HIDDEN;

    SDL_Window *win = SDL_CreateWindow(
        "Zuma Deluxe - ZuCompleluxe (Native " ZC_PLATFORM_ARCH_NAME ")",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        fixed_w, fixed_h, win_flags);
    if (!win) {
        fprintf(stderr, "[ERROR] SDL_CreateWindow failed: %s\n", SDL_GetError());
        g_stop = 1;
        zc_native_runner_request_stop(&g_runner);
        pthread_join(g_emu_thread, NULL);
        zc_native_runner_destroy(&g_runner);
        zc_audio_engine_shutdown();
        SDL_Quit();
        return 6;
    }

    apply_window_icon(win, game_dir, exe_path);

    SDL_Surface *ws = SDL_GetWindowSurface(win);
    SDL_Renderer *ren = NULL;
    if (!ws) {
        ren = SDL_CreateRenderer(
            win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (!ren) {
            ren = SDL_CreateRenderer(win, -1, 0);
        }
        if (!ren) {
            fprintf(stderr, "[ERROR] SDL_GetWindowSurface and SDL_CreateRenderer failed: %s\n", SDL_GetError());
            SDL_DestroyWindow(win);
            g_stop = 1;
            zc_native_runner_request_stop(&g_runner);
            pthread_join(g_emu_thread, NULL);
            zc_native_runner_destroy(&g_runner);
            zc_audio_engine_shutdown();
            SDL_Quit();
            return 7;
        }
    }

    int refresh_hz = 60;
    {
        SDL_DisplayMode dm;
        int didx = SDL_GetWindowDisplayIndex(win);
        if (didx < 0) didx = 0;
        if (SDL_GetCurrentDisplayMode(didx, &dm) == 0 && dm.refresh_rate > 0) {
            refresh_hz = dm.refresh_rate;
        }
    }
    const double min_present_dt = 1.0 / (double)refresh_hz;

    zc_native_runner_set_hw_pointer(&g_runner, 1);

    uint32_t *cur_argb = (uint32_t *)malloc(128u * 128u * sizeof(uint32_t));
    SDL_Texture *tex = NULL;
    uint32_t tex_w = 0, tex_h = 0;
    uint64_t last_fid = (uint64_t)-1;
    uint32_t last_cursor_gen = 0;
    SDL_Cursor *active_cursor = NULL;
    SDL_Cursor *sys_cursors[6] = {0};
    int is_fullscreen = start_fullscreen;
    int win_shown = 0;
    int has_visible_frame = 0;
    double show_t0 = zc_time_now_sec();
    double last_trim_t = show_t0;
    double last_present_t = 0.0;
    uint32_t fs_gen = 0;
    int cursor_hidden = 0;
    int need_present = 1;
    int force_present = 1;

    while (!g_stop && !g_emu_exited) {
        if (g_raise_requested) {
            g_raise_requested = 0;
            SDL_RestoreWindow(win);
            SDL_ShowWindow(win);
            SDL_RaiseWindow(win);
            if (!ren) ws = SDL_GetWindowSurface(win);
            need_present = 1;
            force_present = 1;
        }

        int win_w = fixed_w, win_h = fixed_h;
        SDL_GetWindowSize(win, &win_w, &win_h);
        if (win_w <= 0) win_w = 1;
        if (win_h <= 0) win_h = 1;

        int out_w = win_w, out_h = win_h;
        if (ren) {
            SDL_GetRendererOutputSize(ren, &out_w, &out_h);
        } else {
            if (!ws) ws = SDL_GetWindowSurface(win);
            if (ws && ws->w > 0 && ws->h > 0) {
                out_w = ws->w;
                out_h = ws->h;
            }
        }
        if (out_w <= 0) out_w = 1;
        if (out_h <= 0) out_h = 1;

        uint32_t active_fw = (tex_w > 0) ? tex_w : (g_runner.shim.fb_w ? g_runner.shim.fb_w : (uint32_t)target_w);
        uint32_t active_fh = (tex_h > 0) ? tex_h : (g_runner.shim.fb_h ? g_runner.shim.fb_h : (uint32_t)target_h);

        float sx = (float)out_w / (float)active_fw;
        float sy = (float)out_h / (float)active_fh;
        float sc = (sx < sy) ? sx : sy;
        if (sc <= 0.0f) sc = 1.0f;
        SDL_Rect dst_rect;
        dst_rect.w = (int)((float)active_fw * sc + 0.5f);
        dst_rect.h = (int)((float)active_fh * sc + 0.5f);
        dst_rect.x = (out_w - dst_rect.w) / 2;
        dst_rect.y = (out_h - dst_rect.h) / 2;

        float dpi_x = (float)out_w / (float)win_w;
        float dpi_y = (float)out_h / (float)win_h;

        int guest_fs = is_fullscreen;
        if (zc_native_runner_poll_fullscreen(&g_runner, &fs_gen, &guest_fs)) {
            if (guest_fs != is_fullscreen) {
                is_fullscreen = guest_fs;
                if (win_shown) {
                    apply_sdl_fullscreen(win, is_fullscreen, fixed_w, fixed_h);
                    if (!ren) ws = NULL;
                }
                need_present = 1;
                force_present = 1;
            }
        }

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
                case SDL_QUIT:
                    g_stop = 1;
                    break;
                case SDL_WINDOWEVENT:
                    if (ev.window.event == SDL_WINDOWEVENT_MINIMIZED) {
                        zc_audio_set_app_paused(1);
                    } else if (ev.window.event == SDL_WINDOWEVENT_RESTORED ||
                               ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
                        zc_audio_set_app_paused(0);
                    }
                    if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                        ev.window.event == SDL_WINDOWEVENT_RESIZED) {
                        if (!ren) ws = NULL;
                        need_present = 1;
                        force_present = 1;
                    } else if (ev.window.event == SDL_WINDOWEVENT_EXPOSED ||
                               ev.window.event == SDL_WINDOWEVENT_RESTORED ||
                               ev.window.event == SDL_WINDOWEVENT_SHOWN) {
                        need_present = 1;
                        force_present = 1;
                    }
                    break;
                case SDL_KEYDOWN:
                case SDL_KEYUP: {
                    int down = (ev.type == SDL_KEYDOWN) ? 1 : 0;
                    if (down && !ev.key.repeat) {
                        int alt = (ev.key.keysym.mod & KMOD_ALT) != 0;
                        if (ev.key.keysym.sym == SDLK_F11 ||
                            (alt && (ev.key.keysym.sym == SDLK_RETURN || ev.key.keysym.sym == SDLK_KP_ENTER))) {
                            is_fullscreen = !is_fullscreen;
                            if (win_shown) {
                                apply_sdl_fullscreen(win, is_fullscreen, fixed_w, fixed_h);
                                if (!ren) ws = NULL;
                            }
                            zc_native_runner_set_guest_fullscreen(&g_runner, is_fullscreen);
                            zc_native_runner_poll_fullscreen(&g_runner, &fs_gen, NULL);
                            need_present = 1;
                            force_present = 1;
                            break;
                        }
                    }
                    uint32_t vk = sdl_key_to_vk(ev.key.keysym.sym, ev.key.keysym.scancode);
                    if (vk != 0u) {
                        zc_native_runner_push_key(&g_runner, vk, down);
                    }
                    break;
                }
                case SDL_MOUSEMOTION:
                case SDL_MOUSEBUTTONDOWN:
                case SDL_MOUSEBUTTONUP: {
                    int raw_x = (ev.type == SDL_MOUSEMOTION) ? ev.motion.x : ev.button.x;
                    int raw_y = (ev.type == SDL_MOUSEMOTION) ? ev.motion.y : ev.button.y;
                    float rx = (float)raw_x * dpi_x;
                    float ry = (float)raw_y * dpi_y;
                    int gx = (int)(((rx - (float)dst_rect.x) / (float)(dst_rect.w > 0 ? dst_rect.w : 1)) * (float)active_fw);
                    int gy = (int)(((ry - (float)dst_rect.y) / (float)(dst_rect.h > 0 ? dst_rect.h : 1)) * (float)active_fh);
                    if (gx < 0) gx = 0;
                    if (gx >= (int)active_fw) gx = (int)active_fw - 1;
                    if (gy < 0) gy = 0;
                    if (gy >= (int)active_fh) gy = (int)active_fh - 1;

                    Uint32 bstate = SDL_GetMouseState(NULL, NULL);
                    uint32_t wp = 0u;
                    if (bstate & SDL_BUTTON(SDL_BUTTON_LEFT))   wp |= 0x0001u;
                    if (bstate & SDL_BUTTON(SDL_BUTTON_RIGHT))  wp |= 0x0002u;
                    if (bstate & SDL_BUTTON(SDL_BUTTON_MIDDLE)) wp |= 0x0010u;

                    uint32_t wmsg = 0x0200u; /* WM_MOUSEMOVE */
                    if (ev.type == SDL_MOUSEBUTTONDOWN) {
                        if (ev.button.button == SDL_BUTTON_LEFT)        { wmsg = 0x0201u; wp |= 0x0001u; }
                        else if (ev.button.button == SDL_BUTTON_RIGHT)  { wmsg = 0x0204u; wp |= 0x0002u; }
                        else if (ev.button.button == SDL_BUTTON_MIDDLE) { wmsg = 0x0207u; wp |= 0x0010u; }
                    } else if (ev.type == SDL_MOUSEBUTTONUP) {
                        if (ev.button.button == SDL_BUTTON_LEFT)        { wmsg = 0x0202u; wp &= ~0x0001u; }
                        else if (ev.button.button == SDL_BUTTON_RIGHT)  { wmsg = 0x0205u; wp &= ~0x0002u; }
                        else if (ev.button.button == SDL_BUTTON_MIDDLE) { wmsg = 0x0208u; wp &= ~0x0010u; }
                    }
                    zc_native_runner_push_mouse(&g_runner, gx, gy, wmsg, wp);
                    break;
                }
                case SDL_MOUSEWHEEL: {
                    int mx = 0, my = 0;
                    SDL_GetMouseState(&mx, &my);
                    float rx = (float)mx * dpi_x;
                    float ry = (float)my * dpi_y;
                    int gx = (int)(((rx - (float)dst_rect.x) / (float)(dst_rect.w > 0 ? dst_rect.w : 1)) * (float)active_fw);
                    int gy = (int)(((ry - (float)dst_rect.y) / (float)(dst_rect.h > 0 ? dst_rect.h : 1)) * (float)active_fh);
                    if (gx < 0) gx = 0;
                    if (gx >= (int)active_fw) gx = (int)active_fw - 1;
                    if (gy < 0) gy = 0;
                    if (gy >= (int)active_fh) gy = (int)active_fh - 1;
                    int32_t delta = (int32_t)(ev.wheel.y * 120);
                    uint32_t wp = ((uint32_t)(delta & 0xFFFF)) << 16;
                    zc_native_runner_push_mouse(&g_runner, gx, gy, 0x020Au /* WM_MOUSEWHEEL */, wp);
                    break;
                }
                default: break;
            }
        }

        if (g_stop) break;

        /* Poll browser launch requests from guest ShellExecuteA/W */
        char url_buf[512];
        if (zc_native_runner_poll_open_url(&g_runner, url_buf, sizeof(url_buf))) {
            spawn_xdg_open(url_buf);
        }

        /* Sync hardware / custom 32-bit ARGB cursor */
        uint32_t cgen = zc_native_runner_get_cursor_gen(&g_runner);
        if (cgen != last_cursor_gen && cur_argb) {
            int mode = 0, cw = 0, ch = 0, hx = 0, hy = 0;
            int npx = zc_native_runner_copy_cursor(&g_runner, &mode, &cw, &ch, &hx, &hy, cur_argb, 128u * 128u);
            last_cursor_gen = cgen;
            if (mode == 5) {
                SDL_ShowCursor(SDL_DISABLE);
                cursor_hidden = 1;
            } else {
                if (cursor_hidden) {
                    SDL_ShowCursor(SDL_ENABLE);
                    cursor_hidden = 0;
                }
                if (mode == 3 && npx > 0 && cw > 0 && ch > 0) {
                    SDL_Surface *csurf = SDL_CreateRGBSurfaceFrom(
                        cur_argb, cw, ch, 32, cw * 4,
                        0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u);
                    if (csurf) {
                        SDL_Cursor *nc = SDL_CreateColorCursor(csurf, hx, hy);
                        SDL_FreeSurface(csurf);
                        if (nc) {
                            SDL_SetCursor(nc);
                            if (active_cursor) SDL_FreeCursor(active_cursor);
                            active_cursor = nc;
                        }
                    }
                } else {
                    SDL_SystemCursor sid = SDL_SYSTEM_CURSOR_ARROW;
                    int slot = 0;
                    if (mode == 1)      { sid = SDL_SYSTEM_CURSOR_HAND;  slot = 1; }
                    else if (mode == 2) { sid = SDL_SYSTEM_CURSOR_IBEAM; slot = 2; }
                    else if (mode == 4) { sid = SDL_SYSTEM_CURSOR_NO;    slot = 4; }
                    if (!sys_cursors[slot]) sys_cursors[slot] = SDL_CreateSystemCursor(sid);
                    if (sys_cursors[slot]) SDL_SetCursor(sys_cursors[slot]);
                }
            }
        }

        /* Fetch and present latest guest framebuffer directly from shared fb_rgba (zero redundant copy) */
#if defined(__GLIBC__)
        double trim_now = zc_time_now_sec();
        if ((trim_now - last_trim_t) >= 5.0) {
            last_trim_t = trim_now;
            malloc_trim(0);
        }
#endif
        uint32_t fw = 0, fh = 0;
        uint64_t fid = last_fid;
        int ready = zc_win32_native_wait_frame(&g_runner.shim, last_fid, 8u, &fw, &fh, &fid);
        if (ready == 1 && fw > 0u && fh > 0u) {
            if (fw != tex_w || fh != tex_h || (ren && !tex)) {
                if (ren) {
                    if (tex) SDL_DestroyTexture(tex);
                    /* fb_rgba stores RGBA bytes in memory (0xAABBGGRR little-endian) */
                    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888,
                                            SDL_TEXTUREACCESS_STREAMING, (int)fw, (int)fh);
                }
                tex_w = fw;
                tex_h = fh;
                compute_fixed_window_size((int)fw, (int)fh, &fixed_w, &fixed_h);
                if (!is_fullscreen) {
                    SDL_SetWindowSize(win, fixed_w, fixed_h);
                    SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
                    if (!ren) ws = NULL;
                }
                force_present = 1;
            }
            pthread_mutex_lock(&g_runner.shim.fb_mtx);
            if (g_runner.shim.fb_rgba && g_runner.shim.fb_w == fw && g_runner.shim.fb_h == fh) {
                if (ren && tex) {
                    SDL_UpdateTexture(tex, NULL, g_runner.shim.fb_rgba, (int)fw * 4);
                }
                if (!has_visible_frame && frame_has_non_black(g_runner.shim.fb_rgba, fw, fh)) {
                    has_visible_frame = 1;
                }
            }
            pthread_mutex_unlock(&g_runner.shim.fb_mtx);
            last_fid = fid;
            need_present = 1;
        }

        if (!win_shown && (has_visible_frame || (zc_time_now_sec() - show_t0) >= 5.0)) {
            if (is_fullscreen) {
                apply_sdl_fullscreen(win, 1, fixed_w, fixed_h);
                if (!ren) ws = NULL;
            }
            SDL_ShowWindow(win);
            SDL_RaiseWindow(win);
            if (!ren) ws = SDL_GetWindowSurface(win);
            win_shown = 1;
            need_present = 1;
            force_present = 1;
#if !defined(ZUCOMPLELUXE_EDITION_LITE) || !ZUCOMPLELUXE_EDITION_LITE
            zc_native_webp_release_disk_cache();
#endif
#if defined(__GLIBC__)
            malloc_trim(0);
#endif
        }

        if (!win_shown) {
            continue;
        }

        if (need_present) {
            double pnow = zc_time_now_sec();
            if (ren) {
                SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
                SDL_RenderClear(ren);
                if (tex && tex_w > 0 && tex_h > 0) {
                    SDL_GetRendererOutputSize(ren, &out_w, &out_h);
                    if (out_w <= 0) out_w = 1;
                    if (out_h <= 0) out_h = 1;
                    compute_aspect_dst_rect(out_w, out_h, tex_w, tex_h, &dst_rect);
                    SDL_RenderCopy(ren, tex, NULL, &dst_rect);
                }
                SDL_RenderPresent(ren);
                need_present = 0;
                force_present = 0;
            } else if (force_present || (pnow - last_present_t) >= min_present_dt) {
                pthread_mutex_lock(&g_runner.shim.fb_mtx);
                present_fb_to_window_surface(
                    win, &ws,
                    g_runner.shim.fb_rgba, g_runner.shim.fb_w, g_runner.shim.fb_h);
                pthread_mutex_unlock(&g_runner.shim.fb_mtx);
                last_present_t = pnow;
                need_present = 0;
                force_present = 0;
            }
        }
    }

    g_stop = 1;
    zc_native_runner_request_stop(&g_runner);
    if (g_emu_thread_started) {
        pthread_join(g_emu_thread, NULL);
    }
    __atomic_store_n(&g_runner_ready, 0, __ATOMIC_RELEASE);

    if (active_cursor) SDL_FreeCursor(active_cursor);
    for (int i = 0; i < 6; ++i) {
        if (sys_cursors[i]) SDL_FreeCursor(sys_cursors[i]);
    }
    free(cur_argb);
    if (tex) SDL_DestroyTexture(tex);
    if (ren) SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);

    zc_audio_engine_shutdown();
    zc_win32_native_dump_summary(&g_runner.shim);
    if (g_runner.shim.crash_pending) {
        char *err_title   = strdup(g_runner.shim.crash_title);
        char *err_summary = strdup(g_runner.shim.crash_summary);
        char *err_path    = strdup(g_runner.shim.crash_path);
        char *err_text    = strdup(g_runner.shim.crash_text);
        zc_native_runner_destroy(&g_runner);
        zc_linux_show_error_report(err_title, err_summary, err_path, err_text,
                                   (ZUCOMPLELUXE_EDITION_LITE != 0) ? 1 : 0);
        free(err_title); free(err_summary); free(err_path); free(err_text);
    } else {
        zc_native_runner_destroy(&g_runner);
    }
    SDL_Quit();
    if (g_runner_lock_fd >= 0) {
        close(g_runner_lock_fd);
        g_runner_lock_fd = -1;
    }
    return 0;
}
