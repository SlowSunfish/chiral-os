"""Starts Chiral OS in QEMU, presses real keys, and reads the screen."""
import os, re, shutil, socket, struct, subprocess, sys, tempfile, threading, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHOTS = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else None
TMP = tempfile.mkdtemp()
NAMES = {' ': 'spc', '\n': 'ret', '.': 'dot', ',': 'comma', '-': 'minus', '/': 'slash', '=': 'equal',
         ';': 'semicolon', "'": 'apostrophe', '*': 'shift-8', '(': 'shift-9', ')': 'shift-0',
         '+': 'shift-equal', '%': 'shift-5', '@': 'shift-2', '!': 'shift-1', '\t': 'tab', '\b': 'backspace',
         ':': 'shift-semicolon', '?': 'shift-slash', '&': 'shift-7', '#': 'shift-3', '$': 'shift-4', '^': 'shift-6', '_': 'shift-minus',
         '~': 'shift-grave_accent', '`': 'grave_accent', '"': 'shift-apostrophe', '<': 'shift-comma', '>': 'shift-dot', '|': 'shift-backslash',
         '\\': 'backslash', '[': 'bracket_left', ']': 'bracket_right', '{': 'shift-bracket_left', '}': 'shift-bracket_right'}

ESCAPES = {'up': '\x1b[A', 'down': '\x1b[B', 'right': '\x1b[C', 'left': '\x1b[D', 'home': '\x1b[H', 'spc': ' ', 'ret': '\r',
           'ctrl-s': '\x13', 'ctrl-q': '\x11', 'ctrl-c': '\x03', 'ctrl-v': '\x16'}

def symbol(arch, name):
    out = subprocess.run(['nm', os.path.join(ROOT, 'build', arch, 'kernel.elf')], capture_output=True, text=True).stdout
    return int(re.search(r'([0-9a-f]+) \w ' + name + '\n', out).group(1), 16)

class VM:
    def __init__(self, arch, image=None, memory=128, cable=None, mac=1, rng=False, direct=None, extra=()):
        self.height = 768 if arch == 'x86_64' else 800
        self.arch, self.cells = arch, symbol(arch, 'screen_cells')
        self.dir = tempfile.mkdtemp(dir=TMP)
        mon, ser = os.path.join(self.dir, 'mon'), os.path.join(self.dir, 'ser')
        if arch == 'x86_64':
            args = ['qemu-system-x86_64', '-drive', f'format=raw,file={image}', '-serial', 'null']
        else:
            args = ['qemu-system-aarch64', '-M', 'virt,gic-version=2', '-cpu', 'cortex-a72', '-kernel', os.path.join(ROOT, 'chiralos-arm.elf'),
                    '-serial', f'unix:{ser},server,nowait']
            if image: args += ['-drive', f'if=none,id=disk,format=raw,file={image}', '-device', 'virtio-blk-device,drive=disk']
        bus = 'pci' if arch == 'x86_64' else 'device'
        if rng: args += ['-device', 'virtio-rng-' + bus]
        if cable or direct: args += ['-netdev', 'socket,id=n,' + (direct or f'connect=127.0.0.1:{cable}'), '-device', f'virtio-net-{bus},netdev=n,mac=52:54:00:00:00:{mac:02x}']
        else: args += ['-nic', 'none']
        self.started = time.time()
        self.p = subprocess.Popen(args + [*extra] + ['-m', str(memory), '-display', 'none', '-monitor', f'unix:{mon},server,nowait', '-qmp', f'unix:{mon}2,server,nowait'])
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
        f = os.path.join(self.dir, 'vga')
        self.cmd(f'pmemsave {self.cells} 4000 "{f}"')
        d = open(f, 'rb').read()[::2].decode('cp437')
        return [d[i * 80:i * 80 + 80].rstrip() for i in range(25)]
    def number(self, name):               # read a variable inside the kernel
        m = re.search(r': 0x([0-9a-f]+)', self.cmd(f'xp /1wx {symbol(self.arch, name)}')); return int(m[1], 16)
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
        if SHOTS: self.cmd(f'screendump "{SHOTS}/{name}.ppm"')
    def settle(self):
        last = None
        while (now := (self.number('mouse_x'), self.number('mouse_y'))) != last: last = now; time.sleep(.08)
        return now
    def point(self, x, y):                  # a mouse can only say how far it moved
        at = self.settle()
        for _ in range(8):
            if at == (x, y): break
            for i in range(steps := max(abs(x - at[0]), abs(y - at[1])) // 100 + 1):
                part = lambda d: d * (i + 1) // steps - d * i // steps
                self.cmd(f'mouse_move {part(x - at[0])} {part(y - at[1])}'); time.sleep(.02)
            at = self.settle()
        return at
    def place(self, x, y):                  # for a tablet: 0 to 1 across the screen
        import json
        s = self.connect(os.path.join(self.dir, 'mon2')); s.recv(9999)
        event = lambda axis, v: {'type': 'abs', 'data': {'axis': axis, 'value': int(v * 32768)}}
        for m in {'execute': 'qmp_capabilities'}, {'execute': 'input-send-event', 'arguments': {'events': [event('x', x), event('y', y)]}}:
            s.sendall(json.dumps(m).encode() + b'\n'); assert b'return' in s.recv(9999)
        s.close()
    def button(self, which): self.cmd(f'mouse_button {int(which)}'); time.sleep(.12)
    def click(self, x, y, which=1): self.point(x, y); self.button(which); self.button(0); time.sleep(.15)
    def windows(self):                      # name -> x, y, w, h, open, minimized, on top, tile, desktop, snapped; from struct window in desktop/ui.h
        out = subprocess.run(['nm', '-S', os.path.join(ROOT, 'build', self.arch, 'kernel.elf')], capture_output=True, text=True).stdout
        at, size = re.search(r'(\w+) (\w+) \w windows\n', out).groups(); size = int(size, 16)
        f = os.path.join(self.dir, 'win')
        self.cmd(f'memsave 0x{at} {size} "{f}"')
        d = open(f, 'rb').read(); names = 'Welcome', 'Files', 'Notes', 'Terminal', 'Monitor', 'Settings', 'Trash', 'Browser'; each = size // len(names)
        return {n: struct.unpack_from('<4i', d, i * each + 12) + struct.unpack_from('<2?', d, i * each + 8) + struct.unpack_from('<2?i', d, i * each + 46) + struct.unpack_from('<?', d, i * each + 44) for i, n in enumerate(names)}
    def press(self, *keys):                 # on the real keyboard, not the serial port
        for k in keys: self.cmd('sendkey ' + k + ' 30'); time.sleep(.06)
    def dock(self, i):                      # the middle of an icon
        at = symbol(self.arch, 'dock_icon') + 16 * i
        x, y, w, h = [int(v, 16) for v in re.findall(r' 0x([0-9a-f]{8})', self.cmd(f'xp /4wx {at}'))]
        return x + w // 2, y + h // 2
    def rects(self, name, n):               # a list of struct rect
        v = [int(x, 16) for x in re.findall(r' 0x([0-9a-f]{8})', self.cmd(f'xp /{4 * n}wx {symbol(self.arch, name)}'))]
        return [tuple(v[i:i + 4]) for i in range(0, 4 * n, 4)]
    def poke(self, name, value):            # the emulator cannot write memory for us: use the debugger's door
        self.cmd('gdbserver unix:%s,server,nowait' % (self.dir + '/gdb'))
        s = self.connect(self.dir + '/gdb')
        def ask(t): s.sendall(b'$' + t.encode() + b'#%02x' % (sum(t.encode()) & 255)); time.sleep(.05); return s.recv(4096)
        ask(f'M{symbol(self.arch, name):x},1:{value:02x}'); s.sendall(b'+$c#63'); time.sleep(.05); s.close(); self.cmd('gdbserver none')
    def wait_quiet(self): time.sleep(.2)
    def run_hidden(self, line, expect):     # in the terminal's shell, whichever window is in front
        self.poke('test_keys_to_shell', 1)
        try: return self.run(line, expect)
        finally: self.poke('test_keys_to_shell', 0)
    def pixels(self):
        f = os.path.join(self.dir, 'shot')
        self.cmd(f'screendump "{f}"')
        d = open(f, 'rb').read(); head, w, h, rest = re.match(rb'(P6\s+(\d+)\s+(\d+)\s+255\s)()', d, re.S).groups()
        return int(w), int(h), d[len(head):]
    def quit(self):
        self.p.kill(); self.p.wait(); self.s.close()

passed = 0
def count(): return passed
def check(name, ok=True, detail=''):
    global passed
    if not ok: raise AssertionError(f'{name}: {detail}')
    passed += 1
    print('  pass ', name, flush=True)

def new_disk(name, *drivers):
    path = os.path.join(TMP, name)
    subprocess.run([sys.executable, os.path.join(ROOT, 'tools/mkfs.py'), path, *drivers], check=True)
    return path
def pc_disk(name, *drivers):            # the real image, with its files taken out
    path = os.path.join(TMP, name)
    shutil.copy(os.path.join(ROOT, 'chiralos-pc.img'), path)
    with open(path, 'r+b') as f: f.seek(2048 * 512); f.write(bytes(9 * 512))
    return new_disk(name, *drivers)

# The firmware of a modern PC, for QEMU
FIRMWARE = next((f for f in ('/usr/share/edk2/x64/OVMF_CODE.4m.fd', '/usr/share/OVMF/OVMF_CODE_4M.fd') if os.path.exists(f)), None)
def uefi():                             # with a fresh chip for the firmware's own settings
    chip = tempfile.mkstemp(dir=TMP)[1]
    shutil.copy(FIRMWARE.replace('CODE', 'VARS'), chip)
    return ['-drive', f'if=pflash,format=raw,readonly=on,file={FIRMWARE}', '-drive', f'if=pflash,format=raw,file={chip}']

def start(arch, image, memory=128, **more):
    vm = VM(arch, image, memory, **more)
    vm.wait('Type help', 20)
    vm.boot_time = time.time() - vm.started
    return vm

