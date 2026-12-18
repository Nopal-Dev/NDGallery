// NDGallery - in-app updates from GitHub Releases (HTTPS with mbedtls)
#include "updater.h"
#include "cacert.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <netinet/in.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/error.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER;
static UpdInfo s_info;
static char s_asset_url[512];
static char s_api_base[128] = "https://api.github.com";
static char *s_extra_ca;
static bool s_busy;

static mbedtls_x509_crt s_ca;
static bool s_ca_ready;
static mbedtls_entropy_context s_entropy;
static mbedtls_ctr_drbg_context s_drbg;
static bool s_rng_ready;

void updater_set_api_base(const char *b) { snprintf(s_api_base, sizeof s_api_base, "%s", b); }
void updater_add_ca(const char *pem) { free(s_extra_ca); s_extra_ca = strdup(pem); s_ca_ready = false; }

UpdInfo updater_info(void) {
    pthread_mutex_lock(&s_m);
    UpdInfo i = s_info;
    pthread_mutex_unlock(&s_m);
    return i;
}

static void set_state(UpdState st) { pthread_mutex_lock(&s_m); s_info.state = st; pthread_mutex_unlock(&s_m); }
static void set_error(const char *msg) {
    pthread_mutex_lock(&s_m);
    snprintf(s_info.error, sizeof s_info.error, "%s", msg);
    s_info.state = UPD_ERROR;
    pthread_mutex_unlock(&s_m);
}

void updater_reset(void) {
    pthread_mutex_lock(&s_m);
    if (!s_busy) s_info.state = UPD_IDLE;
    pthread_mutex_unlock(&s_m);
}

static void parse_ver(const char *s, int v[3]) {
    v[0] = v[1] = v[2] = 0;
    while (*s && !isdigit((unsigned char)*s)) s++;
    sscanf(s, "%d.%d.%d", &v[0], &v[1], &v[2]);
}

int version_compare(const char *a, const char *b) {
    int x[3], y[3];
    parse_ver(a, x);
    parse_ver(b, y);
    for (int i = 0; i < 3; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

/* ---------------- TLS setup ---------------- */
static bool tls_init(void) {
    if (!s_rng_ready) {
#ifdef __SWITCH__
        csrngInitialize();
#endif
        mbedtls_entropy_init(&s_entropy);
        mbedtls_ctr_drbg_init(&s_drbg);
        const char *pers = "nxgallery";
        if (mbedtls_ctr_drbg_seed(&s_drbg, mbedtls_entropy_func, &s_entropy, (const unsigned char *)pers, strlen(pers)) != 0)
            return false;
        s_rng_ready = true;
    }
    if (!s_ca_ready) {
        mbedtls_x509_crt_free(&s_ca);
        mbedtls_x509_crt_init(&s_ca);
        if (mbedtls_x509_crt_parse(&s_ca, (const unsigned char *)k_cacert_pem, sizeof(k_cacert_pem)) < 0) return false;
        if (s_extra_ca) mbedtls_x509_crt_parse(&s_ca, (const unsigned char *)s_extra_ca, strlen(s_extra_ca) + 1);
        s_ca_ready = true;
    }
    return true;
}

typedef struct {
    int fd;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    u8 buf[16384];
    int len, off;
} Conn;

static int bio_send(void *ctx, const unsigned char *b, size_t n) {
    int fd = *(int *)ctx;
    ssize_t r = send(fd, b, n, 0);
    return r < 0 ? MBEDTLS_ERR_NET_SEND_FAILED : (int)r;
}
static int bio_recv(void *ctx, unsigned char *b, size_t n) {
    int fd = *(int *)ctx;
    ssize_t r = recv(fd, b, n, 0);
    if (r == 0) return MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
    return r < 0 ? MBEDTLS_ERR_NET_RECV_FAILED : (int)r;
}

static void conn_close(Conn *c) {
    if (c->fd >= 0) {
        mbedtls_ssl_close_notify(&c->ssl);
        close(c->fd);
    }
    mbedtls_ssl_free(&c->ssl);
    mbedtls_ssl_config_free(&c->conf);
    c->fd = -1;
}

static bool conn_open(Conn *c, const char *host, const char *port) {
    c->fd = -1;
    c->len = c->off = 0;
    mbedtls_ssl_init(&c->ssl);
    mbedtls_ssl_config_init(&c->conf);
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) return false;
    for (struct addrinfo *a = res; a; a = a->ai_next) {
        int fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        struct timeval tv = {20, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        if (connect(fd, a->ai_addr, a->ai_addrlen) == 0) { c->fd = fd; break; }
        close(fd);
    }
    freeaddrinfo(res);
    if (c->fd < 0) return false;
    if (mbedtls_ssl_config_defaults(&c->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT)) return false;
    mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&c->conf, &s_ca, NULL);
    mbedtls_ssl_conf_rng(&c->conf, mbedtls_ctr_drbg_random, &s_drbg);
    if (mbedtls_ssl_setup(&c->ssl, &c->conf)) return false;
    if (mbedtls_ssl_set_hostname(&c->ssl, host)) return false;
    mbedtls_ssl_set_bio(&c->ssl, &c->fd, bio_send, bio_recv, NULL);
    int r;
    while ((r = mbedtls_ssl_handshake(&c->ssl)) != 0) {
        if (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) return false;
    }
    return true;
}

static bool conn_write(Conn *c, const char *s) {
    size_t n = strlen(s), off = 0;
    while (off < n) {
        int r = mbedtls_ssl_write(&c->ssl, (const unsigned char *)s + off, n - off);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r <= 0) return false;
        off += (size_t)r;
    }
    return true;
}

// returns bytes read into the internal buffer, 0 on EOF, <0 on error
static int conn_fill(Conn *c) {
    if (c->off < c->len) return c->len - c->off;
    for (;;) {
        int r = mbedtls_ssl_read(&c->ssl, c->buf, sizeof c->buf);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == 0) return 0;
        if (r < 0) return -1;
        c->len = r;
        c->off = 0;
        return r;
    }
}

static bool conn_line(Conn *c, char *out, size_t cap) {
    size_t n = 0;
    for (;;) {
        if (conn_fill(c) <= 0) return false;
        char ch = (char)c->buf[c->off++];
        if (ch == '\n') break;
        if (ch != '\r' && n + 1 < cap) out[n++] = ch;
    }
    out[n] = 0;
    return true;
}

typedef bool (*Sink)(void *ctx, const u8 *data, size_t n, u64 total);

static bool parse_url(const char *url, char *host, size_t hl, char *port, size_t pl, char *path, size_t pathl) {
    if (strncmp(url, "https://", 8)) return false;
    const char *h = url + 8;
    const char *slash = strchr(h, '/');
    size_t hostlen = slash ? (size_t)(slash - h) : strlen(h);
    char hp[256];
    if (hostlen >= sizeof hp) return false;
    memcpy(hp, h, hostlen);
    hp[hostlen] = 0;
    char *colon = strchr(hp, ':');
    if (colon) { *colon = 0; snprintf(port, pl, "%s", colon + 1); }
    else snprintf(port, pl, "443");
    snprintf(host, hl, "%s", hp);
    snprintf(path, pathl, "%s", slash ? slash : "/");
    return true;
}

// GET with redirects; streams the body to sink. Returns the final HTTP status (or -1).
static int https_get(const char *url_in, const char *accept, Sink sink, void *ctx) {
    char url[1024];
    snprintf(url, sizeof url, "%s", url_in);
    for (int hop = 0; hop < 6; hop++) {
        char host[256], port[16], path[1024];
        if (!parse_url(url, host, sizeof host, port, sizeof port, path, sizeof path)) return -1;
        Conn *c = calloc(1, sizeof(Conn));
        if (!c) return -1;
        if (!conn_open(c, host, port)) { conn_close(c); free(c); return -1; }
        char req[1600];
        snprintf(req, sizeof req,
                 "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: NDGallery/" APP_VERSION "\r\nAccept: %s\r\n"
                 "Accept-Encoding: identity\r\nConnection: close\r\n\r\n",
                 path, host, accept);
        if (!conn_write(c, req)) { conn_close(c); free(c); return -1; }
        char line[1200];
        if (!conn_line(c, line, sizeof line)) { conn_close(c); free(c); return -1; }
        int status = 0;
        sscanf(line, "HTTP/%*s %d", &status);
        u64 clen = 0;
        bool chunked = false;
        char location[1024] = "";
        while (conn_line(c, line, sizeof line) && line[0]) {
            if (!strncasecmp(line, "Content-Length:", 15)) clen = strtoull(line + 15, NULL, 10);
            else if (!strncasecmp(line, "Transfer-Encoding:", 18) && strstr(line + 18, "chunked")) chunked = true;
            else if (!strncasecmp(line, "Location:", 9)) {
                const char *v = line + 9;
                while (*v == ' ') v++;
                snprintf(location, sizeof location, "%s", v);
            }
        }
        if (status >= 300 && status < 400 && location[0]) {
            conn_close(c);
            free(c);
            if (location[0] == '/') {
                char base[300];
                snprintf(base, sizeof base, "https://%s%s%s", host, strcmp(port, "443") ? ":" : "", strcmp(port, "443") ? port : "");
                snprintf(url, sizeof url, "%s%s", base, location);
            } else {
                snprintf(url, sizeof url, "%s", location);
            }
            continue;
        }
        bool ok = true;
        if (status == 200) {
            if (chunked) {
                for (;;) {
                    if (!conn_line(c, line, sizeof line)) { ok = false; break; }
                    u64 sz = strtoull(line, NULL, 16);
                    if (!sz) break;
                    while (sz > 0) {
                        int av = conn_fill(c);
                        if (av <= 0) { ok = false; break; }
                        size_t take = (size_t)av < sz ? (size_t)av : (size_t)sz;
                        if (!sink(ctx, c->buf + c->off, take, 0)) { ok = false; break; }
                        c->off += (int)take;
                        sz -= take;
                    }
                    if (!ok) break;
                    conn_line(c, line, sizeof line); // CRLF after chunk
                }
            } else {
                u64 got = 0;
                while (!clen || got < clen) {
                    int av = conn_fill(c);
                    if (av == 0) break;
                    if (av < 0) { ok = false; break; }
                    size_t take = (size_t)av;
                    if (clen && got + take > clen) take = (size_t)(clen - got);
                    if (!sink(ctx, c->buf + c->off, take, clen)) { ok = false; break; }
                    c->off += (int)take;
                    got += take;
                }
                if (clen && got != clen) ok = false;
            }
        }
        conn_close(c);
        free(c);
        return ok ? status : -1;
    }
    return -1;
}

/* ---------------- check ---------------- */
typedef struct { char *p; size_t len, cap; } Mem;
static bool mem_sink(void *ctx, const u8 *d, size_t n, u64 total) {
    (void)total;
    Mem *m = ctx;
    if (m->len + n + 1 > 1024 * 1024) return false;
    if (m->len + n + 1 > m->cap) {
        size_t nc = m->cap ? m->cap * 2 : 16384;
        while (nc < m->len + n + 1) nc *= 2;
        char *np = realloc(m->p, nc);
        if (!np) return false;
        m->p = np;
        m->cap = nc;
    }
    memcpy(m->p + m->len, d, n);
    m->len += n;
    m->p[m->len] = 0;
    return true;
}

// reads a JSON string value that starts right after the opening quote
static void json_str(const char *s, char *out, size_t cap) {
    size_t n = 0;
    while (*s && *s != '"' && n + 1 < cap) {
        if (*s == '\\' && s[1]) {
            s++;
            char ch = *s == 'n' ? '\n' : *s == 't' ? ' ' : *s;
            if (*s == 'u') { s += 4; ch = '?'; }
            if (*s != 'r') out[n++] = ch;
            s++;
        } else {
            out[n++] = *s++;
        }
    }
    out[n] = 0;
}

static void *check_thread(void *arg) {
    (void)arg;
    if (!tls_init()) { set_error("TLS"); goto out; }
#ifdef __SWITCH__
    {
        NifmInternetConnectionStatus ns;
        if (R_FAILED(nifmGetInternetConnectionStatus(NULL, NULL, &ns)) || ns != NifmInternetConnectionStatus_Connected) { set_error("offline"); goto out; }
    }
#endif
    char url[256];
    snprintf(url, sizeof url, "%s/repos/%s/releases/latest", s_api_base, UPDATE_REPO);
    Mem m = {0};
    int st = https_get(url, "application/vnd.github+json", mem_sink, &m);
    if (st == 404) {
        // no release published yet
        set_state(UPD_UP_TO_DATE);
        free(m.p);
        goto out;
    }
    if (st < 0) { set_error("offline"); free(m.p); goto out; }
    if (st != 200 || !m.p) { char e[64]; snprintf(e, sizeof e, "HTTP %d", st); set_error(e); free(m.p); goto out; }
    char tag[32] = "";
    const char *t = strstr(m.p, "\"tag_name\"");
    if (t && (t = strchr(t + 10, '"'))) json_str(t + 1, tag, sizeof tag);
    char notes[512] = "";
    const char *b = strstr(m.p, "\"body\"");
    if (b && (b = strchr(b + 6, '"'))) json_str(b + 1, notes, sizeof notes);
    // find the asset URL ending in /NDGallery.nro (or the pre-0.3.0 name)
    char asset[512] = "";
    const char *p = m.p;
    while ((p = strstr(p, "\"browser_download_url\""))) {
        const char *q = strchr(p + 22, '"');
        if (!q) break;
        char u[512];
        json_str(q + 1, u, sizeof u);
        size_t ul = strlen(u), al = strlen("/" UPDATE_ASSET);
        if (ul > al && !strcmp(u + ul - al, "/" UPDATE_ASSET)) { snprintf(asset, sizeof asset, "%s", u); break; }
        size_t ol = strlen("/" UPDATE_ASSET_OLD);
        if (!asset[0] && ul > ol && !strcmp(u + ul - ol, "/" UPDATE_ASSET_OLD)) snprintf(asset, sizeof asset, "%s", u);
        p = q + 1;
    }
    free(m.p);
    pthread_mutex_lock(&s_m);
    snprintf(s_info.latest, sizeof s_info.latest, "%s", tag[0] == 'v' ? tag + 1 : tag);
    snprintf(s_info.notes, sizeof s_info.notes, "%s", notes);
    snprintf(s_asset_url, sizeof s_asset_url, "%s", asset);
    s_info.state = (tag[0] && asset[0] && version_compare(tag, APP_VERSION) > 0) ? UPD_AVAILABLE : UPD_UP_TO_DATE;
    pthread_mutex_unlock(&s_m);
out:
    pthread_mutex_lock(&s_m);
    s_busy = false;
    pthread_mutex_unlock(&s_m);
    return NULL;
}

void updater_check(void) {
    pthread_mutex_lock(&s_m);
    if (s_busy) { pthread_mutex_unlock(&s_m); return; }
    s_busy = true;
    memset(&s_info, 0, sizeof s_info);
    s_info.state = UPD_CHECKING;
    pthread_mutex_unlock(&s_m);
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 512 * 1024);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, check_thread, NULL) == 0) pthread_attr_destroy(&at);
    else { s_busy = false; set_error("thread"); }
}

/* ---------------- download ---------------- */
typedef struct { FILE *f; u64 done; } Dl;
static bool file_sink(void *ctx, const u8 *d, size_t n, u64 total) {
    Dl *dl = ctx;
    if (fwrite(d, 1, n, dl->f) != n) return false;
    dl->done += n;
    pthread_mutex_lock(&s_m);
    s_info.done = dl->done;
    if (total) s_info.total = total;
    pthread_mutex_unlock(&s_m);
    return true;
}

static void *download_thread(void *arg) {
    (void)arg;
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s.new", plat_self_path());
    Dl dl = {fopen(tmp, "wb"), 0};
    if (!dl.f) { set_error("SD"); goto out; }
    int st = https_get(s_asset_url, "application/octet-stream", file_sink, &dl);
    fclose(dl.f);
    if (st != 200) { remove(tmp); char e[64]; if (st < 0) snprintf(e, sizeof e, "offline"); else snprintf(e, sizeof e, "HTTP %d", st); set_error(e); goto out; }
    // sanity check: a valid NRO has "NRO0" at offset 0x10
    FILE *f = fopen(tmp, "rb");
    char magic[4] = {0};
    if (f) { fseek(f, 0x10, SEEK_SET); fread(magic, 1, 4, f); fclose(f); }
    if (memcmp(magic, "NRO0", 4)) { remove(tmp); set_error("NRO"); goto out; }
    char bak[600];
    snprintf(bak, sizeof bak, "%s.old", plat_self_path());
    remove(bak);
    rename(plat_self_path(), bak);
    if (rename(tmp, plat_self_path()) != 0) {
        rename(bak, plat_self_path());
        remove(tmp);
        set_error("rename");
        goto out;
    }
    remove(bak);
    set_state(UPD_DONE);
out:
    pthread_mutex_lock(&s_m);
    s_busy = false;
    pthread_mutex_unlock(&s_m);
    return NULL;
}

void updater_download(void) {
    pthread_mutex_lock(&s_m);
    if (s_busy || s_info.state != UPD_AVAILABLE) { pthread_mutex_unlock(&s_m); return; }
    s_busy = true;
    s_info.state = UPD_DOWNLOADING;
    s_info.done = s_info.total = 0;
    pthread_mutex_unlock(&s_m);
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 512 * 1024);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, download_thread, NULL) == 0) pthread_attr_destroy(&at);
    else { s_busy = false; set_error("thread"); }
}
