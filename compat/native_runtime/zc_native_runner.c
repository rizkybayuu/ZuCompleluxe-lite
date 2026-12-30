#include "zc_native_runner.h"
#include "zc_aot_loader.h"
#include "zc_native_blitter_inject.h"
#include "../common/zc_edition_caps.h"
#if ZC_HAS_WEBP
#include "zc_native_webp_inject.h"
#endif
#include "zc_x86_patch_exec.h"
#include "../common/zc_platform.h"

#if ((defined(__ANDROID__) || defined(__APPLE__)) && (defined(__aarch64__) || defined(__x86_64__))) || (!defined(__ANDROID__) && !defined(__APPLE__) && defined(__x86_64__))
#include "zc_aot_compiler.h"
#include "zc_elf_emit.h"
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <stdio.h>
#include <string.h>

#define TAG "ZC_NAT_RUN"

static char g_runner_native_lib_dir[1024] = {0};

static void on_dll_loaded_pre_init(ZcWin32Native *shim, const ZcNativePeImage *img) {
#if ZC_HAS_WEBP
    zc_native_webp_on_dll_loaded(shim, img);
#endif
#if !defined(__ANDROID__) && !defined(__APPLE__) && defined(__x86_64__)
    if (!img || !img->is_dll || !img->path[0]) return;
    if (!zc_aot_loader_is_active()) return;
    if (img->image_base == 0u) return;
    int relocated = (img->image_base != img->preferred_base);

    const char *home = getenv("HOME");
    if (!home || !home[0]) return;

    uint8_t sha[32];
    if (zc_sha256_file(img->path, sha) != 0) return;

    char hex16[17];
    for (int k = 0; k < 8; ++k) {
        snprintf(hex16 + k * 2, 3, "%02x", sha[k]);
    }
    hex16[16] = '\0';

    char dir_buf[1024], cache_so[1152], tmp_so[1200];
    snprintf(dir_buf, sizeof(dir_buf), "%s/.cache", home);
    mkdir(dir_buf, 0755);
    snprintf(dir_buf, sizeof(dir_buf), "%s/.cache/ZuCompleluxe", home);
    mkdir(dir_buf, 0755);
    snprintf(dir_buf, sizeof(dir_buf), "%s/.cache/ZuCompleluxe/aot", home);
    mkdir(dir_buf, 0755);

    if (relocated) {
        snprintf(cache_so, sizeof(cache_so), "%s/dll_%s_%08x.so", dir_buf, hex16, img->image_base);
    } else {
        snprintf(cache_so, sizeof(cache_so), "%s/dll_%s.so", dir_buf, hex16);
    }
    if (zc_aot_loader_add_module(cache_so, img->path, img->image_base) == 0) {
        return;
    }

    snprintf(tmp_so, sizeof(tmp_so), "%s.tmp.%ld", cache_so, (long)getpid());
    ZcAotCompileStats st = {0};
    char err[256] = {0};
    int crc = relocated
        ? zc_aot_compile_pe_to_elf_at_base(img->path, ZC_AOT_ARCH_X86_64, img->image_base, tmp_so, &st, err, sizeof(err))
        : zc_aot_compile_pe_to_elf(img->path, ZC_AOT_ARCH_X86_64, tmp_so, &st, err, sizeof(err));
    if (crc == 0) {
        chmod(tmp_so, 0755);
        if (rename(tmp_so, cache_so) == 0) {
            if (zc_aot_loader_add_module(cache_so, img->path, img->image_base) == 0) {
                ZC_LOGI(TAG, "Cached sidecar AOT %s -> %s (%u blocks, %u ms)",
                        img->module_name, cache_so, st.block_count, st.elapsed_ms);
            }
        } else {
            unlink(tmp_so);
        }
    } else {
        unlink(tmp_so);
    }
#elif (defined(__ANDROID__) || defined(__APPLE__)) && (defined(__aarch64__) || defined(__x86_64__))
    if (!img || !img->is_dll || !img->path[0]) return;
    if (!zc_aot_loader_is_active()) return;
    if (img->image_base == 0u) return;
    int relocated = (img->image_base != img->preferred_base);

    char cache_dir[1024] = {0};
    zc_aot_loader_get_cache_dir(cache_dir, sizeof(cache_dir));
    if (!cache_dir[0]) return;
    mkdir(cache_dir, 0755);

    uint8_t sha[32];
    if (zc_sha256_file(img->path, sha) != 0) return;

    char hex16[17];
    for (int k = 0; k < 8; ++k) {
        snprintf(hex16 + k * 2, 3, "%02x", sha[k]);
    }
    hex16[16] = '\0';

#if defined(__aarch64__)
    const uint32_t arch = ZC_AOT_ARCH_ARM64;
    const char *arch_str = "arm64-v8a";
#else
    const uint32_t arch = ZC_AOT_ARCH_X86_64;
    const char *arch_str = "x86_64";
#endif

    char cache_bundle[1152], tmp_bundle[1200];
    if (relocated) {
        snprintf(cache_bundle, sizeof(cache_bundle), "%s/dll_%s_%s_%08x.zcaot", cache_dir, arch_str, hex16, img->image_base);
    } else {
        snprintf(cache_bundle, sizeof(cache_bundle), "%s/dll_%s_%s.zcaot", cache_dir, arch_str, hex16);
    }
    if (zc_aot_loader_add_bundle(cache_bundle, img->path, img->image_base) == 0) {
        return;
    }

    snprintf(tmp_bundle, sizeof(tmp_bundle), "%s.tmp.%ld", cache_bundle, (long)getpid());
    ZcAotCompileStats st = {0};
    char err[256] = {0};
    int crc = relocated
        ? zc_aot_compile_pe_to_bundle_at_base(img->path, arch, img->image_base, tmp_bundle, &st, err, sizeof(err))
        : zc_aot_compile_pe_to_bundle(img->path, arch, tmp_bundle, &st, err, sizeof(err));
    if (crc == 0) {
        if (rename(tmp_bundle, cache_bundle) == 0) {
            if (zc_aot_loader_add_bundle(cache_bundle, img->path, img->image_base) == 0) {
                ZC_LOGI(TAG, "Cached sidecar AOT bundle %s -> %s (%u blocks, %u ms)",
                        img->module_name, cache_bundle, st.block_count, st.elapsed_ms);
            }
        } else {
            unlink(tmp_bundle);
        }
    } else {
        unlink(tmp_bundle);
    }
#endif
}

void zc_native_runner_set_native_lib_dir(const char *native_lib_dir) {
    if (native_lib_dir && native_lib_dir[0]) {
        snprintf(g_runner_native_lib_dir, sizeof(g_runner_native_lib_dir), "%s", native_lib_dir);
    } else {
        g_runner_native_lib_dir[0] = '\0';
    }
}

int zc_native_runner_init(ZcNativeRunner *runner, const char *exe_path,
                          const char *game_root, int trace_calls) {
    if (!runner || !exe_path || !game_root) return -1;
    memset(runner, 0, sizeof(*runner));

    zc_aot_table_reset();

    if (zc_win32_native_init(&runner->shim, game_root, trace_calls) != 0) {
        return -2;
    }
    zc_win32_native_set_dll_hook(&runner->shim, on_dll_loaded_pre_init);
    zc_win32_native_set_dll_post_init_hook(&runner->shim, zc_native_blitter_on_dll_loaded);

    if (zc_native_pe_load_file(&runner->shim.arena, exe_path, 0,
                               zc_win32_native_resolve_import,
                               &runner->shim, &runner->shim.main_image) != 0) {
        zc_win32_native_destroy(&runner->shim);
        return -3;
    }

    zc_native_blitter_install(&runner->shim);
    /* If OEP jumps via E9 (e.g. GARR stub to .zldr), mark its entry page patched dynamically */
    if (runner->shim.main_image.entry_va != 0u &&
        zc_rd8(runner->shim.arena.base, runner->shim.main_image.entry_va) == 0xE9u) {
        zc_arena_mark_patched(&runner->shim.arena, runner->shim.main_image.entry_va & ~0xFFFu, 0x1000u);
    }

    if (zc_aot_loader_init(g_runner_native_lib_dir, exe_path,
                           runner->shim.main_image.image_base) != 0) {
        ZC_LOGW(TAG, "libzuma_aot.so unavailable or SHA-256 mismatch; running x86 interpreter fallback");
    }
    if (runner->shim.main_image.entry_va != 0u &&
        zc_rd8(runner->shim.arena.base, runner->shim.main_image.entry_va) == 0xE9u) {
        zc_aot_loader_invalidate_range(runner->shim.main_image.entry_va & ~0xFFFu, 0x1000u);
    }

    zc_wr32(runner->shim.arena.base, ZC_GUEST_PEB_BASE + 0x08u,
            runner->shim.main_image.image_base);

    /* Push exit sentinel onto main stack top */
    zc_wr32(runner->shim.arena.base, ZC_GUEST_STACK_TOP, ZC_GUEST_EXIT_SENTINEL);

    zc_cpu_init_main(&runner->shim.main_cpu, &runner->shim.arena, &runner->shim,
                     runner->shim.main_image.entry_va, ZC_GUEST_TEB_BASE,
                     ZC_GUEST_STACK_TOP);

    runner->initialized = 1;
    return 0;
}

void zc_native_runner_set_audio_callbacks(ZcNativeRunner *runner, const ZcNativeAudioCallbacks *cb) {
    if (!runner || !runner->initialized) return;
    zc_win32_native_set_audio_callbacks(&runner->shim, cb);
}

void zc_native_runner_set_save_dialog_callbacks(ZcNativeRunner *runner, const ZcNativeSaveDialogCallbacks *cb) {
    if (!runner || !runner->initialized) return;
    zc_win32_native_set_save_dialog_callbacks(&runner->shim, cb);
}

int zc_native_runner_step(ZcNativeRunner *runner, uint64_t max_insns) {
    if (!runner || !runner->initialized) return -1;
    if (runner->shim.stats.exit_requested) return 2;
    if (runner->shim.stats.halted_on_missing) return 1;

    ZcCpu *c = &runner->shim.main_cpu;
    int rc = zc_native_exec_until_sentinel(c, c->eip, max_insns);

    if (runner->shim.stats.halted_on_missing) return 1;
    if (runner->shim.stats.exit_requested) return 2;
    if (c->eip >= ZC_GUEST_EXIT_SENTINEL && c->eip < ZC_GUEST_SENTINEL_END) {
        runner->shim.stats.exit_requested = 1;
        runner->shim.stats.exit_code = c->eax;
        snprintf(runner->shim.stats.last_halt_reason,
                 sizeof(runner->shim.stats.last_halt_reason),
                 "OEP returned cleanly with EAX=%u", c->eax);
        return 2;
    }
    return (rc < 0) ? -2 : 0;
}

void zc_native_runner_request_stop(ZcNativeRunner *runner) {
    if (!runner || !runner->initialized) return;
    zc_win32_native_signal_stop(&runner->shim);
}

void zc_native_runner_push_mouse(ZcNativeRunner *runner, int32_t x, int32_t y,
                                 uint32_t message, uint32_t wparam) {
    if (!runner || !runner->initialized) return;
    zc_win32_native_push_mouse(&runner->shim, x, y, message, wparam);
}

void zc_native_runner_push_key(ZcNativeRunner *runner, uint32_t vk, int down) {
    if (!runner || !runner->initialized) return;
    zc_win32_native_push_key(&runner->shim, vk, down);
}

void zc_native_runner_push_char(ZcNativeRunner *runner, uint32_t ch) {
    if (!runner || !runner->initialized) return;
    zc_win32_native_push_char(&runner->shim, ch);
}

int zc_native_runner_is_in_gameplay(const ZcNativeRunner *runner) {
    if (!runner || !runner->initialized) return 0;
    return zc_win32_native_is_in_gameplay(&runner->shim);
}

int zc_native_runner_is_text_input_active(const ZcNativeRunner *runner) {
    if (!runner || !runner->initialized) return 0;
    return zc_win32_native_is_text_input_active(&runner->shim);
}

int zc_native_runner_is_gameplay_paused(const ZcNativeRunner *runner) {
    if (!runner || !runner->initialized) return 0;
    return zc_win32_native_is_gameplay_paused(&runner->shim);
}

void zc_native_runner_request_gameplay_pause(ZcNativeRunner *runner) {
    if (!runner || !runner->initialized) return;
    zc_win32_native_request_gameplay_pause(&runner->shim);
}

int zc_native_runner_copy_frame(ZcNativeRunner *runner, uint32_t *out_rgba, uint32_t max_pixels,
                                uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id) {
    if (!runner || !runner->initialized) return -1;
    return zc_win32_native_copy_framebuffer(&runner->shim, out_rgba, max_pixels,
                                            out_w, out_h, out_frame_id);
}

int zc_native_runner_wait_copy_frame(ZcNativeRunner *runner, uint32_t *out_rgba, uint32_t max_pixels,
                                     uint64_t last_frame_id, uint32_t timeout_ms,
                                     uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id) {
    if (!runner || !runner->initialized) return -1;
    return zc_win32_native_wait_copy_framebuffer(&runner->shim, out_rgba, max_pixels,
                                                 last_frame_id, timeout_ms, out_w, out_h, out_frame_id);
}

int zc_native_runner_wait_swap_frame(ZcNativeRunner *runner, uint32_t **io_buf, uint32_t *io_cap_pixels,
                                     uint64_t last_frame_id, uint32_t timeout_ms,
                                     uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id) {
    if (!runner || !runner->initialized) return -1;
    return zc_win32_native_wait_swap_framebuffer(&runner->shim, io_buf, io_cap_pixels,
                                                 last_frame_id, timeout_ms, out_w, out_h, out_frame_id);
}

int zc_native_runner_poll_open_url(ZcNativeRunner *runner, char *out_url, size_t out_cap) {
    if (!runner || !runner->initialized) return 0;
    return zc_win32_native_poll_open_url(&runner->shim, out_url, out_cap);
}

void zc_native_runner_set_initial_fullscreen(ZcNativeRunner *runner, int is_fs) {
    if (!runner || !runner->initialized) return;
    zc_win32_native_set_initial_fullscreen(&runner->shim, is_fs);
}

int zc_native_runner_poll_fullscreen(ZcNativeRunner *runner, uint32_t *io_gen, int *out_fs) {
    if (!runner || !runner->initialized) return 0;
    return zc_win32_native_poll_fullscreen(&runner->shim, io_gen, out_fs);
}

void zc_native_runner_set_guest_fullscreen(ZcNativeRunner *runner, int is_fs) {
    if (!runner || !runner->initialized) return;
    zc_win32_native_set_guest_fullscreen(&runner->shim, is_fs);
}

void zc_native_runner_set_hw_pointer(ZcNativeRunner *runner, int active) {
    if (!runner || !runner->initialized) return;
    zc_win32_native_set_hw_pointer(&runner->shim, active);
}

uint32_t zc_native_runner_get_cursor_gen(ZcNativeRunner *runner) {
    if (!runner || !runner->initialized) return 0u;
    return zc_win32_native_get_cursor_gen(&runner->shim);
}

int zc_native_runner_copy_cursor(ZcNativeRunner *runner, int *out_mode, int *out_w, int *out_h,
                                 int *out_hot_x, int *out_hot_y, uint32_t *out_argb, size_t max_pixels) {
    if (!runner || !runner->initialized) return 0;
    return zc_win32_native_copy_cursor(&runner->shim, out_mode, out_w, out_h,
                                       out_hot_x, out_hot_y, out_argb, max_pixels);
}

void zc_native_runner_destroy(ZcNativeRunner *runner) {
    if (!runner || !runner->initialized) return;
    zc_win32_native_destroy(&runner->shim);
    memset(runner, 0, sizeof(*runner));
}
