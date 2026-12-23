/* THE MIRROR LINE. Everything above it (kernel/, apps/) is the same on every
 * computer. Everything below it (arch/NAME/) knows one kind of hardware.
 * To support a new kind of computer, write these functions for it. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;

#ifdef __x86_64__
#define ARCH_NAME "x86_64"
static inline u64 lock(void) { u64 f; __asm__ volatile("pushfq; popq %0; cli" : "=r"(f) :: "memory"); return f; }
static inline void unlock(u64 f) { __asm__ volatile("pushq %0; popfq" :: "r"(f) : "memory", "cc"); }
#else
#define ARCH_NAME "arm64"
static inline u64 lock(void) { u64 f; __asm__ volatile("mrs %0, daif; msr daifset, #2" : "=r"(f) :: "memory"); return f; }
static inline void unlock(u64 f) { __asm__ volatile("msr daif, %0" :: "r"(f) : "memory"); }
#endif
/* lock() turns interrupts off and unlock() puts them back as they were. With
 * one CPU that is all the locking we need: nothing can switch tasks between. */

struct frame;                               /* a paused task's registers; only arch code looks inside */
struct datetime { int year, month, day, hour, minute, second; };

/* CPU */
void cpu_init(void);                        /* interrupts and a timer at HZ ticks a second */
void cpu_idle(void);                        /* sleep until something happens */
void cpu_yield(void);                       /* let the scheduler pick again, now */
void cpu_illegal(void);                     /* run an instruction that does not exist */
u64  cpu_cycles(void);                      /* a fast counter, for random seeds */
void cpu_name(char *buf, size_t size);
__attribute__((noreturn)) void cpu_halt(void);
void cpu_poweroff(void);                    /* these two return only if they fail */
void cpu_reboot(void);
struct frame *frame_create(void *stack_top, void (*entry)(void));

/* Memory: call add() for each range, usable or reserved */
void arch_memory(void (*add)(u64 base, u64 length, bool usable));

/* Devices */
void display_init(void);
void display_cell(int row, int col, u8 ch, u8 attr);
void display_cursor(int row, int col, bool visible);
void display_flush(void);                   /* make sure everything drawn is visible */
void display_start(void);                   /* called once tasks can run */
void debug_putc(char c);                    /* a side channel for logs, if there is one */
bool disk_read(u32 sector, void *buf);
bool disk_write(u32 sector, const void *buf);
struct datetime clock_read(void);

/* What arch code calls in return */
struct frame *schedule(struct frame *f, bool timer_tick);
void key_push(int key);
__attribute__((noreturn)) void crash_screen(const char *title, const char *const *names,
                                            const u64 *values, int count, u64 pc);
