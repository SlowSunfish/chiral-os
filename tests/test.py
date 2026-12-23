"""Checks everything except Link, on both kinds of computer.
Usage: python3 tests/test.py [folder for screenshots]"""
import random
from vm import *

# THE LIMITS. A change that breaks one of these is too heavy.
MAX_MEMORY_KB = 64 * 1024
MAX_BOOT_SECONDS = 3

def test(arch):
    print('\n' + ('PC (x86_64)' if arch == 'x86_64' else 'ARM (arm64)'))
    where_files = 'saved on disk'
    image = pc_disk('test.img') if arch == 'x86_64' else new_disk('arm.img')
    global vm
    vm = start(arch, image)
    check(f'starts in {vm.boot_time:.1f} s (limit {MAX_BOOT_SECONDS} s)', vm.boot_time < MAX_BOOT_SECONDS)
    time.sleep(.6); vm.shot('boot')
    used = int(re.search(r'using (\d+) KB', vm.run('mem', 'heap')).group(1))
    check(f'uses {used} KB of memory (limit {MAX_MEMORY_KB} KB)', used < MAX_MEMORY_KB)
    s = vm.run('help', 'press a key'); check('help fits on one screen', 'logo and CPU' in s, s); vm.key('spc'); vm.wait('write FILE'); check('help, second page')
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
    vm.type('edit clip.txt\n'); vm.wait('(new file)'); vm.type('twice\n'); vm.key('up', 'ctrl-c', 'ctrl-v', 'ctrl-s', 'ctrl-q')
    time.sleep(.2); check('copy and paste a line in the editor', 'twice\ntwice\n' in vm.run('cat clip.txt', 'twice'))
    s = vm.run('hardware', 'Clock'); check('hardware list', 'Disk' in s, s)
    check('link explains what to do first', vm.run('link on', 'first set a code'))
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
    for i in range(10): vm.type('spin\n')
    vm.wait('too many tasks'); check('task limit is handled')
    for i in re.findall(r'(\d+)  spinner', vm.run('ps', 'spinner')): vm.run('kill ' + i, 'Stopped task ' + i)
    time.sleep(1); check('killed tasks leave no mess', not vm.screen()[0][45:56].strip(), vm.screen()[0])
    vm.run('spin', 'Started')

    vm.type('snake\n'); vm.wait('Score 0'); time.sleep(.5); vm.key('up'); time.sleep(.3); vm.shot('snake')
    vm.wait('GAME OVER', 20); time.sleep(.7); vm.key('spc'); vm.wait('you scored'); check('snake plays and ends')
    clock = vm.run('date', '20'); check('date', re.search(r'\n20\d\d-\d\d-\d\d \d\d:\d\d:\d\d', clock), clock)
    vm.run('uptime', 'up 0 h'); check('uptime')
    vm.type('clear\n' + 'help\n \n' * 3); time.sleep(.6); check('scrolling keeps the status bar', 'tasks' in vm.screen()[0])

    vm.run('kill ' + re.search(r'(\d+)  spinner', vm.run('ps', 'spinner')).group(1), 'Stopped')
    vm.run('bar off', 'chiral>'); time.sleep(.7); s = vm.run('ps', 'idle')
    check('bar off: nothing left in the background', 'status bar' not in s and not vm.screen()[0], s); vm.run('bar on', 'KB used'); check('bar on')

    vm.type('reboot\n'); time.sleep(1); vm.wait('Type help', 20); check('reboot')
    vm.run('cat notes.txt', 'big world'); check('files survive a restart')
    vm.type('crash null\n'); vm.wait('Restart the computer'); vm.wait('Page fault'); vm.shot('crash'); check('null pointer is caught')
    pc = re.search(r'kernel.elf 0x([0-9a-f]+)', '\n'.join(vm.screen())).group(1)
    tool = '' if arch == 'x86_64' else 'aarch64-linux-gnu-'
    where = subprocess.run([tool + 'addr2line', '-e', os.path.join(ROOT, 'build', arch, 'kernel.elf'), pc], capture_output=True, text=True).stdout
    check('crash address leads to the source line', 'shell.c' in where, where)
    vm.quit(); vm = start(arch, image)
    vm.type('crash illegal\n'); vm.wait('Invalid instruction'); check('invalid instruction is caught')
    vm.quit(); vm = start(arch, image)
    vm.type('shutdown\n'); vm.p.wait(10); check('shutdown turns the machine off')
    if arch == 'x86_64':
        vm = start(arch, image, extra=['-vga', 'cirrus']); vm.run('calc 6*7', '\n42')
        check('falls back to text on a card without our graphics mode', vm.number('gfx_on') & 255 == 0); vm.quit()
    if True:
        # A disk without our header must never be written to.
        other = os.path.join(TMP, 'other.img'); shutil.copy(image, other)
        with open(other, 'r+b') as f: f.seek(2048 * 512); f.write(b'PRECIOUS' * 64)
        precious = open(other, 'rb').read()
        vm = start(arch, other); vm.run('write x y', 'chiral>'); vm.run('ls', 'in memory only'); vm.quit()
        check("someone else's disk is left alone", open(other, 'rb').read() == precious)
    for mb in 8, 3000:
        vm = start(arch, image, mb); vm.run('calc 6*7', '\n42'); vm.quit(); check(f'works with {mb} MB of memory')

clamp = lambda v, lo, hi: max(lo, min(v, hi))
def test_desktop(arch, image, **more):
    print('\nDesktop on ' + arch)
    global vm
    files = lambda: re.findall(r'\d+  (\S+)', vm.run_hidden('ls', 'saved on disk').split(' ls\n')[1])
    key = lambda *k: (vm.press(*k), time.sleep(.35))
    is_open = lambda name: vm.windows()[name][4]
    vm = start(arch, image, memory=256, **more); time.sleep(1.8)
    used = int(re.search(r'using (\d+) KB', vm.run_hidden('mem', 'heap')).group(1)); check(f'uses {used} KB with the desktop', used < MAX_MEMORY_KB)
    check('welcomes you the first time', is_open('Welcome')); vm.shot('welcome-' + arch)
    x, y, w, h = vm.windows()['Welcome'][:4]
    check('the mouse moves the pointer', vm.point(300, 200) == (300, 200))
    vm.point(x + 60, y + 18); vm.button(1); vm.point(2, vm.height // 2); time.sleep(.3); vm.shot('zone-' + arch); vm.button(0); time.sleep(.6)
    n = vm.windows()['Welcome']; check('drag a window to the left edge: it snaps there', n[0] == 8 and n[1] == 8, n)
    vm.point(100, n[1] + 18); vm.button(1); vm.point(400, 200); vm.button(0); time.sleep(.6)
    check('pull it off: its old size again', vm.windows()['Welcome'][2:4] == (w, h))
    vm.point(*[vm.windows()['Welcome'][i] + o for i, o in ((0, 60), (1, 18))]); vm.button(1)
    for _ in range(6): vm.cmd('mouse_move 25 0'); time.sleep(.012)
    vm.button(0); at = vm.number('mouse_x'); time.sleep(.8); check('throw it: it goes on by itself', vm.windows()['Welcome'][0] + 60 > at + 10, (at, vm.windows()['Welcome']))
    x, y, w, h = vm.windows()['Welcome'][:4]; vm.click(x + w - 22, y + 18); time.sleep(.4); check('close a window', not is_open('Welcome'))

    key('ctrl-spc'); vm.type('setings'); time.sleep(.3); vm.shot('search-' + arch); vm.type('\n'); time.sleep(.6); check('search forgives a typo', is_open('Settings'))
    key('ctrl-spc'); vm.type('12*12+1\n'); time.sleep(.3); vm.wait_quiet(); vm.run_hidden('paste', '\n145'); check('search does math, and copies it')
    before = vm.pixels()[2]; key('ctrl-spc'); vm.type('light mode\n'); time.sleep(1); after = vm.pixels()[2]
    check('light mode changes the whole screen', sum(after[::997]) > 1.5 * sum(before[::997]))
    key('ctrl-spc'); vm.type('dark\n'); time.sleep(1)

    key('ctrl-spc'); vm.type('files\n'); time.sleep(.7); check('search opens apps', is_open('Files'))
    vm.run_hidden('write a1.txt one', 'chiral>'); vm.run_hidden('write a2.txt two', 'chiral>'); time.sleep(.3); start_files = files()
    vm.type('a'); time.sleep(.2); key('delete'); time.sleep(.4); check('delete a file', 'a1.txt' not in files() or 'a2.txt' not in files())
    vm.shot('undo-' + arch); key('ctrl-z'); check('undo: back in its exact place', files() == start_files, (files(), start_files))
    key('ctrl-a'); key('delete'); time.sleep(.6); check('delete everything', files() == []); key('ctrl-z'); time.sleep(.4); check('and undo that', files() == start_files)
    vm.point(900, 600); vm.type('a'); time.sleep(.2); key('ctrl-r'); vm.type('\b' * 6 + 'new.txt\n'); time.sleep(.3); now = files(); check('rename', 'new.txt' in ' '.join(now), now)
    key('ctrl-z'); check('undo a rename', files() == start_files)
    x, y, w, h = vm.windows()['Files'][:4]; cell = (x + (w - (w - 16) // 100 * 100) // 2 + 50, y + 36 + 48 + 8 + 40)
    vm.click(*cell, which=2); time.sleep(.4); vm.shot('menu-' + arch); vm.press('esc'); time.sleep(.3)
    trash = vm.dock(6); vm.point(*cell); vm.button(1); vm.point(trash[0] + 90, trash[1] + 30); time.sleep(.2); vm.shot('drag-' + arch); vm.point(*trash); time.sleep(.2); vm.button(0); time.sleep(.6)
    check('drag a file to the trash', len(files()) == len(start_files) - 1)
    vm.point(*trash); [vm.button(b) for b in (1, 0, 1, 0)]; time.sleep(.7); check('open the trash', is_open('Trash')); key('right', 'ret'); time.sleep(.4); check('put it back from there', files() == start_files)
    vm.click(*cell); vm.press('spc'); time.sleep(.6); vm.shot('look-' + arch); vm.press('spc'); time.sleep(.4)
    check('nothing is lost after dropping a file nowhere', (vm.point(*cell), vm.button(1), vm.point(cell[0] + 90, cell[1] + 170), vm.button(0), time.sleep(.7), files())[-1] == start_files)

    key('ctrl-spc'); vm.type('new note\n'); time.sleep(.8); vm.type('Hello mirror world'); time.sleep(1.2)
    check('a note saves itself', 'Hello mirror world' in vm.run_hidden('cat note.txt', 'mirror')); vm.type(' again'); time.sleep(1.3); key('ctrl-z'); time.sleep(1)
    check('undo in a note', 'again' not in vm.run_hidden('cat note.txt', 'mirror')); vm.shot('notes-' + arch)
    vm.press('f3'); time.sleep(.7); vm.shot('overview-' + arch); vm.press('f3'); time.sleep(.5)
    vm.click(*vm.dock(3)); time.sleep(.7); check('a click on the taskbar opens an app', is_open('Terminal')); vm.click(*vm.dock(3)); time.sleep(.6); check('another minimizes it', vm.windows()['Terminal'][5])
    vm.click(*vm.dock(3)); time.sleep(.6); vm.run('calc 6*7', '\n42'); check('the terminal still works', not vm.windows()['Terminal'][5])
    vm.click(vm.pixels()[0] - 108, vm.height - 22); time.sleep(.5); vm.shot('quick-' + arch); vm.press('esc'); time.sleep(.3)

    # The taskbar's pictures and lists, three desktops, tiles, layouts, widgets, and what was copied.
    wide, bar = vm.pixels()[0], vm.height - 22
    vm.point(500, 60); time.sleep(.4); vm.point(*vm.dock(3)); time.sleep(1); vm.shot('peek-' + arch); x, y = vm.dock(3)
    vm.click(clamp(x - 12 + 45 - 112, 8, wide - 232) + 224 - 19, vm.height - 44 - 178 + 17); time.sleep(.6); check('resting on a taskbar button shows the window, and its x closes it', not is_open('Terminal'))
    vm.point(*vm.dock(2)); time.sleep(1); n = vm.windows()['Notes']; vm.point(n[0] + 100, n[1] + 18); vm.button(1); vm.point(n[0] + 120, n[1] + 28); vm.button(0); time.sleep(.6); n = vm.windows()['Notes']; vm.point(600, 600); time.sleep(.3)
    check('let go of a window, and it stays, even if a preview was open', vm.windows()['Notes'][:2] == n[:2], n)
    vm.press('ctrl-alt-right'); time.sleep(.8); vm.click(*vm.dock(4)); time.sleep(.8); check('a second desktop, with its own windows', vm.windows()['Monitor'][8] == 1 and vm.windows()['Notes'][8] == 0)
    x, y, w, h = vm.windows()['Monitor'][:4]; vm.point(x + w - 70, y + 18); time.sleep(1); vm.shot('layouts-' + arch)
    left = clamp(x + w - 70 - 174, 8, wide - 356); vm.click(left + 12 + 20, y + 34 + 37); time.sleep(.8); n = vm.windows()['Monitor']; check('pick a layout: the left half', n[0] == 8 and n[2] == (wide - 24) // 2, n)
    vm.click(200, 26, 2); time.sleep(.4); vm.click(230, 26 + 6 + 15 + 90); time.sleep(.8); check('a window becomes a small floating tile', vm.windows()['Monitor'][7]); vm.shot('tile-' + arch)
    vm.press('ctrl-alt-left'); time.sleep(.8); check('the tile follows to the other desktop', vm.number('space') == 0); vm.click(wide - 100, vm.height - 44 - 60); time.sleep(.8); n = vm.windows()['Monitor']; check('a click makes it a window again, here', not n[7] and n[8] == 0 and n[2] == (wide - 24) // 2, n)
    vm.click(*vm.dock(1)); time.sleep(.5); vm.press('meta_l-right'); time.sleep(.8); a, b = vm.windows()['Monitor'], vm.windows()['Files']; edge = b[0]
    vm.click(*vm.dock(4)); time.sleep(.4); vm.point(a[0] + a[2] - 1, 300); vm.button(1); vm.point(a[0] + a[2] - 41, 300); vm.button(0); time.sleep(.6)
    n, m = vm.windows()['Monitor'], vm.windows()['Files']; check('two windows side by side share the line between them', n[2] == a[2] - 40 and m[0] == edge - 40 and m[0] + m[2] == b[0] + b[2], (a, b, n, m))
    x, y, w, h = n[:4]; vm.click(x + w - 22, y + 18); time.sleep(.5)
    key('ctrl-spc'); vm.type('5 km in miles\n'); time.sleep(.4); vm.run_hidden('paste', '3.11 mi'); check('search converts units')
    key('meta_l-v'); vm.shot('clips-' + arch); key('down'); vm.press('ret'); time.sleep(.5); vm.run_hidden('paste', '\n145'); check('what was copied before comes back')
    vm.click(wide - 40, bar); time.sleep(.5); vm.shot('calendar-' + arch); vm.press('esc'); time.sleep(.3)
    vm.run_hidden('write todo.txt feed the cat', 'chiral>'); key('ctrl-alt-right'); time.sleep(.8)
    vm.click(500, 300, 2); time.sleep(.4); vm.click(530, 300 + 6 + 15 + 90); time.sleep(1.4); vm.shot('widget-' + arch); vm.click(wide - 16 - 280 + 25, 16 + 51); time.sleep(.5)
    vm.run_hidden('cat todo.txt', 'x feed the cat'); check('check something off in the to-do widget'); key('ctrl-alt-left'); time.sleep(.6)

    # Redrawing only what changed must give the same picture as redrawing everything.
    r = random.Random(3)
    for _ in range(40):
        vm.cmd(f'mouse_move {r.randrange(-300, 300)} {r.randrange(-250, 250)}'); vm.cmd(f'mouse_button {r.choice([0, 0, 1])}'); time.sleep(.03)
        if r.random() < .15: vm.press(r.choice(['f3', 'ctrl-spc', 'esc', 'alt-tab', 'ctrl-alt-left', 'ctrl-alt-right', 'meta_l-v']))
    vm.button(0); vm.press('esc', 'esc'); vm.run_hidden('bar off', 'chiral>'); time.sleep(7)
    if vm.number('overview') & 255: vm.press('f3')
    if is_open('Monitor'): x, y = vm.dock(4); vm.click(x, y, 2); time.sleep(.4); vm.click(x + 40, y - 21); time.sleep(.5)     # its graph never stands still
    check('Monitor can be closed from its taskbar button', not is_open('Monitor'))
    vm.point(vm.pixels()[0] - 300, vm.height - 3); time.sleep(1); a = vm.pixels()
    vm.poke('test_redraw', 1)
    for _ in range(8):                      # a text cursor may blink in between; anything else that differs stays different
        time.sleep(.23); b = vm.pixels(); off = [i // 3 for i in range(0, len(a[2]), 3) if a[2][i:i + 3] != b[2][i:i + 3]] if a[2] != b[2] else []
        if not off: break
    check('repairing gives the same picture as drawing it all', not off, off and f'{len(off)} dots differ, x {min(i % a[0] for i in off)}-{max(i % a[0] for i in off)}, y {off[0] // a[0]}-{off[-1] // a[0]}')
    drawn, began = vm.number('frames_drawn'), time.time(); time.sleep(3); check('draws nothing while nothing moves', vm.number('frames_drawn') - drawn < 60, vm.number('frames_drawn') - drawn)
    vm.click(*vm.dock(2)); time.sleep(.8); n = vm.windows()['Notes']
    if n[5] or not n[4]: vm.click(*vm.dock(2)); time.sleep(.8); n = vm.windows()['Notes']
    vm.point(n[0] + 100, n[1] + 18); vm.button(1); vm.point(500, 150); vm.button(0); time.sleep(.8); was = vm.windows()['Notes']; vm.quit(); vm = start(arch, image, memory=256, **more); time.sleep(1.8); check('remembers which apps were open', is_open('Files') and not is_open('Welcome'), vm.windows())
    n = vm.windows()['Notes']; check('and where', all(abs(n[i] - was[i]) <= 8 for i in range(4)) and n[8] == was[8], (was, n)); vm.shot('again-' + arch)
    vm.type('clear\n') ; vm.run_hidden('desktop off', 'chiral>'); time.sleep(.6); after = int(re.search(r'using (\d+) KB', vm.run('mem', 'heap')).group(1)); check(f'desktop off gives its memory back: {used} to {after} KB', used - after > 6000)
    vm.type('clear\n'); vm.type('desktop on\n'); time.sleep(2); vm.run_hidden('crash null', 'Restart'); time.sleep(.6); p = vm.pixels(); check('a crash takes over the whole screen', p[2][:3] == b'\xc2\x38\x4a', p[2][:3]); vm.quit()

def test_uefi():
    print('\nModern PC (UEFI)')
    global vm
    if not FIRMWARE: print('  skipped: install OVMF (edk2-ovmf on Arch) to run these'); return
    image = pc_disk('uefi.img')
    for name, more, memory in ('starts', [], 128), ('newer chipset, no old-style timer', ['-machine', 'q35,pit=off,hpet=off'], 128), ('6 GB of memory', [], 6144):
        vm = start('x86_64', image, memory, extra=uefi() + more); check(name)
        before, began = vm.number('ticks'), time.time(); time.sleep(3)
        speed = (vm.number('ticks') - before) / (time.time() - began); check(f'time runs at the right speed ({speed:.0f} ticks a second, should be 100)', 90 < speed < 110)
        vm.run('calc 6*7', '\n42')
        if name == 'starts':
            check('has graphics', vm.number('gfx_on') & 255); vm.shot('uefi')
            vm.run('write kept.txt both ways', 'chiral>'); vm.run('cat kept.txt', '\nboth ways'); time.sleep(.3)
        vm.quit()
    vm = start('x86_64', image); vm.run('cat kept.txt', '\nboth ways'); vm.quit(); check('the same disk also starts the old way, with the same files')

vm = None
try:
    for arch in 'x86_64', 'arm64': test(arch)
    image = pc_disk('desk.img')
    vm = start('x86_64', image); vm.run('write notes.txt hello', 'chiral>'); time.sleep(.3); vm.quit()
    test_desktop('x86_64', image)
    image = new_disk('desk-arm.img')
    vm = start('arm64', image); vm.run('write notes.txt hello', 'chiral>'); time.sleep(.3); vm.quit()
    test_desktop('arm64', image, extra=['-device', 'ramfb', '-device', 'virtio-keyboard-device', '-device', 'virtio-mouse-device'])
    vm = start('arm64', image, extra=['-device', 'ramfb', '-device', 'virtio-tablet-device']); vm.place(.5, .25); time.sleep(.3)
    check('a pointer that says where it is, not how far it moved', vm.settle() == (640, 200), vm.settle()); vm.quit()
    test_uefi()
    print(f'\nAll {count()} checks passed.')
finally:
    if vm: vm.quit()
    shutil.rmtree(TMP)
