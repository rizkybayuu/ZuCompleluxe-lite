#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "zuma_abi.h"
#include "zuma_conf_path.h"
#include "zuma_hook_util.h"
#include "zuma_portable_reg.h"
#include "zuma_res_merger.h"
#include "../compat/common/zc_brand_icons.h"

static void zdc_log_f(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    buf[sizeof(buf) - 1] = '\0';
    va_end(ap);
    OutputDebugStringA(buf);

    char logpath[MAX_PATH] = {0};
    zuma_get_game_dir(logpath, MAX_PATH);
    size_t glen = strlen(logpath);
    if (glen > 0 && logpath[glen - 1] != '\\' && logpath[glen - 1] != '/' && glen + 1 < MAX_PATH) {
        logpath[glen++] = '\\';
        logpath[glen] = '\0';
    }
    if (strlen(logpath) + sizeof("zumatest.log") <= MAX_PATH) {
        strcat(logpath, "zumatest.log");
    } else {
        snprintf(logpath, sizeof(logpath), "zumatest.log");
    }

    if (GetFileAttributesA(logpath) == INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesA("zumatest.log") == INVALID_FILE_ATTRIBUTES) return;

    FILE *f = fopen(logpath, "a");
    if (!f) f = fopen("zumatest.log", "a");
    if (f) {
        if (buf[0] == '[')
            fprintf(f, "[%8lu]%s\n", (unsigned long)GetTickCount(), buf);
        else
            fprintf(f, "[%8lu][ZDC] %s\n", (unsigned long)GetTickCount(), buf);
        fflush(f);
        fclose(f);
    }
}

#define CLAY_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"
#endif
#include "app/clay.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#ifndef ZUCOMPLELUXE_VERSION
#define ZUCOMPLELUXE_VERSION "v0.9.3"
#endif

#ifndef TARGET_W
#define TARGET_W 800
#endif
#ifndef TARGET_H
#define TARGET_H 600
#endif

#define MIN_TARGET_W 480
#define MIN_TARGET_H 320

#define IDC_BTN_RUN  1001
#define IDC_BTN_QUIT 1002

typedef struct {
    const char *filename;
    const char *disp_name;
    const char *desc;
    bool is_mandatory;
    bool exists;
    bool is_lite_excluded;
    bool enabled;
    RECT rc_checkbox;
    RECT rc_row;
    bool hover;
} ModuleDep;

static ModuleDep g_modules[] = {
    { "zumadllchecker.dll",  "zumadllchecker.dll",  "Core Gatekeeper & Integrity Checker",   true,  false, false, true,  {0}, {0}, false },
    { "zumacplxcredit.dll",  "zumacplxcredit.dll",  "Developer Credits Screen Mod",          false, false, false, true,  {0}, {0}, false },
    { "zumacustommap.dll",   "zumacustommap.dll",   "Gauntlet Custom Map Extender",          false, false, false, true,  {0}, {0}, false },
    { "zumatestingkit.dll",  "zumatestingkit.dll",  "Dev Testing Kit & Secret Temple 5",     false, false, false, true,  {0}, {0}, false },
    { "zumawebploader.dll",  "zumawebploader.dll",  "Universal WebP->PNG->JPG->GIF Loader",  false, false, true,  true,  {0}, {0}, false },
    { "zumawebpplayer.dll",  "zumawebpplayer.dll",  "Universal Animated WebP Engine",        false, false, true,  true,  {0}, {0}, false },
    { "zumaoverlay.dll",     "zumaoverlay.dll",     "Stacked Overlay Engine (_overlay..N)",  false, false, true,  true,  {0}, {0}, false },
    { "zumatransition.dll",  "zumatransition.dll",  "Hybrid WebP Screen Transition Engine",  false, false, true,  true,  {0}, {0}, false },
    { "zumaextracurve.dll",  "zumaextracurve.dll",  "Multi-Curve Track Engine (4-10)",       false, false, false, true,  {0}, {0}, false },
    { "zumaextracolor.dll",  "zumaextracolor.dll",  "12-Ball Color Pipeline Engine",         false, false, false, true,  {0}, {0}, false },
    { "zumapriority.dll",    "zumapriority.dll",    "Priority 0..20 Layer & Bake Engine",    false, false, false, true,  {0}, {0}, false },
    { "zumablends.dll",      "zumablends.dll",      "33 Affinity Blend Modes Engine",        false, false, false, true,  {0}, {0}, false },
    { "zumapathattr.dll",    "zumapathattr.dll",    "Curve Engine & Teleport Driver",        false, false, false, true,  {0}, {0}, false },
    { "zumaextraoption.dll", "zumaextraoption.dll", "Adaptive 3-D Visual & Extended Options",false, false, false, true,  {0}, {0}, false },
    { "zumacolorblind.dll",  "zumacolorblind.dll",  "Colorblind Symbol Overlay Engine",      false, false, false, true,  {0}, {0}, false },
    { "zumaerrorreport.dll", "zumaerrorreport.dll", "Modern Clay Error & Crash Reporter",      false, false, false, true,  {0}, {0}, false },
    { "zumaextraskin.dll",   "zumaextraskin.dll",   "Parameterized Level Variants & Skins",    false, false, false, true,  {0}, {0}, false },
    { "zumacustompath.dll",  "zumacustompath.dll",  "Relative Level Asset Path Engine",        false, false, false, true,  {0}, {0}, false },
    { "zumacolorramp.dll",   "zumacolorramp.dll",   "Dynamic Color Ramp-Up & Balance Engine",  false, false, false, true,  {0}, {0}, false },
    { "zumaachievement.dll", "zumaachievement.dll", "Achievements, Trophies & Rewards Engine", false, false, false, true,  {0}, {0}, false },
    { "zumaextraadv.dll",    "zumaextraadv.dll",    "Extra Adventure Progression Engine",      false, false, false, true,  {0}, {0}, false },
    { "zumapopup.dll",       "zumapopup.dll",       "Loading Screen Tips Popup Engine",        false, false, false, true,  {0}, {0}, false },
    /* Category 3: Resolution & Display Driver Modules (22..23) */
    { "zumadisplay.dll",     "zumadisplay.dll",     "Display & Window Driver (F11/DD)",      false, false, false, true,  {0}, {0}, false },
    { "zumareshandler.dll",  "zumareshandler.dll",  "Resolution & UI Layout Patcher",        false, false, false, true,  {0}, {0}, false }
};

#define MODULE_COUNT           ((int)(sizeof(g_modules) / sizeof(g_modules[0])))
#define GAMEPLAY_MODULE_COUNT  22
#define RES_MODULE_START       22
#define RES_MODULE_COUNT       2

typedef struct {
    char fileName[MAX_PATH];
    char productName[128];
    char fileVersion[64];
    char companyName[128];
    char specialBuild[128];
    char fileDescription[128];
} ZumaMetadata;

typedef struct {
    int w;
    int h;
    bool has_zres;
    char ratioStr[48];
} ResMetadata;

static ZumaMetadata g_meta;
static ResMetadata g_res;
static BOOL g_isDarkMode = FALSE;
static int g_dialogResult = 0;
static HWND g_hBtnRun = NULL;
static HWND g_hBtnQuit = NULL;
static bool g_btnRunHover = false;
static bool g_btnQuitHover = false;
static RECT g_rcDevGithub = { 0, 0, 0, 0 };
static RECT g_rcDevGitlab = { 0, 0, 0, 0 };
static bool g_devGithubHover = false;
static bool g_devGitlabHover = false;
static HCURSOR g_hCurArrow = NULL;
static HCURSOR g_hCurHand = NULL;
static HBRUSH g_hBrDlgBg = NULL;
static int  g_scrollY = 0;
static int  g_maxScrollY = 0;
static RECT g_rcBodyView = { 0, 0, 0, 0 };
static RECT g_rcVSBTrack = { 0, 0, 0, 0 };
static RECT g_rcVSBThumb = { 0, 0, 0, 0 };
static bool g_dragVSB = false;
static int  g_dragStartY = 0;
static int  g_dragStartScroll = 0;

enum {
    ZDC_FONT_NORMAL = 0,
    ZDC_FONT_SEMIBOLD,
    ZDC_FONT_BOLD,
    ZDC_FONT_NOTE,
    ZDC_FONT_LINK,
    ZDC_FONT_COUNT
};

static HFONT    g_zdcFonts[ZDC_FONT_COUNT] = { NULL };
static uint8_t *s_clay_arena_mem = NULL;
static bool     s_clay_init_done = false;
static HDC      s_measure_dc = NULL;

/* Detect Windows System App Theme (0 = Dark, 1 = Light) */
static BOOL DetectSystemDarkMode(void) {
    HKEY hKey;
    DWORD value = 1;
    DWORD size = sizeof(value);
    if (RegOpenKeyExA(HKEY_CURRENT_USER, 
        "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 
        0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        RegQueryValueExA(hKey, "AppsUseLightTheme", NULL, NULL, (LPBYTE)&value, &size);
        RegCloseKey(hKey);
    }
    return (value == 0);
}

/* Enable DWM Immersive Dark Mode for window title bar */
static void ApplyDwmTitleBarTheme(HWND hwnd, BOOL isDark) {
    HMODULE hDwm = LoadLibraryA("dwmapi.dll");
    if (hDwm) {
        typedef HRESULT (WINAPI *pfnDwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
        pfnDwmSetWindowAttribute set_attr = (pfnDwmSetWindowAttribute)GetProcAddress(hDwm, "DwmSetWindowAttribute");
        if (set_attr) {
            BOOL dark = isDark;
            set_attr(hwnd, 20, &dark, sizeof(dark));
            set_attr(hwnd, 19, &dark, sizeof(dark));
        }
        FreeLibrary(hDwm);
    }
}

/* Linear color blending for precise alpha opacity */
static inline COLORREF BlendColor(COLORREF fg, COLORREF bg, float alpha) {
    int r = (int)(GetRValue(fg) * alpha + GetRValue(bg) * (1.0f - alpha) + 0.5f);
    int g = (int)(GetGValue(fg) * alpha + GetGValue(bg) * (1.0f - alpha) + 0.5f);
    int b = (int)(GetBValue(fg) * alpha + GetBValue(bg) * (1.0f - alpha) + 0.5f);
    return RGB(r, g, b);
}

/* Detect target resolution and aspect ratio directly from PE section .zres and build configuration */
static void DetectResolutionInfo(void) {
    int w = 640;
    int h = 480;
    bool has_zres = false;

    HMODULE hExe = GetModuleHandleA(NULL);
    if (hExe) {
        PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)hExe;
        if (dos->e_magic == IMAGE_DOS_SIGNATURE) {
            PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)((BYTE*)hExe + dos->e_lfanew);
            if (nt->Signature == IMAGE_NT_SIGNATURE) {
                PIMAGE_SECTION_HEADER sec = IMAGE_FIRST_SECTION(nt);
                for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++) {
                    if (!memcmp(sec[i].Name, ".zdata\0\0", 8) && sec[i].Misc.VirtualSize >= 0x1850) {
                        BYTE *secData = (BYTE*)hExe + sec[i].VirtualAddress;
                        DWORD magic = *(DWORD*)(secData + 0x1800);
                        if (magic == 0x53455A52) {
                            DWORD stored_w = *(DWORD*)(secData + 0x1848);
                            DWORD stored_h = *(DWORD*)(secData + 0x184C);
                            if (stored_w >= MIN_TARGET_W && stored_h >= MIN_TARGET_H) {
                                w = (int)stored_w;
                                h = (int)stored_h;
                                has_zres = true;
                                break;
                            }
                        }
                    }
                    if (strncmp((char*)sec[i].Name, ".zres", 5) == 0) {
                        has_zres = true;
                        BYTE *secData = (BYTE*)hExe + sec[i].VirtualAddress;
                        DWORD magic = *(DWORD*)secData;
                        if (magic == 0x53455A52) { /* 'ZRES' */
                            DWORD stored_w = *(DWORD*)(secData + 0x48);
                            DWORD stored_h = *(DWORD*)(secData + 0x4C);
                            if (stored_w >= MIN_TARGET_W && stored_h >= MIN_TARGET_H) {
                                w = (int)stored_w;
                                h = (int)stored_h;
                            }
                        }
                        break;
                    }
                }
            }
        }
    }

#ifdef TARGET_W
    if (!has_zres) {
        w = TARGET_W;
    }
#endif
#ifdef TARGET_H
    if (!has_zres) {
        h = TARGET_H;
    }
#endif

/* In Lite Edition, custom resolution engine is fully supported */

    /* Strictly enforce minimum limit 480x320 */
    if (has_zres) {
        if (w < MIN_TARGET_W) w = MIN_TARGET_W;
        if (h < MIN_TARGET_H) h = MIN_TARGET_H;
    }

    if (w != 640 || h != 480) {
        char gdir[MAX_PATH] = {0};
        zuma_get_game_dir(gdir, MAX_PATH);
        if (!zhu_has_customres_assets_in_dir(gdir)) {
            w = 640;
            h = 480;
        }
    }

    g_res.w = w;
    g_res.h = h;
    g_res.has_zres = has_zres;

    /* Calculate Aspect Ratio description */
    if (w * 3 == h * 4) {
        if (w == 640 && h == 480) strcpy(g_res.ratioStr, "4:3 (VGA Standard)");
        else if (w == 800 && h == 600) strcpy(g_res.ratioStr, "4:3 (SVGA Standard)");
        else snprintf(g_res.ratioStr, sizeof(g_res.ratioStr), "4:3 Standard");
    } else if (w * 9 == h * 16) {
        snprintf(g_res.ratioStr, sizeof(g_res.ratioStr), "16:9 (Widescreen)");
    } else if (w * 10 == h * 16) {
        snprintf(g_res.ratioStr, sizeof(g_res.ratioStr), "16:10 (Wide)");
    } else if (w * 4 == h * 5) {
        snprintf(g_res.ratioStr, sizeof(g_res.ratioStr), "5:4 (Standard)");
    } else if (w * 9 == h * 21) {
        snprintf(g_res.ratioStr, sizeof(g_res.ratioStr), "21:9 (Ultrawide)");
    } else {
        float r = (float)w / (float)h;
        snprintf(g_res.ratioStr, sizeof(g_res.ratioStr), "%.2f:1 (Custom)", r);
    }
}

/* Read Zuma.exe metadata strictly from PE Version Information */
static void LoadZumaMetadata(void) {
    memset(&g_meta, 0, sizeof(g_meta));
    char gameDir[MAX_PATH] = {0};
    char exePath[MAX_PATH] = {0};
    zuma_get_game_dir(gameDir, MAX_PATH);
    snprintf(exePath, sizeof(exePath), "%s\\Zuma.exe", gameDir);
    if (GetFileAttributesA(exePath) == INVALID_FILE_ATTRIBUTES) {
        GetModuleFileNameA(NULL, exePath, MAX_PATH);
    }

    const char *pSlash = strrchr(exePath, '\\');
    if (!pSlash) pSlash = strrchr(exePath, '/');
    if (pSlash) {
        snprintf(g_meta.fileName, sizeof(g_meta.fileName), "%s", pSlash + 1);
    } else {
        snprintf(g_meta.fileName, sizeof(g_meta.fileName), "%s", exePath);
    }

    DWORD dwDummy = 0;
    DWORD dwSize = GetFileVersionInfoSizeA(exePath, &dwDummy);
    if (dwSize > 0) {
        BYTE *pData = (BYTE*)malloc(dwSize);
        if (pData) {
            if (GetFileVersionInfoA(exePath, 0, dwSize, pData)) {
                /* 1. Extract binary version from VS_FIXEDFILEINFO */
                VS_FIXEDFILEINFO *pFixed = NULL;
                UINT fixedLen = 0;
                if (VerQueryValueA(pData, "\\", (LPVOID*)&pFixed, &fixedLen) && pFixed && fixedLen >= sizeof(VS_FIXEDFILEINFO)) {
                    snprintf(g_meta.fileVersion, sizeof(g_meta.fileVersion), "%u.%u.%u.%u",
                             HIWORD(pFixed->dwFileVersionMS), LOWORD(pFixed->dwFileVersionMS),
                             HIWORD(pFixed->dwFileVersionLS), LOWORD(pFixed->dwFileVersionLS));
                }

                /* 2. Extract StringFileInfo from Translation block */
                struct LANGANDCODEPAGE {
                    WORD wLanguage;
                    WORD wCodePage;
                } *lpTranslate = NULL;
                UINT cbTranslate = 0;

                if (VerQueryValueA(pData, "\\VarFileInfo\\Translation", (LPVOID*)&lpTranslate, &cbTranslate) && cbTranslate >= sizeof(struct LANGANDCODEPAGE)) {
                    int numTranslations = cbTranslate / sizeof(struct LANGANDCODEPAGE);
                    for (int t = 0; t < numTranslations; t++) {
                        char subBlock[128];
                        char *strVal = NULL;
                        UINT strLen = 0;

                        #define QUERY_META(key, dst) do { \
                            if (dst[0] == '\0') { \
                                snprintf(subBlock, sizeof(subBlock), "\\StringFileInfo\\%04x%04x\\" key, lpTranslate[t].wLanguage, lpTranslate[t].wCodePage); \
                                if (VerQueryValueA(pData, subBlock, (LPVOID*)&strVal, &strLen) && strVal && strLen > 0) { \
                                    snprintf(dst, sizeof(dst), "%s", strVal); \
                                } \
                            } \
                        } while(0)

                        QUERY_META("ProductName", g_meta.productName);
                        QUERY_META("FileVersion", g_meta.fileVersion);
                        QUERY_META("CompanyName", g_meta.companyName);
                        QUERY_META("SpecialBuild", g_meta.specialBuild);
                        QUERY_META("FileDescription", g_meta.fileDescription);
                    }
                }
            }
            free(pData);
        }
    }

    /* Fallback resolution if metadata is omitted from PE Version Information */
    if (g_meta.productName[0] == '\0') strcpy(g_meta.productName, "Zuma Deluxe");
    if (g_meta.fileVersion[0] == '\0') strcpy(g_meta.fileVersion, "1.0.0.1");

    /* Version string normalization: convert "1, 0, 0, 1" to "1.0.0.1" */
    for (char *p = g_meta.fileVersion; *p; p++) {
        if (*p == ',') {
            *p = '.';
        } else if (*p == ' ') {
            memmove(p, p + 1, strlen(p));
            p--;
        }
    }

    /* 1. Publisher resolution with honest detection tag */
    if (g_meta.companyName[0] == '\0' || strcmp(g_meta.companyName, "N/A") == 0) {
        strcpy(g_meta.companyName, "PopCap Games, Inc. (detected)");
    }

    /* 2. Special Build / Distributor resolution (Strict hierarchy & source tagging) */
    if (g_meta.specialBuild[0] == '\0' || strcmp(g_meta.specialBuild, "None") == 0) {
        char launchBuf[512] = {0};
        FILE *fp = fopen("launch.ini", "rb");
        if (fp) {
            fread(launchBuf, 1, sizeof(launchBuf) - 1, fp);
            fclose(fp);
        }

        char partnerBuf[1024] = {0};
        fp = fopen("properties\\partner.xml", "rb");
        if (fp) {
            fread(partnerBuf, 1, sizeof(partnerBuf) - 1, fp);
            fclose(fp);
        }

        if (strstr(launchBuf, "RealArcade=Yes")) {
            strcpy(g_meta.specialBuild, "Presented by RealArcade (launch.ini)");
        } else if (strstr(partnerBuf, "real.com")) {
            strcpy(g_meta.specialBuild, "Presented by RealArcade (partner.xml)");
        } else if (strstr(partnerBuf, "gamehouse.com")) {
            strcpy(g_meta.specialBuild, "Presented by GameHouse (partner.xml)");
        } else if (strstr(partnerBuf, "zone.msn.com") || strstr(partnerBuf, "msn.com")) {
            strcpy(g_meta.specialBuild, "Presented by MSN Games (partner.xml)");
        } else if (strstr(partnerBuf, "shockwave.com")) {
            strcpy(g_meta.specialBuild, "Presented by Shockwave (partner.xml)");
        } else if (strstr(partnerBuf, "bigfish")) {
            strcpy(g_meta.specialBuild, "Presented by Big Fish Games (partner.xml)");
        } else {
            strcpy(g_meta.specialBuild, "None detected");
        }
    }
}

/* Shared 3-way configuration path: <ZumaDir>\properties\zucomplexconf.ini */
static void GetZumaConfInfPath(char *out_path, size_t cap, bool ensure_dir) {
    if (!out_path || cap < 8) return;
    if (ensure_dir) {
        zuma_conf_resolve_write(out_path, cap);
    } else {
        zuma_conf_resolve_read(out_path, cap);
    }
}

/* Mapping from g_modules[] index (0..16) to CompMask index in ZuCompleluxe.exe (0..138) */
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

static void LoadCheckerConfigFromInf(void) {
    char inf_path[MAX_PATH];
    GetZumaConfInfPath(inf_path, sizeof(inf_path), false);
    if (GetFileAttributesA(inf_path) == INVALID_FILE_ATTRIBUTES) return;

    char comp_mask[160] = {0};
    GetPrivateProfileStringA("Zuma", "CompMask", "", comp_mask, sizeof(comp_mask), inf_path);
    size_t mask_len = strlen(comp_mask);

    for (int i = 0; i < MODULE_COUNT; i++) {
        if (g_modules[i].is_mandatory || !g_modules[i].exists) continue;
#ifdef ZUCOMPLELUXE_LITE
        if (g_modules[i].is_lite_excluded) continue;
#endif
        int val = (int)GetPrivateProfileIntA("Sidecars", g_modules[i].filename, -1, inf_path);
        if (val == -1 && strcmp(g_modules[i].filename, "zumacolorblind.dll") == 0) {
            val = (int)GetPrivateProfileIntA("Sidecars", "zumablindcolor.dll", -1, inf_path);
        } else if (val == -1 && strcmp(g_modules[i].filename, "zumaextracurve.dll") == 0) {
            val = (int)GetPrivateProfileIntA("Sidecars", "zumaextrapath.dll", -1, inf_path);
        }
        if (val == 0 || val == 1) {
            g_modules[i].enabled = (val != 0);
        } else {
            int ci = k_mod_to_compmask_idx[i];
            if (mask_len >= 124 && ci >= 0 && (size_t)ci < mask_len &&
                (comp_mask[ci] == '0' || comp_mask[ci] == '1')) {
                g_modules[i].enabled = (comp_mask[ci] == '1');
            }
        }
    }
}

static void SyncCompMaskSectionKey(const char *inf_path, const char *section) {
    char comp_mask[160] = {0};
    GetPrivateProfileStringA(section, "CompMask", "", comp_mask, sizeof(comp_mask), inf_path);
    size_t len = strlen(comp_mask);
    if (len < 124) return;
    while (len < 144 && len < sizeof(comp_mask) - 1) {
        comp_mask[len++] = '1';
    }
    comp_mask[len] = '\0';

    for (int i = 0; i < MODULE_COUNT; i++) {
        int ci = k_mod_to_compmask_idx[i];
        if (ci >= 0 && (size_t)ci < len) {
            comp_mask[ci] = g_modules[i].enabled ? '1' : '0';
        }
    }
    WritePrivateProfileStringA(section, "CompMask", comp_mask, inf_path);
}

static void SaveCheckerConfigToInf(void) {
    char inf_path[MAX_PATH];
    GetZumaConfInfPath(inf_path, sizeof(inf_path), true);

    for (int i = 0; i < MODULE_COUNT; i++) {
        if (g_modules[i].is_mandatory) continue;
#ifdef ZUCOMPLELUXE_LITE
        if (g_modules[i].is_lite_excluded) {
            WritePrivateProfileStringA("Sidecars", g_modules[i].filename, "0", inf_path);
            continue;
        }
#endif
        WritePrivateProfileStringA("Sidecars", g_modules[i].filename, g_modules[i].enabled ? "1" : "0", inf_path);
    }
    WritePrivateProfileStringA("Sidecars", "zumablindcolor.dll", NULL, inf_path);
    WritePrivateProfileStringA("Sidecars", "zumaextrapath.dll", NULL, inf_path);

    SyncCompMaskSectionKey(inf_path, "Zuma");
    SyncCompMaskSectionKey(inf_path, "PatchOnly");
    WritePrivateProfileStringA(NULL, NULL, NULL, inf_path);
}

/* Check existence of all sidecar DLLs in modules/ and restore [Sidecars] states */
static void CheckModules(void) {
    char gameDir[MAX_PATH] = {0};
    zuma_get_game_dir(gameDir, MAX_PATH);
    for (int i = 0; i < MODULE_COUNT; i++) {
#ifdef ZUCOMPLELUXE_LITE
        if (g_modules[i].is_lite_excluded) {
            /* In Lite Edition, excluded sidecars are always disabled regardless of files on disk */
            g_modules[i].exists = false;
            g_modules[i].enabled = false;
            continue;
        }
#endif
        char path[MAX_PATH];
        if (gameDir[0]) {
            snprintf(path, sizeof(path), "%s\\modules\\%s", gameDir, g_modules[i].filename);
        } else {
            snprintf(path, sizeof(path), "modules\\%s", g_modules[i].filename);
        }
        DWORD attr = GetFileAttributesA(path);
        g_modules[i].exists = (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY));
        g_modules[i].enabled = g_modules[i].exists;
    }
    LoadCheckerConfigFromInf();
}

/* Draw a classic Windows GroupBox with seamless background-cut title */
static void DrawClassicGroupBox(HDC hdc, RECT *rc, const char *title, COLORREF borderCol, COLORREF bgCol, COLORREF textCol, HFONT hFont) {
    HFONT oldFont = (HFONT)SelectObject(hdc, hFont);

    SIZE sz;
    GetTextExtentPoint32A(hdc, title, (int)strlen(title), &sz);

    int textX = rc->left + 12;
    int topY = rc->top + (sz.cy / 2);

    HPEN hPen = CreatePen(PS_SOLID, 1, borderCol);
    HPEN oldPen = (HPEN)SelectObject(hdc, hPen);

    MoveToEx(hdc, rc->left, topY, NULL);
    LineTo(hdc, textX - 4, topY);

    MoveToEx(hdc, textX + sz.cx + 4, topY, NULL);
    LineTo(hdc, rc->right, topY);
    LineTo(hdc, rc->right, rc->bottom);
    LineTo(hdc, rc->left, rc->bottom);
    LineTo(hdc, rc->left, topY);

    SelectObject(hdc, oldPen);
    DeleteObject(hPen);

    SetTextColor(hdc, textCol);
    SetBkColor(hdc, bgCol);
    SetBkMode(hdc, OPAQUE);
    TextOutA(hdc, textX, rc->top, title, (int)strlen(title));

    SelectObject(hdc, oldFont);
}

/* Draw modern checkbox with strict 50% opacity when unusable/unclickable */
static void DrawModernCheckbox(HDC hdc, RECT *rc, bool isChecked, bool isMandatory, bool isMissing, bool isLiteExcluded, bool isHover, BOOL isDark, COLORREF dlgBg) {
    int boxSize = 14;
    int boxX = rc->left + ((rc->right - rc->left) - boxSize) / 2;
    int boxY = rc->top + ((rc->bottom - rc->top) - boxSize) / 2;

    bool isUnusable = isMandatory || isMissing || isLiteExcluded;

    COLORREF bgCol, borderCol, checkCol;
    if (isDark) {
        if (isLiteExcluded) {
            bgCol = RGB(36, 36, 40);
            borderCol = RGB(85, 85, 95);
            checkCol = RGB(150, 150, 160);
        } else if (isMissing) {
            bgCol = RGB(45, 25, 25);
            borderCol = RGB(160, 45, 45);
            checkCol = RGB(239, 68, 68);
        } else if (isMandatory) {
            bgCol = RGB(16, 38, 58);
            borderCol = RGB(56, 189, 248);
            checkCol = RGB(56, 189, 248);
        } else if (isChecked) {
            bgCol = isHover ? RGB(26, 48, 36) : RGB(20, 38, 28);
            borderCol = isHover ? RGB(74, 222, 128) : RGB(46, 160, 90);
            checkCol = RGB(74, 222, 128);
        } else {
            bgCol = isHover ? RGB(45, 45, 52) : RGB(35, 35, 40);
            borderCol = isHover ? RGB(100, 100, 115) : RGB(70, 70, 80);
            checkCol = RGB(0, 0, 0);
        }
    } else {
        if (isLiteExcluded) {
            bgCol = RGB(242, 242, 245);
            borderCol = RGB(175, 175, 182);
            checkCol = RGB(130, 130, 138);
        } else if (isMissing) {
            bgCol = RGB(254, 242, 242);
            borderCol = RGB(239, 68, 68);
            checkCol = RGB(220, 38, 38);
        } else if (isMandatory) {
            bgCol = RGB(224, 242, 254);
            borderCol = RGB(2, 132, 199);
            checkCol = RGB(2, 132, 199);
        } else if (isChecked) {
            bgCol = isHover ? RGB(220, 252, 231) : RGB(240, 253, 244);
            borderCol = isHover ? RGB(22, 163, 74) : RGB(34, 197, 94);
            checkCol = RGB(22, 128, 61);
        } else {
            bgCol = isHover ? RGB(240, 240, 245) : RGB(255, 255, 255);
            borderCol = isHover ? RGB(120, 120, 130) : RGB(170, 170, 175);
            checkCol = RGB(0, 0, 0);
        }
    }

    /* Apply strict 50% opacity (faded/disabled) when module cannot be toggled */
    if (isUnusable) {
        bgCol     = BlendColor(bgCol, dlgBg, 0.50f);
        borderCol = BlendColor(borderCol, dlgBg, 0.50f);
        checkCol  = BlendColor(checkCol, dlgBg, 0.50f);
    }

    HBRUSH hBr = CreateSolidBrush(bgCol);
    HPEN hPen = CreatePen(PS_SOLID, 1, borderCol);
    HBRUSH oldBr = (HBRUSH)SelectObject(hdc, hBr);
    HPEN oldPen = (HPEN)SelectObject(hdc, hPen);

    RoundRect(hdc, boxX, boxY, boxX + boxSize, boxY + boxSize, 3, 3);

    if (isChecked) {
        HPEN hCheckPen = CreatePen(PS_SOLID, 2, checkCol);
        SelectObject(hdc, hCheckPen);
        MoveToEx(hdc, boxX + 3, boxY + 7, NULL);
        LineTo(hdc, boxX + 6, boxY + 10);
        LineTo(hdc, boxX + 11, boxY + 4);
        DeleteObject(hCheckPen);
    } else if (isLiteExcluded) {
        /* Omitted sidecar in Lite Edition: subtle horizontal grey dash */
        HPEN hDashPen = CreatePen(PS_SOLID, 2, checkCol);
        SelectObject(hdc, hDashPen);
        MoveToEx(hdc, boxX + 4, boxY + 7, NULL);
        LineTo(hdc, boxX + 11, boxY + 7);
        DeleteObject(hDashPen);
    } else if (isMissing) {
        HPEN hXPen = CreatePen(PS_SOLID, 1, checkCol);
        SelectObject(hdc, hXPen);
        MoveToEx(hdc, boxX + 4, boxY + 4, NULL);
        LineTo(hdc, boxX + 10, boxY + 10);
        MoveToEx(hdc, boxX + 10, boxY + 4, NULL);
        LineTo(hdc, boxX + 4, boxY + 10);
        DeleteObject(hXPen);
    }

    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(hBr);
    DeleteObject(hPen);
}

/* Draw classic button with pixel-perfect background clear (no bright corner dots) */
static void DrawClassicButton(DRAWITEMSTRUCT *dis, const char *label, bool isDefault, bool isHover, BOOL isDark, HFONT hFont) {
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    bool isPressed = (dis->itemState & ODS_SELECTED) != 0;

    /* 1. Pre-fill entire button DC with exact dialog background color to prevent light corner artifacts */
    COLORREF dlgBg = isDark ? RGB(32, 32, 36) : GetSysColor(COLOR_BTNFACE);
    HBRUSH hBrDlg = CreateSolidBrush(dlgBg);
    FillRect(hdc, &rc, hBrDlg);
    DeleteObject(hBrDlg);

    COLORREF bgCol, borderCol, textCol;
    if (isDark) {
        if (isPressed) {
            bgCol = RGB(35, 35, 38);
            borderCol = isDefault ? RGB(0, 120, 215) : RGB(90, 90, 95);
        } else if (isHover) {
            bgCol = RGB(55, 55, 60);
            borderCol = isDefault ? RGB(30, 144, 255) : RGB(100, 100, 108);
        } else {
            bgCol = RGB(45, 45, 48);
            borderCol = isDefault ? RGB(0, 120, 215) : RGB(75, 75, 82);
        }
        textCol = RGB(240, 240, 245);
    } else {
        if (isPressed) {
            bgCol = RGB(204, 206, 212);
            borderCol = isDefault ? RGB(0, 102, 204) : RGB(140, 140, 145);
        } else if (isHover) {
            bgCol = RGB(229, 231, 236);
            borderCol = isDefault ? RGB(0, 102, 204) : RGB(160, 160, 165);
        } else {
            bgCol = RGB(240, 240, 243);
            borderCol = isDefault ? RGB(0, 102, 204) : RGB(180, 180, 185);
        }
        textCol = RGB(20, 20, 25);
    }

    HBRUSH hBr = CreateSolidBrush(bgCol);
    HPEN hPen = CreatePen(PS_SOLID, 1, borderCol);
    HBRUSH oldBr = (HBRUSH)SelectObject(hdc, hBr);
    HPEN oldPen = (HPEN)SelectObject(hdc, hPen);

    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, 4, 4);

    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(hBr);
    DeleteObject(hPen);

    HFONT oldFont = (HFONT)SelectObject(hdc, hFont);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, textCol);

    DrawTextA(hdc, label, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    SelectObject(hdc, oldFont);
}

static inline Clay_Color ZDC_ClayColor(COLORREF col, uint8_t alpha) {
    return (Clay_Color){ (float)GetRValue(col), (float)GetGValue(col), (float)GetBValue(col), (float)alpha };
}

static inline Clay_String ZDC_ClayStr(const char *s) {
    Clay_String str;
    str.isStaticallyAllocated = false;
    str.chars = (s != NULL) ? s : "";
    str.length = (s != NULL) ? (int32_t)strlen(s) : 0;
    return str;
}

static inline RECT ZDC_GetClayRect(Clay_ElementId id, int defX, int defY, int defW, int defH) {
    Clay_ElementData d = Clay_GetElementData(id);
    if (d.found) {
        RECT r = {
            (int)(d.boundingBox.x + 0.5f),
            (int)(d.boundingBox.y + 0.5f),
            (int)(d.boundingBox.x + d.boundingBox.width + 0.5f),
            (int)(d.boundingBox.y + d.boundingBox.height + 0.5f)
        };
        return r;
    }
    RECT r = { defX, defY, defX + defW, defY + defH };
    return r;
}

static void ZDC_EnsureFonts(void) {
    if (g_zdcFonts[ZDC_FONT_NORMAL]) return;
    g_zdcFonts[ZDC_FONT_NORMAL] = CreateFontA(
        15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI");
    g_zdcFonts[ZDC_FONT_SEMIBOLD] = CreateFontA(
        15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI");
    g_zdcFonts[ZDC_FONT_BOLD] = CreateFontA(
        15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI");
    g_zdcFonts[ZDC_FONT_NOTE] = CreateFontA(
        13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI");
    g_zdcFonts[ZDC_FONT_LINK] = CreateFontA(
        15, 0, 0, 0, FW_SEMIBOLD, FALSE, TRUE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI");
}

static void ZDC_DestroyFonts(void) {
    for (int i = 0; i < ZDC_FONT_COUNT; i++) {
        if (g_zdcFonts[i]) {
            DeleteObject(g_zdcFonts[i]);
            g_zdcFonts[i] = NULL;
        }
    }
    if (s_measure_dc) {
        DeleteDC(s_measure_dc);
        s_measure_dc = NULL;
    }
    if (s_clay_arena_mem) {
        Clay_SetCurrentContext(NULL);
        free(s_clay_arena_mem);
        s_clay_arena_mem = NULL;
        s_clay_init_done = false;
    }
}

static void ZDC_ClayErrorHandler(Clay_ErrorData err) {
    (void)err;
}

static Clay_Dimensions ZDC_ClayMeasureText(Clay_StringSlice text, Clay_TextElementConfig *config, void *userData) {
    (void)userData;
    ZDC_EnsureFonts();

    if (!s_measure_dc) {
        s_measure_dc = CreateCompatibleDC(NULL);
    }
    bool release_dc = false;
    HDC hdc = s_measure_dc;
    if (!hdc) {
        hdc = GetDC(NULL);
        release_dc = true;
    }

    uint16_t fid = (config && config->fontId < ZDC_FONT_COUNT) ? config->fontId : ZDC_FONT_NORMAL;
    HFONT font = g_zdcFonts[fid] ? g_zdcFonts[fid] : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HFONT oldFont = (HFONT)SelectObject(hdc, font);

    RECT rc = { 0, 0, 0, 0 };
    if (text.length > 0 && text.chars) {
        DrawTextA(hdc, text.chars, (int)text.length, &rc, DT_CALCRECT | DT_NOPREFIX | DT_SINGLELINE);
    } else {
        DrawTextA(hdc, " ", 1, &rc, DT_CALCRECT | DT_NOPREFIX | DT_SINGLELINE);
        rc.right = rc.left;
    }

    SelectObject(hdc, oldFont);
    if (release_dc) ReleaseDC(NULL, hdc);

    Clay_Dimensions dim;
    dim.width  = (float)(rc.right - rc.left);
    dim.height = (float)(rc.bottom - rc.top);
    return dim;
}

static void ZDC_InitClay(void) {
    if (s_clay_init_done) return;
    if (!s_clay_arena_mem) {
        uint32_t minMem = Clay_MinMemorySize();
        size_t cap = (size_t)minMem + 1024u * 1024u;
        s_clay_arena_mem = (uint8_t *)malloc(cap);
        if (!s_clay_arena_mem) return;
        memset(s_clay_arena_mem, 0, cap);
        Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(cap, s_clay_arena_mem);
        Clay_ErrorHandler errHandler = { ZDC_ClayErrorHandler, NULL };
        Clay_Initialize(arena, (Clay_Dimensions){ 656.0f, 640.0f }, errHandler);
        Clay_SetMeasureTextFunction(ZDC_ClayMeasureText, NULL);
        s_clay_init_done = true;
    }
}

static void ZDC_DeclareKVRow(const char *label, const char *value, bool isLink, COLORREF colSec, COLORREF colVal, COLORREF colLink) {
    CLAY_AUTO_ID({
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
            .childGap = 6,
            .childAlignment = { .y = CLAY_ALIGN_Y_TOP }
        }
    }) {
        CLAY_AUTO_ID({
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(92.0f), CLAY_SIZING_FIT(0) }
            }
        }) {
            CLAY_TEXT(ZDC_ClayStr(label), CLAY_TEXT_CONFIG({
                .fontId = ZDC_FONT_NORMAL,
                .fontSize = 15,
                .textColor = ZDC_ClayColor(colSec, 255),
                .wrapMode = CLAY_TEXT_WRAP_NONE
            }));
        }
        if (isLink) {
            CLAY_AUTO_ID({
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childGap = 6,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY_TEXT(ZDC_ClayStr(value), CLAY_TEXT_CONFIG({
                    .fontId = ZDC_FONT_NORMAL,
                    .fontSize = 15,
                    .textColor = ZDC_ClayColor(colVal, 255),
                    .wrapMode = CLAY_TEXT_WRAP_NONE
                }));
                CLAY(CLAY_ID("ZDC_DevGithubBtn"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(20), CLAY_SIZING_FIXED(20) } }
                }) {}
                CLAY(CLAY_ID("ZDC_DevGitlabBtn"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(20), CLAY_SIZING_FIXED(20) } }
                }) {}
            }
        } else {
            CLAY_AUTO_ID({
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }
                }
            }) {
                CLAY_TEXT(ZDC_ClayStr(value), CLAY_TEXT_CONFIG({
                    .fontId = ZDC_FONT_NORMAL,
                    .fontSize = 15,
                    .textColor = ZDC_ClayColor(colVal, 255),
                    .wrapMode = CLAY_TEXT_WRAP_WORDS
                }));
            }
        }
    }
}

static void ZDC_DeclareTableHeader(COLORREF colTextSec) {
    CLAY_AUTO_ID({
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
            .padding = { .left = 4, .right = 4, .top = 0, .bottom = 2 },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
        }
    }) {
        CLAY_AUTO_ID({
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(52), CLAY_SIZING_FIT(0) },
                .childAlignment = { .x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            CLAY_TEXT(CLAY_STRING("Enable"), CLAY_TEXT_CONFIG({
                .fontId = ZDC_FONT_SEMIBOLD,
                .fontSize = 15,
                .textColor = ZDC_ClayColor(colTextSec, 255),
                .wrapMode = CLAY_TEXT_WRAP_NONE
            }));
        }
        CLAY_AUTO_ID({
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(156), CLAY_SIZING_FIT(0) },
                .padding = { .left = 10 }
            }
        }) {
            CLAY_TEXT(CLAY_STRING("Module"), CLAY_TEXT_CONFIG({
                .fontId = ZDC_FONT_SEMIBOLD,
                .fontSize = 15,
                .textColor = ZDC_ClayColor(colTextSec, 255),
                .wrapMode = CLAY_TEXT_WRAP_NONE
            }));
        }
        CLAY_AUTO_ID({
            .layout = {
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }
            }
        }) {
            CLAY_TEXT(CLAY_STRING("Description"), CLAY_TEXT_CONFIG({
                .fontId = ZDC_FONT_SEMIBOLD,
                .fontSize = 15,
                .textColor = ZDC_ClayColor(colTextSec, 255),
                .wrapMode = CLAY_TEXT_WRAP_NONE
            }));
        }
        CLAY_AUTO_ID({
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(112), CLAY_SIZING_FIT(0) },
                .padding = { .left = 5 }
            }
        }) {
            CLAY_TEXT(CLAY_STRING("Status"), CLAY_TEXT_CONFIG({
                .fontId = ZDC_FONT_SEMIBOLD,
                .fontSize = 15,
                .textColor = ZDC_ClayColor(colTextSec, 255),
                .wrapMode = CLAY_TEXT_WRAP_NONE
            }));
        }
    }
}

static void ZDC_DeclareModuleRow(
    int i,
    COLORREF colBg, COLORREF colTextPri, COLORREF colTextSec,
    COLORREF colSuccess, COLORREF colError, COLORREF colDisabled,
    COLORREF colBadgeBg, COLORREF colBadgeBorder, COLORREF colBadgeText
) {
#ifdef ZUCOMPLELUXE_LITE
    bool isExcluded = g_modules[i].is_lite_excluded;
#else
    bool isExcluded = false;
#endif
    bool isUnusable = g_modules[i].is_mandatory || !g_modules[i].exists || isExcluded;
    bool canToggle  = !isUnusable;
    bool isRowHover = canToggle && g_modules[i].hover;

    COLORREF nameCol = isUnusable ? BlendColor(colTextPri, colBg, 0.70f)
                                  : (g_modules[i].enabled ? colTextPri : colDisabled);
    COLORREF descCol = isUnusable ? BlendColor(colTextSec, colBg, 0.70f)
                                  : (g_modules[i].enabled ? colTextSec : colDisabled);

    Clay_Color rowBg = { 0, 0, 0, 0 };
    if (isRowHover) {
        COLORREF hl = g_isDarkMode ? RGB(44, 46, 54) : RGB(224, 227, 235);
        rowBg = ZDC_ClayColor(hl, 255);
    }

    CLAY(CLAY_IDI("ZDC_ModRow", i), {
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(20) },
            .padding = { .left = 4, .right = 4, .top = 1, .bottom = 1 },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = rowBg,
        .cornerRadius = CLAY_CORNER_RADIUS(3)
    }) {
        /* Col 1: Checkbox slot */
        CLAY(CLAY_IDI("ZDC_ModChk", i), {
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(52), CLAY_SIZING_FIXED(18) }
            }
        }) {}

        /* Col 2: Module filename */
        CLAY_AUTO_ID({
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(156), CLAY_SIZING_FIT(0) },
                .padding = { .left = 10, .right = 6 }
            }
        }) {
            CLAY_TEXT(ZDC_ClayStr(g_modules[i].disp_name), CLAY_TEXT_CONFIG({
                .fontId = ZDC_FONT_NORMAL,
                .fontSize = 15,
                .textColor = ZDC_ClayColor(nameCol, 255),
                .wrapMode = CLAY_TEXT_WRAP_NONE
            }));
        }

        /* Col 3: Description (auto-wrapped) */
        CLAY_AUTO_ID({
            .layout = {
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .padding = { .right = 8 }
            }
        }) {
            CLAY_TEXT(ZDC_ClayStr(g_modules[i].desc), CLAY_TEXT_CONFIG({
                .fontId = ZDC_FONT_NORMAL,
                .fontSize = 15,
                .textColor = ZDC_ClayColor(descCol, 255),
                .wrapMode = CLAY_TEXT_WRAP_WORDS
            }));
        }

        /* Col 4: Status badge / text */
        CLAY_AUTO_ID({
            .layout = {
                .sizing = { CLAY_SIZING_FIXED(112), CLAY_SIZING_FIT(0) },
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            if (g_modules[i].is_mandatory) {
                CLAY_AUTO_ID({
                    .layout = {
                        .padding = { .left = 5, .right = 5, .top = 1, .bottom = 1 }
                    },
                    .backgroundColor = ZDC_ClayColor(colBadgeBg, 255),
                    .cornerRadius = CLAY_CORNER_RADIUS(4),
                    .border = { .color = ZDC_ClayColor(colBadgeBorder, 255), .width = { 1, 1, 1, 1, 0 } }
                }) {
                    CLAY_TEXT(CLAY_STRING("[OK] Required"), CLAY_TEXT_CONFIG({
                        .fontId = ZDC_FONT_BOLD,
                        .fontSize = 15,
                        .textColor = ZDC_ClayColor(colBadgeText, 255),
                        .wrapMode = CLAY_TEXT_WRAP_NONE
                    }));
                }
            } else {
                const char *statusStr = "[OK] Present";
                COLORREF statusCol = colSuccess;
#ifdef ZUCOMPLELUXE_LITE
                if (g_modules[i].is_lite_excluded) {
                    statusStr = "[OMITTED]";
                    statusCol = colDisabled;
                } else
#endif
                if (!g_modules[i].exists) {
                    statusStr = "[MISSING]";
                    statusCol = colError;
                } else if (!g_modules[i].enabled) {
                    statusStr = "[OFF] Disabled";
                    statusCol = g_isDarkMode ? RGB(251, 146, 60) : RGB(194, 65, 12);
                }
                CLAY_AUTO_ID({
                    .layout = { .padding = { .left = 5 } }
                }) {
                    CLAY_TEXT(ZDC_ClayStr(statusStr), CLAY_TEXT_CONFIG({
                        .fontId = ZDC_FONT_SEMIBOLD,
                        .fontSize = 15,
                        .textColor = ZDC_ClayColor(statusCol, 255),
                        .wrapMode = CLAY_TEXT_WRAP_NONE
                    }));
                }
            }
        }
    }
}

static Clay_RenderCommandArray ZDC_BuildClayLayout(int clientW, int clientH, bool probeMode) {
    ZDC_InitClay();
    ZDC_EnsureFonts();

    static char s_patchBuf[64];
    static char s_resStr[48];
#ifdef ZUCOMPLELUXE_LITE
    snprintf(s_patchBuf, sizeof(s_patchBuf), "ZuCompleluxe %s Lite", ZUCOMPLELUXE_VERSION);
#else
    snprintf(s_patchBuf, sizeof(s_patchBuf), "ZuCompleluxe %s", ZUCOMPLELUXE_VERSION);
#endif
    snprintf(s_resStr, sizeof(s_resStr), "%d x %d", g_res.w, g_res.h);

    COLORREF colBg          = g_isDarkMode ? RGB(32, 32, 36)   : GetSysColor(COLOR_BTNFACE);
    COLORREF colBorder      = g_isDarkMode ? RGB(65, 65, 72)   : RGB(180, 180, 185);
    COLORREF colTextPri     = g_isDarkMode ? RGB(235, 235, 240): RGB(20, 20, 20);
    COLORREF colTextSec     = g_isDarkMode ? RGB(160, 160, 168): RGB(105, 105, 112);
    COLORREF colSuccess     = g_isDarkMode ? RGB(74, 222, 128) : RGB(22, 128, 61);
    COLORREF colError       = g_isDarkMode ? RGB(248, 113, 113): RGB(220, 38, 38);
    COLORREF colDisabled    = g_isDarkMode ? RGB(130, 130, 138): RGB(130, 130, 135);
    COLORREF colWarning     = g_isDarkMode ? RGB(250, 204, 21) : RGB(180, 83, 9);
    COLORREF colBadgeBg     = g_isDarkMode ? RGB(12, 45, 72)   : RGB(224, 242, 254);
    COLORREF colBadgeBorder = g_isDarkMode ? RGB(56, 189, 248) : RGB(2, 132, 199);
    COLORREF colBadgeText   = g_isDarkMode ? RGB(56, 189, 248) : RGB(2, 132, 199);
    COLORREF colLink = colTextPri;

    bool isCustomAssets = (g_res.has_zres && (g_res.w != 640 || g_res.h != 480));
    bool stackInfoCols = (clientW < 580);
    Clay_SizingAxis rootH = probeMode ? CLAY_SIZING_FIT(0) : CLAY_SIZING_FIXED((float)clientH);
    Clay_SizingAxis bodyH = probeMode ? CLAY_SIZING_FIT(0) : CLAY_SIZING_GROW(0);

    Clay_SetLayoutDimensions((Clay_Dimensions){ (float)clientW, (float)(probeMode ? 1200 : clientH) });
    Clay_BeginLayout();

    CLAY(CLAY_ID("ZDC_Root"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED((float)clientW), rootH },
            .padding = { .left = 16, .right = 16, .top = 8, .bottom = 12 },
            .childGap = 8
        }
    }) {
        /* Scrollable middle viewport + optional vertical scrollbar gutter */
        CLAY(CLAY_ID("ZDC_BodyRow"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(0), bodyH },
                .childGap = 6
            }
        }) {
            CLAY(CLAY_ID("ZDC_BodyViewport"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), bodyH }
                },
                .clip = {
                    .vertical = !probeMode,
                    .childOffset = { 0.0f, probeMode ? 0.0f : -(float)g_scrollY }
                }
            }) {
                CLAY(CLAY_ID("ZDC_BodyContent"), {
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .padding = { .top = 8, .bottom = 4 },
                        .childGap = 12
                    }
                }) {
        /* --- 1. Game & Patch Information GroupBox Container --- */
        CLAY(CLAY_ID("ZDC_GroupInfo"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .padding = { .left = 14, .right = 14, .top = 20, .bottom = 10 }
            }
        }) {
            CLAY_AUTO_ID({
                .layout = {
                    .layoutDirection = stackInfoCols ? CLAY_TOP_TO_BOTTOM : CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childGap = stackInfoCols ? 5 : 20
                }
            }) {
                /* Left column */
                CLAY_AUTO_ID({
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { stackInfoCols ? CLAY_SIZING_GROW(0) : CLAY_SIZING_PERCENT(0.55f), CLAY_SIZING_FIT(0) },
                        .childGap = 5
                    }
                }) {
                    ZDC_DeclareKVRow("Product:",       g_meta.productName,  false, colTextSec, colTextPri, colLink);
                    ZDC_DeclareKVRow("Publisher:",     g_meta.companyName,  false, colTextSec, colTextPri, colLink);
                    ZDC_DeclareKVRow("Version:",       g_meta.fileVersion,  false, colTextSec, colTextPri, colLink);
                    ZDC_DeclareKVRow("Special Build:", g_meta.specialBuild, false, colTextSec, colTextPri, colLink);
                }

                /* Right column */
                CLAY_AUTO_ID({
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .childGap = 5
                    }
                }) {
                    ZDC_DeclareKVRow("Patch:",       s_patchBuf,     false, colTextSec, colTextPri, colLink);
                    ZDC_DeclareKVRow("Developer:",   "Rizky Bayuu",  true,  colTextSec, colTextPri, colLink);
                    ZDC_DeclareKVRow("License:",     "GPLv3 License",false, colTextSec, colTextPri, colLink);
                    ZDC_DeclareKVRow("Target File:", g_meta.fileName,false, colTextSec, colTextPri, colLink);
                }
            }
        }

        /* --- 2. Sidecar Module Dependencies GroupBox Container --- */
        CLAY(CLAY_ID("ZDC_GroupModules"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .padding = { .left = 12, .right = 12, .top = 20, .bottom = 10 },
                .childGap = 2
            }
        }) {
            ZDC_DeclareTableHeader(colTextSec);

            CLAY(CLAY_ID("ZDC_Sep1"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                .backgroundColor = ZDC_ClayColor(colBorder, 255)
            }) {}

            CLAY_AUTO_ID({
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .padding = { .top = 3 },
                    .childGap = 1
                }
            }) {
                for (int i = 0; i < GAMEPLAY_MODULE_COUNT; i++) {
                    ZDC_DeclareModuleRow(i, colBg, colTextPri, colTextSec, colSuccess, colError, colDisabled,
                                         colBadgeBg, colBadgeBorder, colBadgeText);
                }
            }
        }

        /* --- 3. Display & Custom Resolution System (.zres) GroupBox Container --- */
        CLAY(CLAY_ID("ZDC_GroupRes"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .padding = { .left = 12, .right = 12, .top = 20, .bottom = 10 },
                .childGap = 4
            }
        }) {
            /* Resolution info block */
            CLAY_AUTO_ID({
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .padding = { .left = 4, .right = 4, .bottom = 2 },
                    .childGap = 4
                }
            }) {
                /* Line 1: Resolution / Aspect Ratio / Limit */
                CLAY_AUTO_ID({
                    .layout = {
                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .childGap = 18,
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    }
                }) {
                    CLAY_AUTO_ID({
                        .layout = {
                            .layoutDirection = CLAY_LEFT_TO_RIGHT,
                            .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) },
                            .childGap = 6,
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        }
                    }) {
                        CLAY_TEXT(CLAY_STRING("Resolution:"), CLAY_TEXT_CONFIG({
                            .fontId = ZDC_FONT_NORMAL, .fontSize = 15,
                            .textColor = ZDC_ClayColor(colTextSec, 255), .wrapMode = CLAY_TEXT_WRAP_NONE
                        }));
                        CLAY_TEXT(ZDC_ClayStr(s_resStr), CLAY_TEXT_CONFIG({
                            .fontId = ZDC_FONT_BOLD, .fontSize = 15,
                            .textColor = ZDC_ClayColor(colTextPri, 255), .wrapMode = CLAY_TEXT_WRAP_NONE
                        }));
                    }

                    CLAY_AUTO_ID({
                        .layout = {
                            .layoutDirection = CLAY_LEFT_TO_RIGHT,
                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                            .childGap = 6,
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        }
                    }) {
                        CLAY_TEXT(CLAY_STRING("Aspect Ratio:"), CLAY_TEXT_CONFIG({
                            .fontId = ZDC_FONT_NORMAL, .fontSize = 15,
                            .textColor = ZDC_ClayColor(colTextSec, 255), .wrapMode = CLAY_TEXT_WRAP_NONE
                        }));
                        CLAY_TEXT(ZDC_ClayStr(g_res.ratioStr), CLAY_TEXT_CONFIG({
                            .fontId = ZDC_FONT_SEMIBOLD, .fontSize = 15,
                            .textColor = ZDC_ClayColor(colTextPri, 255), .wrapMode = CLAY_TEXT_WRAP_NONE
                        }));
                    }

                    CLAY_AUTO_ID({
                        .layout = {
                            .layoutDirection = CLAY_LEFT_TO_RIGHT,
                            .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) },
                            .childGap = 6,
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        }
                    }) {
                        CLAY_TEXT(CLAY_STRING("Limit:"), CLAY_TEXT_CONFIG({
                            .fontId = ZDC_FONT_NORMAL, .fontSize = 15,
                            .textColor = ZDC_ClayColor(colTextSec, 255), .wrapMode = CLAY_TEXT_WRAP_NONE
                        }));
                        CLAY_TEXT(CLAY_STRING("480 x 320"), CLAY_TEXT_CONFIG({
                            .fontId = ZDC_FONT_SEMIBOLD, .fontSize = 15,
                            .textColor = ZDC_ClayColor(colWarning, 255), .wrapMode = CLAY_TEXT_WRAP_NONE
                        }));
                    }
                }

                /* Line 2: Asset Mode (auto-padded & wrapped) */
                CLAY_AUTO_ID({
                    .layout = {
                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .childGap = 6,
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    }
                }) {
                    CLAY_TEXT(CLAY_STRING("Asset Mode:"), CLAY_TEXT_CONFIG({
                        .fontId = ZDC_FONT_NORMAL, .fontSize = 15,
                        .textColor = ZDC_ClayColor(colTextSec, 255), .wrapMode = CLAY_TEXT_WRAP_NONE
                    }));
                    CLAY_TEXT(ZDC_ClayStr(isCustomAssets ? "imagescustomres/" : "images/"), CLAY_TEXT_CONFIG({
                        .fontId = ZDC_FONT_SEMIBOLD, .fontSize = 15,
                        .textColor = ZDC_ClayColor(colTextPri, 255), .wrapMode = CLAY_TEXT_WRAP_NONE
                    }));
                    CLAY_AUTO_ID({
                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } }
                    }) {
                        CLAY_TEXT(
                            ZDC_ClayStr(isCustomAssets
                                ? "(Auto-loads scaled UI graphics; fallback to images/)"
                                : "(Vanilla 640x480 standard assets)"),
                            CLAY_TEXT_CONFIG({
                                .fontId = ZDC_FONT_NOTE, .fontSize = 13,
                                .textColor = ZDC_ClayColor(colTextSec, 255), .wrapMode = CLAY_TEXT_WRAP_WORDS
                            })
                        );
                    }
                }
            }

            CLAY(CLAY_ID("ZDC_Sep2"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                .backgroundColor = ZDC_ClayColor(colBorder, 255)
            }) {}

            ZDC_DeclareTableHeader(colTextSec);

            CLAY(CLAY_ID("ZDC_Sep3"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                .backgroundColor = ZDC_ClayColor(colBorder, 255)
            }) {}

            CLAY_AUTO_ID({
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .padding = { .top = 2 },
                    .childGap = 1
                }
            }) {
                for (int i = RES_MODULE_START; i < RES_MODULE_START + RES_MODULE_COUNT; i++) {
                    ZDC_DeclareModuleRow(i, colBg, colTextPri, colTextSec, colSuccess, colError, colDisabled,
                                         colBadgeBg, colBadgeBorder, colBadgeText);
                }
            }
        }
                } /* end ZDC_BodyContent */
            } /* end ZDC_BodyViewport */
            if (!probeMode && g_maxScrollY > 0) {
                CLAY(CLAY_ID("ZDC_VSBGutter"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(10), CLAY_SIZING_GROW(0) } }
                }) {}
            }
        } /* end ZDC_BodyRow */

        /* --- 4. Footer Row: Wrapped Tip + Quit/Run Button Slots --- */
        CLAY(CLAY_ID("ZDC_Footer"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .padding = { .left = 4, .right = 0, .top = 0, .bottom = 0 },
                .childGap = 12,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            CLAY_AUTO_ID({
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childGap = 2
                }
            }) {
#ifdef ZUCOMPLELUXE_LITE
                CLAY_TEXT(CLAY_STRING("Lite: WebP, Overlay & Transition modules omitted. F11 for fullscreen."), CLAY_TEXT_CONFIG({
                    .fontId = ZDC_FONT_NOTE, .fontSize = 13,
                    .textColor = ZDC_ClayColor(colTextSec, 255), .wrapMode = CLAY_TEXT_WRAP_WORDS
                }));
#else
                CLAY_TEXT(CLAY_STRING("Tip: Click checkboxes to toggle optional sidecars. Press F11 for borderless fullscreen."), CLAY_TEXT_CONFIG({
                    .fontId = ZDC_FONT_NOTE, .fontSize = 13,
                    .textColor = ZDC_ClayColor(colTextSec, 255), .wrapMode = CLAY_TEXT_WRAP_WORDS
                }));
#endif
                CLAY_TEXT(CLAY_STRING("Press Run to start Zuma Deluxe, or Quit to exit."), CLAY_TEXT_CONFIG({
                    .fontId = ZDC_FONT_NOTE, .fontSize = 13,
                    .textColor = ZDC_ClayColor(colTextSec, 255), .wrapMode = CLAY_TEXT_WRAP_WORDS
                }));
            }

            CLAY_AUTO_ID({
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) },
                    .childGap = 10,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("ZDC_BtnQuit"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(70), CLAY_SIZING_FIXED(26) } }
                }) {}
                CLAY(CLAY_ID("ZDC_BtnRun"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(70), CLAY_SIZING_FIXED(26) } }
                }) {}
            }
        }
    }

    return Clay_EndLayout(0.016f);
}

static void ZDC_RenderClayCommandsGdi(HDC hdc, Clay_RenderCommandArray cmds) {
    if (!hdc || cmds.length <= 0) return;

    for (int32_t i = 0; i < cmds.length; i++) {
        Clay_RenderCommand *cmd = &cmds.internalArray[i];
        RECT rc = {
            (int)(cmd->boundingBox.x + 0.5f),
            (int)(cmd->boundingBox.y + 0.5f),
            (int)(cmd->boundingBox.x + cmd->boundingBox.width + 0.5f),
            (int)(cmd->boundingBox.y + cmd->boundingBox.height + 0.5f)
        };

        switch (cmd->commandType) {
        case CLAY_RENDER_COMMAND_TYPE_RECTANGLE: {
            if (cmd->renderData.rectangle.backgroundColor.a <= 0.5f) break;
            COLORREF col = RGB((BYTE)cmd->renderData.rectangle.backgroundColor.r,
                               (BYTE)cmd->renderData.rectangle.backgroundColor.g,
                               (BYTE)cmd->renderData.rectangle.backgroundColor.b);
            HBRUSH hBr = CreateSolidBrush(col);
            float rad = cmd->renderData.rectangle.cornerRadius.topLeft;
            if (rad > 0.0f) {
                HBRUSH oldBr = (HBRUSH)SelectObject(hdc, hBr);
                HPEN oldPen = (HPEN)SelectObject(hdc, GetStockObject(NULL_PEN));
                int d = (int)(rad * 2.0f + 0.5f);
                RoundRect(hdc, rc.left, rc.top, rc.right + 1, rc.bottom + 1, d, d);
                SelectObject(hdc, oldBr);
                SelectObject(hdc, oldPen);
            } else {
                FillRect(hdc, &rc, hBr);
            }
            DeleteObject(hBr);
            break;
        }

        case CLAY_RENDER_COMMAND_TYPE_BORDER: {
            COLORREF col = RGB((BYTE)cmd->renderData.border.color.r,
                               (BYTE)cmd->renderData.border.color.g,
                               (BYTE)cmd->renderData.border.color.b);
            int penW = (int)cmd->renderData.border.width.top;
            if (penW < 1) penW = 1;
            HPEN hPen = CreatePen(PS_SOLID, penW, col);
            HPEN oldPen = (HPEN)SelectObject(hdc, hPen);
            HBRUSH oldBr = (HBRUSH)SelectObject(hdc, GetStockObject(NULL_BRUSH));
            float rad = cmd->renderData.border.cornerRadius.topLeft;
            if (rad > 0.0f) {
                int d = (int)(rad * 2.0f + 0.5f);
                RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, d, d);
            } else {
                Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
            }
            SelectObject(hdc, oldBr);
            SelectObject(hdc, oldPen);
            DeleteObject(hPen);
            break;
        }

        case CLAY_RENDER_COMMAND_TYPE_TEXT: {
            COLORREF col = RGB((BYTE)cmd->renderData.text.textColor.r,
                               (BYTE)cmd->renderData.text.textColor.g,
                               (BYTE)cmd->renderData.text.textColor.b);
            uint16_t fid = (cmd->renderData.text.fontId < ZDC_FONT_COUNT) ? cmd->renderData.text.fontId : ZDC_FONT_NORMAL;
            HFONT font = g_zdcFonts[fid] ? g_zdcFonts[fid] : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, col);
            HFONT oldFont = (HFONT)SelectObject(hdc, font);
            DrawTextA(hdc,
                      cmd->renderData.text.stringContents.chars,
                      (int)cmd->renderData.text.stringContents.length,
                      &rc,
                      DT_LEFT | DT_TOP | DT_NOPREFIX | DT_SINGLELINE | DT_NOCLIP);
            SelectObject(hdc, oldFont);
            break;
        }

        case CLAY_RENDER_COMMAND_TYPE_SCISSOR_START: {
            HRGN rgn = CreateRectRgn(rc.left, rc.top, rc.right, rc.bottom);
            SelectClipRgn(hdc, rgn);
            DeleteObject(rgn);
            break;
        }

        case CLAY_RENDER_COMMAND_TYPE_SCISSOR_END: {
            SelectClipRgn(hdc, NULL);
            break;
        }

        default:
            break;
        }
    }
}

/* Window procedure for Classic Dialog Window */
static LRESULT CALLBACK CheckerWndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
    case WM_CREATE: {
        ApplyDwmTitleBarTheme(hwnd, g_isDarkMode);

        RECT rcQuit = ZDC_GetClayRect(CLAY_ID("ZDC_BtnQuit"), 490, 560, 70, 26);
        RECT rcRun  = ZDC_GetClayRect(CLAY_ID("ZDC_BtnRun"),  570, 560, 70, 26);

        g_hBtnQuit = CreateWindowExA(0, "BUTTON", "Quit",
                                     WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                                     rcQuit.left, rcQuit.top, rcQuit.right - rcQuit.left, rcQuit.bottom - rcQuit.top,
                                     hwnd, (HMENU)IDC_BTN_QUIT, GetModuleHandle(NULL), NULL);

        g_hBtnRun = CreateWindowExA(0, "BUTTON", "Run",
                                    WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                                    rcRun.left, rcRun.top, rcRun.right - rcRun.left, rcRun.bottom - rcRun.top,
                                    hwnd, (HMENU)IDC_BTN_RUN, GetModuleHandle(NULL), NULL);
        return 0;
    }

    case WM_CTLCOLORBTN: {
        HDC hdcBtn = (HDC)wParam;
        COLORREF colBg = g_isDarkMode ? RGB(32, 32, 36) : GetSysColor(COLOR_BTNFACE);
        SetBkColor(hdcBtn, colBg);
        if (g_hBrDlgBg) DeleteObject(g_hBrDlgBg);
        g_hBrDlgBg = CreateSolidBrush(colBg);
        return (LRESULT)g_hBrDlgBg;
    }

    case WM_SETTINGCHANGE: {
        BOOL newTheme = DetectSystemDarkMode();
        if (newTheme != g_isDarkMode) {
            g_isDarkMode = newTheme;
            ApplyDwmTitleBarTheme(hwnd, g_isDarkMode);
            InvalidateRect(hwnd, NULL, TRUE);
        }
        return 0;
    }

    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT*)lParam;
        ZDC_EnsureFonts();
        HFONT hBtnFont = g_zdcFonts[ZDC_FONT_SEMIBOLD];
        if (dis->CtlID == IDC_BTN_RUN) {
            DrawClassicButton(dis, "Run", true, g_btnRunHover, g_isDarkMode, hBtnFont);
            return TRUE;
        } else if (dis->CtlID == IDC_BTN_QUIT) {
            DrawClassicButton(dis, "Quit", false, g_btnQuitHover, g_isDarkMode, hBtnFont);
            return TRUE;
        }
        break;
    }

    case WM_COMMAND: {
        WORD id = LOWORD(wParam);
        if (id == IDC_BTN_RUN || id == IDOK) {
            g_dialogResult = 1;
            DestroyWindow(hwnd);
            return 0;
        } else if (id == IDC_BTN_QUIT || id == IDCANCEL) {
            g_dialogResult = 0;
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lParam;
        mmi->ptMinTrackSize.x = 540;
        mmi->ptMinTrackSize.y = 420;
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_SIZE:
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdcWindow = BeginPaint(hwnd, &ps);

        RECT clientRc;
        GetClientRect(hwnd, &clientRc);
        int w = clientRc.right - clientRc.left;
        int h = clientRc.bottom - clientRc.top;
        if (w <= 0 || h <= 0) {
            EndPaint(hwnd, &ps);
            return 0;
        }

        HDC hdc = CreateCompatibleDC(hdcWindow);
        HBITMAP hbm = CreateCompatibleBitmap(hdcWindow, w, h);
        HBITMAP oldBm = (HBITMAP)SelectObject(hdc, hbm);

        COLORREF colBg      = g_isDarkMode ? RGB(32, 32, 36)   : GetSysColor(COLOR_BTNFACE);
        COLORREF colBorder  = g_isDarkMode ? RGB(65, 65, 72)   : RGB(180, 180, 185);
        COLORREF colTextPri = g_isDarkMode ? RGB(235, 235, 240): RGB(20, 20, 20);

        HBRUSH hBrBg = CreateSolidBrush(colBg);
        FillRect(hdc, &clientRc, hBrBg);
        DeleteObject(hBrBg);

        Clay_RenderCommandArray cmds = ZDC_BuildClayLayout(w, h, false);
        RECT rcVP = ZDC_GetClayRect(CLAY_ID("ZDC_BodyViewport"), 16, 8, w - 32, h - 60);
        RECT rcBC = ZDC_GetClayRect(CLAY_ID("ZDC_BodyContent"), rcVP.left, rcVP.top, rcVP.right - rcVP.left, rcVP.bottom - rcVP.top);
        int viewH = rcVP.bottom - rcVP.top;
        int contentH = rcBC.bottom - rcBC.top;
        int newMax = (contentH > viewH && viewH > 0) ? (contentH - viewH) : 0;
        if (newMax != g_maxScrollY || g_scrollY > newMax || g_scrollY < 0) {
            g_maxScrollY = newMax;
            if (g_scrollY > g_maxScrollY) g_scrollY = g_maxScrollY;
            if (g_scrollY < 0) g_scrollY = 0;
            cmds = ZDC_BuildClayLayout(w, h, false);
            rcVP = ZDC_GetClayRect(CLAY_ID("ZDC_BodyViewport"), 16, 8, w - 32, h - 60);
        }
        g_rcBodyView = rcVP;
        g_rcVSBTrack = (g_maxScrollY > 0)
            ? ZDC_GetClayRect(CLAY_ID("ZDC_VSBGutter"), w - 26, rcVP.top, 10, viewH)
            : (RECT){ 0, 0, 0, 0 };

        /* Sync dynamic interactive hit rects from Clay */
        g_rcDevGithub = ZDC_GetClayRect(CLAY_ID("ZDC_DevGithubBtn"), 500, 46, 20, 20);
        g_rcDevGitlab = ZDC_GetClayRect(CLAY_ID("ZDC_DevGitlabBtn"), 526, 46, 20, 20);
        for (int i = 0; i < MODULE_COUNT; i++) {
            g_modules[i].rc_row = ZDC_GetClayRect(CLAY_IDI("ZDC_ModRow", i), 28, 160 + i * 20, 592, 20);
            g_modules[i].rc_checkbox = ZDC_GetClayRect(CLAY_IDI("ZDC_ModChk", i), 32, 160 + i * 20, 52, 18);
        }

        /* Keep owner-drawn buttons aligned if layout changes */
        RECT rcQuit = ZDC_GetClayRect(CLAY_ID("ZDC_BtnQuit"), 490, h - 40, 70, 26);
        RECT rcRun  = ZDC_GetClayRect(CLAY_ID("ZDC_BtnRun"),  570, h - 40, 70, 26);
        if (g_hBtnQuit) {
            RECT curQ;
            GetWindowRect(g_hBtnQuit, &curQ);
            MapWindowPoints(HWND_DESKTOP, hwnd, (LPPOINT)&curQ, 2);
            if (!EqualRect(&curQ, &rcQuit)) {
                MoveWindow(g_hBtnQuit, rcQuit.left, rcQuit.top, rcQuit.right - rcQuit.left, rcQuit.bottom - rcQuit.top, FALSE);
                InvalidateRect(g_hBtnQuit, NULL, FALSE);
            }
        }
        if (g_hBtnRun) {
            RECT curR;
            GetWindowRect(g_hBtnRun, &curR);
            MapWindowPoints(HWND_DESKTOP, hwnd, (LPPOINT)&curR, 2);
            if (!EqualRect(&curR, &rcRun)) {
                MoveWindow(g_hBtnRun, rcRun.left, rcRun.top, rcRun.right - rcRun.left, rcRun.bottom - rcRun.top, FALSE);
                InvalidateRect(g_hBtnRun, NULL, FALSE);
            }
        }

        /* Draw classic groupboxes clipped inside scroll viewport */
        RECT rcGroup1 = ZDC_GetClayRect(CLAY_ID("ZDC_GroupInfo"),    16, 12,  w - 32, 102);
        RECT rcGroup2 = ZDC_GetClayRect(CLAY_ID("ZDC_GroupModules"), 16, 126, w - 32, 300);
        RECT rcGroup3 = ZDC_GetClayRect(CLAY_ID("ZDC_GroupRes"),     16, 438, w - 32, 130);

        int dcClip = SaveDC(hdc);
        IntersectClipRect(hdc, g_rcBodyView.left, g_rcBodyView.top, g_rcBodyView.right, g_rcBodyView.bottom);
        DrawClassicGroupBox(hdc, &rcGroup1, " Game & Patch Information ", colBorder, colBg, colTextPri, g_zdcFonts[ZDC_FONT_SEMIBOLD]);
#ifdef ZUCOMPLELUXE_LITE
        DrawClassicGroupBox(hdc, &rcGroup2, " Sidecar Module Dependencies (modules\\) [Lite Edition] ", colBorder, colBg, colTextPri, g_zdcFonts[ZDC_FONT_SEMIBOLD]);
        DrawClassicGroupBox(hdc, &rcGroup3, " Display & Custom Resolution System (.zres) [Lite Edition] ", colBorder, colBg, colTextPri, g_zdcFonts[ZDC_FONT_SEMIBOLD]);
#else
        DrawClassicGroupBox(hdc, &rcGroup2, " Sidecar Module Dependencies (modules\\) ", colBorder, colBg, colTextPri, g_zdcFonts[ZDC_FONT_SEMIBOLD]);
        DrawClassicGroupBox(hdc, &rcGroup3, " Display & Custom Resolution System (.zres) ", colBorder, colBg, colTextPri, g_zdcFonts[ZDC_FONT_SEMIBOLD]);
#endif
        RestoreDC(hdc, dcClip);

        /* Draw Clay layout (separators, hover tints, badges, texts) */
        ZDC_RenderClayCommandsGdi(hdc, cmds);

        dcClip = SaveDC(hdc);
        IntersectClipRect(hdc, g_rcBodyView.left, g_rcBodyView.top, g_rcBodyView.right, g_rcBodyView.bottom);

        /* Draw crisp SSAA GitHub & GitLab clickable vector icons next to Developer: Rizky Bayuu */
        for (int b = 0; b < 2; ++b) {
            const RECT *brc = (b == 0) ? &g_rcDevGithub : &g_rcDevGitlab;
            bool bhover = (b == 0) ? g_devGithubHover : g_devGitlabHover;
            int bw = brc->right - brc->left;
            int bh = brc->bottom - brc->top;
            if (bw <= 0 || bh <= 0) continue;

            COLORREF pill_col = bhover
                ? (g_isDarkMode ? RGB(54, 60, 74) : RGB(214, 224, 238))
                : colBg;
            if (bhover) {
                HBRUSH hbr = CreateSolidBrush(pill_col);
                HPEN hp = CreatePen(PS_SOLID, 1, g_isDarkMode ? RGB(92, 110, 140) : RGB(150, 175, 205));
                HBRUSH obr = (HBRUSH)SelectObject(hdc, hbr);
                HPEN op = (HPEN)SelectObject(hdc, hp);
                RoundRect(hdc, brc->left, brc->top, brc->right, brc->bottom, 5, 5);
                SelectObject(hdc, obr);
                SelectObject(hdc, op);
                DeleteObject(hbr);
                DeleteObject(hp);
            }

            enum { ICON_SZ = 16 };
            uint8_t rgba[ICON_SZ * ICON_SZ * 4];
            uint32_t bgra[ICON_SZ * ICON_SZ];
            if (b == 0) {
                if (g_isDarkMode) zc_brand_render_github_rgba(rgba, ICON_SZ, 240, 244, 250);
                else              zc_brand_render_github_rgba(rgba, ICON_SZ, 36, 41, 47);
            } else {
                zc_brand_render_gitlab_rgba(rgba, ICON_SZ);
            }
            zc_brand_blend_over_bgra(bgra, rgba, ICON_SZ, ICON_SZ, (uint32_t)pill_col);

            BITMAPINFO bmi;
            memset(&bmi, 0, sizeof(bmi));
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = ICON_SZ;
            bmi.bmiHeader.biHeight = -ICON_SZ;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            int ix = brc->left + (bw - ICON_SZ) / 2;
            int iy = brc->top  + (bh - ICON_SZ) / 2;
            SetDIBitsToDevice(hdc, ix, iy, ICON_SZ, ICON_SZ, 0, 0, 0, ICON_SZ, bgra, &bmi, DIB_RGB_COLORS);
        }

        /* Draw custom vector checkboxes over Clay checkbox slots */
        for (int i = 0; i < MODULE_COUNT; i++) {
#ifdef ZUCOMPLELUXE_LITE
            bool isExcluded = g_modules[i].is_lite_excluded;
#else
            bool isExcluded = false;
#endif
            bool isUnusable = g_modules[i].is_mandatory || !g_modules[i].exists || isExcluded;
            DrawModernCheckbox(hdc, &g_modules[i].rc_checkbox,
                               g_modules[i].enabled,
                               g_modules[i].is_mandatory,
                               !g_modules[i].exists,
                               isExcluded,
                               isUnusable ? false : g_modules[i].hover,
                               g_isDarkMode,
                               colBg);
        }
        RestoreDC(hdc, dcClip);

        /* Slim 6px vertical scrollbar when window is resized smaller than content */
        if (g_maxScrollY > 0 && (g_rcVSBTrack.bottom - g_rcVSBTrack.top) > 16) {
            int tx = g_rcVSBTrack.left + 2;
            int tw = 6;
            int ty = g_rcVSBTrack.top;
            int th = g_rcVSBTrack.bottom - g_rcVSBTrack.top;
            int totalH = viewH + g_maxScrollY;
            int thumbH = (totalH > 0) ? (th * viewH) / totalH : th;
            if (thumbH < 24) thumbH = 24;
            if (thumbH > th) thumbH = th;
            int thumbY = ty + (int)((float)g_scrollY / (float)g_maxScrollY * (float)(th - thumbH));
            g_rcVSBThumb = (RECT){ tx - 2, thumbY, tx + tw + 2, thumbY + thumbH };

            COLORREF trackCol = g_isDarkMode ? RGB(26, 28, 34) : RGB(222, 224, 230);
            COLORREF thumbCol = g_dragVSB
                ? (g_isDarkMode ? RGB(130, 145, 170) : RGB(120, 128, 142))
                : (g_isDarkMode ? RGB(85, 92, 108) : RGB(165, 170, 182));
            HBRUSH hTrack = CreateSolidBrush(trackCol);
            HBRUSH hThumb = CreateSolidBrush(thumbCol);
            HPEN oldP = (HPEN)SelectObject(hdc, GetStockObject(NULL_PEN));
            HBRUSH oldB = (HBRUSH)SelectObject(hdc, hTrack);
            RoundRect(hdc, tx, ty, tx + tw + 1, ty + th + 1, 4, 4);
            SelectObject(hdc, hThumb);
            RoundRect(hdc, tx, thumbY, tx + tw + 1, thumbY + thumbH + 1, 4, 4);
            SelectObject(hdc, oldB);
            SelectObject(hdc, oldP);
            DeleteObject(hTrack);
            DeleteObject(hThumb);
        } else {
            g_rcVSBThumb = (RECT){ 0, 0, 0, 0 };
        }

        BitBlt(hdcWindow, 0, 0, w, h, hdc, 0, 0, SRCCOPY);

        SelectObject(hdc, oldBm);
        DeleteObject(hbm);
        DeleteDC(hdc);

        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEWHEEL: {
        if (g_maxScrollY > 0) {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            g_scrollY -= (delta * 40) / WHEEL_DELTA;
            if (g_scrollY < 0) g_scrollY = 0;
            if (g_scrollY > g_maxScrollY) g_scrollY = g_maxScrollY;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONDOWN: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        if (g_maxScrollY > 0 && PtInRect(&g_rcVSBThumb, pt)) {
            g_dragVSB = true;
            g_dragStartY = pt.y;
            g_dragStartScroll = g_scrollY;
            SetCapture(hwnd);
            return 0;
        } else if (g_maxScrollY > 0 && PtInRect(&g_rcVSBTrack, pt)) {
            int th = g_rcVSBTrack.bottom - g_rcVSBTrack.top;
            int thumbH = g_rcVSBThumb.bottom - g_rcVSBThumb.top;
            int span = th - thumbH;
            if (span > 0) {
                int targetThumb = pt.y - g_rcVSBTrack.top - thumbH / 2;
                if (targetThumb < 0) targetThumb = 0;
                if (targetThumb > span) targetThumb = span;
                g_scrollY = (targetThumb * g_maxScrollY) / span;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }
        break;
    }

    case WM_MOUSEMOVE: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        if (g_dragVSB && g_maxScrollY > 0) {
            int th = g_rcVSBTrack.bottom - g_rcVSBTrack.top;
            int thumbH = g_rcVSBThumb.bottom - g_rcVSBThumb.top;
            int span = th - thumbH;
            if (span > 0) {
                g_scrollY = g_dragStartScroll + ((pt.y - g_dragStartY) * g_maxScrollY) / span;
                if (g_scrollY < 0) g_scrollY = 0;
                if (g_scrollY > g_maxScrollY) g_scrollY = g_maxScrollY;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }
        RECT rcRun, rcQuit;
        GetWindowRect(g_hBtnRun, &rcRun);
        GetWindowRect(g_hBtnQuit, &rcQuit);
        MapWindowPoints(HWND_DESKTOP, hwnd, (LPPOINT)&rcRun, 2);
        MapWindowPoints(HWND_DESKTOP, hwnd, (LPPOINT)&rcQuit, 2);

        bool inVP = PtInRect(&g_rcBodyView, pt);
        bool newRunHover = PtInRect(&rcRun, pt);
        bool newQuitHover = PtInRect(&rcQuit, pt);
        bool newGhHover = inVP && PtInRect(&g_rcDevGithub, pt);
        bool newGlHover = inVP && PtInRect(&g_rcDevGitlab, pt);

        if (newRunHover != g_btnRunHover || newQuitHover != g_btnQuitHover) {
            g_btnRunHover = newRunHover;
            g_btnQuitHover = newQuitHover;
            InvalidateRect(g_hBtnRun, NULL, TRUE);
            InvalidateRect(g_hBtnQuit, NULL, TRUE);
        }

        if (newGhHover != g_devGithubHover) {
            g_devGithubHover = newGhHover;
            InvalidateRect(hwnd, &g_rcDevGithub, FALSE);
        }
        if (newGlHover != g_devGitlabHover) {
            g_devGitlabHover = newGlHover;
            InvalidateRect(hwnd, &g_rcDevGitlab, FALSE);
        }

        bool overClickable = newGhHover || newGlHover;
        for (int i = 0; i < MODULE_COUNT; i++) {
#ifdef ZUCOMPLELUXE_LITE
            bool isExcluded = g_modules[i].is_lite_excluded;
#else
            bool isExcluded = false;
#endif
            bool canToggle = !g_modules[i].is_mandatory && g_modules[i].exists && !isExcluded;
            bool isOverRow = inVP && PtInRect(&g_modules[i].rc_row, pt);
            if (canToggle) {
                if (isOverRow != g_modules[i].hover) {
                    g_modules[i].hover = isOverRow;
                    InvalidateRect(hwnd, &g_modules[i].rc_row, FALSE);
                }
                if (isOverRow) {
                    overClickable = true;
                }
            } else {
                g_modules[i].hover = false;
            }
        }

        SetCursor(overClickable ? g_hCurHand : g_hCurArrow);

        TRACKMOUSEEVENT tme = { sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tme);
        return 0;
    }

    case WM_MOUSELEAVE: {
        if (g_btnRunHover || g_btnQuitHover) {
            g_btnRunHover = false;
            g_btnQuitHover = false;
            InvalidateRect(g_hBtnRun, NULL, TRUE);
            InvalidateRect(g_hBtnQuit, NULL, TRUE);
        }
        if (g_devGithubHover) {
            g_devGithubHover = false;
            InvalidateRect(hwnd, &g_rcDevGithub, FALSE);
        }
        if (g_devGitlabHover) {
            g_devGitlabHover = false;
            InvalidateRect(hwnd, &g_rcDevGitlab, FALSE);
        }
        for (int i = 0; i < MODULE_COUNT; i++) {
            if (g_modules[i].hover) {
                g_modules[i].hover = false;
                InvalidateRect(hwnd, &g_modules[i].rc_row, FALSE);
            }
        }
        SetCursor(g_hCurArrow);
        return 0;
    }

    case WM_SETCURSOR: {
        if (LOWORD(lParam) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            bool inVP = PtInRect(&g_rcBodyView, pt);
            bool overClickable = inVP && (PtInRect(&g_rcDevGithub, pt) || PtInRect(&g_rcDevGitlab, pt));
            if (!overClickable && inVP) {
                for (int i = 0; i < MODULE_COUNT; i++) {
#ifdef ZUCOMPLELUXE_LITE
                    bool isExcluded = g_modules[i].is_lite_excluded;
#else
                    bool isExcluded = false;
#endif
                    bool canToggle = !g_modules[i].is_mandatory && g_modules[i].exists && !isExcluded;
                    if (canToggle && PtInRect(&g_modules[i].rc_row, pt)) {
                        overClickable = true;
                        break;
                    }
                }
            }
            SetCursor(overClickable ? g_hCurHand : g_hCurArrow);
            return TRUE;
        }
        break;
    }

    case WM_LBUTTONUP: {
        if (g_dragVSB) {
            g_dragVSB = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        bool inVP = PtInRect(&g_rcBodyView, pt);
        if (inVP && PtInRect(&g_rcDevGithub, pt)) {
            ShellExecuteA(hwnd, "open", "https://github.com/rizkybayuu", NULL, NULL, SW_SHOWNORMAL);
            return 0;
        }
        if (inVP && PtInRect(&g_rcDevGitlab, pt)) {
            ShellExecuteA(hwnd, "open", "https://gitlab.com/rizkybayuu", NULL, NULL, SW_SHOWNORMAL);
            return 0;
        }

        /* Check module row click / checkbox toggle */
        if (inVP) {
            for (int i = 0; i < MODULE_COUNT; i++) {
#ifdef ZUCOMPLELUXE_LITE
                bool isExcluded = g_modules[i].is_lite_excluded;
#else
                bool isExcluded = false;
#endif
                bool canToggle = !g_modules[i].is_mandatory && g_modules[i].exists && !isExcluded;
                if (canToggle && PtInRect(&g_modules[i].rc_row, pt)) {
                    g_modules[i].enabled = !g_modules[i].enabled;
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
            }
        }
        break;
    }

    case WM_CLOSE: {
        g_dialogResult = 0;
        DestroyWindow(hwnd);
        return 0;
    }

    case WM_DESTROY: {
        if (g_hBrDlgBg) {
            DeleteObject(g_hBrDlgBg);
            g_hBrDlgBg = NULL;
        }
        ZDC_DestroyFonts();
        PostQuitMessage(0);
        return 0;
    }

    default:
        return DefWindowProcA(hwnd, uMsg, wParam, lParam);
    }
    return DefWindowProcA(hwnd, uMsg, wParam, lParam);
}

/* Neutralize disabled sidecar DLL string references inside the host executable memory */
static void ApplyModuleStates(void) {
    HMODULE hExe = GetModuleHandleA(NULL);
    if (!hExe) return;

    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)hExe;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)((BYTE*)hExe + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    for (int i = 0; i < MODULE_COUNT; i++) {
        if (!g_modules[i].enabled && !g_modules[i].is_mandatory) {
            char target[64];
            snprintf(target, sizeof(target), "modules\\%s", g_modules[i].filename);
            size_t tlen = strlen(target);

            PIMAGE_SECTION_HEADER sec = IMAGE_FIRST_SECTION(nt);
            for (WORD s = 0; s < nt->FileHeader.NumberOfSections; s++, sec++) {
                DWORD secSize = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
                BYTE *secStart = (BYTE*)hExe + sec->VirtualAddress;

                if (secSize < tlen) continue;
                for (DWORD j = 0; j <= secSize - tlen; j++) {
                    if (memcmp(secStart + j, target, tlen) == 0) {
                        DWORD oldProt;
                        if (VirtualProtect(secStart + j, 4, PAGE_READWRITE, &oldProt)) {
                            secStart[j] = '\0'; /* Neutralize string so LoadLibraryA("") returns NULL safely */
                            VirtualProtect(secStart + j, 4, oldProt, &oldProt);
                        }
                    }
                }
            }
        }
    }
}

/* Query live module enabled state from memory (used by zumaextraoption.dll & siblings) */
__declspec(dllexport) int __cdecl ZDC_IsModuleEnabled(const char *dll_name) {
    if (!dll_name || !dll_name[0]) return 0;
    for (int i = 0; i < MODULE_COUNT; i++) {
        if (_stricmp(g_modules[i].filename, dll_name) == 0) {
            return (g_modules[i].exists && g_modules[i].enabled) ? 1 : 0;
        }
    }
    return 0;
}

/* Query live portable registry IAT hook status from zumareshandler.dll */
__declspec(dllexport) int __cdecl ZDC_IsPortableRegInstalled(void) {
    return zuma_portable_reg_is_installed();
}

/* Query live dual-manifest XML merger IAT hook status from sibling DLLs */
__declspec(dllexport) int __cdecl ZDC_IsResMergerInstalled(void) {
    return zuma_res_merger_is_installed();
}

/* Idempotent runtime fallback for engine bugfixes (no-op if already statically patched). */
static void ZDC_ApplyEngineHotfixes(void) {
    static const uint8_t p_addscore[]  = { 0x8B,0x47,0x28, 0x8B,0x4A,0x28, 0x3B,0xC1, 0x74,0xFC, 0x3B,0xD3, 0x74,0x18 };
    static const uint8_t r_addscore[]  = { 0x90,0x90 };
    static const uint8_t p_star_brd[]  = { 0x83,0xF8,0x53, 0x75,0x0E, 0x8B,0x76,0x74, 0x8A,0x46,0x5A, 0x84,0xC0, 0x0F,0x94,0xC0, 0x88,0x46,0x5A };
    static const uint8_t p_star_stg[]  = { 0x83,0xF8,0x73, 0x75,0x0E, 0x8B,0x46,0x6C, 0x8A,0x48,0x5A, 0x84,0xC9, 0x0F,0x94,0xC1, 0x88,0x48,0x5A };
    static const uint8_t r_jmp_short[] = { 0xEB };
    static const uint8_t p_vol_db[]    = { 0x3D,0x30,0xF8,0xFF,0xFF, 0x7D,0x05, 0xB8,0xF0,0xD8,0xFF,0xFF };
    static const uint8_t r_vol_db[]    = { 0x04,0xF7,0xFF,0xFF };
    static const struct {
        const uint8_t *pat; size_t pat_len; size_t off; const uint8_t *repl; size_t repl_len;
    } k_fixes[] = {
        { p_addscore, sizeof(p_addscore), 8, r_addscore,  sizeof(r_addscore) },
        { p_star_brd, sizeof(p_star_brd), 3, r_jmp_short, sizeof(r_jmp_short) },
        { p_star_stg, sizeof(p_star_stg), 3, r_jmp_short, sizeof(r_jmp_short) },
        { p_vol_db,   sizeof(p_vol_db),   1, r_vol_db,    sizeof(r_vol_db) }
    };

    HMODULE hExe = GetModuleHandleA(NULL);
    if (!hExe) return;
    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)hExe;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)((BYTE *)hExe + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    PIMAGE_SECTION_HEADER sec = IMAGE_FIRST_SECTION(nt);
    for (WORD s = 0; s < nt->FileHeader.NumberOfSections; s++, sec++) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        DWORD sec_sz = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        BYTE *sec_ptr = (BYTE *)hExe + sec->VirtualAddress;
        for (size_t f = 0; f < sizeof(k_fixes) / sizeof(k_fixes[0]); f++) {
            if (sec_sz < k_fixes[f].pat_len) continue;
            BYTE *hit = NULL;
            int cnt = 0;
            for (DWORD j = 0; j <= sec_sz - (DWORD)k_fixes[f].pat_len; j++) {
                if (memcmp(sec_ptr + j, k_fixes[f].pat, k_fixes[f].pat_len) == 0) {
                    hit = sec_ptr + j + k_fixes[f].off;
                    if (++cnt > 1) break;
                }
            }
            if (cnt == 1 && hit) {
                DWORD oldProt;
                if (VirtualProtect(hit, k_fixes[f].repl_len, PAGE_EXECUTE_READWRITE, &oldProt)) {
                    memcpy(hit, k_fixes[f].repl, k_fixes[f].repl_len);
                    VirtualProtect(hit, k_fixes[f].repl_len, oldProt, &oldProt);
                    FlushInstructionCache(GetCurrentProcess(), hit, k_fixes[f].repl_len);
                }
            }
        }
    }
}

typedef uint8_t (__cdecl *ZdcJpegStartDecompFn)(void *cinfo);
static ZHU_Hook s_hk_vc70_jpeg_start_decomp;

static uint8_t __cdecl hk_vc70_jpeg_start_decompress(void *cinfo)
{
    ZdcJpegStartDecompFn orig = (ZdcJpegStartDecompFn)(uintptr_t)s_hk_vc70_jpeg_start_decomp.trampoline;
    if (cinfo && !IsBadWritePtr(cinfo, 0x30u)) {
        uint32_t *u = (uint32_t *)cinfo;
        /* VC70 libjpeg 6b jpeg_decompress_struct (x86):
         *   +0x14 (u[5])  = global_state (202 == DSTATE_READY)
         *   +0x28 (u[10]) = jpeg_color_space (1 == JCS_GRAYSCALE)
         *   +0x2C (u[11]) = out_color_space  (1 == JCS_GRAYSCALE, 2 == JCS_RGB)
         * Stock VC70 ImageLib::GetJPEGImage reads 3 bytes/px unconditionally,
         * causing 3x horizontal alpha squish + heap OOB reads / 0xC0000005 crashes
         * on 1-channel grayscale JPEGs. Forcing JCS_RGB activates libjpeg's
         * built-in gray_rgb_convert (3 bytes/px). */
        if (u[5] == 202u && u[10] == 1u && u[11] == 1u) {
            u[11] = 2u; /* JCS_RGB */
        }
    }
    return orig ? orig(cinfo) : 0;
}

static void ZDC_InstallJpegGrayscaleFix(void)
{
    if (zuma_abi_is_vc80()) return;
    if (s_hk_vc70_jpeg_start_decomp.installed) return;
    void *p_fn = zhu_find_unique_pattern(
        "55 8B EC 56 8B 75 08 81 7E 14 CA 00 00 00 75 ?? 56 E8",
        "jpeg_start_decompress(VC70)", zdc_log_f);
    if (p_fn) {
        zhu_install_trampoline(&s_hk_vc70_jpeg_start_decomp, p_fn, 5,
            (void *)(uintptr_t)hk_vc70_jpeg_start_decompress,
            "jpeg_start_decompress(VC70)", zdc_log_f);
    }
}

/* Exported main entry point called by Zuma's module loader (.zldr) */
__declspec(dllexport) int __cdecl ZDC_RunChecker(void) {
    zuma_install_portable_registry_hook("ZDC", zdc_log_f);
    zuma_install_res_merger_hook("ZDC", zdc_log_f);
    ZDC_ApplyEngineHotfixes();
    ZDC_InstallJpegGrayscaleFix();

    if (getenv("ZUMA_NO_CHECKER") || strstr(GetCommandLineA(), "--no-checker") || strstr(GetCommandLineA(), "-fast")) {
        CheckModules();
        ApplyModuleStates();
        return 1;
    }

    g_dialogResult = 0;

    LoadZumaMetadata();
    DetectResolutionInfo();
    CheckModules();
    g_isDarkMode = DetectSystemDarkMode();

    HINSTANCE hInstance = GetModuleHandle(NULL);
    g_hCurArrow = LoadCursor(NULL, IDC_ARROW);
    g_hCurHand = LoadCursor(NULL, IDC_HAND);

    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(WNDCLASSEXA);
    wc.lpfnWndProc = CheckerWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = "ZuCompleluxe_DLLChecker_Classic";
    wc.hCursor = g_hCurArrow;
    wc.hbrBackground = NULL;
    RegisterClassExA(&wc);

    /* Compute adaptive window dimensions from Clay layout */
    const int clientW = 656;
    ZDC_BuildClayLayout(clientW, 1200, true);
    RECT rcRoot = ZDC_GetClayRect(CLAY_ID("ZDC_Root"), 0, 0, clientW, 616);
    int clientH = rcRoot.bottom - rcRoot.top;
    if (clientH < 520) clientH = 616;
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    if (screenH > 200 && clientH > screenH - 96) clientH = screenH - 96;

    RECT rc = { 0, 0, clientW, clientH };
    DWORD dwStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    DWORD dwExStyle = 0;
    AdjustWindowRectEx(&rc, dwStyle, FALSE, dwExStyle);
    int winW = rc.right - rc.left;
    int winH = rc.bottom - rc.top;
    int posX = (screenW - winW) / 2;
    int posY = (screenH - winH) / 2;

    HWND hwnd = CreateWindowExA(
        dwExStyle,
        wc.lpszClassName,
#ifdef ZUCOMPLELUXE_LITE
        "ZuCompleluxe " ZUCOMPLELUXE_VERSION " Lite - Module & Dependency Checker",
#else
        "ZuCompleluxe " ZUCOMPLELUXE_VERSION " - Module & Dependency Checker",
#endif
        dwStyle | WS_VISIBLE,
        posX, posY, winW, winH,
        NULL, NULL, hInstance, NULL
    );

    if (!hwnd) {
        ZDC_DestroyFonts();
        return 0;
    }

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN) {
            if (msg.wParam == VK_RETURN) {
                g_dialogResult = 1;
                DestroyWindow(hwnd);
            } else if (msg.wParam == VK_ESCAPE) {
                g_dialogResult = 0;
                DestroyWindow(hwnd);
            }
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    UnregisterClassA(wc.lpszClassName, hInstance);

    if (g_dialogResult == 0) {
        ExitProcess(0);
    }

    SaveCheckerConfigToInf();
    ApplyModuleStates();

    return g_dialogResult;
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    (void)hinstDLL;
    (void)fdwReason;
    (void)lpvReserved;
    return TRUE;
}
