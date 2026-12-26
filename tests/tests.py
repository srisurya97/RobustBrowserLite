#!/usr/bin/env python3
"""Tests of the three parts, alone and together, with a small server of their own. No outside network needed."""
import http.server, importlib.util, os, struct, subprocess, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); OUT = os.path.join(HERE, '..', 'out')
spec = importlib.util.spec_from_file_location('host', os.path.join(HERE, '..', 'tools', 'host.py')); host = importlib.util.module_from_spec(spec); spec.loader.exec_module(host)
NAMES = ['END', 'TITLE', 'BLOCK', 'TEXT', 'LINK', 'LINK_END', 'ANCHOR', 'FOLD', 'FOLD_END']
bad = 0


def ok(name, good, more=''):
    global bad
    bad += not good
    print(('ok   ' if good else 'FAIL ') + name + ('' if good else f': {more}'))


def page(html, url='https://site.example/dir/page', t=40):
    r = subprocess.run([OUT + '/rbl-page'], input=url.encode() + b'\n' + (html if isinstance(html, bytes) else html.encode()), capture_output=True, timeout=t)
    out, at, d = [], 0, r.stdout
    while at + 16 <= len(d):
        ty, a, b, i, n, _ = struct.unpack('<BBHIII', d[at:at + 16]); s = d[at + 16:at + 16 + n].decode(); at += 16 + n
        out.append((NAMES[ty], a, b, i, s))
    return r, out


def net(url, *args):
    r = subprocess.run([OUT + '/rbl-net', '--ca', OUT + '/cert.pem', *args], input=url.encode() + b'\n', capture_output=True, timeout=40)
    f = r.stdout.split(b'\n', 6)
    return [x.decode('utf-8', 'replace') for x in f[:5]], f[6] if len(f) > 6 else b''


class S(http.server.BaseHTTPRequestHandler):
    seen = []
    def log_message(self, *a): pass
    def do_GET(self):
        S.seen.append(self.path); c, t, b = 200, 'text/html; charset=utf-8', b''
        if self.path == '/': b = b'<title>first</title>' + b'<p>line</p>' * 80 + b'<p><a href="/second">to the second page</a></p>' + b'<p>line</p>' * 80
        elif self.path == '/top': b = b'<title>top</title><p><a href="/second">to the second page</a></p>'
        elif self.path == '/second': b = b'<title>second</title><p>here'
        elif self.path == '/evil-title': b = b'<title>x\nask http://evil.example\r</title><p>here'
        elif self.path == '/latin': t = 'text/html; charset=iso-8859-1'; b = b'<title>caf\xe9</title><p>\x93caf\xe9\x94'
        elif self.path == '/file': t = 'application/zip'; b = b'PK' * 5000000
        elif self.path == '/big': b = b'<p>' + b'x' * (9 << 20)
        elif self.path == '/to-file': c = 302; self.redirect = 'file:///etc/passwd'
        elif self.path == '/loop': c = 302; self.redirect = '/loop'
        self.send_response(c); self.send_header('Content-Type', t); self.send_header('Content-Length', str(len(b)))
        if c == 302: self.send_header('Location', self.redirect)
        self.end_headers()
        try: self.wfile.write(b)
        except OSError: pass


srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), S); threading.Thread(target=srv.serve_forever, daemon=True).start()
AT = f'http://127.0.0.1:{srv.server_port}'

# ---- the page part ----
r, o = page(open(HERE + '/pages/structure.html').read())
text = ''.join('\n' if x[0] == 'BLOCK' else x[4] if x[0] == 'TEXT' else '' for x in o); links = [x[4] for x in o if x[0] == 'LINK']
ok('a page ends well', r.returncode == 0 and o[-1][0] == 'END', r.stderr)
ok('a title without a head is not text too', [x[4] for x in page('<title>t</title><p>a')[1] if x[0] == 'TEXT'] == ['a'])
ok('title', o[0] == ('TITLE', 0, 0, 0, 'A test & more'), o[0])
ok('spaces', '\nSome bold, code and a link over lines. Next first'.replace(' first', 'first') in text and 'first    second' in text, text)
ok('links are whole addresses', links[4:7] == ['https://site.example/dir/sub/file.zip?x=1#top', '#there', 'http://other.example/'], links)
ok('only http and https links', 'script link' in text and not [l for l in links if not l.startswith(('http://', 'https://', '#'))], links)
ok('hidden parts and scripts stay out', '\nno' not in text and 'document' not in text, text)
ok('table rows', '\nName  •  Size' in text and '\na.img  •  64 MiB' in text, text)
ok('code keeps its form', '\na\n    b  c' in text, text)
ok('lists', [(x[2], x[3]) for x in o if x[:2] == ('BLOCK', 2)] == [(1, 0), (2, 1), (2, 2)], [x for x in o if x[0] == 'BLOCK'])
ok('menu and end are folded', [x[4] for x in o if x[0] == 'FOLD'] == ['menu', 'end of the page'], [x for x in o if x[0] == 'FOLD'])
ok('anchor', ('ANCHOR', 0, 0, 0, 'there') in o)
ok('signs the fonts lack', 'There is a -> arrow and an emoji .' in text, text)
for name, h in {'empty': '', 'no tags': 'just words', 'not closed': '<p><b><i>a<table><tr><td>b', 'zero bytes': b'<p>a\0b</p>', 'broken UTF-8': b'<p>\xff\xfe\xc3</p>'}.items():
    r, o = page(h); ok('page: ' + name, r.returncode == 0 and o and o[-1][0] == 'END', r.stderr)
t = time.time(); r, o = page('<div>' * 60000 + 'deep'); ok('60,000 elements in each other: ends by itself', r.returncode in (0, 1) and o[-1][0] == 'END' and time.time() - t < 25, (r.returncode, r.stderr[-200:]))
r, o = page('<p>a</p>' * 400000); ok('a page over the limit ends there', o[-1][0] == 'END' and len(r.stdout) < 9 << 20, r.stderr[-200:])

# ---- the network part ----
f, b = net(AT + '/second'); ok('own ports refused', f[4] == 'this address is the device itself' and not S.seen, (f, S.seen))
for u in ('http://localhost:%d/' % srv.server_port, 'http://0.0.0.0:%d/' % srv.server_port, 'http://[::1]:%d/' % srv.server_port, 'http://[::ffff:127.0.0.1]:%d/' % srv.server_port, 'http://2130706433:%d/' % srv.server_port):
    f, b = net(u); ok('refused: ' + u.split(':%d' % srv.server_port)[0], f[4] and not b and not S.seen, (f, S.seen))
for u in ('file:///etc/passwd', 'ftp://127.0.0.1/', 'gopher://127.0.0.1/', '/etc/passwd', ''):
    f, b = net(u, '--own-ports'); ok('refused: ' + (u or 'nothing'), f[4] and not b, f)
f, b = net(AT + '/second', '--own-ports'); ok('fetches', f[0] == '200' and f[1] == AT + '/second' and b.startswith(b'<title>second'), f)
f, b = net(AT + '/to-file', '--own-ports'); ok('sent on to a file: refused', f[4] and b'root' not in b, f)
f, b = net(AT + '/loop', '--own-ports'); ok('sent round in circles: ends', f[4] and S.seen.count('/loop') <= 11, f)
f, b = net(AT + '/file', '--own-ports'); ok('a file is only named', f[2] == 'application/zip' and f[3] == '10000000' and not b, (f, len(b)))
f, b = net(AT + '/big', '--own-ports'); ok('a page over 8 MiB is cut', len(b) <= 8 << 20, len(b))

# ---- all together ----
v = host.View('--own-ports', AT + '/top'); ok('page on the screen', v.wait(lambda: v.pages == 1, 10) and v.title == 'top', v.title)
def text_of():   # the page's own part of the picture, without the scroll bar at its right
    b = open(v.f, 'rb').read(); return b''.join(b[y * host.W * 4:y * host.W * 4 + 680 * 4] for y in range(200, 1160))
def tap(x, y): v.say(f'touch {x} {y} 1'); time.sleep(.08); v.say(f'touch {x} {y} 0')
v.settle(); tap(200, 240); ok('a tapped link opens', v.wait(lambda: v.title == 'second', 10), v.title)
v.settle(); tap(190, 1222); ok('back', v.wait(lambda: v.title == 'top', 10), v.title)
v.settle(); tap(300, 132); ok('the address line asks for the keyboard', v.wait(lambda: v.asks, 5) and v.asks[0] == AT + '/top', v.asks)
v.say('go ' + AT + '/'); v.wait(lambda: v.title == 'first', 10); v.settle(); before = text_of()
for i in range(12): v.say(f'touch 360 {1000 - i * 33} 1'); time.sleep(.02)
v.say('touch 360 637 0'); v.settle(); there = text_of(); ok('scrolls', there != before)
v.say('go ' + AT + '/second'); v.wait(lambda: v.title == 'second', 10); v.say('back'); v.wait(lambda: v.title == 'first', 10); time.sleep(1.5); v.settle()
ok('back to the same place', text_of() == there and there != before)
v.say('go ' + AT + '/latin'); ok('older encodings', v.wait(lambda: v.title == 'café', 10), v.title)
n = len(v.asks); v.say('go ' + AT + '/evil-title'); v.wait(lambda: 'evil' in v.title, 10); ok('a title cannot speak for the browser', len(v.asks) == n and v.title.startswith('x'), (v.asks, v.title))
v.say('go ' + AT + '/file'); ok('a file says so', v.wait(lambda: v.title == 'a file, not a page', 10), v.title)
for i in range(30): v.say('go ' + AT + ('/' if i % 2 else '/second')); time.sleep(.01)
ok('quick changes', v.wait(lambda: v.title == 'first', 15) and v.p.poll() is None, v.title); v.settle()
kids = [d for d in os.listdir('/proc') if d.isdigit() and os.path.exists(f'/proc/{d}/exe') and os.path.basename(os.readlink(f'/proc/{d}/exe')) in ('rbl-page', 'rbl-net')]
ok('no part is left behind', not kids, kids)
v.say('quit'); ok('ends', v.p.wait(5) == 0)
print('all ok' if not bad else f'{bad} failed'); sys.exit(bad > 0)
