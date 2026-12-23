"""Turn a Spleen font (BDF) into C. Only needed to change the font.
Usage: font.py spleen-8x16.bdf spleen-16x32.bdf > kernel/font.c"""
import re, sys
print('''/* The letters. This is the Spleen font, the one part of Chiral OS that was not
 * made for it: https://github.com/fcambus/spleen (made into C by tools/font.py)
 *''')
print(' * ' + open(sys.argv[1].rsplit('/', 1)[0] + '/LICENSE').read().strip().replace('\n', '\n * ').replace(' * \n', ' *\n') + '\n */')
print('#include "gfx.h"\n')
for path, name, type_ in (sys.argv[1], 'font_small[95][16]', 'u8'), (sys.argv[2], 'font_large[95][32]', 'u16'):
    glyphs = {int(m[1]): m[2].split() for m in re.finditer(r'ENCODING (\d+)\n.*?BITMAP\n(.*?)ENDCHAR', open(path).read(), re.S)}
    print(f'const {type_} {name} = {{')
    for c in range(32, 127): print('    {' + ','.join('0x' + row.lower() for row in glyphs[c]) + '},')
    print('};')
