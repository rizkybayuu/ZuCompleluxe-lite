#ifndef ZC_ICO_EXTRACT_H
#define ZC_ICO_EXTRACT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ZcExtractedPngInfo {
    uint32_t width;
    uint32_t height;
    uint32_t bit_count;
    size_t png_bytes;
} ZcExtractedPngInfo;

/**
 * Extract the best icon from a .ico file (preferring desired_size, or largest
 * available when desired_size == 0) and write it as an RGBA PNG file.
 * Returns 0 on success, negative error code on failure.
 */
int zc_ico_file_to_png(const char *ico_path, const char *png_out_path,
                       uint32_t desired_size, ZcExtractedPngInfo *out_info);

/**
 * Extract the best RT_ICON resource from a PE32 executable (.exe/.dll)
 * (preferring desired_size, or largest available when desired_size == 0)
 * and write it as an RGBA PNG file.
 * Returns 0 on success, negative error code on failure.
 */
int zc_pe_icon_to_png(const char *pe_path, const char *png_out_path,
                      uint32_t desired_size, ZcExtractedPngInfo *out_info);

#ifdef __cplusplus
}
#endif

#endif /* ZC_ICO_EXTRACT_H */
