#include "zc_menu.h"
#include "zc_clay_ui.h"
#include "zc_config.h"
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

typedef struct {
    char name[96];
    char shortcut[32];
    UINT id;
    HMENU hsubmenu;
    bool is_separator;
    bool is_bold;
    bool is_top_bar;
} MenuItemVisual;

#define MAX_STATIC_MENU_ITEMS 128
static MenuItemVisual s_static_menu_items[MAX_STATIC_MENU_ITEMS];
static int s_static_menu_item_count = 0;
static HBRUSH s_menu_bar_brush = NULL;

static MenuItemVisual* alloc_static_menu_visual(const char *raw_text, UINT id, HMENU hsub, bool is_sep) {
    if (s_static_menu_item_count >= MAX_STATIC_MENU_ITEMS) return NULL;
    MenuItemVisual *v = &s_static_menu_items[s_static_menu_item_count++];
    memset(v, 0, sizeof(*v));
    v->id = id;
    v->hsubmenu = hsub;
    v->is_separator = is_sep;
    v->is_bold = false;
    v->is_top_bar = false;
    if (raw_text) {
        const char *tab = strchr(raw_text, '\t');
        if (tab) {
            size_t nlen = (size_t)(tab - raw_text);
            if (nlen >= sizeof(v->name)) nlen = sizeof(v->name) - 1;
            strncpy(v->name, raw_text, nlen);
            v->name[nlen] = '\0';
            strncpy(v->shortcut, tab + 1, sizeof(v->shortcut) - 1);
        } else {
            strncpy(v->name, raw_text, sizeof(v->name) - 1);
            v->shortcut[0] = '\0';
        }
    }
    return v;
}

static void add_custom_menu_item(HMENU hmenu, UINT flags, UINT_PTR id_or_sub, const char *raw_text) {
    bool is_sep = (flags & MF_SEPARATOR) != 0;
    bool is_sub = (flags & MF_POPUP) != 0;
    MenuItemVisual *v = alloc_static_menu_visual(raw_text, is_sub ? 0 : (UINT)id_or_sub, is_sub ? (HMENU)id_or_sub : NULL, is_sep);
    UINT final_flags = (flags & ~(MF_STRING)) | MF_OWNERDRAW;
    AppendMenuA(hmenu, final_flags, id_or_sub, (LPCSTR)v);
}

static void add_top_bar_menu_item(HMENU hmenu, HMENU hsub, const char *raw_text) {
    if (zc_is_win10_dark_mode_supported()) {
        AppendMenuA(hmenu, MF_POPUP, (UINT_PTR)hsub, raw_text);
        return;
    }
    MenuItemVisual *v = alloc_static_menu_visual(raw_text, 0, hsub, false);
    if (v) v->is_top_bar = true;
    AppendMenuA(hmenu, MF_POPUP | MF_OWNERDRAW, (UINT_PTR)hsub, (LPCSTR)v);
}

static void strip_menu_mnemonics(const char *src, char *dst, size_t dst_sz) {
    if (!src || !dst || dst_sz == 0) return;
    size_t di = 0;
    for (size_t si = 0; src[si] && di + 1 < dst_sz; ++si) {
        if (src[si] == '&') {
            if (src[si + 1] == '&') {
                dst[di++] = '&';
                si++;
            }
        } else {
            dst[di++] = src[si];
        }
    }
    dst[di] = '\0';
}

static LRESULT CALLBACK MenuSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

void zc_apply_menu_dark_mode_to_hwnd(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;

    if (zc_is_win10_dark_mode_supported()) {
        bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);
        BOOL dwm_dark = is_dark ? TRUE : FALSE;

        zc_dwm_set_window_attribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dwm_dark, sizeof(dwm_dark));
        zc_dwm_set_window_attribute(hwnd, 19 /* DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1 */, &dwm_dark, sizeof(dwm_dark));

        if (zc_is_win11_or_later()) {
            COLORREF border_col = is_dark ? RGB(55, 65, 82) : RGB(180, 190, 205);
            zc_dwm_set_window_attribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &border_col, sizeof(border_col));

            DWORD corner_pref = 3; /* DWMWCP_ROUNDSMALL */
            zc_dwm_set_window_attribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner_pref, sizeof(corner_pref));
        }

        HMODULE hUxTheme = GetModuleHandleA("uxtheme.dll");
        if (!hUxTheme) hUxTheme = LoadLibraryA("uxtheme.dll");
        if (hUxTheme) {
            typedef BOOL (WINAPI *pfnAllowDarkModeForWindow)(HWND, BOOL);
            pfnAllowDarkModeForWindow pAllowDarkModeForWindow = (pfnAllowDarkModeForWindow)(void*)GetProcAddress(hUxTheme, MAKEINTRESOURCEA(133));
            if (pAllowDarkModeForWindow) {
                pAllowDarkModeForWindow(hwnd, dwm_dark);
            }
        }
    }

    WNDPROC old_proc = (WNDPROC)GetWindowLongPtrA(hwnd, GWLP_WNDPROC);
    if (old_proc && old_proc != MenuSubclassProc) {
        SetPropA(hwnd, "ZCMenuOrigProc", (HANDLE)old_proc);
        SetWindowLongPtrA(hwnd, GWLP_WNDPROC, (LONG_PTR)MenuSubclassProc);
    }
}

static LRESULT CALLBACK MenuSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC origProc = (WNDPROC)GetPropA(hwnd, "ZCMenuOrigProc");
    if (!origProc) return DefWindowProcA(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_NCPAINT: {
            HDC hdc = GetWindowDC(hwnd);
            if (hdc) {
                RECT rc;
                GetWindowRect(hwnd, &rc);
                int w = rc.right - rc.left;
                int h = rc.bottom - rc.top;

                bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);
                COLORREF border_col = is_dark ? RGB(55, 65, 82) : RGB(180, 190, 205);
                COLORREF bg_col = is_dark ? RGB(22, 26, 36) : RGB(242, 245, 250);

                RECT rc_outer = { 0, 0, w, h };
                HBRUSH br_border = CreateSolidBrush(border_col);
                FrameRect(hdc, &rc_outer, br_border);
                DeleteObject(br_border);

                HBRUSH br_inner = CreateSolidBrush(bg_col);
                for (int inset = 1; inset <= 3; ++inset) {
                    RECT rc_in = { inset, inset, w - inset, h - inset };
                    FrameRect(hdc, &rc_in, br_inner);
                }
                DeleteObject(br_inner);

                ReleaseDC(hwnd, hdc);
            }
            return 0;
        }

        case WM_PRINT: {
            LRESULT res = CallWindowProcA(origProc, hwnd, msg, wParam, lParam);
            if (lParam & PRF_NONCLIENT) {
                HDC hdc = (HDC)wParam;
                if (hdc) {
                    RECT rc;
                    GetWindowRect(hwnd, &rc);
                    int w = rc.right - rc.left;
                    int h = rc.bottom - rc.top;

                    bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);
                    COLORREF border_col = is_dark ? RGB(55, 65, 82) : RGB(180, 190, 205);
                    COLORREF bg_col = is_dark ? RGB(22, 26, 36) : RGB(242, 245, 250);

                    RECT rc_outer = { 0, 0, w, h };
                    HBRUSH br_border = CreateSolidBrush(border_col);
                    FrameRect(hdc, &rc_outer, br_border);
                    DeleteObject(br_border);

                    HBRUSH br_inner = CreateSolidBrush(bg_col);
                    for (int inset = 1; inset <= 3; ++inset) {
                        RECT rc_in = { inset, inset, w - inset, h - inset };
                        FrameRect(hdc, &rc_in, br_inner);
                    }
                    DeleteObject(br_inner);
                }
            }
            return res;
        }

        case WM_ERASEBKGND: {
            HDC hdc = (HDC)wParam;
            if (hdc) {
                RECT rc;
                GetClientRect(hwnd, &rc);
                bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);
                HBRUSH br = CreateSolidBrush(is_dark ? RGB(22, 26, 36) : RGB(242, 245, 250));
                FillRect(hdc, &rc, br);
                DeleteObject(br);
                return 1;
            }
            break;
        }

        case WM_NCDESTROY: {
            RemovePropA(hwnd, "ZCMenuOrigProc");
            SetWindowLongPtrA(hwnd, GWLP_WNDPROC, (LONG_PTR)origProc);
            break;
        }
    }
    return CallWindowProcA(origProc, hwnd, msg, wParam, lParam);
}

static HHOOK s_hMenuCbtHook = NULL;

static LRESULT CALLBACK MenuCbtHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HCBT_CREATEWND) {
        HWND hwnd = (HWND)wParam;
        LPCBT_CREATEWNDA cbt = (LPCBT_CREATEWNDA)lParam;
        bool is_menu = false;
        if (cbt && cbt->lpcs && cbt->lpcs->lpszClass) {
            if ((ULONG_PTR)cbt->lpcs->lpszClass <= 0xFFFF) {
                if (LOWORD((ULONG_PTR)cbt->lpcs->lpszClass) == 0x8000) {
                    is_menu = true;
                }
            } else if (strcmp(cbt->lpcs->lpszClass, "#32768") == 0) {
                is_menu = true;
            }
        }
        if (is_menu) {
            zc_apply_menu_dark_mode_to_hwnd(hwnd);
        }
    } else if (nCode == HCBT_ACTIVATE || nCode == HCBT_SETFOCUS) {
        HWND hwnd = (HWND)wParam;
        char cls_name[32] = {0};
        if (GetClassNameA(hwnd, cls_name, sizeof(cls_name)) > 0) {
            if (strcmp(cls_name, "#32768") == 0) {
                zc_apply_menu_dark_mode_to_hwnd(hwnd);
            }
        }
    }
    return CallNextHookEx(s_hMenuCbtHook, nCode, wParam, lParam);
}

void zc_install_menu_cbt_hook(void) {
    if (!s_hMenuCbtHook) {
        s_hMenuCbtHook = SetWindowsHookExA(WH_CBT, MenuCbtHookProc, NULL, GetCurrentThreadId());
    }
}

void zc_uninstall_menu_cbt_hook(void) {
    if (s_hMenuCbtHook) {
        UnhookWindowsHookEx(s_hMenuCbtHook);
        s_hMenuCbtHook = NULL;
    }
}

void zc_measure_custom_menu_item(LPMEASUREITEMSTRUCT mis, HWND hwnd) {
    if (!mis || mis->CtlType != ODT_MENU) return;
    MenuItemVisual *v = (MenuItemVisual*)mis->itemData;
    if (!v) return;

    if (v->is_top_bar) {
        int cy_menu = GetSystemMetrics(SM_CYMENU);
        int base_h = (cy_menu > 18) ? cy_menu : 20;
        HDC hdc = GetDC(hwnd);
        if (!hdc) {
            mis->itemWidth = 48;
            mis->itemHeight = (UINT)base_h;
            return;
        }
        HFONT font_to_use = g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        HFONT old_f = (HFONT)SelectObject(hdc, font_to_use);
        char clean_name[128];
        strip_menu_mnemonics(v->name, clean_name, sizeof(clean_name));
        SIZE sz_name = { 0, 0 };
        GetTextExtentPoint32A(hdc, clean_name, (int)strlen(clean_name), &sz_name);
        SelectObject(hdc, old_f);
        ReleaseDC(hwnd, hdc);

        mis->itemWidth = (UINT)(sz_name.cx + 8);
        mis->itemHeight = (UINT)base_h;
        return;
    }

    if (v->is_separator) {
        mis->itemWidth = 50;
        mis->itemHeight = 5;
        return;
    }

    HDC hdc = GetDC(hwnd);
    if (!hdc) {
        mis->itemWidth = 160;
        mis->itemHeight = 20;
        return;
    }

    HFONT font_to_use = (v->is_bold && g_ui_state.font_primary_bold) ? g_ui_state.font_primary_bold : g_ui_state.font_primary_regular;
    HFONT old_f = (HFONT)SelectObject(hdc, font_to_use ? font_to_use : (HFONT)GetStockObject(DEFAULT_GUI_FONT));

    char clean_name[128];
    strip_menu_mnemonics(v->name, clean_name, sizeof(clean_name));

    SIZE sz_name = { 0, 0 };
    GetTextExtentPoint32A(hdc, clean_name, (int)strlen(clean_name), &sz_name);

    SIZE sz_sc = { 0, 0 };
    if (v->shortcut[0]) {
        SelectObject(hdc, g_ui_state.font_mono_regular ? g_ui_state.font_mono_regular : font_to_use);
        GetTextExtentPoint32A(hdc, v->shortcut, (int)strlen(v->shortcut), &sz_sc);
    }

    SelectObject(hdc, old_f);
    ReleaseDC(hwnd, hdc);

    int padding_left = 22;
    int gap = v->shortcut[0] ? 20 : 8;
    int padding_right = v->hsubmenu ? 18 : 10;

    mis->itemWidth = padding_left + sz_name.cx + gap + sz_sc.cx + padding_right;
    mis->itemHeight = 20;
}

void zc_draw_custom_menu_item(LPDRAWITEMSTRUCT dis) {
    if (!dis || dis->CtlType != ODT_MENU) return;
    MenuItemVisual *v = (MenuItemVisual*)dis->itemData;
    if (!v) return;

    bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);
    COLORREF bar_bg = is_dark ? RGB(26, 30, 38) : RGB(242, 245, 250);
    COLORREF bar_border = is_dark ? RGB(45, 50, 60) : RGB(218, 222, 230);
    COLORREF text_primary = is_dark ? RGB(225, 230, 240) : RGB(24, 28, 36);
    COLORREF text_secondary = is_dark ? RGB(140, 148, 160) : RGB(100, 110, 125);
    COLORREF text_dim = is_dark ? RGB(85, 92, 105) : RGB(165, 172, 185);

    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;

    if (v->is_top_bar) {
        bool is_hot = (dis->itemState & ODS_HOTLIGHT) != 0;
        bool is_selected = (dis->itemState & ODS_SELECTED) != 0;
        const zc_theme_colors_t *th = zc_get_theme();
        bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);
        COLORREF bg_col;
        COLORREF text_col;
        if (is_dark) {
            if (is_selected)      bg_col = RGB(55, 62, 76);
            else if (is_hot)      bg_col = RGB(45, 50, 60);
            else                  bg_col = th->bar_bg;
        } else {
            if (is_selected)      bg_col = RGB(200, 210, 225);
            else if (is_hot)      bg_col = RGB(218, 222, 230);
            else                  bg_col = th->bar_bg;
        }
        text_col = (is_hot || is_selected) ? th->text_accent_blue : th->text_primary;

        HBRUSH br = CreateSolidBrush(bg_col);
        FillRect(hdc, &rc, br);
        DeleteObject(br);

        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, text_col);
        HFONT font_to_use = g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        HFONT old_f = (HFONT)SelectObject(hdc, font_to_use);
        DWORD draw_flags = DT_CENTER | DT_SINGLELINE | DT_VCENTER;
        if (dis->itemState & ODS_NOACCEL) {
            draw_flags |= DT_HIDEPREFIX;
        }
        DrawTextA(hdc, v->name, -1, &rc, draw_flags);
        SelectObject(hdc, old_f);
        return;
    }

    bool is_selected = (dis->itemState & ODS_SELECTED) != 0;
    bool is_disabled = (dis->itemState & (ODS_GRAYED | ODS_DISABLED)) != 0;
    bool is_checked  = (dis->itemState & ODS_CHECKED) != 0;
    bool is_bold     = v->is_bold || is_checked;

    if (v->is_separator) {
        HBRUSH bg_br = CreateSolidBrush(bar_bg);
        FillRect(hdc, &rc, bg_br);
        DeleteObject(bg_br);

        HPEN pen = CreatePen(PS_SOLID, 1, bar_border);
        HPEN old_pen = (HPEN)SelectObject(hdc, pen);
        int mid_y = rc.top + (rc.bottom - rc.top) / 2;
        MoveToEx(hdc, rc.left + 20, mid_y, NULL);
        LineTo(hdc, rc.right - 6, mid_y);
        SelectObject(hdc, old_pen);
        DeleteObject(pen);
        return;
    }

    // 1. Background
    COLORREF bg_color = bar_bg;
    if (is_selected && !is_disabled) {
        bg_color = is_dark ? RGB(38, 54, 82) : RGB(220, 232, 250);
    }
    HBRUSH bg_br = CreateSolidBrush(bg_color);
    FillRect(hdc, &rc, bg_br);
    DeleteObject(bg_br);

    // 2. Selection Border
    if (is_selected && !is_disabled) {
        HPEN pen = CreatePen(PS_SOLID, 1, is_dark ? RGB(70, 110, 180) : RGB(140, 180, 235));
        HPEN old_pen = (HPEN)SelectObject(hdc, pen);
        SelectObject(hdc, GetStockObject(NULL_BRUSH));
        Rectangle(hdc, rc.left + 2, rc.top + 1, rc.right - 2, rc.bottom);
        SelectObject(hdc, old_pen);
        DeleteObject(pen);
    }

    // 3. Checkmark
    if (is_checked) {
        COLORREF chk_col = is_disabled ? text_dim : (is_dark ? RGB(90, 205, 255) : RGB(0, 102, 204));
        int chk_cx = rc.left + 11;
        int chk_cy = rc.top + (rc.bottom - rc.top) / 2;
        HPEN chk_pen = CreatePen(PS_SOLID, 2, chk_col);
        HPEN old_cp = (HPEN)SelectObject(hdc, chk_pen);
        MoveToEx(hdc, chk_cx - 4, chk_cy, NULL);
        LineTo(hdc, chk_cx - 1, chk_cy + 3);
        LineTo(hdc, chk_cx + 4, chk_cy - 4);
        SelectObject(hdc, old_cp);
        DeleteObject(chk_pen);
    }

    // 4. Submenu Indicator Arrow
    if (v->hsubmenu != NULL) {
        COLORREF arrow_col = is_dark ? (is_selected ? RGB(255, 255, 255) : RGB(138, 140, 148))
                                     : (is_selected ? RGB(0, 0, 0) : RGB(135, 140, 150));
        int mid_y = rc.top + (rc.bottom - rc.top) / 2;
        int arr_tip_x = rc.right - 8;
        int arr_base_x = arr_tip_x - 4;
        POINT pts[3] = {
            { arr_base_x, mid_y - 4 },
            { arr_tip_x,  mid_y },
            { arr_base_x, mid_y + 4 }
        };

        HBRUSH arr_br = CreateSolidBrush(arrow_col);
        HPEN arr_pen = CreatePen(PS_SOLID, 1, arrow_col);
        HBRUSH old_br = (HBRUSH)SelectObject(hdc, arr_br);
        HPEN old_p = (HPEN)SelectObject(hdc, arr_pen);
        Polygon(hdc, pts, 3);
        SelectObject(hdc, old_br);
        SelectObject(hdc, old_p);
        DeleteObject(arr_br);
        DeleteObject(arr_pen);
    }

    SetBkMode(hdc, TRANSPARENT);

    // 5. Item Label
    HFONT font_name = (is_bold && g_ui_state.font_primary_bold) ? g_ui_state.font_primary_bold : g_ui_state.font_primary_regular;
    HFONT old_f = (HFONT)SelectObject(hdc, font_name ? font_name : (HFONT)GetStockObject(DEFAULT_GUI_FONT));

    COLORREF col_name;
    if (is_disabled) {
        col_name = text_dim;
    } else if (is_selected) {
        col_name = is_dark ? RGB(255, 255, 255) : RGB(10, 20, 40);
    } else if (is_checked) {
        col_name = is_dark ? RGB(100, 215, 255) : RGB(0, 102, 204);
    } else {
        col_name = text_primary;
    }
    SetTextColor(hdc, col_name);

    RECT rc_name = rc;
    rc_name.left += 22;
    rc_name.right -= (v->shortcut[0] ? 75 : (v->hsubmenu ? 18 : 10));
    DrawTextA(hdc, v->name, -1, &rc_name, DT_SINGLELINE | DT_VCENTER | DT_LEFT);

    // 6. Item Shortcut
    if (v->shortcut[0]) {
        SelectObject(hdc, g_ui_state.font_mono_regular ? g_ui_state.font_mono_regular : font_name);
        COLORREF col_sc = is_disabled ? text_dim : (is_selected ? (is_dark ? RGB(180, 205, 240) : RGB(40, 80, 140)) : text_secondary);
        SetTextColor(hdc, col_sc);

        RECT rc_sc = rc;
        rc_sc.right -= (v->hsubmenu ? 18 : 10);
        DrawTextA(hdc, v->shortcut, -1, &rc_sc, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
    }

    SelectObject(hdc, old_f);

    if (v->hsubmenu != NULL) {
        ExcludeClipRect(hdc, rc.left, rc.top, rc.right, rc.bottom);
    }
}

LRESULT zc_handle_custom_menuchar(WPARAM wParam, LPARAM lParam) {
    char ch = (char)LOWORD(wParam);
    HMENU hmenu = (HMENU)lParam;
    if (!hmenu) return 0;
    int count = GetMenuItemCount(hmenu);
    for (int i = 0; i < count; ++i) {
        MENUITEMINFOA mii;
        memset(&mii, 0, sizeof(mii));
        mii.cbSize = sizeof(mii);
        mii.fMask = MIIM_DATA | MIIM_FTYPE;
        if (GetMenuItemInfoA(hmenu, i, TRUE, &mii) && (mii.fType & MFT_OWNERDRAW)) {
            MenuItemVisual *v = (MenuItemVisual*)mii.dwItemData;
            if (v && !v->is_separator) {
                const char *p = v->name;
                while (*p) {
                    if (*p == '&' && *(p + 1) != '&') {
                        char m = *(p + 1);
                        if (tolower((unsigned char)m) == tolower((unsigned char)ch)) {
                            return MAKELRESULT(i, MNC_EXECUTE);
                        }
                    }
                    p++;
                }
            }
        }
    }
    return 0;
}

void zc_draw_menu_nc_bottom_line(HWND hWnd, COLORREF bg_color) {
    MENUBARINFO mbi;
    memset(&mbi, 0, sizeof(mbi));
    mbi.cbSize = sizeof(mbi);
    if (!GetMenuBarInfo(hWnd, OBJID_MENU, 0, &mbi)) return;

    RECT rcClient = { 0 };
    GetClientRect(hWnd, &rcClient);
    MapWindowPoints(hWnd, NULL, (POINT*)&rcClient, 2);

    RECT rcWindow = { 0 };
    GetWindowRect(hWnd, &rcWindow);

    OffsetRect(&rcClient, -rcWindow.left, -rcWindow.top);

    RECT rcLine = rcClient;
    rcLine.bottom = rcLine.top;
    rcLine.top--;

    HDC hdc = GetWindowDC(hWnd);
    if (hdc) {
        HBRUSH br = CreateSolidBrush(bg_color);
        FillRect(hdc, &rcLine, br);
        DeleteObject(br);
        ReleaseDC(hWnd, hdc);
    }
}

void zc_apply_menu_bar_theme(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    HMENU hmenu = GetMenu(hwnd);
    if (!hmenu) return;

    const zc_theme_colors_t *th = zc_get_theme();
    HBRUSH new_br = CreateSolidBrush(th->bar_bg);
    if (new_br) {
        MENUINFO mi;
        memset(&mi, 0, sizeof(mi));
        mi.cbSize = sizeof(mi);
        mi.fMask = MIM_BACKGROUND;
        mi.hbrBack = new_br;
        SetMenuInfo(hmenu, &mi);
        if (s_menu_bar_brush) {
            DeleteObject(s_menu_bar_brush);
        }
        s_menu_bar_brush = new_br;
    }

    DrawMenuBar(hwnd);
    RedrawWindow(hwnd, NULL, NULL, RDW_FRAME | RDW_INVALIDATE);
}

void zc_draw_menu_bar_nc_fill(HWND hWnd, COLORREF bg_color) {
    if (!hWnd || !IsWindow(hWnd)) return;
    MENUBARINFO mbi;
    memset(&mbi, 0, sizeof(mbi));
    mbi.cbSize = sizeof(mbi);
    if (!GetMenuBarInfo(hWnd, OBJID_MENU, 0, &mbi)) return;
    if (IsRectEmpty(&mbi.rcBar)) return;

    RECT rcWindow = { 0 };
    GetWindowRect(hWnd, &rcWindow);

    RECT rcClient = { 0 };
    GetClientRect(hWnd, &rcClient);
    MapWindowPoints(hWnd, NULL, (POINT*)&rcClient, 2);

    RECT rcBar = mbi.rcBar;
    OffsetRect(&rcBar, -rcWindow.left, -rcWindow.top);
    OffsetRect(&rcClient, -rcWindow.left, -rcWindow.top);

    HMENU hmenu = GetMenu(hWnd);
    int count = hmenu ? GetMenuItemCount(hmenu) : 0;

    HDC hdc = GetWindowDC(hWnd);
    if (!hdc) return;

    HBRUSH br = CreateSolidBrush(bg_color);
    if (br) {
        if (count > 0) {
            MENUBARINFO mbi_first;
            memset(&mbi_first, 0, sizeof(mbi_first));
            mbi_first.cbSize = sizeof(mbi_first);
            if (GetMenuBarInfo(hWnd, OBJID_MENU, 1, &mbi_first)) {
                RECT rcFirst = mbi_first.rcBar;
                OffsetRect(&rcFirst, -rcWindow.left, -rcWindow.top);
                if (rcFirst.left > rcBar.left) {
                    RECT rcLeft = { rcBar.left, rcBar.top, rcFirst.left, rcBar.bottom };
                    FillRect(hdc, &rcLeft, br);
                }
            }

            MENUBARINFO mbi_last;
            memset(&mbi_last, 0, sizeof(mbi_last));
            mbi_last.cbSize = sizeof(mbi_last);
            if (GetMenuBarInfo(hWnd, OBJID_MENU, count, &mbi_last)) {
                RECT rcLast = mbi_last.rcBar;
                OffsetRect(&rcLast, -rcWindow.left, -rcWindow.top);
                if (rcLast.right < rcBar.right) {
                    RECT rcRight = { rcLast.right, rcBar.top, rcBar.right, rcBar.bottom };
                    FillRect(hdc, &rcRight, br);
                }
            }
        }

        if (rcClient.top > rcBar.top) {
            RECT rcBottom = { rcClient.left, rcClient.top - 1, rcClient.right, rcClient.top };
            if (rcBar.bottom < rcClient.top) {
                rcBottom.top = rcBar.bottom;
            }
            FillRect(hdc, &rcBottom, br);
        }
        DeleteObject(br);
    }

    ReleaseDC(hWnd, hdc);
}

void zc_cleanup_menu_resources(void) {
    if (s_menu_bar_brush) {
        DeleteObject(s_menu_bar_brush);
        s_menu_bar_brush = NULL;
    }
}

void zc_create_main_menu(HWND hwnd, bool is_lite) {
    s_static_menu_item_count = 0;
    HMENU hmenu = CreateMenu();

    // 1. File Menu
    HMENU hfile = CreatePopupMenu();
    add_custom_menu_item(hfile, MF_STRING, ID_MENU_FILE_SELECT_DIR, "&Select Game Folder...\tCtrl+O");
    add_custom_menu_item(hfile, MF_STRING, ID_MENU_FILE_PATCH,      "&Patch Zuma Deluxe\tCtrl+P");
    add_custom_menu_item(hfile, MF_STRING, ID_MENU_FILE_RESTORE,    "&Restore Original\tCtrl+R");
    add_custom_menu_item(hfile, MF_STRING, ID_MENU_FILE_LAUNCH,     "&Launch Game\tCtrl+L");
    add_custom_menu_item(hfile, MF_SEPARATOR, 0, NULL);
    add_custom_menu_item(hfile, MF_STRING, ID_MENU_FILE_EXIT,       "E&xit\tAlt+F4");
    add_top_bar_menu_item(hmenu, hfile, "&File");

    // 2. View Menu (Theme)
    HMENU hview = CreatePopupMenu();
    HMENU htheme = CreatePopupMenu();
    add_custom_menu_item(htheme, MF_STRING, ID_MENU_THEME_LIGHT,  "&Light Mode");
    add_custom_menu_item(htheme, MF_STRING, ID_MENU_THEME_DARK,   "&Dark Mode");
    add_custom_menu_item(htheme, MF_STRING, ID_MENU_THEME_SYSTEM, "&Use System Default");
    add_custom_menu_item(htheme, MF_SEPARATOR, 0, NULL);
    add_custom_menu_item(htheme, MF_STRING, ID_MENU_THEME_TOGGLE, "&Toggle Theme\tCtrl+T");
    add_custom_menu_item(hview, MF_POPUP, (UINT_PTR)htheme, "&Theme");
    add_top_bar_menu_item(hmenu, hview, "&View");

    // 3. Settings Menu (Preferences & Patch Presets)
    HMENU hsettings = CreatePopupMenu();
    add_custom_menu_item(hsettings, MF_STRING, ID_MENU_SETTINGS_PREFERENCES, "&Preferences...\tCtrl+,");
    add_custom_menu_item(hsettings, MF_STRING, ID_MENU_SETTINGS_PRESETS,     "Patch &Presets...\tCtrl+Shift+P");
    add_top_bar_menu_item(hmenu, hsettings, "&Settings");

    // 4. Help Menu
    HMENU hhelp = CreatePopupMenu();
    add_custom_menu_item(hhelp, MF_STRING, ID_MENU_HELP_SHORTCUTS,     "&Keyboard Shortcuts...\tCtrl+H");
    add_custom_menu_item(hhelp, MF_SEPARATOR, 0, NULL);
#ifndef ZC_BUILD_LITE
    if (!is_lite) {
        add_custom_menu_item(hhelp, MF_STRING, ID_MENU_HELP_GITHUB_CONNECT, "&Connect to GitHub...");
        add_custom_menu_item(hhelp, MF_STRING, ID_MENU_HELP_GITLAB_CONNECT, "Connect to &GitLab...");
    }
#endif
    add_custom_menu_item(hhelp, MF_STRING, ID_MENU_HELP_CHECK_UPDATES, "&Check for Updates...");

    HMENU hauto = CreatePopupMenu();
    add_custom_menu_item(hauto, MF_STRING, ID_MENU_HELP_AUTO_DISABLED, "&Off");
    add_custom_menu_item(hauto, MF_STRING, ID_MENU_HELP_AUTO_ASK,      "&Always Ask");
    add_custom_menu_item(hauto, MF_STRING, ID_MENU_HELP_AUTO_SILENT,   "Update &Automatically");
    add_custom_menu_item(hhelp, MF_POPUP, (UINT_PTR)hauto, "Auto-&Update");

    add_custom_menu_item(hhelp, MF_SEPARATOR, 0, NULL);
    add_custom_menu_item(hhelp, MF_STRING, ID_MENU_HELP_BUY_COFFEE, "&Buy Me a Coffee...");
    add_custom_menu_item(hhelp, MF_SEPARATOR, 0, NULL);
    const char *about_label = is_lite ? "&About ZuCompleluxe Lite..." : "&About ZuCompleluxe...";
    add_custom_menu_item(hhelp, MF_STRING, ID_MENU_HELP_ABOUT, about_label);
    add_top_bar_menu_item(hmenu, hhelp, "&Help");

    SetMenu(hwnd, hmenu);
    zc_apply_menu_bar_theme(hwnd);
    zc_update_menu_checks(hwnd);
    zc_install_menu_cbt_hook();
}

#ifndef ZC_BUILD_LITE
static void update_ownerdraw_menu_label(HMENU hmenu, UINT id, const char *raw_text) {
    for (int i = 0; i < s_static_menu_item_count; ++i) {
        if (s_static_menu_items[i].id == id && !s_static_menu_items[i].is_separator) {
            snprintf(s_static_menu_items[i].name, sizeof(s_static_menu_items[i].name), "%s", raw_text);
            ModifyMenuA(hmenu, id, MF_BYCOMMAND | MF_OWNERDRAW, id, (LPCSTR)&s_static_menu_items[i]);
            break;
        }
    }
}
#endif

void zc_update_menu_checks(HWND hwnd) {
    if (!hwnd) return;
    HMENU hmenu = GetMenu(hwnd);
    if (!hmenu) return;

    CheckMenuItem(hmenu, ID_MENU_THEME_LIGHT,  (g_zc_theme_pref == ZC_THEME_PREF_LIGHT)  ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(hmenu, ID_MENU_THEME_DARK,   (g_zc_theme_pref == ZC_THEME_PREF_DARK)   ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(hmenu, ID_MENU_THEME_SYSTEM, (g_zc_theme_pref == ZC_THEME_PREF_SYSTEM) ? MF_CHECKED : MF_UNCHECKED);

    CheckMenuItem(hmenu, ID_MENU_HELP_AUTO_DISABLED, (g_zc_auto_update_mode == ZC_AUTO_UPDATE_DISABLED) ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(hmenu, ID_MENU_HELP_AUTO_ASK,      (g_zc_auto_update_mode == ZC_AUTO_UPDATE_ASK)      ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(hmenu, ID_MENU_HELP_AUTO_SILENT,   (g_zc_auto_update_mode == ZC_AUTO_UPDATE_SILENT)   ? MF_CHECKED : MF_UNCHECKED);

#ifndef ZC_BUILD_LITE
    if (!g_ui_state.is_lite) {
        char gh_user[64] = {0};
        if (zc_config_get_github_session(gh_user, sizeof(gh_user), NULL, 0) && gh_user[0]) {
            char label[96];
            snprintf(label, sizeof(label), "&GitHub Connected (@%s)...", gh_user);
            update_ownerdraw_menu_label(hmenu, ID_MENU_HELP_GITHUB_CONNECT, label);
            CheckMenuItem(hmenu, ID_MENU_HELP_GITHUB_CONNECT, MF_CHECKED);
        } else {
            update_ownerdraw_menu_label(hmenu, ID_MENU_HELP_GITHUB_CONNECT, "&Connect to GitHub...");
            CheckMenuItem(hmenu, ID_MENU_HELP_GITHUB_CONNECT, MF_UNCHECKED);
        }

        char gl_user[64] = {0};
        if (zc_config_get_gitlab_session(gl_user, sizeof(gl_user), NULL, 0) && gl_user[0]) {
            char label[96];
            snprintf(label, sizeof(label), "&GitLab Connected (@%s)...", gl_user);
            update_ownerdraw_menu_label(hmenu, ID_MENU_HELP_GITLAB_CONNECT, label);
            CheckMenuItem(hmenu, ID_MENU_HELP_GITLAB_CONNECT, MF_CHECKED);
        } else {
            update_ownerdraw_menu_label(hmenu, ID_MENU_HELP_GITLAB_CONNECT, "Connect to &GitLab...");
            CheckMenuItem(hmenu, ID_MENU_HELP_GITLAB_CONNECT, MF_UNCHECKED);
        }
    }
#endif
}
