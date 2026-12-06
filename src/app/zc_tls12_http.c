#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#ifndef WINVER
#define WINVER 0x0501
#endif
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>

#include "bearssl.h"
#include "zc_tls12_trust_anchors.h"
#include "zc_tls12_http.h"

typedef int (WSAAPI *ZC_WSAStartupFn)(WORD, LPWSADATA);
typedef int (WSAAPI *ZC_WSACleanupFn)(void);
typedef int (WSAAPI *ZC_WSAGetLastErrorFn)(void);
typedef SOCKET (WSAAPI *ZC_socketFn)(int, int, int);
typedef int (WSAAPI *ZC_closesocketFn)(SOCKET);
typedef int (WSAAPI *ZC_connectFn)(SOCKET, const struct sockaddr *, int);
typedef int (WSAAPI *ZC_sendFn)(SOCKET, const char *, int, int);
typedef int (WSAAPI *ZC_recvFn)(SOCKET, char *, int, int);
typedef int (WSAAPI *ZC_setsockoptFn)(SOCKET, int, int, const char *, int);
typedef int (WSAAPI *ZC_getsockoptFn)(SOCKET, int, int, char *, int *);
typedef int (WSAAPI *ZC_ioctlsocketFn)(SOCKET, long, u_long *);
typedef int (WSAAPI *ZC_selectFn)(int, fd_set *, fd_set *, fd_set *, const struct timeval *);
typedef unsigned long (WSAAPI *ZC_inet_addrFn)(const char *);
typedef struct hostent *(WSAAPI *ZC_gethostbynameFn)(const char *);

static struct {
    HMODULE hmod;
    ZC_WSAStartupFn pWSAStartup;
    ZC_WSACleanupFn pWSACleanup;
    ZC_WSAGetLastErrorFn pWSAGetLastError;
    ZC_socketFn psocket;
    ZC_closesocketFn pclosesocket;
    ZC_connectFn pconnect;
    ZC_sendFn psend;
    ZC_recvFn precv;
    ZC_setsockoptFn psetsockopt;
    ZC_getsockoptFn pgetsockopt;
    ZC_ioctlsocketFn pioctlsocket;
    ZC_selectFn pselect;
    ZC_inet_addrFn pinet_addr;
    ZC_gethostbynameFn pgethostbyname;
} g_ws2;

static bool zc_ws2_init(void) {
    if (g_ws2.pWSAStartup) return true;
    HMODULE h = LoadLibraryA("ws2_32.dll");
    if (!h) return false;
    g_ws2.pWSAStartup = (ZC_WSAStartupFn)(void *)GetProcAddress(h, "WSAStartup");
    g_ws2.pWSACleanup = (ZC_WSACleanupFn)(void *)GetProcAddress(h, "WSACleanup");
    g_ws2.pWSAGetLastError = (ZC_WSAGetLastErrorFn)(void *)GetProcAddress(h, "WSAGetLastError");
    g_ws2.psocket = (ZC_socketFn)(void *)GetProcAddress(h, "socket");
    g_ws2.pclosesocket = (ZC_closesocketFn)(void *)GetProcAddress(h, "closesocket");
    g_ws2.pconnect = (ZC_connectFn)(void *)GetProcAddress(h, "connect");
    g_ws2.psend = (ZC_sendFn)(void *)GetProcAddress(h, "send");
    g_ws2.precv = (ZC_recvFn)(void *)GetProcAddress(h, "recv");
    g_ws2.psetsockopt = (ZC_setsockoptFn)(void *)GetProcAddress(h, "setsockopt");
    g_ws2.pgetsockopt = (ZC_getsockoptFn)(void *)GetProcAddress(h, "getsockopt");
    g_ws2.pioctlsocket = (ZC_ioctlsocketFn)(void *)GetProcAddress(h, "ioctlsocket");
    g_ws2.pselect = (ZC_selectFn)(void *)GetProcAddress(h, "select");
    g_ws2.pinet_addr = (ZC_inet_addrFn)(void *)GetProcAddress(h, "inet_addr");
    g_ws2.pgethostbyname = (ZC_gethostbynameFn)(void *)GetProcAddress(h, "gethostbyname");
    if (!g_ws2.pWSAStartup || !g_ws2.pWSACleanup || !g_ws2.pWSAGetLastError ||
        !g_ws2.psocket || !g_ws2.pclosesocket || !g_ws2.pconnect ||
        !g_ws2.psend || !g_ws2.precv || !g_ws2.psetsockopt || !g_ws2.pgetsockopt ||
        !g_ws2.pioctlsocket || !g_ws2.pselect || !g_ws2.pinet_addr || !g_ws2.pgethostbyname) {
        g_ws2.pWSAStartup = NULL;
        return false;
    }
    g_ws2.hmod = h;
    return true;
}

static bool zc_fd_isset(SOCKET s, const fd_set *set) {
    if (!set) return false;
    for (u_int i = 0; i < set->fd_count; ++i) {
        if (set->fd_array[i] == s) return true;
    }
    return false;
}

static bool zc_tls_parse_https_url(
    const char *url,
    char *out_host, size_t host_cap,
    unsigned short *out_port,
    char *out_path, size_t path_cap
) {
    if (!url || !out_host || !out_port) return false;
    if (_strnicmp(url, "https://", 8) != 0) return false;
    for (const unsigned char *s = (const unsigned char *)url; *s; ++s) {
        if (*s < 0x21 || *s >= 0x7F || *s == '\\') return false;
    }

    const char *p = url + 8;
    const char *host_start = p;
    while (*p && *p != ':' && *p != '/' && *p != '?' && *p != '#') {
        if (*p == '@') return false;
        p++;
    }
    size_t hlen = (size_t)(p - host_start);
    if (hlen == 0 || hlen >= host_cap) return false;
    memcpy(out_host, host_start, hlen);
    out_host[hlen] = '\0';

    unsigned short port = 443;
    if (*p == ':') {
        p++;
        if (*p < '0' || *p > '9') return false;
        unsigned long pv = 0;
        while (*p >= '0' && *p <= '9') {
            pv = pv * 10 + (unsigned long)(*p - '0');
            if (pv > 65535UL) return false;
            p++;
        }
        if (pv == 0) return false;
        port = (unsigned short)pv;
        if (*p && *p != '/' && *p != '?' && *p != '#') return false;
    }
    *out_port = port;

    const char *frag = strchr(p, '#');
    size_t plen = frag ? (size_t)(frag - p) : strlen(p);
    if (out_path && path_cap > 0) {
        if (plen == 0) {
            if (path_cap < 2) return false;
            strcpy(out_path, "/");
        } else if (*p == '?') {
            if (plen + 2 > path_cap) return false;
            out_path[0] = '/';
            memcpy(out_path + 1, p, plen);
            out_path[1 + plen] = '\0';
        } else {
            if (plen + 1 > path_cap) return false;
            memcpy(out_path, p, plen);
            out_path[plen] = '\0';
        }
    }
    return true;
}

static SOCKET zc_tls_connect_tcp(const char *host, unsigned short port) {
    if (!host || !host[0]) return INVALID_SOCKET;

    unsigned long addrs[16];
    int addr_count = 0;

    unsigned long ip_num = g_ws2.pinet_addr(host);
    if (ip_num != INADDR_NONE) {
        addrs[addr_count++] = ip_num;
    } else {
        struct hostent *he = g_ws2.pgethostbyname(host);
        if (!he || he->h_addrtype != AF_INET || !he->h_addr_list) {
            return INVALID_SOCKET;
        }
        for (int i = 0; he->h_addr_list[i] != NULL && addr_count < 16; ++i) {
            unsigned long a = 0;
            memcpy(&a, he->h_addr_list[i], 4);
            addrs[addr_count++] = a;
        }
    }

    for (int i = 0; i < addr_count; ++i) {
        SOCKET sock = g_ws2.psocket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock == INVALID_SOCKET) continue;

        u_long nonblock = 1;
        g_ws2.pioctlsocket(sock, FIONBIO, &nonblock);

        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = (unsigned short)((((unsigned short)port & 0xFFu) << 8) |
                                       (((unsigned short)port >> 8) & 0xFFu));
        sa.sin_addr.s_addr = addrs[i];

        int rc = g_ws2.pconnect(sock, (struct sockaddr *)&sa, sizeof(sa));
        bool connected = false;
        if (rc == 0) {
            connected = true;
        } else if (g_ws2.pWSAGetLastError() == WSAEWOULDBLOCK) {
            fd_set wset, eset;
            FD_ZERO(&wset);
            FD_ZERO(&eset);
            FD_SET(sock, &wset);
            FD_SET(sock, &eset);
            struct timeval tv;
            tv.tv_sec = 15;
            tv.tv_usec = 0;
            int sel = g_ws2.pselect(0, NULL, &wset, &eset, &tv);
            if (sel > 0 && zc_fd_isset(sock, &wset) && !zc_fd_isset(sock, &eset)) {
                int so_err = 0;
                int optlen = sizeof(so_err);
                if (g_ws2.pgetsockopt(sock, SOL_SOCKET, SO_ERROR, (char *)&so_err, &optlen) == 0 && so_err == 0) {
                    connected = true;
                }
            }
        }

        if (!connected) {
            g_ws2.pclosesocket(sock);
            continue;
        }

        u_long blocking = 0;
        g_ws2.pioctlsocket(sock, FIONBIO, &blocking);
        DWORD snd_tmo = 15000;
        DWORD rcv_tmo = 30000;
        g_ws2.psetsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char *)&snd_tmo, sizeof(snd_tmo));
        g_ws2.psetsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char *)&rcv_tmo, sizeof(rcv_tmo));
        return sock;
    }

    return INVALID_SOCKET;
}

static int zc_br_sock_read(void *ctx, unsigned char *buf, size_t len) {
    SOCKET sock = *(SOCKET *)ctx;
    int chunk = (len > 32768) ? 32768 : (int)len;
    for (;;) {
        int r = g_ws2.precv(sock, (char *)buf, chunk, 0);
        if (r > 0) return r;
        if (r == 0) return -1;
        if (g_ws2.pWSAGetLastError() == WSAEINTR) continue;
        return -1;
    }
}

static int zc_br_sock_write(void *ctx, const unsigned char *buf, size_t len) {
    SOCKET sock = *(SOCKET *)ctx;
    int chunk = (len > 32768) ? 32768 : (int)len;
    for (;;) {
        int w = g_ws2.psend(sock, (const char *)buf, chunk, 0);
        if (w > 0) return w;
        if (w == 0) return -1;
        if (g_ws2.pWSAGetLastError() == WSAEINTR) continue;
        return -1;
    }
}

static bool zc_ci_starts_with(const char *line, const char *prefix) {
    size_t n = strlen(prefix);
    return _strnicmp(line, prefix, n) == 0;
}

static bool zc_ci_contains(const char *hay, const char *needle) {
    size_t nlen = strlen(needle);
    if (nlen == 0) return true;
    for (const char *p = hay; *p; ++p) {
        if (_strnicmp(p, needle, nlen) == 0) return true;
    }
    return false;
}

static void zc_trim_ascii(char *s) {
    if (!s) return;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n')) {
        s[--len] = '\0';
    }
    size_t lead = 0;
    while (s[lead] == ' ' || s[lead] == '\t') lead++;
    if (lead > 0) memmove(s, s + lead, len - lead + 1);
}

static void zc_append_filtered_headers(
    char *req,
    size_t req_cap,
    size_t *io_pos,
    const char *extra_headers,
    bool same_host,
    bool *out_has_ua
) {
    if (!extra_headers || !extra_headers[0] || !req || !io_pos) return;
    const char *p = extra_headers;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t llen = eol ? (size_t)(eol - p) : strlen(p);
        while (llen > 0 && (p[llen - 1] == '\r' || p[llen - 1] == ' ' || p[llen - 1] == '\t')) {
            llen--;
        }
        if (llen > 0 && llen < 768) {
            char line[768];
            memcpy(line, p, llen);
            line[llen] = '\0';
            if (zc_ci_starts_with(line, "User-Agent:") && out_has_ua) {
                *out_has_ua = true;
            }
            bool skip = (zc_ci_starts_with(line, "Host:") ||
                         zc_ci_starts_with(line, "Connection:") ||
                         zc_ci_starts_with(line, "Accept-Encoding:") ||
                         zc_ci_starts_with(line, "Content-Length:"));
            if (!same_host && (zc_ci_starts_with(line, "Authorization:") ||
                               zc_ci_starts_with(line, "PRIVATE-TOKEN:"))) {
                skip = true;
            }
            if (!skip && (*io_pos + llen + 3 < req_cap)) {
                memcpy(req + *io_pos, line, llen);
                *io_pos += llen;
                req[(*io_pos)++] = '\r';
                req[(*io_pos)++] = '\n';
                req[*io_pos] = '\0';
            }
        }
        if (!eol) break;
        p = eol + 1;
    }
}

static bool zc_tls12_exec_internal(
    const char *method,
    const char *initial_url,
    const char *extra_headers,
    const char *post_body,
    bool follow_redirects,
    const char *dst_path,
    zc_tls12_progress_fn progress_cb,
    void *cb_ctx,
    DWORD *out_status,
    char *out_location,
    size_t loc_sz,
    char **out_resp,
    size_t *out_resp_len,
    unsigned long *out_expected,
    bool *out_has_expected,
    size_t max_bytes
) {
    if (out_status) *out_status = 0;
    if (out_location && loc_sz > 0) out_location[0] = '\0';
    if (out_resp) *out_resp = NULL;
    if (out_resp_len) *out_resp_len = 0;
    if (out_expected) *out_expected = 0;
    if (out_has_expected) *out_has_expected = false;
    if (!initial_url || !initial_url[0]) return false;
    if (!zc_ws2_init()) return false;

    WSADATA wsa;
    if (g_ws2.pWSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;

    char initial_host[256] = {0};
    unsigned short dummy_port = 443;
    if (!zc_tls_parse_https_url(initial_url, initial_host, sizeof(initial_host), &dummy_port, NULL, 0)) {
        g_ws2.pWSACleanup();
        return false;
    }

    char cur_url[2048];
    snprintf(cur_url, sizeof(cur_url), "%s", initial_url);

    bool overall_ok = false;

    for (int redir = 0; redir < 7; ++redir) {
        char host[256] = {0};
        char path[2048] = {0};
        unsigned short port = 443;
        if (!zc_tls_parse_https_url(cur_url, host, sizeof(host), &port, path, sizeof(path))) {
            break;
        }
        bool same_host = (_stricmp(host, initial_host) == 0);

        SOCKET sock = zc_tls_connect_tcp(host, port);
        if (sock == INVALID_SOCKET) break;

        br_ssl_client_context *sc = (br_ssl_client_context *)malloc(sizeof(*sc));
        br_x509_minimal_context *xc = (br_x509_minimal_context *)malloc(sizeof(*xc));
        unsigned char *iobuf = (unsigned char *)malloc(BR_SSL_BUFSIZE_BIDI);
        char *hdr_buf = (char *)malloc(32768);
        if (!sc || !xc || !iobuf || !hdr_buf) {
            if (hdr_buf) free(hdr_buf);
            if (iobuf) free(iobuf);
            if (xc) free(xc);
            if (sc) free(sc);
            g_ws2.pclosesocket(sock);
            break;
        }

        br_ssl_client_init_full(sc, xc, TAs, TAs_NUM);

        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        uint64_t secs = ((((uint64_t)ft.dwHighDateTime << 32) | (uint64_t)ft.dwLowDateTime) / 10000000ULL);
        br_x509_minimal_set_time(xc, (uint32_t)(secs / 86400ULL) + 584754U, (uint32_t)(secs % 86400ULL));

        br_ssl_engine_set_buffer(&sc->eng, iobuf, BR_SSL_BUFSIZE_BIDI, 1);
        br_ssl_client_reset(sc, host, 0);

        br_sslio_context ioc;
        br_sslio_init(&ioc, &sc->eng, zc_br_sock_read, &sock, zc_br_sock_write, &sock);

        const char *m_str = (redir == 0 && method && method[0]) ? method : "GET";
        size_t post_len = (redir == 0 && post_body && _stricmp(m_str, "POST") == 0) ? strlen(post_body) : 0;

        char req[4096];
        int req_pos_int;
        if (port == 443) {
            req_pos_int = snprintf(req, sizeof(req),
                                   "%s %s HTTP/1.1\r\n"
                                   "Host: %s\r\n",
                                   m_str, path, host);
        } else {
            req_pos_int = snprintf(req, sizeof(req),
                                   "%s %s HTTP/1.1\r\n"
                                   "Host: %s:%u\r\n",
                                   m_str, path, host, (unsigned)port);
        }

        bool hdr_build_ok = (req_pos_int > 0 && (size_t)req_pos_int < sizeof(req));
        size_t req_pos = hdr_build_ok ? (size_t)req_pos_int : 0;
        bool has_ua = false;
        if (hdr_build_ok) {
            zc_append_filtered_headers(req, sizeof(req), &req_pos, extra_headers, same_host, &has_ua);
            if (!has_ua && req_pos + 40 < sizeof(req)) {
                req_pos += (size_t)snprintf(req + req_pos, sizeof(req) - req_pos,
                                            "User-Agent: ZuCompleluxe-Updater\r\n");
            }
            if (post_len > 0 && req_pos + 64 < sizeof(req)) {
                req_pos += (size_t)snprintf(req + req_pos, sizeof(req) - req_pos,
                                            "Content-Length: %zu\r\n", post_len);
            }
            if (req_pos + 64 < sizeof(req)) {
                req_pos += (size_t)snprintf(req + req_pos, sizeof(req) - req_pos,
                                            "Accept-Encoding: identity\r\n"
                                            "Connection: close\r\n\r\n");
            } else {
                hdr_build_ok = false;
            }
        }

        bool io_ok = (hdr_build_ok && br_sslio_write_all(&ioc, req, req_pos) == 0);
        if (io_ok && post_len > 0) {
            io_ok = (br_sslio_write_all(&ioc, post_body, post_len) == 0);
        }
        if (io_ok) {
            io_ok = (br_sslio_flush(&ioc) == 0);
        }
        SecureZeroMemory(req, sizeof(req));

        size_t hdr_len = 0;
        size_t body_pre_len = 0;
        const char *body_pre = NULL;

        if (io_ok) {
            while (hdr_len + 1 < 32768) {
                int r = br_sslio_read(&ioc, hdr_buf + hdr_len, 32767 - hdr_len);
                if (r <= 0) break;
                hdr_len += (size_t)r;
                hdr_buf[hdr_len] = '\0';
                char *end_hdr = strstr(hdr_buf, "\r\n\r\n");
                if (end_hdr) {
                    size_t hdr_only = (size_t)(end_hdr - hdr_buf) + 4;
                    body_pre = hdr_buf + hdr_only;
                    body_pre_len = hdr_len - hdr_only;
                    *end_hdr = '\0';
                    break;
                }
            }
        }

        DWORD status_code = 0;
        bool is_chunked = false;
        bool has_cl = false;
        unsigned long content_len = 0;
        char location[2048] = {0};

        if (io_ok && body_pre != NULL) {
            char *line_start = hdr_buf;
            bool first_line = true;
            while (line_start && *line_start) {
                char *crlf = strstr(line_start, "\r\n");
                if (crlf) *crlf = '\0';

                if (first_line) {
                    first_line = false;
                    if (_strnicmp(line_start, "HTTP/", 5) == 0) {
                        const char *sp = strchr(line_start, ' ');
                        if (sp) status_code = (DWORD)strtoul(sp + 1, NULL, 10);
                    }
                } else {
                    if (zc_ci_starts_with(line_start, "Content-Length:")) {
                        content_len = strtoul(line_start + 15, NULL, 10);
                        has_cl = true;
                    } else if (zc_ci_starts_with(line_start, "Transfer-Encoding:")) {
                        if (zc_ci_contains(line_start + 18, "chunked")) {
                            is_chunked = true;
                        }
                    } else if (zc_ci_starts_with(line_start, "Location:")) {
                        snprintf(location, sizeof(location), "%s", line_start + 9);
                        zc_trim_ascii(location);
                    }
                }

                line_start = crlf ? (crlf + 2) : NULL;
            }
        }

        bool is_redir_status = (status_code == 301 || status_code == 302 || status_code == 303 ||
                                status_code == 307 || status_code == 308);
        if (is_redir_status && location[0]) {
            char next_url[2048] = {0};
            if (_strnicmp(location, "https://", 8) == 0) {
                snprintf(next_url, sizeof(next_url), "%s", location);
            } else if (location[0] == '/') {
                if (port == 443) {
                    snprintf(next_url, sizeof(next_url), "https://%s%s", host, location);
                } else {
                    snprintf(next_url, sizeof(next_url), "https://%s:%u%s", host, (unsigned)port, location);
                }
            }
            if (!follow_redirects) {
                if (out_status) *out_status = status_code;
                if (out_location && loc_sz > 0 && next_url[0]) {
                    snprintf(out_location, loc_sz, "%s", next_url);
                }
                free(hdr_buf);
                free(iobuf);
                free(xc);
                free(sc);
                g_ws2.pclosesocket(sock);
                overall_ok = (next_url[0] != '\0');
                break;
            }
            free(hdr_buf);
            free(iobuf);
            free(xc);
            free(sc);
            g_ws2.pclosesocket(sock);
            if (!next_url[0]) break;
            snprintf(cur_url, sizeof(cur_url), "%s", next_url);
            continue;
        }

        if (out_status) *out_status = status_code;
        if (out_expected) *out_expected = content_len;
        if (out_has_expected) *out_has_expected = (!is_chunked && has_cl && content_len > 0);

        if (status_code == 0) {
            free(hdr_buf);
            free(iobuf);
            free(xc);
            free(sc);
            g_ws2.pclosesocket(sock);
            break;
        }

        FILE *fp = NULL;
        char *mem_buf = NULL;
        size_t mem_cap = 0;
        size_t mem_written = 0;

        if (dst_path && dst_path[0]) {
            fp = fopen(dst_path, "wb");
            if (!fp) {
                free(hdr_buf);
                free(iobuf);
                free(xc);
                free(sc);
                g_ws2.pclosesocket(sock);
                break;
            }
        } else if (out_resp) {
            mem_cap = (has_cl && content_len > 0 && content_len < max_bytes) ? (size_t)content_len + 1 : 16384;
            mem_buf = (char *)malloc(mem_cap);
            if (!mem_buf) {
                free(hdr_buf);
                free(iobuf);
                free(xc);
                free(sc);
                g_ws2.pclosesocket(sock);
                break;
            }
        }

        unsigned long total_body = 0;
        bool body_ok = true;

        int ch_state = 0;
        unsigned long ch_rem = 0;
        bool ch_done = false;
        unsigned char io_tmp[16384];
        size_t pre_off = 0;

        for (;;) {
            const unsigned char *src_ptr = NULL;
            size_t src_len = 0;
            if (pre_off < body_pre_len) {
                src_ptr = (const unsigned char *)(body_pre + pre_off);
                src_len = body_pre_len - pre_off;
                pre_off = body_pre_len;
            } else {
                if ((has_cl && !is_chunked && total_body >= content_len) || (is_chunked && ch_done)) {
                    break;
                }
                int r = br_sslio_read(&ioc, io_tmp, sizeof(io_tmp));
                if (r <= 0) break;
                src_ptr = io_tmp;
                src_len = (size_t)r;
            }

            if (!is_chunked) {
                size_t take = src_len;
                if (has_cl && total_body + take > content_len) {
                    take = (size_t)(content_len - total_body);
                }
                if ((size_t)total_body + take > max_bytes) {
                    body_ok = false;
                    break;
                }
                if (take > 0) {
                    if (fp) {
                        if (fwrite(src_ptr, 1, take, fp) != take) {
                            body_ok = false;
                            break;
                        }
                    } else if (mem_buf) {
                        if (mem_written + take + 1 > mem_cap) {
                            size_t next_cap = mem_cap * 2;
                            if (next_cap < mem_written + take + 1) next_cap = mem_written + take + 1;
                            if (next_cap > max_bytes + 1) next_cap = max_bytes + 1;
                            char *nb = (char *)realloc(mem_buf, next_cap);
                            if (!nb) { body_ok = false; break; }
                            mem_buf = nb;
                            mem_cap = next_cap;
                        }
                        memcpy(mem_buf + mem_written, src_ptr, take);
                        mem_written += take;
                    }
                    total_body += (unsigned long)take;
                    if (progress_cb) {
                        progress_cb(total_body, content_len, has_cl && content_len > 0, cb_ctx);
                    }
                }
            } else {
                size_t idx = 0;
                while (idx < src_len && !ch_done && body_ok) {
                    unsigned char c = src_ptr[idx];
                    if (ch_state == 0) {
                        if (c == '\r' || c == ';') {
                            ch_state = 1;
                            idx++;
                        } else if (c == '\n') {
                            if (ch_rem == 0) { ch_done = true; ch_state = 5; }
                            else { ch_state = 2; }
                            idx++;
                        } else if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) {
                            unsigned long d = (c <= '9') ? (unsigned long)(c - '0') :
                                              (c <= 'F') ? (unsigned long)(c - 'A' + 10) : (unsigned long)(c - 'a' + 10);
                            ch_rem = (ch_rem << 4) | d;
                            idx++;
                        } else {
                            body_ok = false;
                        }
                    } else if (ch_state == 1) {
                        idx++;
                        if (c == '\n') {
                            if (ch_rem == 0) { ch_done = true; ch_state = 5; }
                            else { ch_state = 2; }
                        }
                    } else if (ch_state == 2) {
                        size_t avail_in = src_len - idx;
                        size_t take = (avail_in < ch_rem) ? avail_in : (size_t)ch_rem;
                        if ((size_t)total_body + take > max_bytes) {
                            body_ok = false;
                            break;
                        }
                        if (take > 0) {
                            if (fp) {
                                if (fwrite(src_ptr + idx, 1, take, fp) != take) {
                                    body_ok = false;
                                    break;
                                }
                            } else if (mem_buf) {
                                if (mem_written + take + 1 > mem_cap) {
                                    size_t next_cap = mem_cap * 2;
                                    if (next_cap < mem_written + take + 1) next_cap = mem_written + take + 1;
                                    if (next_cap > max_bytes + 1) next_cap = max_bytes + 1;
                                    char *nb = (char *)realloc(mem_buf, next_cap);
                                    if (!nb) { body_ok = false; break; }
                                    mem_buf = nb;
                                    mem_cap = next_cap;
                                }
                                memcpy(mem_buf + mem_written, src_ptr + idx, take);
                                mem_written += take;
                            }
                            total_body += (unsigned long)take;
                            ch_rem -= (unsigned long)take;
                            idx += take;
                            if (progress_cb) {
                                progress_cb(total_body, content_len, false, cb_ctx);
                            }
                        }
                        if (ch_rem == 0) ch_state = 3;
                    } else if (ch_state == 3) {
                        idx++;
                        if (c == '\r') ch_state = 4;
                        else if (c == '\n') { ch_rem = 0; ch_state = 0; }
                        else body_ok = false;
                    } else if (ch_state == 4) {
                        idx++;
                        if (c == '\n') { ch_rem = 0; ch_state = 0; }
                        else body_ok = false;
                    }
                }
            }
            if (!body_ok) break;
        }

        if (fp) fclose(fp);

        int ssl_err = br_ssl_engine_last_error(&sc->eng);
        bool complete = false;
        if (body_ok) {
            if (is_chunked) {
                complete = ch_done;
            } else if (has_cl) {
                complete = (total_body == content_len);
            } else {
                complete = (ssl_err == BR_ERR_OK && (total_body > 0 || status_code != 200));
            }
        }

        if (complete) {
            if (out_resp_len) *out_resp_len = (size_t)total_body;
            if (out_resp && mem_buf) {
                mem_buf[mem_written] = '\0';
                *out_resp = mem_buf;
            } else if (mem_buf) {
                free(mem_buf);
            }
        } else {
            if (mem_buf) free(mem_buf);
            if (dst_path && dst_path[0]) {
                DeleteFileA(dst_path);
            }
        }

        free(hdr_buf);
        free(iobuf);
        free(xc);
        free(sc);
        g_ws2.pclosesocket(sock);
        overall_ok = complete;
        break;
    }

    g_ws2.pWSACleanup();
    return overall_ok;
}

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
) {
    return zc_tls12_exec_internal(
        method, url, extra_headers, post_body, follow_redirects, NULL, NULL, NULL,
        out_status, out_location, loc_sz, out_resp, out_resp_len, NULL, NULL,
        (max_bytes > 0) ? max_bytes : (4u * 1024u * 1024u)
    );
}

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
) {
    if (!dst_path || !dst_path[0]) return false;
    size_t dlen = 0;
    bool ok = zc_tls12_exec_internal(
        "GET", url, extra_headers, NULL, true, dst_path, progress_cb, cb_ctx,
        out_status, NULL, 0, NULL, &dlen, out_expected, out_has_expected,
        (max_bytes > 0) ? (size_t)max_bytes : (512u * 1024u * 1024u)
    );
    if (out_downloaded) *out_downloaded = (unsigned long)dlen;
    return ok;
}
