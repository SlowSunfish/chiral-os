/* The lock on https: TLS 1.3, and only that. (Older versions have known holes,
 * and nearly every website speaks this one.)
 *
 *   1. We and the website each make up a secret and swap a scrambled form of it
 *      (X25519). Both can now work out the same key, but a listener cannot.
 *   2. From here on, everything is encrypted (ChaCha20-Poly1305).
 *   3. It proves who it is: a certificate, checked in x509.c, and a signature
 *      over everything said so far, so nobody can sit in between.
 *
 * One method of each kind keeps it small, and leaves no weak one to be talked
 * into. If a website supports none of them, we say so and stop. */
#include "net.h"
#include "../kernel/crypto.h"

/* --- X25519: numbers around 2^255 - 19, in five pieces of 51 bits --------------------- */
typedef unsigned __int128 u128;
typedef u64 num[5];
#define M51 ((1UL << 51) - 1)
static void n_mul(num r, const num a, const num b) {
    u128 t[5];
    for (int i = 0; i < 5; i++) { t[i] = 0; for (int k = 0; k < 5; k++) t[i] += (u128)a[k] * b[(i - k + 5) % 5] * (k > i ? 19 : 1); }
    u64 c = 0;
    for (int i = 0; i < 5; i++) { t[i] += c; r[i] = (u64)t[i] & M51; c = t[i] >> 51; }
    r[0] += c * 19; r[1] += r[0] >> 51; r[0] &= M51;
}
static void n_add(num r, const num a, const num b) { for (int i = 0; i < 5; i++) r[i] = a[i] + b[i]; }
static void n_sub(num r, const num a, const num b) { for (int i = 0; i < 5; i++) r[i] = a[i] + (i ? 0xFFFFFFFFFFFFEUL : 0xFFFFFFFFFFFDAUL) - b[i]; u64 c = 0; for (int i = 0; i < 5; i++) { r[i] += c; c = r[i] >> 51; r[i] &= M51; } r[0] += c * 19; }
static void n_swap(num a, num b, u64 yes) { u64 mask = -yes; for (int i = 0; i < 5; i++) { u64 t = mask & (a[i] ^ b[i]); a[i] ^= t; b[i] ^= t; } }  /* takes the same time either way */
static u64 get64(const u8 *p) { u64 v; memcpy(&v, p, 8); return v; }
static void x25519(u8 out[32], const u8 secret[32], const u8 point[32]) {
    u8 e[32];
    memcpy(e, secret, 32);
    e[0] &= 248; e[31] = (e[31] & 127) | 64;
    num x1 = { get64(point) & M51, get64(point + 6) >> 3 & M51, get64(point + 12) >> 6 & M51, get64(point + 19) >> 1 & M51, get64(point + 24) >> 12 & M51 };
    num x2 = {1}, z2 = {0}, x3, z3 = {1}, a, b, c, d, aa, bb, t;
    static const num k = { 121665 };
    memcpy(x3, x1, 40);
    u64 last = 0;
    for (int i = 254; i >= 0; i--) {
        u64 bit = e[i / 8] >> i % 8 & 1;
        n_swap(x2, x3, bit ^ last); n_swap(z2, z3, bit ^ last); last = bit;
        n_add(a, x2, z2); n_sub(b, x2, z2); n_add(c, x3, z3); n_sub(d, x3, z3);
        n_mul(d, d, a); n_mul(c, c, b); n_mul(aa, a, a); n_mul(bb, b, b);
        n_add(x3, d, c); n_mul(x3, x3, x3); n_sub(z3, d, c); n_mul(z3, z3, z3); n_mul(z3, z3, x1);
        n_mul(x2, aa, bb); n_sub(t, aa, bb); n_mul(a, t, k); n_add(a, a, aa); n_mul(z2, t, a);
    }
    n_swap(x2, x3, last); n_swap(z2, z3, last);
    num v = {1};                                    /* divide by z2: to the power 2^255 - 21 */
    for (int i = 254; i >= 0; i--) { n_mul(v, v, v); if (i != 2 && i != 4) n_mul(v, v, z2); }
    n_mul(x2, x2, v);
    for (int pass = 0; pass < 2; pass++) { u64 q = 0; for (int i = 0; i < 5; i++) { x2[i] += q; q = x2[i] >> 51; x2[i] &= M51; } x2[0] += q * 19; }
    num w; u64 q = 19;
    for (int i = 0; i < 5; i++) { w[i] = x2[i] + q; q = w[i] >> 51; w[i] &= M51; }     /* 2^255-19 or more? then take it off */
    u64 mask = -q;
    for (int i = 0; i < 5; i++) x2[i] = (x2[i] & ~mask) | (w[i] & mask);
    u64 o[4] = { x2[0] | x2[1] << 51, x2[1] >> 13 | x2[2] << 38, x2[2] >> 26 | x2[3] << 25, x2[3] >> 39 | x2[4] << 12 };
    memcpy(out, o, 32);
}

/* --- Keys from keys ------------------------------------------------------------------------ */
static void derive(const u8 key[32], const char *label, const u8 *context, int context_n, u8 *out, int n) {
    u8 m[96], full[32];
    int l = strlen(label), at = 0;
    m[at++] = 0; m[at++] = n; m[at++] = 6 + l;
    memcpy(m + at, "tls13 ", 6); at += 6;
    memcpy(m + at, label, l); at += l;
    m[at++] = context_n; memcpy(m + at, context, context_n); at += context_n;
    m[at++] = 1;
    hmac(key, m, at, full);
    memcpy(out, full, n);
}
struct side { u8 secret[32], key[32], iv[12]; u64 count; };
static void side_key(struct side *s) { derive(s->secret, "key", NULL, 0, s->key, 32); derive(s->secret, "iv", NULL, 0, s->iv, 12); s->count = 0; }
static struct tls {
    struct side us, them;
    bool on, over;
    struct sha256 said;                             /* a running fingerprint of the whole greeting */
    u8 record[5 + 16384 + 256 + 16]; int type; size_t n, at;   /* the last thing that came, opened */
    u8 talk[65536]; size_t talk_n;                  /* greeting messages can span several records */
} *tls;                                             /* there only while a secure connection is open */
void tls_close(void) { if (tls) { memset(tls, 0, sizeof *tls); __asm__ volatile("" :: "r"(tls) : "memory"); pages_free(tls, sizeof *tls / PAGE + 1); tls = NULL; } }
static void nonce_of(const struct side *s, u8 out[12]) { memcpy(out, s->iv, 12); for (int i = 0; i < 8; i++) out[11 - i] ^= s->count >> 8 * i; }

static const char *send_record(int type, const u8 *data, size_t n) {
    static u8 r[5 + 4096 + 1 + 16];
    while (n) {
        size_t k = n > 4096 ? 4096 : n, all = k;
        memcpy(r + 5, data, k);
        r[0] = type; r[1] = 3; r[2] = 3;
        if (tls->on) {
            u8 nonce[12];
            r[5 + k] = type; r[0] = 23; all = k + 17;
            r[3] = all >> 8; r[4] = all;
            nonce_of(&tls->us, nonce); tls->us.count++;
            seal(tls->us.key, nonce, r, 5, r + 5, k + 1);
        }
        r[3] = all >> 8; r[4] = all;
        const char *e = tcp_send(r, 5 + all);
        if (e) return e;
        data += k; n -= k;
    }
    return NULL;
}
static bool read_all(u8 *p, size_t n) {
    while (n) { int k = tcp_read(p, n); if (k <= 0) { if (!k) tcp_error = "The connection was cut off"; return false; } p += k; n -= k; }
    return true;
}
static const char *alert(int code) {
    switch (code) {
    case 40: case 70: case 71: case 80: return "This website uses a kind of security that Chiral does not have";
    case 112: return "This website does not know that name";
    }
    return "The website ended the secure connection";
}
static const char *next_record(void) {
    for (;;) {
        u8 *r = tls->record;
        if (!read_all(r, 5)) return tcp_error;
        size_t n = r[3] << 8 | r[4];
        if (n > 16384 + 256 || r[1] != 3) return "That is not a secure website";
        if (!read_all(r + 5, n)) return tcp_error;
        tls->type = r[0]; tls->at = 0;
        if (tls->type == 20 && n == 1) continue;       /* a leftover from older versions, sent for show */
        if (tls->on) {
            u8 nonce[12];
            if (tls->type != 23 || n < 17) return "The secure connection was tampered with";
            nonce_of(&tls->them, nonce); tls->them.count++;
            if (!unseal(tls->them.key, nonce, r, 5, r + 5, n - 16)) return "The secure connection was tampered with";
            n -= 16;
            while (n && !r[4 + n]) n--;             /* padding, then the real type at the very end */
            if (!n) return "The secure connection was tampered with";
            tls->type = r[4 + n]; n--;
        }
        tls->n = n;
        if (tls->type == 21) {
            if (n == 2 && r[6] == 0) { tls->over = true; return NULL; }
            return n == 2 ? alert(r[6]) : "The website ended the secure connection";
        }
        return NULL;
    }
}
/* The next greeting message: its kind, and where it is in tls->talk. Added to the fingerprint. */
static size_t used;
static const char *next_talk(int *kind, u8 **m, size_t *n) {
    memmove(tls->talk, tls->talk + used, tls->talk_n - used); tls->talk_n -= used; used = 0;
    for (;;) {
        if (tls->talk_n >= 4) {
            size_t len = (size_t)tls->talk[1] << 16 | tls->talk[2] << 8 | tls->talk[3];
            if (len + 4 > sizeof tls->talk) return "That website's certificate is too big";
            if (tls->talk_n >= len + 4) { *kind = tls->talk[0]; *m = tls->talk + 4; *n = len; used = len + 4; return NULL; }
        }
        const char *e = next_record();
        if (e) return e;
        if (tls->over || tls->type != 22 || !tls->n) return "The greeting went wrong";
        if (tls->talk_n + tls->n > sizeof tls->talk) return "That website's certificate is too big";
        memcpy(tls->talk + tls->talk_n, tls->record + 5, tls->n); tls->talk_n += tls->n;
    }
}
static void remember(void) { sha256_add(&tls->said, tls->talk, used); }
static void said_so_far(u8 out[32]) { struct sha256 c = tls->said; sha256_end(&c, out); }

const char *tls_open(const char *host) {
    static const char odd[] = "The greeting went wrong";
    static u8 hello[640];
    u8 secret[32], mine[32], shared[32], h[32], zero[32] = {0}, empty[32], base[32], v[64];
    static const u8 nine[32] = { 9 };
    if (!random_good()) return "Chiral has too little randomness for secure websites yet. Type a little, then try again.";
    tls_close();
    if (!(tls = pages_alloc(sizeof *tls / PAGE + 1))) return "Not enough memory for a secure connection";
    memset(tls, 0, sizeof *tls);
    used = 0;
    sha256_start(&tls->said);
    random_bytes(secret, 32);
    x25519(mine, secret, nine);

    u8 *o = hello + 4;
    size_t name = strlen(host);
    if (name > 250) return "That address is too long";
    *o++ = 3; *o++ = 3; random_bytes(o, 32); o += 32;
    *o++ = 32; random_bytes(o, 32); u8 *session = o; o += 32;
    static const u8 fixed[] = { 0, 2, 0x13, 0x03, 1, 0 };                       /* ChaCha20-Poly1305 with SHA-256; no compression */
    memcpy(o, fixed, sizeof fixed); o += sizeof fixed;
    u8 *length = o; o += 2;
    #define EXT(id, n) (*o++ = (id) >> 8, *o++ = (id) & 255, *o++ = (n) >> 8, *o++ = (n) & 255)
    EXT(0, name + 5); *o++ = (name + 3) >> 8; *o++ = name + 3; *o++ = 0; *o++ = name >> 8; *o++ = name; memcpy(o, host, name); o += name;
    static const u8 more[] = { 0, 10, 0, 4, 0, 2, 0, 29,  0, 43, 0, 3, 2, 3, 4,  0, 16, 0, 11, 0, 9, 8, 'h', 't', 't', 'p', '/', '1', '.', '1',
        0, 13, 0, 18, 0, 16, 4, 3, 5, 3, 8, 4, 8, 5, 8, 6, 4, 1, 5, 1, 6, 1,  0, 51, 0, 38, 0, 36, 0, 29, 0, 32 };
    memcpy(o, more, sizeof more); o += sizeof more;
    memcpy(o, mine, 32); o += 32;
    length[0] = (o - length - 2) >> 8; length[1] = o - length - 2;
    size_t n = o - hello;
    hello[0] = 1; hello[1] = 0; hello[2] = (n - 4) >> 8; hello[3] = n - 4;
    sha256_add(&tls->said, hello, n);
    const char *e = send_record(22, hello, n);
    if (e) return e;

    int kind; u8 *m; size_t len;
    if ((e = next_talk(&kind, &m, &len))) return e;
    static const u8 again[4] = { 0xCF, 0x21, 0xAD, 0x74 };                      /* "please greet me differently" */
    if (kind != 2 || len < 72 || m[34] != 32 || memcmp(m + 35, session, 32)) return odd;
    if (!memcmp(m + 2, again, 4)) return alert(40);
    if (m[67] != 0x13 || m[68] != 3 || m[69]) return alert(40);
    const u8 *theirs = NULL; bool version = false;
    size_t end = 72 + (m[70] << 8 | m[71]);
    if (end != len) return odd;
    for (size_t at = 72; at + 4 <= end; ) {
        int id = m[at] << 8 | m[at + 1]; size_t k = m[at + 2] << 8 | m[at + 3];
        at += 4;
        if (at + k > end) return odd;
        if (id == 43) version = k == 2 && m[at] == 3 && m[at + 1] == 4;
        if (id == 51 && k == 36 && !m[at] && m[at + 1] == 29 && !m[at + 2] && m[at + 3] == 32) theirs = m + at + 4;
        at += k;
    }
    if (!version || !theirs) return alert(40);
    x25519(shared, secret, theirs);
    memset(secret, 0, 32);
    u8 any = 0;
    for (int i = 0; i < 32; i++) any |= shared[i];
    if (!any) return odd;                           /* a trick point that gives everyone the same key */
    remember();

    sha256("", 0, empty);
    hmac(zero, zero, 32, base);
    derive(base, "derived", empty, 32, h, 32);
    hmac(h, shared, 32, base);                      /* the greeting's own secret */
    memset(shared, 0, 32);
    said_so_far(h);
    derive(base, "c hs traffic", h, 32, tls->us.secret, 32); derive(base, "s hs traffic", h, 32, tls->them.secret, 32);
    if (used != tls->talk_n) return odd;               /* nothing may hide behind it unencrypted */
    side_key(&tls->us); side_key(&tls->them);
    tls->on = true;

    struct key site;
    bool have_key = false, proved = false;
    for (;;) {
        if ((e = next_talk(&kind, &m, &len))) return e;
        said_so_far(h);
        if (kind == 8 && !have_key) {}              /* settings we do not use */
        else if (kind == 11 && !have_key) {
            struct slice certs[8]; int count = 0;
            if (len < 4 || m[0]) return odd;
            size_t at = 4, all = 4 + ((size_t)m[1] << 16 | m[2] << 8 | m[3]);
            if (all != len) return odd;
            while (at + 3 <= all) {
                size_t k = (size_t)m[at] << 16 | m[at + 1] << 8 | m[at + 2];
                at += 3;
                if (at + k + 2 > all) return odd;
                if (count < 8) certs[count++] = (struct slice){ m + at, k };
                at += k; k = m[at] << 8 | m[at + 1]; at += 2 + k;
            }
            if ((e = x509_check(certs, count, host, &site))) return e;
            /* The key points into the message, which is about to move: keep our own copy. */
            static u8 kept[1024];
            if (site.a.n + site.b.n > sizeof kept) return odd;
            memcpy(kept, site.a.p, site.a.n); site.a.p = kept;
            if (site.b.n) memcpy(kept + site.a.n, site.b.p, site.b.n);
            site.b.p = kept + site.a.n;
            have_key = true;
        } else if (kind == 15 && have_key && !proved) {
            static u8 what[64 + 34 + 32];
            memset(what, 32, 64); memcpy(what + 64, "TLS 1.3, server CertificateVerify", 34); memcpy(what + 98, h, 32);
            if (len < 4 || 4u + (m[2] << 8 | m[3]) != len || !key_verify(&site, m[0] << 8 | m[1], what, 130, m + 4, len - 4)) return "This website could not prove who it is";
            proved = true;
        } else if (kind == 20 && proved) {
            derive(tls->them.secret, "finished", NULL, 0, v, 32);
            hmac(v, h, 32, v + 32);
            u8 wrong = len != 32;
            for (int i = 0; i < 32 && len == 32; i++) wrong |= v[32 + i] ^ m[i];
            if (wrong) return "The secure connection was tampered with";
            remember();
            if (used != tls->talk_n) return odd;
            break;
        } else return odd;
        remember();
    }
    struct side us = tls->us, them = tls->them;           /* the keys for everything after the greeting */
    said_so_far(h);
    derive(base, "derived", empty, 32, v, 32);
    hmac(v, zero, 32, base);
    derive(base, "c ap traffic", h, 32, us.secret, 32); derive(base, "s ap traffic", h, 32, them.secret, 32);
    side_key(&us); side_key(&them);
    memset(base, 0, 32);
    u8 done[36] = { 20, 0, 0, 32 };
    derive(tls->us.secret, "finished", NULL, 0, v, 32);
    hmac(v, h, 32, done + 4);
    if ((e = send_record(22, done, 36))) return e;
    tls->us = us; tls->them = them; tls->type = 0; tls->n = tls->at = 0;
    return NULL;
}
const char *tls_send(const void *data, size_t n) { return send_record(23, data, n); }
int tls_read(void *to, size_t room) {
    while (tls->at >= tls->n || tls->type != 23) {
        if (tls->over) return 0;
        const char *e = next_record();
        if (e) { tcp_error = e; return -1; }
        if (tls->over) return 0;
        if (tls->type == 22) {                         /* tickets for next time (we do not keep them), or a new key */
            for (size_t at = 0; at + 4 <= tls->n; ) {
                const u8 *m = tls->record + 5 + at;
                size_t len = (size_t)m[1] << 16 | m[2] << 8 | m[3];
                if (m[0] == 24) {
                    if (len != 1 || at + 5 != tls->n) { tcp_error = "The secure connection was tampered with"; return -1; }
                    u8 next[32];
                    bool reply = m[4];
                    derive(tls->them.secret, "traffic upd", NULL, 0, next, 32); memcpy(tls->them.secret, next, 32); side_key(&tls->them);
                    if (reply) {
                        static const u8 mine[5] = { 24, 0, 0, 1, 0 };
                        if ((e = send_record(22, mine, 5))) { tcp_error = e; return -1; }
                        derive(tls->us.secret, "traffic upd", NULL, 0, next, 32); memcpy(tls->us.secret, next, 32); side_key(&tls->us);
                    }
                }
                at += len + 4;
            }
            tls->at = tls->n = 0;
        } else if (tls->type != 23) { tcp_error = "The secure connection was tampered with"; return -1; }
    }
    size_t k = tls->n - tls->at < room ? tls->n - tls->at : room;
    memcpy(to, tls->record + 5 + tls->at, k);
    tls->at += k;
    return k;
}
