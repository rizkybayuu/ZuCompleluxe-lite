#include "zc_macos_updater.h"
#include "../android/patcher/jni/zc_patcher_clay_app.h"
#include "../common/zc_platform.h"

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define TAG "ZcMacUpdater"

static char g_conf_dir[1024] = {0};
static char g_state_dir[1024] = {0};
static char g_cur_ver[64] = "v0.9.0.1";
static bool g_is_lite = false;
static zc_macos_open_url_fn g_open_url = NULL;
static zc_macos_copy_text_fn g_copy_text = NULL;
static zc_macos_exit_app_fn g_exit_app = NULL;
static volatile int g_busy = 0;

void zc_macos_updater_set_conf_dir(const char *conf_dir) {
    snprintf(g_conf_dir, sizeof(g_conf_dir), "%s", conf_dir ? conf_dir : "");
}

void zc_macos_updater_init(const char *state_dir, bool is_lite, const char *current_version) {
    snprintf(g_state_dir, sizeof(g_state_dir), "%s", state_dir ? state_dir : "");
    g_is_lite = is_lite;
    if (current_version && current_version[0]) {
        snprintf(g_cur_ver, sizeof(g_cur_ver), "%s", current_version);
    }
}

void zc_macos_updater_set_host_cbs(zc_macos_open_url_fn open_url,
                                   zc_macos_copy_text_fn copy_text,
                                   zc_macos_exit_app_fn exit_app) {
    g_open_url = open_url;
    g_copy_text = copy_text;
    g_exit_app = exit_app;
}

void zc_macos_updater_cleanup_residuals(const char *argv0) {
    (void)argv0;
    if (!g_state_dir[0]) return;
    char tmp[1280];
    snprintf(tmp, sizeof(tmp), "%s/update_download.tar.gz", g_state_dir);
    unlink(tmp);
}

static bool extract_json_str(const char *json, const char *key, char *out, size_t cap) {
    if (!json || !key || !out || cap == 0) return false;
    out[0] = '\0';
    char pat[128];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return false;
    p = strchr(p + strlen(pat), ':');
    if (!p) return false;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '"') return false;
    p++;
    size_t j = 0;
    while (*p && *p != '"' && j + 1 < cap) {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'n') out[j++] = '\n';
            else if (*p == 'r') out[j++] = '\r';
            else if (*p == 't') out[j++] = '\t';
            else out[j++] = *p;
            p++;
        } else {
            out[j++] = *p++;
        }
    }
    out[j] = '\0';
    return out[0] != '\0';
}

/* Object-depth-safe browser_download_url scanner selecting macOS .tar.gz / .zip assets. */
static bool select_macos_asset_url(const char *json, bool is_lite,
                                   char *out_url, size_t url_cap,
                                   char *out_name, size_t name_cap) {
    const char *key = "\"browser_download_url\"";
    const char *p = json;
    int best_score = -1;
    out_url[0] = '\0';
    out_name[0] = '\0';
    while ((p = strstr(p, key)) != NULL) {
        p += strlen(key);
        const char *q = strchr(p, ':');
        if (!q) break;
        q++;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != '"') continue;
        q++;
        char url[1024];
        size_t j = 0;
        while (*q && *q != '"' && j + 1 < sizeof(url)) {
            url[j++] = *q++;
        }
        url[j] = '\0';
        const char *slash = strrchr(url, '/');
        const char *fname = slash ? (slash + 1) : url;
        if (!strcasestr(fname, "macos")) continue;
        if (!strcasestr(fname, ".tar.gz") && !strcasestr(fname, ".zip")) continue;
        bool name_lite = (strcasestr(fname, "lite") != NULL);
        if (name_lite != is_lite) continue;
        int score = 10;
        if (strcasestr(fname, "universal")) score += 5;
#if defined(__aarch64__)
        if (strcasestr(fname, "arm64")) score += 4;
#else
        if (strcasestr(fname, "x86_64")) score += 4;
#endif
        if (strcasestr(fname, ".tar.gz")) score += 2;
        if (score > best_score) {
            best_score = score;
            snprintf(out_url, url_cap, "%s", url);
            snprintf(out_name, name_cap, "%s", fname);
        }
    }
    return best_score > 0;
}

static bool has_valid_macho_magic(const char *bin_path) {
    FILE *fp = fopen(bin_path, "rb");
    if (!fp) return false;
    unsigned char hdr[4] = {0};
    size_t n = fread(hdr, 1, 4, fp);
    fclose(fp);
    if (n != 4) return false;
    unsigned int m = ((unsigned int)hdr[0] << 24) | ((unsigned int)hdr[1] << 16) |
                     ((unsigned int)hdr[2] << 8)  | (unsigned int)hdr[3];
    /* MH_MAGIC_64 (LE/BE) or FAT_MAGIC / FAT_CIGAM */
    return (m == 0xCFFAEDFEu || m == 0xFEEDFACFu || m == 0xCAFEBABEu || m == 0xBEBAFECAu);
}

static int zc_cmp_semver(const char *a, const char *b) {
    if (!a) a = "";
    if (!b) b = "";
    if (*a == 'v' || *a == 'V') a++;
    if (*b == 'v' || *b == 'V') b++;
    for (int i = 0; i < 4; ++i) {
        long va = 0, vb = 0;
        while (*a >= '0' && *a <= '9') { va = va * 10 + (*a - '0'); a++; }
        while (*b >= '0' && *b <= '9') { vb = vb * 10 + (*b - '0'); b++; }
        if (va != vb) return (va < vb) ? -1 : 1;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
    return 0;
}

static void *check_worker(void *arg) {
    bool is_manual = (arg != NULL);
    const char *repo = g_is_lite ? "rizkybayuu/ZuCompleluxe-lite" : "rizkybayuu/ZuCompleluxe";
    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "/usr/bin/curl -fsSL --max-time 15 -A 'ZuCompleluxe-macOS/%s' "
             "'https://api.github.com/repos/%s/releases/latest' 2>/dev/null",
             g_cur_ver, repo);
    FILE *pp = popen(cmd, "r");
    if (!pp) {
        zc_patcher_app_set_update_state(4, 0, false, "", "", "", "", "", "",
                                        "Failed to run curl for update check.", 0, is_manual);
        __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE);
        return NULL;
    }
    size_t cap = 65536, len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) { pclose(pp); __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE); return NULL; }
    size_t nr;
    while ((nr = fread(buf + len, 1, cap - len - 1, pp)) > 0) {
        len += nr;
        if (len + 4096 >= cap) {
            cap *= 2;
            if (cap > 512 * 1024) break;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) break;
            buf = nb;
        }
    }
    buf[len] = '\0';
    int rc = pclose(pp);
    if (rc != 0 || len < 16) {
        free(buf);
        zc_patcher_app_set_update_state(4, 0, false, "", "", "", "", "", "",
                                        "Could not reach GitHub Releases.", 0, is_manual);
        __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE);
        return NULL;
    }

    char tag[64] = {0}, name[128] = {0}, html[512] = {0}, dl[1024] = {0}, asset[256] = {0};
    extract_json_str(buf, "tag_name", tag, sizeof(tag));
    extract_json_str(buf, "name", name, sizeof(name));
    extract_json_str(buf, "html_url", html, sizeof(html));
    bool has_mac_asset = select_macos_asset_url(buf, g_is_lite, dl, sizeof(dl), asset, sizeof(asset));
    free(buf);

    if (!tag[0]) {
        zc_patcher_app_set_update_state(4, 0, false, "", "", "", "", "", "",
                                        "No release tag found.", 0, is_manual);
    } else if (zc_cmp_semver(tag, g_cur_ver) <= 0) {
        zc_patcher_app_set_update_state(2, 0, false, tag, name, "", html, "", "",
                                        "You are up to date.", 0, is_manual);
    } else {
        zc_patcher_app_set_update_state(3, 0, false, tag, name,
                                        has_mac_asset ? "macOS update ready to download." : "Open releases page to download.",
                                        html, dl, asset,
                                        "New version available!", 0, true);
    }
    __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE);
    return NULL;
}

void zc_macos_updater_check_async(bool is_manual) {
    if (__atomic_exchange_n(&g_busy, 1, __ATOMIC_ACQ_REL) != 0) return;
    zc_patcher_app_set_update_state(1, 0, false, "", "", "", "", "", "",
                                    "Checking GitHub Releases...", 0, is_manual);
    pthread_t th;
    if (pthread_create(&th, NULL, check_worker, is_manual ? (void *)1 : NULL) == 0) {
        pthread_detach(th);
    } else {
        __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE);
    }
}

typedef struct {
    char url[1024];
    char name[256];
    zc_macos_exit_app_fn exit_cb;
} DlArgs;

static void sh_escape_single_upd(const char *in, char *out, size_t cap) {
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

static bool is_safe_https_url(const char *url) {
    if (!url || strncmp(url, "https://", 8) != 0) return false;
    for (const char *p = url; *p; ++p) {
        unsigned char c = (unsigned char)*p;
        if (c == '\'' || c < 0x21 || c >= 0x7F) return false;
    }
    return true;
}

static void *dl_worker(void *arg) {
    DlArgs *da = (DlArgs *)arg;
    if (!is_safe_https_url(da->url)) {
        zc_patcher_app_set_update_state(4, 0, false, "", "", "", "", da->url, da->name,
                                        "Invalid or unsafe update URL.", 0, true);
        free(da);
        __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE);
        return NULL;
    }
    char arc[1280], stage[1280];
    snprintf(arc, sizeof(arc), "%s/%s", g_state_dir[0] ? g_state_dir : "/tmp",
             da->name[0] ? da->name : "update_download.tar.gz");
    snprintf(stage, sizeof(stage), "%s/update_stage", g_state_dir[0] ? g_state_dir : "/tmp");

    zc_patcher_app_set_update_state(5, 0, false, "", "", "", "", da->url, da->name,
                                    "Downloading macOS update...", 25, true);
    char esc_arc[1600], esc_stage[1600];
    sh_escape_single_upd(arc, esc_arc, sizeof(esc_arc));
    sh_escape_single_upd(stage, esc_stage, sizeof(esc_stage));
    char cmd[6144];
    snprintf(cmd, sizeof(cmd),
             "/usr/bin/curl -fsSL --max-time 180 -o '%s' '%s' && "
             "/bin/rm -rf '%s' && /bin/mkdir -p '%s' && "
             "/usr/bin/tar -xf '%s' -C '%s'",
             esc_arc, da->url, esc_stage, esc_stage, esc_arc, esc_stage);
    if (system(cmd) != 0) {
        zc_patcher_app_set_update_state(4, 0, false, "", "", "", "", da->url, da->name,
                                        "Download or extraction failed.", 0, true);
        free(da);
        __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE);
        return NULL;
    }

    char self_exe[1024] = {0};
    zc_get_self_exe_path(self_exe, sizeof(self_exe));
    char new_bin[1408];
    const char *app_bundle = g_is_lite ? "ZuCompleluxe-lite.app" : "ZuCompleluxe.app";
    snprintf(new_bin, sizeof(new_bin), "%s/%s/Contents/MacOS/zucompleluxe-gui", stage, app_bundle);
    if (!has_valid_macho_magic(new_bin)) {
        zc_patcher_app_set_update_state(4, 0, false, "", "", "", "", da->url, da->name,
                                        "Update verification failed: invalid Mach-O header.", 0, true);
        free(da);
        __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE);
        return NULL;
    }

    /* Atomic swap of the enclosing .app bundle if running from one */
    char *app_pos = strstr(self_exe, ".app/Contents/MacOS/");
    if (app_pos) {
        app_pos[4] = '\0';
        char old_app[1280], new_app[1408];
        snprintf(old_app, sizeof(old_app), "%s.old", self_exe);
        snprintf(new_app, sizeof(new_app), "%s/%s", stage, app_bundle);
        char esc_old[1600], esc_new[1600], esc_self[1600];
        sh_escape_single_upd(old_app, esc_old, sizeof(esc_old));
        sh_escape_single_upd(new_app, esc_new, sizeof(esc_new));
        sh_escape_single_upd(self_exe, esc_self, sizeof(esc_self));
        char rm_cmd[2048];
        snprintf(rm_cmd, sizeof(rm_cmd), "/bin/rm -rf '%s'", esc_old);
        (void)system(rm_cmd);
        if (rename(self_exe, old_app) == 0) {
            bool swapped = (rename(new_app, self_exe) == 0);
            if (!swapped && errno == EXDEV) {
                char ditto_cmd[4096];
                snprintf(ditto_cmd, sizeof(ditto_cmd), "/usr/bin/ditto '%s' '%s'", esc_new, esc_self);
                swapped = (system(ditto_cmd) == 0);
            }
            if (swapped) {
                (void)system(rm_cmd);
                zc_patcher_app_mark_pending_auto_repatch();
                zc_patcher_app_set_update_state(6, 0, false, "", "", "", "", "", "",
                                                "Update installed! Restarting...", 100, true);
                char relaunch[1408];
                snprintf(relaunch, sizeof(relaunch), "%s/Contents/MacOS/zucompleluxe-gui", self_exe);
                char *const av[] = { relaunch, "--auto-repatch", NULL };
                execv(relaunch, av);
            } else {
                rename(old_app, self_exe);
            }
        }
    }
    zc_patcher_app_set_update_state(4, 0, false, "", "", "", "", da->url, da->name,
                                    "Could not replace .app bundle automatically.", 0, true);
    free(da);
    __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE);
    return NULL;
}

void zc_macos_updater_download_async(int provider,
                                     const char *download_url,
                                     const char *asset_name,
                                     zc_macos_exit_app_fn exit_cb) {
    (void)provider;
    if (!download_url || !download_url[0]) {
        if (g_open_url) g_open_url("https://github.com/rizkybayuu/ZuCompleluxe/releases/latest");
        return;
    }
    if (__atomic_exchange_n(&g_busy, 1, __ATOMIC_ACQ_REL) != 0) return;
    DlArgs *da = (DlArgs *)calloc(1, sizeof(*da));
    if (!da) { __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE); return; }
    snprintf(da->url, sizeof(da->url), "%s", download_url);
    snprintf(da->name, sizeof(da->name), "%s", asset_name ? asset_name : "");
    da->exit_cb = exit_cb;
    pthread_t th;
    if (pthread_create(&th, NULL, dl_worker, da) == 0) {
        pthread_detach(th);
    } else {
        free(da);
        __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE);
    }
}
