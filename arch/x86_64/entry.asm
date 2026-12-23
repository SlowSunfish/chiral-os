; The first kernel code to run, and the low-level part of interrupts.
bits 64
extern kmain, interrupt_dispatch, bios_memory_map, __bss_start, __bss_end
global _start, isr_table

section .text.start
_start:
    mov rsp, boot_stack_top
    mov r12, rdi                ; keep the memory map's address
    mov rdi, __bss_start        ; C expects zeroed globals; nobody else does it
    mov rcx, __bss_end
    sub rcx, rdi
    xor eax, eax
    rep stosb
    mov [bios_memory_map], r12
    call kmain
.hang:
    hlt
    jmp .hang

section .text
; Every interrupt lands in its own stub, which pushes its number and joins the
; common path. The CPU pushes an error code for a few exceptions; for the rest
; we push a 0 so that the stack always looks like struct frame.
%macro STUB 1
isr%1:
%if !(%1 == 8 || (%1 >= 10 && %1 <= 14) || %1 == 17 || %1 == 21 || %1 == 29 || %1 == 30)
    push 0
%endif
    push %1
    jmp isr_common
%endmacro

%assign i 0
%rep 49
    STUB i
%assign i i+1
%endrep

isr_common:
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    cld
    mov rdi, rsp
    call interrupt_dispatch
    ; THE TRICK BEHIND MULTITASKING: dispatch returns the stack to resume from.
    ; If that is another task's stack, we "return" into that task.
    mov rsp, rax
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    add rsp, 16                 ; drop the number and the error code
    iretq

section .rodata
isr_table:
%assign i 0
%rep 49
    dq isr %+ i
%assign i i+1
%endrep

section .bss
align 16
boot_stack: resb 16384
global boot_stack
boot_stack_top:

section .note.GNU-stack noalloc noexec nowrite progbits
