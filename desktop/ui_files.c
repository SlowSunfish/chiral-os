/* Files, and the Trash, which is the same thing looking at other files. Every
 * file has its own springs, so the others slide over when one goes, and it
 * comes back to its exact old place when that is undone. */
#include "ui.h"

#define CELL_W S(100)
#define CELL_H S(104)
#define HEAD S(48)
struct view {
    int kind;                                       /* 1 files, 2 trash: as in struct file */
    bool ready;
    struct cell { bool used; char name[MAX_NAME]; u32 size; u64 leave_at; struct spring x, y, grow, fade; } cell[MAX_FILES];
    u64 selected;
    struct scroller scroll;
    int cols, w, h, pressed, hover, press_x, press_y;
    struct button button;
};
static struct view views[2] = { { .kind = 1, .pressed = -1, .hover = -1 }, { .kind = 2, .pressed = -1, .hover = -1 } };
static struct view *view_of(const struct window *w) { return &views[w->app == &app_trash]; }
static u64 carried;
static int renaming = -1, rename_n;
static char rename_text[MAX_NAME];
static u64 shake_from;

/* What can be undone, newest last. */
static struct { enum { U_TRASH, U_NAME } what; u64 slots; int slot; char name[MAX_NAME]; } undo[8];
static int undo_n;
static int remember(void) {
    if (undo_n == 8) { memmove(undo, undo + 1, 7 * sizeof undo[0]); undo_n--; }
    return undo_n++;
}

int files_count(int kind) { int n = 0; for (int i = 0; i < MAX_FILES; i++) n += files[i].used == (u32)kind; return n; }
static void changed(void) { window_changed(A_FILES); window_changed(A_TRASH); }

void files_trash(u64 slots) {
    int n = 0, last = -1;
    const char *e = NULL;
    for (int i = 0; i < MAX_FILES; i++) if (slots >> i & 1 && files[i].used == 1) {
        if ((e = fs_set_state(i, 2))) { slots &= ~(1UL << i); continue; }
        views[0].cell[i].leave_at = ticks + least(n * 2, 30);           /* one after another, 20 ms apart */
        n++; last = i;
    }
    carried = 0;
    if (e) shell_card(I_TRASH, "Some files could not be deleted", e);
    if (!n) return;
    int u = remember();
    undo[u].what = U_TRASH; undo[u].slots = slots;
    char s[48], name[24];
    strlcpy(name, files[last].name, sizeof name);
    if (n == 1) ksnprintf(s, sizeof s, "Deleted %s", name); else ksnprintf(s, sizeof s, "Deleted %d files", n);
    shell_undo(s);
    views[0].selected = 0;
    changed();
}
void files_undo(void) {
    if (!undo_n) return;
    shell_undone();
    undo_n--;
    const char *e = NULL;
    if (undo[undo_n].what == U_TRASH) {
        for (int i = 0; i < MAX_FILES; i++) if (undo[undo_n].slots >> i & 1 && files[i].used == 2) { const char *x = fs_set_state(i, 1); if (x) e = x; }
        views[0].selected = undo[undo_n].slots;
        tour_done(TOUR_UNDO);
    } else e = fs_rename(undo[undo_n].slot, undo[undo_n].name);
    if (e) shell_card(I_FILES, "Could not undo that", e);
    changed();
}
void files_empty_trash(void) {
    int n = 0;
    for (int i = 0; i < MAX_FILES; i++) if (files[i].used == 2) { fs_set_state(i, 0); views[1].cell[i].leave_at = ticks + least(n++ * 2, 30); }
    for (int i = 0; i < undo_n; ) if (undo[i].what == U_TRASH) { memmove(undo + i, undo + i + 1, (undo_n - i - 1) * sizeof undo[0]); undo_n--; } else i++;
    if (n) shell_trash_emptied();
    if (n) shell_card(I_TRASH, "Trash is empty", n == 1 ? "1 file is gone for good" : "Those files are gone for good");
    changed();
}
void files_drop_back(void) { carried = 0; changed(); }

/* Sending can take a while, so it gets a task of its own. */
static struct { char name[MAX_NAME]; struct link_peer to; volatile bool busy; } sending;
static void send_task(int unused) {
    (void)unused;
    char s[64];
    const char *e = link_send_file(sending.to.id, sending.name, false);
    ksnprintf(s, sizeof s, "Sent to %s", sending.to.name);
    shell_card(I_FILES, e ? "Could not send it" : sending.name, e ? e : s);
    sending.busy = false;
}
void files_send(const char *name, const struct link_peer *to) {
    if (sending.busy) { shell_card(I_FILES, "Still sending the last file", "Try again in a moment"); return; }
    sending.busy = true;
    strlcpy(sending.name, name, MAX_NAME); sending.to = *to;
    if (task_spawn_protected("send file", send_task, 0) < 0) sending.busy = false;
}

/* --- Where everything goes ---------------------------------------------------- */
static void layout(struct view *v) {
    int n = 0;
    v->cols = most((v->w - S(16)) / CELL_W, 1);
    int pad = (v->w - v->cols * CELL_W) / 2;
    for (int i = 0; i < MAX_FILES; i++) {
        struct cell *c = &v->cell[i];
        bool here = files[i].used == (u32)v->kind;
        c->x.kind = c->y.kind = SNAPPY; c->grow.kind = here ? PLAYFUL : QUICK; c->fade.kind = QUICK;
        if (!here) {
            if (c->used && ticks >= c->leave_at) { c->used = false; spring_to(&c->grow, 130); spring_to(&c->fade, 0); }
            if (!c->used) continue;                 /* waiting its turn to leave: still takes its place */
        } else {
            if (strcmp(c->name, files[i].name)) strlcpy(c->name, files[i].name, MAX_NAME);
            c->size = files[i].size;
        }
        int x = pad + n % v->cols * CELL_W, y = S(8) + n / v->cols * CELL_H;
        n++;
        if (here && !c->used) {                     /* new, or back: it pops up in its own place */
            c->used = true;
            spring_set(&c->x, x); spring_set(&c->y, y);
            if (v->ready) { spring_set(&c->grow, 60); spring_set(&c->fade, 0); }
            else { spring_set(&c->grow, 256); spring_set(&c->fade, 256); }
            spring_to(&c->grow, 256); spring_to(&c->fade, 256);
        }
        spring_to(&c->x, x); spring_to(&c->y, y);
    }
    v->ready = true;
    v->scroll.limit = most((n + v->cols - 1) / v->cols * CELL_H + S(16) - (v->h - HEAD), 0);
}
static bool tick(struct window *w) {
    struct view *v = view_of(w);
    struct rect in = window_inside(w);
    bool again = false;
    if (v->w != in.w || v->h != in.h) again = true;
    v->w = in.w; v->h = in.h;
    layout(v);
    for (int i = 0; i < MAX_FILES; i++) {
        struct cell *c = &v->cell[i];
        again |= spring_step(&c->x) | spring_step(&c->y) | spring_step(&c->grow) | spring_step(&c->fade) | (c->used && files[i].used != (u32)v->kind);
    }
    if (shake_from && v->kind == 1) { again = true; if (ticks - shake_from > HZ * 3 / 10) shake_from = 0; }
    return again | scroll_step(&v->scroll) | spring_step(&v->button.press);
}
static struct rect page_in(int x, int y, int grow) {    /* the picture of the file, in its cell */
    int w = S(46) * grow >> 8, h = S(58) * grow >> 8;
    return (struct rect){ x + (CELL_W - w) / 2, y + S(8) + (S(58) - h) / 2, w, h };
}
static void draw(struct window *w, struct rect r) {
    struct view *v = view_of(w);
    int n = files_count(v->kind);
    bool seen = false;
    char s[48];
    struct rect list = { r.x, r.y + HEAD, r.w, r.h - HEAD };
    struct { int l, t, r, b; } old = { on->left, on->top, on->right, on->bottom };
    on->top = most(on->top, list.y);
    int top = list.y - (v->scroll.at >> 16);
    for (int i = 0; i < MAX_FILES; i++) {
        struct cell *c = &v->cell[i];
        int a = clamp(P(c->fade), 0, 256);
        if (!a) continue;
        seen = true;
        int x = r.x + P(c->x), y = top + P(c->y);
        if (y > r.y + r.h || y + CELL_H < list.y) continue;
        bool picked = v->selected >> i & 1;
        if (carried >> i & 1 && v->kind == 1) a = a * 70 >> 8;
        if (picked) d_round((struct rect){ x + S(4), y, CELL_W - S(8), CELL_H - S(6) }, S(8), accent, a * 52 >> 8);
        else if (v->hover == i) d_round((struct rect){ x + S(4), y, CELL_W - S(8), CELL_H - S(6) }, S(8), T.text, a * 14 >> 8);
        d_page(page_in(x, y, P(c->grow)), c->name, a);
        struct rect label = { x + S(6), y + S(74), CELL_W - S(12), S(20) };
        if (renaming == i && v->kind == 1) {
            if (shake_from) { static const signed char off[4] = { 0, 8, 0, -8 }; label.x += S(off[(ticks - shake_from) / 3 % 4]); }
            d_round(label, S(4), T.field, 256); d_edge(label, S(4), shake_from ? RED : accent, 256);
            int tw = text_width(SMALL, rename_text, -1), tx = label.x + S(6) - most(tw - label.w + S(16), 0);
            struct { int l, r; } k = { on->left, on->right };
            on->left = most(on->left, label.x + S(2)); on->right = least(on->right, label.x + label.w - S(2));
            int end = d_text(SMALL, tx, label.y + S(3), rename_text, T.text, 256);
            d_fill((struct rect){ end + S(1), label.y + S(4), S(1), S(12) }, accent, 256);
            on->left = k.l; on->right = k.r;
        } else {
            int tw = least(text_width(SMALL, c->name, -1), label.w);
            d_text_fit(SMALL, label.x + (label.w - tw) / 2, label.y + S(3), label.w, c->name, picked ? mix(T.text, accent, 40) : T.text, a);
        }
    }
    if (!n && !seen) {                                       /* empty: say what to do next */
        struct rect mid = { r.x, r.y + r.h / 2 - S(60), r.w, S(24) };
        d_image(&icons[v->kind == 1 ? I_NOTES : I_TRASH], (struct rect){ r.x + (r.w - S(56)) / 2, mid.y - S(16), S(56), S(56) }, S(13), 150);
        mid.y += S(56);
        d_text_mid(BOLD, mid, v->kind == 1 ? "No files yet" : "Trash is empty", T.text, 256);
        mid.y += S(24);
        d_text_mid(SMALL, mid, v->kind == 1 ? "Click New note to write something" : "Files you delete wait here until you empty it", T.dim, 256);
    }
    on->left = old.l; on->top = old.t; on->right = old.r; on->bottom = old.b;
    d_fill((struct rect){ r.x, r.y, r.w, HEAD }, T.window, 256);
    if (v->scroll.at > 0) d_fill((struct rect){ r.x, r.y + HEAD - gfx_scale, r.w, gfx_scale }, T.line, 256);
    ksnprintf(s, sizeof s, n == 1 ? "%d file" : "%d files", n);
    if (v->kind == 1 && !fs_on_disk()) strlcpy(s + strlen(s), ", kept until you turn off", sizeof s - strlen(s));
    d_text(SMALL, r.x + S(16), r.y + S(17), s, T.dim, 256);
    if (v->kind == 1 || n) {
        struct rect b = { r.w - S(116), S(10), S(100), S(28) };
        d_button(&v->button, (struct rect){ b.x + r.x, b.y + r.y, b.w, b.h }, v->kind == 1 ? "New note" : "Empty", v->kind == 1);
        v->button.r = b;                            /* from the inside's corner, as the mouse counts */
    } else v->button.r = (struct rect){0};
}

/* --- Mouse and keys ------------------------------------------------------------- */
static int cell_at(const struct view *v, int x, int y) {
    if (y < HEAD) return -1;
    y += (v->scroll.at >> 16) - HEAD;
    for (int i = 0; i < MAX_FILES; i++) {
        const struct cell *c = &v->cell[i];
        if (c->used && inside((struct rect){ P(c->x) + S(4), P(c->y), CELL_W - S(8), CELL_H - S(6) }, x, y)) return i;
    }
    return -1;
}
static struct rect on_screen(const struct view *v, int i) {
    const struct window *w = &windows[v->kind == 1 ? A_FILES : A_TRASH];
    return page_in(w->x + P(v->cell[i].x), w->y + TITLE_H + HEAD - (v->scroll.at >> 16) + P(v->cell[i].y), 256);
}
static bool rename_end(bool keep) {
    int i = renaming;
    if (i < 0) return true;
    if (keep && strcmp(rename_text, files[i].name)) {
        char old[MAX_NAME];
        strlcpy(old, files[i].name, MAX_NAME);
        if (fs_rename(i, rename_text)) { shake_from = ticks; return false; }     /* no: shake, and stay */
        int u = remember();
        undo[u].what = U_NAME; undo[u].slot = i; strlcpy(undo[u].name, old, MAX_NAME);
    }
    renaming = -1;
    changed();
    return true;
}
static void rename_start(int i) { renaming = i; strlcpy(rename_text, files[i].name, MAX_NAME); rename_n = strlen(rename_text); changed(); }

static int menu_slot;
static struct link_peer menu_peer;
static bool menu_has_peer;
static void menu_files(int item) {
    if (menu_has_peer) { if (item == 3) { files_send(files[menu_slot].name, &menu_peer); return; } if (item > 3) item--; }
    if (item == 0) notes_open(files[menu_slot].name);
    if (item == 1) shell_look(menu_slot, on_screen(&views[0], menu_slot));
    if (item == 2) rename_start(menu_slot);
    if (item == 3) files_trash(views[0].selected);
}
static void menu_trash(int item) {
    for (int i = 0; i < MAX_FILES; i++) if (views[1].selected >> i & 1 && files[i].used == 2) {
        const char *e = fs_set_state(i, item == 0 ? 1 : 0);
        if (e) shell_card(I_TRASH, "Could not put it back", e);
    }
    changed();
}
static void menu_empty(int item) { if (item == 0) notes_new(); if (item == 1) files_undo(); }

static void mouse(struct window *w, enum mouse_kind kind, int x, int y) {
    struct view *v = view_of(w);
    bool hot = v->button.hover, held = v->button.down;
    if (button_mouse(&v->button, kind, x, y)) { if (v->kind == 1) notes_new(); else files_empty_trash(); }
    if (hot != v->button.hover || held != v->button.down) w->dirty = true;
    int at = kind == M_LEAVE ? -1 : cell_at(v, x, y);
    if (at != v->hover) { v->hover = at; w->dirty = true; }
    if (kind == M_DOWN || kind == M_RIGHT || kind == M_DOUBLE) {
        if (renaming >= 0 && at != renaming && !rename_end(true)) rename_end(false);
        if (at < 0) { if (y > HEAD) v->selected = 0; }
        else if (ctrl_down && kind == M_DOWN) v->selected ^= 1UL << at;
        else if (!(v->selected >> at & 1)) v->selected = 1UL << at;
        v->pressed = kind == M_DOWN ? at : -1; v->press_x = x; v->press_y = y;
        w->dirty = true;
    }
    if (kind == M_DOUBLE && at >= 0) {
        if (v->kind == 1) notes_open(files[at].name); else { fs_set_state(at, 1); changed(); }
    }
    if (kind == M_RIGHT) {
        int sx = w->x + x, sy = w->y + TITLE_H + y;
        if (at < 0) { static const char *const items[] = { "New note", "Undo" }; if (v->kind == 1) shell_menu(sx, sy, items, undo_n ? 2 : 1, menu_empty); }
        else if (v->kind == 2) { static const char *const items[] = { "Put back", "Delete for good" }; shell_menu(sx, sy, items, 2, menu_trash); }
        else {
            static char send[32];
            menu_slot = at;
            menu_has_peer = link_peers(&menu_peer, 1) > 0;
            ksnprintf(send, sizeof send, "Send to %s", menu_peer.name);
            const char *items[5] = { "Open", "Quick Look", "Rename", send, "Move to Trash" };
            if (!menu_has_peer) items[3] = items[4];
            shell_menu(sx, sy, items, menu_has_peer ? 5 : 4, menu_files);
        }
    }
    if (kind == M_MOVE && v->pressed >= 0 && v->kind == 1 && renaming < 0) {
        int dx = x - v->press_x, dy = y - v->press_y;
        if (dx * dx + dy * dy < S(6) * S(6)) return;
        carried = v->selected;
        int n = 0;
        for (int i = 0; i < MAX_FILES; i++) n += v->selected >> i & 1;
        shell_drag_files(v->selected, n, on_screen(v, v->pressed), files[v->pressed].name);
        v->pressed = -1;
        w->dirty = true;
    }
    if (kind == M_UP) v->pressed = -1;
}
static void wheel(struct window *w, int notches) { scroll_wheel(&view_of(w)->scroll, notches); }
static void key(struct window *w, int k) {
    struct view *v = view_of(w);
    w->dirty = true;
    if (renaming >= 0 && v->kind == 1) {
        if (k == '\n') rename_end(true);
        else if (k == 27) rename_end(false);
        else if (k == '\b') { if (rename_n) rename_text[--rename_n] = 0; }
        else if (k > 32 && k < 127 && rename_n < MAX_NAME - 1) { rename_text[rename_n++] = k; rename_text[rename_n] = 0; }
        return;
    }
    int list[MAX_FILES], n = 0, at = -1;
    for (int i = 0; i < MAX_FILES; i++) if (v->cell[i].used) { if (at < 0 && v->selected >> i & 1) at = n; list[n++] = i; }
    if (k == CTRL('a')) { v->selected = 0; for (int i = 0; i < n; i++) v->selected |= 1UL << list[i]; return; }
    if (k == CTRL('n') && v->kind == 1) { notes_new(); return; }
    int step = k == KEY_LEFT ? -1 : k == KEY_RIGHT ? 1 : k == KEY_UP ? -v->cols : k == KEY_DOWN ? v->cols : 0;
    if (step && n) {
        int to = at < 0 ? 0 : clamp(at + step, 0, n - 1);
        v->selected = 1UL << list[to];
        int y = to / v->cols * CELL_H + S(8);
        scroll_show(&v->scroll, y - S(8), y + CELL_H, v->h - HEAD);
        return;
    }
    if (k > 32 && k < 127) {                        /* a letter: go to the next file that starts with it */
        for (int i = 1; i <= n; i++) {
            int to = (at + i + n) % n;
            if ((v->cell[list[to]].name[0] | 32) != (k | 32)) continue;
            v->selected = 1UL << list[to];
            scroll_show(&v->scroll, to / v->cols * CELL_H, (to / v->cols + 1) * CELL_H + S(8), v->h - HEAD);
            return;
        }
    }
    if (at < 0) return;
    if (k == '\n') { if (v->kind == 1) notes_open(files[list[at]].name); else menu_trash(0); }
    if (k == ' ') shell_look(list[at], on_screen(v, list[at]));
    if ((k == KEY_DELETE || k == '\b') && v->kind == 1) files_trash(v->selected);
    if (k == CTRL('r') && v->kind == 1) rename_start(list[at]);
}
static void opened(struct window *w) { struct view *v = view_of(w); v->ready = false; v->selected = 0; memset(v->cell, 0, sizeof v->cell); }

const struct app app_files = { "Files", I_FILES, 540, 360, false, opened, draw, mouse, wheel, key, tick, NULL };
const struct app app_trash = { "Trash", I_TRASH, 440, 300, false, opened, draw, mouse, wheel, key, tick, NULL };
