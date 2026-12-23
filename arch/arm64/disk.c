/* No disk driver for ARM yet, so files live in memory there. Next: virtio. */
#include "arm.h"
bool disk_read(u32 sector, void *buf) { (void)sector; (void)buf; return false; }
bool disk_write(u32 sector, const void *buf) { (void)sector; (void)buf; return false; }
