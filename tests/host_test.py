"""The parts that read what strangers send, on this computer, with every memory mistake caught."""
import os, struct, subprocess, zlib
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); os.chdir(ROOT); os.makedirs('build/host', exist_ok=True)
cc = ['gcc', '-std=gnu11', '-g', '-O1', '-w', '-fsanitize=address,undefined', '-fno-sanitize=alignment,shift', '-fno-builtin', '-DON_THIS_COMPUTER']
def run(*a): r = subprocess.run(a, capture_output=True, text=True, timeout=600); assert not r.returncode, (r.stdout + r.stderr)[-3000:]; return r.stdout.strip()
PAGES = {'plain': '<!DOCTYPE html><title>T &mdash; t</title><style>.gone{display:none} footer{display:none} h2{color:#123;background:#fff}</style><nav><ul><li><a href=/a>One</a><li><a href=/b>Two</a><li><a href=/c>Three</a><li><a href=/d>Four</a></ul></nav><h1 id=top>Title</h1><p class=gone>HIDDEN<p>Some <b>bold</b> <i>text</i> &amp; more&hellip;<div>Shown</div><footer>Bottom</footer><img src=a.png width=300 height=9><blockquote><pre>a\n  b</pre></blockquote><ol start=3><li>x<li>y</ol>',
    'tables': '<table><tr><td>side<td><table><tr>' + '<td>cell' * 5 + '</table>' + '<p>Many words here. ' * 90 + '</table><table><tr><th colspan=3>h<tr><td>1<td>2<td>3</table>',
    'forms': '<form action="/s?x=1"><input name=q placeholder=p><input type=checkbox checked><textarea name=t>abc</textarea><select><option>1</select><button>Go</button></form><iframe src=//x.test/></iframe><video src=v>',
    'deep': '<div style="background:#eee">' * 120 + '<img src=x.png width=500>word' + '</div>' * 60}
names = []
for n, text in PAGES.items(): names.append(f'build/host/{n}.html'); open(names[-1], 'w').write(text)
run(*cc, 'tests/host/pages.c', 'desktop/ui_page.c', 'desktop/ui_picture.c', 'net/fetch.c', '-o', 'build/host/pages')
print('  pass  web pages:', run('build/host/pages', 'fuzz', '1500', *names))
out = run('build/host/pages', names[0], '800'); assert 'needs engine: 0' in out and ' 4 links' in out, out
rows = b''.join(b'\0' + bytes((x * y + c) & 255 for x in range(60) for c in range(3)) for y in range(50))
part = lambda k, d: struct.pack('>I', len(d)) + k + d + struct.pack('>I', zlib.crc32(k + d))
open('build/host/a.png', 'wb').write(b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>IIBBBBB', 60, 50, 8, 2, 0, 0, 0)) + part(b'IDAT', zlib.compress(rows)) + part(b'IEND', b''))
pictures = ['build/host/a.png']
try:                                        # with Pillow there is more to try
    from PIL import Image
    im = Image.open(pictures[0])
    for n, more in ('b.jpg', {}), ('c.jpg', {'progressive': True}), ('d.gif', {}): im.save('build/host/' + n, **more); pictures.append('build/host/' + n)
except ImportError: pass
run(*cc, 'tests/host/pictures.c', 'desktop/ui_picture.c', '-o', 'build/host/pictures')
run('build/host/pictures', 'fuzz', '1500', *pictures); print(f'  pass  1500 damaged copies of each of {len(pictures)} pictures')
