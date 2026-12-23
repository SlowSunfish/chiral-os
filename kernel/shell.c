/* The shell: read a line, find the command, run it. To add a command, write a
 * function and a COMMAND(...) line, here or in any file in apps/. */
#include "kernel.h"

#define LINE 78
static char history[16][LINE];
static int history_count;

void error(const char *what, const char *why) {
    set_color(LRED); kprintf("%s: %s\n", what, why); set_color(LGRAY);
}
char *split(char *s) {
    while (*s && *s != ' ') s++;
    if (*s) *s++ = 0;
    while (*s == ' ') s++;
    return s;
}

/* --- Commands ------------------------------------------------------------- */
static void cmd_help(char *a) {
    (void)a;
    int n = 0;
    for (const struct command *c = commands_start; c < commands_end; c++) {
        if (++n == 21 && !task_current()->out) {
            set_color(DGRAY); puts("  -- press a key for more --");
            int k = key_wait();
            for (int i = 0; i < 28; i++) putc('\b');
            if (k == 'q' || k == CTRL('c')) { set_color(LGRAY); putc('\n'); return; }
            n = 0;
        }
        set_color(LCYAN); kprintf("  %-22s", c->usage);
        set_color(LGRAY); kprintf("%s\n", c->help);
    }
}
static void cmd_about(char *a) {
    (void)a;
    static const char *const art[] = {
        "   ####  ##  ##  ##  #####    ####   ##          ####    ####",
        "  ##     ##  ##  ##  ##  ##  ##  ##  ##         ##  ##  ##   ",
        "  ##     ######  ##  #####   ######  ##         ##  ##   ### ",
        "  ##     ##  ##  ##  ## ##   ##  ##  ##         ##  ##     ##",
        "   ####  ##  ##  ##  ##  ##  ##  ##  #####       ####   #### " };
    char cpu[49];
    cpu_name(cpu, sizeof cpu);
    putc('\n');
    /* The name, then its mirror image fading out below it. */
    static const u8 colors[] = { LCYAN, LCYAN, LCYAN, LCYAN, LCYAN, BLUE, BLUE, BLUE, DGRAY, DGRAY };
    static const u8 shades[] = { 0xDB, 0xDB, 0xDB, 0xDB, 0xDB, 0xB2, 0xB2, 0xB1, 0xB1, 0xB0 };
    for (int i = 0; i < 10; i++) {
        set_color(colors[i]);
        for (const char *p = art[i < 5 ? i : 9 - i]; *p; p++) putc(*p == '#' ? (char)shades[i] : ' ');
        putc('\n');
    }
    set_color(LGRAY);
    kprintf("\n  %s %s for %s computers\n  CPU: %s\n", OS_NAME, OS_VERSION, ARCH_NAME, cpu);
}
static void cmd_clear(char *a) { (void)a; screen_clear(); }
static void cmd_echo(char *a) { kprintf("%s\n", a); }
static void cmd_date(char *a) {
    (void)a;
    struct datetime t = clock_read();
    kprintf("%04d-%02d-%02d %02d:%02d:%02d\n", t.year, t.month, t.day, t.hour, t.minute, t.second);
}
static void cmd_uptime(char *a) {
    (void)a;
    u64 s = ticks / HZ;
    kprintf("up %lu h %lu min %lu s\n", s / 3600, s / 60 % 60, s % 60);
}
static void cmd_mem(char *a) {
    (void)a;
    struct mem_stats m = memory_stats();
    kprintf("using %lu KB of %lu KB\n", m.used >> 10, m.total >> 10);
    kprintf("  kernel %lu KB, heap %lu KB (%lu bytes of it in use)\n", m.kernel >> 10, m.heap_total >> 10, m.heap_used);
}

static void cmd_ps(char *a) {
    (void)a;
    static const char *const states[] = { "", "ready", "sleeping", "dead" };
    kprintf("  ID  NAME             STATE     CPU TIME\n");
    for (int i = 0; i < MAX_TASKS; i++) {
        struct task t = tasks[i];
        if (t.state != T_FREE)
            kprintf("%4d  %-16s %-9s %lu.%02lu s\n", t.id, t.name, states[t.state], t.cpu_ticks / HZ, t.cpu_ticks % HZ);
    }
}
static bool running(int id) {
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].id == id && (tasks[i].state == T_READY || tasks[i].state == T_SLEEPING)) return true;
    return false;
}
static void cmd_kill(char *a) {
    int id;
    if (!parse_int(a, &id)) { error("kill", "give a task number from ps"); return; }
    if (task_kill(id)) kprintf("Stopped task %d\n", id);
    else error("kill", running(id) ? "the system needs that one" : "no such task");
}

static void cmd_ls(char *a) {
    (void)a;
    int n = 0;
    fs_lock();
    for (int i = 0; i < MAX_FILES; i++)
        if (files[i].used == 1) { kprintf("%6u  %s\n", files[i].size, files[i].name); n++; }
    fs_unlock();
    kprintf("%d file%s, %s\n", n, n == 1 ? "" : "s", fs_on_disk() ? "saved on disk" : "in memory only");
}
static void cmd_cat(char *a) {
    fs_lock();
    struct file *f = fs_find(a);
    if (!f) { fs_unlock(); error("cat", "no such file"); return; }
    const u8 *d = fs_data(f);
    if (f->size && !d) { fs_unlock(); error("cat", "it is too big to show"); return; }
    for (u32 i = 0; i < f->size; i++) putc(d[i] == '\n' || d[i] >= 32 ? d[i] : '.');
    if (f->size && d[f->size - 1] != '\n') putc('\n');
    fs_unlock();
}
static void cmd_write(char *a) {
    char *text = split(a);
    size_t n = strlen(text);
    text[n] = '\n';                         /* replaces the ending 0; the line has room */
    const char *e = fs_write(a, text, n + 1);
    if (e) error("write", e);
}
static void cmd_rm(char *a) {
    const char *e = fs_remove(a);
    if (e) error("rm", e);
}
static void cmd_crash(char *a) {
    if (!strcmp(a, "illegal")) cpu_illegal();
    else if (!strcmp(a, "null")) { volatile int *p = NULL; __asm__ volatile("" : "+r"(p)); *p = 1; }
    else error("crash", "say which: crash null, or crash illegal");
}
static void cmd_reboot(char *a) { (void)a; cpu_reboot(); error("reboot", "this computer did not respond"); }
static void cmd_shutdown(char *a) { (void)a; cpu_poweroff(); puts("It is now safe to turn off your computer.\n"); }

COMMAND(help,     "help",            "show this list",          cmd_help);
COMMAND(about,    "about",           "logo and CPU",            cmd_about);
COMMAND(ls,       "ls",              "list files",              cmd_ls);
COMMAND(cat,      "cat FILE",        "show a file",             cmd_cat);
COMMAND(write,    "write FILE TEXT", "put one line in a file",  cmd_write);
COMMAND(rm,       "rm FILE",         "delete a file",           cmd_rm);
COMMAND(ps,       "ps",              "list running tasks",      cmd_ps);
COMMAND(kill,     "kill ID",         "stop a task",             cmd_kill);
COMMAND(mem,      "mem",             "memory use",              cmd_mem);
COMMAND(date,     "date",            "date and time",           cmd_date);
COMMAND(uptime,   "uptime",          "time since boot",         cmd_uptime);
COMMAND(echo,     "echo TEXT",       "print text",              cmd_echo);
LOCAL_COMMAND(clear,    "clear",           "clear the screen",        cmd_clear);
LOCAL_COMMAND(crash,    "crash null|illegal", "break things on purpose", cmd_crash);
COMMAND(reboot,   "reboot",          "restart",                 cmd_reboot);
COMMAND(shutdown, "shutdown",        "power off",               cmd_shutdown);

/* --- Reading a line -------------------------------------------------------- */
static void replace_line(char *line, int *n, const char *with) {
    while (*n) { putc('\b'); --*n; }
    strlcpy(line, with, LINE - 10);
    *n = strlen(line);
    puts(line);
}
static void complete(char *line, int *n) {
    const char *match = NULL;
    for (const struct command *c = commands_start; c < commands_end; c++)
        if (!strncmp(c->name, line, *n)) { if (match) return; match = c->name; }
    if (!match || !*n) return;
    char full[24];
    ksnprintf(full, sizeof full, "%s ", match);
    replace_line(line, n, full);
}
static char submitted[LINE];
static volatile bool free_to_type;          /* at the prompt, with nothing typed yet */
bool shell_submit(const char *line) {
    u64 f = lock();
    bool ok = free_to_type && !submitted[0];
    if (ok) strlcpy(submitted, line, LINE);
    unlock(f);
    return ok;
}
static void read_line(char *line) {
    int n = 0, at = history_count;
    line[0] = 0;
    for (;;) {
        free_to_type = n == 0;
        int k = key_poll();
        if (k < 0) {
            if (n || !submitted[0]) { task_sleep(1); continue; }
            strlcpy(line, submitted, LINE);
            submitted[0] = 0;
            n = strlen(line);
            puts(line);
            k = '\n';
        }
        if (k == '\n') { putc('\n'); break; }
        if (k == '\b') { if (n) { line[--n] = 0; putc('\b'); } }
        else if (k == '\t') complete(line, &n);
        else if (k == CTRL('l')) { screen_clear(); break; }
        else if (k == CTRL('c')) { puts("^C\n"); n = 0; break; }
        else if (k == KEY_UP && at > 0 && at > history_count - 16) replace_line(line, &n, history[--at % 16]);
        else if (k == KEY_DOWN && at < history_count) { at++; replace_line(line, &n, at == history_count ? "" : history[at % 16]); }
        else if (k >= 32 && k < 127 && n < LINE - 12) { line[n++] = k; line[n] = 0; putc(k); }
    }
    line[n] = 0;
    free_to_type = false;
}

/* Runs a line. False if there is no such command. */
bool run_command(char *line, bool remote) {
    char *arg = split(line);
    for (const struct command *c = commands_start; c < commands_end; c++) {
        if (strcmp(c->name, line)) continue;
        if (remote && c->local) error(line, "only works on the computer you are sitting at");
        else c->run(arg);
        return true;
    }
    error(line, "unknown command (try help)");
    return false;
}

void shell(void) {
    char line[LINE];
    screen_clear();
    cmd_about(NULL);
    puts("\n  Type help to see what it can do.\n\n");
    for (;;) {
        set_color(LGREEN); puts("chiral"); set_color(WHITE); puts("> "); set_color(LGRAY);
        read_line(line);
        char *p = line;
        while (*p == ' ') p++;
        if (!*p) continue;
        if (!history_count || strcmp(history[(history_count - 1) % 16], line))
            strlcpy(history[history_count++ % 16], line, LINE);
        if (*p == '@') link_remote(p + 1); else run_command(p, false);
    }
}
