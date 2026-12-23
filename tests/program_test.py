"""Programs: ordinary C and C++ ones run, bad ones are stopped, and memory is squeezed."""
import random, re, subprocess, sys, time
from vm import *
os.chdir(ROOT)
CPU = {'x86_64': ('x86_64', ''), 'arm64': ('aarch64', 'aarch64-linux-gnu-')}
def build(arch):
    cpu, cross = CPU[arch]; out = f'build/programs/{cpu}'; os.makedirs(out, exist_ok=True)
    subprocess.run([cross + 'g++', '-static-pie', '-O2', '-s', '-o', f'{out}/tour', 'tests/programs/tour.cpp', '-pthread'], check=True)
    for n in 'naughty', 'hog': subprocess.run([cross + 'gcc', '-static-pie', '-O1', '-w', '-s', '-o', f'{out}/{n}', f'tests/programs/{n}.c', '-pthread'], check=True)
    # The same program as separate pieces, put together by a helper when it starts, as big programs are.
    sysroot = '/usr/aarch64-linux-gnu/lib' if cross else '/lib/x86_64-linux-gnu'
    subprocess.run([cross + 'g++', '-O2', '-s', '-o', f'{out}/pieces', 'tests/programs/tour.cpp', '-pthread'], check=True)
    libs = [os.path.realpath(f'{sysroot}/{n}') for n in ('libc.so.6', 'libm.so.6')]
    std = subprocess.run([cross + 'g++', '-print-file-name=libstdc++.so.6'], capture_output=True, text=True).stdout.strip()
    gcc = subprocess.run([cross + 'gcc', '-print-file-name=libgcc_s.so.1'], capture_output=True, text=True).stdout.strip()
    helper = '/lib64/ld-linux-x86-64.so.2' if not cross else f'{sysroot}/ld-linux-aarch64.so.1'
    for path, name in (libs[0], 'libc.so.6'), (libs[1], 'libm.so.6'), (std, 'libstdc++.so.6'), (gcc, 'libgcc_s.so.1'), (helper, os.path.basename(helper)): shutil.copy(os.path.realpath(path), f'{out}/{name}')
    open(f'{out}/broken', 'wb').write(open(f'{out}/hog', 'rb').read()[:3000])
    return [f'{ROOT}/{out}/{n}' for n in ('tour', 'naughty', 'hog', 'pieces', 'broken', 'libc.so.6', 'libm.so.6', 'libstdc++.so.6', 'libgcc_s.so.1', os.path.basename(helper))]
for arch in sys.argv[1:] or ('x86_64', 'arm64'):
    print(arch)
    pc = arch == 'x86_64'; files = build(arch)
    r = random.Random(1); noise = []
    for i in range(6):                              # programs with random damage
        d = bytearray(open(files[2], 'rb').read())
        for _ in range(12): d[r.randrange(0, 64 + 56 * 10 if i % 2 else len(d))] = r.randrange(256)
        d[:20] = open(files[2], 'rb').read()[:20]; noise.append(f'{TMP}/bad{i}'); open(noise[-1], 'wb').write(d)
    disk = (pc_disk if pc else new_disk)(f'prog-{arch}.img', f'{ROOT}/build/{arch}/random-{arch}.drv', *files, *noise)
    vm = start(arch, disk, memory=128)
    try:
        vm.press('ctrl-alt-t') if False else None
        def go(line, want, seconds=60):
            '''Type a line, and wait until its output matches.'''
            vm.run('clear', 'chiral>'); time.sleep(.1); vm.poke('test_keys_to_shell', 1); vm.type(line + '\n')
            end = time.time() + seconds
            while True:
                out = '\n'.join(vm.screen()); out = out[out.rfind('> ' + line[:40]) + 2 + len(line):]
                if re.search(want, out): time.sleep(.15); return '\n'.join(vm.screen())
                if time.time() > end: raise AssertionError(f'{line}: never saw {want!r} in:\n' + '\n'.join(l for l in vm.screen() if l.strip()))
                time.sleep(.1)
        used = lambda: int(re.search(r'using (\d+) KB', go('mem', 'heap')).group(1)); time.sleep(1); before = used()
        out = go('run tour one', 'Everything works|things are wrong'); check('an ordinary C++ program: threads, exceptions, files, decimals', 'BAD' not in out, out)
        out = go('run pieces one', 'Everything works|things are wrong|it needs|/pieces:'); check('the same one with separate libraries', 'Everything works' in out, out)
        check('and all its memory comes back', used() <= before + 40, (before, used()))
        for what, want in ('null', 'not its own'), ('read', 'not its own'), ('write', 'not its own'), ('jump', 'not its own'), ('halt', 'naughty: '), ('port', 'naughty: '), ('stack', 'not its own'), ('abort', 'gave up'), ('code', 'code 42'), ('tricks', '0 tricks worked'):
            go('run naughty ' + what, want); check(f'a program that tries "{what}" is stopped, and Chiral carries on', '42' in go('calc 6*7', '\n42'))
        go('run naughty loop &', 'chiral>'); time.sleep(.5); out = go('ps', 'naughty'); id = re.search(r'(\d+)  naughty', out).group(1)
        go('calc 6*7', '\n42'); go('kill ' + id, 'Stopped'); time.sleep(.5); check('stop one with 4 busy threads', 'No programs' in go('programs', 'programs|running|KB'))
        for line, want in ('run broken', 'damaged'), ('run welcome.txt', 'not a program'), ('run nothing', 'no file'): go(line, want)
        check('files that are not programs')
        for i in range(6): go(f'run bad{i} 1', 'chiral> $|naughty|mistakes|run: |bad' + str(i) + ': '); time.sleep(.7); vm.cmd('sendkey ctrl-c') if pc else None; time.sleep(.3)
        check('programs with random damage do no harm', '42' in go('calc 6*7', '\n42'))
        out = go('run -m 8 hog 24 easy 2', 'mistakes'); ms = re.search(r'24 MB, 0 mistakes, (\d+) ms', out); check(f'24 MB of data in 8 MB of memory: {ms and ms.group(1)} ms', ms, out)
        go('run -m 8 hog 24 hard', 'limit of 8 MB'); check('what cannot be squeezed stops at the limit')
        go('run -m 8 hog 40 easy 1 hold &', 'holding'); out = go('programs', 'woke'); kb = int(re.search(r'hog: (\d+) KB', out).group(1)); q = re.search(r'squeezed: (\d+) KB into (\d+) KB', out)
        check(f'40 MB held in {kb} KB', kb <= 8192 + 64 and int(q.group(1)) > 30000, out)
        go('rm hog', 'using it'); check('its file cannot be deleted while it runs')
        go('kill ' + re.search(r'(\d+)  hog', go('ps', 'hog')).group(1), 'Stopped'); time.sleep(1); check('and it all comes back', used() <= before + 80, (before, used()))
    finally: vm.quit()
print(f'All {count()} checks passed.')
