/* The simplest hard disk driver there is: ask for one sector, wait, copy it
 * through a port two bytes at a time. Works on IDE disks (QEMU's default). */
#include "x86.h"

static bool wait_ready(bool data) {
    for (int i = 0; i < 1000000; i++) {
        u8 s = inb(0x1F7);
        if (s == 0xFF) return false;                    /* no disk there */
        if (s & 0x80) continue;                         /* busy */
        if (s & 0x21) return false;                     /* error */
        if (!data || (s & 8)) return true;
    }
    return false;
}
static bool command(u32 lba, u8 cmd) {
    outb(0x3F6, 2);                                     /* we poll; no interrupts */
    outb(0x1F6, 0xE0 | (lba >> 24 & 0x0F));
    for (int i = 0; i < 4; i++) inb(0x3F6);             /* give it time to switch */
    if (!wait_ready(false)) return false;
    outb(0x1F2, 1);
    outb(0x1F3, lba); outb(0x1F4, lba >> 8); outb(0x1F5, lba >> 16);
    outb(0x1F7, cmd);
    for (int i = 0; i < 4; i++) inb(0x3F6);
    return wait_ready(true);
}
bool disk_read(u32 lba, void *buf) {
    if (!command(lba, 0x20)) return false;
    for (int i = 0; i < 256; i++) ((u16 *)buf)[i] = inw(0x1F0);
    return true;
}
bool disk_write(u32 lba, const void *buf) {
    if (!command(lba, 0x30)) return false;
    for (int i = 0; i < 256; i++) outw(0x1F0, ((const u16 *)buf)[i]);
    outb(0x1F7, 0xE7);                                  /* flush to the platter */
    return wait_ready(false);
}
