/* A web browser, as if it were a computer. The kernel, the desktop and the
 * apps are the same code as everywhere else, built as WebAssembly. This file
 * is the hardware: page.html hands us keys, the mouse, a clock and a disk, and
 * shows the pixels.
 *
 * TASKS: a browser cannot interrupt a program, so tasks take turns by hand.
 * When one waits, "asyncify" (added by wasm-opt) packs its calls away in a
 * buffer and returns to the page, which picks the next and unpacks that one. */
#include "../../kernel/gfx.h"
#include "../../drivers/drivers.h"

#define PAGE_CALLS(name) __attribute__((export_name(name)))
#define FROM_PAGE(name) __attribute__((import_module("env"), import_name(name)))
FROM_PAGE("switch_task") void host_switch(void);
FROM_PAGE("wait") void host_wait(void);             /* nothing to do until the next tick */
FROM_PAGE("micros") double host_micros(void);
FROM_PAGE("clock") int host_clock(int part);
FROM_PAGE("random") u32 host_random(void);
FROM_PAGE("log") void host_log(int c);
FROM_PAGE("disk") int host_disk(u32 sector, void *buf, int write);
FROM_PAGE("halt") __attribute__((noreturn)) void host_halt(int why);     /* 0 crashed, 1 off, 2 restart */
FROM_PAGE("net_send") void host_send(const void *frame, int n);
FROM_PAGE("net_receive") int host_receive(void *frame);

/* --- Tasks ------------------------------------------------------------------- */
#define SAVED 24576
struct frame { u64 sp; u32 started, pad; void (*entry)(void); void *stack; u32 saved[2]; u8 calls[SAVED]; };
static struct frame frames[MAX_TASKS] __attribute__((aligned(16)));
u8 boot_stack[65536] __attribute__((aligned(16)));
static u8 event_stack[32768] __attribute__((aligned(16)));

struct frame *frame_create(void *top, void (*entry)(void)) {
    struct frame *f = NULL;
    for (int i = 1; i < MAX_TASKS && !f; i++) if (frames[i].stack == top) f = &frames[i];
    for (int i = 1; i < MAX_TASKS && !f; i++) {     /* one that no living task uses */
        bool taken = false;
        for (int k = 0; k < MAX_TASKS; k++) taken |= tasks[k].state != T_FREE && tasks[k].frame == &frames[i];
        if (!taken) f = &frames[i];
    }
    if (!f) panic("Too many tasks");
    f->sp = (u64)top - 16; f->started = 0; f->entry = entry; f->stack = top;
    return f;
}
PAGE_CALLS("frame") struct frame *web_frame(void) { struct frame *f = task_current()->frame; return f ? f : &frames[0]; }
PAGE_CALLS("idle") int web_idle(void) { return task_current() == &tasks[1]; }
PAGE_CALLS("run") void web_run(struct frame *f) { f->entry(); }
PAGE_CALLS("pick") void web_pick(int tick) { if (tasks[0].stack) schedule(web_frame(), tick); }
PAGE_CALLS("events") u64 web_events(void) { return (u64)event_stack + sizeof event_stack - 16; }

void cpu_init(void) {}
void cpu_yield(void) { host_switch(); }
void cpu_idle(void) { host_wait(); host_switch(); }
void cpu_illegal(void) { __builtin_trap(); }
u64  cpu_cycles(void) { return (u64)host_micros(); }
void cpu_name(char *buf, size_t size) { strlcpy(buf, "a web browser", size); }
void cpu_halt(void) { host_halt(0); }
void cpu_poweroff(void) { host_halt(1); }
void cpu_reboot(void) { host_halt(2); }
bool cpu_random(u64 *out) { *out = (u64)host_random() << 32 | host_random(); return true; }
void cpu_sync_code(void *start, size_t n) { (void)start; (void)n; }

void arch_memory(void (*add)(u64 base, u64 length, bool usable)) { add(0, __builtin_wasm_memory_size(0) * 65536, true); }

/* --- Screen ------------------------------------------------------------------- */
#define MAX_W 2560
#define MAX_H 1600
static u32 pixels[MAX_W * MAX_H], shown[MAX_W * MAX_H];
static int width, height;
static bool text_changed;
extern u32 screen_changes;
bool arch_framebuffer(struct screen_info *out) { *out = (struct screen_info){ pixels, width, height, width, false }; return true; }
void display_init(void) {}
void display_start(void) {}
void display_flush(void) {}
void display_cell(int r, int c, u8 ch, u8 attr) { (void)ch; (void)attr; gfx_cell_changed(r, c); text_changed = true; }
void display_cursor(int r, int c, bool visible) { gfx_cursor(r, c, visible); text_changed = true; }
/* The page wants red and blue the other way round, and "not see-through". 0: nothing new. */
PAGE_CALLS("picture") u64 web_picture(int force) {
    static u32 seen;
    if (!force && !text_changed && seen == screen_changes) return 0;
    seen = screen_changes; text_changed = false;
    for (int i = 0; i < width * height; i++) { u32 v = pixels[i]; shown[i] = 0xFF000000u | (v & 0xFF00) | (v >> 16 & 0xFF) | (v & 0xFF) << 16; }
    return (u64)shown;
}

/* --- Everything else ------------------------------------------------------------ */
void debug_putc(char c) { host_log(c); }
static bool disk(u32 sector, u8 *buf, u32 n, int write) { for (; n; n--, sector++, buf += 512) if (!host_disk(sector, buf, write)) return false; return true; }
bool disk_read(u32 sector, void *buf, u32 count) { return disk(sector, buf, count, 0); }
bool disk_write(u32 sector, const void *buf, u32 count) { return disk(sector, (u8 *)buf, count, 1); }
struct datetime clock_read(void) { return (struct datetime){ host_clock(0), host_clock(1), host_clock(2), host_clock(3), host_clock(4), host_clock(5) }; }
void arch_devices(void (*found)(const struct device *d)) { (void)found; }
void drivers_init(void) {}
void input_start(void) {}

u8 net_mac[6] = { 0x52, 0x54, 0, 0, 0, 0 };
bool net_open(void) { u32 r = host_random(); memcpy(net_mac + 2, &r, 4); return true; }
void net_send(const void *frame, size_t n) { if (n && n <= MAX_FRAME) host_send(frame, (int)n); }
size_t net_receive(void *frame) { return host_receive(frame); }

PAGE_CALLS("key") void web_key(int key, int down) { key_event(key, down); }
PAGE_CALLS("mouse") void web_mouse(int x, int y, int buttons) { pointer_at((x * 32768 + 16384) / width, (y * 32768 + 16384) / height, buttons); }
PAGE_CALLS("mouse_by") void web_mouse_by(int dx, int dy, int buttons) { pointer_moved(dx, dy, buttons); }     /* while it is captured */
PAGE_CALLS("wheel") void web_wheel(int notches) { pointer_wheel(notches); }
PAGE_CALLS("letter") void web_letter(int c) { key_push(c); }     /* what the person's own keyboard made of it */
PAGE_CALLS("char") void web_char(int c) { key_deliver(c); }      /* straight to the terminal */

/* On other computers the linker collects the commands and puts them in order. */
struct command commands_start[80];
int commands_n;
void __wasm_call_ctors(void);
static void sort_commands(void) {
    struct command *a = commands_start;
    int n = commands_n;
    for (int i = 1; i < n; i++) for (int k = i; k > 0 && strcmp(a[k].name, a[k - 1].name) < 0; k--) { struct command t = a[k]; a[k] = a[k - 1]; a[k - 1] = t; }
}
void kmain(void);
static void begin(void) { __wasm_call_ctors(); sort_commands(); kmain(); }
PAGE_CALLS("start") void web_start(int w, int h) {
    width = w > MAX_W ? MAX_W : w; height = h > MAX_H ? MAX_H : h;
    for (int i = 0; i < MAX_TASKS; i++) { frames[i].saved[0] = (u32)(u64)frames[i].calls; frames[i].saved[1] = (u32)(u64)(frames[i].calls + SAVED); }
    frames[0].sp = (u64)boot_stack + sizeof boot_stack - 16;
    frames[0].entry = begin; frames[0].stack = boot_stack;
    tasks[0].frame = &frames[0];
}
