/* Uses a lot of memory: hog MB [easy|hard] [ROUNDS]. Easy packs well, hard not at all. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static unsigned next(unsigned *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }
int main(int c, char **v) {
    size_t pages = (c > 1 ? atoi(v[1]) : 10) * 256ul; int hard = c > 2 && !strcmp(v[2], "hard"), rounds = c > 3 ? atoi(v[3]) : 2;
    unsigned *m = malloc(pages * 4096);
    if (!m) { puts("malloc said no"); return 1; }
    struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
    for (size_t p = 0; p < pages; p++) { unsigned s = p + 1; for (int i = 0; i < 1024; i++) m[p * 1024 + i] = hard ? next(&s) : (i % 16 ? (unsigned)p : p * 31 + i); }
    long bad = 0;
    for (int r = 0; r < rounds; r++) for (size_t p = 0; p < pages; p++) { unsigned s = p + 1; for (int i = 0; i < 1024; i++) bad += m[p * 1024 + i] != (hard ? next(&s) : (i % 16 ? (unsigned)p : p * 31 + i)); }
    clock_gettime(CLOCK_MONOTONIC, &b);
    printf("%zu MB, %ld mistakes, %ld ms\n", pages / 256, bad, (b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000);
    if (c > 4) { printf("holding\n"); fflush(stdout); for (;;) nanosleep(&(struct timespec){ 1, 0 }, 0); }
    return bad != 0;
}
