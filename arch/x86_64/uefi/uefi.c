/* Startup on modern PCs. Their firmware (UEFI) looks for a program called
 * \EFI\BOOT\BOOTX64.EFI and runs it, already in 64-bit mode. This is that
 * program. It carries the whole kernel inside it, finds out about the screen
 * and memory, says goodbye to the firmware, and starts the kernel exactly as
 * boot.asm does on older PCs. */
#include "../boot.h"
typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;
typedef uint16_t wide;

/* ULL, because on this target a plain long has only 32 bits. */
#define KERNEL_HOME 0x100000ULL
/* KERNEL_MEMORY, how much the kernel needs there, comes from the Makefile. */
__asm__(".section .rdata,\"dr\"\n.balign 16\nkernel_start: .incbin \"" KERNEL_FILE "\"\nkernel_end:\n.text\n");
extern const u8 kernel_start[], kernel_end[], __ImageBase[];

/* --- The parts of UEFI that we use ------------------------------------------ */
struct text_out { void *reset; u64 (*print)(struct text_out *, const wide *); };
struct firmware { u8 header[24]; void *service[45]; };
struct system {
    u8 header[24]; void *vendor; u64 revision;
    void *in_handle, *in, *out_handle; struct text_out *out; void *error_handle, *error, *runtime;
    struct firmware *boot;
};
struct mode_info { u32 version, width, height, format, red, green, blue, unused, pixels_per_row; };
struct graphics {
    u64 (*query)(struct graphics *, u32 mode, u64 *size, struct mode_info **);
    u64 (*set)(struct graphics *, u32 mode);
    void *copy;
    struct { u32 modes, current; struct mode_info *info; u64 info_size, pixels, size; } *mode;
};
struct memory { u32 type, pad; u64 start, virtual, pages, attributes; };
enum { ALLOCATE_PAGES = 2, GET_MEMORY_MAP = 4, EXIT_BOOT_SERVICES = 26, STALL = 28, SET_WATCHDOG = 29, LOCATE_PROTOCOL = 37 };

static struct system *sys;
#define CALL(which, ...) (((u64 (*)())sys->boot->service[which])(__VA_ARGS__))

static void say(const wide *s) { sys->out->print(sys->out, s); }
static u64 stop(const wide *why) {
    say(u"\r\nChiral OS cannot start: "); say(why); say(u"\r\n");
    CALL(STALL, 10000000ULL);
    return 1ULL << 63 | 1;                       /* back to the firmware's menu */
}
static u64 cycles(void) { u32 a, d; __asm__ volatile("rdtsc" : "=a"(a), "=d"(d)); return (u64)d << 32 | a; }

/* 1: blue in the lowest byte, 2: red in the lowest byte, 0: not usable */
static int order(const struct mode_info *m) {
    if (m->format == 1 || (m->format == 2 && m->red == 0xFF0000 && m->blue == 0xFF)) return 1;
    if (m->format == 0 || (m->format == 2 && m->red == 0xFF && m->blue == 0xFF0000)) return 2;
    return 0;
}
static int find_screen(struct boot_info *info) {
    static const u8 id[16] = { 0xde,0xa9,0x42,0x90,0xdc,0x23,0x38,0x4a,0x96,0xfb,0x7a,0xde,0xd0,0x80,0x51,0x6a };
    struct graphics *g = 0;
    if (CALL(LOCATE_PROTOCOL, id, (void *)0, &g) || !g) return 0;
    /* The firmware usually picked the right size already. If not, take the
     * largest that is not enormous. */
    struct mode_info *now = g->mode->info;
    if (!order(now) || now->width < 1024 || now->height < 768) {
        int best = -1; u64 most = 0;
        for (u32 i = 0; i < g->mode->modes; i++) {
            struct mode_info *m; u64 size;
            if (g->query(g, i, &size, &m) || !order(m) || m->width > 1920 || m->height > 1200) continue;
            if ((u64)m->width * m->height > most) { most = (u64)m->width * m->height; best = i; }
        }
        if (best >= 0) g->set(g, best);
    }
    now = g->mode->info;
    if (!order(now)) return 0;
    info->pixels = g->mode->pixels;
    info->width = now->width; info->height = now->height;
    info->pitch = now->pixels_per_row * 4;
    info->swapped = order(now) == 2;
    return 1;
}

static int usable(u32 type) { return (type >= 1 && type <= 4) || type == 7; }  /* free once the firmware has gone */
static int overlaps(u64 start, u64 size) { return start < KERNEL_HOME + KERNEL_MEMORY && start + size > KERNEL_HOME; }
static u8 map[32768];
static struct boot_info info;

u64 efi_main(void *image, struct system *system) {
    sys = system;
    CALL(SET_WATCHDOG, 0ULL, 0ULL, 0ULL, (void *)0);
    say(u"Starting Chiral OS\r\n");
    if (!find_screen(&info)) return stop(u"no screen that it can draw on");

    /* The kernel lives at 1 MB. Ask for that place. If the firmware itself is
     * using it, we can still have it after the firmware has gone, but then we
     * must not depend on anything that is there, such as its page tables. */
    u64 at = KERNEL_HOME, *tables = 0;
    if (CALL(ALLOCATE_PAGES, 2ULL, 2ULL, (KERNEL_MEMORY + 4095) / 4096, &at) || FORCE_FALLBACK) {
        u32 size_of_image = *(const u32 *)(__ImageBase + *(const u32 *)(__ImageBase + 0x3C) + 80);
        u64 place = 0xFFFFFFFF;
        if (CALL(ALLOCATE_PAGES, 1ULL, 2ULL, 6ULL, &place) || overlaps(place, 6 * 4096) || overlaps((u64)__ImageBase, size_of_image) ||
            (u64)__ImageBase + size_of_image > 1ULL << 32) return stop(u"the firmware is using the memory it needs");
        tables = (u64 *)place;
        for (int i = 0; i < 6 * 512; i++) tables[i] = 0;
        tables[0] = (place + 4096) | 3;
        for (u64 i = 0; i < 4; i++) tables[512 + i] = (place + 8192 + i * 4096) | 3;
        for (u64 i = 0; i < 2048; i++) tables[1024 + i] = i << 21 | 0x83;
    }

    /* How fast does the CPU's counter run? The firmware can still time it. */
    u64 before = cycles();
    CALL(STALL, 20000ULL);
    info.cycles_per_second = (cycles() - before) * 50;

    /* Read the memory map and leave. The map may change in between: then again. */
    u64 size, key, step = 0; u32 version;
    for (int tries = 0; ; tries++) {
        size = sizeof map;
        if (CALL(GET_MEMORY_MAP, &size, map, &key, &step, &version)) return stop(u"the firmware gave no memory map");
        if (tables) for (u64 i = 0; i < size; i += step) {
            struct memory *m = (struct memory *)(map + i);
            if (!usable(m->type) && overlaps(m->start, m->pages * 4096)) return stop(u"the memory it needs is reserved");
        }
        if (!CALL(EXIT_BOOT_SERVICES, image, key)) break;
        if (tries == 5) return stop(u"the firmware will not let go");
    }
    /* No firmware from here on: no messages, no way back. */
    info.magic = BOOT_MAGIC;
    for (u64 i = 0; i < size; i += step) {
        struct memory *m = (struct memory *)(map + i);
        if (!usable(m->type)) continue;
        u32 n = info.ranges;
        if (n && info.range[n - 1].base + info.range[n - 1].length == m->start) { info.range[n - 1].length += m->pages * 4096; continue; }
        if (n == BOOT_RANGES) break;
        info.range[n].base = m->start; info.range[n].length = m->pages * 4096; info.range[n].type = 1;
        info.ranges++;
    }
    __asm__ volatile(
        "cli\n cld\n"
        "test %[tables], %[tables]\n jz 1f\n mov %[tables], %%cr3\n 1:\n"
        "rep movsb\n"
        "mov %[info], %%rdi\n jmp *%[home]\n"
        :: "S"(kernel_start), "D"(KERNEL_HOME), "c"(kernel_end - kernel_start),
           [tables] "r"(tables), [info] "r"(&info), [home] "r"(KERNEL_HOME) : "memory");
    __builtin_unreachable();
}
