#pragma once
#include "../../kernel/gfx.h"
/* Devices are at fixed addresses on QEMU's "virt" machine. */
#define REG(address) (*(volatile u32 *)(address))
#define GIC_DIST 0x08000000UL       /* interrupt controller */
#define GIC_CPU  0x08010000UL
#define UART     0x09000000UL       /* serial port */
#define RTC      0x09010000UL       /* clock */
#define READ_SYS(name)     ({ u64 v_; __asm__ volatile("mrs %0, " #name : "=r"(v_)); v_; })
#define WRITE_SYS(name, v) __asm__ volatile("msr " #name ", %0" :: "r"((u64)(v)))
void uart_irq(void);
void uart_listen(void);
struct frame { u64 x[31], pc, status, kind, cause, address; };     /* see entry.S */
_Static_assert(sizeof(struct frame) == 288, "entry.S depends on this size");
