/* A PC's text screen is just memory: at 0xB8000 the graphics card shows an
 * 80x25 grid where each cell is a character and its color. The debug channel is
 * the serial port. */
#include "x86.h"

static volatile u16 *const vga = (u16 *)0xB8000;
#define COM1 0x3F8

void debug_putc(char c) {
    for (int i = 0; i < 100000 && !(inb(COM1 + 5) & 0x20); i++) {}
    outb(COM1, c);
}
void display_init(void) {
    outb(COM1 + 1, 0);
    outb(COM1 + 3, 0x80); outb(COM1, 1); outb(COM1 + 1, 0);     /* 115200 baud */
    outb(COM1 + 3, 3); outb(COM1 + 2, 0xC7); outb(COM1 + 4, 3);
    (void)inb(0x3DA);
    outb(0x3C0, 0x30);                      /* blink off: 16 background colors */
    outb(0x3C0, inb(0x3C1) & ~0x08);
}
void display_cell(int r, int c, u8 ch, u8 attr) { vga[r * COLS + c] = (u16)(attr << 8 | ch); }
void display_cursor(int r, int c, bool visible) {
    u16 p = r * COLS + c;
    u64 f = lock();
    outb(0x3D4, 0x0F); outb(0x3D5, p & 0xFF);
    outb(0x3D4, 0x0E); outb(0x3D5, p >> 8);
    outb(0x3D4, 0x0A); outb(0x3D5, visible ? 14 : 0x20);
    outb(0x3D4, 0x0B); outb(0x3D5, 15);
    unlock(f);
}
void display_flush(void) {}
void display_start(void) {}
