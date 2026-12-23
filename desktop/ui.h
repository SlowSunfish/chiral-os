/* The desktop. ui_draw.c draws, ui_motion.c moves, ui_shell.c has the windows,
 * taskbar, start menu and messages, and ui_files.c, ui_notes.c and ui_apps.c are the
 * apps. RULES that keep it feeling like one thing:
 *   - distances are 4, 8, 12, 16, 24 or 32; corners 12 (window), 8 (card), 6 (button)
 *   - nothing appears from nowhere: it grows from what was clicked
 *   - every motion is a spring, so it can be interrupted at any moment */
#pragma once
#include "../kernel/gfx.h"

#define S(n) ((n) * gfx_scale)
struct rect { int x, y, w, h; };
static inline bool inside(struct rect r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
static inline int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int most(int a, int b) { return a > b ? a : b; }
static inline int part_of(int a, int b, int i, int n) { return n ? a + (b - a) * i / n : a; }
static inline int least(int a, int b) { return a < b ? a : b; }

/* --- ui_motion.c: springs, in 1/65536 of a pixel --------------------------- */
enum spring_kind { SNAPPY, PLAYFUL, QUICK, FADE };  /* FADE: still runs with Reduce motion */
struct spring { int at, to, v; u8 kind; };
#define P(s) (((s).at + 0x8000) >> 16)              /* its value in whole pixels */
void spring_set(struct spring *s, int value);       /* be there now */
void spring_to(struct spring *s, int value);        /* go there, keeping its speed */
bool spring_step(struct spring *s);                 /* true while it moves */
void motion_tick(u32 microseconds);                 /* how long since the last frame */
extern u32 frame_us;                                /* real time since the last frame */
u64 now_us(void);

struct scroller { int at, v, limit; };              /* a list with momentum that stretches at its ends */
bool scroll_step(struct scroller *s);
void scroll_wheel(struct scroller *s, int notches);
void scroll_show(struct scroller *s, int top, int bottom, int view);

/* --- ui_draw.c -------------------------------------------------------------- */
struct glyph { u32 at; u8 w, h; int8_t x, y; u16 advance; };
struct font { const u8 *data; const struct glyph *glyphs; int up, down; };
extern const struct font fonts[2][4];
enum { SMALL, BODY, BOLD, TITLE, HUGE };            /* HUGE: numbers only, for clocks */

extern struct canvas *on;                           /* what everything below draws on */
u32 mix(u32 a, u32 b, int part);                    /* part of b, 0-256 */
void d_fill(struct rect r, u32 color, int alpha);
void d_round(struct rect r, int radius, u32 color, int alpha);
void d_edge(struct rect r, int radius, u32 color, int alpha);       /* a thin outline */
void d_line(int x1, int y1, int x2, int y2, int width, u32 color, int alpha);
void d_shadow(struct rect r, int radius, int size, int alpha);
void d_image(const struct canvas *from, struct rect to, int radius, int alpha); /* scales */
extern bool d_rough;                                /* d_image: scale quickly, not smoothly */
int  d_text(int font, int x, int y, const char *s, u32 color, int alpha);       /* y: top. Returns the end */
int  d_text_fit(int font, int x, int y, int width, const char *s, u32 color, int alpha);  /* ends in ... */
int  d_text_mid(int font, struct rect r, const char *s, u32 color, int alpha);
int  text_width(int font, const char *s, int n);
int  text_height(int font);
bool canvas_make(struct canvas *c, int w, int h, size_t *pages);
void canvas_free(struct canvas *c, size_t *pages);

/* Frosted glass: a small blurred copy of what is behind, kept until that changes. */
struct glass { u32 *low; size_t pages; int w, h; struct rect r; bool valid; };
void glass_capture(struct glass *g, struct rect r);
void d_glass(struct glass *g, struct rect r, int radius, u32 tint, int tint_part, int alpha);

enum icon { I_FILES, I_NOTES, I_TERMINAL, I_MONITOR, I_SETTINGS, I_TRASH, I_WELCOME, I_BROWSER, ICONS };
extern struct canvas icons[ICONS];
#define ICON_SIZE S(56)
void icons_make(void);
void d_page(struct rect r, const char *name, int alpha);    /* a file, as a sheet of paper */
void wallpaper_make(struct canvas *c);
void pointer_make(void);
void d_pointer(int x, int y);

/* --- Colors ----------------------------------------------------------------- */
struct theme { u32 window, bar, card, field, text, dim, line, glass, wall_top, wall_bottom, wall_a, wall_b; };
extern struct theme T;
extern u32 accent;
extern const u32 accents[5];
void theme_load(void);
#define RED   RGB(0xF2, 0x55, 0x5A)
#define GREEN RGB(0x34, 0xC7, 0x7B)
#define AMBER RGB(0xF5, 0xB0, 0x3D)

/* --- ui_shell.c -------------------------------------------------------------- */
enum { A_WELCOME, A_FILES, A_NOTES, A_TERMINAL, A_MONITOR, A_SETTINGS, A_TRASH, A_BROWSER, APPS };
enum mouse_kind { M_DOWN, M_UP, M_MOVE, M_RIGHT, M_DOUBLE, M_LEAVE };
struct window;
struct app {
    const char *name; enum icon icon; int w, h;     /* size to start with, without the title */
    bool fixed;                                     /* cannot be resized */
    void (*open)(struct window *w);
    void (*draw)(struct window *w, struct rect r);  /* the inside */
    void (*mouse)(struct window *w, enum mouse_kind kind, int x, int y);    /* from the inside's corner */
    void (*wheel)(struct window *w, int notches);
    void (*key)(struct window *w, int key);         /* NULL: keys go to the terminal */
    bool (*tick)(struct window *w);                 /* every frame; true: draw again */
    void (*close)(struct window *w);
};
struct window {
    const struct app *app;
    bool open, minimized, dirty;
    int x, y, w, h;                                 /* where it belongs, title included */
    struct rect before;                             /* before it was snapped */
    bool snapped, full;
    bool top, tile;                                 /* stays above the others; a small floating copy */
    int space;                                      /* which of the desktops it is on */
    struct spring sx, sy, sw, sh, fade;             /* where it is right now */
    struct canvas c; size_t pages;
    struct rect shown;                              /* where it was last drawn, with its shadow */
    int hover_control, press_control;
};
extern struct window windows[APPS];
extern const struct app *const app_list[APPS];
#define TITLE_H S(36)
struct rect window_inside(const struct window *w);  /* relative to the window */
void window_open(int app);
void window_close(int app);
void window_changed(int app);
int  front_window(void);
extern int mouse_x, mouse_y;
extern bool ctrl_down;

void shell_card(int icon, const char *title, const char *text);     /* a message, bottom right */
void shell_undone(void);                            /* no need to offer it any more */
void shell_undo(const char *text);                  /* "Deleted 3 files - Undo" */
void shell_menu(int x, int y, const char *const *items, int count, void (*chosen)(int item));
void shell_theme_changed(void);                     /* blend to the new look */
void shell_look(int slot, struct rect from);        /* Quick Look, growing from there */
void shell_drag_files(u64 slots, int count, struct rect from, const char *name);
void shell_save(void);
void shell_trash_emptied(void);
bool shell_blur(void);
void shell_quick(int which);                        /* 0 dark mode, 1 Link, 2 reduce motion, 3 glass */
void tour_done(int step);
enum { TOUR_SEARCH, TOUR_SNAP, TOUR_UNDO, TOUR_THEME, TOUR_STEPS };
extern u8 tour;

/* A push button: draw it, and remember where it is. */
struct button { struct rect r; struct spring press; bool down, hover; };
void d_button(struct button *b, struct rect r, const char *label, bool strong);
bool button_mouse(struct button *b, enum mouse_kind kind, int x, int y);    /* true: it was clicked */
struct toggle { struct rect r; struct spring knob; };
void d_toggle(struct toggle *t, int x, int y, bool on);

/* --- the apps ---------------------------------------------------------------- */
extern const struct app app_welcome, app_files, app_notes, app_terminal, app_monitor, app_settings, app_trash, app_browser;
void files_trash(u64 slots);                        /* with undo */
void files_undo(void);
void files_empty_trash(void);
int  files_count(int kind);                         /* 1: files, 2: in the trash */
void files_send(const char *name, const struct link_peer *to);
void files_drop_back(void);
void notes_open(const char *name);
void notes_new(void);
bool terminal_cells(void);
void monitor_sample(void);

/* --- ui_widgets.c: small things that live on the wallpaper --------------------- */
enum { G_CLOCK, G_TODO, G_SYSTEM, G_CALENDAR, WIDGETS };
struct rect widget_rect(int i);                     /* w is 0 when it is not there */
void widget_add(int i);
void widget_remove(int i);
void widget_resize(int i);
bool widget_large(int i);
void widgets_draw(void);
bool widgets_step(void (*changed)(struct rect r));  /* every frame */
int  widget_at(int x, int y);
void widget_press(int i, int x, int y);
void widget_drag(int x, int y);
void widget_drop(void);                             /* also a plain click */
void widgets_load(int w, int h);
void d_month(struct rect r, int year, int month, int today, int alpha);
void monitor_now(int *cpu, int *memory);

/* --- ui_picture.c -------------------------------------------------------------- */
struct picture { struct canvas c; size_t pages; int real_w, real_h; const char *error; };
bool picture_load(struct picture *p, const u8 *data, size_t n, int max_w);  /* shrinks to max_w */
void picture_free(struct picture *p);
bool inflate_to(const u8 *data, size_t n, bool (*out)(void *ctx, const u8 *p, size_t n), void *ctx);
size_t squeeze(const u8 *in, size_t n, u8 *out, size_t room);
bool unsqueeze(const u8 *in, size_t n, u8 *out, size_t want);
void d_wipe(struct canvas *c, u32 color);

/* --- ui_web.c, ui_page.c -------------------------------------------------------- */
void web_open(const char *url);                     /* in a new tab, and show the browser */
void web_go(const char *what);                       /* an address, a file, or something to search for */
size_t web_memory(void);
void open_file(const char *name);                   /* in the app that fits */
