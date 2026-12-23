#pragma once
#include "../arch/arch.h"
#include <stdarg.h>

#define OS_NAME    "Chiral OS"
#define OS_VERSION "0.2"

/* --- string.c ------------------------------------------------------------ */
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
int   memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int   strcmp(const char *a, const char *b);
int   strncmp(const char *a, const char *b, size_t n);
void  strlcpy(char *d, const char *s, size_t size);
bool  parse_int(const char *s, int *out);

/* --- screen.c ------------------------------------------------------------ */
enum { BLACK, BLUE, GREEN, CYAN, RED, MAGENTA, BROWN, LGRAY,
       DGRAY, LBLUE, LGREEN, LCYAN, LRED, PINK, YELLOW, WHITE };
#define ATTR(fg, bg) ((u8)((bg) << 4 | (fg)))
#define COLS 80
#define ROWS 25                 /* row 0 is the status bar */
extern u16 screen_cells[ROWS * COLS];   /* color << 8 | character */
void screen_init(void);
void screen_clear(void);
void set_color(u8 fg);
void putc(char c);
void puts(const char *s);
void kprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int  ksnprintf(char *buf, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void put_at(int row, int col, char c, u8 attr);
void text_at(int row, int col, const char *s, u8 attr);
void cursor_at(int row, int col);
void cursor_show(bool on);

/* --- panic.c ------------------------------------------------------------- */
__attribute__((noreturn)) void panic(const char *why);

/* --- memory.c ------------------------------------------------------------ */
#define PAGE 4096UL
void  memory_init(void);
void *pages_alloc(size_t count);
void  pages_free(void *p, size_t count);
void *kmalloc(size_t n);
void  kfree(void *p);
struct mem_stats { u64 total, used, kernel, heap_total, heap_used; };
struct mem_stats memory_stats(void);

/* --- keys.c -------------------------------------------------------------- */
enum { KEY_UP = 0x100, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_HOME, KEY_END, KEY_DELETE };
#define CTRL(c) ((c) & 0x1F)
int  key_poll(void);            /* a key, or -1 if none is waiting */
int  key_wait(void);

/* --- task.c -------------------------------------------------------------- */
#define HZ 100                  /* timer ticks per second */
#define MAX_TASKS 16
enum task_state { T_FREE, T_READY, T_SLEEPING, T_DEAD };
struct task {
    int id;
    char name[16];
    enum task_state state;
    struct frame *frame;        /* where to resume it */
    u64 wake_at, cpu_ticks;
    u8 *stack;
    void (*entry)(int);
    int arg;
};
extern struct task tasks[MAX_TASKS];
extern volatile u64 ticks;
void tasks_init(void);
int  task_spawn(const char *name, void (*entry)(int), int arg);
bool task_kill(int id);
void task_sleep(u64 n_ticks);
int  task_count(void);

/* --- fs.c ---------------------------------------------------------------- */
#define MAX_FILES 64
#define MAX_NAME  32
#define MAX_FILE_SIZE 4096
struct file { char name[MAX_NAME]; u32 size, used; u8 reserved[24]; };
extern struct file files[MAX_FILES];
void fs_init(void);
bool fs_on_disk(void);
struct file *fs_find(const char *name);
const u8 *fs_data(const struct file *f);
/* These return NULL on success, or what went wrong. */
const char *fs_write(const char *name, const void *data, size_t size);
const char *fs_remove(const char *name);

/* --- Commands ------------------------------------------------------------
 * Any file can add a command to the shell with COMMAND(...). The linker
 * collects them, so leaving a file out of the build removes its command and
 * nothing else has to change. That is how the core stays small. */
struct command { const char *name, *usage, *help; void (*run)(char *arg); };
#define COMMAND(name, usage, help, run) \
    static const struct command command_##name \
    __attribute__((used, section(".commands." #name), aligned(8))) = { #name, usage, help, run }
extern const struct command commands_start[], commands_end[];
void error(const char *what, const char *why);
char *split(char *s);           /* cuts off the first word; returns the rest */

void bar_start(void);
void shell(void);
