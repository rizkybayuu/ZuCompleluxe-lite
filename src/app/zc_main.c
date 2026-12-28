#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <tlhelp32.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "zc_clay_ui.h"
#include "zc_pe_patcher.h"
#include "zc_resource.h"
#include "zc_config.h"
#include "zc_menu.h"
#include "zc_update.h"

#ifdef ZC_BUILD_LITE
static const bool g_is_lite_edition = true;
static const char *g_app_title = "ZuCompleluxe Lite";
#else
static const bool g_is_lite_edition = false;
static const char *g_app_title = "ZuCompleluxe";
#endif

static int s_target_win_w = 0;
static int s_target_win_h = 0;
static int s_min_win_w = 0;
static int s_min_win_h = 0;

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_GETMINMAXINFO: {
            if (s_min_win_w > 0 && s_min_win_h > 0) {
                LPMINMAXINFO mmi = (LPMINMAXINFO)lParam;
                mmi->ptMinTrackSize.x = s_min_win_w;
                mmi->ptMinTrackSize.y = s_min_win_h;
                return 0;
            }
            break;
        }

        case WM_CREATE:
            zc_ui_init(hwnd, g_is_lite_edition);
            zc_create_main_menu(hwnd, g_is_lite_edition);
            apply_zc_theme_preference(hwnd, g_zc_theme_pref);
            zc_update_menu_checks(hwnd);
            SetTimer(hwnd, 1, 400, NULL);
            return 0;

        case WM_COMMAND: {
            UINT id = LOWORD(wParam);
            switch (id) {
                case ID_MENU_FILE_SELECT_DIR:
                    zc_ui_browse_folder();
                    return 0;
                case ID_MENU_FILE_PATCH:
                    zc_ui_trigger_patch();
                    return 0;
                case ID_MENU_FILE_RESTORE:
                    zc_ui_trigger_restore();
                    return 0;
                case ID_MENU_FILE_LAUNCH:
                    zc_ui_trigger_launch();
                    return 0;
                case ID_MENU_FILE_EXIT:
                    PostMessageA(hwnd, WM_CLOSE, 0, 0);
                    return 0;

                case ID_MENU_THEME_LIGHT:
                    apply_zc_theme_preference(hwnd, ZC_THEME_PREF_LIGHT);
                    save_zc_config(g_is_lite_edition);
                    zc_update_menu_checks(hwnd);
                    return 0;
                case ID_MENU_THEME_DARK:
                    apply_zc_theme_preference(hwnd, ZC_THEME_PREF_DARK);
                    save_zc_config(g_is_lite_edition);
                    zc_update_menu_checks(hwnd);
                    return 0;
                case ID_MENU_THEME_SYSTEM:
                    apply_zc_theme_preference(hwnd, ZC_THEME_PREF_SYSTEM);
                    save_zc_config(g_is_lite_edition);
                    zc_update_menu_checks(hwnd);
                    return 0;
                case ID_MENU_THEME_TOGGLE:
                    toggle_zc_theme(hwnd);
                    save_zc_config(g_is_lite_edition);
                    zc_update_menu_checks(hwnd);
                    return 0;

                case ID_MENU_SETTINGS_PREFERENCES:
                    zc_show_preferences_dialog(hwnd);
                    apply_zc_theme_preference(hwnd, g_zc_theme_pref);
                    save_zc_config(g_is_lite_edition);
                    zc_update_menu_checks(hwnd);
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;

                case ID_MENU_SETTINGS_PRESETS:
                    zc_show_presets_dialog(hwnd);
                    save_zc_config(g_is_lite_edition);
                    zc_update_menu_checks(hwnd);
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;

                case ID_MENU_HELP_SHORTCUTS:
                    zc_show_keyboard_shortcuts_dialog(hwnd);
                    return 0;
                case ID_MENU_HELP_CHECK_UPDATES:
                    zc_trigger_update_check(hwnd, true);
                    return 0;
                case ID_MENU_HELP_AUTO_DISABLED:
                    g_zc_auto_update_mode = ZC_AUTO_UPDATE_DISABLED;
                    save_zc_config(g_is_lite_edition);
                    zc_update_menu_checks(hwnd);
                    return 0;
                case ID_MENU_HELP_AUTO_ASK:
                    g_zc_auto_update_mode = ZC_AUTO_UPDATE_ASK;
                    save_zc_config(g_is_lite_edition);
                    zc_update_menu_checks(hwnd);
                    return 0;
                case ID_MENU_HELP_AUTO_SILENT:
                    g_zc_auto_update_mode = ZC_AUTO_UPDATE_SILENT;
                    save_zc_config(g_is_lite_edition);
                    zc_update_menu_checks(hwnd);
                    return 0;
                case ID_MENU_HELP_BUY_COFFEE:
                    zc_open_kofi(hwnd);
                    return 0;
                case ID_MENU_HELP_ABOUT:
                    zc_show_about_dialog(hwnd, g_is_lite_edition);
                    return 0;
            }
            break;
        }

        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED: {
            if (g_zc_theme_pref == ZC_THEME_PREF_SYSTEM) {
                bool sys_dark = is_system_dark_mode();
                bool cur_dark = (g_ui_state.theme == ZC_THEME_DARK);
                if (sys_dark != cur_dark) {
                    apply_zc_theme_preference(hwnd, ZC_THEME_PREF_SYSTEM);
                    zc_update_menu_checks(hwnd);
                }
            }
            return 0;
        }

        case WM_APP_UPDATE_CHECK_DONE: {
            zc_handle_update_check_result(hwnd, wParam, lParam);
            return 0;
        }

        case WM_APP_ELEVATE_EXEC: {
            zc_ui_handle_elevate_exec(hwnd, (zc_elevate_exec_req_t *)lParam);
            return 0;
        }

        case WM_APP_RESTORE_FOREGROUND: {
            zc_ui_restore_foreground(hwnd);
            return 0;
        }

        case WM_UAHDRAWMENU: {
            if (!zc_is_win10_dark_mode_supported()) break;
            UAHMENU *pUDMenu = (UAHMENU *)lParam;
            RECT rcWindow;
            GetWindowRect(hwnd, &rcWindow);
            MENUBARINFO mbi;
            memset(&mbi, 0, sizeof(mbi));
            mbi.cbSize = sizeof(mbi);
            GetMenuBarInfo(hwnd, OBJID_MENU, 0, &mbi);
            RECT rcBar = mbi.rcBar;
            OffsetRect(&rcBar, -rcWindow.left, -rcWindow.top);

            const zc_theme_colors_t *th = zc_get_theme();
            HBRUSH br = CreateSolidBrush(th->bar_bg);
            FillRect(pUDMenu->hdc, &rcBar, br);
            DeleteObject(br);
            return 0;
        }

        case WM_UAHDRAWMENUITEM: {
            if (!zc_is_win10_dark_mode_supported()) break;
            UAHDRAWMENUITEM *pUDMI = (UAHDRAWMENUITEM *)lParam;
            if (pUDMI) {
                char text[128] = {0};
                MENUITEMINFOA mii;
                memset(&mii, 0, sizeof(mii));
                mii.cbSize = sizeof(mii);
                mii.fMask = MIIM_STRING;
                mii.dwTypeData = text;
                mii.cch = sizeof(text);
                GetMenuItemInfoA(pUDMI->um.hmenu, pUDMI->umi.iPosition, TRUE, &mii);

                bool is_hot = (pUDMI->dis.itemState & ODS_HOTLIGHT) != 0;
                bool is_selected = (pUDMI->dis.itemState & ODS_SELECTED) != 0;
                const zc_theme_colors_t *th = zc_get_theme();
                COLORREF bg_col;
                COLORREF text_col;
                bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);
                if (is_dark) {
                    if (is_selected)      bg_col = RGB(55, 62, 76);
                    else if (is_hot)      bg_col = RGB(45, 50, 60);
                    else                  bg_col = th->bar_bg;

                    text_col = (is_hot || is_selected) ? th->text_accent_blue : th->text_primary;
                } else {
                    if (is_selected)      bg_col = RGB(200, 210, 225);
                    else if (is_hot)      bg_col = RGB(218, 222, 230);
                    else                  bg_col = th->bar_bg;

                    text_col = (is_hot || is_selected) ? th->text_accent_blue : th->text_primary;
                }

                HBRUSH br = CreateSolidBrush(bg_col);
                FillRect(pUDMI->um.hdc, &pUDMI->dis.rcItem, br);
                DeleteObject(br);

                SetBkMode(pUDMI->um.hdc, TRANSPARENT);
                SetTextColor(pUDMI->um.hdc, text_col);
                SelectObject(pUDMI->um.hdc, g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
                DWORD draw_flags = DT_CENTER | DT_SINGLELINE | DT_VCENTER;
                if (pUDMI->dis.itemState & ODS_NOACCEL) {
                    draw_flags |= DT_HIDEPREFIX;
                }
                DrawTextA(pUDMI->um.hdc, text, -1, &pUDMI->dis.rcItem, draw_flags);
                return 0;
            }
            break;
        }

        case WM_UAHMEASUREMENUITEM: {
            if (!zc_is_win10_dark_mode_supported()) break;
            UAHMEASUREMENUITEM *pMmi = (UAHMEASUREMENUITEM *)lParam;
            LRESULT lr = DefWindowProcA(hwnd, msg, wParam, lParam);
            if (pMmi) {
                pMmi->mis.itemWidth = (pMmi->mis.itemWidth * 5) / 4;
            }
            return lr;
        }

        case WM_NCPAINT:
        case WM_NCACTIVATE: {
            LRESULT lr = DefWindowProcA(hwnd, msg, wParam, lParam);
            const zc_theme_colors_t *th = zc_get_theme();
            if (zc_is_win10_dark_mode_supported()) {
                zc_draw_menu_nc_bottom_line(hwnd, th->bar_bg);
            } else {
                zc_draw_menu_bar_nc_fill(hwnd, th->bar_bg);
            }
            return lr;
        }

        case WM_MEASUREITEM: {
            LPMEASUREITEMSTRUCT mis = (LPMEASUREITEMSTRUCT)lParam;
            if (mis && mis->CtlType == ODT_MENU) {
                zc_measure_custom_menu_item(mis, hwnd);
                return TRUE;
            }
            break;
        }

        case WM_DRAWITEM: {
            LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lParam;
            if (dis && dis->CtlType == ODT_MENU) {
                zc_draw_custom_menu_item(dis);
                return TRUE;
            }
            break;
        }

        case WM_MENUCHAR: {
            LRESULT res = zc_handle_custom_menuchar(wParam, lParam);
            if (res != 0) return res;
            break;
        }

        case WM_TIMER:
            if (wParam == ZC_TIMER_RESTORE_FG) {
                KillTimer(hwnd, ZC_TIMER_RESTORE_FG);
                zc_ui_restore_foreground(hwnd);
                return 0;
            }
            zc_ui_poll_game_status();
            zc_ui_tick_feedback();
            if (g_ui_state.editing_custom_w || g_ui_state.editing_custom_h) {
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;

        case WM_SIZE: {
            if (wParam == SIZE_MINIMIZED) return 0;
            int w = LOWORD(lParam);
            int h = HIWORD(lParam);
            if (w <= 0 || h <= 0) return 0;
            zc_ui_set_dimensions(w, h);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }

        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(lParam);
            int y = GET_Y_LPARAM(lParam);
            zc_ui_set_mouse(x, y, (wParam & MK_LBUTTON) != 0);
            return 0;
        }

        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lParam);
            int y = GET_Y_LPARAM(lParam);
            zc_ui_set_mouse(x, y, true);
            zc_ui_handle_click(x, y);
            return 0;
        }

        case WM_LBUTTONUP: {
            int x = GET_X_LPARAM(lParam);
            int y = GET_Y_LPARAM(lParam);
            zc_ui_set_mouse(x, y, false);
            if (g_ui_state.is_dragging_scroll || g_ui_state.is_dragging_hscroll) {
                g_ui_state.is_dragging_scroll = false;
                g_ui_state.is_dragging_hscroll = false;
                ReleaseCapture();
            }
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            bool is_shift = (wParam & MK_SHIFT) != 0 || (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            bool is_ctrl = (wParam & MK_CONTROL) != 0 || (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            zc_ui_handle_mouse_wheel(delta, is_shift, is_ctrl);
            return 0;
        }

        case 0x020E: { /* WM_MOUSEHWHEEL */
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            zc_ui_handle_mouse_hwheel(delta);
            return 0;
        }

        case WM_CHAR: {
            zc_ui_handle_char((char)wParam);
            return 0;
        }

        case WM_KEYDOWN: {
            bool is_ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool is_shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (is_ctrl) {
                if (wParam == 'O' || wParam == 'o') {
                    zc_ui_browse_folder();
                    return 0;
                } else if (is_shift && (wParam == 'P' || wParam == 'p')) {
                    zc_show_presets_dialog(hwnd);
                    return 0;
                } else if (wParam == 'P' || wParam == 'p') {
                    zc_ui_trigger_patch();
                    return 0;
                } else if (wParam == 'R' || wParam == 'r') {
                    zc_ui_trigger_restore();
                    return 0;
                } else if (wParam == 'L' || wParam == 'l') {
                    zc_ui_trigger_launch();
                    return 0;
                } else if (wParam == VK_OEM_COMMA || wParam == ',') {
                    zc_show_preferences_dialog(hwnd);
                    apply_zc_theme_preference(hwnd, g_zc_theme_pref);
                    save_zc_config(g_is_lite_edition);
                    zc_update_menu_checks(hwnd);
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                } else if (wParam == 'T' || wParam == 't') {
                    toggle_zc_theme(hwnd);
                    save_zc_config(g_is_lite_edition);
                    zc_update_menu_checks(hwnd);
                    return 0;
                } else if (wParam == 'H' || wParam == 'h') {
                    zc_show_keyboard_shortcuts_dialog(hwnd);
                    return 0;
                }
            }
            zc_ui_handle_keydown((int)wParam);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1; // Prevent flicker via double buffering

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            zc_ui_render(hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_DESTROY:
            KillTimer(hwnd, 1);
            zc_uninstall_menu_cbt_hook();
            zc_cleanup_menu_resources();
            save_zc_config(g_is_lite_edition);
            zc_ui_cleanup();
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void parse_cli_args(
    int argc,
    char **argv,
    bool *out_non_interactive,
    char *out_dir,
    int *out_w,
    int *out_h,
    bool *out_spheres_official,
    bool *out_restore,
    char *out_screenshot,
    int *out_screenshot_w,
    int *out_screenshot_h,
    bool *out_screenshot_light,
    bool *out_open_res_menu,
    bool *out_open_spheres_menu,
    bool *out_full_game,
    bool *out_full_game_set,
    bool *out_scroll_bottom,
    int *out_scroll_y,
    char *out_log_file,
    char *out_comp_mask,
    char *out_exe_name,
    DWORD *out_parent_pid,
    uintptr_t *out_parent_hwnd,
    bool *out_kill_game,
    bool *out_kill_first,
    bool *out_auto_repatch
) {
    *out_non_interactive = false;
    *out_restore = false;
    *out_w = 640;
    *out_h = 480;
    *out_spheres_official = true;
    *out_screenshot_w = 780;
    *out_screenshot_h = 730;
    *out_screenshot_light = false;
    *out_open_res_menu = false;
    *out_open_spheres_menu = false;
    *out_full_game = false;
    *out_full_game_set = false;
    *out_scroll_bottom = false;
    *out_scroll_y = -1;
    out_dir[0] = '\0';
    out_screenshot[0] = '\0';
    out_log_file[0] = '\0';
    out_comp_mask[0] = '\0';
    out_exe_name[0] = '\0';
    *out_parent_pid = 0;
    *out_parent_hwnd = 0;
    *out_kill_game = false;
    *out_kill_first = false;
    *out_auto_repatch = false;

    for (int i = 1; i < argc; ++i) {
        if (_stricmp(argv[i], "--non-interactive") == 0 ||
            _stricmp(argv[i], "--cli") == 0 ||
            _stricmp(argv[i], "-c") == 0 ||
            _stricmp(argv[i], "-y") == 0 ||
            _stricmp(argv[i], "/yes") == 0 ||
            _stricmp(argv[i], "/y") == 0) {
            *out_non_interactive = true;
        } else if (_stricmp(argv[i], "--restore") == 0) {
            *out_restore = true;
            *out_non_interactive = true;
        } else if (_stricmp(argv[i], "--full-game") == 0) {
            *out_full_game = true;
            *out_full_game_set = true;
        } else if (_stricmp(argv[i], "--patch-only") == 0) {
            *out_full_game = false;
            *out_full_game_set = true;
        } else if (_stricmp(argv[i], "--scroll-bottom") == 0) {
            *out_scroll_bottom = true;
        } else if (_stricmp(argv[i], "--scroll") == 0 && i + 1 < argc) {
            *out_scroll_y = atoi(argv[++i]);
        } else if (_stricmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            *out_non_interactive = true;
            strncpy(out_screenshot, argv[++i], MAX_PATH - 1);
        } else if (_stricmp(argv[i], "--screenshot-width") == 0 && i + 1 < argc) {
            *out_screenshot_w = atoi(argv[++i]);
        } else if (_stricmp(argv[i], "--screenshot-height") == 0 && i + 1 < argc) {
            *out_screenshot_h = atoi(argv[++i]);
        } else if (_stricmp(argv[i], "--theme-light") == 0) {
            *out_screenshot_light = true;
        } else if (_stricmp(argv[i], "--open-res-menu") == 0) {
            *out_open_res_menu = true;
        } else if (_stricmp(argv[i], "--open-spheres-menu") == 0) {
            *out_open_spheres_menu = true;
        } else if ((_stricmp(argv[i], "-w") == 0 || _stricmp(argv[i], "--width") == 0 || _stricmp(argv[i], "--custom-w") == 0) && i + 1 < argc) {
            *out_w = atoi(argv[++i]);
            if (*out_w < 480) *out_w = 480;
        } else if ((_stricmp(argv[i], "-h") == 0 || _stricmp(argv[i], "--height") == 0 || _stricmp(argv[i], "--custom-h") == 0) && i + 1 < argc) {
            *out_h = atoi(argv[++i]);
            if (*out_h < 320) *out_h = 320;
        } else if (_stricmp(argv[i], "--res") == 0 && i + 1 < argc) {
            sscanf(argv[++i], "%dx%d", out_w, out_h);
            if (*out_w < 480) *out_w = 480;
            if (*out_h < 320) *out_h = 320;
        } else if (_strnicmp(argv[i], "--dir=", 6) == 0) {
            strncpy(out_dir, argv[i] + 6, MAX_PATH - 1);
        } else if ((_stricmp(argv[i], "-d") == 0 || _stricmp(argv[i], "--dir") == 0) && i + 1 < argc) {
            strncpy(out_dir, argv[++i], MAX_PATH - 1);
        } else if (_strnicmp(argv[i], "--log-file=", 11) == 0) {
            strncpy(out_log_file, argv[i] + 11, MAX_PATH - 1);
        } else if (_stricmp(argv[i], "--log-file") == 0 && i + 1 < argc) {
            strncpy(out_log_file, argv[++i], MAX_PATH - 1);
        } else if (_strnicmp(argv[i], "--comp-mask=", 12) == 0) {
            strncpy(out_comp_mask, argv[i] + 12, 63);
        } else if (_stricmp(argv[i], "--comp-mask") == 0 && i + 1 < argc) {
            strncpy(out_comp_mask, argv[++i], 63);
        } else if (_strnicmp(argv[i], "--exe=", 6) == 0) {
            strncpy(out_exe_name, argv[i] + 6, MAX_PATH - 1);
        } else if (_stricmp(argv[i], "--exe") == 0 && i + 1 < argc) {
            strncpy(out_exe_name, argv[++i], MAX_PATH - 1);
        } else if (_stricmp(argv[i], "--spheres=legacy") == 0) {
            *out_spheres_official = false;
        } else if (_stricmp(argv[i], "--spheres=official") == 0) {
            *out_spheres_official = true;
        } else if (_strnicmp(argv[i], "--parent-pid=", 13) == 0) {
            *out_parent_pid = (DWORD)strtoul(argv[i] + 13, NULL, 10);
        } else if (_stricmp(argv[i], "--parent-pid") == 0 && i + 1 < argc) {
            *out_parent_pid = (DWORD)strtoul(argv[++i], NULL, 10);
        } else if (_strnicmp(argv[i], "--parent-hwnd=", 14) == 0) {
            *out_parent_hwnd = (uintptr_t)strtoull(argv[i] + 14, NULL, 0);
        } else if (_stricmp(argv[i], "--parent-hwnd") == 0 && i + 1 < argc) {
            *out_parent_hwnd = (uintptr_t)strtoull(argv[++i], NULL, 0);
        } else if (_stricmp(argv[i], "--kill-game") == 0) {
            *out_kill_game = true;
            *out_non_interactive = true;
        } else if (_stricmp(argv[i], "--kill-first") == 0) {
            *out_kill_first = true;
        } else if (_stricmp(argv[i], "--auto-repatch") == 0) {
            *out_auto_repatch = true;
        } else if (out_dir[0] == '\0' && argv[i][0] != '-') {
            strncpy(out_dir, argv[i], MAX_PATH - 1);
        }
    }

    if (out_dir[0]) {
        char *p = out_dir;
        while (*p == ' ' || *p == '\t' || *p == '"' || *p == '\'') p++;
        if (p != out_dir) memmove(out_dir, p, strlen(p) + 1);
        size_t l = strlen(out_dir);
        while (l > 0 && (out_dir[l - 1] == ' ' || out_dir[l - 1] == '\t' || out_dir[l - 1] == '"' || out_dir[l - 1] == '\'' || out_dir[l - 1] == '\\' || out_dir[l - 1] == '/')) {
            out_dir[--l] = '\0';
        }
    }
}

static char s_cli_log_file[MAX_PATH] = {0};

static void printf_logger(const char *msg) {
    if (!msg) return;
    printf("%s\n", msg);
    fflush(stdout);
    if (s_cli_log_file[0]) {
        HANDLE hLog = CreateFileA(s_cli_log_file, FILE_APPEND_DATA,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                  OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hLog != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(hLog, msg, (DWORD)strlen(msg), &written, NULL);
            WriteFile(hLog, "\n", 1, &written, NULL);
            CloseHandle(hLog);
        }
    }
}

static bool cli_terminate_zuma_in_dir(const char *zuma_dir, const char *exe_name) {
    if (!zuma_dir || !zuma_dir[0]) return true;
    const char *target_exe = (exe_name && exe_name[0]) ? exe_name : "Zuma.exe";

    char norm_dir[MAX_PATH] = {0};
    size_t n = 0;
    for (size_t i = 0; zuma_dir[i] && n + 1 < sizeof(norm_dir); ++i) {
        norm_dir[n++] = (zuma_dir[i] == '/') ? '\\' : zuma_dir[i];
    }
    norm_dir[n] = '\0';
    while (n > 0 && norm_dir[n - 1] == '\\') {
        norm_dir[--n] = '\0';
    }
    if (n == 0) return true;

    typedef BOOL (WINAPI *PFN_QueryFullProcessImageNameA)(HANDLE, DWORD, LPSTR, PDWORD);
    PFN_QueryFullProcessImageNameA pfnQueryFull = NULL;
    HMODULE hK32 = GetModuleHandleA("kernel32.dll");
    if (hK32) {
        pfnQueryFull = (PFN_QueryFullProcessImageNameA)(uintptr_t)GetProcAddress(hK32, "QueryFullProcessImageNameA");
    }

    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return false;

    PROCESSENTRY32 pe;
    memset(&pe, 0, sizeof(pe));
    pe.dwSize = sizeof(pe);

    bool all_ok = true;
    bool killed_any = false;
    if (Process32First(hSnap, &pe)) {
        do {
            if (_stricmp(pe.szExeFile, target_exe) != 0 && _stricmp(pe.szExeFile, "Zuma.exe") != 0) {
                continue;
            }
            bool matched = true;
            if (pfnQueryFull) {
                HANDLE hQ = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                if (hQ) {
                    char full_path[MAX_PATH] = {0};
                    DWORD plen = MAX_PATH;
                    if (pfnQueryFull(hQ, 0, full_path, &plen) && plen > 0) {
                        matched = (_strnicmp(full_path, norm_dir, n) == 0 &&
                                   (full_path[n] == '\\' || full_path[n] == '/'));
                    }
                    CloseHandle(hQ);
                }
            }
            if (!matched) continue;

            HANDLE hProc = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
            if (!hProc) {
                all_ok = false;
                continue;
            }
            if (!TerminateProcess(hProc, 0)) {
                all_ok = false;
            } else {
                WaitForSingleObject(hProc, 3000);
                killed_any = true;
            }
            CloseHandle(hProc);
        } while (Process32Next(hSnap, &pe));
    }
    CloseHandle(hSnap);
    if (killed_any) {
        Sleep(120);
    }
    return all_ok;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow) {
    (void)hPrevInstance;
    (void)lpCmdLine;

    // Rule 9.A.4: Clean up any lingering files from previous updates relative to exe directory
    {
        char exe_dir[MAX_PATH] = {0};
        DWORD len = GetModuleFileNameA(NULL, exe_dir, MAX_PATH);
        if (len > 0 && len < MAX_PATH) {
            char *slash = strrchr(exe_dir, '\\');
            if (!slash) slash = strrchr(exe_dir, '/');
            if (slash) {
                *slash = '\0';
                static const char *const residual_files[] = {
                    "ZuCompleluxe.exe.old",
                    "ZuCompleluxe-lite.exe.old",
                    "ZuCompleluxe_new.exe",
                    "ZuCompleluxe-lite_new.exe",
                    "ZuCompleluxe_update.zip",
                    "ZuCompleluxe-lite_update.zip"
                };
                for (size_t i = 0; i < sizeof(residual_files) / sizeof(residual_files[0]); i++) {
                    char target[MAX_PATH];
                    snprintf(target, sizeof(target), "%s\\%s", exe_dir, residual_files[i]);
                    DeleteFileA(target);
                }
            }
        }
    }

    int argc = 0;
    LPWSTR *argv_w = CommandLineToArgvW(GetCommandLineW(), &argc);
    char **argv = (char **)malloc(argc * sizeof(char *));
    for (int i = 0; i < argc; ++i) {
        int len = WideCharToMultiByte(CP_UTF8, 0, argv_w[i], -1, NULL, 0, NULL, NULL);
        argv[i] = (char *)malloc(len);
        WideCharToMultiByte(CP_UTF8, 0, argv_w[i], -1, argv[i], len, NULL, NULL);
    }
    LocalFree(argv_w);

    bool non_interactive = false;
    bool restore_mode = false;
    char target_dir[MAX_PATH] = {0};
    int custom_w = 640;
    int custom_h = 480;
    bool official_spheres = true;
    char screenshot_path[MAX_PATH] = {0};
    int screenshot_w = 780;
    int screenshot_h = 730;
    bool screenshot_light = false;
    bool open_res_menu = false;
    bool open_spheres_menu = false;
    bool full_game_mode = false;
    bool full_game_set = false;
    bool scroll_bottom = false;
    int scroll_y = -1;
    char log_file[MAX_PATH] = {0};
    char comp_mask_hex[64] = {0};
    char cli_exe_name[MAX_PATH] = {0};
    DWORD parent_pid = 0;
    uintptr_t parent_hwnd_val = 0;
    bool kill_game_only = false;
    bool kill_first = false;
    bool cli_auto_repatch = false;

    parse_cli_args(argc, argv, &non_interactive, target_dir, &custom_w, &custom_h, &official_spheres, &restore_mode, screenshot_path, &screenshot_w, &screenshot_h, &screenshot_light, &open_res_menu, &open_spheres_menu, &full_game_mode, &full_game_set, &scroll_bottom, &scroll_y, log_file, comp_mask_hex, cli_exe_name, &parent_pid, &parent_hwnd_val, &kill_game_only, &kill_first, &cli_auto_repatch);

    if (screenshot_path[0]) {
        zc_ui_init(NULL, g_is_lite_edition);
        if (full_game_set) {
            g_ui_state.full_game_mode = full_game_mode;
            if (full_game_mode) {
                g_ui_state.res_preset = ZC_RES_PRESET_1200x675;
                g_ui_state.custom_w = 1200;
                g_ui_state.custom_h = 675;
                g_ui_state.official_spheres = true;
                for (int i = 0; i < ZC_COMP_COUNT; ++i) {
                    g_ui_state.comp_checked[i] = true;
                }
            } else {
                g_ui_state.res_preset = ZC_RES_PRESET_640x480;
                g_ui_state.custom_w = 640;
                g_ui_state.custom_h = 480;
            }
        }
        if (open_res_menu && !g_ui_state.full_game_mode) {
            g_ui_state.open_dropdown = ZC_DROPDOWN_RES;
        } else if (open_spheres_menu && !g_ui_state.full_game_mode) {
            g_ui_state.open_dropdown = ZC_DROPDOWN_SPHERES;
        }
        if (target_dir[0]) {
            strncpy(g_ui_state.zuma_dir, target_dir, sizeof(g_ui_state.zuma_dir) - 1);
        }
        if (!g_ui_state.full_game_mode && (custom_w != 640 || custom_h != 480)) {
            if (custom_w < 480) custom_w = 480;
            if (custom_h < 320) custom_h = 320;
            g_ui_state.custom_w = custom_w;
            g_ui_state.custom_h = custom_h;
            if (custom_w == 1200 && custom_h == 675) {
                g_ui_state.res_preset = ZC_RES_PRESET_1200x675;
            } else {
                g_ui_state.res_preset = ZC_RES_PRESET_CUSTOM;
            }
        }
        if (!official_spheres && !g_ui_state.full_game_mode) {
            g_ui_state.official_spheres = false;
        }
        if (screenshot_light) {
            zc_ui_set_theme(ZC_THEME_LIGHT);
        } else {
            zc_ui_set_theme(ZC_THEME_DARK);
        }
        if (scroll_bottom) {
            g_ui_state.comp_scroll_y = 999999;
        } else if (scroll_y >= 0) {
            g_ui_state.comp_scroll_y = scroll_y;
        }
        if (screenshot_w < 640) screenshot_w = 640;
        if (screenshot_h < 560) screenshot_h = 560;
        zc_ui_set_dimensions(screenshot_w, screenshot_h);
        zc_ui_render(NULL);
        bool ok = zc_ui_save_screenshot(screenshot_path);
        zc_ui_cleanup();
        return ok ? 0 : 1;
    }

    if (non_interactive) {
        if (parent_pid != 0) {
            AllowSetForegroundWindow(parent_pid);
        }
        if (parent_hwnd_val != 0) {
            HWND hParent = (HWND)parent_hwnd_val;
            if (IsWindow(hParent)) {
                PostMessageA(hParent, WM_APP_RESTORE_FOREGROUND, 0, 0);
            }
        }

        if (log_file[0]) {
            strncpy(s_cli_log_file, log_file, sizeof(s_cli_log_file) - 1);
            s_cli_log_file[sizeof(s_cli_log_file) - 1] = '\0';
        } else {
            HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
            if (!hOut || hOut == INVALID_HANDLE_VALUE || GetFileType(hOut) == FILE_TYPE_UNKNOWN) {
                if (AttachConsole(ATTACH_PARENT_PROCESS)) {
                    freopen("CONOUT$", "w", stdout);
                    freopen("CONOUT$", "w", stderr);
                }
            }

            printf("=======================================================\n");
            printf(" %s (CLI Mode)\n", g_app_title);
            printf("=======================================================\n\n");
            fflush(stdout);
        }

        if (!target_dir[0]) {
            GetCurrentDirectoryA(MAX_PATH, target_dir);
        }

        if (kill_game_only) {
            const char *target_exe = cli_exe_name[0] ? cli_exe_name : "Zuma.exe";
            bool ok = cli_terminate_zuma_in_dir(target_dir, target_exe);
            if (!ok) {
                char msg_buf[360];
                snprintf(msg_buf, sizeof(msg_buf), "[ERROR] Could not terminate active %s in: %s", target_exe, target_dir);
                printf_logger(msg_buf);
            }
            if (parent_pid != 0) AllowSetForegroundWindow(parent_pid);
            return ok ? 0 : 1;
        }

        if (kill_first) {
            const char *target_exe = cli_exe_name[0] ? cli_exe_name : "Zuma.exe";
            if (!cli_terminate_zuma_in_dir(target_dir, target_exe)) {
                char msg_buf[360];
                snprintf(msg_buf, sizeof(msg_buf), "[ERROR] Could not terminate active %s before proceeding.", target_exe);
                printf_logger(msg_buf);
                if (parent_pid != 0) AllowSetForegroundWindow(parent_pid);
                return 1;
            }
            printf_logger("[SUCCESS] Active Zuma.exe process terminated with Administrator privileges.");
        }

        if (restore_mode) {
            char msg_buf[360];
            snprintf(msg_buf, sizeof(msg_buf), "[RESTORE] Restoring vanilla game state in: %s", target_dir);
            printf_logger(msg_buf);
            bool ok = zc_restore_vanilla(target_dir, printf_logger);
            if (parent_pid != 0) AllowSetForegroundWindow(parent_pid);
            return ok ? 0 : 1;
        }

        zc_patch_options_t opts;
        memset(&opts, 0, sizeof(opts));
        strncpy(opts.target_zuma_dir, target_dir, sizeof(opts.target_zuma_dir) - 1);
        if (cli_exe_name[0]) {
            strncpy(opts.target_exe_name, cli_exe_name, sizeof(opts.target_exe_name) - 1);
        }
        if (full_game_mode) {
            opts.width = 1200;
            opts.height = 675;
            opts.official_spheres = true;
        } else {
            opts.width = custom_w;
            opts.height = custom_h;
            opts.official_spheres = official_spheres;
        }
        opts.is_lite = g_is_lite_edition;
        opts.full_game_mode = full_game_mode;
        if (comp_mask_hex[0]) {
            size_t mlen = strlen(comp_mask_hex);
            for (int i = 0; i < ZC_COMP_COUNT; ++i) {
                int nibble = 0;
                size_t d = (size_t)(i >> 2);
                if (d < mlen) {
                    char c = comp_mask_hex[d];
                    if (c >= '0' && c <= '9') nibble = c - '0';
                    else if (c >= 'A' && c <= 'F') nibble = 10 + (c - 'A');
                    else if (c >= 'a' && c <= 'f') nibble = 10 + (c - 'a');
                }
                bool checked = ((nibble >> (i & 3)) & 1) != 0;
                opts.comp_checked[i] = (g_is_lite_edition && g_comp_metas[i].omitted_in_lite) ? false : checked;
            }
        } else {
            for (int i = 0; i < ZC_COMP_COUNT; ++i) {
                if (g_is_lite_edition && g_comp_metas[i].omitted_in_lite) {
                    opts.comp_checked[i] = false;
                } else {
                    opts.comp_checked[i] = true;
                }
            }
        }
        opts.logger = printf_logger;

        zc_patch_result_t res;
        bool ok = zc_pe_patch_game(&opts, &res);
        if (parent_pid != 0) AllowSetForegroundWindow(parent_pid);
        if (ok) {
            if (!s_cli_log_file[0]) printf("\n[SUCCESS] %s\n", res.message);
            return 0;
        } else {
            if (!s_cli_log_file[0]) printf("\n[ERROR] Patching failed: %s\n", res.message);
            return 1;
        }
    }

    // Interactive GUI Mode
    INITCOMMONCONTROLSEX icex;
    icex.dwSize = sizeof(icex);
    icex.dwICC = ICC_WIN95_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icex);

    HICON hIconBig = (HICON)LoadImageA(hInstance, MAKEINTRESOURCEA(IDI_APP_ICON), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
    HICON hIconSm  = (HICON)LoadImageA(hInstance, MAKEINTRESOURCEA(IDI_APP_ICON), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);

    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = hIconBig ? hIconBig : LoadIconA(hInstance, MAKEINTRESOURCEA(IDI_APP_ICON));
    wc.hIconSm = hIconSm ? hIconSm : wc.hIcon;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = "ZuCompleluxeApp";

    if (!RegisterClassExA(&wc)) {
        return 1;
    }

    RECT rc_min = { 0, 0, 640, 560 };
    AdjustWindowRect(&rc_min, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, TRUE);
    s_min_win_w = rc_min.right - rc_min.left;
    s_min_win_h = rc_min.bottom - rc_min.top;

    RECT rc_win = { 0, 0, 780, 732 };
    AdjustWindowRect(&rc_win, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, TRUE);
    int win_w = rc_win.right - rc_win.left;
    int win_h = rc_win.bottom - rc_win.top;
    s_target_win_w = win_w;
    s_target_win_h = win_h;
    int screen_w = GetSystemMetrics(SM_CXSCREEN);
    int screen_h = GetSystemMetrics(SM_CYSCREEN);
    int start_x = (screen_w - win_w) / 2;
    int start_y = (screen_h - win_h) / 2;

    HWND hwnd = CreateWindowExA(
        WS_EX_APPWINDOW,
        "ZuCompleluxeApp",
        g_app_title,
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        start_x, start_y, win_w, win_h,
        NULL, NULL, hInstance, NULL
    );

    if (!hwnd) {
        return 1;
    }

    if (hIconBig) SendMessageA(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIconBig);
    if (hIconSm)  SendMessageA(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIconSm);

    if (nCmdShow == SW_HIDE || nCmdShow == 0) {
        nCmdShow = SW_SHOWNORMAL;
    }
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    SetForegroundWindow(hwnd);

    RECT rc_cli;
    GetClientRect(hwnd, &rc_cli);
    zc_ui_set_dimensions(rc_cli.right - rc_cli.left, rc_cli.bottom - rc_cli.top);
    InvalidateRect(hwnd, NULL, FALSE);

    {
        bool ver_mismatch = (g_zc_last_patched_version[0] &&
                             _stricmp(g_zc_last_patched_version, ZC_APP_VERSION_STR) != 0);
        if (g_ui_state.is_valid_dir && g_ui_state.is_patched &&
            (cli_auto_repatch || g_zc_pending_auto_repatch || ver_mismatch)) {
            char msg[256];
            if (ver_mismatch) {
                snprintf(msg, sizeof(msg),
                         "[AUTO-REPATCH] Updated %s -> %s; re-applying patch to keep game binaries synchronized.",
                         g_zc_last_patched_version, ZC_APP_VERSION_STR);
            } else {
                snprintf(msg, sizeof(msg),
                         "[AUTO-REPATCH] Post-update auto-repatch triggered (%s); re-applying patch.",
                         ZC_APP_VERSION_STR);
            }
            g_zc_pending_auto_repatch = false;
            save_zc_config(g_is_lite_edition);
            zc_ui_log(msg);
            PostMessageA(hwnd, WM_COMMAND, ID_MENU_FILE_PATCH, 0);
        } else if (g_zc_pending_auto_repatch) {
            g_zc_pending_auto_repatch = false;
            save_zc_config(g_is_lite_edition);
        }
    }

    ACCEL accels[] = {
        { FCONTROL | FVIRTKEY, 'O', ID_MENU_FILE_SELECT_DIR },
        { FCONTROL | FSHIFT | FVIRTKEY, 'P', ID_MENU_SETTINGS_PRESETS },
        { FCONTROL | FVIRTKEY, 'P', ID_MENU_FILE_PATCH },
        { FCONTROL | FVIRTKEY, 'R', ID_MENU_FILE_RESTORE },
        { FCONTROL | FVIRTKEY, 'L', ID_MENU_FILE_LAUNCH },
        { FCONTROL | FVIRTKEY, VK_OEM_COMMA, ID_MENU_SETTINGS_PREFERENCES },
        { FCONTROL | FVIRTKEY, 'T', ID_MENU_THEME_TOGGLE },
        { FCONTROL | FVIRTKEY, 'H', ID_MENU_HELP_SHORTCUTS }
    };
    HACCEL hAccel = CreateAcceleratorTableA(accels, sizeof(accels) / sizeof(accels[0]));

    if (g_zc_auto_update_mode != ZC_AUTO_UPDATE_DISABLED) {
        zc_trigger_update_check(hwnd, false);
    }

    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0)) {
        if (!hAccel || !TranslateAcceleratorA(hwnd, hAccel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }
    if (hAccel) DestroyAcceleratorTable(hAccel);

    return (int)msg.wParam;
}
