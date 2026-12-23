/* The clipboard. When computers are linked, they share it. */
#include "kernel.h"

static char clip[MAX_CLIP];
static size_t clip_n;
volatile u32 clip_changes;

size_t clip_get(char *out) {
    u64 f = lock();
    size_t n = clip_n;
    memcpy(out, clip, n);
    unlock(f);
    return n;
}
void clip_set(const char *text, size_t n) {
    if (n > MAX_CLIP) n = MAX_CLIP;
    u64 f = lock();
    memcpy(clip, text, n);
    clip_n = n;
    clip_changes++;
    unlock(f);
}
void clip_copy(const char *text, size_t n) { clip_set(text, n); link_clip(text, n < MAX_CLIP ? n : MAX_CLIP); }

static void cmd_copy(char *a) {
    if (!*a) { error("copy", "say what to copy"); return; }
    clip_copy(a, strlen(a));
}
static void cmd_paste(char *a) {
    (void)a;
    char *t = kmalloc(MAX_CLIP);
    if (!t) { error("paste", "out of memory"); return; }
    size_t n = clip_get(t);
    for (size_t i = 0; i < n; i++) putc(t[i] == '\n' || (u8)t[i] >= 32 ? t[i] : '.');
    if (!n) puts("(nothing copied yet)");
    if (!n || t[n - 1] != '\n') putc('\n');
    kfree(t);
}
COMMAND(copy,  "copy TEXT", "copy, on every linked computer", cmd_copy);
COMMAND(paste, "paste",     "show what was copied",           cmd_paste);
