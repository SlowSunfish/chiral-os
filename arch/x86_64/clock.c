/* The battery-powered clock on a PC's motherboard. */
#include "x86.h"

static int cmos(u8 reg) { outb(0x70, reg); return inb(0x71); }
struct datetime clock_read(void) {
    static const u8 regs[6] = { 9, 8, 7, 4, 2, 0 };     /* year ... second */
    int v[6], again[6];
    u64 f = lock();
    do {                                    /* read twice, in case it ticked midway */
        for (int i = 0; i < 100000 && cmos(0x0A) & 0x80; i++) {}
        for (int i = 0; i < 6; i++) v[i] = cmos(regs[i]);
        for (int i = 0; i < 6; i++) again[i] = cmos(regs[i]);
    } while (memcmp(v, again, sizeof v));
    int mode = cmos(0x0B);
    unlock(f);
    bool pm = v[3] & 0x80;
    v[3] &= 0x7F;
    if (!(mode & 4)) for (int i = 0; i < 6; i++) v[i] = (v[i] >> 4) * 10 + (v[i] & 15);
    if (!(mode & 2)) v[3] = v[3] % 12 + (pm ? 12 : 0);
    return (struct datetime){ 2000 + v[0], v[1], v[2], v[3], v[4], v[5] };
}
