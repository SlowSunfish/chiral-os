/* Multitasking. Each task has its own stack. 100 times a second the timer
 * interrupts whoever is running; their registers are already saved on their
 * stack, so we just remember where, pick another task, and resume that one.
 * What the registers are differs by CPU, but this file never needs to know. */
#include "kernel.h"

#ifdef __wasm__
#define STACK_PAGES 24          /* its compiler is generous with stack */
#else
#define STACK_PAGES 4
#endif
volatile u64 ticks;
#define CANARY 0x5AFE57ACC5AFE57AUL
struct task tasks[MAX_TASKS];
static struct task *current = &tasks[0];
static int next_id = 2;
extern u8 boot_stack[];

struct task *task_current(void) { return current; }

struct frame *schedule(struct frame *f, bool timer_tick) {
    ticks += timer_tick;
    current->frame = f;
    current->cpu_ticks += timer_tick;
    if (*(u64 *)current->stack != CANARY) panic("A task used up its whole stack");

    int me = (int)(current - tasks), pick = -1;
    for (int n = 1; n <= MAX_TASKS; n++) {
        int i = (me + n) % MAX_TASKS;
        struct task *t = &tasks[i];
        if (t->state == T_DEAD && t != current) {       /* never the stack we stand on */
            pages_free(t->stack, STACK_PAGES);
            t->state = T_FREE;
        }
        if (t->state == T_SLEEPING && ticks >= t->wake_at) t->state = T_READY;
        if (t->state == T_READY && i != 1 && pick < 0) pick = i;
    }
    current = &tasks[pick < 0 ? 1 : pick];              /* nobody is ready: idle */
#ifndef __wasm__
    if (current->thread) program_switch(current, current->stack + STACK_PAGES * PAGE);
#endif
    return current->frame;
}

void task_sleep(u64 n) {
    u64 f = lock();
    current->wake_at = ticks + n;
    current->state = T_SLEEPING;
    cpu_yield();
    unlock(f);
}

void task_end(void) {
    lock();
    current->state = T_DEAD;
    cpu_yield();
    __builtin_unreachable();
}
static void task_start(void) {
    current->entry(current->arg);
    task_end();
}

static bool setup(struct task *t, int id, const char *name, void (*entry)(int), int arg) {
    u8 *stack = pages_alloc(STACK_PAGES);
    if (!stack) return false;
    *(u64 *)stack = CANARY;
    struct frame *f = frame_create(stack + STACK_PAGES * PAGE, task_start);
    *t = (struct task){ .id = id, .frame = f, .stack = stack, .entry = entry, .arg = arg };
    strlcpy(t->name, name, sizeof t->name);
    t->state = T_READY;
    return true;
}

int task_spawn(const char *name, void (*entry)(int), int arg) {
    u64 f = lock();
    int id = -1;
    for (int i = 2; i < MAX_TASKS && id < 0; i++)
        if (tasks[i].state == T_FREE && setup(&tasks[i], next_id, name, entry, arg)) id = next_id++;
    unlock(f);
    return id;
}
int task_spawn_protected(const char *name, void (*entry)(int), int arg) {
    u64 f = lock();
    int id = task_spawn(name, entry, arg);
    for (int i = 0; id > 0 && i < MAX_TASKS; i++) if (tasks[i].id == id) tasks[i].protected = true;
    unlock(f);
    return id;
}
#ifndef __wasm__
int task_adopt(const char *name, struct program *p, struct thread *th, const struct frame *from, u64 pc, u64 sp) {
    u64 f = lock();
    int id = -1;
    for (int i = 2; i < MAX_TASKS && id < 0; i++) {
        struct task *t = &tasks[i];
        if (t->state != T_FREE || !setup(t, next_id, name, NULL, 0)) continue;
        void *top = t->stack + STACK_PAGES * PAGE;
        t->frame = from ? frame_copy(top, from, sp) : frame_user(top, pc, sp);
        t->prog = p; t->thread = th; t->out = current->out;
        id = next_id++;
    }
    unlock(f);
    return id;
}
#endif
bool task_kill(int id) {
    u64 f = lock();
    bool ok = false;
#ifndef __wasm__
    for (int i = 2; i < MAX_TASKS; i++) if (tasks[i].id == id && tasks[i].prog && tasks[i].state != T_DEAD && tasks[i].state != T_FREE) { program_kill(tasks[i].prog); unlock(f); return true; }
#endif
    for (int i = 2; i < MAX_TASKS; i++)
        if (tasks[i].id == id && !tasks[i].protected && (tasks[i].state == T_READY || tasks[i].state == T_SLEEPING)) {
            tasks[i].state = T_DEAD;
            ok = true;
        }
    unlock(f);
    return ok;
}
int task_count(void) {
    int n = 0;
    for (int i = 0; i < MAX_TASKS; i++) n += tasks[i].state == T_READY || tasks[i].state == T_SLEEPING;
    return n;
}

static void idle(int unused) { (void)unused; for (;;) cpu_idle(); }

void tasks_init(void) {
    /* Whoever calls this becomes task 0. */
    tasks[0] = (struct task){ .id = 0, .name = "shell", .state = T_READY, .stack = boot_stack };
    *(u64 *)boot_stack = CANARY;
    if (!setup(&tasks[1], 1, "idle", idle, 0)) panic("No memory for the idle task");
}
