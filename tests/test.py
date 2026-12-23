"""Boots Chiral OS in QEMU as a PC and as an ARM computer, presses real keys, and
reads the screen. Usage: python3 tests/test.py [folder for screenshots]"""
import os, re, shutil, socket, subprocess, sys, tempfile, threading, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHOTS = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else None
# THE LIMITS. A change that breaks one of these is too heavy.
MAX_MEMORY_KB = 64 * 1024
MAX_BOOT_SECONDS = 3

TMP = tempfile.mkdtemp()
NAMES = {' ': 'spc', '\n': 'ret', '.': 'dot', ',': 'comma', '-': 'minus', '/': 'slash', '=': 'equal',
         ';': 'semicolon', "'": 'apostrophe', '*': 'shift-8', '(': 'shift-9', ')': 'shift-0',
         '+': 'shift-equal', '%': 'shift-5', '!': 'shift-1', '\t': 'tab', '\b': 'backspace'}

ESCAPES = {'up': '\x1b[A', 'down': '\x1b[B', 'right': '\x1b[C', 'left': '\x1b[D', 'home': '\x1b[H', 'spc': ' ', 'ret': '\r',
           'ctrl-s': '\x13', 'ctrl-q': '\x11'}

def symbol(arch, name):
    out = subprocess.run(['nm', os.path.join(ROOT, 'build', arch, 'kernel.elf')], capture_output=True, text=True).stdout
    return int(re.search(r'([0-9a-f]+) \w ' + name + '\n', out).group(1), 16)

class VM:
    def __init__(self, arch, image=None, memory=128):
        self.arch, self.cells = arch, symbol(arch, 'screen_cells')
        mon, ser = os.path.join(TMP, 'mon'), os.path.join(TMP, 'ser')
        for f in (mon, ser):
            if os.path.exists(f): os.remove(f)
        if arch == 'x86_64':
            args = ['qemu-system-x86_64', '-drive', f'format=raw,file={image}', '-serial', 'null']
        else:
            args = ['qemu-system-aarch64', '-M', 'virt,gic-version=2', '-cpu', 'cortex-a72', '-kernel', os.path.join(ROOT, 'chiralos-arm.elf'),
                    '-serial', f'unix:{ser},server,nowait']
        self.started = time.time()
        self.p = subprocess.Popen(args + ['-m', str(memory), '-display', 'none', '-monitor', f'unix:{mon},server,nowait'])
        self.s = self.connect(mon)
        self.reply()
        self.output = b''
        if arch == 'arm64':
            self.serial = self.connect(ser)
            threading.Thread(target=self.collect, daemon=True).start()
    def connect(self, path):
        for _ in range(200):
            s = socket.socket(socket.AF_UNIX)
            try: s.connect(path); return s
            except OSError: time.sleep(.02)
        raise AssertionError('QEMU did not start')
    def collect(self):
        while True:
            try: got = self.serial.recv(65536)
            except OSError: return
            if not got: return
            self.output += got
    def reply(self):
        d = b''
        while not d.endswith(b'(qemu) '):
            got = self.s.recv(65536)
            if not got: break
            d += got
        return d.decode(errors='replace')
    def cmd(self, c): self.s.sendall(c.encode() + b'\n'); return self.reply()
    def key(self, *names):
        for n in names:
            if self.arch == 'x86_64': self.cmd(f'sendkey {n} 20'); time.sleep(.045)
            else: self.serial.sendall(ESCAPES[n].encode()); time.sleep(.02)
    def type(self, text):
        if self.arch == 'x86_64': self.key(*[NAMES.get(c) or ('shift-' + c.lower() if c.isupper() else c) for c in text])
        else:
            for c in text: self.serial.sendall({'\n': b'\r', '\b': b'\x7f'}.get(c, c.encode())); time.sleep(.012)
    def screen(self):
        f = os.path.join(TMP, 'vga')
        self.cmd(f'pmemsave {self.cells} 4000 "{f}"')
        d = open(f, 'rb').read()[::2].decode('cp437')
        return [d[i * 80:i * 80 + 80].rstrip() for i in range(25)]
    def wait(self, text, seconds=10):
        end = time.time() + seconds
        while time.time() < end:
            s = '\n'.join(self.screen())
            if text in s: return s
            time.sleep(.05)
        raise AssertionError(f'never saw {text!r}. The screen was:\n' + '\n'.join(self.screen()))
    def run(self, line, expect):
        self.type('clear\n'); time.sleep(.1)
        self.type(line + '\n')
        return self.wait(expect)
    def shot(self, name):
        if SHOTS and self.arch == 'x86_64': self.cmd(f'screendump "{SHOTS}/{name}.ppm"')
    def quit(self):
        self.p.kill(); self.p.wait(); self.s.close()

passed = 0
def check(name, ok=True, detail=''):
    global passed
    if not ok: raise AssertionError(f'{name}: {detail}')
    passed += 1
    print('  pass ', name, flush=True)

def start(arch, image, memory=128):
    vm = VM(arch, image, memory)
    vm.wait('Type help', 20)
    vm.boot_time = time.time() - vm.started
    return vm

def test(arch):
    print('\n' + ('PC (x86_64)' if arch == 'x86_64' else 'ARM (arm64)'))
    disk = arch == 'x86_64'
    where_files = 'saved on disk' if disk else 'in memory only'
    image = None
    if disk:                                    # an empty file system, whatever is in the real image
        image = os.path.join(TMP, 'test.img')
        shutil.copy(os.path.join(ROOT, 'chiralos-pc.img'), image)
        with open(image, 'r+b') as f: f.seek(2048 * 512); f.write(b'OSFILES1' + bytes(504 + 8 * 512))
    global vm
    vm = start(arch, image)
    check(f'starts in {vm.boot_time:.1f} s (limit {MAX_BOOT_SECONDS} s)', vm.boot_time < MAX_BOOT_SECONDS)
    time.sleep(.6); vm.shot('boot')
    used = int(re.search(r'using (\d+) KB', vm.run('mem', 'heap')).group(1))
    check(f'uses {used} KB of memory (limit {MAX_MEMORY_KB} KB)', used < MAX_MEMORY_KB)
    s = vm.run('help', 'write FILE'); vm.shot('help'); check('help fits on one screen', 'logo and CPU' in s, s)
    for expr, want in [('2*(3+4)', '14'), ('7-10', '-3'), ('17%5+100/8', '14'), ('-(2+3)*4', '-20'), ('1/0', 'divide by zero'), ('2+', 'expected a number')]:
        s = vm.run('calc ' + expr, want); check('calc ' + expr)
    check('capitals', 'Hello, World!' in vm.run('echo Hello, World!', '\nHello, World!'))
    check('unknown command', 'unknown command' in vm.run('nope', 'unknown command'))
    vm.type('clear\n'); vm.type('cal\t6*7x\b\n'); vm.wait('\n42'); check('tab completion and backspace')
    vm.type('clear\n'); vm.key('up', 'up', 'ret'); vm.wait('\n42'); check('history')

    s = vm.run('ls', where_files); check('ls', 'welcome.txt' in s, s)
    vm.run('write a.txt first file', 'chiral>'); vm.run('cat a.txt', '\nfirst file'); check('write and cat')
    vm.run('cat missing', 'no such file'); check('missing file')
    vm.type('clear\n'); vm.type('edit notes.txt\n'); vm.wait('(new file)')
    vm.type('hello\nwrld\n'); vm.key('up', 'right'); vm.type('o'); vm.key('home'); vm.type('big '); vm.key('ctrl-s')
    vm.wait('Saved'); vm.shot('edit')
    vm.type('zzz'); vm.key('ctrl-q'); vm.wait('Not saved'); vm.key('ctrl-q'); time.sleep(.2)
    s = vm.run('cat notes.txt', 'big world'); check('editor saves, and discards when told to', 'hello' in s and 'zzz' not in s, s)
    vm.type('edit big\n'); vm.wait('(new file)'); vm.type('\n' * 40 + 'end'); vm.wait('end'); vm.key(*['up'] * 40); vm.key('ctrl-s', 'ctrl-q')
    time.sleep(.2); check('editor scrolls', '43  big' in vm.run('ls', where_files))
    vm.run('rm a.txt', 'chiral>'); check('rm', 'a.txt' not in vm.run('ls', where_files).split('ls\n')[1])

    def used(): return re.findall(r'(\d+) (?:KB|bytes)', vm.run('mem', 'in use'))
    before = used()
    vm.type('clear\n')
    for _ in range(3): vm.type('spin\n'); time.sleep(.1)
    s = vm.run('ps', 'spinner'); vm.shot('tasks'); check('three background tasks', s.count('spinner') == 3, s)
    a = vm.screen()[0]; time.sleep(.15); b = vm.screen()[0]; check('they run while the shell waits', a[45:56] != b[45:56], a + b)
    for i in re.findall(r'(\d+)  spinner', s): vm.run('kill ' + i, 'Stopped task ' + i)
    check('kill'); time.sleep(.3)
    after = used(); check('memory is given back', before == after, f'{before} {after}')
    vm.run('kill 1', 'the system needs that one'); check('cannot kill the system')
    vm.type('clear\n')
    for i in range(16): vm.type('spin\n')
    vm.wait('too many tasks'); check('task limit is handled')
    for i in re.findall(r'(\d+)  spinner', vm.run('ps', 'spinner')): vm.run('kill ' + i, 'Stopped task ' + i)
    time.sleep(1); check('killed tasks leave no mess', not vm.screen()[0][45:56].strip(), vm.screen()[0])
    vm.run('spin', 'Started')

    vm.type('snake\n'); vm.wait('Score 0'); time.sleep(.5); vm.key('up'); time.sleep(.3); vm.shot('snake')
    vm.wait('GAME OVER', 20); time.sleep(.7); vm.key('spc'); vm.wait('you scored'); check('snake plays and ends')
    clock = vm.run('date', '20'); check('date', re.search(r'\n20\d\d-\d\d-\d\d \d\d:\d\d:\d\d', clock), clock)
    vm.run('uptime', 'up 0 h'); check('uptime')
    vm.type('clear\n' + 'help\n' * 4); time.sleep(.6); check('scrolling keeps the status bar', 'tasks' in vm.screen()[0])

    vm.run('kill ' + re.search(r'(\d+)  spinner', vm.run('ps', 'spinner')).group(1), 'Stopped')
    vm.run('bar off', 'chiral>'); time.sleep(.7); s = vm.run('ps', 'idle')
    check('bar off: nothing left in the background', 'status bar' not in s and not vm.screen()[0], s); vm.run('bar on', 'KB used'); check('bar on')

    vm.type('reboot\n'); time.sleep(1); vm.wait('Type help', 20); check('reboot')
    if disk: vm.run('cat notes.txt', 'big world'); check('files survive a restart')
    vm.type('crash null\n'); vm.wait('Restart the computer'); vm.wait('Page fault'); vm.shot('crash'); check('null pointer is caught')
    pc = re.search(r'kernel.elf 0x([0-9a-f]+)', '\n'.join(vm.screen())).group(1)
    tool = '' if arch == 'x86_64' else 'aarch64-linux-gnu-'
    where = subprocess.run([tool + 'addr2line', '-e', os.path.join(ROOT, 'build', arch, 'kernel.elf'), pc], capture_output=True, text=True).stdout
    check('crash address leads to the source line', 'shell.c' in where, where)
    vm.quit(); vm = start(arch, image)
    vm.type('crash illegal\n'); vm.wait('Invalid instruction'); check('invalid instruction is caught')
    vm.quit(); vm = start(arch, image)
    vm.type('shutdown\n'); vm.p.wait(10); check('shutdown turns the machine off')
    if disk:
        # A disk without our header must never be written to.
        other = os.path.join(TMP, 'other.img'); shutil.copy(image, other)
        with open(other, 'r+b') as f: f.seek(2048 * 512); f.write(b'PRECIOUS' * 64)
        precious = open(other, 'rb').read()
        vm = start(arch, other); vm.run('write x y', 'chiral>'); vm.run('ls', 'in memory only'); vm.quit()
        check("someone else's disk is left alone", open(other, 'rb').read() == precious)
    for mb in 8, 3000:
        vm = start(arch, image, mb); vm.run('calc 6*7', '\n42'); vm.quit(); check(f'works with {mb} MB of memory')

vm = None
try:
    for arch in 'x86_64', 'arm64': test(arch)
    print(f'\nAll {passed} checks passed.')
finally:
    if vm: vm.quit()
    shutil.rmtree(TMP)
