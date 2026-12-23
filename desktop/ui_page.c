/* Reading HTML and putting it in place, in one pass from top to bottom: words go
 * on the line until it is full, then the line is finished and the next begins.
 * There is no tree of the page in memory, only the finished pieces. That is
 * why it is small, and also why pages with clever layouts look simpler here.
 * JavaScript is skipped and counted, never run. */
#include "page.h"

/* --- Memory that grows ------------------------------------------------------------- */
#define MAX_WORDS (8u << 20)
static bool room(void **p, size_t *pages, size_t used, size_t want) {
    if (want <= *pages * PAGE) return true;
    size_t more = (want + want / 2) / PAGE + 2;
    if (more * PAGE > MAX_WORDS) return false;
    void *m = pages_alloc(more);
    if (!m) return false;
    if (*p) { memcpy(m, *p, used); pages_free(*p, *pages); }
    *p = m; *pages = more;
    return true;
}
static char low(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static bool is_space(char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f'; }
static bool same(const char *a, int n, const char *b) { int i = 0; for (; i < n && b[i]; i++) if (low(a[i]) != b[i]) return false; return i == n && !b[i]; }
static bool contains(const char *s, int n, const char *what) { int l = strlen(what); for (int i = 0; i + l <= n; i++) { int k = 0; while (k < l && low(s[i + k]) == what[k]) k++; if (k == l) return true; } return false; }

/* --- Ads and trackers: a short list of those that are everywhere -------------------- */
static const char *const ads[] = { "doubleclick.net", "googlesyndication.com", "googleadservices.com", "google-analytics.com", "googletagmanager.com", "googletagservices.com", "adservice.google.com",
    "amazon-adsystem.com", "adnxs.com", "adsrvr.org", "criteo.com", "criteo.net", "taboola.com", "outbrain.com", "rubiconproject.com", "pubmatic.com", "openx.net", "casalemedia.com", "indexww.com",
    "moatads.com", "scorecardresearch.com", "quantserve.com", "quantcount.com", "chartbeat.com", "chartbeat.net", "hotjar.com", "mixpanel.com", "segment.com", "segment.io", "facebook.net", "connect.facebook.com",
    "ads-twitter.com", "analytics.twitter.com", "ads.linkedin.com", "bat.bing.com", "clarity.ms", "adform.net", "smartadserver.com", "advertising.com", "yieldmo.com", "sharethrough.com", "3lift.com", "bidswitch.net",
    "demdex.net", "omtrdc.net", "everesttech.net", "bluekai.com", "krxd.net", "rlcdn.com", "tapad.com", "mathtag.com", "zedo.com", "revcontent.com", "mgid.com", "media.net", "nr-data.net", "newrelic.com", "optimizely.com",
    "fullstory.com", "mouseflow.com", "crazyegg.com", "pixel.wp.com", "stats.wp.com", "analytics.yahoo.com", "ads.yahoo.com", "analytics.tiktok.com", "ads.tiktok.com", "tr.snapchat.com", "ct.pinterest.com", "teads.tv", "adroll.com" };
bool ad_host(const char *url) {
    const char *h = url;
    while (*h && *h != ':') h++;
    if (strncmp(h, "://", 3)) return false;
    h += 3;
    int n = 0;
    while (h[n] && h[n] != '/' && h[n] != ':' && h[n] != '?') n++;
    for (size_t i = 0; i < sizeof ads / sizeof *ads; i++) {
        int l = strlen(ads[i]);
        if (n >= l && same(h + n - l, l, ads[i]) && (n == l || h[n - l - 1] == '.')) return true;
    }
    return false;
}

/* --- What each tag means ----------------------------------------------------------------- */
enum { T_NONE, T_BLOCK, T_P, T_H1, T_H2, T_H3, T_UL, T_OL, T_LI, T_DL, T_DD, T_PRE, T_QUOTE, T_CENTER, T_TABLE, T_TR, T_TD, T_TH, T_CAPTION, T_A, T_BOLD, T_CODE, T_UNDER, T_STRIKE, T_SMALL, T_FONT, T_SPAN, T_BUTTON, T_LABEL,
    T_BR, T_HR, T_IMG, T_INPUT, T_FORM, T_TITLE, T_SKIP, T_STYLE, T_SCRIPT, T_BASE, T_BODY, T_TEXTAREA, T_SELECT, T_FRAME, T_MEDIA, T_NOSCRIPT };
static const struct { const char *name; u8 tag; } tags[] = {
    { "div", T_BLOCK }, { "p", T_P }, { "span", T_SPAN }, { "a", T_A }, { "li", T_LI }, { "ul", T_UL }, { "ol", T_OL }, { "td", T_TD }, { "tr", T_TR }, { "th", T_TH }, { "table", T_TABLE }, { "caption", T_CAPTION },
    { "h1", T_H1 }, { "h2", T_H2 }, { "h3", T_H3 }, { "h4", T_H3 }, { "h5", T_H3 }, { "h6", T_H3 }, { "b", T_BOLD }, { "strong", T_BOLD }, { "em", T_SPAN }, { "i", T_SPAN }, { "img", T_IMG }, { "br", T_BR }, { "hr", T_HR },
    { "section", T_BLOCK }, { "article", T_BLOCK }, { "header", T_BLOCK }, { "footer", T_BLOCK }, { "main", T_BLOCK }, { "nav", T_BLOCK }, { "aside", T_BLOCK }, { "figure", T_BLOCK }, { "figcaption", T_BLOCK }, { "address", T_BLOCK },
    { "details", T_BLOCK }, { "summary", T_BLOCK }, { "fieldset", T_BLOCK }, { "legend", T_BLOCK }, { "dl", T_DL }, { "dt", T_BLOCK }, { "dd", T_DD }, { "pre", T_PRE }, { "blockquote", T_QUOTE }, { "center", T_CENTER },
    { "code", T_CODE }, { "kbd", T_CODE }, { "samp", T_CODE }, { "tt", T_CODE }, { "u", T_UNDER }, { "ins", T_UNDER }, { "s", T_STRIKE }, { "del", T_STRIKE }, { "strike", T_STRIKE }, { "small", T_SMALL }, { "sub", T_SMALL }, { "sup", T_SMALL }, { "font", T_FONT },
    { "form", T_FORM }, { "input", T_INPUT }, { "button", T_BUTTON }, { "label", T_LABEL }, { "textarea", T_TEXTAREA }, { "select", T_SELECT }, { "title", T_TITLE }, { "style", T_STYLE }, { "script", T_SCRIPT }, { "noscript", T_NOSCRIPT },
    { "svg", T_SKIP }, { "template", T_SKIP }, { "math", T_SKIP }, { "object", T_SPAN }, { "iframe", T_FRAME }, { "video", T_MEDIA }, { "audio", T_MEDIA }, { "canvas", T_SPAN }, { "base", T_BASE }, { "body", T_BODY }, { "picture", T_SPAN } };
static bool is_block(int t) { return (t >= T_BLOCK && t <= T_CAPTION) || t == T_FORM; }

/* --- Colors ---------------------------------------------------------------------------------- */
#define NO_COLOR 0xFFFFFFFFu
static int hex(char c) { c = low(c); return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static u32 color_of(const char *s, int n) {
    static const struct { const char *name; u32 v; } names[] = { { "black", 0 }, { "white", 0xFFFFFF }, { "red", 0xFF0000 }, { "green", 0x008000 }, { "blue", 0x0000FF }, { "gray", 0x808080 }, { "grey", 0x808080 }, { "yellow", 0xFFFF00 },
        { "orange", 0xFFA500 }, { "purple", 0x800080 }, { "navy", 0x000080 }, { "teal", 0x008080 }, { "maroon", 0x800000 }, { "silver", 0xC0C0C0 }, { "pink", 0xFFC0CB }, { "brown", 0xA52A2A }, { "lightgray", 0xD3D3D3 }, { "lightgrey", 0xD3D3D3 },
        { "darkgray", 0xA9A9A9 }, { "whitesmoke", 0xF5F5F5 }, { "lightblue", 0xADD8E6 }, { "darkblue", 0x00008B }, { "crimson", 0xDC143C }, { "gold", 0xFFD700 }, { "tomato", 0xFF6347 }, { "lightyellow", 0xFFFFE0 }, { "beige", 0xF5F5DC }, { "ivory", 0xFFFFF0 } };
    while (n && is_space(*s)) { s++; n--; }
    while (n && is_space(s[n - 1])) n--;
    if (n && *s == '#') {
        int d[8], k = 0;
        for (int i = 1; i < n && k < 8; i++) { int h = hex(s[i]); if (h < 0) break; d[k++] = h; }
        if (k == 3 || k == 4) return RGB(d[0] * 17, d[1] * 17, d[2] * 17);
        if (k >= 6) return RGB(d[0] << 4 | d[1], d[2] << 4 | d[3], d[4] << 4 | d[5]);
        return NO_COLOR;
    }
    if (n > 4 && same(s, 3, "rgb")) {
        int v[4] = { 0, 0, 0, -1 }, k = 0, i = 3;
        while (i < n && s[i] != '(') i++;
        for (i++; i < n && k < 4 && s[i] != ')'; i++) {
            if (s[i] >= '0' && s[i] <= '9') { if (v[k] < 0) v[k] = 0; if (v[k] < 1000) v[k] = v[k] * 10 + s[i] - '0'; } else if (s[i] == '.' && k == 3) { if (v[3] <= 0) { v[3] = i + 1 < n && s[i + 1] > '2' ? 1 : 0; } break; }
            else if (k < 3 && i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '9' && s[i - 1] != '(') k++;
            else if (s[i] == ',' || s[i] == '/') { if (i + 1 < n && s[i + 1] == '.') { v[3] = s[i + 2] > '2'; break; } if (k == 2) { k = 3; v[3] = 1; int q = i + 1; while (q < n && is_space(s[q])) q++; if (q < n && s[q] == '0' && (q + 1 >= n || s[q + 1] != '.' || s[q + 2] < '3')) v[3] = 0; break; } }
        }
        return v[3] ? RGB(clamp(v[0], 0, 255), clamp(v[1], 0, 255), clamp(v[2], 0, 255)) : NO_COLOR;
    }
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) if (same(s, n, names[i].name)) return names[i].v;
    return NO_COLOR;
}

/* --- The looks a page may ask for (a little CSS) ------------------------------------------------ */
struct look { u32 color, back; signed char bold, center, under, size, hide; };  /* -1: does not say. center: 0 left, 1 middle, 2 right */
static const struct look plain_look = { NO_COLOR, NO_COLOR, -1, -1, -1, -1, -1 };
static struct rule { char kind; u32 name; u8 tag; struct look look; } rules[400];    /* kind: t tag, . class, # id. name: a hash */
static int rule_n;
static u32 hash_tag(const char *s, int n) { u32 h = 5381; for (int i = 0; i < n && i < 11; i++) h = h * 33 + (u8)low(s[i]); return h; }
static u32 hash_name(const char *s, int n) { u32 h = 5381; for (int i = 0; i < n; i++) h = h * 33 + (u8)s[i]; return h; }
u32 place_name(const char *name) { return hash_name(name, strlen(name)); }
static void read_look(const char *s, int n, struct look *l) {
    for (int i = 0; i < n; ) {
        while (i < n && (is_space(s[i]) || s[i] == ';')) i++;
        int k = i;
        while (i < n && s[i] != ':' && s[i] != ';') i++;
        int kn = i - k;
        while (kn && is_space(s[k + kn - 1])) kn--;
        if (i >= n || s[i] == ';') continue;
        int v = ++i, depth = 0;
        while (i < n && (s[i] != ';' || depth)) { if (s[i] == '(') depth++; if (s[i] == ')') depth--; i++; }
        while (v < i && is_space(s[v])) v++;
        int vn = i - v;
        for (int q = 0; q < vn; q++) if (s[v + q] == '!') vn = q;
        while (vn && is_space(s[v + vn - 1])) vn--;
        const char *p = s + v;
        if (same(s + k, kn, "color")) { u32 c = color_of(p, vn); if (c != NO_COLOR) l->color = c; }
        else if (same(s + k, kn, "background-color") || same(s + k, kn, "background")) {
            int end = 0, d = 0;                     /* "background: red url(...)": only the first word */
            while (end < vn && (!is_space(p[end]) || d)) { if (p[end] == '(') d++; if (p[end] == ')') d--; end++; }
            u32 c = color_of(p, end);
            if (c != NO_COLOR) l->back = c;
        }
        else if (same(s + k, kn, "display")) l->hide = same(p, vn, "none");
        else if (same(s + k, kn, "visibility")) { if (same(p, vn, "hidden")) l->hide = 1; }
        else if (same(s + k, kn, "text-align")) l->center = same(p, vn, "center") ? 1 : same(p, vn, "right") || same(p, vn, "end") ? 2 : 0;
        else if (same(s + k, kn, "font-weight")) l->bold = same(p, vn, "bold") || same(p, vn, "bolder") || (vn == 3 && p[0] >= '6');
        else if (same(s + k, kn, "text-decoration") || same(s + k, kn, "text-decoration-line")) l->under = contains(p, vn, "underline");
        else if (same(s + k, kn, "font-size")) {
            int d = 0, f = 0, q = 0, unit;
            for (; q < vn && p[q] >= '0' && p[q] <= '9' && d < 1000; q++) d = d * 10 + p[q] - '0';
            if (q < vn && p[q] == '.') { q++; if (q < vn && p[q] >= '0' && p[q] <= '9') f = p[q] - '0'; while (q < vn && p[q] >= '0' && p[q] <= '9') q++; }
            unit = same(p + q, vn - q, "px") ? 10 : same(p + q, vn - q, "pt") ? 13 : same(p + q, vn - q, "rem") || same(p + q, vn - q, "em") ? 160 : 0;
            int px = unit ? (d * 10 + f) * unit / 100 : same(p, vn, "small") || same(p, vn, "smaller") ? 12 : same(p, vn, "large") ? 20 : same(p, vn, "x-large") ? 26 : same(p, vn, "xx-large") ? 34 : 0;
            if (px) l->size = px < 13 ? 0 : px < 19 ? 1 : px < 30 ? 2 : 3;
        }
    }
}
static int find_tag(const char *s, int n) { for (size_t i = 0; i < sizeof tags / sizeof *tags; i++) if (same(s, n, tags[i].name)) return tags[i].tag; return T_NONE; }
static void read_css(const char *s, int n) {
    for (int i = 0; i < n; ) {
        while (i < n && is_space(s[i])) i++;
        if (i + 1 < n && s[i] == '/' && s[i + 1] == '*') { for (i += 2; i + 1 < n && !(s[i] == '*' && s[i + 1] == '/'); i++) {} i += 2; continue; }
        if (i + 3 < n && !strncmp(s + i, "<!--", 4)) { i += 4; continue; }
        int start = i;
        while (i < n && s[i] != '{' && s[i] != '}' && s[i] != ';') i++;
        if (i >= n) return;
        if (s[i] != '{') { i++; continue; }
        int names = start, names_end = i, depth = 1, body = ++i;
        while (i < n && depth) { if (s[i] == '{') depth++; if (s[i] == '}') depth--; i++; }
        if (s[names] == '@') {                      /* for other sizes, printing and so on. Look inside only if it is for screens in general */
            if (contains(s + names, names_end - names, "@media") && !contains(s + names, names_end - names, "width") && !contains(s + names, names_end - names, "print") && !contains(s + names, names_end - names, "dark")) i = body;
            continue;
        }
        struct look l = plain_look;
        read_look(s + body, i - 1 - body, &l);
        if (!memcmp(&l, &plain_look, sizeof l)) continue;
        for (int a = names; a < names_end; ) {      /* "a, b, c": each on its own */
            int b = a;
            while (b < names_end && s[b] != ',') b++;
            int from = a, to = b;
            a = b + 1;
            while (from < to && is_space(s[from])) from++;
            while (to > from && is_space(s[to - 1])) to--;
            /* One plain name only. "x y" and "x:hover" need more memory of the page than we keep. */
            int marks = 0;
            bool simple = to > from;
            for (int q = from; q < to; q++) { char c = s[q]; if (c == '.' || c == '#') marks += q > from ? 2 : 1; else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) simple = false; }
            if (!simple || marks > 1 || rule_n == 400) continue;
            char kind = s[from] == '.' || s[from] == '#' ? s[from++] : 't';
            int tag = kind == 't' ? find_tag(s + from, to - from) : 0;
            if (kind == 't' && !tag) continue;
            rules[rule_n++] = (struct rule){ kind, kind == 't' ? hash_tag(s + from, to - from) : hash_name(s + from, to - from), tag, l };
        }
    }
}
static void put_look(struct look *to, const struct look *l) {
    if (l->color != NO_COLOR) to->color = l->color;
    if (l->back != NO_COLOR) to->back = l->back;
    if (l->bold >= 0) to->bold = l->bold;
    if (l->center >= 0) to->center = l->center;
    if (l->under >= 0) to->under = l->under;
    if (l->size >= 0) to->size = l->size;
    if (l->hide >= 0) to->hide = l->hide;
}

/* --- Laying out --------------------------------------------------------------------------------------- */
struct style { u32 color; short link; u8 size; bool bold, code, under, strike, pre, hide, row; u8 align; u32 back; };    /* row: in a menu, laid out in rows */
struct open { u8 tag; bool block, ends_link; struct style before; int left, right, fill, margin, count, top; short table; };
#define DEEP 96
static struct table { int cols, col, x[17], top, bottom, cell_top; bool in_row; } tables[8];
static struct {
    struct page *p;
    const char *s; size_t n, i;
    const char *base; char base_url[MAX_URL];
    struct style now;
    struct open stack[DEEP]; int depth, extra;
    int table_n;
    int left, right, x, y, line_top, line_first, line_h, gap;    /* gap: empty space owed before the next thing */
    bool gap_word, started;                         /* a space is owed before the next word */
    int form;
    u32 name;                                       /* of the tag at hand */
} L;

/* The words have a limit of their own, or a page full of pictures would have no room left for them. */
static bool can(struct page *p, size_t bytes) { return (size_t)(p->item_pages + p->text_pages + p->link_pages) * PAGE + bytes < MAX_WORDS; }
static u32 keep(const char *s, int n) {             /* a string of the page's own */
    struct page *p = L.p;
    if (!can(p, n) || !room((void **)&p->text, &p->text_pages, p->text_n, p->text_n + n + 1)) { p->full = true; return 0; }
    u32 at = p->text_n;
    memcpy(p->text + at, s, n); p->text[at + n] = 0;
    p->text_n += n + 1;
    return at;
}
static struct item *add_item(int kind, int x, int y, int w, int h) {
    static struct item spare;
    struct page *p = L.p;
    if (!can(p, sizeof(struct item)) || !room((void **)&p->items, &p->item_pages, p->item_n * sizeof(struct item), (p->item_n + 1) * sizeof(struct item))) { p->full = true; return &spare; }
    struct item *t = &p->items[p->item_n++];
    *t = (struct item){ .x = x, .y = y, .w = w, .h = h, .kind = kind, .link = -1, .color = L.now.color };
    return t;
}
static int add_link(const char *to) {
    struct page *p = L.p;
    static char full[MAX_URL];
    if (p->link_n == MAX_LINKS || !url_join(full, L.base, to) || !room((void **)&p->links, &p->link_pages, p->link_n * 4, (p->link_n + 1) * 4)) return -1;
    p->links[p->link_n] = keep(full, strlen(full));
    return p->link_n++;
}
static int font_of(const struct style *s) { return s->size == 0 ? SMALL : s->size == 1 ? s->bold ? BOLD : BODY : s->size == 2 ? TITLE : HUGE; }
static void end_line(void) {
    struct page *p = L.p;
    if (!L.started) return;
    int end = L.left;
    for (int i = L.line_first; i < p->item_n; i++) { struct item *t = &p->items[i]; if (t->kind != K_FILL && t->x + t->w > end) end = t->x + t->w; }
    int shift = L.now.align == 1 ? (L.right - end) / 2 : L.now.align == 2 ? L.right - end : 0;
    for (int i = L.line_first; i < p->item_n; i++) {
        struct item *t = &p->items[i];
        if (t->kind == K_FILL) { if (t->h == S(20) + 1) { t->x += most(shift, 0); t->y = L.y + L.line_h - S(20) - S(1); t->h = S(20); } continue; }
        t->x += most(shift, 0);
        t->y = L.y + L.line_h - t->h - (t->kind == K_TEXT && L.line_h > t->h + S(6) ? S(3) : (L.line_h - t->h) / 4);
    }
    L.y += L.line_h;
    L.started = false; L.x = L.left; L.gap_word = false; L.line_h = 0;
}
static void begin_line(void) {
    if (L.started) return;
    L.y += L.gap; L.gap = 0;
    L.started = true; L.line_first = L.p->item_n; L.x = L.left; L.line_h = 0; L.gap_word = false;
}
static void new_block(int gap) { end_line(); if (L.y > 0 || L.p->item_n) L.gap = most(L.gap, S(gap)); }
static void word(const char *s, int n) {
    struct page *p = L.p;
    if (L.now.hide || !n) return;
    p->words += n;
    int font = font_of(&L.now), h = text_height(font) + S(font == HUGE ? 6 : 5), sp = L.gap_word && L.started ? text_width(font, " ", 1) : 0;
    while (n) {
        int w = text_width(font, s, n), k = n;
        if (L.started && L.x + sp + w > L.right && L.x > L.left && !L.now.pre) { end_line(); sp = 0; }
        begin_line();
        if (w > L.right - L.x && !L.now.pre) {      /* longer than a whole line: cut it */
            while (k > 1 && text_width(font, s, k) > L.right - L.x) k--;
            w = text_width(font, s, k);
        }
        if (n > 60000) k = least(k, 60000);
        struct item *last = p->item_n > L.line_first ? &p->items[p->item_n - 1] : NULL;
        bool tail = last && last->at + last->n + 1 == p->text_n;
        if (last && last->kind == K_TEXT && tail && last->font == font && last->color == L.now.color && last->link == L.now.link && last->under == L.now.under && last->strike == L.now.strike && last->back == (L.now.code ? 1u : 0u) && last->n + k < 250 && last->x + last->w == L.x) {
            /* The same looks as the word before: one piece, to save memory. */
            if (can(p, k + 2) && room((void **)&p->text, &p->text_pages, p->text_n, p->text_n + k + 2)) {
                p->text_n--;
                if (sp) { p->text[p->text_n++] = ' '; last->n++; }
                memcpy(p->text + p->text_n, s, k); p->text_n += k; p->text[p->text_n++] = 0;
                last->n += k; last->w = text_width(font, p->text + last->at, last->n);
                L.x = last->x + last->w;
            }
        } else {
            struct item *t = add_item(K_TEXT, L.x + sp, 0, w, h);
            u32 at = keep(s, k);
            t->at = at; t->n = k; t->font = font; t->link = L.now.link; t->under = L.now.under; t->strike = L.now.strike; t->back = L.now.code;
            L.x += sp + w;
        }
        L.line_h = most(L.line_h, h);
        s += k; n -= k; sp = 0; L.gap_word = false;
        if (n && !L.now.pre) end_line();
    }
}
/* One character of the page as plain letters, which is all our font has. Returns how much was read. */
static int letter(const char *s, size_t n, char *out, int *out_n) {
    static const struct { const char *name; u16 code; } names[] = { { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", 160 }, { "copy", 169 }, { "reg", 174 }, { "mdash", 8212 }, { "ndash", 8211 }, { "hellip", 8230 },
        { "lsquo", 8216 }, { "rsquo", 8217 }, { "ldquo", 8220 }, { "rdquo", 8221 }, { "bull", 8226 }, { "middot", 183 }, { "times", 215 }, { "larr", 8592 }, { "rarr", 8594 }, { "uarr", 8593 }, { "darr", 8595 }, { "laquo", 171 }, { "raquo", 187 }, { "deg", 176 },
        { "eacute", 233 }, { "egrave", 232 }, { "aacute", 225 }, { "oacute", 243 }, { "uuml", 252 }, { "ouml", 246 }, { "auml", 228 }, { "ntilde", 241 }, { "ccedil", 231 }, { "euro", 8364 }, { "pound", 163 }, { "trade", 8482 }, { "check", 10003 }, { "shy", 173 }, { "thinsp", 8201 }, { "ensp", 8194 }, { "emsp", 8195 }, { "zwnj", 8204 } };
    u32 c = (u8)s[0];
    int used = 1;
    if (c == '&') {
        size_t k = 1;
        while (k < n && k < 12 && s[k] != ';' && s[k] != '&' && s[k] != '<' && !is_space(s[k])) k++;
        bool closed = k < n && s[k] == ';';
        if (k > 2 && s[1] == '#') {
            u32 v = 0;
            bool x = low(s[2]) == 'x';
            for (size_t q = x ? 3 : 2; q < k; q++) { int d = hex(s[q]); if (d < 0 || (!x && d > 9)) { v = '?'; break; } if (v < 1u << 24) v = v * (x ? 16 : 10) + d; }
            c = v; used = k + closed;
        } else for (size_t i = 0; i < sizeof names / sizeof *names; i++) if (same(s + 1, k - 1, names[i].name) && (closed || i < 4)) { c = names[i].code; used = k + closed; break; }
    } else if (c >= 0xC0) {
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
        if ((size_t)more < n) { u32 v = c & (0x3F >> more); int k = 1; for (; k <= more && (s[k] & 0xC0) == 0x80; k++) v = v << 6 | (s[k] & 0x3F); if (k > more) { c = v; used = 1 + more; } }
    }
    const char *o = "";
    char one[2] = {0};
    static const char latin[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    if (c == '\n' || c == '\t' || c == '\r' || c == '\f') { one[0] = ' '; o = one; }
    else if (c >= 32 && c < 127) { one[0] = c; o = one; }
    else if (c == 160) o = "\x01";                  /* a space that keeps words together */
    else if (c >= 192 && c < 256) { one[0] = latin[c - 192]; o = one; }
    else if (c >= 0x100 && c < 0x180) { one[0] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs"[c - 0x100]; o = one; }
    else switch (c) {
        case 0x2018: case 0x2019: case 0x201A: case 0x2032: case 0xB4: o = "'"; break;
        case 0x201C: case 0x201D: case 0x201E: case 0x2033: o = "\""; break;
        case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2212: o = "-"; break;
        case 0x2014: case 0x2015: o = "--"; break;
        case 0x2026: o = "..."; break;
        case 0x2022: case 0xB7: case 0x25CF: case 0x25AA: case 0x2023: o = "*"; break;
        case 0xA9: o = "(c)"; break; case 0xAE: o = "(R)"; break; case 0x2122: o = "(TM)"; break; case 0xAB: o = "<<"; break; case 0xBB: o = ">>"; break;
        case 0xB0: o = " deg"; break; case 0xB1: o = "+/-"; break; case 0xB2: o = "2"; break; case 0xB3: o = "3"; break; case 0xBD: o = "1/2"; break; case 0xBC: o = "1/4"; break; case 0xBE: o = "3/4"; break; case 0xB5: case 0x3BC: o = "u"; break;
        case 0x20AC: o = "EUR "; break; case 0xA3: o = "GBP "; break; case 0xA5: o = "JPY "; break; case 0xA2: o = "c"; break; case 0xA7: o = "S."; break;
        case 0x2190: o = "<-"; break; case 0x2192: case 0x279C: o = "->"; break; case 0x2191: case 0x25B2: o = "^"; break; case 0x2193: case 0x25BC: o = "v"; break; case 0x203A: case 0x25B6: case 0x25BA: o = ">"; break; case 0x2039: case 0x25C0: o = "<"; break;
        case 0x2713: case 0x2714: o = "[x]"; break; case 0x2605: case 0x2606: o = "*"; break; case 0x2260: o = "!="; break; case 0x2264: o = "<="; break; case 0x2265: o = ">="; break; case 0x2248: o = "~"; break;
        case 0xAD: case 0x200B: case 0x200C: case 0x200D: case 0x200E: case 0x200F: case 0x2060: case 0xFEFF: case 0xFE0F: case 0xFE0E: o = ""; break;
        default: o = c >= 0x2000 && c <= 0x200A ? " " : c >= 0x1F000 || (c >= 0x2600 && c < 0x2800) ? "" : c < 32 || (c >= 127 && c < 160) ? "" : "?";
    }
    *out_n = strlen(o);
    memcpy(out, o, *out_n);
    return used;
}
static void words(const char *s, size_t n) {
    static char w[512];
    int k = 0;
    char o[8];
    for (size_t i = 0; i < n; ) {
        if (L.now.pre && (s[i] == '\n' || s[i] == '\t')) {
            word(w, k); k = 0;
            if (s[i] == '\t') { begin_line(); L.x += text_width(font_of(&L.now), "    ", 4); }
            else { if (!L.started && !L.now.hide) { begin_line(); L.line_h = text_height(font_of(&L.now)) + S(5); } end_line(); }
            i++;
            continue;
        }
        int on_n, used = letter(s + i, n - i, o, &on_n);
        i += used;
        for (int q = 0; q < on_n; q++) {
            if (o[q] == ' ' && !L.now.pre) { word(w, k); k = 0; if (L.started) L.gap_word = true; continue; }
            if (k == (int)sizeof w - 1) { word(w, k); k = 0; }
            w[k++] = o[q] == 1 ? ' ' : o[q];
        }
    }
    word(w, k);
}

/* --- One tag ------------------------------------------------------------------------------------------------ */
struct attributes { const char *s; int n; };
static int attribute(const struct attributes *a, const char *name, char *out, int size) {   /* its length, or -1 */
    for (int i = 0; i < a->n; ) {
        while (i < a->n && (is_space(a->s[i]) || a->s[i] == '/')) i++;
        int k = i;
        while (i < a->n && a->s[i] != '=' && !is_space(a->s[i]) && a->s[i] != '/') i++;
        int kn = i - k, v = 0, vn = 0;
        while (i < a->n && is_space(a->s[i])) i++;
        if (i < a->n && a->s[i] == '=') {
            i++;
            while (i < a->n && is_space(a->s[i])) i++;
            char q = i < a->n && (a->s[i] == '"' || a->s[i] == '\'') ? a->s[i++] : 0;
            v = i;
            while (i < a->n && (q ? a->s[i] != q : !is_space(a->s[i]))) i++;
            vn = i - v;
            if (q) i++;
        } else if (!kn) i++;
        if (!same(a->s + k, kn, name)) continue;
        int o = 0;
        for (int q = 0; q < vn && o + 8 < size; ) {
            if (a->s[v + q] != '&') { char c = a->s[v + q++]; if (c != '\n' && c != '\r' && c != '\t') out[o++] = c; continue; }
            int got; char t[8];
            q += letter(a->s + v + q, vn - q, t, &got);
            for (int z = 0; z < got; z++) out[o++] = t[z] == 1 ? ' ' : t[z];
        }
        out[o] = 0;
        return o;
    }
    out[0] = 0;
    return -1;
}
static int number_of(const char *s) { int v = 0; while (is_space(*s)) s++; for (; *s >= '0' && *s <= '9' && v < 100000; s++) v = v * 10 + *s - '0'; return *s == '%' ? -v : v; }

/* Look ahead at a table: how wide does each column want to be? */
static void measure(struct table *t, int left, int right) {
    int want[16] = {0}, depth = 1, col = -1, span = 1, chars = 0, word_n = 0, longest = 0, need[16] = {0};
    t->cols = 0;
    for (size_t i = L.i; i < L.n && depth && i < L.i + 200000; ) {
        if (L.s[i] != '<') { if (col >= 0) { if (is_space(L.s[i])) word_n = 0; else { chars++; if (++word_n > longest) longest = word_n; } } i++; continue; }
        size_t a = i + 1;
        bool close = a < L.n && L.s[a] == '/';
        a += close;
        size_t b = a;
        while (b < L.n && ((L.s[b] | 32) >= 'a' && (L.s[b] | 32) <= 'z')) b++;
        int tag = find_tag(L.s + a, b - a);
        size_t e = b;
        while (e < L.n && L.s[e] != '>') e++;
        bool cell = tag == T_TD || tag == T_TH;
        if (depth == 1 && col >= 0 && (cell || tag == T_TR || (tag == T_TABLE && close))) {
            if (col < 16 && span == 1) { want[col] = most(want[col], chars); need[col] = most(need[col], longest); }
            col += span; t->cols = most(t->cols, least(col, 16));
            if (tag == T_TR || tag == T_TABLE || close) { if (cell) { chars = longest = 0; span = 0; } else col = -1; }
        }
        if (tag == T_TABLE) depth += close ? -1 : 1;
        else if (depth == 1 && cell && !close) {
            if (col < 0) col = 0;
            char v[16]; struct attributes at = { L.s + b, e - b };
            span = attribute(&at, "colspan", v, sizeof v) > 0 ? clamp(number_of(v), 1, 16) : 1;
            chars = word_n = longest = 0;
        } else if (tag == T_IMG && col >= 0) { char v[16]; struct attributes at = { L.s + b, e - b }; int w = attribute(&at, "width", v, sizeof v) > 0 ? number_of(v) : 60; chars += most(w, 0) / 8; longest = most(longest, most(w, 0) / 8); }
        if (tag == T_SCRIPT || tag == T_STYLE) while (!close && e + 2 < L.n && !(L.s[e] == '<' && L.s[e + 1] == '/' && (L.s[e + 2] | 32) == 's')) e++;
        i = L.s[e < L.n ? e : L.n - 1] == '<' ? e : e + 1;
    }
    if (col >= 0 && depth) { if (col < 16) { want[col] = most(want[col], chars); need[col] = most(need[col], longest); } t->cols = most(t->cols, least(col + 1, 16)); }     /* a cell too long to look through */
    if (!t->cols) t->cols = 1;
    int unit = text_width(BODY, "e", 1) + 1, all = right - left, sum = 0, fixed = 0;
    for (int c = 0; c < t->cols; c++) { want[c] = most(want[c], 1) * unit + S(16); need[c] = least(need[c] * unit + S(16), all / t->cols + S(40)); sum += want[c]; fixed += need[c]; }
    t->x[0] = left;
    for (int c = 0; c < t->cols; c++) {             /* room for the longest word, then share what is left by how much there is to say */
        int w = sum <= all ? want[c] : fixed >= all ? (int)((long)need[c] * all / fixed) : need[c] + (int)((long)(all - fixed) * most(want[c] - need[c], 0) / most(sum - fixed, 1));
        t->x[c + 1] = t->x[c] + most(w, S(12));
    }
}
static void close_top(void) {
    struct open *o = &L.stack[--L.depth];
    struct page *p = L.p;
    if (o->block) {
        end_line();
        if (o->tag == T_TD || o->tag == T_TH) {
            struct table *t = &tables[o->table];
            t->bottom = most(t->bottom, L.y + S(4));
            L.y = t->cell_top; L.gap = 0;
        } else if (o->tag == T_TR) {
            struct table *t = &tables[o->table];
            L.y = most(t->bottom, L.y); t->in_row = false; L.gap = 0;
        } else if (o->tag == T_TABLE) L.table_n--;
        if (o->fill >= 0) { p->items[o->fill].h = most(L.y - p->items[o->fill].y + (o->tag == T_TR ? 0 : S(6)), 0); if (o->tag != T_TR && o->tag != T_TD && o->tag != T_TH) L.y += S(6); }
        if (o->tag == T_QUOTE) add_item(K_LINE, o->left + S(4), o->top, S(3), most(L.y - o->top, 0))->color = 0xB8C0D0;
        L.gap = most(L.gap, o->margin);
        L.left = o->left; L.right = o->right; L.x = L.left;
    }
    if (o->tag == T_FORM) L.form = -1;
    L.now = o->before;
}
static void close_tag(int tag) {
    for (int i = L.depth - 1; i >= 0; i--) {
        int t = L.stack[i].tag;
        if (t == tag) { while (L.depth > i) close_top(); return; }
        if ((t == T_TD || t == T_TH || t == T_TABLE) && tag != T_TR && tag != T_TABLE) return;      /* what is in a cell stays in it */
        if (t == T_TABLE && tag != T_TABLE) return;
    }
}
static bool inside_tag(int tag, int stop1, int stop2) { for (int i = L.depth - 1; i >= 0; i--) { int t = L.stack[i].tag; if (t == tag) return true; if (t == stop1 || t == stop2) return false; } return false; }

static void raw_until(const char *name, const char **from, int *len) {  /* the inside of script, style, title */
    size_t start = L.i;
    int l = strlen(name);
    for (; L.i < L.n; L.i++) if (L.s[L.i] == '<' && L.i + l + 1 < L.n && L.s[L.i + 1] == '/' && same(L.s + L.i + 2, l, name)) break;
    *from = L.s + start; *len = L.i - start;
    while (L.i < L.n && L.s[L.i] != '>') L.i++;
    if (L.i < L.n) L.i++;
}
static void add_picture(const struct attributes *a) {
    struct page *p = L.p;
    static char src[MAX_URL], full[MAX_URL], alt[128], v[16];
    int link = L.now.link;
    if (L.now.hide) return;
    if (attribute(a, "src", src, sizeof src) <= 0 || !strncmp(src, "data:", 5)) { if (attribute(a, "data-src", src, sizeof src) <= 0) return; }
    attribute(a, "alt", alt, sizeof alt);
    int w = attribute(a, "width", v, sizeof v) > 0 ? number_of(v) : 0, h = attribute(a, "height", v, sizeof v) > 0 ? number_of(v) : 0;
    if (w == 1 || h == 1) { p->blocked++; return; }       /* a hidden dot that only reports you were here */
    if (!url_join(full, L.base, src)) return;
    int i = 0;
    if (p->kept) { while (i < p->shot_n && strcmp(p->text + p->shots[i].url, full)) i++; } else i = p->shot_n;
    if (i == p->shot_n) {
        if (p->shot_n == MAX_SHOTS) { if (alt[0]) words(alt, strlen(alt)); return; }
        memset(&p->shots[i], 0, sizeof p->shots[i]);
        p->shot_n++;
        if (ad_host(full)) p->shots[i].state = 4;
    }
    p->blocked += p->shots[i].state == 4;
    struct shot *s = &p->shots[i];
    s->url = keep(full, strlen(full)); s->alt = keep(alt, strlen(alt));
    if (s->state == 4) return;
    int room_w = most(L.right - L.left, S(8));
    if (s->state == 2) {
        if (w <= 0) w = h > 0 ? s->p.real_w * h / most(s->p.real_h, 1) : s->p.real_w;
        if (h <= 0) h = (long)w * s->p.real_h / most(s->p.real_w, 1);
    }
    if (s->state == 3 || (w <= 0 && h <= 0)) {      /* no picture (yet): its description, small */
        if (s->state == 3 && !alt[0]) return;
        w = s->state == 3 ? text_width(SMALL, alt, -1) / gfx_scale + 20 : w > 0 ? w : 120; h = s->state == 3 ? 26 : 60;
    }
    if (w <= 0) w = h;
    if (h <= 0) h = w;
    w = S(w); h = S(h);
    if (w > room_w) { h = (long)h * room_w / w; w = room_w; }
    s->w = w; s->h = h;
    int sp = L.gap_word && L.started ? text_width(BODY, " ", 1) : 0;
    if (L.started && L.x + sp + w > L.right && L.x > L.left) { end_line(); sp = 0; }
    begin_line();
    struct item *t = add_item(K_PICTURE, L.x + sp, 0, w, h);
    t->at = i; t->link = link;
    L.x += sp + w; L.line_h = most(L.line_h, h + S(4)); L.gap_word = false;
}
static void add_field(const struct attributes *a, int tag) {
    struct page *p = L.p;
    static char v[256], type[16];
    if (p->field_n >= MAX_FIELDS) return;
    int i = p->field_n++;
    struct field *f = &p->fields[i], was = *f;
    memset(f, 0, sizeof *f);
    f->form = L.form;
    attribute(a, "type", type, sizeof type);
    for (char *c = type; *c; c++) *c = low(*c);
    int kind = tag == T_TEXTAREA ? 0 : !strcmp(type, "hidden") ? 1 : !strcmp(type, "submit") || !strcmp(type, "image") || !strcmp(type, "button") || !strcmp(type, "reset") ? 2 : !strcmp(type, "checkbox") ? 3 : !strcmp(type, "radio") ? 4 : !strcmp(type, "password") ? 5 : !strcmp(type, "file") || !strcmp(type, "range") || !strcmp(type, "color") ? 9 : 0;
    f->kind = kind;
    int n = attribute(a, "name", v, sizeof v);
    f->name = n > 0 ? keep(v, n) : 0;
    bool has = attribute(a, "value", v, sizeof v) >= 0;
    strlcpy(f->value, has ? v : kind == 2 ? "Submit" : kind == 3 || kind == 4 ? "on" : "", sizeof f->value);
    f->on = attribute(a, "checked", type, sizeof type) >= 0;
    if (p->kept && was.kind == kind && kind != 1 && kind != 2) { memcpy(f->value, was.value, sizeof f->value); f->on = was.on; }
    if (kind == 1 || kind == 9 || L.now.hide) return;
    int size = attribute(a, "size", type, sizeof type) > 0 ? number_of(type) : 24, h = S(32);
    int w = kind == 2 ? text_width(BODY, f->value, -1) + S(28) : kind >= 3 && kind <= 4 ? S(18) : clamp(S(size * 8 + 16), S(60), S(420));
    if (kind == 3 || kind == 4) h = S(18);
    w = least(w, L.right - L.left);
    int sp = L.started && L.x > L.left ? S(6) : 0;
    if (L.started && L.x + sp + w > L.right && L.x > L.left) { end_line(); sp = 0; }
    begin_line();
    struct item *t = add_item(kind == 2 ? K_BUTTON : K_FIELD, L.x + sp, 0, w, h);
    t->link = i;
    n = attribute(a, "placeholder", v, sizeof v);
    t->at = n > 0 ? keep(v, n) : 0;
    L.x += sp + w; L.line_h = most(L.line_h, h + S(6)); L.gap_word = true;
}
/* Can you read this color on that one? Pages set light text for dark pictures behind it that we do not draw. */
static int bright(u32 c) { return ((c >> 16 & 255) * 3 + (c >> 8 & 255) * 6 + (c & 255)) / 10; }
static void ink(u32 c, u32 back) {
    int d = bright(c) - bright(back);
    if (d > -64 && d < 64) c = bright(back) < 128 ? 0xF2F4F8 : 0x1C1F2A;
    L.now.color = c;
}
/* Is this list a menu: at least 4 short links and nothing else? Then it goes in rows, like on the page it came from. */
static bool is_menu(void) {
    int items = 0, links = 0, chars = 0;
    for (size_t i = L.i; i < L.n && i < L.i + 20000; ) {
        if (L.s[i] != '<') { chars += !is_space(L.s[i]); i++; continue; }
        size_t a = i + 1, b;
        bool close = a < L.n && L.s[a] == '/';
        a += close;
        for (b = a; b < L.n && !is_space(L.s[b]) && L.s[b] != '>' && L.s[b] != '/'; b++) {}
        int tag = find_tag(L.s + a, b - a);
        while (b < L.n && L.s[b] != '>') b++;
        if (tag == T_UL) return close && items >= 4 && links >= items - 1 && links <= items + 1 && chars <= items * 18;
        if (tag == T_LI && !close) items++;
        if (tag == T_A && !close) links++;
        if (tag != T_LI && tag != T_A && tag != T_SPAN && tag != T_NONE && tag != T_BLOCK && tag != T_BOLD && tag != T_P) return false;
        i = b + 1;
    }
    return false;
}
static void open_tag(int tag, const struct attributes *a, bool closed) {
    struct page *p = L.p;
    static char v[MAX_URL];
    struct look look = plain_look;
    /* Tags that end the one before without saying so. */
    if (is_block(tag) && inside_tag(T_P, T_TD, T_TABLE) && tag != T_CAPTION) close_tag(T_P);
    if (tag == T_LI && inside_tag(T_LI, T_UL, T_OL)) close_tag(T_LI);
    if (tag == T_TD || tag == T_TH) { if (inside_tag(T_TD, T_TABLE, T_TR)) close_tag(T_TD); if (inside_tag(T_TH, T_TABLE, T_TR)) close_tag(T_TH); if (!L.table_n) tag = T_BLOCK; else if (!inside_tag(T_TR, T_TABLE, T_TABLE)) { struct attributes none = {0}; u32 was = L.name; L.name = 0; open_tag(T_TR, &none, false); L.name = was; } }
    if (tag == T_TR) { if (!L.table_n) tag = T_BLOCK; else if (inside_tag(T_TR, T_TABLE, T_TABLE)) close_tag(T_TR); }

    /* What the page says it should look like: by kind, then class, then id, then right here. */
    for (int i = 0; i < rule_n; i++) if (rules[i].kind == 't' && rules[i].name == L.name) put_look(&look, &rules[i].look);
    if (rule_n) {
        int n = attribute(a, "class", v, 512);
        for (int from = 0; from < n; ) {
            while (from < n && is_space(v[from])) from++;
            int to = from;
            while (to < n && !is_space(v[to])) to++;
            if (to > from) { u32 h = hash_name(v + from, to - from); for (int i = 0; i < rule_n; i++) if (rules[i].kind == '.' && rules[i].name == h) put_look(&look, &rules[i].look); }
            from = to;
        }
        if ((n = attribute(a, "id", v, 128)) > 0) { u32 h = hash_name(v, n); for (int i = 0; i < rule_n; i++) if (rules[i].kind == '#' && rules[i].name == h) put_look(&look, &rules[i].look); }
    }
    if (p->goal && p->goal_y < 0 && ((attribute(a, "id", v, 256) > 0 && place_name(v) == p->goal) || (tag == T_A && attribute(a, "name", v, 256) > 0 && place_name(v) == p->goal))) p->goal_y = L.y + L.gap;
    int n = attribute(a, "align", v, 16);
    if (n > 0) look.center = same(v, n, "center") ? 1 : same(v, n, "right") ? 2 : 0;
    if ((n = attribute(a, "bgcolor", v, 32)) > 0) { u32 c = color_of(v, n); if (c != NO_COLOR) look.back = c; }
    if ((n = attribute(a, "style", v, sizeof v)) > 0) read_look(v, n, &look);
    if (attribute(a, "hidden", v, 8) >= 0) look.hide = 1;
    if (tag == T_BODY) look.hide = 0;               /* many pages hide themselves until a script says "ready". Ours never would */

    switch (tag) {                                  /* things that stand alone */
    case T_BR: begin_line(); L.line_h = most(L.line_h, text_height(font_of(&L.now)) + S(5)); end_line(); return;
    case T_HR: new_block(8); L.y += L.gap; L.gap = 0; add_item(K_LINE, L.left, L.y, L.right - L.left, S(1))->color = 0xC5CCDA; L.y += S(1); L.gap = S(8); return;
    case T_IMG: if (look.hide != 1) add_picture(a); return;
    case T_INPUT: if (look.hide != 1) add_field(a, tag); return;
    case T_BASE: if (attribute(a, "href", v, sizeof v) > 0 && url_join(L.base_url, L.base, v)) L.base = L.base_url; return;
    case T_FRAME: case T_MEDIA: {
        if (tag == T_FRAME && attribute(a, "src", v, sizeof v) > 0) { static char full[MAX_URL]; if (url_join(full, L.base, v) && ad_host(full)) { p->blocked++; } else if (!L.now.hide && look.hide != 1) { struct style s = L.now; L.now.link = add_link(v); L.now.color = 0x2F62D9; L.now.under = true; new_block(4); words("[Open the page that was embedded here]", 38); new_block(4); L.now = s; } }
        if (tag == T_MEDIA && !L.now.hide) { new_block(4); words("[A video or sound. Chiral cannot play these yet.]", 49); new_block(4); }
        return;
    }
    case T_BODY: if (look.back != NO_COLOR) p->paper = L.now.back = look.back; ink(look.color != NO_COLOR ? look.color : L.now.color, L.now.back); if (look.center > 0) L.now.align = look.center; return;
    }
    if (closed && !is_block(tag)) return;
    if (L.depth == DEEP) { L.extra++; return; }
    struct open *o = &L.stack[L.depth];
    *o = (struct open){ .tag = tag, .block = is_block(tag) && !(L.now.row && (tag == T_LI || tag == T_BLOCK || tag == T_P)), .before = L.now, .left = L.left, .right = L.right, .fill = -1 };
    int before = 0;
    switch (tag) {
    case T_P: before = 10; break;
    case T_H1: before = 14; break;
    case T_H2: before = 18; break;
    case T_H3: before = 14; break;
    case T_UL: case T_OL: case T_DL: before = inside_tag(T_LI, T_TD, T_TABLE) ? 2 : 8; break;
    case T_LI: case T_DD: before = 3; break;
    case T_PRE: case T_QUOTE: before = 10; break;
    case T_TABLE: before = 8; break;
    case T_FORM: before = 4; break;
    }
    if (o->block) {
        if (tag == T_TD || tag == T_TH) end_line(); else new_block(tag == T_TR ? 0 : before);
        o->margin = S(tag == T_TR ? 0 : before);
        o->top = L.y + L.gap;
    }
    L.depth++;
    if (look.hide == 1) L.now.hide = true;
    if (look.center >= 0) L.now.align = look.center;
    switch (tag) {
    case T_H1: L.now.size = 3; L.now.bold = true; break;
    case T_H2: L.now.size = 2; L.now.bold = true; break;
    case T_H3: L.now.size = 1; L.now.bold = true; break;
    case T_BOLD: L.now.bold = true; break;
    case T_CODE: L.now.code = true; break;
    case T_UNDER: L.now.under = true; break;
    case T_STRIKE: L.now.strike = true; break;
    case T_SMALL: L.now.size = 0; break;
    case T_CENTER: L.now.align = 1; break;
    case T_FONT: if ((n = attribute(a, "color", v, 32)) > 0) { u32 c = color_of(v, n); if (c != NO_COLOR) ink(c, L.now.back); } break;
    case T_A: if ((n = attribute(a, "href", v, sizeof v)) >= 0 && strncmp(v, "javascript:", 11)) { L.now.link = add_link(v); L.now.color = p->themed ? accent : 0x2F62D9; L.now.under = !p->themed; } break;
    case T_PRE: L.now.pre = true; L.left += S(12); L.right -= S(12); if (look.back == NO_COLOR) look.back = p->themed ? T.card : 0xF1F3F8; if (L.i < L.n && L.s[L.i] == '\n') L.i++; break;
    case T_QUOTE: case T_DD: L.left += S(20); break;
    case T_OL: L.left += S(24); if (tag == T_OL && attribute(a, "start", v, 16) > 0) o->count = number_of(v) - 1; break;
    case T_UL: L.now.row = is_menu(); if (!L.now.row) L.left += S(24); break;
    case T_LI: {
        if (L.now.row) { if (L.started) { L.x += S(16); L.gap_word = false; } break; }
        struct open *list = NULL;
        for (int i = L.depth - 2; i >= 0 && !list; i--) if (L.stack[i].tag == T_OL || L.stack[i].tag == T_UL) list = &L.stack[i];
        if (L.now.hide) break;
        L.y += L.gap; L.gap = 0; o->top = L.y;
        if (list && list->tag == T_OL) { char s[12]; ksnprintf(s, sizeof s, "%d.", ++list->count); int w = text_width(BODY, s, -1); struct item *t = add_item(K_TEXT, L.left - w - S(6), L.y + S(1), w, text_height(BODY) + S(5)); u32 at = keep(s, strlen(s)); t->at = at; t->n = strlen(s); t->font = BODY; }
        else if (list) add_item(K_DOT, L.left - S(14), L.y + S(9), S(5), S(5));
        break;
    }
    case T_TABLE:
        if (L.table_n == 8) { o->tag = T_BLOCK; break; }
        o->table = L.table_n;
        L.y += L.gap; L.gap = 0;
        measure(&tables[L.table_n++], L.left, L.right);
        break;
    case T_TR: { struct table *t = &tables[o->table = L.table_n - 1]; L.y += L.gap; L.gap = 0; t->col = 0; t->in_row = true; t->cell_top = t->bottom = L.y; o->left = t->x[0]; break; }
    case T_TD: case T_TH: {
        struct table *t = &tables[o->table = L.table_n - 1];
        int span = attribute(a, "colspan", v, 16) > 0 ? clamp(number_of(v), 1, 16) : 1, c = least(t->col, t->cols - 1);
        L.y = t->cell_top + S(4); L.gap = 0;
        L.left = t->x[c] + S(4); L.right = most(t->x[least(c + span, t->cols)] - S(4), L.left + S(8)); L.x = L.left;
        t->col += span;
        if (tag == T_TH) { L.now.bold = true; }
        break;
    }
    case T_FORM:
        if (p->form_n < MAX_FORMS) {
            struct form *f = &p->forms[L.form = p->form_n++];
            static char full[MAX_URL];
            attribute(a, "action", v, sizeof v);
            f->action = url_join(full, L.base, v) ? keep(full, strlen(full)) : 0;
            f->post = attribute(a, "method", v, 16) > 0 && low(v[0]) == 'p';
        }
        break;
    }
    if (look.size >= 0) L.now.size = look.size;
    if (look.bold >= 0) L.now.bold = look.bold;
    if (look.under >= 0) L.now.under = look.under;
    if (look.back != NO_COLOR && !p->themed) L.now.back = look.back;
    if (look.color != NO_COLOR) ink(look.color, L.now.back); else if (look.back != NO_COLOR) ink(L.now.color, L.now.back);
    if (look.back != NO_COLOR && o->block && !L.now.hide) {
        L.y += L.gap; L.gap = 0;
        bool cell = tag == T_TD || tag == T_TH || tag == T_TR;
        int right = tag == T_TR ? tables[o->table].x[tables[o->table].cols] : tag == T_TD || tag == T_TH ? L.right + S(4) : o->right, left = tag == T_TR ? o->left : tag == T_TD || tag == T_TH ? L.left - S(4) : o->left;
        add_item(K_FILL, left, tag == T_TD || tag == T_TH ? tables[o->table].cell_top : L.y, right - left, 0)->back = look.back;
        if (!p->full) o->fill = p->item_n - 1;
        if (!cell) { L.y += S(6); if (tag != T_PRE) { L.left += S(8); L.right -= S(8); } L.x = L.left; }
    }
    if (tag != T_TD && tag != T_TH && L.right - L.left < S(60)) { L.left = least(L.left, most(o->left, 0)); L.right = most(o->right, L.left + S(8)); L.x = L.left; }     /* boxes in boxes in boxes: stop squeezing */
}

void page_make(struct page *p, const char *html, size_t n, const char *base, int width, bool plain_text) {
    int fields = p->field_n;
    bool again = p->kept;
    /* Pictures remember their addresses in the old text, so those move over first. */
    char *old_text = p->text; size_t old_pages = p->text_pages;
    p->text = NULL; p->text_pages = 0; p->text_n = 0; p->item_n = p->link_n = p->form_n = p->field_n = 0;
    if (!again) p->shot_n = 0;
    p->words = p->scripts = p->script_bytes = p->blocked = 0; p->full = false; p->title[0] = 0;
    p->goal_y = -1;
    p->width = width; p->paper = p->themed ? T.window : 0xFFFFFF;
    memset(&L, 0, sizeof L);
    L.p = p; L.s = html; L.n = n; L.base = base; L.form = -1;
    keep("", 0);                                    /* 0 means "no text" everywhere */
    if (again) for (int i = 0; i < p->shot_n; i++) { const char *u = old_text + p->shots[i].url; p->shots[i].url = keep(u, strlen(u)); p->shots[i].alt = 0; }
    if (old_text) pages_free(old_text, old_pages);
    int text_room = least(width - S(32), S(900));
    L.left = (width - text_room) / 2; L.right = L.left + text_room; L.x = L.left; L.y = S(16);
    L.now = (struct style){ .color = p->themed ? T.text : 0x1C1F2A, .link = -1, .size = 1, .back = p->paper };
    rule_n = 0;
    if (plain_text) { L.now.pre = true; words(html, n); end_line(); p->height = L.y + S(24); p->kept = true; (void)fields; return; }
    while (L.i < L.n && !p->full) {
        size_t start = L.i;
        while (L.i < L.n && !(L.s[L.i] == '<' && L.i + 1 < L.n && ((L.s[L.i + 1] | 32) >= 'a' || L.s[L.i + 1] == '/' || L.s[L.i + 1] == '!' || L.s[L.i + 1] == '?'))) L.i++;
        if (L.i > start) words(L.s + start, L.i - start);
        if (L.i >= L.n) break;
        L.i++;
        if (L.s[L.i] == '!' || L.s[L.i] == '?') {
            if (L.i + 2 < L.n && L.s[L.i + 1] == '-' && L.s[L.i + 2] == '-') { for (L.i += 3; L.i + 2 < L.n && !(L.s[L.i] == '-' && L.s[L.i + 1] == '-' && L.s[L.i + 2] == '>'); L.i++) {} L.i += 3; }
            else { while (L.i < L.n && L.s[L.i] != '>') L.i++; L.i++; }
            continue;
        }
        bool close = L.s[L.i] == '/';
        L.i += close;
        size_t name = L.i;
        while (L.i < L.n && !is_space(L.s[L.i]) && L.s[L.i] != '>' && L.s[L.i] != '/') L.i++;
        size_t name_n = L.i - name, at = L.i;
        for (char q = 0; L.i < L.n && (q || L.s[L.i] != '>'); L.i++) { char c = L.s[L.i]; if (q) { if (c == q) q = 0; } else if ((c == '"' || c == '\'') && L.i && L.s[L.i - 1] == '=') q = c; }
        struct attributes a = { L.s + at, (int)(L.i - at) };
        bool closed = a.n && a.s[a.n - 1] == '/';
        if (L.i < L.n) L.i++;
        int tag = find_tag(L.s + name, name_n);
        const char *in; int in_n;
        if (close) {
            if (tag == T_P && !inside_tag(T_P, T_TD, T_TABLE)) { new_block(10); continue; }
            if (tag == T_NONE || tag == T_SKIP) continue;
            if (L.extra) { L.extra--; continue; }
            close_tag(tag);
            continue;
        }
        char tag_name[12];
        strlcpy(tag_name, "", sizeof tag_name);
        for (size_t q = 0; q < name_n && q < 11; q++) { tag_name[q] = low(L.s[name + q]); tag_name[q + 1] = 0; }
        switch (tag) {
        case T_NONE: continue;
        case T_NOSCRIPT: continue;                  /* that is us: what is inside is meant for us */
        case T_SCRIPT: { raw_until("script", &in, &in_n); char type[24]; attribute(&a, "type", type, sizeof type); if (contains(type, strlen(type), "json")) continue; static char src[MAX_URL], full[MAX_URL]; if (attribute(&a, "src", src, sizeof src) > 0 && url_join(full, L.base, src) && ad_host(full)) { p->blocked++; continue; } p->scripts++; p->script_bytes += in_n; continue; }
        case T_STYLE: { char media[24]; raw_until("style", &in, &in_n); attribute(&a, "media", media, sizeof media); if (!contains(media, strlen(media), "print")) read_css(in, in_n); continue; }
        case T_SKIP: if (!closed) raw_until(tag_name, &in, &in_n); continue;
        case T_TITLE: {
            raw_until("title", &in, &in_n);
            int o = 0; char t[8]; int k;
            for (int q = 0; q < in_n && o < 76; ) { q += letter(in + q, in_n - q, t, &k); for (int z = 0; z < k && o < 78; z++) { char c = t[z] == 1 ? ' ' : t[z]; if (c != ' ' || (o && p->title[o - 1] != ' ')) p->title[o++] = c; } }
            while (o && p->title[o - 1] == ' ') o--;
            p->title[o] = 0;
            continue;
        }
        case T_SELECT: { raw_until("select", &in, &in_n); if (!L.now.hide) words("[A list to choose from. Not supported yet.]", 43); continue; }
        case T_TEXTAREA: { raw_until("textarea", &in, &in_n); add_field(&a, tag); continue; }
        case T_BUTTON: {
            raw_until("button", &in, &in_n);
            char type[16], label[80]; int o = 0; bool tag_in = false;
            attribute(&a, "type", type, sizeof type);
            for (int q = 0; q < in_n && o < 70; ) { if (in[q] == '<') tag_in = true; if (tag_in) { if (in[q] == '>') tag_in = false; q++; continue; } char t[8]; int k; q += letter(in + q, in_n - q, t, &k); for (int z = 0; z < k && o < 78; z++) { char c = t[z] == 1 ? ' ' : t[z]; if (c != ' ' || (o && label[o - 1] != ' ')) label[o++] = c; } }
            while (o && label[o - 1] == ' ') o--;
            label[o] = 0;
            if (!o || L.form < 0 || !strcmp(type, "button")) continue;    /* it only works with JavaScript */
            static const char fake[] = " type=submit";
            struct attributes b = { fake, sizeof fake - 1 };
            int i = p->field_n;
            add_field(&b, T_INPUT);
            if (p->field_n > i) { strlcpy(p->fields[i].value, label, sizeof p->fields[i].value); struct item *t = p->item_n ? &p->items[p->item_n - 1] : NULL; if (t && t->kind == K_BUTTON && t->link == i) { int w = least(text_width(BODY, label, -1) + S(28), L.right - L.left); L.x += w - t->w; t->w = w; } }
            continue;
        }
        }
        L.name = hash_tag(L.s + name, name_n);
        open_tag(tag, &a, closed);
    }
    while (L.depth) close_top();
    end_line();
    p->height = L.y + S(32);
    p->kept = true;
}
void page_drop(struct page *p) {
    if (p->items) pages_free(p->items, p->item_pages);
    if (p->text) pages_free(p->text, p->text_pages);
    if (p->links) pages_free(p->links, p->link_pages);
    for (int i = 0; i < p->shot_n; i++) picture_free(&p->shots[i].p);
    bool themed = p->themed;
    memset(p, 0, sizeof *p);
    p->themed = themed;
}
/* For a frozen tab: only the pictures and their addresses stay, and not even those if they are big. */
void page_rest(struct page *p) {
    if (!p->text) { page_drop(p); return; }
    size_t pictures = 0, n = 1;
    for (int i = 0; i < p->shot_n; i++) { pictures += p->shots[i].p.pages; n += strlen(p->text + p->shots[i].url) + 1; }
    char *few = pages_alloc(n / PAGE + 1);
    if (!few) { page_drop(p); return; }
    few[0] = 0;
    size_t at = 1;
    for (int i = 0; i < p->shot_n; i++) {
        struct shot *s = &p->shots[i];
        size_t l = strlen(p->text + s->url) + 1;
        memcpy(few + at, p->text + s->url, l); s->url = at; at += l;
        if (pictures * PAGE > 1u << 20 && s->state == 2) { picture_free(&s->p); s->state = 0; }
    }
    if (p->items) pages_free(p->items, p->item_pages);
    if (p->links) pages_free(p->links, p->link_pages);
    pages_free(p->text, p->text_pages);
    p->items = NULL; p->links = NULL; p->item_pages = p->link_pages = 0; p->item_n = p->link_n = 0;
    p->text = few; p->text_pages = n / PAGE + 1; p->text_n = at;
}
size_t page_memory(const struct page *p) {
    size_t n = p->item_pages + p->text_pages + p->link_pages;
    for (int i = 0; i < p->shot_n; i++) n += p->shots[i].p.pages;
    return n * PAGE;
}
bool page_needs_engine(const struct page *p) { return p->scripts && p->words < 300 && (p->script_bytes > 2000 || p->scripts > 2 || p->words < 40); }
