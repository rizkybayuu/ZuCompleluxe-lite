#include "zc_update.h"
#include "zc_clay_ui.h"
#include "zc_config.h"
#include "zc_menu.h"
#include "zc_tls12_http.h"
static void zc_tls12_dl_progress_cb(unsigned long downloaded, unsigned long total, bool has_total, void *ctx);
#include "../../compat/common/zc_brand_icons.h"
#include <objbase.h>
#include <oleauto.h>
#include <httprequestid.h>
#include <zlib.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <ctype.h>

#define ZC_HTTP_FLAG_NO_AUTO_REDIRECT 0x00200000u

static const GUID ZC_CLSID_HTTP_REQ = {0x2087C2F4u, 0x2CEFu, 0x4953u, {0xA8u, 0xABu, 0x66u, 0x77u, 0x9Bu, 0x67u, 0x04u, 0x95u}};
static const GUID ZC_IID_IDISPATCH  = {0x00020400u, 0x0000u, 0x0000u, {0xC0u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x46u}};
static const GUID ZC_IID_ISTREAM    = {0x0000000Cu, 0x0000u, 0x0000u, {0xC0u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x46u}};

static BSTR zc_utf8_to_bstr(const char *s) {
    if (!s) return NULL;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (wlen <= 0) return NULL;
    WCHAR *wbuf = (WCHAR *)malloc((size_t)wlen * sizeof(WCHAR));
    if (!wbuf) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, s, -1, wbuf, wlen);
    BSTR b = SysAllocString(wbuf);
    SecureZeroMemory(wbuf, (size_t)wlen * sizeof(WCHAR));
    free(wbuf);
    return b;
}

static HRESULT zc_disp_invoke(
    IDispatch *pDisp,
    DISPID dispid,
    WORD wFlags,
    VARIANTARG *rgvarg,
    UINT cArgs,
    VARIANT *pRes
) {
    if (!pDisp) return E_POINTER;
    DISPPARAMS dp;
    memset(&dp, 0, sizeof(dp));
    dp.rgvarg = rgvarg;
    dp.cArgs = cArgs;
    DISPID putid = DISPID_PROPERTYPUT;
    if (wFlags & (DISPATCH_PROPERTYPUT | DISPATCH_PROPERTYPUTREF)) {
        dp.cNamedArgs = 1;
        dp.rgdispidNamedArgs = &putid;
    }
    EXCEPINFO excep;
    memset(&excep, 0, sizeof(excep));
    UINT arg_err = 0;
    if (pRes) VariantInit(pRes);
    HRESULT hr = pDisp->lpVtbl->Invoke(pDisp, dispid, &IID_NULL, LOCALE_USER_DEFAULT, wFlags, &dp, pRes, &excep, &arg_err);
    if (hr == DISP_E_EXCEPTION) {
        if (excep.pfnDeferredFillIn) excep.pfnDeferredFillIn(&excep);
        if (excep.scode != 0) hr = (HRESULT)excep.scode;
        if (excep.bstrSource) SysFreeString(excep.bstrSource);
        if (excep.bstrDescription) SysFreeString(excep.bstrDescription);
        if (excep.bstrHelpFile) SysFreeString(excep.bstrHelpFile);
    }
    return hr;
}

static bool zc_com_http_create(IDispatch **out_disp, bool *out_did_coinit) {
    if (out_disp) *out_disp = NULL;
    if (out_did_coinit) *out_did_coinit = false;
    if (!out_disp) return false;

    HRESULT hr_init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    bool did_init = SUCCEEDED(hr_init);
    if (hr_init == RPC_E_CHANGED_MODE) {
        did_init = false;
    } else if (FAILED(hr_init)) {
        return false;
    }

    IDispatch *pDisp = NULL;
    HRESULT hr = CoCreateInstance(&ZC_CLSID_HTTP_REQ, NULL, CLSCTX_INPROC_SERVER, &ZC_IID_IDISPATCH, (void **)&pDisp);
    if (FAILED(hr) || !pDisp) {
        if (did_init) CoUninitialize();
        return false;
    }
    *out_disp = pDisp;
    if (out_did_coinit) *out_did_coinit = did_init;
    return true;
}

static void zc_com_http_destroy(IDispatch *pDisp, bool did_coinit) {
    if (pDisp) pDisp->lpVtbl->Release(pDisp);
    if (did_coinit) CoUninitialize();
}

static HRESULT zc_com_http_set_timeouts(IDispatch *pDisp, long res_ms, long conn_ms, long send_ms, long recv_ms) {
    VARIANT args[4];
    for (int i = 0; i < 4; ++i) VariantInit(&args[i]);
    args[3].vt = VT_I4; args[3].lVal = res_ms;
    args[2].vt = VT_I4; args[2].lVal = conn_ms;
    args[1].vt = VT_I4; args[1].lVal = send_ms;
    args[0].vt = VT_I4; args[0].lVal = recv_ms;
    return zc_disp_invoke(pDisp, DISPID_HTTPREQUEST_SETTIMEOUTS, DISPATCH_METHOD, args, 4, NULL);
}

static HRESULT zc_com_http_set_proxy(IDispatch *pDisp, bool no_proxy) {
    VARIANT arg;
    VariantInit(&arg);
    arg.vt = VT_I4;
    arg.lVal = no_proxy ? 1L : 0L;
    return zc_disp_invoke(pDisp, DISPID_HTTPREQUEST_SETPROXY, DISPATCH_METHOD, &arg, 1, NULL);
}

static HRESULT zc_com_http_put_option(IDispatch *pDisp, long opt_id, VARIANT *val) {
    if (!val) return E_INVALIDARG;
    VARIANT args[2];
    VariantInit(&args[0]);
    VariantInit(&args[1]);
    HRESULT hr_cp = VariantCopy(&args[0], val);
    if (FAILED(hr_cp)) return hr_cp;
    args[1].vt = VT_I4;
    args[1].lVal = opt_id;
    HRESULT hr = zc_disp_invoke(pDisp, DISPID_HTTPREQUEST_OPTION, DISPATCH_PROPERTYPUT, args, 2, NULL);
    VariantClear(&args[0]);
    return hr;
}

static void zc_com_http_configure(IDispatch *pDisp, bool is_https, bool no_auto_redirect, bool no_proxy, long conn_ms, long recv_ms) {
    zc_com_http_set_timeouts(pDisp, conn_ms, conn_ms, conn_ms, recv_ms);
    zc_com_http_set_proxy(pDisp, no_proxy);

    VARIANT ua;
    VariantInit(&ua);
    ua.vt = VT_BSTR;
    ua.bstrVal = zc_utf8_to_bstr("ZuCompleluxe-Updater/" ZC_APP_VERSION_STR);
    if (ua.bstrVal) {
        zc_com_http_put_option(pDisp, 0 /* UserAgentString */, &ua);
        VariantClear(&ua);
    }

    VARIANT redir;
    VariantInit(&redir);
    redir.vt = VT_BOOL;
    redir.boolVal = no_auto_redirect ? VARIANT_FALSE : VARIANT_TRUE;
    zc_com_http_put_option(pDisp, 6 /* EnableRedirects */, &redir);

    if (is_https) {
        VARIANT protos;
        VariantInit(&protos);
        protos.vt = VT_I4;
        protos.lVal = 0x00000A80L; /* TLS 1.2 | TLS 1.1 | TLS 1.0 */
        zc_com_http_put_option(pDisp, 9 /* SecureProtocols */, &protos);
    }
}

static HRESULT zc_com_http_open(IDispatch *pDisp, const char *method, const char *url, bool async_mode) {
    VARIANT args[3];
    for (int i = 0; i < 3; ++i) VariantInit(&args[i]);
    args[2].vt = VT_BSTR; args[2].bstrVal = zc_utf8_to_bstr((method && method[0]) ? method : "GET");
    args[1].vt = VT_BSTR; args[1].bstrVal = zc_utf8_to_bstr(url);
    args[0].vt = VT_BOOL; args[0].boolVal = async_mode ? VARIANT_TRUE : VARIANT_FALSE;
    HRESULT hr = E_OUTOFMEMORY;
    if (args[2].bstrVal && args[1].bstrVal) {
        hr = zc_disp_invoke(pDisp, DISPID_HTTPREQUEST_OPEN, DISPATCH_METHOD, args, 3, NULL);
    }
    VariantClear(&args[2]);
    VariantClear(&args[1]);
    return hr;
}

static void zc_com_http_apply_headers(IDispatch *pDisp, const char *headers) {
    if (!pDisp || !headers || !headers[0]) return;
    size_t slen = strlen(headers);
    char *copy = (char *)malloc(slen + 1);
    if (!copy) return;
    memcpy(copy, headers, slen + 1);

    char *cursor = copy;
    while (cursor && *cursor) {
        char *eol = strpbrk(cursor, "\r\n");
        if (eol) {
            *eol = '\0';
            eol++;
            while (*eol == '\r' || *eol == '\n') eol++;
        }
        char *colon = strchr(cursor, ':');
        if (colon && colon > cursor) {
            *colon = '\0';
            char *name = cursor;
            char *val = colon + 1;
            while (*name == ' ' || *name == '\t') name++;
            char *nend = name + strlen(name);
            while (nend > name && (nend[-1] == ' ' || nend[-1] == '\t')) *--nend = '\0';
            while (*val == ' ' || *val == '\t') val++;
            char *vend = val + strlen(val);
            while (vend > val && (vend[-1] == ' ' || vend[-1] == '\t')) *--vend = '\0';

            if (name[0]) {
                VARIANT args[2];
                VariantInit(&args[0]);
                VariantInit(&args[1]);
                args[1].vt = VT_BSTR; args[1].bstrVal = zc_utf8_to_bstr(name);
                args[0].vt = VT_BSTR; args[0].bstrVal = zc_utf8_to_bstr(val);
                if (args[1].bstrVal && args[0].bstrVal) {
                    zc_disp_invoke(pDisp, DISPID_HTTPREQUEST_SETREQUESTHEADER, DISPATCH_METHOD, args, 2, NULL);
                }
                VariantClear(&args[1]);
                VariantClear(&args[0]);
            }
        }
        cursor = eol;
    }

    SecureZeroMemory(copy, slen + 1);
    free(copy);
}

static HRESULT zc_com_http_send(IDispatch *pDisp, const char *post_body) {
    if (post_body && post_body[0]) {
        VARIANT arg;
        VariantInit(&arg);
        arg.vt = VT_BSTR;
        arg.bstrVal = zc_utf8_to_bstr(post_body);
        if (!arg.bstrVal) return E_OUTOFMEMORY;
        HRESULT hr = zc_disp_invoke(pDisp, DISPID_HTTPREQUEST_SEND, DISPATCH_METHOD, &arg, 1, NULL);
        VariantClear(&arg);
        return hr;
    }
    return zc_disp_invoke(pDisp, DISPID_HTTPREQUEST_SEND, DISPATCH_METHOD, NULL, 0, NULL);
}

static bool zc_com_http_get_status(IDispatch *pDisp, DWORD *out_status) {
    if (out_status) *out_status = 0;
    VARIANT res;
    VariantInit(&res);
    HRESULT hr = zc_disp_invoke(pDisp, DISPID_HTTPREQUEST_STATUS, DISPATCH_PROPERTYGET, NULL, 0, &res);
    bool ok = false;
    if (SUCCEEDED(hr) && (res.vt == VT_I4 || res.vt == VT_UI4 || res.vt == VT_I2)) {
        VARIANT tmp;
        VariantInit(&tmp);
        if (SUCCEEDED(VariantChangeType(&tmp, &res, 0, VT_UI4))) {
            if (out_status) *out_status = (DWORD)tmp.ulVal;
            ok = true;
        }
        VariantClear(&tmp);
    }
    VariantClear(&res);
    return ok;
}

static bool zc_com_http_get_header(IDispatch *pDisp, const WCHAR *hdr_name, char *out_buf, size_t cap) {
    if (!out_buf || cap == 0) return false;
    out_buf[0] = '\0';
    if (!pDisp || !hdr_name) return false;

    VARIANT arg, res;
    VariantInit(&arg);
    VariantInit(&res);
    arg.vt = VT_BSTR;
    arg.bstrVal = SysAllocString(hdr_name);
    if (!arg.bstrVal) return false;

    HRESULT hr = zc_disp_invoke(pDisp, DISPID_HTTPREQUEST_GETRESPONSEHEADER, DISPATCH_METHOD, &arg, 1, &res);
    VariantClear(&arg);

    bool ok = false;
    if (SUCCEEDED(hr) && res.vt == VT_BSTR && res.bstrVal && res.bstrVal[0]) {
        WideCharToMultiByte(CP_UTF8, 0, res.bstrVal, -1, out_buf, (int)cap, NULL, NULL);
        out_buf[cap - 1] = '\0';
        ok = (out_buf[0] != '\0');
    }
    VariantClear(&res);
    return ok;
}

static IStream *zc_com_http_get_stream(IDispatch *pDisp) {
    VARIANT res;
    VariantInit(&res);
    HRESULT hr = zc_disp_invoke(pDisp, DISPID_HTTPREQUEST_RESPONSESTREAM, DISPATCH_PROPERTYGET, NULL, 0, &res);
    IStream *pStream = NULL;
    if (SUCCEEDED(hr) && (res.vt == VT_UNKNOWN || res.vt == VT_DISPATCH) && res.punkVal) {
        res.punkVal->lpVtbl->QueryInterface(res.punkVal, &ZC_IID_ISTREAM, (void **)&pStream);
    }
    VariantClear(&res);
    return pStream;
}

static bool zc_com_http_read_bytes_to_mem(IDispatch *pDisp, char **out_buf, size_t *out_len, size_t max_bytes) {
    if (out_buf) *out_buf = NULL;
    if (out_len) *out_len = 0;
    if (!pDisp || !out_buf) return false;

    IStream *pStream = zc_com_http_get_stream(pDisp);
    if (pStream) {
        size_t cap = 4096;
        size_t len = 0;
        char *buf = (char *)malloc(cap);
        if (buf) {
            char chunk[16384];
            ULONG br = 0;
            while (true) {
                br = 0;
                HRESULT hr = pStream->lpVtbl->Read(pStream, chunk, (ULONG)sizeof(chunk), &br);
                if (FAILED(hr) || br == 0) break;
                if (len + (size_t)br + 1 > max_bytes) break;
                if (len + (size_t)br + 1 > cap) {
                    size_t next_cap = cap * 2;
                    while (next_cap < len + (size_t)br + 1) next_cap *= 2;
                    if (next_cap > max_bytes) next_cap = max_bytes;
                    char *nb = (char *)realloc(buf, next_cap);
                    if (!nb) break;
                    buf = nb;
                    cap = next_cap;
                }
                memcpy(buf + len, chunk, br);
                len += (size_t)br;
            }
            buf[len] = '\0';
            *out_buf = buf;
            if (out_len) *out_len = len;
            pStream->lpVtbl->Release(pStream);
            return true;
        }
        pStream->lpVtbl->Release(pStream);
        return false;
    }

    /* Fallback to ResponseBody SAFEARRAY if ResponseStream is unavailable */
    VARIANT body_var;
    VariantInit(&body_var);
    HRESULT hr = zc_disp_invoke(pDisp, DISPID_HTTPREQUEST_RESPONSEBODY, DISPATCH_PROPERTYGET, NULL, 0, &body_var);
    bool ok = false;
    if (SUCCEEDED(hr) && (body_var.vt == (VT_ARRAY | VT_UI1)) && body_var.parray) {
        SAFEARRAY *psa = body_var.parray;
        LONG lbound = 0, ubound = -1;
        if (SafeArrayGetLBound(psa, 1, &lbound) == S_OK && SafeArrayGetUBound(psa, 1, &ubound) == S_OK && ubound >= lbound) {
            size_t len = (size_t)(ubound - lbound + 1);
            if (len >= max_bytes) len = max_bytes - 1;
            const void *raw = NULL;
            if (SafeArrayAccessData(psa, (void **)&raw) == S_OK && raw) {
                char *buf = (char *)malloc(len + 1);
                if (buf) {
                    memcpy(buf, raw, len);
                    buf[len] = '\0';
                    *out_buf = buf;
                    if (out_len) *out_len = len;
                    ok = true;
                }
                SafeArrayUnaccessData(psa);
            }
        }
    }
    VariantClear(&body_var);
    return ok;
}

#define ID_UPDATE_BTN_NOW     4001
#define ID_UPDATE_BTN_GITHUB  4002
#define ID_UPDATE_BTN_LATER   4003

#define ID_ABOUT_BTN_CHECK_UPDATES 4010
#define ID_ABOUT_BTN_BUY_COFFEE    4011
#define ID_ABOUT_BTN_GITHUB        4012
#define ID_ABOUT_BTN_CLOSE         4013
#define ID_ABOUT_BTN_GITLAB        4014

#ifndef ZC_BUILD_LITE
#define WM_APP_GH_AUTH_EVENT       (WM_APP + 105)
#endif

static inline const char *zc_get_github_repo_url(bool is_lite) {
#ifdef ZC_BUILD_LITE
    (void)is_lite;
    return ZC_GITHUB_REPO_LITE_URL;
#else
    return is_lite ? ZC_GITHUB_REPO_LITE_URL : ZC_GITHUB_REPO_FULL_URL;
#endif
}

static inline const char *zc_get_gitlab_repo_url(bool is_lite) {
#ifdef ZC_BUILD_LITE
    (void)is_lite;
    return ZC_GITLAB_REPO_LITE_URL;
#else
    return is_lite ? ZC_GITLAB_REPO_LITE_URL : ZC_GITLAB_REPO_FULL_URL;
#endif
}

static inline const char *zc_get_github_api_url(bool is_lite) {
#ifdef ZC_BUILD_LITE
    (void)is_lite;
    return ZC_GITHUB_API_LITE_URL;
#else
    return is_lite ? ZC_GITHUB_API_LITE_URL : ZC_GITHUB_API_FULL_URL;
#endif
}

static inline const char *zc_get_gitlab_api_url(bool is_lite) {
#ifdef ZC_BUILD_LITE
    (void)is_lite;
    return ZC_GITLAB_API_LITE_URL;
#else
    return is_lite ? ZC_GITLAB_API_LITE_URL : ZC_GITLAB_API_FULL_URL;
#endif
}

static volatile LONG s_update_check_busy = 0;
static HWND s_about_btn_check_hwnd = NULL;

/* Status Modal Globals */
static HWND s_hwnd_status_modal = NULL;
static HWND s_hwnd_status_text = NULL;
static HWND s_hwnd_status_bar = NULL;
static int s_status_progress_pct = -1;
static char s_status_msg[256] = {0};
static LONG s_status_cs_state = 0;
static CRITICAL_SECTION s_status_cs;

static void zc_status_lock(void) {
    if (s_status_cs_state != 2) {
        if (InterlockedCompareExchange(&s_status_cs_state, 1, 0) == 0) {
            InitializeCriticalSection(&s_status_cs);
            InterlockedExchange(&s_status_cs_state, 2);
        } else {
            while (s_status_cs_state != 2) Sleep(0);
        }
    }
    EnterCriticalSection(&s_status_cs);
}

static void zc_status_unlock(void) {
    LeaveCriticalSection(&s_status_cs);
}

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

    if (uncomp_size == 0 || uncomp_size > 256u * 1024u * 1024u || comp_size > 256u * 1024u * 1024u) {
        fclose(fp);
        return false;
    }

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

static int score_release_asset_filename(const char *lower_fname, bool is_lite) {
    if (!lower_fname || !lower_fname[0]) return -1;
    if (!strstr(lower_fname, ".zip") && !strstr(lower_fname, ".exe")) return -1;

    const char *target_prefix = is_lite ? "zucompleluxe-lite" : "zucompleluxe";
    if (is_lite) {
        if (!strstr(lower_fname, "lite")) return -1;
    } else {
        if (strstr(lower_fname, "lite")) return -1;
    }

    int score = 0;
    if (strstr(lower_fname, target_prefix)) score += 50;
    if (strstr(lower_fname, "windows")) score += 30;
    if (strstr(lower_fname, ".zip")) score += 20;
    return score;
}

static bool select_best_release_asset(const char *json, zc_update_provider_t provider,
                                      char *out_url, size_t url_sz,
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

    if (provider == ZC_PROVIDER_GITLAB) {
        /* Scan only assets.links (exclude assets.sources tarballs/zips) */
        const char *links_start = strstr(assets_start, "\"links\":");
        if (!links_start) return false;
        const char *scan_end = strstr(links_start, "\"evidences\":");
        const char *links_end = strstr(links_start, "\"_links\":");
        if (links_end && (!scan_end || links_end < scan_end)) scan_end = links_end;
        if (!scan_end) scan_end = links_start + strlen(links_start);

        const char *link_keys[2] = { "\"url\":", "\"direct_asset_url\":" };
        for (int pass = 0; pass < 2; ++pass) {
            const char *cur = links_start;
            const char *key = link_keys[pass];
            size_t key_len = strlen(key);
            while (cur < scan_end && (cur = strstr(cur, key)) != NULL && cur < scan_end) {
                cur += key_len;
                while (cur < scan_end && (*cur == ' ' || *cur == '\t' || *cur == '\r' || *cur == '\n')) cur++;
                if (cur < scan_end && *cur == '\"') {
                    cur++;
                    const char *url_start = cur;
                    while (cur < scan_end && *cur && *cur != '\"') cur++;
                    if (cur < scan_end && *cur == '\"') {
                        size_t ulen = (size_t)(cur - url_start);
                        char temp_url[512];
                        if (ulen > 0 && ulen < sizeof(temp_url)) {
                            memcpy(temp_url, url_start, ulen);
                            temp_url[ulen] = '\0';
                            if (!strstr(temp_url, "/-/archive/")) {
                                const char *fname = strrchr(temp_url, '/');
                                fname = fname ? fname + 1 : temp_url;
                                char lower_fname[128] = {0};
                                for (int i = 0; fname[i] && i < 127; i++) {
                                    lower_fname[i] = (char)tolower((unsigned char)fname[i]);
                                }
                                int score = score_release_asset_filename(lower_fname, is_lite);
                                if (score > 0) {
                                    /* Prefer API generic package URL over web redirect so private token headers work cleanly */
                                    if (strstr(temp_url, "/packages/generic/")) score += 5;
                                    if (score > best_score) {
                                        best_score = score;
                                        best_url = url_start;
                                        best_url_len = ulen;
                                        strncpy(best_filename, fname, sizeof(best_filename) - 1);
                                        best_filename[sizeof(best_filename) - 1] = '\0';
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    } else {
        const char *cur = assets_start;
        const char *prev_bound = assets_start;
        const char *key = "\"browser_download_url\":";
        size_t key_len = strlen(key);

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

                        int score = score_release_asset_filename(lower_fname, is_lite);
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

#ifndef ZC_BUILD_LITE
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

    bool is_https = (_strnicmp(url, "https://", 8) == 0);
    if (!is_https && _strnicmp(url, "http://", 7) != 0) {
        return false;
    }

    bool no_redir = ((extra_flags & ZC_HTTP_FLAG_NO_AUTO_REDIRECT) != 0);
    if (is_https && zc_is_winxp_or_older()) {
        return zc_tls12_http_request(
            method ? method : "GET", url, headers, post_body, !no_redir,
            out_status, out_location, loc_sz, out_resp, out_resp_len,
            4u * 1024u * 1024u
        );
    }

    IDispatch *pDisp = NULL;
    bool did_coinit = false;
    bool ok = false;
    if (zc_com_http_create(&pDisp, &did_coinit)) {
        if (SUCCEEDED(zc_com_http_open(pDisp, method ? method : "GET", url, false))) {
            zc_com_http_configure(pDisp, is_https, no_redir, false, 10000, 15000);
            zc_com_http_apply_headers(pDisp, headers);
            if (SUCCEEDED(zc_com_http_send(pDisp, post_body))) {
                DWORD status_code = 0;
                if (zc_com_http_get_status(pDisp, &status_code)) {
                    if (out_status) *out_status = status_code;
                }
                if (out_location && loc_sz > 0) {
                    zc_com_http_get_header(pDisp, L"Location", out_location, loc_sz);
                }
                if (out_resp) {
                    char *buf = NULL;
                    size_t len = 0;
                    if (zc_com_http_read_bytes_to_mem(pDisp, &buf, &len, 4u * 1024u * 1024u)) {
                        *out_resp = buf;
                        if (out_resp_len) *out_resp_len = len;
                    }
                }
                ok = true;
            }
        }
        zc_com_http_destroy(pDisp, did_coinit);
    }

    if (!ok && is_https) {
        if (out_status) *out_status = 0;
        if (out_location && loc_sz > 0) out_location[0] = '\0';
        ok = zc_tls12_http_request(
            method ? method : "GET", url, headers, post_body, !no_redir,
            out_status, out_location, loc_sz, out_resp, out_resp_len,
            4u * 1024u * 1024u
        );
    }

    return ok;
}

static volatile LONG s_gl_refresh_busy = 0;

static bool zc_try_refresh_gitlab_session(const char *failed_token, char *out_new_token, size_t tok_sz) {
    if (out_new_token && tok_sz > 0) out_new_token[0] = '\0';
    while (InterlockedCompareExchange(&s_gl_refresh_busy, 1, 0) != 0) {
        Sleep(25);
    }

    bool ok_res = false;
    char user[64] = {0}, cur_tok[512] = {0}, cid[128] = {0}, rtok[512] = {0};
    if (zc_config_get_gitlab_session(user, sizeof(user), cur_tok, sizeof(cur_tok)) &&
        failed_token && failed_token[0] && cur_tok[0] && strcmp(cur_tok, failed_token) != 0) {
        if (out_new_token && tok_sz > 0) {
            snprintf(out_new_token, tok_sz, "%s", cur_tok);
        }
        ok_res = true;
    } else if (zc_config_get_gitlab_oauth_client_id(cid, sizeof(cid)) && cid[0] &&
               zc_config_get_gitlab_refresh_token(rtok, sizeof(rtok)) && rtok[0]) {
        const char *hdrs = "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                           "Accept: application/json\r\n"
                           "Content-Type: application/x-www-form-urlencoded\r\n";
        char post_body[768];
        snprintf(post_body, sizeof(post_body),
                 "client_id=%s&grant_type=refresh_token&refresh_token=%s", cid, rtok);

        DWORD status = 0;
        char *resp = NULL;
        bool ex_ok = zc_http_exchange("POST", "https://gitlab.com/oauth/token", hdrs, post_body, 0,
                                      &status, NULL, 0, &resp, NULL);
        SecureZeroMemory(post_body, sizeof(post_body));

        if (ex_ok && status == 200 && resp) {
            char new_acc[512] = {0}, new_ref[512] = {0};
            if (extract_json_value(resp, "access_token", new_acc, sizeof(new_acc), false) && new_acc[0]) {
                extract_json_value(resp, "refresh_token", new_ref, sizeof(new_ref), false);
                const char *u = user[0] ? user : "gitlab-user";
                zc_config_set_gitlab_session(u, new_acc);
                zc_config_set_gitlab_refresh_token(u, new_ref[0] ? new_ref : rtok);
                if (out_new_token && tok_sz > 0) {
                    snprintf(out_new_token, tok_sz, "%s", new_acc);
                }
                ok_res = true;
            }
            SecureZeroMemory(new_acc, sizeof(new_acc));
            SecureZeroMemory(new_ref, sizeof(new_ref));
        }
        if (resp) {
            SecureZeroMemory(resp, strlen(resp));
            free(resp);
        }
    }

    SecureZeroMemory(user, sizeof(user));
    SecureZeroMemory(cur_tok, sizeof(cur_tok));
    SecureZeroMemory(cid, sizeof(cid));
    SecureZeroMemory(rtok, sizeof(rtok));
    InterlockedExchange(&s_gl_refresh_busy, 0);
    return ok_res;
}
#endif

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
            if (wParam == 1) {
                int pct = (int)lParam;
                ZCClayUpdateStatusLayout clay;
                zc_clay_layout_update_status(420, (pct >= 0), &clay);
                int target_w = clay.dialog_width > 0 ? clay.dialog_width : 420;
                int target_h = clay.dialog_height > 0 ? clay.dialog_height : ((pct >= 0) ? 98 : 76);
                SetWindowPos(hwnd, NULL, 0, 0, target_w, target_h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            InvalidateRect(hwnd, NULL, TRUE);
            UpdateWindow(hwnd);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            if (rc.right <= 0 || rc.bottom <= 0) {
                EndPaint(hwnd, &ps);
                return 0;
            }

            char local_msg[256];
            int local_pct = -1;
            zc_status_lock();
            snprintf(local_msg, sizeof(local_msg), "%s", s_status_msg);
            local_pct = s_status_progress_pct;
            zc_status_unlock();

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
            zc_clay_layout_update_status(rc.right > 0 ? rc.right : 420, (local_pct >= 0), &clay);

            /* Circular icon badge (accent blue) */
            COLORREF icon_bg = th->text_accent_blue;
            HBRUSH icon_brush = CreateSolidBrush(icon_bg);
            HPEN icon_pen = CreatePen(PS_SOLID, 1, icon_bg);
            HBRUSH old_icon_brush = (HBRUSH)SelectObject(mem_dc, icon_brush);
            HPEN old_icon_pen = (HPEN)SelectObject(mem_dc, icon_pen);
            Ellipse(mem_dc, clay.rc_badge.left, clay.rc_badge.top, clay.rc_badge.right, clay.rc_badge.bottom);
            SelectObject(mem_dc, old_icon_brush);
            SelectObject(mem_dc, old_icon_pen);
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
            DrawTextA(mem_dc, local_msg, -1, &clay.rc_msg, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);

            /* Progress bar if local_pct >= 0 */
            if (local_pct >= 0) {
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

                int fill_w = (int)((double)(bar_w - 4) * ((double)local_pct / 100.0));
                if (fill_w > bar_w - 4) fill_w = bar_w - 4;
                if (fill_w > 0) {
                    RECT rc_bar_fill = { rc_bar_bg.left + 2, rc_bar_bg.top + 2, rc_bar_bg.left + 2 + fill_w, rc_bar_bg.bottom - 2 };
                    HBRUSH bar_fill_br = CreateSolidBrush(th->text_accent_blue);
                    FillRect(mem_dc, &rc_bar_fill, bar_fill_br);
                    DeleteObject(bar_fill_br);
                }

                char pct_str[32];
                snprintf(pct_str, sizeof(pct_str), "%d%%", local_pct);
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
    zc_status_lock();
    snprintf(s_status_msg, sizeof(s_status_msg), "%s", msg ? msg : "Processing...");
    s_status_progress_pct = -1;
    zc_status_unlock();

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
    zc_status_lock();
    snprintf(s_status_msg, sizeof(s_status_msg), "%s", msg);
    zc_status_unlock();
    if (s_hwnd_status_modal && IsWindow(s_hwnd_status_modal)) {
        PostMessageA(s_hwnd_status_modal, WM_APP_UPDATE_STATUS_TEXT, 0, 0);
    }
}

static void update_status_modal_set_progress(int progress) {
    zc_status_lock();
    s_status_progress_pct = progress;
    zc_status_unlock();
    if (s_hwnd_status_modal && IsWindow(s_hwnd_status_modal)) {
        PostMessageA(s_hwnd_status_modal, WM_APP_UPDATE_STATUS_TEXT, 1, (LPARAM)progress);
    }
}

static void zc_modal_close_and_restore_owner(HWND hwnd_dlg) {
    HWND owner = (hwnd_dlg && IsWindow(hwnd_dlg)) ? GetWindow(hwnd_dlg, GW_OWNER) : NULL;
    if (owner && IsWindow(owner)) {
        if (!IsWindowEnabled(owner)) {
            EnableWindow(owner, TRUE);
        }
        SetForegroundWindow(owner);
        SetActiveWindow(owner);
    }
    if (hwnd_dlg && IsWindow(hwnd_dlg)) {
        DestroyWindow(hwnd_dlg);
    }
}

static void update_status_modal_close(HWND parent_hwnd) {
    HWND modal = s_hwnd_status_modal;
    s_hwnd_status_modal = NULL;
    HWND p = (parent_hwnd && IsWindow(parent_hwnd)) ? parent_hwnd : g_ui_state.hwnd;
    if (p && IsWindow(p)) {
        EnableWindow(p, TRUE);
        SetForegroundWindow(p);
        SetActiveWindow(p);
    }
    if (modal && IsWindow(modal)) {
        DestroyWindow(modal);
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
            if (rc_client.right <= 0 || rc_client.bottom <= 0) {
                EndPaint(hwnd, &ps);
                return 0;
            }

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
                zc_modal_close_and_restore_owner(hwnd);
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
                zc_modal_close_and_restore_owner(hwnd);
                return 0;
            } else if (cmd == ID_NOTICE_BTN_CANCEL || cmd == IDCANCEL) {
                if (data) {
                    data->result = false;
                    data->is_done = true;
                }
                zc_modal_close_and_restore_owner(hwnd);
                return 0;
            }
            break;
        }

        case WM_CLOSE:
            if (data) {
                data->result = false;
                data->is_done = true;
            }
            zc_modal_close_and_restore_owner(hwnd);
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
                zc_modal_close_and_restore_owner(hwnd_dlg);
                break;
            } else if (msg.wParam == VK_ESCAPE) {
                data.result = false;
                data.is_done = true;
                zc_modal_close_and_restore_owner(hwnd_dlg);
                break;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    if (hwnd_owner && IsWindow(hwnd_owner)) {
        if (parent_was_enabled && !IsWindowEnabled(hwnd_owner)) EnableWindow(hwnd_owner, TRUE);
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
/* Update Verification Helpers (HTTPS, Trusted Hosts, PE32/PE32+ Structure)  */
/* ========================================================================= */
static bool zc_ends_with_ci(const char *s, const char *suf) {
    if (!s || !suf) return false;
    size_t sl = strlen(s), tl = strlen(suf);
    if (tl > sl) return false;
    for (size_t i = 0; i < tl; ++i) {
        if (tolower((unsigned char)s[sl - tl + i]) != tolower((unsigned char)suf[i])) return false;
    }
    return true;
}

static bool zc_is_https_url(const char *url) {
    if (!url) return false;
    const char *pfx = "https://";
    for (size_t i = 0; i < 8; ++i) {
        if (tolower((unsigned char)url[i]) != (unsigned char)pfx[i]) return false;
    }
    const char *host = url + 8;
    return (*host != '\0' && *host != '/' && *host != ':');
}

static bool zc_is_trusted_release_host(const char *url) {
    if (!zc_is_https_url(url)) return false;
    const char *host_start = url + 8;
    char host[256] = {0};
    size_t i = 0;
    while (host_start[i] && host_start[i] != '/' && host_start[i] != ':' && host_start[i] != '?') {
        if (i + 1 >= sizeof(host)) return false;
        host[i] = (char)tolower((unsigned char)host_start[i]);
        ++i;
    }
    host[i] = '\0';
    if (!host[0]) return false;
    if (strcmp(host, "github.com") == 0 ||
        strcmp(host, "api.github.com") == 0 ||
        strcmp(host, "codeload.github.com") == 0 ||
        strcmp(host, "objects.githubusercontent.com") == 0 ||
        strcmp(host, "release-assets.githubusercontent.com") == 0 ||
        zc_ends_with_ci(host, ".githubusercontent.com") ||
        strcmp(host, "gitlab.com") == 0 ||
        strcmp(host, "cdn.gitlab-static.net") == 0 ||
        zc_ends_with_ci(host, ".gitlab.com") ||
        zc_ends_with_ci(host, ".gitlab.io")) {
        return true;
    }
    return false;
}

static uint16_t zc_pe_u16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t zc_pe_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool zc_verify_pe_executable_file(const char *path, char *out_err, size_t err_cap) {
    if (out_err && err_cap > 0) out_err[0] = '\0';
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        if (out_err) snprintf(out_err, err_cap, "Cannot open staged executable for PE verification.");
        return false;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        if (out_err) snprintf(out_err, err_cap, "Failed to inspect staged executable size.");
        return false;
    }
    long fsize_l = ftell(fp);
    if (fsize_l < 200000L || (uint64_t)fsize_l > 512ULL * 1024ULL * 1024ULL) {
        fclose(fp);
        if (out_err) snprintf(out_err, err_cap, "Downloaded binary size out of safe bounds (%ld bytes).", fsize_l);
        return false;
    }
    uint64_t fsize = (uint64_t)fsize_l;
    if (fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        if (out_err) snprintf(out_err, err_cap, "Failed to rewind staged executable.");
        return false;
    }

    uint8_t dos_hdr[64] = {0};
    if (fread(dos_hdr, 1, sizeof(dos_hdr), fp) != sizeof(dos_hdr) || dos_hdr[0] != 'M' || dos_hdr[1] != 'Z') {
        fclose(fp);
        if (out_err) snprintf(out_err, err_cap, "Missing DOS MZ executable signature.");
        return false;
    }

    uint32_t pe_off = zc_pe_u32(dos_hdr + 0x3C);
    if (pe_off < 0x40u || (uint64_t)pe_off + 26ULL > fsize) {
        fclose(fp);
        if (out_err) snprintf(out_err, err_cap, "Corrupt PE header offset (e_lfanew).");
        return false;
    }

    if (fseek(fp, (long)pe_off, SEEK_SET) != 0) {
        fclose(fp);
        if (out_err) snprintf(out_err, err_cap, "Cannot seek to PE header.");
        return false;
    }
    uint8_t nt[26] = {0};
    size_t nr = fread(nt, 1, sizeof(nt), fp);
    fclose(fp);
    if (nr != sizeof(nt) || nt[0] != 'P' || nt[1] != 'E' || nt[2] != 0 || nt[3] != 0) {
        if (out_err) snprintf(out_err, err_cap, "Missing PE\\0\\0 NT signature.");
        return false;
    }

    uint16_t machine = zc_pe_u16(nt + 4);
    uint16_t num_sec = zc_pe_u16(nt + 6);
    uint16_t opt_sz  = zc_pe_u16(nt + 20);
    uint16_t chars   = zc_pe_u16(nt + 22);
    uint16_t opt_mag = zc_pe_u16(nt + 24);

    if (machine != 0x014Cu && machine != 0x8664u) {
        if (out_err) snprintf(out_err, err_cap, "Unsupported PE target architecture (0x%04x).", machine);
        return false;
    }
    if (num_sec == 0 || num_sec > 96 || opt_sz < 0x60u || (uint64_t)pe_off + 24ULL + (uint64_t)opt_sz > fsize) {
        if (out_err) snprintf(out_err, err_cap, "Invalid PE section/optional header bounds.");
        return false;
    }
    if ((chars & 0x0002u) == 0 || (chars & 0x2000u) != 0) {
        if (out_err) snprintf(out_err, err_cap, "Downloaded PE is not a standalone executable (DLL or non-executable).");
        return false;
    }
    if ((machine == 0x014Cu && opt_mag != 0x010Bu) || (machine == 0x8664u && opt_mag != 0x020Bu)) {
        if (out_err) snprintf(out_err, err_cap, "PE OptionalHeader magic mismatch (0x%04x).", opt_mag);
        return false;
    }
    return true;
}

/* ========================================================================= */
/* Update Download & Atomic Self-Swap Engine                                  */
/* ========================================================================= */
static void download_and_apply_update(HWND parent_hwnd, zc_update_provider_t provider, const char *download_url, const char *api_asset_url, const char *asset_name, const char *html_url, bool is_lite) {
    if ((!download_url || !download_url[0]) && (!api_asset_url || !api_asset_url[0])) return;

    bool use_gitlab = (provider == ZC_PROVIDER_GITLAB) || (download_url && strstr(download_url, "gitlab.com") != NULL);
    const char *prov_name = use_gitlab ? "GitLab" : "GitHub";
    const char *repo_fallback = use_gitlab
        ? zc_get_gitlab_repo_url(is_lite)
        : zc_get_github_repo_url(is_lite);

    if ((download_url && download_url[0] && !zc_is_trusted_release_host(download_url)) ||
        (api_asset_url && api_asset_url[0] && !zc_is_trusted_release_host(api_asset_url))) {
        show_themed_notice_dialog(parent_hwnd, "Update Rejected", "Untrusted Update URL",
                                  "Refused untrusted or non-HTTPS update URL.\nPlease download releases only from official HTTPS repositories.");
        return;
    }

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

    char init_conn_msg[128];
    snprintf(init_conn_msg, sizeof(init_conn_msg), "Connecting to %s...", prov_name);
    update_status_modal_show(parent_hwnd, "Downloading Update", init_conn_msg);

    HCURSOR hPrevCursor = SetCursor(LoadCursor(NULL, IDC_WAIT));
    bool download_ok = false;
    bool gl_refreshed = false;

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

        char dl_hdrs[512] = {0};
#ifndef ZC_BUILD_LITE
        if (!is_lite && use_gitlab) {
            char gl_user[64] = {0}, gl_token[512] = {0};
            if (zc_config_get_gitlab_session(gl_user, sizeof(gl_user), gl_token, sizeof(gl_token)) && resolved_url[0]) {
                char auth_hdrs[640];
                snprintf(auth_hdrs, sizeof(auth_hdrs),
                         "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                         "Authorization: Bearer %s\r\n",
                         gl_token);

                DWORD redir_status = 0;
                char loc_url[1024] = {0};
                zc_http_exchange("GET", resolved_url, auth_hdrs, NULL, ZC_HTTP_FLAG_NO_AUTO_REDIRECT,
                                 &redir_status, loc_url, sizeof(loc_url), NULL, NULL);

                if (redir_status == 401 && !gl_refreshed) {
                    if (zc_try_refresh_gitlab_session(gl_token, gl_token, sizeof(gl_token)) && gl_token[0]) {
                        gl_refreshed = true;
                        snprintf(auth_hdrs, sizeof(auth_hdrs),
                                 "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                                 "Authorization: Bearer %s\r\n",
                                 gl_token);
                        redir_status = 0;
                        loc_url[0] = '\0';
                        zc_http_exchange("GET", resolved_url, auth_hdrs, NULL, ZC_HTTP_FLAG_NO_AUTO_REDIRECT,
                                         &redir_status, loc_url, sizeof(loc_url), NULL, NULL);
                    }
                }
                SecureZeroMemory(gl_token, sizeof(gl_token));

                if (redir_status == 401 || redir_status == 403 || redir_status == 404) {
                    SecureZeroMemory(auth_hdrs, sizeof(auth_hdrs));
                    break;
                }

                if (loc_url[0]) {
                    if (!zc_is_https_url(loc_url)) {
                        SecureZeroMemory(auth_hdrs, sizeof(auth_hdrs));
                        resolved_url[0] = '\0';
                        break;
                    }
                    snprintf(resolved_url, sizeof(resolved_url), "%s", loc_url);
                    dl_hdrs[0] = '\0';
                } else {
                    snprintf(dl_hdrs, sizeof(dl_hdrs), "%s", auth_hdrs);
                }
                SecureZeroMemory(auth_hdrs, sizeof(auth_hdrs));
            }
        } else if (!is_lite && api_asset_url && api_asset_url[0]) {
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
                bool ok_ex = zc_http_exchange("GET", api_asset_url, auth_hdrs, NULL, ZC_HTTP_FLAG_NO_AUTO_REDIRECT,
                                              &redir_status, loc_url, sizeof(loc_url), NULL, NULL);
                SecureZeroMemory(auth_hdrs, sizeof(auth_hdrs));

                if (!ok_ex || redir_status == 401 || redir_status == 403 || redir_status == 404) {
                    if (redir_status == 401 || redir_status == 403 || redir_status == 404) break;
                    continue;
                }
                if (loc_url[0]) {
                    if (!zc_is_https_url(loc_url)) {
                        resolved_url[0] = '\0';
                        break;
                    }
                    snprintf(resolved_url, sizeof(resolved_url), "%s", loc_url);
                }
            }
        }
#else
        (void)api_asset_url;
#endif

        if (!resolved_url[0] || !zc_is_https_url(resolved_url)) {
            SecureZeroMemory(dl_hdrs, sizeof(dl_hdrs));
            continue;
        }

        char tls_dl_hdrs[640];
        snprintf(tls_dl_hdrs, sizeof(tls_dl_hdrs), "%s", dl_hdrs);

        if (!zc_is_winxp_or_older()) {
            bool no_proxy = (attempt != 2);
            IDispatch *pDisp = NULL;
            bool did_coinit = false;
            if (zc_com_http_create(&pDisp, &did_coinit)) {
                bool open_sent = false;
                if (SUCCEEDED(zc_com_http_open(pDisp, "GET", resolved_url, false))) {
                    zc_com_http_configure(pDisp, true, false, no_proxy, 15000, 120000);
                    zc_com_http_apply_headers(pDisp, dl_hdrs);
                    SecureZeroMemory(dl_hdrs, sizeof(dl_hdrs));
                    if (SUCCEEDED(zc_com_http_send(pDisp, NULL))) {
                        open_sent = true;
                    }
                } else {
                    SecureZeroMemory(dl_hdrs, sizeof(dl_hdrs));
                }

                if (open_sent) {
                    DWORD status_code = 0;
                    if (!zc_com_http_get_status(pDisp, &status_code) || status_code == 200) {
                        char cl_buf[64] = {0};
                        DWORD content_len = 0;
                        if (zc_com_http_get_header(pDisp, L"Content-Length", cl_buf, sizeof(cl_buf))) {
                            unsigned long parsed_cl = strtoul(cl_buf, NULL, 10);
                            if (parsed_cl > 0 && parsed_cl <= 512UL * 1024UL * 1024UL) {
                                content_len = (DWORD)parsed_cl;
                            }
                        }
                        bool has_content_len = (content_len > 0);

                        FILE *fp = fopen(target_dl_path, "wb");
                        if (fp) {
                            DWORD total_downloaded = 0;
                            bool chunk_ok = true;
                            IStream *pStream = zc_com_http_get_stream(pDisp);
                            if (pStream) {
                                char chunk[16384];
                                ULONG bytes_read = 0;
                                while (SUCCEEDED(pStream->lpVtbl->Read(pStream, chunk, (ULONG)sizeof(chunk), &bytes_read)) && bytes_read > 0) {
                                    if ((uint64_t)total_downloaded + (uint64_t)bytes_read > 512ULL * 1024ULL * 1024ULL) {
                                        chunk_ok = false;
                                        break;
                                    }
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
                                pStream->lpVtbl->Release(pStream);
                            } else {
                                char *mem_body = NULL;
                                size_t mem_len = 0;
                                if (zc_com_http_read_bytes_to_mem(pDisp, &mem_body, &mem_len, 512u * 1024u * 1024u) && mem_body) {
                                    if (fwrite(mem_body, 1, mem_len, fp) == mem_len) {
                                        total_downloaded = (DWORD)mem_len;
                                    } else {
                                        chunk_ok = false;
                                    }
                                    free(mem_body);
                                } else {
                                    chunk_ok = false;
                                }
                            }

                            fclose(fp);
                            zc_com_http_destroy(pDisp, did_coinit);

                            if (chunk_ok && total_downloaded > 200000) {
                                SecureZeroMemory(tls_dl_hdrs, sizeof(tls_dl_hdrs));
                                download_ok = true;
                                break;
                            }
                            DeleteFileA(target_dl_path);
                            pDisp = NULL;
                        }
                    }
                }
                if (pDisp) zc_com_http_destroy(pDisp, did_coinit);
            } else {
                SecureZeroMemory(dl_hdrs, sizeof(dl_hdrs));
            }
        } else {
            SecureZeroMemory(dl_hdrs, sizeof(dl_hdrs));
        }

        {
            DWORD tls_status = 0;
            unsigned long dl_bytes = 0, exp_bytes = 0;
            bool has_exp = false;
            bool ok_tls = zc_tls12_http_download_file(
                resolved_url, tls_dl_hdrs, target_dl_path,
                zc_tls12_dl_progress_cb, NULL,
                &tls_status, &dl_bytes, &exp_bytes, &has_exp, 512UL * 1024UL * 1024UL
            );
            SecureZeroMemory(tls_dl_hdrs, sizeof(tls_dl_hdrs));
            if (ok_tls && tls_status == 200 && dl_bytes > 200000 && (!has_exp || dl_bytes == exp_bytes)) {
                download_ok = true;
                break;
            }
            DeleteFileA(target_dl_path);
        }
    }

    SetCursor(hPrevCursor);

    if (!download_ok) {
        update_status_modal_close(parent_hwnd);
        DeleteFileA(target_dl_path);
        char fail_msg[256];
        snprintf(fail_msg, sizeof(fail_msg),
                 "Could not download the update package after 3 attempts.\nPlease check your connection or download directly from %s.",
                 prov_name);
        show_themed_notice_dialog(parent_hwnd, "Update Download Failed", "Download Interrupted", fail_msg);
        ShellExecuteA(parent_hwnd, "open", (html_url && html_url[0]) ? html_url : repo_fallback, NULL, NULL, SW_SHOWNORMAL);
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
            ShellExecuteA(parent_hwnd, "open", (html_url && html_url[0]) ? html_url : repo_fallback, NULL, NULL, SW_SHOWNORMAL);
            return;
        }
    }

    // Verify full PE32/PE32+ header & size (200 KB..512 MB, MZ, e_lfanew, PE\0\0, Machine, non-DLL EXE)
    update_status_modal_set_text("Verifying binary integrity...");
    char verify_err[256] = {0};
    if (!zc_verify_pe_executable_file(new_path, verify_err, sizeof(verify_err))) {
        update_status_modal_close(parent_hwnd);
        DeleteFileA(new_path);
        char body_msg[384];
        snprintf(body_msg, sizeof(body_msg), "%s\nOpening release page...",
                 verify_err[0] ? verify_err : "The downloaded binary appears to be corrupted or invalid.");
        show_themed_notice_dialog(parent_hwnd, "Update Verification Failed", "Invalid Binary", body_msg);
        ShellExecuteA(parent_hwnd, "open", (html_url && html_url[0]) ? html_url : repo_fallback, NULL, NULL, SW_SHOWNORMAL);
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
            const char *view_lbl = (data && data->res.provider == ZC_PROVIDER_GITLAB) ? "View on GitLab" : "View on GitHub";
            data->hwnd_btn_github = CreateWindowA("BUTTON", view_lbl, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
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
                zc_modal_close_and_restore_owner(hwnd);
                return 0;
            }
            break;
        }

        case WM_COMMAND: {
            int cmd = LOWORD(wParam);
            if (cmd == ID_UPDATE_BTN_NOW) {
                if (data) {
                    char url[512], api_url[256], asset[128], html[256];
                    zc_update_provider_t prov = data->res.provider;
                    snprintf(url, sizeof(url), "%s", data->res.download_url);
                    snprintf(api_url, sizeof(api_url), "%s", data->res.api_asset_url);
                    snprintf(asset, sizeof(asset), "%s", data->res.asset_name);
                    snprintf(html, sizeof(html), "%s", data->res.html_url);
                    HWND p = data->res.parent_hwnd;
                    data->is_done = true;
                    zc_modal_close_and_restore_owner(hwnd);
                    download_and_apply_update(p, prov, url, api_url, asset, html, g_ui_state.is_lite);
                }
                return 0;
            } else if (cmd == ID_UPDATE_BTN_GITHUB) {
                if (data) {
                    const char *repo_url = (data->res.provider == ZC_PROVIDER_GITLAB)
                        ? zc_get_gitlab_repo_url(g_ui_state.is_lite)
                        : zc_get_github_repo_url(g_ui_state.is_lite);
                    ShellExecuteA(hwnd, "open", (data->res.html_url[0]) ? data->res.html_url : repo_url, NULL, NULL, SW_SHOWNORMAL);
                    data->is_done = true;
                    zc_modal_close_and_restore_owner(hwnd);
                }
                return 0;
            } else if (cmd == ID_UPDATE_BTN_LATER || cmd == IDCANCEL) {
                if (data) data->is_done = true;
                zc_modal_close_and_restore_owner(hwnd);
                return 0;
            }
            break;
        }

        case WM_CLOSE: {
            if (data) data->is_done = true;
            zc_modal_close_and_restore_owner(hwnd);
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
        if (!IsWindowEnabled(parent_hwnd)) EnableWindow(parent_hwnd, TRUE);
        SetForegroundWindow(parent_hwnd);
    }
}

static void zc_tls12_dl_progress_cb(unsigned long downloaded, unsigned long total, bool has_total, void *ctx) {
    (void)ctx;
    char prog_msg[128];
    if (has_total && total > 0) {
        int pct = (int)((double)downloaded * 100.0 / (double)total);
        if (pct > 100) pct = 100;
        snprintf(prog_msg, sizeof(prog_msg), "Downloading update: %lu KB / %lu KB...",
                 downloaded / 1024UL, total / 1024UL);
        update_status_modal_set_progress(pct);
    } else {
        snprintf(prog_msg, sizeof(prog_msg), "Downloading update: %lu KB...", downloaded / 1024UL);
        update_status_modal_set_progress(-1);
    }
    update_status_modal_set_text(prog_msg);

    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

/* ========================================================================= */
/* COM HTTPS TLS 1.2 Helper (WinXP SP3+ BearSSL / Vista+ / Win7..11 Safe)    */
/* ========================================================================= */
static bool zc_com_http_get_tls12(
    const char *url,
    const char *headers,
    bool no_proxy,
    DWORD *out_status,
    char *out_buf,
    size_t buf_cap,
    DWORD *out_len,
    DWORD *out_last_err
) {
    if (out_status) *out_status = 0;
    if (out_len) *out_len = 0;
    if (out_last_err) *out_last_err = 0;
    if (!url || !url[0] || !out_buf || buf_cap < 2) return false;
    if (_strnicmp(url, "https://", 8) != 0) return false;

    if (zc_is_winxp_or_older()) {
        char *tls_buf = NULL;
        size_t tls_len = 0;
        bool tls_ok = zc_tls12_http_request(
            "GET", url, headers, NULL, true,
            out_status, NULL, 0, &tls_buf, &tls_len, buf_cap - 1
        );
        if (tls_ok && tls_buf) {
            size_t cpy = (tls_len < buf_cap - 1) ? tls_len : (buf_cap - 1);
            if (cpy > 0) memcpy(out_buf, tls_buf, cpy);
            out_buf[cpy] = '\0';
            if (out_len) *out_len = (DWORD)cpy;
            free(tls_buf);
            return true;
        }
        if (tls_buf) free(tls_buf);
        return false;
    }

    IDispatch *pDisp = NULL;
    bool did_coinit = false;
    bool ok = false;
    DWORD last_err = 0;

    if (zc_com_http_create(&pDisp, &did_coinit)) {
        HRESULT hr = zc_com_http_open(pDisp, "GET", url, false);
        if (SUCCEEDED(hr)) {
            zc_com_http_configure(pDisp, true, false, no_proxy, 5000, 7000);
            zc_com_http_apply_headers(pDisp, headers);
            hr = zc_com_http_send(pDisp, NULL);
            if (SUCCEEDED(hr)) {
                DWORD status = 0;
                if (zc_com_http_get_status(pDisp, &status) && out_status) {
                    *out_status = status;
                }
                char *tmp_buf = NULL;
                size_t tmp_len = 0;
                if (zc_com_http_read_bytes_to_mem(pDisp, &tmp_buf, &tmp_len, buf_cap - 1) && tmp_buf) {
                    memcpy(out_buf, tmp_buf, tmp_len);
                    out_buf[tmp_len] = '\0';
                    if (out_len) *out_len = (DWORD)tmp_len;
                    free(tmp_buf);
                    ok = true;
                } else {
                    last_err = (DWORD)(hr & 0xFFFFu);
                }
            } else {
                last_err = (DWORD)(hr & 0xFFFFu);
            }
        } else {
            last_err = (DWORD)(hr & 0xFFFFu);
        }
        zc_com_http_destroy(pDisp, did_coinit);
    } else {
        last_err = GetLastError();
    }

    if (!ok) {
        char *tls_buf = NULL;
        size_t tls_len = 0;
        if (out_status) *out_status = 0;
        if (zc_tls12_http_request(
                "GET", url, headers, NULL, true,
                out_status, NULL, 0, &tls_buf, &tls_len, buf_cap - 1) && tls_buf) {
            size_t cpy = (tls_len < buf_cap - 1) ? tls_len : (buf_cap - 1);
            if (cpy > 0) memcpy(out_buf, tls_buf, cpy);
            out_buf[cpy] = '\0';
            if (out_len) *out_len = (DWORD)cpy;
            free(tls_buf);
            if (out_last_err) *out_last_err = 0;
            return true;
        }
        if (tls_buf) free(tls_buf);
    }

    if (out_last_err) *out_last_err = last_err;
    return ok;
}

/* ========================================================================= */
/* Update Check Thread Worker (Dual Provider: GitHub <-> GitLab)             */
/* ========================================================================= */
static bool fetch_release_from_provider(zc_update_provider_t provider, bool is_lite, bool is_manual, ZCUpdateCheckResult *out_res) {
    if (!out_res) return false;
    memset(out_res, 0, sizeof(*out_res));
    out_res->provider = provider;

    char *json_buf = (char*)malloc(65536);
    if (!json_buf) {
        out_res->network_ok = false;
        return false;
    }

    const char *prov_name = (provider == ZC_PROVIDER_GITLAB) ? "GitLab" : "GitHub";
    const char *api_url = (provider == ZC_PROVIDER_GITLAB)
        ? zc_get_gitlab_api_url(is_lite)
        : zc_get_github_api_url(is_lite);

    bool fetch_success = false;
#ifndef ZC_BUILD_LITE
    bool gl_refreshed = false;
#endif
    for (int attempt = 1; attempt <= 2; attempt++) {
        if (is_manual) {
            char status_txt[128];
            if (attempt == 1) {
                snprintf(status_txt, sizeof(status_txt), "Connecting to %s Releases...", prov_name);
            } else {
                snprintf(status_txt, sizeof(status_txt), "%s slow, retrying (%d/2)...", prov_name, attempt);
            }
            update_status_modal_set_text(status_txt);
        }

        bool no_proxy = (attempt != 1);

        char headers[640];
        char used_gl_token[512] = {0};
        if (provider == ZC_PROVIDER_GITLAB) {
#ifndef ZC_BUILD_LITE
            char gl_user[64] = {0}, gl_token[512] = {0};
            if (!is_lite && zc_config_get_gitlab_session(gl_user, sizeof(gl_user), gl_token, sizeof(gl_token))) {
                snprintf(used_gl_token, sizeof(used_gl_token), "%s", gl_token);
                snprintf(headers, sizeof(headers),
                         "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                         "Accept: application/json\r\n"
                         "Authorization: Bearer %s\r\n",
                         gl_token);
            } else {
                snprintf(headers, sizeof(headers),
                         "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                         "Accept: application/json\r\n");
            }
            SecureZeroMemory(gl_token, sizeof(gl_token));
#else
            snprintf(headers, sizeof(headers),
                     "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                     "Accept: application/json\r\n");
#endif
        } else {
#ifndef ZC_BUILD_LITE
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
#else
            snprintf(headers, sizeof(headers),
                     "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                     "Accept: application/vnd.github.v3+json\r\n");
#endif
        }

        DWORD status_code = 0;
        DWORD total_read = 0;
        DWORD wh_err = 0;
        bool wh_ok = zc_com_http_get_tls12(api_url, headers, no_proxy, &status_code, json_buf, 65536, &total_read, &wh_err);
        SecureZeroMemory(headers, sizeof(headers));

        if (!wh_ok) {
            SecureZeroMemory(used_gl_token, sizeof(used_gl_token));
            if (wh_err == 12157 || wh_err == 12175) {
                out_res->tls_unsupported = true;
                break;
            }
            if (wh_err == 12007 /* NAME_NOT_RESOLVED */ ||
                wh_err == 12029 /* CANNOT_CONNECT */) {
                break;
            }
            if (attempt < 2) { Sleep(300); continue; }
            break;
        }

        out_res->http_status = status_code;
#ifndef ZC_BUILD_LITE
        if (provider == ZC_PROVIDER_GITLAB && !is_lite && status_code == 401 && !gl_refreshed && used_gl_token[0]) {
            bool ref_ok = zc_try_refresh_gitlab_session(used_gl_token, NULL, 0);
            SecureZeroMemory(used_gl_token, sizeof(used_gl_token));
            if (ref_ok) {
                gl_refreshed = true;
                attempt = 0;
                continue;
            }
            out_res->network_ok = true;
            out_res->has_release = false;
            out_res->update_available = false;
            free(json_buf);
            return false;
        }
#endif
        SecureZeroMemory(used_gl_token, sizeof(used_gl_token));
        if (status_code == 404 || status_code == 401 || status_code == 403) {
            out_res->network_ok = true;
            out_res->has_release = false;
            out_res->update_available = false;
            free(json_buf);
            return false;
        } else if (status_code != 200) {
            if (attempt < 2) { Sleep(300); continue; }
            break;
        }

        if (total_read > 0) {
            fetch_success = true;
            break;
        }

        if (attempt < 2) Sleep(300);
    }

    if (!fetch_success) {
        free(json_buf);
        out_res->network_ok = false;
        return false;
    }

    out_res->network_ok = true;
    out_res->has_release = extract_json_value(json_buf, "tag_name", out_res->latest_tag, sizeof(out_res->latest_tag), false);
    if (out_res->has_release) {
        extract_json_value(json_buf, "name", out_res->release_title, sizeof(out_res->release_title), false);

        if (provider == ZC_PROVIDER_GITLAB) {
            const char *links_obj = strstr(json_buf, "\"_links\":");
            if (!links_obj || !extract_json_value(links_obj, "self", out_res->html_url, sizeof(out_res->html_url), false)) {
                snprintf(out_res->html_url, sizeof(out_res->html_url), "%s/-/releases/%s",
                         zc_get_gitlab_repo_url(is_lite), out_res->latest_tag);
            }
            if (!extract_json_value(json_buf, "description", out_res->release_notes, sizeof(out_res->release_notes), true)) {
                extract_json_value(json_buf, "body", out_res->release_notes, sizeof(out_res->release_notes), true);
            }
        } else {
            extract_json_value(json_buf, "html_url", out_res->html_url, sizeof(out_res->html_url), false);
            extract_json_value(json_buf, "body", out_res->release_notes, sizeof(out_res->release_notes), true);
        }

        select_best_release_asset(json_buf, provider,
                                  out_res->download_url, sizeof(out_res->download_url),
                                  out_res->api_asset_url, sizeof(out_res->api_asset_url),
                                  out_res->asset_name, sizeof(out_res->asset_name), is_lite);

        int cmp = compare_semver_tags(ZC_APP_VERSION_STR, out_res->latest_tag);
        out_res->update_available = (cmp > 0);
    } else {
        out_res->update_available = false;
    }

    free(json_buf);
    return out_res->has_release;
}

static void pick_better_release_result(const ZCUpdateCheckResult *primary, const ZCUpdateCheckResult *backup, ZCUpdateCheckResult *dst) {
    if (primary->has_release && backup->has_release) {
        int cmp = compare_semver_tags(primary->latest_tag, backup->latest_tag);
        if (cmp > 0 || (backup->update_available && !primary->update_available)) {
            *dst = *backup;
            return;
        }
        *dst = *primary;
        return;
    }
    if (backup->has_release) {
        *dst = *backup;
        return;
    }
    if (primary->has_release) {
        *dst = *primary;
        return;
    }
    if (backup->network_ok && !primary->network_ok) {
        *dst = *backup;
        return;
    }
    *dst = *primary;
}

static DWORD WINAPI UpdateCheckThreadProc(LPVOID lpParam) {
    ZCUpdateCheckResult *res = (ZCUpdateCheckResult*)lpParam;
    if (!res) return 0;

    HWND parent = res->parent_hwnd;
    bool is_manual = res->is_manual;
    bool is_lite = g_ui_state.is_lite;

    if (!is_manual) {
        Sleep(1200);
    }

    ZCUpdateCheckResult *chosen = (ZCUpdateCheckResult*)calloc(1, sizeof(ZCUpdateCheckResult));
    ZCUpdateCheckResult *primary = (ZCUpdateCheckResult*)calloc(1, sizeof(ZCUpdateCheckResult));
    ZCUpdateCheckResult *backup  = (ZCUpdateCheckResult*)calloc(1, sizeof(ZCUpdateCheckResult));
    if (!chosen || !primary || !backup) {
        free(chosen); free(primary); free(backup);
        free(res);
        s_update_check_busy = 0;
        return 0;
    }

    if (is_lite) {
        fetch_release_from_provider(ZC_PROVIDER_GITHUB, true, is_manual, primary);
        if (!primary->tls_unsupported && (!primary->network_ok || !primary->has_release || !primary->update_available)) {
            fetch_release_from_provider(ZC_PROVIDER_GITLAB, true, is_manual, backup);
            pick_better_release_result(primary, backup, chosen);
        } else {
            *chosen = *primary;
        }
    } else {
#ifndef ZC_BUILD_LITE
        bool has_gh = zc_config_has_github_session();
        bool has_gl = zc_config_has_gitlab_session();

        if (!has_gh && !has_gl) {
            fetch_release_from_provider(ZC_PROVIDER_GITLAB, false, is_manual, primary);
            if (!primary->has_release && !primary->tls_unsupported) {
                fetch_release_from_provider(ZC_PROVIDER_GITHUB, false, is_manual, backup);
                pick_better_release_result(primary, backup, chosen);
            } else {
                *chosen = *primary;
            }
            if (!chosen->has_release && chosen->network_ok &&
                (chosen->http_status == 401 || chosen->http_status == 403 || chosen->http_status == 404)) {
                chosen->provider = ZC_PROVIDER_GITLAB;
                chosen->http_status = 401;
            }
        } else if (has_gh && has_gl) {
            fetch_release_from_provider(ZC_PROVIDER_GITHUB, false, is_manual, primary);
            if (!primary->tls_unsupported && (!primary->network_ok || !primary->has_release || !primary->update_available)) {
                fetch_release_from_provider(ZC_PROVIDER_GITLAB, false, is_manual, backup);
                pick_better_release_result(primary, backup, chosen);
            } else {
                *chosen = *primary;
            }
        } else if (has_gh) {
            fetch_release_from_provider(ZC_PROVIDER_GITHUB, false, is_manual, primary);
            if (!primary->has_release && !primary->tls_unsupported) {
                fetch_release_from_provider(ZC_PROVIDER_GITLAB, false, is_manual, backup);
                *chosen = backup->has_release ? *backup : *primary;
            } else {
                *chosen = *primary;
            }
        } else {
            fetch_release_from_provider(ZC_PROVIDER_GITLAB, false, is_manual, primary);
            if (!primary->has_release && !primary->tls_unsupported) {
                fetch_release_from_provider(ZC_PROVIDER_GITHUB, false, is_manual, backup);
                *chosen = backup->has_release ? *backup : *primary;
            } else {
                *chosen = *primary;
            }
        }
#else
        chosen->network_ok = true;
        chosen->has_release = false;
#endif
    }

    chosen->parent_hwnd = parent;
    chosen->is_manual = is_manual;
    *res = *chosen;
    free(primary);
    free(backup);
    free(chosen);

    HWND target = (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) ? g_ui_state.hwnd : res->parent_hwnd;
    if (target && IsWindow(target) && PostMessageA(target, WM_APP_UPDATE_CHECK_DONE, 0, (LPARAM)res)) {
        return 0;
    }
    free(res);
    s_update_check_busy = 0;
    return 0;
}

void zc_trigger_update_check(HWND parent_hwnd, bool is_manual) {
    if (InterlockedCompareExchange(&s_update_check_busy, 1, 0) != 0) {
        return;
    }

    if (is_manual) {
        update_status_modal_show(parent_hwnd, "Checking for Updates", "Connecting to release servers...");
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
            const char *msg = res->tls_unsupported
                ? "This Windows 7/XP system does not have TLS 1.2 enabled for GitHub/GitLab HTTPS.\n\nInstall the Windows 7 TLS 1.2 update (KB3140245) or check releases manually in a modern browser."
                : "Could not connect to GitHub or GitLab Releases. Please check your internet connection.";
            show_themed_notice_dialog(res->parent_hwnd, "Update Check Failed",
                                      res->tls_unsupported ? "TLS 1.2 Not Available" : "Connection Error",
                                      msg);
        }
        free(res);
        return;
    }

    if (!res->has_release) {
#ifndef ZC_BUILD_LITE
        if (!g_ui_state.is_lite && (res->http_status == 404 || res->http_status == 401 || res->http_status == 403 || res->http_status == 0)) {
            char gh_user[64] = {0}, gl_user[64] = {0};
            bool has_gh = zc_config_get_github_session(gh_user, sizeof(gh_user), NULL, 0);
            bool has_gl = zc_config_get_gitlab_session(gl_user, sizeof(gl_user), NULL, 0);
            char warn_body[768];
            const char *btn_lbl = "Connect to GitLab...";
            bool connect_gitlab = true;

            if (!has_gh && !has_gl) {
                snprintf(warn_body, sizeof(warn_body),
                         "Could not connect to the private ZuCompleluxe repository.\n\n"
                         "You must connect your GitLab (or GitHub) account to access updates for ZuCompleluxe Full Edition.\n"
                         "Both 'Connect to GitHub...' and 'Connect to GitLab...' are available under the Help menu.\n\n"
                         "Note: ZuCompleluxe Full Edition is intended exclusively for beta-testers. "
                         "If you are not a beta-tester, please use ZuCompleluxe Lite instead.");
            } else if (has_gh && !has_gl) {
                snprintf(warn_body, sizeof(warn_body),
                         "GitHub (@%s) returned HTTP %lu and no GitLab backup session is connected.\n\n"
                         "ZuCompleluxe Full Edition supports both GitHub and GitLab private repositories for beta-testers. "
                         "Connect GitLab as a backup below (or via Help -> Connect to GitLab...).",
                         gh_user, (unsigned long)res->http_status);
            } else if (!has_gh && has_gl) {
                connect_gitlab = false;
                btn_lbl = "Connect to GitHub...";
                snprintf(warn_body, sizeof(warn_body),
                         "Signed into GitLab as @%s, but the private repository check returned HTTP %lu (or no published release yet).\n\n"
                         "Check your GitLab repository permissions or connect GitHub as an alternate source.",
                         gl_user, (unsigned long)res->http_status);
            } else {
                snprintf(warn_body, sizeof(warn_body),
                         "Signed into GitHub (@%s) and GitLab (@%s), but no accessible release was found (HTTP %lu).\n\n"
                         "If a token expired, reconnect via Help -> Connect to GitHub... or Connect to GitLab...",
                         gh_user, gl_user, (unsigned long)res->http_status);
            }

            HWND owner = res->parent_hwnd;
            free(res);
            if (zc_show_themed_notice_action_dialog(owner, "Repository Connection Required",
                                                    "Private Repository Access Required",
                                                    warn_body, 560,
                                                    btn_lbl, "Close", 160, 92)) {
                bool ok = connect_gitlab ? zc_show_gitlab_connect_dialog(owner)
                                         : zc_show_github_connect_dialog(owner);
                if (ok) {
                    zc_trigger_update_check(owner, true);
                }
            }
            return;
        }
#endif
        if (res->is_manual) {
            show_themed_notice_dialog(res->parent_hwnd, "No Releases Found", "Up to Date",
                                      "No published releases were found on GitHub or GitLab.");
        }
        free(res);
        return;
    }

    if (res->update_available) {
        if (g_zc_auto_update_mode == ZC_AUTO_UPDATE_SILENT && !res->is_manual) {
            // Auto install in silent mode
            download_and_apply_update(res->parent_hwnd, res->provider, res->download_url, res->api_asset_url, res->asset_name, res->html_url, g_ui_state.is_lite);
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
                zc_modal_close_and_restore_owner(hwnd);
                return 0;
            }
            break;
        }

        case WM_COMMAND: {
            int cmd = LOWORD(wParam);
            if (cmd == IDOK || cmd == IDCANCEL) {
                if (data) data->is_done = true;
                zc_modal_close_and_restore_owner(hwnd);
                return 0;
            }
            break;
        }

        case WM_CLOSE: {
            if (data) data->is_done = true;
            zc_modal_close_and_restore_owner(hwnd);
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
                zc_modal_close_and_restore_owner(hdlg);
                break;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    if (hwnd_owner && IsWindow(hwnd_owner)) {
        if (parent_was_enabled && !IsWindowEnabled(hwnd_owner)) EnableWindow(hwnd_owner, TRUE);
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
    HWND hwnd_btn_gitlab;
    HWND hwnd_btn_close;
    RECT rc_dev_gh;
    RECT rc_dev_gl;
    bool hover_dev_gh;
    bool hover_dev_gl;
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
            zc_clay_layout_about(580, 0, &clay);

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
            data->hwnd_btn_gitlab = CreateWindowA(
                "BUTTON", "GitLab", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                clay.rc_btn_gitlab.left, clay.rc_btn_gitlab.top,
                clay.rc_btn_gitlab.right - clay.rc_btn_gitlab.left,
                clay.rc_btn_gitlab.bottom - clay.rc_btn_gitlab.top,
                hwnd, (HMENU)ID_ABOUT_BTN_GITLAB, hinst, NULL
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
                if (data->hwnd_btn_gitlab && IsWindow(data->hwnd_btn_gitlab)) {
                    SetWindowPos(data->hwnd_btn_gitlab, NULL, clay.rc_btn_gitlab.left, clay.rc_btn_gitlab.top,
                                 clay.rc_btn_gitlab.right - clay.rc_btn_gitlab.left,
                                 clay.rc_btn_gitlab.bottom - clay.rc_btn_gitlab.top,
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
            DrawTextA(mem_dc, "Version " ZC_APP_VERSION_STR, -1, &clay.rc_version, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

            /* 4. Concise 2-Line Summary (Clay Layout) */
            SetTextColor(mem_dc, th->text_secondary);
            SelectObject(mem_dc, g_ui_state.font_primary_regular);
            const char *desc = (data && data->is_lite)
                ? "A native modding utility for patching custom resolutions, 12-ball colors, multi-path (4-10 curves), priority layers & Affinity blend modes, and custom maps into Zuma Deluxe."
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
                { "Author / Creator:",  "Rizky Bayuu" },
                { "Target Game:",       "PopCap Zuma Deluxe (1.0 / 1.1.0.0)" },
                { "UI Layout Engine:",  "Clay UI by Nic Barker (zlib License)" },
                { "Display & Media:",   (data && data->is_lite) ? "Any W x H Resolution, Dynamic Widescreen UI Layout, 32-bit RGBA" : "Any W x H Resolution, Universal WebP Loader & Player, Stacked Overlays, 32-bit RGBA" },
                { "Engine Expansion:",  (data && data->is_lite)
                    ? "17 Active DLLs: zumadllchecker, zumaextracolor (12-Ball Colors), zumaextracurve (4-10 Curves), zumapriority, zumablends (33 Affinity Blends), zumacustommap, zumacplxcredit, zumatestingkit, zumadisplay, zumareshandler, zumapathattr, zumaextraoption, zumacolorblind, zumaerrorreport, zumaextraskin, zumacustompath, zumacolorramp.\n(Omitted in Lite: zumawebploader, zumawebpplayer, zumaoverlay, zumatransition)"
                    : "21 Active DLLs: zumadllchecker, zumaextracolor, zumaextracurve, zumapriority, zumablends (33 Affinity Blends), zumacustommap, zumacplxcredit, zumatestingkit, zumadisplay, zumareshandler, zumapathattr, zumawebploader, zumawebpplayer, zumaoverlay, zumatransition, zumaextraoption, zumacolorblind, zumaerrorreport, zumaextraskin, zumacustompath, zumacolorramp" },
                { "Software License:",  "GPLv3 License (Copyleft Open Source)" },
                { "Copyright:",         "Copyright (c) 2026 Rizky Bayuu. All rights reserved." }
            };

            for (int i = 0; i < 7; ++i) {
                bool is_multiline = (i == 3 || i == 4);
                SetTextColor(mem_dc, th->text_secondary);
                SelectObject(mem_dc, g_ui_state.font_primary_bold);
                DrawTextA(mem_dc, s_info_rows[i].label, -1, &clay.rc_info_row_lbl[i],
                          DT_SINGLELINE | DT_LEFT | (is_multiline ? DT_TOP : DT_VCENTER) | DT_NOPREFIX | DT_END_ELLIPSIS);

                SetTextColor(mem_dc, th->text_primary);
                SelectObject(mem_dc, g_ui_state.font_primary_regular);
                DrawTextA(mem_dc, s_info_rows[i].val, -1, &clay.rc_info_row_val[i],
                          is_multiline ? (DT_WORDBREAK | DT_LEFT | DT_TOP | DT_NOPREFIX)
                                       : (DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS));

                if (i == 0 && data) {
                    SIZE txt_sz = {0};
                    GetTextExtentPoint32A(mem_dc, s_info_rows[0].val, (int)strlen(s_info_rows[0].val), &txt_sz);
                    int cy = (clay.rc_info_row_val[0].top + clay.rc_info_row_val[0].bottom) / 2;
                    int x0 = clay.rc_info_row_val[0].left + txt_sz.cx + 8;
                    data->rc_dev_gh = (RECT){ x0, cy - 10, x0 + 20, cy + 10 };
                    data->rc_dev_gl = (RECT){ x0 + 24, cy - 10, x0 + 44, cy + 10 };

                    for (int b = 0; b < 2; ++b) {
                        const RECT *brc = (b == 0) ? &data->rc_dev_gh : &data->rc_dev_gl;
                        bool bhover = (b == 0) ? data->hover_dev_gh : data->hover_dev_gl;
                        COLORREF pill_col = bhover
                            ? (is_dark ? RGB(52, 60, 76) : RGB(224, 232, 245))
                            : card_bg;
                        if (bhover) {
                            HBRUSH hbr = CreateSolidBrush(pill_col);
                            HPEN hp = CreatePen(PS_SOLID, 1, th->text_accent_blue);
                            HBRUSH obr = (HBRUSH)SelectObject(mem_dc, hbr);
                            HPEN op = (HPEN)SelectObject(mem_dc, hp);
                            RoundRect(mem_dc, brc->left, brc->top, brc->right, brc->bottom, 5, 5);
                            SelectObject(mem_dc, obr);
                            SelectObject(mem_dc, op);
                            DeleteObject(hbr);
                            DeleteObject(hp);
                        }
                        enum { AB_ICON_SZ = 16 };
                        uint8_t rgba[AB_ICON_SZ * AB_ICON_SZ * 4];
                        uint32_t bgra[AB_ICON_SZ * AB_ICON_SZ];
                        if (b == 0) {
                            if (is_dark) zc_brand_render_github_rgba(rgba, AB_ICON_SZ, 240, 244, 250);
                            else         zc_brand_render_github_rgba(rgba, AB_ICON_SZ, 36, 41, 47);
                        } else {
                            zc_brand_render_gitlab_rgba(rgba, AB_ICON_SZ);
                        }
                        zc_brand_blend_over_bgra(bgra, rgba, AB_ICON_SZ, AB_ICON_SZ, (uint32_t)pill_col);
                        BITMAPINFO bmi;
                        memset(&bmi, 0, sizeof(bmi));
                        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                        bmi.bmiHeader.biWidth = AB_ICON_SZ;
                        bmi.bmiHeader.biHeight = -AB_ICON_SZ;
                        bmi.bmiHeader.biPlanes = 1;
                        bmi.bmiHeader.biBitCount = 32;
                        bmi.bmiHeader.biCompression = BI_RGB;
                        SetDIBitsToDevice(mem_dc, brc->left + 2, brc->top + 2, AB_ICON_SZ, AB_ICON_SZ,
                                          0, 0, 0, AB_ICON_SZ, bgra, &bmi, DIB_RGB_COLORS);
                    }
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
                } else if (cid == ID_ABOUT_BTN_GITHUB || cid == ID_ABOUT_BTN_GITLAB) {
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

        case WM_MOUSEMOVE: {
            if (data) {
                POINT pt = { (int)(short)LOWORD(lParam), (int)(short)HIWORD(lParam) };
                bool h_gh = PtInRect(&data->rc_dev_gh, pt);
                bool h_gl = PtInRect(&data->rc_dev_gl, pt);
                if (h_gh != data->hover_dev_gh) {
                    data->hover_dev_gh = h_gh;
                    InvalidateRect(hwnd, &data->rc_dev_gh, FALSE);
                }
                if (h_gl != data->hover_dev_gl) {
                    data->hover_dev_gl = h_gl;
                    InvalidateRect(hwnd, &data->rc_dev_gl, FALSE);
                }
            }
            return 0;
        }

        case WM_SETCURSOR: {
            if (data && LOWORD(lParam) == HTCLIENT) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                if (PtInRect(&data->rc_dev_gh, pt) || PtInRect(&data->rc_dev_gl, pt)) {
                    SetCursor(LoadCursor(NULL, IDC_HAND));
                    return TRUE;
                }
            }
            break;
        }

        case WM_LBUTTONUP: {
            if (data) {
                POINT pt = { (int)(short)LOWORD(lParam), (int)(short)HIWORD(lParam) };
                if (PtInRect(&data->rc_dev_gh, pt)) {
                    ShellExecuteA(hwnd, "open", "https://github.com/rizkybayuu", NULL, NULL, SW_SHOWNORMAL);
                    return 0;
                }
                if (PtInRect(&data->rc_dev_gl, pt)) {
                    ShellExecuteA(hwnd, "open", "https://gitlab.com/rizkybayuu", NULL, NULL, SW_SHOWNORMAL);
                    return 0;
                }
            }
            break;
        }

        case WM_KEYDOWN: {
            if (wParam == VK_ESCAPE) {
                if (data) data->is_done = true;
                zc_modal_close_and_restore_owner(hwnd);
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
            } else if (cmd == ID_ABOUT_BTN_GITLAB) {
                zc_open_gitlab(hwnd, data ? data->is_lite : false);
                return 0;
            } else if (cmd == ID_ABOUT_BTN_CLOSE || cmd == IDCANCEL || cmd == IDOK) {
                if (data) data->is_done = true;
                zc_modal_close_and_restore_owner(hwnd);
                return 0;
            }
            break;
        }

        case WM_CLOSE: {
            if (data) data->is_done = true;
            zc_modal_close_and_restore_owner(hwnd);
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
    zc_clay_layout_about(580, 0, &clay_calc);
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
        if (parent_was_enabled && !IsWindowEnabled(hwnd_owner)) EnableWindow(hwnd_owner, TRUE);
        SetForegroundWindow(hwnd_owner);
        SetFocus(hwnd_owner);
    }
}

void zc_open_kofi(HWND hwnd) {
    ShellExecuteA(hwnd, "open", ZC_KOFI_URL, NULL, NULL, SW_SHOWNORMAL);
}

void zc_open_github(HWND hwnd, bool is_lite) {
    ShellExecuteA(hwnd, "open", zc_get_github_repo_url(is_lite), NULL, NULL, SW_SHOWNORMAL);
}

void zc_open_gitlab(HWND hwnd, bool is_lite) {
    ShellExecuteA(hwnd, "open", zc_get_gitlab_repo_url(is_lite), NULL, NULL, SW_SHOWNORMAL);
}

#ifndef ZC_BUILD_LITE
/* ========================================================================= */
/* GitHub Account Connection Modal (Full Edition Only, 100% Clay Layout)     */
/* ========================================================================= */
#define ID_GH_BTN_PRIMARY   4051
#define ID_GH_BTN_SECONDARY 4052
#define ID_GH_BTN_CLOSE     4053
#define ZC_GH_CARET_TIMER   4059
#define ZC_GH_CLIENT_W      540
#define ZC_GH_CLIENT_H      300

typedef enum {
    GH_UI_IDLE = 0,
    GH_UI_DEVICE_WAIT = 1,
    GH_UI_BUSY = 2,
    GH_UI_CONNECTED = 3,
    GH_UI_TOKEN_INPUT = 4
} zc_gh_ui_mode_t;

typedef enum {
    GH_HIT_NONE = 0,
    GH_HIT_BTN_PRIMARY = 1,
    GH_HIT_BTN_SECONDARY = 2,
    GH_HIT_BTN_CLOSE = 3,
    GH_HIT_TOKEN_BOX = 4,
    GH_HIT_TOKEN_PASTE = 5
} GHHitId;

typedef struct {
    volatile LONG ref_cnt;
    volatile LONG cancelled;
    volatile LONG worker_id;
    CRITICAL_SECTION lock;
    HWND hwnd;
    zc_update_provider_t provider;
    zc_gh_ui_mode_t mode;
    bool authenticated;
    bool session_changed;
    bool repo_checked;
    bool repo_accessible;
    DWORD repo_status;
    bool is_done;
    char username[64];
    char user_code[32];
    char verification_uri[256];
    char pending_token[512];
    char status_line[256];
    char detail_line[512];
    GHHitId hovered_hit;
    GHHitId pressed_hit;
    bool tracking_mouse;
    bool token_focused;
    bool token_select_all;
    bool caret_visible;
    int token_cursor;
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
    zc_update_provider_t provider,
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

    char hdrs[640];
    DWORD u_status = 0;
    char *u_body = NULL;
    bool ok = false;
    bool user_ok = false;

    if (provider == ZC_PROVIDER_GITLAB) {
        snprintf(hdrs, sizeof(hdrs),
                 "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                 "Accept: application/json\r\n"
                 "Authorization: Bearer %s\r\n",
                 token);
        ok = zc_http_exchange("GET", "https://gitlab.com/api/v4/user", hdrs, NULL, 0,
                              &u_status, NULL, 0, &u_body, NULL);
        if (ok && u_status == 401) {
            if (u_body) { SecureZeroMemory(u_body, strlen(u_body)); free(u_body); u_body = NULL; }
            snprintf(hdrs, sizeof(hdrs),
                     "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                     "Accept: application/json\r\n"
                     "PRIVATE-TOKEN: %s\r\n",
                     token);
            ok = zc_http_exchange("GET", "https://gitlab.com/api/v4/user", hdrs, NULL, 0,
                                  &u_status, NULL, 0, &u_body, NULL);
        }
        if (out_user_status) *out_user_status = u_status;
        if (ok && u_status == 200 && u_body) {
            user_ok = extract_json_value(u_body, "username", out_login, login_sz, false);
        }
        if (u_body) {
            SecureZeroMemory(u_body, strlen(u_body));
            free(u_body);
        }
        if (user_ok) {
            DWORD r_status = 0;
            char *r_body = NULL;
            bool r_ex = zc_http_exchange("GET", ZC_GITLAB_PROJ_FULL_URL, hdrs, NULL, 0,
                                         &r_status, NULL, 0, &r_body, NULL);
            if (r_body) free(r_body);
            if (out_repo_status) *out_repo_status = r_status;
            if (out_repo_ok) *out_repo_ok = (r_ex && r_status == 200);
        }
    } else {
        snprintf(hdrs, sizeof(hdrs),
                 "User-Agent: ZuCompleluxe-Updater/" ZC_APP_VERSION_STR "\r\n"
                 "Accept: application/vnd.github.v3+json\r\n"
                 "Authorization: Bearer %s\r\n",
                 token);

        ok = zc_http_exchange("GET", "https://api.github.com/user", hdrs, NULL, 0,
                              &u_status, NULL, 0, &u_body, NULL);
        if (out_user_status) *out_user_status = u_status;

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

static void gh_commit_verified_session(
    ZCGHAuthState *st, LONG my_id,
    const char *login, const char *token, const char *refresh_token,
    bool repo_ok, DWORD repo_st,
    const char *status_fmt
) {
    if (!st || st->cancelled || st->worker_id != my_id) return;
    EnterCriticalSection(&st->lock);
    if (st->provider == ZC_PROVIDER_GITLAB) {
        zc_config_set_gitlab_session(login, token);
        zc_config_set_gitlab_refresh_token(login, refresh_token);
    } else {
        zc_config_set_github_session(login, token);
    }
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

static DWORD WINAPI gh_verify_existing_thread(LPVOID lp) {
    ZCGHAuthState *st = (ZCGHAuthState*)lp;
    LONG my_id = st->worker_id;
    zc_update_provider_t prov = st->provider;
    const char *prov_name = (prov == ZC_PROVIDER_GITLAB) ? "GitLab" : "GitHub";
    const char *req_scope = (prov == ZC_PROVIDER_GITLAB) ? "read_api" : "repo";

    char user[64] = {0}, tok[512] = {0};
    bool has = (prov == ZC_PROVIDER_GITLAB)
        ? zc_config_get_gitlab_session(user, sizeof(user), tok, sizeof(tok))
        : zc_config_get_github_session(user, sizeof(user), tok, sizeof(tok));

    if (!st->cancelled && st->worker_id == my_id) {
        if (!has || !tok[0]) {
            EnterCriticalSection(&st->lock);
            st->authenticated = false;
            st->mode = GH_UI_TOKEN_INPUT;
            st->username[0] = '\0';
            snprintf(st->status_line, sizeof(st->status_line), "Enter %s Personal Access Token", prov_name);
            snprintf(st->detail_line, sizeof(st->detail_line),
                     "Click 'Open Token Page' to generate a token with %s access, paste it below, and click 'Verify & Connect'.",
                     req_scope);
            LeaveCriticalSection(&st->lock);
            gh_post_ui_refresh(st);
        } else {
            char login[64] = {0};
            bool repo_ok = false;
            DWORD repo_st = 0, user_st = 0;
            bool user_ok = gh_verify_token_and_repo(prov, tok, login, sizeof(login), &repo_ok, &repo_st, &user_st);
            if (!user_ok && prov == ZC_PROVIDER_GITLAB && user_st == 401) {
                char refreshed_tok[512] = {0};
                if (zc_try_refresh_gitlab_session(tok, refreshed_tok, sizeof(refreshed_tok)) && refreshed_tok[0]) {
                    snprintf(tok, sizeof(tok), "%s", refreshed_tok);
                    user_ok = gh_verify_token_and_repo(prov, tok, login, sizeof(login), &repo_ok, &repo_st, &user_st);
                }
                SecureZeroMemory(refreshed_tok, sizeof(refreshed_tok));
            }

            if (!st->cancelled && st->worker_id == my_id) {
                EnterCriticalSection(&st->lock);
                if (user_ok && login[0]) {
                    if (strcmp(login, user) != 0) {
                        if (prov == ZC_PROVIDER_GITLAB) zc_config_set_gitlab_session(login, tok);
                        else zc_config_set_github_session(login, tok);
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
                    st->mode = GH_UI_TOKEN_INPUT;
                    if (prov == ZC_PROVIDER_GITLAB) zc_config_clear_gitlab_session();
                    else zc_config_clear_github_session();
                    st->username[0] = '\0';
                    snprintf(st->status_line, sizeof(st->status_line), "Session Expired (HTTP %lu)", (unsigned long)user_st);
                    snprintf(st->detail_line, sizeof(st->detail_line),
                             "Your cached %s session expired. Click 'Open Token Page' to generate a token with %s access, paste it below, and click 'Verify & Connect'.",
                             prov_name, req_scope);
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

static DWORD WINAPI gh_verify_manual_token_thread(LPVOID lp) {
    ZCGHAuthState *st = (ZCGHAuthState*)lp;
    LONG my_id = st->worker_id;
    zc_update_provider_t prov = st->provider;
    const char *prov_name = (prov == ZC_PROVIDER_GITLAB) ? "GitLab" : "GitHub";
    const char *req_scope = (prov == ZC_PROVIDER_GITLAB) ? "read_api" : "repo";

    char tok[512] = {0};
    EnterCriticalSection(&st->lock);
    snprintf(tok, sizeof(tok), "%s", st->pending_token);
    SecureZeroMemory(st->pending_token, sizeof(st->pending_token));
    LeaveCriticalSection(&st->lock);

    if (!st->cancelled && st->worker_id == my_id && tok[0]) {
        char login[64] = {0};
        bool repo_ok = false;
        DWORD repo_st = 0, user_st = 0;
        bool user_ok = gh_verify_token_and_repo(prov, tok, login, sizeof(login), &repo_ok, &repo_st, &user_st);

        if (!st->cancelled && st->worker_id == my_id) {
            if (user_ok && login[0]) {
                gh_commit_verified_session(st, my_id, login, tok, NULL, repo_ok, repo_st,
                                           "Connected as @%s (Credential Vault Saved)");
            } else {
                EnterCriticalSection(&st->lock);
                st->mode = GH_UI_TOKEN_INPUT;
                snprintf(st->status_line, sizeof(st->status_line), "Token Rejected (HTTP %lu)", (unsigned long)user_st);
                snprintf(st->detail_line, sizeof(st->detail_line),
                         "%s API did not accept that token. Ensure '%s' scope is checked, paste again, and click Verify & Connect.",
                         prov_name, req_scope);
                LeaveCriticalSection(&st->lock);
                gh_post_ui_refresh(st);
            }
        }
    }

    SecureZeroMemory(tok, sizeof(tok));
    gh_state_release(st);
    return 0;
}

static ZCClayGitHubMode gh_get_clay_mode(ZCGHAuthState *st) {
    if (!st) return ZC_GH_CLAY_MODE_TEXT;
    EnterCriticalSection(&st->lock);
    zc_gh_ui_mode_t m = st->mode;
    bool has_code = (st->user_code[0] != '\0');
    LeaveCriticalSection(&st->lock);
    if (m == GH_UI_DEVICE_WAIT && has_code) return ZC_GH_CLAY_MODE_DEVICE_CODE;
    if (m == GH_UI_TOKEN_INPUT) return ZC_GH_CLAY_MODE_TOKEN_INPUT;
    return ZC_GH_CLAY_MODE_TEXT;
}

static void gh_compute_layout(ZCGHAuthState *st, const RECT *client_rc, ZCClayGitHubConnectLayout *out_clay) {
    int w = (client_rc && client_rc->right > 0) ? client_rc->right : ZC_GH_CLIENT_W;
    int h = (client_rc && client_rc->bottom > 0) ? client_rc->bottom : ZC_GH_CLIENT_H;
    zc_clay_layout_github_connect(w, h, gh_get_clay_mode(st), out_clay);
}

static void gh_sync_ui(ZCGHAuthState *st) {
    if (!st || !st->hwnd || !IsWindow(st->hwnd)) return;
    EnterCriticalSection(&st->lock);
    zc_gh_ui_mode_t m = st->mode;
    bool in_token = (m == GH_UI_TOKEN_INPUT);
    st->token_focused = in_token;
    if (!in_token) {
        st->token_select_all = false;
    } else {
        int plen = (int)strlen(st->pending_token);
        if (st->token_cursor < 0 || st->token_cursor > plen) st->token_cursor = plen;
        st->caret_visible = true;
    }
    LeaveCriticalSection(&st->lock);

    st->pressed_hit = GH_HIT_NONE;
    if (in_token) {
        SetTimer(st->hwnd, ZC_GH_CARET_TIMER, 530, NULL);
    } else {
        KillTimer(st->hwnd, ZC_GH_CARET_TIMER);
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

static void gh_get_button_labels(
    zc_update_provider_t provider,
    zc_gh_ui_mode_t mode,
    const char **out_pri,
    const char **out_sec,
    const char **out_cls,
    bool *out_pri_dis,
    bool *out_sec_dis
) {
    if (out_pri_dis) *out_pri_dis = false;
    if (out_sec_dis) *out_sec_dis = false;
    (void)provider;
    if (mode == GH_UI_TOKEN_INPUT || mode == GH_UI_IDLE) {
        *out_pri = "Verify & Connect";
        *out_sec = "Open Token Page";
        *out_cls = "Close";
    } else if (mode == GH_UI_BUSY) {
        *out_pri = "Working...";
        *out_sec = "Wait...";
        *out_cls = "Cancel";
        if (out_pri_dis) *out_pri_dis = true;
        if (out_sec_dis) *out_sec_dis = true;
    } else {
        *out_pri = "Verify Access";
        *out_sec = "Disconnect";
        *out_cls = "Close";
    }
}

static GHHitId gh_hit_test(ZCGHAuthState *st, const ZCClayGitHubConnectLayout *clay, POINT pt) {
    if (!st || !clay) return GH_HIT_NONE;
    EnterCriticalSection(&st->lock);
    zc_gh_ui_mode_t m = st->mode;
    LeaveCriticalSection(&st->lock);

    bool busy = (m == GH_UI_BUSY);
    if (!busy && PtInRect(&clay->rc_btn_primary, pt)) return GH_HIT_BTN_PRIMARY;
    if (!busy && PtInRect(&clay->rc_btn_secondary, pt)) return GH_HIT_BTN_SECONDARY;
    if (PtInRect(&clay->rc_btn_close, pt)) return GH_HIT_BTN_CLOSE;
    if (m == GH_UI_TOKEN_INPUT) {
        if (PtInRect(&clay->rc_token_paste, pt)) return GH_HIT_TOKEN_PASTE;
        if (PtInRect(&clay->rc_token_box, pt)) return GH_HIT_TOKEN_BOX;
    }
    return GH_HIT_NONE;
}

static void gh_draw_round_box(HDC hdc, RECT rc, int radius, COLORREF fill_col, COLORREF border_col) {
    HBRUSH br = CreateSolidBrush(fill_col);
    HPEN pen = CreatePen(PS_SOLID, 1, border_col);
    HBRUSH ob = (HBRUSH)SelectObject(hdc, br);
    HPEN op = (HPEN)SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

static void gh_draw_clay_btn(
    HDC hdc, RECT rc, const char *text,
    bool is_primary, bool hovered, bool pressed, bool disabled,
    bool is_dark, const zc_theme_colors_t *th, HFONT hf_bold, HFONT hf_reg
) {
    COLORREF bg_col, border_col, txt_col;
    if (disabled) {
        bg_col = is_dark ? RGB(30, 34, 42) : RGB(236, 238, 242);
        border_col = is_dark ? RGB(48, 54, 66) : RGB(210, 215, 224);
        txt_col = th->text_secondary;
    } else if (is_primary) {
        if (pressed) {
            bg_col = is_dark ? RGB(72, 145, 210) : RGB(18, 70, 140);
        } else if (hovered) {
            bg_col = is_dark ? RGB(108, 178, 242) : RGB(32, 104, 194);
        } else {
            bg_col = th->text_accent_blue;
        }
        border_col = bg_col;
        txt_col = is_dark ? RGB(12, 15, 20) : RGB(255, 255, 255);
    } else {
        if (pressed) {
            bg_col = th->btn_bg_pressed;
            border_col = th->text_accent_blue;
        } else if (hovered) {
            bg_col = is_dark ? RGB(46, 54, 68) : RGB(234, 240, 248);
            border_col = th->text_accent_blue;
        } else {
            bg_col = th->btn_bg;
            border_col = th->btn_border;
        }
        txt_col = th->btn_text;
    }

    gh_draw_round_box(hdc, rc, 4, bg_col, border_col);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, txt_col);
    SelectObject(hdc, is_primary ? hf_bold : hf_reg);
    RECT rc_t = rc;
    if (pressed && !disabled) {
        rc_t.left += 1;
        rc_t.top += 1;
    }
    DrawTextA(hdc, text, -1, &rc_t, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
}

static void gh_draw_token_textbox(
    HDC hdc, RECT rc, const char *token, int cursor_pos,
    bool focused, bool hovered, bool caret_on, bool select_all,
    bool is_dark, const zc_theme_colors_t *th, HFONT hf_mono, HFONT hf_reg
) {
    COLORREF bg = is_dark ? RGB(15, 18, 24) : RGB(255, 255, 255);
    COLORREF bd = focused
        ? th->text_accent_blue
        : (hovered ? th->btn_border : (is_dark ? RGB(58, 70, 92) : RGB(185, 196, 214)));
    gh_draw_round_box(hdc, rc, 4, bg, bd);

    int saved = SaveDC(hdc);
    IntersectClipRect(hdc, rc.left + 8, rc.top + 2, rc.right - 8, rc.bottom - 2);

    int len = token ? (int)strlen(token) : 0;
    if (len > 255) len = 255;
    int cpos = cursor_pos;
    if (cpos < 0) cpos = 0;
    if (cpos > len) cpos = len;

    char masked[256];
    for (int i = 0; i < len; ++i) masked[i] = '*';
    masked[len] = '\0';

    SelectObject(hdc, hf_mono);
    SIZE sz_pre = { 0, 0 };
    if (len > 0 && cpos > 0) {
        GetTextExtentPoint32A(hdc, masked, cpos, &sz_pre);
    }
    int inner_w = (rc.right - rc.left) - 18;
    int scroll_x = 0;
    if (focused && sz_pre.cx > inner_w - 2) {
        scroll_x = sz_pre.cx - (inner_w - 2);
    }

    if (len > 0 && select_all) {
        SIZE sz_all = { 0, 0 };
        GetTextExtentPoint32A(hdc, masked, len, &sz_all);
        int sel_r = rc.left + 9 - scroll_x + sz_all.cx;
        if (sel_r > rc.right - 8) sel_r = rc.right - 8;
        RECT rc_sel = { rc.left + 9 - scroll_x, rc.top + 4, sel_r, rc.bottom - 4 };
        if (rc_sel.right > rc_sel.left) {
            HBRUSH sel_br = CreateSolidBrush(is_dark ? RGB(38, 79, 120) : RGB(196, 224, 252));
            FillRect(hdc, &rc_sel, sel_br);
            DeleteObject(sel_br);
        }
    }

    RECT rt = { rc.left + 9 - scroll_x, rc.top, rc.right + 400, rc.bottom };
    SetBkMode(hdc, TRANSPARENT);
    if (len > 0) {
        SetTextColor(hdc, th->text_primary);
        DrawTextA(hdc, masked, -1, &rt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else {
        SelectObject(hdc, hf_reg);
        SetTextColor(hdc, th->text_dim);
        DrawTextA(hdc, "Paste token (Ctrl+V or click Paste)...", -1, &rt,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    if (focused && caret_on && !select_all) {
        int cx = rc.left + 9 - scroll_x + sz_pre.cx;
        HPEN cp = CreatePen(PS_SOLID, 2, th->text_accent_blue);
        HPEN op = (HPEN)SelectObject(hdc, cp);
        MoveToEx(hdc, cx, rc.top + 5, NULL);
        LineTo(hdc, cx, rc.bottom - 5);
        SelectObject(hdc, op);
        DeleteObject(cp);
    }
    RestoreDC(hdc, saved);
}

static void gh_paste_token_from_clipboard(ZCGHAuthState *st, HWND hwnd) {
    if (!st || !OpenClipboard(hwnd)) return;
    HANDLE hData = GetClipboardData(CF_TEXT);
    if (hData) {
        const char *clip = (const char*)GlobalLock(hData);
        if (clip) {
            char clean[512] = {0};
            snprintf(clean, sizeof(clean), "%s", clip);
            GlobalUnlock(hData);

            char *start = clean;
            while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') start++;
            size_t clen = strlen(start);
            while (clen > 0 && (start[clen - 1] == ' ' || start[clen - 1] == '\t' ||
                                start[clen - 1] == '\r' || start[clen - 1] == '\n')) {
                start[--clen] = '\0';
            }

            if (clen > 0) {
                EnterCriticalSection(&st->lock);
                int max_len = (int)sizeof(st->pending_token) - 1;
                if (st->token_select_all) {
                    st->pending_token[0] = '\0';
                    st->token_cursor = 0;
                    st->token_select_all = false;
                }
                int cur_len = (int)strlen(st->pending_token);
                if (st->token_cursor < 0) st->token_cursor = 0;
                if (st->token_cursor > cur_len) st->token_cursor = cur_len;
                int avail = max_len - cur_len;
                int add = (int)clen;
                if (add > avail) add = avail;
                if (add > 0) {
                    memmove(st->pending_token + st->token_cursor + add,
                            st->pending_token + st->token_cursor,
                            (size_t)(cur_len - st->token_cursor + 1));
                    memcpy(st->pending_token + st->token_cursor, start, (size_t)add);
                    st->token_cursor += add;
                }
                st->token_focused = true;
                st->caret_visible = true;
                LeaveCriticalSection(&st->lock);
            }
            SecureZeroMemory(clean, sizeof(clean));
        }
    }
    CloseClipboard();
    if (hwnd && IsWindow(hwnd)) InvalidateRect(hwnd, NULL, FALSE);
}

static void gh_trigger_primary(ZCGHAuthState *st, HWND hwnd) {
    if (!st) return;
    (void)hwnd;
    EnterCriticalSection(&st->lock);
    zc_gh_ui_mode_t m = st->mode;
    zc_update_provider_t prov = st->provider;
    const char *prov_name = (prov == ZC_PROVIDER_GITLAB) ? "GitLab" : "GitHub";
    const char *req_scope = (prov == ZC_PROVIDER_GITLAB) ? "read_api" : "repo";
    if (m == GH_UI_TOKEN_INPUT || m == GH_UI_IDLE) {
        char tok_buf[512] = {0};
        snprintf(tok_buf, sizeof(tok_buf), "%s", st->pending_token);
        char *start = tok_buf;
        while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') start++;
        size_t slen = strlen(start);
        while (slen > 0 && (start[slen - 1] == ' ' || start[slen - 1] == '\t' ||
                            start[slen - 1] == '\r' || start[slen - 1] == '\n')) {
            start[--slen] = '\0';
        }
        if (!start[0]) {
            st->mode = GH_UI_TOKEN_INPUT;
            snprintf(st->status_line, sizeof(st->status_line), "Token Required");
            snprintf(st->detail_line, sizeof(st->detail_line),
                     "Paste a %s Personal Access Token (%s scope) into the field below before clicking Verify & Connect.",
                     prov_name, req_scope);
            LeaveCriticalSection(&st->lock);
            gh_sync_ui(st);
        } else {
            snprintf(st->pending_token, sizeof(st->pending_token), "%s", start);
            st->token_cursor = (int)strlen(st->pending_token);
            st->token_select_all = false;
            st->mode = GH_UI_BUSY;
            snprintf(st->status_line, sizeof(st->status_line), "Verifying %s Token...", prov_name);
            snprintf(st->detail_line, sizeof(st->detail_line),
                     "Authenticating account and checking private ZuCompleluxe repository access...");
            LeaveCriticalSection(&st->lock);
            gh_sync_ui(st);
            gh_launch_worker(st, gh_verify_manual_token_thread);
        }
        SecureZeroMemory(tok_buf, sizeof(tok_buf));
    } else if (m == GH_UI_CONNECTED) {
        st->mode = GH_UI_BUSY;
        snprintf(st->status_line, sizeof(st->status_line), "Verifying Repository Access...");
        snprintf(st->detail_line, sizeof(st->detail_line), "Checking private ZuCompleluxe repository access...");
        LeaveCriticalSection(&st->lock);
        gh_sync_ui(st);
        gh_launch_worker(st, gh_verify_existing_thread);
    } else {
        LeaveCriticalSection(&st->lock);
    }
}

static void gh_trigger_secondary(ZCGHAuthState *st, HWND hwnd) {
    if (!st) return;
    EnterCriticalSection(&st->lock);
    zc_gh_ui_mode_t m = st->mode;
    zc_update_provider_t prov = st->provider;
    const char *prov_name = (prov == ZC_PROVIDER_GITLAB) ? "GitLab" : "GitHub";
    const char *req_scope = (prov == ZC_PROVIDER_GITLAB) ? "read_api" : "repo";
    const char *tok_page_url = (prov == ZC_PROVIDER_GITLAB)
        ? "https://gitlab.com/-/user_settings/personal_access_tokens?name=ZuCompleluxe-Updater&scopes=read_api"
        : "https://github.com/settings/tokens/new?description=ZuCompleluxe-Updater&scopes=repo";
    if (m == GH_UI_TOKEN_INPUT || m == GH_UI_IDLE) {
        LeaveCriticalSection(&st->lock);
        ShellExecuteA(hwnd, "open", tok_page_url, NULL, NULL, SW_SHOWNORMAL);
    } else if (m == GH_UI_CONNECTED) {
        if (prov == ZC_PROVIDER_GITLAB) {
            zc_config_clear_gitlab_session();
        } else {
            zc_config_clear_github_session();
        }
        st->authenticated = false;
        st->session_changed = false;
        st->repo_checked = false;
        st->repo_accessible = false;
        st->username[0] = '\0';
        SecureZeroMemory(st->pending_token, sizeof(st->pending_token));
        st->token_cursor = 0;
        st->token_select_all = false;
        st->mode = GH_UI_TOKEN_INPUT;
        snprintf(st->status_line, sizeof(st->status_line), "Not connected");
        snprintf(st->detail_line, sizeof(st->detail_line),
                 "Cached %s session removed. Click 'Open Token Page' to generate a token with %s access, paste it below, and click 'Verify & Connect'.",
                 prov_name, req_scope);
        LeaveCriticalSection(&st->lock);
        if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
            zc_update_menu_checks(g_ui_state.hwnd);
        }
        gh_sync_ui(st);
    } else {
        LeaveCriticalSection(&st->lock);
    }
}

static void gh_trigger_close(ZCGHAuthState *st, HWND hwnd) {
    if (!st) {
        zc_modal_close_and_restore_owner(hwnd);
        return;
    }
    EnterCriticalSection(&st->lock);
    zc_gh_ui_mode_t m = st->mode;
    zc_update_provider_t prov = st->provider;
    const char *prov_name = (prov == ZC_PROVIDER_GITLAB) ? "GitLab" : "GitHub";
    const char *req_scope = (prov == ZC_PROVIDER_GITLAB) ? "read_api" : "repo";
    if (m == GH_UI_BUSY) {
        InterlockedIncrement(&st->worker_id);
        SecureZeroMemory(st->pending_token, sizeof(st->pending_token));
        st->token_cursor = 0;
        st->token_select_all = false;
        st->mode = st->authenticated ? GH_UI_CONNECTED : GH_UI_TOKEN_INPUT;
        if (!st->authenticated) {
            snprintf(st->status_line, sizeof(st->status_line), "Enter %s Personal Access Token", prov_name);
            snprintf(st->detail_line, sizeof(st->detail_line),
                     "Click 'Open Token Page' to generate a token with %s access, paste it below, and click 'Verify & Connect'.",
                     req_scope);
        } else {
            snprintf(st->status_line, sizeof(st->status_line), "Connected as @%s", st->username);
            snprintf(st->detail_line, sizeof(st->detail_line),
                     "Session is saved in Windows Credential Manager. Click 'Verify Access' to confirm private repository permissions.");
        }
        LeaveCriticalSection(&st->lock);
        gh_sync_ui(st);
        return;
    }
    SecureZeroMemory(st->pending_token, sizeof(st->pending_token));
    st->token_cursor = 0;
    st->token_select_all = false;
    LeaveCriticalSection(&st->lock);
    st->is_done = true;
    zc_modal_close_and_restore_owner(hwnd);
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
            gh_sync_ui(st);
            return 0;
        }

        case WM_SETCURSOR: {
            if (st && LOWORD(lParam) == HTCLIENT) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                RECT rc;
                GetClientRect(hwnd, &rc);
                ZCClayGitHubConnectLayout clay;
                gh_compute_layout(st, &rc, &clay);
                GHHitId hid = gh_hit_test(st, &clay, pt);
                SetCursor(LoadCursor(NULL, (hid == GH_HIT_TOKEN_BOX) ? IDC_IBEAM : IDC_ARROW));
                return TRUE;
            }
            break;
        }

        case WM_TIMER: {
            if (st && wParam == ZC_GH_CARET_TIMER) {
                EnterCriticalSection(&st->lock);
                bool active = (st->mode == GH_UI_TOKEN_INPUT && st->token_focused);
                if (active) st->caret_visible = !st->caret_visible;
                LeaveCriticalSection(&st->lock);
                if (active) InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            break;
        }

        case WM_MOUSEMOVE: {
            if (!st) break;
            if (!st->tracking_mouse) {
                TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                st->tracking_mouse = true;
            }
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            RECT rc;
            GetClientRect(hwnd, &rc);
            ZCClayGitHubConnectLayout clay;
            gh_compute_layout(st, &rc, &clay);
            GHHitId h = gh_hit_test(st, &clay, pt);
            if (h != st->hovered_hit) {
                st->hovered_hit = h;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            if (!st) break;
            st->tracking_mouse = false;
            if (st->hovered_hit != GH_HIT_NONE) {
                st->hovered_hit = GH_HIT_NONE;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            if (!st) break;
            SetFocus(hwnd);
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            RECT rc;
            GetClientRect(hwnd, &rc);
            ZCClayGitHubConnectLayout clay;
            gh_compute_layout(st, &rc, &clay);
            GHHitId h = gh_hit_test(st, &clay, pt);
            if (h == GH_HIT_TOKEN_BOX) {
                EnterCriticalSection(&st->lock);
                st->token_focused = true;
                st->token_select_all = false;
                st->token_cursor = (int)strlen(st->pending_token);
                st->caret_visible = true;
                LeaveCriticalSection(&st->lock);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            st->pressed_hit = h;
            if (h != GH_HIT_NONE) SetCapture(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }

        case WM_LBUTTONUP: {
            if (!st) break;
            GHHitId was_pressed = st->pressed_hit;
            st->pressed_hit = GH_HIT_NONE;
            if (GetCapture() == hwnd) ReleaseCapture();
            if (was_pressed == GH_HIT_NONE) return 0;

            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            RECT rc;
            GetClientRect(hwnd, &rc);
            ZCClayGitHubConnectLayout clay;
            gh_compute_layout(st, &rc, &clay);
            GHHitId h = gh_hit_test(st, &clay, pt);
            if (h != was_pressed) {
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }

            if (h == GH_HIT_BTN_PRIMARY) {
                gh_trigger_primary(st, hwnd);
            } else if (h == GH_HIT_BTN_SECONDARY) {
                gh_trigger_secondary(st, hwnd);
            } else if (h == GH_HIT_BTN_CLOSE) {
                gh_trigger_close(st, hwnd);
            } else if (h == GH_HIT_TOKEN_PASTE) {
                gh_paste_token_from_clipboard(st, hwnd);
            }
            return 0;
        }

        case WM_KEYDOWN: {
            if (!st) break;
            if (wParam == VK_ESCAPE) {
                gh_trigger_close(st, hwnd);
                return 0;
            }
            EnterCriticalSection(&st->lock);
            zc_gh_ui_mode_t m = st->mode;
            LeaveCriticalSection(&st->lock);
            if (m != GH_UI_TOKEN_INPUT) break;

            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if ((ctrl && wParam == 'V') || (shift && wParam == VK_INSERT)) {
                gh_paste_token_from_clipboard(st, hwnd);
                return 0;
            }

            EnterCriticalSection(&st->lock);
            int len = (int)strlen(st->pending_token);
            if (st->token_cursor < 0) st->token_cursor = 0;
            if (st->token_cursor > len) st->token_cursor = len;
            bool redraw = true;
            if (ctrl && wParam == 'A') {
                st->token_select_all = (len > 0);
                st->token_cursor = len;
            } else if (wParam == VK_LEFT) {
                st->token_select_all = false;
                if (st->token_cursor > 0) st->token_cursor--;
            } else if (wParam == VK_RIGHT) {
                st->token_select_all = false;
                if (st->token_cursor < len) st->token_cursor++;
            } else if (wParam == VK_HOME) {
                st->token_select_all = false;
                st->token_cursor = 0;
            } else if (wParam == VK_END) {
                st->token_select_all = false;
                st->token_cursor = len;
            } else if (wParam == VK_DELETE) {
                if (st->token_select_all) {
                    SecureZeroMemory(st->pending_token, sizeof(st->pending_token));
                    st->token_cursor = 0;
                    st->token_select_all = false;
                } else if (st->token_cursor < len) {
                    memmove(st->pending_token + st->token_cursor,
                            st->pending_token + st->token_cursor + 1,
                            (size_t)(len - st->token_cursor));
                }
            } else {
                redraw = false;
            }
            if (redraw) {
                st->token_focused = true;
                st->caret_visible = true;
            }
            LeaveCriticalSection(&st->lock);
            if (redraw) InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }

        case WM_CHAR: {
            if (!st) break;
            EnterCriticalSection(&st->lock);
            zc_gh_ui_mode_t m = st->mode;
            LeaveCriticalSection(&st->lock);
            if (m != GH_UI_TOKEN_INPUT) break;

            unsigned int ch = (unsigned int)wParam;
            if (ch == '\r' || ch == '\n') {
                gh_trigger_primary(st, hwnd);
                return 0;
            }
            if (ch == 0x1B || ch < 32) {
                if (ch == '\b') {
                    EnterCriticalSection(&st->lock);
                    int len = (int)strlen(st->pending_token);
                    if (st->token_select_all) {
                        SecureZeroMemory(st->pending_token, sizeof(st->pending_token));
                        st->token_cursor = 0;
                        st->token_select_all = false;
                    } else if (st->token_cursor > 0 && st->token_cursor <= len) {
                        memmove(st->pending_token + st->token_cursor - 1,
                                st->pending_token + st->token_cursor,
                                (size_t)(len - st->token_cursor + 1));
                        st->token_cursor--;
                    }
                    st->token_focused = true;
                    st->caret_visible = true;
                    LeaveCriticalSection(&st->lock);
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }
            if (ch >= 32 && ch <= 126) {
                EnterCriticalSection(&st->lock);
                if (st->token_select_all) {
                    SecureZeroMemory(st->pending_token, sizeof(st->pending_token));
                    st->token_cursor = 0;
                    st->token_select_all = false;
                }
                int len = (int)strlen(st->pending_token);
                int max_len = (int)sizeof(st->pending_token) - 1;
                if (len < max_len) {
                    if (st->token_cursor < 0) st->token_cursor = 0;
                    if (st->token_cursor > len) st->token_cursor = len;
                    memmove(st->pending_token + st->token_cursor + 1,
                            st->pending_token + st->token_cursor,
                            (size_t)(len - st->token_cursor + 1));
                    st->pending_token[st->token_cursor++] = (char)ch;
                }
                st->token_focused = true;
                st->caret_visible = true;
                LeaveCriticalSection(&st->lock);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            break;
        }

        case WM_APP_GH_AUTH_EVENT: {
            if (!st) return 0;
            if (wParam == 1) {
                char uri[256] = {0}, code[32] = {0};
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
            gh_sync_ui(st);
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

            zc_update_provider_t prov = ZC_PROVIDER_GITHUB;
            zc_gh_ui_mode_t mode = GH_UI_IDLE;
            char status_buf[256] = {0};
            char detail_buf[512] = {0};
            char ucode_buf[32] = {0};
            char tok_buf[512] = {0};
            bool repo_checked = false, repo_ok = false, authed = false;
            bool tok_focused = false, tok_sel_all = false, caret_vis = false;
            int tok_cursor = 0;

            if (st) {
                EnterCriticalSection(&st->lock);
                prov = st->provider;
                mode = st->mode;
                authed = st->authenticated;
                repo_checked = st->repo_checked;
                repo_ok = st->repo_accessible;
                tok_focused = st->token_focused;
                tok_sel_all = st->token_select_all;
                caret_vis = st->caret_visible;
                tok_cursor = st->token_cursor;
                snprintf(status_buf, sizeof(status_buf), "%s", st->status_line);
                snprintf(detail_buf, sizeof(detail_buf), "%s", st->detail_line);
                snprintf(ucode_buf, sizeof(ucode_buf), "%s", st->user_code);
                snprintf(tok_buf, sizeof(tok_buf), "%s", st->pending_token);
                LeaveCriticalSection(&st->lock);
            }

            ZCClayGitHubMode clay_mode = ZC_GH_CLAY_MODE_TEXT;
            if (mode == GH_UI_DEVICE_WAIT && ucode_buf[0]) {
                clay_mode = ZC_GH_CLAY_MODE_DEVICE_CODE;
            } else if (mode == GH_UI_TOKEN_INPUT) {
                clay_mode = ZC_GH_CLAY_MODE_TOKEN_INPUT;
            }

            ZCClayGitHubConnectLayout clay;
            zc_clay_layout_github_connect(
                rc.right > 0 ? rc.right : ZC_GH_CLIENT_W,
                rc.bottom > 0 ? rc.bottom : ZC_GH_CLIENT_H,
                clay_mode, &clay
            );

            HFONT hf_title = g_ui_state.font_title_bold ? g_ui_state.font_title_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            HFONT hf_bold = g_ui_state.font_primary_bold ? g_ui_state.font_primary_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            HFONT hf_reg = g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            HFONT hf_mono = g_ui_state.font_mono_regular ? g_ui_state.font_mono_regular : hf_reg;

            const char *prov_name = (prov == ZC_PROVIDER_GITLAB) ? "GitLab" : "GitHub";
            char hdr_title[64], hdr_sub[128];
            snprintf(hdr_title, sizeof(hdr_title), "Connect to %s", prov_name);
            snprintf(hdr_sub, sizeof(hdr_sub), "Save a %s login session for Full beta-tester updates.", prov_name);

            SetTextColor(mem_dc, th->text_accent_blue);
            SelectObject(mem_dc, hf_title);
            DrawTextA(mem_dc, hdr_title, -1, &clay.rc_title, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

            SetTextColor(mem_dc, th->text_secondary);
            SelectObject(mem_dc, hf_reg);
            DrawTextA(mem_dc, hdr_sub,
                      -1, &clay.rc_subtitle, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);

            COLORREF card_bg = is_dark ? RGB(26, 32, 44) : RGB(255, 255, 255);
            COLORREF card_border = is_dark ? RGB(48, 58, 78) : RGB(212, 220, 232);
            gh_draw_round_box(mem_dc, clay.rc_card, 8, card_bg, card_border);

            COLORREF hdr_col = th->text_primary;
            if (mode == GH_UI_CONNECTED && authed) {
                hdr_col = (!repo_checked || repo_ok) ? th->text_accent_green : RGB(230, 165, 50);
            }
            SetTextColor(mem_dc, hdr_col);
            SelectObject(mem_dc, hf_bold);
            DrawTextA(mem_dc, status_buf, -1, &clay.rc_status, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);

            SetTextColor(mem_dc, th->text_secondary);
            SelectObject(mem_dc, hf_reg);
            DrawTextA(mem_dc, detail_buf, -1, &clay.rc_detail, DT_WORDBREAK | DT_LEFT | DT_NOPREFIX);

            if (clay_mode == ZC_GH_CLAY_MODE_DEVICE_CODE) {
                SetTextColor(mem_dc, th->text_secondary);
                SelectObject(mem_dc, hf_reg);
                DrawTextA(mem_dc, "Code:", -1, &clay.rc_code_lbl, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

                COLORREF box_col = is_dark ? RGB(36, 44, 60) : RGB(235, 242, 252);
                gh_draw_round_box(mem_dc, clay.rc_code_box, 6, box_col, card_border);
                SetTextColor(mem_dc, th->text_accent_blue);
                SelectObject(mem_dc, hf_title);
                DrawTextA(mem_dc, ucode_buf, -1, &clay.rc_code_box, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
            } else if (clay_mode == ZC_GH_CLAY_MODE_TOKEN_INPUT) {
                SetTextColor(mem_dc, th->text_secondary);
                SelectObject(mem_dc, hf_reg);
                DrawTextA(mem_dc, "Token:", -1, &clay.rc_token_lbl, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

                gh_draw_token_textbox(
                    mem_dc, clay.rc_token_box, tok_buf, tok_cursor,
                    tok_focused, (st && st->hovered_hit == GH_HIT_TOKEN_BOX),
                    caret_vis, tok_sel_all, is_dark, th, hf_mono, hf_reg
                );
                gh_draw_clay_btn(
                    mem_dc, clay.rc_token_paste, "Paste",
                    false,
                    st && st->hovered_hit == GH_HIT_TOKEN_PASTE,
                    st && st->pressed_hit == GH_HIT_TOKEN_PASTE,
                    false, is_dark, th, hf_bold, hf_reg
                );
            }

            const char *lbl_pri = NULL, *lbl_sec = NULL, *lbl_cls = NULL;
            bool pri_dis = false, sec_dis = false;
            gh_get_button_labels(prov, mode, &lbl_pri, &lbl_sec, &lbl_cls, &pri_dis, &sec_dis);

            gh_draw_clay_btn(
                mem_dc, clay.rc_btn_primary, lbl_pri,
                true,
                st && st->hovered_hit == GH_HIT_BTN_PRIMARY,
                st && st->pressed_hit == GH_HIT_BTN_PRIMARY,
                pri_dis, is_dark, th, hf_bold, hf_reg
            );
            gh_draw_clay_btn(
                mem_dc, clay.rc_btn_secondary, lbl_sec,
                false,
                st && st->hovered_hit == GH_HIT_BTN_SECONDARY,
                st && st->pressed_hit == GH_HIT_BTN_SECONDARY,
                sec_dis, is_dark, th, hf_bold, hf_reg
            );
            gh_draw_clay_btn(
                mem_dc, clay.rc_btn_close, lbl_cls,
                false,
                st && st->hovered_hit == GH_HIT_BTN_CLOSE,
                st && st->pressed_hit == GH_HIT_BTN_CLOSE,
                false, is_dark, th, hf_bold, hf_reg
            );

            SecureZeroMemory(tok_buf, sizeof(tok_buf));
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem_dc, 0, 0, SRCCOPY);
            SelectObject(mem_dc, old_bm);
            DeleteObject(mem_bm);
            DeleteDC(mem_dc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_COMMAND: {
            if (!st) break;
            int cmd = LOWORD(wParam);
            if (cmd == ID_GH_BTN_PRIMARY) {
                gh_trigger_primary(st, hwnd);
                return 0;
            } else if (cmd == ID_GH_BTN_SECONDARY) {
                gh_trigger_secondary(st, hwnd);
                return 0;
            } else if (cmd == ID_GH_BTN_CLOSE || cmd == IDCANCEL) {
                gh_trigger_close(st, hwnd);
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
            zc_modal_close_and_restore_owner(hwnd);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, ZC_GH_CARET_TIMER);
            if (st) {
                st->cancelled = 1;
                InterlockedIncrement(&st->worker_id);
                EnterCriticalSection(&st->lock);
                SecureZeroMemory(st->pending_token, sizeof(st->pending_token));
                st->token_cursor = 0;
                st->token_select_all = false;
                LeaveCriticalSection(&st->lock);
                st->hwnd = NULL;
                st->is_done = true;
            }
            return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static bool show_repo_connect_dialog(HWND parent_hwnd, zc_update_provider_t provider) {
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
    st->provider = provider;
    st->caret_visible = true;
    InitializeCriticalSection(&st->lock);

    const char *prov_name = (provider == ZC_PROVIDER_GITLAB) ? "GitLab" : "GitHub";
    const char *req_scope = (provider == ZC_PROVIDER_GITLAB) ? "read_api" : "repo";
    char user[64] = {0};
    bool has_sess = (provider == ZC_PROVIDER_GITLAB)
        ? zc_config_get_gitlab_session(user, sizeof(user), NULL, 0)
        : zc_config_get_github_session(user, sizeof(user), NULL, 0);

    if (has_sess && user[0]) {
        st->authenticated = true;
        st->mode = GH_UI_CONNECTED;
        snprintf(st->username, sizeof(st->username), "%s", user);
        snprintf(st->status_line, sizeof(st->status_line), "Connected as @%s", user);
        snprintf(st->detail_line, sizeof(st->detail_line),
                 "Session is saved in Windows Credential Manager. Click 'Verify Access' to confirm private repository permissions.");
    } else {
        st->authenticated = false;
        st->mode = GH_UI_TOKEN_INPUT;
        snprintf(st->status_line, sizeof(st->status_line), "Enter %s Personal Access Token", prov_name);
        snprintf(st->detail_line, sizeof(st->detail_line),
                 "Click 'Open Token Page' to generate a token with %s access, paste it below, and click 'Verify & Connect'.",
                 req_scope);
    }

    ZCClayGitHubConnectLayout clay;
    zc_clay_layout_github_connect(ZC_GH_CLIENT_W, ZC_GH_CLIENT_H,
                                  st->authenticated ? ZC_GH_CLAY_MODE_TEXT : ZC_GH_CLAY_MODE_TOKEN_INPUT,
                                  &clay);
    int client_w = clay.dialog_width > 0 ? clay.dialog_width : ZC_GH_CLIENT_W;
    int client_h = clay.dialog_height > 0 ? clay.dialog_height : ZC_GH_CLIENT_H;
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

    char win_title[64];
    snprintf(win_title, sizeof(win_title), "Connect to %s", prov_name);

    HWND hdlg = CreateWindowExA(
        WS_EX_DLGMODALFRAME, "ZCGitHubConnectModal",
        win_title,
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN | WS_VISIBLE,
        cx, cy, final_w, final_h, hwnd_owner, NULL, hinst, st
    );

    update_window_theme_attributes(hdlg, g_ui_state.theme == ZC_THEME_DARK);
    SetFocus(hdlg);

    MSG msg;
    while (!st->is_done && IsWindow(hdlg) && GetMessageA(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    if (hwnd_owner && IsWindow(hwnd_owner)) {
        if (parent_was_enabled && !IsWindowEnabled(hwnd_owner)) EnableWindow(hwnd_owner, TRUE);
        SetForegroundWindow(hwnd_owner);
        SetFocus(hwnd_owner);
    }

    bool has_after = (provider == ZC_PROVIDER_GITLAB) ? zc_config_has_gitlab_session() : zc_config_has_github_session();
    bool res = st->session_changed && (!st->repo_checked || st->repo_accessible) && has_after;
    gh_state_release(st);
    return res;
}

bool zc_show_github_connect_dialog(HWND parent_hwnd) {
    return show_repo_connect_dialog(parent_hwnd, ZC_PROVIDER_GITHUB);
}

bool zc_show_gitlab_connect_dialog(HWND parent_hwnd) {
    return show_repo_connect_dialog(parent_hwnd, ZC_PROVIDER_GITLAB);
}
#endif
