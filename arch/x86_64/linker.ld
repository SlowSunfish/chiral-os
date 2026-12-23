ENTRY(_start)
SECTIONS {
    . = 0x100000;
    __kernel_start = .;
    .text   : { *(.text.start) *(.text .text.*) }
    .rodata : ALIGN(16) { *(.rodata .rodata.*) . = ALIGN(8); commands_start = .; KEEP(*(SORT_BY_NAME(.commands.*))) commands_end = .; }
    .data   : ALIGN(16) { *(.data .data.*) }
    .bss    : ALIGN(4096) { __bss_start = .; *(.bss .bss.*) *(COMMON) . = ALIGN(4096); __bss_end = .; }
    __kernel_end = .;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
