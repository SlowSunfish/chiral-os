/* Background tasks you can see: each one animates its own spot in the top bar. */
#include "../kernel/kernel.h"

static int owner[8];                        /* the task using each spot */

static void spinner(int slot) {
    for (int i = 0; i < 30 * HZ / 10; i++) {
        put_at(0, 47 + slot, "|/-\\"[i % 4], ATTR(LGREEN, BLUE));
        task_sleep(10);
    }
    put_at(0, 47 + slot, ' ', ATTR(WHITE, BLUE));
}
static bool running(int id) {
    for (int i = 0; id && i < MAX_TASKS; i++)
        if (tasks[i].id == id && (tasks[i].state == T_READY || tasks[i].state == T_SLEEPING)) return true;
    return false;
}
static void cmd_spin(char *a) {
    (void)a;
    for (int s = 0; s < 8; s++) {
        if (running(owner[s])) continue;
        int id = task_spawn("spinner", spinner, s);
        if (id < 0) break;
        owner[s] = id;
        kprintf("Started task %d. Watch the top bar; it stops after 30 seconds.\n", id);
        return;
    }
    error("spin", "too many tasks already");
}
COMMAND(spin, "spin", "start a background task", cmd_spin);
