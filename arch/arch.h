/* THE MIRROR LINE. Everything above it (kernel/, apps/) is the same on every
 * computer. Everything below it (arch/NAME/) knows one kind of hardware.
 * To support a new kind of computer, write these functions for it. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;

#if defined __wasm__ || defined ON_THIS_COMPUTER     /* a web page, or tests/host: nothing can interrupt us */
#define ARCH_NAME "web"
static inline u64 lock(void) { return 0; }
static inline void unlock(u64 f) { (void)f; }
#elif defined __x86_64__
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

/* Long loops call this. Only computers that cannot interrupt us need it. */
#ifdef __wasm__
#define breathe() cpu_yield()
#else
#define breathe() ((void)0)
#endif

/* Memory: call add() for each range, usable or reserved */
void arch_memory(void (*add)(u64 base, u64 length, bool usable));

/* Devices */
void display_init(void);
void display_cell(int row, int col, u8 ch, u8 attr);
void display_cursor(int row, int col, bool visible);
void display_flush(void);                   /* make sure everything drawn is visible */
void display_start(void);                   /* called once tasks can run */
void debug_putc(char c);                    /* a side channel for logs, if there is one */
bool disk_read(u32 sector, void *buf, u32 count);
bool disk_write(u32 sector, const void *buf, u32 count);
struct datetime clock_read(void);

/* --- Programs ---------------------------------------------------------------
 * A program runs with fewer rights than the kernel, in a map of memory of its
 * own: a tree of tables that says where each 4 KB page really is. An entry
 * without PTE_ON means nothing to the CPU, so what it holds is up to us. */
struct frame;
#define PTE_ON 1UL
#ifdef __x86_64__
#define USER_START   0x100000000000UL
#define USER_END     0x200000000000UL
#define TABLE_SHIFT  39
#define TABLE_FLAGS  7UL
#define PTE_SEEN     (1UL << 5)             /* the CPU sets it when the page is used */
#define PTE_OWN      (1UL << 9)             /* ours: what is in it exists nowhere else */
#define PTE_WHERE    0x000FFFFFFFFFF000UL
static inline u64 pte_make(void *page, bool w, bool x) { return (u64)page | PTE_ON | 4 | PTE_SEEN | (w ? 2 : 0) | (x ? 0 : 1UL << 63); }
static inline bool pte_writable(u64 e) { return e & 2; }
#else
#define USER_START   0x1000000000UL
#define USER_END     0x7000000000UL
#define TABLE_SHIFT  30
#define TABLE_FLAGS  3UL
#define PTE_SEEN     (1UL << 10)
#define PTE_OWN      (1UL << 55)
#define PTE_WHERE    0x0000FFFFFFFFF000UL
static inline u64 pte_make(void *page, bool w, bool x) { return (u64)page | 3 | 1 << 6 | (w ? 0 : 1 << 7) | 3 << 8 | PTE_SEEN | 1 << 11 | 1UL << 53 | (x ? 0 : 1UL << 54); }
static inline bool pte_writable(u64 e) { return !(e & 1 << 7); }
#endif
u64  *arch_tables(void);                    /* the kernel's own tree, whose part is the same in every program's */
void  arch_use_tables(u64 *top);
void  arch_forget(u64 address);             /* its entry changed; the CPU may remember the old one */
struct thread { u8 fp[544] __attribute__((aligned(16))); u64 tls, sp; };    /* what the kernel itself never touches */
void  arch_thread_init(struct thread *t);
void  arch_switch(struct thread *from, struct thread *to, void *stack_top);     /* [interrupts off] either may be NULL */
void  program_tls(u64 value);               /* the running thread's own data is there now */
struct frame *frame_user(void *stack_top, u64 pc, u64 sp);
struct frame *frame_copy(void *stack_top, const struct frame *f, u64 sp);
u64   frame_call(const struct frame *f, u64 args[6]);       /* which system call, and with what */
void  frame_answer(struct frame *f, u64 value);
u64   frame_pc(const struct frame *f);
void  interrupts_on(void);

/* What arch code calls in return */
bool program_here(void);                    /* is the current task part of a program? */
bool program_fault(u64 address, bool write, bool execute);  /* true: fixed, carry on */
void program_call(struct frame *f);
__attribute__((noreturn)) void program_crash(const char *why, u64 pc, u64 address);
void program_check(void);                   /* before going back to a program: should it stop? */
struct frame *schedule(struct frame *f, bool timer_tick);
void key_push(int key);
/* A key by its number: 1-83 are where they were on the first PCs. */
enum { K_TAB = 15, K_V = 47, K_ENTER = 28, K_CTRL = 29, K_SHIFT_LEFT = 42, K_SLASH = 53, K_SHIFT_RIGHT = 54, K_ALT = 56, K_SPACE = 57, K_CAPS = 58, K_F3 = 61,
       K_HOME = 102, K_UP = 103, K_LEFT = 105, K_RIGHT = 106, K_END = 107, K_DOWN = 108, K_DELETE = 111, K_SUPER = 125 };
void key_event(int key, bool down);
/* From desktop/, which may have been left out: see kernel/gfx.c */
/* buttons: 1 left, 2 right */
void pointer_moved(int dx, int dy, int buttons);
void pointer_at(int x, int y, int buttons);
void pointer_wheel(int notches);            /* down is positive */
bool desktop_key(int key, bool down);       /* true: the desktop used it up */
bool desktop_char(int key);
__attribute__((noreturn)) void crash_screen(const char *title, const char *const *names,
                                            const u64 *values, int count, u64 pc);

/* --- Finding hardware ------------------------------------------------------
 * "Virtio" devices are the simple, standard ones that emulators offer. They
 * work the same everywhere once arch code can reach their registers. */
struct device {
    char place[12];                         /* where it is plugged in */
    u32 vendor, product;                    /* 0 if it has no ID */
    u32 class;                              /* PCI class and subclass, e.g. 0x0200 = network */
    u32 virtio;                             /* 1 network, 2 disk, 4 random numbers; 0 = not virtio */
    u64 base;                               /* where a virtio device's registers are */
    const char *name;                       /* only for parts we know without asking */
};
void arch_devices(void (*found)(const struct device *d));
enum virtio_reg { V_FEATURES, V_ACCEPT, V_QUEUE_SELECT, V_QUEUE_SIZE, V_QUEUE_PAGE, V_NOTIFY, V_STATUS };
u32  virtio_get(u64 base, enum virtio_reg reg);
void virtio_set(u64 base, enum virtio_reg reg, u32 value);
u8   virtio_config(u64 base, int offset);
void virtio_queue_size(u64 base, u32 size); /* some buses let us choose it */

bool cpu_random(u64 *out);                  /* a hardware random number, if the CPU can */
void cpu_sync_code(void *start, size_t n);  /* we wrote instructions there; make them runnable */

/* A screen made of pixels, if there is one. May be asked again later. */
struct screen_info { u32 *pixels; int width, height, pitch; bool swapped; };
bool arch_framebuffer(struct screen_info *out);
