/* Widgets: a clock, a to-do list, a system meter and a calendar, on the
 * wallpaper, under the windows. None is there until you add it (right-click
 * the desktop). They sit on a grid, and slide to it when you let go. */
#include "ui.h"

#define CELL S(96)                                  /* the grid: 88 and a gap of 8 */
#define TODO "todo.txt"
#define TODO_MAX 8
static const u8 cells[WIDGETS][2][2] = {            /* across and down, small and large */
    [G_CLOCK] = { { 2, 1 }, { 3, 2 } }, [G_TODO] = { { 3, 2 }, { 3, 4 } }, [G_SYSTEM] = { { 2, 1 }, { 2, 2 } }, [G_CALENDAR] = { { 1, 1 }, { 3, 3 } } };
static struct widget { bool on, large, dirty; int cx, cy; struct spring x, y, w, h, fade, lift; struct rect shown; } list[WIDGETS];
static int W, H, held = -1, press_x, press_y, off_x, off_y;
static bool dragged;
static struct { char text[40]; bool done; int at; } todo[TODO_MAX];
static int todo_n;
static struct { char now[8], was[8]; struct spring roll[8]; } digits;
static int cpu, mem;

static struct rect home(const struct widget *g) {
    const u8 *c = cells[g - list][g->large];
    return (struct rect){ W - S(16) - (g->cx + c[0]) * CELL + S(8), S(16) + g->cy * CELL, c[0] * CELL - S(8), c[1] * CELL - S(8) };
}
struct rect widget_rect(int i) {
    struct widget *g = &list[i];
    int up = P(g->lift);
    if (P(g->fade) <= 0) return (struct rect){0};
    return (struct rect){ P(g->x) - up, P(g->y) - up, P(g->w) + 2 * up, P(g->h) + 2 * up };
}
bool widget_large(int i) { return list[i].large; }
static void save(void) {
    for (int i = 0; i < WIDGETS; i++) settings.ui_widget[i] = list[i].on ? 128 | list[i].large << 6 | list[i].cx % 16 << 2 | (list[i].cy & 3) : 0;
    settings_save();
}
static bool free_at(int i, int cx, int cy) {
    const u8 *a = cells[i][list[i].large];
    if (cx < 0 || cy < 0 || S(16) + (cy + a[1]) * CELL > H || (cx + a[0]) * CELL + S(120) > W) return false;
    for (int k = 0; k < WIDGETS; k++) {
        const u8 *b = cells[k][list[k].large];
        if (k != i && list[k].on && cx < list[k].cx + b[0] && list[k].cx < cx + a[0] && cy < list[k].cy + b[1] && list[k].cy < cy + a[1]) return false;
    }
    return true;
}
static void settle(int i, int cx, int cy) {         /* the nearest free place on the grid */
    struct widget *g = &list[i];
    int best = 1 << 30;
    for (int y = 0; y < 4; y++) for (int x = 0; x < 16; x++) {
        int far = (x - cx) * (x - cx) + (y - cy) * (y - cy);
        if (far < best && free_at(i, x, y)) { best = far; g->cx = x; g->cy = y; }
    }
    struct rect r = home(g);
    g->x.kind = g->y.kind = SNAPPY; g->w.kind = g->h.kind = g->lift.kind = PLAYFUL; g->fade.kind = FADE;
    spring_to(&g->x, r.x); spring_to(&g->y, r.y); spring_to(&g->w, r.w); spring_to(&g->h, r.h);
}
static void appear(int i) {
    struct widget *g = &list[i];
    g->on = true;
    settle(i, g->cx, g->cy);
    struct rect r = home(g);
    if (P(g->fade) <= 0) { spring_set(&g->x, r.x + r.w / 10); spring_set(&g->y, r.y + r.h / 10); spring_set(&g->w, r.w * 8 / 10); spring_set(&g->h, r.h * 8 / 10); }
    settle(i, g->cx, g->cy);
    spring_to(&g->fade, 256);
}
void widget_add(int i) { if (!list[i].on) { list[i].large = i == G_TODO ? false : true; list[i].cx = list[i].cy = 0; appear(i); save(); } }
void widget_remove(int i) { list[i].on = false; list[i].fade.kind = QUICK; spring_to(&list[i].fade, 0); save(); }
void widget_resize(int i) { list[i].large = !list[i].large; settle(i, list[i].cx, list[i].cy); list[i].dirty = true; save(); }
void widgets_load(int w, int h) {
    W = w; H = h;
    for (int i = 0; i < WIDGETS; i++) {
        u8 v = settings.ui_widget[i];
        if (!(v & 128) || list[i].on) continue;
        list[i].large = v >> 6 & 1; list[i].cx = v >> 2 & 15; list[i].cy = v & 3;
        appear(i);
    }
}

/* --- To-do: a text file with "- " or "x " in front of each line ------------------ */
static bool todo_read(void) {
    static u32 sum;
    u32 now = 5381;
    int n = 0;
    fs_lock();
    struct file *f = fs_find(TODO);
    if (f && f->size <= MAX_FILE_SIZE) {
        const char *t = (const char *)fs_data(f);
        for (u32 i = 0; i < f->size; i++) now = now * 33 + t[i];
        if (now != sum) for (u32 i = 0; i < f->size && n < TODO_MAX; ) {
            u32 end = i;
            while (end < f->size && t[end] != '\n') end++;
            bool done = end - i > 1 && t[i] == 'x' && t[i + 1] == ' ', mark = done || (end - i > 1 && t[i] == '-' && t[i + 1] == ' ');
            u32 from = i + (mark ? 2 : 0), len = end - from;
            if (end > from) {
                if (len > sizeof todo[0].text - 1) len = sizeof todo[0].text - 1;
                memcpy(todo[n].text, t + from, len); todo[n].text[len] = 0;
                todo[n].done = done; todo[n++].at = i;
            }
            i = end + 1;
        }
    }
    fs_unlock();
    if (now == sum) return false;
    sum = now; todo_n = n;
    return true;
}
static void todo_check(int i) {
    static char b[2048];
    fs_lock();
    struct file *f = fs_find(TODO);
    u32 n = f ? f->size : 0;
    if (n && n < sizeof b - 2) memcpy(b, fs_data(f), n);
    fs_unlock();
    if (!n || n >= sizeof b - 2 || (u32)todo[i].at >= n) return;
    char *l = b + todo[i].at;
    if ((l[0] == 'x' || l[0] == '-') && l[1] == ' ') l[0] = l[0] == 'x' ? '-' : 'x';
    else { memmove(l + 2, l, n - todo[i].at); l[0] = 'x'; l[1] = ' '; n += 2; }
    const char *e = fs_write(TODO, b, n);
    if (e) shell_card(I_NOTES, "Could not check that off", e);
}

/* --- Drawing ---------------------------------------------------------------------- */
void d_month(struct rect r, int year, int month, int today, int a) {
    static const char *const days[7] = { "Su", "Mo", "Tu", "We", "Th", "Fr", "Sa" };
    static const u8 length[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    static const u8 shift[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    int y = month < 3 ? year - 1 : year, first = (y + y / 4 - y / 100 + y / 400 + shift[month - 1] + 1) % 7;
    int n = length[month - 1] + (month == 2 && year % 4 == 0 && (year % 100 || year % 400 == 0)), w = r.w / 7, h = r.h / 7;
    char s[4];
    for (int i = 0; i < 7; i++) d_text_mid(SMALL, (struct rect){ r.x + i * w, r.y, w, h }, days[i], T.dim, a);
    for (int d = 1; d <= n; d++) {
        int at = first + d - 1;
        struct rect c = { r.x + at % 7 * w, r.y + (at / 7 + 1) * h, w, h };
        int k = least(least(w, h), S(28));
        if (d == today) d_round((struct rect){ c.x + (w - k) / 2, c.y + (h - k) / 2, k, k }, k / 2, accent, a);
        ksnprintf(s, sizeof s, "%d", d);
        d_text_mid(d == today ? BOLD : SMALL, c, s, d == today ? 0xFFFFFF : T.text, a);
    }
}
static void meter(struct rect r, const char *name, int value, u32 color, int a) {
    char s[8];
    ksnprintf(s, sizeof s, "%d%%", value);
    d_text(SMALL, r.x, r.y, name, T.dim, a);
    d_text(SMALL, r.x + r.w - text_width(SMALL, s, -1), r.y, s, T.text, a);
    struct rect b = { r.x, r.y + S(20), r.w, S(6) };
    d_round(b, S(3), T.text, a * 30 >> 8);
    b.w = most(b.w * value / 100, S(6));
    d_round(b, S(3), color, a);
}
static void rolling(int x, int y, int a) {          /* only the digits that changed roll */
    int h = text_height(HUGE);
    struct rect old = { on->left, on->top, on->right - on->left, on->bottom - on->top };
    for (int i = 0; digits.now[i]; i++) {
        char s[2] = { digits.now[i], 0 }, before[2] = { digits.was[i], 0 };
        int w = digits.now[i] == ':' ? text_width(HUGE, ":", -1) : text_width(HUGE, "0", -1), k = clamp(P(digits.roll[i]), 0, 256);
        on->top = most(old.y, y); on->bottom = most(on->top, least(old.y + old.h, y + h));
        d_text(HUGE, x + (w - text_width(HUGE, s, -1)) / 2, y + h * k / 256, s, T.text, a);
        if (k && before[0]) d_text(HUGE, x + (w - text_width(HUGE, before, -1)) / 2, y + h * k / 256 - h, before, T.text, a);
        x += w;
    }
    on->top = old.y; on->bottom = old.y + old.h;
}
static const char *const months[12] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
static const char *const weekdays[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
static int weekday(const struct datetime *t) { static const u8 shift[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 }; int y = t->month < 3 ? t->year - 1 : t->year; return (y + y / 4 - y / 100 + y / 400 + shift[clamp(t->month, 1, 12) - 1] + t->day) % 7; }
void widgets_draw(void) {
    char s[48];
    struct datetime t = clock_read();
    int month = clamp(t.month, 1, 12);
    for (int i = 0; i < WIDGETS; i++) {
        struct widget *g = &list[i];
        struct rect r = widget_rect(i);
        int a = clamp(P(g->fade), 0, 256), m = S(12);
        if (!r.w || r.x >= on->right || r.y >= on->bottom || r.x + r.w + S(16) <= on->left || r.y + r.h + S(16) <= on->top) continue;
        d_shadow((struct rect){ r.x, r.y + S(3), r.w, r.h }, S(12), S(12) + P(g->lift) * 2, a * 80 >> 8);
        d_round(r, S(12), T.window, a);
        d_edge(r, S(12), T.text, a * 26 >> 8);
        struct rect old = { on->left, on->top, on->right - on->left, on->bottom - on->top };
        on->left = most(on->left, r.x); on->right = most(on->left, least(on->right, r.x + r.w)); on->top = most(on->top, r.y); on->bottom = most(on->top, least(on->bottom, r.y + r.h));
        if (i == G_CLOCK) {
            int w = 0;
            for (int k = 0; digits.now[k]; k++) w += text_width(HUGE, digits.now[k] == ':' ? ":" : "0", -1);
            ksnprintf(s, sizeof s, "%s, %s %d", weekdays[weekday(&t)], months[month - 1], t.day);
            if (g->large) { rolling(r.x + (r.w - w) / 2, r.y + r.h / 2 - text_height(HUGE) + S(4), a); d_text_mid(BODY, (struct rect){ r.x, r.y + r.h / 2 + S(16), r.w, S(20) }, s, T.dim, a); }
            else rolling(r.x + (r.w - w) / 2, r.y + (r.h - text_height(HUGE)) / 2, a);
        } else if (i == G_SYSTEM) {
            meter((struct rect){ r.x + m, r.y + S(14), r.w - 2 * m, 0 }, "Processor", cpu, accent, a);
            meter((struct rect){ r.x + m, r.y + S(50), r.w - 2 * m, 0 }, "Memory", mem, GREEN, a);
            if (g->large) {
                struct mem_stats k = memory_stats();
                ksnprintf(s, sizeof s, "%lu MB used", (k.used >> 20) + 1); d_text(SMALL, r.x + m, r.y + S(96), s, T.dim, a);
                ksnprintf(s, sizeof s, "%d files", files_count(1)); d_text(SMALL, r.x + m, r.y + S(118), s, T.dim, a);
                ksnprintf(s, sizeof s, "On for %lu h %lu min", ticks / HZ / 3600, ticks / HZ / 60 % 60); d_text(SMALL, r.x + m, r.y + S(140), s, T.dim, a);
            }
        } else if (i == G_CALENDAR) {
            if (g->large) {
                ksnprintf(s, sizeof s, "%s %d", months[month - 1], t.year);
                d_text(BOLD, r.x + S(16), r.y + S(14), s, T.text, a);
                d_month((struct rect){ r.x + S(12), r.y + S(40), r.w - S(24), r.h - S(48) }, t.year, month, t.day, a);
            } else {
                memcpy(s, months[month - 1], 3); s[3] = 0;
                d_text_mid(BOLD, (struct rect){ r.x, r.y + S(10), r.w, S(18) }, s, RED, a);
                ksnprintf(s, sizeof s, "%d", t.day);
                d_text_mid(HUGE, (struct rect){ r.x, r.y + S(28), r.w, S(48) }, s, T.text, a);
            }
        } else {
            d_text(BOLD, r.x + S(16), r.y + S(14), "To do", T.text, a);
            if (!todo_n) { d_text(SMALL, r.x + S(16), r.y + S(44), "Nothing yet.", T.dim, a); d_text(SMALL, r.x + S(16), r.y + S(64), "Click to write your list.", T.dim, a); }
            for (int k = 0; k < todo_n; k++) {
                int y = r.y + S(42) + k * S(30);
                struct rect c = { r.x + S(16), y, S(18), S(18) };
                if (todo[k].done) { d_round(c, S(5), GREEN, a); d_line(c.x + S(5), c.y + S(9), c.x + S(8), c.y + S(12), S(2), 0xFFFFFF, a); d_line(c.x + S(8), c.y + S(12), c.x + S(13), c.y + S(6), S(2), 0xFFFFFF, a); }
                else d_edge(c, S(5), T.dim, a);
                d_text_fit(BODY, r.x + S(44), y, r.w - S(56), todo[k].text, todo[k].done ? T.dim : T.text, a);
            }
        }
        on->left = old.x; on->top = old.y; on->right = old.x + old.w; on->bottom = old.y + old.h;
    }
}

/* --- Every frame, and the mouse ----------------------------------------------------- */
bool widgets_step(void (*changed)(struct rect r)) {
    static u64 last;
    bool busy = false;
    if (ticks - last >= HZ) {                       /* look once a second, draw only what is different */
        last = ticks;
        int c, m;
        monitor_now(&c, &m);
        if (c != cpu || m != mem) { cpu = c; mem = m; list[G_SYSTEM].dirty = true; }
        if (list[G_TODO].on && todo_read()) list[G_TODO].dirty = true;
        struct datetime t = clock_read();
        char s[8];
        ksnprintf(s, sizeof s, "%d:%02d", (t.hour + 11) % 12 + 1, t.minute);
        if (strcmp(s, digits.now)) {
            bool same = strlen(s) == strlen(digits.now);
            strlcpy(digits.was, digits.now, sizeof s); strlcpy(digits.now, s, sizeof s);
            for (int i = 0; same && s[i]; i++) if (s[i] != digits.was[i]) { spring_set(&digits.roll[i], 256); spring_to(&digits.roll[i], 0); }
            list[G_CLOCK].dirty = list[G_CALENDAR].dirty = true;
        }
    }
    for (int i = 0; i < 8; i++) if (spring_step(&digits.roll[i])) list[G_CLOCK].dirty = true;
    for (int i = 0; i < WIDGETS; i++) {
        struct widget *g = &list[i];
        bool m = spring_step(&g->x) | spring_step(&g->y) | spring_step(&g->w) | spring_step(&g->h) | spring_step(&g->fade) | spring_step(&g->lift);
        if (!m && !g->dirty) continue;
        g->dirty = false;
        struct rect r = widget_rect(i);
        if (r.w) { r.x -= S(28); r.y -= S(28); r.w += S(56); r.h += S(56); }
        if (g->shown.w) changed(g->shown);
        if (r.w) changed(r);
        g->shown = r;
        busy |= m;
    }
    return busy;
}
int widget_at(int x, int y) { for (int i = 0; i < WIDGETS; i++) if (list[i].on && inside(widget_rect(i), x, y)) return i; return -1; }
void widget_press(int i, int x, int y) { held = i; dragged = false; press_x = x; press_y = y; off_x = x - P(list[i].x); off_y = y - P(list[i].y); }
void widget_drag(int x, int y) {
    if (held < 0) return;
    if (!dragged && x - press_x < S(5) && press_x - x < S(5) && y - press_y < S(5) && press_y - y < S(5)) return;
    struct widget *g = &list[held];
    if (!dragged) spring_to(&g->lift, S(4));
    dragged = true;
    spring_set(&g->x, x - off_x); spring_set(&g->y, y - off_y);
    g->dirty = true;
}
void widget_drop(void) {
    if (held < 0) return;
    int i = held;
    struct widget *g = &list[i];
    struct rect r = widget_rect(i);
    held = -1;
    if (dragged) {
        spring_to(&g->lift, 0);
        settle(i, (W - S(16) - P(g->x) - P(g->w) + CELL / 2) / CELL, (P(g->y) - S(16) + CELL / 2) / CELL);
        save();
    } else if (i == G_TODO) {
        int k = (press_y - r.y - S(38)) / S(30);
        if (press_y >= r.y + S(38) && k < todo_n) { todo_check(k); return; }
        fs_lock(); bool there = fs_find(TODO); fs_unlock();
        if (!there) fs_write(TODO, "- my first thing to do\n", 23);
        notes_open(TODO);
    } else if (i == G_SYSTEM) window_open(A_MONITOR);
}
