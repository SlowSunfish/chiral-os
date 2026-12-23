/* The cryptography behind Chiral Link. All of it is standard, and none of it is
 * our own invention, on purpose: SHA-256 (FIPS 180-4), HMAC (RFC 2104), PBKDF2
 * (RFC 8018) and ChaCha20-Poly1305 (RFC 8439). tests/ checks it against an
 * independent implementation. */
#include "kernel.h"
#include "crypto.h"

static u32 load32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static void store32(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
#define ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))
#define ROL(x, n) ((x) << (n) | (x) >> (32 - (n)))

/* --- SHA-256 --------------------------------------------------------------- */
static const u32 K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };

static void sha_block(u32 *h, const u8 *p) {
    u32 w[64], s[8];
    for (int i = 0; i < 16; i++) w[i] = (u32)p[i*4] << 24 | p[i*4+1] << 16 | p[i*4+2] << 8 | p[i*4+3];
    for (int i = 16; i < 64; i++) {
        u32 a = w[i-15], b = w[i-2];
        w[i] = w[i-16] + w[i-7] + (ROR(a,7) ^ ROR(a,18) ^ a >> 3) + (ROR(b,17) ^ ROR(b,19) ^ b >> 10);
    }
    memcpy(s, h, 32);
    for (int i = 0; i < 64; i++) {
        u32 t1 = s[7] + (ROR(s[4],6) ^ ROR(s[4],11) ^ ROR(s[4],25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
        u32 t2 = (ROR(s[0],2) ^ ROR(s[0],13) ^ ROR(s[0],22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        for (int j = 7; j; j--) s[j] = s[j-1];
        s[4] += t1; s[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) h[i] += s[i];
}
void sha256_start(struct sha256 *c) {
    static const u32 h[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    memcpy(c->h, h, 32);
    c->total = 0;
}
void sha256_add(struct sha256 *c, const void *data, size_t n) {
    const u8 *p = data;
    while (n) {
        size_t at = c->total % 64, take = 64 - at < n ? 64 - at : n;
        memcpy(c->block + at, p, take);
        c->total += take; p += take; n -= take;
        if (c->total % 64 == 0) sha_block(c->h, c->block);
    }
}
void sha256_end(struct sha256 *c, u8 out[32]) {
    u64 bits = c->total * 8;
    u8 pad = 0x80, length[8];
    sha256_add(c, &pad, 1);
    pad = 0;
    while (c->total % 64 != 56) sha256_add(c, &pad, 1);
    for (int i = 0; i < 8; i++) length[i] = bits >> (56 - i * 8);
    sha256_add(c, length, 8);
    for (int i = 0; i < 32; i++) out[i] = c->h[i / 4] >> (24 - i % 4 * 8);
}
void sha256(const void *data, size_t n, u8 out[32]) {
    struct sha256 c;
    sha256_start(&c); sha256_add(&c, data, n); sha256_end(&c, out);
}
void hmac(const u8 key[32], const void *data, size_t n, u8 out[32]) {
    struct sha256 c;
    u8 pad[64];
    for (int i = 0; i < 64; i++) pad[i] = (i < 32 ? key[i] : 0) ^ 0x36;
    sha256_start(&c); sha256_add(&c, pad, 64); sha256_add(&c, data, n); sha256_end(&c, out);
    for (int i = 0; i < 64; i++) pad[i] ^= 0x36 ^ 0x5C;
    sha256_start(&c); sha256_add(&c, pad, 64); sha256_add(&c, out, 32); sha256_end(&c, out);
}
/* Turns a code people can type into a key, slowly, so guessing is slow too.
 * The code is hashed to 32 bytes first, then goes through PBKDF2. */
void key_from_code(const char *code, u8 out[32]) {
    u8 k[32], u[32];
    static const char salt[] = "Chiral Link 1\0\0\0\1";
    sha256(code, strlen(code), k);
    hmac(k, salt, sizeof salt - 1, u);
    memcpy(out, u, 32);
    for (int i = 1; i < 20000; i++) {
        hmac(k, u, 32, u);
        for (int j = 0; j < 32; j++) out[j] ^= u[j];
    }
}

/* --- ChaCha20-Poly1305 ----------------------------------------------------- */
static void chacha_block(const u8 key[32], u32 counter, const u8 nonce[12], u8 out[64]) {
    u32 s[16] = { 0x61707865, 0x3320646e, 0x79622d32, 0x6b206574 }, x[16];
    for (int i = 0; i < 8; i++) s[4 + i] = load32(key + i * 4);
    s[12] = counter;
    for (int i = 0; i < 3; i++) s[13 + i] = load32(nonce + i * 4);
    memcpy(x, s, 64);
#define QUARTER(a,b,c,d) x[a]+=x[b]; x[d]=ROL(x[d]^x[a],16); x[c]+=x[d]; x[b]=ROL(x[b]^x[c],12); \
                         x[a]+=x[b]; x[d]=ROL(x[d]^x[a],8);  x[c]+=x[d]; x[b]=ROL(x[b]^x[c],7)
    for (int i = 0; i < 10; i++) {
        QUARTER(0,4,8,12); QUARTER(1,5,9,13); QUARTER(2,6,10,14); QUARTER(3,7,11,15);
        QUARTER(0,5,10,15); QUARTER(1,6,11,12); QUARTER(2,7,8,13); QUARTER(3,4,9,14);
    }
    for (int i = 0; i < 16; i++) store32(out + i * 4, x[i] + s[i]);
}
static void chacha(const u8 key[32], const u8 nonce[12], u8 *data, size_t n) {
    u8 stream[64];
    for (u32 block = 1; n; block++) {
        size_t take = n < 64 ? n : 64;
        chacha_block(key, block, nonce, stream);
        for (size_t i = 0; i < take; i++) data[i] ^= stream[i];
        data += take; n -= take;
    }
}

struct poly { u32 r[5], h[5]; };            /* 130-bit numbers in 26-bit pieces */
static void poly_block(struct poly *p, const u8 m[16]) {
    const u32 mask = 0x3ffffff, *r = p->r;
    u32 *h = p->h;
    h[0] += load32(m) & mask;           h[1] += load32(m + 3) >> 2 & mask;
    h[2] += load32(m + 6) >> 4 & mask;  h[3] += load32(m + 9) >> 6;
    h[4] += load32(m + 12) >> 8 | 1 << 24;
    u64 d[5], carry = 0;
    for (int i = 0; i < 5; i++) {
        d[i] = 0;
        for (int j = 0; j < 5; j++) d[i] += (u64)h[j] * (j <= i ? r[i - j] : r[i + 5 - j] * 5);
    }
    for (int i = 0; i < 5; i++) { d[i] += carry; carry = d[i] >> 26; h[i] = d[i] & mask; }
    h[0] += carry * 5;
    h[1] += h[0] >> 26; h[0] &= mask;
}
static void poly_add(struct poly *p, const u8 *data, size_t n) {    /* zero-padded to 16 */
    u8 block[16];
    for (; n; ) {
        size_t take = n < 16 ? n : 16;
        memset(block, 0, 16);
        memcpy(block, data, take);
        poly_block(p, block);
        data += take; n -= take;
    }
}
static void tag(const u8 key[32], const u8 nonce[12], const u8 *header, size_t hn, const u8 *data, size_t n, u8 out[16]) {
    u8 k[64], lengths[16] = {0};
    chacha_block(key, 0, nonce, k);
    struct poly p = { { load32(k) & 0x3ffffff, load32(k + 3) >> 2 & 0x3ffff03, load32(k + 6) >> 4 & 0x3ffc0ff,
                        load32(k + 9) >> 6 & 0x3f03fff, load32(k + 12) >> 8 & 0x00fffff }, {0} };
    poly_add(&p, header, hn);
    poly_add(&p, data, n);
    store32(lengths, hn); store32(lengths + 8, n);
    poly_block(&p, lengths);

    u32 *h = p.h, g[5], c = 0;
    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < 5; i++) { h[i] += c; c = h[i] >> 26; h[i] &= 0x3ffffff; }
        c *= 5;
    }
    h[0] += c;
    c = 5;                                  /* g = h - (2^130 - 5); use it if not negative */
    for (int i = 0; i < 5; i++) { g[i] = h[i] + c; c = g[i] >> 26; g[i] &= 0x3ffffff; }
    u32 use_g = -c;
    for (int i = 0; i < 5; i++) h[i] = (h[i] & ~use_g) | (g[i] & use_g);
    u32 words[4] = { h[0] | h[1] << 26, h[1] >> 6 | h[2] << 20, h[2] >> 12 | h[3] << 14, h[3] >> 18 | h[4] << 8 };
    u64 sum = 0;
    for (int i = 0; i < 4; i++) { sum += (u64)words[i] + load32(k + 16 + i * 4); store32(out + i * 4, sum); sum >>= 32; }
}
void seal(const u8 key[32], const u8 nonce[12], const void *header, size_t hn, u8 *data, size_t n) {
    chacha(key, nonce, data, n);
    tag(key, nonce, header, hn, data, n, data + n);
}
bool unseal(const u8 key[32], const u8 nonce[12], const void *header, size_t hn, u8 *data, size_t n) {
    u8 want[16], difference = 0;
    tag(key, nonce, header, hn, data, n, want);
    for (int i = 0; i < 16; i++) difference |= want[i] ^ data[n + i];   /* always takes the same time */
    if (difference) return false;
    chacha(key, nonce, data, n);
    return true;
}
