// NDGallery - minimal HTTP server for sharing the album on the local network
#include "app.h"
#include "settings.h"
#include "web_page.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <time.h>
#include <stdarg.h>

static pthread_t       s_thread;
static volatile bool   s_run;
static bool            s_started;
static int             s_listen = -1;
static volatile int    s_sent;
static char            s_pin[8];
static u8             *s_buf;
#define BUF_SIZE (ALBUM_VIDEO_CHUNK)
#define IMG_CAP  (4 * 1024 * 1024)
static u8             *s_img;

bool server_running(void) { return s_started; }
int server_files_sent(void) { return s_sent; }
const char *server_pin(void) { return s_pin; }

static bool send_all(int fd, const void *data, size_t len) {
    const u8 *p = data;
    while (len) {
        ssize_t n = send(fd, p, len > 0x10000 ? 0x10000 : len, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;
        }
        p += n;
        len -= (size_t)n;
    }
    return true;
}

static void send_head(int fd, int code, const char *status, const char *type, long long len, const char *extra) {
    char h[768];
    int n = snprintf(h, sizeof h,
                     "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lld\r\nConnection: close\r\n"
                     "Cache-Control: no-store\r\n%s\r\n",
                     code, status, type, len, extra ? extra : "");
    send_all(fd, h, (size_t)n);
}

static void send_text(int fd, int code, const char *status, const char *type, const char *body) {
    send_head(fd, code, status, type, (long long)strlen(body), NULL);
    send_all(fd, body, strlen(body));
}

// --- tiny string builder ---
typedef struct { char *p; size_t len, cap; } Str;
static void sb_put(Str *s, const char *t, size_t n) {
    if (s->len + n + 1 > s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 4096;
        while (nc < s->len + n + 1) nc *= 2;
        s->p = realloc(s->p, nc);
        s->cap = nc;
    }
    memcpy(s->p + s->len, t, n);
    s->len += n;
    s->p[s->len] = 0;
}
static void sb_puts(Str *s, const char *t) { sb_put(s, t, strlen(t)); }
static void sb_printf(Str *s, const char *fmt, ...) {
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n > 0) sb_put(s, tmp, (size_t)(n < (int)sizeof tmp ? n : (int)sizeof tmp - 1));
}
static void sb_json_str(Str *s, const char *t) {
    sb_puts(s, "\"");
    for (; *t; t++) {
        unsigned char ch = (unsigned char)*t;
        if (ch == '"' || ch == '\\') { char e[2] = {'\\', (char)ch}; sb_put(s, e, 2); }
        else if (ch < 0x20) sb_printf(s, "\\u%04x", ch);
        else sb_put(s, (const char *)&ch, 1);
    }
    sb_puts(s, "\"");
}

static void serve_page(int fd, const char *key) {
    Str s = {0};
    const char *p = k_web_page;
    char accent[16];
    snprintf(accent, sizeof accent, "#%06X", (unsigned)k_accents[g_set.accent]);
    while (*p) {
        const char *m = strstr(p, "{{");
        if (!m) { sb_puts(&s, p); break; }
        sb_put(&s, p, (size_t)(m - p));
        if (!strncmp(m, "{{LANG}}", 8)) { sb_puts(&s, g_set.lang ? "es" : "en"); p = m + 8; }
        else if (!strncmp(m, "{{ACCENT}}", 10)) { sb_puts(&s, accent); p = m + 10; }
        else if (!strncmp(m, "{{K}}", 5)) { sb_puts(&s, key); p = m + 5; }
        else if (!strncmp(m, "{{NEEDPIN}}", 11)) { sb_puts(&s, g_set.share_pin ? "true" : "false"); p = m + 11; }
        else { sb_put(&s, "{{", 2); p = m + 2; }
    }
    send_head(fd, 200, "OK", "text/html; charset=utf-8", (long long)s.len, NULL);
    send_all(fd, s.p, s.len);
    free(s.p);
}

static void serve_list(int fd) {
    Str s = {0};
    sb_puts(&s, "{\"items\":[");
    for (int i = 0; i < g_item_count; i++) {
        const AlbumItem *it = &g_items[i];
        char day[96];
        format_day(day, sizeof day, it->year, it->month, it->day);
        if (i) sb_puts(&s, ",");
        sb_printf(&s, "{\"i\":%d,\"v\":%d,\"s\":%llu,\"g\":", i, it->is_video ? 1 : 0, (unsigned long long)it->size);
        sb_json_str(&s, game_name_of(it));
        sb_printf(&s, ",\"d\":\"%04d-%02d-%02d\",\"t\":\"%04d-%02d-%02d %02d:%02d:%02d\",\"dl\":", it->year, it->month, it->day,
                  it->year, it->month, it->day, it->hour, it->minute, it->second);
        sb_json_str(&s, day);
        sb_puts(&s, "}");
    }
    sb_puts(&s, "],\"sel\":[");
    for (int i = 0; i < g_sel_count; i++) sb_printf(&s, "%s%d", i ? "," : "", g_sel[i]);
    sb_puts(&s, "]}");
    send_head(fd, 200, "OK", "application/json; charset=utf-8", (long long)s.len, NULL);
    send_all(fd, s.p, s.len);
    free(s.p);
}

static void serve_thumb(int fd, int idx) {
    size_t out = 0;
    if (!album_thumb(&g_items[idx], s_buf, BUF_SIZE, &out)) { send_text(fd, 404, "Not Found", "text/plain", "not found"); return; }
    send_head(fd, 200, "OK", "image/jpeg", (long long)out, NULL);
    send_all(fd, s_buf, out);
}

static void serve_file(int fd, int idx, bool attachment) {
    const AlbumItem *it = &g_items[idx];
    char name[200], extra[320];
    download_name(it, name, sizeof name);
    if (attachment) snprintf(extra, sizeof extra, "Content-Disposition: attachment; filename=\"%s\"\r\n", name);
    else snprintf(extra, sizeof extra, "Content-Disposition: inline; filename=\"%s\"\r\n", name);

    if (!it->is_video) {
        size_t out = 0;
        if (!album_image(it, s_img, IMG_CAP, &out)) { send_text(fd, 404, "Not Found", "text/plain", "not found"); return; }
        char h[600];
        int n = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: %llu\r\nConnection: close\r\n%s\r\n",
                         (unsigned long long)out, extra);
        send_all(fd, h, (size_t)n);
        if (send_all(fd, s_img, out) && attachment) s_sent++;
        return;
    }
    u64 handle = 0, size = 0;
    if (!album_video_open(it, &handle, &size)) { send_text(fd, 404, "Not Found", "text/plain", "not found"); return; }
    char h[600];
    int n = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: video/mp4\r\nContent-Length: %llu\r\nConnection: close\r\n%s\r\n",
                     (unsigned long long)size, extra);
    bool ok = send_all(fd, h, (size_t)n);
    for (u64 off = 0; ok && off < size; off += ALBUM_VIDEO_CHUNK) {
        u64 actual = 0;
        if (!album_video_read(handle, (s64)off, s_buf, ALBUM_VIDEO_CHUNK, &actual)) { ok = false; break; }
        u64 want = size - off < ALBUM_VIDEO_CHUNK ? size - off : ALBUM_VIDEO_CHUNK;
        ok = send_all(fd, s_buf, (size_t)want);
    }
    album_video_close(handle);
    if (ok && attachment) s_sent++;
}

static void get_param(const char *query, const char *name, char *out, size_t len) {
    out[0] = 0;
    if (!query) return;
    size_t nl = strlen(name);
    const char *p = query;
    while (p && *p) {
        if (!strncmp(p, name, nl) && p[nl] == '=') {
            p += nl + 1;
            size_t i = 0;
            while (*p && *p != '&' && i + 1 < len) out[i++] = *p++;
            out[i] = 0;
            return;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
}

static void handle(int fd) {
    char req[2048];
    size_t got = 0;
    // read until end of headers (we only need the request line)
    while (got < sizeof req - 1) {
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(fd, &rs);
        struct timeval tv = {3, 0};
        if (select(fd + 1, &rs, NULL, NULL, &tv) <= 0) break;
        ssize_t n = recv(fd, req + got, sizeof req - 1 - got, 0);
        if (n <= 0) break;
        got += (size_t)n;
        req[got] = 0;
        if (strstr(req, "\r\n\r\n")) break;
    }
    req[got] = 0;
    char method[8] = {0}, target[1024] = {0};
    if (sscanf(req, "%7s %1023s", method, target) != 2) return;
    if (strcmp(method, "GET") && strcmp(method, "HEAD")) { send_text(fd, 405, "Method Not Allowed", "text/plain", "GET only"); return; }

    char *query = strchr(target, '?');
    if (query) *query++ = 0;
    char key[16];
    get_param(query, "k", key, sizeof key);
    bool authed = !g_set.share_pin || !strcmp(key, s_pin);

    if (!strcmp(target, "/") || !strcmp(target, "/index.html")) {
        serve_page(fd, authed ? key : "");
        return;
    }
    if (!strcmp(target, "/favicon.ico")) { send_text(fd, 404, "Not Found", "text/plain", ""); return; }
    if (!authed) { send_text(fd, 403, "Forbidden", "text/plain", "PIN required"); return; }
    if (!strcmp(target, "/api/list")) { serve_list(fd); return; }

    int idx = -1;
    char kind = 0;
    if (sscanf(target, "/%c/%d", &kind, &idx) == 2 && idx >= 0 && idx < g_item_count) {
        if (kind == 't') { serve_thumb(fd, idx); return; }
        if (kind == 'f') { serve_file(fd, idx, true); return; }
        if (kind == 'v') { serve_file(fd, idx, false); return; }
    }
    send_text(fd, 404, "Not Found", "text/plain", "not found");
}

static void *server_main(void *arg) {
    (void)arg;
    while (s_run) {
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(s_listen, &rs);
        struct timeval tv = {0, 200000};
        int r = select(s_listen + 1, &rs, NULL, NULL, &tv);
        if (r <= 0) continue;
        struct sockaddr_in ca;
        socklen_t cl = sizeof ca;
        int fd = accept(s_listen, (struct sockaddr *)&ca, &cl);
        if (fd < 0) continue;
        handle(fd);
        shutdown(fd, SHUT_RDWR);
        close(fd);
    }
    return NULL;
}

bool server_start(int *port_out) {
    if (s_started) { if (port_out) *port_out = 0; return true; }
    if (!s_buf) s_buf = malloc(BUF_SIZE);
    if (!s_img) s_img = malloc(IMG_CAP);
    if (!s_buf || !s_img) return false;
    srand((unsigned)time(NULL) ^ (unsigned)plat_ms());
    snprintf(s_pin, sizeof s_pin, "%04d", rand() % 10000);
    s_sent = 0;

    for (int port = 8080; port < 8090; port++) {
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) return false;
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        struct sockaddr_in a;
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_port = htons((u16)port);
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(fd, (struct sockaddr *)&a, sizeof a) == 0 && listen(fd, 8) == 0) {
            s_listen = fd;
            s_run = true;
            if (pthread_create(&s_thread, NULL, server_main, NULL) != 0) {
                close(fd);
                s_listen = -1;
                return false;
            }
            s_started = true;
            if (port_out) *port_out = port;
            return true;
        }
        close(fd);
    }
    return false;
}

void server_stop(void) {
    if (!s_started) return;
    s_run = false;
    pthread_join(s_thread, NULL);
    close(s_listen);
    s_listen = -1;
    s_started = false;
}
