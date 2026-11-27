#ifndef ZC_ARM64_JIT_H
#define ZC_ARM64_JIT_H

#include "zc_native_cpu.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize the dynamic x86-32 -> ARM64 basic-block JIT engine (idempotent).
 * Returns 0 on success, negative if executable code cache cannot be mapped
 * (caller gracefully degrades to zc_x86_exec_one interpreter).
 */
int zc_jit_init(void);

/* Reset compiled block directory and bump cache for a new session (keeps trampoline). */
void zc_jit_reset(void);

/* Invalidate all cached JIT blocks whose 4 KB page(s) overlap [va, va + size). */
void zc_jit_invalidate_range(uint32_t va, uint32_t size);

/* Returns non-zero if the ARM64 JIT engine is initialized and usable. */
int zc_jit_is_available(void);

/* Execute compiled ARM64 basic blocks starting at c->eip, compiling blocks on demand.
 * Stops before any native C hook, Win32 stub, sentinel, non-JITtable x86 opcode,
 * expected_ret_va, c->esp >= min_unwind_esp, stop_flag, or max_insns budget.
 * Returns 1 if >= 1 instruction ran via JIT (caller should re-check loop conditions),
 * or 0 if current c->eip requires single-step interpreter fallback (zc_x86_exec_one).
 */
int zc_jit_run(ZcCpu *c, uint64_t max_insns,
               uint32_t expected_ret_va, uint32_t min_unwind_esp);

#ifdef __cplusplus
}
#endif

#endif /* ZC_ARM64_JIT_H */
