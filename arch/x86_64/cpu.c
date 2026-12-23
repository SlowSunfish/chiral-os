/* Interrupts are how the CPU gets our attention: a key was pressed, the timer
 * ticked, or our code did something illegal (an "exception"). */
#include "x86.h"

struct idt_entry { u16 low; u16 selector; u8 ist, type; u16 mid; u32 high, zero; } __attribute__((packed));
static struct idt_entry idt[256];
extern u64 isr_table[];

#define YIELD_VECTOR 48
#define CALL_VECTOR  128        /* entry.asm: syscall_entry */
#define APIC_TIMER   49
#define APIC_NOTHING 63

/* --- The APIC: the interrupt controller inside modern CPUs ------------------ */
static bool apic_new_style;
static u64 msr_read(u32 r) { u32 a, d; __asm__ volatile("rdmsr" : "=a"(a), "=d"(d) : "c"(r)); return (u64)d << 32 | a; }
static void msr_write(u32 r, u64 v) { __asm__ volatile("wrmsr" :: "c"(r), "a"((u32)v), "d"((u32)(v >> 32))); }
static u32 apic_read(u32 r) { return apic_new_style ? msr_read(0x800 + (r >> 4)) : *(volatile u32 *)(0xFEE00000UL + r); }
static void apic_write(u32 r, u32 v) { if (apic_new_style) msr_write(0x800 + (r >> 4), v); else *(volatile u32 *)(0xFEE00000UL + r) = v; }

/* UEFI may leave it set up for itself. Make it pass on interrupts from the old
 * controller, which we use for the keyboard and mouse. */
static bool apic_start(void) {
    u32 a = 1, b, c, d;
    __asm__("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    if (!(d & 1 << 9) || !(msr_read(0x1B) & 1 << 11)) return false;    /* none, or off: then nothing is in the way */
    apic_new_style = msr_read(0x1B) & 1 << 10;
    apic_write(0x320, 1 << 16);             /* its timer: off */
    apic_write(0x350, 0x700);               /* first wire: the old controller */
    apic_write(0x360, 0x400);               /* second wire: hardware failures */
    apic_write(0x80, 0);
    apic_write(0xF0, 0x100 | APIC_NOTHING);
    return true;
}
/* Newer PCs may have no old-style timer. Then we use the APIC's, and measure it
 * against the CPU's counter, which uefi/uefi.c has timed for us. */
static void apic_timer(void) {
    u64 wait = boot_cycles_per_second() / HZ;
    apic_write(0x3E0, 3);                   /* count every 16th beat */
    apic_write(0x380, 0xFFFFFFFF);
    for (u64 start = cpu_cycles(); cpu_cycles() - start < wait; ) {}
    u32 beats = 0xFFFFFFFF - apic_read(0x390);
    apic_write(0x320, 1 << 17 | APIC_TIMER);
    apic_write(0x380, beats);
}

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
static struct frame *dispatch(struct frame *f) {
    if (f->number == CALL_VECTOR) { interrupts_on(); program_call(f); lock(); return f; }
    if (f->number < 32) {
        u64 address = 0;
        if (f->number == 14) {
            __asm__ volatile("mov %%cr2,%0" : "=r"(address));
            if (address >= USER_START && address < USER_END) {
                u64 was = f->rflags & 0x200;
                if (was) interrupts_on();
                bool fixed = program_fault(address, f->error & 2, f->error & 16);
                lock();
                if (fixed) return f;
            }
        }
        if (f->cs & 3 || (address >= USER_START && address < USER_END && program_here())) { interrupts_on(); program_crash(exception_names[f->number] ? exception_names[f->number] : "Unknown exception", f->rip, address); }
        const char *n = exception_names[f->number];
        crash(n ? n : "Unknown exception", f);
    }
    if (f->number == YIELD_VECTOR) return schedule(f, false);

    if (f->number == APIC_TIMER) { apic_write(0xB0, 0); return schedule(f, true); }
    if (f->number > YIELD_VECTOR) return f;

    int irq = f->number - 32;
    if (irq == 7 || irq == 15) {            /* the chip sometimes invents these */
        u16 port = irq == 7 ? 0x20 : 0xA0;
        outb(port, 0x0B);
        if (!(inb(port) & 0x80)) { if (irq == 15) outb(0x20, 0x20); return f; }
    }
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);                       /* "handled, send me the next one" */
    if (irq == 0) return schedule(f, true);
    if (irq == 1 || irq == 12) ps2_irq();
    return f;
}

struct frame *interrupt_dispatch(struct frame *f) {
    struct frame *next = dispatch(f);
    if (next == f && f->cs & 3) program_check();
    return next;
}

void cpu_init(void) {
    programs_init();
    for (int i = 0; i < 64; i++) {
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
    outb(0x21, 0xF8); outb(0xA1, 0xEF);     /* listen to timer, keyboard and mouse only */

    u32 divisor = 1193182 / HZ;
    outb(0x43, 0x36); outb(0x40, divisor & 0xFF); outb(0x40, divisor >> 8);
    ps2_start();
    bool apic = apic_start();
    __asm__ volatile("sti");

    u64 start = cpu_cycles(), before = ticks;   /* is that timer really there? */
    while (ticks == before && cpu_cycles() - start < 400000000) {}
    if (ticks != before) return;
    if (!apic || !boot_cycles_per_second()) panic("This computer has no timer that we can use");
    outb(0x21, 0xF9);
    apic_timer();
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
