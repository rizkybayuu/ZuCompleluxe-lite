#include "zc_macos_app_builder.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void sanitize_bundle_name(const char *in, char *out, size_t cap) {
    if (!out || cap == 0) return;
    size_t j = 0;
    for (size_t i = 0; in && in[i] && j + 1 < cap; ++i) {
        char c = in[i];
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') {
            continue;
        }
        out[j++] = c;
    }
    while (j > 0 && (out[j - 1] == ' ' || out[j - 1] == '.')) j--;
    out[j] = '\0';
    if (!out[0]) snprintf(out, cap, "Zuma Deluxe");
}

static void mkdir_p_local(const char *path) {
    char tmp[1280];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static void rm_rf_local(const char *path) {
    if (!path || !path[0]) return;
    pid_t pid = fork();
    if (pid == 0) {
        const char *av[] = { "/bin/rm", "-rf", path, NULL };
        execv("/bin/rm", (char *const *)av);
        _exit(127);
    }
}

static void sh_escape_single(const char *in, char *out, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; in && in[i] && j + 5 < cap; ++i) {
        if (in[i] == '\'') {
            memcpy(out + j, "'\\''", 4);
            j += 4;
        } else {
            out[j++] = in[i];
        }
    }
    out[j] = '\0';
}

int zc_macos_build_game_app(
    const char *game_dir,
    const char *self_dir,
    const char *app_name,
    const char *icon_png_path,
    zc_macos_log_fn logger,
    char *out_app_path,
    size_t out_app_cap
) {
    if (!game_dir || !game_dir[0] || !self_dir || !self_dir[0]) return -1;

    char clean_name[128];
    sanitize_bundle_name(app_name, clean_name, sizeof(clean_name));

    char bundle_dir[1280], contents_dir[1344], macos_dir[1408], res_dir[1408];
    snprintf(bundle_dir, sizeof(bundle_dir), "%s/%s.app", game_dir, clean_name);
    snprintf(contents_dir, sizeof(contents_dir), "%s/Contents", bundle_dir);
    snprintf(macos_dir, sizeof(macos_dir), "%s/MacOS", contents_dir);
    snprintf(res_dir, sizeof(res_dir), "%s/Resources", contents_dir);

    mkdir_p_local(macos_dir);
    mkdir_p_local(res_dir);

    char runner_path[1280];
    snprintf(runner_path, sizeof(runner_path), "%s/zucompleluxe-runner", self_dir);

    char esc_runner[1600], esc_game[1600];
    sh_escape_single(runner_path, esc_runner, sizeof(esc_runner));
    sh_escape_single(game_dir, esc_game, sizeof(esc_game));

    char exec_path[1500];
    snprintf(exec_path, sizeof(exec_path), "%s/launch", macos_dir);
    FILE *sf = fopen(exec_path, "w");
    if (!sf) return -2;
    fprintf(sf,
            "#!/bin/sh\n"
            "GAME_DIR='%s'\n"
            "RUNNER='%s'\n"
            "if [ ! -x \"$RUNNER\" ]; then\n"
            "    RUNNER=\"/Applications/ZuCompleluxe.app/Contents/MacOS/zucompleluxe-runner\"\n"
            "fi\n"
            "exec \"$RUNNER\" \"$GAME_DIR\" \"$@\"\n",
            esc_game, esc_runner);
    fclose(sf);
    chmod(exec_path, 0755);

    char plist_path[1480];
    snprintf(plist_path, sizeof(plist_path), "%s/Info.plist", contents_dir);
    FILE *pf = fopen(plist_path, "w");
    if (!pf) return -3;
    fprintf(pf,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
            "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
            "<plist version=\"1.0\">\n"
            "<dict>\n"
            "    <key>CFBundleExecutable</key><string>launch</string>\n"
            "    <key>CFBundleIdentifier</key><string>com.rizkybayuu.zucompleluxe.game</string>\n"
            "    <key>CFBundleName</key><string>%s</string>\n"
            "    <key>CFBundleDisplayName</key><string>%s</string>\n"
            "    <key>CFBundlePackageType</key><string>APPL</string>\n"
            "    <key>CFBundleShortVersionString</key><string>0.9.2</string>\n"
            "    <key>CFBundleVersion</key><string>0.9.2</string>\n"
            #if defined(__aarch64__)
            "    <key>LSMinimumSystemVersion</key><string>11.0</string>\n"
#else
            "    <key>LSMinimumSystemVersion</key><string>10.9</string>\n"
#endif
            "    <key>NSHighResolutionCapable</key><true/>\n"
            "    <key>CFBundleIconFile</key><string>AppIcon</string>\n"
            "</dict>\n"
            "</plist>\n",
            clean_name, clean_name);
    fclose(pf);

    if (icon_png_path && icon_png_path[0]) {
        char esc_icon[1600], esc_res[1600];
        sh_escape_single(icon_png_path, esc_icon, sizeof(esc_icon));
        sh_escape_single(res_dir, esc_res, sizeof(esc_res));
        char cmd[4096];
        snprintf(cmd, sizeof(cmd),
                 "iconset=\"/tmp/zc_ic_$$.iconset\"; rm -rf \"$iconset\"; mkdir -p \"$iconset\" && "
                 "sips -z 128 128 '%s' --out \"$iconset/icon_128x128.png\" >/dev/null 2>&1 && "
                 "sips -z 256 256 '%s' --out \"$iconset/icon_256x256.png\" >/dev/null 2>&1 && "
                 "iconutil -c icns \"$iconset\" -o '%s/AppIcon.icns' >/dev/null 2>&1; "
                 "rm -rf \"$iconset\"",
                 esc_icon, esc_icon, esc_res);
        (void)system(cmd);
    }

    if (out_app_path && out_app_cap > 0) {
        snprintf(out_app_path, out_app_cap, "%s", bundle_dir);
    }
    if (logger) {
        char msg[1400];
        snprintf(msg, sizeof(msg), "[APP] Created macOS game launcher: %s", bundle_dir);
        logger(msg);
    }
    return 0;
}

void zc_macos_cleanup_game_app(const char *game_dir, const char *app_name) {
    if (!game_dir || !game_dir[0]) return;
    char clean_name[128];
    sanitize_bundle_name(app_name, clean_name, sizeof(clean_name));
    char bundle_dir[1280];
    snprintf(bundle_dir, sizeof(bundle_dir), "%s/%s.app", game_dir, clean_name);
    rm_rf_local(bundle_dir);
}
