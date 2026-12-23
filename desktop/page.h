/* A web page, read and laid out. ui_page.c makes it, ui_web.c shows it. */
#pragma once
#include "ui.h"
#include "../net/net.h"

enum { K_TEXT, K_FILL, K_LINE, K_PICTURE, K_FIELD, K_BUTTON, K_DOT };
struct item {
    int x, y, w, h;                                 /* from the top left of the page */
    u32 at, color, back;                            /* its words are in page.text */
    u16 n; short link;                              /* -1: none. For a field, picture or form: which one */
    u8 kind, font; bool under, strike;
};
struct form { u32 action; bool post; };
struct field { short form; u8 kind; bool on; u32 name; char value[80]; };     /* kind: 0 text, 1 hidden, 2 button, 3 checkbox, 4 radio, 5 password */
struct shot { u32 url, alt; short w, h; u8 state; struct picture p; };  /* state: 0 not asked, 1 on its way, 2 here, 3 failed, 4 blocked */
#define MAX_LINKS 4000
#define MAX_FIELDS 60
#define MAX_FORMS 12
#define MAX_SHOTS 48
struct page {
    struct item *items; size_t item_pages; int item_n;
    char *text; size_t text_pages; u32 text_n;      /* every string: words, links, names */
    u32 *links; size_t link_pages; int link_n;
    struct form forms[MAX_FORMS]; int form_n;
    struct field fields[MAX_FIELDS]; int field_n;
    struct shot shots[MAX_SHOTS]; int shot_n;
    char title[80];
    u32 paper;
    u32 goal; int goal_y;                           /* a place inside the page to jump to: a hash of its name */
    int width, height, words, scripts, script_bytes, blocked;
    bool themed, full, kept;                        /* kept: laid out before, so what was typed stays */
};
/* Lay out the page for this width. base is where it came from, for its links. */
void page_make(struct page *p, const char *html, size_t n, const char *base, int width, bool plain_text);
void page_drop(struct page *p);                     /* keeps nothing */
void page_rest(struct page *p);                     /* keeps only the pictures, for later */
size_t page_memory(const struct page *p);
bool page_needs_engine(const struct page *p);       /* it is an app, not a page */
u32 place_name(const char *name);
bool ad_host(const char *url);
