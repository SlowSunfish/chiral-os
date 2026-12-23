/* What the startup code found out. boot.asm (old BIOS) and uefi/uefi.c (modern PCs)
 * both fill this in, so the kernel need not care which one started it. */
#pragma once
#include <stdint.h>
#define BOOT_MAGIC 0x4C524843           /* "CHRL" */
#define BOOT_RANGES 128
struct boot_info {
    uint32_t magic, ranges;
    uint64_t pixels;                    /* 0: text only */
    uint32_t width, height, pitch, swapped;     /* pitch in bytes */
    uint64_t cycles_per_second;         /* of the CPU's counter; 0 if not measured */
    struct { uint64_t base, length; uint32_t type, extra; } range[BOOT_RANGES];     /* type 1: usable */
};
