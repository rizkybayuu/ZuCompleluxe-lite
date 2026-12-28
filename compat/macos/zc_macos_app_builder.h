#ifndef ZC_MACOS_APP_BUILDER_H
#define ZC_MACOS_APP_BUILDER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*zc_macos_log_fn)(const char *msg);

/*
 * Creates a lightweight <AppName>.app launcher bundle inside game_dir that invokes
 * zucompleluxe-runner for game_dir without copying any PopCap assets outside game_dir.
 * Returns 0 on success.
 */
int zc_macos_build_game_app(
    const char *game_dir,
    const char *self_dir,
    const char *app_name,
    const char *icon_png_path,
    zc_macos_log_fn logger,
    char *out_app_path,
    size_t out_app_cap
);

/* Removes the generated <AppName>.app launcher bundle from game_dir. */
void zc_macos_cleanup_game_app(const char *game_dir, const char *app_name);

#ifdef __cplusplus
}
#endif

#endif /* ZC_MACOS_APP_BUILDER_H */
