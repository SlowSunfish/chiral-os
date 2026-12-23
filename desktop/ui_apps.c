/* The small apps: Terminal, Monitor, Settings and Welcome. */
#include "ui.h"

/* --- Terminal: the text screen, in a window ------------------------------------ */
static void draw_terminal(struct window *w, struct rect r) {
    (void)w;
    d_fill(r, palette[BLACK], 256);
    for (int row = 0; row < ROWS; row++) for (int c = 0; c < COLS; c++) gfx_cell(on, r.x + (r.w - COLS * FONT_W) / 2, r.y, row, c);
}
const struct app app_terminal = { "Terminal", I_TERMINAL, 640, 400, true, NULL, draw_terminal, NULL, NULL, NULL, NULL, NULL };

/* --- Monitor --------------------------------------------------------------------- */
#define SAMPLES 60
static u8 cpu_past[SAMPLES], mem_past[SAMPLES];
static struct spring cpu_now = { .kind = SNAPPY };
void monitor_sample(void) {
    static u64 last, last_idle;
    u64 idle = tasks[1].cpu_ticks, span = ticks - last;
    int busy = last && span && idle - last_idle <= span ? (int)(100 - (idle - last_idle) * 100 / span) : 0;
    last = ticks; last_idle = idle;
    struct mem_stats m = memory_stats();
    memmove(cpu_past, cpu_past + 1, SAMPLES - 1); memmove(mem_past, mem_past + 1, SAMPLES - 1);
    cpu_past[SAMPLES - 1] = busy; mem_past[SAMPLES - 1] = m.used * 100 / m.total;
    spring_to(&cpu_now, busy);
    if (windows[A_MONITOR].open) window_changed(A_MONITOR);
}
void monitor_now(int *cpu, int *memory) { *cpu = cpu_past[SAMPLES - 1]; *memory = mem_past[SAMPLES - 1]; }
static void graph(struct rect r, const char *title, const char *value, const u8 *past, u32 color) {
    d_round(r, S(8), T.card, 256);
    d_text(SMALL, r.x + S(12), r.y + S(10), title, T.dim, 256);
    d_text(TITLE, r.x + S(12), r.y + S(26), value, T.text, 256);
    int x0 = r.x + S(12), w = r.w - S(24), y0 = r.y + r.h - S(12), h = r.h - S(68);
    d_fill((struct rect){ x0, y0, w, gfx_scale }, T.line, 256);
    for (int i = 1; i < SAMPLES; i++) {
        int xa = x0 + (i - 1) * w / (SAMPLES - 1), xb = x0 + i * w / (SAMPLES - 1), ya = y0 - past[i - 1] * h / 100, yb = y0 - past[i] * h / 100;
        for (int x = xa; x < xb; x++) { int y = part_of(ya, yb, x - xa, xb - xa); d_fill((struct rect){ x, y, 1, y0 - y }, color, 44); }
        d_line(xa, ya, xb, yb, S(2), color, 256);
    }
}
static void draw_monitor(struct window *w, struct rect r) {
    (void)w;
    char s[48];
    int half = (r.w - S(48)) / 2, top = r.y + S(16);
    ksnprintf(s, sizeof s, "%d%%", clamp(P(cpu_now), 0, 100));
    graph((struct rect){ r.x + S(16), top, half, S(136) }, "Processor", s, cpu_past, accent);
    struct mem_stats m = memory_stats();
    ksnprintf(s, sizeof s, "%lu.%lu MB", m.used >> 20, (m.used >> 10 & 1023) * 10 / 1024);
    graph((struct rect){ r.x + S(32) + half, top, half, S(136) }, "Memory", s, mem_past, GREEN);
    int y = top + S(152);
    d_text(BOLD, r.x + S(16), y, "Running now", T.text, 256);
    ksnprintf(s, sizeof s, "On for %lu h %lu min", ticks / HZ / 3600, ticks / HZ / 60 % 60);
    d_text(SMALL, r.x + r.w - S(16) - text_width(SMALL, s, -1), y + S(2), s, T.dim, 256);
    y += S(26);
    for (int i = 0; i < MAX_TASKS && y < r.y + r.h - S(24); i++) {
        struct task t = tasks[i];
        if (i == 1 || (t.state != T_READY && t.state != T_SLEEPING)) continue;
        d_round((struct rect){ r.x + S(16), y + S(5), S(6), S(6) }, S(3), GREEN, 256);
        d_text(BODY, r.x + S(32), y, t.name, T.text, 256);
        ksnprintf(s, sizeof s, "%lu.%02lu s", t.cpu_ticks / HZ, t.cpu_ticks % HZ);
        d_text(SMALL, r.x + r.w - S(16) - text_width(SMALL, s, -1), y + S(2), s, T.dim, 256);
        y += S(24);
    }
}
static bool tick_monitor(struct window *w) { (void)w; return spring_step(&cpu_now); }
const struct app app_monitor = { "Monitor", I_MONITOR, 480, 340, false, NULL, draw_monitor, NULL, NULL, NULL, tick_monitor, NULL };

/* --- Settings: everything happens at once, there is no Save ------------------------- */
struct choice { struct rect r; int count; struct spring x; };
static struct choice motion_choice, speed_choice, side_choice;
static struct toggle glass_toggle, link_toggle, contrast_toggle;
static struct rect theme_card[2], swatch[5], tour_link;
static int theme_hover = -1;
static void d_choice(struct choice *c, struct rect r, const char *const *names, int count, int now) {
    int w = r.w / count;
    c->r = r; c->count = count; c->x.kind = PLAYFUL;
    if (!c->x.to && !c->x.at) spring_set(&c->x, now * w + 1);
    if (c->x.to != (now * w + 1) * 65536) spring_to(&c->x, now * w + 1);
    d_round(r, S(8), T.field, 256);
    struct rect k = { r.x + P(c->x) + S(1), r.y + S(2), w - S(4), r.h - S(4) };
    d_shadow((struct rect){ k.x, k.y + S(1), k.w, k.h }, S(6), S(3), 50);
    d_round(k, S(6), settings.ui_light ? 0xFFFFFF : T.line, 256);
    for (int i = 0; i < count; i++) d_text_mid(BODY, (struct rect){ r.x + i * w, r.y, w, r.h }, names[i], i == now ? T.text : T.dim, 256);
}
static int choice_at(const struct choice *c, int x, int y) { return inside(c->r, x, y) ? clamp((x - c->r.x) / (c->r.w / c->count), 0, c->count - 1) : -1; }
static int row_n;
int settings_row = -1;                              /* found by search: this row lights up */
struct spring settings_flash = { .kind = FADE };
static void row(struct rect r, int y, const char *what, const char *more) {
    if (y - r.y < S(130)) row_n = 0;
    if (row_n++ == settings_row && P(settings_flash) > 0) d_round((struct rect){ r.x + S(12), y - S(4), r.w - S(24), S(44) }, S(8), accent, clamp(P(settings_flash), 0, 256) * 110 >> 8);
    d_text(BODY, r.x + S(24), y + S(6), what, T.text, 256);
    if (more) d_text(SMALL, r.x + S(24), y + S(24), more, T.dim, 256);
}
static void draw_settings(struct window *w, struct rect r) {
    (void)w;
    static const char *const motions[] = { "Full", "Reduced", "Off" }, *const speeds[] = { "0.5x", "1x", "1.5x" }, *const sides[] = { "Left", "Right" };
    static const u8 speed_place[3] = { 1, 0, 2 };
    char s[64];
    int y = r.y + S(16), right = r.x + r.w - S(24);
    for (int i = 0; i < 2; i++) {                   /* light and dark, as little pictures of themselves */
        bool light = i == 0, now = settings.ui_light == light;
        struct rect c = { r.x + S(24) + i * S(116), y, S(104), S(66) };
        d_round(c, S(8), light ? RGB(0xC9, 0xD6, 0xF5) : RGB(0x1B, 0x1E, 0x45), 256);
        d_round((struct rect){ c.x + S(16), c.y + S(14), S(72), S(40) }, S(5), light ? 0xFFFFFF : RGB(0x25, 0x29, 0x36), 256);
        d_round((struct rect){ c.x + S(24), c.y + S(24), S(38), S(4) }, S(2), light ? RGB(0xB8, 0xC0, 0xD0) : RGB(0x5A, 0x63, 0x7A), 256);
        d_round((struct rect){ c.x + S(24), c.y + S(34), S(26), S(4) }, S(2), accent, 256);
        if (now) { d_edge((struct rect){ c.x - S(3), c.y - S(3), c.w + S(6), c.h + S(6) }, S(10), accent, 256); d_edge((struct rect){ c.x - S(2), c.y - S(2), c.w + S(4), c.h + S(4) }, S(9), accent, 256); }
        else if (theme_hover == i) d_edge((struct rect){ c.x - S(3), c.y - S(3), c.w + S(6), c.h + S(6) }, S(10), T.dim, 150);
        d_text_mid(SMALL, (struct rect){ c.x, c.y + c.h + S(4), c.w, S(20) }, light ? "Light" : "Dark", now ? T.text : T.dim, 256);
        theme_card[i] = (struct rect){ c.x - r.x, c.y - r.y, c.w, c.h + S(24) };
    }
    d_text(SMALL, right - S(148), y + S(4), "Color", T.dim, 256);
    for (int i = 0; i < 5; i++) {
        struct rect c = { right - S(148) + i * S(30), y + S(26), S(22), S(22) };
        d_round(c, S(11), accents[i], 256);
        if (settings.ui_accent % 5 == i) d_round((struct rect){ c.x + S(7), c.y + S(7), S(8), S(8) }, S(4), 0xFFFFFF, 256);
        swatch[i] = (struct rect){ c.x - r.x, c.y - r.y, c.w, c.h };
    }
    y += S(108);
    #define AT(c) (c).r.x -= r.x, (c).r.y -= r.y
    row(r, y, "Motion", "Reduced uses quick fades"); d_choice(&motion_choice, (struct rect){ right - S(210), y + S(4), S(210), S(30) }, motions, 3, settings.ui_motion % 3); AT(motion_choice);
    y += S(50);
    row(r, y, "Speed of motion", NULL); d_choice(&speed_choice, (struct rect){ right - S(210), y, S(210), S(30) }, speeds, 3, speed_place[settings.ui_speed % 3]); AT(speed_choice);
    y += S(42);
    row(r, y, "Window buttons", "Whichever side you are used to"); d_choice(&side_choice, (struct rect){ right - S(140), y + S(4), S(140), S(30) }, sides, 2, !settings.ui_left); AT(side_choice);
    y += S(50);
    row(r, y, "Frosted glass", "Turn off on a slow computer"); d_toggle(&glass_toggle, right - S(40), y + S(8), shell_blur()); AT(glass_toggle);
    y += S(50);
    row(r, y, "High contrast", "Pure black and white, stronger lines"); d_toggle(&contrast_toggle, right - S(40), y + S(8), settings.ui_contrast); AT(contrast_toggle);
    y += S(50);
    struct link_peer p;
    int n = link_peers(&p, 1);
    if (link_is_on()) ksnprintf(s, sizeof s, n ? "%s, linked with %s" : "%s, linked with nobody yet", settings.link_name, p.name);
    else strlcpy(s, settings.has_key ? "Work together with your other computers" : "First type 'link key' in the terminal", sizeof s);
    row(r, y, "Chiral Link", s); d_toggle(&link_toggle, right - S(40), y + S(8), link_is_on()); AT(link_toggle);
    y += S(54);
    d_fill((struct rect){ r.x + S(24), y, r.w - S(48), gfx_scale }, T.line, 256);
    ksnprintf(s, sizeof s, "%s %s for %s", OS_NAME, OS_VERSION, ARCH_NAME);
    d_text(SMALL, r.x + S(24), y + S(12), s, T.dim, 256);
    int tw = text_width(SMALL, "Show the tour again", -1);
    d_text(SMALL, right - tw, y + S(12), "Show the tour again", accent, 256);
    tour_link = (struct rect){ right - tw - r.x, y + S(8) - r.y, tw, S(20) };
}
static void mouse_settings(struct window *w, enum mouse_kind kind, int x, int y) {
    int h = -1;
    for (int i = 0; i < 2; i++) if (inside(theme_card[i], x, y)) h = i;
    if (h != theme_hover) { theme_hover = h; w->dirty = true; }
    if (kind != M_DOWN && kind != M_DOUBLE) return;
    if (h >= 0 && settings.ui_light != (h == 0)) { shell_quick(0); return; }
    for (int i = 0; i < 5; i++) if (inside(swatch[i], x, y) && settings.ui_accent % 5 != i) { settings.ui_accent = i; shell_theme_changed(); return; }
    static const u8 speed_at[3] = { 1, 0, 2 };
    int k;
    if ((k = choice_at(&motion_choice, x, y)) >= 0) settings.ui_motion = k;
    if ((k = choice_at(&speed_choice, x, y)) >= 0) settings.ui_speed = speed_at[k];
    if ((k = choice_at(&side_choice, x, y)) >= 0) { settings.ui_left = k == 0; for (int i = 0; i < APPS; i++) windows[i].dirty = true; }
    if (inside(glass_toggle.r, x, y)) { shell_quick(3); return; }
    if (inside(link_toggle.r, x, y)) { shell_quick(1); return; }
    if (inside(contrast_toggle.r, x, y)) { settings.ui_contrast = !settings.ui_contrast; shell_theme_changed(); return; }
    if (inside(tour_link, x, y)) { settings.ui_tour = tour = 0; window_open(A_WELCOME); }
    w->dirty = true;
    settings_save();
}
static bool tick_settings(struct window *w) {
    (void)w;
    return spring_step(&motion_choice.x) | spring_step(&speed_choice.x) | spring_step(&side_choice.x) | spring_step(&glass_toggle.knob) | spring_step(&link_toggle.knob) | spring_step(&contrast_toggle.knob) | spring_step(&settings_flash);
}
const struct app app_settings = { "Settings", I_SETTINGS, 480, 480, true, NULL, draw_settings, mouse_settings, NULL, NULL, tick_settings, NULL };

/* --- Welcome: four things to do, not to read ------------------------------------------ */
static struct button welcome_button;
static struct spring ticks_done[TOUR_STEPS];
static void draw_welcome(struct window *w, struct rect r) {
    (void)w;
    static const char *const steps[TOUR_STEPS][2] = {
        { "Find anything", "Click the start button, or press Ctrl + Space, and type" },
        { "Put a window in its place", "Drag this one by its title to the left edge" },
        { "Change your mind", "Delete a file in Files, then press Undo" },
        { "Make it yours", "Switch between dark and light in Settings" } };
    d_image(&icons[I_WELCOME], (struct rect){ r.x + (r.w - S(56)) / 2, r.y + S(20), S(56), S(56) }, S(13), 256);
    d_text_mid(TITLE, (struct rect){ r.x, r.y + S(84), r.w, S(28) }, "Welcome to Chiral OS", T.text, 256);
    d_text_mid(BODY, (struct rect){ r.x, r.y + S(112), r.w, S(22) }, "Try these four things. That is the whole tour.", T.dim, 256);
    for (int i = 0; i < TOUR_STEPS; i++) {
        struct rect c = { r.x + S(32), r.y + S(148) + i * S(56), r.w - S(64), S(48) };
        bool done = tour >> i & 1;
        d_round(c, S(8), T.card, 256);
        int k = clamp(P(ticks_done[i]), 0, 300), cx = c.x + S(24), cy = c.y + S(24);
        d_edge((struct rect){ cx - S(10), cy - S(10), S(20), S(20) }, S(10), T.dim, 150);
        if (k) {
            int s = S(10) * k / 256;
            d_round((struct rect){ cx - s, cy - s, 2 * s, 2 * s }, s, GREEN, 256);
            d_line(cx - S(4), cy, cx - S(1), cy + S(3), S(2), 0xFFFFFF, least(k, 256)); d_line(cx - S(1), cy + S(3), cx + S(5), cy - S(4), S(2), 0xFFFFFF, least(k, 256));
        }
        d_text(BOLD, c.x + S(48), c.y + S(6), steps[i][0], done ? T.dim : T.text, 256);
        d_text(SMALL, c.x + S(48), c.y + S(26), steps[i][1], T.dim, 256);
    }
    struct rect b = { (r.w - S(140)) / 2, S(382), S(140), S(32) };
    d_button(&welcome_button, (struct rect){ b.x + r.x, b.y + r.y, b.w, b.h }, tour == (1 << TOUR_STEPS) - 1 ? "Done" : "Skip the tour", tour == (1 << TOUR_STEPS) - 1);
    welcome_button.r = b;
}
static void mouse_welcome(struct window *w, enum mouse_kind kind, int x, int y) {
    bool hot = welcome_button.hover, held = welcome_button.down;
    if (button_mouse(&welcome_button, kind, x, y)) window_close(A_WELCOME);
    if (hot != welcome_button.hover || held != welcome_button.down) w->dirty = true;
}
static bool tick_welcome(struct window *w) {
    (void)w;
    bool again = spring_step(&welcome_button.press);
    for (int i = 0; i < TOUR_STEPS; i++) {
        ticks_done[i].kind = PLAYFUL;
        int want = tour >> i & 1 ? 256 : 0;
        if (ticks_done[i].to != want * 65536) spring_to(&ticks_done[i], want);
        again |= spring_step(&ticks_done[i]);
    }
    return again;
}
const struct app app_welcome = { "Welcome", I_WELCOME, 480, 430, true, NULL, draw_welcome, mouse_welcome, NULL, NULL, tick_welcome, NULL };
