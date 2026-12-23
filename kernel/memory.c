/* Two allocators, one on top of the other:
 *   pages_alloc  hands out whole 4 KB pages, tracked by one bit each
 *   kmalloc      hands out any size, from chunks it takes from pages_alloc
 *                when it needs them, so we only ever hold what we use */
#include "kernel.h"

#define MAX_PAGES (4UL * 1024 * 1024 * 1024 / PAGE)     /* we use memory below 4 GB for now */
static u8 *bitmap;                                      /* 1 = in use */
static u64 end_page, first_page, total_pages, free_pages;
static u64 lowest;                                      /* every page below this is in use */
extern char __kernel_start[], __kernel_end[];

static bool used(u64 p) { return bitmap[p / 8] & (1 << p % 8); }
static void mark(u64 p, bool u) { if (u) bitmap[p / 8] |= 1 << p % 8; else bitmap[p / 8] &= ~(1 << p % 8); }

void *pages_alloc(size_t count) {
    u64 f = lock(), run = 0;
    void *result = NULL;
    if (lowest < first_page) lowest = first_page;
    while (lowest < end_page && used(lowest)) lowest++;
    for (u64 p = lowest; count && p < end_page; p++) {
        run = used(p) ? 0 : run + 1;
        if (run < count) continue;
        u64 first = p + 1 - count;
        for (u64 i = first; i <= p; i++) mark(i, true);
        free_pages -= count;
        result = (void *)(first * PAGE);
        break;
    }
    unlock(f);
    return result;
}
void pages_free(void *ptr, size_t count) {
    u64 f = lock();
    for (u64 p = (u64)ptr / PAGE; count--; p++) {
        if (!used(p)) panic("pages_free: page was already free");
        mark(p, false);
        if (p < lowest) lowest = p;
        free_pages++;
    }
    unlock(f);
}

/* --- kmalloc: a list of blocks in address order, first one that fits ----- */
#define BLOCK_MAGIC 0xB10CB10CB10CB10CUL
struct block { u64 magic, size; struct block *next; u64 is_free; };
static struct block *heap;
static u64 heap_size, heap_used;

static bool grow(size_t n) {
    size_t pages = (n + sizeof(struct block) + PAGE - 1) / PAGE;
    if (pages < 8) pages = 8;
    struct block *b = pages_alloc(pages), **at = &heap;
    if (!b) return false;
    while (*at && *at < b) at = &(*at)->next;
    *b = (struct block){ BLOCK_MAGIC, pages * PAGE - sizeof *b, *at, true };
    *at = b;
    heap_size += pages * PAGE;
    return true;
}

void *kmalloc(size_t n) {
    if (!n || n > 1UL << 30) return NULL;
    n = (n + 15) & ~15UL;
    u64 f = lock();
    void *result = NULL;
retry:
    for (struct block *b = heap; b; b = b->next) {
        if (b->magic != BLOCK_MAGIC) panic("kmalloc: heap is corrupted");
        if (!b->is_free || b->size < n) continue;
        if (b->size >= n + sizeof *b + 16) {            /* split off the rest */
            struct block *rest = (void *)((u8 *)(b + 1) + n);
            *rest = (struct block){ BLOCK_MAGIC, b->size - n - sizeof *b, b->next, true };
            b->size = n;
            b->next = rest;
        }
        b->is_free = false;
        heap_used += b->size;
        result = b + 1;
        break;
    }
    if (!result && grow(n)) goto retry;
    unlock(f);
    return result;
}
void kfree(void *p) {
    if (!p) return;
    u64 f = lock();
    struct block *b = (struct block *)p - 1;
    if (b->magic != BLOCK_MAGIC || b->is_free) panic("kfree: bad pointer or freed twice");
    b->is_free = true;
    heap_used -= b->size;
    for (b = heap; b; ) {                               /* join free neighbors */
        struct block *n = b->next;
        if (b->is_free && n && n->is_free && (u8 *)(b + 1) + b->size == (u8 *)n) { b->size += sizeof *n + n->size; b->next = n->next; n->magic = 0; }
        else b = n;
    }
    unlock(f);
}

struct mem_stats memory_stats(void) {
    u64 kernel = (u64)(__kernel_end - __kernel_start);
    return (struct mem_stats){ total_pages * PAGE + kernel, (total_pages - free_pages) * PAGE + kernel,
                               kernel, heap_size, heap_used };
}

/* arch_memory is asked four times: to find the end of memory, then a
 * place for our own bitmap, then so
 * usable ranges can free pages, and last so reserved ranges win any overlap. */
static enum { MEASURE, PLACE, FREE, RESERVE } pass;
static u64 bitmap_pages;
static void add_range(u64 base, u64 length, bool usable) {
    if (usable == (pass == RESERVE)) return;
    u64 from = base, to = base + length;
    from = usable ? (from + PAGE - 1) / PAGE : from / PAGE;
    to   = usable ? to / PAGE : (to + PAGE - 1) / PAGE;
    if (to > MAX_PAGES) to = MAX_PAGES;
    if (pass == MEASURE) { if (from < to && to > end_page) end_page = to; return; }
    if (from < first_page) from = first_page;
    if (pass == PLACE) { if (!bitmap && from + bitmap_pages <= to) bitmap = (u8 *)(from * PAGE); return; }
    for (u64 p = from; p < to && p < end_page; p++) mark(p, !usable);
}
void memory_init(void) {
    arch_memory(add_range);
    first_page = ((u64)__kernel_end + PAGE - 1) / PAGE;
    bitmap_pages = (end_page / 8 + PAGE) / PAGE;
    pass = PLACE;   arch_memory(add_range);
    if (!bitmap) panic("No room to keep track of memory");
    memset(bitmap, 0xFF, bitmap_pages * PAGE);          /* nothing is free until we say so */
    pass = FREE;    arch_memory(add_range);
    pass = RESERVE; arch_memory(add_range);
    for (u64 p = first_page; p < end_page; p++) free_pages += !used(p);
    total_pages = free_pages;
    if (free_pages < 256) panic("Not enough memory");
    for (u64 i = 0; i < bitmap_pages; i++) { mark((u64)bitmap / PAGE + i, true); free_pages--; }
}
