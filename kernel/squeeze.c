/* Memory that nobody has used for a while is squeezed: packed into less room,
 * and unpacked the moment it is touched. This file packs one 4 KB page, and
 * keeps the results on shelves. program.c decides which pages, and when. */
#include "program.h"
#ifndef __wasm__

/* --- Packing ------------------------------------------------------------------
 * Runs of new bytes, each followed by "copy LENGTH bytes from DISTANCE back". */
#define MOST 2008                               /* packed bigger than this is not worth it */
static u8 *put_n(u8 *o, u32 v) { while (v >= 128) { *o++ = v | 128; v >>= 7; } *o++ = v; return o; }
u32 pack_page(const u8 *in, u8 *out) {
    static u16 seen[1024];                      /* one page at a time: callers hold the squeezer's lock */
    memset(seen, 0, sizeof seen);
    u8 *o = out, *end = out + MOST;
    u32 i = 0, plain = 0;
    while (i + 8 <= PAGE) {
        u32 v; memcpy(&v, in + i, 4);
        u32 h = v * 2654435761u >> 22, at = seen[h], n = 0;
        seen[h] = i + 1;
        if (at && !memcmp(in + at - 1, in + i, 4)) { n = 4; while (i + n < PAGE && in[i + n] == in[at - 1 + n]) n++; }
        if (n < 5) { i += 1 + ((i - plain) >> 6); continue; }     /* hurry through what does not repeat */
        if (o + (i - plain) + 8 > end) return 0;
        o = put_n(o, i - plain); memcpy(o, in + plain, i - plain); o += i - plain;
        o = put_n(o, n); o = put_n(o, i - (at - 1));
        i += n; plain = i;
    }
    if (plain < PAGE) {
        if (o + (PAGE - plain) + 4 > end) return 0;
        o = put_n(o, PAGE - plain); memcpy(o, in + plain, PAGE - plain); o += PAGE - plain;
    }
    return o - out;
}
void unpack_page(const u8 *in, u8 *out) {
    for (u32 at = 0; at < PAGE; ) {
        u32 v[3], k = 0;
        for (v[0] = 0; ; k += 7) { u8 b = *in++; v[0] |= (b & 127) << k; if (!(b & 128)) break; }
        memcpy(out + at, in, v[0]); in += v[0]; at += v[0];
        if (at >= PAGE) break;
        for (int j = 1; j < 3; j++) for (v[j] = 0, k = 0; ; k += 7) { u8 b = *in++; v[j] |= (b & 127) << k; if (!(b & 128)) break; }
        if (v[2] >= 8) for (; v[1] >= 8; v[1] -= 8, at += 8) memcpy(out + at, out + at - v[2], 8);
        for (; v[1]--; at++) out[at] = out[at - v[2]];
    }
}

/* --- Shelves: pages cut into 2 to 50 equal slots ------------------------------- */
struct shelf { struct shelf *next, **from; u64 taken; u32 slots, used; u64 fill[2]; };
_Static_assert(sizeof(struct shelf) == 48, "slots must start at a multiple of 16");
static struct shelf *with_room[51];
static u32 slot_size(u32 slots) { return (PAGE - sizeof(struct shelf)) / slots & ~15u; }
static void hang(struct shelf *s) { struct shelf **at = &with_room[s->slots]; s->next = *at; s->from = at; if (*at) (*at)->from = &s->next; *at = s; }
static void unhang(struct shelf *s) { *s->from = s->next; if (s->next) s->next->from = s->from; }

void *store_put(const void *data, u32 n, u32 *costs) {      /* NULL: no memory */
    u32 slots = 50;
    while (slots > 2 && slot_size(slots) < n) slots--;
    *costs = slot_size(slots);
    if (*costs < n) return NULL;
    u64 f = lock();
    struct shelf *s = with_room[slots];
    if (!s) {
        if (!(s = pages_alloc(1))) { unlock(f); return NULL; }
        *s = (struct shelf){ .slots = slots };
        hang(s);
    }
    u32 i = __builtin_ctzl(~s->taken);
    s->taken |= 1UL << i;
    if (++s->used == slots) unhang(s);
    unlock(f);
    u8 *to = (u8 *)(s + 1) + i * *costs;
    memcpy(to, data, n);
    return to;
}
u32 store_free(void *p) {                       /* returns what it cost */
    struct shelf *s = (void *)((u64)p & ~(PAGE - 1));
    u32 size = slot_size(s->slots), i = ((u8 *)p - (u8 *)(s + 1)) / size;
    u64 f = lock();
    if (s->used == s->slots) hang(s);
    s->taken &= ~(1UL << i);
    if (!--s->used) { unhang(s); pages_free(s, 1); }
    unlock(f);
    return size;
}
#endif
