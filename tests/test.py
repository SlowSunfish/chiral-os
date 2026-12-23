"""Checks everything except Link, on both kinds of computer.
Usage: python3 tests/test.py [folder for screenshots]"""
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
    test_uefi()
    print(f'\nAll {count()} checks passed.')
finally:
    if vm: vm.quit()
    shutil.rmtree(TMP)
