#ifndef ZUMA_LINUX_CHECKER_UI_H
#define ZUMA_LINUX_CHECKER_UI_H

#include <signal.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Show the interactive pre-launch Module & Dependency Checker dialog
 * matching Windows `zumadllchecker.dll`, with classic GroupBoxes,
 * `Developer: Rizky Bayuu` + clickable GitHub & GitLab vector icons,
 * Game/Patch metadata, `[Sidecars]` + `CompMask` 3-way sync with
 * `properties/zucomplexconf.ini`, and `.zres` display diagnostics.
 *
 * Returns 1 if the user clicks "Run", 0 if "Quit" or window closed.
 */
int zc_linux_show_dll_checker(const char *exe_path, const char *game_dir, int is_lite,
                              volatile int *stop_flag, volatile sig_atomic_t *raise_flag);

#ifdef __cplusplus
}
#endif

#endif /* ZUMA_LINUX_CHECKER_UI_H */
