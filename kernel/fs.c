/* A tiny file system: 64 files. Small ones, up to 32 KB, have a fixed place on
 * disk and are kept in memory. Bigger ones get the first gap that fits, in one
 * piece, and are read when needed.
 *
 *   sector 2048        header: "OSFILES2", then 1 once it has been set up, then settings
 *   sectors 2049-2056  directory: 64 entries of 64 bytes
 *   sectors 2057-      small files, 64 sectors for each entry
 *   sectors 81920-     big files, up to the end that mkfs.py wrote at the header's byte 504
 *
 * SAFETY: we write only to a disk that already has our header (the Makefile
 * puts it there). On any other disk, files live in memory only, so booting
 * this on a real computer cannot overwrite someone's drive. */
#include "kernel.h"

#define FS_LBA 2048
#define SECTORS_PER_FILE (MAX_FILE_SIZE / 512)
struct file files[MAX_FILES];
static u8 *contents[MAX_FILES];                 /* whole sectors; NULL if empty or unused */
static u8 header[512];
struct settings settings;
static bool on_disk;

static int lock_owner = -1, lock_depth, loaded_n;
static void forget(void);
void fs_lock(void) {
    int me = task_current()->id;
    for (;;) {
        u64 f = lock();
        if (lock_owner < 0 || lock_owner == me) { lock_owner = me; lock_depth++; unlock(f); return; }
        unlock(f);
        task_sleep(1);
    }
}
void fs_unlock(void) {
    if (lock_depth == 1 && loaded_n) forget();
    u64 f = lock();
    if (!--lock_depth) lock_owner = -1;
    unlock(f);
}
bool settings_save(void) {
    if (!on_disk) return false;
    fs_lock();
    memcpy(header + 16, &settings, sizeof settings);
    bool ok = disk_write(FS_LBA, header, 1);
    fs_unlock();
    return ok;
}

bool fs_on_disk(void) { return on_disk; }
/* --- Big files --- */
#define BIG_LBA 81920
#define SECTORS(size) (((size) + 511) / 512)
u8 fs_busy[MAX_FILES];
static u32 loaded[MAX_FILES];                           /* pages of big files that are in memory for now */
static u32 big_end(void) { u32 v; memcpy(&v, header + 504, 4); return v; }
static u32 find_gap(u32 n) {
    u32 at = BIG_LBA;
    for (bool moved = true; moved; ) {
        moved = false;
        for (int i = 0; i < MAX_FILES; i++) {
            struct file *f = &files[i];
            if (f->used && f->first && at < f->first + SECTORS(f->size) && f->first < at + n) { at = (f->first + SECTORS(f->size) + 7) & ~7u; moved = true; }
        }
    }
    return on_disk && big_end() > at && big_end() - at >= n ? at : 0;
}
static void forget(void) {
    for (int i = 0; i < MAX_FILES && loaded_n; i++) if (loaded[i]) { pages_free(contents[i], loaded[i]); contents[i] = NULL; loaded[i] = 0; loaded_n--; }
}
const u8 *fs_data(const struct file *f) {
    int i = f - files;
    if (contents[i] || !f->first || f->size > 8u << 20) return contents[i];
    u32 pages = f->size / PAGE + 1;
    if (!(contents[i] = pages_alloc(pages))) return NULL;
    loaded[i] = pages; loaded_n++;
    if (disk_read(f->first, contents[i], SECTORS(f->size))) return contents[i];
    pages_free(contents[i], pages); contents[i] = NULL; loaded[i] = 0; loaded_n--;
    return NULL;
}
bool fs_read(const struct file *f, u32 at, void *to, u32 n) {
    if (at > f->size || n > f->size - at) return false;
    if (contents[f - files]) { memcpy(to, contents[f - files] + at, n); return true; }
    if (!f->first) return !n;
    static u8 part[512];
    fs_lock();
    bool ok = true;
    for (u32 k; n && ok; n -= k, at += k, to = (u8 *)to + k) {
        u32 in = at % 512;
        k = 512 - in < n ? 512 - in : n;
        if (!in && n >= 512) { k = n & ~511u; ok = disk_read(f->first + at / 512, to, k / 512); }
        else if ((ok = disk_read(f->first + at / 512, part, 1))) memcpy(to, part + in, k);
    }
    fs_unlock();
    return ok;
}

struct file *fs_find(const char *name) {
    for (int i = 0; i < MAX_FILES; i++)
        if (files[i].used == 1 && !strcmp(files[i].name, name)) return &files[i];
    return NULL;
}

/* Contents first, then the directory: if power fails in between, the
 * directory never points at something that was not written. */
static bool save(int i) {
    if (!on_disk) return true;
    if (files[i].used && files[i].size && !files[i].first && !disk_write(FS_LBA + 9 + i * SECTORS_PER_FILE, contents[i], SECTORS(files[i].size))) return false;
    return disk_write(FS_LBA + 1 + i / 8, &files[i & ~7], 1);
}

static const char *write_file(const char *name, const void *data, size_t size) {
    if (!*name) return "a file needs a name";
    if (strlen(name) >= MAX_NAME) return "that name is too long (31 characters at most)";
    struct file *f = fs_find(name);
    for (int i = 0; !f && i < MAX_FILES; i++) if (!files[i].used) f = &files[i];
    if (!f) return "no room: there are already 64 files";
    int i = (int)(f - files);
    if (fs_busy[i]) return "a program is using it";
    if (loaded[i]) forget();
    if (size > MAX_FILE_SIZE) {                         /* straight to the disk, next to the old one until it is safe */
        if (!on_disk) return "files over 32 KB need Chiral's own disk";
        u32 at = size > MAX_BIG_FILE ? 0 : find_gap(SECTORS(size));
        if (!at) return "there is not enough room on the disk";
        if (!disk_write(at, data, size / 512)) return "the disk did not accept the write";
        if (size % 512) { static u8 last[512]; memset(last, 0, 512); memcpy(last, (const u8 *)data + (size & ~511UL), size % 512); if (!disk_write(at + size / 512, last, 1)) return "the disk did not accept the write"; }
        kfree(contents[i]); contents[i] = NULL;
        memset(f, 0, sizeof *f);
        strlcpy(f->name, name, MAX_NAME);
        f->size = size; f->first = at; f->used = 1;
        return save(i) ? NULL : "the disk did not accept the write";
    }
    size_t room = (size + 511) & ~511UL;
    u8 *copy = NULL;                                    /* get memory before touching the old file */
    if (room && !(copy = kmalloc(room))) return "out of memory";
    memcpy(copy, data, size);
    memset(copy + size, 0, room - size);
    kfree(contents[i]);
    contents[i] = copy;
    memset(f, 0, sizeof *f);
    strlcpy(f->name, name, MAX_NAME);
    f->size = size;
    f->used = 1;
    return save(i) ? NULL : "the disk did not accept the write";
}
static const char *remove_file(const char *name) {
    struct file *f = fs_find(name);
    if (!f) return "no such file";
    int i = (int)(f - files);
    if (fs_busy[i]) return "a program is using it";
    if (loaded[i]) forget();
    memset(f, 0, sizeof *f);
    kfree(contents[i]);
    contents[i] = NULL;
    return save(i) ? NULL : "the disk did not accept the write";
}

const char *fs_write(const char *name, const void *data, size_t size) {
    fs_lock();
    const char *e = write_file(name, data, size);
    fs_unlock();
    return e;
}
static const char *change(int slot, int used, const char *name) {
    struct file *f = &files[slot], old = *f;
    if (!f->used) return "it is not there any more";
    if (fs_busy[slot]) return "a program is using it";
    if (!*name) return "a file needs a name";
    struct file *same = fs_find(name);
    if (used == 1 && same && same != f) return "another file already has that name";
    f->used = used;
    if (name != f->name) { memset(f->name, 0, MAX_NAME); strlcpy(f->name, name, MAX_NAME); }
    if (!save(slot)) { *f = old; return "the disk did not accept the change"; }
    if (used) return NULL;
    if (loaded[slot]) forget();
    memset(f, 0, sizeof *f);
    kfree(contents[slot]);
    contents[slot] = NULL;
    return NULL;
}
const char *fs_set_state(int slot, int used) {
    fs_lock();
    const char *e = change(slot, used, files[slot].name);
    fs_unlock();
    return e;
}
const char *fs_rename(int slot, const char *name) {
    fs_lock();
    const char *e = strlen(name) < MAX_NAME ? change(slot, files[slot].used, name) : "that name is too long";
    fs_unlock();
    return e;
}
const char *fs_remove(const char *name) {
    fs_lock();
    const char *e = remove_file(name);
    fs_unlock();
    return e;
}

void fs_init(void) {
    static const char welcome[] =
        "Welcome to " OS_NAME "!\n\n"
        "Every line of code this machine is running is in your project folder.\n"
        "Try: edit notes.txt, then restart. Your file will still be here.\n";
    bool fresh = true;
    if (disk_read(FS_LBA, header, 1) && !memcmp(header, "OSFILES2", 8)) {
        on_disk = true;
        fresh = !header[8];
        memcpy(&settings, header + 16, sizeof settings);
        settings.link_name[15] = 0;
        for (int s = 0; s < 8 && on_disk; s++) on_disk = disk_read(FS_LBA + 1 + s, &files[s * 8], 1);
        for (int i = 0; i < MAX_FILES && on_disk; i++) {
            if (!files[i].used) continue;
            files[i].name[MAX_NAME - 1] = 0;            /* never trust a disk */
            if (files[i].first) {
                if (files[i].first < BIG_LBA || files[i].size > MAX_BIG_FILE || files[i].first + SECTORS(files[i].size) > big_end()) files[i].size = files[i].first = 0;
                continue;
            }
            if (files[i].size > MAX_FILE_SIZE) files[i].size = MAX_FILE_SIZE;
            if (!files[i].size) continue;
            contents[i] = kmalloc((files[i].size + 511) & ~511UL);
            if (!contents[i]) panic("Not enough memory to load your files");
            on_disk = disk_read(FS_LBA + 9 + i * SECTORS_PER_FILE, contents[i], SECTORS(files[i].size));
        }
    }
    if (!fresh) return;
    const char *err = fs_write("welcome.txt", welcome, sizeof welcome - 1);
    if (on_disk && !err) { header[8] = 1; settings_save(); }
}
