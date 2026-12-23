"""Make a disk image, or update one. Files saved in the image are kept.
Usage: mkfs.py IMAGE [--boot BOOT.BIN --kernel KERNEL.BIN --efi BOOTX64.EFI] [FILE ...]
FILE can be a driver, a program, or anything else you want on the disk.

  sector 0        boot.asm for older PCs, and the partition table
  sectors 1-      the rest of boot.asm, then the kernel
  sector 2048-    our own file system (see kernel/fs.c)
  sector 8192-    a small FAT32 partition, the only kind that UEFI can read,
                  holding EFI/BOOT/BOOTX64.EFI for modern PCs
  sector 81920-   big files, each in one piece"""
import argparse, os, struct

HEADER, DIRECTORY, CONTENTS, SECTORS, FILES = 2048, 2049, 2057, 64, 64      # as in kernel/fs.c
KERNEL = 8                                                                  # as in boot.asm
EFI_START, CLUSTERS, FAT_SECTORS, RESERVED = 8192, 66000, 516, 32           # under 65,525 clusters it is not FAT32
EFI_SIZE = RESERVED + 2 * FAT_SECTORS + CLUSTERS
BIG, END = 81920, 524288                                                    # up to 256 MB in all

def fat_partition(program):
    """A FAT32 partition with just \\EFI\\BOOT\\BOOTX64.EFI in it, up to its last used byte."""
    n = (len(program) + 511) // 512
    assert n + 5 < CLUSTERS
    boot = struct.pack('<3s8sHBHBHHBHHHII', b'\xEB\x58\x90', b'CHIRAL  ', 512, 1, RESERVED, 2, 0, 0, 0xF8, 0, 63, 255, EFI_START, EFI_SIZE)
    boot += struct.pack('<IHHIHH12xBBBI11s8s', FAT_SECTORS, 0, 0, 2, 1, 6, 0x80, 0, 0x29, 0x4C524843, b'NO NAME    ', b'FAT32   ')
    boot = boot.ljust(510, b'\0') + b'\x55\xAA'
    info = struct.pack('<I480xIII12xI', 0x41615252, 0x61417272, CLUSTERS - 3 - n, 5 + n, 0xAA550000)
    start = bytearray(RESERVED * 512)
    for at in 0, 6: start[at * 512:at * 512 + 1024] = boot + info
    end = 0x0FFFFFFF
    fat = [0x0FFFFFF8, end, end, end, end] + [5 + i + 1 for i in range(n - 1)] + [end]
    fat = struct.pack(f'<{len(fat)}I', *fat).ljust(FAT_SECTORS * 512, b'\0')
    def entry(name, kind, cluster, size=0):
        return struct.pack('<11sB8xHHHHI', name, kind, cluster >> 16, 0, 0x5D97, cluster & 0xFFFF, size)
    def folder(*entries): return b''.join(entries).ljust(512, b'\0')
    return bytes(start) + fat * 2 + folder(entry(b'EFI        ', 16, 3)) + \
        folder(entry(b'.          ', 16, 3), entry(b'..         ', 16, 0), entry(b'BOOT       ', 16, 4)) + \
        folder(entry(b'.          ', 16, 4), entry(b'..         ', 16, 3), entry(b'BOOTX64 EFI', 32, 5, len(program))) + program

a = argparse.ArgumentParser()
a.add_argument('image'); a.add_argument('drivers', nargs='*')
for name in 'boot', 'kernel', 'efi': a.add_argument('--' + name)
a = a.parse_args()
read = lambda path: open(path, 'rb').read()
if not os.path.exists(a.image): open(a.image, 'wb').close()
size = END * 512
if os.path.getsize(a.image) < size: os.truncate(a.image, size)
with open(a.image, 'r+b') as f:
    def put(sector, data): f.seek(sector * 512); f.write(data)
    if a.boot:
        boot, kernel = bytearray(read(a.boot)), read(a.kernel)
        assert len(boot) == KERNEL * 512 and KERNEL * 512 + len(kernel) <= HEADER * 512
        assert not any(boot[440:510]), 'boot.asm leaves no room for the partition table'
        part = lambda active, kind, start, count: struct.pack('<B3sB3sII', active, b'\xFE\xFF\xFF', kind, b'\xFE\xFF\xFF', start, count)
        boot[446:494] = part(0x80, 0x7F, HEADER, EFI_START - HEADER) + part(0, 0xEF, EFI_START, EFI_SIZE) + part(0, 0x7F, BIG, END - BIG)
        boot[440:444] = b'CHRL'
        put(0, boot); put(KERNEL, kernel); put(EFI_START, fat_partition(read(a.efi)))
    f.seek(HEADER * 512)
    if f.read(8) != b'OSFILES2': put(HEADER, b'OSFILES2'.ljust(9 * 512, b'\0'))
    put(HEADER, b''); f.seek(HEADER * 512 + 504); f.write(struct.pack('<I', max(END, os.path.getsize(a.image) // 512)))
    f.seek(DIRECTORY * 512)
    entries = [bytearray(f.read(64)) for _ in range(FILES)]
    for path in a.drivers:
        name, data = os.path.basename(path).encode(), read(path)
        assert len(name) < 32, path
        used = [i for i, e in enumerate(entries) if e[36]]
        same = [i for i in used if entries[i][:32].rstrip(b'\0') == name]
        # New drivers go at the end, out of the way of the person's own files.
        slot = same[0] if same else max(i for i in range(FILES) if i not in used)
        entries[slot] = bytearray(64)
        first, need = 0, (len(data) + 511) // 512
        if len(data) > SECTORS * 512:           # the first gap that fits
            first = BIG
            for at, count in sorted((struct.unpack_from('<I', e, 40)[0], (struct.unpack_from('<I', e, 32)[0] + 511) // 512) for e in entries if e[36]):
                if at and at < first + need: first = max(first, (at + count + 7) // 8 * 8)
            assert first + need <= END, 'the disk is full'
        entries[slot] = bytearray(struct.pack('<32sIII20x', name, len(data), 1, first))
        put(first or CONTENTS + slot * SECTORS, data.ljust(need * 512, b'\0'))
    put(DIRECTORY, b''.join(entries))
