/* QEMU's ARM computer has 32 slots for virtio devices at fixed addresses. */
#include "arm.h"
#define SLOTS 0x0A000000UL

void arch_devices(void (*found)(const struct device *)) {
    static const char *const fixed[][2] = { { "uart", "Serial port (terminal)" }, { "rtc", "Clock" }, { "gic", "Interrupt controller" } };
    for (int i = 0; i < 3; i++) {
        struct device d = { .name = fixed[i][1] };
        strlcpy(d.place, fixed[i][0], sizeof d.place);
        found(&d);
    }
    for (int i = 0; i < 32; i++) {
        u64 b = SLOTS + i * 0x200;
        if (REG(b) != 0x74726976 || REG(b + 4) != 1 || !REG(b + 8)) continue;   /* "virt", legacy, not empty */
        struct device d = { .virtio = REG(b + 8), .base = b };
        ksnprintf(d.place, sizeof d.place, "slot %d", i);
        found(&d);
    }
}
u32 virtio_get(u64 b, enum virtio_reg r) {
    switch (r) {
    case V_FEATURES: REG(b + 0x14) = 0; return REG(b + 0x10);
    case V_QUEUE_SIZE: { u32 max = REG(b + 0x34); return max < 256 ? max : 256; }
    case V_QUEUE_PAGE: return REG(b + 0x40);
    case V_STATUS: return REG(b + 0x70);
    default: return 0;
    }
}
void virtio_set(u64 b, enum virtio_reg r, u32 v) {
    switch (r) {
    case V_ACCEPT: REG(b + 0x24) = 0; REG(b + 0x20) = v; REG(b + 0x28) = PAGE; break;
    case V_QUEUE_PAGE: REG(b + 0x3C) = PAGE; REG(b + 0x40) = v; break;
    case V_QUEUE_SELECT: REG(b + 0x30) = v; break;
    case V_NOTIFY: REG(b + 0x50) = v; break;
    case V_STATUS: REG(b + 0x70) = v; break;
    default: break;
    }
}
u8 virtio_config(u64 b, int offset) { return *(volatile u8 *)(b + 0x100 + offset); }
void virtio_queue_size(u64 b, u32 size) { REG(b + 0x38) = size; }
bool arch_framebuffer(struct screen_info *out) { (void)out; return false; }     /* not yet */
