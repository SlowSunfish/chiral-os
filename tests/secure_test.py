"""Does the lock hold? Real OpenSSL servers, honest and dishonest ones."""
import datetime, os, socket, ssl, subprocess, sys, threading, warnings
warnings.filterwarnings('ignore')
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, padding, rsa
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); os.chdir(ROOT)
OUT = 'build/host'; os.makedirs(OUT, exist_ok=True)
D = datetime.datetime; NOW = '20261223'
name = lambda n: x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, n)])
def make(cn, key, by=None, by_key=None, ca=False, host=None, start=D(2026, 1, 1), end=D(2028, 1, 1), hash=hashes.SHA256(), pad=None, web=True, depth=None, sign=True, extra=None, must=True, mail=False):
    b = x509.CertificateBuilder().subject_name(name(cn)).issuer_name(by or name(cn)).public_key(key.public_key()).serial_number(x509.random_serial_number()).not_valid_before(start).not_valid_after(end)
    b = b.add_extension(x509.BasicConstraints(ca, depth), True)
    if ca: b = b.add_extension(x509.KeyUsage(True, False, False, False, False, sign, sign, False, False), True)
    if host: b = b.add_extension(x509.SubjectAlternativeName([x509.DNSName(h) for h in host.split()]), False)
    if host: b = b.add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH if web else ExtendedKeyUsageOID.CLIENT_AUTH]), False)
    if extra: b = b.add_extension(extra, must)
    if mail: b = b.add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.EMAIL_PROTECTION]), False)
    return b.sign(by_key or key, hash, rsa_padding=pad) if pad else b.sign(by_key or key, hash)
R = lambda n=2048: rsa.generate_private_key(65537, n)
root_key, root2_key, mid_key, bad_key = R(), ec.generate_private_key(ec.SECP384R1()), R(), R()
root = make('Test Root', root_key, ca=True)
mid = make('Test Middle', mid_key, root.subject, root_key, ca=True)
pem = lambda *c: b''.join(x.public_bytes(serialization.Encoding.PEM) for x in c)
def build(trust, exe):
    open(f'{OUT}/root.pem', 'wb').write(pem(trust))
    subprocess.run([sys.executable, 'tools/roots.py'], env={**os.environ, 'CHIRAL_TEST_ROOT': f'{OUT}/root.pem', 'ROOTS_OUT': f'{OUT}/roots.h'}, check=True, capture_output=True)
    src = open('net/x509.c').read().replace('"roots.h"', f'"{ROOT}/{OUT}/roots.h"').replace('#include "', f'#include "{ROOT}/net/').replace(f'{ROOT}/net/{ROOT}', ROOT)
    open(f'{OUT}/x509_test.c', 'w').write(src)
    subprocess.run(['gcc', '-std=gnu11', '-g', '-O1', '-w', '-fsanitize=address,undefined', '-fno-sanitize=alignment,shift', '-fno-builtin', 'tests/host/secure.c', 'net/tls.c', f'{OUT}/x509_test.c', 'kernel/crypto.c', '-o', exe], check=True)
build(root, f'{OUT}/secure'); root2 = make('Test Root 2', root2_key, ca=True, hash=hashes.SHA384()); build(root2, f'{OUT}/secure2')

def serve(chain, key, body=b'hello', ciphers=None, versions=None, spoil=None, cut=False):
    open(f'{OUT}/c.pem', 'wb').write(pem(*chain) + key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
    c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(f'{OUT}/c.pem')
    if versions: c.maximum_version = versions
    l = socket.create_server(('127.0.0.1', 0)); port = l.getsockname()[1]
    def one():
        s, _ = l.accept()
        if spoil is not None or cut:                # someone in the middle, changing one byte
            a, b = socket.socketpair(); threading.Thread(target=talk, args=(b,), daemon=True).start()
            def up():
                try:
                    while d := s.recv(9999): a.sendall(d)
                except OSError: pass
            threading.Thread(target=up, daemon=True).start()
            seen = 0
            try:
                while d := a.recv(9999):
                    if cut and seen + len(d) > 9000: s.sendall(d[:100]); s.shutdown(2); return
                    if spoil is not None and seen <= spoil < seen + len(d): d = bytearray(d); d[spoil - seen] ^= 1
                    seen += len(d); s.sendall(d)
            except OSError: pass
            try: s.shutdown(2)
            except OSError: pass
        else: talk(s)
    def talk(s):
        try:
            t = c.wrap_socket(s, server_side=True); t.recv(999); t.sendall(body); t.unwrap()
        except (OSError, ssl.SSLError): pass
        finally: s.close()
    threading.Thread(target=one, daemon=True).start()
    return port
passed = 0
def check(what, want, chain, key, host='site.test', exe='secure', now=NOW, **k):
    global passed
    r = subprocess.run([f'{OUT}/{exe}', str(serve(chain, key, **k)), host, now], capture_output=True, text=True, timeout=60)
    if not any(w in r.stdout for w in want.split('|')) or r.stderr: raise AssertionError(f'{what}: wanted {want!r}, got {r.stdout!r} {r.stderr[:1500]}')
    passed += 1; print('  pass ', what, '->', r.stdout.strip())
def leaf(key, **k): return make('site', key, k.pop('by', mid.subject), k.pop('by_key', mid_key), host=k.pop('host', 'site.test'), **k)
k, e, e3 = R(), ec.generate_private_key(ec.SECP256R1()), ec.generate_private_key(ec.SECP384R1())
print('Honest websites')
check('RSA, through a middle certificate', 'OK 5', [leaf(k), mid], k)
check('P-256', 'OK 5', [leaf(e), mid], e)
check('P-384', 'OK 5', [leaf(e3, hash=hashes.SHA384()), mid], e3)
check('RSA 4096, SHA-512', 'OK 5', [leaf(big := R(4096), hash=hashes.SHA512()), mid], big)
check('all elliptic', 'OK 5', [make('s', e, root2.subject, root2_key, host='site.test', hash=hashes.SHA384())], e, exe='secure2')
m2 = make('M2', e, root2.subject, root2_key, ca=True, hash=hashes.SHA384())
check('P-256 middle that uses SHA-384', 'OK 5', [make('s', k, m2.subject, e, host='site.test', hash=hashes.SHA384()), m2], k, exe='secure2')
check('a name for many (*.site.test)', 'OK 5', [leaf(k, host='*.site.test'), mid], k, host='www.site.test')
check('the middle certificates in a strange order', 'OK 5', [leaf(k), root, mid], k)
check('an old copy of the middle certificate comes first', 'OK 5', [leaf(k), make('Test Middle', mid_key, root.subject, root_key, ca=True, end=D(2026, 6, 1)), mid], k)
check('a big page', 'OK 700000', [leaf(k), mid], k, body=b'x' * 700000)
for i in range(6): check(f'again, with fresh keys {i + 1}', 'OK 5', [leaf(x := ec.generate_private_key(ec.SECP256R1())), mid], x)
print('Dishonest or broken ones')
check('a stranger vouches for it', 'Nobody', [make('s', k, name('Evil'), bad_key, host='site.test')], k)
check('it vouches for itself', 'Nobody', [make('site.test', k, host='site.test')], k)
check('a forged signature in our root\'s name', 'Nobody', [make('s', k, root.subject, bad_key, host='site.test')], k)
fake = make('Test Middle', bad_key, root.subject, bad_key, ca=True)
check('a forged middle certificate', 'Nobody', [leaf(k, by_key=bad_key), fake], k)
check('an ordinary website signing for others', 'Nobody', [make('s', k, name('site'), e, host='site.test'), leaf(e, host='other.test'), mid], k)
nosign = make('NoSign', e, root.subject, root_key, ca=True, sign=False)
check('a signer that may not sign', 'Nobody', [make('s', k, nosign.subject, e, host='site.test'), nosign], k)
short = make('Short', bad_key, root.subject, root_key, ca=True, depth=0); deep = make('Deep', e, short.subject, bad_key, ca=True)
check('a longer chain than its signer allows', 'Nobody', [make('s', k, deep.subject, e, host='site.test'), deep, short], k)
post = make('Mail', e, root.subject, root_key, ca=True, mail=True)
check('a signer that is only for e-mail', 'Nobody', [make('s', k, post.subject, e, host='site.test'), post], k)
tied = make('Tied', e, root.subject, root_key, ca=True, extra=x509.NameConstraints([x509.DNSName('corp.example')], None), must=False)
check('a signer that is only for other names', 'Nobody', [make('s', k, tied.subject, e, host='site.test'), tied], k)
check('the middle certificate is missing', 'Nobody', [leaf(k)], k)
check('someone else\'s name', 'different website', [leaf(k, host='bank.test'), mid], k)
check('* does not reach two words', 'different website', [leaf(k, host='*.site.test'), mid], k, host='a.b.site.test')
check('* for all of .test', 'different website', [leaf(k, host='*.test'), mid], k)
check('it has run out', 'run out', [leaf(k, end=D(2026, 6, 1)), mid], k)
check('it is not valid yet', 'not valid yet', [leaf(k, start=D(2027, 6, 1)), mid], k)
check('its signer has run out', 'run out', [leaf(k), make('Test Middle', mid_key, root.subject, root_key, ca=True, end=D(2026, 6, 1))], k)
check('not meant for websites', 'not meant', [leaf(k, web=False), mid], k)
check('a rule we do not understand', 'rule that Chiral', [leaf(k, extra=x509.NameConstraints([x509.DNSName('x')], None)), mid], k)
check('only old security (TLS 1.2)', 'does not have', [leaf(k), mid], k, versions=ssl.TLSVersion.TLSv1_2)
check('cut off half way', 'cut off', [leaf(k), mid], k, body=b'x' * 50000, cut=True)
for at in 20, 60, 130, 300, 1500, 2600, 3000: check(f'one byte changed on the way, at {at}', 'NO|then', [leaf(k), mid], k, spoil=at, body=b'x' * 3000)
print(f'All {passed} checks passed.')
