"""JavaScriptCore, the JavaScript engine inside WebKit, as an ordinary program in Chiral.
Needs the library itself: on Ubuntu, sudo apt install libjavascriptcoregtk-4.1-0. Without it, nothing is tested."""
import glob, re, subprocess, sys, time
from vm import *
os.chdir(ROOT)
LIB = '/usr/lib/x86_64-linux-gnu/libjavascriptcoregtk-4.1.so.0'
if not os.path.exists(LIB): print('Skipped: JavaScriptCore is not on this computer.'); sys.exit()
D = 'build/programs/js'; os.makedirs(D, exist_ok=True)
subprocess.run(['gcc', '-O1', '-w', '-s', 'tests/programs/js.c', '-o', f'{D}/js', LIB, '-Wl,--allow-shlib-undefined'], check=True)
files = [f'{D}/js', 'tests/programs/demo.js']
for name, path in re.findall(r'(\S+)(?: => (\S+))? \(0x', subprocess.run(['ldd', f'{D}/js'], capture_output=True, text=True).stdout):
    path = path or name
    if path.startswith('/'): files.append(f'{D}/{os.path.basename(name)}'); shutil.copy(os.path.realpath(path), files[-1])
vm = start('x86_64', pc_disk('js.img', *files), memory=256)
try:
    def go(line, want, seconds=90):
        vm.run('clear', 'chiral>'); time.sleep(.1); vm.poke('test_keys_to_shell', 1); vm.type(line + '\n')
        end = time.time() + seconds
        while True:
            out = '\n'.join(vm.screen()); out = out[out.rfind('> ' + line[:20]):]
            if re.search(want, out): return out
            if time.time() > end or re.search(r'js: |run: ', out): raise AssertionError(out)
            time.sleep(.1)
    go('run js -e 6*7', r'\n42 *\n'); check('JavaScript: 6*7')
    out = go('run js demo.js', r'\ndone'); check('classes, big numbers, generators, 300,000 objects', all(w in out for w in ('right-handed limonene', '"regex":"os chiral"', 'loop: 999718', 'objects: 1988890', 'caught: null')), out)
    go('run -m 30 js demo.js', r'\ndone'); check('all of that in 30 MB of memory')
    go('run -m 12 js -e 6*7', r'\n42 *\n'); check('and 6*7 in 12 MB')
finally: vm.quit()
print(f'All {count()} checks passed.')
