#include "ui.h"

u32 frame_us;
static u32 step_us;

u64 now_us(void) {
#ifdef __wasm__
    return cpu_cycles();                            /* the browser's counter is in microseconds already */
#endif
    static u64 per_second;
    if (!per_second) {                              /* time the CPU's counter against the clock tick, once */
        u64 t = ticks;
        while (ticks == t) cpu_idle();
        u64 start = cpu_cycles();
        t = ticks;
        while (ticks < t + 5) cpu_idle();
        per_second = (cpu_cycles() - start) * (HZ / 5);
        if (!per_second) per_second = 1;
    }
    u64 c = cpu_cycles();
    return c / per_second * 1000000 + c % per_second * 1000000 / per_second;
}
void motion_tick(u32 us) {
    static const u8 speeds[3] = { 100, 50, 150 };
    frame_us = us;
    if (us > 50000) us = 50000;                     /* after a pause, carry on instead of jumping */
    step_us = us * speeds[settings.ui_speed % 3] / 100;
}

static const struct { u16 pull, drag; } kinds[] = { { 400, 40 }, { 400, 26 }, { 900, 60 }, { 500, 45 } };

void spring_set(struct spring *s, int value) { s->at = s->to = value * 65536; s->v = 0; }
void spring_to(struct spring *s, int value) { s->to = value * 65536; }
bool spring_step(struct spring *s) {
    if (s->at == s->to && !s->v) return false;
    if (settings.ui_motion == 2 || (settings.ui_motion == 1 && s->kind != FADE)) { s->at = s->to; s->v = 0; return true; }
    long pull = kinds[s->kind].pull, drag = kinds[s->kind].drag;
    for (u32 left = step_us; left; ) {              /* small steps keep it stable at any frame rate */
        u32 dt = left < 2000 ? left : 2000;
        left -= dt;
        long force = pull * (s->to - s->at) - drag * s->v;
        long v = s->v + force * (long)dt / 1000000;
        s->v = v > 0x7F000000 ? 0x7F000000 : v < -0x7F000000 ? -0x7F000000 : v;
        s->at += (long)s->v * dt / 1000000;
    }
    long away = s->to - (long)s->at;
    if (away < 0x6000 && away > -0x6000 && s->v < 0x80000 && s->v > -0x80000) { s->at = s->to; s->v = 0; }
    return true;
}

bool scroll_step(struct scroller *s) {
    int limit = most(s->limit, 0) * 65536;
    if (s->at >= 0 && s->at <= limit && !s->v) return false;
    if (settings.ui_motion) { s->at = clamp(s->at + s->v / 6, 0, limit); s->v = 0; return true; }
    if (s->at < 0 || s->at > limit) {               /* past the end: pulled back like rubber */
        struct spring r = { s->at, s->at < 0 ? 0 : limit, s->v, SNAPPY };
        spring_step(&r);
        s->at = r.at; s->v = r.v;
        return true;
    }
    s->at += (long)s->v * frame_us / 1000000;
    s->v -= (long)s->v * least(frame_us, 100000) * 6 / 1000000;     /* friction */
    if (s->v < 0x80000 && s->v > -0x80000) s->v = 0;
    return true;
}
void scroll_wheel(struct scroller *s, int notches) { s->v = clamp(s->v / 65536 + notches * S(360), -S(4000), S(4000)) * 65536; }
void scroll_show(struct scroller *s, int top, int bottom, int view) {
    int at = s->at >> 16;
    if (top < at) at = top; else if (bottom > at + view) at = bottom - view; else return;
    s->at = most(at, 0) * 65536;
    s->v = 0;
}
