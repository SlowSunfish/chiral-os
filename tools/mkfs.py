"""Make a disk image with an empty Chiral file system, or update one.
Usage: mkfs.py IMAGE [DRIVER.drv ...]   Files already in the image are kept."""
import os, struct, sys

HEADER, DIRECTORY, CONTENTS, SECTORS, FILES = 2048, 2049, 2057, 64, 64      # as in kernel/fs.c
image, drivers = sys.argv[1], sys.argv[2:]
if not os.path.exists(image):
    with open(image, 'wb') as f: f.truncate(4 << 20)
with open(image, 'r+b') as f:
    f.seek(HEADER * 512)
    if f.read(8) != b'OSFILES2':
        f.seek(HEADER * 512); f.write(b'OSFILES2'.ljust(9 * 512, b'\0'))
    f.seek(DIRECTORY * 512)
    entries = [bytearray(f.read(64)) for _ in range(FILES)]
    for path in drivers:
        name, data = os.path.basename(path).encode(), open(path, 'rb').read()
        assert len(name) < 32 and len(data) <= SECTORS * 512, path
        used = [i for i, e in enumerate(entries) if e[36]]
        same = [i for i in used if entries[i][:32].rstrip(b'\0') == name]
        # New drivers go at the end, out of the way of the person's own files.
        slot = same[0] if same else max(i for i in range(FILES) if i not in used)
        entries[slot] = bytearray(struct.pack('<32sII24x', name, len(data), 1))
        f.seek((CONTENTS + slot * SECTORS) * 512); f.write(data.ljust((len(data) + 511) // 512 * 512, b'\0'))
    f.seek(DIRECTORY * 512); f.write(b''.join(entries))
