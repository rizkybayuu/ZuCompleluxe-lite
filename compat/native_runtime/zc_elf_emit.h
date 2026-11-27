#ifndef ZC_ELF_EMIT_H
#define ZC_ELF_EMIT_H

#include <stddef.h>
#include <stdint.h>
#include "zc_aot_bundle.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Self-contained SHA-256 helpers for binding libzuma_aot.so to exact patched PEs.
 */
void zc_sha256_mem(const void *data, size_t len, uint8_t out_hash[32]);
int  zc_sha256_file(const char *path, uint8_t out_hash[32]);

/**
 * Emit a minimal, W^X-compliant, 16 KB page-aligned ELF64 shared object (ET_DYN)
 * exporting `zc_aot_get_bundle`.
 *
 * Layout:
 *   PT_LOAD[0] (R):   ELF header, phdrs, .hash, .dynsym, .dynstr, .rodata (bundle metadata)
 *   PT_LOAD[1] (R|X): .text (PC-relative stub + trampoline + compiled blocks)
 *   PT_LOAD[2] (R|W): .dynamic
 *
 * @param target_arch         ZC_AOT_ARCH_ARM64 or ZC_AOT_ARCH_X86_64
 * @param header              Populated bundle header (offsets & sizes will be finalized)
 * @param modules             Array of module hashes
 * @param blocks              Array of compiled block entries (relative to code_base)
 * @param code_bytes          Raw .text payload starting with the zc_aot_get_bundle stub
 * @param code_size           Size of code_bytes
 * @param stub_entry_off      Byte offset of zc_aot_get_bundle inside code_bytes (usually 0)
 * @param stub_patch_vaddr_cb Optional callback or fixed stub patch descriptors:
 *                            rodata_vaddr and code_vaddr are passed if caller wants to patch stub,
 *                            OR stub is already PC-relative via known alignment deltas.
 * @param out_elf_path        Output path for libzuma_aot.so
 * @return 0 on success, negative on error.
 */
typedef int (*ZcElfPatchStubFn)(uint8_t *code_buf, size_t code_size,
                                uint64_t code_vaddr, uint64_t rodata_vaddr,
                                void *user_ctx);

int zc_elf_emit_shared_object(
    uint32_t target_arch,
    const ZcAotBundleHeader *header,
    const ZcAotModuleHash *modules,
    const ZcAotBlockEntry *blocks,
    uint8_t *code_buf,
    size_t code_size,
    uint32_t stub_entry_off,
    ZcElfPatchStubFn patch_stub_fn,
    void *patch_stub_ctx,
    const char *out_elf_path,
    uint32_t *out_elf_bytes);

#ifdef __cplusplus
}
#endif

#endif /* ZC_ELF_EMIT_H */
