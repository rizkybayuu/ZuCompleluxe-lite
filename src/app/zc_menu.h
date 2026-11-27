#ifndef ZC_MENU_H
#define ZC_MENU_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include <windows.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Menu Command IDs */
#define ID_MENU_FILE_SELECT_DIR      1001
#define ID_MENU_FILE_PATCH           1002
#define ID_MENU_FILE_RESTORE         1003
#define ID_MENU_FILE_LAUNCH          1004
#define ID_MENU_FILE_EXIT            1005

#define ID_MENU_THEME_LIGHT          1010
#define ID_MENU_THEME_DARK           1011
#define ID_MENU_THEME_SYSTEM         1012
#define ID_MENU_THEME_TOGGLE         1013

#define ID_MENU_SETTINGS_PREFERENCES 1015
#define ID_MENU_SETTINGS_PRESETS     1016

#define ID_MENU_HELP_SHORTCUTS       1020
#define ID_MENU_HELP_CHECK_UPDATES   1021
#define ID_MENU_HELP_AUTO_DISABLED   1022
#define ID_MENU_HELP_AUTO_ASK        1023
#define ID_MENU_HELP_AUTO_SILENT     1024
#define ID_MENU_HELP_BUY_COFFEE      1025
#define ID_MENU_HELP_ABOUT           1026
#define ID_MENU_HELP_GITHUB_CONNECT  1027
#define ID_MENU_HELP_GITLAB_CONNECT  1028

/* Undocumented UAH (User32 Aero Hooks) Window Messages & Structures for Dark Menu Bar */
#ifndef WM_UAHDRAWMENU
#define WM_UAHDRAWMENU        0x0091
#endif
#ifndef WM_UAHDRAWMENUITEM
#define WM_UAHDRAWMENUITEM    0x0092
#endif
#ifndef WM_UAHMEASUREMENUITEM
#define WM_UAHMEASUREMENUITEM 0x0094
#endif

typedef union tagUAHMENUITEMMETRICS {
    struct {
        DWORD cx;
        DWORD cy;
    } rgsizeBar[2];
    struct {
        DWORD cx;
        DWORD cy;
    } rgsizePopup[4];
} UAHMENUITEMMETRICS;

typedef struct tagUAHMENUPOPUPMETRICS {
    DWORD rgcx[4];
    DWORD fUpdateMaxWidths : 2;
} UAHMENUPOPUPMETRICS;

typedef struct tagUAHMENU {
    HMENU hmenu;
    HDC hdc;
    DWORD dwFlags;
} UAHMENU;

typedef struct tagUAHMENUITEM {
    int iPosition;
    UAHMENUITEMMETRICS umim;
    UAHMENUPOPUPMETRICS umpm;
} UAHMENUITEM;

typedef struct tagUAHDRAWMENUITEM {
    DRAWITEMSTRUCT dis;
    UAHMENU um;
    UAHMENUITEM umi;
} UAHDRAWMENUITEM;

typedef struct tagUAHMEASUREMENUITEM {
    MEASUREITEMSTRUCT mis;
    UAHMENU um;
    UAHMENUITEM umi;
} UAHMEASUREMENUITEM;

void zc_create_main_menu(HWND hwnd, bool is_lite);
void zc_update_menu_checks(HWND hwnd);
void zc_apply_menu_bar_theme(HWND hwnd);
void zc_draw_menu_nc_bottom_line(HWND hWnd, COLORREF bg_color);
void zc_draw_menu_bar_nc_fill(HWND hWnd, COLORREF bg_color);
void zc_cleanup_menu_resources(void);
void zc_apply_menu_dark_mode_to_hwnd(HWND hwnd);
void zc_measure_custom_menu_item(LPMEASUREITEMSTRUCT mis, HWND hwnd);
void zc_draw_custom_menu_item(LPDRAWITEMSTRUCT dis);
LRESULT zc_handle_custom_menuchar(WPARAM wParam, LPARAM lParam);
void zc_install_menu_cbt_hook(void);
void zc_uninstall_menu_cbt_hook(void);

#ifdef __cplusplus
}
#endif

#endif /* ZC_MENU_H */
