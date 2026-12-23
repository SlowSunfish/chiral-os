/* When something goes badly wrong: stop, and show what happened. */
#include "gfx.h"

static void log(const char *s) { while (*s) debug_putc(*s++); }

void crash_screen(const char *title, const char *const *names, const u64 *values, int count, u64 pc) {
    lock();
    u8 a = ATTR(WHITE, RED);
    char line[COLS + 1];
    for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) put_at(r, c, ' ', a);
    cursor_show(false);
    text_at(3, 6, OS_NAME " has crashed", ATTR(YELLOW, RED));
    text_at(5, 6, title, a);
    log("\r\nPANIC: "); log(title); log("\r\n");
    for (int i = 0; i < count; i++) {
        ksnprintf(line, sizeof line, "%-6s %016lx", names[i], values[i]);
        text_at(7 + i / 2, i % 2 ? 35 : 6, line, a);
    }
    if (pc) {
        text_at(14, 6, "Find the line of code that failed with:", a);
        ksnprintf(line, sizeof line, "addr2line -e build/" ARCH_NAME "/kernel.elf 0x%lx", pc);
        text_at(15, 6, line, ATTR(YELLOW, RED));
        log(line); log("\r\n");
    }
    text_at(18, 6, "Restart the computer to continue.", a);
    if (gfx_on) gfx_show_text(); else display_flush();
    cpu_halt();
}
void panic(const char *why) { crash_screen(why, NULL, NULL, 0, 0); }
