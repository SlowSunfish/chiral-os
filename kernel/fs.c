/* A tiny file system: 64 files of up to 32 KB, each with a fixed place on disk.
 *
 *   sector 2048        header: "OSFILES2", then 1 once it has been set up, then settings
 *   sectors 2049-2056  directory: 64 entries of 64 bytes
 *   sectors 2057-      file contents, 64 sectors for each entry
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

static int lock_owner = -1, lock_depth;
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
    u64 f = lock();
    if (!--lock_depth) lock_owner = -1;
    unlock(f);
}
bool settings_save(void) {
    if (!on_disk) return false;
    fs_lock();
    memcpy(header + 16, &settings, sizeof settings);
    bool ok = disk_write(FS_LBA, header);
    fs_unlock();
    return ok;
}

bool fs_on_disk(void) { return on_disk; }
const u8 *fs_data(const struct file *f) { return contents[f - files]; }

struct file *fs_find(const char *name) {
    for (int i = 0; i < MAX_FILES; i++)
        if (files[i].used == 1 && !strcmp(files[i].name, name)) return &files[i];
    return NULL;
}

/* Contents first, then the directory: if power fails in between, the
 * directory never points at something that was not written. */
static bool save(int i) {
    if (!on_disk) return true;
    for (u32 s = 0; files[i].used && s * 512 < files[i].size; s++)
        if (!disk_write(FS_LBA + 9 + i * SECTORS_PER_FILE + s, contents[i] + s * 512)) return false;
    return disk_write(FS_LBA + 1 + i / 8, &files[i & ~7]);
}

static const char *write_file(const char *name, const void *data, size_t size) {
    if (!*name) return "a file needs a name";
    if (strlen(name) >= MAX_NAME) return "that name is too long (31 characters at most)";
    if (size > MAX_FILE_SIZE) return "too big (32 KB at most)";
    struct file *f = fs_find(name);
    for (int i = 0; !f && i < MAX_FILES; i++) if (!files[i].used) f = &files[i];
    if (!f) return "no room: there are already 64 files";
    int i = (int)(f - files);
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
    if (!*name) return "a file needs a name";
    struct file *same = fs_find(name);
    if (used == 1 && same && same != f) return "another file already has that name";
    f->used = used;
    if (name != f->name) { memset(f->name, 0, MAX_NAME); strlcpy(f->name, name, MAX_NAME); }
    if (!save(slot)) { *f = old; return "the disk did not accept the change"; }
    if (used) return NULL;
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
    if (disk_read(FS_LBA, header) && !memcmp(header, "OSFILES2", 8)) {
        on_disk = true;
        fresh = !header[8];
        memcpy(&settings, header + 16, sizeof settings);
        settings.link_name[15] = 0;
        for (int s = 0; s < 8 && on_disk; s++) on_disk = disk_read(FS_LBA + 1 + s, &files[s * 8]);
        for (int i = 0; i < MAX_FILES && on_disk; i++) {
            if (!files[i].used) continue;
            files[i].name[MAX_NAME - 1] = 0;            /* never trust a disk */
            if (files[i].size > MAX_FILE_SIZE) files[i].size = MAX_FILE_SIZE;
            if (!files[i].size) continue;
            contents[i] = kmalloc((files[i].size + 511) & ~511UL);
            if (!contents[i]) panic("Not enough memory to load your files");
            for (u32 s = 0; s * 512 < files[i].size && on_disk; s++)
                on_disk = disk_read(FS_LBA + 9 + i * SECTORS_PER_FILE + s, contents[i] + s * 512);
        }
    }
    if (!fresh) return;
    const char *err = fs_write("welcome.txt", welcome, sizeof welcome - 1);
    if (on_disk && !err) { header[8] = 1; settings_save(); }
}
