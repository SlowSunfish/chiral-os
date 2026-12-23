/* Asking for a page or a picture. Requests wait in line for one task, which
 * exists only while there is something to do. */
#include "net.h"

static struct fetch *volatile line[24];
static volatile bool working;
extern bool inflate_to(const u8 *data, size_t n, bool (*out)(void *ctx, const u8 *p, size_t n), void *ctx);

static char low(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static bool has(const char *s, const char *start) { for (; *start; s++, start++) if (low(*s) != low(*start)) return false; return true; }     /* big or small letters */

/* Where a link leads, seen from the page it is on. */
bool url_join(char *out, const char *base, const char *to) {
    char b[MAX_URL];
    strlcpy(b, base, MAX_URL);
    size_t scheme = 0, host, path;
    while (b[scheme] && b[scheme] != ':') scheme++;
    host = scheme;
    if (b[scheme] == ':') host = !strncmp(b + scheme, "://", 3) ? scheme + 3 : scheme + 1;
    path = host;
    while (b[path] && b[path] != '/' && b[path] != '?' && b[path] != '#') path++;
    if (host == scheme + 1) path = host;            /* chiral:start and file:x have no host */
    size_t c = 0;
    while ((to[c] >= 'a' && to[c] <= 'z') || (to[c] >= 'A' && to[c] <= 'Z') || (c && ((to[c] >= '0' && to[c] <= '9') || to[c] == '+' || to[c] == '-' || to[c] == '.'))) c++;
    if (c && to[c] == ':') { strlcpy(out, to, MAX_URL); return strlen(to) < MAX_URL; }
    size_t keep = path;
    if (to[0] == '/' && to[1] == '/') keep = scheme + 1;
    else if (to[0] == '/') keep = path;
    else if (to[0] == '#' || !to[0]) { keep = strlen(b); for (size_t i = 0; i < keep; i++) if (b[i] == '#') keep = i; }
    else if (to[0] == '?') { keep = path; while (b[keep] && b[keep] != '?' && b[keep] != '#') keep++; }
    else { size_t i = path; for (; b[i] && b[i] != '?' && b[i] != '#'; i++) if (b[i] == '/') keep = i + 1; if (keep == path && host != scheme + 1) { b[path] = '/'; keep = path + 1; } }
    if (keep + strlen(to) + 1 >= MAX_URL) return false;
    memcpy(out, b, keep); strlcpy(out + keep, to, MAX_URL - keep);
    if (host == scheme + 1) return true;
    char *p = out + path, *w = p, *r = p;           /* tidy up /./ and /../ */
    if (keep < path || *p != '/') return true;
    while (*r && *r != '?' && *r != '#') {
        if (has(r, "/../") || !strcmp(r, "/..")) { r += 3; while (w > p && *--w != '/') {} if (!*r) *w++ = '/'; }
        else if (has(r, "/./") || !strcmp(r, "/.")) { r += 2; if (!*r) *w++ = '/'; }
        else { *w++ = *r++; while (*r && *r != '/' && *r != '?' && *r != '#') *w++ = *r++; }
    }
    while (*r) *w++ = *r++;
    *w = 0;
    return true;
}
static bool make_room(struct fetch *f, size_t want) {
    if (want > MAX_FETCH) { strlcpy(f->error, "That page is too big for Chiral", sizeof f->error); return false; }
    if (want <= f->pages * PAGE) return true;
    size_t pages = (want + want / 2) / PAGE + 4;
    u8 *m = pages_alloc(pages);
    if (!m) { strlcpy(f->error, "Not enough memory", sizeof f->error); return false; }
    if (f->data) { memcpy(m, f->data, f->n); pages_free(f->data, f->pages); }
    f->data = m; f->pages = pages;
    return true;
}
static void drop(struct fetch *f) { if (f->data) pages_free(f->data, f->pages); f->data = NULL; f->pages = 0; f->n = 0; }

#ifdef __wasm__
/* In a web page, the real browser around us does the asking. It only lets us
 * read websites that say other pages may. */
__attribute__((import_module("env"), import_name("web_ask"))) int host_ask(const char *url, int n);
__attribute__((import_module("env"), import_name("web_state"))) int host_state(int id);      /* -2 not allowed, -1 working, else the size */
__attribute__((import_module("env"), import_name("web_take"))) int host_take(int id, void *data, char *type, char *url);    /* returns the status; ends it */
static void run(struct fetch *f) {
    int id = host_ask(f->url, strlen(f->url)), n;
    while ((n = host_state(id)) == -1 && !f->cancel) task_sleep(1);
    if (n < 0 || !make_room(f, n + 1)) {
        host_take(id, NULL, NULL, NULL);
        if (n == -2) strlcpy(f->error, "The browser that Chiral runs in does not allow reading this website", sizeof f->error);
        if (n == -1) strlcpy(f->error, "Stopped", sizeof f->error);
        return;
    }
    f->status = host_take(id, f->data, f->type, f->url);
    f->type[47] = 0; f->url[MAX_URL - 1] = 0;
    f->n = n;
    f->secure = has(f->url, "https:");
}
void inet_rest(void) {}
volatile bool *inet_cancel;
#else
struct gz { struct fetch *f; bool full; };
static bool gz_out(void *ctx, const u8 *p, size_t n) {
    struct gz *g = ctx;
    if (!make_room(g->f, g->f->n + n)) { g->full = true; return false; }
    memcpy(g->f->data + g->f->n, p, n); g->f->n += n;
    return true;
}
static void ungzip(struct fetch *f) {
    u8 *d = f->data; size_t pages = f->pages, n = f->n, at = 10;
    if (n < 18 || d[0] != 31 || d[1] != 139) return;
    int flags = d[3];
    if (flags & 4) at += 2 + (d[10] | d[11] << 8);
    for (int i = 8; i <= 16; i <<= 1) if (flags & i) { while (at < n && d[at]) at++; at++; }
    if (flags & 2) at += 2;
    f->data = NULL; f->pages = 0; f->n = 0;
    struct gz g = { f, false };
    if (at >= n || !inflate_to(d + at, n - at, gz_out, &g)) strlcpy(f->error, "The page arrived damaged", sizeof f->error);
    pages_free(d, pages);
}
static bool secure;
static const char *say(const void *d, size_t n) { return secure ? tls_send(d, n) : tcp_send(d, n); }
static int hear(void *d, size_t n) { return secure ? tls_read(d, n) : tcp_read(d, n); }
static char head[16384];
static size_t head_n, head_at;                      /* bytes that came along with the headers */
static int next(void *d, size_t n) {
    if (head_at < head_n) { size_t k = head_n - head_at < n ? head_n - head_at : n; memcpy(d, head + head_at, k); head_at += k; return k; }
    return hear(d, n);
}
static bool body(struct fetch *f, long want) {      /* want < 0: until it ends */
    while (want) {
        if (!make_room(f, f->n + 8192)) return false;
        size_t k = f->pages * PAGE - f->n;
        if (k > 65536) k = 65536;
        if (want > 0 && (long)k > want) k = want;
        int n = next(f->data + f->n, k);
        if (n < 0 || (!n && want > 0)) { strlcpy(f->error, n < 0 ? tcp_error : "The connection was cut off", sizeof f->error); return false; }
        if (!n) return true;
        f->n += n;
        if (want > 0) want -= n;
    }
    return true;
}
static const char *header(const char *name) {       /* its value, or NULL */
    size_t l = strlen(name);
    for (char *p = head; *p; ) {
        size_t i = 0;
        while (i < l && low(p[i]) == name[i]) i++;
        if (i == l && p[l] == ':') { p += l + 1; while (*p == ' ') p++; return p; }
        while (*p) p++;
        p++;
        if (p[0] == 0) break;
    }
    return NULL;
}
static const char *once(struct fetch *f, char *move) {      /* one question, one answer */
    char host[256], path[MAX_URL], port_text[8] = "";
    static char ask[MAX_URL + 512];
    secure = has(f->url, "https://");
    const char *p = f->url + (secure ? 8 : 7), *e;
    size_t n = 0, k = 0;
    if (!secure && !has(f->url, "http://")) return "Chiral cannot open that kind of address";
    while (*p && *p != '/' && *p != '?' && *p != '#' && *p != ':' && n < 255) { if (*p == '@' || *p <= ' ') return "That is not a web address"; host[n++] = low(*p++); }
    host[n] = 0;
    int port = secure ? 443 : 80;
    if (*p == ':') { p++; while (*p >= '0' && *p <= '9' && k < 6) port_text[k++] = *p++; port_text[k] = 0; if (!parse_int(port_text, &port) || port < 1 || port > 65535) return "That is not a web address"; }
    if (!n || (*p && *p != '/' && *p != '?' && *p != '#')) return "That is not a web address";
    n = 0;
    if (*p != '/') path[n++] = '/';
    for (; *p && *p != '#' && n < MAX_URL - 4; p++) { if ((u8)*p <= ' ' || (u8)*p > 126) { path[n++] = '%'; path[n++] = "0123456789ABCDEF"[(u8)*p >> 4]; path[n++] = "0123456789ABCDEF"[*p & 15]; } else path[n++] = *p; }
    path[n] = 0;
    u32 ip;
    if ((e = inet_up()) || (e = inet_find(host, &ip)) || (e = tcp_open(ip, port))) return e;
    if (secure && (e = tls_open(host))) return e;
    ksnprintf(ask, sizeof ask, "GET %s HTTP/1.1\r\nHost: %s%s%s\r\nUser-Agent: Mozilla/5.0 (compatible; ChiralOS/" OS_VERSION "; +https://github.com/SlowSunfish/chiral-os)\r\nAccept: text/html,image/png,image/jpeg,image/gif,text/plain;q=0.9,*/*;q=0.5\r\nAccept-Language: en\r\nAccept-Encoding: gzip\r\nConnection: close\r\n\r\n", path, host, k ? ":" : "", port_text);
    if ((e = say(ask, strlen(ask)))) return e;
    head_n = head_at = 0;
    size_t end = 0;
    for (;;) {
        for (size_t i = 0; i + 3 < head_n && !end; i++) if (!memcmp(head + i, "\r\n\r\n", 4)) end = i + 4;
        if (end > 12 && head[9] == '1' && head[11] != '1') { memmove(head, head + end, head_n -= end); end = 0; continue; }     /* only "wait, the answer is coming" */
        if (end) break;
        if (head_n >= sizeof head - 2) return "The website's answer makes no sense";
        int got = hear(head + head_n, sizeof head - 2 - head_n);
        if (got <= 0) return got < 0 ? tcp_error : "The website hung up without answering";
        head_n += got;
    }
    head_at = end;
    for (size_t i = 0; i < end; i++) if (head[i] == '\r' || head[i] == '\n') head[i] = 0;
    for (size_t r = 0, w = 0; r < end; r++) { if (head[r] || (w && head[w - 1])) head[w++] = head[r]; if (r + 1 == end) memset(head + w, 0, end - w); }     /* one 0 between lines */
    if (!has(head, "HTTP/1.") || !head[8]) return "The website's answer makes no sense";
    f->status = (head[9] - '0') * 100 + (head[10] - '0') * 10 + head[11] - '0';
    const char *v = header("content-type");
    strlcpy(f->type, v ? v : "", sizeof f->type);
    if (f->status >= 300 && f->status < 400 && (v = header("location"))) { if (strlen(v) >= MAX_URL) return "It sends us to an address that is too long"; strlcpy(move, v, MAX_URL); return NULL; }
    bool packed = (v = header("content-encoding")) && has(v, "gzip");
    if ((v = header("transfer-encoding")) && has(v, "chunked")) {
        for (;;) {                                  /* pieces, each with its size in front */
            u32 size = 0; char c = 0; int digits = 0;
            bool skip = false;
            for (;;) {
                if (next(&c, 1) != 1) return "The connection was cut off";
                if (c == '\n') { if (digits) break; continue; }
                int d = c >= '0' && c <= '9' ? c - '0' : low(c) >= 'a' && low(c) <= 'f' ? low(c) - 'a' + 10 : -1;
                if (d < 0 && c != '\r') skip = true;
                if (d >= 0 && !skip) { digits = 1; if (size >> 24) return "The website's answer makes no sense"; size = size << 4 | d; }
            }
            if (!size) break;
            if (!body(f, size)) return f->error;
        }
    } else {
        long size = -1;
        if ((v = header("content-length"))) { size = 0; for (; *v >= '0' && *v <= '9' && size < 1L << 40; v++) size = size * 10 + *v - '0'; }
        if (size > (long)MAX_FETCH) return "That page is too big for Chiral";
        if (!body(f, size)) return f->error;
    }
    if (packed) ungzip(f);
    return NULL;
}
static void run(struct fetch *f) {
    static char move[MAX_URL], to[MAX_URL];
    for (int hops = 0; hops < 8; hops++) {
        move[0] = 0;
        const char *e = once(f, move);
        tcp_close(); tls_close();
        if (f->cancel) e = "Stopped";
        if (e) { if (e != f->error) strlcpy(f->error, e, sizeof f->error); return; }
        f->secure = secure;
        if (!move[0]) return;
        drop(f);
        if (!url_join(to, f->url, move)) break;
        strlcpy(f->url, to, MAX_URL);
    }
    strlcpy(f->error, "This website keeps sending us somewhere else", sizeof f->error);
}
#endif

static void worker(int unused) {
    (void)unused;
again:
    for (int quiet = 0; quiet < HZ * 5; ) {
        u64 l = lock();
        struct fetch *f = line[0];
        if (f) { for (int i = 0; i < 23; i++) line[i] = line[i + 1]; line[23] = NULL; f->state = F_WORKING; }
        unlock(l);
        if (!f) { quiet++; task_sleep(1); continue; }
        quiet = 0;
        u64 began = ticks;
        inet_cancel = &f->cancel;
        run(f);
        inet_cancel = NULL;
        if (!f->error[0] && !make_room(f, f->n + 1)) {}
        if (f->error[0]) drop(f); else f->data[f->n] = 0;
        f->took = (ticks - began) * 1000 / HZ;
        f->state = f->error[0] ? F_FAILED : F_DONE;
    }
    inet_rest();
    u64 l = lock();
    bool more = line[0] != NULL;                    /* one that came in just now */
    if (!more) working = false;
    unlock(l);
    if (more) goto again;
}
void fetch_start(struct fetch *f, const char *url) {
    memset(f, 0, sizeof *f);
    strlcpy(f->url, url, MAX_URL);
    u64 l = lock();
    int i = 0;
    while (i < 24 && line[i]) i++;
    if (i < 24) { line[i] = f; f->state = F_WAITING; }
    bool need = i < 24 && !working;
    if (need) working = true;
    unlock(l);
    if (i == 24 || (need && task_spawn_protected("internet", worker, 0) < 0)) {
        l = lock(); if (i < 24) { line[i] = NULL; working = false; } unlock(l);
        strlcpy(f->error, "Too many things at once", sizeof f->error); f->state = F_FAILED;
    }
}
void fetch_free(struct fetch *f) {
    u64 l = lock();
    if (f->state == F_WAITING) { int w = 0; for (int i = 0; i < 24; i++) if (line[i] != f) line[w++] = line[i]; while (w < 24) line[w++] = NULL; f->state = F_IDLE; }
    unlock(l);
    f->cancel = true;
    while (f->state == F_WORKING) task_sleep(1);
    drop(f);
    f->state = F_IDLE;
}

static void cmd_fetch(char *a) {
    if (!*a) { error("fetch", "say an address, like example.com"); return; }
    struct fetch *f = kmalloc(sizeof *f);
    if (!f) { error("fetch", "not enough memory"); return; }
    char url[256];
    ksnprintf(url, sizeof url, "%s%s", has(a, "http") ? "" : "https://", a);
    fetch_start(f, url);
    while (f->state == F_WAITING || f->state == F_WORKING) { if (key_cancel()) f->cancel = true; task_sleep(1); }
    if (f->state == F_FAILED) error("fetch", f->error);
    else {
        kprintf("%d %s\n%lu bytes in %u.%02u s, %s\n", f->status, f->url, f->n, f->took / 1000, f->took / 10 % 100, f->secure ? "encrypted and checked" : "not encrypted");
        for (size_t i = 0; i < f->n && i < 400; i++) putc(f->data[i] == '\n' || (f->data[i] >= 32 && f->data[i] < 127) ? f->data[i] : ' ');
        putc('\n');
    }
    fetch_free(f);
    kfree(f);
}
COMMAND(fetch, "fetch ADDRESS", "get something from the internet", cmd_fetch);
