/* The page reader on a normal computer, with every memory mistake caught.
 *   pages FILE WIDTH         what it made of it        pages fuzz COUNT FILE... */
#include "../../desktop/page.h"
void *malloc(size_t), *calloc(size_t, size_t), *aligned_alloc(size_t, size_t); void free(void *); int atoi(const char *);
typedef struct F F; F *fopen(const char *, const char *); size_t fread(void *, size_t, size_t, F *); int printf(const char *, ...);
struct settings settings; int gfx_scale = 1; struct theme T; u32 accent; static long pages_out;
void task_sleep(u64 n) { (void)n; }
void *kmalloc(size_t n) { return malloc(n); } void kfree(void *p) { free(p); }
void *pages_alloc(size_t n) { pages_out += n; return malloc(n * PAGE); } void pages_free(void *p, size_t n) { pages_out -= n; free(p); }
bool canvas_make(struct canvas *c, int w, int h, size_t *pages) { (void)c; (void)w; (void)h; (void)pages; return false; }
void canvas_free(struct canvas *c, size_t *pages) { (void)c; *pages = 0; } void d_wipe(struct canvas *c, u32 v) { (void)c; (void)v; }
int text_width(int f, const char *s, int n) { int k = 0; while (s[k] && (n < 0 || k < n)) k++; return k * (f == HUGE ? 20 : f == TITLE ? 11 : 7); }
int text_height(int f) { return f == HUGE ? 48 : f == TITLE ? 24 : 17; }
int ksnprintf(char *b, size_t n, const char *f, ...) { __builtin_va_list a; __builtin_va_start(a, f); int vsnprintf(char *, size_t, const char *, __builtin_va_list); int r = vsnprintf(b, n, f, a); __builtin_va_end(a); return r; }
void fetch_dummy(void) {} int task_spawn_protected(const char *n, void (*e)(int), int a) { (void)n; (void)e; (void)a; return -1; } volatile u64 ticks; bool key_cancel(void) { return false; } void error(const char *a, const char *b) { (void)a; (void)b; } void putc(char c) { (void)c; } void kprintf(const char *f, ...) { (void)f; }
const char *inet_up(void) { return "no"; } const char *inet_find(const char *n, u32 *i) { (void)n; (void)i; return "no"; } const char *tcp_open(u32 i, u16 p) { (void)i; (void)p; return "no"; } const char *tcp_send(const void *d, size_t n) { (void)d; (void)n; return "no"; } int tcp_read(void *o, size_t n) { (void)o; (void)n; return -1; } void tcp_close(void) {} void inet_rest(void) {} void tls_close(void) {} const char *tcp_error; volatile bool *inet_cancel; const char *tls_open(const char *h) { (void)h; return "no"; } const char *tls_send(const void *d, size_t n) { (void)d; (void)n; return "no"; } int tls_read(void *o, size_t n) { (void)o; (void)n; return -1; }
bool parse_int(const char *s, int *o) { *o = atoi(s); return true; }
void strlcpy(char *d, const char *s, size_t n) { size_t i = 0; for (; n && i + 1 < n && s[i]; i++) d[i] = s[i]; if (n) d[i] = 0; }
static char *load(const char *f, size_t *n) { static char t[1 << 22]; F *x = fopen(f, "rb"); *n = fread(t, 1, sizeof t, x); char *d = malloc(*n + 1); memcpy(d, t, *n); return d; }
static void check(struct page *p) {                 /* everything it points at must be there */
    for (int i = 0; i < p->item_n; i++) {
        struct item *t = &p->items[i];
        if (t->w < 0 || t->h < 0 || t->y < 0 || t->y > p->height + 100000) { printf("strange place: kind %d %d %d %d %d\n", t->kind, t->x, t->y, t->w, t->h); __builtin_trap(); }
        if (t->kind == K_TEXT && t->at + t->n >= p->text_n) __builtin_trap();
        if (t->kind == K_PICTURE && (int)t->at >= p->shot_n) __builtin_trap();
        if ((t->kind == K_FIELD || t->kind == K_BUTTON) && (t->link < 0 || t->link >= p->field_n)) __builtin_trap();
        if (t->kind == K_TEXT && t->link >= p->link_n) __builtin_trap();
    }
    for (int i = 0; i < p->link_n; i++) if (p->links[i] >= p->text_n) __builtin_trap();
    for (int i = 0; i < p->shot_n; i++) if (p->shots[i].url >= p->text_n) __builtin_trap();
    if (page_memory(p) > 13u << 20) __builtin_trap();
}
int main(int c, char **v) {
    size_t n;
    static struct page p;
    if (!strcmp(v[1], "fuzz")) {
        u32 r = 7; int all = 0;
        #define R ((r = r * 1664525 + 1013904223) >> 8)
        static const char *const bits[] = { "<table>", "<td>", "<tr>", "</table>", "</td>", "<li>", "<ul>", "</ul>", "<form>", "<input name=a>", "<img src=x width=9999999>", "<a href='//'>", "</a>", "<pre>", "&#xFFFFFFFF;", "&amp", "<!--", "-->", "<style>", "</style>", "a{color:rgb(1,2", "<td colspan=99>", "<div style='background:#fff;display:none'>", "<br/>", "<h1>", "\"", "'", "<", ">", "&", "\xE2\x80", "\xF0\x9F\x98\x80", "<button>x", "<title>", "<p", "<base href='x:'>", "<iframe src=a>" };
        for (int f = 3; f < c; f++) {
            char *d = load(v[f], &n);
            for (int i = 0; i < atoi(v[2]); i++) {
                size_t m = R % 5 ? n : R % n + 1, room = m + 4096;
                char *e = malloc(room);
                memcpy(e, d, m);
                for (int k = R % 40; k; k--) {
                    if (R % 2) e[R % m] = R;
                    else { const char *b = bits[R % (sizeof bits / sizeof *bits)]; size_t l = strlen(b), at = R % m; if (m + l < room) { memmove(e + at + l, e + at, m - at); memcpy(e + at, b, l); m += l; } }
                }
                char *x = malloc(m); memcpy(x, e, m); free(e);
                p.themed = R % 2; p.goal = R % 3 ? 0 : place_name("top");
                page_make(&p, x, m, "http://a.test/b/c?d", 100 + R % 1200, R % 9 == 0); check(&p);
                page_make(&p, x, m, "http://a.test/b/c?d", 100 + R % 1200, false); check(&p);
                page_rest(&p); if (p.text) { page_make(&p, x, m, "file:x", 300, false); check(&p); }
                page_drop(&p); free(x); all++;
                if (pages_out) { printf("lost %ld pages\n", pages_out); return 1; }
            }
            free(d);
        }
        printf("%d broken pages, no memory mistakes, nothing lost\n", all);
        return 0;
    }
    char *d = load(v[1], &n);
    page_make(&p, d, n, "http://a.test/", atoi(v[2]), false); check(&p);
    printf("%s: %d pieces, %d links, %d fields, %d pictures, %d high, %d scripts, %d blocked, needs engine: %d, %zu KB, %d words\n", p.title, p.item_n, p.link_n, p.field_n, p.shot_n, p.height, p.scripts, p.blocked, page_needs_engine(&p), page_memory(&p) / 1024, p.words);
    page_drop(&p); free(d);
    return 0;
}
