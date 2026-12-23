/* The desktop: windows, a mouse pointer and a taskbar. Like every app it can be
 * left out (see APPS in the Makefile), and the text then fills the screen.
 *
 * HOW IT DRAWS. Everything is first put together in memory and then copied to
 * the screen, so nothing flickers. We only ever redraw the parts that changed:
 * each change marks a rectangle as damaged, and a frame repairs those, from the
 * wallpaper up to the pointer. When nothing changes, nothing is drawn. */
#include "../kernel/gfx.h"

#define S(n) ((n) * gfx_scale)
#define TITLE S(26)
#define BAR   S(32)
#define INK    RGB(0xDD, 0xE3, 0xEE)
#define DIM    RGB(0x7C, 0x88, 0x9E)
#define PANEL  RGB(0x1B, 0x20, 0x2E)
#define RAISED RGB(0x2A, 0x31, 0x45)
#define EDGE   RGB(0x3A, 0x44, 0x5E)
#define ACCENT RGB(0x5F, 0xE6, 0xF2)

struct rect { int x, y, w, h; };
static struct canvas back;
static size_t back_pages;
static volatile bool on, running;

/* --- Damage --------------------------------------------------------------- */
#define MAX_DAMAGE 24
static struct rect damage[MAX_DAMAGE];
static int damaged;
static u8 cell_from[ROWS], cell_to[ROWS];       /* changed columns in each row of text */

static void repair(int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > back.width) w = back.width - x;
    if (y + h > back.height) h = back.height - y;
    if (w <= 0 || h <= 0) return;
    if (damaged < MAX_DAMAGE) { damage[damaged++] = (struct rect){ x, y, w, h }; return; }
    struct rect *r = &damage[MAX_DAMAGE - 1];           /* full: grow the last one */
    int right = r->x + r->w > x + w ? r->x + r->w : x + w, bottom = r->y + r->h > y + h ? r->y + r->h : y + h;
    if (x < r->x) r->x = x;
    if (y < r->y) r->y = y;
    r->w = right - r->x; r->h = bottom - r->y;
}
static void cell_changed(int row, int col) {            /* may be called by any task */
    u64 f = lock();
    if (cell_to[row] == 0) { cell_from[row] = col; cell_to[row] = col + 1; }
    else { if (col < cell_from[row]) cell_from[row] = col; if (col >= cell_to[row]) cell_to[row] = col + 1; }
    unlock(f);
}

/* --- The mouse ------------------------------------------------------------- */
static int mouse_x, mouse_y;
static bool mouse_down, mouse_used;
static struct { int x, y; bool down; } clicks[16];
static u32 clicks_in, clicks_out;

static void mouse_event(int x, int y, bool down) {      /* [interrupts off] */
    mouse_used = true;
    mouse_x = x < 0 ? 0 : x >= gfx_screen.width ? gfx_screen.width - 1 : x;
    mouse_y = y < 0 ? 0 : y >= gfx_screen.height ? gfx_screen.height - 1 : y;
    if (down == mouse_down) return;
    mouse_down = down;
    if (clicks_in - clicks_out == 16) return;
    clicks[clicks_in % 16].x = mouse_x; clicks[clicks_in % 16].y = mouse_y; clicks[clicks_in % 16].down = down;
    clicks_in++;
}
void pointer_moved(int dx, int dy, bool down) { u64 f = lock(); if (on) mouse_event(mouse_x + dx, mouse_y + dy, down); unlock(f); }
void pointer_at(int x, int y, bool down) {              /* 0 to 32767 across the screen */
    u64 f = lock();
    if (on) mouse_event(x * gfx_screen.width / 32768, y * gfx_screen.height / 32768, down);
    unlock(f);
}
static const char *const arrow[] = {                    /* # edge, . inside */
    "#", "##", "#.#", "#..#", "#...#", "#....#", "#.....#", "#......#", "#.......#", "#........#",
    "#.....#####", "#..#..#", "#.# #..#", "##  #..#", "#    #..#", "     #..#", "      ##" };
#define ARROW_W 12
#define ARROW_H 17
static void draw_pointer(int x, int y) {
    for (int r = 0; r < ARROW_H; r++)
        for (int c = 0; arrow[r][c]; c++)
            if (arrow[r][c] != ' ') gfx_fill(&back, x + S(c), y + S(r), S(1), S(1), arrow[r][c] == '#' ? 0 : 0xFFFFFF);
}

/* --- Wallpaper: a molecule and its mirror image ---------------------------- */
#define ART_W 300
#define ART_H 200
static u32 *art;                                        /* color, and how solid (0-255) in the top byte */
static size_t art_pages;
static int art_x, art_y;

static u32 mix(u32 a, u32 b, int part) {                /* part of b, out of 256 */
    u32 v = 0;
    for (int s = 0; s < 24; s += 8) v |= ((a >> s & 255) * (256 - part) + (b >> s & 255) * part) >> 8 << s;
    return v;
}
/* Everything is drawn 16 samples to a pixel, for smooth edges. */
static void art_line(int x1, int y1, int x2, int y2, int width, u32 color) {
    long dx = (x2 - x1) * 4, dy = (y2 - y1) * 4, length2 = dx * dx + dy * dy, w = width * 2;
    for (int y = 0; y < ART_H * gfx_scale; y++) for (int x = 0; x < ART_W * gfx_scale; x++) {
        int hits = 0;
        for (int i = 0; i < 16; i++) {
            long px = (x * 4 + i % 4) - x1 * 4, py = (y * 4 + i / 4) - y1 * 4, along = px * dx + py * dy, off = px * dy - py * dx;
            hits += along >= 0 && along <= length2 && off * off <= w * w * length2;
        }
        if (hits) art[y * ART_W * gfx_scale + x] = color | (u32)(hits * 255 / 16) << 24;
    }
}
static void art_ball(int cx, int cy, int radius, u32 color) {
    for (int y = cy - radius; y <= cy + radius; y++) for (int x = cx - radius; x <= cx + radius; x++) {
        int hits = 0;
        for (int i = 0; i < 16; i++) {
            long px = (x - cx) * 4 + i % 4 - 2, py = (y - cy) * 4 + i / 4 - 2;
            hits += px * px + py * py <= (long)radius * radius * 16;
        }
        if (!hits) continue;
        long lx = x - cx + radius / 3, ly = y - cy + radius / 3, away = (lx * lx + ly * ly) * 200 / (radius * radius);
        u32 *p = &art[y * ART_W * gfx_scale + x], shade = mix(mix(color, 0xFFFFFF, 90), mix(color, 0, 150), away > 256 ? 256 : away);
        if (hits == 16 || !(*p >> 24)) *p = shade | (u32)(hits * 255 / 16) << 24;
        else *p = mix(*p, shade, hits * 16) | 0xFF000000;
    }
}
static void draw_art(void) {
    for (int side = -1; side <= 1; side += 2) {         /* the second is the first, mirrored */
        #define X(n) (S(ART_W) / 2 + side * S(n))
        art_line(X(78), S(100), X(78), S(34), S(6), DIM);
        art_line(X(78), S(100), X(30), S(132), S(6), DIM);
        art_line(X(78), S(100), X(98), S(160), S(6), DIM);
        art_line(X(78), S(100), X(126), S(112), S(6), DIM);
        art_ball(X(78), S(34), S(17), RGB(0xE5, 0x5A, 0x6E));
        art_ball(X(126), S(112), S(13), RGB(0x55, 0xC9, 0x8C));
        art_ball(X(78), S(100), S(23), RGB(0x55, 0x60, 0x78));
        art_ball(X(30), S(132), S(15), RGB(0x4F, 0x7D, 0xF0));
        art_ball(X(98), S(160), S(20), RGB(0xE9, 0xB9, 0x4C));
    }
    for (int y = S(10); y < S(190); y++) if (y / S(6) % 2)      /* the mirror */
        for (int i = 0; i < gfx_scale; i++) art[y * S(ART_W) + S(ART_W) / 2 + i] = ACCENT | 0x90000000;
}
static void draw_wallpaper(void) {
    int left = art_x, top = art_y;
    for (int y = back.top; y < back.bottom; y++) {
        u32 color = mix(RGB(0x16, 0x1D, 0x33), RGB(0x0B, 0x0D, 0x16), y * 256 / back.height);
        gfx_fill(&back, back.left, y, back.right - back.left, 1, color);
        if (!art || y < top || y >= top + S(ART_H)) continue;
        for (int x = back.left > left ? back.left : left; x < back.right && x < left + S(ART_W); x++) {
            u32 v = art[(y - top) * S(ART_W) + x - left];
            if (v >> 24) back.pixels[(size_t)y * back.pitch + x] = mix(color, v, (v >> 24) * 3 / 4);
        }
    }
}

/* --- What is inside the windows -------------------------------------------- */
static char notice[48];                                 /* a short message in the taskbar */
static u64 notice_until;
static void tell(const char *s) { strlcpy(notice, s, sizeof notice); notice_until = ticks + 3 * HZ; repair(0, back.height - BAR, back.width, BAR); }

static void draw_terminal(int x, int y) {
    int r1 = (back.top - y) / FONT_H, r2 = (back.bottom - y - 1) / FONT_H, c1 = (back.left - x) / FONT_W, c2 = (back.right - x - 1) / FONT_W;
    for (int r = r1 < 0 ? 0 : r1; r <= r2 && r < ROWS; r++)
        for (int c = c1 < 0 ? 0 : c1; c <= c2 && c < COLS; c++) gfx_cell(&back, x, y, r, c);
}

#define FILE_ROWS 12
static int file_page;
static int file_at(int place) {                         /* the file shown there, or -1 */
    for (int i = 0; i < MAX_FILES; i++) if (files[i].used && !place--) return i;
    return -1;
}
static bool is_driver(const char *name) { size_t n = strlen(name); return n > 4 && !strcmp(name + n - 4, ".drv"); }
static void draw_files(int x, int y) {
    int count = 0;
    for (int i = 0; i < MAX_FILES; i++) count += files[i].used != 0;
    if (file_page * FILE_ROWS >= count) file_page = 0;
    char s[48];
    for (int row = 0; row < FILE_ROWS; row++) {
        int i = file_at(file_page * FILE_ROWS + row), top = y + S(8) + row * S(22);
        if (i < 0) break;
        char name[MAX_NAME];
        strlcpy(name, files[i].name, MAX_NAME);
        gfx_text(&back, x + S(12), top + S(3), name, is_driver(name) ? DIM : INK, NO_PAPER);
        ksnprintf(s, sizeof s, "%6u", files[i].size);
        gfx_text(&back, x + S(330) - 7 * FONT_W, top + S(3), s, DIM, NO_PAPER);
    }
    int foot = y + S(8 + 22 * FILE_ROWS + 5);
    if (count > FILE_ROWS) ksnprintf(s, sizeof s, "Page %d of %d - click for more", file_page + 1, (count + FILE_ROWS - 1) / FILE_ROWS);
    else strlcpy(s, count ? "Click a file to edit it" : "No files yet", sizeof s);
    gfx_text(&back, x + S(12), foot, s, DIM, NO_PAPER);
}
static void click_files(int x, int y) {
    (void)x;
    int row = (y - S(8)) / S(22);
    if (y >= S(8 + 22 * FILE_ROWS)) { file_page++; return; }
    int i = y < S(8) ? -1 : file_at(file_page * FILE_ROWS + row);
    if (i < 0) return;
    if (is_driver(files[i].name)) { tell("That is a driver, not a text"); return; }
    char command[48];
    ksnprintf(command, sizeof command, "edit %s", files[i].name);
    tell(shell_submit(command) ? "Opening it in the terminal" : "The terminal is busy: finish there first");
}

static int cpu_busy;                                    /* percent, over the last second */
static void meter(int x, int y, const char *label, int percent, const char *text) {
    gfx_text(&back, x, y, label, DIM, NO_PAPER);
    gfx_fill(&back, x + S(72), y + S(3), S(120), S(10), RAISED);
    gfx_fill(&back, x + S(72), y + S(3), S(120) * percent / 100, S(10), ACCENT);
    gfx_text(&back, x + S(202), y, text, INK, NO_PAPER);
}
static void draw_system(int x, int y) {
    struct mem_stats m = memory_stats();
    char s[48];
    x += S(12); y += S(10);
    ksnprintf(s, sizeof s, "%d%%", cpu_busy);
    meter(x, y, "CPU", cpu_busy, s);
    ksnprintf(s, sizeof s, "%lu of %lu MB", m.used >> 20, m.total >> 20);
    meter(x, y + S(22), "Memory", (int)(m.used * 100 / m.total), s);
    ksnprintf(s, sizeof s, "%-9s%lu h %lu min", "On for", ticks / HZ / 3600, ticks / HZ / 60 % 60);
    gfx_text(&back, x, y + S(44), s, INK, NO_PAPER);
    ksnprintf(s, sizeof s, "%-9s%d running", "Tasks", task_count());
    gfx_text(&back, x, y + S(66), s, INK, NO_PAPER);
    ksnprintf(s, sizeof s, "%-9s%s", "Files", fs_on_disk() ? "saved on disk" : "in memory only");
    gfx_text(&back, x, y + S(88), s, INK, NO_PAPER);
    struct link_peer p[3];
    int n = link_peers(p, 3);
    gfx_text(&back, x, y + S(110), n ? "Linked" : "Linked   with nobody", INK, NO_PAPER);
    for (int i = 0; i < n && i < 3; i++) {
        ksnprintf(s, sizeof s, "%s (%s)", p[i].name, p[i].arch);
        gfx_text(&back, x + 9 * FONT_W, y + S(110 + 20 * i), s, ACCENT, NO_PAPER);
    }
}

/* --- Windows --------------------------------------------------------------- */
static struct window {
    const char *title;
    void (*draw)(int x, int y);                         /* draw the inside, with its corner there */
    void (*click)(int x, int y);
    int x, y, w, h;                                     /* of the inside; the title is above it */
    bool open, live;                                    /* live: redraw every second */
} windows[] = {
    { "Terminal", draw_terminal, NULL,        0, 0, 0, 0, true, false },
    { "Files",    draw_files,    click_files, 0, 0, 0, 0, false, true },
    { "System",   draw_system,   NULL,        0, 0, 0, 0, false, true },
};
#define WINDOWS (int)(sizeof windows / sizeof *windows)
static int order[WINDOWS] = { 2, 1, 0 };                /* back to front */
static int dragging = -1, drag_x, drag_y;

static struct rect outside(const struct window *w) { return (struct rect){ w->x - S(1), w->y - TITLE, w->w + S(2), w->h + TITLE + S(1) }; }
static void repair_window(const struct window *w) { struct rect r = outside(w); repair(r.x, r.y, r.w, r.h); }
static void repair_bar(void) { repair(0, back.height - BAR, back.width, BAR); }
static int front(void) { for (int i = WINDOWS - 1; i >= 0; i--) if (windows[order[i]].open) return order[i]; return -1; }

static void bring_to_front(int which) {
    int i = 0, old = front();
    while (order[i] != which) i++;
    for (; i < WINDOWS - 1; i++) order[i] = order[i + 1];
    order[WINDOWS - 1] = which;
    if (old >= 0) repair_window(&windows[old]);         /* its title changes color */
    repair_window(&windows[which]);
    repair_bar();
}
static void open_window(int which, bool open) {
    windows[which].open = open;
    if (open) bring_to_front(which);
    else { repair_window(&windows[which]); if (front() >= 0) repair_window(&windows[front()]); repair_bar(); }
}
static void draw_window(int which) {
    struct window *w = &windows[which];
    struct rect r = outside(w);
    if (r.x >= back.right || r.y >= back.bottom || r.x + r.w <= back.left || r.y + r.h <= back.top) return;
    bool first = which == front();
    gfx_fill(&back, r.x, r.y, r.w, r.h, EDGE);
    gfx_fill(&back, w->x, r.y + S(1), w->w, TITLE - S(1), first ? RAISED : PANEL);
    if (first) gfx_fill(&back, w->x, r.y, w->w, S(2), ACCENT);
    gfx_text(&back, w->x + S(10), r.y + S(6), w->title, first ? INK : DIM, NO_PAPER);
    gfx_char(&back, w->x + w->w - S(18), r.y + S(5), 'x', first ? INK : DIM, NO_PAPER);

    struct canvas all = back;                           /* the inside may not draw outside itself */
    if (w->x > back.left) back.left = w->x;
    if (w->y > back.top) back.top = w->y;
    if (w->x + w->w < back.right) back.right = w->x + w->w;
    if (w->y + w->h < back.bottom) back.bottom = w->y + w->h;
    if (back.left < back.right && back.top < back.bottom) {
        gfx_fill(&back, w->x, w->y, w->w, w->h, PANEL);
        w->draw(w->x, w->y);
    }
    back = all;
}

/* --- Taskbar --------------------------------------------------------------- */
static char clock_text[24];
#define BUTTON_X(i) S(100 + (i) * 92)
static void draw_bar(void) {
    int y = back.height - BAR;
    if (back.bottom <= y) return;
    gfx_fill(&back, 0, y, back.width, BAR, PANEL);
    gfx_fill(&back, 0, y, back.width, S(1), EDGE);
    gfx_text(&back, S(14), y + S(8), "CHIRAL", ACCENT, NO_PAPER);
    for (int i = 0; i < WINDOWS; i++) {
        if (windows[i].open) gfx_fill(&back, BUTTON_X(i), y + S(4), S(86), BAR - S(7), RAISED);
        if (i == front()) gfx_fill(&back, BUTTON_X(i), back.height - S(3), S(86), S(2), ACCENT);
        gfx_text(&back, BUTTON_X(i) + (S(86) - (int)strlen(windows[i].title) * FONT_W) / 2, y + S(8), windows[i].title, windows[i].open ? INK : DIM, NO_PAPER);
    }
    if (ticks < notice_until) gfx_text(&back, BUTTON_X(WINDOWS) + S(12), y + S(8), notice, INK, NO_PAPER);
    gfx_text(&back, back.width - S(14) - (int)strlen(clock_text) * FONT_W, y + S(8), clock_text, INK, PANEL);
}

/* --- One frame ------------------------------------------------------------- */
static void show(const struct rect *r) {                /* copy it to the real screen */
    for (int y = r->y; y < r->y + r->h; y++) {
        u32 *from = back.pixels + (size_t)y * back.pitch + r->x, *to = gfx_screen.pixels + (size_t)y * gfx_screen.pitch + r->x;
        if (!gfx_screen.swapped) memcpy(to, from, r->w * 4);
        else for (int i = 0; i < r->w; i++) to[i] = (from[i] & 0xFF00) | (from[i] >> 16 & 0xFF) | (from[i] & 0xFF) << 16;
    }
}
static bool frame(void) {
    static int shown_x = -1, shown_y;
    u64 f = lock();
    int px = mouse_x, py = mouse_y;
    bool pointer = mouse_used;
    unlock(f);
    if (pointer && (px != shown_x || py != shown_y)) {
        if (shown_x >= 0) repair(shown_x, shown_y, S(ARROW_W), S(ARROW_H));
        repair(px, py, S(ARROW_W), S(ARROW_H));
        shown_x = px; shown_y = py;
    }
    for (int r = 0; r < ROWS; r++) {
        f = lock();
        int from = cell_from[r], to = cell_to[r];
        cell_to[r] = 0;
        unlock(f);
        if (to && windows[0].open) repair(windows[0].x + from * FONT_W, windows[0].y + r * FONT_H, (to - from) * FONT_W, FONT_H);
    }
    if (!damaged) return false;
    for (int i = 0; i < damaged; i++) {
        struct rect r = damage[i];
        gfx_clip(&back, r.x, r.y, r.w, r.h);
        draw_wallpaper();
        for (int w = 0; w < WINDOWS; w++) if (windows[order[w]].open) draw_window(order[w]);
        draw_bar();
        if (pointer) draw_pointer(px, py);
        if (on) show(&r);
    }
    damaged = 0;
    return true;
}

static void press(int x, int y) {
    if (y >= back.height - BAR) {
        for (int i = 0; i < WINDOWS; i++) {
            if (x < BUTTON_X(i) || x >= BUTTON_X(i) + S(86)) continue;
            open_window(i, !windows[i].open || i != front());   /* the one in front closes; others come forward */
        }
        return;
    }
    for (int i = WINDOWS - 1; i >= 0; i--) {
        int which = order[i];
        struct window *w = &windows[which];
        struct rect r = outside(w);
        if (!w->open || x < r.x || y < r.y || x >= r.x + r.w || y >= r.y + r.h) continue;
        if (which != front()) bring_to_front(which);
        if (y >= w->y) { if (w->click) { w->click(x - w->x, y - w->y); repair_window(w); } }
        else if (x >= w->x + w->w - S(26)) open_window(which, false);
        else { dragging = which; drag_x = x - w->x; drag_y = y - w->y; }
        return;
    }
}
static void drag(int x, int y) {
    struct window *w = &windows[dragging];
    x -= drag_x; y -= drag_y;
    if (y < TITLE) y = TITLE;                           /* never lose the title: it is the handle */
    if (y > back.height - BAR) y = back.height - BAR;
    if (x < S(60) - w->w) x = S(60) - w->w;
    if (x > back.width - S(60)) x = back.width - S(60);
    if (x == w->x && y == w->y) return;
    repair_window(w);
    w->x = x; w->y = y;
    repair_window(w);
}
static void every_second(void) {
    static u64 last, last_idle;
    if (ticks - last < HZ && last) return;
    u64 idle = tasks[1].cpu_ticks, span = ticks - last;
    if (last && idle - last_idle <= span) cpu_busy = (int)(100 - (idle - last_idle) * 100 / span);
    last = ticks; last_idle = idle;
    char s[sizeof clock_text];
    struct datetime t = clock_read();
    ksnprintf(s, sizeof s, "%d:%02d %s", (t.hour + 11) % 12 + 1, t.minute, t.hour < 12 ? "AM" : "PM");
    if (strcmp(s, clock_text)) { strlcpy(clock_text, s, sizeof s); repair_bar(); }
    if (notice_until && ticks >= notice_until) { notice_until = 0; repair_bar(); }
    for (int i = 0; i < WINDOWS; i++) if (windows[i].open && windows[i].live) repair_window(&windows[i]);
}
static void desktop_task(int unused) {
    (void)unused;
    while (on) {
        while (clicks_out != clicks_in) {
            int x = clicks[clicks_out % 16].x, y = clicks[clicks_out % 16].y;
            bool down = clicks[clicks_out % 16].down;
            clicks_out++;
            if (down) press(x, y);
            else if (dragging >= 0) { drag(x, y); dragging = -1; }
        }
        if (dragging >= 0) drag(mouse_x, mouse_y);
        every_second();
        task_sleep(frame() ? 1 : 2);
    }
    running = false;
}

static const char *start(void) {
    if (!gfx_on) return "this computer has only a text screen";
    if (running) return NULL;
    back = gfx_screen;
    back.swapped = false;
    back.pitch = back.width;
    back_pages = ((size_t)back.width * back.height * 4 + PAGE - 1) / PAGE;
    back.pixels = pages_alloc(back_pages);
    if (!back.pixels) return "not enough memory";
    if (!windows[0].w) {                                /* the first time: where everything goes */
        art_pages = ((size_t)S(ART_W) * S(ART_H) * 4 + PAGE - 1) / PAGE;
        art = pages_alloc(art_pages);
        if (art) { memset(art, 0, art_pages * PAGE); draw_art(); }
        int w = COLS * FONT_W, h = ROWS * FONT_H;
        windows[0].w = w; windows[0].h = h;
        windows[0].x = (back.width - w) / 4; windows[0].y = TITLE + (back.height - BAR - TITLE - h) / 3;
        art_x = (windows[0].x + w + back.width - S(ART_W)) / 2;     /* in the space beside the terminal */
        art_y = windows[0].y + (h - S(ART_H)) / 2;
        windows[1].w = S(330); windows[1].h = S(8 + 22 * FILE_ROWS + 30);
        windows[1].x = back.width - S(330 + 24); windows[1].y = S(60);
        windows[2].w = S(330); windows[2].h = S(178);
        windows[2].x = back.width - S(330 + 24); windows[2].y = back.height - BAR - S(178 + 24);
        mouse_x = back.width / 2; mouse_y = back.height / 2;
    }
    on = running = true;
    damaged = 0;
    dragging = -1;
    repair(0, 0, back.width, back.height);
    gfx_cell_hook = cell_changed;
    if (task_spawn_protected("desktop", desktop_task, 0) > 0) return NULL;
    on = running = false;
    gfx_cell_hook = NULL;
    pages_free(back.pixels, back_pages);
    return "too many tasks";
}
void desktop_start(void) { start(); }                   /* if it cannot, the text stays full-screen */

static void cmd_desktop(char *a) {
    if (!strcmp(a, "on")) { const char *e = start(); if (e) error("desktop", e); }
    else if (!strcmp(a, "off")) {
        if (!running) return;
        on = false;
        while (running) task_sleep(1);
        gfx_cell_hook = NULL;
        pages_free(back.pixels, back_pages);
        gfx_show_text();
    } else error("desktop", "say desktop on, or desktop off");
}
LOCAL_COMMAND(desktop, "desktop on|off", "windows, or text only (lighter)", cmd_desktop);
