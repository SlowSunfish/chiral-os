/* Drivers that are not part of the kernel. Each is a .drv file for one kind of
 * computer. We look for one only if the hardware is there, on this computer
 * first and then on linked ones.
 *
 * A driver can do anything the kernel can, so we never run one just because
 * somebody sent it. The kernel carries the SHA-256 fingerprint of every driver
 * that was built together with it, and refuses all others. */
#include "drivers.h"
#include "../kernel/crypto.h"

static const struct { const char *file; u8 fingerprint[32]; } trusted[] = {
#include "trusted.h"
    { NULL, {0} } };

/* Which hardware needs which loadable driver. */
static struct { u32 virtio; const char *driver; bool loaded; } wanted[] = { { 4, "random", false } };
#define WANTED (int)(sizeof wanted / sizeof *wanted)

static void offer_random(bool (*fill)(void *, size_t)) { random_device = fill; }
static u64 api_lock(void) { return lock(); }
static void api_unlock(u64 f) { unlock(f); }
static const struct driver_api api = { virtio_start, virtio_queue_open, virtio_ready, virtio_send, virtio_done,
                                       task_sleep, api_lock, api_unlock, offer_random };

struct header { u32 magic, version, file_size, memory_size, main, fix_start, fix_end, zero; };
struct fix { u64 where, kind; int64_t value; };         /* a pointer that depends on the load address */

static bool is_trusted(const char *file, const u8 *data, size_t n) {
    u8 h[32];
    sha256(data, n, h);
    for (int i = 0; trusted[i].file; i++)
        if (!strcmp(trusted[i].file, file) && !memcmp(trusted[i].fingerprint, h, 32)) return true;
    return false;
}
static const char *start(const u8 *data, size_t n, const struct device *d) {
    struct header h;
    if (n < sizeof h) return "damaged file";
    memcpy(&h, data, sizeof h);
    if (h.magic != DRIVER_MAGIC || h.version != DRIVER_API) return "made for a different version of " OS_NAME;
    if (h.file_size != n || h.memory_size < n || h.memory_size > 1 << 20 || h.main >= n ||
        h.fix_end > n || h.fix_start > h.fix_end) return "damaged file";
    size_t pages = (h.memory_size + PAGE - 1) / PAGE;
    u8 *m = pages_alloc(pages);
    if (!m) return "out of memory";
    memset(m, 0, pages * PAGE);
    memcpy(m, data, n);
    for (u32 at = h.fix_start; at + sizeof(struct fix) <= h.fix_end; at += sizeof(struct fix)) {
        struct fix *x = (struct fix *)(m + at);
        if ((x->kind != 8 && x->kind != 1027) || x->where + 8 > n) { pages_free(m, pages); return "damaged file"; }
        *(u64 *)(m + x->where) = (u64)m + x->value;
    }
    cpu_sync_code(m, n);
    const char *(*main)(const struct driver_api *, const struct device *) = (void *)(m + h.main);
    return main(&api, d);       /* if it fails its memory stays: the device might still be using it */
}
static void file_name(char *out, const char *driver) { ksnprintf(out, MAX_NAME, "%s-%s.drv", driver, ARCH_NAME); }

static const char missing[] = "not on this computer";
static const char *load(int w) {
    char name[MAX_NAME];
    file_name(name, wanted[w].driver);
    fs_lock();
    struct file *f = fs_find(name);
    const char *e = missing;
    if (f && f->size) e = is_trusted(name, fs_data(f), f->size) ? start(fs_data(f), f->size, device_virtio(wanted[w].virtio))
                                                   : "refused: its fingerprint is not one this kernel trusts";
    fs_unlock();
    if (!e) wanted[w].loaded = true;
    return e;
}
void drivers_init(void) {
    if (!device_count) devices_scan();
    for (int w = 0; w < WANTED; w++) if (device_virtio(wanted[w].virtio)) load(w);
}

/* Ask linked computers for a driver, whatever kind of computer they are. */
static const char *fetch(int w) {
    struct link_peer peers[8];
    char name[MAX_NAME];
    file_name(name, wanted[w].driver);
    int n = link_peers(peers, 8);
    if (n > 8) n = 8;
    const char *e = n ? "no linked computer has it" : "not on this computer, and no computer is linked";
    for (int i = 0; i < n; i++) {
        u8 *data; size_t size;
        if (link_request(peers[i].id, LINK_GET, name, strlen(name), &data, &size)) continue;
        if (!is_trusted(name, data, size)) e = "refused: its fingerprint is not one this kernel trusts";
        else if (!(e = fs_write(name, data, size))) kprintf("Got %s (%lu bytes) from %s\n", name, size, peers[i].name);
        kfree(data);
        if (!e) return NULL;
    }
    return e;
}

static void cmd_drivers(char *a) {
    if (*a && strcmp(a, "get")) { error("drivers", "say drivers, or drivers get"); return; }
    int shown = 0;
    for (int w = 0; w < WANTED; w++) {
        if (!device_virtio(wanted[w].virtio)) continue;
        shown++;
        if (*a && !wanted[w].loaded) {
            const char *here = load(w), *e = here;
            if (e && !(e = fetch(w))) e = load(w);
            else if (e && here != missing) e = here;    /* we have it, but something is wrong with it */
            if (e) { error(wanted[w].driver, e); continue; }
        }
        kprintf("  %-10s %s\n", wanted[w].driver, wanted[w].loaded ? "loaded" : "missing (try: drivers get)");
    }
    if (!shown) puts("This computer needs no extra drivers.\n");
}
LOCAL_COMMAND(drivers, "drivers [get]", "find and load missing drivers", cmd_drivers);

static const char *describe(const struct device *d, const char **driver) {
    *driver = "no driver yet";
    if (d->name) { *driver = "built in"; return d->name; }
    switch (d->virtio) {
    case 1: *driver = "built in"; return "Network card";
    case 2: *driver = "built in"; return "Disk";
    case 18: *driver = "built in"; return "Keyboard or mouse";
    case 4: *driver = wanted[0].loaded ? "random (loaded)" : "random (missing)"; return "Random number generator";
    }
    switch (d->class) {
    case 0x0101: *driver = "built in"; return "Disk controller (IDE)";
    case 0x0106: return "Disk controller (SATA)";
    case 0x0108: return "SSD (NVMe)";
    case 0x0200: return "Network card";
    case 0x0280: return "Wireless card";
    case 0x0300: *driver = "built in (text)"; return "Graphics";
    case 0x0401: case 0x0403: return "Sound";
    case 0x0C03: return "USB controller";
    }
    if (d->class >> 8 == 6) { *driver = "not needed"; return "Bridge"; }
    return "Unknown device";
}
static void cmd_hardware(char *a) {
    (void)a;
    devices_scan();
    kprintf("  %-10s %-26s %-11s %s\n", "WHERE", "WHAT", "ID", "DRIVER");
    for (int i = 0; i < device_count; i++) {
        const char *driver, *what = describe(&devices[i], &driver);
        char id[12] = "-";
        if (devices[i].vendor) ksnprintf(id, sizeof id, "%04x:%04x", devices[i].vendor, devices[i].product);
        kprintf("  %-10s %-26s %-11s %s\n", devices[i].place, what, id, driver);
    }
}
COMMAND(hardware, "hardware", "what this computer is made of", cmd_hardware);
