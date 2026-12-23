"""The browser, on both kinds of computer, against a small website of our own."""
import http.server, os, re, ssl, subprocess, sys, threading, time, zlib, struct
from vm import *
os.chdir(ROOT)
LIMIT_KB = 100 * 1024                       # all tabs together

def png(w, h):                              # a picture that does not pack to nothing
    rows = b''.join(b'\0' + bytes((x * 7 + y * 3 + c * 90) & 255 for x in range(w) for c in range(3)) for y in range(h))
    part = lambda k, d: struct.pack('>I', len(d)) + k + d + struct.pack('>I', zlib.crc32(k + d))
    return b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + part(b'IDAT', zlib.compress(rows, 1)) + part(b'IEND', b'')
LONG = ''.join(f'<p>Line {i} of a long page, with enough words in it to be worth reading.</p>' for i in range(300))
SITE = {
    '/': '<title>Home page</title><a href="/second">Second</a><h1>Home</h1>' + LONG + '<h2 id=low>Low down</h2>' + LONG,
    '/second': '<title>Second page</title><p>Here.<a href="/">Back home</a>',
    '/app': '<title>An app</title><div id=root></div><script>' + 'x' * 5000 + '</script>',
    '/ads': '<title>Ads</title><p>Words<script src="https://www.googletagmanager.com/gtag.js"></script><img src="https://ad.doubleclick.net/a.gif"><img src="/pic.png">',
    '/form': '<title>A form</title><form action="/find"><input name=q><input type=hidden name=kind value="a&b"><button>Go</button></form>',
    '/pictures': '<title>Pictures</title>' + ''.join(f'<p><img src="/pic.png?{i}">' for i in range(40)),
}
PICTURE, asked = png(900, 600), []
class Site(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        asked.append(self.path); path = self.path.split('?')[0]
        if path == '/jump': self.send_response(302); self.send_header('Location', '/second'); self.end_headers(); return
        body = PICTURE if path == '/pic.png' else SITE.get(path, '').encode() if path != '/find' else b'<title>Found</title>' + self.path.encode()
        if path == '/huge': body = b'<p>' + b'word ' * (9 << 20)
        self.send_response(200 if body else 404); self.send_header('Content-Type', 'image/png' if path == '/pic.png' else 'text/html'); self.send_header('Content-Length', str(len(body) or 17)); self.end_headers()
        try: self.wfile.write(body or b'<title>Nope</title>'[:17])
        except OSError: pass
    def log_message(self, *a): pass
def serve(tls=False):
    s = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Site)
    if tls:
        subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-keyout', f'{TMP}/k.pem', '-out', f'{TMP}/c.pem', '-days', '9', '-subj', '/CN=10.0.2.2', '-addext', 'subjectAltName=DNS:chiral.test'], check=True, capture_output=True)
        c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(f'{TMP}/c.pem', f'{TMP}/k.pem'); s.socket = c.wrap_socket(s.socket, server_side=True)
    threading.Thread(target=s.serve_forever, daemon=True).start()
    return s.server_address[1]

def tabs(vm):
    out = vm.run_hidden('tabs', 'KB of')
    out = out[out.rfind(' tabs\n') + 1:]
    rows = [dict(zip(('here', 'n', 'state', 'kb', 'down', 'pictures', 'blocked', 'app', 'title', 'url'), m)) for m in re.findall(r'^([* ])(\d+) (\w+) (\d+) KB, (-?\d+) down, (\d+) pictures, (\d+) blocked(, app)?\n   (.*?) *\n   (\S*)', out, re.M)]
    return rows, int(re.search(r'use (\d+) KB of', out).group(1))
def here(vm): return next(t for t in tabs(vm)[0] if t['here'] == '*')
def until(vm, test, seconds=40):
    end = time.time() + seconds
    while True:
        t = here(vm)
        if t['state'] != 'loading' and test(t): return t
        if time.time() > end: raise AssertionError(f'still {t}')
        time.sleep(.3)

for arch in sys.argv[1:] or ('x86_64', 'arm64'):
    print(arch)
    plain, locked = serve(), serve(True)
    at = f'http://10.0.2.2:{plain}'
    pc = arch == 'x86_64'
    vm = start(arch, (pc_disk if pc else new_disk)(f'web-{arch}.img', f'{ROOT}/build/{arch}/random-{arch}.drv'), memory=256, extra=(uefi() if pc else ['-device', 'ramfb', '-device', 'virtio-keyboard-device', '-device', 'virtio-mouse-device']) + ['-netdev', 'user,id=u', '-device', 'virtio-net-pci,netdev=u' if pc else 'virtio-net-device,netdev=u'])
    try:
        go = lambda u: vm.run_hidden(f'open {u}', 'chiral>')
        time.sleep(1); used = lambda: int(re.search(r'using (\d+) KB', vm.run_hidden('mem', 'heap')).group(1)); before = used()
        go('chiral:start'); time.sleep(.6); check('opens with its own start page', vm.windows()['Browser'][4] and here(vm)['title'] == 'New tab', here(vm))
        go(at + '/'); t = until(vm, lambda t: t['title'] == 'Home page'); check(f'opens a page from the internet: {t["kb"]} KB')
        x, y, w, h = vm.windows()['Browser'][:4]
        vm.click(x + 36, y + 144); until(vm, lambda t: t['title'] == 'Second page'); check('click a link')
        vm.press('alt-left'); until(vm, lambda t: t['title'] == 'Home page'); check('back')
        vm.press('alt-right'); until(vm, lambda t: t['title'] == 'Second page'); check('and forward')
        go(at + '/jump'); until(vm, lambda t: t['url'].endswith('/second')); check('follow a page that has moved')
        go(at + '/#low'); t = until(vm, lambda t: t['title'] == 'Home page' and int(t['down']) > 5000); check('jump to a place inside a page', True)
        low = t['down']
        go(at + '/app'); until(vm, lambda t: t['app']); check('know an app from a page')
        go(at + '/ads'); until(vm, lambda t: t['blocked'] == '2' and t['pictures'] == '1'); check('leave out the ads, keep the picture', not any('doubleclick' in a for a in asked))
        go(at + '/form'); until(vm, lambda t: t['title'] == 'A form'); vm.click(x + 60, y + 150); vm.type('left & right\n'); until(vm, lambda t: t['title'] == 'Found')
        check('fill in a form', '/find?q=left+%26+right&kind=a%26b' in asked, asked[-1])
        go(at + '/none'); until(vm, lambda t: t['url'].endswith('/none')); check('a page that is not there')
        go(f'https://10.0.2.2:{locked}/'); until(vm, lambda t: 'locked' or True); check('a website nobody vouches for is refused', here(vm)['title'] not in ('Home page',), here(vm))
        vm.run_hidden('write own.html <title>My own</title><h1>Hello</h1>', 'chiral>'); go('own.html'); until(vm, lambda t: t['title'] == 'My own'); check('open a page of your own')
        go(at + '/#low'); until(vm, lambda t: int(t['down']) > 5000); awake = int(here(vm)['kb'])
        vm.press('ctrl-t'); time.sleep(6); t = next(t for t in tabs(vm)[0] if t['title'] == 'Home page')
        check(f'a tab out of sight is frozen: {awake} KB, now {t["kb"]} KB', t['state'] == 'frozen' and int(t['kb']) < awake, t)
        vm.press('ctrl-w'); t = until(vm, lambda t: t['title'] == 'Home page' and t['state'] == 'awake'); check('and wakes up where you left it', t['down'] == low, (t['down'], low))
        go(at + '/huge'); time.sleep(3); t = until(vm, lambda t: True); check('a page that is too big is refused', tabs(vm)[1] < LIMIT_KB, t)
        most = 0
        go(at + '/pictures')
        for i in range(5):
            for k in range(80 if i == 4 else 14): most = max(most, tabs(vm)[1]); time.sleep(.1)
            if i < 4: vm.press('ctrl-t'); time.sleep(.3); go(at + f'/pictures?{i}')
        check(f'five tabs full of big pictures: {most // 1024} MB at most, limit {LIMIT_KB // 1024}', most <= LIMIT_KB, most)
        while vm.windows()['Browser'][4]: vm.press('ctrl-w'); time.sleep(.3)
        time.sleep(1); after = used(); check(f'close it and everything comes back: {before} KB before, {after} KB after', after < before + 700)
    finally: vm.quit()
print(f'All {count()} checks passed.')
