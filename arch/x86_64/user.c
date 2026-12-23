/* Programs on a PC: how they get in and out of the kernel, and what they leave
 * in the CPU that the kernel itself never uses. */
#include "x86.h"

extern u64 gdt[], kernel_stack;                 /* entry.asm */
extern char syscall_entry[];
static struct { u32 reserved0; u64 stack0; u32 rest[23]; } __attribute__((packed)) tss;

static void msr(u32 r, u64 v) { __asm__ volatile("wrmsr" :: "c"(r), "a"((u32)v), "d"((u32)(v >> 32))); }
void interrupts_on(void) { __asm__ volatile("sti"); }

void programs_init(void) {
    tss.rest[22] = sizeof tss << 16;            /* no list of allowed ports: programs may use none */
    u64 a = (u64)&tss;                          /* tells the CPU which stack to use when it leaves a program */
    gdt[5] = 0x0000890000000000UL | (sizeof tss - 1) | (a & 0xFFFFFF) << 16 | (a >> 24 & 0xFF) << 56;
    gdt[6] = a >> 32;
    __asm__ volatile("ltr %w0" :: "r"(0x28));
    msr(0xC0000080, 0xD01);                     /* syscall works, and pages can be "never run this" */
    msr(0xC0000081, 0x08UL << 32);
    msr(0xC0000082, (u64)syscall_entry);
    msr(0xC0000084, 0x47700);                   /* arrive with interrupts off */
    u64 v;
    __asm__ volatile("mov %%cr0, %0" : "=r"(v)); v = (v & ~(1UL << 2 | 1UL << 3)) | 1 << 1 | 1 << 5 | 1 << 16; __asm__ volatile("mov %0, %%cr0" :: "r"(v));
    __asm__ volatile("mov %%cr4, %0" : "=r"(v)); v |= 1 << 9 | 1 << 10; __asm__ volatile("mov %0, %%cr4" :: "r"(v));
}
u64 *arch_tables(void) { return start_tables(); }
void arch_use_tables(u64 *top) { __asm__ volatile("mov %0, %%cr3" :: "r"(top) : "memory"); }
void arch_forget(u64 address) { __asm__ volatile("invlpg (%0)" :: "r"(address) : "memory"); }

void arch_thread_init(struct thread *t) {
    memset(t, 0, sizeof *t);
    *(u16 *)t->fp = 0x37F; *(u32 *)(t->fp + 24) = 0x1F80;
}
void arch_switch(struct thread *from, struct thread *to, void *stack_top) {
    if (from) __asm__ volatile("fxsaveq %0" : "=m"(from->fp));
    if (!to) return;
    __asm__ volatile("fxrstorq %0" :: "m"(to->fp));
    msr(0xC0000100, to->tls);
    tss.stack0 = kernel_stack = (u64)stack_top;
}
void program_tls(u64 v) { msr(0xC0000100, v); }
struct frame *frame_user(void *stack_top, u64 pc, u64 sp) {
    struct frame *f = (struct frame *)stack_top - 1;
    memset(f, 0, sizeof *f);
    f->rip = pc; f->cs = 0x23; f->ss = 0x1B; f->rsp = sp; f->rflags = 0x202;
    return f;
}
struct frame *frame_copy(void *stack_top, const struct frame *from, u64 sp) {
    struct frame *f = (struct frame *)stack_top - 1;
    *f = *from;
    f->rsp = sp; f->rax = 0;
    return f;
}
u64 frame_call(const struct frame *f, u64 a[6]) { a[0] = f->rdi; a[1] = f->rsi; a[2] = f->rdx; a[3] = f->r10; a[4] = f->r8; a[5] = f->r9; return f->rax; }
void frame_answer(struct frame *f, u64 v) { f->rax = v; }
u64 frame_pc(const struct frame *f) { return f->rip; }
