#ifndef ZC_X86_PATCH_EXEC_H
#define ZC_X86_PATCH_EXEC_H

#include "zc_native_cpu.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Execute a single x86-32 instruction at cpu->eip directly in flat cpu->mem.
 * Updates cpu registers, flags, FPU/SSE state, and cpu->eip.
 * Returns 0 on success, -1 on unsupported opcode or fault.
 */
int zc_x86_exec_one(ZcCpu *cpu);

/**
 * Run x86 instructions in flat memory until cpu->eip enters a Win32 stub,
 * exit sentinel, OR an unpatched AOT function/block (unless already inside
 * patched bytes). If max_insns > 0, stops after max_insns instructions.
 * Returns 0 on yield/AOT boundary/sentinel, -1 on error.
 */
int zc_x86_run_patch_or_fallback(ZcCpu *cpu, uint64_t max_insns);

/**
 * Invoke the underlying guest x86 code at `va` bypassing any native C hook
 * registered directly at `va` (following E9 detours when patched).
 */
void zc_call_va_bypass_hook(ZcCpu *cpu, uint32_t va);

#ifdef __cplusplus
}
#endif

#endif /* ZC_X86_PATCH_EXEC_H */
