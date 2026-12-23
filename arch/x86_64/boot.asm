; ============================================================================
; The bootloader. The BIOS loads our first 512 bytes at address 0x7C00 and
; jumps there in 16-bit "real mode", as if it were 1981. This file climbs from
; there to 64-bit mode:
;
;   stage 1  (sector 0)     load stage 2 from disk
;   stage 2  (sectors 1-4)  read the memory map, load the kernel,
;                           16-bit -> 32-bit -> 64-bit, jump to the kernel
;
; Memory while booting:
;   0x05000  memory map from the BIOS (count, then 24-byte entries)
;   0x07C00  this file
;   0x10000  kernel, as read from disk (the BIOS cannot reach above 1 MB)
;   0x70000  page tables
;   0x100000 kernel's final home (1 MB)
; ============================================================================
%define STAGE2_SECTORS 4
%define KERNEL_LBA     (1 + STAGE2_SECTORS)
%define MEMMAP         0x5000
%define KERNEL_TEMP    0x10000
%define KERNEL_FINAL   0x100000
%define PAGE_TABLES    0x70000
; KERNEL_SECTORS is passed in by the Makefile.

org 0x7C00
bits 16

stage1:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00              ; stack grows down, away from our code
    jmp 0:.go                   ; some BIOSes start us at 07C0:0000; force CS=0
.go:
    sti
    cld
    mov [boot_drive], dl        ; the BIOS tells us which disk we came from

    mov word  [dap.count], STAGE2_SECTORS
    mov word  [dap.offset], 0x7E00
    mov word  [dap.segment], 0
    mov dword [dap.lba], 1
    call read_disk
    jmp stage2

; Read sectors using the "disk address packet" below.
read_disk:
    mov ah, 0x42
    mov dl, [boot_drive]
    mov si, dap
    int 0x13
    mov si, msg_disk
    jc fail
    ret

; Print the text at SI, then stop.
fail:
    call print
.halt:
    hlt
    jmp .halt

print:
    lodsb
    test al, al
    jz .done
    mov ah, 0x0E
    xor bx, bx
    int 0x10
    jmp print
.done:
    ret

boot_drive: db 0
msg_disk:   db "Boot failed: cannot read the disk", 0

align 4
dap:                            ; disk address packet for int 13h, AH=42h
    db 16, 0
.count:   dw 0
.offset:  dw 0
.segment: dw 0
.lba:     dq 0

times 510-($-$$) db 0
dw 0xAA55                       ; the magic number that makes a disk bootable

; ----------------------------------------------------------------------------
stage2:
    ; Is this a 64-bit CPU?
    mov eax, 0x80000000
    cpuid
    cmp eax, 0x80000001
    mov si, msg_cpu
    jb fail
    mov eax, 0x80000001
    cpuid
    test edx, 1 << 29
    mov si, msg_cpu
    jz fail

    ; Ask the BIOS which memory is usable (int 15h, EAX=E820h).
    xor ebx, ebx
    xor bp, bp
    mov di, MEMMAP + 8
.e820:
    mov eax, 0xE820
    mov edx, 0x534D4150         ; "SMAP"
    mov ecx, 24
    int 0x15
    jc .e820_done
    cmp eax, 0x534D4150
    jne .e820_done
    inc bp
    add di, 24
    cmp bp, 64
    jae .e820_done
    test ebx, ebx
    jnz .e820
.e820_done:
    movzx eax, bp
    mov [MEMMAP], eax
    test ax, ax
    mov si, msg_mem
    jz fail

    ; Load the kernel, up to 64 sectors (32 KB) at a time.
    mov dword [dap.lba], KERNEL_LBA
    mov word  [dap.offset], 0
    mov word  [dap.segment], KERNEL_TEMP >> 4
    mov cx, KERNEL_SECTORS
.load:
    mov ax, cx
    cmp ax, 64
    jbe .size_ok
    mov ax, 64
.size_ok:
    mov [dap.count], ax
    push ax
    push cx
    call read_disk
    pop cx
    pop ax
    sub cx, ax
    movzx eax, ax
    add [dap.lba], eax
    shl ax, 5                   ; sectors * 512 / 16 = segments
    add [dap.segment], ax
    test cx, cx
    jnz .load

    ; Open address line A20, so that memory above 1 MB is reachable.
    mov ax, 0x2401
    int 0x15
    in al, 0x92
    or al, 2
    and al, 0xFE
    out 0x92, al

    ; Into 32-bit protected mode.
    cli
    lgdt [gdt_pointer]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x18:protected

msg_cpu: db "This computer needs a 64-bit CPU", 0
msg_mem: db "The BIOS gave no memory map", 0

bits 32
protected:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov esp, 0x7C00

    ; Move the kernel to 1 MB.
    mov esi, KERNEL_TEMP
    mov edi, KERNEL_FINAL
    mov ecx, KERNEL_SECTORS * 128
    rep movsd

    ; Build page tables that map the first 4 GB to itself in 2 MB pages.
    mov edi, PAGE_TABLES
    xor eax, eax
    mov ecx, 6 * 1024
    rep stosd
    mov dword [PAGE_TABLES], PAGE_TABLES + 0x1003
    mov edi, PAGE_TABLES + 0x1000
    mov eax, PAGE_TABLES + 0x2003
    mov ecx, 4
.pdpt:
    mov [edi], eax
    add eax, 0x1000
    add edi, 8
    loop .pdpt
    mov edi, PAGE_TABLES + 0x2000
    mov eax, 0x83               ; present, writable, 2 MB page
    mov ecx, 2048
.pd:
    mov [edi], eax
    add eax, 0x200000
    add edi, 8
    loop .pd

    ; Turn on long mode.
    mov eax, PAGE_TABLES
    mov cr3, eax
    mov eax, cr4
    or eax, 1 << 5              ; PAE
    mov cr4, eax
    mov ecx, 0xC0000080         ; the EFER register
    rdmsr
    or eax, 1 << 8              ; long mode enable
    wrmsr
    mov eax, cr0
    or eax, (1 << 31) | (1 << 16) ; paging, and respect read-only pages
    mov cr0, eax
    jmp 0x08:long_mode

bits 64
long_mode:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    xor eax, eax
    mov fs, ax
    mov gs, ax
    mov edi, MEMMAP             ; first argument of kmain
    mov eax, KERNEL_FINAL
    jmp rax

align 8
gdt:
    dq 0
    dq 0x00AF9A000000FFFF       ; 0x08: 64-bit code
    dq 0x00CF92000000FFFF       ; 0x10: data
    dq 0x00CF9A000000FFFF       ; 0x18: 32-bit code
gdt_pointer:
    dw $ - gdt - 1
    dd gdt

times 512 * (1 + STAGE2_SECTORS) - ($ - $$) db 0
