/* A tiny file system: 64 files of up to 4 KB, each with a fixed place on disk.
 *
 *   sector 2048        header: "OSFILES1", then 1 once it has been set up
 *   sectors 2049-2056  directory: 64 entries of 64 bytes
 *   sectors 2057-      file contents, 8 sectors for each entry
 *
 * SAFETY: we write only to a disk that already has our header (the Makefile
 * puts it there). On any other disk, files live in memory only, so booting
 * this on a real computer cannot overwrite someone's drive. */
#include "kernel.h"

#define FS_LBA 2048
#define SECTORS_PER_FILE (MAX_FILE_SIZE / 512)
struct file files[MAX_FILES];
static u8 *contents[MAX_FILES];                 /* whole sectors; NULL if empty or unused */
static u8 sector[512];
static bool on_disk;

bool fs_on_disk(void) { return on_disk; }
const u8 *fs_data(const struct file *f) { return contents[f - files]; }

struct file *fs_find(const char *name) {
    for (int i = 0; i < MAX_FILES; i++)
        if (files[i].used && !strcmp(files[i].name, name)) return &files[i];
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

const char *fs_write(const char *name, const void *data, size_t size) {
    if (!*name) return "a file needs a name";
    if (strlen(name) >= MAX_NAME) return "that name is too long (31 characters at most)";
    if (size > MAX_FILE_SIZE) return "too big (4096 bytes at most)";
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
const char *fs_remove(const char *name) {
    struct file *f = fs_find(name);
    if (!f) return "no such file";
    int i = (int)(f - files);
    memset(f, 0, sizeof *f);
    kfree(contents[i]);
    contents[i] = NULL;
    return save(i) ? NULL : "the disk did not accept the write";
}

void fs_init(void) {
    static const char welcome[] =
        "Welcome to " OS_NAME "!\n\n"
        "Every line of code this machine is running is in your project folder.\n"
        "Try: edit notes.txt, then restart. Your file will still be here.\n";
    bool fresh = true;
    if (disk_read(FS_LBA, sector) && !memcmp(sector, "OSFILES1", 8)) {
        on_disk = true;
        fresh = !sector[8];
        for (int s = 0; s < 8 && on_disk && !fresh; s++) on_disk = disk_read(FS_LBA + 1 + s, &files[s * 8]);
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
    if (on_disk && !err) { sector[8] = 1; disk_write(FS_LBA, sector); }
}
