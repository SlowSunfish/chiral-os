"""Checks Chiral Link between two computers. The cable between them is this
program, so it can lose, repeat, delay, damage, record and invent packets.
Usage: python3 tests/link_test.py [folder for screenshots]"""
import hashlib, hmac, os, random, struct
from vm import *

class Cable:
    """A cable (really a hub) with a socket for each computer."""
    def __init__(self, ends):
        self.ports, self.ends, self.log = [], [None] * ends, []
        self.trouble = 0                    # chance of each kind of accident
        self.dice = random.Random(1)
        self.locks = [threading.Lock() for _ in range(ends)]
        for i in range(ends):
            s = socket.socket(); s.bind(('127.0.0.1', 0)); s.listen(1)
            self.ports.append(s.getsockname()[1])
            threading.Thread(target=self.serve, args=(i, s), daemon=True).start()
    def serve(self, i, listener):
        while True:
            c, _ = listener.accept(); self.ends[i] = c
            try:
                while True:
                    n = struct.unpack('>I', self.exactly(c, 4))[0]
                    self.carry(i, self.exactly(c, n))
            except (OSError, EOFError): self.ends[i] = None
    @staticmethod
    def exactly(c, n):
        d = b''
        while len(d) < n:
            got = c.recv(n - len(d))
            if not got: raise EOFError
            d += got
        return d
    def carry(self, i, frame):
        self.log.append((i, frame))
        t, dice = self.trouble, self.dice.random
        if dice() < t: return                                   # lost
        if dice() < t:                                          # damaged
            f = bytearray(frame); f[self.dice.randrange(14, len(f))] ^= 1 << self.dice.randrange(8); frame = bytes(f)
        for _ in range(2 if dice() < t else 1):                 # repeated
            if dice() < t: threading.Timer(.02, self.put, (frame, i)).start()       # late, so out of order
            else: self.put(frame, i)
    def put(self, frame, source=None):
        for i, c in enumerate(self.ends):
            if c and i != source:
                with self.locks[i]:
                    try: c.sendall(struct.pack('>I', len(frame)) + frame)
                    except OSError: pass

class PythonPeer:
    """A second, separate implementation of the protocol, on Python's own crypto."""
    def __init__(self, cable, code, mac=9):
        from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
        self.aead, self.cable, self.mac = ChaCha20Poly1305, cable, bytes([0x52, 0x54, 0, 0, 0, mac])
        self.key = hashlib.pbkdf2_hmac('sha256', hashlib.sha256(code.encode()).digest(), b'Chiral Link 1', 20000)
        self.hello, self.number, self.at = os.urandom(16), 0, len(cable.log)
    def say_hello(self): self.cable.put(b'\xff' * 6 + self.mac + b'\x88\xb5CL\1\0' + self.hello)
    def meet(self, mac):
        """Find the hello of the computer with this address."""
        self.say_hello()
        end = time.time() + 5
        while time.time() < end:
            for _, f in reversed(self.cable.log[self.at:]):
                if f[6:12] == mac and f[14:18] == b'CL\1\0':
                    self.other, self.other_mac = f[18:34], mac
                    k = lambda a, b: hmac.digest(self.key, b'chiral link 1' + a + b, 'sha256')
                    self.send_key, self.receive_key = k(self.hello, self.other), k(self.other, self.hello)
                    return
            time.sleep(.05)
        raise AssertionError('heard no hello')
    def send(self, kind, data, id=0, total=0, offset=0, number=None):
        self.number = self.number + 1 if number is None else number
        body = struct.pack('<5I', kind, id, 0, total, offset) + data
        head = self.other_mac + self.mac + b'\x88\xb5CL\1\1' + self.hello[:8] + struct.pack('<QH', self.number, len(body))
        f = head + self.aead(self.send_key).encrypt(struct.pack('<Q4x', self.number), body, head)
        self.cable.put(f); return f
    def heard(self):
        """Everything it sent us that we can decrypt: (kind, id, reply_to, total, offset, data)."""
        out = []
        for _, f in self.cable.log[self.at:]:
            if f[6:12] != self.other_mac or f[:6] != self.mac or f[14:18] != b'CL\1\1': continue
            number, n = struct.unpack('<QH', f[26:36])
            try: b = self.aead(self.receive_key).decrypt(struct.pack('<Q4x', number), f[36:36 + n + 16], f[:36])
            except Exception: continue
            out.append(struct.unpack('<5I', b[:20]) + (b[20:],))
        return out

CODE = 'mirror-image-molecule-7'
MAC = lambda n: bytes([0x52, 0x54, 0, 0, 0, n])
def setup(vm, name, code=CODE):
    vm.run(f'link key {code}', 'Now: link on'); vm.run('link name ' + name, 'now called ' + name); vm.run('link on', 'Link is on')
def linked(vm, name, seconds=8):
    end = time.time() + seconds
    while time.time() < end:
        if 'linked with ' + name in vm.run('link', 'This computer'): return True
        time.sleep(.3)
    return False
def gone(vm, name):
    end = time.time() + 9
    while time.time() < end:
        if 'linked with ' + name not in vm.run('link', 'This computer'): return True
        time.sleep(.3)
    return False
def files_of(image):
    d = open(image, 'rb').read(); out = {}
    for i in range(64):
        name, size, used = struct.unpack('<32sII', d[2049 * 512 + i * 64:][:40])
        if used: out[name.rstrip(b'\0').decode()] = d[(2057 + i * 64) * 512:][:size]
    return out
def big_file(name, size, seed):
    p = os.path.join(TMP, name)
    with open(p, 'wb') as f: f.write(random.Random(seed).randbytes(size))
    return p

vms = []
def boot(*a, **k): v = start(*a, **k); vms.append(v); return v

def main():
    drivers = [os.path.join(ROOT, 'build', a, f'random-{a}.drv') for a in ('x86_64', 'arm64')]
    big = big_file('big.bin', 32768, 1)
    cable = Cable(3)
    pc_image, arm_image = pc_disk('pc.img', *drivers, big), new_disk('arm.img')
    pc = boot('x86_64', pc_image, cable=cable.ports[0], mac=1, rng=True)
    arm = boot('arm64', arm_image, cable=cable.ports[1], mac=2, rng=True)

    print('\nPC and ARM, linked')
    time.sleep(1.2); check('silent until you turn it on', not cable.log)
    s = pc.run('hardware', 'random (loaded)'); check('the PC loads its driver from disk', 'Network card' in s, s)
    arm.run('drivers', 'missing (try: drivers get)'); check('the ARM computer is missing one')
    arm.run('drivers get', 'no computer is linked'); check('and cannot get it alone')
    s = pc.run('link key', 'Code saved'); made = re.search(r'link key (\S+)', s).group(1)
    check('makes a random code', re.fullmatch(r'([A-HJ-NP-Z2-9]{4}-){3}[A-HJ-NP-Z2-9]{4}', made), made)
    pc.run('link name pc', 'now called'); pc.run('link on', 'Link is on')
    arm.run('link key ' + made.lower().replace('-', ' '), 'Now: link on'); arm.run('link name arm', 'now called'); arm.run('link on', 'Link is on')
    check('they find each other', linked(pc, 'arm') and linked(arm, 'pc')); time.sleep(.6); check('and the status bar says so', '+ arm' in pc.screen()[0], pc.screen()[0])

    arm.run('drivers get', 'random     loaded'); check('ARM gets its missing driver from the PC'); arm.run('random', 'chiral>')
    pc.run('@arm echo hello from the PC', '\nhello from the PC'); check('run a command on the other computer')
    s = pc.run('@arm about', 'Cortex-A72'); check('PC runs "about" on ARM', 'arm64' in s, s)
    check('and the other way', 'x86_64' in arm.run('@pc about', 'x86_64'))
    pc.run('@arm snake', 'only works on the computer you are sitting at'); check('no games by remote')
    pc.run('@all date', 'arm:'); check('@all')
    pc.run('write hi.txt sent over the wire', 'chiral>'); pc.run('send hi.txt arm', 'Sent hi.txt'); arm.run('cat hi.txt', 'sent over the wire'); check('send a file')
    arm.run('write hi.txt changed', 'chiral>'); pc.run('send hi.txt arm', 'add ! to replace'); arm.run('cat hi.txt', '\nchanged'); check('never silently replaces a different file')
    pc.run('send hi.txt arm !', 'Sent hi.txt'); arm.run('cat hi.txt', 'sent over'); check('unless told to')
    arm.run('get missing pc', 'no such file there'); check('asking for a missing file')
    t = time.time(); arm.run('get big.bin pc', 'Got big.bin'); check(f'a 32 KB file arrives ({time.time() - t:.1f} s)'); time.sleep(.3)
    check('exactly', files_of(arm_image).get('big.bin') == open(big, 'rb').read())
    pc.run('copy shared clipboard', 'chiral>'); time.sleep(.3); arm.run('paste', '\nshared clipboard'); check('copy on one, paste on the other')
    s = (pc.type('clear\nprimes 12000000 alone\n'), pc.wait('primes up to', 60))[1]; alone = float(re.search(r'in ([\d.]+)', s).group(1)); check('primes alone', '788060 primes' in s, s)
    s = (pc.type('clear\nprimes 12000000\n'), pc.wait('arm             did', 60))[1]; both = float(re.search(r'in ([\d.]+)', s).group(1)); check(f'primes together: {both} s instead of {alone} s', both < alone and '788060 primes' in s, s)
    print('       ', ' | '.join(l.strip() for l in s.split('\n') if 'parts' in l)); pc.shot('primes')

    print('\nPrivacy')
    everything = b''.join(f for _, f in cable.log)
    check('nothing readable on the cable', not any(w in everything for w in (b'sent over the wire', b'hello from', b'clipboard', b'hi.txt', b'about')))

    print('\nBad cable: 1 in 10 packets lost, 1 in 10 damaged, 1 in 10 repeated, 1 in 10 late')
    arm.run('rm big.bin', 'chiral>'); cable.trouble = .1
    t = time.time(); arm.type('clear\n'); arm.type('get big.bin pc\n'); arm.wait('Got big.bin', 40); check(f'32 KB still arrives ({time.time() - t:.1f} s)'); time.sleep(.3)
    check('exactly', files_of(arm_image).get('big.bin') == open(big, 'rb').read())
    for i in range(12): pc.run(f'@arm calc {i}*1000+{i}', f'\n{i * 1000 + i}')
    check('12 of 12 commands, each run and answered'); cable.trouble = 0

    print('\nWhen a computer disappears')
    cable.trouble = 1; check('cable unplugged: both notice', gone(pc, 'arm') and gone(arm, 'pc'))
    cable.trouble = 0; check('plugged back in: linked again', linked(pc, 'arm') and linked(arm, 'pc')); pc.run('@arm calc 5*5', '\n25')
    pc.type('clear\n'); pc.type('primes 6000000\n'); time.sleep(1); arm.quit(); vms.remove(arm)
    s = pc.wait('primes up to', 60); check('primes finishes without it, with the right answer', '412849 primes' in s, s)
    check('the PC notices', gone(pc, 'arm'))
    arm = boot('arm64', arm_image, cable=cable.ports[1], mac=2, rng=True)
    check('after a restart it links by itself', linked(pc, 'arm') and linked(arm, 'pc'))
    arm.run('drivers', 'random     loaded'); check('and loads its driver from its own disk now')
    s = pc.run('@arm shutdown', 'went away'); check('shut down the other computer from this one'); arm.p.wait(5); vms.remove(arm)

    print('\nAttacks')
    recording = [x for x in cable.log if x[1][14:16] == b'CL']
    code = made.replace('-', '')
    stranger = PythonPeer(cable, 'THEWRONGCODE99', 8); stranger.meet(MAC(1)); stranger.send(1, b'evil'.ljust(16, b'\0') + b'arm64'.ljust(8, b'\0'))
    stranger.send(3, b'rm hi.txt', 1, 9); time.sleep(.5)
    s = pc.run('link', 'different code'); check('a wrong code gets nowhere', 'evil' not in s, s); pc.run('cat hi.txt', 'sent over'); check('and its commands are ignored')
    friend = PythonPeer(cable, code); friend.meet(MAC(1)); friend.send(1, b'python'.ljust(16, b'\0') + b'test'.ljust(8, b'\0'))
    check('a separate implementation with the right code links up', linked(pc, 'python (test)', 4))
    recorded = friend.send(3, b'write once.txt x', 7, 16); time.sleep(.5)
    check('and can run commands', any(h[0] == 7 and h[2] == 7 for h in friend.heard()), friend.heard()); pc.run('cat once.txt', '\nx'); pc.run('rm once.txt', 'chiral>')
    for _ in range(5): cable.put(recorded)
    time.sleep(.5); pc.run('cat once.txt', 'no such file'); check('a recorded command cannot be played back')
    for i in range(36, len(recorded)):
        f = bytearray(recorded); f[26:34] = struct.pack('<Q', 10 ** 6); f[i] ^= 1; cable.put(bytes(f))
    time.sleep(.3); pc.run('cat once.txt', 'no such file'); check('a changed command is refused')
    for n, (i, f) in enumerate(recording):
        cable.put(f)
        if n % 50 == 0: time.sleep(.01)
    time.sleep(.5); check('replaying the whole recording does nothing', 'linked with arm' not in pc.run('link', 'This computer'))
    seen = [(f[6:12], f[:6], f[18:34]) for _, f in recording if f[17] == 1]
    check(f'no key ever used twice with the same number ({len(seen)} packets)', len(seen) == len(set(seen)))
    # From here on: nonsense from someone who DOES have the code, and plain garbage.
    friend.send(1, b'python'.ljust(16, b'\0') + b'test'.ljust(8, b'\0'))
    r = random.Random(2)
    for i in range(1500):
        friend.send(r.randrange(10), r.randbytes(r.choice([0, 1, 24, 1024])), r.randrange(6) + 100, r.choice([0, 1, 1024, 40960, 40961, 2 ** 32 - 1]), r.choice([0, 1, 1024, 2 ** 32 - 1]))
        cable.put((b'\xff' * 6 + MAC(7) + b'\x88\xb5CL\1' + r.randbytes(r.randrange(1, 1400)))[:1500])
        if i % 100 == 99: time.sleep(.05)
    for i in range(300): cable.put(b'\xff' * 6 + r.randbytes(6) + b'\x88\xb5CL\1\0' + r.randbytes(16))
    time.sleep(1); pc.run('calc 6*7', '\n42'); check('3,300 nonsense packets, and it is still running')
    fake = PythonPeer(cable, code, 6); fake.meet(MAC(1)); fake.send(1, b'fake'.ljust(16, b'\0') + b'test'.ljust(8, b'\0')); linked(pc, 'fake', 4)
    bad = bytearray(open(drivers[0], 'rb').read()); bad[200] ^= 1
    fake.send(4, b'\1random-x86_64.drv\0' + bytes(bad), 5, 19 + len(bad)); time.sleep(.5)
    check('a tampered driver can be stored', files_of(pc_image).get('random-x86_64.drv') == bytes(bad))
    pc.type('reboot\n'); time.sleep(1); pc.wait('Type help', 20); pc.run('drivers', 'missing'); check('but is never loaded')
    s = pc.run('drivers get', 'random:'); check('and it says why', 'refused' in s or 'no linked' in s, s)

    print('\nTidy')
    pc.run('link off', 'Link is off'); time.sleep(.3); at = len(cable.log); time.sleep(1.5); check('link off: silent again', len(cable.log) == at)
    s = pc.run('ps', 'idle'); check('and nothing left running', 'link' not in s.split('ps\n', 1)[1], s)
    secret = hashlib.pbkdf2_hmac('sha256', hashlib.sha256(code.encode()).digest(), b'Chiral Link 1', 20000)
    check('the code is not in any file', not any(secret in d or code.encode() in d for d in files_of(pc_image).values()))
    pc.quit(); vms.remove(pc)
    lone = boot('x86_64', pc_disk('lone.img'), cable=cable.ports[0], mac=3)
    lone.run('link key', 'Mash the keyboard'); lone.type('asdfghjkl' * 9)
    lone.wait('Code saved', 15); check('with no random hardware, you make the randomness')
    lone.quit(); vms.remove(lone)

    print('\nTwo PCs, using the direct cable from the README')
    ports = socket.socket(); ports.bind(('127.0.0.1', 0)); port = ports.getsockname()[1]; ports.close()
    a = VM('x86_64', pc_disk('a.img'), direct=f'listen=127.0.0.1:{port}', mac=1); vms.append(a); a.wait('Type help', 20)
    b = VM('x86_64', pc_disk('b.img'), direct=f'connect=127.0.0.1:{port}', mac=2); vms.append(b); b.wait('Type help', 20)
    setup(a, 'left'); setup(b, 'right'); check('they link', linked(a, 'right') and linked(b, 'left'))
    b.run('write note.txt hello from the right', 'chiral>'); a.run('@right cat note.txt', '\nhello from the right'); a.shot('link'); check('and work together')

try:
    main()
    print(f'\nAll {count()} checks passed.')
finally:
    for v in vms:
        try: v.quit()
        except Exception: pass
    shutil.rmtree(TMP)
