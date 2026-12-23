/* A small full-screen text editor. The file is one array of characters; typing
 * shifts everything after the cursor along by one. */
#include "../kernel/kernel.h"

#define VIEW (ROWS - 2)                         /* rows 1-23; row 24 is the help line */

static int line_start(const char *b, int p) { while (p && b[p - 1] != '\n') p--; return p; }
static int line_end(const char *b, int n, int p) { while (p < n && b[p] != '\n') p++; return p; }

static void draw(const char *b, int n, int cur, const char *name, const char *msg, int *top) {
    int line = 0;
    for (int i = 0; i < cur; i++) line += b[i] == '\n';
    if (line < *top) *top = line;
    if (line >= *top + VIEW) *top = line - VIEW + 1;
    int column = cur - line_start(b, cur);
    int shift = column < COLS ? 0 : column - COLS + 1;  /* scroll long lines sideways */

    int p = 0;
    for (int i = 0; i < *top; i++) p = line_end(b, n, p) + 1;
    for (int r = 0; r < VIEW; r++) {
        int end = p <= n ? line_end(b, n, p) : p;
        for (int c = 0; c < COLS; c++) {
            bool inside = p + shift + c < end;
            u8 ch = inside ? b[p + shift + c] : ' ';
            put_at(1 + r, c, ch < 32 ? '.' : ch, ATTR(LGRAY, BLACK));
        }
        if (p > n) put_at(1 + r, 0, '~', ATTR(DGRAY, BLACK));
        p = end + 1;
    }
    char s[COLS + 1];
    int len = ksnprintf(s, sizeof s, " %s   %d/%d   ^S save  ^Q quit  ^C copy line  ^V paste   %s", name, n, MAX_FILE_SIZE, msg);
    for (int c = 0; c < COLS; c++) put_at(ROWS - 1, c, c < len ? s[c] : ' ', ATTR(BLACK, LGRAY));
    cursor_at(1 + line - *top, column - shift);
}

static void edit(const char *name) {
    char *b = kmalloc(MAX_FILE_SIZE);
    if (!b) { puts("edit: out of memory\n"); return; }
    fs_lock();
    struct file *f = fs_find(name);
    int n = f ? (int)f->size : 0, cur = 0, top = 0;
    if (n > MAX_FILE_SIZE) { fs_unlock(); kfree(b); puts("edit: that file is too big to edit (32 KB at most)\n"); return; }
    if (n) memcpy(b, fs_data(f), n);
    fs_unlock();
    const char *msg = f ? "" : "(new file)";
    bool dirty = false, sure = false;
    for (;;) {
        draw(b, n, cur, name, msg, &top);
        int k = key_wait(), s = line_start(b, cur), e = line_end(b, n, cur);
        msg = "";
        if (k == CTRL('q')) {
            if (!dirty || sure) break;
            sure = true;
            msg = "Not saved! Ctrl+Q again to discard";
            continue;
        }
        sure = false;
        if (k == CTRL('s')) {
            const char *err = fs_write(name, b, n);
            msg = err ? err : "Saved";
            if (!err) dirty = false;
        }
        else if (k == CTRL('c')) {
            clip_copy(b + s, (e < n ? e + 1 : e) - s);
            msg = "Copied this line";
        }
        else if (k == CTRL('v')) {
            static char clip[MAX_CLIP];
            int size = clip_get(clip);
            if (!size) msg = "Nothing copied yet";
            else if (n + size > MAX_FILE_SIZE) msg = "That does not fit";
            else {
                memmove(b + cur + size, b + cur, n - cur);
                memcpy(b + cur, clip, size);
                cur += size; n += size; dirty = true;
            }
        }
        else if (k == KEY_LEFT) { if (cur) cur--; }
        else if (k == KEY_RIGHT) { if (cur < n) cur++; }
        else if (k == KEY_HOME) cur = s;
        else if (k == KEY_END) cur = e;
        else if (k == KEY_UP) {
            if (s) { int ps = line_start(b, s - 1), len = s - 1 - ps, c = cur - s; cur = ps + (c < len ? c : len); }
        }
        else if (k == KEY_DOWN) {
            if (e < n) { int len = line_end(b, n, e + 1) - e - 1, c = cur - s; cur = e + 1 + (c < len ? c : len); }
        }
        else if (k == '\b' || k == KEY_DELETE) {
            int at = k == '\b' ? cur - 1 : cur;
            if (at >= 0 && at < n) { memmove(b + at, b + at + 1, n - at - 1); n--; cur = at; dirty = true; }
        }
        else if (k == '\n' || (k >= 32 && k < 127)) {
            if (n == MAX_FILE_SIZE) { msg = "The file is full"; continue; }
            memmove(b + cur + 1, b + cur, n - cur);
            b[cur++] = k; n++; dirty = true;
        }
    }
    kfree(b);
    screen_clear();
}

static void cmd_edit(char *a) {
    split(a);
    if (!*a || strlen(a) >= MAX_NAME) { error("edit", "give a file name of 1 to 31 characters"); return; }
    edit(a);
}
LOCAL_COMMAND(edit, "edit FILE", "text editor", cmd_edit);
