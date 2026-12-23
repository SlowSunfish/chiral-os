/* Virtio disk, for the ARM version. (The PC version uses arch/x86_64/disk.c.) */
#include "drivers.h"

static struct virtio_queue q;
static enum { UNTRIED, WORKS, BROKEN } state;

static bool transfer(u32 sector, void *data, u32 count, bool write) {
    if (state == UNTRIED) {
        if (!device_count) devices_scan();
        const struct device *d = device_virtio(2);
        state = d && virtio_start(d->base) && virtio_queue_open(&q, d->base, 0) ? WORKS : BROKEN;
        if (state == WORKS) virtio_ready(d->base);
    }
    if (state != WORKS) return false;
    static struct { u32 type, unused; u64 sector; } request;
    static volatile u8 status;
    request.type = write; request.sector = sector;
    status = 255;
    struct virtio_part parts[3] = { { &request, 16, false }, { data, 512 * count, !write }, { (void *)&status, 1, true } };
    virtio_send(&q, 0, parts, 3);
    u16 buffer; u32 length;
    for (u64 end = ticks + 5 * HZ; ticks < end; )
        if (virtio_done(&q, &buffer, &length)) return status == 0;
    state = BROKEN;                         /* it may still write to our memory: never use it again */
    return false;
}
static bool all(u32 sector, void *buf, u32 count, bool write) {
    for (u32 n; count; count -= n, sector += n, buf = (u8 *)buf + 512 * n) { n = count > 128 ? 128 : count; if (!transfer(sector, buf, n, write)) return false; }
    return true;
}
bool disk_read(u32 sector, void *buf, u32 count) { return all(sector, buf, count, false); }
bool disk_write(u32 sector, const void *buf, u32 count) { return all(sector, (void *)buf, count, true); }
