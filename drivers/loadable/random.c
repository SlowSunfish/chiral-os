/* Hardware random number generator (virtio). This one is a separate file,
 * random-ARCH.drv: it is not in the kernel, and is loaded only if the computer
 * has the device. Copy this file to start a new loadable driver. */
#include "../drivers.h"

static const struct driver_api *kernel;
static struct virtio_queue q;
static u8 buffer[32];
static volatile bool broken;

static bool fill(void *out, size_t n) {
    u16 id; u32 length = 0;
    if (n > sizeof buffer || broken) return false;
    u64 f = kernel->lock();
    kernel->virtio_send(&q, 0, &(struct virtio_part){ buffer, sizeof buffer, true }, 1);
    bool ok = false;
    for (int i = 0; i < 20000000 && !ok; i++) ok = kernel->virtio_done(&q, &id, &length);
    if (!ok) broken = true;
    ok = ok && length >= n;
    for (size_t i = 0; ok && i < n; i++) { ((volatile u8 *)out)[i] = buffer[i]; ((volatile u8 *)buffer)[i] = 0; }
    kernel->unlock(f);
    return ok;
}

/* Returns NULL if it works, or what went wrong. */
__attribute__((visibility("default")))
const char *driver_main(const struct driver_api *api, const struct device *d) {
    kernel = api;
    if (!api->virtio_start(d->base) || !api->virtio_queue_open(&q, d->base, 0)) return "the device did not start";
    api->virtio_ready(d->base);
    u8 test[32];
    if (!fill(test, 32)) return "the device gave no numbers";
    api->offer_random(fill);
    return NULL;
}
