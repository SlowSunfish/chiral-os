/* Programs. Each runs in its own memory with fewer rights than the kernel, so
 * when it goes wrong, it ends and Chiral carries on.
 *
 * Nothing is loaded before it is used. A program starts with empty tables; each
 * first touch of a page is a "fault" that brings it in, from the file or as
 * zeros. Every program has a limit. At the limit, pages that it has not used
 * lately make room: what came from its file is simply dropped, the rest is
 * squeezed (squeeze.c), and all of it comes back when touched.
 *
 * The file format is ELF and the calls (calls.c) have the numbers and meanings
 * that Linux gives them, so ordinary compilers can make programs for Chiral. */
#include "program.h"
#ifndef __wasm__

struct program *programs[MAX_PROGRAMS];
#define PTE_KEPT 2UL            /* not on: a page that is there, but may not be touched right now */
#define MMAP_START (USER_START + (16UL << 30))
#define STACK_SIZE (8UL << 20)

void program_lock(struct program *p) {
    int me = task_current()->id;
    for (;;) {
        u64 f = lock();
        if (!p->lock_owner) { p->lock_owner = me + 1; unlock(f); return; }
        unlock(f);
        cpu_yield();
    }
}
void program_unlock(struct program *p) { p->lock_owner = 0; }
static u64 holds(const struct program *p) { return p->pages + p->tables + (p->squeezed_bytes + PAGE - 1) / PAGE; }

/* --- The tables ---------------------------------------------------------------- */
static u64 *entry_of(struct program *p, u64 at, bool create) {
    u64 *t = p->top;
    for (int shift = TABLE_SHIFT; shift > 12; shift -= 9) {
        u64 *e = &t[at >> shift & 511];
        if (!(*e & PTE_ON)) {
            if (!create) return NULL;
            u64 *n = pages_alloc(1);
            if (!n) return NULL;
            memset(n, 0, PAGE);
            p->tables++;
            *e = (u64)n | TABLE_FLAGS;
        }
        t = (u64 *)(*e & PTE_WHERE);
    }
    return &t[at >> 12 & 511];
}
/* The next entry with something in it, at or after *at. */
static u64 *next_entry(struct program *p, u64 *at, u64 end) {
    while (*at < end) {
        u64 *t = p->top;
        int shift = TABLE_SHIFT;
        for (; shift > 12; shift -= 9) {
            u64 e = t[*at >> shift & 511];
            if (!(e & PTE_ON)) break;
            t = (u64 *)(e & PTE_WHERE);
        }
        if (shift > 12) { *at = ((*at >> shift) + 1) << shift; continue; }
        for (u64 i = *at >> 12 & 511; i < 512 && *at < end; i++, *at += PAGE) if (t[i]) return &t[i];
    }
    return NULL;
}
static void free_tables(u64 *t, int shift) {
    for (int i = 0; i < 512; i++) if (shift > 21 && t[i] & PTE_ON) free_tables((u64 *)(t[i] & PTE_WHERE), shift - 9);
    if (shift == 21) for (int i = 0; i < 512; i++) if (t[i] & PTE_ON) pages_free((void *)(t[i] & PTE_WHERE), 1);
    pages_free(t, 1);
}
static void let_go(struct program *p, u64 at, u64 *e) {
    u64 v = *e;
    *e = 0;
    if (v & (PTE_ON | PTE_KEPT)) { if (v & PTE_ON) arch_forget(at); pages_free((void *)(v & PTE_WHERE), 1); p->pages--; }
    else if (v) { p->squeezed_bytes -= store_free((void *)v); p->squeezed--; }
}

/* --- Areas --------------------------------------------------------------------- */
static struct area *area_at(struct program *p, u64 at) { for (struct area *a = p->areas; a && a->start <= at; a = a->next) if (at < a->end) return a; return NULL; }
bool area_add(struct program *p, struct area a) {
    struct area **at = &p->areas, *before = NULL;
    while (*at && (*at)->start < a.start) { before = *at; at = &(*at)->next; }
    if (before && before->end == a.start && before->file < 0 && a.file < 0 && before->read == a.read && before->write == a.write && before->run == a.run) { before->end = a.end; return true; }
    struct area *n = kmalloc(sizeof *n);
    if (!n) return false;
    *n = a; n->next = *at; *at = n;
    if (a.file >= 0) fs_busy[a.file]++;
    return true;
}
static bool area_split(struct program *p, u64 at) {     /* so that an area starts exactly there */
    struct area *a = area_at(p, at);
    if (!a || a->start == at) return true;
    struct area *b = kmalloc(sizeof *b);
    if (!b) return false;
    u32 skip = at - a->start;
    *b = *a;
    b->start = at; a->end = at; a->next = b;
    b->offset += skip; b->file_n = a->file_n > skip ? a->file_n - skip : 0;
    if (a->file_n > skip) a->file_n = skip;
    if (a->file >= 0) fs_busy[a->file]++;
    return true;
}
void area_empty(struct program *p, u64 start, u64 end) { u64 *e; for (u64 at = start; (e = next_entry(p, &at, end)); at += PAGE) let_go(p, at, e); }
void area_drop(struct program *p, u64 start, u64 end) {
    if (!area_split(p, start) || !area_split(p, end)) return;
    area_empty(p, start, end);
    for (struct area **at = &p->areas; *at; ) {
        struct area *a = *at;
        if (a->start < start || a->end > end) { at = &a->next; continue; }
        *at = a->next;
        if (a->file >= 0) fs_busy[a->file]--;
        kfree(a);
    }
}
u64 area_gap(struct program *p, u64 near, u64 size) {
    u64 at = near < USER_START || near >= USER_END ? MMAP_START : near;
    if (at + size > USER_END - STACK_SIZE - PAGE) return 0;
    for (struct area *a = p->areas; a; a = a->next) if (a->start < at + size && a->end > at) at = a->end;
    return at + size <= USER_END - STACK_SIZE - PAGE ? at : 0;
}
static u64 with_rights(u64 v, const struct area *a) {   /* a present or kept page, as its area says it should be */
    if (!a->read) return (v & PTE_WHERE) | PTE_KEPT | (v & PTE_OWN);
    return pte_make((void *)(v & PTE_WHERE), a->write && v & PTE_OWN, a->run) | (v & PTE_OWN);
}
long area_protect(struct program *p, u64 start, u64 end, bool r, bool w, bool x) {
    for (u64 at = start; at < end; ) { struct area *a = area_at(p, at); if (!a) return -12; at = a->end; }
    if (!area_split(p, start) || !area_split(p, end)) return -12;
    for (struct area *a = p->areas; a; a = a->next) {
        if (a->start < start || a->end > end) continue;
        a->read = r; a->write = w; a->run = x;
        u64 *e;
        for (u64 at = a->start; (e = next_entry(p, &at, a->end)); at += PAGE) if (*e & (PTE_ON | PTE_KEPT)) { *e = with_rights(*e, a); arch_forget(at); }
    }
    return 0;
}
long area_move(struct program *p, u64 from, u64 old, u64 size, bool may_move) {
    struct area *a = area_at(p, from);
    if (!a || from + old > a->end) return -14;
    if (size <= old) { if (size < old) area_drop(p, from + size, from + old); return from; }
    u64 next = a->next ? a->next->start : USER_END;
    if (from + old == a->end && from + size <= next && a->file < 0) { a->end = from + size; return from; }
    if (!may_move) return -12;
    if (!area_split(p, from) || !area_split(p, from + old)) return -12;
    a = area_at(p, from);
    u64 to = area_gap(p, 0, size);
    struct area n = *a;
    n.start = to; n.end = to + size;
    if (!to || !area_add(p, n)) return -12;
    u64 *e;
    for (u64 at = from; (e = next_entry(p, &at, from + old)); at += PAGE) {
        u64 *d = entry_of(p, at - from + to, true);
        if (!d) return -12;
        *d = *e; *e = 0;
        arch_forget(at);
    }
    area_drop(p, from, from + old);
    return to;
}
bool user_ok(struct program *p, u64 at, u64 n, bool write) {
    if (!n) return true;
    if (at < USER_START || at >= USER_END || n > USER_END - at) return false;
    for (u64 end = at + n; at < end; ) {
        struct area *a = area_at(p, at);
        if (!a || !a->read || (write && !a->write)) return false;
        at = a->end;
    }
    return true;
}

/* --- Making room ------------------------------------------------------------------- */
static bool put_away(struct program *p, u64 at, u64 *e, const struct area *a) {
    static u8 packed[2048];
    static volatile bool busy;
    u64 v = *e;
    u8 *page = (u8 *)(v & PTE_WHERE);
    if (!(v & PTE_OWN)) { let_go(p, at, e); return true; }      /* the file still has it */
    for (;;) { u64 f = lock(); bool mine = !busy; busy = true; unlock(f); if (mine) break; cpu_yield(); }
    *e = 0; arch_forget(at);                                    /* from here on nobody can change it */
    bool empty = a && a->file < 0;
    for (int i = 0; i < 512 && empty; i++) empty = !((u64 *)page)[i];
    u32 n = empty ? 0 : pack_page(page, packed), costs;
    void *where = n ? store_put(packed, n, &costs) : NULL;
    busy = false;
    if (!empty && !where) { *e = v; return false; }
    if (where) { *e = (u64)where; p->squeezed++; p->squeezed_bytes += costs; p->squeezes++; }
    pages_free(page, 1);
    p->pages--;
    return true;
}
/* Go around the program's pages like the hand of a clock. A page that was used
 * since last time gets a second chance; one that was not is put away. */
static bool make_room(struct program *p) {
    int freed = 0, rounds = 0;
    struct area *a = NULL;
    while (freed < 16 && rounds < 3) {
        u64 *e = next_entry(p, &p->hand, USER_END);
        if (!e) {                               /* once around. Twice in a row with next to nothing gained: it is really full */
            p->stuck = p->refused > p->pages / 2 && p->refused > p->eased * 8 ? p->stuck + 1 : 0;
            p->hand = USER_START; p->eased = p->refused = 0; rounds++; a = NULL;
            if (p->stuck >= 2) return false;
            continue;
        }
        u64 at = p->hand, v = *e;
        p->hand += PAGE;
        if (!(v & (PTE_ON | PTE_KEPT))) continue;
        if (v & PTE_ON && v & PTE_SEEN) { *e = v & ~PTE_SEEN; arch_forget(at); continue; }
        if (!a || at < a->start || at >= a->end) a = area_at(p, at);
        if (put_away(p, at, e, a)) { freed++; p->eased++; } else p->refused++;
    }
    return freed;
}
static u8 *new_page(struct program *p) {
    struct mem_stats m = memory_stats();
    bool tight = m.total - m.used < 1u << 20;
    while (holds(p) >= p->limit || tight) {
        if (!make_room(p)) {
            if (!p->why[0]) { if (tight) strlcpy(p->why, "this computer ran out of memory", sizeof p->why); else ksnprintf(p->why, sizeof p->why, "it needs more memory than its limit of %lu MB", p->limit * PAGE >> 20); }
            return NULL;
        }
        m = memory_stats(); tight = m.total - m.used < 1u << 20;
    }
    u8 *n = pages_alloc(1);
    if (n) { p->pages++; if (holds(p) > p->most) p->most = holds(p); }
    return n;
}

/* --- Bringing pages in ------------------------------------------------------------- */
static bool bring(struct program *p, struct area *a, u64 at, bool write) {
    at &= ~(PAGE - 1);
    u64 *e = entry_of(p, at, true);
    if (!e) return false;
    if (*e & PTE_KEPT && !(*e & PTE_ON)) *e = with_rights(*e, a);
    if (*e & PTE_ON) {
        if (write && a->write) *e |= PTE_OWN;                   /* first change to a page from a file */
        *e = with_rights(*e, a);
        arch_forget(at);
        return true;
    }
    if (*e) {                                                   /* squeezed */
        u8 *page = new_page(p);
        if (!page) return false;
        unpack_page((const u8 *)*e, page);
        p->squeezed_bytes -= store_free((void *)*e); p->squeezed--; p->wakes++;
        *e = (u64)page | PTE_OWN;
        *e = with_rights(*e, a);
        if (a->run) cpu_sync_code(page, PAGE);
        return true;
    }
    u8 *page = new_page(p);
    if (!page) return false;
    u32 in = at - a->start, n = a->file >= 0 && a->file_n > in ? a->file_n - in : 0;
    if (n > PAGE) n = PAGE;
    if (n && !fs_read(&files[a->file], a->offset + in, page, n)) { pages_free(page, 1); p->pages--; strlcpy(p->why, "the disk could not read its file", sizeof p->why); return false; }
    memset(page + n, 0, PAGE - n);
    if (a->run) cpu_sync_code(page, PAGE);
    *e = with_rights((u64)page | (n && !write ? 0 : PTE_OWN), a);
    return true;
}
bool program_here(void) { return task_current()->prog; }
bool program_fault(u64 address, bool write, bool execute) {
    struct program *p = task_current()->prog;
    if (!p) return false;
    program_lock(p);
    p->faults++;
    struct area *a = area_at(p, address);
    bool ok = a && a->read && (!write || a->write) && (!execute || a->run) && bring(p, a, address, write);
    if (ok && a->file >= 0 && !write) {                         /* a file is likely to be read on: fetch a little more */
        u64 at = (address & ~(PAGE - 1)) + PAGE;
        for (int i = 0; i < 7 && at < a->end && at - a->start < a->file_n && holds(p) + 32 < p->limit; i++, at += PAGE) {
            u64 *e = entry_of(p, at, true);
            if (!e || *e || !bring(p, a, at, false)) break;
            *e &= ~PTE_SEEN;                                    /* not used yet, so first to go */
        }
    }
    program_unlock(p);
    return ok;
}
/* Write into a program from outside, page by page. */
static bool poke(struct program *p, u64 at, const void *from, u64 n) {
    for (u64 k; n; n -= k, at += k, from = (const u8 *)from + k) {
        k = PAGE - at % PAGE < n ? PAGE - at % PAGE : n;
        struct area *a = area_at(p, at);
        if (!a || !bring(p, a, at, true)) return false;
        memcpy((u8 *)(*entry_of(p, at, false) & PTE_WHERE) + at % PAGE, from, k);
    }
    return true;
}

/* --- Starting ---------------------------------------------------------------------- */
struct elf { u8 magic[16]; u16 type, machine; u32 version; u64 entry, phoff, shoff; u32 flags; u16 size, phsize, phnum, rest[3]; };
struct part { u32 type, flags; u64 offset, at, unused, file_n, n, align; };
#ifdef __x86_64__
#define MACHINE 62
#else
#define MACHINE 183
#endif
struct image { u64 base, entry, parts, end; int part_n; char needs[MAX_NAME]; };
static const char *load(struct program *p, const char *name, u64 near, struct image *im) {
    fs_lock();
    struct file *f = fs_find(name);
    int slot = f ? (int)(f - files) : -1;
    fs_unlock();
    static struct elf h; static struct part parts[16];
    if (!f) return "there is no file with that name";
    if (!fs_read(f, 0, &h, sizeof h) || memcmp(h.magic, "\177ELF\2\1", 6)) return "it is not a program";
    if (h.machine != MACHINE) return "it was made for a different kind of computer";
    if (h.type != 3) return "it has to be position-independent (build it with -static-pie)";
    if (h.phsize != sizeof *parts || h.phnum > 16 || !fs_read(f, h.phoff, parts, h.phnum * sizeof *parts)) return "it is damaged";
    u64 low = ~0UL, high = 0;
    im->needs[0] = 0; im->parts = 0;
    for (int i = 0; i < h.phnum; i++) {
        struct part *q = &parts[i];
        if (q->type == 3 && q->file_n < 256) {          /* a second program that puts this one together */
            char path[256]; const char *base = path;
            if (!fs_read(f, q->offset, path, q->file_n)) return "it is damaged";
            path[q->file_n - (q->file_n > 0)] = 0;
            for (char *c = path; *c; c++) if (*c == '/') base = c + 1;
            strlcpy(im->needs, base, MAX_NAME);
        }
        if (q->type != 1) continue;
        if (q->n < q->file_n || q->at + q->n < q->at || q->at + q->n > 1UL << 32 || q->offset + q->file_n > f->size || (q->offset ^ q->at) % PAGE) return "it is damaged";
        if (q->at < low) low = q->at;
        if (q->at + q->n > high) high = q->at + q->n;
    }
    if (low >= high) return "it is damaged";
    low &= ~(PAGE - 1); high = (high + PAGE - 1) & ~(PAGE - 1);
    u64 base = area_gap(p, near, high - low) - low;
    for (int i = 0; i < h.phnum; i++) {
        struct part *q = &parts[i];
        if (q->type == 6) im->parts = base + q->at;
        if (q->type != 1 || !q->n) continue;
        u32 in = q->at % PAGE;
        struct area a = { .start = base + q->at - in, .end = (base + q->at + q->n + PAGE - 1) & ~(PAGE - 1), .read = true, .write = q->flags & 2, .run = q->flags & 1,
                          .file = slot, .offset = q->offset - in, .file_n = q->file_n + in };
        if (!area_add(p, a)) return "not enough memory";
        if (!im->parts && h.phoff >= q->offset && h.phoff < q->offset + q->file_n) im->parts = base + q->at + h.phoff - q->offset;
    }
    im->base = base; im->entry = base + h.entry; im->part_n = h.phnum; im->end = base + high;
    return NULL;
}
static void destroy(struct program *p) {        /* its memory; the struct stays until someone has read the result */
    while (p->areas) area_drop(p, p->areas->start, p->areas->end);
    for (int i = 0; i < MAX_HANDLES; i++) if (p->handles[i]) { handle_close(p->handles[i]); p->handles[i] = NULL; }
    if (p->top) {
        for (int i = USER_START >> TABLE_SHIFT; i < 512; i++) if (p->top[i] & PTE_ON && p->top[i] != arch_tables()[i]) free_tables((u64 *)(p->top[i] & PTE_WHERE), TABLE_SHIFT - 9);
        pages_free(p->top, 1);
        p->top = NULL;
    }
}
static void forget(struct program *p) { u64 f = lock(); for (int i = 0; i < MAX_PROGRAMS; i++) if (programs[i] == p) programs[i] = NULL; unlock(f); kfree(p); }

static const char *program_start(char *line, u64 limit_mb, bool detached, struct program **result) {
    char *args[24]; int argc = 0;
    u64 room = 0;
    for (char *c = line; *c && argc < 23; ) { while (*c == ' ') *c++ = 0; if (*c) args[argc++] = c; while (*c && *c != ' ') { c++; room++; } }
    if (!argc) return "say which program";
    struct program *p = kmalloc(sizeof *p);
    if (!p) return "not enough memory";
    memset(p, 0, sizeof *p);
    strlcpy(p->name, args[0], sizeof p->name);
    p->limit = limit_mb << 20 >> 12; p->hand = USER_START; p->detached = detached;
    const char *e = "too many programs are running";
    u64 f = lock();
    for (int i = 0; i < MAX_PROGRAMS && e; i++) if (!programs[i]) { programs[i] = p; e = NULL; }
    unlock(f);
    if (e) { kfree(p); return e; }
    for (u64 i = USER_START >> TABLE_SHIFT; i < USER_END >> TABLE_SHIFT; i++) if (arch_tables()[i]) e = "this computer's screen is in the way";
    if (!e && !(p->top = pages_alloc(1))) e = "not enough memory";
    struct thread *t = NULL;
    static struct handle screen = { .kind = H_SCREEN, .refs = 1 };
    struct image im, helper = {0};
    static volatile bool busy;                      /* load() has one set of buffers */
    for (;;) { f = lock(); bool mine = !busy; busy = true; unlock(f); if (mine) break; task_sleep(1); }
    if (!e) {
        memcpy(p->top, arch_tables(), PAGE);
        p->tables = 1;
        for (int i = 0; i < 3; i++) { p->handles[i] = &screen; screen.refs++; }
        e = load(p, args[0], USER_START, &im);
        if (!e && im.needs[0]) {
            e = load(p, im.needs, 0, &helper);
            if (e && !strcmp(e, "there is no file with that name")) { static char w[96]; ksnprintf(w, sizeof w, "it needs %s, which is not here", im.needs); e = w; }
        }
    }
    u64 sp = USER_END - PAGE;
    if (!e) {
        p->brk_start = p->brk = im.end + PAGE;
        if (!area_add(p, (struct area){ .start = sp - STACK_SIZE, .end = sp, .read = true, .write = true, .file = -1 }) || !(t = kmalloc(sizeof *t))) e = "not enough memory";
    }
    if (!e) {                                       /* what it finds on its stack: arguments, settings, facts */
        u64 v[64], where[24]; int n = 0;
        static const char home[] = "HOME=/", path[] = "PATH=/";
        u8 random[16]; random_bytes(random, 16);
        bool ok = true;
        for (int i = 0; i < argc; i++) { u64 l = strlen(args[i]) + 1; sp -= l; where[i] = sp; ok &= poke(p, sp, args[i], l); }
        sp -= sizeof home; u64 h = sp; ok &= poke(p, sp, home, sizeof home);
        sp -= sizeof path; u64 q = sp; ok &= poke(p, sp, path, sizeof path);
        sp = (sp - 16) & ~15UL; u64 r = sp; ok &= poke(p, sp, random, 16);
        v[n++] = argc; for (int i = 0; i < argc; i++) v[n++] = where[i];
        v[n++] = 0; v[n++] = h; v[n++] = q; v[n++] = 0;
        #define FACT(k, x) (v[n++] = (k), v[n++] = (x))
        FACT(3, im.parts); FACT(4, sizeof(struct part)); FACT(5, im.part_n); FACT(6, PAGE); FACT(7, helper.base); FACT(9, im.entry);
        FACT(11, 0); FACT(12, 0); FACT(13, 0); FACT(14, 0); FACT(16, ARCH_NAME[0] == 'a' ? 3 : 0); FACT(17, HZ); FACT(23, 0); FACT(25, r); FACT(31, where[0]); FACT(0, 0);
        sp = (sp - n * 8) & ~15UL;
        ok &= poke(p, sp, v, n * 8);
        if (!ok) e = p->why[0] ? p->why : "not enough memory";
    }
    busy = false;
    if (!e) {
        arch_thread_init(t);
        t->sp = sp;
        p->threads = 1;
        struct capture *out = task_current()->out;
        if (detached) task_current()->out = NULL;   /* whoever asked may be gone by the time it prints */
        if (task_adopt(p->name, p, t, NULL, helper.base ? helper.entry : im.entry, sp) < 0) e = "too many tasks are running";
        task_current()->out = out;
    }
    if (e) {
        static char why[96]; strlcpy(why, e, sizeof why);
        destroy(p); kfree(t); forget(p);
        return why;
    }
    *result = p;
    return NULL;
}

/* --- Switching and ending ------------------------------------------------------------- */
static struct thread *in_cpu;                       /* whose decimals the CPU holds */
static u64 *tables_now;
void program_switch(struct task *t, void *stack_top) {
    if (tables_now != t->prog->top) { tables_now = t->prog->top; arch_use_tables(tables_now); }
    if (in_cpu != t->thread) { arch_switch(in_cpu, t->thread, stack_top); in_cpu = t->thread; }
}
void program_kill(struct program *p) {
    u64 f = lock();
    p->dying = true;
    for (int i = 0; i < MAX_TASKS; i++) if (tasks[i].prog == p && tasks[i].state == T_SLEEPING) { tasks[i].state = T_READY; tasks[i].waits_for = 0; }
    unlock(f);
}
void program_leave(void) {                          /* ends this thread, and with the last one the program */
    struct task *t = task_current();
    struct program *p = t->prog;
    if (t->clear_at && !p->dying) {
        program_lock(p); bool ok = user_ok(p, t->clear_at, 4, true); program_unlock(p);
        if (ok) { *(volatile u32 *)t->clear_at = 0; futex_wake(p, t->clear_at, 1); }
    }
    u64 f = lock();
    if (in_cpu == t->thread) in_cpu = NULL;
    kfree(t->thread);
    t->thread = NULL; t->prog = NULL;
    bool last = !--p->threads;
    if (last) { tables_now = arch_tables(); arch_use_tables(tables_now); }
    unlock(f);
    if (last) {
        destroy(p);
        if (p->detached) {
            if (p->why[0]) kprintf("%s stopped: %s\n", p->name, p->why);
            forget(p);
        } else p->done = true;
    }
    task_end();
}
void program_check(void) { struct program *p = task_current()->prog; if (p && p->dying) { interrupts_on(); program_leave(); } }
void program_crash(const char *why, u64 pc, u64 address) {
    struct program *p = task_current()->prog;
    if (!p) panic("A program crashed that does not exist");
    if (!p->why[0]) {
        if (!strncmp(why, "Page fault", 10)) ksnprintf(p->why, sizeof p->why, "it used memory that is not its own (0x%lx, code at 0x%lx)", address, pc);
        else ksnprintf(p->why, sizeof p->why, "%s (code at 0x%lx)", why, pc);
    }
    p->code = 139;
    program_kill(p);
    program_leave();
}

/* --- Commands --------------------------------------------------------------------------- */
static void cmd_run(char *a) {
    int mb = DEFAULT_LIMIT_MB;
    if (a[0] == '-' && a[1] == 'm' && a[2] == ' ') { char *n = a + 3, *c = n; while (*c && *c != ' ') c++; if (*c) *c++ = 0; a = c; if (!parse_int(n, &mb) || mb < 1 || mb > 4096) { error("run", "say how many MB, like run -m 50 NAME"); return; } }
    size_t n = strlen(a);
    bool detached = n > 1 && a[n - 1] == '&';
    if (detached) a[n - 1] = 0;
    if (!*a) { error("run", "say which program"); return; }
    struct program *p;
    const char *e = program_start(a, mb, detached, &p);
    if (e) { error("run", e); return; }
    if (detached) return;
    while (!p->done) { if (key_cancel()) { program_kill(p); puts("^C\n"); } task_sleep(1); }
    if (p->why[0]) error(p->name, p->why);
    else if (p->code) kprintf("(%s ended with code %d)\n", p->name, p->code);
    forget(p);
}
static void cmd_programs(char *a) {
    (void)a;
    int n = 0;
    for (int i = 0; i < MAX_PROGRAMS; i++) {
        struct program *p = programs[i];
        if (!p) continue;
        n++;
        kprintf("%s: %lu KB of %lu MB, most %lu KB, %d threads\n", p->name, holds(p) * 4, p->limit * PAGE >> 20, p->most * 4, p->threads);
        kprintf("  squeezed: %lu KB into %lu KB. Put away %lu pages, woke %lu\n", p->squeezed * 4, p->squeezed_bytes >> 10, p->squeezes, p->wakes);
    }
    if (!n) puts("No programs are running. Start one with: run NAME\n");
}
COMMAND(run,      "run NAME",        "run a program (-m 50 limits it to 50 MB)", cmd_run);
COMMAND(programs, "programs",        "what running programs use", cmd_programs);
#endif
