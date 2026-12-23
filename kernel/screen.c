/* The screen is a grid of 80x25 cells. We keep our own copy and hand every
 * change to the display driver, so this file works on any computer. */
#include "gfx.h"

u16 screen_cells[ROWS * COLS];
static int row = 1, col, cursor_row, cursor_col;
static bool cursor_on = true;
static u8 color = ATTR(LGRAY, BLACK);

void put_at(int r, int c, char ch, u8 attr) {
    if (r < 0 || r >= ROWS || c < 0 || c >= COLS) return;
    screen_cells[r * COLS + c] = (u16)(attr << 8 | (u8)ch);
    if (gfx_on) gfx_cell_changed(r, c); else display_cell(r, c, ch, attr);
}
void text_at(int r, int c, const char *s, u8 attr) { while (*s) put_at(r, c++, *s++, attr); }
static void show_cursor(void) { (gfx_on ? gfx_cursor : display_cursor)(cursor_row, cursor_col, cursor_on); }
void cursor_at(int r, int c) { cursor_row = r; cursor_col = c; show_cursor(); }
void cursor_show(bool on) { cursor_on = on; show_cursor(); }

void screen_clear(void) {
    u64 f = lock();
    for (int r = 1; r < ROWS; r++) for (int c = 0; c < COLS; c++) put_at(r, c, ' ', color);
    row = 1; col = 0;
    cursor_at(row, col);
    unlock(f);
}
void screen_init(void) {
    display_init();
    gfx_start();
    for (int c = 0; c < COLS; c++) put_at(0, c, ' ', color);
    cursor_show(true);
    screen_clear();
}
void set_color(u8 fg) { if (!task_current()->out) color = ATTR(fg, BLACK); }

static void newline(void) {
    col = 0;
    if (++row < ROWS) return;
    row = ROWS - 1;
    for (int r = 1; r < ROWS; r++)
        for (int c = 0; c < COLS; c++) {
            u16 below = r + 1 < ROWS ? screen_cells[(r + 1) * COLS + c] : (u16)(color << 8 | ' ');
            put_at(r, c, below & 0xFF, below >> 8);
        }
}
void putc(char c) {
    struct capture *out = task_current()->out;
    if (out) {
        if (out->used == out->size && out->size < 32000) {  /* full: move to one twice as big */
            char *bigger = kmalloc(out->size * 2);
            if (!bigger) return;
            memcpy(bigger, out->text, out->used);
            kfree(out->text);
            out->text = bigger;
            out->size *= 2;
        }
        if (out->used < out->size) out->text[out->used++] = c;
        return;
    }
    u64 f = lock();
    if (c == '\n') { debug_putc('\r'); newline(); }
    else if (c == '\b') {
        if (col) col--; else if (row > 1) { row--; col = COLS - 1; }
        put_at(row, col, ' ', color);
    } else {
        put_at(row, col, c, color);
        if (++col == COLS) newline();
    }
    debug_putc(c);
    cursor_at(row, col);
    unlock(f);
}
void puts(const char *s) { while (*s) putc(*s++); }

/* --- A small printf: %s %c %d %u %x, with '-', '0', a width, and 'l' ----- */
struct out { char *buf; size_t size, n; };
static void emit(struct out *o, char c) {
    if (!o->buf) putc(c);
    else if (o->n + 1 < o->size) o->buf[o->n] = c;
    o->n++;
}
static void format(struct out *o, const char *p, va_list ap) {
    for (; *p; p++) {
        if (*p != '%') { emit(o, *p); continue; }
        bool left = false, zero = false, isLong = false;
        int width = 0;
        for (p++; *p == '-' || *p == '0'; p++) { if (*p == '-') left = true; else zero = true; }
        for (; *p >= '0' && *p <= '9'; p++) width = width * 10 + *p - '0';
        for (; *p == 'l'; p++) isLong = true;
        char tmp[24], *s = tmp + sizeof tmp - 1;
        *s = 0;
        switch (*p) {
        case 's': s = va_arg(ap, char *); if (!s) s = "(null)"; break;
        case 'c': *--s = (char)va_arg(ap, int); break;
        case 'd': case 'u': case 'x': {
            u64 v; bool neg = false;
            if (*p == 'd') {
                int64_t d = isLong ? va_arg(ap, long) : va_arg(ap, int);
                neg = d < 0; v = neg ? -(u64)d : (u64)d;
            } else v = isLong ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
            u32 base = *p == 'x' ? 16 : 10;
            do *--s = "0123456789abcdef"[v % base]; while (v /= base);
            if (neg) *--s = '-';
            break;
        }
        case 0: return;
        default: *--s = *p;
        }
        int pad = width - (int)strlen(s);
        if (!left) while (pad-- > 0) emit(o, zero ? '0' : ' ');
        while (*s) emit(o, *s++);
        if (left) while (pad-- > 0) emit(o, ' ');
    }
}
void kprintf(const char *fmt, ...) {
    struct out o = {0};
    va_list ap; va_start(ap, fmt); format(&o, fmt, ap); va_end(ap);
}
int ksnprintf(char *buf, size_t size, const char *fmt, ...) {
    struct out o = { buf, size, 0 };
    va_list ap; va_start(ap, fmt); format(&o, fmt, ap); va_end(ap);
    if (size) buf[o.n < size ? o.n : size - 1] = 0;
    return (int)o.n;
}
