#ifndef ZC_AOT_BUNDLE_H
#define ZC_AOT_BUNDLE_H

#include <stdint.h>
#include "zc_native_cpu.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_AOT_BUNDLE_MAGIC    0x544F4143u /* 'CAOT' */
#define ZC_AOT_BUNDLE_VERSION  2u

#define ZC_AOT_ARCH_ARM64      1u
#define ZC_AOT_ARCH_X86_64     2u

typedef struct ZcAotModuleHash {
    uint32_t image_base;
    uint32_t image_size;
    uint8_t  sha256[32];
    char     name[64];
} ZcAotModuleHash;

typedef struct ZcAotBlockEntry {
    uint32_t guest_va;
    uint32_t code_offset;   /* Byte offset relative to code_base (trampoline + blocks) */
    uint16_t guest_bytes;
    uint16_t insn_count;
} ZcAotBlockEntry;

typedef struct ZcAotBundleHeader {
    uint32_t magic;         /* ZC_AOT_BUNDLE_MAGIC */
    uint32_t version;       /* ZC_AOT_BUNDLE_VERSION */
    uint32_t arch;          /* ZC_AOT_ARCH_ARM64 or ZC_AOT_ARCH_X86_64 */
    uint32_t flags;         /* Reserved (0) */
    uint32_t trampoline_off;/* Byte offset relative to code_base */
    uint32_t block_count;
    uint32_t code_size;     /* Total executable bytes starting at code_base */
    uint32_t module_count;
    uint64_t build_timestamp;
    /* Followed immediately in .rodata by:
     *   ZcAotModuleHash modules[module_count];
     *   ZcAotBlockEntry blocks[block_count];
     */
} ZcAotBundleHeader;

/* Exported by generated libzuma_aot.so */
typedef const ZcAotBundleHeader *(*ZcAotGetBundleFn)(const uint8_t **out_code_base);

/* Shared native block execution loop trampoline ABI (matches ZcJitLoopFn) */
typedef uint32_t (*ZcAotLoopFn)(ZcCpu *c, uint64_t max_insns,
                                uint32_t expected_ret_va, uint32_t min_unwind_esp,
                                void *block_pages);

#ifdef __cplusplus
}
#endif

#endif /* ZC_AOT_BUNDLE_H */
