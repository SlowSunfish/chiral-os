#include "gfx.h"

struct canvas gfx_screen;
int gfx_scale = 1;
bool gfx_on;
static int cursor_row = -1, cursor_col;

/* The 16 text colors, a little softer than a PC's own. */
const u32 palette[16] = { 0x10121A, 0x2A4FC7, 0x2FA36B, 0x2BA3B5, 0xC2384A, 0x9A4BB0, 0xB07B34, 0xB9C0CC,
                          0x5B6474, 0x6C93FF, 0x63E39B, 0x5FE6F2, 0xFF7080, 0xE48BF5, 0xFFD866, 0xFFFFFF };

void gfx_clip(struct canvas *c, int x, int y, int w, int h) {
    c->left = x < 0 ? 0 : x;
    c->top = y < 0 ? 0 : y;
    c->right = x + w > c->width ? c->width : x + w;
    c->bottom = y + h > c->height ? c->height : y + h;
}
static u32 tone(const struct canvas *c, u32 v) {
    return c->swapped ? (v & 0xFF00FF00) | (v >> 16 & 0xFF) | (v & 0xFF) << 16 : v;
}
void gfx_fill(struct canvas *c, int x, int y, int w, int h, u32 color) {
    int right = x + w < c->right ? x + w : c->right, bottom = y + h < c->bottom ? y + h : c->bottom;
    if (x < c->left) x = c->left;
    if (y < c->top) y = c->top;
    color = tone(c, color);
    for (; y < bottom; y++)
        for (u32 *p = c->pixels + (size_t)y * c->pitch + x, *end = p + (right > x ? right - x : 0); p < end; p++) *p = color;
}

static void blocks(struct canvas *c, int x, int y, u8 ch, u32 ink, u32 paper) {
    int w = FONT_W, h = FONT_H;
    switch (ch) {
    case 0xDB: gfx_fill(c, x, y, w, h, ink); return;
    case 0xDC: gfx_fill(c, x, y, w, h / 2, paper); gfx_fill(c, x, y + h / 2, w, h / 2, ink); return;
    case 0xDF: gfx_fill(c, x, y, w, h / 2, ink); gfx_fill(c, x, y + h / 2, w, h / 2, paper); return;
    }
    int part = (ch - 0xAF) * 64;                /* light, medium and dark shade: mix the colors */
    u32 mixed = 0;
    for (int s = 0; s < 24; s += 8) mixed |= ((ink >> s & 255) * part + (paper >> s & 255) * (256 - part)) >> 8 << s;
    gfx_fill(c, x, y, w, h, mixed);
}
void gfx_char(struct canvas *c, int x, int y, u8 ch, u32 ink, u32 paper) {
    int w = FONT_W, h = FONT_H;
    if (x >= c->right || y >= c->bottom || x + w <= c->left || y + h <= c->top) return;
    if ((ch >= 0xB0 && ch <= 0xB2) || ch == 0xDB || ch == 0xDC || ch == 0xDF) { blocks(c, x, y, ch, ink, paper); return; }
    if (ch < 32 || ch > 126) ch = '?';
    bool solid = paper != NO_PAPER;
    ink = tone(c, ink); paper = tone(c, paper);
    int from = c->left > x ? c->left - x : 0, to = c->right < x + w ? c->right - x : w;
    for (int row = 0; row < h; row++) {
        if (y + row < c->top || y + row >= c->bottom) continue;
        u32 bits = gfx_scale == 1 ? font_small[ch - 32][row] : font_large[ch - 32][row];
        u32 *p = c->pixels + (size_t)(y + row) * c->pitch + x;
        for (int i = from; i < to; i++) {
            if (bits >> (w - 1 - i) & 1) p[i] = ink;
            else if (solid) p[i] = paper;
        }
    }
}
void gfx_text(struct canvas *c, int x, int y, const char *s, u32 ink, u32 paper) {
    for (; *s; s++, x += FONT_W) gfx_char(c, x, y, *s, ink, paper);
}

void gfx_cell(struct canvas *c, int x, int y, int row, int col) {
    u16 v = screen_cells[row * COLS + col];
    x += col * FONT_W;
    y += row * FONT_H;
    gfx_char(c, x, y, v & 0xFF, palette[v >> 8 & 15], palette[v >> 12]);
    if (row == cursor_row && col == cursor_col) gfx_fill(c, x, y + FONT_H - 3 * gfx_scale, FONT_W, 2 * gfx_scale, palette[WHITE]);
}

/* --- Text over the whole screen ------------------------------------------- */
static void draw_direct(int row, int col) {
    gfx_cell(&gfx_screen, (gfx_screen.width - COLS * FONT_W) / 2, (gfx_screen.height - ROWS * FONT_H) / 2, row, col);
}
void (*gfx_cell_hook)(int row, int col);
void gfx_cell_changed(int row, int col) { (gfx_cell_hook ? gfx_cell_hook : draw_direct)(row, col); }
void gfx_cursor(int row, int col, bool visible) {
    int old_row = cursor_row, old_col = cursor_col;
    cursor_row = visible && row < ROWS && col < COLS ? row : -1;
    cursor_col = col;
    if (old_row >= 0) gfx_cell_changed(old_row, old_col);
    if (cursor_row >= 0) gfx_cell_changed(cursor_row, cursor_col);
}
void gfx_show_text(void) {
    gfx_cell_hook = NULL;
    gfx_clip(&gfx_screen, 0, 0, gfx_screen.width, gfx_screen.height);
    gfx_fill(&gfx_screen, 0, 0, gfx_screen.width, gfx_screen.height, palette[screen_cells[0] >> 12]);
    for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) draw_direct(r, c);
}
bool gfx_start(void) {
    if (gfx_on) return true;
    struct screen_info s;
    if (!arch_framebuffer(&s) || s.width < COLS * 8 || s.height < ROWS * 16) return false;
    gfx_screen = (struct canvas){ .pixels = s.pixels, .width = s.width, .height = s.height, .pitch = s.pitch, .swapped = s.swapped };
    gfx_scale = s.width >= 1800 && s.height >= 1000 ? 2 : 1;
    gfx_on = true;
    gfx_show_text();
    return true;
}

/* Stand-ins, for when the desktop is left out of the build. */
__attribute__((weak)) void desktop_start(void) {}
__attribute__((weak)) void pointer_moved(int dx, int dy, int buttons) { (void)dx; (void)dy; (void)buttons; }
__attribute__((weak)) void pointer_at(int x, int y, int buttons) { (void)x; (void)y; (void)buttons; }
__attribute__((weak)) void pointer_wheel(int notches) { (void)notches; }
__attribute__((weak)) bool desktop_key(int key, bool down) { (void)key; (void)down; return false; }
__attribute__((weak)) bool desktop_char(int key) { (void)key; return false; }
