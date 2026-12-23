/* The status bar: the one thing that runs in the background by default.
 * "bar off" stops it, and then nothing does. */
#include "kernel.h"

static int bar_id = -1;

static void bar(int unused) {
    (void)unused;
    int before = 0;
    for (;;) {
        char s[COLS + 1];
        struct datetime t = clock_read();
        struct mem_stats m = memory_stats();
        ksnprintf(s, sizeof s, " %s %s  %d tasks  %lu KB used", OS_NAME, OS_VERSION, task_count(), m.used >> 10);
        struct link_peer peer;
        int n = strlen(s), linked = link_peers(&peer, 1);
        if (linked) n += ksnprintf(s + n, sizeof s - n, linked > 1 ? " + %s, more" : " + %s", peer.name);
        int count = task_count();           /* a task went away: wipe the spot it may have drawn in */
        if (n > 46) s[n = 46] = 0;       /* a long name must not reach the spinners */
        while (n < (count < before ? 56 : 46)) s[n++] = ' ';
        before = count;
        s[n] = 0;
        text_at(0, 0, s, ATTR(WHITE, BLUE));
        ksnprintf(s, sizeof s, "%04d-%02d-%02d %02d:%02d:%02d ", t.year, t.month, t.day, t.hour, t.minute, t.second);
        text_at(0, COLS - strlen(s), s, ATTR(YELLOW, BLUE));
        task_sleep(HZ / 2);
    }
}
void bar_start(void) {
    for (int c = 0; c < COLS; c++) put_at(0, c, ' ', ATTR(WHITE, BLUE));
    bar_id = task_spawn("status bar", bar, 0);
}
static void cmd_bar(char *a) {
    if (!strcmp(a, "off")) {
        if (bar_id >= 0) task_kill(bar_id);
        bar_id = -1;
        for (int c = 0; c < COLS; c++) put_at(0, c, ' ', ATTR(LGRAY, BLACK));
    } else if (!strcmp(a, "on")) {
        if (bar_id >= 0) task_kill(bar_id);
        bar_start();
    } else error("bar", "say bar on, or bar off");
}
LOCAL_COMMAND(bar, "bar on|off", "show or stop the status bar", cmd_bar);
