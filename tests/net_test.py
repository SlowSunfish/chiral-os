"""Checks fetching pages on both kinds of computer, against small servers of our
own: nothing leaves this machine. Needs root, because names are asked for on port 53.
Usage: python3 tests/net_test.py [folder for screenshots]"""
import datetime, gzip, http.server, ssl
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID
import vm as machine
from vm import *

BIG = bytes(i * 7 % 251 for i in range(1500000))
stop = threading.Event()                    # lets the server that never answers go home
class Site(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def head(self, n, code=200, **more):
        self.send_response(code); self.send_header('Content-Type', 'text/html')
        if n is not None: self.send_header('Content-Length', str(n))
        for k, v in more.items(): self.send_header(k.replace('_', '-'), v)
        self.end_headers()
    def do_GET(self):
        p, host = self.path, self.headers['Host'].split(':')[0]
        b, more = f'Hello {p} at {host}'.encode(), {}
        if p == '/one/two/go': return self.head(0, 302, Location='../a/./b/../c?x=1&y=2')
        if p == '/round': return self.head(0, 302, Location='/round')
        if p == '/never': return stop.wait(120)
        if p == '/huge': self.head(4000000); return self.pour(b'x' * 4000000)
        if p == '/hugechunk':
            self.head(None, Transfer_Encoding='chunked')
            return self.pour(b'10000\r\n' + b'x' * 65536 + b'\r\n', 60)
        if p == '/cut': self.head(5000); self.wfile.write(b'x' * 100); self.close_connection = True; return
        if p == '/chunk':
            self.head(None, Transfer_Encoding='chunked')
            for i in range(50): self.wfile.write(b'%X;note=1\r\npart %02d \r\n' % (8, i))
            self.wfile.write(b'0\r\n\r\n'); return
        if p == '/end': self.head(None, Connection='close'); self.wfile.write(b); self.close_connection = True; return
        if p == '/wait': self.send_response_only(100); self.end_headers()
        if p == '/gzip': b = gzip.compress(b'squeezed ' * 50000); more['Content_Encoding'] = 'gzip'
        if p == '/bomb': b = gzip.compress(bytes(20 << 20)); more['Content_Encoding'] = 'gzip'
        if p == '/big': b = BIG
        self.head(len(b), 404 if p == '/lost' else 200, **more); self.wfile.write(b)
    def pour(self, b, times=1):
        try:
            for _ in range(times): self.wfile.write(b)
        except OSError: pass                # they had enough
        self.close_connection = True
class Quiet(http.server.ThreadingHTTPServer):
    daemon_threads = True
    def handle_error(self, *a): pass        # hanging up early is part of the test
def serve(context=None):
    s = Quiet(('127.0.0.1', 0), Site)
    if context: s.socket = context.wrap_socket(s.socket, server_side=True, do_handshake_on_connect=False)
    threading.Thread(target=s.serve_forever, daemon=True).start()
    return s.server_address[1]

def names():                                # every name with "site" in it is this machine; no other exists
    d = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try: d.bind(('127.0.0.1', 53))
    except OSError as e: raise SystemExit(f'Cannot answer names on 127.0.0.1:53 ({e}). Run this as root, with no other name server there.')
    def answer():
        while True:
            q, who = d.recvfrom(999); ok = b'site' in q[12:q.index(b'\0', 12)]
            d.sendto(q[:2] + (b'\x81\x80' if ok else b'\x81\x83') + q[4:6] + (b'\0\1' if ok else b'\0\0') + bytes(4) + q[12:]
                     + (b'\xc0\x0c\0\1\0\1\0\0\0\x3c\0\4' + bytes([10, 0, 2, 2]) if ok else b''), who)
    threading.Thread(target=answer, daemon=True).start()

# --- Certificates, good and bad. See secure_test.py for many more.
NOW, DAY = datetime.datetime.now(datetime.timezone.utc).replace(tzinfo=None), datetime.timedelta(1)
def certificate(cn, key, by, by_key, host=None, until=NOW + 300 * DAY):
    name = lambda n: x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, n)])
    b = x509.CertificateBuilder().subject_name(name(cn)).issuer_name(name(by)).public_key(key.public_key()).serial_number(x509.random_serial_number())
    b = b.not_valid_before(NOW - 100 * DAY).not_valid_after(until).add_extension(x509.BasicConstraints(not host, None), True)
    if host: b = b.add_extension(x509.SubjectAlternativeName([x509.DNSName(host)]), False).add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]), False)
    else: b = b.add_extension(x509.KeyUsage(True, False, False, False, False, True, True, False, False), True)
    return b.sign(by_key, hashes.SHA256())
new_key = lambda: ec.generate_private_key(ec.SECP256R1())
root_key = new_key(); root = certificate('Test Root', root_key, 'Test Root', root_key)
def locked(by='Test Root', by_key=root_key, **k):
    key = new_key(); path = tempfile.mkstemp(dir=TMP)[1]
    open(path, 'wb').write(certificate('site', key, by, by_key, **k).public_bytes(serialization.Encoding.PEM)
        + key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
    c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(path)
    return serve(c)

def build():                                # the same system, except that it also trusts our own root
    copy = os.path.join(TMP, 'os')
    shutil.copytree(ROOT, copy, ignore=shutil.ignore_patterns('.git', 'web', '__pycache__', 'chiralos-*'))
    pem = os.path.join(TMP, 'root.pem'); open(pem, 'wb').write(root.public_bytes(serialization.Encoding.PEM))
    subprocess.run([sys.executable, 'tools/roots.py'], cwd=copy, env={**os.environ, 'CHIRAL_TEST_ROOT': pem, 'ROOTS_OUT': copy + '/net/roots.h'}, check=True, capture_output=True)
    r = subprocess.run(['make', '-j4', 'both'], cwd=copy, capture_output=True, text=True)
    if r.returncode: raise SystemExit('The test kernel does not build:\n' + r.stderr[-3000:])
    machine.ROOT = copy                     # from here on, vm.py starts that one

def test(arch):
    global v
    print('\n' + ('PC (x86_64)' if arch == 'x86_64' else 'ARM (arm64)'))
    driver = f'{machine.ROOT}/build/{arch}/random-{arch}.drv'
    v = start(arch, (pc_disk if arch == 'x86_64' else new_disk)(f'net-{arch}.img', driver), rng=True,
              extra=['-netdev', 'user,id=u', '-device', f'virtio-net-{"pci" if arch == "x86_64" else "device"},netdev=u'])
    v.type('desktop off\n'); time.sleep(.6)
    def used(): return int(re.search(r'using (\d+) KB', v.run('mem', 'heap'))[1])
    def get(what, url, want, *more, seconds=15):
        v.type('clear\n'); time.sleep(.1); v.type(f'fetch {url}\n'); s = v.wait(want, seconds); end = time.time() + 3
        while s.count('chiral>') < 2 and time.time() < end: s = '\n'.join(v.screen())      # until all of it is there
        check(what, all(m in s for m in more), s)
    every = '!"#$%&\'()*+,-./:;<=>?@[\\]^_`{|}~'
    check('every sign on the keyboard', '\n' + every in v.run('echo ' + every, '\n' + every))
    def rest():
        t = time.time()
        while 'internet' in v.run('ps', 'idle') and time.time() - t < 12: time.sleep(.2)
        return time.time() - t
    start_kb, home = used(), f'http://10.0.2.2:{PLAIN}'

    get('a page', home + '/', 'Hello / at 10.0.2.2', '200 ' + home, 'not encrypted')
    check('its task is there', 'internet' in v.run('ps', 'idle'))
    took = rest(); check(f'and goes away when idle ({took:.1f} s)', 3.5 < took < 9, took)
    before = used(); check(f'only the network card keeps some memory ({before - start_kb} KB)', before - start_kb <= 160)
    get('sent elsewhere, with ../ and ?', home + '/one/two/go', 'Hello /one/a/c?x=1&y=2', f'200 {home}/one/a/c?x=1&y=2')
    get('sent in circles', home + '/round', 'somewhere else')
    get('a page that is not there', home + '/lost', 'Hello /lost', '404 ')
    get('"wait, the answer is coming" first', home + '/wait', 'Hello /wait', '200 ')
    get('squeezed (gzip)', home + '/gzip', '450000 bytes', 'squeezed squeezed')
    get('in pieces (chunked)', home + '/chunk', '400 bytes', 'part 00 part 01', 'part 49')
    get('no size given', home + '/end', 'Hello /end')
    t = time.time(); get('1.5 MB', home + '/big', '1500000 bytes', seconds=60); print(f'        in {time.time() - t:.1f} s')
    get('over 3 MB: refused', home + '/huge', 'too big')
    get('over 3 MB, without saying so first', home + '/hugechunk', 'too big', seconds=60)
    get('20 MB squeezed into 20 KB', home + '/bomb', 'too big', seconds=60)
    get('the server hangs up half way', home + '/cut', 'The connection was cut off')
    get('nobody at that port', f'http://10.0.2.2:{NOBODY}/', 'refused the connection')
    v.type('clear\n'); time.sleep(.1); v.type(f'fetch {home}/never\n'); time.sleep(2)
    s = '\n'.join(v.screen()); check('a server that never answers: we wait', 'fetch: ' not in s and s.count('chiral>') == 1, s)
    t = time.time(); v.key('ctrl-c'); v.wait('Stopped', 3); check(f'until Ctrl+C ({time.time() - t:.1f} s)')
    get('and the next page works', home + '/next', 'Hello /next')

    print('  Names')
    v.poke('dns', 2)                        # 10.0.2.3, the emulator's own, becomes 10.0.2.2: us
    get('a name', f'http://www.site.test:{PLAIN}/named', 'Hello /named at www.site.test')
    get('a name nobody has', 'http://nobody.test/', 'no website with that name')

    print('  Locked (https)')
    get('a good certificate', f'https://www.site.test:{GOOD}/safe', 'Hello /safe at www.site.test', 'encrypted and checked')
    t = time.time(); get('1.5 MB, every byte checked', f'https://www.site.test:{GOOD}/big', '1500000 bytes', 'encrypted and checked', seconds=60); print(f'        in {time.time() - t:.1f} s')
    get('a stranger vouches for it: refused', f'https://www.site.test:{STRANGER}/', 'Nobody')
    get('someone else\'s certificate: refused', f'https://www.site.test:{OTHER}/', 'different website')
    get('it has run out: refused', f'https://www.site.test:{OLD}/', 'run out')
    get('no lock at all: refused', f'https://www.site.test:{PLAIN}/', 'fetch: ')
    v.shot(f'net-{arch}')

    print('  Tidy')
    rest(); after = used(); check(f'all other memory is given back ({before} KB, then {after} KB)', after == before)
    v.quit()

v = None
try:
    names(); build()
    PLAIN, GOOD, STRANGER = serve(), locked(host='*.site.test'), locked(by_key=new_key(), host='www.site.test')
    OTHER, OLD = locked(host='bank.test'), locked(host='www.site.test', until=NOW - DAY)
    with socket.create_server(('127.0.0.1', 0)) as s: NOBODY = s.getsockname()[1]
    for arch in 'x86_64', 'arm64': test(arch)
    print(f'\nAll {count()} checks passed.')
finally:
    stop.set()
    if v: v.quit()
    shutil.rmtree(TMP)
