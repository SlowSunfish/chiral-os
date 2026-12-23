/* Virtio: we put buffers in a ring in memory, and the device fills or empties
 * them. This is the older ("legacy") layout, which QEMU offers on both kinds of
 * computer. */
#include "drivers.h"

static u16 ring_get(volatile u16 *p) { u16 v = *p; __sync_synchronize(); return v; }

bool virtio_start(u64 base) {
    virtio_set(base, V_STATUS, 0);
    virtio_set(base, V_STATUS, 1);
    virtio_set(base, V_STATUS, 3);
    virtio_set(base, V_ACCEPT, 0);                      /* no optional features */
    return virtio_get(base, V_STATUS) == 3;
}
void virtio_ready(u64 base) { virtio_set(base, V_STATUS, 7); }

bool virtio_queue_open(struct virtio_queue *q, u64 base, int index) {
    virtio_set(base, V_QUEUE_SELECT, index);
    u32 size = virtio_get(base, V_QUEUE_SIZE);
    if (!size || virtio_get(base, V_QUEUE_PAGE)) return false;  /* missing, or already in use */
    virtio_queue_size(base, size);
    u64 first = size * 16 + 6 + size * 2, second = 6 + size * 8;
    first = (first + PAGE - 1) / PAGE;
    size_t pages = first + (second + PAGE - 1) / PAGE;
    u8 *m = pages_alloc(pages);
    if (!m) return false;
    memset(m, 0, pages * PAGE);
    *q = (struct virtio_queue){ .base = base, .index = index, .size = size, .buffers = (void *)m,
                                .available = (void *)(m + size * 16), .used = (void *)(m + first * PAGE) };
    q->available[0] = 1;                                /* no interrupts: we look ourselves */
    virtio_set(base, V_QUEUE_PAGE, (u64)m / PAGE);
    return true;
}
void virtio_send(struct virtio_queue *q, u16 first, const struct virtio_part *parts, int count) {
    for (int i = 0; i < count; i++) {
        volatile struct virtio_buffer *b = &q->buffers[first + i];
        b->address = (u64)parts[i].data;
        b->length = parts[i].length;
        b->flags = (i + 1 < count) | parts[i].device_writes << 1;
        b->next = first + i + 1;
    }
    u16 at = q->available[1];
    q->available[2 + at % q->size] = first;
    __sync_synchronize();                               /* the entry first, then the count */
    q->available[1] = at + 1;
    __sync_synchronize();
    virtio_set(q->base, V_NOTIFY, q->index);
}
bool virtio_done(struct virtio_queue *q, u16 *buffer, u32 *length) {
    if (ring_get(&q->used->index) == q->seen) return false;
    *buffer = q->used->ring[q->seen % q->size].id;
    *length = q->used->ring[q->seen % q->size].length;
    q->seen++;
    return *buffer < q->size;
}
