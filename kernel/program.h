#pragma once
#include "kernel.h"
/* Programs: files that run outside the kernel, each in memory of its own. */
#define DEFAULT_LIMIT_MB 100
#define MAX_HANDLES 64
struct area {                       /* a stretch of a program's memory */
    u64 start, end;
    struct area *next;
    bool read, write, run;
    int file;                       /* a slot in files[], or -1 */
    u32 offset, file_n;             /* where in the file, and for how many bytes; zeros after that */
};
enum handle_kind { H_SCREEN = 1, H_FILE, H_RANDOM, H_NOTHING, H_COUNTER, H_TIMER, H_PIPE };
struct pipe { u8 text[4096]; u32 in, out; int readers, writers; };
struct handle { enum handle_kind kind; int refs, file; u64 at, size, room; u8 *text; bool write, append, impatient, one_by_one, made_up; char name[MAX_NAME];
    u64 count, due, every;          /* a counter's value; when a timer goes off next, and how often (ns) */
    struct pipe *pipe; };
struct program {
    char name[16], why[96];
    u64 *top;                       /* its tables */
    struct area *areas;
    u64 pages, tables, limit;       /* pages it holds now, and the most it may */
    u64 squeezed, squeezed_bytes;   /* pages that are packed, and what they still cost */
    u64 faults, squeezes, wakes, most;
    u64 hand;                       /* where the search for unused pages left off */
    u64 eased, refused; int stuck;  /* this time around: pages put away, and pages that would not pack */
    int lock_owner;
    int threads, code;
    volatile bool dying, done;
    bool detached;
    u64 brk_start, brk, entry;
    struct handle *handles[MAX_HANDLES];
    u64 signals[65][4];             /* what it wants done about each; remembered, but only the deadly ones exist so far */
};
#define MAX_PROGRAMS 8
extern struct program *programs[MAX_PROGRAMS];
/* squeeze.c */
u32   pack_page(const u8 *in, u8 *out);         /* its size, or 0: not worth it */
void  unpack_page(const u8 *in, u8 *out);
void *store_put(const void *data, u32 n, u32 *costs);
u32   store_free(void *p);
/* program.c */
void  program_lock(struct program *p);
void  program_unlock(struct program *p);
bool  area_add(struct program *p, struct area a);
u64   area_gap(struct program *p, u64 near, u64 size);
void  area_drop(struct program *p, u64 start, u64 end);
long  area_protect(struct program *p, u64 start, u64 end, bool r, bool w, bool x);
void  area_empty(struct program *p, u64 start, u64 end);        /* give the pages back, keep the area */
long  area_move(struct program *p, u64 from, u64 old, u64 size, bool may_move);
bool  user_ok(struct program *p, u64 at, u64 n, bool write);
__attribute__((noreturn)) void program_leave(void);
int   futex_wake(struct program *p, u64 at, int n);
void  handle_close(struct handle *h);
u64   nanoseconds(void);
