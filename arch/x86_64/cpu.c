/* Interrupts are how the CPU gets our attention: a key was pressed, the timer
 * ticked, or our code did something illegal (an "exception"). */
#include "x86.h"

struct idt_entry { u16 low; u16 selector; u8 ist, type; u16 mid; u32 high, zero; } __attribute__((packed));
static struct idt_entry idt[256];
extern u64 isr_table[];

struct frame {                  /* what isr_common leaves on the stack */
    u64 r15, r14, r13, r12, r11, r10, r9, r8, rbp, rdi, rsi, rdx, rcx, rbx, rax;
    u64 number, error;
    u64 rip, cs, rflags, rsp, ss;
};
#define YIELD_VECTOR 48

static void crash(const char *title, struct frame *f) {
    static const char *const names[] = { "rip", "rsp", "error", "cr2", "rax", "rbx", "rcx", "rdx", "rsi", "rdi", "rbp", "rflags" };
    u64 cr2; __asm__ volatile("mov %%cr2,%0" : "=r"(cr2));
    u64 v[] = { f->rip, f->rsp, f->error, cr2, f->rax, f->rbx, f->rcx, f->rdx, f->rsi, f->rdi, f->rbp, f->rflags };
    crash_screen(title, names, v, 12, f->rip);
}

struct frame *frame_create(void *stack_top, void (*entry)(void)) {
    struct frame *f = (struct frame *)((u8 *)stack_top - 16) - 1;
    memset(f, 0, sizeof *f);
    f->rip = (u64)entry;
    f->cs = 0x08; f->ss = 0x10;
    f->rflags = 0x202;                      /* interrupts on */
    f->rsp = (u64)stack_top - 8;            /* as if we had been called */
    return f;
}

static const char *const exception_names[32] = {
    "Divide by zero", "Debug", "Non-maskable interrupt", "Breakpoint", "Overflow", "Bound range",
    "Invalid instruction", "No FPU", "Double fault", "FPU overrun", "Bad TSS", "Missing segment",
    "Stack fault", "General protection fault", "Page fault (bad memory address)", "Reserved",
    "FPU error", "Misaligned access", "Hardware failure", "SIMD error", [20] = "Virtualization error",
    [21] = "Control protection error" };

/* Called by isr_common for every interrupt. Returns the stack to resume. */
struct frame *interrupt_dispatch(struct frame *f) {
    if (f->number < 32) {
        const char *n = exception_names[f->number];
        crash(n ? n : "Unknown exception", f);
    }
    if (f->number == YIELD_VECTOR) return schedule(f, false);

    int irq = f->number - 32;
    if (irq == 7 || irq == 15) {            /* the chip sometimes invents these */
        u16 port = irq == 7 ? 0x20 : 0xA0;
        outb(port, 0x0B);
        if (!(inb(port) & 0x80)) { if (irq == 15) outb(0x20, 0x20); return f; }
    }
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);                       /* "handled, send me the next one" */
    if (irq == 0) return schedule(f, true);
    if (irq == 1) keyboard_irq();
    return f;
}

void cpu_init(void) {
    for (int i = 0; i <= YIELD_VECTOR; i++) {
        u64 a = isr_table[i];
        idt[i] = (struct idt_entry){ (u16)a, 0x08, 0, 0x8E, (u16)(a >> 16), (u32)(a >> 32), 0 };
    }
    struct { u16 limit; u64 base; } __attribute__((packed)) p = { sizeof idt - 1, (u64)idt };
    __asm__ volatile("lidt %0" :: "m"(p));

    /* The interrupt controller's default numbers collide with CPU exceptions,
     * so move hardware interrupts to 32-47. */
    outb(0x20, 0x11); outb(0xA0, 0x11);
    outb(0x21, 32);   outb(0xA1, 40);
    outb(0x21, 4);    outb(0xA1, 2);
    outb(0x21, 1);    outb(0xA1, 1);
    outb(0x21, 0xFC); outb(0xA1, 0xFF);     /* listen to timer and keyboard only */

    u32 divisor = 1193182 / HZ;
    outb(0x43, 0x36); outb(0x40, divisor & 0xFF); outb(0x40, divisor >> 8);
    __asm__ volatile("sti");
}

void cpu_idle(void)  { __asm__ volatile("sti; hlt"); }
void cpu_yield(void) { __asm__ volatile("int %0" :: "i"(YIELD_VECTOR) : "memory"); }
void cpu_illegal(void) { __asm__ volatile("ud2"); }
void cpu_halt(void)  { for (;;) __asm__ volatile("cli; hlt"); }
u64  cpu_cycles(void) { u32 a, d; __asm__ volatile("rdtsc" : "=a"(a), "=d"(d)); return ((u64)d << 32) | a; }

void cpu_name(char *buf, size_t size) {
    u32 r[13] = {0}, max, b, c, d;
    __asm__("cpuid" : "=a"(max), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000000));
    for (u32 i = 0; i < 3 && max >= 0x80000004; i++)
        __asm__("cpuid" : "=a"(r[i*4]), "=b"(r[i*4+1]), "=c"(r[i*4+2]), "=d"(r[i*4+3]) : "a"(0x80000002 + i));
    strlcpy(buf, r[0] ? (char *)r : "unknown", size);
}
void cpu_poweroff(void) {
    outw(0x604, 0x2000);                    /* QEMU */
    outw(0x4004, 0x3400);                   /* VirtualBox */
}
void cpu_reboot(void) {
    __asm__ volatile("cli");
    for (int i = 0; i < 100000 && inb(0x64) & 2; i++) {}
    outb(0x64, 0xFE);                       /* the keyboard chip can reset the CPU. Yes, really. */
    for (;;) __asm__ volatile("hlt");
}

bool cpu_random(u64 *out) {
    u32 a = 1, b, c, d;
    __asm__("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    if (!(c & 1 << 30)) return false;
    for (int i = 0; i < 10; i++) {
        bool ok;
        __asm__ volatile("rdrand %0" : "=r"(*out), "=@ccc"(ok));
        if (ok) return true;
    }
    return false;
}
void cpu_sync_code(void *start, size_t n) { (void)start; (void)n; }    /* PCs notice by themselves */

/* --- Memory ---------------------------------------------------------------- */
const void *bios_memory_map;                /* set by entry.asm */

void arch_memory(void (*add)(u64, u64, bool)) {
    struct entry { u64 base, length; u32 type, extra; } __attribute__((packed));
    u32 count = *(const u32 *)bios_memory_map;
    const struct entry *e = (const void *)((const u8 *)bios_memory_map + 8);
    for (u32 i = 0; i < count; i++) add(e[i].base, e[i].length, e[i].type == 1);

    /* Leave page 0 unmapped, so following a NULL pointer crashes loudly instead
     * of quietly reading garbage. The first 2 MB need 4 KB pages for that. */
    static u64 low_table[512] __attribute__((aligned(4096)));
    for (u64 i = 0; i < 512; i++) low_table[i] = i ? i * 4096 | 3 : 0;
    *(volatile u64 *)0x72000 = (u64)low_table | 3;      /* PAGE_TABLES + 0x2000 in boot.asm */
    __asm__ volatile("mov %%cr3,%%rax; mov %%rax,%%cr3" ::: "rax", "memory");
}
