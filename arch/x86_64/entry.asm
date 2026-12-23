; The first kernel code to run, and the low-level part of interrupts.
bits 64
default abs
extern kmain, boot_early, interrupt_dispatch, __bss_start, __bss_end
global _start, isr_table, gdt, kernel_stack, syscall_entry

section .text.start
_start:
    cli
    mov rsp, boot_stack_top
    lgdt [gdt_pointer]          ; our own segments; the startup code's may be overwritten
    push 0x08
    push .segments
    retfq
.segments:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    xor eax, eax
    mov fs, ax
    mov gs, ax
    mov r12, rdi                ; keep the address of struct boot_info
    mov rdi, __bss_start        ; C expects zeroed globals; nobody else does it
    mov rcx, __bss_end
    sub rcx, rdi
    xor eax, eax
    rep stosb
    mov rdi, r12
    call boot_early
    call kmain
.hang:
    hlt
    jmp .hang

section .text
; Numbers 0-31 are exceptions, 32-47 devices, the rest our own.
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
%rep 64
    STUB i
%assign i i+1
%endrep

; A program asks the kernel for something. The CPU changes almost nothing, not
; even the stack, so we build by hand what an interrupt would have left.
syscall_entry:
    mov [user_stack], rsp
    mov rsp, [kernel_stack]
    push 0x1B
    push qword [user_stack]
    push r11
    push 0x23
    push rcx
    push 0
    push 128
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

section .data
align 8
gdt:
    dq 0
    dq 0x00AF9A000000FFFF       ; 0x08: 64-bit code
    dq 0x00CF92000000FFFF       ; 0x10: data
    dq 0x00CFF2000000FFFF       ; 0x18: data for programs
    dq 0x00AFFA000000FFFF       ; 0x20: code for programs
    dq 0, 0                     ; 0x28: filled in by user.c
gdt_pointer:
    dw $ - gdt - 1
    dq gdt
section .rodata
align 8
isr_table:
%assign i 0
%rep 64
    dq isr %+ i
%assign i i+1
%endrep

section .bss
align 16
user_stack: resq 1
kernel_stack: resq 1
boot_stack: resb 16384
global boot_stack
boot_stack_top:

section .note.GNU-stack noalloc noexec nowrite progbits
