/* Count prime numbers, using every linked computer at once. The range is cut
 * into chunks; whoever is free takes the next one. If a computer disappears,
 * its chunk goes back on the pile, so the answer is right either way. */
#include "../kernel/kernel.h"

#define CHUNKS 48
static struct link_peer team[9];                /* 0 is this computer */
static u32 done_by[9], total;
static int limit, workers;
static volatile bool cancel;
static volatile enum { TODO, TAKEN, DONE } chunk[CHUNKS];

static int first(int c) { return (int)((long)limit * c / CHUNKS); }
static u32 count(int from, int to, volatile bool *stop) {  /* from < n <= to */
    u32 found = 0;
    if (from < 2 && to >= 2) found++;
    for (int n = from + 1 > 3 ? (from + 1) | 1 : 3; n <= to && !*stop; n += 2) {
        int d = 3;
        while (d * d <= n && n % d) d += 2;
        found += d * d > n;
        if (!(n & 0x1FFE)) breathe();
    }
    return found;
}
static const char *ask(int who, int from, int to, u32 *out) {
    char text[40], *reply; size_t n; int v;
    int length = ksnprintf(text, sizeof text, "primes %d-%d", from, to);
    const char *e = link_request(team[who].id, LINK_RUN, text, length, (u8 **)&reply, &n);
    if (e) return e;
    if (n && reply[n - 1] == '\n') reply[n - 1] = 0;
    if (!parse_int(reply, &v)) e = "strange answer";
    *out = v;
    kfree(reply);
    return e;
}
static void worker(int who) {
    while (!cancel) {
        int c = -1, left = 0;
        u64 f = lock();
        for (int i = 0; i < CHUNKS; i++) { left += chunk[i] != DONE; if (c < 0 && chunk[i] == TODO) c = i; }
        if (c >= 0) chunk[c] = TAKEN;
        unlock(f);
        if (!left) break;
        if (c < 0) { task_sleep(1); continue; }  /* others are finishing; one of them may fail */
        u32 n = 0;
        bool ok = true;
        if (who) ok = !ask(who, first(c), first(c + 1), &n); else n = count(first(c), first(c + 1), &cancel);
        f = lock();
        if (ok && !cancel) { total += n; done_by[who]++; }
        chunk[c] = ok ? DONE : TODO;
        unlock(f);
        if (!ok) break;
    }
    u64 f = lock(); workers--; unlock(f);
}
static void cmd_primes(char *a) {
    char *mode = split(a), *dash = a;
    int from, to;
    while (*dash && *dash != '-') dash++;
    if (*dash) {                                /* one chunk: "FROM-TO" */
        *dash = 0;
        if (parse_int(a, &from) && parse_int(dash + 1, &to)) { static volatile bool never; kprintf("%u\n", count(from, to, &never)); }
        else error("primes", "give a number");
        return;
    }
    if (!parse_int(a, &limit) || limit < 2) { error("primes", "say how far to count, like primes 1000000"); return; }
    if (workers) { error("primes", "already running"); return; }
    int helpers = !strcmp(mode, "alone") ? 0 : link_peers(team + 1, 8);
    if (helpers > 8) helpers = 8;
    strlcpy(team[0].name, "this one", 16);
    memset(done_by, 0, sizeof done_by);
    for (int i = 0; i < CHUNKS; i++) chunk[i] = TODO;
    total = 0; cancel = false;
    u64 began = ticks;
    for (int i = 0; i <= helpers; i++) {
        u64 f = lock();
        if (task_spawn_protected("primes", worker, i) > 0) workers++;
        unlock(f);
    }
    while (workers) { if (key_cancel()) cancel = true; task_sleep(1); }
    if (cancel) { puts("Stopped\n"); return; }
    for (int i = 0; i < CHUNKS; i++) if (chunk[i] != DONE) { error("primes", "not enough memory to finish"); return; }
    u64 t = ticks - began;
    kprintf("%u primes up to %d, in %lu.%02lu seconds\n", total, limit, t / HZ, t % HZ);
    for (int i = 0; i <= helpers; i++) kprintf("  %-15s did %u of %d parts\n", team[i].name, done_by[i], CHUNKS);
}
COMMAND(primes, "primes N [alone]", "count primes, on all computers", cmd_primes);
