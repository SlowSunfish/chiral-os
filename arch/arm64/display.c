/* Without a graphics card (see ramfb.c), the screen and keyboard are a
 * terminal on the serial port. With one, the serial port only carries logs. A small task compares the screen with what the
 * terminal already shows and sends only what changed. */
#include "arm.h"

static u16 shown[ROWS * COLS];
static int cursor_r, cursor_c, shown_cursor = -1;
static bool cursor_on, shown_on;

static void send(char c) { while (REG(UART + 0x18) & 1 << 5) {} REG(UART) = (u8)c; }
static void send_text(const char *s) { while (*s) send(*s++); }
static void send_char(u8 c) {               /* block characters exist only as UTF-8 there */
    switch (c) {
    case 0xDB: send_text("\u2588"); break;
    case 0xB2: send_text("\u2593"); break;
    case 0xB1: send_text("\u2592"); break;
    case 0xB0: send_text("\u2591"); break;
    case 0xDC: send_text("\u2584"); break;
    case 0xDF: send_text("\u2580"); break;
    default: send(c < 32 || c > 126 ? '?' : c);
    }
}
static int ansi(int c) {                    /* same 16 colors, but red and blue swap places */
    int base = (c & 1) << 2 | (c & 2) | (c >> 2 & 1);
    return c & 8 ? 90 + base : 30 + base;
}

void display_flush(void) {
    char s[32];
    int color = -1, at = -1;
    bool changed = false;
    for (int i = 0; i < ROWS * COLS; i++) {
        u16 v = screen_cells[i];
        if (v == shown[i]) continue;
        if (!changed) send_text("\033[?25l");
        changed = true;
        if (at != i) { ksnprintf(s, sizeof s, "\033[%d;%dH", i / COLS + 1, i % COLS + 1); send_text(s); }
        if (color != v >> 8) {
            color = v >> 8;
            ksnprintf(s, sizeof s, "\033[%d;%dm", ansi(color & 15), ansi(color >> 4) + 10);
            send_text(s);
        }
        send_char(v & 0xFF);
        shown[i] = v;
        at = (i + 1) % COLS ? i + 1 : -1;
    }
    int cursor = cursor_r * COLS + cursor_c;
    if (!changed && cursor == shown_cursor && cursor_on == shown_on) return;
    ksnprintf(s, sizeof s, "\033[%d;%dH\033[?25%c", cursor / COLS + 1, cursor % COLS + 1, cursor_on ? 'h' : 'l');
    send_text(s);
    shown_cursor = cursor;
    shown_on = cursor_on;
}
static void display_task(int unused) { (void)unused; for (;;) { display_flush(); task_sleep(3); } }

void display_init(void) { send_text("\033[0m\033[2J"); }
void display_start(void) { if (!gfx_on) task_spawn("terminal", display_task, 0); }
void display_cell(int r, int c, u8 ch, u8 attr) { (void)r; (void)c; (void)ch; (void)attr; }
void display_cursor(int r, int c, bool visible) { cursor_r = r; cursor_c = c; cursor_on = visible; }
void debug_putc(char c) { if (gfx_on) send(c); }        /* else the serial port is busy being the screen */

/* Terminals send arrows and friends as ESC [ and a letter or a number. */
void uart_listen(void) { REG(UART + 0x30) = 0x301; REG(UART + 0x38) = 1 << 4 | 1 << 6; }
void uart_irq(void) {
    static int state, number;
    REG(UART + 0x44) = 1 << 4 | 1 << 6;     /* clear first, or a key landing now is lost for good */
    while (!(REG(UART + 0x18) & 1 << 4)) {
        u8 c = REG(UART);
        if (state == 2) {
            if (c >= '0' && c <= '9') { number = c - '0'; continue; }
            state = 0;
            if (c == 'A') key_push(KEY_UP);
            else if (c == 'B') key_push(KEY_DOWN);
            else if (c == 'C') key_push(KEY_RIGHT);
            else if (c == 'D') key_push(KEY_LEFT);
            else if (c == 'H' || (c == '~' && (number == 1 || number == 7))) key_push(KEY_HOME);
            else if (c == 'F' || (c == '~' && (number == 4 || number == 8))) key_push(KEY_END);
            else if (c == '~' && number == 3) key_push(KEY_DELETE);
        }
        else if (state == 1) { state = c == '[' || c == 'O' ? 2 : 0; number = 0; }
        else if (c == 27) state = 1;
        else if (c == 127) key_push('\b');
        else if (c == '\r') key_push('\n');
        else if (c && c < 127) key_push(c);
    }
}
