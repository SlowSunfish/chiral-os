/* What is this computer made of? */
#include "drivers.h"

struct device devices[MAX_DEVICES];
int device_count;

static void found(const struct device *d) { if (device_count < MAX_DEVICES) devices[device_count++] = *d; }
void devices_scan(void) { device_count = 0; arch_devices(found); }
const struct device *device_virtio(u32 type) {
    for (int i = 0; i < device_count; i++) if (devices[i].virtio == type) return &devices[i];
    return NULL;
}
