/* Keys wait here between the keyboard driver and whoever reads them. */
#include "kernel.h"

static volatile int queue[128];
static volatile u32 head, tail;

void key_push(int k) {
    random_key_pressed();
    if (!desktop_char(k)) key_deliver(k);   /* the desktop decides which window it is for */
}
void key_deliver(int k) {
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
bool key_cancel(void) {
    if (task_current()->id != 0) return false;
    u64 f = lock();
    bool yes = head != tail && queue[tail % 128] == CTRL('c');
    if (yes) tail++;
    unlock(f);
    return yes;
}

/* --- From key numbers to characters ---------------------------------------- */
static const char plain[84] =
    "\0\033" "1234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
static const char shifted[84] =
    "\0\033!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";

void key_event(int key, bool down) {
    static bool shift, ctrl, caps;
    if (desktop_key(key, down)) return;
    if (key == K_CTRL) { ctrl = down; return; }
    if (key == K_SHIFT_LEFT || key == K_SHIFT_RIGHT) { shift = down; return; }
    if (!down) return;
    if (key == K_CAPS) { caps = !caps; return; }
    switch (key) {
        case K_UP: key_push(KEY_UP); return;
        case K_DOWN: key_push(KEY_DOWN); return;
        case K_LEFT: key_push(KEY_LEFT); return;
        case K_RIGHT: key_push(KEY_RIGHT); return;
        case K_HOME: key_push(KEY_HOME); return;
        case K_END: key_push(KEY_END); return;
        case K_DELETE: key_push(KEY_DELETE); return;
    }
    if (key < 0 || key >= 84) return;
    char c = shift ? shifted[key] : plain[key];
    if (caps && c >= 'a' && c <= 'z') c -= 32;
    else if (caps && c >= 'A' && c <= 'Z') c += 32;
    if (ctrl) c = CTRL(c);
    if (c) key_push(c);
}
