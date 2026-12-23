/* Snake. Each square is two characters wide, so it looks square. */
#include "../kernel/kernel.h"

#define W 38
#define H 21
#define TOP 2
#define LEFT 2
static u8 bx[W * H], by[W * H];
static u8 taken[H][W];

static void cell(int x, int y, u8 color) {
    put_at(TOP + y, LEFT + x * 2, (char)0xDB, ATTR(color, BLACK));
    put_at(TOP + y, LEFT + x * 2 + 1, (char)0xDB, ATTR(color, BLACK));
}

static void snake(char *unused) {
    (void)unused;
    u64 seed = cpu_cycles() | 1;
    set_color(LGRAY);
    screen_clear();
    cursor_show(false);
    for (int x = 1; x < COLS - 1; x++) { put_at(1, x, (char)0xDC, ATTR(DGRAY, BLACK)); put_at(TOP + H, x, (char)0xDF, ATTR(DGRAY, BLACK)); }
    for (int y = 0; y < H; y++) { put_at(TOP + y, 1, (char)0xDB, ATTR(DGRAY, BLACK)); put_at(TOP + y, 78, (char)0xDB, ATTR(DGRAY, BLACK)); }
    text_at(24, 2, "Arrow keys or WASD to steer, Q to quit", ATTR(LGRAY, BLACK));

    memset(taken, 0, sizeof taken);
    int head = 3, tail = 0, length = 4, dx = 1, dy = 0, score = 0, fx = -1, fy = 0;
    for (int i = 0; i < 4; i++) { bx[i] = 8 + i; by[i] = H / 2; taken[H / 2][8 + i] = 1; cell(8 + i, H / 2, LGREEN); }
    bool quit = false;
    for (;;) {
        while (fx < 0) {
            seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
            int x = seed % W, y = (seed >> 32) % H;
            if (!taken[y][x]) { fx = x; fy = y; cell(x, y, LRED); }
        }
        char s[24];
        ksnprintf(s, sizeof s, "Score %d", score);
        text_at(24, 66, s, ATTR(YELLOW, BLACK));

        int delay = 12 - score / 5;
        task_sleep(delay < 4 ? 4 : delay);
        int k, ox = dx, oy = dy;                /* no turning straight back */
        while (dx == ox && dy == oy && (k = key_poll()) >= 0) {
            if ((k == KEY_UP || k == 'w') && !oy) { dx = 0; dy = -1; }
            else if ((k == KEY_DOWN || k == 's') && !oy) { dx = 0; dy = 1; }
            else if ((k == KEY_LEFT || k == 'a') && !ox) { dx = -1; dy = 0; }
            else if ((k == KEY_RIGHT || k == 'd') && !ox) { dx = 1; dy = 0; }
            else if (k == 'q' || k == 27) { quit = true; break; }
        }
        if (quit) break;
        int x = bx[head] + dx, y = by[head] + dy;
        if (x < 0 || y < 0 || x >= W || y >= H) break;
        bool ate = x == fx && y == fy;
        if (!ate) {                             /* move the tail first: its square is free now */
            taken[by[tail]][bx[tail]] = 0;
            cell(bx[tail], by[tail], BLACK);
            tail = (tail + 1) % (W * H);
        }
        if (taken[y][x]) break;
        cell(bx[head], by[head], GREEN);
        head = (head + 1) % (W * H);
        bx[head] = x; by[head] = y; taken[y][x] = 1;
        cell(x, y, LGREEN);
        if (ate) { score++; fx = -1; if (++length == W * H) break; }
    }
    if (!quit) {
        text_at(11, 30, "                    ", ATTR(WHITE, RED));
        text_at(12, 30, "     GAME OVER      ", ATTR(WHITE, RED));
        text_at(13, 30, "   press any key    ", ATTR(WHITE, RED));
        text_at(14, 30, "                    ", ATTR(WHITE, RED));
        task_sleep(HZ / 2);
        while (key_poll() >= 0) {}
        key_wait();
    }
    cursor_show(true);
    screen_clear();
    kprintf("Snake: you scored %d\n", score);
}
LOCAL_COMMAND(snake, "snake", "play snake", snake);
