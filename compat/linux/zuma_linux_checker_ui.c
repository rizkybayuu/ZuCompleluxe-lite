#include "zuma_linux_checker_ui.h"
#include "../android/patcher/jni/zc_clay_gles.h"
#include "../common/zc_platform.h"
#include "../../src/zuma_abi.h"
#include "zc_font_atlas_ft.h"

#include <SDL2/SDL.h>
#include <png.h>
#include <ctype.h>
#include <dirent.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define MIN_TARGET_W          480
#define MIN_TARGET_H          320
#define ZDC_CLIENT_W          656
#define MODULE_COUNT          24
#define GAMEPLAY_MODULE_COUNT 22
#define RES_MODULE_START      22
#define RES_MODULE_COUNT      2

typedef struct {
    const char *filename;
    const char *disp_name;
    const char *desc;
    bool is_mandatory;
    bool exists;
    bool is_lite_excluded;
    bool enabled;
    bool hover;
} ZcChkModule;

/* Exact Windows module table from src/zumadllchecker.dll.c:53-77 */
static ZcChkModule g_chk_mods[MODULE_COUNT] = {
    { "zumadllchecker.dll",  "zumadllchecker.dll",  "Core Gatekeeper & Integrity Checker",   true,  false, false, true, false },
    { "zumacplxcredit.dll",  "zumacplxcredit.dll",  "Developer Credits Screen Mod",          false, false, false, true, false },
    { "zumacustommap.dll",   "zumacustommap.dll",   "Gauntlet Custom Map Extender",          false, false, false, true, false },
    { "zumatestingkit.dll",  "zumatestingkit.dll",  "Dev Testing Kit & Secret Temple 5",     false, false, false, true, false },
    { "zumawebploader.dll",  "zumawebploader.dll",  "Universal WebP->PNG->JPG->GIF Loader",  false, false, true,  true, false },
    { "zumawebpplayer.dll",  "zumawebpplayer.dll",  "Universal Animated WebP Engine",        false, false, true,  true, false },
    { "zumaoverlay.dll",     "zumaoverlay.dll",     "Stacked Overlay Engine (_overlay..N)",  false, false, true,  true, false },
    { "zumatransition.dll",  "zumatransition.dll",  "Hybrid WebP Screen Transition Engine",  false, false, true,  true, false },
    { "zumaextracurve.dll",  "zumaextracurve.dll",  "Multi-Curve Track Engine (4-10)",       false, false, false, true, false },
    { "zumaextracolor.dll",  "zumaextracolor.dll",  "12-Ball Color Pipeline Engine",         false, false, false, true, false },
    { "zumapriority.dll",    "zumapriority.dll",    "Priority 0..20 Layer & Bake Engine",    false, false, false, true, false },
    { "zumablends.dll",      "zumablends.dll",      "33 Affinity Blend Modes Engine",        false, false, false, true, false },
    { "zumapathattr.dll",    "zumapathattr.dll",    "Curve Engine & Teleport Driver",        false, false, false, true, false },
    { "zumaextraoption.dll", "zumaextraoption.dll", "Adaptive 3-D Visual & Extended Options",false, false, false, true, false },
    { "zumacolorblind.dll",  "zumacolorblind.dll",  "Colorblind Symbol Overlay Engine",      false, false, false, true, false },
    { "zumaerrorreport.dll", "zumaerrorreport.dll", "Modern Clay Error & Crash Reporter",      false, false, false, true, false },
    { "zumaextraskin.dll",   "zumaextraskin.dll",   "Parameterized Level Variants & Skins",    false, false, false, true, false },
    { "zumacustompath.dll",  "zumacustompath.dll",  "Relative Level Asset Path Engine",        false, false, false, true, false },
    { "zumacolorramp.dll",   "zumacolorramp.dll",   "Dynamic Color Ramp-Up & Balance Engine",  false, false, false, true, false },
    { "zumaachievement.dll", "zumaachievement.dll", "Achievements, Trophies & Rewards Engine", false, false, false, true, false },
    { "zumaextraadv.dll",    "zumaextraadv.dll",    "Extra Adventure Progression Engine",      false, false, false, true, false },
    { "zumapopup.dll",       "zumapopup.dll",       "Loading Screen Tips Popup Engine",        false, false, false, true, false },
    /* Category 3: Resolution & Display Driver Modules (22..23) */
    { "zumadisplay.dll",     "zumadisplay.dll",     "Display & Window Driver (F11/DD)",      false, false, false, true, false },
    { "zumareshandler.dll",  "zumareshandler.dll",  "Resolution & UI Layout Patcher",        false, false, false, true, false },
};

/* Exact CompMask mapping from src/zumadllchecker.dll.c:379-397 */
static const int k_mod_to_compmask_idx[MODULE_COUNT] = {
      0, /* 0:  zumadllchecker.dll */
      5, /* 1:  zumacplxcredit.dll */
      4, /* 2:  zumacustommap.dll  */
      6, /* 3:  zumatestingkit.dll */
     10, /* 4:  zumawebploader.dll */
     11, /* 5:  zumawebpplayer.dll */
    130, /* 6:  zumaoverlay.dll    */
    133, /* 7:  zumatransition.dll */
      2, /* 8:  zumaextracurve.dll */
      1, /* 9:  zumaextracolor.dll */
      3, /* 10: zumapriority.dll   */
    131, /* 11: zumablends.dll     */
      9, /* 12: zumapathattr.dll   */
    135, /* 13: zumaextraoption.dll*/
    136, /* 14: zumacolorblind.dll */
    140, /* 15: zumaerrorreport.dll*/
    141, /* 16: zumaextraskin.dll  */
    142, /* 17: zumacustompath.dll */
    143, /* 18: zumacolorramp.dll  */
    144, /* 19: zumaachievement.dll*/
    145, /* 20: zumaextraadv.dll   */
    146, /* 21: zumapopup.dll      */
      7, /* 22: zumadisplay.dll    */
      8  /* 23: zumareshandler.dll */
};

typedef struct {
    char fileName[512];
    char productName[128];
    char fileVersion[64];
    char companyName[128];
    char specialBuild[128];
} ZdcMeta;

typedef struct {
    int  w;
    int  h;
    bool has_zres;
    char ratioStr[48];
} ZdcRes;

typedef struct {
    Clay_Color bg;
    Clay_Color border;
    Clay_Color text_pri;
    Clay_Color text_sec;
    Clay_Color success;
    Clay_Color error;
    Clay_Color warning;
    Clay_Color disabled;
    Clay_Color badge_bg;
    Clay_Color badge_border;
    Clay_Color badge_text;
} ZdcPalette;

static uint32_t rd16le(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t rd32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static Clay_Color zdc_rgb(uint8_t r, uint8_t g, uint8_t b) {
    return (Clay_Color){ (float)r, (float)g, (float)b, 255.0f };
}

static Clay_Color zdc_blend(Clay_Color fg, Clay_Color bg, float alpha) {
    return (Clay_Color){
        fg.r * alpha + bg.r * (1.0f - alpha),
        fg.g * alpha + bg.g * (1.0f - alpha),
        fg.b * alpha + bg.b * (1.0f - alpha),
        255.0f
    };
}

static int file_exists_ci_rel(const char *dir, const char *sub_dir, const char *filename,
                              char *out_abs, size_t out_sz) {
    char dpath[1152];
    if (sub_dir && sub_dir[0]) snprintf(dpath, sizeof(dpath), "%s/%s", dir, sub_dir);
    else snprintf(dpath, sizeof(dpath), "%s", dir);

    char direct[1280];
    snprintf(direct, sizeof(direct), "%s/%s", dpath, filename);
    struct stat st;
    if (stat(direct, &st) == 0 && S_ISREG(st.st_mode)) {
        if (out_abs && out_sz > 0) snprintf(out_abs, out_sz, "%s", direct);
        return 1;
    }
    DIR *dp = opendir(dpath);
    if (!dp) return 0;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (strcasecmp(de->d_name, filename) == 0) {
            snprintf(direct, sizeof(direct), "%s/%s", dpath, de->d_name);
            if (stat(direct, &st) == 0 && S_ISREG(st.st_mode)) {
                if (out_abs && out_sz > 0) snprintf(out_abs, out_sz, "%s", direct);
                closedir(dp);
                return 1;
            }
        }
    }
    closedir(dp);
    return 0;
}

static bool detect_system_dark_mode(void) {
#if defined(__APPLE__)
    FILE *mp = popen("defaults read -g AppleInterfaceStyle 2>/dev/null", "r");
    if (mp) {
        char out[128] = {0};
        if (fgets(out, sizeof(out), mp) != NULL) {
            pclose(mp);
            return (strcasestr(out, "Dark") != NULL);
        }
        pclose(mp);
    }
    return false;
#else
    const char *gtk = getenv("GTK_THEME");
    if (gtk && strcasestr(gtk, "dark") != NULL) return true;
    FILE *pp = popen("gsettings get org.gnome.desktop.interface color-scheme 2>/dev/null", "r");
    if (pp) {
        char out[128] = {0};
        if (fgets(out, sizeof(out), pp) != NULL) {
            pclose(pp);
            if (strstr(out, "prefer-dark") != NULL) return true;
            if (strstr(out, "prefer-light") != NULL) return false;
        } else {
            pclose(pp);
        }
    }
    return true; /* Dark default on Linux when desktop preference is neutral */
#endif
}

static void extract_pe_version_info(const char *exe_path, const char *game_dir, ZdcMeta *meta) {
    memset(meta, 0, sizeof(*meta));
    const char *base = strrchr(exe_path, '/');
    snprintf(meta->fileName, sizeof(meta->fileName), "%s", base ? (base + 1) : exe_path);

    FILE *fp = fopen(exe_path, "rb");
    if (fp) {
        fseek(fp, 0, SEEK_END);
        long fsz = ftell(fp);
        rewind(fp);
        if (fsz >= 0x100 && fsz <= 16L * 1024L * 1024L) {
            uint8_t *buf = (uint8_t *)malloc((size_t)fsz);
            if (buf && fread(buf, 1, (size_t)fsz, fp) == (size_t)fsz) {
                for (long i = 0; i + 52 <= fsz; i += 2) {
                    if (rd32le(buf + i) == 0xFEEF04BDu) {
                        uint32_t ms = rd32le(buf + i + 8);
                        uint32_t ls = rd32le(buf + i + 12);
                        snprintf(meta->fileVersion, sizeof(meta->fileVersion), "%u.%u.%u.%u",
                                 (ms >> 16) & 0xFFFFu, ms & 0xFFFFu,
                                 (ls >> 16) & 0xFFFFu, ls & 0xFFFFu);
                        break;
                    }
                }
                const char *keys[4] = { "ProductName", "FileVersion", "CompanyName", "SpecialBuild" };
                char *outs[4]       = { meta->productName, meta->fileVersion, meta->companyName, meta->specialBuild };
                size_t osz[4]       = { sizeof(meta->productName), sizeof(meta->fileVersion), sizeof(meta->companyName), sizeof(meta->specialBuild) };
                for (int k = 0; k < 4; ++k) {
                    size_t kl = strlen(keys[k]);
                    for (long i = 0; i + (long)(kl * 2 + 12) < fsz; i += 2) {
                        int ok = 1;
                        for (size_t j = 0; j < kl; ++j) {
                            if (rd16le(buf + i + j * 2) != (uint8_t)keys[k][j]) { ok = 0; break; }
                        }
                        if (ok && rd16le(buf + i + kl * 2) == 0) {
                            size_t p = (size_t)i + (kl + 1) * 2;
                            p = (p + 3u) & ~3u;
                            char tmp[128] = {0};
                            size_t o = 0;
                            while (p + 2 <= (size_t)fsz && o + 1 < sizeof(tmp)) {
                                uint16_t ch = (uint16_t)rd16le(buf + p);
                                p += 2;
                                if (ch == 0) break;
                                if (ch >= 32 && ch < 127) tmp[o++] = (char)ch;
                            }
                            if (o > 0 && (k == 1 || outs[k][0] == '\0')) {
                                snprintf(outs[k], osz[k], "%s", tmp);
                            }
                            break;
                        }
                    }
                }
            }
            free(buf);
        }
        fclose(fp);
    }

    if (meta->productName[0] == '\0') strcpy(meta->productName, "Zuma Deluxe");
    if (meta->fileVersion[0] == '\0') strcpy(meta->fileVersion, "1.0.0.1");

    for (char *p = meta->fileVersion; *p; p++) {
        if (*p == ',') {
            *p = '.';
        } else if (*p == ' ') {
            memmove(p, p + 1, strlen(p));
            p--;
        }
    }

    if (meta->companyName[0] == '\0' || strcmp(meta->companyName, "N/A") == 0) {
        strcpy(meta->companyName, "PopCap Games, Inc. (detected)");
    }

    if (meta->specialBuild[0] == '\0' || strcmp(meta->specialBuild, "None") == 0) {
        char launchBuf[512] = {0};
        char pathBuf[1280] = {0};
        if (file_exists_ci_rel(game_dir, NULL, "launch.ini", pathBuf, sizeof(pathBuf))) {
            FILE *lfp = fopen(pathBuf, "rb");
            if (lfp) {
                size_t nr = fread(launchBuf, 1, sizeof(launchBuf) - 1, lfp);
                launchBuf[nr] = '\0';
                fclose(lfp);
            }
        }
        char partnerBuf[1024] = {0};
        if (file_exists_ci_rel(game_dir, "properties", "partner.xml", pathBuf, sizeof(pathBuf))) {
            FILE *pfp = fopen(pathBuf, "rb");
            if (pfp) {
                size_t nr = fread(partnerBuf, 1, sizeof(partnerBuf) - 1, pfp);
                partnerBuf[nr] = '\0';
                fclose(pfp);
            }
        }
        if (strstr(launchBuf, "RealArcade=Yes")) {
            strcpy(meta->specialBuild, "Presented by RealArcade (launch.ini)");
        } else if (strstr(partnerBuf, "real.com")) {
            strcpy(meta->specialBuild, "Presented by RealArcade (partner.xml)");
        } else if (strstr(partnerBuf, "gamehouse.com")) {
            strcpy(meta->specialBuild, "Presented by GameHouse (partner.xml)");
        } else if (strstr(partnerBuf, "zone.msn.com") || strstr(partnerBuf, "msn.com")) {
            strcpy(meta->specialBuild, "Presented by MSN Games (partner.xml)");
        } else if (strstr(partnerBuf, "shockwave.com")) {
            strcpy(meta->specialBuild, "Presented by Shockwave (partner.xml)");
        } else if (strstr(partnerBuf, "bigfish")) {
            strcpy(meta->specialBuild, "Presented by Big Fish Games (partner.xml)");
        } else {
            strcpy(meta->specialBuild, "None detected");
        }
    }
}

static void detect_resolution_info(const char *exe_path, ZdcRes *res) {
    int w = 640, h = 480;
    bool has_zres = false;

    FILE *fp = fopen(exe_path, "rb");
    if (fp) {
        fseek(fp, 0, SEEK_END);
        long fsz = ftell(fp);
        rewind(fp);
        if (fsz >= 0x100 && fsz <= 32L * 1024L * 1024L) {
            uint8_t *buf = (uint8_t *)malloc((size_t)fsz);
            if (buf && fread(buf, 1, (size_t)fsz, fp) == (size_t)fsz) {
                size_t cont_off = 0, cont_len = (size_t)fsz;
                zuma_slice_popcap_container_pe(buf, (size_t)fsz, &cont_off, &cont_len);
                const uint8_t *hdr = buf + cont_off;
                if (cont_len >= 0x40u && hdr[0] == 'M' && hdr[1] == 'Z') {
                    uint32_t pe_off = rd32le(hdr + 0x3Cu);
                    if (pe_off + 24u < (uint32_t)cont_len && memcmp(hdr + pe_off, "PE\0\0", 4) == 0) {
                        uint32_t num_sec = rd16le(hdr + pe_off + 6u);
                        uint32_t opt_sz  = rd16le(hdr + pe_off + 20u);
                        uint32_t sec_off = pe_off + 24u + opt_sz;
                        for (uint32_t i = 0; i < num_sec && sec_off + (i + 1u) * 40u <= (uint32_t)cont_len; ++i) {
                            const uint8_t *sh = hdr + sec_off + i * 40u;
                            uint32_t raw_ptr = rd32le(sh + 20u);
                            uint32_t raw_sz  = rd32le(sh + 16u);
                            if (memcmp(sh, ".zdata\0\0", 8) == 0 &&
                                raw_ptr + 0x1850u <= (uint32_t)cont_len && raw_sz >= 0x1850u &&
                                rd32le(hdr + raw_ptr + 0x1800u) == 0x53455A52u) {
                                int zw = (int)rd32le(hdr + raw_ptr + 0x1848u);
                                int zh = (int)rd32le(hdr + raw_ptr + 0x184Cu);
                                if (zw >= MIN_TARGET_W && zh >= MIN_TARGET_H && zw <= 16384 && zh <= 16384) {
                                    w = zw;
                                    h = zh;
                                    has_zres = true;
                                    break;
                                }
                            }
                            if (memcmp(sh, "GARR", 4) == 0 &&
                                raw_ptr + 0x120u <= (uint32_t)cont_len && raw_sz >= 0x120u &&
                                rd32le(hdr + raw_ptr + 0xD0u) == 0x53455A52u) {
                                has_zres = true;
                                int zw = (int)rd32le(hdr + raw_ptr + 0xD0u + 0x48u);
                                int zh = (int)rd32le(hdr + raw_ptr + 0xD0u + 0x4Cu);
                                if (zw >= MIN_TARGET_W && zh >= MIN_TARGET_H && zw <= 16384 && zh <= 16384) {
                                    w = zw;
                                    h = zh;
                                }
                            } else if (memcmp(sh, ".zres", 5) == 0 &&
                                       raw_ptr + 0x50u <= (uint32_t)cont_len && raw_sz >= 0x50u) {
                                has_zres = true;
                                if (rd32le(hdr + raw_ptr) == 0x53455A52u) {
                                    int zw = (int)rd32le(hdr + raw_ptr + 0x48u);
                                    int zh = (int)rd32le(hdr + raw_ptr + 0x4Cu);
                                    if (zw >= MIN_TARGET_W && zh >= MIN_TARGET_H && zw <= 16384 && zh <= 16384) {
                                        w = zw;
                                        h = zh;
                                    }
                                }
                                break;
                            }
                        }
                    }
                }
            }
            free(buf);
        }
        fclose(fp);
    }

    if (has_zres) {
        if (w < MIN_TARGET_W) w = MIN_TARGET_W;
        if (h < MIN_TARGET_H) h = MIN_TARGET_H;
    }
    res->w = w;
    res->h = h;
    res->has_zres = has_zres;

    if (w * 3 == h * 4) {
        if (w == 640 && h == 480) strcpy(res->ratioStr, "4:3 (VGA Standard)");
        else if (w == 800 && h == 600) strcpy(res->ratioStr, "4:3 (SVGA Standard)");
        else snprintf(res->ratioStr, sizeof(res->ratioStr), "4:3 Standard");
    } else if (w * 9 == h * 16) {
        snprintf(res->ratioStr, sizeof(res->ratioStr), "16:9 (Widescreen)");
    } else if (w * 10 == h * 16) {
        snprintf(res->ratioStr, sizeof(res->ratioStr), "16:10 (Wide)");
    } else if (w * 4 == h * 5) {
        snprintf(res->ratioStr, sizeof(res->ratioStr), "5:4 (Standard)");
    } else if (w * 9 == h * 21) {
        snprintf(res->ratioStr, sizeof(res->ratioStr), "21:9 (Ultrawide)");
    } else {
        float r = (float)w / (float)h;
        snprintf(res->ratioStr, sizeof(res->ratioStr), "%.2f:1 (Custom)", r);
    }
}

static void check_and_load_modules(const char *game_dir, int is_lite) {
    for (int i = 0; i < MODULE_COUNT; ++i) {
        g_chk_mods[i].hover = false;
        if (is_lite && g_chk_mods[i].is_lite_excluded) {
            g_chk_mods[i].exists = false;
            g_chk_mods[i].enabled = false;
            continue;
        }
        char dummy[1280];
        g_chk_mods[i].exists = (file_exists_ci_rel(game_dir, "modules", g_chk_mods[i].filename, dummy, sizeof(dummy)) != 0);
        g_chk_mods[i].enabled = g_chk_mods[i].exists;
    }

    char conf_path[1280];
    if (!file_exists_ci_rel(game_dir, "properties", "zucomplexconf.ini", conf_path, sizeof(conf_path)) &&
        !file_exists_ci_rel(game_dir, "properties", "zucomplexconf.inf", conf_path, sizeof(conf_path))) {
        return;
    }

    FILE *fp = fopen(conf_path, "r");
    if (!fp) return;

    int  sidecar_vals[MODULE_COUNT];
    for (int i = 0; i < MODULE_COUNT; ++i) sidecar_vals[i] = -1;
    int  legacy_blindcolor = -1;
    int  legacy_extrapath  = -1;
    char comp_mask[160] = {0};

    char line[512], sec[64] = {0};
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' ||
                           line[len - 1] == ' '  || line[len - 1] == '\t')) line[--len] = '\0';
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == ';' || *p == '#') continue;
        if (*p == '[') {
            char *rb = strchr(p + 1, ']');
            if (rb) {
                *rb = '\0';
                snprintf(sec, sizeof(sec), "%s", p + 1);
            }
            continue;
        }
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = p, *v = eq + 1;
        char *ke = eq;
        while (ke > k && (ke[-1] == ' ' || ke[-1] == '\t')) *--ke = '\0';
        while (*v == ' ' || *v == '\t') v++;

        if (strcasecmp(sec, "Sidecars") == 0) {
            for (int i = 0; i < MODULE_COUNT; ++i) {
                if (strcasecmp(k, g_chk_mods[i].filename) == 0) {
                    sidecar_vals[i] = (atoi(v) != 0) ? 1 : 0;
                }
            }
            if (strcasecmp(k, "zumablindcolor.dll") == 0) {
                legacy_blindcolor = (atoi(v) != 0) ? 1 : 0;
            }
            if (strcasecmp(k, "zumaextrapath.dll") == 0) {
                legacy_extrapath = (atoi(v) != 0) ? 1 : 0;
            }
        } else if (strcasecmp(sec, "Zuma") == 0 && strcasecmp(k, "CompMask") == 0) {
            snprintf(comp_mask, sizeof(comp_mask), "%s", v);
        }
    }
    fclose(fp);

    size_t mask_len = strlen(comp_mask);
    for (int i = 0; i < MODULE_COUNT; ++i) {
        if (g_chk_mods[i].is_mandatory || !g_chk_mods[i].exists) continue;
        if (is_lite && g_chk_mods[i].is_lite_excluded) continue;
        int val = sidecar_vals[i];
        if (val == -1 && strcmp(g_chk_mods[i].filename, "zumacolorblind.dll") == 0) {
            val = legacy_blindcolor;
        } else if (val == -1 && strcmp(g_chk_mods[i].filename, "zumaextracurve.dll") == 0) {
            val = legacy_extrapath;
        }
        if (val == 0 || val == 1) {
            g_chk_mods[i].enabled = (val != 0);
        } else {
            int ci = k_mod_to_compmask_idx[i];
            if (mask_len >= 124 && ci >= 0 && (size_t)ci < mask_len &&
                (comp_mask[ci] == '0' || comp_mask[ci] == '1')) {
                g_chk_mods[i].enabled = (comp_mask[ci] == '1');
            }
        }
    }
}

static void update_compmask_str(char *buf, size_t cap) {
    size_t len = strlen(buf);
    if (len < 124) return;
    while (len < 144 && len + 1 < cap) {
        buf[len++] = '1';
    }
    buf[len] = '\0';
    for (int i = 0; i < MODULE_COUNT; ++i) {
        int ci = k_mod_to_compmask_idx[i];
        if (ci >= 0 && (size_t)ci < len) {
            buf[ci] = g_chk_mods[i].enabled ? '1' : '0';
        }
    }
}

static void save_conf_sidecars(const char *game_dir, int is_lite) {
    char conf_path[1280], legacy_path[1280] = {0};
    int has_ini = file_exists_ci_rel(game_dir, "properties", "zucomplexconf.ini", conf_path, sizeof(conf_path));
    int has_inf = file_exists_ci_rel(game_dir, "properties", "zucomplexconf.inf", legacy_path, sizeof(legacy_path));
    if (!has_ini) {
        char prop_dir[1152];
        snprintf(prop_dir, sizeof(prop_dir), "%s/properties", game_dir);
        mkdir(prop_dir, 0755);
        snprintf(conf_path, sizeof(conf_path), "%s/zucomplexconf.ini", prop_dir);
    }

    FILE *in = fopen(has_ini ? conf_path : (has_inf ? legacy_path : conf_path), "r");
    char *kept = (char *)calloc(1, 65536);
    size_t kpos = 0;
    if (in && kept) {
        char line[512];
        char cur_sec[64] = {0};
        while (fgets(line, sizeof(line), in)) {
            char trim[512];
            snprintf(trim, sizeof(trim), "%s", line);
            size_t tlen = strlen(trim);
            while (tlen > 0 && (trim[tlen - 1] == '\n' || trim[tlen - 1] == '\r')) trim[--tlen] = '\0';
            char *p = trim;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '[') {
                char *rb = strchr(p + 1, ']');
                if (rb) {
                    *rb = '\0';
                    snprintf(cur_sec, sizeof(cur_sec), "%s", p + 1);
                }
                if (strcasecmp(cur_sec, "Sidecars") == 0) continue;
            }
            if (strcasecmp(cur_sec, "Sidecars") == 0) continue;

            if ((strcasecmp(cur_sec, "Zuma") == 0 || strcasecmp(cur_sec, "PatchOnly") == 0) &&
                strncasecmp(p, "CompMask", 8) == 0) {
                char *eq = strchr(p, '=');
                if (eq) {
                    char mask[160] = {0};
                    char *v = eq + 1;
                    while (*v == ' ' || *v == '\t') v++;
                    snprintf(mask, sizeof(mask), "%s", v);
                    if (strlen(mask) >= 124) {
                        update_compmask_str(mask, sizeof(mask));
                        char updated[256];
                        int n = snprintf(updated, sizeof(updated), "CompMask=%s\n", mask);
                        if (n > 0 && kpos + (size_t)n + 1 < 65536) {
                            memcpy(kept + kpos, updated, (size_t)n);
                            kpos += (size_t)n;
                            continue;
                        }
                    }
                }
            }

            size_t l = strlen(line);
            if (kpos + l + 2 < 65536) {
                memcpy(kept + kpos, line, l);
                kpos += l;
            }
        }
    }
    if (in) fclose(in);

    FILE *out = fopen(conf_path, "w");
    if (out) {
        if (kept && kpos > 0) {
            fwrite(kept, 1, kpos, out);
            if (kept[kpos - 1] != '\n') fputc('\n', out);
        }
        fprintf(out, "[Sidecars]\n");
        for (int i = 0; i < MODULE_COUNT; ++i) {
            if (g_chk_mods[i].is_mandatory) continue;
            if (is_lite && g_chk_mods[i].is_lite_excluded) {
                fprintf(out, "%s=0\n", g_chk_mods[i].filename);
                continue;
            }
            fprintf(out, "%s=%d\n", g_chk_mods[i].filename, g_chk_mods[i].enabled ? 1 : 0);
        }
        fclose(out);
        if (!has_ini && has_inf && legacy_path[0]) {
            unlink(legacy_path);
        }
    }
    free(kept);
}

static void open_url_bg(const char *url) {
    pid_t pid = fork();
    if (pid == 0) {
#if defined(__APPLE__)
        const char *argv[] = {"open", url, NULL};
        execvp("open", (char *const *)argv);
#else
        const char *argv[] = {"xdg-open", url, NULL};
        execvp("xdg-open", (char *const *)argv);
#endif
        _exit(127);
    }
}

static bool pt_hit_elem(Clay_ElementId id, float x, float y) {
    Clay_ElementData ed = Clay_GetElementData(id);
    if (!ed.found) return false;
    Clay_BoundingBox b = ed.boundingBox;
    return (x >= b.x && x <= b.x + b.width && y >= b.y && y <= b.y + b.height);
}

static Clay_String cs(const char *s) {
    return (Clay_String){ .isStaticallyAllocated = false, .length = s ? (int32_t)strlen(s) : 0, .chars = s ? s : "" };
}

static void setup_checker_icon(SDL_Window *win, const char *game_dir) {
    if (!win) return;
    const char *appdir = getenv("ZC_APPDIR");
    if (!appdir || !appdir[0]) appdir = getenv("APPDIR");
    const char *try_paths[2] = { NULL, NULL };
    char p0[1200], p1[1200];
    if (game_dir && game_dir[0]) {
        snprintf(p0, sizeof(p0), "%s/zuma_icon.png", game_dir);
        try_paths[0] = p0;
    }
    if (appdir && appdir[0]) {
        snprintf(p1, sizeof(p1), "%s/zuma.png", appdir);
        try_paths[1] = p1;
    }
    for (int i = 0; i < 2; ++i) {
        if (!try_paths[i]) continue;
        png_image img;
        memset(&img, 0, sizeof(img));
        img.version = PNG_IMAGE_VERSION;
        if (png_image_begin_read_from_file(&img, try_paths[i])) {
            img.format = PNG_FORMAT_RGBA;
            size_t row_bytes = (size_t)img.width * 4u;
            uint8_t *rgba = (uint8_t *)malloc(row_bytes * (size_t)img.height);
            if (rgba) {
                if (png_image_finish_read(&img, NULL, rgba, (png_int_32)row_bytes, NULL)) {
                    SDL_Surface *surf = SDL_CreateRGBSurfaceFrom(
                        rgba, (int)img.width, (int)img.height, 32, (int)row_bytes,
                        0x000000FFu, 0x0000FF00u, 0x00FF0000u, 0xFF000000u);
                    if (surf) {
                        SDL_SetWindowIcon(win, surf);
                        SDL_FreeSurface(surf);
                    }
                }
                free(rgba);
            }
            png_image_free(&img);
            return;
        }
    }
}

static void init_palette(bool is_dark, ZdcPalette *p) {
    if (is_dark) {
        p->bg           = zdc_rgb(32, 32, 36);
        p->border       = zdc_rgb(65, 65, 72);
        p->text_pri     = zdc_rgb(235, 235, 240);
        p->text_sec     = zdc_rgb(160, 160, 168);
        p->success      = zdc_rgb(74, 222, 128);
        p->error        = zdc_rgb(248, 113, 113);
        p->warning      = zdc_rgb(250, 204, 21);
        p->disabled     = zdc_rgb(130, 130, 138);
        p->badge_bg     = zdc_rgb(12, 45, 72);
        p->badge_border = zdc_rgb(56, 189, 248);
        p->badge_text   = zdc_rgb(56, 189, 248);
    } else {
        p->bg           = zdc_rgb(240, 240, 240);
        p->border       = zdc_rgb(180, 180, 185);
        p->text_pri     = zdc_rgb(20, 20, 20);
        p->text_sec     = zdc_rgb(105, 105, 112);
        p->success      = zdc_rgb(22, 128, 61);
        p->error        = zdc_rgb(220, 38, 38);
        p->warning      = zdc_rgb(180, 83, 9);
        p->disabled     = zdc_rgb(130, 130, 135);
        p->badge_bg     = zdc_rgb(224, 242, 254);
        p->badge_border = zdc_rgb(2, 132, 199);
        p->badge_text   = zdc_rgb(2, 132, 199);
    }
}

static void declare_kv_row(int row_idx, const char *label, const char *value, bool is_dev_link,
                           bool gh_hover, bool gl_hover, bool is_dark, const ZdcPalette *p) {
    CLAY(CLAY_IDI("ZDC_KVRow", row_idx), {
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
            .childGap = 6,
            .childAlignment = { .y = is_dev_link ? CLAY_ALIGN_Y_CENTER : CLAY_ALIGN_Y_TOP }
        }
    }) {
        CLAY(CLAY_IDI("ZDC_KVLbl", row_idx), {
            .layout = { .sizing = { CLAY_SIZING_FIXED(92), CLAY_SIZING_FIT(0) } }
        }) {
            CLAY_TEXT(cs(label), {
                .fontId = ZC_FONT_REGULAR, .fontSize = 12,
                .textColor = p->text_sec, .wrapMode = CLAY_TEXT_WRAP_NONE
            });
        }
        if (is_dev_link) {
            Clay_Color gh_bg = gh_hover ? (is_dark ? zdc_rgb(54, 60, 74) : zdc_rgb(214, 224, 238)) : p->bg;
            Clay_Color gl_bg = gl_hover ? (is_dark ? zdc_rgb(54, 60, 74) : zdc_rgb(214, 224, 238)) : p->bg;
            Clay_Color hov_bd = is_dark ? zdc_rgb(92, 110, 140) : zdc_rgb(150, 175, 205);
            CLAY(CLAY_ID("ZDC_DevWrap"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childGap = 6,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY_TEXT(cs(value), {
                    .fontId = ZC_FONT_REGULAR, .fontSize = 12,
                    .textColor = p->text_pri, .wrapMode = CLAY_TEXT_WRAP_NONE
                });
                CLAY(CLAY_ID("ZDC_DevGithubBtn"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIXED(20), CLAY_SIZING_FIXED(20) },
                        .padding = { 2, 2, 2, 2 }
                    },
                    .backgroundColor = gh_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(5),
                    .border = { .color = gh_hover ? hov_bd : (Clay_Color){ 0, 0, 0, 0 }, .width = CLAY_BORDER_OUTSIDE(gh_hover ? 1 : 0) }
                }) {
                    CLAY(CLAY_ID("ZDC_DevGithubIcon"), {
                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) } },
                        .custom = { .customData = (void *)(uintptr_t)(is_dark ? 3 : 5) }
                    }) {}
                }
                CLAY(CLAY_ID("ZDC_DevGitlabBtn"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIXED(20), CLAY_SIZING_FIXED(20) },
                        .padding = { 2, 2, 2, 2 }
                    },
                    .backgroundColor = gl_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(5),
                    .border = { .color = gl_hover ? hov_bd : (Clay_Color){ 0, 0, 0, 0 }, .width = CLAY_BORDER_OUTSIDE(gl_hover ? 1 : 0) }
                }) {
                    CLAY(CLAY_ID("ZDC_DevGitlabIcon"), {
                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) } },
                        .custom = { .customData = (void *)(uintptr_t)4 }
                    }) {}
                }
            }
        } else {
            CLAY(CLAY_IDI("ZDC_KVVal", row_idx), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } }
            }) {
                CLAY_TEXT(cs(value), {
                    .fontId = ZC_FONT_REGULAR, .fontSize = 12,
                    .textColor = p->text_pri, .wrapMode = CLAY_TEXT_WRAP_WORDS
                });
            }
        }
    }
}

static void declare_table_header(int hdr_idx, const ZdcPalette *p) {
    CLAY(CLAY_IDI("ZDC_TblHdr", hdr_idx), {
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
            .padding = { 4, 4, 0, 2 },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
        }
    }) {
        CLAY(CLAY_IDI("ZDC_HdrEn", hdr_idx), {
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(52), CLAY_SIZING_FIT(0) },
                .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            CLAY_TEXT(CLAY_STRING("Enable"), {
                .fontId = ZC_FONT_BOLD, .fontSize = 12,
                .textColor = p->text_sec, .wrapMode = CLAY_TEXT_WRAP_NONE
            });
        }
        CLAY(CLAY_IDI("ZDC_HdrMod", hdr_idx), {
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(156), CLAY_SIZING_FIT(0) },
                .padding = { 10, 0, 0, 0 }
            }
        }) {
            CLAY_TEXT(CLAY_STRING("Module"), {
                .fontId = ZC_FONT_BOLD, .fontSize = 12,
                .textColor = p->text_sec, .wrapMode = CLAY_TEXT_WRAP_NONE
            });
        }
        CLAY(CLAY_IDI("ZDC_HdrDesc", hdr_idx), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } }
        }) {
            CLAY_TEXT(CLAY_STRING("Description"), {
                .fontId = ZC_FONT_BOLD, .fontSize = 12,
                .textColor = p->text_sec, .wrapMode = CLAY_TEXT_WRAP_NONE
            });
        }
        CLAY(CLAY_IDI("ZDC_HdrStat", hdr_idx), {
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(112), CLAY_SIZING_FIT(0) },
                .padding = { 5, 0, 0, 0 }
            }
        }) {
            CLAY_TEXT(CLAY_STRING("Status"), {
                .fontId = ZC_FONT_BOLD, .fontSize = 12,
                .textColor = p->text_sec, .wrapMode = CLAY_TEXT_WRAP_NONE
            });
        }
    }
}

static void declare_module_row(int i, int is_lite, bool is_dark, const ZdcPalette *p) {
    bool is_excluded = (is_lite && g_chk_mods[i].is_lite_excluded);
    bool is_missing  = !g_chk_mods[i].exists;
    bool is_mand     = g_chk_mods[i].is_mandatory;
    bool is_unusable = is_mand || is_missing || is_excluded;
    bool can_toggle  = !is_unusable;
    bool is_hover    = can_toggle && g_chk_mods[i].hover;
    bool is_checked  = g_chk_mods[i].enabled;

    /* Exact checkbox palette from src/zumadllchecker.dll.c:530-582 */
    Clay_Color chk_bg, chk_bd, chk_fg;
    if (is_dark) {
        if (is_excluded) {
            chk_bg = zdc_rgb(36, 36, 40);  chk_bd = zdc_rgb(85, 85, 95);  chk_fg = zdc_rgb(150, 150, 160);
        } else if (is_missing) {
            chk_bg = zdc_rgb(45, 25, 25);  chk_bd = zdc_rgb(160, 45, 45); chk_fg = zdc_rgb(239, 68, 68);
        } else if (is_mand) {
            chk_bg = zdc_rgb(16, 38, 58);  chk_bd = zdc_rgb(56, 189, 248);chk_fg = zdc_rgb(56, 189, 248);
        } else if (is_checked) {
            chk_bg = is_hover ? zdc_rgb(26, 48, 36) : zdc_rgb(20, 38, 28);
            chk_bd = is_hover ? zdc_rgb(74, 222, 128) : zdc_rgb(46, 160, 90);
            chk_fg = zdc_rgb(74, 222, 128);
        } else {
            chk_bg = is_hover ? zdc_rgb(45, 45, 52) : zdc_rgb(35, 35, 40);
            chk_bd = is_hover ? zdc_rgb(100, 100, 115) : zdc_rgb(70, 70, 80);
            chk_fg = zdc_rgb(0, 0, 0);
        }
    } else {
        if (is_excluded) {
            chk_bg = zdc_rgb(242, 242, 245); chk_bd = zdc_rgb(175, 175, 182); chk_fg = zdc_rgb(130, 130, 138);
        } else if (is_missing) {
            chk_bg = zdc_rgb(254, 242, 242); chk_bd = zdc_rgb(239, 68, 68);   chk_fg = zdc_rgb(220, 38, 38);
        } else if (is_mand) {
            chk_bg = zdc_rgb(224, 242, 254); chk_bd = zdc_rgb(2, 132, 199);   chk_fg = zdc_rgb(2, 132, 199);
        } else if (is_checked) {
            chk_bg = is_hover ? zdc_rgb(220, 252, 231) : zdc_rgb(240, 253, 244);
            chk_bd = is_hover ? zdc_rgb(22, 163, 74) : zdc_rgb(34, 197, 94);
            chk_fg = zdc_rgb(22, 128, 61);
        } else {
            chk_bg = is_hover ? zdc_rgb(240, 240, 245) : zdc_rgb(255, 255, 255);
            chk_bd = is_hover ? zdc_rgb(120, 120, 130) : zdc_rgb(170, 170, 175);
            chk_fg = zdc_rgb(0, 0, 0);
        }
    }
    if (is_unusable) {
        chk_bg = zdc_blend(chk_bg, p->bg, 0.50f);
        chk_bd = zdc_blend(chk_bd, p->bg, 0.50f);
        chk_fg = zdc_blend(chk_fg, p->bg, 0.50f);
    }

    Clay_Color name_col = is_unusable ? zdc_blend(p->text_pri, p->bg, 0.70f)
                                      : (is_checked ? p->text_pri : p->disabled);
    Clay_Color desc_col = is_unusable ? zdc_blend(p->text_sec, p->bg, 0.70f)
                                      : (is_checked ? p->text_sec : p->disabled);
    Clay_Color row_bg = is_hover
        ? (is_dark ? zdc_rgb(44, 46, 54) : zdc_rgb(224, 227, 235))
        : (Clay_Color){ 0, 0, 0, 0 };

    CLAY(CLAY_IDI("ZDC_ModRow", i), {
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(20) },
            .padding = { 4, 4, 1, 1 },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = row_bg,
        .cornerRadius = CLAY_CORNER_RADIUS(3)
    }) {
        /* Col 1: Checkbox centered inside 52px column */
        CLAY(CLAY_IDI("ZDC_ModChkSlot", i), {
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(52), CLAY_SIZING_FIXED(18) },
                .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            CLAY(CLAY_IDI("ZDC_ModChkBox", i), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(14), CLAY_SIZING_FIXED(14) } },
                .backgroundColor = chk_bg,
                .cornerRadius = CLAY_CORNER_RADIUS(3),
                .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = chk_bd }
            }) {
                if (is_checked || is_excluded || is_missing) {
                    uint32_t kind = is_checked ? 1u : (is_excluded ? 2u : 3u);
                    uint32_t packed = 0x80000000u | (kind << 24)
                                    | (((uint32_t)(uint8_t)(chk_fg.r + 0.5f)) << 16)
                                    | (((uint32_t)(uint8_t)(chk_fg.g + 0.5f)) << 8)
                                    | ((uint32_t)(uint8_t)(chk_fg.b + 0.5f));
                    CLAY(CLAY_IDI("ZDC_ModChkGlyph", i), {
                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) } },
                        .custom = { .customData = (void *)(uintptr_t)packed }
                    }) {}
                }
            }
        }

        /* Col 2: Module filename */
        CLAY(CLAY_IDI("ZDC_ModNameCol", i), {
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(156), CLAY_SIZING_FIT(0) },
                .padding = { 10, 6, 0, 0 }
            }
        }) {
            CLAY_TEXT(cs(g_chk_mods[i].disp_name), {
                .fontId = ZC_FONT_REGULAR, .fontSize = 12,
                .textColor = name_col, .wrapMode = CLAY_TEXT_WRAP_NONE
            });
        }

        /* Col 3: Description */
        CLAY(CLAY_IDI("ZDC_ModDescCol", i), {
            .layout = {
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .padding = { 0, 8, 0, 0 }
            }
        }) {
            CLAY_TEXT(cs(g_chk_mods[i].desc), {
                .fontId = ZC_FONT_REGULAR, .fontSize = 12,
                .textColor = desc_col, .wrapMode = CLAY_TEXT_WRAP_WORDS
            });
        }

        /* Col 4: Status badge / text */
        CLAY(CLAY_IDI("ZDC_ModStatCol", i), {
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(112), CLAY_SIZING_FIT(0) },
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            if (is_mand) {
                CLAY(CLAY_IDI("ZDC_ModReqBadge", i), {
                    .layout = { .padding = { 5, 5, 1, 1 } },
                    .backgroundColor = p->badge_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = { .color = p->badge_border, .width = CLAY_BORDER_OUTSIDE(1) }
                }) {
                    CLAY_TEXT(CLAY_STRING("[OK] Required"), {
                        .fontId = ZC_FONT_MONO_BOLD, .fontSize = 12,
                        .textColor = p->badge_text, .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
            } else {
                const char *status_str = "[OK] Present";
                Clay_Color status_col  = p->success;
                if (is_excluded) {
                    status_str = "[OMITTED]";
                    status_col = p->disabled;
                } else if (is_missing) {
                    status_str = "[MISSING]";
                    status_col = p->error;
                } else if (!is_checked) {
                    status_str = "[OFF] Disabled";
                    status_col = is_dark ? zdc_rgb(251, 146, 60) : zdc_rgb(194, 65, 12);
                }
                CLAY(CLAY_IDI("ZDC_ModStatPad", i), {
                    .layout = { .padding = { 5, 0, 0, 0 } }
                }) {
                    CLAY_TEXT(cs(status_str), {
                        .fontId = ZC_FONT_BOLD, .fontSize = 12,
                        .textColor = status_col, .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
            }
        }
    }
}

static void declare_classic_group_title(int idx, const char *title, const ZdcPalette *p) {
    CLAY(CLAY_IDI("ZDC_GrpTitle", idx), {
        .layout = { .padding = { 4, 4, 0, 0 } },
        .backgroundColor = p->bg,
        .floating = {
            .attachTo = CLAY_ATTACH_TO_PARENT,
            .attachPoints = { .element = CLAY_ATTACH_POINT_LEFT_TOP, .parent = CLAY_ATTACH_POINT_LEFT_TOP },
            .offset = { 10.0f, -8.0f },
            .zIndex = 2,
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH,
            .clipTo = CLAY_CLIP_TO_ATTACHED_PARENT
        }
    }) {
        CLAY_TEXT(cs(title), {
            .fontId = ZC_FONT_BOLD, .fontSize = 12,
            .textColor = p->text_pri, .wrapMode = CLAY_TEXT_WRAP_NONE
        });
    }
}

static Clay_RenderCommandArray build_checker_layout(
    float client_w, float client_h, bool size_fit_mode,
    const ZdcMeta *meta, const ZdcRes *res, int is_lite, bool is_dark, const ZdcPalette *p,
    bool gh_hover, bool gl_hover, bool quit_hover, bool run_hover, bool quit_down, bool run_down,
    float scroll_y, bool show_vsb, float v_thumb_y, float v_thumb_h, bool vsb_hover, bool vsb_drag
) {
    static char s_patch_buf[64];
    static char s_res_str[48];
    if (is_lite) snprintf(s_patch_buf, sizeof(s_patch_buf), "ZuCompleluxe v0.9.3 Lite");
    else         snprintf(s_patch_buf, sizeof(s_patch_buf), "ZuCompleluxe v0.9.3");
    snprintf(s_res_str, sizeof(s_res_str), "%d x %d", res->w, res->h);

    bool is_custom_assets = (res->has_zres && (res->w != 640 || res->h != 480));
    bool stack_info_cols = (client_w < 580.0f);

    Clay_SizingAxis root_h_sizing = size_fit_mode ? CLAY_SIZING_FIT(0) : CLAY_SIZING_FIXED(client_h);
    Clay_SizingAxis body_h_sizing = size_fit_mode ? CLAY_SIZING_FIT(0) : CLAY_SIZING_GROW(0);

    Clay_SetLayoutDimensions((Clay_Dimensions){ client_w, size_fit_mode ? 1200.0f : client_h });
    Clay_BeginLayout();

    CLAY(CLAY_ID("ZDC_Root"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED(client_w), root_h_sizing },
            .padding = { 16, 16, 8, 12 },
            .childGap = 8
        },
        .backgroundColor = p->bg
    }) {
        CLAY(CLAY_ID("ZDC_BodyRow"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(0), body_h_sizing },
                .childGap = 6
            }
        }) {
            CLAY(CLAY_ID("ZDC_ScrollBody"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), body_h_sizing }
                },
                .clip = {
                    .vertical = !size_fit_mode,
                    .childOffset = { 0.0f, size_fit_mode ? 0.0f : -scroll_y }
                }
            }) {
                CLAY(CLAY_ID("ZDC_BodyContent"), {
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .padding = { 0, 0, 8, 4 },
                        .childGap = 12
                    }
                }) {
        /* 1. Game & Patch Information GroupBox */
        CLAY(CLAY_ID("ZDC_GroupInfo"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .padding = { 14, 14, 14, 10 }
            },
            .backgroundColor = p->bg,
            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = p->border }
        }) {
            declare_classic_group_title(0, "Game & Patch Information", p);
            CLAY(CLAY_ID("ZDC_InfoCols"), {
                .layout = {
                    .layoutDirection = stack_info_cols ? CLAY_TOP_TO_BOTTOM : CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childGap = stack_info_cols ? 4 : 20
                }
            }) {
                CLAY(CLAY_ID("ZDC_InfoLeft"), {
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { stack_info_cols ? CLAY_SIZING_GROW(0) : CLAY_SIZING_PERCENT(0.55f), CLAY_SIZING_FIT(0) },
                        .childGap = 4
                    }
                }) {
                    declare_kv_row(0, "Product:",       meta->productName,  false, gh_hover, gl_hover, is_dark, p);
                    declare_kv_row(1, "Publisher:",     meta->companyName,  false, gh_hover, gl_hover, is_dark, p);
                    declare_kv_row(2, "Version:",       meta->fileVersion,  false, gh_hover, gl_hover, is_dark, p);
                    declare_kv_row(3, "Special Build:", meta->specialBuild, false, gh_hover, gl_hover, is_dark, p);
                }
                CLAY(CLAY_ID("ZDC_InfoRight"), {
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .childGap = 4
                    }
                }) {
                    declare_kv_row(4, "Patch:",       s_patch_buf,   false, gh_hover, gl_hover, is_dark, p);
                    declare_kv_row(5, "Developer:",   "Rizky Bayuu", true,  gh_hover, gl_hover, is_dark, p);
                    declare_kv_row(6, "License:",     "GPLv3 License",false,gh_hover, gl_hover, is_dark, p);
                    declare_kv_row(7, "Target File:", meta->fileName,false, gh_hover, gl_hover, is_dark, p);
                }
            }
        }

        /* 2. Sidecar Module Dependencies GroupBox */
        CLAY(CLAY_ID("ZDC_GroupModules"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .padding = { 12, 12, 14, 10 },
                .childGap = 2
            },
            .backgroundColor = p->bg,
            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = p->border }
        }) {
            declare_classic_group_title(
                1,
                is_lite ? "Sidecar Module Dependencies (modules/) [Lite Edition]"
                        : "Sidecar Module Dependencies (modules/)",
                p);
            declare_table_header(0, p);
            CLAY(CLAY_ID("ZDC_Sep1"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                .backgroundColor = p->border
            }) {}
            CLAY(CLAY_ID("ZDC_ModListBody"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .padding = { 0, 0, 2, 0 },
                    .childGap = 1
                }
            }) {
                for (int i = 0; i < GAMEPLAY_MODULE_COUNT; ++i) {
                    declare_module_row(i, is_lite, is_dark, p);
                }
            }
        }

        /* 3. Display & Custom Resolution System (.zres) GroupBox */
        CLAY(CLAY_ID("ZDC_GroupRes"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .padding = { 12, 12, 14, 10 },
                .childGap = 4
            },
            .backgroundColor = p->bg,
            .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = p->border }
        }) {
            declare_classic_group_title(
                2,
                is_lite ? "Display & Custom Resolution System (.zres) [Lite Edition]"
                        : "Display & Custom Resolution System (.zres)",
                p);

            CLAY(CLAY_ID("ZDC_ResInfoBlock"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .padding = { 4, 4, 0, 2 },
                    .childGap = 4
                }
            }) {
                /* Line 1: Resolution / Aspect Ratio / Limit */
                CLAY(CLAY_ID("ZDC_ResLine1"), {
                    .layout = {
                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .childGap = 18,
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    }
                }) {
                    CLAY(CLAY_ID("ZDC_ResFieldW"), {
                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) }, .childGap = 6, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                    }) {
                        CLAY_TEXT(CLAY_STRING("Resolution:"), { .fontId = ZC_FONT_REGULAR, .fontSize = 12, .textColor = p->text_sec, .wrapMode = CLAY_TEXT_WRAP_NONE });
                        CLAY_TEXT(cs(s_res_str), { .fontId = ZC_FONT_MONO_BOLD, .fontSize = 12, .textColor = p->text_pri, .wrapMode = CLAY_TEXT_WRAP_NONE });
                    }
                    CLAY(CLAY_ID("ZDC_ResFieldAR"), {
                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childGap = 6, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                    }) {
                        CLAY_TEXT(CLAY_STRING("Aspect Ratio:"), { .fontId = ZC_FONT_REGULAR, .fontSize = 12, .textColor = p->text_sec, .wrapMode = CLAY_TEXT_WRAP_NONE });
                        CLAY_TEXT(cs(res->ratioStr), { .fontId = ZC_FONT_BOLD, .fontSize = 12, .textColor = p->text_pri, .wrapMode = CLAY_TEXT_WRAP_NONE });
                    }
                    CLAY(CLAY_ID("ZDC_ResFieldLim"), {
                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) }, .childGap = 6, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } }
                    }) {
                        CLAY_TEXT(CLAY_STRING("Limit:"), { .fontId = ZC_FONT_REGULAR, .fontSize = 12, .textColor = p->text_sec, .wrapMode = CLAY_TEXT_WRAP_NONE });
                        CLAY_TEXT(CLAY_STRING("480 x 320"), { .fontId = ZC_FONT_BOLD, .fontSize = 12, .textColor = p->warning, .wrapMode = CLAY_TEXT_WRAP_NONE });
                    }
                }

                /* Line 2: Asset Mode */
                CLAY(CLAY_ID("ZDC_ResLine2"), {
                    .layout = {
                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .childGap = 6,
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    }
                }) {
                    CLAY_TEXT(CLAY_STRING("Asset Mode:"), { .fontId = ZC_FONT_REGULAR, .fontSize = 12, .textColor = p->text_sec, .wrapMode = CLAY_TEXT_WRAP_NONE });
                    CLAY_TEXT(cs(is_custom_assets ? "imagescustomres/" : "images/"), { .fontId = ZC_FONT_BOLD, .fontSize = 12, .textColor = p->text_pri, .wrapMode = CLAY_TEXT_WRAP_NONE });
                    CLAY(CLAY_ID("ZDC_ResNoteWrap"), {
                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } }
                    }) {
                        CLAY_TEXT(
                            cs(is_custom_assets
                                ? "(Auto-loads scaled UI graphics; fallback to images/)"
                                : "(Vanilla 640x480 standard assets)"),
                            { .fontId = ZC_FONT_MONO_REGULAR, .fontSize = 10, .textColor = p->text_sec, .wrapMode = CLAY_TEXT_WRAP_WORDS }
                        );
                    }
                }
            }

            CLAY(CLAY_ID("ZDC_Sep2"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                .backgroundColor = p->border
            }) {}
            declare_table_header(1, p);
            CLAY(CLAY_ID("ZDC_Sep3"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                .backgroundColor = p->border
            }) {}
            CLAY(CLAY_ID("ZDC_ResModBody"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .padding = { 0, 0, 2, 0 },
                    .childGap = 1
                }
            }) {
                for (int i = RES_MODULE_START; i < RES_MODULE_START + RES_MODULE_COUNT; ++i) {
                    declare_module_row(i, is_lite, is_dark, p);
                }
            }
        }
                } /* end ZDC_BodyContent */
            } /* end ZDC_ScrollBody */
            if (!size_fit_mode && show_vsb) {
                Clay_Color track_c = is_dark ? zdc_rgb(26, 28, 34) : zdc_rgb(222, 224, 230);
                Clay_Color thumb_c = vsb_drag
                    ? (is_dark ? zdc_rgb(130, 145, 170) : zdc_rgb(120, 128, 142))
                    : (vsb_hover
                        ? (is_dark ? zdc_rgb(105, 114, 134) : zdc_rgb(142, 148, 162))
                        : (is_dark ? zdc_rgb(80, 86, 102)   : zdc_rgb(168, 173, 185)));
                CLAY(CLAY_ID("ZDC_VSBTrack"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(6), CLAY_SIZING_GROW(0) } },
                    .backgroundColor = track_c,
                    .cornerRadius = CLAY_CORNER_RADIUS(3)
                }) {
                    CLAY(CLAY_ID("ZDC_VSBThumb"), {
                        .layout = { .sizing = { CLAY_SIZING_FIXED(6), CLAY_SIZING_FIXED(v_thumb_h) } },
                        .backgroundColor = thumb_c,
                        .cornerRadius = CLAY_CORNER_RADIUS(3),
                        .floating = {
                            .attachTo = CLAY_ATTACH_TO_PARENT,
                            .attachPoints = { .element = CLAY_ATTACH_POINT_LEFT_TOP, .parent = CLAY_ATTACH_POINT_LEFT_TOP },
                            .offset = { 0.0f, v_thumb_y },
                            .zIndex = 3
                        }
                    }) {}
                }
            }
        } /* end ZDC_BodyRow */

        /* 4. Footer Row: Wrapped 2-line Tip + Classic Quit / Run Buttons */
        CLAY(CLAY_ID("ZDC_Footer"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .padding = { 4, 0, 0, 0 },
                .childGap = 12,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            CLAY(CLAY_ID("ZDC_FooterTips"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childGap = 2
                }
            }) {
                CLAY_TEXT(
                    cs(is_lite
                        ? "Lite: WebP, Overlay & Transition modules omitted. F11 for fullscreen."
                        : "Tip: Click checkboxes to toggle optional sidecars. Press F11 for borderless fullscreen."),
                    { .fontId = ZC_FONT_MONO_REGULAR, .fontSize = 10, .textColor = p->text_sec, .wrapMode = CLAY_TEXT_WRAP_WORDS }
                );
                CLAY_TEXT(
                    CLAY_STRING("Press Run to start Zuma Deluxe, or Quit to exit."),
                    { .fontId = ZC_FONT_MONO_REGULAR, .fontSize = 10, .textColor = p->text_sec, .wrapMode = CLAY_TEXT_WRAP_WORDS }
                );
            }

            Clay_Color btn_txt = is_dark ? zdc_rgb(240, 240, 245) : zdc_rgb(20, 20, 25);
            Clay_Color q_bg = quit_down  ? (is_dark ? zdc_rgb(35, 35, 38) : zdc_rgb(204, 206, 212))
                            : quit_hover ? (is_dark ? zdc_rgb(55, 55, 60) : zdc_rgb(229, 231, 236))
                                         : (is_dark ? zdc_rgb(45, 45, 48) : zdc_rgb(240, 240, 243));
            Clay_Color q_bd = quit_down  ? (is_dark ? zdc_rgb(90, 90, 95) : zdc_rgb(140, 140, 145))
                            : quit_hover ? (is_dark ? zdc_rgb(100, 100, 108) : zdc_rgb(160, 160, 165))
                                         : (is_dark ? zdc_rgb(75, 75, 82) : zdc_rgb(180, 180, 185));

            Clay_Color r_bg = run_down   ? (is_dark ? zdc_rgb(35, 35, 38) : zdc_rgb(204, 206, 212))
                            : run_hover  ? (is_dark ? zdc_rgb(55, 55, 60) : zdc_rgb(229, 231, 236))
                                         : (is_dark ? zdc_rgb(45, 45, 48) : zdc_rgb(240, 240, 243));
            Clay_Color r_bd = run_hover && !run_down
                            ? (is_dark ? zdc_rgb(30, 144, 255) : zdc_rgb(0, 102, 204))
                            : (is_dark ? zdc_rgb(0, 120, 215) : zdc_rgb(0, 102, 204));

            CLAY(CLAY_ID("ZDC_FooterBtns"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) },
                    .childGap = 10,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("ZDC_BtnQuit"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIXED(70), CLAY_SIZING_FIXED(26) },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = q_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = q_bd }
                }) {
                    CLAY_TEXT(CLAY_STRING("Quit"), {
                        .fontId = ZC_FONT_BOLD, .fontSize = 12,
                        .textColor = btn_txt, .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
                CLAY(CLAY_ID("ZDC_BtnRun"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIXED(70), CLAY_SIZING_FIXED(26) },
                        .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
                    },
                    .backgroundColor = r_bg,
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = { .width = CLAY_BORDER_OUTSIDE(1), .color = r_bd }
                }) {
                    CLAY_TEXT(CLAY_STRING("Run"), {
                        .fontId = ZC_FONT_BOLD, .fontSize = 12,
                        .textColor = btn_txt, .wrapMode = CLAY_TEXT_WRAP_NONE
                    });
                }
            }
        }
    }

    return Clay_EndLayout(0.016f);
}

int zc_linux_show_dll_checker(const char *exe_path, const char *game_dir, int is_lite,
                              volatile int *stop_flag, volatile sig_atomic_t *raise_flag) {
    signal(SIGCHLD, SIG_IGN);

    check_and_load_modules(game_dir, is_lite);

    ZdcMeta meta;
    ZdcRes  res;
    extract_pe_version_info(exe_path, game_dir, &meta);
    detect_resolution_info(exe_path, &res);

    bool is_dark = detect_system_dark_mode();
    ZdcPalette pal;
    init_palette(is_dark, &pal);

    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
    if ((SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO) == 0u) {
        if (SDL_Init(SDL_INIT_VIDEO) != 0) return 1;
    }

#if defined(__APPLE__)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#endif
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    const char *title = is_lite
        ? "ZuCompleluxe v0.9.3 Lite - Module & Dependency Checker"
        : "ZuCompleluxe v0.9.3 - Module & Dependency Checker";

    Uint32 wflags = SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN;
    SDL_Window *win = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       ZDC_CLIENT_W, 640, wflags);
    if (!win) return 1;
    setup_checker_icon(win, game_dir);

    SDL_GLContext gl_ctx = SDL_GL_CreateContext(win);
    if (!gl_ctx) {
        SDL_DestroyWindow(win);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
        win = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               ZDC_CLIENT_W, 640, wflags);
        setup_checker_icon(win, game_dir);
        gl_ctx = win ? SDL_GL_CreateContext(win) : NULL;
    }
    if (!gl_ctx || !zc_clay_gles_init_sdl(win, gl_ctx)) {
        if (gl_ctx) SDL_GL_DeleteContext(gl_ctx);
        if (win) SDL_DestroyWindow(win);
        return 1;
    }
    zc_font_atlas_init_checker_ft();

    /* Adaptive zero-scroll height computation mirroring src/zumadllchecker.dll.c */
    zc_clay_gles_resize(ZDC_CLIENT_W, 1200, 1.0f);
    Clay_SetLayoutDimensions((Clay_Dimensions){ (float)ZDC_CLIENT_W, 1200.0f });
    Clay_RenderCommandArray probe_cmds = build_checker_layout(
        (float)ZDC_CLIENT_W, 1200.0f, true,
        &meta, &res, is_lite, is_dark, &pal,
        false, false, false, false, false, false,
        0.0f, false, 0.0f, 60.0f, false, false);
    (void)probe_cmds;
    Clay_ElementData root_ed = Clay_GetElementData(CLAY_ID("ZDC_Root"));
    int win_h = root_ed.found ? (int)(root_ed.boundingBox.height + 0.5f) : 640;
    if (win_h < 540) win_h = 540;
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(0, &usable) == 0 && usable.h > 120 && win_h > usable.h - 60) {
        win_h = usable.h - 60;
    }

    SDL_SetWindowSize(win, ZDC_CLIENT_W, win_h);
    SDL_SetWindowMinimumSize(win, 540, 420);
    SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    {
        int ndw = ZDC_CLIENT_W, ndh = win_h, nww = ZDC_CLIENT_W, nwh = win_h;
        SDL_GL_GetDrawableSize(win, &ndw, &ndh);
        SDL_GetWindowSize(win, &nww, &nwh);
        float dens = (nww > 0 && ndw > 0) ? ((float)ndw / (float)nww) : 1.0f;
        zc_clay_gles_resize(ndw, ndh, dens);
    }

    SDL_Cursor *cur_arrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
    SDL_Cursor *cur_hand  = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);
    bool last_hand = false;

    int decision = -1; /* -1=running, 0=quit, 1=run */
    float ptr_x = -1.0f, ptr_y = -1.0f;
    bool ptr_down = false;
    bool gh_hover = false, gl_hover = false, quit_hover = false, run_hover = false;
    int  down_btn = 0; /* 1=quit, 2=run */
    float scroll_y = 0.0f, view_h = 0.0f, content_h = 0.0f, v_track_h = 0.0f;
    bool drag_v = false;
    float drag_start_m = 0.0f, drag_start_s = 0.0f;
    int  frame_no = 0;
    int  followup_frames = 2;

    while (decision < 0) {
        if (stop_flag && *stop_flag) {
            decision = 0;
            break;
        }
        if (raise_flag && *raise_flag) {
            *raise_flag = 0;
            SDL_RestoreWindow(win);
            SDL_ShowWindow(win);
            SDL_RaiseWindow(win);
            if (followup_frames < 1) followup_frames = 1;
        }

        int ww = ZDC_CLIENT_W, wh = win_h, dw = ZDC_CLIENT_W, dh = win_h;
        SDL_GetWindowSize(win, &ww, &wh);
        SDL_GL_GetDrawableSize(win, &dw, &dh);
        float sx = (ww > 0 && dw > 0) ? ((float)dw / (float)ww) : 1.0f;
        float sy = (wh > 0 && dh > 0) ? ((float)dh / (float)wh) : 1.0f;
        float sc = zc_clay_gles_ui_scale();
        if (sc < 0.5f) sc = 1.0f;

        bool clicked = false;
        float click_lx = 0.0f, click_ly = 0.0f;
        float wheel_vy = 0.0f;

        float max_sy = (content_h > view_h && view_h > 0.0f) ? (content_h - view_h) : 0.0f;
        float v_thumb_h = (content_h > view_h && v_track_h > 0.0f)
                              ? ((v_track_h * (view_h / content_h)) < 24.0f ? 24.0f : (v_track_h * (view_h / content_h)))
                              : (v_track_h > 0.0f ? v_track_h : 60.0f);
        if (v_track_h > 0.0f && v_thumb_h > v_track_h) v_thumb_h = v_track_h;

        SDL_Event ev;
        bool have_ev = (SDL_PollEvent(&ev) != 0);
        if (!have_ev && followup_frames <= 0 && !drag_v) {
            if (!SDL_WaitEventTimeout(&ev, 200)) {
                continue;
            }
            have_ev = true;
        }
        while (have_ev) {
            if (followup_frames < 1) followup_frames = 1;
            switch (ev.type) {
                case SDL_QUIT:
                    decision = 0;
                    break;
                case SDL_WINDOWEVENT:
                    if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                        ev.window.event == SDL_WINDOWEVENT_RESIZED) {
                        int ndw = ZDC_CLIENT_W, ndh = win_h, nww = ZDC_CLIENT_W, nwh = win_h;
                        SDL_GL_GetDrawableSize(win, &ndw, &ndh);
                        SDL_GetWindowSize(win, &nww, &nwh);
                        float dens = (nww > 0 && ndw > 0) ? ((float)ndw / (float)nww) : 1.0f;
                        zc_clay_gles_resize(ndw, ndh, dens);
                    }
                    break;
                case SDL_MOUSEMOTION:
                    ptr_x = ((float)ev.motion.x * sx) / sc;
                    ptr_y = ((float)ev.motion.y * sy) / sc;
                    if (drag_v && max_sy > 0.0f && v_track_h > v_thumb_h) {
                        float span = v_track_h - v_thumb_h;
                        scroll_y = drag_start_s + ((ptr_y - drag_start_m) / span) * max_sy;
                    }
                    break;
                case SDL_MOUSEBUTTONDOWN:
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        ptr_down = true;
                        ptr_x = ((float)ev.button.x * sx) / sc;
                        ptr_y = ((float)ev.button.y * sy) / sc;
                        if (max_sy > 0.0f && pt_hit_elem(CLAY_ID("ZDC_VSBThumb"), ptr_x, ptr_y)) {
                            drag_v = true;
                            drag_start_m = ptr_y;
                            drag_start_s = scroll_y;
                            down_btn = 0;
                        } else if (max_sy > 0.0f && pt_hit_elem(CLAY_ID("ZDC_VSBTrack"), ptr_x, ptr_y)) {
                            Clay_ElementData tr = Clay_GetElementData(CLAY_ID("ZDC_VSBTrack"));
                            float span = tr.boundingBox.height - v_thumb_h;
                            if (tr.found && span > 0.5f) {
                                float rel = ptr_y - tr.boundingBox.y - v_thumb_h * 0.5f;
                                if (rel < 0.0f) rel = 0.0f;
                                if (rel > span) rel = span;
                                scroll_y = (rel / span) * max_sy;
                            }
                            drag_v = true;
                            drag_start_m = ptr_y;
                            drag_start_s = scroll_y;
                            down_btn = 0;
                        } else if (pt_hit_elem(CLAY_ID("ZDC_BtnQuit"), ptr_x, ptr_y)) down_btn = 1;
                        else if (pt_hit_elem(CLAY_ID("ZDC_BtnRun"), ptr_x, ptr_y)) down_btn = 2;
                        else down_btn = 0;
                    }
                    break;
                case SDL_MOUSEBUTTONUP:
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        bool was_drag = drag_v;
                        drag_v = false;
                        ptr_down = false;
                        if (!was_drag) {
                            clicked = true;
                            click_lx = ((float)ev.button.x * sx) / sc;
                            click_ly = ((float)ev.button.y * sy) / sc;
                        }
                        down_btn = 0;
                    }
                    break;
                case SDL_MOUSEWHEEL:
                    if (max_sy > 0.0f) wheel_vy -= (float)ev.wheel.y * 40.0f;
                    break;
                case SDL_KEYDOWN:
                    if (ev.key.keysym.sym == SDLK_RETURN || ev.key.keysym.sym == SDLK_KP_ENTER) decision = 1;
                    else if (ev.key.keysym.sym == SDLK_ESCAPE) decision = 0;
                    break;
                default: break;
            }
            have_ev = (SDL_PollEvent(&ev) != 0);
        }
        if (decision >= 0) break;

        scroll_y += wheel_vy;
        if (scroll_y < 0.0f) scroll_y = 0.0f;
        if (scroll_y > max_sy) scroll_y = max_sy;

        float v_thumb_y = (max_sy > 0.5f && v_track_h > v_thumb_h)
                              ? ((v_track_h - v_thumb_h) * (scroll_y / max_sy))
                              : 0.0f;

        bool in_vp     = pt_hit_elem(CLAY_ID("ZDC_ScrollBody"), ptr_x, ptr_y);
        gh_hover       = in_vp && pt_hit_elem(CLAY_ID("ZDC_DevGithubBtn"), ptr_x, ptr_y);
        gl_hover       = in_vp && pt_hit_elem(CLAY_ID("ZDC_DevGitlabBtn"), ptr_x, ptr_y);
        quit_hover     = pt_hit_elem(CLAY_ID("ZDC_BtnQuit"), ptr_x, ptr_y);
        run_hover      = pt_hit_elem(CLAY_ID("ZDC_BtnRun"), ptr_x, ptr_y);
        bool vsb_hover = drag_v || pt_hit_elem(CLAY_ID("ZDC_VSBThumb"), ptr_x, ptr_y);

        bool over_clickable = gh_hover || gl_hover || quit_hover || run_hover;
        for (int i = 0; i < MODULE_COUNT; ++i) {
            bool is_ex = (is_lite && g_chk_mods[i].is_lite_excluded);
            bool can_t = !g_chk_mods[i].is_mandatory && g_chk_mods[i].exists && !is_ex;
            bool hov = can_t && in_vp && pt_hit_elem(CLAY_IDI("ZDC_ModRow", i), ptr_x, ptr_y);
            g_chk_mods[i].hover = hov;
            if (hov) over_clickable = true;
        }
        if (over_clickable != last_hand) {
            SDL_Cursor *target_cur = over_clickable ? cur_hand : cur_arrow;
            if (target_cur) SDL_SetCursor(target_cur);
            last_hand = over_clickable;
        }

        if (!zc_clay_gles_begin_frame(pal.bg.r / 255.0f, pal.bg.g / 255.0f, pal.bg.b / 255.0f)) {
            continue;
        }
        float lw = zc_clay_gles_logical_w();
        float lh = zc_clay_gles_logical_h();

        Clay_SetPointerState((Clay_Vector2){ ptr_x, ptr_y }, ptr_down);
        Clay_RenderCommandArray cmds = build_checker_layout(
            lw, lh, false,
            &meta, &res, is_lite, is_dark, &pal,
            gh_hover, gl_hover, quit_hover, run_hover,
            (down_btn == 1 && quit_hover), (down_btn == 2 && run_hover),
            scroll_y, (max_sy > 0.5f), v_thumb_y, v_thumb_h, vsb_hover, drag_v);

        {
            Clay_ElementData vp_ed = Clay_GetElementData(CLAY_ID("ZDC_ScrollBody"));
            Clay_ElementData bc_ed = Clay_GetElementData(CLAY_ID("ZDC_BodyContent"));
            Clay_ElementData tr_ed = Clay_GetElementData(CLAY_ID("ZDC_VSBTrack"));
            if (vp_ed.found) view_h = vp_ed.boundingBox.height;
            if (bc_ed.found) content_h = bc_ed.boundingBox.height;
            if (tr_ed.found) v_track_h = tr_ed.boundingBox.height;
            else if (vp_ed.found) v_track_h = vp_ed.boundingBox.height;
        }

        if (clicked) {
            bool click_vp = pt_hit_elem(CLAY_ID("ZDC_ScrollBody"), click_lx, click_ly);
            if (pt_hit_elem(CLAY_ID("ZDC_BtnRun"), click_lx, click_ly)) {
                decision = 1;
            } else if (pt_hit_elem(CLAY_ID("ZDC_BtnQuit"), click_lx, click_ly)) {
                decision = 0;
            } else if (click_vp && pt_hit_elem(CLAY_ID("ZDC_DevGithubBtn"), click_lx, click_ly)) {
                open_url_bg("https://github.com/rizkybayuu");
            } else if (click_vp && pt_hit_elem(CLAY_ID("ZDC_DevGitlabBtn"), click_lx, click_ly)) {
                open_url_bg("https://gitlab.com/rizkybayuu");
            } else if (click_vp) {
                for (int i = 0; i < MODULE_COUNT; ++i) {
                    bool is_ex = (is_lite && g_chk_mods[i].is_lite_excluded);
                    bool can_t = !g_chk_mods[i].is_mandatory && g_chk_mods[i].exists && !is_ex;
                    if (can_t && pt_hit_elem(CLAY_IDI("ZDC_ModRow", i), click_lx, click_ly)) {
                        g_chk_mods[i].enabled = !g_chk_mods[i].enabled;
                        break;
                    }
                }
            }
        }

        zc_clay_gles_render_commands(cmds);
        zc_clay_gles_end_frame();
        if (frame_no == 0) {
            SDL_ShowWindow(win);
            SDL_RaiseWindow(win);
        }
        if (clicked) {
            followup_frames = 1;
        } else if (followup_frames > 0) {
            followup_frames--;
        }
        frame_no++;
    }

    if (decision == 1) {
        save_conf_sidecars(game_dir, is_lite);
    }

    if (cur_arrow) SDL_FreeCursor(cur_arrow);
    if (cur_hand)  SDL_FreeCursor(cur_hand);
    zc_clay_gles_shutdown();
    SDL_GL_DeleteContext(gl_ctx);
    SDL_DestroyWindow(win);
    return (decision == 1) ? 1 : 0;
}
