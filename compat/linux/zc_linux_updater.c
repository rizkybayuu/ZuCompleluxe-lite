#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "zc_linux_updater.h"
#include "../../android/patcher/jni/zc_patcher_clay_app.h"

#include <ctype.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef ZC_GITHUB_OAUTH_CLIENT_ID
#define ZC_GITHUB_OAUTH_CLIENT_ID ""
#endif
#ifndef ZC_GITLAB_OAUTH_CLIENT_ID
#define ZC_GITLAB_OAUTH_CLIENT_ID ""
#endif

/* ---- Dynamic libcurl ABI constants (x86_64 Linux) ---- */
#define ZC_CURL_GLOBAL_DEFAULT      3L
#define ZC_CURLOPT_WRITEDATA        10001
#define ZC_CURLOPT_URL              10002
#define ZC_CURLOPT_POSTFIELDS       10015
#define ZC_CURLOPT_USERAGENT        10018
#define ZC_CURLOPT_HTTPHEADER       10023
#define ZC_CURLOPT_HEADERDATA       10029
#define ZC_CURLOPT_XFERINFODATA     10057
#define ZC_CURLOPT_TIMEOUT          13
#define ZC_CURLOPT_NOPROGRESS       43
#define ZC_CURLOPT_FAILONERROR      45
#define ZC_CURLOPT_POST             47
#define ZC_CURLOPT_FOLLOWLOCATION   52
#define ZC_CURLOPT_MAXREDIRS        68
#define ZC_CURLOPT_CONNECTTIMEOUT   78
#define ZC_CURLOPT_WRITEFUNCTION    20011
#define ZC_CURLOPT_HEADERFUNCTION   20079
#define ZC_CURLOPT_XFERINFOFUNCTION 20219
#define ZC_CURLINFO_RESPONSE_CODE   0x200002

typedef void ZC_CURL;
struct zc_curl_slist { char *data; struct zc_curl_slist *next; };

typedef int  (*fn_curl_global_init)(long flags);
typedef ZC_CURL *(*fn_curl_easy_init)(void);
typedef int  (*fn_curl_easy_setopt)(ZC_CURL *curl, int option, ...);
typedef int  (*fn_curl_easy_perform)(ZC_CURL *curl);
typedef int  (*fn_curl_easy_getinfo)(ZC_CURL *curl, int info, ...);
typedef void (*fn_curl_easy_cleanup)(ZC_CURL *curl);
typedef const char *(*fn_curl_easy_strerror)(int code);
typedef struct zc_curl_slist *(*fn_curl_slist_append)(struct zc_curl_slist *list, const char *str);
typedef void (*fn_curl_slist_free_all)(struct zc_curl_slist *list);

typedef size_t (*zc_curl_write_cb)(char *ptr, size_t size, size_t nmemb, void *userdata);
typedef int    (*zc_curl_xfer_cb)(void *clientp, int64_t dltotal, int64_t dlnow,
                                  int64_t ultotal, int64_t ulnow);

static struct {
    bool initialized;
    bool available;
    void *dl;
    fn_curl_global_init    global_init;
    fn_curl_easy_init      easy_init;
    fn_curl_easy_setopt    easy_setopt;
    fn_curl_easy_perform   easy_perform;
    fn_curl_easy_getinfo   easy_getinfo;
    fn_curl_easy_cleanup   easy_cleanup;
    fn_curl_easy_strerror  easy_strerror;
    fn_curl_slist_append   slist_append;
    fn_curl_slist_free_all slist_free_all;
} s_curl;

static pthread_mutex_t s_up_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t s_gl_refresh_lock = PTHREAD_MUTEX_INITIALIZER;
static char s_cfg_dir[1152] = {0};
static char s_conf_dir[1152] = {0};
static char s_cur_ver[64] = "v0.8.0.4";
static bool s_is_lite = false;
static char s_gh_user[64] = {0};
static char s_gh_token[512] = {0};
static char s_gh_oauth_cid[128] = {0};
static char s_gl_user[64] = {0};
static char s_gl_token[512] = {0};
static char s_gl_refresh_token[512] = {0};
static char s_gl_oauth_cid[128] = {0};
static uint64_t s_worker_gen[2] = { 0, 0 };
static char s_active_dev_code[2][32] = {{0}, {0}};
static char s_active_dev_uri[2][256] = {{0}, {0}};
static bool s_check_busy = false;
static bool s_dl_busy = false;
static int  s_active_dl_prov = 0;
static char s_active_dl_tag[64] = {0};
static char s_active_dl_url[512] = {0};
static char s_active_dl_asset[256] = {0};
static int  s_last_check_prov = 0;
static char s_last_check_tag[64] = {0};
static char s_last_check_dl_url[512] = {0};
static char s_last_check_api_asset_url[512] = {0};
static int  s_last_pct = -1;
static void (*s_quit_cb)(void) = NULL;
static void (*s_open_url_cb)(const char *url) = NULL;
static void (*s_copy_text_cb)(const char *text, const char *toast_msg) = NULL;

static void zc_wipe_mem(void *p, size_t n) {
    if (!p || n == 0) return;
    volatile unsigned char *vp = (volatile unsigned char *)p;
    while (n--) *vp++ = 0;
}

static const char *repo_slug(void) {
    return s_is_lite ? "ZuCompleluxe-lite" : "ZuCompleluxe";
}

static const char *provider_name(int prov) {
    return (prov == 1) ? "GitLab" : "GitHub";
}

static const char *provider_scope(int prov) {
    return (prov == 1) ? "read_api" : "repo";
}

static const char *provider_token_page_url(int prov) {
    return (prov == 1)
        ? "https://gitlab.com/-/user_settings/personal_access_tokens?name=ZuCompleluxe-Updater&scopes=read_api"
        : "https://github.com/settings/tokens/new?description=ZuCompleluxe-Updater&scopes=repo";
}

static const char *default_releases_html(int provider) {
    if (provider == 1) {
        return s_is_lite
            ? "https://gitlab.com/rizkybayuu/ZuCompleluxe-lite/-/releases"
            : "https://gitlab.com/rizkybayuu/ZuCompleluxe/-/releases";
    }
    return s_is_lite
        ? "https://github.com/rizkybayuu/ZuCompleluxe-lite/releases/latest"
        : "https://github.com/rizkybayuu/ZuCompleluxe/releases/latest";
}

static bool ensure_curl_loaded(void) {
    pthread_mutex_lock(&s_up_lock);
    if (!s_curl.initialized) {
        s_curl.initialized = true;
        const char *cands[] = { "libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so" };
        for (size_t i = 0; i < sizeof(cands) / sizeof(cands[0]); ++i) {
            void *h = dlopen(cands[i], RTLD_LAZY | RTLD_LOCAL);
            if (!h) continue;
            s_curl.global_init    = (fn_curl_global_init)dlsym(h, "curl_global_init");
            s_curl.easy_init      = (fn_curl_easy_init)dlsym(h, "curl_easy_init");
            s_curl.easy_setopt    = (fn_curl_easy_setopt)dlsym(h, "curl_easy_setopt");
            s_curl.easy_perform   = (fn_curl_easy_perform)dlsym(h, "curl_easy_perform");
            s_curl.easy_getinfo   = (fn_curl_easy_getinfo)dlsym(h, "curl_easy_getinfo");
            s_curl.easy_cleanup   = (fn_curl_easy_cleanup)dlsym(h, "curl_easy_cleanup");
            s_curl.easy_strerror  = (fn_curl_easy_strerror)dlsym(h, "curl_easy_strerror");
            s_curl.slist_append   = (fn_curl_slist_append)dlsym(h, "curl_slist_append");
            s_curl.slist_free_all = (fn_curl_slist_free_all)dlsym(h, "curl_slist_free_all");
            if (s_curl.global_init && s_curl.easy_init && s_curl.easy_setopt &&
                s_curl.easy_perform && s_curl.easy_getinfo && s_curl.easy_cleanup &&
                s_curl.slist_append && s_curl.slist_free_all) {
                s_curl.dl = h;
                s_curl.global_init(ZC_CURL_GLOBAL_DEFAULT);
                s_curl.available = true;
                break;
            }
            dlclose(h);
        }
    }
    bool ok = s_curl.available;
    pthread_mutex_unlock(&s_up_lock);
    return ok;
}

/* ---- Private App-Owned Session Persistence (<cfg_dir>/repo_auth.conf, 0600) ---- */

static void trim_ws(char *s) {
    if (!s) return;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
                       s[len - 1] == ' ' || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
    size_t lead = 0;
    while (s[lead] == ' ' || s[lead] == '\t') lead++;
    if (lead > 0) memmove(s, s + lead, strlen(s + lead) + 1);
}

static void load_tokens_locked(void) {
    s_gh_user[0] = '\0';
    s_gh_token[0] = '\0';
    s_gh_oauth_cid[0] = '\0';
    s_gl_user[0] = '\0';
    s_gl_token[0] = '\0';
    s_gl_refresh_token[0] = '\0';
    s_gl_oauth_cid[0] = '\0';
    if (!s_cfg_dir[0]) return;
    char path[1280];
    snprintf(path, sizeof(path), "%s/repo_auth.conf", s_cfg_dir);
    FILE *fp = fopen(path, "r");
    if (!fp) return;
    char line[700];
    while (fgets(line, sizeof(line), fp) != NULL) {
        trim_ws(line);
        if (strncmp(line, "gh_user=", 8) == 0) {
            snprintf(s_gh_user, sizeof(s_gh_user), "%s", line + 8);
        } else if (strncmp(line, "gh_token=", 9) == 0) {
            snprintf(s_gh_token, sizeof(s_gh_token), "%s", line + 9);
        } else if (strncmp(line, "gh_oauth_client_id=", 19) == 0) {
            snprintf(s_gh_oauth_cid, sizeof(s_gh_oauth_cid), "%s", line + 19);
        } else if (strncmp(line, "gl_user=", 8) == 0) {
            snprintf(s_gl_user, sizeof(s_gl_user), "%s", line + 8);
        } else if (strncmp(line, "gl_token=", 9) == 0) {
            snprintf(s_gl_token, sizeof(s_gl_token), "%s", line + 9);
        } else if (strncmp(line, "gl_refresh_token=", 17) == 0) {
            snprintf(s_gl_refresh_token, sizeof(s_gl_refresh_token), "%s", line + 17);
        } else if (strncmp(line, "gl_oauth_client_id=", 19) == 0) {
            snprintf(s_gl_oauth_cid, sizeof(s_gl_oauth_cid), "%s", line + 19);
        }
    }
    zc_wipe_mem(line, sizeof(line));
    fclose(fp);
}

static void save_tokens_locked(void) {
    if (!s_cfg_dir[0]) return;
    char path[1280];
    snprintf(path, sizeof(path), "%s/repo_auth.conf", s_cfg_dir);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return;
    FILE *fp = fdopen(fd, "w");
    if (!fp) { close(fd); return; }
    fprintf(fp, "# ZuCompleluxe private repository session config\n");
    if (s_gh_user[0]) fprintf(fp, "gh_user=%s\n", s_gh_user);
    if (s_gh_token[0]) fprintf(fp, "gh_token=%s\n", s_gh_token);
    if (s_gh_oauth_cid[0]) fprintf(fp, "gh_oauth_client_id=%s\n", s_gh_oauth_cid);
    if (s_gl_user[0]) fprintf(fp, "gl_user=%s\n", s_gl_user);
    if (s_gl_token[0]) fprintf(fp, "gl_token=%s\n", s_gl_token);
    if (s_gl_refresh_token[0]) fprintf(fp, "gl_refresh_token=%s\n", s_gl_refresh_token);
    if (s_gl_oauth_cid[0]) fprintf(fp, "gl_oauth_client_id=%s\n", s_gl_oauth_cid);
    fclose(fp);
}

static bool load_oauth_client_id(int prov, char *out_cid, size_t cap) {
    if (!out_cid || cap == 0) return false;
    out_cid[0] = '\0';
    const char *macro_cid = (prov == 1) ? ZC_GITLAB_OAUTH_CLIENT_ID : ZC_GITHUB_OAUTH_CLIENT_ID;
    if (macro_cid && macro_cid[0]) {
        snprintf(out_cid, cap, "%s", macro_cid);
        return true;
    }

    char cfg_dir_copy[1152] = {0};
    char conf_dir_copy[1152] = {0};
    char cached_cid[128] = {0};
    pthread_mutex_lock(&s_up_lock);
    snprintf(cfg_dir_copy, sizeof(cfg_dir_copy), "%s", s_cfg_dir);
    snprintf(conf_dir_copy, sizeof(conf_dir_copy), "%s", s_conf_dir);
    snprintf(cached_cid, sizeof(cached_cid), "%s", (prov == 1) ? s_gl_oauth_cid : s_gh_oauth_cid);
    pthread_mutex_unlock(&s_up_lock);

    const char *dirs[2] = { conf_dir_copy, cfg_dir_copy };
    const char *rel_paths[4] = {
        "properties/zucomplexconf.ini", "zucomplexconf.ini",
        "properties/zucomplexconf.inf", "ZuCompleluxe.inf"
    };
    const char *target_sec = (prov == 1) ? "[GitLabAuth]" : "[GitHubAuth]";
    for (int d = 0; d < 2; ++d) {
        if (!dirs[d] || !dirs[d][0]) continue;
        for (int f = 0; f < 4; ++f) {
            char inf_path[1280];
            snprintf(inf_path, sizeof(inf_path), "%s/%s", dirs[d], rel_paths[f]);
            FILE *fp = fopen(inf_path, "r");
            if (!fp) continue;
            bool in_sec = false;
            char line[512];
            while (fgets(line, sizeof(line), fp) != NULL) {
                trim_ws(line);
                if (!line[0] || line[0] == ';' || line[0] == '#') continue;
                if (line[0] == '[') {
                    in_sec = (strcasecmp(line, target_sec) == 0);
                    continue;
                }
                if (in_sec) {
                    char *eq = strchr(line, '=');
                    if (!eq) continue;
                    *eq = '\0';
                    char *k = line;
                    char *v = eq + 1;
                    trim_ws(k);
                    trim_ws(v);
                    if (strcasecmp(k, "OAuthClientId") == 0 && v[0]) {
                        snprintf(out_cid, cap, "%s", v);
                        fclose(fp);
                        return true;
                    }
                }
            }
            fclose(fp);
        }
    }

    if (cached_cid[0]) {
        snprintf(out_cid, cap, "%s", cached_cid);
        return true;
    }
    return false;
}

/* ---- Memory HTTP Buffer + Request/Header Helper ---- */

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
} mem_buf_t;

typedef struct {
    char *location;
    size_t cap;
} hdr_capture_t;

static size_t mem_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    mem_buf_t *mb = (mem_buf_t *)userdata;
    size_t add = size * nmemb;
    if (add == 0) return 0;
    if (mb->len + add + 1 > 2 * 1024 * 1024) return 0; /* 2 MiB JSON cap */
    if (mb->len + add + 1 > mb->cap) {
        size_t ncap = (mb->cap == 0) ? 8192 : mb->cap * 2;
        while (ncap < mb->len + add + 1) ncap *= 2;
        char *nb = (char *)realloc(mb->buf, ncap);
        if (!nb) return 0;
        mb->buf = nb;
        mb->cap = ncap;
    }
    memcpy(mb->buf + mb->len, ptr, add);
    mb->len += add;
    mb->buf[mb->len] = '\0';
    return add;
}

static size_t header_loc_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    hdr_capture_t *hc = (hdr_capture_t *)userdata;
    size_t total = size * nmemb;
    if (hc && hc->location && hc->cap > 0 && total > 9 && strncasecmp(ptr, "Location:", 9) == 0) {
        const char *v = ptr + 9;
        size_t rem = total - 9;
        while (rem > 0 && (*v == ' ' || *v == '\t')) { v++; rem--; }
        while (rem > 0 && (v[rem - 1] == '\r' || v[rem - 1] == '\n' || v[rem - 1] == ' ' || v[rem - 1] == '\t')) {
            rem--;
        }
        size_t n = (rem < hc->cap - 1) ? rem : (hc->cap - 1);
        memcpy(hc->location, v, n);
        hc->location[n] = '\0';
    }
    return total;
}

static int http_exchange(const char *method, const char *url,
                         const char *auth_hdr, const char *accept_hdr,
                         const char *content_type_hdr, const char *post_body,
                         bool follow_redirects, long *out_http_code,
                         mem_buf_t *out_body, char *out_location, size_t loc_cap,
                         char *out_err, size_t err_cap) {
    if (out_http_code) *out_http_code = 0;
    if (out_body) {
        out_body->buf = NULL;
        out_body->len = 0;
        out_body->cap = 0;
    }
    if (out_location && loc_cap > 0) out_location[0] = '\0';
    if (!ensure_curl_loaded()) {
        if (out_err && err_cap > 0) {
            snprintf(out_err, err_cap, "libcurl.so.4 not found on this Linux system.");
        }
        return -1;
    }

    ZC_CURL *curl = s_curl.easy_init();
    if (!curl) {
        if (out_err && err_cap > 0) snprintf(out_err, err_cap, "curl_easy_init failed.");
        return -2;
    }

    struct zc_curl_slist *hdrs = NULL;
    hdrs = s_curl.slist_append(hdrs, accept_hdr ? accept_hdr : "Accept: application/json");
    if (content_type_hdr && content_type_hdr[0]) {
        hdrs = s_curl.slist_append(hdrs, content_type_hdr);
    }
    if (auth_hdr && auth_hdr[0]) {
        hdrs = s_curl.slist_append(hdrs, auth_hdr);
    }

    hdr_capture_t hcap = { out_location, loc_cap };
    char ua[64];
    snprintf(ua, sizeof(ua), "ZuCompleluxe-Updater/%s",
             (s_cur_ver[0] == 'v' || s_cur_ver[0] == 'V') ? (s_cur_ver + 1) : s_cur_ver);

    s_curl.easy_setopt(curl, ZC_CURLOPT_URL, url);
    s_curl.easy_setopt(curl, ZC_CURLOPT_USERAGENT, ua);
    s_curl.easy_setopt(curl, ZC_CURLOPT_HTTPHEADER, hdrs);
    if (out_body) {
        s_curl.easy_setopt(curl, ZC_CURLOPT_WRITEFUNCTION, (zc_curl_write_cb)mem_write_cb);
        s_curl.easy_setopt(curl, ZC_CURLOPT_WRITEDATA, out_body);
    }
    if (out_location && loc_cap > 0) {
        s_curl.easy_setopt(curl, ZC_CURLOPT_HEADERFUNCTION, (zc_curl_write_cb)header_loc_cb);
        s_curl.easy_setopt(curl, ZC_CURLOPT_HEADERDATA, &hcap);
    }
    if (method && strcmp(method, "POST") == 0) {
        s_curl.easy_setopt(curl, ZC_CURLOPT_POST, 1L);
        s_curl.easy_setopt(curl, ZC_CURLOPT_POSTFIELDS, post_body ? post_body : "");
    }
    s_curl.easy_setopt(curl, ZC_CURLOPT_FOLLOWLOCATION, follow_redirects ? 1L : 0L);
    s_curl.easy_setopt(curl, ZC_CURLOPT_MAXREDIRS, follow_redirects ? 8L : 0L);
    s_curl.easy_setopt(curl, ZC_CURLOPT_CONNECTTIMEOUT, 10L);
    s_curl.easy_setopt(curl, ZC_CURLOPT_TIMEOUT, 20L);
    s_curl.easy_setopt(curl, ZC_CURLOPT_NOPROGRESS, 1L);

    int rc = s_curl.easy_perform(curl);
    long code = 0;
    s_curl.easy_getinfo(curl, ZC_CURLINFO_RESPONSE_CODE, &code);
    if (out_http_code) *out_http_code = code;

    if (rc != 0 && out_err && err_cap > 0) {
        const char *msg = s_curl.easy_strerror ? s_curl.easy_strerror(rc) : "network error";
        snprintf(out_err, err_cap, "Network error (%d): %s", rc, msg);
    }
    s_curl.slist_free_all(hdrs);
    s_curl.easy_cleanup(curl);
    return rc;
}

/* ---- Top-Level / Object-Depth-Aware JSON Helpers ---- */

static const char *skip_jws(const char *p) {
    while (p && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    return p;
}

static const char *skip_jstr(const char *p) {
    if (!p || *p != '"') return p;
    p++;
    while (*p) {
        if (*p == '\\' && p[1]) { p += 2; continue; }
        if (*p == '"') return p + 1;
        p++;
    }
    return p;
}

static const char *skip_jval(const char *p) {
    p = skip_jws(p);
    if (!p || !*p) return p;
    if (*p == '"') return skip_jstr(p);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (*p) {
            if (*p == '"') {
                p = skip_jstr(p);
                continue;
            }
            if (*p == '{' || *p == '[') depth++;
            else if (*p == '}' || *p == ']') {
                depth--;
                p++;
                if (depth <= 0) break;
                continue;
            }
            p++;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' &&
           *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') {
        p++;
    }
    return p;
}

static void copy_json_str(const char *q_start, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!q_start || *q_start != '"') return;
    const char *p = q_start + 1;
    size_t w = 0;
    while (*p && *p != '"' && w + 1 < cap) {
        if (*p == '\\' && p[1]) {
            p++;
            char ch = *p;
            if (ch == 'n') ch = '\n';
            else if (ch == 'r') { p++; continue; }
            else if (ch == 't') ch = ' ';
            out[w++] = ch;
            p++;
        } else {
            out[w++] = *p++;
        }
    }
    out[w] = '\0';
}

static const char *find_first_json_object(const char *json) {
    const char *p = skip_jws(json);
    if (!p) return NULL;
    if (*p == '[') {
        p = skip_jws(p + 1);
    }
    return (*p == '{') ? p : NULL;
}

/* Looks up key strictly at top level of the given JSON object `{...}` (never descending into nested objects). */
static const char *json_obj_find_val(const char *obj, const char *key) {
    const char *p = find_first_json_object(obj);
    if (!p || !key) return NULL;
    p = skip_jws(p + 1);
    size_t klen = strlen(key);
    while (*p && *p != '}') {
        if (*p != '"') { p++; continue; }
        const char *kstart = p + 1;
        const char *kend_q = skip_jstr(p);
        size_t this_len = (kend_q > p + 1) ? (size_t)((kend_q - 1) - kstart) : 0;
        p = skip_jws(kend_q);
        if (*p != ':') {
            p = skip_jws(p);
            continue;
        }
        p = skip_jws(p + 1);
        if (this_len == klen && strncmp(kstart, key, klen) == 0) {
            return p;
        }
        p = skip_jval(p);
        p = skip_jws(p);
        if (*p == ',') p = skip_jws(p + 1);
    }
    return NULL;
}

static bool json_get_obj_str(const char *obj, const char *key, char *out, size_t cap) {
    if (!out || cap == 0) return false;
    out[0] = '\0';
    const char *v = json_obj_find_val(obj, key);
    if (!v || *v != '"') return false;
    copy_json_str(v, out, cap);
    return true;
}

static bool json_get_obj_int(const char *obj, const char *key, long *out_val) {
    const char *v = json_obj_find_val(obj, key);
    if (!v) return false;
    if (!isdigit((unsigned char)*v) && *v != '-') return false;
    if (out_val) *out_val = strtol(v, NULL, 10);
    return true;
}

static const char *json_find_obj_child(const char *obj, const char *key) {
    const char *v = json_obj_find_val(obj, key);
    if (!v || (*v != '{' && *v != '[')) return NULL;
    return v;
}

static int parse_semver_tuple(const char *tag, int out[4]) {
    out[0] = out[1] = out[2] = out[3] = 0;
    if (!tag) return 0;
    const char *p = tag;
    while (*p && !isdigit((unsigned char)*p)) p++;
    int idx = 0;
    while (*p && idx < 4) {
        if (!isdigit((unsigned char)*p)) break;
        out[idx++] = (int)strtol(p, (char **)&p, 10);
        if (*p == '.') p++;
        else break;
    }
    return idx;
}

static int compare_semver(const char *remote_tag, const char *local_tag) {
    int a[4], b[4];
    parse_semver_tuple(remote_tag, a);
    parse_semver_tuple(local_tag, b);
    for (int i = 0; i < 4; ++i) {
        if (a[i] != b[i]) return (a[i] > b[i]) ? 1 : -1;
    }
    return 0;
}

static bool ends_with_ci(const char *s, const char *suffix) {
    if (!s || !suffix) return false;
    size_t sl = strlen(s), xl = strlen(suffix);
    if (sl < xl) return false;
    return strcasecmp(s + sl - xl, suffix) == 0;
}

static void strip_url_query(const char *url, char *out, size_t cap) {
    snprintf(out, cap, "%s", url ? url : "");
    char *q = strchr(out, '?');
    if (q) *q = '\0';
    char *h = strchr(out, '#');
    if (h) *h = '\0';
}

/* Object-depth-safe AppImage asset selector for GitHub (`assets[]`) and GitLab (`assets.links[]`).
   Strictly accepts .AppImage assets (never selecting .tar.gz / .zip / .exe that fail ELF64 check)
   and extracts GitHub API asset URL (`"url": ".../releases/assets/<id>"`) for private downloads. */
static void select_best_linux_asset(const char *json, int prov, bool is_lite,
                                    char *out_url, size_t url_cap,
                                    char *out_api_url, size_t api_cap,
                                    char *out_name, size_t name_cap) {
    if (out_url && url_cap > 0) out_url[0] = '\0';
    if (out_api_url && api_cap > 0) out_api_url[0] = '\0';
    if (out_name && name_cap > 0) out_name[0] = '\0';
    if (!json) return;

    const char *arr = json_find_obj_child(json, "assets");
    if (!arr) return;
    if (prov == 1 && *arr == '{') {
        arr = json_find_obj_child(arr, "links");
    }
    if (!arr || *arr != '[') return;

    const char *p = skip_jws(arr + 1);
    int best_score = -9999;

    while (*p && *p != ']') {
        if (*p != '{') {
            p = skip_jval(p);
            p = skip_jws(p);
            if (*p == ',') p = skip_jws(p + 1);
            continue;
        }
        const char *obj = p;
        const char *obj_end = skip_jval(obj);

        char name[256] = {0}, dl_url[512] = {0}, raw_url[512] = {0};
        json_get_obj_str(obj, "name", name, sizeof(name));
        json_get_obj_str(obj, "url", raw_url, sizeof(raw_url));
        if (prov == 1) {
            if (!json_get_obj_str(obj, "direct_asset_url", dl_url, sizeof(dl_url)) || !dl_url[0]) {
                snprintf(dl_url, sizeof(dl_url), "%s", raw_url);
            }
        } else {
            json_get_obj_str(obj, "browser_download_url", dl_url, sizeof(dl_url));
        }

        if (dl_url[0]) {
            char clean_url[512];
            strip_url_query(dl_url, clean_url, sizeof(clean_url));
            const char *slash = strrchr(clean_url, '/');
            const char *ubase = slash ? (slash + 1) : clean_url;
            const char *fname = (name[0] && (ends_with_ci(name, ".appimage") ||
                                            ends_with_ci(name, ".tar.gz") ||
                                            ends_with_ci(name, ".tgz"))) ? name : ubase;

            bool is_appimg = ends_with_ci(fname, ".appimage");
            bool is_targz  = (ends_with_ci(fname, ".tar.gz") || ends_with_ci(fname, ".tgz"));
            if (fname[0] && (is_appimg || (is_targz && strcasestr(fname, "linux") != NULL)) &&
                !strcasestr(fname, ".sha256") && !strcasestr(fname, ".sig") &&
                !strcasestr(fname, ".asc") && !strcasestr(fname, ".zsync") &&
                !strcasestr(fname, ".zip") && !strcasestr(fname, ".exe") &&
                !strcasestr(fname, ".apk") && !strcasestr(fname, ".dmg") &&
                !strcasestr(fname, ".msi") && !strcasestr(fname, "windows") &&
                !strcasestr(fname, "win32") && !strcasestr(fname, "win64") &&
                !strcasestr(fname, "macos") && !strcasestr(fname, "darwin") &&
                !strcasestr(fname, "android")) {
                int score = is_appimg ? 200 : 180;
                const char *canon = is_lite ? "ZuCompleluxe-lite.AppImage" : "ZuCompleluxe.AppImage";
                if (strcasecmp(fname, canon) == 0) score += 200;
                if (strcasestr(fname, "linux") != NULL) score += 80;
                if (strcasestr(fname, "x86_64") != NULL || strcasestr(fname, "amd64") != NULL) score += 60;
                bool has_lite = (strcasestr(fname, "lite") != NULL);
                score += (is_lite == has_lite) ? 50 : -200;

                if (score > best_score && score >= 180) {
                    best_score = score;
                    if (out_url && url_cap > 0) snprintf(out_url, url_cap, "%s", dl_url);
                    if (out_name && name_cap > 0) snprintf(out_name, name_cap, "%s", fname);
                    if (out_api_url && api_cap > 0) {
                        if (prov == 0 && strstr(raw_url, "/releases/assets/") != NULL) {
                            snprintf(out_api_url, api_cap, "%s", raw_url);
                        } else {
                            out_api_url[0] = '\0';
                        }
                    }
                }
            }
        }

        p = skip_jws(obj_end);
        if (*p == ',') p = skip_jws(p + 1);
    }
}

/* ---- GitLab OAuth Refresh & Provider Verification ---- */

static bool try_refresh_gitlab_session(const char *failed_tok, char *out_new_tok, size_t cap) {
    if (out_new_tok && cap > 0) out_new_tok[0] = '\0';
    pthread_mutex_lock(&s_gl_refresh_lock);

    bool ok_res = false;
    char user[64] = {0}, cur_tok[512] = {0}, rtok[512] = {0}, cid[128] = {0};
    pthread_mutex_lock(&s_up_lock);
    snprintf(user, sizeof(user), "%s", s_gl_user);
    snprintf(cur_tok, sizeof(cur_tok), "%s", s_gl_token);
    snprintf(rtok, sizeof(rtok), "%s", s_gl_refresh_token);
    pthread_mutex_unlock(&s_up_lock);

    if (failed_tok && failed_tok[0] && cur_tok[0] && strcmp(cur_tok, failed_tok) != 0) {
        if (out_new_tok && cap > 0) snprintf(out_new_tok, cap, "%s", cur_tok);
        ok_res = true;
    } else if (load_oauth_client_id(1, cid, sizeof(cid)) && cid[0] && rtok[0]) {
        char post_body[768];
        snprintf(post_body, sizeof(post_body),
                 "client_id=%s&grant_type=refresh_token&refresh_token=%s", cid, rtok);
        long code = 0;
        mem_buf_t resp = {0};
        if (http_exchange("POST", "https://gitlab.com/oauth/token", NULL,
                          "Accept: application/json",
                          "Content-Type: application/x-www-form-urlencoded",
                          post_body, true, &code, &resp, NULL, 0, NULL, 0) == 0 &&
            code == 200 && resp.buf) {
            char new_acc[512] = {0}, new_ref[512] = {0};
            if (json_get_obj_str(resp.buf, "access_token", new_acc, sizeof(new_acc)) && new_acc[0]) {
                json_get_obj_str(resp.buf, "refresh_token", new_ref, sizeof(new_ref));
                pthread_mutex_lock(&s_up_lock);
                snprintf(s_gl_token, sizeof(s_gl_token), "%s", new_acc);
                if (new_ref[0]) snprintf(s_gl_refresh_token, sizeof(s_gl_refresh_token), "%s", new_ref);
                save_tokens_locked();
                pthread_mutex_unlock(&s_up_lock);
                if (out_new_tok && cap > 0) snprintf(out_new_tok, cap, "%s", new_acc);
                ok_res = true;
            }
            zc_wipe_mem(new_acc, sizeof(new_acc));
            zc_wipe_mem(new_ref, sizeof(new_ref));
        }
        zc_wipe_mem(post_body, sizeof(post_body));
        if (resp.buf) {
            zc_wipe_mem(resp.buf, resp.len);
            free(resp.buf);
        }
    }

    zc_wipe_mem(cur_tok, sizeof(cur_tok));
    zc_wipe_mem(rtok, sizeof(rtok));
    zc_wipe_mem(cid, sizeof(cid));
    pthread_mutex_unlock(&s_gl_refresh_lock);
    return ok_res;
}

static bool verify_provider_token_and_repo(int prov, const char *tok,
                                           char *out_login, size_t login_cap,
                                           bool *out_repo_ok, long *out_repo_code,
                                           long *out_user_code,
                                           char *out_hdr_used, size_t hdr_cap,
                                           char *out_err, size_t err_cap) {
    if (out_login && login_cap > 0) out_login[0] = '\0';
    if (out_repo_ok) *out_repo_ok = false;
    if (out_repo_code) *out_repo_code = 0;
    if (out_user_code) *out_user_code = 0;
    if (out_hdr_used && hdr_cap > 0) out_hdr_used[0] = '\0';
    if (!tok || !tok[0]) return false;

    char hdr[600];
    snprintf(hdr, sizeof(hdr), "Authorization: Bearer %s", tok);
    const char *user_url = (prov == 1) ? "https://gitlab.com/api/v4/user" : "https://api.github.com/user";
    const char *accept = (prov == 1) ? "Accept: application/json" : "Accept: application/vnd.github+json";

    long ucode = 0;
    mem_buf_t ubody = {0};
    int rc = http_exchange("GET", user_url, hdr, accept, NULL, NULL, true,
                           &ucode, &ubody, NULL, 0, out_err, err_cap);
    if (prov == 1 && (rc == 0 && ucode == 401)) {
        if (ubody.buf) {
            zc_wipe_mem(ubody.buf, ubody.len);
            free(ubody.buf);
            ubody.buf = NULL;
            ubody.len = ubody.cap = 0;
        }
        snprintf(hdr, sizeof(hdr), "PRIVATE-TOKEN: %s", tok);
        rc = http_exchange("GET", user_url, hdr, accept, NULL, NULL, true,
                           &ucode, &ubody, NULL, 0, out_err, err_cap);
    }
    if (out_user_code) *out_user_code = ucode;

    bool user_ok = false;
    if (rc == 0 && ucode == 200 && ubody.buf) {
        user_ok = json_get_obj_str(ubody.buf, (prov == 1) ? "username" : "login", out_login, login_cap) &&
                  out_login[0] != '\0';
    }
    if (ubody.buf) {
        zc_wipe_mem(ubody.buf, ubody.len);
        free(ubody.buf);
    }

    if (user_ok) {
        if (out_hdr_used && hdr_cap > 0) snprintf(out_hdr_used, hdr_cap, "%s", hdr);
        const char *repo_url = (prov == 1)
            ? "https://gitlab.com/api/v4/projects/rizkybayuu%2FZuCompleluxe"
            : "https://api.github.com/repos/rizkybayuu/ZuCompleluxe";
        long rcode = 0;
        mem_buf_t rbody = {0};
        int rrc = http_exchange("GET", repo_url, hdr, accept, NULL, NULL, true,
                                &rcode, &rbody, NULL, 0, NULL, 0);
        if (rbody.buf) free(rbody.buf);
        if (out_repo_code) *out_repo_code = rcode;
        if (out_repo_ok) *out_repo_ok = (rrc == 0 && rcode == 200);
    }

    zc_wipe_mem(hdr, sizeof(hdr));
    return user_ok;
}

typedef struct {
    int provider;
    int kind; /* 0=verify_existing, 1=verify_manual, 2=browser_device_flow */
    uint64_t gen;
    char token[512];
} auth_task_t;

static bool worker_is_current(int prov, uint64_t gen) {
    pthread_mutex_lock(&s_up_lock);
    bool cur = (s_worker_gen[prov] == gen);
    pthread_mutex_unlock(&s_up_lock);
    return cur;
}

static void commit_verified_session(int prov, uint64_t gen,
                                    const char *login, const char *tok,
                                    const char *refresh_tok,
                                    bool repo_ok, long repo_code,
                                    const char *status_fmt) {
    if (!worker_is_current(prov, gen)) return;
    pthread_mutex_lock(&s_up_lock);
    if (prov == 1) {
        snprintf(s_gl_user, sizeof(s_gl_user), "%s", login);
        snprintf(s_gl_token, sizeof(s_gl_token), "%s", tok);
        if (refresh_tok) snprintf(s_gl_refresh_token, sizeof(s_gl_refresh_token), "%s", refresh_tok);
    } else {
        snprintf(s_gh_user, sizeof(s_gh_user), "%s", login);
        snprintf(s_gh_token, sizeof(s_gh_token), "%s", tok);
    }
    save_tokens_locked();
    pthread_mutex_unlock(&s_up_lock);

    char sline[128], dline[512];
    snprintf(sline, sizeof(sline), status_fmt, login);
    if (repo_ok) {
        snprintf(dline, sizeof(dline),
                 "Beta-tester private repository access verified. Auto-update is now enabled.");
    } else {
        snprintf(dline, sizeof(dline),
                 "Signed in as @%s, but this account does not have beta-tester access to the private ZuCompleluxe repository (HTTP %ld). Non-beta-testers should use ZuCompleluxe Lite.",
                 login, repo_code);
    }
    zc_patcher_app_set_repo_session(prov, true, false, true, repo_ok, login, sline, dline);
    zc_patcher_app_set_repo_flow_state(prov, ZC_REPO_UI_CONNECTED, "", "");
}

static void *auth_worker_thread(void *arg) {
    auth_task_t *task = (auth_task_t *)arg;
    int prov = task->provider;
    int kind = task->kind;
    uint64_t gen = task->gen;
    char tok[512] = {0};
    snprintf(tok, sizeof(tok), "%s", task->token);
    zc_wipe_mem(task->token, sizeof(task->token));
    free(task);

    const char *pname = provider_name(prov);
    const char *pscope = provider_scope(prov);

    if (kind == 0) {
        /* Verify saved session on startup or Verify Access button */
        char user[64] = {0};
        pthread_mutex_lock(&s_up_lock);
        snprintf(tok, sizeof(tok), "%s", (prov == 1) ? s_gl_token : s_gh_token);
        snprintf(user, sizeof(user), "%s", (prov == 1) ? s_gl_user : s_gh_user);
        pthread_mutex_unlock(&s_up_lock);

        if (!worker_is_current(prov, gen)) goto out;

        if (!tok[0]) {
            char sline[128], dline[512];
            snprintf(sline, sizeof(sline), "Enter %s Personal Access Token", pname);
            snprintf(dline, sizeof(dline),
                     "Click 'Open Token Page' to generate a token with %s access, paste it below, and click 'Verify & Connect'.",
                     pscope);
            zc_patcher_app_set_repo_session(prov, false, false, false, false, "", sline, dline);
            zc_patcher_app_set_repo_flow_state(prov, ZC_REPO_UI_TOKEN_INPUT, "", "");
            goto out;
        }

        char login[64] = {0}, err[256] = {0};
        bool repo_ok = false;
        long rcode = 0, ucode = 0;
        bool user_ok = verify_provider_token_and_repo(prov, tok, login, sizeof(login),
                                                      &repo_ok, &rcode, &ucode, NULL, 0, err, sizeof(err));
        if (!user_ok && prov == 1 && ucode == 401) {
            char refreshed[512] = {0};
            if (try_refresh_gitlab_session(tok, refreshed, sizeof(refreshed)) && refreshed[0]) {
                snprintf(tok, sizeof(tok), "%s", refreshed);
                user_ok = verify_provider_token_and_repo(prov, tok, login, sizeof(login),
                                                         &repo_ok, &rcode, &ucode, NULL, 0, err, sizeof(err));
            }
            zc_wipe_mem(refreshed, sizeof(refreshed));
        }

        if (!worker_is_current(prov, gen)) goto out;

        if (user_ok && login[0]) {
            pthread_mutex_lock(&s_up_lock);
            if (strcmp(login, user) != 0) {
                if (prov == 1) snprintf(s_gl_user, sizeof(s_gl_user), "%s", login);
                else           snprintf(s_gh_user, sizeof(s_gh_user), "%s", login);
                save_tokens_locked();
            }
            pthread_mutex_unlock(&s_up_lock);

            char sline[128], dline[512];
            snprintf(sline, sizeof(sline), "Connected as @%s", login);
            if (repo_ok) {
                snprintf(dline, sizeof(dline),
                         "Beta-tester private repository access verified (HTTP 200).");
            } else {
                snprintf(dline, sizeof(dline),
                         "Signed in as @%s, but private repository access returned HTTP %ld. Full Edition requires beta-tester access; non-beta-testers should use ZuCompleluxe Lite.",
                         login, rcode);
            }
            zc_patcher_app_set_repo_session(prov, true, false, true, repo_ok, login, sline, dline);
            zc_patcher_app_set_repo_flow_state(prov, ZC_REPO_UI_CONNECTED, "", "");
        } else if (ucode == 401 || ucode == 403) {
            pthread_mutex_lock(&s_up_lock);
            if (prov == 1) {
                s_gl_user[0] = '\0';
                zc_wipe_mem(s_gl_token, sizeof(s_gl_token));
                zc_wipe_mem(s_gl_refresh_token, sizeof(s_gl_refresh_token));
            } else {
                s_gh_user[0] = '\0';
                zc_wipe_mem(s_gh_token, sizeof(s_gh_token));
            }
            save_tokens_locked();
            pthread_mutex_unlock(&s_up_lock);

            char sline[128], dline[512];
            snprintf(sline, sizeof(sline), "Session Expired (HTTP %ld)", ucode);
            snprintf(dline, sizeof(dline),
                     "Your cached %s session expired. Click 'Open Token Page' to generate a token with %s access, paste it below, and click 'Verify & Connect'.",
                     pname, pscope);
            zc_patcher_app_set_repo_session(prov, false, false, false, false, "", sline, dline);
            zc_patcher_app_set_repo_flow_state(prov, ZC_REPO_UI_TOKEN_INPUT, "", "");
        } else {
            /* Network error during background verify: keep saved session and report softly */
            char sline[128], dline[512];
            snprintf(sline, sizeof(sline), "Connected as @%s", user[0] ? user : "saved-user");
            snprintf(dline, sizeof(dline),
                     "Session saved locally (%s). Click 'Verify Access' to confirm private repository permissions.",
                     err[0] ? err : "offline");
            zc_patcher_app_set_repo_session(prov, true, false, false, false, user, sline, dline);
            zc_patcher_app_set_repo_flow_state(prov, ZC_REPO_UI_CONNECTED, "", "");
        }
    } else if (kind == 1) {
        /* Manual PAT Verification -> Keep inline TOKEN_INPUT mode if rejected */
        char login[64] = {0}, err[256] = {0};
        bool repo_ok = false;
        long rcode = 0, ucode = 0;
        bool user_ok = verify_provider_token_and_repo(prov, tok, login, sizeof(login),
                                                      &repo_ok, &rcode, &ucode, NULL, 0, err, sizeof(err));
        if (!worker_is_current(prov, gen)) goto out;

        if (user_ok && login[0]) {
            commit_verified_session(prov, gen, login, tok, NULL, repo_ok, rcode,
                                    "Connected as @%s (Session Saved)");
        } else {
            char sline[128], dline[512];
            snprintf(sline, sizeof(sline), "Token Rejected (HTTP %ld)", ucode);
            if (err[0]) {
                snprintf(dline, sizeof(dline),
                         "%s API did not accept that token (%s). Ensure '%s' scope is checked, paste again, and click Verify & Connect.",
                         pname, err, pscope);
            } else {
                snprintf(dline, sizeof(dline),
                         "%s API did not accept that token. Ensure '%s' scope is checked, paste again, and click Verify & Connect.",
                         pname, pscope);
            }
            zc_patcher_app_set_repo_session(prov, false, false, true, false, "", sline, dline);
            zc_patcher_app_set_repo_flow_state(prov, ZC_REPO_UI_TOKEN_INPUT, "", "");
        }
    } else if (kind == 2) {
        char sline[128], dline[512];
        snprintf(sline, sizeof(sline), "Enter %s Personal Access Token", pname);
        snprintf(dline, sizeof(dline),
                 "Click 'Open Token Page' to generate a token with %s access, paste it below, and click 'Verify & Connect'.",
                 pscope);
        zc_patcher_app_set_repo_session(prov, false, false, false, false, "", sline, dline);
        zc_patcher_app_set_repo_flow_state(prov, ZC_REPO_UI_TOKEN_INPUT, "", "");
    }

out:
    zc_wipe_mem(tok, sizeof(tok));
    return NULL;
}

static void launch_auth_worker(int prov, int kind, const char *tok) {
    auth_task_t *t = (auth_task_t *)calloc(1, sizeof(auth_task_t));
    if (!t) return;
    pthread_mutex_lock(&s_up_lock);
    s_worker_gen[prov]++;
    t->gen = s_worker_gen[prov];
    pthread_mutex_unlock(&s_up_lock);
    t->provider = prov;
    t->kind = kind;
    if (tok) snprintf(t->token, sizeof(t->token), "%s", tok);
    pthread_t th;
    if (pthread_create(&th, NULL, auth_worker_thread, t) == 0) {
        pthread_detach(th);
    } else {
        zc_wipe_mem(t->token, sizeof(t->token));
        free(t);
    }
}

/* ---- Async Release Check Thread ---- */

typedef struct {
    int  provider;
    bool network_ok;
    bool has_release;
    bool update_available;
    long http_code;
    char tag[64];
    char title[256];
    char notes[2048];
    char html_url[512];
    char dl_url[512];
    char api_asset_url[512];
    char dl_name[256];
    char err[256];
} release_res_t;

typedef struct {
    bool is_manual;
} check_task_t;

static bool try_check_provider(int prov, const char *tok, const char *cur_ver, release_res_t *out) {
    memset(out, 0, sizeof(*out));
    out->provider = prov;

    char api_url[512];
    if (prov == 1) {
        snprintf(api_url, sizeof(api_url),
                 "https://gitlab.com/api/v4/projects/rizkybayuu%%2F%s/releases?per_page=1",
                 repo_slug());
    } else {
        snprintf(api_url, sizeof(api_url),
                 "https://api.github.com/repos/rizkybayuu/%s/releases/latest",
                 repo_slug());
    }

    char hdr[600] = {0};
    if (tok && tok[0]) snprintf(hdr, sizeof(hdr), "Authorization: Bearer %s", tok);
    const char *accept = (prov == 1) ? "Accept: application/json" : "Accept: application/vnd.github+json";

    mem_buf_t body = {0};
    int rc = http_exchange("GET", api_url, hdr[0] ? hdr : NULL, accept, NULL, NULL, true,
                           &out->http_code, &body, NULL, 0, out->err, sizeof(out->err));
    if (rc == 0 && prov == 1 && out->http_code == 401 && tok && tok[0]) {
        char refreshed[512] = {0};
        if (try_refresh_gitlab_session(tok, refreshed, sizeof(refreshed)) && refreshed[0]) {
            snprintf(hdr, sizeof(hdr), "Authorization: Bearer %s", refreshed);
            free(body.buf); body.buf = NULL; body.len = body.cap = 0;
            rc = http_exchange("GET", api_url, hdr, accept, NULL, NULL, true,
                               &out->http_code, &body, NULL, 0, out->err, sizeof(out->err));
        }
        zc_wipe_mem(refreshed, sizeof(refreshed));
        if (rc == 0 && out->http_code == 401) {
            snprintf(hdr, sizeof(hdr), "PRIVATE-TOKEN: %s", tok);
            free(body.buf); body.buf = NULL; body.len = body.cap = 0;
            rc = http_exchange("GET", api_url, hdr, accept, NULL, NULL, true,
                               &out->http_code, &body, NULL, 0, out->err, sizeof(out->err));
        }
    }
    if (rc == 0 && prov == 0 && out->http_code == 404) {
        free(body.buf);
        body.buf = NULL;
        body.len = body.cap = 0;
        snprintf(api_url, sizeof(api_url),
                 "https://api.github.com/repos/rizkybayuu/%s/releases?per_page=1",
                 repo_slug());
        rc = http_exchange("GET", api_url, hdr[0] ? hdr : NULL, accept, NULL, NULL, true,
                           &out->http_code, &body, NULL, 0, out->err, sizeof(out->err));
    }
    zc_wipe_mem(hdr, sizeof(hdr));

    if (rc != 0) {
        free(body.buf);
        out->network_ok = false;
        return false;
    }
    out->network_ok = true;
    if (out->http_code != 200 || !body.buf || !body.buf[0]) {
        free(body.buf);
        return false;
    }

    const char *rel_obj = find_first_json_object(body.buf);
    if (!rel_obj || !json_get_obj_str(rel_obj, "tag_name", out->tag, sizeof(out->tag)) || !out->tag[0]) {
        free(body.buf);
        snprintf(out->err, sizeof(out->err), "Release JSON did not contain tag_name.");
        return false;
    }
    out->has_release = true;
    if (!json_get_obj_str(rel_obj, "name", out->title, sizeof(out->title)) || !out->title[0]) {
        snprintf(out->title, sizeof(out->title), "%s %s", repo_slug(), out->tag);
    }
    if (!json_get_obj_str(rel_obj, (prov == 1) ? "description" : "body", out->notes, sizeof(out->notes)) || !out->notes[0]) {
        snprintf(out->notes, sizeof(out->notes), "Release %s on %s.", out->tag, provider_name(prov));
    }
    if (prov == 1) {
        const char *links = json_find_obj_child(rel_obj, "_links");
        if (!links || !json_get_obj_str(links, "self", out->html_url, sizeof(out->html_url)) || !out->html_url[0]) {
            snprintf(out->html_url, sizeof(out->html_url), "https://gitlab.com/rizkybayuu/%s/-/releases/%s",
                     repo_slug(), out->tag);
        }
    } else if (!json_get_obj_str(rel_obj, "html_url", out->html_url, sizeof(out->html_url)) || !out->html_url[0]) {
        snprintf(out->html_url, sizeof(out->html_url), "https://github.com/rizkybayuu/%s/releases/tag/%s",
                 repo_slug(), out->tag);
    }
    select_best_linux_asset(rel_obj, prov, s_is_lite,
                            out->dl_url, sizeof(out->dl_url),
                            out->api_asset_url, sizeof(out->api_asset_url),
                            out->dl_name, sizeof(out->dl_name));
    out->update_available = (compare_semver(out->tag, cur_ver) > 0);
    free(body.buf);
    return true;
}

static void pick_better_release(const release_res_t *primary, const release_res_t *backup, release_res_t *dst) {
    if (primary->has_release && backup->has_release) {
        int cmp = compare_semver(backup->tag, primary->tag);
        if (cmp > 0 || (backup->update_available && !primary->update_available)) {
            *dst = *backup;
            return;
        }
        *dst = *primary;
        return;
    }
    if (backup->has_release) { *dst = *backup; return; }
    if (primary->has_release) { *dst = *primary; return; }
    if (backup->network_ok && !primary->network_ok) { *dst = *backup; return; }
    *dst = *primary;
}

static void *check_updates_thread(void *arg) {
    check_task_t *task = (check_task_t *)arg;
    bool is_manual = task->is_manual;
    free(task);

    if (!is_manual) {
        usleep(1200000);
    }

    char gh_tok[512] = {0}, gl_tok[512] = {0}, cur_ver[64] = {0};
    pthread_mutex_lock(&s_up_lock);
    snprintf(gh_tok, sizeof(gh_tok), "%s", s_gh_token);
    snprintf(gl_tok, sizeof(gl_tok), "%s", s_gl_token);
    snprintf(cur_ver, sizeof(cur_ver), "%s", s_cur_ver);
    pthread_mutex_unlock(&s_up_lock);

    if (is_manual) {
        zc_patcher_app_set_update_state(
            1, 0, false, "", "", "", default_releases_html(0), "", "",
            "Connecting to GitHub & GitLab Releases...", 0, true);
    }

    release_res_t chosen;
    memset(&chosen, 0, sizeof(chosen));

    if (s_is_lite) {
        release_res_t gh_res, gl_res;
        try_check_provider(0, gh_tok, cur_ver, &gh_res);
        if (!gh_res.network_ok || !gh_res.has_release || !gh_res.update_available) {
            try_check_provider(1, gl_tok, cur_ver, &gl_res);
            pick_better_release(&gh_res, &gl_res, &chosen);
        } else {
            chosen = gh_res;
        }
    } else {
        bool has_gh = (gh_tok[0] != '\0');
        bool has_gl = (gl_tok[0] != '\0');
        if (!has_gh && !has_gl) {
            release_res_t gl_res, gh_res;
            try_check_provider(1, gl_tok, cur_ver, &gl_res);
            if (!gl_res.has_release) {
                try_check_provider(0, gh_tok, cur_ver, &gh_res);
                pick_better_release(&gl_res, &gh_res, &chosen);
            } else {
                chosen = gl_res;
            }
        } else if (has_gl && !has_gh) {
            release_res_t gl_res, gh_res;
            try_check_provider(1, gl_tok, cur_ver, &gl_res);
            if (!gl_res.has_release) {
                try_check_provider(0, gh_tok, cur_ver, &gh_res);
                chosen = gh_res.has_release ? gh_res : gl_res;
            } else {
                chosen = gl_res;
            }
        } else {
            release_res_t gh_res, gl_res;
            try_check_provider(0, gh_tok, cur_ver, &gh_res);
            if (!gh_res.network_ok || !gh_res.has_release || !gh_res.update_available) {
                try_check_provider(1, gl_tok, cur_ver, &gl_res);
                pick_better_release(&gh_res, &gl_res, &chosen);
            } else {
                chosen = gh_res;
            }
        }
    }
    zc_wipe_mem(gh_tok, sizeof(gh_tok));
    zc_wipe_mem(gl_tok, sizeof(gl_tok));

    if (!chosen.network_ok && !chosen.has_release) {
        char msg[320];
        snprintf(msg, sizeof(msg),
                 chosen.err[0] ? "Could not connect to release servers: %s"
                               : "Could not connect to GitHub or GitLab Releases. Please check your internet connection.",
                 chosen.err);
        zc_patcher_app_set_update_state(
            6, chosen.provider, false, "", "Connection Error", msg,
            default_releases_html(chosen.provider), "", "", msg, 0, is_manual);
        pthread_mutex_lock(&s_up_lock);
        s_check_busy = false;
        pthread_mutex_unlock(&s_up_lock);
        return NULL;
    }

    if (!chosen.has_release) {
        if (s_is_lite && (chosen.http_code == 404 || chosen.http_code == 200)) {
            char msg[320];
            snprintf(msg, sizeof(msg),
                     "You are running the latest version (%s). No newer public release published online yet.",
                     cur_ver);
            zc_patcher_app_set_update_state(
                2, 0, false, cur_ver, "ZuCompleluxe Lite Up to Date", msg,
                default_releases_html(0), "", "", msg, 100, is_manual);
            pthread_mutex_lock(&s_up_lock);
            s_check_busy = false;
            pthread_mutex_unlock(&s_up_lock);
            return NULL;
        }
        bool auth_req = (chosen.http_code == 401 || chosen.http_code == 403 || chosen.http_code == 429) ||
                        (!s_is_lite && chosen.http_code == 404);
        char msg[400];
        if (!s_is_lite && auth_req) {
            snprintf(msg, sizeof(msg),
                     "ZuCompleluxe Full Edition requires an authorized beta-tester GitLab or GitHub session (HTTP %ld). Connect below, or use ZuCompleluxe Lite.",
                     chosen.http_code);
        } else if (auth_req) {
            snprintf(msg, sizeof(msg),
                     "API rate limit/auth required (HTTP %ld). Connect a read-only token via Help -> Connect.",
                     chosen.http_code);
        } else {
            snprintf(msg, sizeof(msg), "No published releases found (HTTP %ld).", chosen.http_code);
        }
        zc_patcher_app_set_update_state(
            auth_req ? 4 : 6, chosen.provider, auth_req, "",
            auth_req ? "Private Repository Access Required" : "Update Check Failed",
            msg, default_releases_html(chosen.provider), "", "", msg, 0, is_manual);
        pthread_mutex_lock(&s_up_lock);
        s_check_busy = false;
        pthread_mutex_unlock(&s_up_lock);
        return NULL;
    }

    pthread_mutex_lock(&s_up_lock);
    s_last_check_prov = chosen.provider;
    snprintf(s_last_check_tag, sizeof(s_last_check_tag), "%s", chosen.tag);
    snprintf(s_last_check_dl_url, sizeof(s_last_check_dl_url), "%s", chosen.dl_url);
    snprintf(s_last_check_api_asset_url, sizeof(s_last_check_api_asset_url), "%s", chosen.api_asset_url);
    pthread_mutex_unlock(&s_up_lock);

    int st = chosen.update_available ? 3 : 2;
    char status_msg[320];
    if (chosen.update_available) {
        if (chosen.dl_url[0]) {
            snprintf(status_msg, sizeof(status_msg),
                     "New version %s is available on %s (asset: %s).",
                     chosen.tag, provider_name(chosen.provider), chosen.dl_name);
        } else {
            snprintf(status_msg, sizeof(status_msg),
                     "New version %s is available on %s — click \"Open Releases\" to download.",
                     chosen.tag, provider_name(chosen.provider));
        }
    } else {
        snprintf(status_msg, sizeof(status_msg),
                 "You are running the latest version (%s). Remote tag on %s: %s.",
                 cur_ver, provider_name(chosen.provider), chosen.tag);
    }

    bool show_modal = is_manual || chosen.update_available;
    zc_patcher_app_set_update_state(
        st, chosen.provider, false, chosen.tag, chosen.title, chosen.notes,
        chosen.html_url, chosen.dl_url, chosen.dl_name,
        status_msg, chosen.update_available ? 0 : 100, show_modal);

    if (chosen.update_available) {
        char logline[320];
        snprintf(logline, sizeof(logline), "[UPDATE] %s", status_msg);
        zc_patcher_app_log(logline);
    }

    pthread_mutex_lock(&s_up_lock);
    s_check_busy = false;
    void (*qcb)(void) = s_quit_cb;
    pthread_mutex_unlock(&s_up_lock);

    if (!is_manual && chosen.update_available && chosen.dl_url[0] &&
        zc_patcher_app_get_auto_update_mode() == 2) {
        zc_patcher_app_log("[UPDATE] Auto-Update set to Update Automatically -> starting download...");
        zc_linux_updater_download_async(chosen.provider, chosen.dl_url, chosen.dl_name, qcb);
    }
    return NULL;
}

/* ---- Async Download + ELF64 Verify + Atomic Swap + Relaunch ---- */

typedef struct {
    int provider;
    char tag[64];
    char url[512];
    char api_asset_url[512];
    char asset_name[256];
    void (*request_quit_cb)(void);
} dl_task_t;

static int xfer_progress_cb(void *clientp, int64_t dltotal, int64_t dlnow,
                            int64_t ultotal, int64_t ulnow) {
    (void)clientp;
    (void)ultotal;
    (void)ulnow;
    int pct = 0;
    if (dltotal > 0) {
        pct = (int)((dlnow * 100) / dltotal);
        if (pct < 0) pct = 0;
        if (pct > 99) pct = 99;
    }
    if (pct != s_last_pct && (pct == 0 || pct == 99 || pct - s_last_pct >= 2)) {
        s_last_pct = pct;
        char msg[256];
        if (dltotal > 0) {
            snprintf(msg, sizeof(msg), "Downloading %s (%d%% — %.1f / %.1f MiB)...",
                     s_active_dl_asset[0] ? s_active_dl_asset : "update",
                     pct, (double)dlnow / (1024.0 * 1024.0),
                     (double)dltotal / (1024.0 * 1024.0));
        } else {
            snprintf(msg, sizeof(msg), "Downloading %s (%.1f MiB)...",
                     s_active_dl_asset[0] ? s_active_dl_asset : "update",
                     (double)dlnow / (1024.0 * 1024.0));
        }
        zc_patcher_app_set_update_state(
            5, s_active_dl_prov, false, s_active_dl_tag,
            "Downloading Update", msg, default_releases_html(s_active_dl_prov),
            s_active_dl_url, s_active_dl_asset, msg, pct, true);
    }
    return 0;
}

static size_t file_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    FILE *fp = (FILE *)userdata;
    return fwrite(ptr, size, nmemb, fp);
}

static int curl_stream_hop(const char *url, const char *auth_hdr, const char *accept_hdr,
                           bool follow_redirs, FILE *fp, long *out_code,
                           char *out_loc, size_t loc_cap) {
    if (out_code) *out_code = 0;
    if (out_loc && loc_cap > 0) out_loc[0] = '\0';

    ZC_CURL *curl = s_curl.easy_init();
    if (!curl) return -2;

    struct zc_curl_slist *hdrs = NULL;
    if (accept_hdr && accept_hdr[0]) {
        hdrs = s_curl.slist_append(hdrs, accept_hdr);
    }
    if (auth_hdr && auth_hdr[0]) {
        hdrs = s_curl.slist_append(hdrs, auth_hdr);
    }
    hdr_capture_t hcap = { out_loc, loc_cap };

    char ua[64];
    snprintf(ua, sizeof(ua), "ZuCompleluxe-Updater/%s",
             (s_cur_ver[0] == 'v' || s_cur_ver[0] == 'V') ? (s_cur_ver + 1) : s_cur_ver);

    s_curl.easy_setopt(curl, ZC_CURLOPT_URL, url);
    s_curl.easy_setopt(curl, ZC_CURLOPT_USERAGENT, ua);
    if (hdrs) s_curl.easy_setopt(curl, ZC_CURLOPT_HTTPHEADER, hdrs);
    s_curl.easy_setopt(curl, ZC_CURLOPT_WRITEFUNCTION, (zc_curl_write_cb)file_write_cb);
    s_curl.easy_setopt(curl, ZC_CURLOPT_WRITEDATA, fp);
    if (out_loc && loc_cap > 0) {
        s_curl.easy_setopt(curl, ZC_CURLOPT_HEADERFUNCTION, (zc_curl_write_cb)header_loc_cb);
        s_curl.easy_setopt(curl, ZC_CURLOPT_HEADERDATA, &hcap);
    }
    s_curl.easy_setopt(curl, ZC_CURLOPT_FOLLOWLOCATION, follow_redirs ? 1L : 0L);
    s_curl.easy_setopt(curl, ZC_CURLOPT_MAXREDIRS, follow_redirs ? 10L : 0L);
    s_curl.easy_setopt(curl, ZC_CURLOPT_CONNECTTIMEOUT, 15L);
    s_curl.easy_setopt(curl, ZC_CURLOPT_TIMEOUT, 300L);
    s_curl.easy_setopt(curl, ZC_CURLOPT_NOPROGRESS, 0L);
    s_curl.easy_setopt(curl, ZC_CURLOPT_XFERINFOFUNCTION, (zc_curl_xfer_cb)xfer_progress_cb);
    s_curl.easy_setopt(curl, ZC_CURLOPT_XFERINFODATA, NULL);

    int rc = s_curl.easy_perform(curl);
    long code = 0;
    s_curl.easy_getinfo(curl, ZC_CURLINFO_RESPONSE_CODE, &code);
    if (out_code) *out_code = code;

    if (hdrs) s_curl.slist_free_all(hdrs);
    s_curl.easy_cleanup(curl);
    return rc;
}

static bool extract_url_origin(const char *url, char *out_origin, size_t cap) {
    out_origin[0] = '\0';
    if (!url) return false;
    const char *sep = strstr(url, "://");
    if (!sep) return false;
    const char *host_start = sep + 3;
    const char *slash = strchr(host_start, '/');
    size_t len = slash ? (size_t)(slash - url) : strlen(url);
    if (len >= cap) return false;
    memcpy(out_origin, url, len);
    out_origin[len] = '\0';
    return true;
}

static bool is_https_url(const char *url) {
    if (!url) return false;
    if (strncasecmp(url, "https://", 8) != 0) return false;
    const char *host = url + 8;
    return (*host != '\0' && *host != '/' && *host != ':');
}

static bool ends_with_ci(const char *s, const char *suf);

static bool is_trusted_release_host(const char *url) {
    if (!is_https_url(url)) return false;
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
        ends_with_ci(host, ".githubusercontent.com") ||
        strcmp(host, "gitlab.com") == 0 ||
        strcmp(host, "cdn.gitlab-static.net") == 0 ||
        ends_with_ci(host, ".gitlab.com") ||
        ends_with_ci(host, ".gitlab.io")) {
        return true;
    }
    return false;
}

static bool resolve_self_target(char *out_exe, size_t cap) {
    out_exe[0] = '\0';
    const char *appimage = getenv("APPIMAGE");
    if (appimage && appimage[0]) {
        char *realp = realpath(appimage, NULL);
        if (realp != NULL) {
            snprintf(out_exe, cap, "%s", realp);
            free(realp);
            return true;
        }
        snprintf(out_exe, cap, "%s", appimage);
        return true;
    }
    ssize_t n = readlink("/proc/self/exe", out_exe, cap - 1);
    if (n > 0) {
        out_exe[n] = '\0';
        return true;
    }
    return false;
}

typedef void *(*fn_gzopen_t)(const char *path, const char *mode);
typedef int (*fn_gzread_t)(void *file, void *buf, unsigned len);
typedef int (*fn_gzclose_t)(void *file);
typedef int (*fn_gzeof_t)(void *file);
typedef const char *(*fn_gzerror_t)(void *file, int *errnum);

static uint64_t parse_tar_octal(const uint8_t *p, size_t n) {
    uint64_t v = 0;
    size_t i = 0;
    while (i < n && (p[i] == ' ' || p[i] == '\0')) ++i;
    while (i < n && p[i] >= '0' && p[i] <= '7') {
        v = (v << 3) | (uint64_t)(p[i] - '0');
        ++i;
    }
    return v;
}

static bool verify_tar_header_checksum(const uint8_t hdr[512]) {
    bool has_digit = false;
    for (size_t i = 148; i < 156; ++i) {
        if (hdr[i] >= '0' && hdr[i] <= '7') {
            has_digit = true;
            break;
        }
    }
    if (!has_digit) return false;
    uint64_t expected = parse_tar_octal(hdr + 148, 8);
    uint64_t u_sum = 0;
    int64_t s_sum = 0;
    for (size_t i = 0; i < 512; ++i) {
        uint8_t ub = (i >= 148 && i < 156) ? (uint8_t)' ' : hdr[i];
        int8_t  sb = (i >= 148 && i < 156) ? (int8_t)' '  : (int8_t)hdr[i];
        u_sum += (uint64_t)ub;
        s_sum += (int64_t)sb;
    }
    return (u_sum == expected) || (s_sum >= 0 && (uint64_t)s_sum == expected);
}

static int gz_read_exact(fn_gzread_t p_gzread, void *gz, uint8_t *dst, size_t n) {
    size_t got = 0;
    while (got < n) {
        int r = p_gzread(gz, dst + got, (unsigned)(n - got));
        if (r <= 0) return (got == 0) ? 0 : -1;
        got += (size_t)r;
    }
    return 1;
}

static bool extract_appimage_from_targz(const char *tgz_path, const char *out_path,
                                        char *out_err, size_t err_cap) {
    if (out_err && err_cap > 0) out_err[0] = '\0';
    void *zlib_h = dlopen("libz.so.1", RTLD_LAZY);
    if (!zlib_h) zlib_h = dlopen("libz.so", RTLD_LAZY);
    if (!zlib_h) {
        snprintf(out_err, err_cap, "libz.so.1 not found to extract .tar.gz update.");
        return false;
    }

    fn_gzopen_t  p_gzopen  = (fn_gzopen_t)dlsym(zlib_h, "gzopen");
    fn_gzread_t  p_gzread  = (fn_gzread_t)dlsym(zlib_h, "gzread");
    fn_gzclose_t p_gzclose = (fn_gzclose_t)dlsym(zlib_h, "gzclose");
    fn_gzeof_t   p_gzeof   = (fn_gzeof_t)dlsym(zlib_h, "gzeof");
    fn_gzerror_t p_gzerror = (fn_gzerror_t)dlsym(zlib_h, "gzerror");
    if (!p_gzopen || !p_gzread || !p_gzclose || !p_gzeof || !p_gzerror) {
        dlclose(zlib_h);
        snprintf(out_err, err_cap, "Required zlib symbols (gzopen/gzread/gzclose/gzeof/gzerror) missing.");
        return false;
    }

    void *gz = p_gzopen(tgz_path, "rb");
    if (!gz) {
        dlclose(zlib_h);
        snprintf(out_err, err_cap, "Failed to open downloaded .tar.gz archive.");
        return false;
    }

    uint8_t hdr[512];
    uint8_t buf[32768];
    char long_name[2048] = {0};
    bool extracted = false;
    bool io_err = false;

    for (;;) {
        int hr = gz_read_exact(p_gzread, gz, hdr, sizeof(hdr));
        if (hr <= 0) { if (hr < 0) io_err = true; break; }

        bool all_zero = true;
        for (size_t i = 0; i < sizeof(hdr); ++i) {
            if (hdr[i] != 0) { all_zero = false; break; }
        }
        if (all_zero) break;

        if (!verify_tar_header_checksum(hdr)) {
            snprintf(out_err, err_cap, "TAR header checksum verification failed.");
            io_err = true;
            break;
        }

        uint64_t fsz = parse_tar_octal(hdr + 124, 12);
        uint8_t tflag = hdr[156];
        if (fsz > (512ULL * 1024ULL * 1024ULL)) {
            snprintf(out_err, err_cap, "Archive entry exceeds 512 MB safety limit.");
            io_err = true;
            break;
        }

        char name[2048] = {0};
        if (long_name[0]) {
            snprintf(name, sizeof(name), "%s", long_name);
            long_name[0] = '\0';
        } else {
            char n_part[101] = {0}, p_part[156] = {0};
            memcpy(n_part, hdr, 100);
            memcpy(p_part, hdr + 345, 155);
            if (p_part[0]) snprintf(name, sizeof(name), "%s/%s", p_part, n_part);
            else snprintf(name, sizeof(name), "%s", n_part);
        }
        if (strstr(name, "..") != NULL) {
            snprintf(out_err, err_cap, "Refused unsafe path traversal entry in archive.");
            io_err = true;
            break;
        }

        if (tflag == 'L' && fsz > 0 && fsz < sizeof(long_name)) {
            if (gz_read_exact(p_gzread, gz, (uint8_t *)long_name, (size_t)fsz) != 1) {
                io_err = true; break;
            }
            long_name[fsz] = '\0';
            size_t pad = (512u - (size_t)(fsz % 512u)) % 512u;
            if (pad && gz_read_exact(p_gzread, gz, hdr, pad) != 1) { io_err = true; break; }
            continue;
        }

        bool is_reg = (tflag == '0' || tflag == '\0');
        if (is_reg && fsz >= 512u * 1024u && ends_with_ci(name, ".AppImage")) {
            unlink(out_path);
            int fd = open(out_path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0755);
            FILE *out = (fd >= 0) ? fdopen(fd, "wb") : NULL;
            if (!out) {
                if (fd >= 0) close(fd);
                snprintf(out_err, err_cap, "Failed to safely create extracted AppImage file.");
                io_err = true;
                break;
            }
            uint64_t rem = fsz;
            while (rem > 0) {
                size_t chunk = rem > sizeof(buf) ? sizeof(buf) : (size_t)rem;
                if (gz_read_exact(p_gzread, gz, buf, chunk) != 1 ||
                    fwrite(buf, 1, chunk, out) != chunk) {
                    io_err = true;
                    break;
                }
                rem -= chunk;
            }
            fclose(out);
            if (!io_err) extracted = true;
            break;
        }

        uint64_t skip = ((fsz + 511u) / 512u) * 512u;
        while (skip > 0) {
            size_t chunk = skip > sizeof(buf) ? sizeof(buf) : (size_t)skip;
            if (gz_read_exact(p_gzread, gz, buf, chunk) != 1) { io_err = true; break; }
            skip -= chunk;
        }
        if (io_err) break;
    }

    /* Drain remaining gzip stream to EOF so zlib validates the trailing CRC-32 + ISIZE */
    int gz_errnum = 0;
    if (extracted && !io_err) {
        int r;
        while ((r = p_gzread(gz, buf, sizeof(buf))) > 0) {}
        if (r < 0) io_err = true;
        (void)p_gzerror(gz, &gz_errnum);
        if (gz_errnum != 0 || p_gzeof(gz) != 1) {
            io_err = true;
            if (!out_err[0]) {
                snprintf(out_err, err_cap, "Gzip CRC-32 / stream trailer verification failed.");
            }
        }
    }

    int close_rc = p_gzclose(gz);
    if (close_rc != 0) io_err = true;
    dlclose(zlib_h);

    if (!extracted || io_err) {
        unlink(out_path);
        if (!out_err[0]) {
            snprintf(out_err, err_cap, io_err
                     ? "Corrupt or truncated .tar.gz release archive (CRC mismatch)."
                     : "No valid .AppImage executable found inside .tar.gz archive.");
        }
        return false;
    }
    return true;
}

static bool verify_elf64_x86_64(const char *path, bool require_appimage_magic, char *out_err, size_t err_cap) {
    struct stat st;
    if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        snprintf(out_err, err_cap, "Downloaded file is missing or not a regular file.");
        return false;
    }
    if (st.st_size < (off_t)(512 * 1024) || st.st_size > (off_t)(512LL * 1024 * 1024)) {
        snprintf(out_err, err_cap, "Downloaded file size out of safe bounds (%lld bytes).", (long long)st.st_size);
        return false;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        snprintf(out_err, err_cap, "Cannot open downloaded file for ELF64 header verification.");
        return false;
    }
    uint8_t hdr[64];
    size_t nr = fread(hdr, 1, sizeof(hdr), fp);
    fclose(fp);
    if (nr < sizeof(hdr)) {
        snprintf(out_err, err_cap, "Truncated executable header.");
        return false;
    }
    /* ELF magic \x7fELF, ELFCLASS64, ELFDATA2LSB, ET_EXEC/ET_DYN, EM_X86_64, valid program headers */
    uint16_t etype  = (uint16_t)(hdr[16] | ((uint16_t)hdr[17] << 8));
    uint16_t emach  = (uint16_t)(hdr[18] | ((uint16_t)hdr[19] << 8));
    uint64_t ephoff = 0;
    for (int i = 0; i < 8; ++i) ephoff |= ((uint64_t)hdr[32 + i] << (8 * i));
    uint16_t ephnum = (uint16_t)(hdr[56] | ((uint16_t)hdr[57] << 8));

    if (hdr[0] != 0x7F || hdr[1] != 'E' || hdr[2] != 'L' || hdr[3] != 'F' ||
        hdr[4] != 2 || hdr[5] != 1 || (etype != 2 && etype != 3) || emach != 0x3E ||
        ephoff < 64 || ephoff >= (uint64_t)st.st_size || ephnum == 0 || ephnum > 64) {
        snprintf(out_err, err_cap, "Integrity check failed: not a valid Linux x86_64 ELF64 binary / AppImage.");
        return false;
    }
    if (require_appimage_magic && (hdr[8] != 'A' || hdr[9] != 'I' || hdr[10] != 0x02)) {
        snprintf(out_err, err_cap, "Integrity check failed: missing AppImage Type-2 signature (AI\\x02).");
        return false;
    }
    return true;
}

static void *download_update_thread(void *arg) {
    dl_task_t *task = (dl_task_t *)arg;
    char target_exe[1280] = {0};

    if (!resolve_self_target(target_exe, sizeof(target_exe))) {
        zc_patcher_app_set_update_state(
            6, task->provider, false, task->tag, "Update Failed",
            "Could not resolve running AppImage / executable path.",
            default_releases_html(task->provider), task->url, task->asset_name,
            "Failed to resolve executable path.", 0, true);
        goto done;
    }

    /* Check parent dir writable (or use Root replace-self via pkexec if read-only for user) */
    char dir_copy[1280];
    snprintf(dir_copy, sizeof(dir_copy), "%s", target_exe);
    char *parent = dirname(dir_copy);
    bool need_root_swap = false;
    if (access(parent, W_OK) != 0) {
        if (geteuid() != 0 && access("/usr/bin/pkexec", X_OK) == 0) {
            need_root_swap = true;
            zc_patcher_app_log("[ROOT] Update target folder requires Root privileges; pkexec will be requested to install update.");
        } else {
            zc_patcher_app_set_update_state(
                6, task->provider, false, task->tag, "Directory Not Writable",
                "Current AppImage directory is read-only. Move the AppImage to a writable folder or use Open Releases.",
                default_releases_html(task->provider), task->url, task->asset_name,
                "Cannot write update into read-only directory.", 0, true);
            goto done;
        }
    }

    if (!ensure_curl_loaded()) {
        zc_patcher_app_set_update_state(
            6, task->provider, false, task->tag, "libcurl Unavailable",
            "libcurl.so.4 was not found. Use \"Open Releases\" to download manually.",
            default_releases_html(task->provider), task->url, task->asset_name,
            "libcurl.so.4 missing on host.", 0, true);
        goto done;
    }

    char cur_url[1024] = {0};
    char auth_hdr[600] = {0};
    const char *accept_hdr = NULL;

    char tok[512] = {0};
    pthread_mutex_lock(&s_up_lock);
    snprintf(tok, sizeof(tok), "%s", (task->provider == 1) ? s_gl_token : s_gh_token);
    pthread_mutex_unlock(&s_up_lock);

    if (task->provider == 0 && !s_is_lite && tok[0] && task->api_asset_url[0]) {
        /* Private GitHub release asset download: MUST hit API asset URL with octet-stream Accept + Bearer */
        snprintf(cur_url, sizeof(cur_url), "%s", task->api_asset_url);
        snprintf(auth_hdr, sizeof(auth_hdr), "Authorization: Bearer %s", tok);
        accept_hdr = "Accept: application/octet-stream";
    } else if (tok[0] && (strstr(task->url, "github.com") != NULL || strstr(task->url, "gitlab.com") != NULL)) {
        snprintf(cur_url, sizeof(cur_url), "%s", task->url);
        snprintf(auth_hdr, sizeof(auth_hdr), "Authorization: Bearer %s", tok);
    } else {
        snprintf(cur_url, sizeof(cur_url), "%s", task->url);
    }

    if (!is_trusted_release_host(cur_url)) {
        zc_wipe_mem(tok, sizeof(tok));
        zc_wipe_mem(auth_hdr, sizeof(auth_hdr));
        zc_patcher_app_set_update_state(
            6, task->provider, false, task->tag, "Untrusted URL",
            "Refused untrusted or non-HTTPS update URL.",
            default_releases_html(task->provider), task->url, task->asset_name,
            "Refused untrusted or non-HTTPS update URL.", 0, true);
        goto done;
    }

    char tmp_new[1300], tmp_old[1300], tmp_dl[1300];
    if (need_root_swap) {
        snprintf(tmp_new, sizeof(tmp_new), "/tmp/zc_update_%d.AppImage", (int)getpid());
        snprintf(tmp_dl, sizeof(tmp_dl), "/tmp/zc_update_%d.dl", (int)getpid());
        tmp_old[0] = '\0';
    } else {
        snprintf(tmp_new, sizeof(tmp_new), "%s.new", target_exe);
        snprintf(tmp_old, sizeof(tmp_old), "%s.old", target_exe);
        snprintf(tmp_dl, sizeof(tmp_dl), "%s.dl", target_exe);
    }
    unlink(tmp_new);
    unlink(tmp_dl);

    int dl_fd = open(tmp_dl, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    FILE *fp = (dl_fd >= 0) ? fdopen(dl_fd, "wb") : NULL;
    if (!fp) {
        if (dl_fd >= 0) close(dl_fd);
        zc_wipe_mem(tok, sizeof(tok));
        zc_wipe_mem(auth_hdr, sizeof(auth_hdr));
        zc_patcher_app_set_update_state(
            6, task->provider, false, task->tag, "Write Error",
            "Failed to create staging update file.",
            default_releases_html(task->provider), task->url, task->asset_name,
            "Cannot open staging file for write.", 0, true);
        goto done;
    }

    s_active_dl_prov = task->provider;
    snprintf(s_active_dl_tag, sizeof(s_active_dl_tag), "%s", task->tag);
    snprintf(s_active_dl_url, sizeof(s_active_dl_url), "%s", task->url);
    snprintf(s_active_dl_asset, sizeof(s_active_dl_asset), "%s", task->asset_name);
    s_last_pct = -1;

    zc_patcher_app_set_update_state(
        5, task->provider, false, task->tag, "Downloading Update",
        "Connecting to release asset CDN...",
        default_releases_html(task->provider), task->url, task->asset_name,
        "Starting download...", 0, true);

    int rc = 0;
    long code = 0;
    bool refreshed_gl = false;
    bool tried_gl_pat = false;
    bool redir_tls_err = false;

    for (int hop = 0; hop < 8; ++hop) {
        if (!is_https_url(cur_url)) {
            redir_tls_err = true;
            rc = -3;
            break;
        }
        if (hop > 0) {
            fflush(fp);
            fseek(fp, 0, SEEK_SET);
            if (ftruncate(fileno(fp), 0) != 0) {}
        }

        char loc[1024] = {0};
        rc = curl_stream_hop(cur_url, auth_hdr[0] ? auth_hdr : NULL, accept_hdr,
                             false, fp, &code, loc, sizeof(loc));

        if (rc == 0 && task->provider == 1 && code == 401 && tok[0]) {
            if (!refreshed_gl) {
                refreshed_gl = true;
                char new_tok[512] = {0};
                if (try_refresh_gitlab_session(tok, new_tok, sizeof(new_tok)) && new_tok[0]) {
                    snprintf(tok, sizeof(tok), "%s", new_tok);
                    snprintf(auth_hdr, sizeof(auth_hdr), "Authorization: Bearer %s", tok);
                    zc_wipe_mem(new_tok, sizeof(new_tok));
                    continue;
                }
                zc_wipe_mem(new_tok, sizeof(new_tok));
            }
            if (!tried_gl_pat) {
                tried_gl_pat = true;
                snprintf(auth_hdr, sizeof(auth_hdr), "PRIVATE-TOKEN: %s", tok);
                continue;
            }
        }

        if (rc == 0 &&
            (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) &&
            loc[0]) {
            char old_origin[256] = {0}, new_origin[256] = {0};
            extract_url_origin(cur_url, old_origin, sizeof(old_origin));

            if (loc[0] == '/') {
                char joined[1024];
                snprintf(joined, sizeof(joined), "%s%s", old_origin, loc);
                snprintf(cur_url, sizeof(cur_url), "%s", joined);
            } else {
                snprintf(cur_url, sizeof(cur_url), "%s", loc);
            }

            extract_url_origin(cur_url, new_origin, sizeof(new_origin));
            /* Never leak credentials or octet-stream Accept header across redirect to pre-signed CDN/S3 */
            if (strcasecmp(old_origin, new_origin) != 0) {
                zc_wipe_mem(auth_hdr, sizeof(auth_hdr));
                accept_hdr = NULL;
            }
            continue;
        }
        break;
    }

    zc_wipe_mem(tok, sizeof(tok));
    zc_wipe_mem(auth_hdr, sizeof(auth_hdr));
    fclose(fp);

    if (redir_tls_err) {
        unlink(tmp_dl);
        unlink(tmp_new);
        zc_patcher_app_set_update_state(
            6, task->provider, false, task->tag, "Insecure Redirect",
            "Refused non-HTTPS redirect during update download.",
            default_releases_html(task->provider), task->url, task->asset_name,
            "Refused non-HTTPS redirect during update download.", 0, true);
        goto done;
    }

    if (rc != 0 || code != 200) {
        unlink(tmp_dl);
        unlink(tmp_new);
        char msg[320];
        snprintf(msg, sizeof(msg), "Download failed (curl=%d, HTTP=%ld).", rc, code);
        zc_patcher_app_set_update_state(
            6, task->provider, false, task->tag, "Download Failed", msg,
            default_releases_html(task->provider), task->url, task->asset_name,
            msg, 0, true);
        goto done;
    }

    char verr[256] = {0};
    uint8_t dl_magic[2] = {0, 0};
    FILE *mfp = fopen(tmp_dl, "rb");
    if (mfp) {
        if (fread(dl_magic, 1, 2, mfp) != 2) { dl_magic[0] = 0; dl_magic[1] = 0; }
        fclose(mfp);
    }
    if (dl_magic[0] == 0x1Fu && dl_magic[1] == 0x8Bu) {
        zc_patcher_app_set_update_state(
            5, task->provider, false, task->tag, "Extracting Update",
            "Extracting AppImage from release archive...",
            default_releases_html(task->provider), task->url, task->asset_name,
            "Extracting AppImage from release archive...", 97, true);
        bool ex_ok = extract_appimage_from_targz(tmp_dl, tmp_new, verr, sizeof(verr));
        unlink(tmp_dl);
        if (!ex_ok) {
            unlink(tmp_new);
            zc_patcher_app_set_update_state(
                6, task->provider, false, task->tag, "Extraction Failed", verr,
                default_releases_html(task->provider), task->url, task->asset_name,
                verr, 0, true);
            goto done;
        }
    } else if (rename(tmp_dl, tmp_new) != 0) {
        unlink(tmp_dl);
        zc_patcher_app_set_update_state(
            6, task->provider, false, task->tag, "Staging Error",
            "Failed to stage downloaded AppImage.",
            default_releases_html(task->provider), task->url, task->asset_name,
            "rename() of downloaded update failed.", 0, true);
        goto done;
    }

    bool target_is_appimage = (getenv("APPIMAGE") != NULL && getenv("APPIMAGE")[0] != '\0')
                              || ends_with_ci(target_exe, ".AppImage");
    if (!verify_elf64_x86_64(tmp_new, target_is_appimage, verr, sizeof(verr))) {
        unlink(tmp_new);
        zc_patcher_app_set_update_state(
            6, task->provider, false, task->tag, "Verification Failed", verr,
            default_releases_html(task->provider), task->url, task->asset_name,
            verr, 0, true);
        goto done;
    }

    chmod(tmp_new, 0755);
    if (need_root_swap) {
        const char *appimage_env = getenv("APPIMAGE");
        bool is_appimg = (appimage_env && appimage_env[0] && access(appimage_env, F_OK) == 0);
        char patcher_bin[1280] = {0};
        if (!is_appimg) {
            char self_dir[1280];
            snprintf(self_dir, sizeof(self_dir), "%s", target_exe);
            char *d = dirname(self_dir);
            snprintf(patcher_bin, sizeof(patcher_bin), "%s/zucompleluxe-patcher", d);
        }

        zc_patcher_app_set_update_state(
            5, task->provider, false, task->tag, "Installing Update",
            "Requesting Root permission (pkexec) to replace executable...",
            default_releases_html(task->provider), task->url, task->asset_name,
            "Requesting Root permission (pkexec)...", 100, true);

        pid_t ep = fork();
        if (ep == 0) {
            unsetenv("LD_LIBRARY_PATH");
            unsetenv("APPIMAGE");
            unsetenv("APPDIR");
            unsetenv("ZC_APPDIR");
            unsetenv("ARGV0");
            unsetenv("OWD");
            if (is_appimg) {
                const char *av[] = {
                    "/usr/bin/pkexec", "/usr/bin/env", "APPIMAGE_EXTRACT_AND_RUN=1",
                    target_exe, "replace-self", tmp_new, target_exe, NULL
                };
                execv("/usr/bin/pkexec", (char *const *)av);
            } else {
                const char *av[] = {
                    "/usr/bin/pkexec", patcher_bin, "replace-self", tmp_new, target_exe, NULL
                };
                execv("/usr/bin/pkexec", (char *const *)av);
            }
            _exit(127);
        }

        int st = -1;
        if (ep > 0) {
            while (waitpid(ep, &st, 0) < 0 && errno == EINTR) {}
        }
        unlink(tmp_new);
        int exit_c = (ep > 0 && WIFEXITED(st)) ? WEXITSTATUS(st) : -1;
        if (exit_c != 0) {
            zc_patcher_app_set_update_state(
                6, task->provider, false, task->tag,
                (exit_c == 126 || exit_c == 127) ? "Root Permission Cancelled" : "Swap Failed",
                (exit_c == 126 || exit_c == 127)
                    ? "Root authentication was cancelled. Update was not applied."
                    : "Elevated update replacement failed.",
                default_releases_html(task->provider), task->url, task->asset_name,
                (exit_c == 126 || exit_c == 127) ? "Root authentication cancelled." : "Elevated swap failed.",
                0, true);
            goto done;
        }
        zc_patcher_app_log("[UPDATE] Root update applied atomically. Relaunching...");
    } else {
        unlink(tmp_old);

        /* Atomic self-swap with automatic rollback */
        if (rename(target_exe, tmp_old) != 0) {
            unlink(tmp_new);
            zc_patcher_app_set_update_state(
                6, task->provider, false, task->tag, "Swap Failed",
                "Could not rename running executable for atomic update.",
                default_releases_html(task->provider), task->url, task->asset_name,
                "Atomic swap failed (rename -> .old).", 0, true);
            goto done;
        }

        if (rename(tmp_new, target_exe) != 0) {
            /* Rollback immediately */
            rename(tmp_old, target_exe);
            unlink(tmp_new);
            zc_patcher_app_set_update_state(
                6, task->provider, false, task->tag, "Swap Rolled Back",
                "Atomic replacement failed and previous version was restored automatically.",
                default_releases_html(task->provider), task->url, task->asset_name,
                "Atomic swap failed (rolled back safely).", 0, true);
            goto done;
        }

        zc_patcher_app_log("[UPDATE] Update verified and swapped atomically. Relaunching...");
    }

    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        unsetenv("LD_LIBRARY_PATH");
        unsetenv("APPIMAGE");
        unsetenv("APPDIR");
        unsetenv("ZC_APPDIR");
        unsetenv("ARGV0");
        unsetenv("OWD");
        setenv("ZC_RELAUNCH_WAIT", "1", 1);
        const char *av[] = { target_exe, NULL };
        execv(target_exe, (char *const *)av);
        _exit(127);
    }

    if (task->request_quit_cb) task->request_quit_cb();

done:
    free(task);
    pthread_mutex_lock(&s_up_lock);
    s_dl_busy = false;
    pthread_mutex_unlock(&s_up_lock);
    return NULL;
}

/* ---- Public API ---- */

void zc_linux_updater_cleanup_residuals(const char *argv0) {
    (void)argv0;
    char target_exe[1280];
    if (!resolve_self_target(target_exe, sizeof(target_exe))) return;
    char tmp_old[1300], tmp_new[1300], tmp_dl[1300];
    snprintf(tmp_old, sizeof(tmp_old), "%s.old", target_exe);
    snprintf(tmp_new, sizeof(tmp_new), "%s.new", target_exe);
    snprintf(tmp_dl, sizeof(tmp_dl), "%s.dl", target_exe);
    unlink(tmp_old);
    unlink(tmp_new);
    unlink(tmp_dl);
}

void zc_linux_updater_set_host_cbs(void (*open_url_cb)(const char *url),
                                   void (*copy_text_cb)(const char *text, const char *toast_msg),
                                   void (*quit_cb)(void)) {
    pthread_mutex_lock(&s_up_lock);
    s_open_url_cb  = open_url_cb;
    s_copy_text_cb = copy_text_cb;
    s_quit_cb      = quit_cb;
    pthread_mutex_unlock(&s_up_lock);
}

void zc_linux_updater_set_conf_dir(const char *conf_dir) {
    pthread_mutex_lock(&s_up_lock);
    snprintf(s_conf_dir, sizeof(s_conf_dir), "%s", conf_dir ? conf_dir : "");
    pthread_mutex_unlock(&s_up_lock);
}

void zc_linux_updater_init(const char *cfg_dir, bool is_lite, const char *current_version) {
    pthread_mutex_lock(&s_up_lock);
    snprintf(s_cfg_dir, sizeof(s_cfg_dir), "%s", cfg_dir ? cfg_dir : "");
    s_is_lite = is_lite;
    snprintf(s_cur_ver, sizeof(s_cur_ver), "%s",
             (current_version && current_version[0]) ? current_version : "v0.8.0.4");
    load_tokens_locked();
    char gh_user[64] = {0}, gl_user[64] = {0};
    bool has_gh = (s_gh_token[0] != '\0');
    bool has_gl = (s_gl_token[0] != '\0');
    snprintf(gh_user, sizeof(gh_user), "%s", s_gh_user);
    snprintf(gl_user, sizeof(gl_user), "%s", s_gl_user);
    pthread_mutex_unlock(&s_up_lock);

    if (has_gh) {
        char sline[128];
        snprintf(sline, sizeof(sline), "Connected as @%s", gh_user[0] ? gh_user : "github-user");
        zc_patcher_app_set_repo_session(
            0, true, false, false, false, gh_user, sline,
            "Session saved locally. Click 'Verify Access' to confirm private repository permissions.");
        zc_patcher_app_set_repo_flow_state(0, ZC_REPO_UI_CONNECTED, "", "");
        launch_auth_worker(0, 0, NULL);
    } else {
        zc_patcher_app_set_repo_session(
            0, false, false, false, false, "",
            "Enter GitHub Personal Access Token",
            "Click 'Open Token Page' to generate a token with repo access, paste it below, and click 'Verify & Connect'.");
        zc_patcher_app_set_repo_flow_state(0, ZC_REPO_UI_TOKEN_INPUT, "", "");
    }

    if (has_gl) {
        char sline[128];
        snprintf(sline, sizeof(sline), "Connected as @%s", gl_user[0] ? gl_user : "gitlab-user");
        zc_patcher_app_set_repo_session(
            1, true, false, false, false, gl_user, sline,
            "Session saved locally. Click 'Verify Access' to confirm private repository permissions.");
        zc_patcher_app_set_repo_flow_state(1, ZC_REPO_UI_CONNECTED, "", "");
        launch_auth_worker(1, 0, NULL);
    } else {
        zc_patcher_app_set_repo_session(
            1, false, false, false, false, "",
            "Enter GitLab Personal Access Token",
            "Click 'Open Token Page' to generate a token with read_api access, paste it below, and click 'Verify & Connect'.");
        zc_patcher_app_set_repo_flow_state(1, ZC_REPO_UI_TOKEN_INPUT, "", "");
    }
}

void zc_linux_updater_set_token(int provider, const char *token) {
    int prov = (provider == 1) ? 1 : 0;
    const char *pname = provider_name(prov);
    char tok[512] = {0};
    snprintf(tok, sizeof(tok), "%s", token ? token : "");
    trim_ws(tok);

    if (!tok[0]) {
        /* Empty token clears session cleanly */
        zc_linux_updater_handle_auth_action(prov, ZC_REPO_ACT_DISCONNECT);
        return;
    }

    char sline[128];
    snprintf(sline, sizeof(sline), "Verifying %s Token...", pname);
    zc_patcher_app_set_repo_session(
        prov, false, true, false, false, "", sline,
        "Authenticating account and checking private ZuCompleluxe repository access...");
    zc_patcher_app_set_repo_flow_state(prov, ZC_REPO_UI_BUSY, "", "");
    launch_auth_worker(prov, 1, tok);
    zc_wipe_mem(tok, sizeof(tok));
}

void zc_linux_updater_handle_auth_action(int provider, int action) {
    int prov = (provider == 1) ? 1 : 0;
    const char *pname = provider_name(prov);
    const char *pscope = (prov == 1) ? "read_api" : "repo";

    if (action == ZC_REPO_ACT_START_BROWSER_LOGIN || action == ZC_REPO_ACT_OPEN_TOKEN_PAGE) {
        const char *url = provider_token_page_url(prov);
        pthread_mutex_lock(&s_up_lock);
        void (*url_fn)(const char *) = s_open_url_cb;
        pthread_mutex_unlock(&s_up_lock);
        if (url_fn) url_fn(url);
    } else if (action == ZC_REPO_ACT_VERIFY_ACCESS) {
        zc_patcher_app_set_repo_session(
            prov, true, true, false, false, "",
            "Verifying Repository Access...",
            "Checking private ZuCompleluxe repository access...");
        zc_patcher_app_set_repo_flow_state(prov, ZC_REPO_UI_BUSY, "", "");
        launch_auth_worker(prov, 0, NULL);
    } else if (action == ZC_REPO_ACT_DISCONNECT) {
        pthread_mutex_lock(&s_up_lock);
        s_worker_gen[prov]++;
        if (prov == 1) {
            s_gl_user[0] = '\0';
            zc_wipe_mem(s_gl_token, sizeof(s_gl_token));
            zc_wipe_mem(s_gl_refresh_token, sizeof(s_gl_refresh_token));
        } else {
            s_gh_user[0] = '\0';
            zc_wipe_mem(s_gh_token, sizeof(s_gh_token));
        }
        save_tokens_locked();
        pthread_mutex_unlock(&s_up_lock);

        char dline[512];
        snprintf(dline, sizeof(dline),
                 "Cached %s session removed. Click 'Open Token Page' to generate a token with %s access, paste it below, and click 'Verify & Connect'.",
                 pname, pscope);
        zc_patcher_app_set_repo_session(prov, false, false, false, false, "", "Not connected", dline);
        zc_patcher_app_set_repo_flow_state(prov, ZC_REPO_UI_TOKEN_INPUT, "", "");
    } else if (action == ZC_REPO_ACT_OPEN_DEVICE_URI) {
        char uri[256] = {0};
        void (*url_fn)(const char *) = NULL;
        pthread_mutex_lock(&s_up_lock);
        snprintf(uri, sizeof(uri), "%s", s_active_dev_uri[prov]);
        url_fn = s_open_url_cb;
        pthread_mutex_unlock(&s_up_lock);
        if (url_fn && uri[0]) url_fn(uri);
    } else if (action == ZC_REPO_ACT_COPY_DEVICE_CODE) {
        char code[32] = {0};
        void (*copy_fn)(const char *, const char *) = NULL;
        pthread_mutex_lock(&s_up_lock);
        snprintf(code, sizeof(code), "%s", s_active_dev_code[prov]);
        copy_fn = s_copy_text_cb;
        pthread_mutex_unlock(&s_up_lock);
        if (copy_fn && code[0]) copy_fn(code, "Device code copied to clipboard.");
    } else if (action == ZC_REPO_ACT_CANCEL_FLOW) {
        char user[64] = {0};
        bool conn = false;
        pthread_mutex_lock(&s_up_lock);
        s_worker_gen[prov]++;
        if (prov == 1 && s_gl_token[0]) {
            conn = true;
            snprintf(user, sizeof(user), "%s", s_gl_user[0] ? s_gl_user : "gitlab-user");
        } else if (prov == 0 && s_gh_token[0]) {
            conn = true;
            snprintf(user, sizeof(user), "%s", s_gh_user[0] ? s_gh_user : "github-user");
        }
        pthread_mutex_unlock(&s_up_lock);

        if (!conn) {
            char sline[128], dline[512];
            snprintf(sline, sizeof(sline), "Enter %s Personal Access Token", pname);
            snprintf(dline, sizeof(dline),
                     "Click 'Open Token Page' to generate a token with %s access, paste it below, and click 'Verify & Connect'.",
                     pscope);
            zc_patcher_app_set_repo_session(
                prov, false, false, false, false, "",
                sline, dline);
            zc_patcher_app_set_repo_flow_state(prov, ZC_REPO_UI_TOKEN_INPUT, "", "");
        } else {
            char sline[128];
            snprintf(sline, sizeof(sline), "Connected as @%s", user);
            zc_patcher_app_set_repo_session(
                prov, true, false, false, false, user, sline,
                "Session saved locally. Click 'Verify Access' to confirm private repository permissions.");
            zc_patcher_app_set_repo_flow_state(prov, ZC_REPO_UI_CONNECTED, "", "");
        }
    }
}

void zc_linux_updater_check_async(bool is_manual) {
    pthread_mutex_lock(&s_up_lock);
    if (s_check_busy) {
        pthread_mutex_unlock(&s_up_lock);
        return;
    }
    s_check_busy = true;
    pthread_mutex_unlock(&s_up_lock);

    check_task_t *t = (check_task_t *)malloc(sizeof(check_task_t));
    if (!t) {
        pthread_mutex_lock(&s_up_lock);
        s_check_busy = false;
        pthread_mutex_unlock(&s_up_lock);
        return;
    }
    t->is_manual = is_manual;
    pthread_t th;
    if (pthread_create(&th, NULL, check_updates_thread, t) == 0) {
        pthread_detach(th);
    } else {
        free(t);
        pthread_mutex_lock(&s_up_lock);
        s_check_busy = false;
        pthread_mutex_unlock(&s_up_lock);
    }
}

void zc_linux_updater_set_quit_cb(void (*quit_cb)(void)) {
    pthread_mutex_lock(&s_up_lock);
    s_quit_cb = quit_cb;
    pthread_mutex_unlock(&s_up_lock);
}

void zc_linux_updater_download_async(int provider, const char *download_url,
                                     const char *asset_name, void (*request_quit_cb)(void)) {
    if (!download_url || !download_url[0]) return;
    pthread_mutex_lock(&s_up_lock);
    if (s_dl_busy) {
        pthread_mutex_unlock(&s_up_lock);
        return;
    }
    s_dl_busy = true;

    dl_task_t *t = (dl_task_t *)calloc(1, sizeof(dl_task_t));
    if (!t) {
        s_dl_busy = false;
        pthread_mutex_unlock(&s_up_lock);
        return;
    }
    t->provider = provider;
    snprintf(t->url, sizeof(t->url), "%s", download_url);
    snprintf(t->asset_name, sizeof(t->asset_name), "%s", asset_name ? asset_name : "");
    if (strcmp(download_url, s_last_check_dl_url) == 0) {
        snprintf(t->tag, sizeof(t->tag), "%s", s_last_check_tag);
        snprintf(t->api_asset_url, sizeof(t->api_asset_url), "%s", s_last_check_api_asset_url);
    }
    t->request_quit_cb = request_quit_cb;
    pthread_mutex_unlock(&s_up_lock);

    pthread_t th;
    if (pthread_create(&th, NULL, download_update_thread, t) == 0) {
        pthread_detach(th);
    } else {
        free(t);
        pthread_mutex_lock(&s_up_lock);
        s_dl_busy = false;
        pthread_mutex_unlock(&s_up_lock);
    }
}
