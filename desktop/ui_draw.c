/* Drawing with smooth edges. No floating point: the kernel never touches those
 * registers, so distances are worked out in whole 64ths of a pixel. */
#include "ui.h"

struct canvas *on;

static u32 root(u64 v) {                            /* whole square root */
    u64 r = 0, bit = 1UL << 40;
    while (bit > v) bit >>= 2;
    for (; bit; bit >>= 2) if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; } else r >>= 1;
    return r;
}
u32 mix(u32 a, u32 b, int part) {
    u32 rb = a & 0xFF00FF, g = a & 0xFF00;
    rb += (((b & 0xFF00FF) - rb) * (u32)part) >> 8;
    g += (((b & 0xFF00) - g) * (u32)part) >> 8;
    return (rb & 0xFF00FF) | (g & 0xFF00);
}
static inline void dot(u32 *p, u32 color, int alpha) { *p = alpha >= 256 ? color : mix(*p, color, alpha); }

/* How much of each pixel in a rounded corner is covered, 0-256. Kept for reuse. */
#define MAX_RADIUS 64
static const u16 *corner(int radius) {
    static struct { int radius; u16 *cover; u32 used; } kept[10];
    static u32 clock;
    int oldest = 0;
    for (int i = 0; i < 10; i++) {
        if (kept[i].cover && kept[i].radius == radius) { kept[i].used = ++clock; return kept[i].cover; }
        if (kept[i].used < kept[oldest].used) oldest = i;
    }
    if (!kept[oldest].cover) { kept[oldest].cover = kmalloc(MAX_RADIUS * MAX_RADIUS * 2); if (!kept[oldest].cover) panic("No memory for the desktop"); }
    kept[oldest].radius = radius; kept[oldest].used = ++clock;
    u16 *c = kept[oldest].cover;
    for (int y = 0; y < radius; y++) for (int x = 0; x < radius; x++) {     /* 0,0 is the outermost pixel */
        int dx = 2 * (radius - x) - 1, dy = 2 * (radius - y) - 1;
        int away = root((u64)(dx * dx + dy * dy) << 10);
        c[y * radius + x] = clamp(radius * 64 + 32 - away, 0, 64) * 4;
    }
    return c;
}
/* Coverage at a place in a rounded rectangle. */
static inline int covered(const u16 *c, int radius, int x, int y, int w, int h) {
    int cx = x < radius ? x : w - 1 - x, cy = y < radius ? y : h - 1 - y;
    return cx < radius && cy < radius ? c[cy * radius + cx] : 256;
}

void d_wipe(struct canvas *c, u32 color) { for (size_t i = 0; i < (size_t)c->pitch * c->height; i++) c->pixels[i] = color; }
void d_fill(struct rect r, u32 color, int alpha) { d_round(r, 0, color, alpha); }
void d_round(struct rect r, int radius, u32 color, int alpha) {
    if (alpha <= 0 || r.w <= 0 || r.h <= 0) return;
    radius = clamp(radius, 0, least(MAX_RADIUS, least(r.w, r.h) / 2));
    const u16 *c = radius ? corner(radius) : NULL;
    int x1 = most(r.x, on->left), x2 = least(r.x + r.w, on->right), y1 = most(r.y, on->top), y2 = least(r.y + r.h, on->bottom);
    for (int y = y1; y < y2; y++) {
        u32 *row = on->pixels + (size_t)y * on->pitch;
        bool plain = y >= r.y + radius && y < r.y + r.h - radius;
        for (int x = x1; x < x2; x++) {
            if (!plain && (x < r.x + radius || x >= r.x + r.w - radius)) {
                int a = covered(c, radius, x - r.x, y - r.y, r.w, r.h) * alpha >> 8;
                if (a) dot(&row[x], color, a);
            } else dot(&row[x], color, alpha);
        }
    }
}
void d_edge(struct rect r, int radius, u32 color, int alpha) {
    radius = clamp(radius, 1, least(MAX_RADIUS, least(r.w, r.h) / 2));
    if (alpha <= 0 || r.w < 2 || r.h < 2) return;
    int t = gfx_scale;
    d_fill((struct rect){ r.x + radius, r.y, r.w - 2 * radius, t }, color, alpha);
    d_fill((struct rect){ r.x + radius, r.y + r.h - t, r.w - 2 * radius, t }, color, alpha);
    d_fill((struct rect){ r.x, r.y + radius, t, r.h - 2 * radius }, color, alpha);
    d_fill((struct rect){ r.x + r.w - t, r.y + radius, t, r.h - 2 * radius }, color, alpha);
    const u16 *c = corner(radius);
    for (int i = 0; i < radius * radius; i++) {     /* the corners: covered, but not one step further in */
        int x = i % radius, y = i / radius;
        int inner = x >= t && y >= t ? c[(y - t) * radius + x - t] : 0, a = (c[i] - least(inner, c[i])) * alpha >> 8;
        if (!a) continue;
        int xs[2] = { r.x + x, r.x + r.w - 1 - x }, ys[2] = { r.y + y, r.y + r.h - 1 - y };
        for (int k = 0; k < 4; k++) {
            int px = xs[k & 1], py = ys[k >> 1];
            if (px >= on->left && px < on->right && py >= on->top && py < on->bottom) dot(&on->pixels[(size_t)py * on->pitch + px], color, a);
        }
    }
}
void d_line(int x1, int y1, int x2, int y2, int width, u32 color, int alpha) {
    long dx = x2 - x1, dy = y2 - y1, len = dx * dx + dy * dy;
    int half = width * 32, m = width / 2 + 2;
    for (int y = most(least(y1, y2) - m, on->top); y < least(most(y1, y2) + m, on->bottom); y++)
        for (int x = most(least(x1, x2) - m, on->left); x < least(most(x1, x2) + m, on->right); x++) {
            long px = (x - x1) * 64, py = (y - y1) * 64, along = len ? (px * dx + py * dy) / len : 0;   /* 0-64 */
            along = along < 0 ? 0 : along > 64 ? 64 : along;
            px -= dx * along; py -= dy * along;
            int a = clamp(half + 32 - (int)root(px * px + py * py), 0, 64) * 4 * alpha >> 8;
            if (a) dot(&on->pixels[(size_t)y * on->pitch + x], color, a);
        }
}
void d_shadow(struct rect r, int radius, int size, int alpha) {
    static struct { int radius, size; u8 *shade; } kept[4];
    static int next;
    int n = radius + size;
    if (settings.ui_light) alpha = alpha * 5 / 9;   /* on a light screen the same shadow looks like dirt */
    if (n > 128 || alpha <= 0) return;
    u8 *s = NULL;
    for (int i = 0; i < 4; i++) if (kept[i].shade && kept[i].radius == radius && kept[i].size == size) s = kept[i].shade;
    if (!s) {
        next = (next + 1) % 4;
        if (!kept[next].shade && !(kept[next].shade = kmalloc(128 * 128))) return;
        kept[next].radius = radius; kept[next].size = size;
        s = kept[next].shade;
        for (int i = 0; i < n * n; i++) {           /* fades with the cube of the distance */
            long x = i % n, y = i / n, t = (long)root((x * x + y * y) << 12) - radius * 64;
            t = t < 0 ? 0 : t > size * 64 ? size * 64 : t;
            t = 256 - t * 256 / (size * 64);
            s[i] = least(255, t * t * t >> 16);
        }
    }
    int x1 = r.x + radius, x2 = r.x + r.w - 1 - radius, y1 = r.y + radius, y2 = r.y + r.h - 1 - radius;
    for (int y = most(r.y - size, on->top); y < least(r.y + r.h + size, on->bottom); y++) {
        int dy = y < y1 ? y1 - y : y > y2 ? y - y2 : 0;
        u32 *row = on->pixels + (size_t)y * on->pitch;
        for (int x = most(r.x - size, on->left); x < least(r.x + r.w + size, on->right); x++) {
            if (dy == 0 && x == r.x + radius && y < r.y + r.h - S(12)) x = r.x + r.w - radius;     /* hidden under the window */
            if (x >= on->right) break;
            if (x > x1 && x < x2 && dy < n) {       /* along a straight side it is all the same */
                u32 keep = 256 - (s[dy * n] * alpha >> 8);
                int end = least(x2, least(r.x + r.w + size, on->right));
                if (keep < 256) for (; x < end; x++) row[x] = ((row[x] & 0xFF00FF) * keep >> 8 & 0xFF00FF) | ((row[x] & 0xFF00) * keep >> 8 & 0xFF00);
                x = end - 1;
                continue;
            }
            int dx = x < x1 ? x1 - x : x > x2 ? x - x2 : 0;
            if (dx < n && dy < n) dot(&row[x], 0, s[dy * n + dx] * alpha >> 8);
        }
    }
}
bool d_rough;
void d_image(const struct canvas *from, struct rect to, int radius, int alpha) {
    if (alpha <= 0 || to.w < 1 || to.h < 1 || !from->pixels) return;
    radius = clamp(radius, 0, least(MAX_RADIUS, least(to.w, to.h) / 2));
    const u16 *c = radius ? corner(radius) : NULL;
    bool same = to.w == from->width && to.h == from->height;
    int x1 = most(to.x, on->left), x2 = least(to.x + to.w, on->right), y1 = most(to.y, on->top), y2 = least(to.y + to.h, on->bottom);
    if (x1 >= x2) return;
    u32 xs = (u32)(((u64)(from->width - 1) << 16) / most(to.w - 1, 1)), ys = (u32)(((u64)(from->height - 1) << 16) / most(to.h - 1, 1));
    int many = xs < 0x18000 ? 1 : least((xs + 0xFFFF) >> 16, 4);
    for (int y = y1; y < y2; y++) {
        u32 *row = on->pixels + (size_t)y * on->pitch;
        bool plain = y >= to.y + radius && y < to.y + to.h - radius;
        const u32 *a, *b = NULL;
        u32 fy = 0;
        if (same) a = from->pixels + (size_t)(y - to.y) * from->pitch - to.x;
        else {
            u32 v = (y - to.y) * ys, line = v >> 16;
            fy = v >> 8 & 255;
            a = from->pixels + (size_t)line * from->pitch;
            b = line + 1 < (u32)from->height ? a + from->pitch : a;
        }
        if (same && alpha >= 256) {                 /* all but the corners in one go */
            int e = plain ? 0 : radius, m1 = most(x1, to.x + e), m2 = least(x2, to.x + to.w - e);
            if (m2 > m1) memcpy(row + m1, a + m1, (m2 - m1) * 4);
            for (int x = x1; x < x2; x++) { if (x == m1 && m2 > m1) { x = m2; if (x >= x2) break; } int k = covered(c, radius, x - to.x, y - to.y, to.w, to.h); if (k) dot(&row[x], a[x], k); }
            continue;
        }
        if (!same && d_rough && plain && alpha >= 256) {
            u32 u = (x1 - to.x) * xs;
            for (int x = x1; x < x2; x++, u += xs) row[x] = a[u >> 16];
            continue;
        }
        for (int x = x1; x < x2; x++) {
            u32 v;
            if (same) v = a[x];
            else if (many > 1 && !d_rough) {                    /* much smaller: average, so that text stays text */
                u32 r = 0, g = 0, h = 0, u = (x - to.x) * xs, w = (y - to.y) * ys;
                for (int m = 0; m < many; m++) for (int n = 0; n < many; n++) {
                    u32 px = (u + n * xs / many) >> 16, py = (w + m * ys / many) >> 16;
                    u32 q = from->pixels[(size_t)least(py, from->height - 1) * from->pitch + least(px, from->width - 1)];
                    r += q >> 16 & 255; g += q >> 8 & 255; h += q & 255;
                }
                v = RGB(r / (many * many), g / (many * many), h / (many * many));
            } else {
                u32 u = (x - to.x) * xs, i = u >> 16;
                if (d_rough) v = a[i]; else {
                u32 fx = u >> 8 & 255, j = i + 1 < (u32)from->width ? i + 1 : i;
                v = mix(mix(a[i], a[j], fx), mix(b[i], b[j], fx), fy);
                }
            }
            int k = plain ? alpha : covered(c, radius, x - to.x, y - to.y, to.w, to.h) * alpha >> 8;
            if (k) dot(&row[x], v, k);
        }
    }
}

/* --- Text ------------------------------------------------------------------- */
static const struct font *face(int font) { return font == 4 ? &fonts[1][TITLE] : &fonts[gfx_scale - 1][font]; }
static const struct glyph *glyph(int font, u8 ch) { return &face(font)->glyphs[(ch < 32 || ch > 126 ? '?' : ch) - 32]; }
int text_width(int font, const char *s, int n) {
    int w = 0;
    for (int i = 0; s[i] && i != n; i++) w += glyph(font, s[i])->advance;
    return (w + 15) / 16;
}
int text_height(int font) { return face(font)->up + face(font)->down; }
int d_text(int font, int x, int y, const char *s, u32 color, int alpha) {
    const struct font *f = face(font);
    int pen = x * 16;
    y += f->up;
    for (; *s; s++) {
        const struct glyph *g = glyph(font, *s);
        int gx = (pen + 8) / 16 + g->x, gy = y + g->y;
        pen += g->advance;
        if (gx >= on->right || gx + g->w <= on->left || gy >= on->bottom || gy + g->h <= on->top) continue;
        const u8 *d = f->data + g->at;
        for (int r = 0; r < g->h; r++) {
            if (gy + r < on->top || gy + r >= on->bottom) continue;
            u32 *row = on->pixels + (size_t)(gy + r) * on->pitch;
            for (int c = 0; c < g->w; c++) {
                int i = r * g->w + c, v = i & 1 ? d[i >> 1] & 15 : d[i >> 1] >> 4;
                if (v && gx + c >= on->left && gx + c < on->right) dot(&row[gx + c], color, (v * 273 >> 4) * alpha >> 8);
            }
        }
    }
    return pen / 16;
}
int d_text_fit(int font, int x, int y, int width, const char *s, u32 color, int alpha) {
    if (text_width(font, s, -1) <= width) return d_text(font, x, y, s, color, alpha);
    char t[64];
    int n = 0;
    while (s[n] && n < 60 && text_width(font, s, n + 1) + text_width(font, "...", -1) <= width) { t[n] = s[n]; n++; }
    strlcpy(t + n, "...", 4);
    return d_text(font, x, y, t, color, alpha);
}
int d_text_mid(int font, struct rect r, const char *s, u32 color, int alpha) {
    return d_text(font, r.x + (r.w - text_width(font, s, -1)) / 2, r.y + (r.h - text_height(font)) / 2, s, color, alpha);
}

bool canvas_make(struct canvas *c, int w, int h, size_t *pages) {
    size_t need = ((size_t)w * h * 4 + PAGE - 1) / PAGE;
    if (!c->pixels || need > *pages || need + 64 < *pages) {
        u32 *m = pages_alloc(need);
        if (!m) return false;
        canvas_free(c, pages);
        c->pixels = m; *pages = need;
    }
    *c = (struct canvas){ .pixels = c->pixels, .width = w, .height = h, .pitch = w, .right = w, .bottom = h };
    return true;
}
void canvas_free(struct canvas *c, size_t *pages) { if (c->pixels) pages_free(c->pixels, *pages); c->pixels = NULL; *pages = 0; }

/* --- Frosted glass ---------------------------------------------------------- */
#define G 4                                         /* blur a picture 4 times smaller: 16 times less work */
static void blur_line(u32 *p, int n, int step, u32 *tmp) {
    enum { R = 4 };
    u32 r = 0, g = 0, b = 0;
    for (int i = 0; i < n; i++) tmp[i] = p[i * step];
    #define AT(i) tmp[clamp(i, 0, n - 1)]
    for (int i = -R; i <= R; i++) { u32 v = AT(i); r += v >> 16 & 255; g += v >> 8 & 255; b += v & 255; }
    for (int i = 0; i < n; i++) {
        p[i * step] = RGB(r / (2 * R + 1), g / (2 * R + 1), b / (2 * R + 1));
        u32 in = AT(i + R + 1), out = AT(i - R);
        r += (in >> 16 & 255) - (out >> 16 & 255); g += (in >> 8 & 255) - (out >> 8 & 255); b += (in & 255) - (out & 255);
    }
}
void glass_capture(struct glass *g, struct rect r) {
    int w = (r.w + G - 1) / G + 1, h = (r.h + G - 1) / G + 1;
    size_t need = ((size_t)w * h * 4 + PAGE - 1) / PAGE;
    if (need > g->pages) {
        if (g->low) pages_free(g->low, g->pages);
        g->low = pages_alloc(need);
        g->pages = g->low ? need : 0;
        if (!g->low) return;
    }
    g->w = w; g->h = h; g->r = r; g->valid = true;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        u32 cr = 0, cg = 0, cb = 0;
        for (int i = 0; i < 4; i++) {               /* 4 samples are plenty before a blur */
            int px = clamp(r.x + x * G + (i & 1) * 2, 0, on->width - 1), py = clamp(r.y + y * G + (i >> 1) * 2, 0, on->height - 1);
            u32 v = on->pixels[(size_t)py * on->pitch + px];
            cr += v >> 16 & 255; cg += v >> 8 & 255; cb += v & 255;
        }
        g->low[y * w + x] = RGB(cr / 4, cg / 4, cb / 4);
    }
    static u32 tmp[1200];
    if (w > 1200 || h > 1200) return;
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < h; y++) blur_line(g->low + y * w, w, 1, tmp);
        for (int x = 0; x < w; x++) blur_line(g->low + x, h, w, tmp);
    }
}
void d_glass(struct glass *g, struct rect r, int radius, u32 tint, int part, int alpha) {
    if (!g || !g->valid || !g->low) { d_round(r, radius, tint, alpha * 250 >> 8); return; }
    radius = clamp(radius, 0, least(MAX_RADIUS, least(r.w, r.h) / 2));
    const u16 *c = radius ? corner(radius) : NULL;
    for (int y = most(r.y, on->top); y < least(r.y + r.h, on->bottom); y++) {
        int ly = clamp((y - g->r.y) * 256 / G, 0, (g->h - 1) * 256 - 1), fy = ly & 255;
        const u32 *a = g->low + (ly >> 8) * g->w, *b = a + g->w;
        u32 *row = on->pixels + (size_t)y * on->pitch;
        bool plain = y >= r.y + radius && y < r.y + r.h - radius;
        for (int x = most(r.x, on->left); x < least(r.x + r.w, on->right); x++) {
            int lx = clamp((x - g->r.x) * 256 / G, 0, (g->w - 1) * 256 - 1), i = lx >> 8, fx = lx & 255;
            u32 v = mix(mix(mix(a[i], a[i + 1], fx), mix(b[i], b[i + 1], fx), fy), tint, part);
            dot(&row[x], v, plain ? alpha : covered(c, radius, x - r.x, y - r.y, r.w, r.h) * alpha >> 8);
        }
    }
}

/* --- Colors ----------------------------------------------------------------- */
struct theme T;
u32 accent;
const u32 accents[5] = { RGB(0x4C, 0x7D, 0xFF), RGB(0x12, 0xA5, 0xA8), RGB(0x9A, 0x5C, 0xF0), RGB(0xE8, 0x5D, 0x8A), RGB(0xE0, 0x82, 0x2E) };
void theme_load(void) {
    static const struct theme dark = {
        .window = RGB(0x1D, 0x20, 0x2B), .bar = RGB(0x25, 0x29, 0x36), .card = RGB(0x29, 0x2D, 0x3B), .field = RGB(0x33, 0x38, 0x49),
        .text = RGB(0xEE, 0xF0, 0xF6), .dim = RGB(0x9A, 0xA3, 0xB8), .line = RGB(0x3B, 0x41, 0x54), .glass = RGB(0x20, 0x24, 0x32),
        .wall_top = RGB(0x12, 0x16, 0x33), .wall_bottom = RGB(0x0B, 0x0F, 0x1F), .wall_a = RGB(0x4B, 0x3B, 0xB8), .wall_b = RGB(0x12, 0x8C, 0x9E) };
    static const struct theme light = {
        .window = RGB(0xFC, 0xFC, 0xFE), .bar = RGB(0xF1, 0xF2, 0xF7), .card = RGB(0xF2, 0xF3, 0xF8), .field = RGB(0xE4, 0xE7, 0xEF),
        .text = RGB(0x1A, 0x1D, 0x28), .dim = RGB(0x62, 0x6A, 0x7E), .line = RGB(0xD9, 0xDD, 0xE7), .glass = RGB(0xF8, 0xF9, 0xFD),
        .wall_top = RGB(0xCF, 0xDC, 0xF8), .wall_bottom = RGB(0xF3, 0xE9, 0xF4), .wall_a = RGB(0xB3, 0xA2, 0xF5), .wall_b = RGB(0x8F, 0xD9, 0xDC) };
    T = settings.ui_light ? light : dark;
    if (settings.ui_contrast) {                     /* for eyes that need it: nothing in between */
        u32 paper = settings.ui_light ? 0xFFFFFF : 0, ink = settings.ui_light ? 0 : 0xFFFFFF;
        T.window = T.bar = T.glass = paper; T.card = T.field = mix(paper, ink, 30);
        T.text = ink; T.dim = mix(ink, paper, 40); T.line = mix(ink, paper, 90);
    }
    /* The wallpaper follows the day: rose in the morning, clear at noon, pink and blue at dusk. */
    int hour = clock_read().hour;
    if (hour >= 6 && hour < 11) T.wall_a = mix(T.wall_a, RGB(0xE0, 0x6A, 0x9A), 90);
    else if (hour >= 11 && hour < 17) T.wall_a = mix(T.wall_a, RGB(0x3F, 0x8C, 0xF0), 90);
    else if (hour >= 17 && hour < 21) { T.wall_a = mix(T.wall_a, RGB(0xE0, 0x5A, 0x7C), 90); T.wall_b = mix(T.wall_b, RGB(0x3A, 0x5C, 0xD8), 110); }
    accent = accents[settings.ui_accent % 5];
}

/* --- Wallpaper: everything on the left is mirrored on the right ------------- */
static int glow(int x, int y, int cx, int cy, int size) {      /* 0-256, soft */
    long dx = x - cx, dy = y - cy, d = (dx * dx + dy * dy) * 256 / ((long)size * size);
    return d >= 256 ? 0 : (int)((256 - d) * (256 - d) >> 8);
}
void wallpaper_make(struct canvas *c) {
    int w = c->width, h = c->height, big = most(w, h);
    enum { B = 8 };                                 /* work out every 8th pixel, blend between */
    int cols = w / B + 2;
    u32 *line = kmalloc(cols * 2 * 4);
    if (!line) return;
    for (int by = 0; by * B < h; by++) {
        for (int k = 0; k < 2; k++) for (int i = 0; i < cols; i++) {
            int y = (by + k) * B, x = i * B, m = x < w / 2 ? x : w - x;
            u32 v = mix(T.wall_top, T.wall_bottom, clamp(y * 256 / h, 0, 256));
            v = mix(v, T.wall_a, glow(m, y, w / 6, h / 4, big * 45 / 100) * 200 >> 8);
            v = mix(v, T.wall_b, glow(m, y, w * 38 / 100, h * 9 / 10, big * 40 / 100) * 190 >> 8);
            v = mix(v, accent, glow(m, y, w / 2, h / 2, big * 26 / 100) * 70 >> 8);
            line[k * cols + i] = v;
        }
        for (int y = by * B; y < least(h, by * B + B); y++) for (int x = 0; x < w; x++) {
            int i = x / B, fx = x % B * 256 / B, fy = y % B * 256 / B;
            u32 a = mix(line[i], line[i + 1], fx), b = mix(line[cols + i], line[cols + i + 1], fx), v = 0;
            int noise = (x * 7 + y * 13 + (x ^ y) * 5) & 255;       /* hides the steps between close colors */
            for (int s = 0; s < 24; s += 8) v |= (((a >> s & 255) * (256 - fy) + (b >> s & 255) * fy + noise) >> 8) << s;
            c->pixels[(size_t)y * c->pitch + x] = v;
        }
    }
    kfree(line);
}

/* --- Icons: one grid, one line width, one corner ---------------------------- */
struct canvas icons[ICONS];
static void tile(u32 top, u32 bottom) {
    for (int y = 0; y < ICON_SIZE; y++) d_fill((struct rect){ 0, y, ICON_SIZE, 1 }, mix(top, bottom, y * 256 / ICON_SIZE), 256);
}
#define LINE(a, b, c, d) d_line(S(a), S(b), S(c), S(d), S(3), 0xFFFFFF, 256)
#define BOX(x, y, w, h, r, color, alpha) d_round((struct rect){ S(x), S(y), S(w), S(h) }, S(r), color, alpha)
void icons_make(void) {
    static size_t pages[ICONS];
    struct canvas *old = on;
    for (int i = 0; i < ICONS; i++) {
        if (!canvas_make(&icons[i], ICON_SIZE, ICON_SIZE, &pages[i])) continue;
        on = &icons[i];
        switch (i) {
        case I_FILES:
            tile(RGB(0x5B, 0xA8, 0xFF), RGB(0x2F, 0x6B, 0xF2));
            BOX(12, 16, 16, 12, 4, 0xFFFFFF, 170); BOX(12, 20, 32, 22, 4, 0xFFFFFF, 256);
            BOX(12, 26, 32, 1, 0, RGB(0x2F, 0x6B, 0xF2), 70);
            break;
        case I_NOTES:
            tile(RGB(0xFF, 0xD2, 0x5E), RGB(0xF7, 0xA2, 0x2B));
            BOX(14, 11, 28, 34, 4, 0xFFFFFF, 256);
            for (int k = 0; k < 4; k++) BOX(19, 18 + k * 6, k == 3 ? 10 : 18, 2, 1, RGB(0xC9, 0x8A, 0x2A), 200);
            break;
        case I_TERMINAL:
            tile(RGB(0x3A, 0x40, 0x54), RGB(0x17, 0x1A, 0x24));
            LINE(16, 20, 24, 28); LINE(24, 28, 16, 36); LINE(29, 37, 40, 37);
            break;
        case I_MONITOR:
            tile(RGB(0x3F, 0xD9, 0x9A), RGB(0x12, 0x9A, 0x7E));
            LINE(10, 30, 18, 30); LINE(18, 30, 24, 17); LINE(24, 17, 31, 40); LINE(31, 40, 36, 28); LINE(36, 28, 46, 28);
            break;
        case I_SETTINGS:
            tile(RGB(0x9A, 0xA5, 0xBC), RGB(0x5E, 0x69, 0x82));
            for (int k = 0; k < 3; k++) {
                static const u8 knob[3] = { 34, 20, 30 };
                LINE(13, 18 + k * 10, 43, 18 + k * 10); BOX(knob[k] - 5, 13 + k * 10, 10, 10, 5, 0xFFFFFF, 256);
                BOX(knob[k] - 2, 16 + k * 10, 4, 4, 2, RGB(0x5E, 0x69, 0x82), 256);
            }
            break;
        case I_TRASH:
            tile(RGB(0xF4, 0xF6, 0xFB), RGB(0xC9, 0xD0, 0xDE));
            BOX(17, 20, 22, 24, 5, RGB(0x7A, 0x86, 0x9E), 256); BOX(17, 20, 22, 6, 0, RGB(0x7A, 0x86, 0x9E), 256);
            BOX(13, 15, 30, 4, 2, RGB(0x5E, 0x69, 0x82), 256); BOX(23, 11, 10, 6, 2, RGB(0x5E, 0x69, 0x82), 256);
            for (int k = 0; k < 3; k++) BOX(22 + k * 5, 26, 2, 13, 1, 0xFFFFFF, 220);
            break;
        case I_BROWSER:                             /* a globe */
            tile(RGB(0x4F, 0xC3, 0xF0), RGB(0x2B, 0x5F, 0xE0));
            BOX(12, 12, 32, 32, 16, 0xFFFFFF, 256); BOX(15, 15, 26, 26, 13, RGB(0x3C, 0x8C, 0xE8), 256);
            BOX(21, 12, 14, 32, 7, 0xFFFFFF, 256); BOX(24, 14, 8, 28, 4, RGB(0x3C, 0x8C, 0xE8), 256);
            BOX(13, 26, 30, 3, 0, 0xFFFFFF, 256); BOX(26, 13, 3, 30, 0, 0xFFFFFF, 256);
            break;
        case I_WELCOME:
            tile(RGB(0x6A, 0x5C, 0xF2), RGB(0x1B, 0xA0, 0xB0));
            for (int side = -1; side <= 1; side += 2) {
                #define M(n) (28 + side * (n))
                LINE(M(12), 28, M(12), 17); LINE(M(12), 28, M(5), 36); LINE(M(12), 28, M(17), 38);
                BOX(M(12) - 4, 24, 8, 8, 4, 0xFFFFFF, 256); BOX(M(12) - 3, 13, 6, 6, 3, 0xFFFFFF, 256);
                BOX(M(5) - 3, 33, 6, 6, 3, 0xFFFFFF, 256); BOX(M(17) - 3, 36, 6, 6, 3, 0xFFFFFF, 256);
            }
            break;
        }
    }
    on = old;
}
void d_page(struct rect r, const char *name, int alpha) {
    size_t n = strlen(name);
    bool driver = n > 4 && !strcmp(name + n - 4, ".drv");
    d_shadow((struct rect){ r.x, r.y + S(1), r.w, r.h }, S(5), S(6), alpha * 70 >> 8);
    d_round(r, r.w / 8, settings.ui_light ? 0xFFFFFF : RGB(0xF3, 0xF5, 0xFA), alpha);
    d_edge(r, r.w / 8, RGB(0xC5, 0xCC, 0xDA), alpha);
    int x = r.x + r.w / 5, w = r.w * 3 / 5, step = most(r.h / 8, 3);
    if (driver) {                                   /* a chip */
        d_round((struct rect){ x, r.y + r.h / 2 - w / 2, w, w }, w / 5, RGB(0x8A, 0x94, 0xAC), alpha);
        d_round((struct rect){ x + w / 4, r.y + r.h / 2 - w / 4, w / 2, w / 2 }, w / 10, RGB(0xF3, 0xF5, 0xFA), alpha);
    } else for (int i = 0; i < 5; i++) d_round((struct rect){ x, r.y + r.h / 5 + i * step, i == 4 ? w / 2 : w, most(step / 3, 1) }, 0, i ? RGB(0xB4, 0xBD, 0xCE) : accent, alpha);
}

/* --- The pointer ------------------------------------------------------------- */
#define PW 14
#define PH 20
static u8 pointer_edge[PW * 2 * PH * 2], pointer_fill[PW * 2 * PH * 2];
static bool in_arrow(int x, int y, int grow) {      /* in 16ths of a point */
    static const short shape[7][2] = { { 24, 24 }, { 24, 240 }, { 74, 194 }, { 108, 270 }, { 142, 255 }, { 108, 182 }, { 176, 180 } };
    bool in = false;
    for (int i = 0, j = 6; i < 7; j = i++) {
        int x1 = shape[i][0], y1 = shape[i][1], x2 = shape[j][0], y2 = shape[j][1];
        if ((y1 > y) != (y2 > y) && (long)(x - x1) * (y2 - y1) * (y2 > y1 ? 1 : -1) < (long)(x2 - x1) * (y - y1) * (y2 > y1 ? 1 : -1)) in = !in;
        long dx = x2 - x1, dy = y2 - y1, len = dx * dx + dy * dy, t = (x - x1) * dx + (y - y1) * dy;
        t = t < 0 ? 0 : t > len ? len : t;
        long ex = (x - x1) * len - dx * t, ey = (y - y1) * len - dy * t;
        if (grow && ex / len * (ex / len) + ey / len * (ey / len) <= grow * grow) return true;
    }
    return in;
}
void pointer_make(void) {
    for (int i = 0; i < S(PW) * S(PH); i++) {
        int edge = 0, fill = 0;
        for (int k = 0; k < 16; k++) {
            int x = (i % S(PW) * 16 + k % 4 * 4 + 2) / gfx_scale, y = (i / S(PW) * 16 + k / 4 * 4 + 2) / gfx_scale;
            edge += in_arrow(x, y, 19); fill += in_arrow(x, y, 0);
        }
        pointer_edge[i] = edge * 255 / 16; pointer_fill[i] = fill * 255 / 16;
    }
}
void d_pointer(int px, int py) {
    for (int i = 0; i < S(PW) * S(PH); i++) {
        int x = px - S(1) + i % S(PW), y = py - S(1) + i / S(PW);
        if (!pointer_edge[i] || x < on->left || x >= on->right || y < on->top || y >= on->bottom) continue;
        u32 *p = &on->pixels[(size_t)y * on->pitch + x];
        *p = mix(mix(*p, 0xFFFFFF, pointer_edge[i] + 1), RGB(0x14, 0x16, 0x1E), pointer_fill[i] ? pointer_fill[i] + 1 : 0);
    }
}
