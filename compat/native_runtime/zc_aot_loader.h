#ifndef ZC_AOT_LOADER_H
#define ZC_AOT_LOADER_H

#include "zc_native_cpu.h"
#include "zc_aot_bundle.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Load `libzuma_aot.so` via dlopen(), validate architecture + bundle magic + SHA-256
 * against `exe_path`, and populate the 2-level O(1) AOT dispatch table (skipping
 * any VA registered as a native C hook via zc_aot_is_native_hook).
 *
 * Returns 0 on success (active), negative if unavailable/mismatch (falls back safely).
 */
void zc_aot_loader_set_cache_dir(const char *cache_dir);
void zc_aot_loader_get_cache_dir(char *out, size_t cap);
int  zc_aot_loader_init(const char *native_lib_dir, const char *exe_path, uint32_t exe_image_base);
int  zc_aot_loader_add_module(const char *so_path, const char *pe_path, uint32_t loaded_image_base);
int  zc_aot_loader_add_bundle(const char *bundle_path, const char *pe_path, uint32_t loaded_image_base);

void zc_aot_loader_reset(void);
void zc_aot_loader_invalidate_range(uint32_t va, uint32_t size);

int      zc_aot_loader_is_active(void);
uint32_t zc_aot_loader_block_count(void);

/**
 * Execute pre-compiled AOT native blocks starting at `c->eip`.
 * Returns number of guest execution handoffs (> 0 if at least one block ran,
 * 0 if current EIP is not in AOT table / needs native hook / Win32 stub / interpreter).
 */
int zc_aot_run(ZcCpu *c, uint64_t max_insns,
               uint32_t expected_ret_va, uint32_t min_unwind_esp);

#ifdef __cplusplus
}
#endif

#endif /* ZC_AOT_LOADER_H */
