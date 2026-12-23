"""Make net/roots.h, sha512_table.h and curves.h. The roots come from Mozilla's
list (Python's certifi package), only the ones that most of the web uses."""
import certifi, hashlib, os
from cryptography import x509
from cryptography.hazmat.primitives.asymmetric import ec, rsa
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat
WANT = '''ISRG Root X1|ISRG Root X2|DigiCert Global Root CA|DigiCert Global Root G2|DigiCert Global Root G3|DigiCert High Assurance EV Root CA|DigiCert TLS RSA4096 Root G5|DigiCert TLS ECC P384 Root G5
GTS Root R1|GTS Root R2|GTS Root R3|GTS Root R4|GlobalSign Root R46|GlobalSign Root E46|GlobalSign|Amazon Root CA 1|Amazon Root CA 2|Amazon Root CA 3|Amazon Root CA 4|Starfield Services Root Certificate Authority - G2
Go Daddy Root Certificate Authority - G2|Starfield Root Certificate Authority - G2|USERTrust RSA Certification Authority|USERTrust ECC Certification Authority|COMODO RSA Certification Authority|COMODO ECC Certification Authority
Sectigo Public Server Authentication Root R46|Sectigo Public Server Authentication Root E46|SSL.com Root Certification Authority RSA|SSL.com Root Certification Authority ECC|SSL.com TLS RSA Root CA 2022|SSL.com TLS ECC Root CA 2022
IdenTrust Commercial Root CA 1|Entrust Root Certification Authority - G2|Microsoft RSA Root Certificate Authority 2017|Microsoft ECC Root Certificate Authority 2017|Certum Trusted Network CA|Baltimore CyberTrust Root'''.replace('\n', '|').split('|')
here = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'net')
extra = os.environ.get('CHIRAL_TEST_ROOT')          # tests only: also trust this one
pem = open(certifi.where(), 'rb').read()
rows, keys, found = [], b'', set()
certs = x509.load_pem_x509_certificates(pem) + (x509.load_pem_x509_certificates(open(extra, 'rb').read()) if extra else [])
for i, c in enumerate(certs):
    name = [a.value for a in c.subject if a.oid._name in ('commonName', 'organizationalUnitName')]
    cn = next((a.value for a in c.subject if a.oid._name == 'commonName'), '')
    if cn not in WANT and not (extra and c is certs[-1]): continue
    k = c.public_key()
    if isinstance(k, rsa.RSAPublicKey):
        if k.public_numbers().e != 65537: continue
        kind, data = 0, k.public_numbers().n.to_bytes((k.key_size + 7) // 8, 'big')
    elif isinstance(k, ec.EllipticCurvePublicKey) and k.curve.name in ('secp256r1', 'secp384r1'):
        kind, data = 1 + (k.curve.name == 'secp384r1'), k.public_bytes(Encoding.X962, PublicFormat.UncompressedPoint)
    else: continue
    found.add(cn)
    h = hashlib.sha256(c.subject.public_bytes()).digest()[:16]
    rows.append('    { { %s }, %d, %d, %d },   /* %s */' % (', '.join(map(str, h)), kind, len(keys), len(data), cn))
    keys += data
print(len(rows), 'roots,', len(keys), 'bytes; missing:', sorted(set(WANT) - found))
text = '/* Made by tools/roots.py. Who we trust to vouch for websites. */\n#define ROOTS %d\nstatic const struct { u8 name[16], kind; u16 at, n; } roots[ROOTS] = {   /* kind: 0 RSA, 1 P-256, 2 P-384 */\n%s\n};\nstatic const u8 root_keys[] = {\n' % (len(rows), '\n'.join(rows))
text += '\n'.join('    ' + ','.join(map(str, keys[i:i + 32])) + ',' for i in range(0, len(keys), 32)) + '\n};\n'
open(os.environ.get('ROOTS_OUT') or os.path.join(here, 'roots.h'), 'w').write(text)
if not extra:
    def primes():
        n = 2
        while True:
            if all(n % p for p in range(2, int(n ** .5) + 1)): yield n
            n += 1
    def root3(v):
        a, b = 0, 1 << 80
        while a < b:
            m = (a + b + 1) // 2
            a, b = (m, b) if m ** 3 <= v else (a, m - 1)
        return a
    g = primes()
    open(os.path.join(here, 'sha512_table.h'), 'w').write('\n'.join('    ' + ' '.join('0x%016x,' % (root3(next(g) << 192) & (1 << 64) - 1) for _ in range(4)) for _ in range(20)) + '\n')
    p256 = (0xffffffff00000001000000000000000000000000ffffffffffffffffffffffff, 0xffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551, 0x5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b, 0x6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296, 0x4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5)
    p384 = (2**384 - 2**128 - 2**96 + 2**32 - 1, 0xffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973, 0xb3312fa7e23ee7e4988e056be3f82d19181d9c6efe8141120314088f5013875ac656398d8a2ed19d2a85c8edd3ec2aef, 0xaa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7, 0x3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d7c90ea0e5f)
    for p, n, b, x, y in p256, p384: assert (y * y - (x ** 3 - 3 * x + b)) % p == 0
    open(os.path.join(here, 'curves.h'), 'w').write('    /* prime, order, b, start x, start y; for P-256, then P-384 */\n' + ''.join('    {\n' + ''.join('        { ' + ','.join(map(str, v.to_bytes(48, 'big'))) + ' },\n' for v in c) + '    },\n' for c in (p256, p384)))
