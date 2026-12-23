/* There is no C library down here, so we write the few pieces we need. */
#include "kernel.h"

#ifdef __x86_64__   /* PCs have instructions for exactly this */
void *memset(void *d, int c, size_t n) {
    void *r = d;
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return r;
}
/* Eight bytes at a time. The desktop copies whole screens, so this is what it waits for. */
void *memcpy(void *d, const void *s, size_t n) {
    void *r = d;
    size_t big = n / 8, rest = n % 8;
    __asm__ volatile("rep movsq" : "+D"(d), "+S"(s), "+c"(big) :: "memory");
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(rest) :: "memory");
    return r;
}
#elif defined __wasm__
void *memset(void *d, int c, size_t n) { __asm__("local.get %0\n local.get %1\n local.get %2\n memory.fill 0" :: "r"(d), "r"(c), "r"(n) : "memory"); return d; }
void *memcpy(void *d, const void *s, size_t n) { __asm__("local.get %0\n local.get %1\n local.get %2\n memory.copy 0, 0" :: "r"(d), "r"(s), "r"(n) : "memory"); return d; }
#else
void *memset(void *d, int c, size_t n) { u8 *a = d; while (n--) *a++ = c; return d; }
void *memcpy(void *d, const void *s, size_t n) {    /* pairs of 8 bytes, when both ends line up */
    u8 *a = d; const u8 *b = s;
    if (n >= 32 && (((u64)a ^ (u64)b) & 7) == 0) {
        while ((u64)a & 7) { *a++ = *b++; n--; }
        u64 x, y;
        for (; n >= 16; n -= 16) __asm__ volatile("ldp %0, %1, [%3], #16\n stp %0, %1, [%2], #16" : "=&r"(x), "=&r"(y), "+r"(a), "+r"(b) :: "memory");
    } else if (n >= 32 && (((u64)a | (u64)b) & 3) == 0) {
        u32 x;
        for (; n >= 4; n -= 4) __asm__ volatile("ldr %w0, [%2], #4\n str %w0, [%1], #4" : "=&r"(x), "+r"(a), "+r"(b) :: "memory");
    }
    while (n--) *a++ = *b++;
    return d;
}
#endif
void *memmove(void *d, const void *s, size_t n) {
    u8 *a = d; const u8 *b = s;
    if (a >= b + n || a + n <= b || (a <= b && b - a >= 16)) return memcpy(d, s, n);
    if (a <= b) { while (n--) *a++ = *b++; return d; }
    while (n--) a[n] = b[n];
    return d;
}
int memcmp(const void *a, const void *b, size_t n) {
    const u8 *x = a, *y = b;
    for (; n--; x++, y++) if (*x != *y) return *x - *y;
    return 0;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return (u8)*a - (u8)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
    for (; n--; a++, b++) { if (*a != *b) return (u8)*a - (u8)*b; if (!*a) break; }
    return 0;
}
void strlcpy(char *d, const char *s, size_t size) {
    size_t i = 0;
    for (; i + 1 < size && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}
bool parse_int(const char *s, int *out) {
    int v = 0;
    if (!*s) return false;
    for (; *s; s++) {
        if (*s < '0' || *s > '9' || v > 100000000) return false;
        v = v * 10 + *s - '0';
    }
    *out = v;
    return true;
}
