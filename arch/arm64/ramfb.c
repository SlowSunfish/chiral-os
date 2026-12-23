/* A screen for QEMU's ARM computer. "ramfb" is the simplest graphics card there
 * could be: we pick a piece of memory, say so through QEMU's configuration
 * channel, and whatever is in that memory is on the screen. */
#include "arm.h"
#define CONFIG 0x09020000UL
#define WIDTH 1280
#define HEIGHT 800

static u16 swap16(u16 v) { return __builtin_bswap16(v); }
static u32 swap32(u32 v) { return __builtin_bswap32(v); }
static u64 swap64(u64 v) { return __builtin_bswap64(v); }

static void config_read(void *to, u32 n) { for (u8 *p = to; n--; ) *p++ = *(volatile u8 *)CONFIG; }

static u16 find_ramfb(void) {
    struct { u32 size; u16 select, unused; char name[56]; } file;
    u32 signature, count;
    *(volatile u16 *)(CONFIG + 8) = swap16(0);
    config_read(&signature, 4);
    if (signature != 0x554D4551) return 0;                      /* "QEMU" */
    *(volatile u16 *)(CONFIG + 8) = swap16(0x19);               /* the list of files */
    config_read(&count, 4);
    for (count = swap32(count); count--; ) {
        config_read(&file, sizeof file);
        if (!strcmp(file.name, "etc/ramfb")) return swap16(file.select);
    }
    return 0;
}
bool arch_framebuffer(struct screen_info *out) {
    if (!memory_stats().total) return false;                    /* too early: ask again later */
    u16 select = find_ramfb();
    size_t pages = (WIDTH * HEIGHT * 4 + PAGE - 1) / PAGE;
    u32 *pixels = select ? pages_alloc(pages) : NULL;
    if (!pixels) return false;
    static struct { u64 address; u32 format, flags, width, height, pitch; } __attribute__((packed)) screen;
    static volatile struct { u32 control, length; u64 address; } request;
    screen.address = swap64((u64)pixels);
    screen.format = swap32(0x34325258);                         /* "XR24": 0x00RRGGBB */
    screen.width = swap32(WIDTH); screen.height = swap32(HEIGHT); screen.pitch = swap32(WIDTH * 4);
    request.length = swap32(sizeof screen);
    request.address = swap64((u64)&screen);
    request.control = swap32((u32)select << 16 | 8 | 16);       /* choose that file, and write */
    __sync_synchronize();
    *(volatile u32 *)(CONFIG + 16) = swap32((u64)&request >> 32);
    *(volatile u32 *)(CONFIG + 20) = swap32((u32)(u64)&request);
    for (int i = 0; i < 1000000 && swap32(request.control) & ~1u; i++) __sync_synchronize();
    if (request.control) { pages_free(pixels, pages); return false; }
    *out = (struct screen_info){ pixels, WIDTH, HEIGHT, WIDTH, false };
    return true;
}
