#ifndef ZC_X86_64_EMIT_H
#define ZC_X86_64_EMIT_H

#include "zc_aot_emit_common.h"
#include "zc_aot_bundle.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_X86_64_STUB_SIZE 32u

/**
 * Emit placeholder NOPs for the 32-byte x86-64 `zc_aot_get_bundle` entry stub.
 */
uint32_t zc_x86_64_emit_entry_stub_placeholder(uint8_t *out_bytes, uint32_t cap_bytes);

/**
 * ZcElfPatchStubFn callback that patches the 32-byte x86-64 `zc_aot_get_bundle`
 * entry stub once final .text and .rodata vaddrs are known.
 */
int zc_x86_64_patch_entry_stub(uint8_t *code_buf, size_t code_size,
                               uint64_t code_vaddr, uint64_t rodata_vaddr,
                               void *user_ctx);

/**
 * Emit the shared x86-64 block dispatch trampoline. Returns emitted byte count.
 */
uint32_t zc_x86_64_emit_loop_trampoline(uint8_t *out_bytes, uint32_t cap_bytes);

/**
 * Compile one x86-32 basic block at `start_va` to x86-64 machine code.
 * Returns emitted byte count (0 if first instruction is unsupported or invalid).
 */
uint32_t zc_x86_64_compile_block(const ZcAotImageView *view, uint32_t start_va,
                                   uint8_t *out_bytes, uint32_t cap_bytes,
                                   ZcAotCompiledBlock *out_info);

#ifdef __cplusplus
}
#endif

#endif /* ZC_X86_64_EMIT_H */
