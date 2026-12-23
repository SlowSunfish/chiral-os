/* Notes: writing, with nothing to learn. It saves by itself. */
#include "ui.h"

static char *text;                                  /* MAX_FILE_SIZE, while the window is open */
static char name[MAX_NAME];
static int n, cur, want_x = -1;
static bool unsaved;
static u64 typed_at;
static struct scroller scroll;
static int width, view_h, lines;
static struct button new_button;
static bool selecting;
static struct { char *text; int n, cur; } past[12];
static int past_n;
#define HEAD S(44)
#define LINE_H S(22)
#define PAD S(24)

/* Where the next line starts, wrapping between words. */
static int next_line(int p) {
    int x = 0, space = -1;
    for (int i = p; i < n; i++) {
        if (text[i] == '\n') return i + 1;
        x += text_width(BODY, text + i, 1) - (i > p);        /* a hair tighter: widths are rounded up */
        if (text[i] == ' ') space = i;
        if (x > width) return space > p ? space + 1 : most(i, p + 1);
    }
    return n + 1;
}
static bool ends_line(int p, int next) { return next == n + 1 || (next > p && text[next - 1] == '\n'); }
static void find(int at, int *line, int *start) {   /* the line that a place is on */
    int p = 0, l = 0;
    for (;;) {
        int q = next_line(p);
        if (at < q || q > n) break;
        p = q; l++;
    }
    *line = l; *start = p;
}
static int place(int start, int x) {                /* the nearest place in a line to x */
    int q = next_line(start), end = ends_line(start, q) ? q - 1 : q - 1, i = start;
    while (i < end && (text_width(BODY, text + start, i + 1 - start) + text_width(BODY, text + start, i - start)) / 2 <= x) i++;
    return i;
}
static void show_caret(void) {
    int l, s;
    find(cur, &l, &s);
    scroll_show(&scroll, l * LINE_H, (l + 1) * LINE_H + S(8), view_h);
    typed_at = ticks;
    window_changed(A_NOTES);
}
static void remember(void) {                        /* one step of undo for each burst of typing */
    if (past_n && ticks - typed_at < HZ && unsaved) return;
    if (past_n == 12) { kfree(past[0].text); memmove(past, past + 1, 11 * sizeof past[0]); past_n--; }
    char *copy = kmalloc(n + 1);
    if (!copy) return;
    memcpy(copy, text, n);
    past[past_n].text = copy; past[past_n].n = n; past[past_n++].cur = cur;
}
static void save(void) {
    if (!unsaved || !text) return;
    unsaved = false;
    const char *e = fs_write(name, text, n);
    if (e) shell_card(I_NOTES, "This note is not saved", e);
    window_changed(A_NOTES);
}
static void insert(const char *s, int count) {
    if (n + count > MAX_FILE_SIZE) { shell_card(I_NOTES, "This note is full", "32 KB is the most it can hold"); return; }
    remember();
    memmove(text + cur + count, text + cur, n - cur);
    memcpy(text + cur, s, count);
    cur += count; n += count; unsaved = true; want_x = -1;
    show_caret();
}
static void erase(int at) {
    if (at < 0 || at >= n) return;
    remember();
    memmove(text + at, text + at + 1, n - at - 1);
    n--; cur = at; unsaved = true; want_x = -1;
    show_caret();
}
static bool load(const char *file) {
    if (!text && !(text = kmalloc(MAX_FILE_SIZE + 1))) { shell_card(I_NOTES, "Not enough memory", "Close another window and try again"); return false; }
    save();
    fs_lock();
    struct file *f = fs_find(file);
    const char *e = !f ? "It is not there any more" : f->size > MAX_FILE_SIZE ? "Notes can be 32 KB at most" : NULL;
    for (u32 i = 0; f && i < f->size && !e; i++) { u8 c = fs_data(f)[i]; if (c != '\n' && c != '\t' && (c < 32 || c > 126)) e = "It is not a text file"; }
    if (!e) { n = f->size; if (n) memcpy(text, fs_data(f), n); strlcpy(name, file, MAX_NAME); }
    fs_unlock();
    if (e) { shell_card(I_NOTES, "Notes cannot open this", e); return false; }
    while (past_n) kfree(past[--past_n].text);
    cur = 0; scroll.at = scroll.v = 0; unsaved = false; want_x = -1;
    return true;
}
void notes_open(const char *file) {
    char want[MAX_NAME];
    strlcpy(want, file, MAX_NAME);
    if (load(want)) { window_open(A_NOTES); window_changed(A_NOTES); }
    else if (!name[0] && text) { kfree(text); text = NULL; }
}
void notes_new(void) {
    char fresh[MAX_NAME] = "note.txt";
    for (int i = 2; ; i++) {
        bool taken = false;
        for (int k = 0; k < MAX_FILES; k++) taken |= files[k].used && !strcmp(files[k].name, fresh);
        if (!taken) break;
        ksnprintf(fresh, sizeof fresh, "note %d.txt", i);
        for (char *c = fresh; *c; c++) if (*c == ' ') *c = '-';
    }
    const char *e = fs_write(fresh, "", 0);
    if (e) { shell_card(I_NOTES, "Could not make a note", e); return; }
    window_changed(A_FILES);
    notes_open(fresh);
}

static void opened(struct window *w) {              /* from the taskbar: the last note, or a new one */
    (void)w;
    if (text && name[0]) return;
    for (int i = MAX_FILES - 1; i >= 0; i--) {
        size_t l = strlen(files[i].name);
        if (files[i].used == 1 && l > 4 && !strcmp(files[i].name + l - 4, ".txt") && load(files[i].name)) return;
    }
    fs_write("note.txt", "", 0);
    load("note.txt");
}
static void closed(struct window *w) {
    (void)w;
    save();
    while (past_n) kfree(past[--past_n].text);
    kfree(text);
    text = NULL; name[0] = 0; n = 0;
}
static bool tick(struct window *w) {
    static bool shown;
    if (unsaved && ticks - typed_at > HZ * 3 / 4) save();
    bool blink = (ticks - typed_at) % HZ < HZ * 3 / 5;
    bool again = blink != shown && front_window() == A_NOTES;
    shown = blink;
    struct rect in = window_inside(w);
    width = in.w - 2 * PAD; view_h = in.h - HEAD;
    scroll.limit = most(lines * LINE_H + S(24) - view_h, 0);
    return again | scroll_step(&scroll) | spring_step(&new_button.press);
}
static void draw(struct window *w, struct rect r) {
    (void)w;
    if (!text) return;
    width = r.w - 2 * PAD; view_h = r.h - HEAD;
    int keep = on->top;
    on->top = most(on->top, r.y + HEAD);
    int y = r.y + HEAD - (scroll.at >> 16), p = 0, off = (LINE_H - text_height(BODY)) / 2;
    bool caret = front_window() == A_NOTES && (ticks - typed_at) % HZ < HZ * 3 / 5, drawn = false;
    char line[256];
    for (lines = 0; p <= n; lines++, y += LINE_H) {
        int q = next_line(p), end = least(ends_line(p, q) ? q - 1 : q, n);
        if (y + LINE_H > r.y + HEAD && y < r.y + r.h) {
            int c = least(end - p, 255);
            for (int i = 0; i < c; i++) line[i] = text[p + i] == '\t' ? ' ' : text[p + i];
            line[c] = 0;
            d_text(BODY, r.x + PAD, y + off, line, T.text, 256);
        }
        if (!drawn && (cur < q || q > n)) {
            drawn = true;
            if (caret) d_round((struct rect){ r.x + PAD + text_width(BODY, text + p, cur - p), y + S(2), S(2), LINE_H - S(4) }, S(1), accent, 256);
        }
        p = q;
    }
    if (!n) d_text(BODY, r.x + PAD + S(4), r.y + HEAD + off, "Start writing. It saves by itself.", T.dim, 150);
    on->top = keep;
    d_fill((struct rect){ r.x, r.y, r.w, HEAD }, T.window, 256);
    if (scroll.at > 0) d_fill((struct rect){ r.x, r.y + HEAD - gfx_scale, r.w, gfx_scale }, T.line, 256);
    int x = d_text_fit(BOLD, r.x + PAD, r.y + S(14), r.w / 2, name, T.text, 256);
    d_text(SMALL, x + S(12), r.y + S(16), unsaved ? "Saving..." : fs_on_disk() ? "Saved" : "Kept until you turn off", T.dim, 256);
    struct rect b = { r.w - S(16) - S(64), S(8), S(64), S(28) };
    d_button(&new_button, (struct rect){ b.x + r.x, b.y + r.y, b.w, b.h }, "New", false);
    new_button.r = b;
}
static void mouse(struct window *w, enum mouse_kind kind, int x, int y) {
    bool hot = new_button.hover, held = new_button.down;
    if (button_mouse(&new_button, kind, x, y)) { notes_new(); return; }
    if (hot != new_button.hover || held != new_button.down) w->dirty = true;
    selecting = false;
    if ((kind != M_DOWN && kind != M_DOUBLE) || y < HEAD || !text) return;
    int l = (y - HEAD + (scroll.at >> 16)) / LINE_H, p = 0;
    while (l-- > 0 && next_line(p) <= n) p = next_line(p);
    cur = place(p, x - PAD);
    want_x = -1;
    typed_at = ticks;
    w->dirty = true;
}
static void wheel(struct window *w, int notches) { (void)w; scroll_wheel(&scroll, notches); }
static void key(struct window *w, int k) {
    (void)w;
    if (!text) return;
    int l, s;
    find(cur, &l, &s);
    int q = next_line(s), end = least(q - 1, n);
    if (k == KEY_LEFT) { if (cur) cur--; want_x = -1; show_caret(); }
    else if (k == KEY_RIGHT) { if (cur < n) cur++; want_x = -1; show_caret(); }
    else if (k == KEY_HOME) { cur = s; want_x = -1; show_caret(); }
    else if (k == KEY_END) { cur = end; want_x = -1; show_caret(); }
    else if (k == KEY_UP || k == KEY_DOWN) {
        if (want_x < 0) want_x = text_width(BODY, text + s, cur - s);
        if (k == KEY_DOWN) { if (q <= n) cur = place(q, want_x); }
        else if (s) { int pl, ps; find(s - 1, &pl, &ps); cur = place(ps, want_x); }
        show_caret();
    }
    else if (k == '\b') erase(cur - 1);
    else if (k == KEY_DELETE) erase(cur);
    else if (k == CTRL('s')) save();
    else if (k == CTRL('n')) notes_new();
    else if (k == CTRL('z')) {
        if (!past_n) return;
        past_n--;
        n = past[past_n].n; cur = past[past_n].cur;
        memcpy(text, past[past_n].text, n);
        kfree(past[past_n].text);
        unsaved = true;
        show_caret();
    }
    else if (k == CTRL('c')) {
        int a = cur, b = cur;                       /* the whole paragraph that the caret is in */
        while (a && text[a - 1] != '\n') a--;
        while (b < n && text[b] != '\n') b++;
        if (b > a) { clip_copy(text + a, b - a); shell_card(I_NOTES, "Copied this paragraph", "Paste it with Ctrl+V, on any linked computer"); }
    }
    else if (k == CTRL('v')) {
        static char clip[MAX_CLIP];
        int size = clip_get(clip);
        if (size) insert(clip, size);
    }
    else if (k == '\n' || (k >= 32 && k < 127)) { char c = k; insert(&c, 1); }
}
const struct app app_notes = { "Notes", I_NOTES, 480, 380, false, opened, draw, mouse, wheel, key, tick, closed };
