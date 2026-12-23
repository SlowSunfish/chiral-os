/* Keys wait here between the keyboard driver and whoever reads them. */
#include "kernel.h"

static volatile int queue[128];
static volatile u32 head, tail;

void key_push(int k) {
    u64 f = lock();
    if (head - tail < 128) { queue[head % 128] = k; head++; }
    unlock(f);
}
int key_poll(void) {
    u64 f = lock();
    int k = head == tail ? -1 : queue[tail++ % 128];
    unlock(f);
    return k;
}
int key_wait(void) {
    int k;
    while ((k = key_poll()) < 0) task_sleep(1);
    return k;
}
