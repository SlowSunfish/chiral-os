/* Pictures (PNG, JPEG, GIF), and the squeezer that keeps frozen tabs small.
 *
 * A picture is shrunk WHILE it is unpacked: each finished row goes straight into
 * the small version, so the full-size one never exists. (Two exceptions: GIFs,
 * and "progressive" JPEGs, which arrive blurry first and must be collected.)
 * Pictures come from strangers. Every length in them is checked before use. */
#include "ui.h"

/* --- The small version: rows go in, averages come out -------------------------- */
struct sink { int w, h, tw, th, y, row; u32 *sum; u32 count_y; struct picture *out; };
static bool sink_open(struct sink *s, struct picture *p, int w, int h, int max_w) {
    if (w < 1 || h < 1 || w > 16384 || h > 16384 || (long)w * h > 40L << 20) { p->error = "It is too big"; return false; }
    int tw = least(w, max_w), th = most((long)h * tw / w, 1);
    if ((long)tw * th > 4L << 20) { p->error = "It is too big"; return false; }
    *s = (struct sink){ .w = w, .h = h, .tw = tw, .th = th, .out = p };
    p->real_w = w; p->real_h = h;
    if (!canvas_make(&p->c, tw, th, &p->pages) || !(s->sum = kmalloc(tw * 4 * 4))) { p->error = "Not enough memory"; return false; }
    memset(s->sum, 0, tw * 16);
    d_wipe(&p->c, 0xFFFFFF);
    return true;
}
static void sink_row(struct sink *s, const u8 *rgb) {   /* 3 bytes for each dot */
    if (s->y >= s->h) return;
    for (int x = 0; x < s->tw; x++) {
        int a = (long)x * s->w / s->tw, b = most((long)(x + 1) * s->w / s->tw, a + 1);
        u32 r = 0, g = 0, l = 0;
        for (int i = a; i < b; i++) { r += rgb[i * 3]; g += rgb[i * 3 + 1]; l += rgb[i * 3 + 2]; }
        s->sum[x * 3] += r / (b - a); s->sum[x * 3 + 1] += g / (b - a); s->sum[x * 3 + 2] += l / (b - a);
    }
    s->count_y++; s->y++;
    if (s->row < s->th && (long)s->y * s->th / s->h > s->row) {
        u32 *to = s->out->c.pixels + (size_t)s->row * s->out->c.pitch, n = s->count_y;
        for (int x = 0; x < s->tw; x++) to[x] = RGB(s->sum[x * 3] / n, s->sum[x * 3 + 1] / n, s->sum[x * 3 + 2] / n);
        memset(s->sum, 0, s->tw * 12);
        s->count_y = 0; s->row++;
    }
}
static void sink_close(struct sink *s) { kfree(s->sum); s->sum = NULL; }

/* --- Inflate: what PNG and gzip are packed with ---------------------------------- */
struct bits { const u8 *p, *end; u32 hold; int have; bool bad; };
static u32 take(struct bits *b, int n) {
    while (b->have < n) { if (b->p >= b->end) { b->bad = true; return 0; } b->hold |= (u32)*b->p++ << b->have; b->have += 8; }
    u32 v = b->hold & ((1u << n) - 1);
    b->hold >>= n; b->have -= n;
    return v;
}
struct tree { u16 count[16], symbol[288]; };
static bool tree_make(struct tree *t, const u8 *lengths, int n) {
    u16 at[16] = {0};
    memset(t->count, 0, sizeof t->count);
    for (int i = 0; i < n; i++) t->count[lengths[i]]++;
    t->count[0] = 0;
    int left = 1;
    for (int i = 1; i < 16; i++) { left = left * 2 - t->count[i]; if (left < 0) return false; at[i] = i > 1 ? at[i - 1] + t->count[i - 1] : 0; }
    for (int i = 0; i < n; i++) if (lengths[i]) t->symbol[at[lengths[i]]++] = i;
    return true;
}
static int symbol(struct bits *b, const struct tree *t) {
    int code = 0, first = 0, at = 0;
    for (int n = 1; n < 16; n++) {
        code |= take(b, 1);
        if (b->bad) return -1;
        int c = t->count[n];
        if (code - c < first) return t->symbol[at + code - first];
        at += c; first = (first + c) << 1; code <<= 1;
    }
    b->bad = true;
    return -1;
}
#define WINDOW 32768
static u8 *window;                                  /* the last 32 KB that came out; there only while something is unpacked */
static bool unpack(const u8 *data, size_t n, bool (*out)(void *ctx, const u8 *p, size_t n), void *ctx) {
    static const u16 len_base[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
    static const u8 len_more[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
    static const u16 far_base[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
    static struct tree lit, dist;
    struct bits b = { data, data + n, 0, 0, false };
    u32 at = 0, total = 0;
    #define PUT(c) do { window[at++] = (c); total++; if (at == WINDOW) { if (!out(ctx, window, at)) return true; at = 0; } } while (0)
    for (bool last = false; !last && !b.bad; ) {
        last = take(&b, 1);
        int kind = take(&b, 2);
        if (kind == 0) {
            b.hold = 0; b.have = 0;
            if (b.end - b.p < 4) return false;
            u32 len = b.p[0] | b.p[1] << 8;
            b.p += 4;
            if ((size_t)(b.end - b.p) < len) return false;
            while (len--) PUT(*b.p++);
            continue;
        }
        if (kind == 3) return false;
        u8 lengths[320];
        if (kind == 1) {
            for (int i = 0; i < 288; i++) lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            tree_make(&lit, lengths, 288);
            memset(lengths, 5, 30); tree_make(&dist, lengths, 30);
        } else {
            static const u8 order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
            int nl = take(&b, 5) + 257, nd = take(&b, 5) + 1, nc = take(&b, 4) + 4, i = 0;
            if (nl > 286 || nd > 30) return false;
            memset(lengths, 0, 19);
            for (int k = 0; k < nc; k++) lengths[order[k]] = take(&b, 3);
            if (!tree_make(&lit, lengths, 19)) return false;
            while (i < nl + nd) {
                int s = symbol(&b, &lit), times, v = 0;
                if (s < 0) return false;
                if (s < 16) { lengths[i++] = s; continue; }
                if (s == 16) { if (!i) return false; v = lengths[i - 1]; times = 3 + take(&b, 2); } else times = s == 17 ? 3 + take(&b, 3) : 11 + take(&b, 7);
                if (i + times > nl + nd) return false;
                while (times--) lengths[i++] = v;
            }
            u8 far[30];
            memcpy(far, lengths + nl, nd);
            if (!tree_make(&lit, lengths, nl) || !tree_make(&dist, far, nd)) return false;
        }
        for (;;) {
            int s = symbol(&b, &lit);
            if (s < 0) return false;
            if (s < 256) { PUT(s); continue; }
            if (s == 256) break;
            if ((s -= 257) >= 29) return false;
            int len = len_base[s] + take(&b, len_more[s]), d = symbol(&b, &dist);
            if (d < 0 || d >= 30) return false;
            u32 far = far_base[d] + take(&b, d < 2 ? 0 : d / 2 - 1);
            if (b.bad || far > total || far > WINDOW) return false;
            while (len--) { u8 c = window[(at - far) & 32767]; PUT(c); }
        }
    }
    if (at) out(ctx, window, at);
    return !b.bad;
    #undef PUT
}
bool inflate_to(const u8 *data, size_t n, bool (*out)(void *ctx, const u8 *p, size_t n), void *ctx) {
    static volatile bool busy;                      /* pages and pictures can both want it */
    for (;;) { u64 f = lock(); bool mine = !busy; busy = true; unlock(f); if (mine) break; task_sleep(1); }
    window = pages_alloc(WINDOW / PAGE);
    bool ok = window && unpack(data, n, out, ctx);
    if (window) pages_free(window, WINDOW / PAGE);
    window = NULL;
    busy = false;
    return ok;
}

/* --- PNG ----------------------------------------------------------------------------- */
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
struct png { struct sink s; int depth, color, bpp; size_t row_n, got; u8 *row, *old, *rgb; const u8 *palette, *clear; int colors, clears; };
static bool png_bytes(void *ctx, const u8 *p, size_t n) {
    struct png *g = ctx;
    while (n && g->s.y < g->s.h) {
        size_t k = g->row_n + 1 - g->got;
        if (k > n) k = n;
        memcpy(g->row + g->got, p, k);
        p += k; n -= k; g->got += k;
        if (g->got <= g->row_n) break;
        g->got = 0;
        u8 *r = g->row + 1, *o = g->old + 1;
        int how = g->row[0], bpp = g->bpp;
        for (size_t i = 0; i < g->row_n; i++) {
            int a = i >= (size_t)bpp ? r[i - bpp] : 0, b = o[i], c = i >= (size_t)bpp ? o[i - bpp] : 0, v = 0;
            if (how == 1) v = a; else if (how == 2) v = b; else if (how == 3) v = (a + b) / 2;
            else if (how == 4) { int q = a + b - c, x = q > a ? q - a : a - q, y = q > b ? q - b : b - q, z = q > c ? q - c : c - q; v = x <= y && x <= z ? a : y <= z ? b : c; }
            r[i] += v;
        }
        for (int x = 0; x < g->s.w; x++) {
            int step = g->depth == 16 ? 2 : 1, alpha = 255;
            u8 *to = g->rgb + x * 3;
            if (g->color == 2 || g->color == 6) {
                const u8 *q = r + (size_t)x * (g->color == 6 ? 4 : 3) * step;
                to[0] = q[0]; to[1] = q[step]; to[2] = q[2 * step];
                if (g->color == 6) alpha = q[3 * step];
            } else if (g->color == 4) { const u8 *q = r + (size_t)x * 2 * step; to[0] = to[1] = to[2] = q[0]; alpha = q[step]; }
            else {
                int v = g->depth == 16 ? r[x * 2] : g->depth == 8 ? r[x] : r[x * g->depth / 8] >> (8 - g->depth - x * g->depth % 8) & ((1 << g->depth) - 1);
                if (g->color == 3) { if (v >= g->colors) v = 0; memcpy(to, g->palette + v * 3, 3); if (v < g->clears) alpha = g->clear[v]; }
                else to[0] = to[1] = to[2] = g->depth >= 8 ? v : v * 255 / ((1 << g->depth) - 1);
            }
            if (alpha < 255) for (int k = 0; k < 3; k++) to[k] = (to[k] * alpha + 255 * (255 - alpha)) / 255;   /* over white paper */
        }
        sink_row(&g->s, g->rgb);
        u8 *t = g->row; g->row = g->old; g->old = t;
    }
    return g->s.y < g->s.h;
}
static void png(struct picture *p, const u8 *d, size_t n, int max_w) {
    static struct png g;
    memset(&g, 0, sizeof g);
    p->error = "It is damaged";
    if (n < 33 || memcmp(d + 12, "IHDR", 4)) return;
    u32 w = be32(d + 16), h = be32(d + 20);
    g.depth = d[24]; g.color = d[25];
    static const u8 parts[7] = { 1, 0, 3, 1, 2, 0, 4 };
    if (g.color > 6 || !parts[g.color] || (g.depth != 1 && g.depth != 2 && g.depth != 4 && g.depth != 8 && g.depth != 16) || (g.depth < 8 && g.color != 0 && g.color != 3) || (g.color == 3 && g.depth > 8)) return;
    if (d[28]) { p->error = "Interlaced PNGs are not supported yet"; return; }
    if (w > 16384 || h > 16384) { p->error = "It is too big"; return; }
    /* The packed part comes in pieces; put them in one row first. */
    size_t total = 0, at = 8;
    for (int pass = 0; pass < 2; pass++) {
        static u8 *all;
        if (pass) { if (!total || !(all = kmalloc(total))) return; total = 0; }
        for (at = 8; at + 12 <= n; ) {
            u32 len = be32(d + at);
            if (len > n - at - 12) break;
            const u8 *q = d + at + 8;
            if (!memcmp(d + at + 4, "PLTE", 4)) { g.palette = q; g.colors = len / 3; }
            if (!memcmp(d + at + 4, "tRNS", 4)) { g.clear = q; g.clears = g.color == 3 ? len : 0; }
            if (!memcmp(d + at + 4, "IDAT", 4)) { if (pass) memcpy(all + total, q, len); total += len; }
            at += len + 12;
        }
        if (!pass) continue;
        g.bpp = most(parts[g.color] * g.depth / 8, 1);
        g.row_n = ((size_t)w * parts[g.color] * g.depth + 7) / 8;
        u8 *a = NULL, *b = NULL;
        if ((g.color != 3 || g.colors) && total > 2 && sink_open(&g.s, p, w, h, max_w)) {
            a = g.row = kmalloc(g.row_n + 1); b = g.old = kmalloc(g.row_n + 1); g.rgb = kmalloc(w * 3);
            if (a && b && g.rgb) { memset(b, 0, g.row_n + 1); inflate_to(all + 2, total - 2, png_bytes, &g); if (g.s.row) p->error = NULL; }
            sink_close(&g.s);
        }
        kfree(a); kfree(b); kfree(g.rgb); kfree(all);
    }
}

/* --- GIF: the first picture of it ------------------------------------------------------- */
static void gif(struct picture *p, const u8 *d, size_t n, int max_w) {
    p->error = "It is damaged";
    if (n < 13) return;
    int w = d[6] | d[7] << 8, h = d[8] | d[9] << 8, clear = -1;
    size_t at = 13;
    const u8 *colors = d + 13;
    int color_n = d[10] & 128 ? 2 << (d[10] & 7) : 0;
    at += color_n * 3;
    while (at < n && d[at] != 0x2C) {
        if (d[at] != 0x21 || at + 2 >= n) return;
        if (d[at + 1] == 0xF9 && at + 7 < n && d[at + 3] & 1) clear = d[at + 6];
        for (at += 2; at < n && d[at]; at += d[at] + 1) {}
        at++;
    }
    if (at + 10 >= n) return;
    int fx = d[at + 1] | d[at + 2] << 8, fy = d[at + 3] | d[at + 4] << 8, fw = d[at + 5] | d[at + 6] << 8, fh = d[at + 7] | d[at + 8] << 8, flags = d[at + 9];
    at += 10;
    if (flags & 128) { colors = d + at; color_n = 2 << (flags & 7); at += color_n * 3; }
    if (at >= n || !color_n || !fw || !fh || (long)fw * fh > 8L << 20 || fx + fw > w || fy + fh > h) return;
    int least_bits = d[at++];
    if (least_bits < 2 || least_bits > 8) return;
    u8 *dots = kmalloc((size_t)fw * fh), *row = kmalloc(w * 3);
    static u16 before[4096]; static u8 last[4096], pile[4097];
    if (!dots || !row) { kfree(dots); kfree(row); p->error = "Not enough memory"; return; }
    memset(dots, clear < 0 ? 0 : clear, (size_t)fw * fh);
    int stop = (1 << least_bits) + 1, next = stop + 1, bits = least_bits + 1, old = -1, first = 0, have = 0, left = 0;
    u32 hold = 0;
    size_t put = 0, all = (size_t)fw * fh;
    while (put < all) {
        while (have < bits) {
            if (!left) { if (at >= n || !d[at]) goto end; left = d[at++]; }
            if (at >= n) goto end;
            hold |= (u32)d[at++] << have; have += 8; left--;
        }
        int code = hold & ((1 << bits) - 1);
        hold >>= bits; have -= bits;
        if (code == stop) break;
        if (code == stop - 1) { next = stop + 1; bits = least_bits + 1; old = -1; continue; }
        if (code > next || (code == next && old < 0)) break;
        int c = code, k = 0;
        if (c == next) { pile[k++] = first; c = old; }
        while (c > stop && k < 4096) { pile[k++] = last[c]; c = before[c]; }
        if (c >= stop - 1) break;
        pile[k++] = first = c;
        while (k && put < all) dots[put++] = pile[--k];
        if (old >= 0 && next < 4096) { before[next] = old; last[next++] = first; if (next == 1 << bits && bits < 12) bits++; }
        old = code;
    }
end:;
    struct sink s;
    if (sink_open(&s, p, w, h, max_w)) {
        for (int y = 0; y < h; y++) {
            memset(row, 255, w * 3);
            int r = y - fy;
            if (r >= 0 && r < fh) {
                if (flags & 64) {                   /* stored every 8th row first, then the ones between */
                    int a = (fh + 7) / 8, b = a + (fh + 3) / 8, c = b + (fh + 1) / 4;
                    r = r % 8 == 0 ? r / 8 : r % 8 == 4 ? a + r / 8 : r % 4 == 2 ? b + r / 4 : c + r / 2;
                }
                for (int x = 0; x < fw; x++) { int v = dots[(size_t)r * fw + x]; if (v != clear && v < color_n) memcpy(row + (fx + x) * 3, colors + v * 3, 3); }
            }
            sink_row(&s, row);
        }
        sink_close(&s);
        p->error = NULL;
    }
    kfree(dots); kfree(row);
}

/* --- JPEG --------------------------------------------------------------------------------- */
struct huff { u8 count[17], value[256]; bool ok; };
static struct jpeg {
    const u8 *p, *end; u32 hold; int have; bool done;       /* done: ran into a marker */
    int w, h, parts, mw, mh, restart, eob;
    struct part { int id, hs, vs, tq, td, ta, dc, bw, bh; short *blocks; u8 *plane; } part[3];
    u16 quant[4][64]; struct huff dc[4], ac[4];
} j;
static const u8 zigzag[64] = { 0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63 };
static int jbit(void) {
    if (!j.have) {
        u8 b = 0;
        if (!j.done && j.p < j.end) {
            b = *j.p++;
            if (b == 0xFF) { while (j.p < j.end && *j.p == 0xFF) j.p++; if (j.p < j.end && *j.p == 0) j.p++; else { j.done = true; j.p--; b = 0; } }
        } else j.done = true;
        j.hold = b; j.have = 8;
    }
    return j.hold >> --j.have & 1;
}
static int jbits(int n) { int v = 0; while (n--) v = v << 1 | jbit(); return v; }
static int jnumber(int n) { if (!n) return 0; int v = jbits(n); return v < 1 << (n - 1) ? v - (1 << n) + 1 : v; }
static int jsymbol(const struct huff *h) {
    int code = 0, first = 0, at = 0;
    for (int n = 1; n <= 16; n++) {
        code = code << 1 | jbit();
        if (code - first < h->count[n]) return h->value[at + code - first];
        at += h->count[n]; first = (first + h->count[n]) << 1;
    }
    return 0;
}
/* One block of one pass. Baseline is the pass that has everything: 0-63, exact. */
static void jblock(struct part *c, short *b, int from, int to, int high, int low) {
    const struct huff *ac = &j.ac[c->ta];
    int k = from;
    if (!k) {
        if (!high) { c->dc += jnumber(jsymbol(&j.dc[c->td]) & 15); b[0] = c->dc * (1 << low); }
        else if (jbit()) b[0] |= 1 << low;
        k++;
    }
    if (to < k) return;
    if (!high) {
        if (j.eob) { j.eob--; return; }
        for (; k <= to; k++) {
            int s = jsymbol(ac), run = s >> 4, n = s & 15;
            if (!n) { if (run == 15) { k += 15; continue; } j.eob = (1 << run) - 1 + (run ? jbits(run) : 0); return; }
            k += run;
            if (k > 63) return;
            b[zigzag[k]] = jnumber(n) * (1 << low);
        }
        return;
    }
    int one = 1 << low;
    if (!j.eob) for (; k <= to; k++) {
        int s = jsymbol(ac), run = s >> 4, v = 0;
        if (s & 15) v = jbit() ? one : -one;
        else if (run < 15) { j.eob = (1 << run) + (run ? jbits(run) : 0); break; }
        for (; k <= to; k++) {
            short *q = &b[zigzag[k]];
            if (*q) { if (jbit() && !(*q & one)) *q += *q > 0 ? one : -one; }
            else if (!run--) { if (v) *q = v; break; }
        }
        if (j.done) return;
    }
    if (j.eob) {
        for (; k <= to; k++) { short *q = &b[zigzag[k]]; if (*q && jbit() && !(*q & one)) *q += *q > 0 ? one : -one; }
        j.eob--;
    }
}
static void jwave(int *v, int step, int shift) {        /* 8 numbers back from frequencies; 12-bit fractions */
    int a = v[0], b = v[4 * step], c = v[2 * step], d = v[6 * step];
    long p1 = (long)(c + d) * 2217, t2 = p1 - (long)d * 7567, t3 = p1 + (long)c * 3135, t0 = ((long)a + b) * 4096, t1 = ((long)a - b) * 4096;
    long x0 = t0 + t3, x3 = t0 - t3, x1 = t1 + t2, x2 = t1 - t2;
    long o0 = v[7 * step], o1 = v[5 * step], o2 = v[3 * step], o3 = v[step];
    long p3 = o0 + o2, p4 = o1 + o3, q1 = o0 + o3, q2 = o1 + o2, p5 = (p3 + p4) * 4816;
    o0 *= 1223; o1 *= 8410; o2 *= 12586; o3 *= 6149;
    q1 = p5 - q1 * 3685; q2 = p5 - q2 * 10497; p3 *= -8034; p4 *= -1597;
    o3 += q1 + p4; o2 += q2 + p3; o1 += q2 + p4; o0 += q1 + p3;
    long r = 1L << (shift - 1);
    v[0] = (x0 + o3 + r) >> shift; v[7 * step] = (x0 - o3 + r) >> shift;
    v[step] = (x1 + o2 + r) >> shift; v[6 * step] = (x1 - o2 + r) >> shift;
    v[2 * step] = (x2 + o1 + r) >> shift; v[5 * step] = (x2 - o1 + r) >> shift;
    v[3 * step] = (x3 + o0 + r) >> shift; v[4 * step] = (x3 - o0 + r) >> shift;
}
static void jdots(const short *b, const u16 *q, u8 *to, int pitch) {
    int v[64];
    for (int i = 0; i < 64; i++) v[i] = clamp(b[i] * q[i], -32768, 32767);
    for (int i = 0; i < 8; i++) jwave(v + i, 8, 10);
    for (int i = 0; i < 8; i++) { jwave(v + i * 8, 1, 17); for (int x = 0; x < 8; x++) to[i * pitch + x] = clamp(v[i * 8 + x] + 128, 0, 255); }
}
static void jrow_out(struct sink *s, u8 *rgb, int mcu_row) {    /* one row of finished blocks, as colors */
    int hm = j.part[0].hs, vm = j.part[0].vs;
    for (int i = 1; i < j.parts; i++) { hm = most(hm, j.part[i].hs); vm = most(vm, j.part[i].vs); }
    for (int y = 0; y < j.mh && mcu_row * j.mh + y < j.h; y++) {
        for (int x = 0; x < j.w; x++) {
            int v[3] = { 0, 128, 128 };
            for (int i = 0; i < j.parts; i++) { struct part *c = &j.part[i]; v[i] = c->plane[(size_t)(y * c->vs / vm) * c->bw * 8 + x * c->hs / hm]; }
            int l = v[0] * 65536 + 32768, cb = v[1] - 128, cr = v[2] - 128;
            rgb[x * 3] = clamp((l + 91881 * cr) >> 16, 0, 255); rgb[x * 3 + 1] = clamp((l - 22554 * cb - 46802 * cr) >> 16, 0, 255); rgb[x * 3 + 2] = clamp((l + 116130 * cb) >> 16, 0, 255);
        }
        sink_row(s, rgb);
    }
}
static void jrestart(void) {
    j.have = 0; j.eob = 0;
    for (int i = 0; i < j.parts; i++) j.part[i].dc = 0;
    while (j.p + 1 < j.end && !(j.p[0] == 0xFF && j.p[1] >= 0xD0 && j.p[1] <= 0xD7)) { if (j.p[0] == 0xFF && j.p[1] && j.p[1] != 0xFF) return; j.p++; }
    j.p += 2; j.done = false;
}
static void jpeg(struct picture *p, const u8 *d, size_t n, int max_w) {
    memset(&j, 0, sizeof j);
    struct sink s = {0};
    u8 *rgb = NULL;
    bool progressive = false, ready = false;
    int scans = 0;
    int mx = 0, my = 0;
    p->error = "It is damaged";
    for (size_t at = 2; at + 4 <= n; ) {
        if (d[at] != 0xFF) { at++; continue; }
        int m = d[at + 1];
        if (m == 0xFF || m == 0 || m == 1 || (m >= 0xD0 && m <= 0xD8)) { at += m == 0xFF ? 1 : 2; continue; }
        if (m == 0xD9) break;
        size_t len = d[at + 2] << 8 | d[at + 3];
        const u8 *q = d + at + 4, *e = d + at + 2 + len;
        if (len < 2 || at + 2 + len > n) break;
        at += 2 + len;
        if (m == 0xDB) while (q < e) {
            int t = *q & 15, wide = *q >> 4; q++;
            if (t > 3 || e - q < 64 * (wide ? 2 : 1)) goto out;
            for (int i = 0; i < 64; i++) { j.quant[t][zigzag[i]] = wide ? q[0] << 8 | q[1] : q[0]; q += wide ? 2 : 1; }
        } else if (m == 0xC4) while (e - q >= 17) {
            int t = *q & 15, sum = 0;
            struct huff *h = *q >> 4 ? &j.ac[t & 3] : &j.dc[t & 3];
            q++;
            for (int i = 1; i <= 16; i++) sum += h->count[i] = q[i - 1];
            q += 16;
            if (t > 3 || sum > 256 || e - q < sum) goto out;
            memcpy(h->value, q, sum); h->ok = true;
            q += sum;
        } else if (m == 0xDD && len >= 4) j.restart = q[0] << 8 | q[1];
        else if (m == 0xC0 || m == 0xC1 || m == 0xC2) {
            if (ready || len < 11) goto out;
            progressive = m == 0xC2;
            j.h = q[1] << 8 | q[2]; j.w = q[3] << 8 | q[4]; j.parts = q[5];
            if (q[0] != 8 || (j.parts != 1 && j.parts != 3) || len < 8 + 3u * j.parts || !j.w || !j.h) { p->error = "This kind of JPEG is not supported"; goto out; }
            int hm = 1, vm = 1;
            for (int i = 0; i < j.parts; i++) {
                struct part *c = &j.part[i];
                c->id = q[6 + i * 3]; c->hs = q[7 + i * 3] >> 4; c->vs = q[7 + i * 3] & 15; c->tq = q[8 + i * 3] & 3;
                if (j.parts == 1) c->hs = c->vs = 1;
                if (!c->hs || !c->vs || c->hs > 4 || c->vs > 4) goto out;
                hm = most(hm, c->hs); vm = most(vm, c->vs);
            }
            j.mw = 8 * hm; j.mh = 8 * vm;
            mx = (j.w + j.mw - 1) / j.mw; my = (j.h + j.mh - 1) / j.mh;
            if (!sink_open(&s, p, j.w, j.h, max_w)) goto out;
            p->error = "Not enough memory";
            if (progressive && (long)mx * my * j.mw * j.mh > 12L << 20) { p->error = "It is too big"; goto out; }
            for (int i = 0; i < j.parts; i++) {     /* one row of blocks, or all of them if they come in passes */
                struct part *c = &j.part[i];
                c->bw = mx * c->hs; c->bh = progressive ? my * c->vs : c->vs;
                size_t bytes = (size_t)c->bw * c->bh * 128;
                if (!(c->blocks = kmalloc(bytes)) || !(c->plane = kmalloc((size_t)c->bw * 64 * c->vs))) goto out;
                memset(c->blocks, 0, bytes);
            }
            if (!(rgb = kmalloc(j.w * 3))) goto out;
            ready = true;
            p->error = "It is damaged";
        } else if (m >= 0xC3 && m <= 0xCF && m != 0xC8 && m != 0xCC) { p->error = "This kind of JPEG is not supported"; goto out; }
        else if (m == 0xDA) {
            if (++scans > 64) break;                /* honest ones have about ten; thousands would keep us busy for minutes */
            int count = q[0], which[3];
            if (!ready || count < 1 || count > j.parts || len < 6 + 2u * count) goto out;
            for (int i = 0; i < count; i++) {
                which[i] = -1;
                for (int k = 0; k < j.parts; k++) if (j.part[k].id == q[1 + i * 2]) which[i] = k;
                if (which[i] < 0) goto out;
                j.part[which[i]].td = q[2 + i * 2] >> 4 & 3; j.part[which[i]].ta = q[2 + i * 2] & 3;
            }
            int from = q[1 + count * 2], to = q[2 + count * 2], high = q[3 + count * 2] >> 4, low = q[3 + count * 2] & 15;
            if (!progressive) { from = 0; to = 63; high = low = 0; }
            if (from > 63 || to > 63 || to < from || low > 13) goto out;
            j.p = d + at; j.end = d + n; j.have = 0; j.done = false; j.eob = 0;
            for (int i = 0; i < j.parts; i++) j.part[i].dc = 0;
            bool alone = count == 1 && j.parts > 1;
            struct part *c = &j.part[which[0]];
            int hm = j.mw / 8, vm = j.mh / 8;
            int nx = alone ? (j.w * c->hs + hm * 8 - 1) / (hm * 8) : mx, ny = alone ? (j.h * c->vs + vm * 8 - 1) / (vm * 8) : my, left = j.restart;
            if (!progressive && alone) { p->error = "This kind of JPEG is not supported"; goto out; }
            for (int y = 0; y < ny; y++) {
                if (!progressive) for (int i = 0; i < j.parts; i++) memset(j.part[i].blocks, 0, (size_t)j.part[i].bw * j.part[i].bh * 128);
                for (int x = 0; x < nx; x++) {
                    if (j.restart && !left--) { jrestart(); left = j.restart - 1; }
                    if (alone) { jblock(c, c->blocks + ((size_t)y * c->bw + x) * 64, from, to, high, low); continue; }
                    for (int i = 0; i < count; i++) {
                        struct part *k = &j.part[which[i]];
                        for (int v = 0; v < k->vs; v++) for (int u = 0; u < k->hs; u++)
                            jblock(k, k->blocks + ((size_t)((progressive ? y * k->vs : 0) + v) * k->bw + x * k->hs + u) * 64, from, to, high, low);
                    }
                }
                if (progressive) continue;
                for (int i = 0; i < j.parts; i++) { struct part *k = &j.part[i]; for (int b = 0; b < k->bw * k->vs; b++) jdots(k->blocks + b * 64, j.quant[k->tq], k->plane + (size_t)(b / k->bw) * k->bw * 64 + b % k->bw * 8, k->bw * 8); }
                jrow_out(&s, rgb, y);
            }
            p->error = NULL;
            if (!progressive) goto out;
            at = j.p - d;
        }
    }
    if (progressive && ready && !p->error) for (int y = 0; y < my; y++) {
        for (int i = 0; i < j.parts; i++) { struct part *k = &j.part[i]; for (int b = 0; b < k->bw * k->vs; b++) jdots(k->blocks + ((size_t)y * k->vs * k->bw + b) * 64, j.quant[k->tq], k->plane + (size_t)(b / k->bw) * k->bw * 64 + b % k->bw * 8, k->bw * 8); }
        jrow_out(&s, rgb, y);
    }
out:
    if (s.sum) sink_close(&s);
    kfree(rgb);
    for (int i = 0; i < 3; i++) { kfree(j.part[i].blocks); kfree(j.part[i].plane); }
}

void picture_free(struct picture *p) { canvas_free(&p->c, &p->pages); p->c.pixels = NULL; }
bool picture_load(struct picture *p, const u8 *d, size_t n, int max_w) {
    memset(p, 0, sizeof *p);
    if (n > 8 && !memcmp(d, "\x89PNG\r\n\x1a\n", 8)) png(p, d, n, max_w);
    else if (n > 3 && d[0] == 0xFF && d[1] == 0xD8) jpeg(p, d, n, max_w);
    else if (n > 6 && !memcmp(d, "GIF8", 4)) gif(p, d, n, max_w);
    else p->error = "This kind of picture is not supported yet";
    if (p->error) picture_free(p);
    return !p->error;
}

/* --- The squeezer: "the same 9 bytes as 40 back" instead of those bytes. Fast, and
 * good on text. Each step: how many plain bytes, those bytes, how far back, how long. */
static u8 *put_number(u8 *o, u32 v) { while (v >= 128) { *o++ = v | 128; v >>= 7; } *o++ = v; return o; }
static bool get_number(const u8 **p, const u8 *end, u32 *v) {
    *v = 0;
    for (int s = 0; s < 32; s += 7) { if (*p >= end) return false; u8 b = *(*p)++; *v |= (u32)(b & 127) << s; if (!(b & 128)) return true; }
    return false;
}
static size_t squeeze_with(u32 *seen, const u8 *in, size_t n, u8 *out, size_t room) {      /* 0: it would not fit */
    memset(seen, 0, 8192 * 4);
    u8 *o = out, *end = out + room;
    size_t plain = 0, i = 0;
    while (i < n) {
        u32 len = 0, back = 0;
        if (i + 4 <= n) {
            u32 v; memcpy(&v, in + i, 4);
            u32 h = v * 2654435761u >> 19, at = seen[h];
            seen[h] = i + 1;
            if (at && !memcmp(in + at - 1, in + i, 4)) { back = i - (at - 1); len = 4; while (i + len < n && in[i + len] == in[i + len - back]) len++; }
        }
        if (len < 5) { i++; continue; }
        if ((size_t)(end - o) < i - plain + 16) return 0;
        o = put_number(o, i - plain); memcpy(o, in + plain, i - plain); o += i - plain;
        o = put_number(o, back); o = put_number(o, len);
        i += len; plain = i;
    }
    if ((size_t)(end - o) < n - plain + 8) return 0;
    o = put_number(o, n - plain); memcpy(o, in + plain, n - plain); o += n - plain;
    return o - out;
}
size_t squeeze(const u8 *in, size_t n, u8 *out, size_t room) {
    u32 *seen = pages_alloc(8192 * 4 / PAGE);
    size_t k = seen ? squeeze_with(seen, in, n, out, room) : 0;
    if (seen) pages_free(seen, 8192 * 4 / PAGE);
    return k;
}
bool unsqueeze(const u8 *in, size_t n, u8 *out, size_t want) {
    const u8 *end = in + n;
    size_t at = 0;
    while (at < want) {
        u32 plain, back, len;
        if (!get_number(&in, end, &plain) || plain > (size_t)(end - in) || plain > want - at) return false;
        memcpy(out + at, in, plain); in += plain; at += plain;
        if (at == want) return true;
        if (!get_number(&in, end, &back) || !get_number(&in, end, &len) || !back || back > at || len > want - at) return false;
        for (; len--; at++) out[at] = out[at - back];
    }
    return true;
}
