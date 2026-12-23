#pragma once
#include "../kernel/kernel.h"

/* --- hardware.c ---------------------------------------------------------- */
#define MAX_DEVICES 40
extern struct device devices[MAX_DEVICES];
extern int device_count;
void devices_scan(void);
const struct device *device_virtio(u32 type);

/* --- virtio.c: queues that a device and we pass buffers through ----------- */
struct virtio_queue {
    u64 base;
    u16 index, size, seen;
    volatile struct virtio_buffer { u64 address; u32 length; u16 flags, next; } *buffers;
    volatile u16 *available;                            /* flags, index, ring... */
    volatile struct { u16 flags, index; struct { u32 id, length; } ring[]; } *used;
};
bool virtio_start(u64 base);                            /* wake the device up */
bool virtio_queue_open(struct virtio_queue *q, u64 base, int index);
void virtio_ready(u64 base);
struct virtio_part { void *data; u32 length; bool device_writes; };
void virtio_send(struct virtio_queue *q, u16 first_buffer, const struct virtio_part *parts, int count);
bool virtio_done(struct virtio_queue *q, u16 *buffer, u32 *length); /* true if one came back */

/* --- net.c --------------------------------------------------------------- */
#define MAX_FRAME 1514
bool net_open(void);
extern u8 net_mac[6];
void net_send(const void *frame, size_t n);
size_t net_receive(void *frame);                        /* 0 if nothing arrived */

/* --- virtio_input.c ------------------------------------------------------- */
void input_start(void);

/* --- loader.c ------------------------------------------------------------ */
void drivers_init(void);

/* What a loadable driver may use. It gets no other way into the kernel. */
#define DRIVER_MAGIC 0x56524443                         /* "CDRV" */
#define DRIVER_API 1
struct driver_api {
    bool (*virtio_start)(u64 base);
    bool (*virtio_queue_open)(struct virtio_queue *q, u64 base, int index);
    void (*virtio_ready)(u64 base);
    void (*virtio_send)(struct virtio_queue *q, u16 first, const struct virtio_part *parts, int count);
    bool (*virtio_done)(struct virtio_queue *q, u16 *buffer, u32 *length);
    void (*task_sleep)(u64 ticks);
    u64  (*lock)(void);
    void (*unlock)(u64 f);
    void (*offer_random)(bool (*fill)(void *out, size_t n));
};
