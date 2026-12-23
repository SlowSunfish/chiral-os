/* Programs on an ARM computer. The mirror image of arch/x86_64/user.c. */
#include "arm.h"
void fp_save(void *), fp_load(const void *);        /* entry.S */

void interrupts_on(void) { __asm__ volatile("msr daifclr, #2"); }
void arch_use_tables(u64 *top) { __asm__ volatile("dsb ish"); WRITE_SYS(ttbr0_el1, top); __asm__ volatile("isb; tlbi vmalle1; dsb ish; isb"); }
void arch_forget(u64 a) { __asm__ volatile("dsb ishst; tlbi vaae1is, %0; dsb ish; isb" :: "r"(a >> 12 & 0xFFFFFFFFFFFUL)); }
void arch_thread_init(struct thread *t) { memset(t, 0, sizeof *t); }

void arch_switch(struct thread *from, struct thread *to, void *stack_top) {
    (void)stack_top;
    if (from) { fp_save(from->fp); from->tls = READ_SYS(tpidr_el0); from->sp = READ_SYS(sp_el0); }
    if (to) { fp_load(to->fp); WRITE_SYS(tpidr_el0, to->tls); WRITE_SYS(sp_el0, to->sp); }
}
void program_tls(u64 v) { WRITE_SYS(tpidr_el0, v); }
struct frame *frame_user(void *stack_top, u64 pc, u64 sp) {
    (void)sp;                                   /* struct thread holds it: here it is a separate register */
    struct frame *f = (struct frame *)stack_top - 1;
    memset(f, 0, sizeof *f);
    f->pc = pc;
    return f;
}
struct frame *frame_copy(void *stack_top, const struct frame *from, u64 sp) {
    (void)sp;
    struct frame *f = (struct frame *)stack_top - 1;
    *f = *from;
    f->x[0] = 0;
    return f;
}
u64 frame_call(const struct frame *f, u64 a[6]) { for (int i = 0; i < 6; i++) a[i] = f->x[i]; return f->x[8]; }
void frame_answer(struct frame *f, u64 v) { f->x[0] = v; }
u64 frame_pc(const struct frame *f) { return f->pc; }
