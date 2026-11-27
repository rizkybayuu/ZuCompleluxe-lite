#include "zc_arm64_jit.h"

/* Runtime RWX JIT has been superseded by Ahead-of-Time ELF compilation
 * (`zc_aot_compiler` -> `libzuma_aot.so` -> `zc_aot_loader`).
 * Keep these symbols cleanly stubbed with zero RWX mmap allocations so any
 * legacy callers fall back cleanly to `zc_aot_run` / `zc_x86_exec_one`.
 */

int zc_jit_init(void) {
    return -1;
}

void zc_jit_reset(void) {
}

void zc_jit_invalidate_range(uint32_t va, uint32_t size) {
    (void)va;
    (void)size;
}

int zc_jit_is_available(void) {
    return 0;
}

int zc_jit_run(ZcCpu *c, uint64_t max_insns,
               uint32_t expected_ret_va, uint32_t min_unwind_esp) {
    (void)c;
    (void)max_insns;
    (void)expected_ret_va;
    (void)min_unwind_esp;
    return 0;
}
