"""Turn the Inter font into small pictures of letters, 16 shades each. Only needed to change the font.
Usage: uifont.py Inter-Regular.otf Inter-SemiBold.otf LICENSE > desktop/ui_font.c   (needs Pillow)"""
import sys
from PIL import Image, ImageDraw, ImageFont
regular, bold, license = sys.argv[1:4]
print('/* The desktop\'s letters: the Inter font by Rasmus Andersson, https://rsms.me/inter\n * (made into C by tools/uifont.py). It is under this license:\n *')
print(' * ' + open(license).read().strip().replace('*/', '* /').replace('\n', '\n * ') + '\n */\n#include "ui.h"\n')
names = []
for scale in 1, 2:
    for name, path, size in ('small', regular, 12), ('body', regular, 14), ('bold', bold, 14), ('title', bold, 20):
        f = ImageFont.truetype(path, size * scale)
        up, down = f.getmetrics()
        data, glyphs = [], []
        for c in range(32, 127):
            x0, y0, x1, y1 = f.getbbox(chr(c), anchor='ls')
            x0 -= 1; x1 += 1
            w, h = (x1 - x0, y1 - y0) if chr(c) != ' ' else (0, 0)
            glyphs.append((len(data), w, h, x0, y0, round(f.getlength(chr(c)) * 16)))
            if not w or not h: continue
            im = Image.new('L', (w, h)); ImageDraw.Draw(im).text((-x0, -y0), chr(c), 255, f, anchor='ls')
            px = [(v + 8) // 17 for v in im.tobytes()]
            if len(px) % 2: px.append(0)
            data += [a << 4 | b for a, b in zip(px[::2], px[1::2])]
        n = f'{name}{scale}'; names.append((n, size * scale, up, down))
        print(f'static const u8 {n}_data[] = {{' + ','.join(map(str, data)) + '};')
        print(f'static const struct glyph {n}_glyphs[95] = {{' + ','.join('{%d,%d,%d,%d,%d,%d}' % g for g in glyphs) + '};')
print('const struct font fonts[2][4] = {')
for s in 0, 1: print('    { ' + ', '.join(f'{{ {n}_data, {n}_glyphs, {up}, {down} }}' for n, _, up, down in names[s * 4:s * 4 + 4]) + ' },')
print('};')
