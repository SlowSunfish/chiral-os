/* Does what a program must not. Whatever happens, Chiral has to survive it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <pthread.h>
static void *forever(void *x) { for (;;) {} return x; }
static int deep(int n) { volatile char a[4096]; a[0] = n; return deep(n + 1) + a[0]; }
int main(int c, char **v) {
    const char *what = c > 1 ? v[1] : "";
    if (!strcmp(what, "null")) *(volatile int *)0 = 1;
#ifdef __x86_64__
    unsigned long kernel = 0x100000;
    if (!strcmp(what, "halt")) __asm__ volatile("cli; hlt");
    if (!strcmp(what, "port")) __asm__ volatile("outb %al, $0x64");
#else
    unsigned long kernel = 0x40200000;
    if (!strcmp(what, "halt")) __asm__ volatile("msr daifset, #15; wfi");
    if (!strcmp(what, "port")) __asm__ volatile("mrs x0, ttbr0_el1" ::: "x0");
#endif
    if (!strcmp(what, "read")) printf("%d\n", *(volatile int *)kernel);
    if (!strcmp(what, "write")) *(volatile int *)kernel = 1;
    if (!strcmp(what, "jump")) ((void (*)(void))kernel)();
    if (!strcmp(what, "tricks")) {              /* the kernel must not be talked into touching these */
        long bad = 0;
        bad += write(1, (void *)kernel, 16) > 0; bad += write(1, (void *)-4096, 16) > 0; bad += read(0, (void *)kernel, 16) > 0;
        bad += write(1, main, ~0UL >> 1) > 0; bad += munmap((void *)0x1000, ~0UL & ~4095) == 0;
        bad += mmap((void *)(kernel & ~4095), 4096, 3, MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) != MAP_FAILED;
        bad += mprotect((void *)(kernel & ~4095), 4096, 7) == 0;
        for (long n = 0; n < 500; n++) if (n != 60 && n != 93 && n != 94 && n != 231 && n != 101 && n != 35 && n != 115 && n != 230 && n != 0 && n != 63 && n != 98 && n != 202 && n != 129 && n != 131 && n != 62 && n != 234 && n != 57 && n != 3 && n != 214 && n != 12 && n != 220 && n != 56 && n != 215 && n != 11 && n != 158 && n != 200)
            syscall(n, kernel, -1L, kernel, 0x7fffffffffffffffL, kernel, -4096L);
        printf("%ld tricks worked\n", bad);
    }
    if (!strcmp(what, "stack")) return deep(0);
    if (!strcmp(what, "abort")) abort();
    if (!strcmp(what, "loop")) { pthread_t t; for (int i = 0; i < 3; i++) pthread_create(&t, 0, forever, 0); forever(0); }
    if (!strcmp(what, "code")) return 42;
    return 0;
}
