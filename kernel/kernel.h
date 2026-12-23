#pragma once
#include "../arch/arch.h"
#include <stdarg.h>

#define OS_NAME    "Chiral OS"
#define OS_VERSION "0.7"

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
enum { KEY_UP = 0x100, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_HOME, KEY_END, KEY_DELETE, KEY_BACK, KEY_FORWARD };
#define CTRL(c) ((c) & 0x1F)
int  key_poll(void);            /* a key, or -1 if none is waiting */
int  key_wait(void);
void key_deliver(int key);       /* to whoever reads keys, past the desktop */
bool key_cancel(void);          /* was Ctrl+C pressed? (for long commands in the shell) */

/* --- task.c -------------------------------------------------------------- */
#define HZ 100                  /* timer ticks per second */
#define MAX_TASKS 64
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
    struct capture *out;        /* if set, what this task prints goes here, not on screen */
    bool protected;             /* cannot be stopped with kill */
    struct program *prog;       /* if it belongs to one: see program.c */
    struct thread *thread;
    u64 waits_for;              /* an address in its memory; 0 = nothing */
    u64 clear_at;               /* where to write 0 when it ends */
};
struct capture { char *text; size_t used, size; };
extern struct task tasks[MAX_TASKS];
extern volatile u64 ticks;
void tasks_init(void);
int  task_spawn(const char *name, void (*entry)(int), int arg);
bool task_kill(int id);
void task_sleep(u64 n_ticks);
__attribute__((noreturn)) void task_end(void);
/* A thread of a program: starts at pc, or as a copy of the one in from. */
int  task_adopt(const char *name, struct program *p, struct thread *t, const struct frame *from, u64 pc, u64 sp);
void program_switch(struct task *to, void *stack_top);      /* [interrupts off] about to run this one */
void program_kill(struct program *p);
int  task_count(void);
struct task *task_current(void);
int  task_spawn_protected(const char *name, void (*entry)(int), int arg);

/* --- fs.c ---------------------------------------------------------------- */
#define MAX_FILES 64
#define MAX_NAME  32
#define MAX_FILE_SIZE 32768     /* of the small ones, kept in memory. Bigger ones stay on the disk */
#define MAX_BIG_FILE (1u << 30)
struct file { char name[MAX_NAME]; u32 size, used;  /* used: 0 no, 1 yes, 2 in the trash */
     u32 first;                 /* a big one's first sector; 0 for small ones */
     u8 reserved[20]; };
extern struct file files[MAX_FILES];
void fs_init(void);
bool fs_on_disk(void);
struct file *fs_find(const char *name);
/* All of it. A big one is fetched and kept until fs_unlock; NULL if it does not fit in memory (8 MB at most). */
const u8 *fs_data(const struct file *f);
bool fs_read(const struct file *f, u32 at, void *to, u32 n);     /* just a part; no need for it to fit in memory */
extern u8 fs_busy[MAX_FILES];   /* how many running programs use it. Such a file cannot be changed. */
/* Tasks share the files, so hold this lock while you use what fs_find and
 * fs_data return. fs_write and fs_remove take it by themselves. */
void fs_lock(void);
void fs_unlock(void);
/* A few settings live in the disk's header, where no file command can see them. */
struct settings { u8 link_key[32]; char link_name[16]; u8 has_key, link_on;
    u8 ui_used, ui_light, ui_accent, ui_motion, ui_speed, ui_left, ui_blur, ui_open, ui_tour, ui_often[8];     /* the desktop */
    u8 ui_place[7][4], ui_where[7], ui_widget[4], ui_quiet, ui_contrast;    /* windows (in 8 dots), widgets */
    u8 ui_place2[4], ui_where2;                     /* the browser's window */
    u8 unused[7]; };
extern struct settings settings;
bool settings_save(void);
/* These return NULL on success, or what went wrong. */
const char *fs_write(const char *name, const void *data, size_t size);
const char *fs_remove(const char *name);
const char *fs_set_state(int slot, int used);       /* to the trash, back, or gone for good */
const char *fs_rename(int slot, const char *name);

/* --- Commands ------------------------------------------------------------
 * Any file can add a command to the shell with COMMAND(...). The linker
 * collects them, so leaving a file out of the build removes its command and
 * nothing else has to change. That is how the core stays small. */
struct command { const char *name, *usage, *help; void (*run)(char *arg); bool local; };
#define COMMAND(name, usage, help, run)       COMMAND_(name, usage, help, run, false)
/* For commands that need this computer's own screen and keyboard. */
#define LOCAL_COMMAND(name, usage, help, run) COMMAND_(name, usage, help, run, true)
#ifdef __wasm__                     /* its linker cannot collect them, so each one signs itself up */
extern struct command commands_start[];
extern int commands_n;
#define commands_end (commands_start + commands_n)
#define COMMAND_(name, usage, help, run, local) \
    __attribute__((constructor)) static void sign_up_##name(void) { commands_start[commands_n++] = (struct command){ #name, usage, help, run, local }; }
#else
#define COMMAND_(name, usage, help, run, local) \
    static const struct command command_##name \
    __attribute__((used, section(".commands." #name), aligned(8))) = { #name, usage, help, run, local }
extern const struct command commands_start[], commands_end[];
#endif
void error(const char *what, const char *why);
char *split(char *s);           /* cuts off the first word; returns the rest */

bool shell_submit(const char *line);     /* type a command for the user, if the shell is free */
void desktop_start(void);
bool run_command(char *line, bool remote);

void bar_start(void);
void shell(void);

/* --- random.c ------------------------------------------------------------ */
void random_mix(const void *data, size_t n);    /* stir something unpredictable in */
void random_bytes(void *out, size_t n);
bool random_good(void);                         /* enough was stirred in to make secrets */
void random_key_pressed(void);
extern bool (*random_device)(void *out, size_t n);  /* set by a hardware driver */

/* --- link.c -------------------------------------------------------------- */
struct link_peer { u32 id; char name[16], arch[8]; };
enum { LINK_RUN = 3, LINK_PUT, LINK_GET, LINK_CLIP };
void link_init(void);
int  link_peers(struct link_peer *out, int max);    /* who is connected right now */
/* Ask a peer for something and wait. NULL on success, with *reply to kfree. */
const char *link_request(u32 peer, int kind, const void *data, size_t n, u8 **reply, size_t *reply_n);
const char *link_turn(bool on);
bool link_is_on(void);
const char *link_send_file(u32 peer, const char *name, bool replace);
extern volatile u32 link_files_received, link_clips_received;
extern char link_last_file[MAX_NAME];
void link_remote(char *line);                       /* "NAME COMMAND" */

/* --- clip.c -------------------------------------------------------------- */
#define MAX_CLIP 4096
size_t clip_get(char *out);                         /* out has room for MAX_CLIP */
extern volatile u32 clip_changes;                   /* goes up with every copy */
void clip_set(const char *text, size_t n);          /* what a peer sent us */
void clip_copy(const char *text, size_t n);         /* what the user copied: tell peers too */
void link_clip(const char *text, size_t n);
