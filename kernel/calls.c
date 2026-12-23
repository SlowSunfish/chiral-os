/* What programs can ask of the kernel. The numbers and meanings are those of
 * Linux, so that ordinary C and C++ libraries work; the code is our own.
 * An answer from -1 to -4095 is an error number. */
#include "program.h"
#ifndef __wasm__

#define EPERM 1
#define ENOENT 2
#define EINTR 4
#define EBADF 9
#define EAGAIN 11
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define EINVAL 22
#define EMFILE 24
#define ENOTTY 25
#define ENOSPC 28
#define ESPIPE 29
#define ENOSYS 38
#define ETIMEDOUT 110

#ifdef __x86_64__
#define N(pc, arm) pc
#else
#define N(pc, arm) arm
#endif
#define NONE -100
enum {
    C_READ = N(0, 63), C_WRITE = N(1, 64), C_CLOSE = N(3, 57), C_FSTAT = N(5, 80), C_LSEEK = N(8, 62), C_MMAP = N(9, 222), C_MPROTECT = N(10, 226),
    C_MUNMAP = N(11, 215), C_BRK = N(12, 214), C_SIGACTION = N(13, 134), C_SIGMASK = N(14, 135), C_IOCTL = N(16, 29), C_PREAD = N(17, 67), C_READV = N(19, 65),
    C_WRITEV = N(20, 66), C_YIELD = N(24, 124), C_MREMAP = N(25, 216), C_MADVISE = N(28, 233), C_DUP = N(32, 23), C_NANOSLEEP = N(35, 101), C_GETPID = N(39, 172),
    C_POLL = N(7, NONE - 5), C_PPOLL = N(271, 73), C_EVENTFD = N(290, 19), C_TIMERFD = N(283, 85), C_TIMERFD_SET = N(286, 86), C_TIMERFD_GET = N(287, 87), C_PIPE2 = N(293, 59),
    C_CLONE = N(56, 220), C_EXIT = N(60, 93), C_UNAME = N(63, 160), C_FCNTL = N(72, 25), C_FTRUNCATE = N(77, 46), C_GETTIMEOFDAY = N(96, 169), C_GETRLIMIT = N(97, 163),
    C_SYSINFO = N(99, 179), C_GETUID = N(102, 174), C_GETGID = N(104, 176), C_GETEUID = N(107, 175), C_GETEGID = N(108, 177), C_GETPPID = N(110, 173),
    C_SIGALTSTACK = N(131, 132), C_ARCH_PRCTL = N(158, NONE - 4), C_GETTID = N(186, 178), C_FUTEX = N(202, 98), C_GETAFFINITY = N(204, 123), C_SET_TID = N(218, 96),
    C_CLOCK_GETTIME = N(228, 113), C_CLOCK_GETRES = N(229, 114), C_CLOCK_NANOSLEEP = N(230, 115), C_EXIT_GROUP = N(231, 94), C_TGKILL = N(234, 131), C_OPENAT = N(257, 56),
    C_FSTATAT = N(262, 79), C_UNLINKAT = N(263, 35), C_READLINKAT = N(267, 78), C_FACCESSAT = N(269, 48), C_ROBUST = N(273, 99), C_PRLIMIT = N(302, 261), C_GETRANDOM = N(318, 278),
    C_OPEN = N(2, NONE), C_STAT = N(4, NONE - 1), C_ACCESS = N(21, NONE - 2), C_TIME = N(201, NONE - 3), C_KILL = N(62, 129), C_PRCTL = N(157, 167),
};
struct span { u64 seconds, rest; };
#define BILLION 1000000000UL

/* The timer gives 10 ms steps. The CPU's counter fills in between them. */
u64 nanoseconds(void) {
    static u64 c0, t0, rate, last;                  /* rate: counts in a tick */
    u64 f = lock(), c = cpu_cycles(), now;
    if (!c0) { c0 = c; t0 = ticks; }
    if (ticks - t0 >= 10 && (!rate || (ticks - t0) % 256 == 0)) rate = (c - c0) / (ticks - t0);
    now = rate ? t0 * (BILLION / HZ) + (c - c0) / rate * (BILLION / HZ) + (c - c0) % rate * (BILLION / HZ) / rate : ticks * (BILLION / HZ);
    if (now < last) now = last;
    last = now;
    unlock(f);
    return now;
}
static u64 wall_seconds(void) {                     /* since 1970 */
    static u64 offset;
    if (!offset) {
        struct datetime d = clock_read();
        long y = d.year - (d.month <= 2), era = y / 400, yoe = y - era * 400, doy = (153 * (d.month + (d.month > 2 ? -3 : 9)) + 2) / 5 + d.day - 1;
        long days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
        offset = days * 86400 + d.hour * 3600 + d.minute * 60 + d.second - nanoseconds() / BILLION;
    }
    return offset;
}

static bool ok_for(struct program *p, u64 at, u64 n, bool write) {
    program_lock(p);
    bool ok = user_ok(p, at, n, write);
    program_unlock(p);
    return ok;
}
static bool text_from(struct program *p, u64 at, char *to, u64 room) {
    for (u64 i = 0; i < room; i++) {
        if ((!i || (at + i) % PAGE == 0) && !ok_for(p, at + i, 1, false)) return false;
        if (!(to[i] = *(volatile char *)(at + i))) return true;
    }
    return false;
}

/* --- Files -------------------------------------------------------------------------
 * There are no folders, so only the last part of a path counts. What a program
 * writes is collected in memory and becomes a file when it closes it. */
void handle_close(struct handle *h) {
    if (--h->refs) return;
    if (h->made_up) { if (h->room) pages_free(h->text, h->room); }
    else if (h->kind == H_FILE && h->write) {
        const char *e = fs_write(h->name, h->text, h->size);
        if (e) error(h->name, e);
        if (h->room) pages_free(h->text, h->room);
    } else if (h->kind == H_FILE) fs_busy[h->file]--;
    else if (h->kind == H_PIPE) { if (h->write) h->pipe->writers--; else h->pipe->readers--; if (!h->pipe->readers && !h->pipe->writers) kfree(h->pipe); }
    kfree(h);
}
static struct handle *handle_of(struct program *p, u64 n) { return n < MAX_HANDLES ? p->handles[n] : NULL; }
static int handle_new(struct program *p, struct handle *h) {
    for (int i = 0; i < MAX_HANDLES; i++) if (!p->handles[i]) { p->handles[i] = h; return i; }
    return -EMFILE;
}
static bool handle_room(struct handle *h, u64 n) {
    if (n <= h->room * PAGE) return true;
    u64 pages = n / PAGE + 1; pages += pages / 2;
    char *m = pages_alloc(pages);
    if (!m) return false;
    memset(m, 0, pages * PAGE);
    if (h->room) { memcpy(m, h->text, h->size); pages_free(h->text, h->room); }
    h->text = (u8 *)m; h->room = pages;
    return true;
}
/* A few files that are not there, but that C libraries read to learn about the computer. */
static bool say(struct handle *h, const char *line) {
    u64 n = strlen(line);
    if (!handle_room(h, h->size + n + 1)) return false;
    memcpy(h->text + h->size, line, n); h->size += n;
    return true;
}
static bool make_up(struct program *p, struct handle *h, const char *path) {
    char line[160];
    if (!strcmp(path, "/proc/self/maps")) {
        program_lock(p);
        for (struct area *a = p->areas; a; a = a->next) {
            ksnprintf(line, sizeof line, "%lx-%lx %c%c%cp %08x 00:00 %d%s%s\n", a->start, a->end, a->read ? 'r' : '-', a->write ? 'w' : '-', a->run ? 'x' : '-', a->offset, a->file + 1,
                      a->file >= 0 ? " /" : a->end == USER_END - PAGE ? " [stack]" : "", a->file >= 0 ? files[a->file].name : "");
            if (!say(h, line)) break;
        }
        program_unlock(p);
    } else if (!strcmp(path, "/proc/meminfo")) {
        u64 all = p->limit * 4, left = p->limit > p->pages ? (p->limit - p->pages) * 4 : 0;
        ksnprintf(line, sizeof line, "MemTotal: %lu kB\nMemFree: %lu kB\nMemAvailable: %lu kB\nSwapTotal: 0 kB\nSwapFree: 0 kB\n", all, left, left);
        say(h, line);
    } else if (!strcmp(path, "/proc/self/statm")) {
        ksnprintf(line, sizeof line, "%lu %lu 0 0 0 0 0\n", p->pages + p->squeezed, p->pages);
        say(h, line);
    } else return false;
    h->kind = H_FILE; h->made_up = h->write = true;
    return true;
}
static long do_open(struct program *p, u64 path, u32 flags) {
    char s[256]; const char *name = s;
    if (!text_from(p, path, s, sizeof s)) return -EFAULT;
    for (const char *c = s; *c; c++) if (*c == '/' && c[1]) name = c + 1;
    struct handle *h = kmalloc(sizeof *h);
    if (!h) return -ENOMEM;
    memset(h, 0, sizeof *h);
    h->refs = 1;
    if (!strcmp(s, "/dev/urandom") || !strcmp(s, "/dev/random")) h->kind = H_RANDOM;
    else if (!strcmp(s, "/dev/null")) h->kind = H_NOTHING;
    else if (!strcmp(s, "/dev/tty")) h->kind = H_SCREEN;
    else if (make_up(p, h, s)) {}
    else if (!strncmp(s, "/proc/", 6) || !strncmp(s, "/sys/", 5)) { kfree(h); return -ENOENT; }
    else {
        h->kind = H_FILE; h->write = flags & 3; h->append = flags & 02000;
        strlcpy(h->name, name, MAX_NAME);
        fs_lock();
        struct file *f = fs_find(name);
        long e = 0;
        if (!f && !(h->write && flags & 0100)) e = -ENOENT;
        else if (strlen(name) >= MAX_NAME || !*name) e = -EINVAL;
        else if (!h->write) { h->file = f - files; h->size = f->size; fs_busy[h->file]++; }
        else if (f && !(flags & 01000) && f->size) { if (!handle_room(h, f->size) || !fs_read(f, 0, h->text, f->size)) e = -ENOMEM; else h->size = f->size; }
        fs_unlock();
        if (e) { if (h->room) pages_free(h->text, h->room); kfree(h); return e; }
    }
    int n = handle_new(p, h);
    if (n < 0) { if (h->room) pages_free(h->text, h->room); else if (h->kind == H_FILE && !(flags & 3)) fs_busy[h->file]--; kfree(h); }
    return n;
}
static long read_keys(struct program *p, u8 *to, u64 n) {       /* a line, as typed */
    u64 k = 0;
    if (p->detached) return 0;
    while (k < n && k < 512) {
        int c = key_poll();
        if (p->dying) return -EINTR;
        if (c < 0) { task_sleep(1); continue; }
        if (c == CTRL('c')) { program_kill(p); return -EINTR; }
        if (c == CTRL('d') && !k) return 0;
        if (c == '\b') { if (k) { k--; putc('\b'); } continue; }
        if (c != '\n' && (c < 32 || c > 126)) continue;
        to[k++] = c; putc(c);
        if (c == '\n') break;
    }
    return k;
}
/* --- Things to wait for: counters, timers and pipes. A thread that waits for any of
 * them has waits_for == EVENTS, and whoever changes one wakes them all to look again. */
#define EVENTS 1
static void timer_look(struct handle *h) {
    u64 now = nanoseconds();
    if (!h->due || now < h->due) return;
    u64 n = h->every ? (now - h->due) / h->every + 1 : 1;
    h->count += n;
    h->due = h->every ? h->due + n * h->every : 0;
}
static u32 ready(struct handle *h) {                /* 1: something to read, 4: room to write, 16: the other end is gone */
    switch (h->kind) {
    case H_TIMER: timer_look(h); return h->count ? 1 : 0;
    case H_COUNTER: return (h->count ? 1 : 0) | 4;
    case H_PIPE: return h->write ? (h->pipe->in - h->pipe->out < sizeof h->pipe->text ? 4 : 0) | (h->pipe->readers ? 0 : 8) : (h->pipe->in != h->pipe->out ? 1 : 0) | (h->pipe->writers ? 0 : 16);
    case H_SCREEN: return 4;
    default: return 5;
    }
}
static void wait_events(struct program *p, u64 until) {     /* [interrupts off] */
    struct task *t = task_current();
    if (p->dying) return;
    t->waits_for = EVENTS; t->wake_at = until; t->state = T_SLEEPING;
    cpu_yield();
    t->waits_for = 0;
}
static long read_event(struct program *p, struct handle *h, u8 *to, u64 n) {
    u64 need = h->kind == H_PIPE ? 1 : 8;
    if (n < need) return -EINVAL;
    for (;;) {
        u64 f = lock();
        u32 r = ready(h);
        if (r & 1) {
            u8 got[512]; u64 k = 0;
            if (h->kind == H_PIPE) while (k < n && k < sizeof got && h->pipe->out != h->pipe->in) got[k++] = h->pipe->text[h->pipe->out++ % sizeof h->pipe->text];
            else { u64 v = h->one_by_one ? 1 : h->count; h->count -= v; memcpy(got, &v, 8); k = 8; }
            unlock(f);
            futex_wake(p, EVENTS, 1000);
            memcpy(to, got, k);
            return k;
        }
        if (r & 16) { unlock(f); return 0; }
        if (h->impatient) { unlock(f); return -EAGAIN; }
        wait_events(p, h->kind == H_TIMER && h->due ? ticks + 1 + (h->due - nanoseconds()) / (BILLION / HZ) : ~0UL);
        unlock(f);
        if (p->dying) return -EINTR;
    }
}
static long write_event(struct program *p, struct handle *h, const u8 *from, u64 n) {
    if (h->kind == H_TIMER || (h->kind == H_PIPE && !h->write)) return -EBADF;
    if (h->kind == H_COUNTER) { if (n < 8) return -EINVAL; u64 v; memcpy(&v, from, 8); u64 f = lock(); h->count += v; unlock(f); futex_wake(p, EVENTS, 1000); return 8; }
    for (u64 done = 0; done < n; ) {
        u8 part[256]; u64 k = n - done < sizeof part ? n - done : sizeof part, i = 0;
        memcpy(part, from + done, k);
        u64 f = lock();
        if (!h->pipe->readers) { unlock(f); return done ? (long)done : -32; }
        while (i < k && h->pipe->in - h->pipe->out < sizeof h->pipe->text) h->pipe->text[h->pipe->in++ % sizeof h->pipe->text] = part[i++];
        unlock(f);
        if (i) futex_wake(p, EVENTS, 1000);
        done += i;
        if (i < k) { if (h->impatient) return done ? (long)done : -EAGAIN; if (p->dying) return -EINTR; f = lock(); if (h->pipe->in - h->pipe->out == sizeof h->pipe->text) wait_events(p, ~0UL); unlock(f); }
    }
    return n;
}
static long do_poll(struct program *p, u64 at, u64 n, u64 end) {
    struct one { int fd; u16 wants, has; } *v = (void *)at;
    if (n > 256 || !user_ok(p, at, n * 8, true)) return -EFAULT;
    for (;;) {
        long found = 0; u64 until = end;
        for (u64 i = 0; i < n; i++) {
            struct one o = v[i];
            struct handle *h = o.fd < 0 ? NULL : handle_of(p, o.fd);
            o.has = o.fd < 0 ? 0 : !h ? 32 : ready(h) & (o.wants | 24);
            if (h && h->kind == H_TIMER && h->due) { u64 now = nanoseconds(), t = ticks + 1 + (h->due > now ? (h->due - now) / (BILLION / HZ) : 0); if (t < until) until = t; }
            v[i].has = o.has;
            found += o.has != 0;
        }
        if (found || ticks >= end) return found;
        if (p->dying) return -EINTR;
        u64 f = lock();
        bool now = false;                           /* did something change since we looked? */
        for (u64 i = 0; i < n && !now; i++) { struct handle *h = v[i].fd < 0 ? NULL : handle_of(p, v[i].fd); now = h && ready(h) & (v[i].wants | 24); }
        if (!now) wait_events(p, until);
        unlock(f);
    }
}
static long do_read(struct program *p, struct handle *h, u64 to, u64 n, long at) {     /* at < 0: from where it is */
    static u8 lines[512];
    if (!h) return -EBADF;
    if (!ok_for(p, to, n, true)) return -EFAULT;
    if (h->kind == H_NOTHING || !n) return 0;
    if (h->kind >= H_COUNTER) return read_event(p, h, (u8 *)to, n);
    if (h->kind == H_SCREEN) { long k = read_keys(p, lines, n); if (k > 0) memcpy((void *)to, lines, k); return k; }
    if (h->kind == H_RANDOM) { u8 r[64]; for (u64 i = 0, k; i < n; i += k) { k = n - i < 64 ? n - i : 64; random_bytes(r, k); memcpy((u8 *)to + i, r, k); } return n; }
    u64 from = at < 0 ? h->at : (u64)at;
    if (from >= h->size) return 0;
    if (n > h->size - from) n = h->size - from;
    if (h->write) memcpy((void *)to, h->text + from, n);
    else {                                          /* by way of a page of ours: its memory may be put away at any time */
        u8 *page = pages_alloc(4);
        if (!page) return -ENOMEM;
        for (u64 i = 0, k; i < n; i += k) {
            k = 4 * PAGE - (from + i) % PAGE < n - i ? 4 * PAGE - (from + i) % PAGE : n - i;
            if (p->dying || !fs_read(&files[h->file], from + i, page, k)) { n = i; break; }
            memcpy((u8 *)to + i, page, k);
        }
        pages_free(page, 4);
    }
    if (at < 0) h->at += n;
    return n;
}
static long do_write(struct program *p, struct handle *h, u64 from, u64 n) {
    if (!h) return -EBADF;
    if (!ok_for(p, from, n, false)) return -EFAULT;
    if (h->kind == H_SCREEN) { for (u64 i = 0; i < n && !p->dying; i++) { char c = ((volatile char *)from)[i]; if (c == '\n' || c == '\b' || (u8)c >= 32) putc(c); else if (c == '\t') puts("    "); } return n; }
    if (h->kind >= H_COUNTER) return write_event(p, h, (u8 *)from, n);
    if (h->kind != H_FILE) return n;
    if (!h->write || h->made_up) return -EBADF;
    if (h->append) h->at = h->size;
    if (h->at + n > MAX_BIG_FILE || !handle_room(h, h->at + n)) return -ENOSPC;
    memcpy(h->text + h->at, (void *)from, n);
    h->at += n;
    if (h->at > h->size) h->size = h->at;
    return n;
}
static long do_vector(struct program *p, struct handle *h, u64 v, u64 n, bool write) {
    long all = 0;
    if (n > 1024 || !ok_for(p, v, n * 16, false)) return -EFAULT;
    for (u64 i = 0; i < n; i++) {
        struct { u64 at, n; } part = { ((u64 *)v)[i * 2], ((u64 *)v)[i * 2 + 1] };
        if (!part.n) continue;
        long k = write ? do_write(p, h, part.at, part.n) : do_read(p, h, part.at, part.n, -1);
        if (k < 0) return all ? all : k;
        all += k;
        if ((u64)k < part.n) break;
    }
    return all;
}
static long do_stat(struct program *p, u32 mode, u64 size, u64 inode, u64 to) {
    u8 s[144];
    memset(s, 0, sizeof s);
    u64 one = 1, block = PAGE, blocks = (size + 511) / 512;
    memcpy(s, &one, 8); memcpy(s + 8, &inode, 8);
    memcpy(s + N(24, 16), &mode, 4); memcpy(s + N(16, 20), &one, 4);
    memcpy(s + 48, &size, 8); memcpy(s + 56, &block, 4); memcpy(s + 64, &blocks, 8);
    if (!ok_for(p, to, N(144, 128), true)) return -EFAULT;
    memcpy((void *)to, s, N(144, 128));
    return 0;
}
static long stat_handle(struct program *p, struct handle *h, u64 to) {
    if (!h) return -EBADF;
    return do_stat(p, h->kind == H_FILE ? 0100644 : 0020666, h->size, h->kind == H_FILE ? h->file + 2 : 1, to);
}
static struct file *file_at(struct program *p, u64 path, long *e) {
    static char s[256];
    if (!text_from(p, path, s, sizeof s)) { *e = -EFAULT; return NULL; }
    const char *name = s;
    for (const char *c = s; *c; c++) if (*c == '/' && c[1]) name = c + 1;
    *e = !strcmp(s, "/") || !strcmp(s, ".") ? 1 : -ENOENT;
    return fs_find(name);
}

/* --- Waiting --------------------------------------------------------------------------- */
static u64 to_ticks(u64 ns) { return (ns + BILLION / HZ - 1) / (BILLION / HZ); }
static bool span_from(struct program *p, u64 at, u64 *ns) {
    if (!ok_for(p, at, 16, false)) return false;
    struct span s = *(struct span *)at;
    if (s.rest >= BILLION || (long)s.seconds < 0) return false;
    *ns = s.seconds > 1UL << 32 ? 1UL << 62 : s.seconds * BILLION + s.rest;
    return true;
}
static long do_sleep(struct program *p, u64 ns) { for (u64 end = ticks + to_ticks(ns); ticks < end && !p->dying; ) task_sleep(end - ticks); return p->dying ? -EINTR : 0; }
int futex_wake(struct program *p, u64 at, int n) {
    int woken = 0;
    u64 f = lock();
    for (int i = 0; i < MAX_TASKS && woken < n; i++)
        if (tasks[i].prog == p && tasks[i].waits_for == at && tasks[i].state == T_SLEEPING) { tasks[i].waits_for = 0; tasks[i].state = T_READY; woken++; }
    unlock(f);
    return woken;
}
static long do_futex(struct program *p, u64 at, u32 op, u32 value, u64 time, u64 at2, u32 value3) {
    u32 what = op & 127;
    if (at % 4 || !ok_for(p, at, 4, false)) return -EFAULT;
    if (what == 1 || what == 10) return futex_wake(p, at, value > 1000 ? 1000 : value);
    if (what == 3 || what == 4) {                   /* wake some, and let the others wait for something else */
        if (what == 4 && *(volatile u32 *)at != value3) return -EAGAIN;
        int n = futex_wake(p, at, value), moved = 0;
        u64 f = lock();
        for (int i = 0; i < MAX_TASKS && moved < (int)time; i++) if (tasks[i].prog == p && tasks[i].waits_for == at) { tasks[i].waits_for = at2; moved++; }
        unlock(f);
        return n + moved;
    }
    if (what != 0 && what != 9) return -ENOSYS;
    u64 ns = 0, end = ~0UL;
    if (time) {
        if (!span_from(p, time, &ns)) return -EINVAL;
        if (what == 9) { u64 now = nanoseconds() + (op & 256 ? wall_seconds() * BILLION : 0); ns = ns > now ? ns - now : 0; }
        end = ticks + to_ticks(ns);
    }
    struct task *t = task_current();
    (void)*(volatile u32 *)at;                      /* bring it in before interrupts go off */
    u64 f = lock();
    if (*(volatile u32 *)at != value) { unlock(f); return -EAGAIN; }
    if (p->dying) { unlock(f); return -EINTR; }
    if (ticks >= end) { unlock(f); return -ETIMEDOUT; }
    t->waits_for = at; t->wake_at = end; t->state = T_SLEEPING;
    cpu_yield();
    bool woken = !t->waits_for;
    t->waits_for = 0;
    unlock(f);
    return woken ? 0 : -ETIMEDOUT;
}

/* --- Memory ------------------------------------------------------------------------------ */
static long do_mmap(struct program *p, u64 at, u64 n, u32 rights, u32 flags, long handle, u64 offset) {
    if (!n || n > USER_END - USER_START || offset % PAGE) return -EINVAL;
    n = (n + PAGE - 1) & ~(PAGE - 1);
    struct area a = { .read = rights & 7, .write = rights & 2, .run = rights & 4, .file = -1 };
    if (!(flags & 32)) {
        struct handle *h = handle_of(p, handle);
        if (!h || h->kind != H_FILE || h->write) return -EACCES;
        if (flags & 1 && rights & 2) return -EACCES;
        a.file = h->file; a.offset = offset; a.file_n = offset < h->size ? (h->size - offset < n ? h->size - offset : n) : 0;
    }
    program_lock(p);
    long r;
    if (flags & (16 | 0x100000)) {
        r = at;
        if (at % PAGE || at < USER_START || at >= USER_END || n > USER_END - at) r = -EINVAL;
        else if (flags & 0x100000 && area_gap(p, at, n) != at) r = -17;
        else area_drop(p, at, at + n);
    } else r = area_gap(p, at & ~(PAGE - 1), n);
    if (!r) r = -ENOMEM;
    if (r > 0) { a.start = r; a.end = r + n; if (!area_add(p, a)) r = -ENOMEM; }
    program_unlock(p);
    return r;
}
static long do_brk(struct program *p, u64 to) {
    program_lock(p);
    u64 old = (p->brk + PAGE - 1) & ~(PAGE - 1), new = (to + PAGE - 1) & ~(PAGE - 1);
    if (to >= p->brk_start && to < p->brk_start + (4UL << 30)) {
        if (new < old) { area_drop(p, new, old); p->brk = to; }
        else if (new == old) p->brk = to;
        else if (area_gap(p, old, new - old) == old && area_add(p, (struct area){ .start = old, .end = new, .read = true, .write = true, .file = -1 })) p->brk = to;
    }
    u64 r = p->brk;
    program_unlock(p);
    return r;
}

/* --- Threads ------------------------------------------------------------------------------- */
static long do_clone(struct program *p, struct frame *f, u64 flags, u64 stack, u64 parent_at, u64 child_at, u64 tls) {
    if ((flags & 0x10900) != 0x10900 || !stack) return -ENOSYS;     /* only threads, no copies of a whole program */
    struct thread *t = kmalloc(sizeof *t);
    if (!t) return -ENOMEM;
    struct task *me = task_current();
    arch_thread_init(t);
    t->tls = flags & 0x80000 ? tls : me->thread->tls;
    t->sp = stack;
    if ((flags & 0x100000 && !ok_for(p, parent_at, 4, true)) || (flags & 0x1200000 && !ok_for(p, child_at, 4, true))) { kfree(t); return -EFAULT; }
    if (flags & 0x100000) *(volatile u32 *)parent_at = 0;           /* in memory before interrupts go off */
    if (flags & 0x1200000) (void)*(volatile u32 *)child_at;
    u64 l = lock();
    int id = p->dying ? -1 : task_adopt(p->name, p, t, f, 0, stack);
    if (id > 0) {
        p->threads++;
        if (flags & 0x100000) *(volatile u32 *)parent_at = id;
        if (flags & 0x1000000) *(volatile u32 *)child_at = id;
        for (int i = 0; i < MAX_TASKS; i++) if (tasks[i].id == id && tasks[i].prog == p) tasks[i].clear_at = flags & 0x200000 ? child_at : 0;
    }
    unlock(l);
    if (id < 0) { kfree(t); return -EAGAIN; }
    return id;
}

static long answer(struct program *p, struct frame *f, long call, u64 a[6]) {
    struct task *me = task_current();
    long e;
    switch (call) {
    case C_READ:     return do_read(p, handle_of(p, a[0]), a[1], a[2], -1);
    case C_PREAD:    return (long)a[3] < 0 ? -EINVAL : do_read(p, handle_of(p, a[0]), a[1], a[2], a[3]);
    case C_WRITE:    return do_write(p, handle_of(p, a[0]), a[1], a[2]);
    case C_READV:    return do_vector(p, handle_of(p, a[0]), a[1], a[2], false);
    case C_WRITEV:   return do_vector(p, handle_of(p, a[0]), a[1], a[2], true);
    case C_OPEN:     return do_open(p, a[0], a[1]);
    case C_OPENAT:   return do_open(p, a[1], a[2]);
    case C_CLOSE: {
        struct handle *h = handle_of(p, a[0]);
        if (!h) return -EBADF;
        p->handles[a[0]] = NULL;
        handle_close(h);
        return 0;
    }
    case C_DUP:      { struct handle *h = handle_of(p, a[0]); if (!h) return -EBADF; e = handle_new(p, h); if (e >= 0) h->refs++; return e; }
    case C_FCNTL:    { struct handle *h = handle_of(p, a[0]); if (!h) return -EBADF; if (a[1] == 4) { h->impatient = a[2] & 04000; return 0; } if (a[1] == 0 || a[1] == 1030) { e = handle_new(p, h); if (e >= 0) h->refs++; return e; } return a[1] == 3 ? (h->kind == H_SCREEN ? 2 : h->write) : 0; }
    case C_LSEEK: {
        struct handle *h = handle_of(p, a[0]);
        if (!h) return -EBADF;
        if (h->kind != H_FILE) return -ESPIPE;
        long to = a[2] == 0 ? (long)a[1] : a[2] == 1 ? (long)(h->at + a[1]) : a[2] == 2 ? (long)(h->size + a[1]) : -1;
        if (to < 0) return -EINVAL;
        return h->at = to;
    }
    case C_FTRUNCATE: { struct handle *h = handle_of(p, a[0]); if (!h || !h->write || a[1] > MAX_BIG_FILE) return -EINVAL; if (!handle_room(h, a[1])) return -ENOSPC; if (a[1] < h->size) memset(h->text + a[1], 0, h->size - a[1]); h->size = a[1]; return 0; }
    case C_FSTAT:    return stat_handle(p, handle_of(p, a[0]), a[1]);
    case C_STAT:     { struct file *x = file_at(p, a[0], &e); return x ? do_stat(p, 0100644, x->size, x - files + 2, a[1]) : e == 1 ? do_stat(p, 0040755, 0, 1, a[1]) : e; }
    case C_FSTATAT: {
        if (a[3] & 0x1000 && ok_for(p, a[1], 1, false) && !*(volatile char *)a[1]) return stat_handle(p, handle_of(p, a[0]), a[2]);
        struct file *x = file_at(p, a[1], &e);
        return x ? do_stat(p, 0100644, x->size, x - files + 2, a[2]) : e == 1 ? do_stat(p, 0040755, 0, 1, a[2]) : e;
    }
    case C_ACCESS:   return file_at(p, a[0], &e) ? 0 : e == 1 ? 0 : e;
    case C_FACCESSAT: return file_at(p, a[1], &e) ? 0 : e == 1 ? 0 : e;
    case C_UNLINKAT: { struct file *x = file_at(p, a[1], &e); return !x ? e : fs_remove(x->name) ? -EACCES : 0; }
    case C_READLINKAT: return -EINVAL;
    case C_IOCTL: {
        struct handle *h = handle_of(p, a[0]);
        if (!h) return -EBADF;
        if (h->kind != H_SCREEN || p->detached) return -ENOTTY;
        if (a[1] == 0x5413 && ok_for(p, a[2], 8, true)) { *(u16 *)a[2] = ROWS - 1; ((u16 *)a[2])[1] = COLS; return 0; }
        if (a[1] == 0x5401 && ok_for(p, a[2], 36, true)) { memset((void *)a[2], 0, 36); return 0; }
        return -ENOTTY;
    }

    case C_MMAP:     return do_mmap(p, a[0], a[1], a[2], a[3], a[4], a[5]);
    case C_MUNMAP: case C_MADVISE: {
        u64 n = (a[1] + PAGE - 1) & ~(PAGE - 1);
        if (a[0] % PAGE || a[0] < USER_START || a[0] >= USER_END || n > USER_END - a[0]) return -EINVAL;
        program_lock(p);
        if (call == C_MUNMAP) area_drop(p, a[0], a[0] + n); else if (a[2] == 4 || a[2] == 8) area_empty(p, a[0], a[0] + n);
        program_unlock(p);
        return 0;
    }
    case C_MPROTECT: {
        u64 n = (a[1] + PAGE - 1) & ~(PAGE - 1);
        if (a[0] % PAGE || a[0] < USER_START || a[0] >= USER_END || n > USER_END - a[0]) return -EINVAL;
        program_lock(p);
        e = area_protect(p, a[0], a[0] + n, a[2] & 7, a[2] & 2, a[2] & 4);
        program_unlock(p);
        return e;
    }
    case C_MREMAP: {
        if (a[0] % PAGE || !a[1] || !a[2] || a[2] > USER_END - USER_START || a[3] & 2) return -EINVAL;
        program_lock(p);
        e = area_move(p, a[0], (a[1] + PAGE - 1) & ~(PAGE - 1), (a[2] + PAGE - 1) & ~(PAGE - 1), a[3] & 1);
        program_unlock(p);
        return e;
    }
    case C_BRK:      return do_brk(p, a[0]);

    case C_CLONE:    return do_clone(p, f, a[0], a[1], a[2], N(a[3], a[4]), N(a[4], a[3]));
    case C_EXIT:     if (p->threads > 1) program_leave();
                     /* fall through */
    case C_EXIT_GROUP: if (!p->dying) p->code = a[0] & 255; program_kill(p); program_leave();
    case C_KILL: case C_TGKILL: {
        u64 signal = call == C_KILL ? a[1] : a[2];
        if (!signal) return 0;
        ksnprintf(p->why, sizeof p->why, signal == 6 ? "it gave up (abort)" : "it was stopped by signal %lu", signal);
        p->code = 128 + signal;
        program_kill(p);
        program_leave();
    }
    case C_SET_TID:  me->clear_at = a[0]; return me->id;
    case C_SIGACTION: {
        u64 fresh[4];
        if (!a[0] || a[0] > 64 || (a[1] && !ok_for(p, a[1], 32, false)) || (a[2] && !ok_for(p, a[2], 32, true))) return -EINVAL;
        if (a[1]) memcpy(fresh, (void *)a[1], 32);
        if (a[2]) memcpy((void *)a[2], p->signals[a[0]], 32);
        if (a[1]) memcpy(p->signals[a[0]], fresh, 32);
        return 0;
    }
    case C_SIGMASK:  if (a[2]) { if (a[3] != 8 || !ok_for(p, a[2], 8, true)) return -EINVAL; *(u64 *)a[2] = 0; } return 0;
    case C_ROBUST: case C_SIGALTSTACK: return 0;
    case C_PRCTL:    return 0;

    case C_FUTEX:    return do_futex(p, a[0], a[1], a[2], a[3], a[4], a[5]);
    case C_POLL:     return do_poll(p, a[0], a[1], (int)a[2] < 0 ? ~0UL : ticks + to_ticks(a[2] * 1000000));
    case C_PPOLL:    { u64 ns = 0; if (a[2] && !span_from(p, a[2], &ns)) return -EINVAL; return do_poll(p, a[0], a[1], a[2] ? ticks + to_ticks(ns) : ~0UL); }
    case C_EVENTFD: case C_TIMERFD: {
        struct handle *h = kmalloc(sizeof *h);
        if (!h) return -ENOMEM;
        memset(h, 0, sizeof *h);
        h->refs = 1; h->impatient = a[1] & 04000;
        if (call == C_EVENTFD) { h->kind = H_COUNTER; h->count = (u32)a[0]; h->one_by_one = a[1] & 1; } else h->kind = H_TIMER;
        if ((e = handle_new(p, h)) < 0) kfree(h);
        return e;
    }
    case C_TIMERFD_SET: {
        struct handle *h = handle_of(p, a[0]);
        u64 every, first;
        if (!h || h->kind != H_TIMER) return -EINVAL;
        if (!span_from(p, a[2], &every) || !span_from(p, a[2] + 16, &first)) return -EFAULT;
        u64 l = lock();
        h->every = every; h->count = 0; h->due = !first ? 0 : a[1] & 1 ? first : nanoseconds() + first;
        unlock(l);
        futex_wake(p, EVENTS, 1000);
        return 0;
    }
    case C_TIMERFD_GET: {
        struct handle *h = handle_of(p, a[0]);
        if (!h || h->kind != H_TIMER || !ok_for(p, a[1], 32, true)) return -EINVAL;
        u64 now = nanoseconds(), left = h->due > now ? h->due - now : 0;
        ((struct span *)a[1])[0] = (struct span){ h->every / BILLION, h->every % BILLION }; ((struct span *)a[1])[1] = (struct span){ left / BILLION, left % BILLION };
        return 0;
    }
    case C_PIPE2: {
        if (!ok_for(p, a[0], 8, true)) return -EFAULT;
        struct handle *r = kmalloc(sizeof *r), *w = kmalloc(sizeof *w); struct pipe *q = kmalloc(sizeof *q);
        if (!r || !w || !q) { kfree(r); kfree(w); kfree(q); return -ENOMEM; }
        memset(r, 0, sizeof *r); memset(q, 0, sizeof *q);
        q->readers = q->writers = 1;
        r->kind = H_PIPE; r->refs = 1; r->pipe = q; r->impatient = a[1] & 04000;
        *w = *r; w->write = true;
        int x = handle_new(p, r), y = x < 0 ? x : handle_new(p, w);
        if (y < 0) { if (x >= 0) p->handles[x] = NULL; kfree(r); kfree(w); kfree(q); return y; }
        ((int *)a[0])[0] = x; ((int *)a[0])[1] = y;
        return 0;
    }
    case C_YIELD:    cpu_yield(); return 0;
    case C_GETPID:   return 1;
    case C_GETPPID: case C_GETUID: case C_GETGID: case C_GETEUID: case C_GETEGID: return 0;
    case C_GETTID:   return me->id;
    case C_ARCH_PRCTL:
        if (a[0] != 0x1002 || a[1] >= USER_END) return -EINVAL;
        me->thread->tls = a[1];
        program_tls(a[1]);
        return 0;

    case C_NANOSLEEP: case C_CLOCK_NANOSLEEP: {
        u64 ns, at = call == C_NANOSLEEP ? a[0] : a[2];
        if (!span_from(p, at, &ns)) return -EINVAL;
        if (call == C_CLOCK_NANOSLEEP && a[1] & 1) { u64 now = nanoseconds() + (a[0] ? 0 : wall_seconds() * BILLION); ns = ns > now ? ns - now : 0; }
        return do_sleep(p, ns);
    }
    case C_CLOCK_GETTIME: case C_CLOCK_GETRES: {
        if (!ok_for(p, a[1], 16, true)) return -EFAULT;
        u64 ns = nanoseconds();
        struct span s = { ns / BILLION + (a[0] == 0 || a[0] == 5 ? wall_seconds() : 0), ns % BILLION };
        if (a[0] == 2 || a[0] == 3) { u64 used = me->cpu_ticks; s = (struct span){ used / HZ, used % HZ * (BILLION / HZ) }; }
        if (call == C_CLOCK_GETRES) s = (struct span){ 0, 1000 };
        *(struct span *)a[1] = s;
        return 0;
    }
    case C_GETTIMEOFDAY: { if (!ok_for(p, a[0], 16, true)) return -EFAULT; u64 ns = nanoseconds(); *(struct span *)a[0] = (struct span){ ns / BILLION + wall_seconds(), ns % BILLION / 1000 }; return 0; }
    case C_TIME:     { u64 s = nanoseconds() / BILLION + wall_seconds(); if (a[0]) { if (!ok_for(p, a[0], 8, true)) return -EFAULT; *(u64 *)a[0] = s; } return s; }

    case C_GETRANDOM: { if (!ok_for(p, a[0], a[1], true)) return -EFAULT; u8 r[64]; for (u64 i = 0, k; i < a[1]; i += k) { k = a[1] - i < 64 ? a[1] - i : 64; random_bytes(r, k); memcpy((u8 *)a[0] + i, r, k); } return a[1]; }
    case C_GETAFFINITY: if (a[1] < 8 || !ok_for(p, a[2], 8, true)) return -EINVAL; *(u64 *)a[2] = 1; return 8;
    case C_UNAME: {
        static const char *const says[6] = { OS_NAME, "chiral", OS_VERSION, OS_NAME " " OS_VERSION, ARCH_NAME[0] == 'a' ? "aarch64" : "x86_64", "" };
        if (!ok_for(p, a[0], 390, true)) return -EFAULT;
        for (int i = 0; i < 6; i++) strlcpy((char *)a[0] + i * 65, says[i], 65);
        return 0;
    }
    case C_GETRLIMIT: case C_PRLIMIT: {
        u64 to = call == C_PRLIMIT ? a[3] : a[1], kind = call == C_PRLIMIT ? a[1] : a[0];
        if (!to) return 0;
        if (!ok_for(p, to, 16, true)) return -EFAULT;
        ((u64 *)to)[0] = ((u64 *)to)[1] = kind == 3 ? 8UL << 20 : kind == 7 ? MAX_HANDLES : ~0UL;
        return 0;
    }
    case C_SYSINFO: {
        if (!ok_for(p, a[0], 112, true)) return -EFAULT;
        u64 s[14] = { ticks / HZ, 0, 0, 0, p->limit * PAGE, (p->limit > p->pages ? p->limit - p->pages : 0) * PAGE };
        s[13] = 1;                                  /* memory is counted in units of 1 byte */
        memcpy((void *)a[0], s, 112);
        return 0;
    }
    }
    return -ENOSYS;
}
void program_call(struct frame *f) {
    u64 a[6], call = frame_call(f, a);
    frame_answer(f, answer(task_current()->prog, f, call, a));
}
#endif
