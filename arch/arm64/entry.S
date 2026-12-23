// The first code to run on an ARM computer, and the low-level part of
// interrupts. The mirror image of arch/x86_64/entry.asm.
.section .text.start, "ax"
.global _start
_start:
    msr daifset, #15
    mrs x0, mpidr_el1               // only the first CPU core continues
    and x0, x0, #0xFF
    cbnz x0, hang
    mrs x0, CurrentEL               // we expect to be started at kernel level (EL1)
    cmp x0, #4
    b.ne hang
    ldr x0, =boot_stack_top
    mov sp, x0
    ldr x0, =__bss_start
    ldr x1, =__bss_end
1:  cmp x0, x1
    b.hs 2f
    stp xzr, xzr, [x0], #16
    b 1b
2:  ldr x0, =vectors
    msr vbar_el1, x0
    bl mmu_init
    bl kmain
hang:
    wfi
    b hang

.text
// Save every register, in the order of struct frame in cpu.c.
.macro ENTRY kind
    .balign 128
    sub sp, sp, #288
    stp x0, x1, [sp]
    mov x0, #\kind
    b save_and_dispatch
.endm

.balign 2048
vectors:                            // the CPU jumps to a fixed slot for each kind of event
    ENTRY 2; ENTRY 2; ENTRY 2; ENTRY 2      // from the wrong stack: never
    ENTRY 0; ENTRY 1; ENTRY 2; ENTRY 2      // from the kernel: exception, interrupt
    ENTRY 3; ENTRY 1; ENTRY 2; ENTRY 2      // from programs
    ENTRY 2; ENTRY 2; ENTRY 2; ENTRY 2

save_and_dispatch:
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    stp x8, x9, [sp, #64]
    stp x10, x11, [sp, #80]
    stp x12, x13, [sp, #96]
    stp x14, x15, [sp, #112]
    stp x16, x17, [sp, #128]
    stp x18, x19, [sp, #144]
    stp x20, x21, [sp, #160]
    stp x22, x23, [sp, #176]
    stp x24, x25, [sp, #192]
    stp x26, x27, [sp, #208]
    stp x28, x29, [sp, #224]
    mrs x1, elr_el1
    stp x30, x1, [sp, #240]
    mrs x1, spsr_el1
    stp x1, x0, [sp, #256]
    mrs x1, esr_el1
    mrs x2, far_el1
    stp x1, x2, [sp, #272]
    mov x0, sp
    bl interrupt_dispatch
    // As on the PC: dispatch returned the stack to resume from.
    mov sp, x0
    ldp x30, x1, [sp, #240]
    msr elr_el1, x1
    ldr x1, [sp, #256]
    msr spsr_el1, x1
    ldp x2, x3, [sp, #16]
    ldp x4, x5, [sp, #32]
    ldp x6, x7, [sp, #48]
    ldp x8, x9, [sp, #64]
    ldp x10, x11, [sp, #80]
    ldp x12, x13, [sp, #96]
    ldp x14, x15, [sp, #112]
    ldp x16, x17, [sp, #128]
    ldp x18, x19, [sp, #144]
    ldp x20, x21, [sp, #160]
    ldp x22, x23, [sp, #176]
    ldp x24, x25, [sp, #192]
    ldp x26, x27, [sp, #208]
    ldp x28, x29, [sp, #224]
    ldp x0, x1, [sp]
    add sp, sp, #288
    eret

// Decimals: 32 registers of 16 bytes, which only programs use.
.arch_extension fp
.arch_extension simd
.global fp_save, fp_load
.macro ALL_FP op
    \op q0, q1, [x0]
    \op q2, q3, [x0, #32]
    \op q4, q5, [x0, #64]
    \op q6, q7, [x0, #96]
    \op q8, q9, [x0, #128]
    \op q10, q11, [x0, #160]
    \op q12, q13, [x0, #192]
    \op q14, q15, [x0, #224]
    \op q16, q17, [x0, #256]
    \op q18, q19, [x0, #288]
    \op q20, q21, [x0, #320]
    \op q22, q23, [x0, #352]
    \op q24, q25, [x0, #384]
    \op q26, q27, [x0, #416]
    \op q28, q29, [x0, #448]
    \op q30, q31, [x0, #480]
.endm
fp_save:
    ALL_FP stp
    mrs x1, fpcr
    mrs x2, fpsr
    str x1, [x0, #512]
    str x2, [x0, #520]
    ret
fp_load:
    ALL_FP ldp
    ldr x1, [x0, #512]
    ldr x2, [x0, #520]
    msr fpcr, x1
    msr fpsr, x2
    ret

.bss
.balign 16
.global boot_stack
boot_stack: .skip 16384
boot_stack_top:
.section .note.GNU-stack, "", %progbits
