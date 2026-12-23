/* Drawing. A canvas is a picture in memory, or the screen itself. */
#pragma once
#include "kernel.h"

struct canvas {
    u32 *pixels;                                /* 0x00RRGGBB */
    int width, height, pitch;                   /* pitch: pixels from one row to the next */
    int left, top, right, bottom;               /* only this part is drawn on */
    bool swapped;                               /* this screen wants red and blue exchanged */
};
#define RGB(r, g, b) ((u32)((r) << 16 | (g) << 8 | (b)))
extern const u8  font_small[95][16];            /* 8x16 */
extern const u16 font_large[95][32];            /* 16x32 */
extern const u32 palette[16];

extern struct canvas gfx_screen;                /* the real screen */
extern int gfx_scale;                           /* 1, or 2 on screens with tiny pixels */
#define FONT_W (8 * gfx_scale)
#define FONT_H (16 * gfx_scale)

bool gfx_start(void);                           /* false: this computer has only text */
extern bool gfx_on;
void gfx_clip(struct canvas *c, int x, int y, int w, int h);
void gfx_fill(struct canvas *c, int x, int y, int w, int h, u32 color);
void gfx_char(struct canvas *c, int x, int y, u8 ch, u32 ink, u32 paper);
void gfx_text(struct canvas *c, int x, int y, const char *s, u32 ink, u32 paper);
#define NO_PAPER 0xFF000000                     /* leave what is behind the letters */

/* The 80x25 text screen, drawn as pixels with its corner at x, y. */
void gfx_cell(struct canvas *c, int x, int y, int row, int col);
void gfx_cell_changed(int row, int col);        /* called by screen.c */
extern void (*gfx_cell_hook)(int row, int col); /* if set, told of it instead of drawing */
void gfx_cursor(int row, int col, bool visible);
void gfx_show_text(void);                       /* text over the whole screen, no desktop */
