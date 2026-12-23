/* There is no C library down here, so we write the few pieces we need. */
#include "kernel.h"

#ifdef __x86_64__   /* PCs have instructions for exactly this */
void *memset(void *d, int c, size_t n) {
    void *r = d;
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return r;
}
void *memcpy(void *d, const void *s, size_t n) {
    void *r = d;
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) :: "memory");
    return r;
}
#else
void *memset(void *d, int c, size_t n) { u8 *a = d; while (n--) *a++ = c; return d; }
void *memcpy(void *d, const void *s, size_t n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
#endif
void *memmove(void *d, const void *s, size_t n) {
    u8 *a = d; const u8 *b = s;
    if (a <= b || a >= b + n) return memcpy(d, s, n);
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
