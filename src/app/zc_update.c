#include "zc_update.h"
#include "zc_clay_ui.h"
#include "zc_config.h"
#include "zc_menu.h"
#include <wininet.h>
#include <zlib.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <ctype.h>

#define ID_UPDATE_BTN_NOW     4001
#define ID_UPDATE_BTN_GITHUB  4002
#define ID_UPDATE_BTN_LATER   4003

#define ID_ABOUT_BTN_CHECK_UPDATES 4010
#define ID_ABOUT_BTN_BUY_COFFEE    4011
#define ID_ABOUT_BTN_GITHUB        4012
#define ID_ABOUT_BTN_CLOSE         4013

#define WM_APP_GH_AUTH_EVENT       (WM_APP + 105)

static volatile LONG s_update_check_busy = 0;
static HWND s_about_btn_check_hwnd = NULL;

/* Status Modal Globals */
static HWND s_hwnd_status_modal = NULL;
static HWND s_hwnd_status_text = NULL;
static HWND s_hwnd_status_bar = NULL;
static int s_status_progress_pct = -1;
static char s_status_msg[256] = {0};

/* ========================================================================= */
/* Endian-safe helpers & ZIP Reading                                         */
/* ========================================================================= */
static inline uint16_t zc_zip_read_u16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static inline uint32_t zc_zip_read_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool zip_extract_file(const char *zip_path, const char *target_filename, const char *out_file_path) {
    FILE *fp = fopen(zip_path, "rb");
    if (!fp) return false;

    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return false; }
    long file_size = ftell(fp);
    if (file_size < 22) { fclose(fp); return false; }

    long search_len = (file_size < 65557) ? file_size : 65557;
    long search_start = file_size - search_len;
    if (fseek(fp, search_start, SEEK_SET) != 0) { fclose(fp); return false; }

    uint8_t *search_buf = (uint8_t*)malloc(search_len);
    if (!search_buf) { fclose(fp); return false; }
    if (fread(search_buf, 1, search_len, fp) != (size_t)search_len) {
        free(search_buf); fclose(fp); return false;
    }

    long eocd_pos = -1;
    for (long i = search_len - 22; i >= 0; i--) {
        if (search_buf[i] == 0x50 && search_buf[i+1] == 0x4B &&
            search_buf[i+2] == 0x05 && search_buf[i+3] == 0x06) {
            eocd_pos = search_start + i;
            break;
        }
    }
    if (eocd_pos < 0) {
        free(search_buf); fclose(fp); return false;
    }

    uint8_t eocd_hdr[22];
    if (fseek(fp, eocd_pos, SEEK_SET) != 0 || fread(eocd_hdr, 1, 22, fp) != 22) {
        free(search_buf); fclose(fp); return false;
    }
    free(search_buf);

    uint16_t num_entries = zc_zip_read_u16(eocd_hdr + 10);
    uint32_t cd_size = zc_zip_read_u32(eocd_hdr + 12);
    uint32_t cd_offset = zc_zip_read_u32(eocd_hdr + 16);

    if (cd_offset + cd_size > (uint32_t)file_size) { fclose(fp); return false; }

    uint8_t *cd_buf = (uint8_t*)malloc(cd_size);
    if (!cd_buf) { fclose(fp); return false; }
    if (fseek(fp, cd_offset, SEEK_SET) != 0 || fread(cd_buf, 1, cd_size, fp) != cd_size) {
        free(cd_buf); fclose(fp); return false;
    }

    uint32_t offset = 0;
    bool found = false;
    uint16_t method = 0;
    uint32_t crc = 0;
    uint32_t comp_size = 0;
    uint32_t uncomp_size = 0;
    uint32_t local_header_offset = 0;

    for (uint16_t e = 0; e < num_entries && offset + 46 <= cd_size; e++) {
        if (zc_zip_read_u32(cd_buf + offset) != 0x02014B50) break;
        method = zc_zip_read_u16(cd_buf + offset + 10);
        crc = zc_zip_read_u32(cd_buf + offset + 16);
        comp_size = zc_zip_read_u32(cd_buf + offset + 20);
        uncomp_size = zc_zip_read_u32(cd_buf + offset + 24);
        uint16_t fn_len = zc_zip_read_u16(cd_buf + offset + 28);
        uint16_t extra_len = zc_zip_read_u16(cd_buf + offset + 30);
        uint16_t comment_len = zc_zip_read_u16(cd_buf + offset + 32);
        local_header_offset = zc_zip_read_u32(cd_buf + offset + 42);

        if (offset + 46 + fn_len > cd_size) break;

        char entry_name[512] = {0};
        size_t cpy_len = (fn_len < sizeof(entry_name) - 1) ? fn_len : sizeof(entry_name) - 1;
        memcpy(entry_name, cd_buf + offset + 46, cpy_len);
        entry_name[cpy_len] = '\0';

        const char *base = strrchr(entry_name, '/');
        if (!base) base = strrchr(entry_name, '\\');
        base = base ? base + 1 : entry_name;

        if (_stricmp(base, target_filename) == 0) {
            found = true;
            break;
        }

        offset += 46 + fn_len + extra_len + comment_len;
    }
    free(cd_buf);

    if (!found) { fclose(fp); return false; }

    if (fseek(fp, local_header_offset, SEEK_SET) != 0) { fclose(fp); return false; }
    uint8_t loc_hdr[30];
    if (fread(loc_hdr, 1, 30, fp) != 30 || zc_zip_read_u32(loc_hdr) != 0x04034B50) {
        fclose(fp); return false;
    }
    uint16_t loc_fn_len = zc_zip_read_u16(loc_hdr + 26);
    uint16_t loc_extra_len = zc_zip_read_u16(loc_hdr + 28);
    long data_offset = local_header_offset + 30 + loc_fn_len + loc_extra_len;

    if (fseek(fp, data_offset, SEEK_SET) != 0) { fclose(fp); return false; }

    uint8_t *comp_buf = (uint8_t*)malloc(comp_size ? comp_size : 1);
    if (!comp_buf) { fclose(fp); return false; }
    if (fread(comp_buf, 1, comp_size, fp) != comp_size) {
        free(comp_buf); fclose(fp); return false;
    }
    fclose(fp);

    uint8_t *uncomp_buf = (uint8_t*)malloc(uncomp_size ? uncomp_size : 1);
    if (!uncomp_buf) { free(comp_buf); return false; }

    if (method == 0) {
        if (comp_size != uncomp_size) {
            free(comp_buf); free(uncomp_buf); return false;
        }
        memcpy(uncomp_buf, comp_buf, uncomp_size);
    } else if (method == 8) {
        z_stream strm;
        memset(&strm, 0, sizeof(strm));
        strm.next_in = comp_buf;
        strm.avail_in = comp_size;
        strm.next_out = uncomp_buf;
        strm.avail_out = uncomp_size;

        if (inflateInit2(&strm, -MAX_WBITS) != Z_OK) {
            free(comp_buf); free(uncomp_buf); return false;
        }
        int ret = inflate(&strm, Z_FINISH);
        inflateEnd(&strm);
        if (ret != Z_STREAM_END) {
            free(comp_buf); free(uncomp_buf); return false;
        }
    } else {
        free(comp_buf); free(uncomp_buf); return false;
    }
    free(comp_buf);

    if (crc32(0L, uncomp_buf, uncomp_size) != crc) {
        free(uncomp_buf);
        return false;
    }

    FILE *fout = fopen(out_file_path, "wb");
    if (!fout) { free(uncomp_buf); return false; }
    size_t written = fwrite(uncomp_buf, 1, uncomp_size, fout);
    fclose(fout);
    free(uncomp_buf);

    return (written == uncomp_size);
}

/* ========================================================================= */
/* GitHub API JSON Extraction & Semver Matching                              */
/* ========================================================================= */
static bool extract_json_value(const char *json, const char *key, char *out_val, size_t max_len, bool unescape) {
    if (!json || !key || !out_val || max_len == 0) return false;
    out_val[0] = '\0';

    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\":", key);
    const char *pos = strstr(json, pattern);
    if (!pos) return false;
    pos += strlen(pattern);
    while (*pos == ' ' || *pos == '\t' || *pos == '\r' || *pos == '\n') pos++;

    if (*pos == '\"') {
        pos++;
        size_t idx = 0;
        while (*pos && *pos != '\"' && idx + 1 < max_len) {
            if (*pos == '\\' && *(pos + 1)) {
                pos++;
                if (unescape) {
                    if (*pos == 'n') out_val[idx++] = '\n';
                    else if (*pos == 'r') out_val[idx++] = '\r';
                    else if (*pos == 't') out_val[idx++] = '\t';
                    else out_val[idx++] = *pos;
                } else {
                    out_val[idx++] = *pos;
                }
            } else {
                out_val[idx++] = *pos;
            }
            pos++;
        }
        out_val[idx] = '\0';
        return true;
    }
    return false;
}

static int extract_json_int(const char *json, const char *key, int default_val) {
    if (!json || !key) return default_val;
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\":", key);
    const char *pos = strstr(json, pattern);
    if (!pos) return default_val;
    pos += strlen(pattern);
    while (*pos == ' ' || *pos == '\t' || *pos == '\r' || *pos == '\n') pos++;
    if (*pos == '-' || isdigit((unsigned char)*pos)) {
        return atoi(pos);
    }
    return default_val;
}

static bool select_best_release_asset(const char *json, char *out_url, size_t url_sz,
                                      char *out_api_url, size_t api_url_sz,
                                      char *out_name, size_t name_sz, bool is_lite) {
    if (!json || !out_url || url_sz == 0) return false;
    out_url[0] = '\0';
    if (out_api_url && api_url_sz > 0) out_api_url[0] = '\0';
    if (out_name && name_sz > 0) out_name[0] = '\0';

    const char *assets_start = strstr(json, "\"assets\":");
    if (!assets_start) return false;

    const char *best_url = NULL;
    size_t best_url_len = 0;
    char best_api_url[256] = {0};
    char best_filename[128] = {0};
    int best_score = -1;

    const char *cur = assets_start;
    const char *prev_bound = assets_start;
    const char *key = "\"browser_download_url\":";
    size_t key_len = strlen(key);

    const char *target_prefix = is_lite ? "zucompleluxe-lite" : "zucompleluxe";

    while ((cur = strstr(cur, key)) != NULL) {
        const char *entry_search_start = prev_bound;
        cur += key_len;
        while (*cur == ' ' || *cur == '\t' || *cur == '\r' || *cur == '\n') cur++;
        if (*cur == '\"') {
            cur++;
            const char *url_start = cur;
            while (*cur && *cur != '\"') cur++;
            if (*cur == '\"') {
                size_t ulen = (size_t)(cur - url_start);
                char temp_url[512];
                if (ulen < sizeof(temp_url)) {
                    memcpy(temp_url, url_start, ulen);
                    temp_url[ulen] = '\0';

                    const char *fname = strrchr(temp_url, '/');
                    fname = fname ? fname + 1 : temp_url;

                    char lower_fname[128] = {0};
                    for (int i = 0; fname[i] && i < 127; i++) {
                        lower_fname[i] = (char)tolower((unsigned char)fname[i]);
                    }

                    int score = 0;
                    if (strstr(lower_fname, target_prefix)) score += 50;
                    if (strstr(lower_fname, "windows")) score += 30;
                    if (strstr(lower_fname, ".zip")) score += 20;

                    if (is_lite) {
                        if (!strstr(lower_fname, "lite")) score = -1;
                    } else {
                        if (strstr(lower_fname, "lite")) score = -1;
                    }

                    if (score > best_score) {
                        best_score = score;
                        best_url = url_start;
                        best_url_len = ulen;
                        strncpy(best_filename, fname, sizeof(best_filename) - 1);
                        best_filename[sizeof(best_filename) - 1] = '\0';

                        /* Extract GitHub REST asset API URL ("url": ".../releases/assets/<id>")
                           within [entry_search_start, url_start) so nested "uploader" URLs are ignored. */
                        best_api_url[0] = '\0';
                        const char *u_scan = entry_search_start;
                        while ((u_scan = strstr(u_scan, "\"url\":")) != NULL && u_scan < url_start) {
                            u_scan += 6;
                            while (*u_scan == ' ' || *u_scan == '\t' || *u_scan == '\r' || *u_scan == '\n') u_scan++;
                            if (*u_scan == '\"') {
                                u_scan++;
                                const char *v_start = u_scan;
                                while (*u_scan && *u_scan != '\"' && u_scan < url_start) u_scan++;
                                if (*u_scan == '\"') {
                                    size_t vlen = (size_t)(u_scan - v_start);
                                    if (vlen > 0 && vlen < sizeof(best_api_url)) {
                                        char cand[256];
                                        memcpy(cand, v_start, vlen);
                                        cand[vlen] = '\0';
                                        if (strstr(cand, "/releases/assets/")) {
                                            snprintf(best_api_url, sizeof(best_api_url), "%s", cand);
                                            break;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        prev_bound = cur;
    }

    if (best_url && best_url_len > 0 && best_score > 0) {
        size_t cpy = (best_url_len < url_sz - 1) ? best_url_len : url_sz - 1;
        memcpy(out_url, best_url, cpy);
        out_url[cpy] = '\0';
        if (out_api_url && api_url_sz > 0) {
            snprintf(out_api_url, api_url_sz, "%s", best_api_url);
        }
        if (out_name && name_sz > 0) {
            strncpy(out_name, best_filename, name_sz - 1);
            out_name[name_sz - 1] = '\0';
        }
        return true;
    }

    return false;
}

static bool zc_http_exchange(
    const char *method,
    const char *url,
    const char *headers,
    const char *post_body,
    DWORD extra_flags,
    DWORD *out_status,
    char *out_location,
    size_t loc_sz,
    char **out_resp,
    size_t *out_resp_len
) {
    if (out_status) *out_status = 0;
    if (out_location && loc_sz > 0) out_location[0] = '\0';
    if (out_resp) *out_resp = NULL;
    if (out_resp_len) *out_resp_len = 0;
    if (!url || !url[0]) return false;

    bool is_https = true;
    const char *p = url;
    if (_strnicmp(p, "https://", 8) == 0) {
        is_https = true;
        p += 8;
    } else if (_strnicmp(p, "http://", 7) == 0) {
        is_https = false;
        p += 7;
    } else {
        return false;
    }

    const char *slash = strchr(p, '/');
    size_t host_len = slash ? (size_t)(slash - p) : strlen(p);
    if (host_len == 0 || host_len >= 255) return false;

    char host[256] = {0};
    memcpy(host, p, host_len);
    host[host_len] = '\0';

    INTERNET_PORT port = is_https ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
    char *colon = strchr(host, ':');
    if (colon) {
        *colon = '\0';
        int custom_port = atoi(colon + 1);
        if (custom_port > 0 && custom_port <= 65535) port = (INTERNET_PORT)custom_port;
    }

    const char *path = slash ? slash : "/";

    HINTERNET hNet = InternetOpenA("ZuCompleluxe-Updater/" ZC_APP_VERSION_STR, INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!hNet) {
        hNet = InternetOpenA("ZuCompleluxe-Updater/" ZC_APP_VERSION_STR, INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0);
        if (!hNet) return false;
    }

    DWORD timeout_conn = 10000;
    DWORD timeout_recv = 15000;
    InternetSetOptionA(hNet, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout_conn, sizeof(timeout_conn));
    InternetSetOptionA(hNet, INTERNET_OPTION_SEND_TIMEOUT, &timeout_conn, sizeof(timeout_conn));
    InternetSetOptionA(hNet, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout_recv, sizeof(timeout_recv));

    HINTERNET hConn = InternetConnectA(hNet, host, port, NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0);
    if (!hConn) {
        InternetCloseHandle(hNet);
        return false;
    }

    DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_KEEP_CONNECTION | extra_flags;
    if (is_https) flags |= INTERNET_FLAG_SECURE;

    HINTERNET hReq = HttpOpenRequestA(hConn, method ? method : "GET", path, NULL, NULL, NULL, flags, 0);
    if (!hReq) {
        InternetCloseHandle(hConn);
        InternetCloseHandle(hNet);
        return false;
    }

    DWORD hdr_len = headers ? (DWORD)strlen(headers) : 0;
    DWORD body_len = post_body ? (DWORD)strlen(post_body) : 0;
    BOOL sent = HttpSendRequestA(hReq, headers, hdr_len, (LPVOID)post_body, body_len);
    if (!sent) {
        InternetCloseHandle(hReq);
        InternetCloseHandle(hConn);
        InternetCloseHandle(hNet);
        return false;
    }

    DWORD status_code = 0;
    DWORD status_sz = sizeof(status_code);
    if (HttpQueryInfoA(hReq, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status_code, &status_sz, NULL)) {
        if (out_status) *out_status = status_code;
    }

    if (out_location && loc_sz > 0) {
        DWORD q_len = (DWORD)(loc_sz - 1);
        if (HttpQueryInfoA(hReq, HTTP_QUERY_LOCATION, out_location, &q_len, NULL)) {
            out_location[q_len] = '\0';
        }
    }

    if (out_resp) {
        size_t cap = 4096;
        size_t len = 0;
        char *buf = (char*)malloc(cap);
        if (buf) {
            char chunk[2048];
            DWORD br = 0;
            while (InternetReadFile(hReq, chunk, sizeof(chunk), &br) && br > 0) {
                if (len + br + 1 > cap) {
                    size_t next_cap = cap * 2;
                    while (next_cap < len + br + 1) next_cap *= 2;
                    if (next_cap > 4 * 1024 * 1024) break;
                    char *nb = (char*)realloc(buf, next_cap);
                    if (!nb) break;
                    buf = nb;
                    cap = next_cap;
                }
                memcpy(buf + len, chunk, br);
                len += br;
            }
            buf[len] = '\0';
            *out_resp = buf;
            if (out_resp_len) *out_resp_len = len;
        }
    }

    InternetCloseHandle(hReq);
    InternetCloseHandle(hConn);
    InternetCloseHandle(hNet);
    return true;
}

static void parse_version_numbers(const char *ver_str, int *major, int *minor, int *patch, int *build) {
    *major = 0; *minor = 0; *patch = 0; *build = 0;
    if (!ver_str) return;
    while (*ver_str && (*ver_str == 'v' || *ver_str == 'V' || *ver_str == ' ' || *ver_str == '\t')) {
        ver_str++;
    }
    int nums[4] = {0, 0, 0, 0};
    int idx = 0;
    while (*ver_str && idx < 4) {
        if (*ver_str >= '0' && *ver_str <= '9') {
            nums[idx] = nums[idx] * 10 + (*ver_str - '0');
        } else if (*ver_str == '.' || *ver_str == '-') {
            idx++;
        } else {
            break;
        }
        ver_str++;
    }
    *major = nums[0];
    *minor = nums[1];
    *patch = nums[2];
    *build = nums[3];
}

static int compare_semver_tags(const char *current_tag, const char *remote_tag) {
    if (!current_tag || !remote_tag) return 0;
    int c_maj, c_min, c_pat, c_bld;
    int r_maj, r_min, r_pat, r_bld;
    parse_version_numbers(current_tag, &c_maj, &c_min, &c_pat, &c_bld);
    parse_version_numbers(remote_tag, &r_maj, &r_min, &r_pat, &r_bld);

    if (r_maj != c_maj) return (r_maj > c_maj) ? 1 : -1;
    if (r_min != c_min) return (r_min > c_min) ? 1 : -1;
    if (r_pat != c_pat) return (r_pat > c_pat) ? 1 : -1;
    if (r_bld != c_bld) return (r_bld > c_bld) ? 1 : -1;
    return 0;
}

/* ========================================================================= */
/* Status Modal Dialog Implementation (100% ZuPather Parity)                 */
/* ========================================================================= */
#define WM_APP_UPDATE_STATUS_TEXT (WM_APP + 102)

static LRESULT CALLBACK StatusModalWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    const zc_theme_colors_t *th = zc_get_theme();
    bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);

    switch (msg) {
        case WM_CREATE: {
            update_window_theme_attributes(hwnd, is_dark);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_APP_UPDATE_STATUS_TEXT:
            InvalidateRect(hwnd, NULL, TRUE);
            UpdateWindow(hwnd);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);

            HDC mem_dc = CreateCompatibleDC(hdc);
            HBITMAP mem_bm = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HBITMAP old_bm = (HBITMAP)SelectObject(mem_dc, mem_bm);

            /* Fill background matching active theme */
            COLORREF bg_col = is_dark ? RGB(22, 26, 33) : RGB(248, 250, 252);
            HBRUSH bg_brush = CreateSolidBrush(bg_col);
            FillRect(mem_dc, &rc, bg_brush);
            DeleteObject(bg_brush);

            /* 1px border */
            COLORREF border_col = is_dark ? RGB(56, 68, 85) : RGB(203, 213, 225);
            HPEN border_pen = CreatePen(PS_SOLID, 1, border_col);
            HPEN old_pen = (HPEN)SelectObject(mem_dc, border_pen);
            SelectObject(mem_dc, GetStockObject(NULL_BRUSH));
            Rectangle(mem_dc, rc.left, rc.top, rc.right, rc.bottom);
            SelectObject(mem_dc, old_pen);
            DeleteObject(border_pen);

            /* Compute Clay layout */
            ZCClayUpdateStatusLayout clay;
            zc_clay_layout_update_status(rc.right > 0 ? rc.right : 420, (s_status_progress_pct >= 0), &clay);

            /* Circular icon badge (accent blue) */
            COLORREF icon_bg = th->text_accent_blue;
            HBRUSH icon_brush = CreateSolidBrush(icon_bg);
            HPEN icon_pen = CreatePen(PS_SOLID, 1, icon_bg);
            SelectObject(mem_dc, icon_brush);
            SelectObject(mem_dc, icon_pen);
            Ellipse(mem_dc, clay.rc_badge.left, clay.rc_badge.top, clay.rc_badge.right, clay.rc_badge.bottom);
            DeleteObject(icon_brush);
            DeleteObject(icon_pen);

            /* Draw 'i' inside circle */
            SetBkMode(mem_dc, TRANSPARENT);
            SetTextColor(mem_dc, RGB(255, 255, 255));
            HFONT icon_font = g_ui_state.font_title_bold ? g_ui_state.font_title_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            HFONT old_f = (HFONT)SelectObject(mem_dc, icon_font);
            DrawTextA(mem_dc, "i", 1, &clay.rc_badge, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

            /* Title */
            SetTextColor(mem_dc, th->text_primary);
            SelectObject(mem_dc, g_ui_state.font_title_bold ? g_ui_state.font_title_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
            char win_title[128] = {0};
            GetWindowTextA(hwnd, win_title, sizeof(win_title));
            DrawTextA(mem_dc, win_title, -1, &clay.rc_title, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

            /* Status message */
            SetTextColor(mem_dc, th->text_secondary);
            SelectObject(mem_dc, g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
            DrawTextA(mem_dc, s_status_msg, -1, &clay.rc_msg, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);

            /* Progress bar if s_status_progress_pct >= 0 */
            if (s_status_progress_pct >= 0) {
                RECT rc_bar_bg = clay.rc_pbar;
                int bar_w = rc_bar_bg.right - rc_bar_bg.left;
                HBRUSH bar_bg_br = CreateSolidBrush(is_dark ? RGB(35, 42, 54) : RGB(226, 232, 240));
                FillRect(mem_dc, &rc_bar_bg, bar_bg_br);
                DeleteObject(bar_bg_br);

                HPEN pbd_pen = CreatePen(PS_SOLID, 1, is_dark ? RGB(55, 65, 80) : RGB(200, 210, 225));
                HPEN old_p = (HPEN)SelectObject(mem_dc, pbd_pen);
                SelectObject(mem_dc, GetStockObject(NULL_BRUSH));
                Rectangle(mem_dc, rc_bar_bg.left, rc_bar_bg.top, rc_bar_bg.right, rc_bar_bg.bottom);
                SelectObject(mem_dc, old_p);
                DeleteObject(pbd_pen);

                int fill_w = (int)((double)(bar_w - 4) * ((double)s_status_progress_pct / 100.0));
                if (fill_w > bar_w - 4) fill_w = bar_w - 4;
                if (fill_w > 0) {
                    RECT rc_bar_fill = { rc_bar_bg.left + 2, rc_bar_bg.top + 2, rc_bar_bg.left + 2 + fill_w, rc_bar_bg.bottom - 2 };
                    HBRUSH bar_fill_br = CreateSolidBrush(th->text_accent_blue);
                    FillRect(mem_dc, &rc_bar_fill, bar_fill_br);
                    DeleteObject(bar_fill_br);
                }

                char pct_str[32];
                snprintf(pct_str, sizeof(pct_str), "%d%%", s_status_progress_pct);
                SetTextColor(mem_dc, RGB(255, 255, 255));
                SelectObject(mem_dc, g_ui_state.font_mono_bold ? g_ui_state.font_mono_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
                DrawTextA(mem_dc, pct_str, -1, &rc_bar_bg, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
            }

            SelectObject(mem_dc, old_f);
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem_dc, 0, 0, SRCCOPY);
            SelectObject(mem_dc, old_bm);
            DeleteObject(mem_bm);
            DeleteDC(mem_dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CLOSE:
            return 0; // Prevent closing while operation is active
        case WM_DESTROY:
            s_hwnd_status_modal = NULL;
            return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void update_status_modal_show(HWND parent_hwnd, const char *title, const char *msg) {
    strncpy(s_status_msg, msg ? msg : "Processing...", sizeof(s_status_msg) - 1);
    s_status_progress_pct = -1;

    if (s_hwnd_status_modal && IsWindow(s_hwnd_status_modal)) {
        if (title) SetWindowTextA(s_hwnd_status_modal, title);
        InvalidateRect(s_hwnd_status_modal, NULL, TRUE);
        UpdateWindow(s_hwnd_status_modal);
        return;
    }

    HINSTANCE hinst = GetModuleHandle(NULL);
    static bool s_status_class_registered = false;
    if (!s_status_class_registered) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc   = StatusModalWndProc;
        wc.hInstance     = hinst;
        wc.lpszClassName = "ZCUpdateStatusModal";
        wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
        RegisterClassA(&wc);
        s_status_class_registered = true;
    }

    ZCClayUpdateStatusLayout clay;
    zc_clay_layout_update_status(420, false, &clay);
    int dlg_w = clay.dialog_width > 0 ? clay.dialog_width : 420;
    int dlg_h = clay.dialog_height > 0 ? clay.dialog_height : 76;

    RECT rc_parent = {0};
    if (parent_hwnd && IsWindow(parent_hwnd)) {
        GetWindowRect(parent_hwnd, &rc_parent);
    } else if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
        GetWindowRect(g_ui_state.hwnd, &rc_parent);
    } else {
        GetWindowRect(GetDesktopWindow(), &rc_parent);
    }

    int cx = rc_parent.left + ((rc_parent.right - rc_parent.left) - dlg_w) / 2;
    int cy = rc_parent.top + ((rc_parent.bottom - rc_parent.top) - dlg_h) / 2;
    HWND hwnd_owner = (parent_hwnd && IsWindow(parent_hwnd)) ? parent_hwnd : g_ui_state.hwnd;

    s_hwnd_status_modal = CreateWindowExA(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        "ZCUpdateStatusModal",
        title ? title : "Please Wait",
        WS_POPUP | WS_VISIBLE,
        cx, cy, dlg_w, dlg_h,
        hwnd_owner, NULL, hinst, NULL
    );

    if (s_hwnd_status_modal) {
        UpdateWindow(s_hwnd_status_modal);
    }
}

static void update_status_modal_set_text(const char *msg) {
    if (!msg) return;
    strncpy(s_status_msg, msg, sizeof(s_status_msg) - 1);
    if (s_hwnd_status_modal && IsWindow(s_hwnd_status_modal)) {
        PostMessageA(s_hwnd_status_modal, WM_APP_UPDATE_STATUS_TEXT, 0, 0);
    }
}

static void update_status_modal_set_progress(int progress) {
    s_status_progress_pct = progress;
    if (s_hwnd_status_modal && IsWindow(s_hwnd_status_modal)) {
        ZCClayUpdateStatusLayout clay;
        zc_clay_layout_update_status(420, (progress >= 0), &clay);
        int target_w = clay.dialog_width > 0 ? clay.dialog_width : 420;
        int target_h = clay.dialog_height > 0 ? clay.dialog_height : ((progress >= 0) ? 98 : 76);
        SetWindowPos(s_hwnd_status_modal, NULL, 0, 0, target_w, target_h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        PostMessageA(s_hwnd_status_modal, WM_APP_UPDATE_STATUS_TEXT, 0, 0);
    }
}

static void update_status_modal_close(HWND parent_hwnd) {
    if (s_hwnd_status_modal && IsWindow(s_hwnd_status_modal)) {
        DestroyWindow(s_hwnd_status_modal);
        s_hwnd_status_modal = NULL;
    }
    HWND p = (parent_hwnd && IsWindow(parent_hwnd)) ? parent_hwnd : g_ui_state.hwnd;
    if (p && IsWindow(p)) {
        EnableWindow(p, TRUE);
        SetForegroundWindow(p);
    }
}

/* ========================================================================= */
/* Themed Notice & Confirmation Modal Dialog (100% ZuPather Parity)          */
/* ========================================================================= */
#define ID_NOTICE_BTN_OK     4030
#define ID_NOTICE_BTN_CANCEL 4031

typedef struct {
    const char *title;
    const char *header;
    const char *body;
    const char *ok_label;
    const char *cancel_label;
    int ok_w;
    int cancel_w;
    int dlg_w;
    int dlg_h;
    int client_w;
    int client_h;
    int hdr_h;
    int body_h;
    int safeguard_id;
    bool has_checkboxes;
    bool chk_session;
    bool chk_perm;
    ZCClayModalLayout clay_layout;
    HWND hwnd_btn_ok;
    HWND hwnd_btn_cancel;
    bool has_cancel;
    bool result;
    bool is_done;
} ThemedNoticeData;

static void notice_draw_checkbox(
    HDC hdc, RECT rc, const char *label,
    bool checked, bool disabled, bool is_dark, const zc_theme_colors_t *th, HFONT hf
) {
    int box_sz = 14;
    int box_x = rc.left;
    int box_y = rc.top + ((rc.bottom - rc.top) - box_sz) / 2;

    COLORREF box_bg = is_dark ? RGB(36, 40, 48) : RGB(255, 255, 255);
    COLORREF box_bd = disabled
        ? th->card_border
        : (checked ? th->text_accent_blue : (is_dark ? RGB(70, 78, 92) : RGB(175, 182, 194)));
    COLORREF chk_col = disabled
        ? (is_dark ? RGB(55, 95, 130) : RGB(140, 170, 205))
        : (is_dark ? RGB(97, 175, 239) : RGB(24, 90, 175));
    COLORREF txt_col = disabled ? th->text_dim : th->text_secondary;

    HBRUSH br = CreateSolidBrush(box_bg);
    HPEN pen = CreatePen(PS_SOLID, 1, box_bd);
    HBRUSH ob = (HBRUSH)SelectObject(hdc, br);
    HPEN op = (HPEN)SelectObject(hdc, pen);
    RoundRect(hdc, box_x, box_y, box_x + box_sz, box_y + box_sz, 3, 3);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pen);

    if (checked) {
        HPEN cp = CreatePen(PS_SOLID, 2, chk_col);
        op = (HPEN)SelectObject(hdc, cp);
        MoveToEx(hdc, box_x + 3, box_y + 7, NULL);
        LineTo(hdc, box_x + 6, box_y + 10);
        LineTo(hdc, box_x + 11, box_y + 3);
        SelectObject(hdc, op);
        DeleteObject(cp);
    }

    RECT rc_txt = { box_x + box_sz + 8, rc.top, rc.right, rc.bottom };
    SelectObject(hdc, hf);
    SetTextColor(hdc, txt_col);
    DrawTextA(hdc, label, -1, &rc_txt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

static LRESULT CALLBACK ThemedNoticeModalProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    const zc_theme_colors_t *th = zc_get_theme();
    ThemedNoticeData *data = (ThemedNoticeData*)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);

    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTA *cs = (CREATESTRUCTA*)lParam;
            data = (ThemedNoticeData*)cs->lpCreateParams;
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)data);
            if (!data) return 0;

            HINSTANCE hinst = cs->hInstance;
            const char *ok_txt = (data->ok_label && data->ok_label[0]) ? data->ok_label : "OK";
            const char *cancel_txt = (data->cancel_label && data->cancel_label[0]) ? data->cancel_label : "Cancel";
            int ok_w = (data->ok_w > 0) ? data->ok_w : 92;
            int cancel_w = (data->cancel_w > 0) ? data->cancel_w : 92;

            HWND btn_ok = CreateWindowA(
                "BUTTON", ok_txt,
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                0, 0, ok_w, 28, hwnd, (HMENU)ID_NOTICE_BTN_OK, hinst, NULL
            );
            data->hwnd_btn_ok = btn_ok;

            if (data->has_cancel) {
                HWND btn_cancel = CreateWindowA(
                    "BUTTON", cancel_txt,
                    WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                    0, 0, cancel_w, 28, hwnd, (HMENU)ID_NOTICE_BTN_CANCEL, hinst, NULL
                );
                data->hwnd_btn_cancel = btn_cancel;
            }

            if (data->clay_layout.dialog_height > 0) {
                int top = data->clay_layout.rc_btn_primary.top;
                int bh = data->clay_layout.rc_btn_primary.bottom - top;
                if (bh <= 0) bh = 28;
                if (data->has_cancel && data->hwnd_btn_cancel) {
                    int right_edge = (data->clay_layout.rc_btn_primary.right > data->clay_layout.rc_btn_cancel.right)
                                   ? data->clay_layout.rc_btn_primary.right
                                   : data->clay_layout.rc_btn_cancel.right;
                    int gap = 10;
                    if (data->clay_layout.rc_btn_primary.left <= data->clay_layout.rc_btn_cancel.left) {
                        SetWindowPos(data->hwnd_btn_cancel, NULL, right_edge - cancel_w, top, cancel_w, bh, SWP_NOZORDER);
                        SetWindowPos(btn_ok, NULL, right_edge - cancel_w - gap - ok_w, top, ok_w, bh, SWP_NOZORDER);
                    } else {
                        SetWindowPos(btn_ok, NULL, right_edge - ok_w, top, ok_w, bh, SWP_NOZORDER);
                        SetWindowPos(data->hwnd_btn_cancel, NULL, right_edge - ok_w - gap - cancel_w, top, cancel_w, bh, SWP_NOZORDER);
                    }
                } else {
                    int bw = data->clay_layout.rc_btn_primary.right - data->clay_layout.rc_btn_primary.left;
                    if (ok_w > bw) {
                        int right_edge = data->clay_layout.rc_btn_primary.right;
                        SetWindowPos(btn_ok, NULL, right_edge - ok_w, top, ok_w, bh, SWP_NOZORDER);
                    } else {
                        SetWindowPos(btn_ok, NULL, data->clay_layout.rc_btn_primary.left, top, bw, bh, SWP_NOZORDER);
                    }
                }
            }
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_LBUTTONDOWN: {
            if (!data || !data->has_checkboxes) break;
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            if (PtInRect(&data->clay_layout.rc_chk_session, pt)) {
                if (!data->chk_perm) {
                    data->chk_session = !data->chk_session;
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }
            if (PtInRect(&data->clay_layout.rc_chk_perm, pt)) {
                data->chk_perm = !data->chk_perm;
                if (data->chk_perm) data->chk_session = true;
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            break;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc_client;
            GetClientRect(hwnd, &rc_client);

            HDC mem_dc = CreateCompatibleDC(hdc);
            HBITMAP mem_bm = CreateCompatibleBitmap(hdc, rc_client.right, rc_client.bottom);
            HBITMAP old_bm = (HBITMAP)SelectObject(mem_dc, mem_bm);

            /* Fill solid background matching active theme (darker bar_bg for contrast) */
            HBRUSH bg_brush = CreateSolidBrush(th->bar_bg);
            FillRect(mem_dc, &rc_client, bg_brush);
            DeleteObject(bg_brush);

            if (data) {
                /* Accent circular info / warning badge on the left */
                bool is_warn = data->has_cancel;
                COLORREF badge_col = is_warn ? (is_dark ? RGB(229, 140, 30) : RGB(210, 120, 20)) : th->text_accent_blue;
                const char *badge_symbol = is_warn ? "!" : "i";

                HBRUSH badge_brush = CreateSolidBrush(badge_col);
                HPEN null_pen = (HPEN)GetStockObject(NULL_PEN);
                HPEN old_pen = (HPEN)SelectObject(mem_dc, null_pen);
                HBRUSH old_brush = (HBRUSH)SelectObject(mem_dc, badge_brush);
                Ellipse(mem_dc, data->clay_layout.rc_badge.left, data->clay_layout.rc_badge.top,
                             data->clay_layout.rc_badge.right, data->clay_layout.rc_badge.bottom);
                SelectObject(mem_dc, old_brush);
                SelectObject(mem_dc, old_pen);
                DeleteObject(badge_brush);

                /* Centered glyph */
                SetBkMode(mem_dc, TRANSPARENT);
                SetTextColor(mem_dc, RGB(255, 255, 255));
                HFONT hfont_icon = g_ui_state.font_title_bold ? g_ui_state.font_title_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
                HFONT old_font = (HFONT)SelectObject(mem_dc, hfont_icon);
                RECT rc_icon = data->clay_layout.rc_badge;
                rc_icon.bottom -= 2;
                DrawTextA(mem_dc, badge_symbol, -1, &rc_icon, DT_SINGLELINE | DT_CENTER | DT_VCENTER);

                /* Header Title */
                SetTextColor(mem_dc, th->text_primary);
                HFONT hfont_hdr = g_ui_state.font_title_bold ? g_ui_state.font_title_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
                SelectObject(mem_dc, hfont_hdr);
                if (data->header) {
                    DrawTextA(mem_dc, data->header, -1, &data->clay_layout.rc_header, DT_WORDBREAK | DT_LEFT | DT_NOPREFIX);
                }

                /* Multi-line Body text */
                SetTextColor(mem_dc, th->text_secondary);
                HFONT hfont_body = g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
                SelectObject(mem_dc, hfont_body);
                if (data->body) {
                    DrawTextA(mem_dc, data->body, -1, &data->clay_layout.rc_body, DT_WORDBREAK | DT_LEFT | DT_NOPREFIX);
                }

                /* Safeguard Mute Checkboxes */
                if (data->has_checkboxes) {
                    bool sess_chk = data->chk_perm || data->chk_session;
                    notice_draw_checkbox(mem_dc, data->clay_layout.rc_chk_session,
                                         "Don't show again this session",
                                         sess_chk, data->chk_perm, is_dark, th, hfont_body);
                    notice_draw_checkbox(mem_dc, data->clay_layout.rc_chk_perm,
                                         "Never show this warning again",
                                         data->chk_perm, false, is_dark, th, hfont_body);
                }

                SelectObject(mem_dc, old_font);
            }

            BitBlt(hdc, 0, 0, rc_client.right, rc_client.bottom, mem_dc, 0, 0, SRCCOPY);
            SelectObject(mem_dc, old_bm);
            DeleteObject(mem_bm);
            DeleteDC(mem_dc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_DRAWITEM: {
            LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lParam;
            if (dis->CtlType == ODT_BUTTON) {
                bool is_pressed = (dis->itemState & ODS_SELECTED) != 0;
                bool is_cancel = (dis->CtlID == ID_NOTICE_BTN_CANCEL);

                COLORREF bg_color;
                COLORREF border_color;
                COLORREF text_color;

                if (is_cancel) {
                    bg_color = is_pressed ? th->btn_bg_pressed : th->btn_bg;
                    border_color = th->btn_border;
                    text_color = th->btn_text;
                } else {
                    bg_color = is_pressed ? (is_dark ? RGB(72, 145, 210) : RGB(18, 70, 140)) : th->text_accent_blue;
                    border_color = bg_color;
                    text_color = is_dark ? RGB(12, 15, 20) : RGB(255, 255, 255);
                }

                HBRUSH bg_brush = CreateSolidBrush(bg_color);
                FillRect(dis->hDC, &dis->rcItem, bg_brush);
                DeleteObject(bg_brush);

                HPEN pen = CreatePen(PS_SOLID, 1, border_color);
                HPEN old_pen = (HPEN)SelectObject(dis->hDC, pen);
                SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
                Rectangle(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom);
                SelectObject(dis->hDC, old_pen);
                DeleteObject(pen);

                char text[64] = {0};
                GetWindowTextA(dis->hwndItem, text, sizeof(text));

                SetBkMode(dis->hDC, TRANSPARENT);
                SetTextColor(dis->hDC, text_color);
                HFONT hfont_btn = (!is_cancel && g_ui_state.font_primary_bold) ? g_ui_state.font_primary_bold : (g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
                HFONT old_font = (HFONT)SelectObject(dis->hDC, hfont_btn);

                RECT rc_t = dis->rcItem;
                if (is_pressed) { rc_t.left += 1; rc_t.top += 1; }
                DrawTextA(dis->hDC, text, -1, &rc_t, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
                SelectObject(dis->hDC, old_font);
                return TRUE;
            }
            break;
        }

        case WM_KEYDOWN: {
            if (wParam == VK_ESCAPE) {
                if (data) data->is_done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }

        case WM_COMMAND: {
            int cmd = LOWORD(wParam);
            if (cmd == ID_NOTICE_BTN_OK || cmd == IDOK) {
                if (data) {
                    data->result = true;
                    data->is_done = true;
                }
                DestroyWindow(hwnd);
                return 0;
            } else if (cmd == ID_NOTICE_BTN_CANCEL || cmd == IDCANCEL) {
                if (data) {
                    data->result = false;
                    data->is_done = true;
                }
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }

        case WM_CLOSE:
            if (data) {
                data->result = false;
                data->is_done = true;
            }
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static bool zc_show_themed_notice_dialog_internal(
    HWND parent_hwnd,
    const char *title,
    const char *header,
    const char *body,
    int dlg_w,
    bool has_cancel,
    const char *ok_label,
    const char *cancel_label,
    int ok_w,
    int cancel_w,
    int safeguard_id,
    bool *out_chk_session,
    bool *out_chk_perm
) {
    HINSTANCE hinst = GetModuleHandle(NULL);
    static bool s_notice_class_registered = false;
    if (!s_notice_class_registered) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc   = ThemedNoticeModalProc;
        wc.hInstance     = hinst;
        wc.lpszClassName = "ZCNoticeModal";
        wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
        RegisterClassA(&wc);
        s_notice_class_registered = true;
    }

    if (dlg_w <= 0) dlg_w = 520;

    int client_w = dlg_w;
    int icon_x = 22;
    int icon_d = 36;
    int text_x = icon_x + icon_d + 16;
    int text_r = client_w - 24;
    int text_w = text_r - text_x;
    if (text_w < 120) text_w = 120;

    HDC screen_dc = GetDC(NULL);
    HFONT hfont_hdr = g_ui_state.font_title_bold ? g_ui_state.font_title_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HFONT old_f = (HFONT)SelectObject(screen_dc, hfont_hdr);
    RECT rc_calc_hdr = { 0, 0, text_w, 0 };
    DrawTextA(screen_dc, (header && header[0]) ? header : "", -1, &rc_calc_hdr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    int hdr_h = rc_calc_hdr.bottom - rc_calc_hdr.top;
    if (hdr_h < 24) hdr_h = 24;

    HFONT hfont_body = g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    SelectObject(screen_dc, hfont_body);
    RECT rc_calc_b = { 0, 0, text_w, 0 };
    DrawTextA(screen_dc, (body && body[0]) ? body : "", -1, &rc_calc_b, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    int body_h = rc_calc_b.bottom - rc_calc_b.top;
    SelectObject(screen_dc, old_f);
    ReleaseDC(NULL, screen_dc);

    bool has_checkboxes = (safeguard_id >= 0);
    ZCClayModalLayout clay_layout;
    zc_clay_layout_modal(client_w, hdr_h, body_h, has_checkboxes, has_cancel, 92, 28, &clay_layout);
    int client_h = clay_layout.dialog_height;

    RECT rc_dlg = { 0, 0, client_w, client_h };
    AdjustWindowRectEx(&rc_dlg, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    int final_dlg_w = rc_dlg.right - rc_dlg.left;
    int final_dlg_h = rc_dlg.bottom - rc_dlg.top;

    RECT rc_parent = {0};
    if (parent_hwnd && IsWindow(parent_hwnd)) {
        GetWindowRect(parent_hwnd, &rc_parent);
    } else if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
        GetWindowRect(g_ui_state.hwnd, &rc_parent);
    } else {
        GetWindowRect(GetDesktopWindow(), &rc_parent);
    }
    int cx = rc_parent.left + ((rc_parent.right - rc_parent.left) - final_dlg_w) / 2;
    int cy = rc_parent.top + ((rc_parent.bottom - rc_parent.top) - final_dlg_h) / 2;

    ThemedNoticeData data;
    memset(&data, 0, sizeof(data));
    data.title = title;
    data.header = header;
    data.body = body;
    data.ok_label = ok_label;
    data.cancel_label = cancel_label;
    data.ok_w = ok_w;
    data.cancel_w = cancel_w;
    data.dlg_w = final_dlg_w;
    data.dlg_h = final_dlg_h;
    data.client_w = client_w;
    data.client_h = client_h;
    data.hdr_h = hdr_h;
    data.body_h = body_h;
    data.safeguard_id = safeguard_id;
    data.has_checkboxes = has_checkboxes;
    data.clay_layout = clay_layout;
    data.has_cancel = has_cancel;
    data.result = false;
    data.is_done = false;

    HWND hwnd_owner = (parent_hwnd && IsWindow(parent_hwnd)) ? parent_hwnd : g_ui_state.hwnd;
    BOOL parent_was_enabled = TRUE;
    if (hwnd_owner && IsWindow(hwnd_owner)) {
        parent_was_enabled = IsWindowEnabled(hwnd_owner);
        if (parent_was_enabled) EnableWindow(hwnd_owner, FALSE);
    }

    HWND hwnd_dlg = CreateWindowExA(
        WS_EX_DLGMODALFRAME, "ZCNoticeModal",
        (title && title[0]) ? title : "Notice",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        cx, cy, final_dlg_w, final_dlg_h,
        hwnd_owner, NULL, hinst, &data
    );

    update_window_theme_attributes(hwnd_dlg, g_ui_state.theme == ZC_THEME_DARK);
    if (data.hwnd_btn_ok) SetFocus(data.hwnd_btn_ok);

    MSG msg;
    while (!data.is_done && IsWindow(hwnd_dlg) && GetMessageA(&msg, NULL, 0, 0)) {
        if (data.is_done) break;
        if (msg.message == WM_KEYDOWN) {
            if (msg.wParam == VK_RETURN) {
                data.result = true;
                data.is_done = true;
                DestroyWindow(hwnd_dlg);
                break;
            } else if (msg.wParam == VK_ESCAPE) {
                data.result = false;
                data.is_done = true;
                DestroyWindow(hwnd_dlg);
                break;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    if (hwnd_owner && IsWindow(hwnd_owner)) {
        if (parent_was_enabled) EnableWindow(hwnd_owner, TRUE);
        SetForegroundWindow(hwnd_owner);
        SetFocus(hwnd_owner);
    }

    if (out_chk_session) *out_chk_session = data.chk_session;
    if (out_chk_perm) *out_chk_perm = data.chk_perm;
    return data.result;
}

bool zc_show_themed_notice_dialog_ex(
    HWND parent_hwnd,
    const char *title,
    const char *header,
    const char *body,
    int dlg_w,
    bool has_cancel
) {
    return zc_show_themed_notice_dialog_internal(parent_hwnd, title, header, body, dlg_w, has_cancel, NULL, NULL, 92, 92, -1, NULL, NULL);
}

bool zc_show_themed_notice_action_dialog(
    HWND parent_hwnd,
    const char *title,
    const char *header,
    const char *body,
    int dlg_w,
    const char *ok_label,
    const char *cancel_label,
    int ok_w,
    int cancel_w
) {
    return zc_show_themed_notice_dialog_internal(parent_hwnd, title, header, body, dlg_w, true, ok_label, cancel_label, ok_w, cancel_w, -1, NULL, NULL);
}

void zc_show_themed_notice_dialog(HWND parent_hwnd, const char *title, const char *header, const char *body) {
    zc_show_themed_notice_dialog_ex(parent_hwnd, title, header, body, 520, false);
}

bool zc_show_themed_confirm_dialog(HWND parent_hwnd, const char *title, const char *header, const char *body) {
    return zc_show_themed_notice_dialog_ex(parent_hwnd, title, header, body, 520, true);
}

bool zc_show_safeguard_confirm_dialog(HWND parent_hwnd, int safeguard_id, const char *title, const char *header, const char *body) {
    if (zc_safeguard_is_muted(safeguard_id)) {
        return true;
    }
    zc_safeguard_beep(MB_ICONWARNING);
    bool chk_sess = false;
    bool chk_perm = false;
    bool ok = zc_show_themed_notice_dialog_internal(
        parent_hwnd, title, header, body, 540, true,
        NULL, NULL, 92, 92, safeguard_id, &chk_sess, &chk_perm
    );
    if (ok) {
        zc_safeguard_mute(safeguard_id, chk_sess, chk_perm, g_ui_state.is_lite);
    }
    return ok;
}

bool zc_show_safeguard_action_dialog(
    HWND parent_hwnd,
    int safeguard_id,
    const char *title,
    const char *header,
    const char *body,
    int dlg_w,
    const char *ok_label,
    const char *cancel_label,
    int ok_w,
    int cancel_w
) {
    if (zc_safeguard_is_muted(safeguard_id)) {
        return true;
    }
    zc_safeguard_beep(MB_ICONWARNING);
    bool chk_sess = false;
    bool chk_perm = false;
    bool ok = zc_show_themed_notice_dialog_internal(
        parent_hwnd, title, header, body, dlg_w, true,
        ok_label, cancel_label, ok_w, cancel_w, safeguard_id, &chk_sess, &chk_perm
    );
    if (ok) {
        zc_safeguard_mute(safeguard_id, chk_sess, chk_perm, g_ui_state.is_lite);
    }
    return ok;
}

static void show_themed_notice_dialog(HWND parent_hwnd, const char *title, const char *heading, const char *msg) {
    zc_show_themed_notice_dialog(parent_hwnd, title, heading, msg);
}

/* ========================================================================= */
/* Update Download & Atomic Self-Swap Engine                                  */
/* ========================================================================= */
static void download_and_apply_update(HWND parent_hwnd, const char *download_url, const char *api_asset_url, const char *asset_name, const char *html_url, bool is_lite) {
    if ((!download_url || !download_url[0]) && (!api_asset_url || !api_asset_url[0])) return;

    char exe_path[MAX_PATH] = {0};
    GetModuleFileNameA(NULL, exe_path, sizeof(exe_path));
    char exe_dir[MAX_PATH] = {0};
    strncpy(exe_dir, exe_path, sizeof(exe_dir) - 1);
    char *p_slash = strrchr(exe_dir, '\\');
    if (p_slash) *p_slash = '\0';

    char target_binary_name[64];
    snprintf(target_binary_name, sizeof(target_binary_name), "%s", is_lite ? "ZuCompleluxe-lite.exe" : "ZuCompleluxe.exe");

    char new_path[MAX_PATH] = {0};
    snprintf(new_path, sizeof(new_path), "%s\\%s_new.exe", exe_dir, is_lite ? "ZuCompleluxe-lite" : "ZuCompleluxe");

    char old_path[MAX_PATH] = {0};
    snprintf(old_path, sizeof(old_path), "%s\\%s.old", exe_dir, is_lite ? "ZuCompleluxe-lite.exe" : "ZuCompleluxe.exe");

    char zip_path[MAX_PATH] = {0};
    snprintf(zip_path, sizeof(zip_path), "%s\\%s_update.zip", exe_dir, is_lite ? "ZuCompleluxe-lite" : "ZuCompleluxe");

    bool is_zip = (asset_name && strstr(asset_name, ".zip") != NULL) || (download_url && strstr(download_url, ".zip") != NULL);
    const char *target_dl_path = is_zip ? zip_path : new_path;

    update_status_modal_show(parent_hwnd, "Downloading Update", "Connecting to GitHub...");

    HCURSOR hPrevCursor = SetCursor(LoadCursor(NULL, IDC_WAIT));
    bool download_ok = false;

    for (int attempt = 1; attempt <= 3; attempt++) {
        if (attempt > 1) {
            char retry_msg[128];
            snprintf(retry_msg, sizeof(retry_msg), "Download interrupted, retrying (Attempt %d of 3)...", attempt);
            update_status_modal_set_text(retry_msg);
            update_status_modal_set_progress(-1);
            Sleep(800 * attempt);
        }

        char resolved_url[1024] = {0};
        if (download_url && download_url[0]) {
            snprintf(resolved_url, sizeof(resolved_url), "%s", download_url);
        }

        if (!is_lite && api_asset_url && api_asset_url[0]) {
            char gh_user[64] = {0}, gh_token[256] = {0};
            if (zc_config_get_github_session(gh_user, sizeof(gh_user), gh_token, sizeof(gh_token))) {
                char auth_hdrs[512];
                snprintf(auth_hdrs, sizeof(auth_hdrs),
                         "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                         "Accept: application/octet-stream\r\n"
                         "Authorization: Bearer %s\r\n",
                         gh_token);
                SecureZeroMemory(gh_token, sizeof(gh_token));

                DWORD redir_status = 0;
                char loc_url[1024] = {0};
                bool ok_ex = zc_http_exchange("GET", api_asset_url, auth_hdrs, NULL, INTERNET_FLAG_NO_AUTO_REDIRECT,
                                              &redir_status, loc_url, sizeof(loc_url), NULL, NULL);
                SecureZeroMemory(auth_hdrs, sizeof(auth_hdrs));

                if (!ok_ex || redir_status == 401 || redir_status == 403 || redir_status == 404) {
                    if (redir_status == 401 || redir_status == 403 || redir_status == 404) break;
                    continue;
                }
                if (loc_url[0]) {
                    snprintf(resolved_url, sizeof(resolved_url), "%s", loc_url);
                }
            }
        }

        if (!resolved_url[0]) continue;

        DWORD access_type = (attempt == 2) ? INTERNET_OPEN_TYPE_PRECONFIG : INTERNET_OPEN_TYPE_DIRECT;
        HINTERNET hInternet = InternetOpenA("ZuCompleluxe-Updater/" ZC_APP_VERSION_STR, access_type, NULL, NULL, 0);
        if (!hInternet) continue;

        DWORD timeout_connect = 15000;
        DWORD timeout_receive = 20000;
        InternetSetOptionA(hInternet, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout_connect, sizeof(timeout_connect));
        InternetSetOptionA(hInternet, INTERNET_OPTION_SEND_TIMEOUT, &timeout_connect, sizeof(timeout_connect));
        InternetSetOptionA(hInternet, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout_receive, sizeof(timeout_receive));

        HINTERNET hUrl = InternetOpenUrlA(hInternet, resolved_url, NULL, 0,
                                          INTERNET_FLAG_RELOAD | INTERNET_FLAG_SECURE | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_KEEP_CONNECTION, 0);
        if (!hUrl) {
            InternetCloseHandle(hInternet);
            continue;
        }

        DWORD status_code = 0;
        DWORD status_len = sizeof(status_code);
        if (HttpQueryInfoA(hUrl, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status_code, &status_len, NULL)) {
            if (status_code != 200) {
                InternetCloseHandle(hUrl);
                InternetCloseHandle(hInternet);
                continue;
            }
        }

        DWORD content_len = 0;
        DWORD cl_size = sizeof(content_len);
        bool has_content_len = (HttpQueryInfoA(hUrl, HTTP_QUERY_CONTENT_LENGTH | HTTP_QUERY_FLAG_NUMBER, &content_len, &cl_size, NULL) && content_len > 0);

        FILE *fp = fopen(target_dl_path, "wb");
        if (!fp) {
            InternetCloseHandle(hUrl);
            InternetCloseHandle(hInternet);
            break;
        }

        char chunk[16384];
        DWORD bytes_read = 0;
        DWORD total_downloaded = 0;
        bool chunk_ok = true;

        while (InternetReadFile(hUrl, chunk, sizeof(chunk), &bytes_read) && bytes_read > 0) {
            if (fwrite(chunk, 1, bytes_read, fp) != bytes_read) {
                chunk_ok = false;
                break;
            }
            total_downloaded += bytes_read;

            char prog_msg[128];
            if (has_content_len) {
                int pct = (int)((double)total_downloaded * 100.0 / (double)content_len);
                snprintf(prog_msg, sizeof(prog_msg), "Downloading update: %lu KB / %lu KB...",
                         total_downloaded / 1024, content_len / 1024);
                update_status_modal_set_progress(pct);
            } else {
                snprintf(prog_msg, sizeof(prog_msg), "Downloading update: %lu KB...", total_downloaded / 1024);
                update_status_modal_set_progress(-1);
            }
            update_status_modal_set_text(prog_msg);

            MSG msg;
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
        }

        fclose(fp);
        InternetCloseHandle(hUrl);
        InternetCloseHandle(hInternet);

        if (chunk_ok && total_downloaded > 200000) {
            download_ok = true;
            break;
        }

        DeleteFileA(target_dl_path);
    }

    SetCursor(hPrevCursor);

    if (!download_ok) {
        update_status_modal_close(parent_hwnd);
        DeleteFileA(target_dl_path);
        show_themed_notice_dialog(parent_hwnd, "Update Download Failed", "Download Interrupted",
                                  "Could not download the update package after 3 attempts.\nPlease check your connection or download directly from GitHub.");
        ShellExecuteA(parent_hwnd, "open", (html_url && html_url[0]) ? html_url : (is_lite ? ZC_GITHUB_REPO_LITE_URL : ZC_GITHUB_REPO_FULL_URL), NULL, NULL, SW_SHOWNORMAL);
        return;
    }

    // Extract binary from ZIP archive in pure C via zlib
    if (is_zip) {
        char extract_msg[128];
        snprintf(extract_msg, sizeof(extract_msg), "Extracting and verifying %s...", target_binary_name);
        update_status_modal_set_text(extract_msg);
        update_status_modal_set_progress(-1);

        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }

        DeleteFileA(new_path);
        bool extracted = zip_extract_file(zip_path, target_binary_name, new_path);
        DeleteFileA(zip_path);

        if (!extracted) {
            update_status_modal_close(parent_hwnd);
            DeleteFileA(new_path);
            show_themed_notice_dialog(parent_hwnd, "Update Extraction Failed", "Archive Corrupted",
                                      "Could not extract the binary from the downloaded archive.\nOpening the release page in your browser...");
            ShellExecuteA(parent_hwnd, "open", (html_url && html_url[0]) ? html_url : (is_lite ? ZC_GITHUB_REPO_LITE_URL : ZC_GITHUB_REPO_FULL_URL), NULL, NULL, SW_SHOWNORMAL);
            return;
        }
    }

    // Verify PE signature & size (> 200 KB, 'M', 'Z')
    update_status_modal_set_text("Verifying binary integrity...");
    FILE *fnew = fopen(new_path, "rb");
    if (!fnew) {
        update_status_modal_close(parent_hwnd);
        ShellExecuteA(parent_hwnd, "open", (html_url && html_url[0]) ? html_url : (is_lite ? ZC_GITHUB_REPO_LITE_URL : ZC_GITHUB_REPO_FULL_URL), NULL, NULL, SW_SHOWNORMAL);
        return;
    }
    fseek(fnew, 0, SEEK_END);
    long new_size = ftell(fnew);
    fseek(fnew, 0, SEEK_SET);
    uint8_t magic[2] = {0};
    size_t n_read = fread(magic, 1, 2, fnew);
    fclose(fnew);

    if (n_read != 2 || new_size < 200000 || magic[0] != 'M' || magic[1] != 'Z') {
        update_status_modal_close(parent_hwnd);
        DeleteFileA(new_path);
        show_themed_notice_dialog(parent_hwnd, "Update Verification Failed", "Invalid Binary",
                                  "The downloaded binary appears to be corrupted or invalid.\nOpening release page...");
        ShellExecuteA(parent_hwnd, "open", (html_url && html_url[0]) ? html_url : (is_lite ? ZC_GITHUB_REPO_LITE_URL : ZC_GITHUB_REPO_FULL_URL), NULL, NULL, SW_SHOWNORMAL);
        return;
    }

    // Atomic In-Process Swap
    update_status_modal_set_text("Applying update and restarting...");
    DeleteFileA(old_path);
    if (!MoveFileExA(exe_path, old_path, MOVEFILE_REPLACE_EXISTING)) {
        update_status_modal_close(parent_hwnd);
        DeleteFileA(new_path);
        show_themed_notice_dialog(parent_hwnd, "Update Failed", "Access Denied",
                                  "Could not rename current executable. Please check folder permissions.");
        return;
    }

    if (!MoveFileExA(new_path, exe_path, MOVEFILE_REPLACE_EXISTING)) {
        // Rollback
        MoveFileExA(old_path, exe_path, MOVEFILE_REPLACE_EXISTING);
        update_status_modal_close(parent_hwnd);
        DeleteFileA(new_path);
        show_themed_notice_dialog(parent_hwnd, "Update Failed", "Rollback Successful",
                                  "Could not place new executable. The previous version was restored safely.");
        return;
    }

    // Launch new binary and exit cleanly
    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi = {0};
    if (CreateProcessA(exe_path, NULL, NULL, NULL, FALSE, 0, NULL, exe_dir, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        update_status_modal_close(parent_hwnd);
        ExitProcess(0);
    } else {
        // Rollback if spawn failed
        MoveFileExA(old_path, exe_path, MOVEFILE_REPLACE_EXISTING);
        update_status_modal_close(parent_hwnd);
        show_themed_notice_dialog(parent_hwnd, "Launch Failed", "Rollback Successful",
                                  "Failed to start the new version. Restored previous version.");
    }
}

/* ========================================================================= */
/* Update Prompt Modal Dialog                                                */
/* ========================================================================= */
typedef struct {
    ZCUpdateCheckResult res;
    ZCClayUpdatePromptLayout clay;
    HWND hwnd_btn_now;
    HWND hwnd_btn_github;
    HWND hwnd_btn_later;
    bool is_done;
} UpdateModalData;

static LRESULT CALLBACK UpdateModalWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    UpdateModalData *data = (UpdateModalData*)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTA *cs = (CREATESTRUCTA*)lParam;
            data = (UpdateModalData*)cs->lpCreateParams;
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)data);
            if (!data) return 0;

            update_window_theme_attributes(hwnd, g_ui_state.theme == ZC_THEME_DARK);

            if (data->clay.dialog_width <= 0 || data->clay.dialog_height <= 0) {
                zc_clay_layout_update_prompt(480, 160, &data->clay);
            }

            HINSTANCE hinst = GetModuleHandle(NULL);
            RECT r_now = data->clay.rc_btn_now;
            RECT r_gh  = data->clay.rc_btn_github;
            RECT r_lat = data->clay.rc_btn_later;
            data->hwnd_btn_now = CreateWindowA("BUTTON", "Update Now", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                               r_now.left, r_now.top, r_now.right - r_now.left, r_now.bottom - r_now.top,
                                               hwnd, (HMENU)ID_UPDATE_BTN_NOW, hinst, NULL);
            data->hwnd_btn_github = CreateWindowA("BUTTON", "View on GitHub", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                                  r_gh.left, r_gh.top, r_gh.right - r_gh.left, r_gh.bottom - r_gh.top,
                                                  hwnd, (HMENU)ID_UPDATE_BTN_GITHUB, hinst, NULL);
            data->hwnd_btn_later = CreateWindowA("BUTTON", "Later", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                                 r_lat.left, r_lat.top, r_lat.right - r_lat.left, r_lat.bottom - r_lat.top,
                                                 hwnd, (HMENU)ID_UPDATE_BTN_LATER, hinst, NULL);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);

            HDC mem_dc = CreateCompatibleDC(hdc);
            HBITMAP mem_bm = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HBITMAP old_bm = (HBITMAP)SelectObject(mem_dc, mem_bm);

            ZCClayUpdatePromptLayout clay;
            if (data && data->clay.dialog_width > 0) {
                clay = data->clay;
            } else {
                zc_clay_layout_update_prompt(rc.right > 0 ? rc.right : 480, 160, &clay);
            }

            bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);
            COLORREF bg_col = is_dark ? RGB(26, 30, 38) : RGB(242, 245, 250);
            COLORREF border_col = is_dark ? RGB(55, 65, 82) : RGB(200, 210, 225);
            COLORREF text_primary = is_dark ? RGB(225, 230, 240) : RGB(24, 28, 36);
            COLORREF text_sec = is_dark ? RGB(140, 148, 160) : RGB(100, 110, 125);
            COLORREF text_accent = is_dark ? RGB(90, 205, 255) : RGB(0, 102, 204);

            HBRUSH br = CreateSolidBrush(bg_col);
            FillRect(mem_dc, &rc, br);
            DeleteObject(br);

            HPEN pen = CreatePen(PS_SOLID, 1, border_col);
            HPEN old_pen = (HPEN)SelectObject(mem_dc, pen);
            SelectObject(mem_dc, GetStockObject(NULL_BRUSH));
            Rectangle(mem_dc, rc.left, rc.top, rc.right, rc.bottom);
            SelectObject(mem_dc, old_pen);
            DeleteObject(pen);

            SetBkMode(mem_dc, TRANSPARENT);

            /* Title */
            SetTextColor(mem_dc, text_accent);
            SelectObject(mem_dc, g_ui_state.font_title_bold ? g_ui_state.font_title_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
            DrawTextA(mem_dc, "New Version Available!", -1, &clay.rc_title, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

            /* Version info */
            char ver_line[256];
            snprintf(ver_line, sizeof(ver_line), "Latest Release: %s (Current: %s)",
                     data ? data->res.latest_tag : "Unknown", ZC_APP_VERSION_STR);
            SetTextColor(mem_dc, text_primary);
            SelectObject(mem_dc, g_ui_state.font_primary_bold ? g_ui_state.font_primary_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
            DrawTextA(mem_dc, ver_line, -1, &clay.rc_ver, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);

            /* Notes Preview Card */
            HBRUSH card_br = CreateSolidBrush(is_dark ? RGB(32, 38, 48) : RGB(255, 255, 255));
            HPEN card_pen = CreatePen(PS_SOLID, 1, border_col);
            old_pen = (HPEN)SelectObject(mem_dc, card_pen);
            HBRUSH old_br = (HBRUSH)SelectObject(mem_dc, card_br);
            RoundRect(mem_dc, clay.rc_notes_card.left, clay.rc_notes_card.top,
                      clay.rc_notes_card.right, clay.rc_notes_card.bottom, 6, 6);
            SelectObject(mem_dc, old_br);
            SelectObject(mem_dc, old_pen);
            DeleteObject(card_br);
            DeleteObject(card_pen);

            int notes_sv = SaveDC(mem_dc);
            IntersectClipRect(mem_dc, clay.rc_notes_text.left, clay.rc_notes_text.top,
                              clay.rc_notes_text.right, clay.rc_notes_text.bottom);
            SetTextColor(mem_dc, text_sec);
            SelectObject(mem_dc, g_ui_state.font_mono_regular ? g_ui_state.font_mono_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
            const char *notes = (data && data->res.release_notes[0]) ? data->res.release_notes : "(No release notes provided)";
            DrawTextA(mem_dc, notes, -1, &clay.rc_notes_text, DT_WORDBREAK | DT_LEFT | DT_NOPREFIX);
            RestoreDC(mem_dc, notes_sv);

            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem_dc, 0, 0, SRCCOPY);
            SelectObject(mem_dc, old_bm);
            DeleteObject(mem_bm);
            DeleteDC(mem_dc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_DRAWITEM: {
            LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lParam;
            if (dis->CtlType == ODT_BUTTON) {
                bool is_pressed = (dis->itemState & ODS_SELECTED) != 0;
                bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);
                int cid = dis->CtlID;

                COLORREF bg_col;
                COLORREF text_col;
                COLORREF border_col;

                if (cid == ID_UPDATE_BTN_NOW) {
                    bg_col = is_pressed ? RGB(20, 85, 160) : (is_dark ? RGB(90, 205, 255) : RGB(0, 102, 204));
                    border_col = bg_col;
                    text_col = is_dark ? RGB(12, 15, 20) : RGB(255, 255, 255);
                } else if (cid == ID_UPDATE_BTN_GITHUB) {
                    bg_col = is_dark ? RGB(36, 42, 54) : RGB(230, 235, 245);
                    border_col = is_dark ? RGB(70, 80, 96) : RGB(190, 200, 215);
                    text_col = is_dark ? RGB(225, 230, 240) : RGB(24, 28, 36);
                } else {
                    bg_col = is_dark ? RGB(36, 42, 54) : RGB(230, 235, 245);
                    border_col = is_dark ? RGB(70, 80, 96) : RGB(190, 200, 215);
                    text_col = is_dark ? RGB(160, 168, 180) : RGB(100, 110, 125);
                }

                HBRUSH bg_brush = CreateSolidBrush(bg_col);
                FillRect(dis->hDC, &dis->rcItem, bg_brush);
                DeleteObject(bg_brush);

                HPEN pen = CreatePen(PS_SOLID, 1, border_col);
                HPEN old_pen = (HPEN)SelectObject(dis->hDC, pen);
                SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
                RoundRect(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom, 4, 4);
                SelectObject(dis->hDC, old_pen);
                DeleteObject(pen);

                char text[64] = {0};
                GetWindowTextA(dis->hwndItem, text, sizeof(text));
                SetBkMode(dis->hDC, TRANSPARENT);
                SetTextColor(dis->hDC, text_col);
                SelectObject(dis->hDC, g_ui_state.font_primary_bold ? g_ui_state.font_primary_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT));

                RECT rc_t = dis->rcItem;
                if (is_pressed) { rc_t.left += 1; rc_t.top += 1; }
                DrawTextA(dis->hDC, text, -1, &rc_t, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
                return TRUE;
            }
            break;
        }

        case WM_KEYDOWN: {
            if (wParam == VK_ESCAPE) {
                if (data) data->is_done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }

        case WM_COMMAND: {
            int cmd = LOWORD(wParam);
            if (cmd == ID_UPDATE_BTN_NOW) {
                if (data) {
                    char url[512], api_url[256], asset[128], html[256];
                    snprintf(url, sizeof(url), "%s", data->res.download_url);
                    snprintf(api_url, sizeof(api_url), "%s", data->res.api_asset_url);
                    snprintf(asset, sizeof(asset), "%s", data->res.asset_name);
                    snprintf(html, sizeof(html), "%s", data->res.html_url);
                    HWND p = data->res.parent_hwnd;
                    data->is_done = true;
                    DestroyWindow(hwnd);
                    download_and_apply_update(p, url, api_url, asset, html, g_ui_state.is_lite);
                }
                return 0;
            } else if (cmd == ID_UPDATE_BTN_GITHUB) {
                if (data) {
                    ShellExecuteA(hwnd, "open", (data->res.html_url[0]) ? data->res.html_url : (g_ui_state.is_lite ? ZC_GITHUB_REPO_LITE_URL : ZC_GITHUB_REPO_FULL_URL), NULL, NULL, SW_SHOWNORMAL);
                    data->is_done = true;
                    DestroyWindow(hwnd);
                }
                return 0;
            } else if (cmd == ID_UPDATE_BTN_LATER || cmd == IDCANCEL) {
                if (data) data->is_done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }

        case WM_CLOSE: {
            if (data) data->is_done = true;
            DestroyWindow(hwnd);
            return 0;
        }
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void show_update_available_dialog(HWND parent_hwnd, const ZCUpdateCheckResult *res) {
    HINSTANCE hinst = GetModuleHandle(NULL);
    static bool s_update_modal_registered = false;
    if (!s_update_modal_registered) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof(wc));
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = UpdateModalWndProc;
        wc.hInstance = hinst;
        wc.lpszClassName = "ZCUpdatePromptModal";
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        RegisterClassA(&wc);
        s_update_modal_registered = true;
    }

    ZCClayUpdatePromptLayout clay;
    zc_clay_layout_update_prompt(480, 160, &clay);
    int dlg_w = clay.dialog_width > 0 ? clay.dialog_width : 480;
    int dlg_h = clay.dialog_height > 0 ? clay.dialog_height : 332;
    RECT rc_dlg = { 0, 0, dlg_w, dlg_h };
    AdjustWindowRectEx(&rc_dlg, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    int final_w = rc_dlg.right - rc_dlg.left;
    int final_h = rc_dlg.bottom - rc_dlg.top;

    RECT rc_parent = {0};
    if (parent_hwnd && IsWindow(parent_hwnd)) {
        GetWindowRect(parent_hwnd, &rc_parent);
    } else {
        GetWindowRect(GetDesktopWindow(), &rc_parent);
    }

    int cx = rc_parent.left + ((rc_parent.right - rc_parent.left) - final_w) / 2;
    int cy = rc_parent.top + ((rc_parent.bottom - rc_parent.top) - final_h) / 2;

    UpdateModalData data;
    memset(&data, 0, sizeof(data));
    memcpy(&data.res, res, sizeof(ZCUpdateCheckResult));
    data.clay = clay;

    HWND hdlg = CreateWindowExA(
        WS_EX_DLGMODALFRAME, "ZCUpdatePromptModal", "Software Update Available",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        cx, cy, final_w, final_h, parent_hwnd, NULL, hinst, &data
    );

    if (parent_hwnd && IsWindow(parent_hwnd)) EnableWindow(parent_hwnd, FALSE);

    MSG msg;
    while (!data.is_done && GetMessageA(&msg, NULL, 0, 0)) {
        if (!IsDialogMessageA(hdlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    if (parent_hwnd && IsWindow(parent_hwnd)) {
        EnableWindow(parent_hwnd, TRUE);
        SetForegroundWindow(parent_hwnd);
    }
}

/* ========================================================================= */
/* Update Check Thread Worker                                                */
/* ========================================================================= */
static DWORD WINAPI UpdateCheckThreadProc(LPVOID lpParam) {
    ZCUpdateCheckResult *res = (ZCUpdateCheckResult*)lpParam;
    if (!res) return 0;

    if (!res->is_manual) {
        Sleep(1200);
    }

    char *json_buf = (char*)malloc(65536);
    if (!json_buf) {
        res->network_ok = false;
        PostMessageA(g_ui_state.hwnd ? g_ui_state.hwnd : res->parent_hwnd, WM_APP_UPDATE_CHECK_DONE, 0, (LPARAM)res);
        return 0;
    }

    bool is_lite = g_ui_state.is_lite;
    const char *api_url = is_lite ? ZC_GITHUB_API_LITE_URL : ZC_GITHUB_API_FULL_URL;

    bool fetch_success = false;
    for (int attempt = 1; attempt <= 3; attempt++) {
        if (res->is_manual) {
            if (attempt == 1) {
                update_status_modal_set_text("Connecting to GitHub Releases...");
            } else {
                char retry_msg[128];
                snprintf(retry_msg, sizeof(retry_msg), "Connection slow, retrying (Attempt %d of 3)...", attempt);
                update_status_modal_set_text(retry_msg);
            }
        }

        DWORD access_type = (attempt == 2) ? INTERNET_OPEN_TYPE_PRECONFIG : INTERNET_OPEN_TYPE_DIRECT;
        HINTERNET hInternet = InternetOpenA("ZuCompleluxe-Updater/" ZC_APP_VERSION_STR, access_type, NULL, NULL, 0);
        if (!hInternet) {
            if (attempt < 3) { Sleep(800 * attempt); continue; }
            break;
        }

        DWORD timeout_connect = 10000;
        DWORD timeout_receive = 12000;
        InternetSetOptionA(hInternet, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout_connect, sizeof(timeout_connect));
        InternetSetOptionA(hInternet, INTERNET_OPTION_SEND_TIMEOUT, &timeout_connect, sizeof(timeout_connect));
        InternetSetOptionA(hInternet, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout_receive, sizeof(timeout_receive));

        char headers[512];
        char gh_user[64] = {0}, gh_token[256] = {0};
        if (!is_lite && zc_config_get_github_session(gh_user, sizeof(gh_user), gh_token, sizeof(gh_token))) {
            snprintf(headers, sizeof(headers),
                     "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                     "Accept: application/vnd.github.v3+json\r\n"
                     "Authorization: Bearer %s\r\n",
                     gh_token);
        } else {
            snprintf(headers, sizeof(headers),
                     "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                     "Accept: application/vnd.github.v3+json\r\n");
        }
        SecureZeroMemory(gh_token, sizeof(gh_token));

        HINTERNET hUrl = InternetOpenUrlA(hInternet, api_url, headers, (DWORD)strlen(headers),
                                          INTERNET_FLAG_RELOAD | INTERNET_FLAG_SECURE | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_KEEP_CONNECTION, 0);
        SecureZeroMemory(headers, sizeof(headers));
        if (!hUrl) {
            InternetCloseHandle(hInternet);
            if (attempt < 3) { Sleep(800 * attempt); continue; }
            break;
        }

        DWORD status_code = 0;
        DWORD status_len = sizeof(status_code);
        if (HttpQueryInfoA(hUrl, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status_code, &status_len, NULL)) {
            res->http_status = status_code;
            if (status_code == 404 || status_code == 401 || status_code == 403) {
                res->network_ok = true;
                res->has_release = false;
                res->update_available = false;
                InternetCloseHandle(hUrl);
                InternetCloseHandle(hInternet);
                free(json_buf);
                PostMessageA(g_ui_state.hwnd ? g_ui_state.hwnd : res->parent_hwnd, WM_APP_UPDATE_CHECK_DONE, 0, (LPARAM)res);
                return 0;
            } else if (status_code != 200) {
                InternetCloseHandle(hUrl);
                InternetCloseHandle(hInternet);
                if (attempt < 3) { Sleep(800 * attempt); continue; }
                break;
            }
        }

        DWORD total_read = 0;
        DWORD bytes_read = 0;
        while (total_read + 1024 < 65535 && InternetReadFile(hUrl, json_buf + total_read, 1024, &bytes_read) && bytes_read > 0) {
            total_read += bytes_read;
        }
        json_buf[total_read] = '\0';
        InternetCloseHandle(hUrl);
        InternetCloseHandle(hInternet);

        if (total_read > 0) {
            fetch_success = true;
            break;
        }

        if (attempt < 3) Sleep(800 * attempt);
    }

    if (!fetch_success) {
        free(json_buf);
        res->network_ok = false;
        PostMessageA(g_ui_state.hwnd ? g_ui_state.hwnd : res->parent_hwnd, WM_APP_UPDATE_CHECK_DONE, 0, (LPARAM)res);
        return 0;
    }

    res->network_ok = true;
    res->has_release = extract_json_value(json_buf, "tag_name", res->latest_tag, sizeof(res->latest_tag), false);
    if (res->has_release) {
        extract_json_value(json_buf, "name", res->release_title, sizeof(res->release_title), false);
        extract_json_value(json_buf, "html_url", res->html_url, sizeof(res->html_url), false);
        extract_json_value(json_buf, "body", res->release_notes, sizeof(res->release_notes), true);

        select_best_release_asset(json_buf, res->download_url, sizeof(res->download_url),
                                  res->api_asset_url, sizeof(res->api_asset_url),
                                  res->asset_name, sizeof(res->asset_name), is_lite);

        int cmp = compare_semver_tags(ZC_APP_VERSION_STR, res->latest_tag);
        res->update_available = (cmp > 0);
    } else {
        res->update_available = false;
    }

    free(json_buf);
    PostMessageA(g_ui_state.hwnd ? g_ui_state.hwnd : res->parent_hwnd, WM_APP_UPDATE_CHECK_DONE, 0, (LPARAM)res);
    return 0;
}

void zc_trigger_update_check(HWND parent_hwnd, bool is_manual) {
    if (InterlockedCompareExchange(&s_update_check_busy, 1, 0) != 0) {
        return;
    }

    if (is_manual) {
        update_status_modal_show(parent_hwnd, "Checking for Updates", "Connecting to GitHub Releases...");
    }

    ZCUpdateCheckResult *res = (ZCUpdateCheckResult*)calloc(1, sizeof(ZCUpdateCheckResult));
    if (!res) {
        if (is_manual) update_status_modal_close(parent_hwnd);
        s_update_check_busy = 0;
        return;
    }

    res->parent_hwnd = parent_hwnd;
    res->is_manual = is_manual;

    HANDLE hThread = CreateThread(NULL, 0, UpdateCheckThreadProc, res, 0, NULL);
    if (hThread) {
        CloseHandle(hThread);
    } else {
        if (is_manual) update_status_modal_close(parent_hwnd);
        free(res);
        s_update_check_busy = 0;
    }
}

void zc_handle_update_check_result(HWND hwnd, WPARAM wParam, LPARAM lParam) {
    (void)wParam;
    ZCUpdateCheckResult *res = (ZCUpdateCheckResult*)lParam;
    if (!res) return;

    if (res->is_manual) {
        update_status_modal_close(res->parent_hwnd);
    }

    if (s_about_btn_check_hwnd && IsWindow(s_about_btn_check_hwnd)) {
        SetWindowTextA(s_about_btn_check_hwnd, "Check for Updates");
        EnableWindow(s_about_btn_check_hwnd, TRUE);
        InvalidateRect(s_about_btn_check_hwnd, NULL, TRUE);
        s_about_btn_check_hwnd = NULL;
    }

    s_update_check_busy = 0;

    if (!res->network_ok) {
        if (res->is_manual) {
            show_themed_notice_dialog(res->parent_hwnd, "Update Check Failed", "Connection Error",
                                      "Could not connect to GitHub Releases. Please check your internet connection.");
        }
        free(res);
        return;
    }

    if (!res->has_release) {
        if (!g_ui_state.is_lite && (res->http_status == 404 || res->http_status == 401 || res->http_status == 403 || res->http_status == 0)) {
            char gh_user[64] = {0};
            bool connected = zc_config_get_github_session(gh_user, sizeof(gh_user), NULL, 0);
            char warn_body[640];
            if (!connected) {
                snprintf(warn_body, sizeof(warn_body),
                         "Could not connect to the private ZuCompleluxe repository.\n\n"
                         "You must connect your GitHub account to access updates for ZuCompleluxe Full Edition.\n\n"
                         "Note: ZuCompleluxe Full Edition is intended exclusively for beta-testers. "
                         "If you are not a beta-tester, please use ZuCompleluxe Lite instead.");
            } else {
                snprintf(warn_body, sizeof(warn_body),
                         "Signed in as @%s, but the private ZuCompleluxe repository could not be accessed (HTTP %lu).\n\n"
                         "ZuCompleluxe Full Edition is intended exclusively for beta-testers with repository access. "
                         "If your session expired or you need another account, connect again below; otherwise, please use ZuCompleluxe Lite instead.",
                         gh_user, (unsigned long)res->http_status);
            }
            HWND owner = res->parent_hwnd;
            free(res);
            if (zc_show_themed_notice_action_dialog(owner, "GitHub Connection Required",
                                                    "Private Repository Access Required",
                                                    warn_body, 560,
                                                    "Connect to GitHub...", "Close", 160, 92)) {
                if (zc_show_github_connect_dialog(owner)) {
                    zc_trigger_update_check(owner, true);
                }
            }
            return;
        }
        if (res->is_manual) {
            show_themed_notice_dialog(res->parent_hwnd, "No Releases Found", "Up to Date",
                                      "No published releases were found on GitHub.");
        }
        free(res);
        return;
    }

    if (res->update_available) {
        if (g_zc_auto_update_mode == ZC_AUTO_UPDATE_SILENT && !res->is_manual) {
            // Auto install in silent mode
            download_and_apply_update(res->parent_hwnd, res->download_url, res->api_asset_url, res->asset_name, res->html_url, g_ui_state.is_lite);
        } else {
            show_update_available_dialog(res->parent_hwnd, res);
        }
    } else if (res->is_manual) {
        char msg[256];
        snprintf(msg, sizeof(msg), "You are running the latest version (%s).", ZC_APP_VERSION_STR);
        show_themed_notice_dialog(res->parent_hwnd, "ZuCompleluxe is Up to Date", "No Updates Available", msg);
    }

    free(res);
}

/* ========================================================================= */
/* Keyboard Shortcuts Modal (100% ZuPather Parity via Clay Engine)           */
/* ========================================================================= */
typedef struct {
    const char *desc;
    const char *key;
} ZCShortcutEntry;

static const ZCShortcutEntry s_sc_card_entries[3][10] = {
    /* Card 0: FILE & PATCHING ACTIONS (5 rows) */
    {
        { "Select Game Folder (Browse)", "Ctrl + O" },
        { "Patch Zuma Deluxe Executable", "Ctrl + P" },
        { "Restore Vanilla Game Files", "Ctrl + R" },
        { "Launch Patched Zuma Deluxe", "Ctrl + L" },
        { "Exit Application", "Alt + F4" }
    },
    /* Card 1: SETTINGS & APPEARANCE (4 rows) */
    {
        { "Open Settings & Preferences", "Ctrl + ," },
        { "Open Patch Presets", "Ctrl + Shift + P" },
        { "Toggle Dark / Light Theme", "Ctrl + T" },
        { "Keyboard Shortcuts Dialog", "Ctrl + H" }
    },
    /* Card 2: RESOLUTION & CONSOLE NAVIGATION (4 rows) */
    {
        { "Switch Custom Res Width / Height", "Tab" },
        { "Cancel / Deselect Input Field", "Esc" },
        { "Commit Custom Resolution", "Enter" },
        { "Scroll Diagnostic Console", "Wheel / Shift+Wheel" }
    }
};

static const int s_sc_card_row_counts[3] = { 5, 4, 4 };
static const char *s_sc_card_titles[3] = {
    "FILE & PATCHING ACTIONS",
    "SETTINGS & APPEARANCE",
    "RESOLUTION & CONSOLE NAVIGATION"
};

typedef struct {
    HWND hwnd_btn_close;
    bool is_done;
} ShortcutsModalData;

static LRESULT CALLBACK ShortcutsModalWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    ShortcutsModalData *data = (ShortcutsModalData*)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);
    const zc_theme_colors_t *th = zc_get_theme();

    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTA *cs = (CREATESTRUCTA*)lParam;
            data = (ShortcutsModalData*)cs->lpCreateParams;
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)data);

            update_window_theme_attributes(hwnd, is_dark);

            HINSTANCE hinst = cs->hInstance;
            ZCClayShortcutsLayout clay;
            zc_clay_layout_shortcuts(540, 0, s_sc_card_row_counts, 110, &clay);

            data->hwnd_btn_close = CreateWindowExA(
                0, "BUTTON", "Close",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                clay.rc_btn_close.left, clay.rc_btn_close.top,
                clay.rc_btn_close.right - clay.rc_btn_close.left,
                clay.rc_btn_close.bottom - clay.rc_btn_close.top,
                hwnd, (HMENU)(UINT_PTR)IDOK, hinst, NULL
            );
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);

            HDC mem_dc = CreateCompatibleDC(hdc);
            HBITMAP mem_bm = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HBITMAP old_bm = (HBITMAP)SelectObject(mem_dc, mem_bm);

            HBRUSH bg_br = CreateSolidBrush(th->bar_bg);
            FillRect(mem_dc, &rc, bg_br);
            DeleteObject(bg_br);

            SetBkMode(mem_dc, TRANSPARENT);

            /* 1. Dynamic Text Measurement for Badges to eliminate staircase */
            int max_bw = 110;
            HFONT f_key = g_ui_state.font_mono_bold ? g_ui_state.font_mono_bold : g_ui_state.font_primary_bold;
            HFONT old_f = (HFONT)SelectObject(mem_dc, f_key);
            for (int c = 0; c < 3; ++c) {
                for (int r = 0; r < s_sc_card_row_counts[c]; ++r) {
                    const char *k = s_sc_card_entries[c][r].key;
                    SIZE sz = {0};
                    GetTextExtentPoint32A(mem_dc, k, (int)strlen(k), &sz);
                    int bw = sz.cx + 20;
                    if (bw > max_bw) max_bw = bw;
                }
            }
            SelectObject(mem_dc, old_f);

            /* 2. Execute Declarative Layout via Clay */
            ZCClayShortcutsLayout clay;
            zc_clay_layout_shortcuts(rc.right, 0, s_sc_card_row_counts, max_bw, &clay);

            /* Position Close Button to match Clay layout */
            if (data && data->hwnd_btn_close && IsWindow(data->hwnd_btn_close)) {
                SetWindowPos(data->hwnd_btn_close, NULL,
                    clay.rc_btn_close.left, clay.rc_btn_close.top,
                    clay.rc_btn_close.right - clay.rc_btn_close.left,
                    clay.rc_btn_close.bottom - clay.rc_btn_close.top,
                    SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            }

            /* 3. Header Identity */
            SetTextColor(mem_dc, th->text_accent_blue);
            SelectObject(mem_dc, g_ui_state.font_title_bold);
            DrawTextA(mem_dc, "Keyboard Shortcuts", -1, &clay.rc_title, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

            SetTextColor(mem_dc, th->text_secondary);
            SelectObject(mem_dc, g_ui_state.font_primary_regular);
            DrawTextA(mem_dc, "One function, one shortcut - unified controls for Zuma Deluxe modding", -1, &clay.rc_subtitle, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

            /* Colors matching ZuPather */
            COLORREF card_bg_col = is_dark ? RGB(26, 32, 44) : RGB(255, 255, 255);
            COLORREF card_border_col = is_dark ? RGB(45, 55, 75) : RGB(218, 224, 233);
            COLORREF card_sep_col = is_dark ? RGB(38, 48, 66) : RGB(230, 235, 242);
            COLORREF row_alt_col = is_dark ? RGB(31, 38, 52) : RGB(247, 249, 252);
            COLORREF badge_bg_col = is_dark ? RGB(36, 44, 60) : RGB(230, 236, 245);
            COLORREF badge_border_col = is_dark ? RGB(62, 78, 104) : RGB(195, 206, 222);
            COLORREF badge_text_col = is_dark ? RGB(140, 195, 255) : RGB(20, 90, 190);

            /* 4. Render 3 Cards */
            for (int c = 0; c < 3; ++c) {
                /* Card Background */
                HBRUSH c_br = CreateSolidBrush(card_bg_col);
                HPEN c_pen = CreatePen(PS_SOLID, 1, card_border_col);
                HBRUSH old_c_br = (HBRUSH)SelectObject(mem_dc, c_br);
                HPEN old_c_pen = (HPEN)SelectObject(mem_dc, c_pen);
                RoundRect(mem_dc, clay.rc_card[c].left, clay.rc_card[c].top, clay.rc_card[c].right, clay.rc_card[c].bottom, 8, 8);
                SelectObject(mem_dc, old_c_pen);
                SelectObject(mem_dc, old_c_br);
                DeleteObject(c_pen);
                DeleteObject(c_br);

                /* Card Title */
                SetTextColor(mem_dc, th->text_accent_blue);
                SelectObject(mem_dc, g_ui_state.font_primary_bold);
                DrawTextA(mem_dc, s_sc_card_titles[c], -1, &clay.rc_card_title[c], DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

                /* Card Separator Line */
                HPEN sep_pen = CreatePen(PS_SOLID, 1, card_sep_col);
                HPEN old_s_pen = (HPEN)SelectObject(mem_dc, sep_pen);
                MoveToEx(mem_dc, clay.rc_card_sep[c].left, clay.rc_card_sep[c].top, NULL);
                LineTo(mem_dc, clay.rc_card_sep[c].right, clay.rc_card_sep[c].top);
                SelectObject(mem_dc, old_s_pen);
                DeleteObject(sep_pen);

                /* Card Rows */
                for (int r = 0; r < s_sc_card_row_counts[c]; ++r) {
                    /* Alternating Row Stripe */
                    if (r % 2 == 1) {
                        HBRUSH alt_br = CreateSolidBrush(row_alt_col);
                        FillRect(mem_dc, &clay.rc_row_bg[c][r], alt_br);
                        DeleteObject(alt_br);
                    }

                    /* Action Description (Left) */
                    SetTextColor(mem_dc, th->text_primary);
                    SelectObject(mem_dc, g_ui_state.font_primary_regular);
                    DrawTextA(mem_dc, s_sc_card_entries[c][r].desc, -1, &clay.rc_row_lbl[c][r], DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

                    /* Keycap Badge Pill (Right) */
                    RECT rc_badge = clay.rc_row_badge[c][r];
                    HBRUSH b_br = CreateSolidBrush(badge_bg_col);
                    HPEN b_pen = CreatePen(PS_SOLID, 1, badge_border_col);
                    HBRUSH old_b_br = (HBRUSH)SelectObject(mem_dc, b_br);
                    HPEN old_b_pen = (HPEN)SelectObject(mem_dc, b_pen);
                    RoundRect(mem_dc, rc_badge.left, rc_badge.top, rc_badge.right, rc_badge.bottom, 6, 6);
                    SelectObject(mem_dc, old_b_pen);
                    SelectObject(mem_dc, old_b_br);
                    DeleteObject(b_pen);
                    DeleteObject(b_br);

                    SetTextColor(mem_dc, badge_text_col);
                    SelectObject(mem_dc, f_key);
                    DrawTextA(mem_dc, s_sc_card_entries[c][r].key, -1, &rc_badge, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
                }
            }

            /* 5. Footer Hint */
            SetTextColor(mem_dc, th->text_secondary);
            SelectObject(mem_dc, g_ui_state.font_primary_regular);
            DrawTextA(mem_dc, "Press Ctrl+H or Esc to close this dialog", -1, &clay.rc_footer_hint, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem_dc, 0, 0, SRCCOPY);
            SelectObject(mem_dc, old_bm);
            DeleteObject(mem_bm);
            DeleteDC(mem_dc);

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_DRAWITEM: {
            LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lParam;
            if (dis->CtlType == ODT_BUTTON) {
                bool is_pressed = (dis->itemState & ODS_SELECTED) != 0;
                HBRUSH bg_brush = CreateSolidBrush(is_pressed ? th->btn_bg_pressed : th->btn_bg);
                FillRect(dis->hDC, &dis->rcItem, bg_brush);
                DeleteObject(bg_brush);

                HPEN pen = CreatePen(PS_SOLID, 1, th->btn_border);
                HPEN old_pen = (HPEN)SelectObject(dis->hDC, pen);
                SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
                RoundRect(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom, 4, 4);
                SelectObject(dis->hDC, old_pen);
                DeleteObject(pen);

                char text[64] = {0};
                GetWindowTextA(dis->hwndItem, text, sizeof(text));
                SetBkMode(dis->hDC, TRANSPARENT);
                SetTextColor(dis->hDC, th->btn_text);
                SelectObject(dis->hDC, g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT));

                RECT rc_t = dis->rcItem;
                if (is_pressed) { rc_t.left += 1; rc_t.top += 1; }
                DrawTextA(dis->hDC, text, -1, &rc_t, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
                return TRUE;
            }
            break;
        }

        case WM_KEYDOWN: {
            if (wParam == VK_ESCAPE || (wParam == 'H' && (GetKeyState(VK_CONTROL) & 0x8000))) {
                if (data) data->is_done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }

        case WM_COMMAND: {
            int cmd = LOWORD(wParam);
            if (cmd == IDOK || cmd == IDCANCEL) {
                if (data) data->is_done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }

        case WM_CLOSE: {
            if (data) data->is_done = true;
            DestroyWindow(hwnd);
            return 0;
        }
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

void zc_show_keyboard_shortcuts_dialog(HWND parent_hwnd) {
    HINSTANCE hinst = GetModuleHandle(NULL);
    static bool s_shortcuts_registered = false;
    if (!s_shortcuts_registered) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof(wc));
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = ShortcutsModalWndProc;
        wc.hInstance = hinst;
        wc.lpszClassName = "ZCShortcutsModal";
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        RegisterClassA(&wc);
        s_shortcuts_registered = true;
    }

    ZCClayShortcutsLayout clay_calc;
    zc_clay_layout_shortcuts(540, 0, s_sc_card_row_counts, 110, &clay_calc);
    int dlg_w = clay_calc.dialog_width;
    int dlg_h = clay_calc.dialog_height;

    RECT rc_dlg = { 0, 0, dlg_w, dlg_h };
    AdjustWindowRectEx(&rc_dlg, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    int final_w = rc_dlg.right - rc_dlg.left;
    int final_h = rc_dlg.bottom - rc_dlg.top;

    RECT rc_parent = {0};
    if (parent_hwnd && IsWindow(parent_hwnd)) {
        GetWindowRect(parent_hwnd, &rc_parent);
    } else {
        GetWindowRect(GetDesktopWindow(), &rc_parent);
    }

    int cx = rc_parent.left + ((rc_parent.right - rc_parent.left) - final_w) / 2;
    int cy = rc_parent.top + ((rc_parent.bottom - rc_parent.top) - final_h) / 2;

    ShortcutsModalData data;
    memset(&data, 0, sizeof(data));

    HWND hwnd_owner = (parent_hwnd && IsWindow(parent_hwnd)) ? parent_hwnd : g_ui_state.hwnd;
    BOOL parent_was_enabled = TRUE;
    if (hwnd_owner && IsWindow(hwnd_owner)) {
        parent_was_enabled = IsWindowEnabled(hwnd_owner);
        if (parent_was_enabled) EnableWindow(hwnd_owner, FALSE);
    }

    HWND hdlg = CreateWindowExA(
        WS_EX_DLGMODALFRAME, "ZCShortcutsModal", "Keyboard Shortcuts",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        cx, cy, final_w, final_h, hwnd_owner, NULL, hinst, &data
    );

    update_window_theme_attributes(hdlg, g_ui_state.theme == ZC_THEME_DARK);

    MSG msg;
    while (!data.is_done && IsWindow(hdlg) && GetMessageA(&msg, NULL, 0, 0)) {
        if (data.is_done) break;
        if (msg.message == WM_KEYDOWN) {
            if (msg.wParam == VK_ESCAPE || (msg.wParam == 'H' && (GetKeyState(VK_CONTROL) & 0x8000))) {
                data.is_done = true;
                DestroyWindow(hdlg);
                break;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    if (hwnd_owner && IsWindow(hwnd_owner)) {
        if (parent_was_enabled) EnableWindow(hwnd_owner, TRUE);
        SetForegroundWindow(hwnd_owner);
        SetFocus(hwnd_owner);
    }
}

/* ========================================================================= */
/* About Dialog Implementation (100% ZuPather Parity via Clay Engine)        */
/* ========================================================================= */
typedef struct {
    HWND hwnd_btn_check;
    HWND hwnd_btn_coffee;
    HWND hwnd_btn_github;
    HWND hwnd_btn_close;
    bool is_done;
    bool is_lite;
} AboutModalData;

static LRESULT CALLBACK AboutModalWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AboutModalData *data = (AboutModalData*)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    const zc_theme_colors_t *th = zc_get_theme();
    bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);

    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTA *cs = (CREATESTRUCTA*)lParam;
            data = (AboutModalData*)cs->lpCreateParams;
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)data);

            update_window_theme_attributes(hwnd, is_dark);

            HINSTANCE hinst = cs->hInstance;
            ZCClayAboutLayout clay;
            zc_clay_layout_about(560, 0, &clay);

            data->hwnd_btn_check = CreateWindowA(
                "BUTTON", "Check for Updates", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                clay.rc_btn_check_updates.left, clay.rc_btn_check_updates.top,
                clay.rc_btn_check_updates.right - clay.rc_btn_check_updates.left,
                clay.rc_btn_check_updates.bottom - clay.rc_btn_check_updates.top,
                hwnd, (HMENU)ID_ABOUT_BTN_CHECK_UPDATES, hinst, NULL
            );
            data->hwnd_btn_coffee = CreateWindowA(
                "BUTTON", "Buy Me a Coffee", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                clay.rc_btn_buy_coffee.left, clay.rc_btn_buy_coffee.top,
                clay.rc_btn_buy_coffee.right - clay.rc_btn_buy_coffee.left,
                clay.rc_btn_buy_coffee.bottom - clay.rc_btn_buy_coffee.top,
                hwnd, (HMENU)ID_ABOUT_BTN_BUY_COFFEE, hinst, NULL
            );
            data->hwnd_btn_github = CreateWindowA(
                "BUTTON", "GitHub", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                clay.rc_btn_github.left, clay.rc_btn_github.top,
                clay.rc_btn_github.right - clay.rc_btn_github.left,
                clay.rc_btn_github.bottom - clay.rc_btn_github.top,
                hwnd, (HMENU)ID_ABOUT_BTN_GITHUB, hinst, NULL
            );
            data->hwnd_btn_close = CreateWindowA(
                "BUTTON", "Close", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                clay.rc_btn_close.left, clay.rc_btn_close.top,
                clay.rc_btn_close.right - clay.rc_btn_close.left,
                clay.rc_btn_close.bottom - clay.rc_btn_close.top,
                hwnd, (HMENU)ID_ABOUT_BTN_CLOSE, hinst, NULL
            );
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);

            HDC mem_dc = CreateCompatibleDC(hdc);
            HBITMAP mem_bm = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HBITMAP old_bm = (HBITMAP)SelectObject(mem_dc, mem_bm);

            /* 1. Dialog Background */
            HBRUSH bg_br = CreateSolidBrush(th->bar_bg);
            FillRect(mem_dc, &rc, bg_br);
            DeleteObject(bg_br);

            SetBkMode(mem_dc, TRANSPARENT);

            /* Declarative layout computed 100% via Clay Flexbox Engine */
            ZCClayAboutLayout clay;
            zc_clay_layout_about(rc.right, 0, &clay);

            if (data) {
                if (data->hwnd_btn_check && IsWindow(data->hwnd_btn_check)) {
                    SetWindowPos(data->hwnd_btn_check, NULL, clay.rc_btn_check_updates.left, clay.rc_btn_check_updates.top,
                                 clay.rc_btn_check_updates.right - clay.rc_btn_check_updates.left,
                                 clay.rc_btn_check_updates.bottom - clay.rc_btn_check_updates.top,
                                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                }
                if (data->hwnd_btn_coffee && IsWindow(data->hwnd_btn_coffee)) {
                    SetWindowPos(data->hwnd_btn_coffee, NULL, clay.rc_btn_buy_coffee.left, clay.rc_btn_buy_coffee.top,
                                 clay.rc_btn_buy_coffee.right - clay.rc_btn_buy_coffee.left,
                                 clay.rc_btn_buy_coffee.bottom - clay.rc_btn_buy_coffee.top,
                                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                }
                if (data->hwnd_btn_github && IsWindow(data->hwnd_btn_github)) {
                    SetWindowPos(data->hwnd_btn_github, NULL, clay.rc_btn_github.left, clay.rc_btn_github.top,
                                 clay.rc_btn_github.right - clay.rc_btn_github.left,
                                 clay.rc_btn_github.bottom - clay.rc_btn_github.top,
                                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                }
                if (data->hwnd_btn_close && IsWindow(data->hwnd_btn_close)) {
                    SetWindowPos(data->hwnd_btn_close, NULL, clay.rc_btn_close.left, clay.rc_btn_close.top,
                                 clay.rc_btn_close.right - clay.rc_btn_close.left,
                                 clay.rc_btn_close.bottom - clay.rc_btn_close.top,
                                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                }
            }

            /* 2. Application Icon (48x48) */
            HINSTANCE hinst = GetModuleHandle(NULL);
            HICON hAppIcon = (HICON)LoadImageA(hinst, MAKEINTRESOURCEA(101), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR);
            if (!hAppIcon) hAppIcon = LoadIconA(hinst, MAKEINTRESOURCEA(101));
            if (hAppIcon) {
                DrawIconEx(mem_dc, clay.rc_icon.left, clay.rc_icon.top, hAppIcon, 48, 48, 0, NULL, DI_NORMAL);
                DestroyIcon(hAppIcon);
            }

            /* 3. Header Identity beside Icon */
            const char *title_text = (data && data->is_lite) ? "ZuCompleluxe Lite" : "ZuCompleluxe";
            SetTextColor(mem_dc, th->text_accent_blue);
            SelectObject(mem_dc, g_ui_state.font_title_bold);
            DrawTextA(mem_dc, title_text, -1, &clay.rc_title, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

            SetTextColor(mem_dc, th->text_primary);
            SelectObject(mem_dc, g_ui_state.font_primary_bold);
            DrawTextA(mem_dc, "Zuma Deluxe Modding & Expansion Patcher", -1, &clay.rc_subtitle, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

            SetTextColor(mem_dc, th->text_accent_green);
            SelectObject(mem_dc, g_ui_state.font_mono_bold);
            DrawTextA(mem_dc, "Version " ZC_APP_VERSION_STR " (32-bit x86)", -1, &clay.rc_version, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

            /* 4. Concise 2-Line Summary (Clay Layout) */
            SetTextColor(mem_dc, th->text_secondary);
            SelectObject(mem_dc, g_ui_state.font_primary_regular);
            const char *desc = (data && data->is_lite)
                ? "A native modding utility for patching custom resolutions, priority layers & Affinity blend modes, custom maps, and custom level progressions into Zuma Deluxe."
                : "A native modding utility for patching custom resolutions, extra color expansion spheres, WebP/RGBA assets, and custom level features into Zuma Deluxe.";
            DrawTextA(mem_dc, desc, -1, &clay.rc_desc, DT_WORDBREAK | DT_LEFT | DT_NOPREFIX);

            /* 5. Software Information Card (Clay Layout) */
            COLORREF card_bg = is_dark ? RGB(28, 32, 40) : RGB(255, 255, 255);
            COLORREF card_bd = is_dark ? RGB(55, 62, 75) : RGB(215, 220, 230);
            HBRUSH c_br = CreateSolidBrush(card_bg);
            HPEN c_pen = CreatePen(PS_SOLID, 1, card_bd);
            HPEN old_c_pen = (HPEN)SelectObject(mem_dc, c_pen);
            HBRUSH old_c_br = (HBRUSH)SelectObject(mem_dc, c_br);
            RoundRect(mem_dc, clay.rc_card_info.left, clay.rc_card_info.top, clay.rc_card_info.right, clay.rc_card_info.bottom, 6, 6);
            SelectObject(mem_dc, old_c_br);
            SelectObject(mem_dc, old_c_pen);
            DeleteObject(c_br);
            DeleteObject(c_pen);

            RECT rc_card_title = { clay.rc_card_info.left + 12, clay.rc_card_info.top + 8, clay.rc_card_info.right - 12, clay.rc_card_info.top + 26 };
            SetTextColor(mem_dc, th->text_accent_blue);
            SelectObject(mem_dc, g_ui_state.font_primary_bold);
            DrawTextA(mem_dc, "SOFTWARE INFORMATION", -1, &rc_card_title, DT_SINGLELINE | DT_LEFT | DT_TOP | DT_NOPREFIX);

            int sep_y = clay.rc_card_info.top + 28;
            HPEN sep_pen = CreatePen(PS_SOLID, 1, card_bd);
            HPEN old_sp = (HPEN)SelectObject(mem_dc, sep_pen);
            MoveToEx(mem_dc, clay.rc_card_info.left + 12, sep_y, NULL);
            LineTo(mem_dc, clay.rc_card_info.right - 12, sep_y);
            SelectObject(mem_dc, old_sp);
            DeleteObject(sep_pen);

            /* 7 Aligned Key-Value Rows */
            const struct {
                const char *label;
                const char *val;
            } s_info_rows[7] = {
                { "Author / Creator:",  "Rizky Bayuu (@rizkybayuu)" },
                { "Target Game:",       "PopCap Zuma Deluxe (1.0 / 1.1.0.0)" },
                { "UI Layout Engine:",  "Clay UI by Nic Barker (zlib License)" },
                { "Display & Media:",   (data && data->is_lite) ? "Any W x H Resolution, Dynamic Widescreen UI Layout, 32-bit RGBA" : "Any W x H Resolution, WebP BG & Sprite Decoders, 32-bit RGBA" },
                { "Engine Expansion:",  (data && data->is_lite)
                    ? "8 Active DLLs: zumadllchecker, zumapriolayer (Priority & 33 Affinity Blends), zumacustommap, zumacplxcredit, zumatestingkit, zumadisplay, zumareshandler, zumapathattr.\n(Omitted in Lite: zumaextracolor, zumaextrapath, zumawebpbg, zumawebpsprite)"
                    : "12 Active DLLs: zumadllchecker, zumaextracolor, zumaextrapath, zumapriolayer (Priority & 33 Affinity Blends), zumacustommap, zumacplxcredit, zumatestingkit, zumadisplay, zumareshandler, zumapathattr, zumawebpbg, zumawebpsprite" },
                { "Software License:",  "MIT License (Free & Open Source Software)" },
                { "Copyright:",         "Copyright (c) 2026 Rizky Bayuu. All rights reserved." }
            };

            for (int i = 0; i < 7; ++i) {
                SetTextColor(mem_dc, th->text_secondary);
                SelectObject(mem_dc, g_ui_state.font_primary_bold);
                if (i == 4) {
                    DrawTextA(mem_dc, s_info_rows[i].label, -1, &clay.rc_info_row_lbl[i], DT_SINGLELINE | DT_LEFT | DT_TOP | DT_NOPREFIX | DT_NOCLIP);
                } else {
                    DrawTextA(mem_dc, s_info_rows[i].label, -1, &clay.rc_info_row_lbl[i], DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX | DT_NOCLIP);
                }

                SetTextColor(mem_dc, th->text_primary);
                SelectObject(mem_dc, g_ui_state.font_primary_regular);
                if (i == 4) {
                    DrawTextA(mem_dc, s_info_rows[i].val, -1, &clay.rc_info_row_val[i], DT_WORDBREAK | DT_LEFT | DT_TOP | DT_NOPREFIX);
                } else {
                    DrawTextA(mem_dc, s_info_rows[i].val, -1, &clay.rc_info_row_val[i], DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX | DT_NOCLIP);
                }
            }

            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem_dc, 0, 0, SRCCOPY);
            SelectObject(mem_dc, old_bm);
            DeleteObject(mem_bm);
            DeleteDC(mem_dc);

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_DRAWITEM: {
            LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lParam;
            if (dis->CtlType == ODT_BUTTON) {
                bool is_pressed = (dis->itemState & ODS_SELECTED) != 0;
                int cid = dis->CtlID;

                COLORREF bg_col;
                COLORREF text_col;
                COLORREF border_col;
                HFONT font_to_use = g_ui_state.font_primary_bold;

                if (cid == ID_ABOUT_BTN_BUY_COFFEE) {
                    /* Amber / Warm golden highlight (Theme Adaptive) */
                    if (is_dark) {
                        bg_col = is_pressed ? RGB(210, 130, 10) : RGB(235, 155, 15);
                        text_col = RGB(12, 15, 20); /* High-contrast dark text on bright golden amber */
                        border_col = RGB(200, 120, 10);
                    } else {
                        bg_col = is_pressed ? RGB(180, 105, 5) : RGB(215, 130, 10);
                        text_col = RGB(255, 255, 255); /* Crisp white text on dark golden amber */
                        border_col = RGB(160, 90, 5);
                    }
                } else if (cid == ID_ABOUT_BTN_CHECK_UPDATES) {
                    /* Blue accent button (Theme Adaptive) */
                    if (is_dark) {
                        bg_col = is_pressed ? RGB(72, 145, 210) : th->text_accent_blue;
                        text_col = RGB(12, 15, 20); /* High-contrast dark text on bright pastel sky blue */
                        border_col = th->text_accent_blue;
                    } else {
                        bg_col = is_pressed ? RGB(18, 70, 140) : th->text_accent_blue;
                        text_col = RGB(255, 255, 255); /* Crisp white text on dark navy blue */
                        border_col = th->text_accent_blue;
                    }
                } else if (cid == ID_ABOUT_BTN_GITHUB) {
                    /* Standard framed button */
                    bg_col = is_pressed ? th->btn_bg_pressed : th->btn_bg;
                    text_col = th->btn_text;
                    border_col = th->btn_border;
                } else {
                    /* Close button */
                    bg_col = is_pressed ? th->btn_bg_pressed : th->btn_bg;
                    text_col = th->btn_text;
                    border_col = th->btn_border;
                    font_to_use = g_ui_state.font_primary_regular;
                }

                HBRUSH bg_brush = CreateSolidBrush(bg_col);
                FillRect(dis->hDC, &dis->rcItem, bg_brush);
                DeleteObject(bg_brush);

                HPEN pen = CreatePen(PS_SOLID, 1, border_col);
                HPEN old_pen = (HPEN)SelectObject(dis->hDC, pen);
                SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
                Rectangle(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom);
                SelectObject(dis->hDC, old_pen);
                DeleteObject(pen);

                char text[64] = {0};
                GetWindowTextA(dis->hwndItem, text, sizeof(text));

                SetBkMode(dis->hDC, TRANSPARENT);
                SetTextColor(dis->hDC, text_col);
                SelectObject(dis->hDC, font_to_use ? font_to_use : (HFONT)GetStockObject(DEFAULT_GUI_FONT));

                RECT rc_t = dis->rcItem;
                if (is_pressed) { rc_t.left += 1; rc_t.top += 1; }
                DrawTextA(dis->hDC, text, -1, &rc_t, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
                return TRUE;
            }
            break;
        }

        case WM_KEYDOWN: {
            if (wParam == VK_ESCAPE) {
                if (data) data->is_done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }

        case WM_COMMAND: {
            int cmd = LOWORD(wParam);
            if (cmd == ID_ABOUT_BTN_CHECK_UPDATES) {
                if (s_update_check_busy != 0) return 0;
                s_about_btn_check_hwnd = data ? data->hwnd_btn_check : NULL;
                if (s_about_btn_check_hwnd && IsWindow(s_about_btn_check_hwnd)) {
                    SetWindowTextA(s_about_btn_check_hwnd, "Checking...");
                    EnableWindow(s_about_btn_check_hwnd, FALSE);
                    InvalidateRect(s_about_btn_check_hwnd, NULL, TRUE);
                }
                zc_trigger_update_check(hwnd, true);
                return 0;
            } else if (cmd == ID_ABOUT_BTN_BUY_COFFEE) {
                zc_open_kofi(hwnd);
                return 0;
            } else if (cmd == ID_ABOUT_BTN_GITHUB) {
                zc_open_github(hwnd, data ? data->is_lite : false);
                return 0;
            } else if (cmd == ID_ABOUT_BTN_CLOSE || cmd == IDCANCEL || cmd == IDOK) {
                if (data) data->is_done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }

        case WM_CLOSE: {
            if (data) data->is_done = true;
            DestroyWindow(hwnd);
            return 0;
        }

        case WM_DESTROY: {
            if (s_about_btn_check_hwnd == (data ? data->hwnd_btn_check : NULL)) {
                s_about_btn_check_hwnd = NULL;
            }
            s_update_check_busy = 0;
            break;
        }
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

void zc_show_about_dialog(HWND parent_hwnd, bool is_lite) {
    HINSTANCE hinst = GetModuleHandle(NULL);
    static bool s_about_registered = false;
    if (!s_about_registered) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof(wc));
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = AboutModalWndProc;
        wc.hInstance = hinst;
        wc.lpszClassName = "ZCAboutModal";
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        RegisterClassA(&wc);
        s_about_registered = true;
    }

    ZCClayAboutLayout clay_calc;
    zc_clay_layout_about(560, 0, &clay_calc);
    int dlg_w = clay_calc.dialog_width;
    int dlg_h = clay_calc.dialog_height;

    RECT rc_dlg = { 0, 0, dlg_w, dlg_h };
    AdjustWindowRectEx(&rc_dlg, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    int final_w = rc_dlg.right - rc_dlg.left;
    int final_h = rc_dlg.bottom - rc_dlg.top;

    RECT rc_parent = {0};
    if (parent_hwnd && IsWindow(parent_hwnd)) {
        GetWindowRect(parent_hwnd, &rc_parent);
    } else {
        GetWindowRect(GetDesktopWindow(), &rc_parent);
    }

    int cx = rc_parent.left + ((rc_parent.right - rc_parent.left) - final_w) / 2;
    int cy = rc_parent.top + ((rc_parent.bottom - rc_parent.top) - final_h) / 2;

    AboutModalData data;
    memset(&data, 0, sizeof(data));
    data.is_lite = is_lite;

    HWND hwnd_owner = (parent_hwnd && IsWindow(parent_hwnd)) ? parent_hwnd : g_ui_state.hwnd;
    BOOL parent_was_enabled = TRUE;
    if (hwnd_owner && IsWindow(hwnd_owner)) {
        parent_was_enabled = IsWindowEnabled(hwnd_owner);
        if (parent_was_enabled) EnableWindow(hwnd_owner, FALSE);
    }

    HWND hdlg = CreateWindowExA(
        WS_EX_DLGMODALFRAME, "ZCAboutModal", is_lite ? "About ZuCompleluxe Lite" : "About ZuCompleluxe",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        cx, cy, final_w, final_h, hwnd_owner, NULL, hinst, &data
    );

    update_window_theme_attributes(hdlg, g_ui_state.theme == ZC_THEME_DARK);

    MSG msg;
    while (!data.is_done && IsWindow(hdlg) && GetMessageA(&msg, NULL, 0, 0)) {
        if (!IsDialogMessageA(hdlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    if (hwnd_owner && IsWindow(hwnd_owner)) {
        if (parent_was_enabled) EnableWindow(hwnd_owner, TRUE);
        SetForegroundWindow(hwnd_owner);
        SetFocus(hwnd_owner);
    }
}

void zc_open_kofi(HWND hwnd) {
    ShellExecuteA(hwnd, "open", ZC_KOFI_URL, NULL, NULL, SW_SHOWNORMAL);
}

void zc_open_github(HWND hwnd, bool is_lite) {
    const char *url = is_lite ? ZC_GITHUB_REPO_LITE_URL : ZC_GITHUB_REPO_FULL_URL;
    ShellExecuteA(hwnd, "open", url, NULL, NULL, SW_SHOWNORMAL);
}

/* ========================================================================= */
/* GitHub Account Connection Modal (OAuth Device Flow + Local Git Session)   */
/* ========================================================================= */
#define ID_GH_BTN_PRIMARY   4051
#define ID_GH_BTN_SECONDARY 4052
#define ID_GH_BTN_CLOSE     4053

typedef enum {
    GH_UI_IDLE = 0,
    GH_UI_DEVICE_WAIT = 1,
    GH_UI_BUSY = 2,
    GH_UI_CONNECTED = 3
} zc_gh_ui_mode_t;

typedef struct {
    volatile LONG ref_cnt;
    volatile LONG cancelled;
    volatile LONG worker_id;
    CRITICAL_SECTION lock;
    HWND hwnd;
    zc_gh_ui_mode_t mode;
    bool authenticated;
    bool session_changed;
    bool repo_checked;
    bool repo_accessible;
    DWORD repo_status;
    bool is_done;
    char username[64];
    char user_code[32];
    char verification_uri[128];
    char status_line[256];
    char detail_line[512];
    HWND btn_primary;
    HWND btn_secondary;
    HWND btn_close;
} ZCGHAuthState;

static void gh_state_release(ZCGHAuthState *st) {
    if (!st) return;
    if (InterlockedDecrement(&st->ref_cnt) == 0) {
        DeleteCriticalSection(&st->lock);
        SecureZeroMemory(st, sizeof(*st));
        free(st);
    }
}

static void gh_copy_to_clipboard(HWND owner, const char *txt) {
    if (!txt || !txt[0]) return;
    size_t len = strlen(txt);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, len + 1);
    if (!hMem) return;
    void *ptr = GlobalLock(hMem);
    if (ptr) {
        memcpy(ptr, txt, len + 1);
        GlobalUnlock(hMem);
    }
    if (OpenClipboard(owner)) {
        EmptyClipboard();
        if (!SetClipboardData(CF_TEXT, hMem)) {
            GlobalFree(hMem);
        }
        CloseClipboard();
    } else {
        GlobalFree(hMem);
    }
}

static bool gh_verify_token_and_repo(
    const char *token,
    char *out_login, size_t login_sz,
    bool *out_repo_ok, DWORD *out_repo_status,
    DWORD *out_user_status
) {
    if (out_login && login_sz > 0) out_login[0] = '\0';
    if (out_repo_ok) *out_repo_ok = false;
    if (out_repo_status) *out_repo_status = 0;
    if (out_user_status) *out_user_status = 0;
    if (!token || !token[0]) return false;

    char hdrs[512];
    snprintf(hdrs, sizeof(hdrs),
             "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
             "Accept: application/vnd.github.v3+json\r\n"
             "Authorization: Bearer %s\r\n",
             token);

    DWORD u_status = 0;
    char *u_body = NULL;
    bool ok = zc_http_exchange("GET", "https://api.github.com/user", hdrs, NULL, 0,
                               &u_status, NULL, 0, &u_body, NULL);
    if (out_user_status) *out_user_status = u_status;

    bool user_ok = false;
    if (ok && u_status == 200 && u_body) {
        user_ok = extract_json_value(u_body, "login", out_login, login_sz, false);
    }
    if (u_body) {
        SecureZeroMemory(u_body, strlen(u_body));
        free(u_body);
    }

    if (user_ok) {
        DWORD r_status = 0;
        char *r_body = NULL;
        bool r_ex = zc_http_exchange("GET", "https://api.github.com/repos/rizkybayuu/ZuCompleluxe", hdrs, NULL, 0,
                                     &r_status, NULL, 0, &r_body, NULL);
        if (r_body) free(r_body);
        if (out_repo_status) *out_repo_status = r_status;
        if (out_repo_ok) *out_repo_ok = (r_ex && r_status == 200);
    }

    SecureZeroMemory(hdrs, sizeof(hdrs));
    return user_ok;
}

static void gh_post_ui_refresh(ZCGHAuthState *st) {
    HWND h = st ? st->hwnd : NULL;
    if (h && IsWindow(h)) {
        PostMessageA(h, WM_APP_GH_AUTH_EVENT, 0, 0);
    }
}

static bool gh_run_git_cancelable(
    const char *cmdline_ro,
    const char *stdin_data,
    ZCGHAuthState *st,
    LONG my_id,
    DWORD timeout_ms,
    char *out_buf, size_t out_sz,
    DWORD *out_exit_code,
    bool *out_not_found,
    bool *out_cancelled
) {
    if (out_buf && out_sz > 0) out_buf[0] = '\0';
    if (out_exit_code) *out_exit_code = (DWORD)-1;
    if (out_not_found) *out_not_found = false;
    if (out_cancelled) *out_cancelled = false;

    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hInRead = NULL, hInWrite = NULL;
    HANDLE hOutRead = NULL, hOutWrite = NULL;
    if (!CreatePipe(&hInRead, &hInWrite, &sa, 0) || !CreatePipe(&hOutRead, &hOutWrite, &sa, 0)) {
        if (hInRead) CloseHandle(hInRead);
        if (hInWrite) CloseHandle(hInWrite);
        if (hOutRead) CloseHandle(hOutRead);
        if (hOutWrite) CloseHandle(hOutWrite);
        return false;
    }

    SetHandleInformation(hInWrite, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(hOutRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = hInRead;
    si.hStdOutput = hOutWrite;
    si.hStdError = hOutWrite;

    char cmdline[512];
    snprintf(cmdline, sizeof(cmdline), "%s", cmdline_ro);

    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    BOOL started = CreateProcessA(NULL, cmdline, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    DWORD create_err = GetLastError();

    CloseHandle(hInRead);
    CloseHandle(hOutWrite);

    if (!started) {
        CloseHandle(hInWrite);
        CloseHandle(hOutRead);
        if (out_not_found && (create_err == ERROR_FILE_NOT_FOUND || create_err == ERROR_PATH_NOT_FOUND)) {
            *out_not_found = true;
        }
        return false;
    }

    HANDLE hJob = CreateJobObjectA(NULL, NULL);
    if (hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli;
        memset(&jeli, 0, sizeof(jeli));
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
        if (!AssignProcessToJobObject(hJob, pi.hProcess)) {
            CloseHandle(hJob);
            hJob = NULL;
        }
    }

    if (stdin_data && stdin_data[0]) {
        DWORD written = 0;
        WriteFile(hInWrite, stdin_data, (DWORD)strlen(stdin_data), &written, NULL);
    }
    CloseHandle(hInWrite);

    size_t total = 0;
    DWORD start_tick = GetTickCount();
    bool cancelled = false;
    bool timed_out = false;

    for (;;) {
        DWORD avail = 0;
        while (PeekNamedPipe(hOutRead, NULL, 0, NULL, &avail, NULL) && avail > 0) {
            char tmp[512];
            DWORD to_read = (avail < sizeof(tmp)) ? avail : (DWORD)sizeof(tmp);
            DWORD br = 0;
            if (!ReadFile(hOutRead, tmp, to_read, &br, NULL) || br == 0) break;
            if (out_buf && out_sz > 1 && total + 1 < out_sz) {
                size_t copy_n = (br < (out_sz - 1 - total)) ? br : (out_sz - 1 - total);
                memcpy(out_buf + total, tmp, copy_n);
                total += copy_n;
                out_buf[total] = '\0';
            }
            SecureZeroMemory(tmp, sizeof(tmp));
        }

        DWORD wr = WaitForSingleObject(pi.hProcess, 150);
        if (wr == WAIT_OBJECT_0) {
            /* Drain any final pipe bytes after process exit */
            for (;;) {
                avail = 0;
                if (!PeekNamedPipe(hOutRead, NULL, 0, NULL, &avail, NULL) || avail == 0) break;
                char tmp[512];
                DWORD to_read = (avail < sizeof(tmp)) ? avail : (DWORD)sizeof(tmp);
                DWORD br = 0;
                if (!ReadFile(hOutRead, tmp, to_read, &br, NULL) || br == 0) break;
                if (out_buf && out_sz > 1 && total + 1 < out_sz) {
                    size_t copy_n = (br < (out_sz - 1 - total)) ? br : (out_sz - 1 - total);
                    memcpy(out_buf + total, tmp, copy_n);
                    total += copy_n;
                    out_buf[total] = '\0';
                }
                SecureZeroMemory(tmp, sizeof(tmp));
            }
            break;
        }

        if (st && (st->cancelled || st->worker_id != my_id)) {
            cancelled = true;
            break;
        }
        if (timeout_ms > 0 && (GetTickCount() - start_tick) >= timeout_ms) {
            timed_out = true;
            break;
        }
    }

    if (cancelled || timed_out) {
        if (hJob) TerminateJobObject(hJob, 1);
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 1000);
    }

    DWORD exit_code = (DWORD)-1;
    if (!cancelled && !timed_out) {
        GetExitCodeProcess(pi.hProcess, &exit_code);
    }

    CloseHandle(hOutRead);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (hJob) CloseHandle(hJob);

    if (out_exit_code) *out_exit_code = exit_code;
    if (out_cancelled) *out_cancelled = cancelled;
    return (!cancelled && !timed_out);
}

static bool gh_parse_git_cred_output(
    char *buf,
    char *out_user, size_t user_sz,
    char *out_token, size_t tok_sz
) {
    if (out_user && user_sz > 0) out_user[0] = '\0';
    if (out_token && tok_sz > 0) out_token[0] = '\0';
    bool found_tok = false;
    char *line = buf;
    while (line && *line) {
        char *next = strchr(line, '\n');
        if (next) *next++ = '\0';
        size_t llen = strlen(line);
        while (llen > 0 && (line[llen - 1] == '\r' || line[llen - 1] == ' ' || line[llen - 1] == '\t')) {
            line[--llen] = '\0';
        }
        if (strncmp(line, "username=", 9) == 0 && line[9] != '\0' && out_user && user_sz > 0) {
            snprintf(out_user, user_sz, "%s", line + 9);
        } else if (strncmp(line, "password=", 9) == 0 && line[9] != '\0' && out_token && tok_sz > 0) {
            snprintf(out_token, tok_sz, "%s", line + 9);
            found_tok = true;
        }
        line = next;
    }
    return found_tok;
}

static bool gh_read_git_credential(
    bool interactive,
    ZCGHAuthState *st, LONG my_id,
    char *out_user, size_t user_sz,
    char *out_token, size_t tok_sz,
    char *out_err, size_t err_sz,
    bool *out_not_found,
    bool *out_cancelled
) {
    if (out_user && user_sz > 0) out_user[0] = '\0';
    if (out_token && tok_sz > 0) out_token[0] = '\0';
    if (out_err && err_sz > 0) out_err[0] = '\0';
    if (out_not_found) *out_not_found = false;
    if (out_cancelled) *out_cancelled = false;

    const char *cmd = interactive
        ? "git -c credential.interactive=always credential fill"
        : "git -c credential.interactive=never credential fill";
    char buf[4096];
    DWORD exit_code = (DWORD)-1;
    bool not_found = false, cancelled = false;
    bool ok = gh_run_git_cancelable(cmd, "protocol=https\nhost=github.com\n\n",
                                    st, my_id, interactive ? 180000UL : 8000UL,
                                    buf, sizeof(buf), &exit_code, &not_found, &cancelled);
    if (out_not_found) *out_not_found = not_found;
    if (out_cancelled) *out_cancelled = cancelled;

    if (not_found) {
        SecureZeroMemory(buf, sizeof(buf));
        if (out_err) snprintf(out_err, err_sz, "Git CLI is not installed or not in PATH.");
        return false;
    }
    if (cancelled) {
        SecureZeroMemory(buf, sizeof(buf));
        if (out_err) snprintf(out_err, err_sz, "GitHub sign-in was cancelled.");
        return false;
    }

    bool found = (ok && gh_parse_git_cred_output(buf, out_user, user_sz, out_token, tok_sz));
    if (!found && out_err) {
        size_t blen = strlen(buf);
        while (blen > 0 && (buf[blen - 1] == '\r' || buf[blen - 1] == '\n' || buf[blen - 1] == ' ')) {
            buf[--blen] = '\0';
        }
        if (interactive && buf[0]) {
            snprintf(out_err, err_sz, "Git Credential Manager could not complete sign-in (%s).", buf);
        } else {
            snprintf(out_err, err_sz, interactive
                     ? "GitHub browser sign-in did not return an account token."
                     : "No cached GitHub session found in local Git Credential Manager.");
        }
    }
    SecureZeroMemory(buf, sizeof(buf));
    return found;
}

static void gh_reject_git_credential(const char *username, const char *password) {
    if (!password || !password[0]) return;
    char req[1024];
    if (username && username[0]) {
        snprintf(req, sizeof(req), "protocol=https\nhost=github.com\nusername=%s\npassword=%s\n\n", username, password);
    } else {
        snprintf(req, sizeof(req), "protocol=https\nhost=github.com\npassword=%s\n\n", password);
    }
    DWORD exit_code = 0;
    gh_run_git_cancelable("git credential reject", req, NULL, 0, 5000UL, NULL, 0, &exit_code, NULL, NULL);
    SecureZeroMemory(req, sizeof(req));
}

static void gh_commit_verified_session(
    ZCGHAuthState *st, LONG my_id,
    const char *login, const char *token,
    bool repo_ok, DWORD repo_st,
    const char *status_fmt
) {
    if (!st || st->cancelled || st->worker_id != my_id) return;
    EnterCriticalSection(&st->lock);
    zc_config_set_github_session(login, token);
    st->authenticated = true;
    st->session_changed = true;
    st->repo_checked = true;
    st->repo_accessible = repo_ok;
    st->repo_status = repo_st;
    st->mode = GH_UI_CONNECTED;
    snprintf(st->username, sizeof(st->username), "%s", login);
    snprintf(st->status_line, sizeof(st->status_line), status_fmt, login);
    if (repo_ok) {
        snprintf(st->detail_line, sizeof(st->detail_line),
                 "Beta-tester private repository access verified. Auto-update is now enabled.");
    } else {
        snprintf(st->detail_line, sizeof(st->detail_line),
                 "Signed in as @%s, but this account does not have beta-tester access to the private ZuCompleluxe repository (HTTP %lu). Non-beta-testers should use ZuCompleluxe Lite.",
                 login, (unsigned long)repo_st);
    }
    LeaveCriticalSection(&st->lock);
    gh_post_ui_refresh(st);
}

static DWORD WINAPI gh_local_git_thread(LPVOID lp) {
    ZCGHAuthState *st = (ZCGHAuthState*)lp;
    LONG my_id = st->worker_id;

    char uname[128] = {0}, tok[512] = {0}, err_msg[256] = {0};
    bool not_found = false, cancelled = false;
    bool got = gh_read_git_credential(false, st, my_id, uname, sizeof(uname), tok, sizeof(tok),
                                      err_msg, sizeof(err_msg), &not_found, &cancelled);

    if (!st->cancelled && !cancelled && st->worker_id == my_id) {
        if (!got) {
            EnterCriticalSection(&st->lock);
            st->mode = GH_UI_IDLE;
            snprintf(st->status_line, sizeof(st->status_line), "%s",
                     not_found ? "Git CLI Not Found" : "Local Git Import Unavailable");
            snprintf(st->detail_line, sizeof(st->detail_line), "%s", err_msg);
            LeaveCriticalSection(&st->lock);
            gh_post_ui_refresh(st);
        } else {
            char login[64] = {0};
            bool repo_ok = false;
            DWORD repo_st = 0, user_st = 0;
            bool user_ok = gh_verify_token_and_repo(tok, login, sizeof(login), &repo_ok, &repo_st, &user_st);

            if (!st->cancelled && st->worker_id == my_id) {
                if (user_ok && login[0]) {
                    gh_commit_verified_session(st, my_id, login, tok, repo_ok, repo_st,
                                               "Connected as @%s (Encrypted Cache Saved)");
                } else {
                    EnterCriticalSection(&st->lock);
                    st->mode = GH_UI_IDLE;
                    snprintf(st->status_line, sizeof(st->status_line), "Local Git Session Rejected (HTTP %lu)", (unsigned long)user_st);
                    snprintf(st->detail_line, sizeof(st->detail_line),
                             "Cached local Git credentials could not authenticate with GitHub API. Try 'Sign in via Browser' to authenticate cleanly.");
                    LeaveCriticalSection(&st->lock);
                    gh_post_ui_refresh(st);
                }
            }
        }
    }

    SecureZeroMemory(tok, sizeof(tok));
    gh_state_release(st);
    return 0;
}

static DWORD WINAPI gh_verify_existing_thread(LPVOID lp) {
    ZCGHAuthState *st = (ZCGHAuthState*)lp;
    LONG my_id = st->worker_id;

    char user[64] = {0}, tok[512] = {0};
    bool has = zc_config_get_github_session(user, sizeof(user), tok, sizeof(tok));

    if (!st->cancelled && st->worker_id == my_id) {
        if (!has || !tok[0]) {
            EnterCriticalSection(&st->lock);
            st->authenticated = false;
            st->mode = GH_UI_IDLE;
            st->username[0] = '\0';
            snprintf(st->status_line, sizeof(st->status_line), "Not connected");
            snprintf(st->detail_line, sizeof(st->detail_line), "No saved GitHub session found.");
            LeaveCriticalSection(&st->lock);
            gh_post_ui_refresh(st);
        } else {
            char login[64] = {0};
            bool repo_ok = false;
            DWORD repo_st = 0, user_st = 0;
            bool user_ok = gh_verify_token_and_repo(tok, login, sizeof(login), &repo_ok, &repo_st, &user_st);

            if (!st->cancelled && st->worker_id == my_id) {
                EnterCriticalSection(&st->lock);
                if (user_ok && login[0]) {
                    if (strcmp(login, user) != 0) {
                        zc_config_set_github_session(login, tok);
                    }
                    st->authenticated = true;
                    st->session_changed = true;
                    st->repo_checked = true;
                    st->repo_accessible = repo_ok;
                    st->repo_status = repo_st;
                    st->mode = GH_UI_CONNECTED;
                    snprintf(st->username, sizeof(st->username), "%s", login);
                    snprintf(st->status_line, sizeof(st->status_line), "Connected as @%s", login);
                    if (repo_ok) {
                        snprintf(st->detail_line, sizeof(st->detail_line),
                                 "Beta-tester private repository access verified (HTTP 200).");
                    } else {
                        snprintf(st->detail_line, sizeof(st->detail_line),
                                 "Signed in as @%s, but private repository access returned HTTP %lu. Full Edition requires beta-tester access; non-beta-testers should use ZuCompleluxe Lite.",
                                 login, (unsigned long)repo_st);
                    }
                } else {
                    st->authenticated = false;
                    st->mode = GH_UI_IDLE;
                    zc_config_clear_github_session();
                    st->username[0] = '\0';
                    snprintf(st->status_line, sizeof(st->status_line), "Session Expired (HTTP %lu)", (unsigned long)user_st);
                    snprintf(st->detail_line, sizeof(st->detail_line),
                             "Your cached GitHub session is no longer valid and has been cleared. Please sign in again.");
                }
                LeaveCriticalSection(&st->lock);
                gh_post_ui_refresh(st);
            }
        }
    }

    SecureZeroMemory(tok, sizeof(tok));
    gh_state_release(st);
    return 0;
}

static void gh_run_device_flow(ZCGHAuthState *st, LONG my_id, const char *client_id) {
    char post_body[256];
    snprintf(post_body, sizeof(post_body), "client_id=%s&scope=repo", client_id);
    const char *hdrs = "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                       "Accept: application/json\r\n"
                       "Content-Type: application/x-www-form-urlencoded\r\n";

    DWORD dc_status = 0;
    char *dc_resp = NULL;
    bool dc_ok = zc_http_exchange("POST", "https://github.com/login/device/code", hdrs, post_body, 0,
                                  &dc_status, NULL, 0, &dc_resp, NULL);

    char device_code[256] = {0};
    char user_code[32] = {0};
    char verify_uri[128] = {0};
    int interval = 5;
    int expires_in = 900;

    if (dc_ok && dc_status == 200 && dc_resp) {
        extract_json_value(dc_resp, "device_code", device_code, sizeof(device_code), false);
        extract_json_value(dc_resp, "user_code", user_code, sizeof(user_code), false);
        extract_json_value(dc_resp, "verification_uri", verify_uri, sizeof(verify_uri), false);
        interval = extract_json_int(dc_resp, "interval", 5);
        expires_in = extract_json_int(dc_resp, "expires_in", 900);
        if (interval < 5) interval = 5;
        if (!verify_uri[0]) snprintf(verify_uri, sizeof(verify_uri), "https://github.com/login/device");
    }
    if (dc_resp) free(dc_resp);

    if (!device_code[0] || !user_code[0]) {
        if (!st->cancelled && st->worker_id == my_id) {
            EnterCriticalSection(&st->lock);
            st->mode = GH_UI_IDLE;
            snprintf(st->status_line, sizeof(st->status_line), "GitHub OAuth Error (HTTP %lu)", (unsigned long)dc_status);
            snprintf(st->detail_line, sizeof(st->detail_line),
                     "Could not start GitHub Device Flow. Check internet connectivity and your OAuthClientId.");
            LeaveCriticalSection(&st->lock);
            gh_post_ui_refresh(st);
        }
        return;
    }

    if (!st->cancelled && st->worker_id == my_id) {
        EnterCriticalSection(&st->lock);
        st->mode = GH_UI_DEVICE_WAIT;
        snprintf(st->user_code, sizeof(st->user_code), "%s", user_code);
        snprintf(st->verification_uri, sizeof(st->verification_uri), "%s", verify_uri);
        snprintf(st->status_line, sizeof(st->status_line), "Waiting for Browser Authorization...");
        snprintf(st->detail_line, sizeof(st->detail_line),
                 "Code %s has been copied to your clipboard. Enter it at github.com/login/device in your browser.",
                 user_code);
        LeaveCriticalSection(&st->lock);
        HWND h = st->hwnd;
        if (h && IsWindow(h)) {
            PostMessageA(h, WM_APP_GH_AUTH_EVENT, 1, 0);
        }
    }

    DWORD start_tick = GetTickCount();
    DWORD max_ms = (DWORD)expires_in * 1000UL;
    while (!st->cancelled && st->worker_id == my_id && (GetTickCount() - start_tick) < max_ms) {
        int steps = (interval * 1000) / 200;
        for (int s = 0; s < steps; ++s) {
            if (st->cancelled || st->worker_id != my_id) break;
            Sleep(200);
        }
        if (st->cancelled || st->worker_id != my_id) break;

        char poll_body[512];
        snprintf(poll_body, sizeof(poll_body),
                 "client_id=%s&device_code=%s&grant_type=urn:ietf:params:oauth:grant-type:device_code",
                 client_id, device_code);

        DWORD tok_status = 0;
        char *tok_resp = NULL;
        bool tok_ex = zc_http_exchange("POST", "https://github.com/login/oauth/access_token", hdrs, poll_body, 0,
                                       &tok_status, NULL, 0, &tok_resp, NULL);
        if (tok_ex && tok_resp) {
            char access_tok[512] = {0};
            char err_code[64] = {0};
            if (extract_json_value(tok_resp, "access_token", access_tok, sizeof(access_tok), false) && access_tok[0]) {
                SecureZeroMemory(tok_resp, strlen(tok_resp));
                free(tok_resp);

                char login[64] = {0};
                bool repo_ok = false;
                DWORD repo_st = 0, user_st = 0;
                bool user_ok = gh_verify_token_and_repo(access_tok, login, sizeof(login), &repo_ok, &repo_st, &user_st);

                if (!st->cancelled && st->worker_id == my_id) {
                    if (user_ok && login[0]) {
                        gh_commit_verified_session(st, my_id, login, access_tok, repo_ok, repo_st,
                                                   "Connected as @%s (Encrypted Cache Saved)");
                    } else {
                        EnterCriticalSection(&st->lock);
                        st->mode = GH_UI_IDLE;
                        snprintf(st->status_line, sizeof(st->status_line), "GitHub Verification Failed (HTTP %lu)", (unsigned long)user_st);
                        snprintf(st->detail_line, sizeof(st->detail_line), "Could not retrieve authenticated user profile.");
                        LeaveCriticalSection(&st->lock);
                        gh_post_ui_refresh(st);
                    }
                }
                SecureZeroMemory(access_tok, sizeof(access_tok));
                return;
            } else if (extract_json_value(tok_resp, "error", err_code, sizeof(err_code), false)) {
                free(tok_resp);
                if (strcmp(err_code, "authorization_pending") == 0) {
                    continue;
                } else if (strcmp(err_code, "slow_down") == 0) {
                    interval += 5;
                    continue;
                } else {
                    if (!st->cancelled && st->worker_id == my_id) {
                        EnterCriticalSection(&st->lock);
                        st->mode = GH_UI_IDLE;
                        snprintf(st->status_line, sizeof(st->status_line), "GitHub Sign-In Cancelled (%s)", err_code);
                        snprintf(st->detail_line, sizeof(st->detail_line), "Authorization did not complete. Please try again.");
                        LeaveCriticalSection(&st->lock);
                        gh_post_ui_refresh(st);
                    }
                    return;
                }
            }
            free(tok_resp);
        }
    }

    if (!st->cancelled && st->worker_id == my_id) {
        EnterCriticalSection(&st->lock);
        st->mode = GH_UI_IDLE;
        snprintf(st->status_line, sizeof(st->status_line), "Authorization Timed Out");
        snprintf(st->detail_line, sizeof(st->detail_line), "Device code expired before sign-in finished. Please try again.");
        LeaveCriticalSection(&st->lock);
        gh_post_ui_refresh(st);
    }
}

static DWORD WINAPI gh_browser_login_thread(LPVOID lp) {
    ZCGHAuthState *st = (ZCGHAuthState*)lp;
    LONG my_id = st->worker_id;

    char client_id[128] = {0};
    if (zc_config_get_oauth_client_id(client_id, sizeof(client_id)) && client_id[0]) {
        gh_run_device_flow(st, my_id, client_id);
        gh_state_release(st);
        return 0;
    }

    /* Zero-config browser sign-in via Git Credential Manager (official GitHub OAuth app) */
    if (!st->cancelled && st->worker_id == my_id) {
        EnterCriticalSection(&st->lock);
        snprintf(st->status_line, sizeof(st->status_line), "Waiting for GitHub Browser Sign-In...");
        snprintf(st->detail_line, sizeof(st->detail_line),
                 "A browser tab is opening via Git Credential Manager. Sign in on GitHub, authorize access, and return here.");
        LeaveCriticalSection(&st->lock);
        gh_post_ui_refresh(st);
    }

    char gcm_out[2048] = {0};
    DWORD gcm_exit = (DWORD)-1;
    bool not_found = false, cancelled = false;
    bool ran = gh_run_git_cancelable("git credential-manager github login --browser --force",
                                     NULL, st, my_id, 180000UL,
                                     gcm_out, sizeof(gcm_out), &gcm_exit, &not_found, &cancelled);

    if (st->cancelled || cancelled || st->worker_id != my_id) {
        gh_state_release(st);
        return 0;
    }

    if (not_found) {
        EnterCriticalSection(&st->lock);
        st->mode = GH_UI_IDLE;
        snprintf(st->status_line, sizeof(st->status_line), "Git Credential Manager Not Found");
        snprintf(st->detail_line, sizeof(st->detail_line),
                 "Automatic browser sign-in requires Git for Windows (Git Credential Manager) OR a custom OAuthClientId in properties/zucomplexconf.inf.");
        LeaveCriticalSection(&st->lock);
        gh_post_ui_refresh(st);
        gh_state_release(st);
        return 0;
    }

    char uname[128] = {0}, tok[512] = {0}, err_msg[256] = {0};
    bool got = false;
    bool legacy_fallback = (!ran || gcm_exit != 0) &&
                           (strstr(gcm_out, "is not a git command") != NULL ||
                            strstr(gcm_out, "unknown option") != NULL ||
                            strstr(gcm_out, "Unknown option") != NULL);

    if (ran && gcm_exit == 0) {
        got = gh_read_git_credential(false, st, my_id, uname, sizeof(uname), tok, sizeof(tok),
                                     err_msg, sizeof(err_msg), &not_found, &cancelled);
        if (!got && !cancelled && !st->cancelled && st->worker_id == my_id) {
            got = gh_read_git_credential(true, st, my_id, uname, sizeof(uname), tok, sizeof(tok),
                                         err_msg, sizeof(err_msg), &not_found, &cancelled);
        }
    } else if (legacy_fallback) {
        got = gh_read_git_credential(true, st, my_id, uname, sizeof(uname), tok, sizeof(tok),
                                     err_msg, sizeof(err_msg), &not_found, &cancelled);
    } else {
        size_t gl = strlen(gcm_out);
        while (gl > 0 && (gcm_out[gl - 1] == '\r' || gcm_out[gl - 1] == '\n' || gcm_out[gl - 1] == ' ')) {
            gcm_out[--gl] = '\0';
        }
        EnterCriticalSection(&st->lock);
        st->mode = GH_UI_IDLE;
        snprintf(st->status_line, sizeof(st->status_line), "GitHub Browser Sign-In Incomplete");
        snprintf(st->detail_line, sizeof(st->detail_line), "%s",
                 gcm_out[0] ? gcm_out : "Browser authorization did not complete or was cancelled.");
        LeaveCriticalSection(&st->lock);
        gh_post_ui_refresh(st);
        gh_state_release(st);
        return 0;
    }

    if (st->cancelled || cancelled || st->worker_id != my_id) {
        SecureZeroMemory(tok, sizeof(tok));
        gh_state_release(st);
        return 0;
    }

    if (!got) {
        EnterCriticalSection(&st->lock);
        st->mode = GH_UI_IDLE;
        snprintf(st->status_line, sizeof(st->status_line), "Browser Sign-In Unavailable");
        snprintf(st->detail_line, sizeof(st->detail_line), "%s", err_msg[0] ? err_msg : "Could not read GitHub session.");
        LeaveCriticalSection(&st->lock);
        gh_post_ui_refresh(st);
        gh_state_release(st);
        return 0;
    }

    char login[64] = {0};
    bool repo_ok = false;
    DWORD repo_st = 0, user_st = 0;
    bool user_ok = gh_verify_token_and_repo(tok, login, sizeof(login), &repo_ok, &repo_st, &user_st);

    if (!user_ok && user_st == 401 && !st->cancelled && st->worker_id == my_id) {
        /* Reject stale token and trigger fresh interactive browser prompt once */
        gh_reject_git_credential(uname, tok);
        SecureZeroMemory(tok, sizeof(tok));
        uname[0] = '\0';
        if (gh_read_git_credential(true, st, my_id, uname, sizeof(uname), tok, sizeof(tok),
                                   err_msg, sizeof(err_msg), &not_found, &cancelled) &&
            !st->cancelled && !cancelled && st->worker_id == my_id) {
            user_ok = gh_verify_token_and_repo(tok, login, sizeof(login), &repo_ok, &repo_st, &user_st);
        }
    }

    if (!st->cancelled && !cancelled && st->worker_id == my_id) {
        if (user_ok && login[0]) {
            gh_commit_verified_session(st, my_id, login, tok, repo_ok, repo_st,
                                       "Connected as @%s (Encrypted Cache Saved)");
        } else {
            EnterCriticalSection(&st->lock);
            st->mode = GH_UI_IDLE;
            snprintf(st->status_line, sizeof(st->status_line), "GitHub Verification Failed (HTTP %lu)", (unsigned long)user_st);
            snprintf(st->detail_line, sizeof(st->detail_line),
                     "GitHub API did not accept the token from Git Credential Manager. Please try again.");
            LeaveCriticalSection(&st->lock);
            gh_post_ui_refresh(st);
        }
    }

    SecureZeroMemory(tok, sizeof(tok));
    gh_state_release(st);
    return 0;
}

static void gh_sync_buttons(ZCGHAuthState *st) {
    if (!st || !st->hwnd || !IsWindow(st->hwnd)) return;
    EnterCriticalSection(&st->lock);
    zc_gh_ui_mode_t m = st->mode;
    bool has_code = (st->user_code[0] != '\0');
    LeaveCriticalSection(&st->lock);

    bool show_code = (m == GH_UI_DEVICE_WAIT && has_code);
    ZCClayGitHubConnectLayout clay;
    if (zc_clay_layout_github_connect(540, show_code, 84, &clay) && clay.dialog_height > 0) {
        RECT cur_rc = {0};
        GetClientRect(st->hwnd, &cur_rc);
        if ((cur_rc.right - cur_rc.left) != clay.dialog_width ||
            (cur_rc.bottom - cur_rc.top) != clay.dialog_height) {
            RECT wr = { 0, 0, clay.dialog_width, clay.dialog_height };
            AdjustWindowRectEx(&wr, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
            SetWindowPos(st->hwnd, NULL, 0, 0, wr.right - wr.left, wr.bottom - wr.top,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (st->btn_primary && IsWindow(st->btn_primary)) {
            SetWindowPos(st->btn_primary, NULL, clay.rc_btn_primary.left, clay.rc_btn_primary.top,
                         clay.rc_btn_primary.right - clay.rc_btn_primary.left,
                         clay.rc_btn_primary.bottom - clay.rc_btn_primary.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (st->btn_secondary && IsWindow(st->btn_secondary)) {
            SetWindowPos(st->btn_secondary, NULL, clay.rc_btn_secondary.left, clay.rc_btn_secondary.top,
                         clay.rc_btn_secondary.right - clay.rc_btn_secondary.left,
                         clay.rc_btn_secondary.bottom - clay.rc_btn_secondary.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (st->btn_close && IsWindow(st->btn_close)) {
            SetWindowPos(st->btn_close, NULL, clay.rc_btn_close.left, clay.rc_btn_close.top,
                         clay.rc_btn_close.right - clay.rc_btn_close.left,
                         clay.rc_btn_close.bottom - clay.rc_btn_close.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    if (m == GH_UI_IDLE) {
        SetWindowTextA(st->btn_primary, "Sign in via Browser");
        SetWindowTextA(st->btn_secondary, "Use Local Git Session");
        SetWindowTextA(st->btn_close, "Close");
        EnableWindow(st->btn_primary, TRUE);
        EnableWindow(st->btn_secondary, TRUE);
        ShowWindow(st->btn_primary, SW_SHOW);
        ShowWindow(st->btn_secondary, SW_SHOW);
    } else if (m == GH_UI_DEVICE_WAIT) {
        SetWindowTextA(st->btn_primary, "Open Browser Login");
        SetWindowTextA(st->btn_secondary, "Copy Code");
        SetWindowTextA(st->btn_close, "Cancel");
        EnableWindow(st->btn_primary, TRUE);
        EnableWindow(st->btn_secondary, TRUE);
        ShowWindow(st->btn_primary, SW_SHOW);
        ShowWindow(st->btn_secondary, SW_SHOW);
    } else if (m == GH_UI_BUSY) {
        SetWindowTextA(st->btn_primary, "Working...");
        SetWindowTextA(st->btn_close, "Cancel");
        EnableWindow(st->btn_primary, FALSE);
        EnableWindow(st->btn_secondary, FALSE);
        ShowWindow(st->btn_primary, SW_SHOW);
        ShowWindow(st->btn_secondary, SW_SHOW);
    } else {
        SetWindowTextA(st->btn_primary, "Verify Access");
        SetWindowTextA(st->btn_secondary, "Disconnect");
        SetWindowTextA(st->btn_close, "Close");
        EnableWindow(st->btn_primary, TRUE);
        EnableWindow(st->btn_secondary, TRUE);
        ShowWindow(st->btn_primary, SW_SHOW);
        ShowWindow(st->btn_secondary, SW_SHOW);
    }
    InvalidateRect(st->hwnd, NULL, FALSE);
}

static void gh_launch_worker(ZCGHAuthState *st, LPTHREAD_START_ROUTINE proc) {
    InterlockedIncrement(&st->worker_id);
    InterlockedIncrement(&st->ref_cnt);
    HANDLE h = CreateThread(NULL, 0, proc, st, 0, NULL);
    if (h) {
        CloseHandle(h);
    } else {
        gh_state_release(st);
    }
}

static LRESULT CALLBACK GitHubConnectModalProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    ZCGHAuthState *st = (ZCGHAuthState*)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    const zc_theme_colors_t *th = zc_get_theme();
    bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);

    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTA *cs = (CREATESTRUCTA*)lParam;
            st = (ZCGHAuthState*)cs->lpCreateParams;
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)st);
            if (!st) return 0;
            st->hwnd = hwnd;

            HINSTANCE hinst = cs->hInstance;
            st->btn_primary = CreateWindowA("BUTTON", "Sign in via Browser",
                                            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                                            0, 0, 178, 30, hwnd, (HMENU)(UINT_PTR)ID_GH_BTN_PRIMARY, hinst, NULL);
            st->btn_secondary = CreateWindowA("BUTTON", "Use Local Git Session",
                                              WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                                              0, 0, 178, 30, hwnd, (HMENU)(UINT_PTR)ID_GH_BTN_SECONDARY, hinst, NULL);
            st->btn_close = CreateWindowA("BUTTON", "Close",
                                          WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                                          0, 0, 96, 30, hwnd, (HMENU)(UINT_PTR)ID_GH_BTN_CLOSE, hinst, NULL);
            gh_sync_buttons(st);
            return 0;
        }

        case WM_APP_GH_AUTH_EVENT: {
            if (!st) return 0;
            if (wParam == 1) {
                char uri[128] = {0}, code[32] = {0};
                EnterCriticalSection(&st->lock);
                snprintf(uri, sizeof(uri), "%s", st->verification_uri);
                snprintf(code, sizeof(code), "%s", st->user_code);
                LeaveCriticalSection(&st->lock);
                gh_copy_to_clipboard(hwnd, code);
                if (uri[0]) ShellExecuteA(hwnd, "open", uri, NULL, NULL, SW_SHOWNORMAL);
            }
            if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
                zc_update_menu_checks(g_ui_state.hwnd);
            }
            gh_sync_buttons(st);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);

            HDC mem_dc = CreateCompatibleDC(hdc);
            HBITMAP mem_bm = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HBITMAP old_bm = (HBITMAP)SelectObject(mem_dc, mem_bm);

            HBRUSH bg_br = CreateSolidBrush(th->bar_bg);
            FillRect(mem_dc, &rc, bg_br);
            DeleteObject(bg_br);
            SetBkMode(mem_dc, TRANSPARENT);

            char status_buf[256] = {0};
            char detail_buf[512] = {0};
            char ucode_buf[32] = {0};
            zc_gh_ui_mode_t mode = GH_UI_IDLE;
            bool repo_checked = false, repo_ok = false, authed = false;
            if (st) {
                EnterCriticalSection(&st->lock);
                mode = st->mode;
                authed = st->authenticated;
                repo_checked = st->repo_checked;
                repo_ok = st->repo_accessible;
                snprintf(status_buf, sizeof(status_buf), "%s", st->status_line);
                snprintf(detail_buf, sizeof(detail_buf), "%s", st->detail_line);
                snprintf(ucode_buf, sizeof(ucode_buf), "%s", st->user_code);
                LeaveCriticalSection(&st->lock);
            }

            bool show_code = (mode == GH_UI_DEVICE_WAIT && ucode_buf[0]);
            ZCClayGitHubConnectLayout clay;
            zc_clay_layout_github_connect(rc.right > 0 ? rc.right : 540, show_code, 84, &clay);

            SetTextColor(mem_dc, th->text_accent_blue);
            SelectObject(mem_dc, g_ui_state.font_title_bold ? g_ui_state.font_title_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
            DrawTextA(mem_dc, "Connect to GitHub", -1, &clay.rc_title, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

            SetTextColor(mem_dc, th->text_secondary);
            SelectObject(mem_dc, g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
            DrawTextA(mem_dc, "Save an encrypted GitHub login session for Full beta-tester updates.",
                      -1, &clay.rc_subtitle, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);

            COLORREF card_bg = is_dark ? RGB(26, 32, 44) : RGB(255, 255, 255);
            COLORREF card_border = is_dark ? RGB(48, 58, 78) : RGB(212, 220, 232);
            HBRUSH c_br = CreateSolidBrush(card_bg);
            HPEN c_pen = CreatePen(PS_SOLID, 1, card_border);
            HBRUSH old_c_br = (HBRUSH)SelectObject(mem_dc, c_br);
            HPEN old_c_pen = (HPEN)SelectObject(mem_dc, c_pen);
            RoundRect(mem_dc, clay.rc_card.left, clay.rc_card.top, clay.rc_card.right, clay.rc_card.bottom, 8, 8);
            SelectObject(mem_dc, old_c_pen);
            SelectObject(mem_dc, old_c_br);
            DeleteObject(c_pen);
            DeleteObject(c_br);

            COLORREF hdr_col = th->text_primary;
            if (mode == GH_UI_CONNECTED && authed) {
                hdr_col = (!repo_checked || repo_ok) ? th->text_accent_green : RGB(230, 165, 50);
            }
            SetTextColor(mem_dc, hdr_col);
            SelectObject(mem_dc, g_ui_state.font_primary_bold ? g_ui_state.font_primary_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
            DrawTextA(mem_dc, status_buf, -1, &clay.rc_status, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);

            if (show_code) {
                HBRUSH code_br = CreateSolidBrush(is_dark ? RGB(36, 44, 60) : RGB(235, 242, 252));
                FillRect(mem_dc, &clay.rc_code_box, code_br);
                DeleteObject(code_br);
                SetTextColor(mem_dc, th->text_accent_blue);
                SelectObject(mem_dc, g_ui_state.font_title_bold ? g_ui_state.font_title_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
                DrawTextA(mem_dc, ucode_buf, -1, &clay.rc_code_box, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
            }

            SetTextColor(mem_dc, th->text_secondary);
            SelectObject(mem_dc, g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
            DrawTextA(mem_dc, detail_buf, -1, &clay.rc_detail, DT_WORDBREAK | DT_LEFT | DT_NOPREFIX);

            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem_dc, 0, 0, SRCCOPY);
            SelectObject(mem_dc, old_bm);
            DeleteObject(mem_bm);
            DeleteDC(mem_dc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_DRAWITEM: {
            LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lParam;
            if (dis->CtlType == ODT_BUTTON) {
                bool is_pressed = (dis->itemState & ODS_SELECTED) != 0;
                bool is_disabled = (dis->itemState & ODS_DISABLED) != 0;
                bool is_primary = (dis->CtlID == ID_GH_BTN_PRIMARY);
                COLORREF bg_col, border_col, txt_col;
                if (is_primary && !is_disabled) {
                    bg_col = is_pressed ? (is_dark ? RGB(72, 145, 210) : RGB(18, 70, 140)) : th->text_accent_blue;
                    border_col = bg_col;
                    txt_col = is_dark ? RGB(12, 15, 20) : RGB(255, 255, 255);
                } else {
                    bg_col = is_pressed ? th->btn_bg_pressed : th->btn_bg;
                    border_col = th->btn_border;
                    txt_col = is_disabled ? th->text_secondary : th->btn_text;
                }

                HBRUSH bg_brush = CreateSolidBrush(bg_col);
                FillRect(dis->hDC, &dis->rcItem, bg_brush);
                DeleteObject(bg_brush);

                HPEN pen = CreatePen(PS_SOLID, 1, border_col);
                HPEN old_pen = (HPEN)SelectObject(dis->hDC, pen);
                SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
                RoundRect(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom, 4, 4);
                SelectObject(dis->hDC, old_pen);
                DeleteObject(pen);

                char text[64] = {0};
                GetWindowTextA(dis->hwndItem, text, sizeof(text));
                SetBkMode(dis->hDC, TRANSPARENT);
                SetTextColor(dis->hDC, txt_col);
                SelectObject(dis->hDC, (is_primary && g_ui_state.font_primary_bold) ? g_ui_state.font_primary_bold :
                             (g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT)));

                RECT rc_t = dis->rcItem;
                if (is_pressed) { rc_t.left += 1; rc_t.top += 1; }
                DrawTextA(dis->hDC, text, -1, &rc_t, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
                return TRUE;
            }
            break;
        }

        case WM_COMMAND: {
            if (!st) break;
            int cmd = LOWORD(wParam);
            if (cmd == ID_GH_BTN_PRIMARY) {
                EnterCriticalSection(&st->lock);
                zc_gh_ui_mode_t m = st->mode;
                char uri[128] = {0};
                snprintf(uri, sizeof(uri), "%s", st->verification_uri);
                if (m == GH_UI_IDLE) {
                    st->mode = GH_UI_BUSY;
                    snprintf(st->status_line, sizeof(st->status_line), "Starting GitHub Browser Sign-In...");
                    snprintf(st->detail_line, sizeof(st->detail_line), "Launching GitHub browser authorization...");
                    LeaveCriticalSection(&st->lock);
                    gh_sync_buttons(st);
                    gh_launch_worker(st, gh_browser_login_thread);
                } else if (m == GH_UI_DEVICE_WAIT) {
                    LeaveCriticalSection(&st->lock);
                    if (uri[0]) ShellExecuteA(hwnd, "open", uri, NULL, NULL, SW_SHOWNORMAL);
                } else if (m == GH_UI_CONNECTED) {
                    st->mode = GH_UI_BUSY;
                    snprintf(st->status_line, sizeof(st->status_line), "Verifying Repository Access...");
                    snprintf(st->detail_line, sizeof(st->detail_line), "Checking private ZuCompleluxe repository access...");
                    LeaveCriticalSection(&st->lock);
                    gh_sync_buttons(st);
                    gh_launch_worker(st, gh_verify_existing_thread);
                } else {
                    LeaveCriticalSection(&st->lock);
                }
                return 0;
            } else if (cmd == ID_GH_BTN_SECONDARY) {
                EnterCriticalSection(&st->lock);
                zc_gh_ui_mode_t m = st->mode;
                char code[32] = {0};
                snprintf(code, sizeof(code), "%s", st->user_code);
                if (m == GH_UI_IDLE) {
                    st->mode = GH_UI_BUSY;
                    snprintf(st->status_line, sizeof(st->status_line), "Importing Local Git Account...");
                    snprintf(st->detail_line, sizeof(st->detail_line), "Reading Git Credential Manager session for github.com...");
                    LeaveCriticalSection(&st->lock);
                    gh_sync_buttons(st);
                    gh_launch_worker(st, gh_local_git_thread);
                } else if (m == GH_UI_DEVICE_WAIT) {
                    LeaveCriticalSection(&st->lock);
                    gh_copy_to_clipboard(hwnd, code);
                } else if (m == GH_UI_CONNECTED) {
                    zc_config_clear_github_session();
                    st->authenticated = false;
                    st->session_changed = false;
                    st->repo_checked = false;
                    st->repo_accessible = false;
                    st->username[0] = '\0';
                    st->mode = GH_UI_IDLE;
                    snprintf(st->status_line, sizeof(st->status_line), "Not connected");
                    snprintf(st->detail_line, sizeof(st->detail_line),
                             "Cached GitHub session removed. Full updates require an authorized beta-tester account.");
                    LeaveCriticalSection(&st->lock);
                    if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
                        zc_update_menu_checks(g_ui_state.hwnd);
                    }
                    gh_sync_buttons(st);
                } else {
                    LeaveCriticalSection(&st->lock);
                }
                return 0;
            } else if (cmd == ID_GH_BTN_CLOSE || cmd == IDCANCEL) {
                EnterCriticalSection(&st->lock);
                zc_gh_ui_mode_t m = st->mode;
                if (m == GH_UI_DEVICE_WAIT || m == GH_UI_BUSY) {
                    InterlockedIncrement(&st->worker_id);
                    st->mode = st->authenticated ? GH_UI_CONNECTED : GH_UI_IDLE;
                    if (!st->authenticated) {
                        snprintf(st->status_line, sizeof(st->status_line), "Sign-In Cancelled");
                        snprintf(st->detail_line, sizeof(st->detail_line), "Choose Sign in via Browser or Use Local Git Session to connect.");
                    }
                    LeaveCriticalSection(&st->lock);
                    gh_sync_buttons(st);
                    return 0;
                }
                LeaveCriticalSection(&st->lock);
                st->is_done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }

        case WM_CLOSE:
            if (st) {
                st->cancelled = 1;
                InterlockedIncrement(&st->worker_id);
                st->is_done = true;
            }
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (st) {
                st->cancelled = 1;
                InterlockedIncrement(&st->worker_id);
                st->hwnd = NULL;
                st->is_done = true;
            }
            return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

bool zc_show_github_connect_dialog(HWND parent_hwnd) {
    HINSTANCE hinst = GetModuleHandle(NULL);
    static bool s_gh_class_registered = false;
    if (!s_gh_class_registered) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc = GitHubConnectModalProc;
        wc.hInstance = hinst;
        wc.lpszClassName = "ZCGitHubConnectModal";
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        RegisterClassA(&wc);
        s_gh_class_registered = true;
    }

    ZCGHAuthState *st = (ZCGHAuthState*)calloc(1, sizeof(ZCGHAuthState));
    if (!st) return false;
    st->ref_cnt = 1;
    InitializeCriticalSection(&st->lock);

    char user[64] = {0};
    if (zc_config_get_github_session(user, sizeof(user), NULL, 0) && user[0]) {
        st->authenticated = true;
        st->mode = GH_UI_CONNECTED;
        snprintf(st->username, sizeof(st->username), "%s", user);
        snprintf(st->status_line, sizeof(st->status_line), "Connected as @%s", user);
        snprintf(st->detail_line, sizeof(st->detail_line),
                 "Encrypted session is cached in properties/zucomplexconf.inf. Click 'Verify Access' to confirm private repository permissions.");
    } else {
        st->authenticated = false;
        st->mode = GH_UI_IDLE;
        snprintf(st->status_line, sizeof(st->status_line), "Not connected");
        snprintf(st->detail_line, sizeof(st->detail_line),
                 "Connect a GitHub account to access private beta-tester releases for ZuCompleluxe Full Edition. Non-beta-testers can use ZuCompleluxe Lite without logging in.");
    }

    ZCClayGitHubConnectLayout clay;
    zc_clay_layout_github_connect(540, false, 84, &clay);
    int client_w = clay.dialog_width > 0 ? clay.dialog_width : 540;
    int client_h = clay.dialog_height > 0 ? clay.dialog_height : 300;
    RECT rc_dlg = { 0, 0, client_w, client_h };
    AdjustWindowRectEx(&rc_dlg, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    int final_w = rc_dlg.right - rc_dlg.left;
    int final_h = rc_dlg.bottom - rc_dlg.top;

    HWND hwnd_owner = (parent_hwnd && IsWindow(parent_hwnd)) ? parent_hwnd : g_ui_state.hwnd;
    RECT rc_parent = {0};
    if (hwnd_owner && IsWindow(hwnd_owner)) {
        GetWindowRect(hwnd_owner, &rc_parent);
    } else {
        GetWindowRect(GetDesktopWindow(), &rc_parent);
    }
    int cx = rc_parent.left + ((rc_parent.right - rc_parent.left) - final_w) / 2;
    int cy = rc_parent.top + ((rc_parent.bottom - rc_parent.top) - final_h) / 2;

    BOOL parent_was_enabled = TRUE;
    if (hwnd_owner && IsWindow(hwnd_owner)) {
        parent_was_enabled = IsWindowEnabled(hwnd_owner);
        if (parent_was_enabled) EnableWindow(hwnd_owner, FALSE);
    }

    HWND hdlg = CreateWindowExA(
        WS_EX_DLGMODALFRAME, "ZCGitHubConnectModal",
        "Connect to GitHub",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        cx, cy, final_w, final_h, hwnd_owner, NULL, hinst, st
    );

    update_window_theme_attributes(hdlg, g_ui_state.theme == ZC_THEME_DARK);

    MSG msg;
    while (!st->is_done && IsWindow(hdlg) && GetMessageA(&msg, NULL, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            PostMessageA(hdlg, WM_COMMAND, ID_GH_BTN_CLOSE, 0);
            continue;
        }
        if (!IsDialogMessageA(hdlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    if (hwnd_owner && IsWindow(hwnd_owner)) {
        if (parent_was_enabled) EnableWindow(hwnd_owner, TRUE);
        SetForegroundWindow(hwnd_owner);
        SetFocus(hwnd_owner);
    }

    bool res = st->session_changed && (!st->repo_checked || st->repo_accessible) && zc_config_has_github_session();
    gh_state_release(st);
    return res;
}
