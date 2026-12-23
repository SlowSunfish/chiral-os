/* Interrupts, timer, memory map and power on a 64-bit ARM computer. The mirror
 * image of arch/x86_64/cpu.c: same jobs, entirely different hardware. */
#include "arm.h"


#define TIMER_IRQ 27
#define UART_IRQ  33
static u64 interval, next_tick;

static const char *title_of(u64 cause);
static void crash(struct frame *f) {
    static const char *const names[] = { "pc", "sp", "cause", "addr", "x0", "x1", "x2", "x3", "x19", "x20", "x29", "x30" };
    u64 v[] = { f->pc, (u64)(f + 1), f->cause, f->address, f->x[0], f->x[1], f->x[2], f->x[3], f->x[19], f->x[20], f->x[29], f->x[30] };
    crash_screen(title_of(f->cause), names, v, 12, f->pc);
}

static const char *title_of(u64 cause) {
    switch (cause >> 26) {
    case 0x00: return "Invalid instruction";
    case 0x20: case 0x21: case 0x24: case 0x25: return "Page fault (bad memory address)";
    case 0x22: case 0x26: return "Misaligned access";
    }
    return "Unknown exception";
}
static struct frame *dispatch(struct frame *f) {
    bool program = !(f->status & 15);
    u32 class = f->cause >> 26;
    if (f->kind == 3 && class == 0x15) { interrupts_on(); program_call(f); lock(); return f; }
    if (f->kind == 3 || (f->kind == 0 && class == 0x25)) {
        bool fault = class == 0x20 || class == 0x24 || class == 0x25, fixed = false;
        if (fault && f->address >= USER_START && f->address < USER_END) {
            if (!(f->status & 1 << 7)) interrupts_on();
            fixed = program_fault(f->address, class != 0x20 && f->cause & 1 << 6 && !(f->cause & 1 << 8), class == 0x20);
            lock();
        }
        if (fixed) return f;
        if (program || (fault && f->address >= USER_START && f->address < USER_END && program_here())) { interrupts_on(); program_crash(title_of(f->cause), f->pc, fault ? f->address : 0); }
    }
    if (f->kind == 0 && f->cause >> 26 == 0x15) return schedule(f, false);  /* cpu_yield */
    if (f->kind != 1) crash(f);
    u32 irq = REG(GIC_CPU + 0x0C);              /* which one? */
    if ((irq & 0x3FF) >= 1020) return f;        /* none after all */
    if ((irq & 0x3FF) == TIMER_IRQ) {
        next_tick += interval;
        WRITE_SYS(cntv_cval_el0, next_tick);
    } else if ((irq & 0x3FF) == UART_IRQ) uart_irq();
    REG(GIC_CPU + 0x10) = irq;                  /* "handled, send me the next one" */
    return (irq & 0x3FF) == TIMER_IRQ ? schedule(f, true) : f;
}

struct frame *frame_create(void *stack_top, void (*entry)(void)) {
    struct frame *f = (struct frame *)stack_top - 1;
    memset(f, 0, sizeof *f);
    f->pc = (u64)entry;
    f->status = 5;                              /* kernel level, interrupts on */
    return f;
}

static void gic_enable(int irq) {
    ((volatile u8 *)(GIC_DIST + 0x400))[irq] = 0x80;                        /* priority */
    if (irq >= 32) ((volatile u8 *)(GIC_DIST + 0x800))[irq] = 1;            /* send to core 0 */
    REG(GIC_DIST + 0x100 + irq / 32 * 4) = 1u << irq % 32;
}
struct frame *interrupt_dispatch(struct frame *f) {
    struct frame *next = dispatch(f);
    if (next == f && !(f->status & 15)) program_check();
    return next;
}
void cpu_init(void) {
    WRITE_SYS(cpacr_el1, 3 << 20);              /* programs may use decimals */
    WRITE_SYS(cntkctl_el1, 2);                  /* and look at the clock */
    REG(GIC_DIST) = 1;
    REG(GIC_CPU + 4) = 0xFF;
    REG(GIC_CPU) = 1;
    gic_enable(TIMER_IRQ);
    gic_enable(UART_IRQ);
    uart_listen();
    interval = READ_SYS(cntfrq_el0) / HZ;
    next_tick = READ_SYS(cntvct_el0) + interval;
    WRITE_SYS(cntv_cval_el0, next_tick);
    WRITE_SYS(cntv_ctl_el0, 1);
    __asm__ volatile("isb; msr daifclr, #2");
}

void cpu_idle(void)    { __asm__ volatile("msr daifclr, #2; wfi"); }
void cpu_yield(void)   { __asm__ volatile("svc #0" ::: "memory"); }
void cpu_illegal(void) { __asm__ volatile("udf #0"); }
void cpu_halt(void)    { for (;;) __asm__ volatile("msr daifset, #15; wfi"); }
u64  cpu_cycles(void)  { return READ_SYS(cntvct_el0); }

void cpu_name(char *buf, size_t size) {
    u32 id = READ_SYS(midr_el1), part = id >> 4 & 0xFFF;
    const char *n = part == 0xD03 ? "ARM Cortex-A53" : part == 0xD07 ? "ARM Cortex-A57" :
                    part == 0xD08 ? "ARM Cortex-A72" : part == 0xD0B ? "ARM Cortex-A76" : NULL;
    if (id >> 24 == 0x41 && n) strlcpy(buf, n, size);
    else ksnprintf(buf, size, "ARM, maker %02x, part %03x", id >> 24, part);
}

bool cpu_random(u64 *out) {
    if ((READ_SYS(id_aa64isar0_el1) >> 60 & 15) == 0) return false;
    bool ok;
    __asm__ volatile("mrs %0, s3_3_c2_c4_0; cset %w1, ne" : "=r"(*out), "=r"(ok) :: "cc");
    return ok;
}
void cpu_sync_code(void *start, size_t n) {
    for (u64 p = (u64)start & ~15UL; p < (u64)start + n; p += 16) __asm__ volatile("dc cvau, %0" :: "r"(p));
    __asm__ volatile("dsb ish");
    for (u64 p = (u64)start & ~15UL; p < (u64)start + n; p += 16) __asm__ volatile("ic ivau, %0" :: "r"(p));
    __asm__ volatile("dsb ish; isb");
}

/* Power is handled by firmware, through a standard called PSCI. */
static void psci(u64 function) {
    register u64 x0 __asm__("x0") = function;
    __asm__ volatile("hvc #0" : "+r"(x0) :: "x1", "x2", "x3", "memory");
}
void cpu_poweroff(void) { psci(0x84000008); }
void cpu_reboot(void)   { psci(0x84000009); }

/* --- Memory ----------------------------------------------------------------
 * Map every address to itself: devices uncached, RAM cached. Everything below
 * the first device stays unmapped, so a NULL pointer crashes loudly. */
static u64 level1[512] __attribute__((aligned(4096)));         /* 1 GB per entry */
u64 *arch_tables(void) { return level1; }
void mmu_init(void) {
    static u64 level2[512] __attribute__((aligned(4096)));     /* 2 MB per entry */
    const u64 used = 1 << 10, shared = 3 << 8, no_execute = 3UL << 53, ram = 0 << 2, device = 1 << 2;
    for (u64 i = 0x08000000 >> 21; i < 512; i++) level2[i] = i << 21 | used | no_execute | device | 1;
    level1[0] = (u64)level2 | 3;
    for (u64 i = 1; i < 4; i++) level1[i] = i << 30 | used | shared | ram | 1UL << 54 | 1;
    WRITE_SYS(mair_el1, 0x04FF);                /* type 0: cached RAM, type 1: device */
    WRITE_SYS(tcr_el1, 25 | 1 << 8 | 1 << 10 | 3 << 12 | 1 << 23 | 1UL << 32);
    WRITE_SYS(ttbr0_el1, level1);
    __asm__ volatile("dsb ish; tlbi vmalle1; dsb ish; isb");
    WRITE_SYS(sctlr_el1, READ_SYS(sctlr_el1) | 1 << 0 | 1 << 2 | 1 << 12 | 1 << 14 | 1 << 15 | 1 << 23 | 1 << 26);     /* 14, 15, 26: programs may clear and sync the cache */
    __asm__ volatile("isb");
}

/* ARM computers have no BIOS to ask. Instead we are given a "device tree", a
 * description of the hardware. QEMU leaves it at the start of RAM. */
static u32 big_endian(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
void arch_memory(void (*add)(u64, u64, bool)) {
    const u8 *tree = (const u8 *)0x40000000;
    if (big_endian(tree) != 0xD00DFEED) panic("No device tree: is this QEMU's virt machine?");
    const u8 *p = tree + big_endian(tree + 8), *strings = tree + big_endian(tree + 12);
    bool in_memory = false;
    for (;;) {
        u32 token = big_endian(p);
        p += 4;
        if (token == 1) {                       /* a node begins, with its name */
            in_memory = !strncmp((const char *)p, "memory@", 7);
            p += (strlen((const char *)p) + 4) & ~3UL;
        } else if (token == 3) {                /* a property: length, name, value */
            u32 length = big_endian(p);
            const char *name = (const char *)strings + big_endian(p + 4);
            p += 8;
            if (in_memory && !strcmp(name, "reg"))
                for (u32 i = 0; i + 16 <= length; i += 16)
                    add((u64)big_endian(p + i) << 32 | big_endian(p + i + 4),
                        (u64)big_endian(p + i + 8) << 32 | big_endian(p + i + 12), true);
            p += (length + 3) & ~3UL;
        } else if (token == 9) return;          /* the end */
    }
}
