/* Random numbers. Everything unpredictable is stirred into a pool with SHA-256:
 * the exact moment of each key press, and hardware random numbers where the
 * computer has them. Without either, a computer is a very predictable thing. */
#include "kernel.h"
#include "crypto.h"

static u8 pool[32];
static u32 credit;                              /* our careful guess: bits nobody can predict */
bool (*random_device)(void *out, size_t n);

void random_mix(const void *data, size_t n) {
    struct sha256 c;
    u64 f = lock();
    sha256_start(&c); sha256_add(&c, pool, 32); sha256_add(&c, data, n); sha256_end(&c, pool);
    unlock(f);
}
void random_key_pressed(void) {
    u64 t = cpu_cycles();
    random_mix(&t, 8);
    credit += 2;
}
static void stir_hardware(void) {
    u64 v[5] = { cpu_cycles() };
    struct datetime t = clock_read();
    random_mix(&t, sizeof t);
    int got = 0;
    while (got < 4 && cpu_random(&v[1 + got])) got++;
    if (got == 4) credit += 128;
    random_mix(v, sizeof v);
    u8 more[32];
    if (random_device && random_device(more, 32)) { random_mix(more, 32); credit += 128; }
}
bool random_good(void) {
    if (credit < 128) stir_hardware();
    return credit >= 128;
}
void random_bytes(void *out, size_t n) {
    stir_hardware();
    for (u8 *p = out; n; ) {
        u8 block[32], next[33];
        u64 f = lock();
        memcpy(next, pool, 32);
        next[32] = 1; sha256(next, 33, block);      /* what we hand out... */
        next[32] = 2; sha256(next, 33, pool);       /* ...never reveals the pool */
        unlock(f);
        size_t take = n < 32 ? n : 32;
        memcpy(p, block, take);
        p += take; n -= take;
    }
}
static void cmd_random(char *a) {
    (void)a;
    u64 v; random_bytes(&v, 8);
    kprintf("%lu\n", v % 1000000);
}
COMMAND(random, "random", "a random number up to 999999", cmd_random);
