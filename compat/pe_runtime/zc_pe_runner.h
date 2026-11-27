#ifndef ZC_PE_RUNNER_H
#define ZC_PE_RUNNER_H

#include "zc_pe_loader.h"
#include "zc_win32_shim.h"
#include <stdint.h>
#include <unicorn/unicorn.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ZcPeRunner {
    uc_engine *uc;
    ZcPeImage exe;
    ZcWin32Shim shim;
    uc_hook hook_stubs;
    uc_hook hook_sentinel;
    uc_hook hook_mem;
    uint32_t current_eip;
    int initialized;
} ZcPeRunner;

/**
 * Initialize Unicorn x86-32 VM, GDT, TEB/PEB, stack, initial heap, stub zone,
 * and load target Zuma.exe from disk with game_root VFS binding.
 */
int zc_pe_runner_init(ZcPeRunner *runner, const char *exe_path,
                      const char *game_root, int trace_calls);

void zc_pe_runner_set_audio_callbacks(ZcPeRunner *runner, const ZcAudioCallbacks *cb);

/**
 * Run up to max_instructions starting at exe.entry_va (OEP).
 */
int zc_pe_runner_run(ZcPeRunner *runner, uint64_t max_instructions);

/**
 * Resume execution from current_eip for up to max_instructions.
 * Returns 0 on normal slice stop, 1 if halted on missing API, 2 if exited, <0 on fault.
 */
int zc_pe_runner_step(ZcPeRunner *runner, uint64_t max_instructions);

void zc_pe_runner_push_mouse(ZcPeRunner *runner, int32_t x, int32_t y,
                             uint32_t message, uint32_t wparam);

void zc_pe_runner_push_key(ZcPeRunner *runner, uint32_t vk, int down);

int zc_pe_runner_copy_frame(ZcPeRunner *runner, uint32_t *out_rgba, uint32_t max_pixels,
                            uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id);

void zc_pe_runner_destroy(ZcPeRunner *runner);

#ifdef __cplusplus
}
#endif

#endif /* ZC_PE_RUNNER_H */
