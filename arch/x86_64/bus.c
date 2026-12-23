/* PCI: every part of a PC answers with an ID when asked at its address. */
#include "x86.h"

static u32 pci_read(int bus, int slot, int function, int offset) {
    u64 f = lock();
    outl(0xCF8, 1u << 31 | bus << 16 | slot << 11 | function << 8 | (offset & 0xFC));
    u32 v = inl(0xCFC);
    unlock(f);
    return v;
}
static void pci_write(int bus, int slot, int function, int offset, u32 v) {
    u64 f = lock();
    outl(0xCF8, 1u << 31 | bus << 16 | slot << 11 | function << 8 | (offset & 0xFC));
    outl(0xCFC, v);
    unlock(f);
}
static void scan(int bus, int depth, void (*found)(const struct device *)) {
    for (int slot = 0; slot < 32; slot++)
        for (int fn = 0; fn < 8; fn++) {
            u32 id = pci_read(bus, slot, fn, 0), kind = pci_read(bus, slot, fn, 0x0C) >> 16;
            if ((id & 0xFFFF) == 0xFFFF) { if (!fn) break; continue; }
            struct device d = { .vendor = id & 0xFFFF, .product = id >> 16, .class = pci_read(bus, slot, fn, 8) >> 16 };
            ksnprintf(d.place, sizeof d.place, "pci %x:%x.%x", bus, slot, fn);
            u32 bar = pci_read(bus, slot, fn, 0x10);
            if (d.vendor == 0x1AF4 && d.product >= 0x1000 && d.product < 0x1040 && bar & 1) {
                d.virtio = pci_read(bus, slot, fn, 0x2C) >> 16;
                d.base = bar & 0xFFFC;
                pci_write(bus, slot, fn, 4, (pci_read(bus, slot, fn, 4) & 0xFFFF) | 5);   /* let it use ports and memory */
            }
            found(&d);
            if ((kind & 0x7F) == 1 && depth < 8) {              /* a bridge: look behind it */
                int behind = pci_read(bus, slot, fn, 0x18) >> 8 & 0xFF;
                if (behind > bus) scan(behind, depth + 1, found);
            }
            if (!fn && !(kind & 0x80)) break;                   /* this device has only one function */
        }
}
void arch_devices(void (*found)(const struct device *)) {
    static const char *const fixed[][2] = { { "keyboard", "Keyboard (PS/2)" }, { "cmos", "Clock" }, { "com1", "Serial port" } };
    for (int i = 0; i < 3; i++) {
        struct device d = { .name = fixed[i][1] };
        strlcpy(d.place, fixed[i][0], sizeof d.place);
        found(&d);
    }
    scan(0, 0, found);
}

u32 virtio_get(u64 b, enum virtio_reg r) {
    switch (r) {
    case V_FEATURES: return inl(b);
    case V_QUEUE_SIZE: return inw(b + 12);
    case V_QUEUE_PAGE: return inl(b + 8);
    case V_STATUS: return inb(b + 18);
    default: return 0;
    }
}
void virtio_set(u64 b, enum virtio_reg r, u32 v) {
    switch (r) {
    case V_ACCEPT: outl(b + 4, v); break;
    case V_QUEUE_PAGE: outl(b + 8, v); break;
    case V_QUEUE_SELECT: outw(b + 14, v); break;
    case V_NOTIFY: outw(b + 16, v); break;
    case V_STATUS: outb(b + 18, v); break;
    default: break;
    }
}
u8 virtio_config(u64 b, int offset) { return inb(b + 20 + offset); }
void virtio_queue_size(u64 b, u32 size) { (void)b; (void)size; }
