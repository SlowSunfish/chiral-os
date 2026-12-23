/* The first C code to run. Keep a copy of what the startup code found, and set
 * up our own map of memory. */
#include "x86.h"
#include "boot.h"

static struct boot_info boot;
typedef u64 table[512] __attribute__((aligned(4096)));
static table top, low, middle[4], spare[4];
static int spares;

#define PRESENT 3               /* and writable */
#define FAST_PIXELS (1 << 3)    /* gather writes and send them together: for the screen */
#define BIG (1 << 7)            /* a 2 MB page */

static u64 *below(u64 *t, int i) {
    if (!(t[i] & 1)) {
        if (spares == 4) return NULL;
        t[i] = (u64)spare[spares++] | PRESENT;
    }
    return (u64 *)(t[i] & ~4095UL);
}
void boot_early(const struct boot_info *from) {
    if (from->magic != BOOT_MAGIC || from->ranges > BOOT_RANGES) cpu_halt();
    memcpy(&boot, from, sizeof boot);

    /* The first 4 GB, each address to itself. Page 0 stays out, so following a
     * NULL pointer crashes loudly instead of quietly reading garbage. */
    static table gigabytes;
    top[0] = (u64)gigabytes | PRESENT;
    for (u64 g = 0; g < 4; g++) {
        gigabytes[g] = (u64)middle[g] | PRESENT;
        for (u64 i = 0; i < 512; i++) middle[g][i] = g << 30 | i << 21 | BIG | PRESENT;
    }
    for (u64 i = 1; i < 512; i++) low[i] = i << 12 | PRESENT;
    middle[0][0] = (u64)low | PRESENT;

    u64 end = boot.pixels + (u64)boot.pitch * boot.height;
    for (u64 a = boot.pixels & ~0x1FFFFFUL; boot.pixels && a < end; a += 0x200000) {
        u64 *g = a >> 47 ? NULL : below(top, a >> 39), *m = g ? below(g, a >> 30 & 511) : NULL;
        if (!m) { boot.pixels = 0; break; }             /* cannot reach it: text only */
        m[a >> 21 & 511] = a | BIG | FAST_PIXELS | PRESENT;
    }
    __asm__ volatile("wrmsr" :: "c"(0x277), "a"(0x00070106), "d"(0x00070406));     /* what FAST_PIXELS means */
    __asm__ volatile("mov %0, %%cr3" :: "r"(top) : "memory");
}
u64 boot_cycles_per_second(void) { return boot.cycles_per_second; }
void arch_memory(void (*add)(u64, u64, bool)) {
    for (u32 i = 0; i < boot.ranges; i++) add(boot.range[i].base, boot.range[i].length, boot.range[i].type == 1);
}
bool arch_framebuffer(struct screen_info *out) {
    if (!boot.pixels) return false;
    *out = (struct screen_info){ (u32 *)boot.pixels, boot.width, boot.height, boot.pitch / 4, boot.swapped };
    return true;
}
u64 *start_tables(void) { return top; }
