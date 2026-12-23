/* Layout of a .drv file: a small header, then code and data. */
SECTIONS {
    . = 0;
    .header : {
        LONG(0x56524443) LONG(1)
        LONG(__file_end) LONG(__memory_end)
        LONG(driver_main) LONG(__fix_start) LONG(__fix_end) LONG(0)
    }
    .text   : { *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data   : ALIGN(16) { *(.data .data.*) *(.got .got.*) }
    .rela.dyn : ALIGN(8) { __fix_start = .; *(.rela.*) __fix_end = .; }
    .extra  : { *(.dynamic) *(.dynsym) *(.dynstr) *(.hash) *(.gnu.hash) *(.gnu.version*) *(.interp) }
    .end    : ALIGN(8) { QUAD(0) . = ALIGN(16); __file_end = .; }    /* real bytes, so the file is this long */
    .bss    : ALIGN(16) { *(.bss .bss.*) *(COMMON) }
    __memory_end = .;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
