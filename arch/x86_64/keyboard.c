/* Keyboard and mouse. Both hang off one old chip, the 8042, and laptops still
 * pretend to have it. A key sends a number when it goes down and the same
 * number + 128 when it comes up; a mouse sends three bytes for each movement. */
#include "x86.h"

static bool wait_to_send(void) {
    for (int i = 0; i < 100000; i++) if (!(inb(0x64) & 2)) return true;
    return false;
}
static int receive(void) {
    for (int i = 0; i < 100000; i++) if (inb(0x64) & 1) return inb(0x60);
    return -1;
}
static void command(u8 c) { wait_to_send(); outb(0x64, c); }
static int packet = 3;                          /* bytes in each report: 4 with a wheel */
static void to_mouse(u8 c) {
    command(0xD4);
    wait_to_send(); outb(0x60, c);
    for (int i = 0; i < 4 && receive() != 0xFA; i++) {}         /* it answers "understood" */
}
void ps2_start(void) {
    if (inb(0x64) == 0xFF) return;                  /* no such chip */
    command(0xAD); command(0xA7);                   /* both quiet while we set up */
    for (int i = 0; i < 32 && inb(0x64) & 1; i++) inb(0x60);
    command(0x20);
    int settings = receive();
    if (settings >= 0) {
        command(0x60);
        wait_to_send(); outb(0x60, (settings | 0x43) & ~0x30);  /* interrupts on, classic key numbers */
    }
    command(0xAE); command(0xA8);
    to_mouse(0xF6);                                 /* defaults */
    static const u8 knock[] = { 0xF3, 200, 0xF3, 100, 0xF3, 80, 0xF2 };     /* a secret knock: "do you have a wheel?" */
    for (int i = 0; i < 7; i++) to_mouse(knock[i]);
    packet = receive() == 3 ? 4 : 3;
    to_mouse(0xF3); to_mouse(100);                  /* 100 reports a second */
    to_mouse(0xF4);                                 /* start talking */
}

static void mouse_byte(u8 b) {
    static u8 p[4];
    static int n;
    static u64 last;
    if (ticks - last > HZ / 10) n = 0;              /* a gap: this must be the start of a new one */
    last = ticks;
    if (n == 0 && !(b & 8)) return;                 /* the first byte always has this bit */
    p[n++] = b;
    if (n < packet) return;
    n = 0;
    if (p[0] & 0xC0) return;                        /* moved too far to count */
    pointer_moved(p[1] - (p[0] << 4 & 0x100), (p[0] << 3 & 0x100) - p[2], p[0] & 3);
    if (packet == 4 && p[3]) pointer_wheel((signed char)(p[3] << 4) >> 4);
}
void ps2_irq(void) {
    static bool extended;
    for (int i = 0; i < 16; i++) {
        u8 status = inb(0x64);
        if (!(status & 1)) return;
        u8 b = inb(0x60);
        if (status & 0x20) { mouse_byte(b); continue; }
        if (b == 0xE0) { extended = true; continue; }
        int key = b & 0x7F;
        if (extended) switch (key) {                /* keys that were added later, to our numbers */
            case 0x48: key = K_UP; break;
            case 0x50: key = K_DOWN; break;
            case 0x4B: key = K_LEFT; break;
            case 0x4D: key = K_RIGHT; break;
            case 0x47: key = K_HOME; break;
            case 0x4F: key = K_END; break;
            case 0x53: key = K_DELETE; break;
            case 0x1C: key = K_ENTER; break;
            case 0x35: key = K_SLASH; break;
            case 0x1D: key = K_CTRL; break;
            case 0x38: key = K_ALT; break;
            case 0x5B: case 0x5C: key = K_SUPER; break;
            default: key = 0;
        }
        extended = false;
        key_event(key, !(b & 0x80));
    }
}
