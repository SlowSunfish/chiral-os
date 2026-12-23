/* The shell of the desktop: windows, taskbar, start menu, messages.
 *
 * ONE FRAME: take in what the mouse and keyboard did, move every spring, note
 * which rectangles changed, and redraw only those: wallpaper, windows, bars,
 * panels, pointer. It is all put together in memory first, so nothing flickers.
 * When nothing moves and nothing changed, nothing is drawn. */
#include "ui.h"

struct window windows[APPS];
const struct app *const app_list[APPS] = { &app_welcome, &app_files, &app_notes, &app_terminal, &app_monitor, &app_settings, &app_trash, &app_browser };
static int order[APPS];                             /* back to front */
static struct canvas back, wall;
static size_t back_pages, wall_pages;
static volatile bool desktop_on, running;
static bool blur_on = true;
static int W, H;
#define BAR_H S(44)
#define WORK_H (H - BAR_H)                         /* what is left for windows, above the taskbar */
#define SHADOW S(36)

/* --- What must be redrawn ---------------------------------------------------- */
#define MAX_DAMAGE 48
static struct { struct rect r; bool under; struct glass *g; } damage[MAX_DAMAGE];
static int damaged;
static struct rect cut(struct rect r) {
    int x = most(r.x, 0), y = most(r.y, 0);
    return (struct rect){ x, y, least(r.x + r.w, W) - x, least(r.y + r.h, H) - y };
}
static bool touch(struct rect a, struct rect b) { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }
static bool holds(struct rect a, struct rect b) { return b.x >= a.x && b.y >= a.y && b.x + b.w <= a.x + a.w && b.y + b.h <= a.y + a.h; }
static struct rect grow(struct rect r, int n) { return (struct rect){ r.x - n, r.y - n, r.w + 2 * n, r.h + 2 * n }; }
static struct rect both(struct rect a, struct rect b) {
    int x = least(a.x, b.x), y = least(a.y, b.y);
    return (struct rect){ x, y, most(a.x + a.w, b.x + b.w) - x, most(a.y + a.h, b.y + b.h) - y };
}
/* under: something below the glass panels changed, so they must look again */
static void repair(struct rect r, bool under) {
    r = cut(r);
    if (r.w <= 0 || r.h <= 0) return;
    for (int i = 0; i < damaged; i++) if (!damage[i].g && holds(damage[i].r, r) && damage[i].under >= under) return;
    for (int i = 0; i < damaged; i++) if (!damage[i].g) {       /* mostly the same place: once, not twice */
        struct rect b = both(damage[i].r, r);
        if ((long)b.w * b.h <= ((long)damage[i].r.w * damage[i].r.h + (long)r.w * r.h) * 9 / 10) {
            under |= damage[i].under;
            damage[i] = damage[--damaged];
            repair(b, under);
            return;
        }
    }
    if (damaged == MAX_DAMAGE - 8) { damage[damaged - 1].r = both(damage[damaged - 1].r, r); damage[damaged - 1].under |= under; return; }
    damage[damaged].r = r; damage[damaged].under = under; damage[damaged++].g = NULL;
}
static void repair_all(void) { damaged = 0; repair((struct rect){ 0, 0, W, H }, true); }
static struct rect clip_to(struct rect r) {         /* returns the old clip, for unclip */
    struct rect old = { on->left, on->top, on->right - on->left, on->bottom - on->top };
    on->left = most(on->left, r.x); on->top = most(on->top, r.y);
    on->right = most(on->left, least(on->right, r.x + r.w)); on->bottom = most(on->top, least(on->bottom, r.y + r.h));
    return old;
}
static void unclip(struct rect r) { on->left = r.x; on->top = r.y; on->right = r.x + r.w; on->bottom = r.y + r.h; }
static bool visible(struct rect r) { return r.x < on->right && r.y < on->bottom && r.x + r.w > on->left && r.y + r.h > on->top; }
static int part(int a, int b, int t) { return a + (b - a) * t / 256; }

/* --- Input: noted by the drivers, handled at the next frame ------------------ */
int mouse_x, mouse_y;
bool ctrl_down;
static bool alt_down, super_down, super_used, mouse_seen;
static u64 super_since;
static int buttons, wheel;
enum { E_BUTTON, E_CHAR, E_LAUNCH, E_OVERVIEW, E_SWITCH, E_SWITCH_END, E_SNAP, E_HINTS_END, E_SPACE, E_CLIPS };
static struct { u8 type; int a, b, c; } events[64];
static volatile u32 events_in, events_out;
static void event(int type, int a, int b, int c) {
    if (events_in - events_out == 64) return;
    events[events_in % 64].type = type; events[events_in % 64].a = a; events[events_in % 64].b = b; events[events_in % 64].c = c;
    events_in++;
}
static void mouse_event(int x, int y, int now) {    /* [interrupts off] */
    mouse_seen = true;
    mouse_x = clamp(x, 0, W - 1); mouse_y = clamp(y, 0, H - 1);
    for (int b = 1; b <= 2; b <<= 1) if ((now ^ buttons) & b) {
        if (now & b && super_down) super_used = true;
        event(E_BUTTON, mouse_x, mouse_y, b | (now & b ? 4 : 0) | (super_down || alt_down ? 8 : 0));
    }
    buttons = now;
}
void pointer_moved(int dx, int dy, int now) { u64 f = lock(); if (desktop_on) mouse_event(mouse_x + dx, mouse_y + dy, now); unlock(f); }
void pointer_at(int x, int y, int now) { u64 f = lock(); if (desktop_on) mouse_event(x * W / 32768, y * H / 32768, now); unlock(f); }
void pointer_wheel(int notches) { u64 f = lock(); wheel += notches; unlock(f); }
bool desktop_char(int key) {
    extern volatile u8 test_keys_to_shell;
    if (!desktop_on || test_keys_to_shell) return false;
    u64 f = lock(); event(E_CHAR, key, 0, 0); unlock(f);
    return true;
}
bool desktop_key(int key, bool down) {              /* true: taken, not for the apps */
    if (!desktop_on) return false;
    if (key == K_CTRL) { ctrl_down = down; return false; }
    if (key == K_ALT) { if (alt_down && !down) event(E_SWITCH_END, 0, 0, 0); alt_down = down; return true; }
    if (key == K_SUPER) {
        if (down && !super_down) { super_since = ticks; super_used = false; }
        if (!down && super_down) { event(E_HINTS_END, 0, 0, 0); if (!super_used) event(E_LAUNCH, 0, 0, 0); }
        super_down = down;
        return true;
    }
    if (!down) return super_down || alt_down;
    if (ctrl_down && (alt_down || super_down) && (key == K_LEFT || key == K_RIGHT)) { super_used = true; event(E_SPACE, key == K_LEFT ? -1 : 1, 0, 0); return true; }
    if (super_down) {
        super_used = true;
        if (key == K_LEFT || key == K_RIGHT || key == K_UP || key == K_DOWN) event(E_SNAP, key, 0, 0);
        else if (key == K_TAB) event(E_OVERVIEW, 0, 0, 0);
        else if (key == K_V) event(E_CLIPS, 0, 0, 0);
        return true;
    }
    if (alt_down && key == K_TAB) { event(E_SWITCH, 0, 0, 0); return true; }
    if (alt_down && (key == K_LEFT || key == K_RIGHT)) { event(E_CHAR, key == K_LEFT ? KEY_BACK : KEY_FORWARD, 0, 0); return true; }
    if (ctrl_down && key == K_SPACE) { event(E_LAUNCH, 0, 0, 0); return true; }
    if (key == K_F3) { event(E_OVERVIEW, 0, 0, 0); return true; }
    return false;
}

/* --- Panels: search, menus and so on. They grow from what opened them -------- */
struct panel {
    bool open;
    struct rect r, from;                            /* where it belongs, and where it grows from */
    struct spring grown, fade, h;                   /* 0-256, 0-256, height */
    struct glass g;
    struct rect shown;
    bool dirty;
    int radius;
};
static struct panel launcher, menu, quick, hints, switcher, toast, look, peek, clips, calendar, layouts;
static struct panel *const panels[] = { &toast, &look, &layouts, &peek, &clips, &calendar, &quick, &launcher, &menu, &switcher, &hints };    /* back to front */
#define PANELS (int)(sizeof panels / sizeof *panels)
static void draw_panel(struct panel *p, struct rect r, int alpha);      /* the inside */

static void panel_open(struct panel *p, struct rect r, struct rect from, int radius) {
    p->r = r; p->from = from; p->radius = radius;
    p->grown.kind = PLAYFUL; p->fade.kind = FADE; p->h.kind = SNAPPY;
    if (!p->open && P(p->fade) == 0) { spring_set(&p->grown, 0); spring_set(&p->h, r.h); }
    p->open = p->dirty = true;
    p->g.valid = false;
    spring_to(&p->grown, 256); spring_to(&p->fade, 256); spring_to(&p->h, r.h);
}
static void panel_close(struct panel *p) {
    if (!p->open) return;
    p->open = false;
    p->grown.kind = QUICK;
    spring_to(&p->grown, 200); spring_to(&p->fade, 0);
}
static struct rect panel_rect(const struct panel *p) {
    int t = P(p->grown), h = P(p->h);
    struct rect a = p->from, b = p->r;
    if (settings.ui_motion) t = 256;
    return (struct rect){ part(a.x, b.x, t), part(a.y, b.y, t), most(part(a.w, b.w, t), 2), most(part(a.h, h, t), 2) };
}

/* --- Windows ------------------------------------------------------------------ */
static bool overview;
static int press_window = -1, move_window = -1, size_window = -1, size_edges, grab_x, grab_y;
static struct rect size_from;
static int speed_x, speed_y;                        /* of the hand, in pixels a second */
static int last_zone;
static struct { struct spring x, y, w, h, fade; struct rect shown; } zone;

/* Three desktops side by side, and a camera that slides between them. */
#define SPACES 3
static int space;
static struct spring camera = { .kind = SNAPPY };
static bool here(int i) { return windows[i].open && !windows[i].minimized && !windows[i].tile && windows[i].space == space; }
int front_window(void) { for (int i = APPS - 1; i >= 0; i--) if (here(order[i])) return order[i]; return -1; }
static struct rect now_at(const struct window *w) { return (struct rect){ P(w->sx) + (w->tile ? 0 : w->space * (W + S(48)) - P(camera)), P(w->sy), most(P(w->sw), 1), most(P(w->sh), 1) }; }
static bool window_seen(const struct window *w) { return P(w->fade) > 0 || w->fade.to > 0; }
struct rect window_inside(const struct window *w) { return (struct rect){ 0, TITLE_H, w->w, w->h - TITLE_H }; }
void window_changed(int app) { windows[app].dirty = true; }
static int min_w(const struct window *w) { return w->app->fixed ? S(w->app->w) : S(320); }
static int min_h(const struct window *w) { return w->app->fixed ? S(w->app->h) + TITLE_H : S(220); }
static void go(struct window *w, struct rect r, int kind) {
    w->sx.kind = w->sy.kind = w->sw.kind = w->sh.kind = kind;
    spring_to(&w->sx, r.x); spring_to(&w->sy, r.y); spring_to(&w->sw, r.w); spring_to(&w->sh, r.h);
}
static struct rect home(const struct window *w) { return (struct rect){ w->x, w->y, w->w, w->h }; }
static struct rect dock_place(int app);
static struct rect bar_rect(void);
static void draw_desk(void);

static void overview_layout(void) {
    int n = 0, i = 0;
    for (int k = 0; k < APPS; k++) n += here(k);
    if (!n) return;
    int cols = 1;
    while (cols * cols < n) cols++;
    int rows = (n + cols - 1) / cols, cw = (W - S(48)) / cols, ch = (WORK_H - S(16)) / rows;
    for (int k = 0; k < APPS; k++) {
        struct window *w = &windows[k];
        if (!here(k)) continue;
        int bw = cw - S(32), bh = ch - S(48), sw = bw, sh = w->h * bw / w->w;
        if (sh > bh) { sh = bh; sw = w->w * bh / w->h; }
        if (sw > w->w) { sw = w->w; sh = w->h; }
        go(w, (struct rect){ S(24) + i % cols * cw + (cw - sw) / 2, S(8) + i / cols * ch + (ch - sh) / 2, sw, sh }, SNAPPY);
        i++;
    }
}
static void set_overview(bool yes) {
    if (yes && front_window() < 0) return;
    overview = yes;
    if (yes) overview_layout();
    else for (int k = 0; k < APPS; k++) if (here(k)) go(&windows[k], home(&windows[k]), SNAPPY);
    repair_all();
}
static void raise(int app) {
    int i = 0, old = front_window();
    while (order[i] != app) i++;
    for (; i < APPS - 1; i++) order[i] = order[i + 1];
    order[APPS - 1] = app;
    if (old >= 0 && old != app) windows[old].dirty = true;
    windows[app].dirty = true;
    repair(bar_rect(), false);
}
static void space_go(int to) {
    if (to < 0 || to >= SPACES || to == space) { if (to != space) camera.v = (to < 0 ? -1 : 1) * S(700) * 65536; return; }   /* no more there: a nudge */
    if (overview) set_overview(false);
    for (int i = 0; i < APPS; i++) windows[i].dirty = true;
    space = to;
    spring_to(&camera, to * (W + S(48)));
    repair(bar_rect(), false);
}
/* A small floating copy that stays in the corner, on every desktop. */
static struct rect tile_place(const struct window *w, bool left, bool up) {
    int tw = S(240), th = most(w->h * tw / most(w->w, 1), S(90));
    return (struct rect){ left ? S(16) : W - tw - S(16), up ? S(16) : WORK_H - th - S(16), tw, th };
}
static void tile(int app, bool yes) {
    struct window *w = &windows[app];
    if (w->tile == yes) return;
    struct rect r = now_at(w);
    w->tile = yes;
    if (!yes) w->space = space;
    spring_set(&w->sx, r.x); spring_set(&w->sy, r.y);
    if (!yes) { spring_set(&w->sx, r.x - w->space * (W + S(48)) + P(camera)); raise(app); }
    go(w, yes ? tile_place(w, false, false) : home(w), SNAPPY);
    for (int i = 0; i < APPS; i++) windows[i].dirty = true;
    repair_all();
}
static u8 *place_of(int app) { return app < 7 ? settings.ui_place[app] : settings.ui_place2; }
void shell_save(void) {
    int mask = 0;
    for (int i = 0; i < APPS; i++) {
        mask |= windows[i].open << i;
        struct window *w = &windows[i];
        if (!w->w || w->snapped || w->x < 0 || w->y < 0) continue;
        int v[4] = { w->x, w->y, w->w, w->h };
        for (int k = 0; k < 4; k++) place_of(i)[k] = clamp((v[k] + S(4)) / S(8), 0, 255);
        *(i < 7 ? &settings.ui_where[i] : &settings.ui_where2) = w->space;
    }
    settings.ui_open = mask;
    settings.ui_used = 1;
    settings_save();
}
static struct { struct spring size, lift; } dock[APPS];
void window_open(int app) {
    struct window *w = &windows[app];
    if (overview) set_overview(false);
    if (w->tile) { tile(app, false); return; }
    if (!w->open) w->space = space; else if (w->space != space) space_go(w->space);
    if (!w->open || w->minimized) {
        struct rect from = dock_place(app);
        const u8 *p = place_of(app);
        if (!w->w && p[2] && p[0] * S(8) < W - S(80) && p[1] * S(8) < WORK_H - S(40)) {     /* where you left it */
            w->x = p[0] * S(8); w->y = p[1] * S(8);
            w->w = w->app->fixed ? S(w->app->w) : least(p[2] * S(8), W); w->h = w->app->fixed ? S(w->app->h) + TITLE_H : least(p[3] * S(8), WORK_H);
        }
        if (!w->w) {                                /* first time: in the middle, each a little further on */
            w->w = least(S(w->app->w), W - S(32)); w->h = least(S(w->app->h) + TITLE_H, WORK_H - S(24));
            int off = (app % 5 - 2) * S(44);
            w->x = clamp((W - w->w) / 2 + off, S(8), most(W - w->w - S(8), S(8)));
            w->y = clamp((WORK_H - w->h) / 2 + off / 2, S(8), most(WORK_H - S(8) - w->h, S(8)));
        }
        if (P(w->fade) == 0) { spring_set(&w->sx, from.x); spring_set(&w->sy, from.y); spring_set(&w->sw, from.w); spring_set(&w->sh, from.h); }
        bool fresh = !w->open;
        w->open = true; w->minimized = false;
        go(w, home(w), SNAPPY);
        w->fade.kind = FADE;
        spring_to(&w->fade, 256);
        if (fresh) { dock[app].lift.v = -S(260) * 65536; if (w->app->open) w->app->open(w); shell_save(); }
    }
    raise(app);
}
void window_close(int app) {
    struct window *w = &windows[app];
    if (!w->open) return;
    if (w->app->close) w->app->close(w);
    w->open = w->top = false;
    if (w->tile) { w->tile = false; w->space = space; }
    struct rect r = home(w);
    go(w, grow(r, -least(r.w, r.h) / 20), QUICK);   /* leaving is quicker than arriving */
    w->fade.kind = QUICK;
    spring_to(&w->fade, 0);
    if (front_window() >= 0) windows[front_window()].dirty = true;
    if (overview) overview_layout();
    repair(bar_rect(), false);
    shell_save();
}
static void minimize(int app) {
    struct window *w = &windows[app];
    w->minimized = true;
    go(w, dock_place(app), SNAPPY);
    w->fade.kind = FADE;
    spring_to(&w->fade, 0);
    if (front_window() >= 0) windows[front_window()].dirty = true;
    repair(bar_rect(), false);
}
enum { Z_NONE, Z_LEFT, Z_RIGHT, Z_FULL, Z_TL, Z_TR, Z_BL, Z_BR, Z_THIRD1, Z_THIRD2, Z_THIRD3, Z_WIDE };
static struct rect zone_rect(int z) {
    int g = S(8), top = g, w = (W - 3 * g) / 2, full = WORK_H - 2 * g, h = (full - g) / 2;
    switch (z) {
    case Z_LEFT: return (struct rect){ g, top, w, full };
    case Z_RIGHT: return (struct rect){ W - g - w, top, w, full };
    case Z_FULL: return (struct rect){ 0, 0, W, WORK_H };
    case Z_TL: return (struct rect){ g, top, w, h };
    case Z_TR: return (struct rect){ W - g - w, top, w, h };
    case Z_THIRD1: case Z_THIRD2: case Z_THIRD3: { int t = (W - 4 * g) / 3; return (struct rect){ g + (z - Z_THIRD1) * (t + g), top, t, full }; }
    case Z_WIDE: return (struct rect){ g, top, (W - 4 * g) / 3 * 2 + g, full };
    case Z_BL: return (struct rect){ g, top + h + g, w, h };
    default: return (struct rect){ W - g - w, top + h + g, w, h };
    }
}
static void snap(int app, int z) {
    struct window *w = &windows[app];
    if (!w->snapped) w->before = home(w);
    struct rect r = zone_rect(z);
    w->snapped = true; w->full = z == Z_FULL;
    w->w = most(r.w, min_w(w)); w->h = most(r.h, min_h(w));
    w->x = clamp(r.x, 0, most(W - w->w, 0)); w->y = r.y;
    go(w, home(w), SNAPPY);
    w->dirty = true;
    repair(bar_rect(), true);
    tour_done(TOUR_SNAP);
}
static void unsnap(int app) {
    struct window *w = &windows[app];
    if (!w->snapped) return;
    w->snapped = w->full = false;
    w->x = w->before.x; w->y = w->before.y; w->w = w->before.w; w->h = w->before.h;
    go(w, home(w), SNAPPY);
    w->dirty = true;
    repair(bar_rect(), true);
}
static int zone_at(int x, int y) {
    int e = S(10), c = H / 4;
    if (x < e) return y < c ? Z_TL : y > H - c ? Z_BL : Z_LEFT;
    if (x >= W - e) return y < c ? Z_TR : y > H - c ? Z_BR : Z_RIGHT;
    return y < S(6) ? Z_FULL : Z_NONE;
}

/* The three controls, on the side the person chose. */
static struct rect control(const struct window *w, int i) {     /* 0 close, 1 minimize, 2 full size */
    int step = S(24), x = settings.ui_left ? S(12) + i * step : w->w - S(12) - S(20) - i * step;
    return (struct rect){ x, S(8), S(20), S(20) };
}
static void render_window(int app) {
    struct window *w = &windows[app];
    if (!canvas_make(&w->c, w->w, w->h, &w->pages)) return;
    struct canvas *old = on;
    on = &w->c;
    bool front = app == front_window();
    d_fill((struct rect){ 0, 0, w->w, w->h }, T.window, 256);
    d_fill((struct rect){ 0, 0, w->w, TITLE_H }, T.bar, 256);
    d_fill((struct rect){ 0, TITLE_H - gfx_scale, w->w, gfx_scale }, T.line, 150);
    d_text_mid(BOLD, (struct rect){ 0, 0, w->w, TITLE_H }, w->app->name, front ? T.text : T.dim, 256);
    for (int i = 0; i < 3; i++) {
        struct rect r = control(w, i);
        bool hot = w->hover_control == i + 1;
        u32 face = hot ? i == 0 ? RED : i == 1 ? AMBER : GREEN : T.field, ink = hot ? 0xFFFFFF : front ? T.dim : mix(T.dim, T.bar, 110);
        if (w->press_control == i + 1) { r.x += S(1); r.y += S(1); r.w -= S(2); r.h -= S(2); }
        d_round(r, r.w / 2, face, 256);
        int cx = r.x + r.w / 2, cy = r.y + r.h / 2, a = S(3);
        if (i == 0) { d_line(cx - a, cy - a, cx + a, cy + a, S(3) / 2, ink, 256); d_line(cx - a, cy + a, cx + a, cy - a, S(3) / 2, ink, 256); }
        else if (i == 1) d_line(cx - a, cy, cx + a, cy, S(3) / 2, ink, 256);
        else d_edge((struct rect){ cx - a, cy - a, 2 * a, 2 * a }, S(2), ink, 256);
    }
    struct rect in = window_inside(w);
    clip_to(in);
    w->app->draw(w, in);
    on = old;
    w->dirty = false;
}
static void draw_windows(void) {
    struct rect all = { on->left, on->top, on->right - on->left, on->bottom - on->top };
    int first = -1, front = front_window();
    for (int i = APPS - 1; i >= 0 && first < 0; i--) {          /* what a solid window hides need not be drawn */
        struct window *w = &windows[order[i]];
        struct rect r = now_at(w);
        if (here(order[i]) && !w->top && P(w->fade) >= 256 && holds(grow(r, -S(6)), all)) first = i;
    }
    if (first < 0) {
        for (int y = on->top; y < on->bottom; y++)
            memcpy(on->pixels + (size_t)y * on->pitch + on->left, wall.pixels + (size_t)y * wall.pitch + on->left, (on->right - on->left) * 4);
        widgets_draw();
        draw_desk();
        if (overview) d_fill(all, 0, 60);
    }
    for (int k = most(first, 0); k < 2 * APPS; k++) {           /* those kept on top come last */
        int i = k % APPS;
        struct window *w = &windows[order[i]];
        if ((w->top || w->tile) != (k >= APPS)) continue;
        int a = least(P(w->fade), 256);
        struct rect r = now_at(w);
        if (a <= 0 || !visible(grow(r, SHADOW))) continue;
        bool top = order[i] == front;
        int radius = w->full && r.y <= 1 && !overview ? 0 : S(12);
        if (radius) {                               /* a tight shadow and a soft one */
            d_shadow((struct rect){ r.x, r.y + S(8), r.w, r.h }, radius, top ? S(28) : S(18), a * (top ? 120 : 70) >> 8);
            d_shadow((struct rect){ r.x, r.y + S(1), r.w, r.h }, radius, S(4), a * 70 >> 8);
        }
        d_rough = w->sw.v || w->sh.v;               /* while it moves, quick is better than smooth */
        d_image(&w->c, r, radius, a);
        d_rough = false;
        if (!top && !overview) d_round(r, radius, 0, a * 10 >> 8);
        if (radius) d_edge(r, radius, settings.ui_light ? 0 : 0xFFFFFF, a * 26 >> 8);
        if (overview && here(order[i])) {
            const char *s = w->app->name;
            d_text(BOLD, r.x + (r.w - text_width(BOLD, s, -1)) / 2, r.y + r.h + S(8), s, 0xFFFFFF, a);
        }
    }
}

/* --- The desktop itself: two icons on the wallpaper ----------------------------- */
static const int desk_app[2] = { A_FILES, A_TRASH };
static int desk_picked = -1;
static struct spring trash_swell = { .kind = PLAYFUL };
void shell_trash_emptied(void) { spring_set(&trash_swell, -90); spring_to(&trash_swell, 0); }     /* squashed, then it settles */
static struct rect desk_cell(int i) { return (struct rect){ S(16), S(16) + i * S(96), S(88), S(88) }; }
static struct rect desk_icon(int i) {
    struct rect c = desk_cell(i);
    int s = S(48) * (256 + (i ? P(trash_swell) : 0)) >> 8;
    return (struct rect){ c.x + (c.w - s) / 2, c.y + S(8) + (S(48) - s) / 2, s, s };
}
static void draw_desk(void) {
    for (int i = 0; i < 2; i++) {
        struct rect c = desk_cell(i), k = desk_icon(i);
        if (!visible(grow(c, S(8)))) continue;
        if (desk_picked == i) d_round(c, S(8), 0xFFFFFF, 50);
        d_shadow((struct rect){ k.x, k.y + S(2), k.w, k.h }, k.w / 4, S(6), 70);
        d_image(&icons[app_list[desk_app[i]]->icon], k, k.w * 15 / 64, 256);
        int full = i ? files_count(2) : 0;
        if (full) {
            char n[8]; ksnprintf(n, sizeof n, "%d", least(full, 99));
            struct rect b = { k.x + k.w - S(12), k.y - S(6), S(20), S(20) };
            d_round(b, S(10), accent, 256); d_text_mid(SMALL, b, n, 0xFFFFFF, 256);
        }
        struct rect label = { c.x, c.y + S(62), c.w, S(20) };
        if (!settings.ui_light) d_text_mid(BODY, (struct rect){ label.x + S(1), label.y + S(1), label.w, label.h }, app_list[desk_app[i]]->name, 0, 150);
        d_text_mid(BODY, label, app_list[desk_app[i]]->name, T.text, 256);
    }
}

/* --- Taskbar -------------------------------------------------------------------- */
static struct glass bar_glass;
static struct rect dock_icon[APPS], task_button[APPS];  /* the picture, and all of the button */
static int dock_hover = -1;                         /* an app, or one of these */
enum { ON_START = APPS, ON_QUICK, ON_CLOCK, ON_SPACE };             /* ON_SPACE + n: desktop n */
static struct spring tip_fade = { .kind = FADE };
static int tip_app = -1;
static bool bar_dirty = true;
static struct rect tip_shown;
static char clock_text[16], date_text[16];
static struct link_peer peers[4];
static int peer_count;
static struct rect bar_rect(void) { return (struct rect){ 0, WORK_H, W, BAR_H }; }
static struct rect start_button(void) { return (struct rect){ S(4), WORK_H + S(4), S(44), BAR_H - S(8) }; }
static struct rect clock_place(void) { int w = most(text_width(SMALL, clock_text, -1), text_width(SMALL, date_text, -1)); return (struct rect){ W - S(16) - w, WORK_H + S(4), w + S(8), BAR_H - S(8) }; }
static struct rect quick_button(void) { return (struct rect){ clock_place().x - S(48), WORK_H + S(4), S(36), BAR_H - S(8) }; }
static struct rect space_button(int i) { struct rect q = quick_button(); return (struct rect){ q.x - S(12) - (SPACES - i) * S(24), q.y, S(24), q.h }; }
static const u8 bar_order[APPS] = { A_WELCOME, A_FILES, A_BROWSER, A_NOTES, A_TERMINAL, A_MONITOR, A_SETTINGS, A_TRASH };
static bool pinned(int app) { return app != A_WELCOME && app != A_TRASH; }
static void dock_layout(void) {
    int x = S(56);
    for (int k = 0; k < APPS; k++) {
        int i = bar_order[k];
        int w = P(dock[i].size);
        task_button[i] = (struct rect){ x, WORK_H + S(4), w, BAR_H - S(8) };
        dock_icon[i] = (struct rect){ x + S(8), WORK_H + S(8) + P(dock[i].lift), S(28), S(28) };
        if (w > S(8)) x += w + S(4);
        else dock_icon[i] = i == A_TRASH ? desk_icon(1) : start_button();   /* not on the bar: it comes from here */
    }
}
static struct rect dock_place(int app) { return dock_icon[app]; }
static int bar_at(int x, int y) {                   /* what is under this point; -1 for nothing */
    if (y < WORK_H) return -1;
    if (inside(grow(start_button(), S(4)), x, y)) return ON_START;
    for (int i = 0; i < APPS; i++) if (x >= task_button[i].x && x < task_button[i].x + task_button[i].w) return i;
    if (inside(grow(quick_button(), S(4)), x, y)) return ON_QUICK;
    for (int i = 0; i < SPACES; i++) if (inside(space_button(i), x, y)) return ON_SPACE + i;
    return x >= clock_place().x ? ON_CLOCK : -1;
}
static bool dock_moved(void) {
    bool moved = false;
    int was = dock_hover;
    dock_hover = bar_at(mouse_x, mouse_y);
    for (int i = 0; i < APPS; i++) {                /* a running app gets room for its name */
        int w = windows[i].open ? S(56) + text_width(BODY, app_list[i]->name, -1) : pinned(i) ? S(44) : 0;
        dock[i].size.kind = SNAPPY; dock[i].lift.kind = PLAYFUL;
        if (dock[i].size.to != w * 65536) spring_to(&dock[i].size, w);
        moved |= spring_step(&dock[i].size) | spring_step(&dock[i].lift);
    }
    if (spring_step(&trash_swell)) repair(grow(desk_cell(1), S(8)), true);
    if (dock_hover >= 0 && dock_hover < APPS && !windows[dock_hover].open) tip_app = dock_hover;
    int want = dock_hover >= 0 && dock_hover < APPS && !windows[dock_hover].open && !launcher.open && !menu.open ? 256 : 0;
    if (tip_fade.to != want * 65536) spring_to(&tip_fade, want);
    return moved | spring_step(&tip_fade) | (was != dock_hover);
}
static struct rect tip_rect(void) {
    if (tip_app < 0 || P(tip_fade) <= 0) return (struct rect){0};
    struct rect i = task_button[tip_app];
    int w = text_width(SMALL, app_list[tip_app]->name, -1) + S(16);
    return (struct rect){ most(i.x + (i.w - w) / 2, S(4)), WORK_H - S(32), w, S(24) };
}
static void draw_logo(int x, int y, u32 color) {    /* two halves that mirror each other */
    for (int s = -1; s <= 1; s += 2) {
        d_line(x + s * S(5), y + S(5), x + s * S(5), y - S(4), S(2), color, 256);
        d_line(x + s * S(5), y, x + s * S(2), y + S(3), S(2), color, 256);
        d_round((struct rect){ x + s * S(5) - S(2), y - S(7), S(4), S(4) }, S(2), color, 256);
    }
}
static void draw_bar(void) {
    struct rect t = tip_rect();
    if (t.w) {
        int a = clamp(P(tip_fade), 0, 256);
        d_round(t, S(6), T.card, a); d_edge(t, S(6), T.line, a);
        d_text_mid(SMALL, t, app_list[tip_app]->name, T.text, a);
    }
    if (on->bottom <= WORK_H) return;
    d_glass(blur_on ? &bar_glass : NULL, bar_rect(), 0, T.glass, settings.ui_light ? 170 : 160, 256);
    d_fill((struct rect){ 0, WORK_H, W, gfx_scale }, T.text, 28);
    struct rect b = start_button();
    d_round(b, S(6), accent, launcher.open ? 256 : dock_hover == ON_START ? 240 : settings.ui_light ? 225 : 190);
    draw_logo(b.x + b.w / 2, b.y + b.h / 2 + S(1), 0xFFFFFF);
    int front = front_window();
    for (int i = 0; i < APPS; i++) {
        struct rect r = task_button[i], k = dock_icon[i];
        if (r.w <= S(8)) continue;
        if (i == front) d_round(r, S(6), T.text, 40); else if (i == dock_hover) d_round(r, S(6), T.text, 24);
        struct rect old = clip_to(r);
        d_image(&icons[app_list[i]->icon], k, S(7), 256);
        if (windows[i].open) d_text(BODY, k.x + k.w + S(8), r.y + (r.h - text_height(BODY)) / 2, app_list[i]->name, windows[i].minimized ? T.dim : T.text, 256);
        unclip(old);
        if (windows[i].open) {                      /* a short line for running, a long one for the window in front */
            int w = i == front ? r.w - S(16) : S(16);
            d_round((struct rect){ r.x + (r.w - w) / 2, r.y + r.h - S(3), w, S(3) }, S(1), i == front ? accent : T.dim, 256);
        }
    }
    struct rect c = clock_place(), q = quick_button();
    if (dock_hover == ON_CLOCK) d_round(grow(c, S(4)), S(6), T.text, 24);
    d_text(SMALL, c.x + c.w - S(8) - text_width(SMALL, clock_text, -1), WORK_H + BAR_H / 2 - text_height(SMALL), clock_text, T.text, 256);
    d_text(SMALL, c.x + c.w - S(8) - text_width(SMALL, date_text, -1), WORK_H + BAR_H / 2 + S(1), date_text, T.dim, 256);
    if (quick.open || dock_hover == ON_QUICK) d_round(q, S(6), T.text, quick.open ? 40 : 24);
    int cx = q.x + q.w / 2, cy = q.y + q.h / 2;
    for (int k = -1; k <= 1; k += 2) {              /* two little sliders */
        d_line(cx - S(8), cy + k * S(4), cx + S(8), cy + k * S(4), S(2), T.text, 256);
        d_round((struct rect){ cx + k * S(3) - S(3), cy + k * S(4) - S(3), S(6), S(6) }, S(3), T.text, 256);
    }
    for (int i = 0; i < SPACES; i++) {              /* the desktops, as little screens */
        struct rect b = space_button(i), m = { b.x + S(3), cy - S(6), S(18), S(12) };
        bool used = false;
        for (int k = 0; k < APPS; k++) used |= windows[k].open && windows[k].space == i;
        if (i == space) d_round(m, S(3), accent, 256);
        else { d_round(m, S(3), T.text, dock_hover == ON_SPACE + i ? 70 : 24); if (used) d_round((struct rect){ m.x + S(7), cy - S(2), S(4), S(4) }, S(2), T.text, 200); }
    }
    q.x = space_button(0).x;
    if (peer_count) {
        char s[40];
        ksnprintf(s, sizeof s, peer_count > 1 ? "%s and %d more" : "%s", peers[0].name, peer_count - 1);
        int w = text_width(SMALL, s, -1);
        d_text(SMALL, q.x - S(12) - w, q.y + (q.h - text_height(SMALL)) / 2, s, T.text, 256);
        d_round((struct rect){ q.x - S(24) - w, cy - S(3), S(7), S(7) }, S(3), GREEN, 256);
    }
}

/* --- Messages --------------------------------------------------------------------- */
static struct card { bool used, held; int icon; char title[32], text[72]; struct spring x, y; u64 until; struct rect shown; int grab; } cards[4];
#define CARD_W S(300)
#define CARD_H S(64)
static int card_y(int row) { return (calendar.open ? calendar.r.y : quick.open ? quick.r.y : WORK_H) - (row + 1) * (CARD_H + S(8)); }    /* never over a panel */
void shell_card(int icon, const char *title, const char *text) {
    if (settings.ui_quiet) return;                  /* do not disturb */
    struct card *c = NULL;
    for (int i = 0; i < 4 && !c; i++) if (!cards[i].used) c = &cards[i];
    if (!c) { c = &cards[0]; for (int i = 1; i < 4; i++) if (cards[i].until < c->until) c = &cards[i]; repair(grow(c->shown, S(20)), false); }
    struct rect old = c->shown;
    *c = (struct card){ .used = true, .icon = icon, .until = ticks + 6 * HZ, .shown = old };
    strlcpy(c->title, title, sizeof c->title); strlcpy(c->text, text, sizeof c->text);
    c->x.kind = SNAPPY; c->y.kind = SNAPPY;
    spring_set(&c->x, W + S(8)); spring_to(&c->x, W - CARD_W - S(12));
    int n = 0;
    for (int i = 0; i < 4; i++) n += cards[i].used;
    spring_set(&c->y, card_y(n - 1));
}
static void draw_cards(void) {
    for (int i = 0; i < 4; i++) {
        struct card *c = &cards[i];
        struct rect r = { P(c->x), P(c->y), CARD_W, CARD_H };
        if (!c->used || !visible(grow(r, S(20)))) continue;
        d_shadow((struct rect){ r.x, r.y + S(3), r.w, r.h }, S(12), S(16), 90);
        d_round(r, S(12), T.card, 256);
        d_edge(r, S(12), T.line, 256);
        d_image(&icons[c->icon], (struct rect){ r.x + S(12), r.y + S(14), S(36), S(36) }, S(8), 256);
        d_text_fit(BOLD, r.x + S(60), r.y + S(13), r.w - S(72), c->title, T.text, 256);
        d_text_fit(SMALL, r.x + S(60), r.y + S(34), r.w - S(72), c->text, T.dim, 256);
    }
}
static char toast_text[48];
static u64 toast_until;
static struct rect toast_button(void) { return (struct rect){ toast.r.x + toast.r.w - S(92), toast.r.y + S(6), S(56), S(28) }; }
void shell_undo(const char *text) {
    strlcpy(toast_text, text, sizeof toast_text);
    toast_until = ticks + 6 * HZ;
    int w = text_width(BODY, text, -1) + S(124);
    struct rect r = { (W - w) / 2, WORK_H - S(56), w, S(40) };
    panel_open(&toast, r, (struct rect){ r.x + r.w / 4, r.y + S(40), r.w / 2, S(8) }, S(20));
}

void shell_undone(void) { panel_close(&toast); }

/* --- Menu that grows from the pointer ----------------------------------------------- */
static struct { const char *items[8]; char text[8][32]; int count, hover; void (*chosen)(int); } menu_state;
void shell_menu(int x, int y, const char *const *items, int count, void (*chosen)(int)) {
    int w = S(150);
    menu_state.count = least(count, 8); menu_state.chosen = chosen; menu_state.hover = -1;
    for (int i = 0; i < menu_state.count; i++) { strlcpy(menu_state.text[i], items[i], 32); w = most(w, text_width(BODY, items[i], -1) + S(32)); }
    int h = menu_state.count * S(30) + S(12);
    struct rect r = { least(x, W - w - S(8)), y + h > H - S(8) ? y - h : y, w, h };
    panel_open(&menu, r, (struct rect){ x, y, S(8), S(8) }, S(10));
}

/* --- Search ---------------------------------------------------------------------------- */
static char query[48];
static int query_n, picked, found_n;
enum { R_APP, R_FILE, R_ACTION, R_MATH, R_RUN, R_WEB };
static struct found { int kind, which, score; char title[48], hint[32]; } found[8];
static const struct { const char *name, *also; } actions[] = {
    { "Dark mode", "night theme black" }, { "Light mode", "day theme white" }, { "Turn Link on", "connect computers link on" },
    { "Turn Link off", "disconnect link off" }, { "Show all windows", "overview expose mission" }, { "New note", "write create text" },
    { "Empty Trash", "delete forever clean" }, { "Restart", "reboot" }, { "Shut down", "power off turn off" }, { "Show shortcuts", "keys help keyboard" },
    { "Clipboard history", "paste copied before" }, { "Calendar", "month date day" }, { "Do not disturb", "quiet silence focus notifications messages off" }, { "Next desktop", "workspace space virtual" },
    { "Colors", "accent theme setting blue" }, { "Motion", "animation reduce setting" }, { "Speed of motion", "animation slow fast setting" }, { "Window buttons", "left right side close setting" },
    { "Frosted glass", "blur transparent setting" }, { "High contrast", "accessibility see setting" }, { "Chiral Link settings", "network connect setting" } };
#define ACTIONS (int)(sizeof actions / sizeof *actions)
static char low(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
/* How well a name fits what was typed: letters in order, better at word starts
 * and in a row. One wrong letter is forgiven. 0: not at all. */
static int fits_once(const char *name, const char *q, int skip) {
    int score = 1, row = 0;
    const char *n = name;
    for (int i = 0; q[i]; i++) {
        if (i == skip || q[i] == ' ') continue;
        while (*n && low(*n) != low(q[i])) { n++; row = 0; }
        if (!*n) return 0;
        score += 4 + 6 * row + (n == name ? 40 : n[-1] == ' ' ? 16 : 0);
        row++; n++;
    }
    return score * 8 - (int)strlen(name) / 2;
}
static int fits(const char *name, const char *q) {
    int best = fits_once(name, q, -1);
    for (int i = 0; !best && q[i] && strlen(q) > 3; i++) best = fits_once(name, q, i) / 3;
    return best;
}
static void add_found(int kind, int which, int score, const char *title, const char *hint) {
    if (score <= 0) return;
    int at = found_n;
    while (at > 0 && found[at - 1].score < score) at--;
    if (at >= 7) return;
    if (found_n < 7) found_n++;
    for (int i = found_n - 1; i > at; i--) found[i] = found[i - 1];
    found[at] = (struct found){ .kind = kind, .which = which, .score = score };
    strlcpy(found[at].title, title, sizeof found[at].title); strlcpy(found[at].hint, hint, sizeof found[at].hint);
}
/* "5 km in miles": lengths in 1/10 mm, weights in 1/1000 g, amounts in ml. */
static const struct { const char *names; u8 kind; long size; } units[] = {
    { "mm millimeter millimeters ", 1, 10 }, { "cm centimeter centimeters ", 1, 100 }, { "m meter meters ", 1, 10000 }, { "km kilometer kilometers ", 1, 10000000 },
    { "in inch inches ", 1, 254 }, { "ft foot feet ", 1, 3048 }, { "yd yard yards ", 1, 9144 }, { "mi mile miles ", 1, 16093440 },
    { "g gram grams ", 2, 1000 }, { "kg kilo kilos kilogram kilograms ", 2, 1000000 }, { "oz ounce ounces ", 2, 28350 }, { "lb lbs pound pounds ", 2, 453592 },
    { "ml milliliter milliliters ", 3, 10 }, { "l liter liters ", 3, 10000 }, { "cup cups ", 3, 2366 }, { "gal gallon gallons ", 3, 37854 }, { "c celsius ", 4, 0 }, { "f fahrenheit ", 4, 1 } };
static int unit_find(const char *w, int n) {
    for (int i = 0; n && i < (int)(sizeof units / sizeof *units); i++)
        for (const char *p = units[i].names; *p; ) { int l = 0, same = 1; while (p[l] != ' ') { if (l >= n || low(w[l]) != p[l]) same = 0; l++; } if (same && l == n) return i; p += l + 1; }
    return -1;
}
static bool convert(const char *q, char *out, size_t size) {
    long v = 0;                                     /* in hundredths */
    int point = -1, any = 0;
    bool minus = *q == '-';
    if (minus) q++;
    for (; (*q >= '0' && *q <= '9') || (*q == '.' && point < 0); q++) { if (*q == '.') { point = 0; continue; } if (point >= 2 || v > 100000000000) continue; v = v * 10 + *q - '0'; any = 1; if (point >= 0) point++; }
    if (!any) return false;
    for (int i = most(point, 0); i < 2; i++) v *= 10;
    int u[2] = { -1, -1 }, n = 0;
    while (*q && n < 2) {
        while (*q == ' ') q++;
        int l = 0;
        while (q[l] && q[l] != ' ') l++;
        bool word = n == 1 && l == 2 && (!strncmp(q, "to", 2) || (!strncmp(q, "in", 2) && q[l]));
        if (l && !word && (u[n++] = unit_find(q, l)) < 0) return false;
        q += l;
    }
    if (n < 2 || units[u[0]].kind != units[u[1]].kind || (minus && units[u[0]].kind != 4)) return false;
    if (minus) v = -v;
    long a = units[u[0]].size, b = units[u[1]].size, r = units[u[0]].kind == 4 ? a == b ? v : b ? v * 9 / 5 + 3200 : (v - 3200) * 5 / 9 : (v * a + b / 2) / b;
    char name[16];
    int l = 0;
    while (units[u[1]].names[l] != ' ' && l < 15) { name[l] = units[u[1]].names[l]; l++; }
    name[l] = 0;
    long whole = r < 0 ? -r / 100 : r / 100, rest = r < 0 ? -r % 100 : r % 100;
    ksnprintf(out, size, "= %s%ld.%02ld %s", r < 0 ? "-" : "", whole, rest, name);
    return true;
}
__attribute__((weak)) bool calc_answer(const char *text, long *out) { (void)text; (void)out; return false; }
#define ROW_Y S(68)                                /* where results start in the start menu */
static int recent[3], recent_n;
/* What is under the mouse: 0-6 a result or app, 10-12 a recent file, 20 restart, 21 shut down. */
static struct rect start_place(int i) {
    struct rect r = launcher.r;
    if (i >= 20) return (struct rect){ r.x + r.w - S(16) - (22 - i) * S(92) + S(8), r.y + r.h - S(44), S(84), S(30) };
    if (i >= 10) return (struct rect){ r.x + S(12), r.y + S(316) + (i - 10) * S(38), r.w - S(24), S(36) };
    if (query_n) return (struct rect){ r.x + S(12), r.y + ROW_Y + i * S(42), r.w - S(24), S(40) };
    return (struct rect){ r.x + S(16) + i % 4 * S(97), r.y + S(92) + i / 4 * S(94), S(94), S(90) };
}
static int start_at(int x, int y) {
    for (int i = 0; i < found_n; i++) if (inside(start_place(i), x, y)) return i;
    if (!query_n) for (int i = 0; i < recent_n; i++) if (inside(start_place(10 + i), x, y)) return 10 + i;
    for (int i = 20; i < 22; i++) if (inside(start_place(i), x, y)) return i;
    return -1;
}
static void search(void) {
    found_n = 0;
    picked = query_n ? 0 : -1;
    launcher.dirty = true;
    long answer;
    char s[48];
    bool digit = false, sign = false;
    for (int i = 0; i < query_n; i++) { digit |= query[i] >= '0' && query[i] <= '9'; sign |= i && (query[i] == '+' || query[i] == '-' || query[i] == '*' || query[i] == '/' || query[i] == '%'); }
    if (digit && sign && calc_answer(query, &answer)) { ksnprintf(s, sizeof s, "= %ld", answer); add_found(R_MATH, 0, 100000, s, "Enter copies it"); }
    if (digit && convert(query, s, sizeof s)) add_found(R_MATH, 0, 100000, s, "Enter copies it");
    if (query_n) {
        for (int i = 0; i < APPS; i++) { int f = fits(app_list[i]->name, query); if (f) add_found(R_APP, i, f + 60 + least(settings.ui_often[i], 40) * 2, app_list[i]->name, "App"); }
        for (int i = 0; i < ACTIONS; i++) {
            int a = fits(actions[i].name, query), b = 0;
            const char *p = actions[i].also;        /* other words for it count from their start only */
            for (; *p; p++) if ((p == actions[i].also || p[-1] == ' ') && !b) { int k = 0; while (query[k] && low(p[k]) == low(query[k])) k++; if (!query[k]) b = 150; }
            add_found(R_ACTION, i, most(a, b), actions[i].name, "Action");
        }
        for (int i = 0; i < MAX_FILES; i++) if (files[i].used == 1) add_found(R_FILE, i, fits(files[i].name, query), files[i].name, "File");
        ksnprintf(s, sizeof s, "Find \"%s\"", query); add_found(R_WEB, 0, 2, s, "On the internet");
        if (found_n < 7) { ksnprintf(s, sizeof s, "Run \"%s\"", query); add_found(R_RUN, 0, 1, s, "In the terminal"); }
    } else for (int k = 0; k < APPS - 1; k++) add_found(R_APP, bar_order[k], 100 - k, app_list[bar_order[k]]->name, "App");   /* always in the same place */
}
static void launch(void) {
    if (launcher.open) { panel_close(&launcher); return; }
    if (overview) set_overview(false);
    panel_close(&quick); panel_close(&menu); panel_close(&look);
    query_n = 0; query[0] = 0;
    recent_n = 0;
    for (int i = MAX_FILES - 1; i >= 0 && recent_n < 3; i--) if (files[i].used == 1) { size_t n = strlen(files[i].name); if (n < 4 || strcmp(files[i].name + n - 4, ".drv")) recent[recent_n++] = i; }
    panel_open(&launcher, (struct rect){ S(8), WORK_H - S(500), S(420), S(492) }, start_button(), S(12));
    search();
    tour_done(TOUR_SEARCH);
}
static void set_theme(bool light) {
    if (settings.ui_light == light) return;
    settings.ui_light = light;
    shell_theme_changed();
    tour_done(TOUR_THEME);
}
static void show_hints(bool yes) {
    if (!yes) { panel_close(&hints); return; }
    struct rect r = { (W - S(420)) / 2, (H - S(356)) / 2, S(420), S(356) };
    panel_open(&hints, r, grow(r, -S(16)), S(16));
}
static bool hints_stay;
static u64 settings_wait;
extern int settings_row;
extern struct spring settings_flash;
static void clips_open(void), calendar_open(void), quick_press(int i);
static void turn_link(bool yes) {
    const char *e = link_turn(yes);
    if (e) shell_card(I_SETTINGS, "Link could not start", !strncmp(e, "first set", 9) ? "Type 'link key' in the terminal first" : e);
    else shell_card(I_SETTINGS, yes ? "Link is on" : "Link is off", yes ? "Looking for your other computers" : "Your computers are separate again");
    windows[A_SETTINGS].dirty = true; quick.dirty = true;
}
static void act(int which) {
    switch (which) {
    case 0: set_theme(false); break;
    case 1: set_theme(true); break;
    case 2: turn_link(true); break;
    case 3: turn_link(false); break;
    case 4: set_overview(true); break;
    case 5: notes_new(); break;
    case 6: files_empty_trash(); break;
    case 7: cpu_reboot(); break;
    case 8: cpu_poweroff(); shell_card(I_SETTINGS, "This computer cannot turn itself off", "It is safe to press its power button"); break;
    case 9: hints_stay = true; show_hints(true); break;
    case 10: clips_open(); break;
    case 11: calendar_open(); break;
    case 12: quick_press(4); break;
    case 13: space_go((space + 1) % SPACES); break;
    default: window_open(A_SETTINGS); settings_row = which - 15; spring_set(&settings_flash, 256); settings_flash.kind = FADE; settings_wait = ticks + 2 * HZ; break;   /* go there, and point at it */
    }
}
static void choose(void) {
    if (picked < 0 || (picked < 10 && picked >= found_n)) return;
    panel_close(&launcher);
    if (picked >= 20) { act(picked == 20 ? 7 : 8); return; }
    if (picked >= 10) { open_file(files[recent[picked - 10]].name); return; }
    struct found f = found[picked];
    switch (f.kind) {
    case R_APP: if (settings.ui_often[f.which] < 200) settings.ui_often[f.which]++; window_open(f.which); break;
    case R_FILE: open_file(files[f.which].name); break;
    case R_ACTION: act(f.which); break;
    case R_MATH: clip_copy(f.title + 2, strlen(f.title + 2)); shell_card(I_NOTES, "Copied", f.title + 2); break;
    case R_WEB: web_open("chiral:start"); web_go(query); break;
    case R_RUN: window_open(A_TERMINAL); if (!shell_submit(query)) shell_card(I_TERMINAL, "The terminal is busy", "Finish what is running there first"); break;
    }
}
static void launcher_key(int k) {
    if (k == 27) { panel_close(&launcher); return; }
    if (k == '\n') { choose(); return; }
    if (k == KEY_DOWN || k == '\t') { if (found_n) picked = picked < 0 ? 0 : (picked + (query_n || k == '\t' ? 1 : 4)) % found_n; launcher.dirty = true; return; }
    if (!query_n && (k == KEY_LEFT || k == KEY_RIGHT)) { picked = clamp(picked + (k == KEY_LEFT ? -1 : 1), 0, found_n - 1); launcher.dirty = true; return; }
    if (k == KEY_UP) { if (found_n) picked = picked < 0 ? 0 : (picked + found_n - (query_n ? 1 : 4) % found_n) % found_n; launcher.dirty = true; return; }
    if (k == '\b') { if (query_n) query[--query_n] = 0; }
    else if (k >= 32 && k < 127 && query_n < 40) { query[query_n++] = k; query[query_n] = 0; }
    else return;
    search();
}

/* --- Quick settings ------------------------------------------------------------------------ */
static const char *const quick_names[5] = { "Dark mode", "Link", "Reduce motion", "Frosted glass", "Do not disturb" };
static struct toggle quick_toggles[5];
static bool quick_state(int i) { return i == 0 ? !settings.ui_light : i == 1 ? link_is_on() : i == 2 ? settings.ui_motion != 0 : i == 3 ? blur_on : settings.ui_quiet; }
static void quick_press(int i) {
    if (i == 0) set_theme(!settings.ui_light);
    if (i == 1) turn_link(!link_is_on());
    if (i == 2) settings.ui_motion = settings.ui_motion ? 0 : 1;
    if (i == 3) { blur_on = !blur_on; settings.ui_blur = blur_on ? 2 : 1; repair_all(); }
    if (i == 4) settings.ui_quiet = !settings.ui_quiet;
    windows[A_SETTINGS].dirty = quick.dirty = true;
    settings_save();
}
bool shell_blur(void) { return blur_on; }
void shell_quick(int i) { quick_press(i); }

/* --- Quick Look ------------------------------------------------------------------------------ */
static char look_name[MAX_NAME];
static char look_text[2048];
void shell_look(int slot, struct rect from) {
    if (look.open) { panel_close(&look); return; }
    fs_lock();
    strlcpy(look_name, files[slot].name, MAX_NAME);
    size_t n = least(files[slot].size, sizeof look_text - 1);
    if (n && !fs_read(&files[slot], 0, look_text, n)) n = 0;
    look_text[n] = 0;
    for (size_t i = 0; i < n; i++) if (!look_text[i]) { strlcpy(look_text, "This file is not text.", sizeof look_text); break; }
    fs_unlock();
    struct rect r = { (W - S(440)) / 2, (H - S(420)) / 2 - S(16), S(440), S(400) };
    panel_open(&look, r, from, S(12));
}

/* --- Dragging files ---------------------------------------------------------------------------- */
static struct { bool on, held; u64 slots; int count; char name[MAX_NAME]; struct rect from; struct spring x, y, big, fade; struct rect shown; int dx, dy; } carry;
void shell_drag_files(u64 slots, int count, struct rect from, const char *name) {
    carry.on = carry.held = true;
    carry.slots = slots; carry.count = count; carry.from = from;
    strlcpy(carry.name, name, MAX_NAME);
    carry.dx = mouse_x - from.x; carry.dy = mouse_y - from.y;
    carry.x.kind = carry.y.kind = SNAPPY; carry.big.kind = PLAYFUL; carry.fade.kind = QUICK;
    spring_set(&carry.x, from.x); spring_set(&carry.y, from.y); spring_set(&carry.big, 0); spring_to(&carry.big, 26); spring_set(&carry.fade, 256);
}
static bool over_trash(void) {
    if (bar_at(mouse_x, mouse_y) == A_TRASH) return true;
    for (int i = 0; i < APPS; i++) if (here(i) && inside(now_at(&windows[i]), mouse_x, mouse_y)) return i == A_TRASH;
    return inside(desk_cell(1), mouse_x, mouse_y);
}
static void drop_files(void) {
    carry.held = false;
    spring_to(&carry.big, 0);
    spring_to(&trash_swell, 0);
    if (over_trash()) { files_trash(carry.slots); spring_to(&carry.fade, 0); spring_to(&carry.big, -200); return; }
    if (peer_count && mouse_x >= W - S(4)) {        /* off the edge, to the other computer */
        files_send(carry.name, &peers[0]);
        spring_to(&carry.x, W + S(40)); spring_to(&carry.fade, 0);
        files_drop_back();
        return;
    }
    spring_to(&carry.x, carry.from.x); spring_to(&carry.y, carry.from.y);   /* nowhere to go: back it goes */
}
static struct rect carry_rect(void) {
    int s = P(carry.big), w = carry.from.w * (256 + s) >> 8, h = carry.from.h * (256 + s) >> 8;
    return (struct rect){ P(carry.x) - (w - carry.from.w) / 2, P(carry.y) - (h - carry.from.h) / 2, most(w, 2), most(h, 2) };
}

/* --- Taskbar: a picture of the window, and a list for the right button --------------- */
static int peek_app = -1;
static u64 peek_since;
static struct rect peek_close(void) { return (struct rect){ peek.r.x + peek.r.w - S(30), peek.r.y + S(6), S(22), S(22) }; }
static struct rect peek_place(int app) {
    struct rect b = task_button[app];
    int w = S(224);
    return (struct rect){ clamp(b.x + (b.w - w) / 2, S(8), W - w - S(8)), WORK_H - S(178), w, S(170) };
}
static void peek_step(void) {                       /* after a short wait, or at once when one is already there */
    static int over = -1;
    static u64 away;
    bool idle = !launcher.open && !menu.open && !quick.open && !calendar.open && !overview && !carry.held && move_window < 0;
    int now = dock_hover >= 0 && dock_hover < APPS && windows[dock_hover].open && idle ? dock_hover : -1;
    if (now != over) { over = now; peek_since = ticks; }
    if (now >= 0 && (peek.open ? now != peek_app : ticks - peek_since > HZ * 2 / 5) && peek_since) {
        struct rect r = peek_place(now);
        if (peek.open) { peek.from = peek.r; spring_set(&peek.grown, 0); }
        peek_app = now;
        panel_open(&peek, r, peek.open ? peek.from : grow(task_button[now], -S(4)), S(12));
    }
    if (now >= 0 || !idle || inside(grow(peek.r, S(8)), mouse_x, mouse_y)) away = ticks;
    if (peek.open && (!idle || ticks - away > HZ / 5 || !windows[peek_app].open)) panel_close(&peek);
}
static int jump_app, jump_n;
static u8 jump_what[8];
static const char *jump_items[8];
static char jump_files[3][MAX_NAME];
static void jump_add(int what, const char *text) { jump_what[jump_n] = what; jump_items[jump_n++] = text; }
enum { J_OPEN, J_NEW, J_FILE, J_EMPTY = J_FILE + 3, J_TOP, J_TILE, J_NEXT, J_FULL, J_MIN, J_CLOSE };
static void jump_chosen(int i) {
    struct window *w = &windows[jump_app];
    int k = jump_what[i];
    if (k == J_OPEN) window_open(jump_app);
    else if (k == J_NEW) notes_new();
    else if (k >= J_FILE && k < J_EMPTY) notes_open(jump_files[k - J_FILE]);
    else if (k == J_EMPTY) files_empty_trash();
    else if (k == J_TOP) { w->top = !w->top; repair(w->shown, true); }
    else if (k == J_TILE) tile(jump_app, !w->tile);
    else if (k == J_NEXT) { w->space = (w->space + 1) % SPACES; space_go(w->space); raise(jump_app); shell_save(); }
    else if (k == J_FULL) { if (w->snapped) unsnap(jump_app); else snap(jump_app, Z_FULL); }
    else if (k == J_MIN) minimize(jump_app);
    else window_close(jump_app);
}
static void jump_list(int app, int x, int y) {
    jump_app = app; jump_n = 0;
    if (!windows[app].open) jump_add(J_OPEN, "Open");
    if (app == A_NOTES || app == A_FILES) jump_add(J_NEW, "New note");
    if (app == A_NOTES) for (int i = MAX_FILES - 1, n = 0; i >= 0 && n < 3; i--) {
        size_t l = strlen(files[i].name);
        if (files[i].used == 1 && (l < 4 || strcmp(files[i].name + l - 4, ".drv"))) { strlcpy(jump_files[n], files[i].name, MAX_NAME); jump_add(J_FILE + n, jump_files[n]); n++; }
    }
    if (app == A_TRASH) jump_add(J_EMPTY, "Empty Trash");
    if (windows[app].open) jump_add(J_CLOSE, "Close window");
    shell_menu(x, y, jump_items, jump_n, jump_chosen);
}
static void title_list(int app, int x, int y) {
    struct window *w = &windows[app];
    jump_app = app; jump_n = 0;
    jump_add(J_MIN, "Minimize");
    if (!w->app->fixed) jump_add(J_FULL, w->snapped ? "Back to its size" : "Fill the screen");
    jump_add(J_TOP, w->top ? "Stop keeping on top" : "Keep on top");
    jump_add(J_TILE, "Small floating tile");
    jump_add(J_NEXT, "Move to the next desktop");
    jump_add(J_CLOSE, "Close");
    shell_menu(x, y, jump_items, jump_n, jump_chosen);
}

/* --- What was copied before ------------------------------------------------------------- */
static struct { char *text; size_t n; } past[8];
static int past_n, past_picked;
static void clips_step(void) {
    static u32 seen;
    if (seen == clip_changes) return;
    seen = clip_changes;
    static char now[MAX_CLIP];
    size_t n = clip_get(now);
    if (!n) return;
    int at = -1;
    for (int i = 0; i < past_n && at < 0; i++) if (past[i].n == n && !memcmp(past[i].text, now, n)) at = i;
    if (at < 0) {
        char *t = kmalloc(n);
        if (!t) return;
        memcpy(t, now, n);
        at = least(past_n, 7);
        if (past_n == 8) kfree(past[7].text); else past_n++;
        past[at].text = t; past[at].n = n;
    }
    for (; at > 0; at--) { char *t = past[at].text; size_t k = past[at].n; past[at] = past[at - 1]; past[at - 1].text = t; past[at - 1].n = k; }
    clips.dirty = true;
}
static void clips_open(void) {
    if (clips.open) { panel_close(&clips); return; }
    past_picked = 0;
    int h = S(52) + most(past_n, 1) * S(38);
    struct rect r = { (W - S(360)) / 2, WORK_H - h - S(12), S(360), h };
    panel_open(&clips, r, (struct rect){ r.x + S(100), r.y + h, r.w - S(200), S(8) }, S(12));
}
static void clips_choose(int i) {
    panel_close(&clips);
    if (i < 0 || i >= past_n) return;
    clip_copy(past[i].text, past[i].n);
    int f = front_window();
    if (f == A_NOTES) windows[f].app->key(&windows[f], CTRL('v')); else shell_card(I_NOTES, "Ready to paste", "Press Ctrl+V where you want it");
}

/* --- The calendar, behind the clock -------------------------------------------------------- */
static int month_y, month_m;
static void calendar_open(void) {
    if (calendar.open) { panel_close(&calendar); return; }
    struct datetime t = clock_read();
    month_y = t.year; month_m = clamp(t.month, 1, 12);
    panel_open(&calendar, (struct rect){ W - S(308), WORK_H - S(348), S(300), S(340) }, clock_place(), S(12));
}
static void month_step(int by) {
    month_m += by;
    if (month_m < 1) { month_m = 12; month_y--; } else if (month_m > 12) { month_m = 1; month_y++; }
    calendar.dirty = true;
}

/* --- Where a window could go: shown when the pointer rests on its third button --------------- */
static const u8 layout_zone[4][4] = { { Z_LEFT, Z_RIGHT }, { Z_WIDE, Z_THIRD3 }, { Z_THIRD1, Z_THIRD2, Z_THIRD3 }, { Z_TL, Z_TR, Z_BL, Z_BR } };
static int layout_app = -1, layout_hot = -1;
static struct rect layout_cell(int k, int i) {      /* zone i of little screen k */
    struct rect s = { layouts.r.x + S(12) + k * S(84), layouts.r.y + S(12), S(76), S(50) };
    if (!layout_zone[k][i]) return (struct rect){0};
    struct rect z = zone_rect(layout_zone[k][i]);
    return (struct rect){ s.x + z.x * s.w / W + S(1), s.y + z.y * s.h / WORK_H + S(1), z.w * s.w / W - S(1), z.h * s.h / WORK_H - S(1) };
}
static int layout_at(int x, int y) { for (int k = 0; k < 4; k++) for (int i = 0; i < 4; i++) if (inside(grow(layout_cell(k, i), S(1)), x, y)) return k * 4 + i; return -1; }
static void layouts_step(void) {
    static int over = -1;
    static u64 since, away;
    int f = front_window(), now = f >= 0 && !windows[f].app->fixed && windows[f].hover_control == 3 && press_window < 0 && move_window < 0 && !menu.open ? f : -1;
    if (now != over) { over = now; since = ticks; }
    if (now >= 0 && !layouts.open && ticks - since > HZ / 2) {
        struct rect c = control(&windows[f], 2);
        c.x += windows[f].x; c.y += windows[f].y;
        layout_app = f; layout_hot = -1;
        panel_open(&layouts, (struct rect){ clamp(c.x + c.w / 2 - S(174), S(8), W - S(356)), c.y + c.h + S(6), S(348), S(74) }, c, S(10));
    }
    if (now >= 0 || inside(grow(layouts.r, S(10)), mouse_x, mouse_y)) away = ticks;
    if (layouts.open && (ticks - away > HZ / 4 || move_window >= 0 || !windows[layout_app].open)) panel_close(&layouts);
}

/* --- Inside the panels --------------------------------------------------------------------------- */
static void key_hint(int x, int y, const char *what, const char *keys, int a) {
    int w = text_width(SMALL, keys, -1) + S(16);
    d_text(BODY, x, y, what, T.text, a);
    struct rect r = { hints.r.x + hints.r.w - S(24) - w, y - S(3), w, S(24) };
    d_round(r, S(6), T.field, a);
    d_text_mid(SMALL, r, keys, T.text, a);
}
static void draw_panel(struct panel *p, struct rect r, int a) {
    char s[64];
    if (p == &toast) {
        d_text(BODY, r.x + S(20), r.y + (S(40) - text_height(BODY)) / 2, toast_text, T.text, a);
        struct rect b = toast_button();
        d_round(b, S(14), T.text, a * (inside(b, mouse_x, mouse_y) ? 50 : 24) >> 8);
        d_text_mid(BOLD, b, "Undo", accent, a);
        int left = toast_until > ticks ? (int)(toast_until - ticks) * 256 / (6 * HZ) : 0;   /* a ring that empties */
        static const signed char round[24][2] = { {0,-32},{8,-31},{16,-28},{23,-23},{28,-16},{31,-8},{32,0},{31,8},{28,16},{23,23},{16,28},{8,31},{0,32},{-8,31},{-16,28},{-23,23},{-28,16},{-31,8},{-32,0},{-31,-8},{-28,-16},{-23,-23},{-16,-28},{-8,-31} };
        int cx = r.x + r.w - S(20), cy = r.y + S(20);
        for (int i = 0; i < 24; i++) if (i * 256 / 24 < left) {
            int j = (i + 1) % 24;
            d_line(cx + round[i][0] * S(7) / 32, cy + round[i][1] * S(7) / 32, cx + round[j][0] * S(7) / 32, cy + round[j][1] * S(7) / 32, S(2), accent, a);
        }
    } else if (p == &launcher) {
        struct rect field = { r.x + S(12), r.y + S(12), r.w - S(24), S(42) };
        d_round(field, S(8), T.text, a * 22 >> 8); d_edge(field, S(8), accent, a);
        int cx = field.x + S(20), cy = field.y + S(20);
        d_edge((struct rect){ cx - S(7), cy - S(7), S(12), S(12) }, S(6), T.dim, a); d_line(cx + S(4), cy + S(4), cx + S(8), cy + S(8), S(2), T.dim, a);
        int x = d_text(BODY, field.x + S(40), field.y + (field.h - text_height(BODY)) / 2, query_n ? query : "Search apps, files and actions", query_n ? T.text : T.dim, a);
        if (!query_n) x = field.x + S(36);
        d_round((struct rect){ x + S(2), field.y + S(11), S(2), S(20) }, S(1), accent, a);
        if (query_n) for (int i = 0; i < found_n; i++) {
            struct rect row = start_place(i), ic = { row.x + S(8), row.y + S(7), S(26), S(26) };
            struct found *f = &found[i];
            u32 ink = i == picked ? 0xFFFFFF : T.text;
            if (i == picked) d_round(row, S(8), accent, a);
            if (f->kind == R_FILE) d_page((struct rect){ ic.x + S(3), ic.y, S(20), S(26) }, f->title, a);
            else d_image(&icons[f->kind == R_APP ? app_list[f->which]->icon : f->kind == R_RUN ? I_TERMINAL : f->kind == R_WEB ? I_BROWSER : f->kind == R_MATH ? I_NOTES : I_SETTINGS], ic, S(6), a);
            d_text_fit(f->kind == R_MATH ? BOLD : BODY, row.x + S(46), row.y + S(11), row.w - S(160), f->title, ink, a);
            d_text(SMALL, row.x + row.w - S(12) - text_width(SMALL, f->hint, -1), row.y + S(13), f->hint, i == picked ? 0xFFFFFF : T.dim, a * 220 >> 8);
        }
        if (query_n && !found_n) d_text(BODY, r.x + S(24), r.y + ROW_Y + S(8), "Nothing found. Try another word.", T.dim, a);
        if (!query_n) {
            d_text(BOLD, r.x + S(20), r.y + S(66), "Apps", T.text, a);
            for (int i = 0; i < found_n; i++) {
                struct rect c = start_place(i);
                if (i == picked) d_round(c, S(8), T.text, a * 28 >> 8);
                d_image(&icons[app_list[found[i].which]->icon], (struct rect){ c.x + (c.w - S(44)) / 2, c.y + S(10), S(44), S(44) }, S(10), a);
                d_text_mid(BODY, (struct rect){ c.x, c.y + S(60), c.w, S(20) }, found[i].title, T.text, a);
            }
            d_text(BOLD, r.x + S(20), r.y + S(290), "Files", T.text, a);
            if (!recent_n) d_text(BODY, r.x + S(20), r.y + S(322), "Your files will be here", T.dim, a);
            for (int i = 0; i < recent_n; i++) {
                struct rect c = start_place(10 + i);
                if (picked == 10 + i) d_round(c, S(8), T.text, a * 28 >> 8);
                d_page((struct rect){ c.x + S(12), c.y + S(6), S(18), S(24) }, files[recent[i]].name, a);
                d_text_fit(BODY, c.x + S(42), c.y + (c.h - text_height(BODY)) / 2, c.w - S(60), files[recent[i]].name, T.text, a);
            }
        }
        d_fill((struct rect){ r.x, r.y + r.h - S(56), r.w, gfx_scale }, T.text, a * 24 >> 8);
        d_text_fit(SMALL, r.x + S(20), r.y + r.h - S(36), S(180), settings.link_name[0] ? settings.link_name : OS_NAME, T.dim, a);
        for (int i = 20; i < 22; i++) {
            struct rect c = start_place(i);
            d_round(c, S(6), picked == i && i == 21 ? RED : T.text, picked == i ? a * (i == 21 ? 256 : 50) >> 8 : a * 22 >> 8);
            d_text_mid(BODY, c, i == 20 ? "Restart" : "Shut down", picked == i && i == 21 ? 0xFFFFFF : T.text, a);
        }
    } else if (p == &menu) {
        for (int i = 0; i < menu_state.count; i++) {
            struct rect row = { r.x + S(6), r.y + S(6) + i * S(30), r.w - S(12), S(30) };
            if (i == menu_state.hover) d_round(row, S(6), accent, a);
            d_text(BODY, row.x + S(10), row.y + (S(30) - text_height(BODY)) / 2, menu_state.text[i], i == menu_state.hover ? 0xFFFFFF : T.text, a);
        }
    } else if (p == &quick) {
        d_text(BOLD, r.x + S(16), r.y + S(14), "Quick settings", T.text, a);
        for (int i = 0; i < 5; i++) {
            int y = r.y + S(46) + i * S(44);
            d_round((struct rect){ r.x + S(12), y, r.w - S(24), S(38) }, S(8), T.text, a * 16 >> 8);
            d_text(BODY, r.x + S(24), y + S(10), quick_names[i], T.text, a);
            d_toggle(&quick_toggles[i], r.x + r.w - S(24) - S(40), y + S(8), quick_state(i));
        }
        d_text(SMALL, r.x + S(16), r.y + r.h - S(28), "More in Settings", accent, a);
    } else if (p == &hints) {
        d_text(TITLE, r.x + S(24), r.y + S(20), "Shortcuts", T.text, a);
        static const char *const list[][2] = { { "Search anything", "Super, or Ctrl + Space" }, { "Show all windows", "F3, or Super + Tab" }, { "Switch window", "Alt + Tab" },
            { "Put a window left or right", "Super + arrow" }, { "Next desktop", "Ctrl + Alt + arrow" }, { "What you copied before", "Super + V" }, { "Look inside a file", "Space" }, { "Rename a file", "Ctrl + R" }, { "Undo", "Ctrl + Z" } };
        for (int i = 0; i < 9; i++) key_hint(r.x + S(24), r.y + S(60) + i * S(32), list[i][0], list[i][1], a);
    } else if (p == &switcher) {
        int n = 0;
        for (int i = APPS - 1; i >= 0; i--) if (windows[order[i]].open) {
            struct rect ic = { r.x + S(16) + n * S(72), r.y + S(16), S(56), S(56) };
            if (n == 0) d_round(grow(ic, S(8)), S(14), T.text, a * 44 >> 8);
            d_image(&icons[app_list[order[i]]->icon], ic, S(13), a);
            n++;
        }
        int f = front_window();
        if (f >= 0) d_text_mid(BODY, (struct rect){ r.x, r.y + S(80), r.w, S(24) }, app_list[f]->name, T.text, a);
    } else if (p == &peek) {
        struct window *w = &windows[peek_app];
        d_image(&icons[w->app->icon], (struct rect){ r.x + S(10), r.y + S(8), S(18), S(18) }, S(5), a);
        d_text_fit(BODY, r.x + S(36), r.y + S(8), r.w - S(74), w->app->name, T.text, a);
        struct rect c = peek_close();
        bool hot = inside(c, mouse_x, mouse_y);
        d_round(c, S(6), hot ? RED : T.text, hot ? a : a * 20 >> 8);
        int cx = c.x + c.w / 2, cy = c.y + c.h / 2;
        for (int k = -1; k <= 1; k += 2) d_line(cx - S(4), cy - k * S(4), cx + S(4), cy + k * S(4), S(3) / 2, hot ? 0xFFFFFF : T.text, a);
        struct rect box = { r.x + S(10), r.y + S(34), r.w - S(20), r.h - S(44) };
        if (w->c.pixels) {                          /* the window itself, small */
            int tw = box.w, th = w->h * box.w / w->w;
            if (th > box.h) { th = box.h; tw = w->w * box.h / w->h; }
            struct rect t = { box.x + (box.w - tw) / 2, box.y + (box.h - th) / 2, tw, th };
            d_image(&w->c, t, S(6), a); d_edge(t, S(6), T.text, a * 40 >> 8);
        } else d_image(&icons[w->app->icon], (struct rect){ box.x + box.w / 2 - S(28), box.y + box.h / 2 - S(28), S(56), S(56) }, S(13), a);
    } else if (p == &clips) {
        d_text(BOLD, r.x + S(16), r.y + S(14), "Copied before", T.text, a);
        if (!past_n) d_text(BODY, r.x + S(16), r.y + S(50), "Nothing yet. Copy something with Ctrl+C.", T.dim, a);
        for (int i = 0; i < past_n; i++) {
            struct rect row = { r.x + S(8), r.y + S(42) + i * S(38), r.w - S(16), S(36) };
            size_t n = least(past[i].n, sizeof s - 1), k = 0;
            for (; k < n; k++) s[k] = past[i].text[k] < 32 ? ' ' : past[i].text[k];
            s[k] = 0;
            if (i == past_picked) d_round(row, S(8), accent, a);
            d_text_fit(BODY, row.x + S(12), row.y + S(9), row.w - S(24), s, i == past_picked ? 0xFFFFFF : T.text, a);
        }
    } else if (p == &calendar) {
        static const char *const names[12] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
        struct datetime t = clock_read();
        d_text(HUGE, r.x + S(16), r.y + S(8), clock_text, T.text, a);
        ksnprintf(s, sizeof s, "%s %d", names[month_m - 1], month_y);
        d_text(BOLD, r.x + S(16), r.y + S(76), s, T.text, a);
        for (int k = 0; k < 2; k++) {
            struct rect b = { r.x + r.w - S(72) + k * S(30), r.y + S(70), S(28), S(28) };
            if (inside(b, mouse_x, mouse_y)) d_round(b, S(6), T.text, a * 30 >> 8);
            int d = k ? S(3) : -S(3), cx = b.x + S(14), cy = b.y + S(14);
            d_line(cx - d, cy - S(5), cx + d, cy, S(2), T.text, a); d_line(cx + d, cy, cx - d, cy + S(5), S(2), T.text, a);
        }
        d_month((struct rect){ r.x + S(10), r.y + S(104), r.w - S(20), r.h - S(112) }, month_y, month_m, month_y == t.year && month_m == t.month ? t.day : 0, a);
    } else if (p == &layouts) {
        for (int k = 0; k < 4; k++) for (int i = 0; i < 4; i++) {
            struct rect c = layout_cell(k, i);
            if (c.w) d_round(c, S(3), layout_hot == k * 4 + i ? accent : T.text, layout_hot == k * 4 + i ? a : a * 60 >> 8);
        }
    } else if (p == &look) {
        d_page((struct rect){ r.x + S(16), r.y + S(12), S(18), S(24) }, look_name, a);
        d_text_fit(BOLD, r.x + S(44), r.y + S(16), r.w - S(140), look_name, T.text, a);
        ksnprintf(s, sizeof s, "Space to close");
        d_text(SMALL, r.x + r.w - S(16) - text_width(SMALL, s, -1), r.y + S(17), s, T.dim, a);
        struct rect paper = { r.x + S(12), r.y + S(46), r.w - S(24), r.h - S(58) }, old = clip_to(paper);
        d_round(paper, S(8), T.window, a);
        int x = paper.x + S(16), y = paper.y + S(14);
        char line[64];
        for (const char *t = look_text; *t && y < paper.y + paper.h; ) {
            int n = 0;
            while (t[n] && t[n] != '\n' && n < 62 && text_width(BODY, t, n + 1) < paper.w - S(32)) n++;
            memcpy(line, t, n); line[n] = 0;
            d_text(BODY, x, y, line, T.text, a);
            y += S(20); t += n;
            if (*t == '\n') t++;
        }
        unclip(old);
    }
}

/* --- Buttons and switches -------------------------------------------------------------------------- */
void d_button(struct button *b, struct rect r, const char *label, bool strong) {
    b->r = r;
    b->press.kind = PLAYFUL;
    int k = P(b->press);                            /* pushed in: 0.97 of its size */
    struct rect f = { r.x + r.w * k / 512, r.y + r.h * k / 512, r.w - r.w * k / 256, r.h - r.h * k / 256 };
    d_round(f, S(6), strong ? b->hover ? mix(accent, 0xFFFFFF, 30) : accent : b->hover ? T.line : T.field, 256);
    d_text_mid(strong ? BOLD : BODY, f, label, strong ? 0xFFFFFF : T.text, 256);
}
bool button_mouse(struct button *b, enum mouse_kind kind, int x, int y) {
    bool over = kind != M_LEAVE && inside(b->r, x, y), clicked = false;
    b->hover = over;
    if ((kind == M_DOWN || kind == M_DOUBLE) && over) { b->down = true; spring_to(&b->press, 10); }
    if (kind == M_UP) { clicked = b->down && over; b->down = false; spring_to(&b->press, 0); }
    return clicked;
}
void d_toggle(struct toggle *t, int x, int y, bool yes) {
    t->r = (struct rect){ x, y, S(40), S(22) };
    t->knob.kind = SNAPPY;
    if (!t->knob.to && !t->knob.at) spring_set(&t->knob, yes ? 256 : 1);
    if (t->knob.to != (yes ? 256 : 1) * 65536) spring_to(&t->knob, yes ? 256 : 1);
    int k = clamp(P(t->knob), 0, 256);
    d_round(t->r, S(11), mix(T.line, accent, k), 256);
    d_shadow((struct rect){ x + S(2) + S(18) * k / 256, y + S(3), S(18), S(18) }, S(9), S(3), 60);
    d_round((struct rect){ x + S(2) + S(18) * k / 256, y + S(2), S(18), S(18) }, S(9), 0xFFFFFF, 256);
}

/* --- The welcome tour --------------------------------------------------------------------------------- */
u8 tour;
void tour_done(int step) {
    if (tour >> step & 1) return;
    tour |= 1 << step;
    settings.ui_tour = tour;
    windows[A_WELCOME].dirty = true;
    if (tour == (1 << TOUR_STEPS) - 1 && windows[A_WELCOME].open) shell_card(I_WELCOME, "That is all there is to it", "You know your way around now");
}

/* --- Blending to a new look ------------------------------------------------------------------------------ */
static struct canvas ghost;
static size_t ghost_pages;
static struct spring ghost_fade = { .kind = FADE };
void shell_theme_changed(void) {
    if (settings.ui_motion != 2 && canvas_make(&ghost, W, H, &ghost_pages)) {
        memcpy(ghost.pixels, back.pixels, (size_t)W * H * 4);
        spring_set(&ghost_fade, 256); spring_to(&ghost_fade, 0);
    }
    theme_load();
    wallpaper_make(&wall);
    for (int i = 0; i < APPS; i++) windows[i].dirty = true;
    for (int i = 0; i < PANELS; i++) panels[i]->g.valid = false;
    bar_glass.valid = false;
    repair_all();
    settings_save();
}

/* --- Mouse and keys, to whoever they are for ----------------------------------------------------------------- */
static u64 last_click;
static int last_x, last_y, panel_press;
static int window_at(int x, int y) {
    for (int i = APPS - 1; i >= 0; i--) {
        struct window *w = &windows[order[i]];
        if (here(order[i]) && w->top && inside(now_at(w), x, y)) return order[i];
    }
    for (int i = APPS - 1; i >= 0; i--) if (here(order[i]) && inside(grow(now_at(&windows[order[i]]), overview || windows[order[i]].app->fixed ? 0 : S(5)), x, y)) return order[i];
    return -1;
}
static int tile_at(int x, int y) { for (int i = 0; i < APPS; i++) if (windows[i].open && windows[i].tile && inside(now_at(&windows[i]), x, y)) return i; return -1; }
static int edges_at(const struct window *w, int x, int y) {
    if (w->app->fixed || w->full) return 0;
    int e = S(5), c = S(14), m = 0;
    int l = x - w->x, r = w->x + w->w - x, t = y - w->y, b = w->y + w->h - y;
    if (l < e) m |= 1;
    if (r <= e) m |= 2;
    if (t < S(3)) m |= 4;
    if (b <= e) m |= 8;
    if (m & 3 && b < c) m |= 8;
    if (m & 8 && l < c) m |= 1;
    if (m & 8 && r < c) m |= 2;
    return m;
}
/* Two snapped windows side by side share the line between them. */
static int share = -1;
static struct rect share_from;
static void share_start(int app, int edges) {
    struct window *w = &windows[app];
    share = -1;
    if (!w->snapped || !(edges & 3)) return;
    for (int i = 0; i < APPS; i++) {
        struct window *o = &windows[i];
        if (i == app || !here(i) || !o->snapped || o->app->fixed || o->y != w->y || o->h != w->h) continue;
        int gap = edges & 2 ? o->x - w->x - w->w : w->x - o->x - o->w;
        if (gap >= 0 && gap <= S(12)) { share = i; share_from = home(o); }
    }
}
static bool press_panel(int x, int y, bool down) {  /* true: it was for a panel */
    for (int i = PANELS - 1; i >= 0; i--) {
        struct panel *p = panels[i];
        if (!p->open || p == &switcher) continue;
        if (!inside(p->r, x, y)) {
            if (p == &toast) continue;
            if (down) {                             /* some only close; the others let the click through as well */
                panel_close(p); hints_stay = false;
                if (p == &launcher || p == &menu || p == &hints || p == &clips) { panel_press = 1; return true; }
            }
            continue;
        }
        if (down) { panel_press = 1; return true; }
        if (p == &toast && inside(grow(toast_button(), S(4)), x, y)) { files_undo(); panel_close(&toast); }
        if (p == &peek) { if (inside(peek_close(), x, y)) window_close(peek_app); else window_open(peek_app); panel_close(&peek); }
        if (p == &clips) { int k = (y - p->r.y - S(42)) / S(38); if (y >= p->r.y + S(42)) clips_choose(k); }
        if (p == &calendar) { if (y > p->r.y + S(66) && y < p->r.y + S(100) && x > p->r.x + p->r.w - S(74)) month_step(x < p->r.x + p->r.w - S(43) ? -1 : 1); }
        if (p == &layouts) { int k = layout_at(x, y); if (k >= 0) { snap(layout_app, layout_zone[k / 4][k % 4]); panel_close(&layouts); } }
        if (p == &launcher) { int k = start_at(x, y); if (k >= 0) { picked = k; choose(); } }
        if (p == &menu) { int k = (y - p->r.y - S(6)) / S(30); panel_close(p); if (k >= 0 && k < menu_state.count && menu_state.chosen) menu_state.chosen(k); }
        if (p == &quick) {
            int k = (y - p->r.y - S(46)) / S(44);
            if (y >= p->r.y + S(46) && k < 5) quick_press(k); else if (k >= 5) { panel_close(p); window_open(A_SETTINGS); }
        }
        return true;
    }
    return false;
}
static int press_widget = -1, press_tile = -1, menu_widget;
static u8 desk_what[8];
static void desk_menu(int item) {
    int k = desk_what[item];
    if (k == 0) notes_new(); else if (k == 1) set_overview(true); else if (k == 2) window_open(A_SETTINGS); else if (k == 3) window_open(A_MONITOR);
    else widget_add(k - 4);
}
static void widget_menu(int item) { if (item) widget_remove(menu_widget); else widget_resize(menu_widget); }
static void mouse_down(int x, int y, bool right, bool super) {
    for (int i = 0; i < 4; i++) {
        struct card *c = &cards[i];
        if (c->used && inside((struct rect){ P(c->x), P(c->y), CARD_W, CARD_H }, x, y)) { c->held = true; c->grab = x - P(c->x); return; }
    }
    if (press_panel(x, y, true)) return;
    if (y >= WORK_H) {
        panel_press = 1;
        dock_hover = bar_at(x, y);                  /* now, not at the last picture: a quick click must not miss */
        panel_close(&peek);
        if (right) {
            if (dock_hover >= 0 && dock_hover < APPS) jump_list(dock_hover, x, y);
            else { static const char *const items[] = { "Show all windows", "Monitor", "Settings" }; desk_what[0] = 1; desk_what[1] = 3; desk_what[2] = 2; shell_menu(x, y, items, 3, desk_menu); }
            return;
        }
        if (dock_hover == ON_START) launch();
        else if (dock_hover == ON_CLOCK) calendar_open();
        else if (dock_hover >= ON_SPACE) space_go(dock_hover - ON_SPACE);
        else if (dock_hover == ON_QUICK) {
            if (quick.open) panel_close(&quick); else panel_open(&quick, (struct rect){ W - S(268), WORK_H - S(314), S(260), S(306) }, quick_button(), S(12));
        } else if (dock_hover >= 0 && dock_hover < APPS) {
            if (windows[dock_hover].open && !windows[dock_hover].minimized && front_window() == dock_hover) minimize(dock_hover);
            else window_open(dock_hover);
        }
        return;
    }
    if ((press_tile = tile_at(x, y)) >= 0) { grab_x = x - P(windows[press_tile].sx); grab_y = y - P(windows[press_tile].sy); last_x = x; last_y = y; return; }
    int app = window_at(x, y);
    if (overview) { panel_press = 1; set_overview(false); if (app >= 0) raise(app); return; }
    int desk = -1, desk_was = desk_picked;
    for (int i = 0; i < 2 && app < 0; i++) if (inside(desk_cell(i), x, y)) desk = i;
    desk_picked = desk;
    if (desk != desk_was) for (int i = 0; i < 2; i++) repair(desk_cell(i), true);
    bool twice = ticks - last_click < HZ * 2 / 5 && x - last_x < S(6) && last_x - x < S(6) && y - last_y < S(6) && last_y - y < S(6);
    last_click = twice ? 0 : ticks; last_x = x; last_y = y;
    if (app < 0) {
        panel_press = 1;
        if (desk >= 0 && twice) window_open(desk_app[desk]);
        int g = desk < 0 ? widget_at(x, y) : -1;
        if (right && g >= 0) { const char *items[] = { widget_large(g) ? "Make it smaller" : "Make it bigger", "Remove" }; menu_widget = g; shell_menu(x, y, items, 2, widget_menu); }
        else if (right) {
            static const char *const adds[WIDGETS] = { "Add a clock", "Add a to-do list", "Add a system meter", "Add a calendar" };
            const char *items[8] = { "New note", "Show all windows" };
            int n = 2;
            desk_what[0] = 0; desk_what[1] = 1;
            for (int i = 0; i < WIDGETS; i++) if (!widget_rect(i).w) { desk_what[n] = 4 + i; items[n++] = adds[i]; }
            desk_what[n] = 2; items[n++] = "Settings";
            shell_menu(x, y, items, n, desk_menu);
        } else if (g >= 0) { press_widget = g; widget_press(g, x, y); }
        return;
    }
    struct window *w = &windows[app];
    if (app != front_window()) raise(app);
    int ix = x - w->x, iy = y - w->y;
    for (int i = 0; i < 3 && !right; i++) if (inside(grow(control(w, i), S(2)), ix, iy)) { w->press_control = i + 1; w->dirty = true; press_window = app; return; }
    if (right && iy < TITLE_H) { title_list(app, x, y); return; }
    int edges = super || right ? 0 : edges_at(w, x, y);
    if (edges) { size_window = app; size_edges = edges; grab_x = x; grab_y = y; size_from = home(w); share_start(app, edges); if (share < 0) w->snapped = w->full = false; return; }
    if ((iy < TITLE_H || super) && !right) {
        if (twice) { if (w->snapped) unsnap(app); else snap(app, Z_FULL); return; }
        /* Catch it wherever it is right now, even in the middle of moving. */
        move_window = app; grab_x = x - P(w->sx); grab_y = y - P(w->sy); speed_x = speed_y = 0; last_zone = Z_NONE;
        return;
    }
    press_window = app;
    if (w->app->mouse) w->app->mouse(w, right ? M_RIGHT : twice ? M_DOUBLE : M_DOWN, ix, iy - TITLE_H);
}
static void mouse_up(int x, int y) {
    for (int i = 0; i < 4; i++) if (cards[i].held) {
        struct card *c = &cards[i];
        c->held = false;
        if (P(c->x) > W - CARD_W + S(40) || speed_x > S(400)) { c->until = 0; spring_to(&c->x, W + S(20)); } else spring_to(&c->x, W - CARD_W - S(12));
        return;
    }
    if (carry.held) { drop_files(); press_window = -1; return; }
    if (panel_press && press_widget < 0) { panel_press = 0; press_panel(x, y, false); return; }
    panel_press = 0;
    if (press_widget >= 0) { press_widget = -1; widget_drop(); return; }
    if (press_tile >= 0) {
        struct window *w = &windows[press_tile];
        int app = press_tile;
        press_tile = -1;
        if (x - last_x < S(5) && last_x - x < S(5) && y - last_y < S(5) && last_y - y < S(5)) { tile(app, false); return; }
        w->sx.v = clamp(speed_x, -S(3000), S(3000)) * 65536; w->sy.v = clamp(speed_y, -S(3000), S(3000)) * 65536;
        go(w, tile_place(w, x + speed_x / 6 < W / 2, y + speed_y / 6 < WORK_H / 2), SNAPPY);     /* thrown to a corner */
        return;
    }
    if (size_window >= 0) { size_window = share = -1; shell_save(); return; }
    if (move_window >= 0) {
        struct window *w = &windows[move_window];
        int z = zone_at(x, y), app = move_window;
        move_window = -1;
        spring_to(&zone.fade, 0);
        if (z) { snap(app, z); return; }
        w->sx.v = clamp(speed_x, -S(3000), S(3000)) * 65536; w->sy.v = clamp(speed_y, -S(3000), S(3000)) * 65536;    /* thrown: it keeps its speed */
        w->x = clamp(P(w->sx) + speed_x / 12, S(80) - w->w, W - S(80)); w->y = clamp(P(w->sy) + speed_y / 12, 0, WORK_H - S(40));
        go(w, home(w), SNAPPY);
        shell_save();
        return;
    }
    if (press_window >= 0) {
        struct window *w = &windows[press_window];
        int app = press_window, c = w->press_control;
        press_window = -1;
        if (c) {
            w->press_control = 0; w->dirty = true;
            if (!inside(grow(control(w, c - 1), S(4)), x - w->x, y - w->y)) return;
            if (c == 1) window_close(app); else if (c == 2) minimize(app); else if (w->snapped) unsnap(app); else snap(app, Z_FULL);
        } else if (w->app->mouse) w->app->mouse(w, M_UP, x - w->x, y - w->y - TITLE_H);
    }
}
static void mouse_moves(int x, int y) {
    static int was_x, was_y, over = -1;
    if (frame_us) {                                 /* speed of the hand, smoothed */
        int vx = clamp((long)(x - was_x) * 1000000 / most(frame_us, 1000), -20000, 20000), vy = clamp((long)(y - was_y) * 1000000 / most(frame_us, 1000), -20000, 20000);
        speed_x = (speed_x * 2 + vx) / 3; speed_y = (speed_y * 2 + vy) / 3;
    }
    if (x == was_x && y == was_y) return;
    was_x = x; was_y = y;
    for (int i = 0; i < 4; i++) if (cards[i].held) { spring_set(&cards[i].x, most(x - cards[i].grab, W - CARD_W - S(12) - S(8))); repair(grow(cards[i].shown, S(20)), false); return; }
    if (carry.held) {
        spring_set(&carry.x, x - carry.dx); spring_set(&carry.y, y - carry.dy);
        int want = over_trash() ? 40 : 0;
        if (trash_swell.to != want * 65536) spring_to(&trash_swell, want);
        return;
    }
    if (press_widget >= 0) { widget_drag(x, y); return; }
    if (press_tile >= 0) { spring_set(&windows[press_tile].sx, x - grab_x); spring_set(&windows[press_tile].sy, y - grab_y); repair(windows[press_tile].shown, true); windows[press_tile].dirty = true; return; }
    if (move_window >= 0) {
        struct window *w = &windows[move_window];
        if (w->snapped) {                           /* pulled loose: it gets its old size back under the hand */
            int f = grab_x * 256 / w->w;
            w->snapped = w->full = false; w->w = w->before.w; w->h = w->before.h;
            grab_x = w->w * f / 256;
            spring_to(&w->sw, w->w); spring_to(&w->sh, w->h);
            w->dirty = true;
            repair(bar_rect(), true);
        }
        int nx = x - grab_x, ny = most(y - grab_y, 0), near = S(12);
        if (nx < near && nx > -near) nx = 0;        /* edges pull a little */
        if (nx + w->w > W - near && nx + w->w < W + near) nx = W - w->w;
        for (int i = 0; i < APPS; i++) {
            struct window *o = &windows[i];
            if (i == move_window || !here(i) || ny > o->y + o->h || o->y > ny + w->h) continue;
            int d = o->x + o->w + S(8) - nx, e = o->x - S(8) - w->w - nx;
            if (d < near && d > -near) nx += d; else if (e < near && e > -near) nx += e;
        }
        w->x = nx; w->y = ny;
        spring_set(&w->sx, nx); spring_set(&w->sy, ny);
        repair(w->shown, true);
        int z = zone_at(x, y);
        if (z != last_zone) {                       /* show where it would go, growing out of the edge */
            last_zone = z;
            zone.x.kind = zone.y.kind = zone.w.kind = zone.h.kind = SNAPPY; zone.fade.kind = FADE;
            if (z) {
                struct rect r = zone_rect(z);
                if (P(zone.fade) == 0) { spring_set(&zone.x, x); spring_set(&zone.y, y); spring_set(&zone.w, S(8)); spring_set(&zone.h, S(8)); }
                spring_to(&zone.x, r.x); spring_to(&zone.y, r.y); spring_to(&zone.w, r.w); spring_to(&zone.h, r.h);
            }
            spring_to(&zone.fade, z ? 256 : 0);
        }
        return;
    }
    if (size_window >= 0) {
        struct window *w = &windows[size_window];
        int dx = x - grab_x, dy = y - grab_y;
        struct rect r = size_from;
        if (size_edges & 2) r.w = most(r.w + dx, min_w(w));
        if (size_edges & 8) r.h = most(r.h + dy, min_h(w));
        if (size_edges & 1) { int n = most(r.w - dx, min_w(w)); r.x += r.w - n; r.w = n; }
        if (size_edges & 4) { int n = most(r.h - dy, min_h(w)); r.y += r.h - n; r.h = n; }
        if (share >= 0) {
            struct window *o = &windows[share];
            struct rect n = share_from;
            r.y = size_from.y; r.h = size_from.h;
            if (size_edges & 2) { r.w = least(r.w, n.x + n.w - S(8) - min_w(o) - r.x); n.w += n.x - (r.x + r.w + S(8)); n.x = r.x + r.w + S(8); }
            else { int left = most(r.x, n.x + min_w(o) + S(8)); r.w += r.x - left; r.x = left; n.w = r.x - S(8) - n.x; }
            repair(o->shown, true);
            o->x = n.x; o->w = n.w; spring_set(&o->sx, n.x); spring_set(&o->sw, n.w); o->dirty = true;
        }
        repair(w->shown, true);
        w->x = r.x; w->y = r.y; w->w = r.w; w->h = r.h;
        spring_set(&w->sx, r.x); spring_set(&w->sy, r.y); spring_set(&w->sw, r.w); spring_set(&w->sh, r.h);
        w->dirty = true;
        return;
    }
    if (menu.open) {
        int k = inside(menu.r, x, y) ? (y - menu.r.y - S(6)) / S(30) : -1;
        if (k != menu_state.hover) { menu_state.hover = k; menu.dirty = true; }
        return;
    }
    if (launcher.open) {
        int k = start_at(x, y);
        if (k != picked && (k >= 0 || !query_n)) { picked = k; launcher.dirty = true; }
        return;
    }
    if (toast.open) toast.dirty = true;
    if (peek.open) peek.dirty = true;
    if (calendar.open) calendar.dirty = true;
    if (clips.open) { int k = (y - clips.r.y - S(42)) / S(38); if (inside(clips.r, x, y) && y >= clips.r.y + S(42) && k < past_n && k != past_picked) { past_picked = k; clips.dirty = true; } return; }
    if (layouts.open) { int k = layout_at(x, y); if (k != layout_hot) { layout_hot = k; layouts.dirty = true; } }
    int app = press_window >= 0 ? press_window : overview || y >= WORK_H ? -1 : window_at(x, y);
    if (over >= 0 && over != app) {
        struct window *w = &windows[over];
        if (w->hover_control) { w->hover_control = 0; w->dirty = true; }
        if (w->app->mouse && w->open) w->app->mouse(w, M_LEAVE, 0, 0);
    }
    over = app;
    if (app < 0) return;
    struct window *w = &windows[app];
    int hot = 0;
    for (int i = 0; i < 3; i++) if (inside(grow(control(w, i), S(2)), x - w->x, y - w->y)) hot = i + 1;
    if (hot != w->hover_control) { w->hover_control = hot; w->dirty = true; }
    if (w->app->mouse) w->app->mouse(w, M_MOVE, x - w->x, y - w->y - TITLE_H);
}
static void take_events(void) {
    static u64 alt_since;
    while (events_out != events_in) {
        int type = events[events_out % 64].type, a = events[events_out % 64].a, b = events[events_out % 64].b, c = events[events_out % 64].c;
        events_out++;
        int f = front_window();
        switch (type) {
        case E_BUTTON:
            mouse_moves(a, b);
            if (c & 4) mouse_down(a, b, c & 2, c & 8); else if (c & 1) mouse_up(a, b); else panel_press = 0;
            break;
        case E_LAUNCH: launch(); break;
        case E_OVERVIEW: set_overview(!overview); break;
        case E_SWITCH: {                            /* at once; the panel appears only if Alt is held on */
            int next = -1;                          /* first the one used before this, then on through all of them */
            if (!alt_since) { for (int i = APPS - 2; i >= 0 && next < 0; i--) if (windows[order[i]].open) next = order[i]; alt_since = ticks; }
            else for (int i = 0; i < APPS - 1 && next < 0; i++) if (windows[order[i]].open) next = order[i];
            if (next >= 0) window_open(next);
            switcher.dirty = true;
            break;
        }
        case E_SWITCH_END: alt_since = 0; panel_close(&switcher); break;
        case E_SPACE: space_go(space + a); break;
        case E_CLIPS: clips_open(); break;
        case E_HINTS_END: if (!hints_stay) show_hints(false); break;
        case E_SNAP: if (f >= 0) { if (a == K_LEFT) snap(f, Z_LEFT); else if (a == K_RIGHT) snap(f, Z_RIGHT); else if (a == K_UP) snap(f, Z_FULL); else if (windows[f].snapped) unsnap(f); else minimize(f); } break;
        case E_CHAR:
            if (hints.open && hints_stay) { hints_stay = false; show_hints(false); break; }
            if (launcher.open) { launcher_key(a); break; }
            if (menu.open) { panel_close(&menu); break; }
            if (look.open) { if (a == ' ' || a == 27) panel_close(&look); break; }
            if (clips.open) {
                if (a == KEY_DOWN || a == KEY_UP) { if (past_n) past_picked = (past_picked + (a == KEY_DOWN ? 1 : past_n - 1)) % past_n; clips.dirty = true; }
                else if (a == '\n') clips_choose(past_picked); else panel_close(&clips);
                break;
            }
            if (calendar.open) { if (a == KEY_LEFT || a == KEY_RIGHT) month_step(a == KEY_LEFT ? -1 : 1); else panel_close(&calendar); break; }
            if (quick.open && a == 27) { panel_close(&quick); break; }
            if (overview) { set_overview(false); if (a > 32 && a < 127) { launch(); launcher_key(a); } break; }     /* typing looks for it */
            if (a == CTRL('z') && f != A_TERMINAL && f != A_NOTES) { files_undo(); break; }
            if (f >= 0 && windows[f].app->key) windows[f].app->key(&windows[f], a); else key_deliver(a);
            break;
        }
    }
    u64 l = lock();
    int turned = wheel;
    wheel = 0;
    unlock(l);
    peek_step(); layouts_step(); clips_step();
    if (settings_wait && ticks > settings_wait) { settings_wait = 0; spring_to(&settings_flash, 0); }
    if (turned) { int app = window_at(mouse_x, mouse_y); if (app >= 0 && windows[app].app->wheel) windows[app].app->wheel(&windows[app], turned); }
    mouse_moves(mouse_x, mouse_y);
    if (alt_since && ticks - alt_since > HZ / 8 && !switcher.open) {
        int n = 0;
        for (int i = 0; i < APPS; i++) n += windows[i].open;
        struct rect r = { (W - n * S(72) - S(16)) / 2, (H - S(112)) / 2, n * S(72) + S(16), S(112) };
        if (n) panel_open(&switcher, r, grow(r, -S(12)), S(20));
    }
    if (super_down && !super_used && ticks - super_since > HZ) { super_used = true; hints_stay = false; show_hints(true); }
}

/* --- Things that happen on their own ----------------------------------------------------------------------------- */
static void every_second(void) {
    static u64 last;
    static u32 files_seen, clips_seen;
    static bool first = true;
    if (!first && ticks - last < HZ) return;
    last = ticks;
    char s[48], d[16];
    struct datetime t = clock_read();
    static const char *const months[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    ksnprintf(s, sizeof s, "%d:%02d %s", (t.hour + 11) % 12 + 1, t.minute, t.hour < 12 ? "AM" : "PM");
    ksnprintf(d, sizeof d, "%s %d, %d", months[clamp(t.month, 1, 12) - 1], t.day, t.year);
    if (strcmp(s, clock_text)) { strlcpy(clock_text, s, sizeof clock_text); strlcpy(date_text, d, sizeof date_text); repair(bar_rect(), false); }
    struct link_peer now[4];
    int n = least(link_peers(now, 4), 4);
    for (int i = 0; i < n; i++) {
        bool known = false;
        for (int k = 0; k < peer_count; k++) known |= !strcmp(peers[k].name, now[i].name);
        if (!known) { ksnprintf(s, sizeof s, "Linked with %s", now[i].name); shell_card(I_WELCOME, s, "Drag a file off the right edge to send it"); }
    }
    for (int k = 0; k < peer_count; k++) {
        bool still = false;
        for (int i = 0; i < n; i++) still |= !strcmp(peers[k].name, now[i].name);
        if (!still) { ksnprintf(s, sizeof s, "%s left", peers[k].name); shell_card(I_WELCOME, s, "It will link again by itself"); }
    }
    if (n != peer_count) repair(bar_rect(), false);
    memcpy(peers, now, sizeof peers);
    peer_count = n;
    if (!first && link_files_received != files_seen) shell_card(I_FILES, link_last_file, "Arrived from another computer");
    if (!first && link_clips_received != clips_seen) shell_card(I_NOTES, "Copied from another computer", "Paste it here with Ctrl+V");
    files_seen = link_files_received; clips_seen = link_clips_received;
    monitor_sample();
    static int band = -1;
    int part_now = t.hour < 6 || t.hour >= 21 ? 0 : t.hour < 11 ? 1 : t.hour < 17 ? 2 : 3;
    if (band >= 0 && band != part_now && !first) shell_theme_changed();
    band = part_now;
    first = false;
}

/* --- One frame ------------------------------------------------------------------------------------------------------ */
static bool moved(struct rect *shown, struct rect now, bool changed, bool under) {
    if (!changed && !memcmp(shown, &now, sizeof now)) return false;
    repair(*shown, under);
    repair(now, under);
    *shown = now;
    return true;
}
static void look_again(struct glass *g, struct rect r) {        /* does this glass need a new picture behind it? */
    bool need = !g->valid || memcmp(&g->r, &r, sizeof r);
    for (int i = 0; i < damaged && !need; i++) need = damage[i].under && touch(damage[i].r, r);
    if (!need || damaged >= MAX_DAMAGE) return;
    g->valid = false; g->r = r;
    damage[damaged].r = cut(r); damage[damaged].under = false; damage[damaged++].g = g;
}
static void compose(struct rect r, struct glass *g) {
    on = &back;
    back.left = r.x; back.top = r.y; back.right = r.x + r.w; back.bottom = r.y + r.h;
    draw_windows();
    if (g) glass_capture(g, g->r);
    int z = P(zone.fade);
    if (z > 0) {
        struct rect q = { P(zone.x), P(zone.y), P(zone.w), P(zone.h) };
        d_round(q, S(12), accent, z * 60 >> 8); d_edge(q, S(12), accent, z * 200 >> 8);
    }
    draw_bar();
    for (int i = 0; i < PANELS; i++) {
        struct panel *p = panels[i];
        int a = clamp(P(p->fade), 0, 256);
        struct rect q = panel_rect(p);
        if (!a || !visible(grow(q, SHADOW))) continue;
        d_shadow((struct rect){ q.x, q.y + S(6), q.w, q.h }, least(p->radius, least(q.w, q.h) / 2), S(24), a * 110 >> 8);
        d_glass(blur_on ? &p->g : NULL, q, p->radius, T.glass, settings.ui_light ? 170 : 165, a);
        d_edge(q, p->radius, 0xFFFFFF, a * (settings.ui_light ? 130 : 34) >> 8);
        struct rect old = clip_to(q);
        draw_panel(p, (struct rect){ p->r.x, p->r.y, p->r.w, p->r.h }, a);
        unclip(old);
    }
    draw_cards();
    if (carry.on) {
        struct rect q = carry_rect();
        int a = clamp(P(carry.fade), 0, 256);
        if (carry.held) d_shadow((struct rect){ q.x, q.y + S(8), q.w, q.h }, S(6), S(16), 100);
        if (carry.count > 1) d_page((struct rect){ q.x + S(5), q.y + S(4), q.w, q.h }, carry.name, a);
        d_page(q, carry.name, a);
        if (carry.count > 1) {
            char s[8]; ksnprintf(s, sizeof s, "%d", carry.count);
            struct rect b = { q.x + q.w - S(8), q.y - S(8), S(20), S(20) };
            d_round(b, S(10), RED, a); d_text_mid(SMALL, b, s, 0xFFFFFF, a);
        }
    }
    if (mouse_seen) d_pointer(mouse_x, mouse_y);
}
u32 screen_changes;                                 /* goes up whenever anything on screen is new, the pointer too */
static void show(struct rect r, int blend) {
    screen_changes++;
    for (int y = r.y; y < r.y + r.h; y++) {
        u32 *from = back.pixels + (size_t)y * back.pitch + r.x, *to = gfx_screen.pixels + (size_t)y * gfx_screen.pitch + r.x;
        if (blend <= 0 && !gfx_screen.swapped) { memcpy(to, from, r.w * 4); continue; }
        const u32 *g = blend > 0 ? ghost.pixels + (size_t)y * W + r.x : NULL;
        for (int i = 0; i < r.w; i++) {
            u32 v = g ? mix(from[i], g[i], blend) : from[i];
            to[i] = gfx_screen.swapped ? (v & 0xFF00) | (v >> 16 & 0xFF) | (v & 0xFF) << 16 : v;
        }
    }
}
static struct rect pointer_shown;
static void widget_changed(struct rect r) { repair(r, true); }
static bool frame(void) {
    bool busy = widgets_step(widget_changed), slid = spring_step(&camera);
    for (int i = 0; i < APPS; i++) {
        struct window *w = &windows[i];
        bool m = spring_step(&w->sx) | spring_step(&w->sy) | spring_step(&w->sw) | spring_step(&w->sh) | spring_step(&w->fade);
        if (!window_seen(w)) { if (w->shown.w) { repair(w->shown, true); w->shown = (struct rect){0}; if (!w->open) canvas_free(&w->c, &w->pages); } continue; }
        if (w->open && w->app->tick && w->app->tick(w)) { w->dirty = true; busy = true; }
        bool d = w->dirty || !w->c.pixels;
        if (d) { render_window(i); if (peek.open && peek_app == i) peek.dirty = true; }
        moved(&w->shown, grow(now_at(w), SHADOW), m | d | slid, true);
        busy |= m | slid;
    }
    bool z = spring_step(&zone.x) | spring_step(&zone.y) | spring_step(&zone.w) | spring_step(&zone.h) | spring_step(&zone.fade);
    if (z) { moved(&zone.shown, (struct rect){ P(zone.x), P(zone.y), P(zone.w), P(zone.h) }, true, false); busy = true; }
    bool d = dock_moved();
    dock_layout();
    if (d | bar_dirty) { repair(bar_rect(), false); moved(&tip_shown, tip_rect(), true, false); busy |= d; bar_dirty = false; }
    static int in_trash;
    if (in_trash != files_count(2)) { in_trash = files_count(2); repair(grow(desk_cell(1), S(8)), true); }
    if (toast.open) { if (ticks >= toast_until) panel_close(&toast); else { static u64 t; if (ticks - t >= HZ / 10) { t = ticks; toast.dirty = true; } } }
    for (int i = 0; i < PANELS; i++) {
        struct panel *p = panels[i];
        bool m = spring_step(&p->grown) | spring_step(&p->fade) | spring_step(&p->h);
        if (p == &quick) for (int k = 0; k < 5; k++) m |= spring_step(&quick_toggles[k].knob);
        bool seen = P(p->fade) > 0 || p->fade.to > 0;
        if (seen || p->shown.w) moved(&p->shown, seen ? grow(panel_rect(p), SHADOW) : (struct rect){0}, m | p->dirty, false);
        p->dirty = false;
        busy |= m;
    }
    int row = 0;
    for (int i = 0; i < 4; i++) {
        struct card *c = &cards[i];
        if (!c->used) continue;
        if (!c->held && ticks >= c->until && c->x.to != (W + S(20)) * 65536) spring_to(&c->x, W + S(20));
        spring_to(&c->y, card_y(row++));
        bool m = spring_step(&c->x) | spring_step(&c->y);
        if (P(c->x) >= W + S(8) && c->x.to > W * 65536) { repair(c->shown, false); c->used = false; c->shown = (struct rect){0}; continue; }
        moved(&c->shown, grow((struct rect){ P(c->x), P(c->y), CARD_W, CARD_H }, S(20)), m, false);
        busy |= m;
    }
    if (carry.on) {
        bool m = spring_step(&carry.x) | spring_step(&carry.y) | spring_step(&carry.big) | spring_step(&carry.fade);
        moved(&carry.shown, grow(carry_rect(), S(28)), m, false);
        busy |= m;
        if (!carry.held && !m) { carry.on = false; repair(carry.shown, false); carry.shown = (struct rect){0}; if (carry.fade.to) files_drop_back(); }
    }
    if (mouse_seen) moved(&pointer_shown, (struct rect){ mouse_x - S(1), mouse_y - S(1), S(14), S(20) }, false, false);
    int blend = 0;
    if (ghost.pixels) {
        if (spring_step(&ghost_fade)) { blend = clamp(P(ghost_fade), 0, 256); repair_all(); busy = true; }
        else { canvas_free(&ghost, &ghost_pages); repair_all(); }
    }
    if (!damaged) return busy;
    if (blur_on) {
        look_again(&bar_glass, bar_rect());
        for (int i = 0; i < PANELS; i++) if (P(panels[i]->fade) > 0 || panels[i]->open) look_again(&panels[i]->g, panels[i]->r);
    }
    for (int i = 0; i < damaged; i++) if (damage[i].g) compose(damage[i].r, damage[i].g);
    for (int i = 0; i < damaged; i++) if (!damage[i].g) compose(damage[i].r, NULL);
    for (int i = 0; i < damaged; i++) if (desktop_on) show(damage[i].r, blend);
    damaged = 0;
    return busy;
}
u32 frames_drawn, frame_worst_us;                   /* for the tests, as are these two */
volatile u8 test_redraw, test_keys_to_shell;
static u8 cell_dirty;
static void cell_changed(int row, int col) { (void)row; (void)col; cell_dirty = 1; }

static void desktop_task(int unused) {
    (void)unused;
    now_us();
    theme_load(); icons_make(); pointer_make(); wallpaper_make(&wall);
    dock_layout();
    every_second();
    dock_layout();
    memcpy(back.pixels, wall.pixels, (size_t)W * H * 4);
    /* A slow computer gets the same desktop without the expensive part. */
    on = &back;
    u64 before = now_us();
    glass_capture(&launcher.g, (struct rect){ W / 4, H / 4, W / 2, H / 2 });
    launcher.g.valid = false;
    if (settings.ui_blur) blur_on = settings.ui_blur == 2; else blur_on = now_us() - before < 40000;
    if (settings.ui_motion != 2 && canvas_make(&ghost, W, H, &ghost_pages)) {       /* fade in from what was there */
        for (int i = 0; i < W * H; i++) ghost.pixels[i] = palette[BLACK];
        on = &ghost;
        draw_logo(W / 2, H / 2, 0xFFFFFF);
        spring_set(&ghost_fade, 256); spring_to(&ghost_fade, 0);
    }
    tour = settings.ui_tour;
    static bool again;
    if (!again) {                                   /* what was open last time comes back */
        again = true;
        int mask = settings.ui_used ? settings.ui_open : 1 << A_WELCOME;
        u8 where[APPS];
        memcpy(where, settings.ui_where, 7); where[7] = settings.ui_where2;
        for (int i = 0; i < APPS; i++) if (mask >> i & 1) { window_open(i); windows[i].space = where[i] % SPACES; }
        settings.ui_open = mask;
    } else for (int i = 0; i < APPS; i++) windows[i].dirty = true;
    bar_dirty = true;
    repair_all();
    u64 t = now_us();
    while (desktop_on) {
        u64 n = now_us();
        motion_tick(n - t > 1000000 ? 1000000 : (u32)(n - t));
        t = n;
        if (cell_dirty) { cell_dirty = 0; windows[A_TERMINAL].dirty = true; }
        take_events();
        every_second();
        if (test_redraw) { test_redraw = 0; repair_all(); }
        bool busy = frame();
        u32 took = (u32)(now_us() - t);
        if (busy) frames_drawn++;
        if (busy && took > frame_worst_us) frame_worst_us = took;
        task_sleep(busy ? 1 : 2);
    }
    running = false;
}
static void let_go(void) { gfx_cell_hook = NULL; canvas_free(&back, &back_pages); canvas_free(&wall, &wall_pages); canvas_free(&ghost, &ghost_pages); }
static const char *start(void) {
    if (!gfx_on) return "this computer has only a text screen";
    if (running) return NULL;
    W = gfx_screen.width; H = gfx_screen.height;
    if (!canvas_make(&back, W, H, &back_pages) || !canvas_make(&wall, W, H, &wall_pages)) { let_go(); return "not enough memory"; }
    struct mem_stats m = memory_stats();             /* the screen fits, but so must icons and at least one window */
    if (m.total - m.used < (u64)W * H * 4 + (1u << 20)) { let_go(); return "not enough memory"; }
    if (!mouse_seen) { mouse_x = W / 2; mouse_y = H / 2; }
    widgets_load(W, WORK_H);
    for (int i = 0; i < APPS; i++) if (!windows[i].app) { windows[i].app = app_list[i]; order[i] = i; }
    gfx_cell_hook = cell_changed;
    bar_glass.valid = false;
    desktop_on = running = true;
    if (task_spawn_protected("desktop", desktop_task, 0) > 0) return NULL;
    desktop_on = running = false;
    let_go();
    return "too many tasks";
}
void desktop_start(void) { start(); }               /* if it cannot, the text stays full-screen */
static void cmd_desktop(char *a) {
    if (!strcmp(a, "on")) { const char *e = start(); if (e) error("desktop", e); }
    else if (!strcmp(a, "off")) {
        if (!running) return;
        desktop_on = false;
        while (running) task_sleep(1);
        let_go();
        for (int i = 0; i < APPS; i++) canvas_free(&windows[i].c, &windows[i].pages);
        gfx_show_text();
    } else error("desktop", "say desktop on, or desktop off");
}
LOCAL_COMMAND(desktop, "desktop on|off", "windows, or text only (lighter)", cmd_desktop);
