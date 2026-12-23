/* Keyboards, mice and tablets (virtio). Each sends small events: a key by its
 * number, a movement, and "that was all" at the end of a group. */
#include "drivers.h"

#define EVENTS 64
struct event { u16 type, code; u32 value; };
static struct input { struct virtio_queue q; struct event *events; } inputs[4];
static int input_count;

static void listen(struct input *in, int i) {
    virtio_send(&in->q, i, &(struct virtio_part){ &in->events[i], sizeof(struct event), true }, 1);
}
static void handle(const struct event *e) {
    static int dx, dy, x, y;
    static int down;
    static bool moved, placed;
    switch (e->type) {
    case 0:                                             /* that was all */
        if (placed) pointer_at(x, y, down); else if (moved) pointer_moved(dx, dy, down);
        dx = dy = 0;
        moved = false;
        break;
    case 1:
        if (e->code == 0x110 || e->code == 0x111) { int b = e->code - 0x10F; down = e->value ? down | b : down & ~b; moved = true; }  /* left, right */
        else if (e->code < 0x100) {
            int k = e->code;                            /* the few that we know under another number */
            key_event(k == 96 ? K_ENTER : k == 97 ? K_CTRL : k == 98 ? K_SLASH : k == 100 ? K_ALT : k == 126 ? K_SUPER : k, e->value != 0);
        }
        break;
    case 2: if (e->code == 0) dx += (int)e->value; else if (e->code == 1) dy += (int)e->value; else if (e->code == 8) pointer_wheel(-(int)e->value); moved = true; break;
    case 3: if (e->code == 0) x = e->value; else if (e->code == 1) y = e->value; placed = true; break;
    }
}
static void input_task(int unused) {
    (void)unused;
    for (;;) {
        for (int i = 0; i < input_count; i++) {
            u16 slot; u32 length;
            while (virtio_done(&inputs[i].q, &slot, &length)) {
                if (slot >= EVENTS) continue;
                struct event e = inputs[i].events[slot];
                listen(&inputs[i], slot);
                if (length == sizeof e) handle(&e);
            }
        }
        task_sleep(1);
    }
}
void input_start(void) {
    for (int i = 0; i < device_count && input_count < 4; i++) {
        struct input *in = &inputs[input_count];
        if (devices[i].virtio != 18 || !virtio_start(devices[i].base) || !virtio_queue_open(&in->q, devices[i].base, 0)) continue;
        in->events = pages_alloc(1);
        if (!in->events || in->q.size < EVENTS) continue;
        virtio_ready(devices[i].base);
        for (int e = 0; e < EVENTS; e++) listen(in, e);
        input_count++;
    }
    if (input_count) task_spawn_protected("input", input_task, 0);
}
