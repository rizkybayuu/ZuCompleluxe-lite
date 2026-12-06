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

/* Returns true if the PE is a PopCap DRM outer container wrapping an inner PE32 via !popcapdrmprotect!. */
bool zc_pe_is_popcap_container(const zc_pe_t *pe);

/*
 * Extracts the immutable outer PopCap/Steam container prefix [0 .. inner_mz_off)
 * when a container is detected (clearing outer Authenticode DataDirectory[SECURITY] in the copy).
 * Returns false for non-container executables or encrypted/trial containers lacking a plaintext inner PE32.
 */
bool zc_pe_extract_container_envelope(
    const uint8_t *raw_data,
    size_t raw_size,
    uint8_t **out_prefix,
    size_t *out_prefix_len
);

/*
 * Re-wraps a patched inner PE32 inside its preserved outer DRM container prefix and
 * "!popcapdrmprotend!\0\0\0\0" trailer, recomputing the outer PE OptionalHeader CheckSum.
 */
bool zc_pe_rewrap_container(
    const uint8_t *prefix,
    size_t prefix_len,
    const zc_pe_t *inner_pe,
    uint8_t **out_buf,
    size_t *out_len
);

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
