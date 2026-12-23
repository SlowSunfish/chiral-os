/* Network card (virtio). It sends and receives raw Ethernet frames. */
#include "drivers.h"

#define HEADER 10               /* virtio puts this in front of every frame */
#define SLOTS 32
#define SLOT 2048
static struct virtio_queue rx, tx;
static u8 *rx_memory, *tx_memory;
static u32 tx_busy;             /* one bit for each slot */
static bool open;
u8 net_mac[6];

static void listen(int slot) {
    virtio_send(&rx, slot, &(struct virtio_part){ rx_memory + slot * SLOT, SLOT, true }, 1);
}
bool net_open(void) {
    if (open) return true;
    const struct device *d = device_virtio(1);
    if (!d || !virtio_start(d->base)) return false;
    rx_memory = pages_alloc(2 * SLOTS * SLOT / PAGE);
    if (!rx_memory) return false;
    tx_memory = rx_memory + SLOTS * SLOT;
    if (!virtio_queue_open(&rx, d->base, 0) || !virtio_queue_open(&tx, d->base, 1) || rx.size < SLOTS || tx.size < SLOTS) return false;
    for (int i = 0; i < 6; i++) net_mac[i] = virtio_config(d->base, i);
    virtio_ready(d->base);
    for (int i = 0; i < SLOTS; i++) listen(i);
    return open = true;
}
void net_send(const void *frame, size_t n) {
    u16 slot; u32 length;
    if (!open || n > MAX_FRAME) return;
    u64 f = lock();
    while (virtio_done(&tx, &slot, &length)) if (slot < SLOTS) tx_busy &= ~(1u << slot);
    for (slot = 0; slot < SLOTS && tx_busy & 1u << slot; slot++) {}
    if (slot < SLOTS) {         /* else: full. Drop it; Link sends lost things again */
        u8 *m = tx_memory + slot * SLOT;
        memset(m, 0, HEADER + 60);
        memcpy(m + HEADER, frame, n);
        tx_busy |= 1u << slot;
        virtio_send(&tx, slot, &(struct virtio_part){ m, HEADER + (n < 60 ? 60 : n), false }, 1);
    }
    unlock(f);
}
size_t net_receive(void *frame) {
    u16 slot; u32 length;
    if (!open || !virtio_done(&rx, &slot, &length) || slot >= SLOTS) return 0;
    size_t n = length > HEADER ? length - HEADER : 0;
    if (n > MAX_FRAME) n = 0;
    memcpy(frame, rx_memory + slot * SLOT + HEADER, n);
    listen(slot);
    return n;
}
