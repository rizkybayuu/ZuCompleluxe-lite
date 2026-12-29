#ifndef ZC_MACOS_BRIDGE_H
#define ZC_MACOS_BRIDGE_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Returns 1 on folder selected (out_path filled), 0 on cancel, -1 on failure. */
int  zc_macos_pick_folder(const char *start_dir, const char *title, char *out_path, size_t out_sz);

/* Opens an HTTP/HTTPS URL via NSWorkspace. */
int  zc_macos_save_file(const char *start_dir, const char *suggested_name, const char *title, const char *def_ext, char *out_path, size_t out_sz);
void zc_macos_open_url(const char *url);

/* Queries macOS system appearance (macOS 10.14+ Dark Mode). */
bool zc_macos_is_dark_mode(void);

/* Resolves Contents/Resources directory of the active .app bundle. */
bool zc_macos_get_resources_dir(char *out_dir, size_t out_sz);

/* Resolves ~/Library/Application Support/ZuCompleluxe. */
bool zc_macos_get_config_dir(char *out_dir, size_t out_sz);

/* Resolves ~/Library/Caches/ZuCompleluxe. */
bool zc_macos_get_cache_dir(char *out_dir, size_t out_sz);

#ifdef __cplusplus
}
#endif

#endif /* ZC_MACOS_BRIDGE_H */
