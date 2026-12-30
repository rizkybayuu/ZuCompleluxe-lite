#ifndef ZC_NATIVE_RUNNER_H
#define ZC_NATIVE_RUNNER_H

#include "zc_win32_native.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ZcNativeRunner {
    ZcWin32Native shim;
    int           initialized;
} ZcNativeRunner;

void zc_native_runner_set_native_lib_dir(const char *native_lib_dir);

int  zc_native_runner_init(ZcNativeRunner *runner, const char *exe_path,
                           const char *game_root, int trace_calls);

void zc_native_runner_set_audio_callbacks(ZcNativeRunner *runner, const ZcNativeAudioCallbacks *cb);
void zc_native_runner_set_save_dialog_callbacks(ZcNativeRunner *runner, const ZcNativeSaveDialogCallbacks *cb);

/**
 * Run execution from current EIP (or pass max_insns == 0 to run until exit/stop).
 * Returns:
 *   0 = paused (max_insns reached)
 *   1 = halted on unimplemented Win32 API
 *   2 = guest exited cleanly
 *  <0 = fault
 */
int  zc_native_runner_step(ZcNativeRunner *runner, uint64_t max_insns);

void zc_native_runner_request_stop(ZcNativeRunner *runner);

void zc_native_runner_push_mouse(ZcNativeRunner *runner, int32_t x, int32_t y,
                                 uint32_t message, uint32_t wparam);
void zc_native_runner_push_key(ZcNativeRunner *runner, uint32_t vk, int down);
void zc_native_runner_push_char(ZcNativeRunner *runner, uint32_t ch);
int  zc_native_runner_is_in_gameplay(const ZcNativeRunner *runner);
int  zc_native_runner_is_text_input_active(const ZcNativeRunner *runner);
int  zc_native_runner_is_gameplay_paused(const ZcNativeRunner *runner);
void zc_native_runner_request_gameplay_pause(ZcNativeRunner *runner);

int  zc_native_runner_copy_frame(ZcNativeRunner *runner, uint32_t *out_rgba, uint32_t max_pixels,
                                 uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id);
int  zc_native_runner_wait_copy_frame(ZcNativeRunner *runner, uint32_t *out_rgba, uint32_t max_pixels,
                                      uint64_t last_frame_id, uint32_t timeout_ms,
                                      uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id);
int  zc_native_runner_wait_swap_frame(ZcNativeRunner *runner, uint32_t **io_buf, uint32_t *io_cap_pixels,
                                      uint64_t last_frame_id, uint32_t timeout_ms,
                                      uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id);

int      zc_native_runner_poll_open_url(ZcNativeRunner *runner, char *out_url, size_t out_cap);
void     zc_native_runner_set_initial_fullscreen(ZcNativeRunner *runner, int is_fs);
int      zc_native_runner_poll_fullscreen(ZcNativeRunner *runner, uint32_t *io_gen, int *out_fs);
void     zc_native_runner_set_guest_fullscreen(ZcNativeRunner *runner, int is_fs);
void     zc_native_runner_set_hw_pointer(ZcNativeRunner *runner, int active);
uint32_t zc_native_runner_get_cursor_gen(ZcNativeRunner *runner);
int      zc_native_runner_copy_cursor(ZcNativeRunner *runner, int *out_mode, int *out_w, int *out_h,
                                      int *out_hot_x, int *out_hot_y, uint32_t *out_argb, size_t max_pixels);

void zc_native_runner_destroy(ZcNativeRunner *runner);

#ifdef __cplusplus
}
#endif

#endif /* ZC_NATIVE_RUNNER_H */
