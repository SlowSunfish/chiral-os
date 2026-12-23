/* Is this really that website? It sends a certificate: "this name owns this key",
 * signed by someone, whose own certificate is signed by someone else, up to one
 * of the few in roots.h that we trust from the start. Every link must hold.
 *
 * What is checked: the signatures, the dates, the name, and that each signer was
 * allowed to sign. What is NOT: whether a certificate was cancelled early.
 * Nothing here is secret, only public keys and signatures, so it need not hide
 * how long it takes. */
#include "net.h"
#include "../kernel/crypto.h"
#include "roots.h"

/* --- SHA-384 and SHA-512 --------------------------------------------------------- */
static const u64 K[80] = {
#include "sha512_table.h"
};
#define ROR(x, n) ((x) >> (n) | (x) << (64 - (n)))
static void sha512_any(const u8 *data, size_t n, u8 *out, int size) {
    u64 h[8], w[80];
    static const u64 h384[8] = { 0xcbbb9d5dc1059ed8, 0x629a292a367cd507, 0x9159015a3070dd17, 0x152fecd8f70e5939, 0x67332667ffc00b31, 0x8eb44a8768581511, 0xdb0c2e0d64f98fa7, 0x47b5481dbefa4fa4 };
    static const u64 h512[8] = { 0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1, 0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179 };
    memcpy(h, size == 48 ? h384 : h512, 64);
    for (size_t at = 0, end = (n + 17 + 127) / 128 * 128; at < end; at += 128) {
        u8 b[128] = {0};
        if (at < n) memcpy(b, data + at, n - at < 128 ? n - at : 128);
        if (at <= n && n < at + 128) b[n - at] = 0x80;
        if (at + 128 == end) for (int i = 0; i < 8; i++) b[127 - i] = (u64)n * 8 >> 8 * i;
        for (int i = 0; i < 16; i++) { w[i] = 0; for (int k = 0; k < 8; k++) w[i] = w[i] << 8 | b[i * 8 + k]; }
        for (int i = 16; i < 80; i++) w[i] = w[i - 16] + w[i - 7] + (ROR(w[i - 15], 1) ^ ROR(w[i - 15], 8) ^ w[i - 15] >> 7) + (ROR(w[i - 2], 19) ^ ROR(w[i - 2], 61) ^ w[i - 2] >> 6);
        u64 v[8];
        memcpy(v, h, 64);
        for (int i = 0; i < 80; i++) {
            u64 t = v[7] + (ROR(v[4], 14) ^ ROR(v[4], 18) ^ ROR(v[4], 41)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
            u64 u = (ROR(v[0], 28) ^ ROR(v[0], 34) ^ ROR(v[0], 39)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            memmove(v + 1, v, 56);
            v[4] += t; v[0] = t + u;
        }
        for (int i = 0; i < 8; i++) h[i] += v[i];
    }
    for (int i = 0; i < size; i++) out[i] = h[i / 8] >> (56 - i % 8 * 8);
}
static void hash(int size, const void *data, size_t n, u8 *out) { if (size == 32) sha256(data, n, out); else sha512_any(data, n, out, size); }

/* --- Big numbers: 64 bits in each piece, smallest piece first --------------------------- */
#define PIECES 64                                   /* 4096 bits */
typedef unsigned __int128 u128;
static void from_bytes(u64 *a, int len, const u8 *p, size_t n) {
    memset(a, 0, len * 8);
    for (size_t i = 0; i < n && i < (size_t)len * 8; i++) a[i / 8] |= (u64)p[n - 1 - i] << i % 8 * 8;
}
static int compare(const u64 *a, const u64 *b, int len) { while (len--) if (a[len] != b[len]) return a[len] < b[len] ? -1 : 1; return 0; }
static bool is_zero(const u64 *a, int len) { u64 v = 0; while (len--) v |= a[len]; return !v; }
static u64 subtract(u64 *r, const u64 *a, const u64 *b, int len) { u64 c = 0; for (int i = 0; i < len; i++) { u128 d = (u128)a[i] - b[i] - c; r[i] = d; c = d >> 64 & 1; } return c; }
static u64 add(u64 *r, const u64 *a, const u64 *b, int len) { u64 c = 0; for (int i = 0; i < len; i++) { u128 d = (u128)a[i] + b[i] + c; r[i] = d; c = d >> 64; } return c; }
/* Arithmetic "around the clock" of an odd number m, the way Montgomery does it. */
struct clock { int len; u64 m[PIECES], one[PIECES], square[PIECES], inverse; };
static void c_add(const struct clock *c, u64 *r, const u64 *a, const u64 *b) { u64 t[PIECES]; if (add(r, a, b, c->len) || compare(r, c->m, c->len) >= 0) { subtract(t, r, c->m, c->len); memcpy(r, t, c->len * 8); } }
static void c_sub(const struct clock *c, u64 *r, const u64 *a, const u64 *b) { if (subtract(r, a, b, c->len)) add(r, r, c->m, c->len); }
static void c_mul(const struct clock *c, u64 *r, const u64 *a, const u64 *b) {
    static u64 t[PIECES + 2];
    int len = c->len;
    memset(t, 0, (len + 2) * 8);
    for (int i = 0; i < len; i++) {
        u64 carry = 0;
        for (int k = 0; k < len; k++) { u128 v = (u128)a[k] * b[i] + t[k] + carry; t[k] = v; carry = v >> 64; }
        u128 v = (u128)t[len] + carry; t[len] = v; t[len + 1] = v >> 64;
        u64 q = t[0] * c->inverse;
        v = (u128)q * c->m[0] + t[0]; carry = v >> 64;
        for (int k = 1; k < len; k++) { v = (u128)q * c->m[k] + t[k] + carry; t[k - 1] = v; carry = v >> 64; }
        v = (u128)t[len] + carry; t[len - 1] = v; t[len] = t[len + 1] + (v >> 64);
    }
    if (t[len] || compare(t, c->m, len) >= 0) subtract(r, t, c->m, len); else memcpy(r, t, len * 8);
}
static void c_make(struct clock *c, const u8 *m, size_t n) {
    c->len = (n + 7) / 8;
    from_bytes(c->m, c->len, m, n);
    c->inverse = 1;
    for (int i = 0; i < 6; i++) c->inverse *= 2 - c->m[0] * c->inverse;
    c->inverse = -c->inverse;
    memset(c->one, 0, sizeof c->one); c->one[0] = 1;
    for (int i = 0; i < 128 * c->len; i++) { if (i == 64 * c->len) memcpy(c->square, c->one, sizeof c->one); c_add(c, i < 64 * c->len ? c->one : c->square, i < 64 * c->len ? c->one : c->square, i < 64 * c->len ? c->one : c->square); }
}
static void c_enter(const struct clock *c, u64 *r, const u64 *a) { c_mul(c, r, a, c->square); }
static void c_leave(const struct clock *c, u64 *r, const u64 *a) { u64 one[PIECES] = { 1 }; c_mul(c, r, a, one); }
static void c_invert(const struct clock *c, u64 *r, const u64 *a) {     /* for prime clocks: a to the power m - 2 */
    u64 e[PIECES], two[PIECES] = { 2 }, v[PIECES], base[PIECES];
    subtract(e, c->m, two, c->len);
    memcpy(v, c->one, c->len * 8); memcpy(base, a, c->len * 8);
    for (int i = c->len * 64 - 1; i >= 0; i--) { c_mul(c, v, v, v); if (e[i / 64] >> i % 64 & 1) c_mul(c, v, v, base); }
    memcpy(r, v, c->len * 8);
}

/* --- RSA ------------------------------------------------------------------------------------- */
static struct clock rsa;                            /* big, so not on the stack; one check at a time */
static bool rsa_open(const struct key *k, const u8 *sig, size_t n, u8 *out) {
    static u64 a[PIECES], b[PIECES];
    if (k->a.n < 256 || k->a.n > 512 || n != k->a.n || !(k->a.p[k->a.n - 1] & 1) || !k->a.p[0] || k->b.n > 4 || !k->b.n) return false;
    u32 e = 0;
    for (size_t i = 0; i < k->b.n; i++) e = e << 8 | k->b.p[i];
    if (e < 3 || !(e & 1)) return false;
    c_make(&rsa, k->a.p, k->a.n);
    from_bytes(a, rsa.len, sig, n);
    if (compare(a, rsa.m, rsa.len) >= 0) return false;
    c_enter(&rsa, a, a);
    memcpy(b, a, rsa.len * 8);
    for (int i = 30 - __builtin_clz(e); i >= 0; i--) { c_mul(&rsa, b, b, b); if (e >> i & 1) c_mul(&rsa, b, b, a); }
    c_leave(&rsa, b, b);
    for (size_t i = 0; i < n; i++) out[n - 1 - i] = b[i / 8] >> i % 8 * 8;
    return true;
}
static bool rsa_plain(const struct key *k, int size, const u8 *h, const u8 *sig, size_t n) {
    static const u8 about[3][19] = { { 0x30,0x31,0x30,0x0d,6,9,0x60,0x86,0x48,1,0x65,3,4,2,1,5,0,4,0x20 }, { 0x30,0x41,0x30,0x0d,6,9,0x60,0x86,0x48,1,0x65,3,4,2,2,5,0,4,0x30 }, { 0x30,0x51,0x30,0x0d,6,9,0x60,0x86,0x48,1,0x65,3,4,2,3,5,0,4,0x40 } };
    static u8 m[512], want[512];
    if (!rsa_open(k, sig, n, m)) return false;
    memset(want, 0xFF, n);                          /* build the one right answer, and compare all of it */
    want[0] = 0; want[1] = 1; want[n - size - 20] = 0;
    memcpy(want + n - size - 19, about[size == 32 ? 0 : size == 48 ? 1 : 2], 19);
    memcpy(want + n - size, h, size);
    return !memcmp(m, want, n);
}
static bool rsa_pss(const struct key *k, int size, const u8 *h, const u8 *sig, size_t n) {
    static u8 m[512], block[512 + 8];
    if (!rsa_open(k, sig, n, m)) return false;
    int bits = n * 8 - 1 - __builtin_clz((u32)k->a.p[0] << 24);     /* one less than the key has */
    size_t len = (bits + 7) / 8;
    u8 *e = m + n - len, mask[64], seed[68];
    if (n != len && m[0]) return false;
    if (len < 2u * size + 2 || e[len - 1] != 0xBC) return false;
    size_t db = len - size - 1;
    int spare = 8 * len - bits;
    if (e[0] & ~(0xFF >> spare)) return false;
    memcpy(seed, e + db, size);
    for (size_t i = 0; i < db; i += size) {
        u32 c = i / size;
        seed[size] = c >> 24; seed[size + 1] = c >> 16; seed[size + 2] = c >> 8; seed[size + 3] = c;
        hash(size, seed, size + 4, mask);
        for (size_t j = 0; j < (size_t)size && i + j < db; j++) e[i + j] ^= mask[j];
    }
    e[0] &= 0xFF >> spare;
    size_t salt = db - size;
    for (size_t i = 0; i + 1 < salt; i++) if (e[i]) return false;
    if (e[salt - 1] != 1) return false;
    memset(block, 0, 8); memcpy(block + 8, h, size); memcpy(block + 8 + size, e + salt, size);
    hash(size, block, 8 + 2 * size, mask);
    return !memcmp(mask, e + db, size);
}

/* --- Elliptic curves: P-256 and P-384 ------------------------------------------------------------ */
static const u8 curves[2][5][48] = {
#include "curves.h"
};
struct dot { u64 x[6], y[6], z[6]; };               /* z = 0: the "zero" of the curve */
static struct clock field, order;
static void dot_double(struct dot *r, const struct dot *p) {
    const struct clock *f = &field;
    u64 d[6], g[6], b[6], a[6], t[6], x[6], y[6], z[6];
    c_mul(f, d, p->z, p->z); c_mul(f, g, p->y, p->y); c_mul(f, b, p->x, g);
    c_sub(f, t, p->x, d); c_add(f, a, p->x, d); c_mul(f, a, a, t); c_add(f, t, a, a); c_add(f, a, a, t);
    c_add(f, b, b, b); c_add(f, b, b, b);
    c_mul(f, x, a, a); c_sub(f, x, x, b); c_sub(f, x, x, b);
    c_add(f, z, p->y, p->z); c_mul(f, z, z, z); c_sub(f, z, z, g); c_sub(f, z, z, d);
    c_sub(f, t, b, x); c_mul(f, y, a, t); c_mul(f, g, g, g); c_add(f, g, g, g); c_add(f, g, g, g); c_add(f, g, g, g); c_sub(f, y, y, g);
    memcpy(r->x, x, 48); memcpy(r->y, y, 48); memcpy(r->z, z, 48);
}
static void dot_add(struct dot *r, const struct dot *p, const struct dot *q) {
    const struct clock *f = &field;
    if (is_zero(p->z, f->len)) { *r = *q; return; }
    if (is_zero(q->z, f->len)) { *r = *p; return; }
    u64 z1[6], z2[6], u1[6], u2[6], s1[6], s2[6], h[6], i[6], j[6], v[6], t[6], x[6], y[6], z[6];
    c_mul(f, z1, p->z, p->z); c_mul(f, z2, q->z, q->z); c_mul(f, u1, p->x, z2); c_mul(f, u2, q->x, z1);
    c_mul(f, s1, p->y, q->z); c_mul(f, s1, s1, z2); c_mul(f, s2, q->y, p->z); c_mul(f, s2, s2, z1);
    c_sub(f, h, u2, u1); c_sub(f, s2, s2, s1);
    if (is_zero(h, f->len)) { if (is_zero(s2, f->len)) { dot_double(r, p); return; } memset(r, 0, sizeof *r); return; }
    c_add(f, i, h, h); c_mul(f, i, i, i); c_mul(f, j, h, i); c_add(f, s2, s2, s2); c_mul(f, v, u1, i);
    c_mul(f, x, s2, s2); c_sub(f, x, x, j); c_sub(f, x, x, v); c_sub(f, x, x, v);
    c_sub(f, t, v, x); c_mul(f, y, s2, t); c_mul(f, t, s1, j); c_add(f, t, t, t); c_sub(f, y, y, t);
    c_add(f, z, p->z, q->z); c_mul(f, z, z, z); c_sub(f, z, z, z1); c_sub(f, z, z, z2); c_mul(f, z, z, h);
    memcpy(r->x, x, 48); memcpy(r->y, y, 48); memcpy(r->z, z, 48);
}
static bool ec_check(const struct key *k, const u8 *h, size_t hn, const struct slice *rs, const struct slice *ss) {
    int c = k->curve, size = c ? 48 : 32, len = size / 8;
    if (k->a.n != 1 + 2u * size || k->a.p[0] != 4) return false;
    c_make(&field, curves[c][0] + 48 - size, size); c_make(&order, curves[c][1] + 48 - size, size);
    u64 r[6], s[6], e[6], u1[6], u2[6], t[6], b[6];
    struct slice in[2] = { *rs, *ss };
    for (int i = 0; i < 2; i++) { while (in[i].n && !*in[i].p) { in[i].p++; in[i].n--; } if (!in[i].n || in[i].n > (size_t)size) return false; from_bytes(i ? s : r, len, in[i].p, in[i].n); if (compare(i ? s : r, order.m, len) >= 0) return false; }
    struct dot g = {0}, q = {0}, both, sum = {0};
    from_bytes(g.x, len, curves[c][3] + 48 - size, size); from_bytes(g.y, len, curves[c][4] + 48 - size, size);
    from_bytes(q.x, len, k->a.p + 1, size); from_bytes(q.y, len, k->a.p + 1 + size, size);
    if (compare(q.x, field.m, len) >= 0 || compare(q.y, field.m, len) >= 0) return false;
    c_enter(&field, g.x, g.x); c_enter(&field, g.y, g.y); c_enter(&field, q.x, q.x); c_enter(&field, q.y, q.y);
    memcpy(g.z, field.one, len * 8); memcpy(q.z, field.one, len * 8);
    /* Is their point on the curve at all? y*y = x*x*x - 3x + b */
    from_bytes(b, len, curves[c][2] + 48 - size, size); c_enter(&field, b, b);
    c_mul(&field, t, q.x, q.x); c_mul(&field, t, t, q.x); for (int i = 0; i < 3; i++) c_sub(&field, t, t, q.x); c_add(&field, t, t, b);
    c_mul(&field, e, q.y, q.y);
    if (compare(t, e, len)) return false;
    from_bytes(e, len, h, hn < (size_t)size ? hn : (size_t)size);
    if (compare(e, order.m, len) >= 0) subtract(e, e, order.m, len);
    c_enter(&order, s, s); c_invert(&order, s, s);
    c_mul(&order, u1, e, s); c_mul(&order, u2, r, s);           /* one in, one out: they come out plain */
    dot_add(&both, &g, &q);
    for (int i = size * 8 - 1; i >= 0; i--) {
        dot_double(&sum, &sum);
        int x = u1[i / 64] >> i % 64 & 1, y = u2[i / 64] >> i % 64 & 1;
        if (x | y) dot_add(&sum, &sum, x && y ? &both : x ? &g : &q);
    }
    if (is_zero(sum.z, len)) return false;
    c_invert(&field, t, sum.z); c_mul(&field, t, t, t); c_mul(&field, t, t, sum.x); c_leave(&field, t, t);
    while (compare(t, order.m, len) >= 0) subtract(t, t, order.m, len);
    return !compare(t, r, len);
}

/* --- Reading certificates: boxes in boxes, each with a kind and a length ------------------------------- */
static bool box(struct slice *in, int *kind, struct slice *inside, struct slice *whole) {
    if (in->n < 2) return false;
    size_t len = in->p[1], head = 2;
    if (len & 0x80) {
        size_t k = len & 0x7F;
        if (!k || k > 3 || in->n < 2 + k) return false;
        len = 0;
        for (size_t i = 0; i < k; i++) len = len << 8 | in->p[2 + i];
        head = 2 + k;
    }
    if (len > in->n - head) return false;
    *kind = in->p[0];
    *inside = (struct slice){ in->p + head, len };
    if (whole) *whole = (struct slice){ in->p, head + len };
    in->p += head + len; in->n -= head + len;
    return true;
}
static bool want(struct slice *in, int kind, struct slice *inside) { int k; return box(in, &k, inside, NULL) && k == kind; }
static bool same(struct slice a, struct slice b) { return a.n == b.n && !memcmp(a.p, b.p, a.n); }
static bool is(struct slice a, const char *s, size_t n) { return a.n == n && !memcmp(a.p, s, n); }
#define IS(a, s) is(a, s, sizeof(s) - 1)
struct cert { struct slice body, issuer, subject, sig, names; struct key key; int hash, pad; long from, to; bool ca, may_sign, web; int depth; const char *odd; };     /* pad: 1 plain RSA, 2 PSS, 3 EC */
static bool ec_sig(struct slice sig, struct slice *r, struct slice *s) { struct slice q; return want(&sig, 0x30, &q) && want(&q, 2, r) && want(&q, 2, s) && !q.n && !sig.n; }

static bool verify(const struct key *k, int size, int pad, const u8 *m, size_t n, struct slice sig) {
    u8 h[64];
    struct slice r, s;
    hash(size, m, n, h);
    if (pad == 3) return k->ec && ec_sig(sig, &r, &s) && ec_check(k, h, size, &r, &s);
    return !k->ec && (pad == 2 ? rsa_pss(k, size, h, sig.p, sig.n) : rsa_plain(k, size, h, sig.p, sig.n));
}
bool key_verify(const struct key *k, int scheme, const u8 *m, size_t n, const u8 *sig, size_t sig_n) {
    struct slice s = { sig, sig_n };
    switch (scheme) {
    case 0x0403: return k->curve == 0 && verify(k, 32, 3, m, n, s);
    case 0x0503: return k->curve == 1 && verify(k, 48, 3, m, n, s);
    case 0x0804: return verify(k, 32, 2, m, n, s);
    case 0x0805: return verify(k, 48, 2, m, n, s);
    case 0x0806: return verify(k, 64, 2, m, n, s);
    }
    return false;
}
static long date(struct slice *in) {                /* as the number 20261223143000 */
    int kind; struct slice d;
    if (!box(in, &kind, &d, NULL) || (kind != 0x17 && kind != 0x18)) return -1;
    size_t digits = kind == 0x17 ? 12 : 14;
    if (d.n != digits + 1 || d.p[digits] != 'Z') return -1;
    long v = 0;
    for (size_t i = 0; i < digits; i++) { if (d.p[i] < '0' || d.p[i] > '9') return -1; v = v * 10 + d.p[i] - '0'; }
    if (kind == 0x17) v += v / 10000000000 < 50 ? 20000000000000 : 19000000000000;
    return v;
}
static bool sig_kind(struct slice a, struct cert *c) {
    struct slice oid;
    if (!want(&a, 6, &oid)) return false;
    #define RSA_OID "\x2a\x86\x48\x86\xf7\x0d\x01\x01"
    #define EC_OID "\x2a\x86\x48\xce\x3d\x04\x03"
    if (IS(oid, RSA_OID "\x0b")) { c->hash = 32; c->pad = 1; } else if (IS(oid, RSA_OID "\x0c")) { c->hash = 48; c->pad = 1; } else if (IS(oid, RSA_OID "\x0d")) { c->hash = 64; c->pad = 1; }
    else if (IS(oid, EC_OID "\x02")) { c->hash = 32; c->pad = 3; } else if (IS(oid, EC_OID "\x03")) { c->hash = 48; c->pad = 3; } else if (IS(oid, EC_OID "\x04")) { c->hash = 64; c->pad = 3; }
    else return false;
    return true;
}
static bool read_key(struct slice in, struct key *k) {
    struct slice alg, oid, bits, curve, two;
    if (!want(&in, 0x30, &alg) || !want(&alg, 6, &oid) || !want(&in, 3, &bits) || !bits.n || bits.p[0]) return false;
    bits.p++; bits.n--;
    if (IS(oid, "\x2a\x86\x48\xce\x3d\x02\x01")) {
        if (!want(&alg, 6, &curve)) return false;
        *k = (struct key){ true, IS(curve, "\x2b\x81\x04\x00\x22"), bits, {0} };
        return k->curve || IS(curve, "\x2a\x86\x48\xce\x3d\x03\x01\x07");
    }
    if (!IS(oid, RSA_OID "\x01") || !want(&bits, 0x30, &two)) return false;
    *k = (struct key){ false, -1, {0}, {0} };
    if (!want(&two, 2, &k->a) || !want(&two, 2, &k->b)) return false;
    while (k->a.n && !*k->a.p) { k->a.p++; k->a.n--; }
    while (k->b.n && !*k->b.p) { k->b.p++; k->b.n--; }
    return k->a.n && k->b.n;
}
static bool read_cert(struct slice in, struct cert *c) {
    struct slice cert, t, x, whole, alg, alg2;
    int kind;
    memset(c, 0, sizeof *c);
    c->depth = 100; c->web = c->may_sign = true;
    if (!want(&in, 0x30, &cert) || !box(&cert, &kind, &t, &c->body) || kind != 0x30 || !want(&cert, 0x30, &alg) || !want(&cert, 3, &c->sig) || c->sig.n < 2 || c->sig.p[0]) return false;
    c->sig.p++; c->sig.n--;
    if (!box(&t, &kind, &x, NULL)) return false;
    if (kind == 0xA0) { if (!IS(x, "\x02\x01\x02") || !want(&t, 2, &x)) return false; } else return false;     /* only version 3 has what we need */
    if (!want(&t, 0x30, &alg2) || !same(alg, alg2) || !sig_kind(alg, c)) return false;
    if (!box(&t, &kind, &x, &c->issuer) || kind != 0x30 || !want(&t, 0x30, &x)) return false;
    c->from = date(&x); c->to = date(&x);
    if (c->from < 0 || c->to < 0) return false;
    if (!box(&t, &kind, &x, &c->subject) || kind != 0x30 || !box(&t, &kind, &x, &whole) || kind != 0x30 || !read_key(x, &c->key)) return false;
    while (t.n) {
        if (!box(&t, &kind, &x, NULL)) return false;
        if (kind != 0xA3) continue;
        struct slice list, e, oid, v, in2, q;
        if (!want(&x, 0x30, &list)) return false;
        while (list.n) {
            bool must = false;
            if (!want(&list, 0x30, &e) || !want(&e, 6, &oid) || !box(&e, &kind, &v, NULL)) return false;
            if (kind == 1) { must = v.n && v.p[0]; if (!box(&e, &kind, &v, NULL)) return false; }
            if (kind != 4) return false;
            in2 = v;
            int id = oid.n == 3 && oid.p[0] == 0x55 && oid.p[1] == 0x1d ? oid.p[2] : 0;
            if (id == 19) {
                if (!want(&in2, 0x30, &q)) return false;
                while (q.n) { if (!box(&q, &kind, &v, NULL)) return false; if (kind == 1) c->ca = v.n && v.p[0]; if (kind == 2) c->depth = v.n == 1 ? v.p[0] : 100; }
            } else if (id == 15) { if (!want(&in2, 3, &q)) return false; c->may_sign = q.n > 1 && q.p[1] & 4; }
            else if (id == 17) { if (!want(&in2, 0x30, &c->names)) return false; }
            else if (id == 37) {
                c->web = false;
                if (!want(&in2, 0x30, &q)) return false;
                while (q.n) { if (!want(&q, 6, &v)) return false; if (IS(v, "\x2b\x06\x01\x05\x05\x07\x03\x01") || IS(v, "\x55\x1d\x25\x00")) c->web = true; }
            } else if (id == 30 || (must && id != 32)) c->odd = "Its certificate has a rule that Chiral does not understand";
        }
    }
    return true;
}
static char low(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static bool name_fits(struct slice pattern, const char *host) {     /* "*." stands for one word, at the front only */
    size_t n = strlen(host), at = 0;
    if (pattern.n > 2 && pattern.p[0] == '*' && pattern.p[1] == '.') {
        while (at < n && host[at] != '.') at++;
        if (!at || at == n) return false;
        pattern.p++; pattern.n--;
        bool dot = false;
        for (size_t i = 1; i < pattern.n; i++) dot |= pattern.p[i] == '.';
        if (!dot) return false;                     /* not for all of .com */
    }
    if (pattern.n != n - at) return false;
    for (size_t i = 0; i < pattern.n; i++) if (low(pattern.p[i]) != low(host[at + i])) return false;
    return true;
}
const char *x509_check(const struct slice *certs, int n, const char *host, struct key *site) {
    static struct cert c[8];
    static const char broken[] = "Its certificate is damaged or unusual";
    if (n < 1) return broken;
    if (n > 8) n = 8;
    bool good[8];
    for (int i = 0; i < n; i++) good[i] = read_cert(certs[i], &c[i]);
    if (!good[0]) return broken;
    if (c[0].odd) return c[0].odd;
    bool mine = false;
    for (struct slice l = c[0].names, v; l.n; ) { int kind; if (!box(&l, &kind, &v, NULL)) return broken; if (kind == 0x82) mine |= name_fits(v, host); }
    if (!mine) return "Its certificate belongs to a different website";
    if (!c[0].web) return "Its certificate is not meant for websites";
    struct datetime t = clock_read();
    long now = t.year * 10000000000 + t.month * 100000000L + t.day * 1000000L + t.hour * 10000 + t.minute * 100 + t.second;
    /* The clock shows local time and certificates use world time, so give or take a day. */
    #define DAY 1000000L
    int at = 0;
    bool used[8] = { true };
    for (int depth = 0; depth < 6; depth++) {
        if (now + DAY < c[at].from) return "Its certificate is not valid yet. Is this computer's clock right?";
        if (now > c[at].to + DAY) return "Its certificate has run out. Is this computer's clock right?";
        u8 h[32];
        sha256(c[at].issuer.p, c[at].issuer.n, h);
        for (int i = 0; i < ROOTS; i++) {
            if (memcmp(roots[i].name, h, 16)) continue;
            struct key k = { roots[i].kind != 0, roots[i].kind - 1, { root_keys + roots[i].at, roots[i].n }, { (const u8 *)"\1\0\1", 3 } };
            if (verify(&k, c[at].hash, c[at].pad, c[at].body.p, c[at].body.n, c[at].sig)) { *site = c[0].key; return NULL; }
        }
        int next = -1;
        for (int stale = 0; stale < 2 && next < 0; stale++)     /* one that is in date first; the other only to say why */
        for (int i = 1; i < n && next < 0; i++)
            if (good[i] && !used[i] && !c[i].odd && c[i].ca && c[i].web && c[i].may_sign && (now + DAY >= c[i].from && now <= c[i].to + DAY) == !stale && c[i].depth >= depth && same(c[i].subject, c[at].issuer) && verify(&c[i].key, c[at].hash, c[at].pad, c[at].body.p, c[at].body.n, c[at].sig)) next = i;
        if (next < 0) return "Nobody that Chiral trusts vouches for this website";
        used[next] = true;
        at = next;
    }
    return broken;
}
