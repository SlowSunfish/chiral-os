/* The picture code on a normal computer, with every memory mistake caught.
 *   pictures FILE WIDTH > out.ppm     pictures fuzz COUNT FILE...    pictures squeeze FILE */
#include "../../desktop/ui.h"
void *malloc(size_t), *calloc(size_t, size_t); void free(void *); int atoi(const char *);
typedef struct F F; F *fopen(const char *, const char *); size_t fread(void *, size_t, size_t, F *), fwrite(const void *, size_t, size_t, F *); extern F *stdout; int printf(const char *, ...);
struct settings settings; int gfx_scale = 1;
void *kmalloc(size_t n) { return n && n < 1UL << 28 ? malloc(n) : NULL; }
void kfree(void *p) { free(p); }
void *pages_alloc(size_t n) { return malloc(n * PAGE); } void pages_free(void *p, size_t n) { (void)n; free(p); }
bool canvas_make(struct canvas *c, int w, int h, size_t *pages) { free(c->pixels); *pages = 1; *c = (struct canvas){ .pixels = calloc(w * h, 4), .width = w, .height = h, .pitch = w }; return true; }
void canvas_free(struct canvas *c, size_t *pages) { free(c->pixels); c->pixels = NULL; *pages = 0; }
void d_wipe(struct canvas *c, u32 v) { for (int i = 0; i < c->pitch * c->height; i++) c->pixels[i] = v; }
void task_sleep(u64 n) { (void)n; }
static u8 *load(const char *f, size_t *n) { static u8 t[1 << 23]; F *x = fopen(f, "rb"); *n = fread(t, 1, sizeof t, x); u8 *d = malloc(*n + 1); memcpy(d, t, *n); return d; }
int main(int c, char **v) {
    size_t n;
    struct picture p;
    if (!strcmp(v[1], "fuzz")) {
        u32 r = 1; int good = 0, all = 0;
        for (int f = 3; f < c; f++) {
            u8 *d = load(v[f], &n);
            for (int i = 0; i < atoi(v[2]); i++) {
                #define R ((r = r * 1664525 + 1013904223) >> 8)
                size_t m = R % 4 ? n : R % n + 1;
                u8 *e = malloc(m);
                memcpy(e, d, m);
                for (int k = R % 8 + 1; k; k--) e[R % 3 ? R % m : R % (m < 700 ? m : 700)] = R;
                if (picture_load(&p, e, m, 1 + R % 300)) { good++; picture_free(&p); }
                u8 *o = malloc(m + m / 8 + 64), *back = malloc(m);
                size_t s = squeeze(e, m, o, m + m / 8 + 64);
                if (!s || !unsqueeze(o, s, back, m) || memcmp(e, back, m)) { printf("squeeze is wrong\n"); return 1; }
                u8 *cut = malloc(s); memcpy(cut, o, s);
                for (int k = 0; k < 4; k++) cut[R % s] = R;
                unsqueeze(cut, s, back, m);
                free(cut); free(o); free(back); free(e); all++;
            }
            free(d);
        }
        printf("%d damaged files, %d still showed something, no memory mistakes\n", all, good);
        return 0;
    }
    u8 *d = load(v[c > 2 && !strcmp(v[1], "squeeze") ? 2 : 1], &n);
    if (!strcmp(v[1], "squeeze")) { u8 *o = malloc(2 * n + 64); printf("%d -> %d\n", (int)n, (int)squeeze(d, n, o, 2 * n)); return 0; }
    if (!picture_load(&p, d, n, atoi(v[2]))) { printf("ERROR %s\n", p.error); return 1; }
    printf("P6 %d %d 255\n", p.c.width, p.c.height);
    int fflush(F *); fflush(stdout);
    for (int i = 0; i < p.c.width * p.c.height; i++) { u32 q = p.c.pixels[i]; u8 b[3] = { q >> 16, q >> 8, q }; fwrite(b, 1, 3, stdout); }
    return 0;
}
