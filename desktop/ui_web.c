/* The browser: tabs, an address bar, and pages from the internet or from Files.
 *
 * HOW IT STAYS SMALL
 *   - ui_page.c keeps only finished pieces of a page, and pictures at the size shown
 *   - a tab nobody has looked at for a few seconds is frozen: its layout is thrown
 *     away and its source squeezed. Looking at it again brings it back.
 *   - ads and trackers are not asked for. JavaScript is not run.
 *   - all tabs together may use LIMIT, and then no more.
 * A page that is really an app is recognized (page_needs_engine). That is where a
 * full engine would take over, once Chiral can run one; until then we say so. */
#include "page.h"

#define LIMIT (100u << 20)
#define MAX_TABS 12
#define STRIP S(38)
#define BAR S(44)
#define TOP (STRIP + BAR)
struct past { char *url; int scroll; };
struct tab {
    char url[MAX_URL], title[80];
    u8 *source; size_t source_pages, source_n;      /* the page as it came */
    u8 *cold; size_t cold_pages, cold_n;            /* the same, squeezed */
    struct page page;
    struct fetch f, pic;
    int pic_at;                                     /* which picture pic is getting, or -1 */
    bool loading, plain, secure, app, typed, starred, again;
    struct past past[12]; int past_n, past_at;
    struct scroller scroll; int want_scroll;
    u64 left_at, relayout_at;
    u32 took;
};
static struct tab *tabs[MAX_TABS];
static int tab_n, now;
static size_t tab_pages(void) { return (sizeof(struct tab) + PAGE - 1) / PAGE; }
static int view_w, view_h, seen_w; static u64 width_at;
static int focus;                                   /* 0 the page, 1 the address, 2 a field, 3 a link picked with Tab */
static int focus_at, hover_link = -1, hover_part, press_link, press_part;
static char address[MAX_URL]; static int address_n, address_cur; static bool address_all;
enum { B_BACK = 1, B_NEXT, B_AGAIN, B_ADDRESS, B_STAR, B_MEMORY, B_NEW, B_TAB, B_SHUT = B_TAB + MAX_TABS };
static struct spring load_bar = { .kind = SNAPPY };
static char status[96];

static bool has(const char *s, const char *start) { return !strncmp(s, start, strlen(start)); }
static struct tab *cur(void) { return tab_n ? tabs[now] : NULL; }
static size_t tab_memory(const struct tab *t) { return (tab_pages() + t->source_pages + t->cold_pages + t->f.pages + t->pic.pages) * PAGE + page_memory(&t->page); }
size_t web_memory(void) { size_t n = 0; for (int i = 0; i < tab_n; i++) n += tab_memory(tabs[i]); return n; }
static void amount(char *s, size_t size, size_t bytes) { if (bytes < 1 << 20) ksnprintf(s, size, "%lu KB", bytes >> 10); else ksnprintf(s, size, "%lu.%lu MB", bytes >> 20, (bytes >> 10 & 1023) * 10 >> 10); }
static void changed(void) { window_changed(A_BROWSER); }

/* --- Building pages of our own ------------------------------------------------------- */
static struct { char *s; size_t n, room; } out;
static void put(const char *s) { size_t l = strlen(s); if (out.n + l + 1 < out.room) { memcpy(out.s + out.n, s, l + 1); out.n += l; } }
static void put_safe(const char *s) { char c[2] = {0}; for (; *s; s++) { if (*s == '<') put("&lt;"); else if (*s == '&') put("&amp;"); else if (*s == '"') put("&quot;"); else { c[0] = *s; put(c); } } }
static void put_url(const char *s) { static const char h[] = "0123456789ABCDEF"; char c[4]; for (; *s; s++) if ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '-' || *s == '.' || *s == '_') { c[0] = *s; c[1] = 0; put(c); } else if (*s == ' ') put("+"); else { c[0] = '%'; c[1] = h[(u8)*s >> 4]; c[2] = h[*s & 15]; c[3] = 0; put(c); } }

#define MARKS "bookmarks.txt"
static bool mark_line(const char **at, const char *end, char *title, char *url) {   /* "title<tab>address" */
    const char *p = *at;
    if (p >= end) return false;
    int n = 0;
    while (p < end && *p != '\t' && *p != '\n') { if (n < 79) title[n++] = *p; p++; }
    title[n] = 0; n = 0;
    if (p < end && *p == '\t') p++;
    while (p < end && *p != '\n') { if (n < MAX_URL - 1) url[n++] = *p; p++; }
    url[n] = 0;
    *at = p < end ? p + 1 : p;
    return true;
}
static bool marked(const char *url) {
    static char title[80], u[MAX_URL];
    bool yes = false;
    fs_lock();
    struct file *f = fs_find(MARKS);
    if (f && f->size <= MAX_FILE_SIZE) for (const char *p = (const char *)fs_data(f), *e = p + f->size; mark_line(&p, e, title, u); ) yes |= !strcmp(u, url);
    fs_unlock();
    return yes;
}
static void mark(struct tab *t) {
    static char b[8192], title[80], u[MAX_URL];
    size_t n = 0;
    fs_lock();
    struct file *f = fs_find(MARKS);
    if (f && f->size <= MAX_FILE_SIZE) for (const char *p = (const char *)fs_data(f), *e = p + f->size; mark_line(&p, e, title, u); )
        if (strcmp(u, t->url) && n + strlen(title) + strlen(u) + 4 < sizeof b) n += ksnprintf(b + n, sizeof b - n, "%s\t%s\n", title, u);
    fs_unlock();
    if (!t->starred && n + strlen(t->title) + strlen(t->url) + 4 < sizeof b) n += ksnprintf(b + n, sizeof b - n, "%s\t%s\n", t->title[0] ? t->title : t->url, t->url);
    const char *e = fs_write(MARKS, b, n);
    if (e) shell_card(I_BROWSER, "Could not save that bookmark", e);
    else t->starred = !t->starred;
}
static void start_page(void) {
    static char title[80], url[MAX_URL];
    put("<title>New tab</title><center><br><h1>Where to?</h1><form action=chiral:go><input name=q size=44 placeholder=\"Search, or type an address\"> <input type=submit value=Go></form></center><br>");
    int n = 0;
    fs_lock();
    struct file *f = fs_find(MARKS);
    if (f && f->size <= MAX_FILE_SIZE) for (const char *p = (const char *)fs_data(f), *e = p + f->size; mark_line(&p, e, title, url); ) if (url[0]) { if (!n++) put("<h3>Bookmarks</h3><ul>"); put("<li><a href=\""); put_safe(url); put("\">"); put_safe(title); put("</a>"); }
    if (n) put("</ul>");
    n = 0;
    for (int i = 0; i < MAX_FILES; i++) {
        size_t l = strlen(files[i].name);
        if (files[i].used != 1 || !((l > 5 && !strcmp(files[i].name + l - 5, ".html")) || (l > 4 && !strcmp(files[i].name + l - 4, ".htm")))) continue;
        if (!n++) put("<h3>Pages in Files</h3><ul>");
        put("<li><a href=\"file:"); put_safe(files[i].name); put("\">"); put_safe(files[i].name); put("</a>");
    }
    fs_unlock();
    if (n) put("</ul>");
    put("<h3>Good places to start</h3><table><tr><td><a href=\"https://en.wikipedia.org/wiki/Chirality\">Wikipedia: Chirality</a><br><small>What Chiral is named after</small>"
        "<td><a href=\"https://news.ycombinator.com/\">Hacker News</a><br><small>Science and computers</small><td><a href=\"https://text.npr.org/\">NPR, text only</a><br><small>News without the weight</small></table>"
        "<h3>From Chiral</h3><ul><li><a href=\"chiral:new\">Make a page of your own</a><li><a href=\"chiral:tabs\">What each tab uses</a><li><a href=\"chiral:about\">How this browser works</a></ul>");
}
static void tabs_page(void) {
    char s[24];
    put("<title>Tabs and memory</title><h1>Tabs</h1><table><tr><th>Page<th>Memory<th>State");
    for (int i = 0; i < tab_n; i++) { put("<tr><td>"); put_safe(tabs[i]->title[0] ? tabs[i]->title : tabs[i]->url); put("<td>"); amount(s, sizeof s, tab_memory(tabs[i])); put(s); put("<td>"); put(tabs[i]->cold ? "Frozen" : tabs[i]->loading ? "Loading" : "Awake"); }
    put("</table><p>Together: <b>"); amount(s, sizeof s, web_memory()); put(s); put("</b>. They may never use more than 100 MB.<p>A tab freezes a few seconds after you leave it, and wakes when you come back. <a href=\"chiral:tabs\">Look again</a>");
}
static const char about[] =
    "<title>How this browser works</title><h1>Small on purpose</h1><p>This browser is part of Chiral. It reads pages itself, from the first byte to the last.</p>"
    "<h2>What it does</h2><ul><li>Shows text, links, tables, forms, simple styles, and pictures (PNG, JPEG, GIF)<li>Checks who it is talking to on https, and refuses when something is wrong<li>Freezes and squeezes the tabs you are not looking at<li>Leaves out known ads and trackers</ul>"
    "<h2>What it does not do</h2><ul><li>Run JavaScript. Big sites like YouTube, Discord and Gmail need it, so they do not work here. That needs a full engine, which Chiral does not have yet.<li>Play video or sound<li>Remember logins. There are no cookies, so nobody can follow you with them either.<li>Send forms that change things, only searches<li>Know when a certificate was canceled early</ul>"
    "<h2>Keys</h2><table><tr><td>Ctrl+L<td>Type an address<tr><td>Ctrl+T, Ctrl+W<td>New tab, close tab<tr><td>Ctrl+R<td>Load it again<tr><td>Ctrl+D<td>Bookmark<tr><td>Ctrl+U<td>See what the page is made of<tr><td>Tab, Enter<td>Go from link to link, open one<tr><td>Backspace or Alt+Left<td>Back</table>"
    "<p>Outside code: none. The list of trusted certificate makers comes from Mozilla.";
static void trouble(const char *url, const char *why) {
    put("<title>Could not open it</title><br><h1>Could not open this page</h1><p><b>"); put_safe(why); put("</b><p>"); put_safe(url);
    put("<p><a href=\""); put_safe(url); put("\">Try again</a>");
    if (has(why, "The browser that Chiral")) put("<p>You are using the version of Chiral that runs inside another browser, which lets Chiral read only the websites that allow it. Wikipedia usually does. Chiral on a computer of its own, or in an emulator, has no such limit.");
    if (has(url, "https://") && (has(why, "That website refused") || has(why, "That website does not answer") || has(why, "This website uses") || has(why, "That is not a secure"))) { put("<br><a href=\"http://"); put_safe(url + 8); put("\">Try without security</a>. Anyone in between could read or change what you see."); }
}

/* --- Loading ---------------------------------------------------------------------------- */
static void drop_source(struct tab *t) { if (t->source) pages_free(t->source, t->source_pages); if (t->cold) pages_free(t->cold, t->cold_pages); t->source = t->cold = NULL; t->source_pages = t->cold_pages = 0; t->source_n = t->cold_n = 0; }
static int page_width(void) { return most(view_w, S(200)); }
static void lay_out(struct tab *t) {
    if (!t->source || !view_w) return;
    bool mine = has(t->url, "chiral:");
    t->page.themed = mine;
    page_make(&t->page, (char *)t->source, t->source_n, t->url, page_width(), t->plain);
    if (!t->plain || !t->title[0]) strlcpy(t->title, t->page.title[0] ? t->page.title : t->url, sizeof t->title);
    t->app = !mine && !t->plain && page_needs_engine(&t->page);
    t->scroll.limit = most(t->page.height - (view_h - TOP), 0);
    t->relayout_at = 0;
}
static void jump(struct tab *t) {                   /* to the place after the # */
    const char *p = t->url;
    while (*p && *p != '#') p++;
    t->page.goal = *p && p[1] ? place_name(p + 1) : 0;
    if (!t->page.goal) { t->scroll.at = 0; return; }
    lay_out(t);
    if (t->page.goal_y >= 0) { t->scroll.at = clamp(t->page.goal_y - S(8), 0, t->scroll.limit) * 65536; t->scroll.v = 0; }
}
static void show_source(struct tab *t) {            /* the source is new: show it from the top */
    page_drop(&t->page);
    t->title[0] = 0; t->typed = false; t->loading = false; t->pic_at = -1;
    t->starred = marked(t->url);
    t->scroll.at = t->scroll.v = 0;
    lay_out(t);
    if (t->want_scroll) t->scroll.at = clamp(t->want_scroll, 0, t->scroll.limit) * 65536; else jump(t);
    if (t == cur()) { hover_link = -1; if (focus > 1) focus = 0; }
    changed();
}
static bool room_for(struct tab *t, size_t n) {
    drop_source(t);
    t->source_pages = n / PAGE + 1;
    t->source = pages_alloc(t->source_pages);
    if (!t->source) { t->source_pages = 0; return false; }
    return true;
}
static void own_page(struct tab *t, void (*make)(void), const char *text, const char *why) {
    if (!room_for(t, 48 * 1024)) return;
    out.s = (char *)t->source; out.n = 0; out.room = t->source_pages * PAGE;
    if (why) trouble(t->url, why); else if (text) put(text); else make();
    t->source_n = out.n; t->plain = false; t->secure = false;
    show_source(t);
}
static bool ends(const char *s, const char *e) { size_t a = strlen(s), b = strlen(e); return a >= b && !strcmp(s + a - b, e); }
static const char sample[] =
    "<title>My page</title>\n<style>\n  body { background: #fff8ef; color: #2b2340 }\n  h1 { color: #d2553f }\n  .box { background: #ffe3cf }\n</style>\n\n<h1>Hello from my page</h1>\n\n<p>Change this text in Notes. It saves by itself.\nThen press Ctrl+R in the browser to see it.</p>\n\n<div class=\"box\">A box with a color.</div>\n\n<ul>\n  <li><b>Bold</b> and <u>underlined</u> words\n  <li><a href=\"chiral:start\">A link</a>\n</ul>\n";
static void stop_all(struct tab *t) { fetch_free(&t->f); fetch_free(&t->pic); t->pic_at = -1; t->loading = false; }
static void load(struct tab *t, const char *url) {
    static char u[MAX_URL];
    strlcpy(u, url, MAX_URL);
    stop_all(t);
    hover_link = -1; status[0] = 0;
    if (has(u, "chiral:go?q=")) {                   /* the start page's box: the same as typing it above */
        static char typed[256];
        int n = 0;
        for (const char *p = u + 12; *p && *p != '&' && n < 255; p++) { int a = 0, b = 0; if (*p == '%' && p[1] && p[2]) { a = p[1] | 32; b = p[2] | 32; a = a >= 'a' ? a - 'a' + 10 : p[1] - '0'; b = b >= 'a' ? b - 'a' + 10 : p[2] - '0'; typed[n++] = a << 4 | b; p += 2; } else typed[n++] = *p == '+' ? ' ' : *p; }
        typed[n] = 0;
        web_go(typed);
        return;
    }
    strlcpy(t->url, u, MAX_URL);
    if (has(u, "chiral:")) {
        if (!strcmp(u, "chiral:new")) {
            char name[MAX_NAME] = "my-page.html";
            for (int i = 2; ; i++) { fs_lock(); bool there = fs_find(name); fs_unlock(); if (!there) break; ksnprintf(name, sizeof name, "my-page-%d.html", i); }
            const char *e = fs_write(name, sample, sizeof sample - 1);
            if (e) { own_page(t, NULL, NULL, e); return; }
            ksnprintf(t->url, MAX_URL, "file:%s", name);
            notes_open(name);
            load(t, t->url);
            return;
        }
        own_page(t, !strcmp(u, "chiral:tabs") ? tabs_page : start_page, !strcmp(u, "chiral:about") ? about : NULL, NULL);
        return;
    }
    if (has(u, "file:")) {
        char name[MAX_NAME];
        int n = 0;
        for (const char *p = u + 5; *p && *p != '#' && *p != '?' && n < MAX_NAME - 1; p++) if (*p != '/' || n) name[n++] = *p;
        name[n] = 0;
        fs_lock();
        struct file *f = fs_find(name);
        bool ok = f && room_for(t, f->size);
        if (ok) { ok = fs_read(f, 0, t->source, f->size); t->source_n = f->size; }
        fs_unlock();
        if (!ok) { own_page(t, NULL, NULL, f ? "Not enough memory" : "There is no file with that name"); return; }
        t->plain = !ends(name, ".html") && !ends(name, ".htm"); t->secure = false;
        show_source(t);
        if (t->plain) strlcpy(t->title, name, sizeof t->title);
        return;
    }
    if (!has(u, "http://") && !has(u, "https://")) { own_page(t, NULL, NULL, "Chiral cannot open that kind of address"); return; }
    t->loading = true;
    fetch_start(&t->f, u);
    spring_set(&load_bar, 0); spring_to(&load_bar, 160);
    changed();
}
static void arrived(struct tab *t) {
    struct fetch *f = &t->f;
    char *h = f->url;
    static char mark_at[128];
    mark_at[0] = 0;
    for (const char *p = t->url; *p; p++) if (*p == '#') { strlcpy(mark_at, p, sizeof mark_at); break; }
    t->loading = false; t->took = f->took;
    if (f->state == F_FAILED) { static char why[96]; strlcpy(why, f->error, sizeof why); fetch_free(f); if (t->source && !strcmp(why, "Stopped")) { changed(); return; } own_page(t, NULL, NULL, why); return; }
    strlcpy(t->url, h, MAX_URL);
    bool has_mark = false;
    for (const char *p = t->url; *p; p++) has_mark |= *p == '#';
    if (mark_at[0] && !has_mark && strlen(t->url) + strlen(mark_at) < MAX_URL) strlcpy(t->url + strlen(t->url), mark_at, MAX_URL - strlen(t->url));
    t->secure = f->secure;
    if (has(f->type, "image/")) { static char html[MAX_URL + 64]; ksnprintf(html, sizeof html, "<center><img src=\"%s\" alt=\"This picture cannot be shown\"></center>", t->url); fetch_free(f); if (room_for(t, sizeof html)) { t->source_n = strlen(html); memcpy(t->source, html, t->source_n); t->plain = false; show_source(t); } return; }
    bool html = has(f->type, "text/html") || has(f->type, "application/xhtml") || (!f->type[0] && f->n && f->data[0] == '<');
    if (!html && !has(f->type, "text/") && !has(f->type, "application/json") && !has(f->type, "application/xml") && !has(f->type, "application/rss") && !has(f->type, "application/atom") && !has(f->type, "application/javascript") && f->type[0]) {
        const char *name = t->url; for (const char *p = t->url; *p; p++) if (*p == '/' && p[1]) name = p + 1;
        static char file[MAX_NAME], why[96]; strlcpy(file, name, sizeof file);
        const char *e = fs_write(file, f->data, f->n);
        ksnprintf(why, sizeof why, e ? "This is not a page, and it could not be saved. %s" : "This is not a page, so it was saved in Files", e);
        fetch_free(f);
        own_page(t, NULL, NULL, why);
        return;
    }
    drop_source(t);
    t->source = f->data; t->source_pages = f->pages; t->source_n = f->n;    /* no copy: it is ours now */
    f->data = NULL; f->pages = 0; f->n = 0; f->state = F_IDLE;
    t->plain = !html;
    show_source(t);
}
static void remember(struct tab *t, const char *url) {
    if (t->past_n && t->past_at < t->past_n) t->past[t->past_at].scroll = t->scroll.at >> 16;
    while (t->past_n > t->past_at + 1) kfree(t->past[--t->past_n].url);
    if (t->past_n == 12) { kfree(t->past[0].url); memmove(t->past, t->past + 1, 11 * sizeof t->past[0]); t->past_n--; }
    char *copy = kmalloc(strlen(url) + 1);
    if (!copy) return;
    strlcpy(copy, url, strlen(url) + 1);
    t->past[t->past_n].url = copy; t->past[t->past_n].scroll = 0;
    t->past_at = t->past_n++;
}
static void go_to(const char *url) {
    struct tab *t = cur();
    if (!t) return;
    static char u[MAX_URL];
    strlcpy(u, url, MAX_URL);
    remember(t, u);
    t->want_scroll = 0;
    load(t, u);
    focus = 0;
}
static void step(int by) {
    struct tab *t = cur();
    if (!t || t->past_at + by < 0 || t->past_at + by >= t->past_n) return;
    t->past[t->past_at].scroll = t->scroll.at >> 16;
    t->past_at += by;
    t->want_scroll = t->past[t->past_at].scroll;
    static char u[MAX_URL];
    strlcpy(u, t->past[t->past_at].url, MAX_URL);
    load(t, u);
    focus = 0;
}
static bool looks_like_address(const char *s) {
    bool dot = false;
    for (const char *p = s; *p && *p != '/' && *p != '?'; p++) { if (*p == ' ') return false; if (*p == '.' && p > s && p[1] && p[1] != ' ') dot = true; if (*p == ':' && p[1] >= '0' && p[1] <= '9') dot = true; }
    for (const char *p = s; *p; p++) if (*p == ' ') return false;
    return dot;
}
void web_go(const char *what) {                     /* whatever was typed: an address, a file, or a search */
    static char u[MAX_URL];
    while (*what == ' ') what++;
    if (!*what) return;
    fs_lock(); bool file = fs_find(what); fs_unlock();
    if (has(what, "http://") || has(what, "https://") || has(what, "chiral:") || has(what, "file:")) strlcpy(u, what, MAX_URL);
    else if (file) ksnprintf(u, MAX_URL, "file:%s", what);
    else if (looks_like_address(what)) ksnprintf(u, MAX_URL, "https://%s", what);
    else { out.s = u; out.n = 0; out.room = MAX_URL; put("https://html.duckduckgo.com/html/?q="); put_url(what); }
    static char copy[MAX_URL];
    strlcpy(copy, u, MAX_URL);
    go_to(copy);
}

/* --- Tabs -------------------------------------------------------------------------------------- */
static void freeze(struct tab *t) {
    if (t->cold || !t->source || t->loading || t->typed) return;
    if (t->pic_at >= 0) { fetch_free(&t->pic); if (t->pic_at < t->page.shot_n) t->page.shots[t->pic_at].state = 0; t->pic_at = -1; }
    size_t room = t->source_n + t->source_n / 16 + 64, pages = room / PAGE + 1;
    u8 *c = pages_alloc(pages);
    if (!c) return;
    size_t n = squeeze(t->source, t->source_n, c, room);
    if (!n && t->source_n) { pages_free(c, pages); return; }
    t->cold = pages_alloc(n / PAGE + 1);
    if (t->cold) { memcpy(t->cold, c, n); t->cold_n = n; t->cold_pages = n / PAGE + 1; pages_free(t->source, t->source_pages); t->source = NULL; t->source_pages = 0; page_rest(&t->page); }
    pages_free(c, pages);
}
static void thaw(struct tab *t) {
    if (!t->cold) return;
    size_t pages = t->source_n / PAGE + 1;
    u8 *s = pages_alloc(pages);
    if (!s) { shell_card(I_BROWSER, "Not enough memory to wake that tab", "Close another one first"); return; }
    if (!unsqueeze(t->cold, t->cold_n, s, t->source_n)) { pages_free(s, pages); return; }
    pages_free(t->cold, t->cold_pages); t->cold = NULL; t->cold_pages = 0;
    t->source = s; t->source_pages = pages;
    lay_out(t);
}
static void look_at(int i) {
    if (i < 0 || i >= tab_n) return;
    if (cur()) cur()->left_at = ticks;
    now = i;
    thaw(cur());
    if (cur()->page.width != page_width() && cur()->source) lay_out(cur());
    focus = 0; hover_link = -1; status[0] = 0;
    changed();
}
static struct tab *tab_new(const char *url) {
    if (tab_n == MAX_TABS) { shell_card(I_BROWSER, "12 tabs is the most", "Close one first"); return NULL; }
    if (web_memory() > LIMIT * 9ul / 10) { shell_card(I_BROWSER, "The browser is at its memory limit", "Close a tab first"); return NULL; }
    struct tab *t = pages_alloc(tab_pages());
    if (!t) { shell_card(I_BROWSER, "Not enough memory", "Close a tab first"); return NULL; }
    memset(t, 0, tab_pages() * PAGE);
    t->pic_at = -1;
    int at = tab_n ? now + 1 : 0;
    for (int i = tab_n; i > at; i--) tabs[i] = tabs[i - 1];
    tabs[at] = t; tab_n++;
    if (tab_n > 1) { if (at <= now) now++; }
    look_at(at);
    go_to(url);
    return t;
}
static void tab_close(int i) {
    struct tab *t = tabs[i];
    stop_all(t);
    page_drop(&t->page); drop_source(t);
    while (t->past_n) kfree(t->past[--t->past_n].url);
    pages_free(t, tab_pages());
    for (int k = i; k < tab_n - 1; k++) tabs[k] = tabs[k + 1];
    tab_n--;
    if (now > i || now == tab_n) now = most(now - 1, 0);
    if (tab_n) look_at(now); else window_close(A_BROWSER);
}
static char *wanted;                                /* open this once the window is there */
static void opened(struct window *w) {
    struct rect in = window_inside(w);
    view_w = seen_w = in.w; view_h = in.h;
    if (!tab_n) tab_new(wanted ? wanted : "chiral:start");
    wanted = NULL;
}
static void closed(struct window *w) {
    (void)w;
    while (tab_n) {
        struct tab *t = tabs[--tab_n];
        stop_all(t); page_drop(&t->page); drop_source(t);
        while (t->past_n) kfree(t->past[--t->past_n].url);
        pages_free(t, tab_pages());
    }
    now = 0; focus = 0;
}
void web_open(const char *url) {
    static char u[MAX_URL];
    strlcpy(u, url, MAX_URL);
    if (!windows[A_BROWSER].open) { wanted = u; window_open(A_BROWSER); wanted = NULL; return; }
    window_open(A_BROWSER);
    if (cur() && !strcmp(cur()->url, "chiral:start") && !cur()->loading) go_to(u); else tab_new(u);
}
void open_file(const char *name) {
    char u[MAX_NAME + 8];
    if (ends(name, ".html") || ends(name, ".htm")) { ksnprintf(u, sizeof u, "file:%s", name); web_open(u); } else notes_open(name);
}

/* --- Drawing -------------------------------------------------------------------------------------- */
static struct rect tab_rect(int i) { int w = least((view_w - S(52)) / most(tab_n, 1), S(210)); return (struct rect){ S(8) + i * w, S(4), w - S(4), STRIP - S(4) }; }
static struct rect part_rect(int k) {
    int y = STRIP + S(6), h = BAR - S(12);
    switch (k) {
    case B_BACK: return (struct rect){ S(8), y, S(32), h };
    case B_NEXT: return (struct rect){ S(42), y, S(32), h };
    case B_AGAIN: return (struct rect){ S(76), y, S(32), h };
    case B_ADDRESS: return (struct rect){ S(116), y, view_w - S(116 + 128), h };
    case B_STAR: return (struct rect){ view_w - S(122), y, S(32), h };
    case B_MEMORY: return (struct rect){ view_w - S(86), y, S(78), h };
    case B_NEW: { struct rect r = tab_rect(tab_n); return (struct rect){ r.x, S(6), S(28), S(28) }; }
    }
    if (k >= B_SHUT) { struct rect r = tab_rect(k - B_SHUT); return (struct rect){ r.x + r.w - S(26), r.y + S(7), S(20), S(20) }; }
    return tab_rect(k - B_TAB);
}
static int part_at(int x, int y) {
    if (y >= TOP) return 0;
    for (int i = 0; i < tab_n; i++) { if (inside(part_rect(B_SHUT + i), x, y)) return B_SHUT + i; if (inside(tab_rect(i), x, y)) return B_TAB + i; }
    for (int k = B_BACK; k <= B_NEW; k++) if (inside(part_rect(k), x, y)) return k;
    return 0;
}
static struct rect move(struct rect r, int dx, int dy) { return (struct rect){ r.x + dx, r.y + dy, r.w, r.h }; }
static struct rect clip_in(struct rect r) {
    struct rect old = { on->left, on->top, on->right - on->left, on->bottom - on->top };
    on->left = most(on->left, r.x); on->top = most(on->top, r.y); on->right = most(on->left, least(on->right, r.x + r.w)); on->bottom = most(on->top, least(on->bottom, r.y + r.h));
    return old;
}
static void clip_back(struct rect r) { on->left = r.x; on->top = r.y; on->right = r.x + r.w; on->bottom = r.y + r.h; }
static void draw_field(struct rect r, const char *text, int n, int at, bool all, bool active, const char *hint, bool secret, u32 paper, u32 ink) {
    char s[256];
    d_round(r, S(6), paper, 256);
    d_edge(r, S(6), active ? accent : T.dim, active ? 256 : 90);
    struct rect in = { r.x + S(10), r.y, r.w - S(20), r.h }, old = clip_in(in);
    int y = r.y + (r.h - text_height(BODY)) / 2;
    if (!n && hint) d_text(BODY, in.x, y, hint, mix(ink, paper, 120), 256);
    int cx = secret ? least(at, 255) * S(8) : text_width(BODY, text, at), shift = most(cx - in.w + S(12), 0), skip = 0;
    while (!secret && n - skip > 250 && text_width(BODY, text, skip + 1) < shift) skip++;
    int k = least(n - skip, 255);
    if (secret) for (int i = 0; i < k; i++) s[i] = '*'; else memcpy(s, text + skip, k);
    s[k] = 0;
    int x = in.x - shift + (skip ? text_width(BODY, text, skip) : 0);
    if (all && n) d_round((struct rect){ in.x - S(2), y - S(2), least(text_width(BODY, s, -1), in.w) + S(4), text_height(BODY) + S(4) }, S(3), accent, 110);
    if (secret) for (int i = 0; i < k; i++) d_round((struct rect){ in.x - shift + i * S(8), r.y + r.h / 2 - S(2), S(5), S(5) }, S(2), ink, 256);
    else d_text(BODY, x, y, s, ink, 256);
    if (active && !all) d_round((struct rect){ in.x + cx - shift, y - S(1), S(2), text_height(BODY) + S(2) }, S(1), accent, 256);
    clip_back(old);
}
static void draw_page(struct tab *t, struct rect r) {
    struct page *p = &t->page;
    int top = r.y - (t->scroll.at >> 16);
    char s[256];
    u32 back = p->themed ? T.window : p->paper;
    d_fill(r, back, 256);
    struct rect old = clip_in(r);
    for (int i = 0; i < p->item_n; i++) {
        struct item *t2 = &p->items[i];
        int x = r.x + t2->x, y = top + t2->y;
        if (y >= on->bottom || y + t2->h <= on->top) continue;
        struct rect b = { x, y, t2->w, t2->h };
        switch (t2->kind) {
        case K_FILL: d_round(b, S(4), t2->back, 256); break;
        case K_LINE: d_fill(b, t2->color, 256); break;
        case K_DOT: d_round(b, t2->w / 2, t2->color, 256); break;
        case K_PICTURE: {
            struct shot *q = &p->shots[t2->at];
            if (q->state == 2) d_image(&q->p.c, b, 0, 256);
            else { d_round(b, S(6), T.dim, 40); if (b.h > S(20)) d_text_fit(SMALL, b.x + S(8), b.y + S(6), b.w - S(16), q->alt ? p->text + q->alt : "Picture", p->themed ? T.dim : 0x5A6274, 256); }
            if (t2->link >= 0 && t2->link == hover_link) d_edge(b, 0, accent, 256);
            break;
        }
        case K_BUTTON: d_round(b, S(6), t2->link == press_link && press_part == -2 ? mix(accent, 0, 40) : accent, 256); d_text_mid(BODY, b, p->fields[t2->link].value, 0xFFFFFF, 256); break;
        case K_FIELD: {
            struct field *f = &p->fields[t2->link];
            bool active = focus == 2 && focus_at == t2->link;
            if (f->kind == 3 || f->kind == 4) { int radius = f->kind == 3 ? S(4) : b.w / 2; d_round(b, radius, f->on ? accent : p->themed ? T.field : 0xFFFFFF, 256); d_edge(b, radius, active ? accent : 0x8A94A8, 256); if (f->on) d_round((struct rect){ b.x + S(6), b.y + S(6), b.w - S(12), b.h - S(12) }, S(3), 0xFFFFFF, 256); break; }
            draw_field(b, f->value, strlen(f->value), strlen(f->value), false, active, t2->at ? p->text + t2->at : NULL, f->kind == 5, p->themed ? T.field : 0xFFFFFF, p->themed ? T.text : 0x1C1F2A);
            break;
        }
        case K_TEXT: {
            int n = least(t2->n, 255);
            memcpy(s, p->text + t2->at, n); s[n] = 0;
            bool hot = t2->link >= 0 && (t2->link == hover_link || (focus == 3 && focus_at == t2->link));
            if (t2->back) d_round((struct rect){ x - S(3), y, t2->w + S(6), t2->h - S(1) }, S(4), p->themed ? T.text : 0x5A6B8C, 28);
            if (focus == 3 && focus_at == t2->link && t2->link >= 0) d_round((struct rect){ x - S(3), y - S(1), t2->w + S(6), t2->h + S(1) }, S(4), accent, 60);
            d_text(t2->font, x, y + S(1), s, t2->color, 256);
            if (t2->under || hot) d_fill((struct rect){ x, y + text_height(t2->font) + S(1), t2->w, gfx_scale }, t2->color, hot ? 256 : 150);
            if (t2->strike) d_fill((struct rect){ x, y + text_height(t2->font) / 2 + S(2), t2->w, gfx_scale }, t2->color, 256);
            break;
        }
        }
    }
    if (t->scroll.limit > 0) {                      /* where we are in it */
        int h = most((long)r.h * r.h / most(p->height, 1), S(28)), y = (long)(r.h - h) * clamp(t->scroll.at >> 16, 0, t->scroll.limit) / t->scroll.limit;
        d_round((struct rect){ r.x + r.w - S(8), r.y + y, S(5), h }, S(2), p->themed ? T.text : 0x20242E, 90);
    }
    if (t->app) {
        struct rect b = { r.x + S(12), r.y + S(12), r.w - S(24), S(62) };
        d_shadow((struct rect){ b.x, b.y + S(2), b.w, b.h }, S(8), S(12), 100);
        d_round(b, S(8), T.card, 256); d_edge(b, S(8), T.line, 256);
        d_image(&icons[I_BROWSER], (struct rect){ b.x + S(12), b.y + S(15), S(32), S(32) }, S(7), 256);
        d_text_fit(BOLD, b.x + S(56), b.y + S(12), b.w - S(68), "This is an app, not a page", T.text, 256);
        d_text_fit(SMALL, b.x + S(56), b.y + S(34), b.w - S(68), "It needs the full engine, which Chiral does not have yet. This is all that shows without it.", T.dim, 256);
    }
    if (hover_link >= 0 || status[0]) {
        const char *u = hover_link >= 0 && hover_link < p->link_n ? p->text + p->links[hover_link] : status;
        strlcpy(s, u, 120);
        int w = least(text_width(SMALL, s, -1) + S(16), r.w * 3 / 4);
        struct rect b = { r.x + S(6), r.y + r.h - S(30), w, S(24) };
        d_round(b, S(6), T.card, 245); d_edge(b, S(6), T.line, 256);
        d_text_fit(SMALL, b.x + S(8), b.y + S(5), b.w - S(14), s, T.text, 256);
    }
    clip_back(old);
}
static void draw_part(struct rect in, int k, bool usable) {
    struct rect r = move(part_rect(k), in.x, in.y);
    if (hover_part == k && usable) d_round(r, S(6), T.text, press_part == k ? 50 : 26);
    int cx = r.x + r.w / 2, cy = r.y + r.h / 2, a = usable ? 256 : 80, w = S(3) / 2;
    if (k == B_BACK || k == B_NEXT) { int d = k == B_BACK ? 1 : -1; d_line(cx + d * S(3), cy - S(6), cx - d * S(3), cy, w, T.text, a); d_line(cx - d * S(3), cy, cx + d * S(3), cy + S(6), w, T.text, a); }
    else if (k == B_AGAIN) {
        if (cur() && cur()->loading) { d_line(cx - S(5), cy - S(5), cx + S(5), cy + S(5), w, T.text, 256); d_line(cx + S(5), cy - S(5), cx - S(5), cy + S(5), w, T.text, 256); }
        else { d_edge((struct rect){ cx - S(7), cy - S(7), S(14), S(14) }, S(7), T.text, 256); d_fill((struct rect){ cx + S(1), cy - S(8), S(8), S(8) }, hover_part == k ? mix(T.bar, T.text, 26) : T.bar, 256); d_line(cx + S(1), cy - S(7), cx + S(6), cy - S(7), w, T.text, 256); d_line(cx + S(6), cy - S(7), cx + S(6), cy - S(2), w, T.text, 256); }
    }
    else if (k == B_NEW) { d_line(cx - S(5), cy, cx + S(5), cy, w, T.text, 256); d_line(cx, cy - S(5), cx, cy + S(5), w, T.text, 256); }
    else if (k == B_STAR) {
        static const signed char p[10][2] = { {0,-8},{2,-3},{8,-3},{3,1},{5,7},{0,3},{-5,7},{-3,1},{-8,-3},{-2,-3} };
        bool yes = cur() && cur()->starred;
        for (int i = 0; i < 10; i++) { int j = (i + 1) % 10; d_line(cx + S(p[i][0]), cy + S(p[i][1]), cx + S(p[j][0]), cy + S(p[j][1]), w, yes ? AMBER : T.text, a); }
        if (yes) for (int i = 0; i < 10; i++) d_line(cx, cy, cx + S(p[i][0]) * 7 / 8, cy + S(p[i][1]) * 7 / 8, S(4), AMBER, 256);
    }
}
static void draw(struct window *w, struct rect in) {
    (void)w;
    struct tab *t = cur();
    char s[96];
    view_w = in.w; view_h = in.h;
    d_fill((struct rect){ in.x, in.y, in.w, STRIP }, mix(T.bar, 0, settings.ui_light ? 16 : 50), 256);
    d_fill((struct rect){ in.x, in.y + STRIP, in.w, BAR }, T.bar, 256);
    for (int i = 0; i < tab_n; i++) {
        struct rect r = move(tab_rect(i), in.x, in.y), old;
        if (i == now) { d_round((struct rect){ r.x, r.y, r.w, r.h + S(8) }, S(8), T.bar, 256); d_fill((struct rect){ r.x, in.y + STRIP, r.w, S(8) }, T.bar, 256); }
        else if (hover_part == B_TAB + i) d_round((struct rect){ r.x, r.y, r.w, r.h - S(4) }, S(8), T.text, 20);
        const char *name = tabs[i]->loading && !tabs[i]->title[0] ? "Loading" : tabs[i]->title[0] ? tabs[i]->title : tabs[i]->url;
        old = clip_in(r);
        d_text_fit(SMALL, r.x + S(12), r.y + S(9), r.w - S(42), name, i == now ? T.text : T.dim, tabs[i]->cold ? 170 : 256);
        clip_back(old);
        if (r.w > S(60) || i == now) {
            struct rect x = move(part_rect(B_SHUT + i), in.x, in.y);
            if (hover_part == B_SHUT + i) d_round(x, S(5), T.text, 40);
            int cx = x.x + x.w / 2, cy = x.y + x.h / 2;
            d_line(cx - S(3), cy - S(3), cx + S(3), cy + S(3), S(3) / 2, T.dim, 256); d_line(cx + S(3), cy - S(3), cx - S(3), cy + S(3), S(3) / 2, T.dim, 256);
        }
    }
    draw_part(in, B_NEW, tab_n < MAX_TABS);
    if (!t) return;
    draw_part(in, B_BACK, t->past_at > 0); draw_part(in, B_NEXT, t->past_at + 1 < t->past_n); draw_part(in, B_AGAIN, true); draw_part(in, B_STAR, !has(t->url, "chiral:"));
    struct rect a = move(part_rect(B_ADDRESS), in.x, in.y);
    if (focus == 1) draw_field(a, address, address_n, address_cur, address_all, true, "Search, or type an address", false, T.field, T.text);
    else {
        bool web = has(t->url, "http");
        d_round(a, S(6), T.field, hover_part == B_ADDRESS ? 256 : 200);
        int x = a.x + S(10), y = a.y + (a.h - text_height(BODY)) / 2, cy = a.y + a.h / 2;
        if (web && !t->loading) {
            if (t->secure) { d_edge((struct rect){ x + S(2), cy - S(6), S(6), S(8) }, S(3), GREEN, 256); d_round((struct rect){ x, cy - S(1), S(10), S(7) }, S(2), GREEN, 256); x += S(18); }
            else x = d_text(BOLD, x, y, "Not secure", AMBER, 256) + S(8);
        }
        const char *u = !strcmp(t->url, "chiral:start") ? "Search, or type an address" : has(t->url, "https://") ? t->url + 8 : has(t->url, "http://") ? t->url + 7 : t->url;
        strlcpy(s, u, sizeof s);
        d_text_fit(BODY, x, y, a.x + a.w - S(10) - x, s, web ? T.text : T.dim, 256);
    }
    struct rect m = move(part_rect(B_MEMORY), in.x, in.y);
    if (hover_part == B_MEMORY) d_round(m, S(6), T.text, 26);
    amount(s, sizeof s, tab_memory(t));
    d_text_mid(SMALL, m, s, T.dim, 256);
    struct rect r = { in.x, in.y + TOP, in.w, in.h - TOP };
    d_fill((struct rect){ in.x, r.y - gfx_scale, in.w, gfx_scale }, T.line, 200);
    draw_page(t, r);
    if (t->loading || load_bar.v) d_fill((struct rect){ in.x, r.y - S(2), in.w * clamp(P(load_bar), 0, 256) / 256, S(3) }, accent, 256);
}

/* --- Mouse and keys ---------------------------------------------------------------------------------- */
static struct item *item_at(struct tab *t, int x, int y) {
    if (y < TOP) return NULL;
    y += (t->scroll.at >> 16) - TOP;
    for (int i = t->page.item_n - 1; i >= 0; i--) { struct item *q = &t->page.items[i]; if (q->kind != K_FILL && q->link >= 0 && inside((struct rect){ q->x, q->y, q->w, q->h }, x, y)) return q; }
    return NULL;
}
static void send_form(struct tab *t, int from) {
    struct page *p = &t->page;
    int f = p->fields[from].form;
    if (f < 0 || f >= p->form_n) return;
    if (p->forms[f].post) { shell_card(I_BROWSER, "This form changes something on the website", "Chiral can only send searches so far"); return; }
    static char u[MAX_URL];
    out.s = u; out.n = 0; out.room = MAX_URL;
    for (const char *a = p->text + p->forms[f].action; *a && *a != '?' && *a != '#'; a++) { char c[2] = { *a, 0 }; put(c); }
    bool any = false;
    for (int i = 0; i < p->field_n; i++) {
        struct field *q = &p->fields[i];
        if (q->form != f || !q->name || ((q->kind == 3 || q->kind == 4) && !q->on) || (q->kind == 2 && i != from) || q->kind == 9) continue;
        put(any ? "&" : "?"); any = true;
        put_url(p->text + q->name); put("="); put_url(q->value);
    }
    static char copy[MAX_URL];
    strlcpy(copy, u, MAX_URL);
    go_to(copy);
}
static void follow(struct tab *t, int link, bool new_tab) {
    if (link < 0 || link >= t->page.link_n) return;
    static char u[MAX_URL];
    strlcpy(u, t->page.text + t->page.links[link], MAX_URL);
    if (has(u, "mailto:") || has(u, "tel:")) { clip_copy(u, strlen(u)); shell_card(I_BROWSER, "Copied that address", u); return; }
    int n = 0;
    while (u[n] && u[n] != '#') n++;
    if (u[n] == '#' && !strncmp(u, t->url, n) && (!t->url[n] || t->url[n] == '#') && !new_tab) { remember(t, u); strlcpy(t->url, u, MAX_URL); jump(t); changed(); return; }
    if (new_tab) tab_new(u); else go_to(u);
}
static void address_open(void) {
    struct tab *t = cur();
    strlcpy(address, t && strcmp(t->url, "chiral:start") ? t->url : "", MAX_URL);
    address_n = address_cur = strlen(address); address_all = address_n > 0; focus = 1;
}
static int menu_link;
static void see_source(struct tab *t) {
    if (!t->source) return;
    size_t n = t->source_n;
    u8 *copy = pages_alloc(n / PAGE + 1);
    if (!copy) return;
    memcpy(copy, t->source, n);
    char title[80]; ksnprintf(title, sizeof title, "Source: %s", t->title);
    struct tab *s = tab_new("chiral:about");
    if (!s) { pages_free(copy, n / PAGE + 1); return; }
    drop_source(s);
    s->source = copy; s->source_pages = n / PAGE + 1; s->source_n = n; s->plain = true;
    page_drop(&s->page); strlcpy(s->title, title, sizeof s->title);
    lay_out(s);
    changed();
}
static void menu(int i) {
    struct tab *t = cur();
    if (!t) return;
    if (menu_link >= 0) { if (i == 0) follow(t, menu_link, true); else if (menu_link < t->page.link_n) { const char *u = t->page.text + t->page.links[menu_link]; clip_copy(u, strlen(u)); } return; }
    if (i == 0) step(-1);
    if (i == 1) load(t, t->url);
    if (i == 2) { if (has(t->url, "file:")) notes_open(t->url + 5); else see_source(t); }
}
static void mouse(struct window *w, enum mouse_kind kind, int x, int y) {
    struct tab *t = cur();
    int part = kind == M_LEAVE ? 0 : part_at(x, y);
    struct item *q = t && kind != M_LEAVE ? item_at(t, x, y) : NULL;
    int link = q && (q->kind == K_TEXT || q->kind == K_PICTURE) ? q->link : -1;
    if (part != hover_part || link != hover_link) { hover_part = part; hover_link = link; w->dirty = true; }
    if (!t) return;
    if (kind == M_DOWN || kind == M_DOUBLE) {
        w->dirty = true;
        press_part = part; press_link = q ? q->link : -1;
        if (q && q->kind == K_BUTTON) press_part = -2;
        if (part == B_ADDRESS) {
            if (focus != 1) address_open();
            else { int px = x - part_rect(B_ADDRESS).x - S(10); address_cur = 0; while (address_cur < address_n && text_width(BODY, address, address_cur + 1) < px) address_cur++; address_all = kind == M_DOUBLE; }
            return;
        }
        if (part >= B_TAB && part < B_SHUT) look_at(part - B_TAB);
        focus = 0;
        if (q && q->kind == K_FIELD) {
            struct field *f = &t->page.fields[q->link];
            if (f->kind == 3) f->on = !f->on;
            else if (f->kind == 4) { for (int i = 0; i < t->page.field_n; i++) { struct field *o = &t->page.fields[i]; if (o->kind == 4 && o->form == f->form && !strcmp(t->page.text + o->name, t->page.text + f->name)) o->on = false; } f->on = true; }
            else { focus = 2; focus_at = q->link; }
        }
    }
    if (kind == M_UP) {
        int was = press_part;
        press_part = 0; w->dirty = true;
        if (was == -2 && q && q->kind == K_BUTTON && q->link == press_link) { send_form(t, q->link); return; }
        if (was != part) return;
        if (part >= B_SHUT) { tab_close(part - B_SHUT); return; }
        if (part == B_BACK) step(-1);
        else if (part == B_NEXT) step(1);
        else if (part == B_AGAIN) { if (t->loading) t->f.cancel = true; else { t->want_scroll = t->scroll.at >> 16; load(t, t->url); } }
        else if (part == B_STAR && !has(t->url, "chiral:")) mark(t);
        else if (part == B_NEW) { tab_new("chiral:start"); address_open(); }
        else if (part == B_MEMORY) { char a[64], b[72]; amount(a, sizeof a, web_memory()); ksnprintf(b, sizeof b, "%d scripts skipped, %d ads or trackers blocked", t->page.scripts, t->page.blocked); char c[48]; ksnprintf(c, sizeof c, "All tabs: %s", a); shell_card(I_BROWSER, c, b); }
        else if (!part && link >= 0 && link == press_link) follow(t, link, ctrl_down);
    }
    if (kind == M_RIGHT && y >= TOP) {
        menu_link = link;
        int sx = w->x + x, sy = w->y + TITLE_H + y;
        if (link >= 0) { static const char *const items[] = { "Open in a new tab", "Copy its address" }; shell_menu(sx, sy, items, 2, menu); }
        else { const char *items[] = { "Back", "Load again", has(t->url, "file:") ? "Change it in Notes" : "What it is made of" }; shell_menu(sx, sy, items, 3, menu); }
    }
}
static void wheel(struct window *w, int notches) { (void)w; if (cur()) scroll_wheel(&cur()->scroll, notches); }
static void insert(char *s, int *n, int *at, int room, char c) { if (*n + 1 >= room) return; memmove(s + *at + 1, s + *at, *n - *at + 1); s[(*at)++] = c; (*n)++; }
static void next_link(struct tab *t, int by) {
    int first = focus == 3 ? focus_at : -1, n = t->page.link_n;
    if (!n) return;
    int to = first < 0 ? by > 0 ? 0 : n - 1 : (first + by + n) % n;
    if (focus != 3) for (int i = 0; i < t->page.item_n; i++) { struct item *q = &t->page.items[i]; if (q->kind == K_TEXT && q->link >= 0 && q->y >= t->scroll.at >> 16) { to = q->link; break; } }     /* start with what is in view */
    focus = 3; focus_at = to;
    for (int i = 0; i < t->page.item_n; i++) { struct item *q = &t->page.items[i]; if (q->kind != K_FIELD && q->kind != K_BUTTON && q->link == to) { scroll_show(&t->scroll, q->y - S(40), q->y + q->h + S(40), view_h - TOP); break; } }
}
static void key(struct window *w, int k) {
    struct tab *t = cur();
    w->dirty = true;
    if (!t) return;
    if (k == CTRL('t')) { tab_new("chiral:start"); address_open(); return; }
    if (k == CTRL('w')) { tab_close(now); return; }
    if (k == CTRL('l')) { address_open(); return; }
    if (k == CTRL('r')) { t->want_scroll = t->scroll.at >> 16; load(t, t->url); return; }
    if (k == CTRL('d')) { if (!has(t->url, "chiral:")) mark(t); return; }
    if (k == CTRL('u')) { see_source(t); return; }
    if (k == KEY_BACK || k == KEY_FORWARD) { step(k == KEY_BACK ? -1 : 1); return; }
    if (focus == 1) {
        if (k == 27) { focus = 0; return; }
        if (k == '\n') { static char go[MAX_URL]; strlcpy(go, address, MAX_URL); focus = 0; web_go(go); return; }
        if (k == CTRL('a')) { address_all = true; return; }
        if (k == CTRL('c')) { clip_copy(address, address_n); return; }
        if (address_all && (k == '\b' || k == KEY_DELETE || k == CTRL('v') || (k >= 32 && k < 127))) { address_n = address_cur = 0; address[0] = 0; address_all = false; if (k == '\b' || k == KEY_DELETE) return; }
        if (k == KEY_LEFT || k == KEY_HOME) { address_cur = k == KEY_HOME || address_all ? 0 : most(address_cur - 1, 0); address_all = false; return; }
        if (k == KEY_RIGHT || k == KEY_END) { address_cur = k == KEY_END || address_all ? address_n : least(address_cur + 1, address_n); address_all = false; return; }
        if (k == '\b' && address_cur) { memmove(address + address_cur - 1, address + address_cur, address_n - address_cur + 1); address_cur--; address_n--; }
        else if (k == KEY_DELETE && address_cur < address_n) { memmove(address + address_cur, address + address_cur + 1, address_n - address_cur); address_n--; }
        else if (k == CTRL('v')) { static char c[MAX_CLIP]; int n = clip_get(c); for (int i = 0; i < n; i++) if (c[i] >= 32 && c[i] < 127) insert(address, &address_n, &address_cur, MAX_URL, c[i]); }
        else if (k >= 32 && k < 127) insert(address, &address_n, &address_cur, MAX_URL, k);
        return;
    }
    if (focus == 2 && focus_at < t->page.field_n) {
        struct field *f = &t->page.fields[focus_at];
        int n = strlen(f->value);
        if (k == 27) { focus = 0; return; }
        if (k == '\n') { send_form(t, focus_at); return; }
        if (k == '\t') { for (int i = 1; i <= t->page.field_n; i++) { int j = (focus_at + i) % t->page.field_n; if (t->page.fields[j].kind == 0 || t->page.fields[j].kind == 5) { focus_at = j; break; } } return; }
        t->typed = true;
        if (k == '\b' && n) f->value[n - 1] = 0;
        else if (k == CTRL('v')) { static char c[MAX_CLIP]; int m = clip_get(c); for (int i = 0; i < m && n < 78; i++) if (c[i] >= 32 && c[i] < 127) { f->value[n++] = c[i]; f->value[n] = 0; } }
        else if (k >= 32 && k < 127 && n < 78) { f->value[n] = k; f->value[n + 1] = 0; }
        return;
    }
    int page = view_h - TOP - S(48);
    switch (k) {
    case '\t': next_link(t, 1); break;
    case '\n': if (focus == 3) follow(t, focus_at, false); break;
    case 27: if (t->loading) t->f.cancel = true; focus = 0; break;
    case '\b': step(-1); break;
    case KEY_UP: t->scroll.v = clamp(t->scroll.v / 65536 - S(420), -S(4000), S(4000)) * 65536; break;
    case KEY_DOWN: t->scroll.v = clamp(t->scroll.v / 65536 + S(420), -S(4000), S(4000)) * 65536; break;
    case ' ': t->scroll.v = clamp(page * 6, 0, 30000) * 65536; break;
    case KEY_HOME: t->scroll.at = t->scroll.v = 0; break;
    case KEY_END: t->scroll.at = t->scroll.limit * 65536; t->scroll.v = 0; break;
    }
}

/* --- Every frame: what arrived, what comes next, what can go to sleep ------------------------------------- */
static bool pictures(struct tab *t) {
    struct page *p = &t->page;
    bool new = false;
    if (t->pic_at >= 0) {
        if (t->pic.state != F_DONE && t->pic.state != F_FAILED) return false;
        struct shot *s = t->pic_at < p->shot_n ? &p->shots[t->pic_at] : NULL;
        if (s) {
            int w = clamp(s->w ? s->w : p->width, 1, S(900));
            if (s->w <= S(120) && !s->h) w = S(900);
            bool ok = t->pic.state == F_DONE && t->pic.status < 400 && picture_load(&s->p, t->pic.data, t->pic.n, w > S(120) ? w : S(900) < p->width ? S(900) : p->width);
            s->state = ok ? 2 : 3;
            new = true;
        }
        fetch_free(&t->pic);
        t->pic_at = -1;
    }
    for (int i = 0; i < p->shot_n; i++) {
        struct shot *s = &p->shots[i];
        if (s->state) continue;
        const char *u = p->text + s->url;
        if (page_memory(p) > 12u << 20 || web_memory() > LIMIT) { s->state = 3; new = true; continue; }
        if (has(u, "file:")) {
            fs_lock();
            struct file *f = fs_find(u + 5);
            s->state = f && f->size && fs_data(f) && picture_load(&s->p, fs_data(f), f->size, least(p->width, S(900))) ? 2 : 3;
            fs_unlock();
            new = true;
            break;
        }
        if (!has(u, "http")) { s->state = 3; new = true; continue; }
        s->state = 1; t->pic_at = i;
        fetch_start(&t->pic, u);
        break;
    }
    return new;
}
static bool tick(struct window *w) {
    struct rect in = window_inside(w);
    view_w = in.w; view_h = in.h;
    bool again = false;
    struct tab *t = cur();
    if (view_w != seen_w) { seen_w = view_w; width_at = ticks; }
    for (int i = 0; i < tab_n; i++) {
        struct tab *q = tabs[i];
        if (q->loading && (q->f.state == F_DONE || q->f.state == F_FAILED)) { if (q == t) { spring_to(&load_bar, 256); } arrived(q); again = true; if (i >= tab_n) return true; }
        if (q != t && ticks - q->left_at > 4 * HZ && !q->cold && q->source) { freeze(q); again = true; }
    }
    if (!(t = cur())) return true;
    if (t->source && t->page.width != page_width() && ticks - width_at > HZ / 8) { int at = t->scroll.at >> 16, h = most(t->page.height, 1); lay_out(t); t->scroll.at = clamp((long)at * t->page.height / h, 0, t->scroll.limit) * 65536; again = true; }
    t->scroll.limit = most(t->page.height - (view_h - TOP), 0);
    if (!t->loading && t->source && pictures(t) && !t->relayout_at) t->relayout_at = ticks + (t->pic_at >= 0 ? HZ / 3 : 0);
    if (t->relayout_at && ticks >= t->relayout_at) { lay_out(t); again = true; }
    if (t->loading && t->f.n && load_bar.to < 220 * 65536) spring_to(&load_bar, 220);
    if (!t->loading && load_bar.to == 256 * 65536 && load_bar.at == load_bar.to) { spring_set(&load_bar, 0); again = true; }
    return again | scroll_step(&t->scroll) | spring_step(&load_bar);
}
const struct app app_browser = { "Browser", I_BROWSER, 820, 560, false, opened, draw, mouse, wheel, key, tick, closed };

static void cmd_open(char *a) { if (!*a) { error("open", "say an address or a file"); return; } if (!windows[A_BROWSER].app) { error("open", "the browser needs the desktop, and this computer started without a screen"); return; } if (!windows[A_BROWSER].open) web_open("chiral:start"); web_go(a); }
static void cmd_tabs(char *a) {
    (void)a;
    for (int i = 0; i < tab_n; i++) {
        const struct tab *t = tabs[i];
        int seen = 0;
        char name[70], url[76];
        strlcpy(name, t->title, sizeof name); strlcpy(url, t->url, sizeof url);
        for (int k = 0; k < t->page.shot_n; k++) seen += t->page.shots[k].state == 2;
        kprintf("%c%d %s %lu KB, %d down, %d pictures, %d blocked%s\n   %s\n   %s\n", i == now ? '*' : ' ', i + 1, t->loading ? "loading" : t->cold ? "frozen" : "awake", tab_memory(t) >> 10, t->scroll.at >> 16, seen, t->page.blocked, t->app ? ", app" : "", name, url);
    }
    kprintf("%d tabs use %lu KB of %u MB\n", tab_n, web_memory() >> 10, LIMIT >> 20);
}
LOCAL_COMMAND(tabs, "tabs", "what the browser's tabs use", cmd_tabs);
LOCAL_COMMAND(open, "open ADDRESS", "open a page in the browser", cmd_open);
