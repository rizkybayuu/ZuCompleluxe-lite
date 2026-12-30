#ifndef ZC_AOT_COMPILER_H
#define ZC_AOT_COMPILER_H

#include <stddef.h>
#include <stdint.h>
#include "zc_aot_bundle.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ZcAotCompileStats {
    uint32_t block_count;
    uint32_t insn_count;
    uint32_t code_bytes;
    uint32_t elf_bytes;
    uint32_t elapsed_ms;
    uint32_t skipped_unhandled;
} ZcAotCompileStats;

/**
 * Ahead-of-Time binary translator: parses patched x86-32 PE `exe_path`,
 * discovers all reachable + cave/prologue basic blocks, translates them to
 * `target_arch` (ZC_AOT_ARCH_ARM64 or ZC_AOT_ARCH_X86_64), and writes a
 * clean, W^X-compliant, 16 KB page-aligned ELF64 shared library (`out_elf_path`)
 * exporting `zc_aot_get_bundle`.
 *
 * Returns 0 on success, negative on error.
 */
int zc_aot_compile_pe_to_elf(const char *exe_path,
                             uint32_t target_arch,
                             const char *out_elf_path,
                             ZcAotCompileStats *out_stats,
                             char *err_buf,
                             size_t err_cap);

int zc_aot_compile_pe_to_elf_at_base(const char *exe_path,
                                     uint32_t target_arch,
                                     uint32_t target_image_base,
                                     const char *out_elf_path,
                                     ZcAotCompileStats *out_stats,
                                     char *err_buf,
                                     size_t err_cap);

/**
 * Compile patched PE directly into a standalone `.zcaot` bundle file
 * (header + module hash + block index + raw machine code) loaded via
 * strict W^X mmap/mprotect without emitting an external .so or APK.
 */
int zc_aot_compile_pe_to_bundle(const char *exe_path,
                                uint32_t target_arch,
                                const char *out_bundle_path,
                                ZcAotCompileStats *out_stats,
                                char *err_buf,
                                size_t err_cap);

int zc_aot_compile_pe_to_bundle_at_base(const char *exe_path,
                                        uint32_t target_arch,
                                        uint32_t target_image_base,
                                        const char *out_bundle_path,
                                        ZcAotCompileStats *out_stats,
                                        char *err_buf,
                                        size_t err_cap);

#ifdef __cplusplus
}
#endif

#endif /* ZC_AOT_COMPILER_H */
