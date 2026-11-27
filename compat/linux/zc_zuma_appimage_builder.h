#ifndef ZC_ZUMA_APPIMAGE_BUILDER_H
#define ZC_ZUMA_APPIMAGE_BUILDER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*zc_appimg_log_fn)(const char *msg);

/**
 * Builds a standalone native Linux x86_64 <App Name>.AppImage (default: Zuma Deluxe.AppImage)
 * inside <game_dir>/<App Name>.AppImage (mirroring Android's standalone <App Name>.apk builder).
 *
 * Tracks the generated filename in <game_dir>/.zc_linux_appimage so re-patching with a
 * different name or restoring removes the previous .AppImage cleanly.
 *
 * If <game_dir> is on a filesystem that strips +x (e.g. NTFS/FAT32), an executable mirror
 * is also placed at ~/.local/share/ZuCompleluxe/apps/<App Name>.AppImage and returned in
 * out_exec_path so desktop shortcuts and Launch Game work seamlessly.
 *
 * Returns 0 on success, non-zero on failure.
 */
int zc_linux_build_game_appimage(
    const char *game_dir,
    const char *self_dir,
    const char *app_name,
    const char *aot_so_path,
    const char *icon_png_path,
    zc_appimg_log_fn logger,
    char *out_appimage_path,
    size_t out_appimage_sz,
    char *out_exec_path,
    size_t out_exec_sz);

/**
 * Sanitizes an app name into a safe filename stem (strips any trailing .appimage,
 * trims whitespace, defaults to "Zuma Deluxe").
 */
void zc_linux_sanitize_appimage_stem(const char *app_name, char *out, size_t out_sz);

/**
 * Resolves the active standalone .AppImage path for <game_dir> (checking <app_name>.AppImage,
 * .zc_linux_appimage tracking, and NTFS executable mirrors). Returns 1 if an executable
 * AppImage was found, 0 otherwise.
 */
int zc_linux_resolve_game_appimage(const char *game_dir, const char *app_name,
                                   char *out_exec_path, size_t out_exec_sz);

/**
 * Removes any generated <App Name>.AppImage, .zc_linux_appimage, and NTFS mirrors
 * for <game_dir> during restore.
 */
void zc_linux_cleanup_game_appimage_mirrors(const char *game_dir, const char *app_name);

#ifdef __cplusplus
}
#endif

#endif /* ZC_ZUMA_APPIMAGE_BUILDER_H */
