#ifndef ZC_TLS12_HTTP_H
#define ZC_TLS12_HTTP_H

#include <windows.h>
#include <stdbool.h>
#include <stddef.h>

typedef void (*zc_tls12_progress_fn)(unsigned long downloaded, unsigned long total, bool has_total, void *ctx);

/* Perform an HTTPS GET/POST request using embedded BearSSL (TLS 1.2 + bundled Root CAs).
 * Compatible with Windows XP SP3 (uses ws2_32 gethostbyname + advapi32 CryptGenRandom). */
bool zc_tls12_http_request(
    const char *method,
    const char *url,
    const char *extra_headers,
    const char *post_body,
    bool follow_redirects,
    DWORD *out_status,
    char *out_location,
    size_t loc_sz,
    char **out_resp,
    size_t *out_resp_len,
    size_t max_bytes
);

/* Stream an HTTPS GET download directly to dst_path using embedded BearSSL (TLS 1.2). */
bool zc_tls12_http_download_file(
    const char *url,
    const char *extra_headers,
    const char *dst_path,
    zc_tls12_progress_fn progress_cb,
    void *cb_ctx,
    DWORD *out_status,
    unsigned long *out_downloaded,
    unsigned long *out_expected,
    bool *out_has_expected,
    unsigned long max_bytes
);

#endif /* ZC_TLS12_HTTP_H */
