#ifndef ZC_PE_UPX_H
#define ZC_PE_UPX_H

#include "zc_pe_core.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*zc_upx_log_fn)(const char *msg);

/* Returns true if the loaded PE shows UPX headers (UPX! magic or UPX0/UPX1 sections). */
bool zc_pe_is_upx(const zc_pe_t *pe);

/*
 * Unpacks UPX-compressed PE32 in-memory when UPX is detected.
 * Supports NRV2B (method 2), NRV2D (method 5), NRV2E (method 8), and LZMA (method 14),
 * including UPX CTO call/jmp filters and clean IAT/Import/.rsrc reconstruction.
 * Leaves non-UPX binaries untouched (*out_was_upx = false).
 */
bool zc_pe_ensure_unpacked(zc_pe_t *pe, zc_upx_log_fn logger, bool *out_was_upx);

#ifdef __cplusplus
}
#endif

#endif /* ZC_PE_UPX_H */
