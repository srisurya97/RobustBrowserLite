#!/usr/bin/env python3
"""Tests of the three parts, alone and together, with a small server of their own. No outside network needed."""
import base64, ctypes, hashlib, http.server, random, zlib, importlib.util, os, shutil, socket, struct, subprocess, sys, tempfile, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); OUT = os.path.join(HERE, '..', 'out')
spec = importlib.util.spec_from_file_location('host', os.path.join(HERE, '..', 'tools', 'host.py')); host = importlib.util.module_from_spec(spec); spec.loader.exec_module(host)
NAMES = ['END', 'TITLE', 'BLOCK', 'TEXT', 'LINK', 'LINK_END', 'ANCHOR', 'FOLD', 'FOLD_END', 'BUTTON', 'CHECK', 'FIELD', 'IMAGE']
FETCH, GO, BUSY, URL, OPEN, REPLY, TAP, TYPE, GET, GOT = 32, 33, 34, 35, 40, 41, 42, 43, 50, 51
bad = 0; began = time.time()


def ok(name, good, more=''):
    global bad
    bad += not good
    print(('ok   ' if good else 'FAIL ') + name + ('' if good else f': {more}'))


def rec(ty, i=0, s=b'', a=0): return struct.pack('<BBHIII', ty, a, 0, i, len(s), 0) + s


class Part:
    """one of the programs, spoken to in records"""
    def __init__(self, *cmd, log=subprocess.PIPE):
        self.p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log); self.got = []; self.c = threading.Condition(); self.err = b''; self.over = False
        threading.Thread(target=self.read, daemon=True).start(); threading.Thread(target=self.errs, daemon=True).start()
    def errs(self):
        for l in self.p.stderr or (): self.err += l
    def read(self):
        while len(h := self.p.stdout.read(16)) == 16:
            ty, a, b, i, n, _ = struct.unpack('<BBHIII', h); s = self.p.stdout.read(n)
            with self.c: self.got.append((ty, a, b, i, s)); self.c.notify_all()
            self.came(ty, i, s)
        with self.c: self.over = True; self.c.notify_all()
    def came(self, ty, i, s): pass
    def say(self, *a, **k):
        try: self.p.stdin.write(rec(*a, **k)); self.p.stdin.flush()
        except OSError: pass
    def wait(self, ok, t=10):
        with self.c: self.c.wait_for(lambda: self.over or ok(), t); return ok()
    def close(self):
        try: self.p.stdin.close()
        except OSError: pass
        self.p.wait(10)


class Page(Part):
    """rbl-page with one page; web: address -> what the network would bring"""
    def __init__(self, html, url='https://site.example/dir/page', web={}, t=40, **k):
        super().__init__(OUT + '/rbl-page', **k); self.web = web; self.asked = []
        self.say(OPEN, 0, url.encode() + b'\n' + (html if isinstance(html, bytes) else html.encode())); self.wait(lambda: any(x[:2] == (BUSY, 0) for x in self.got), t)
    def came(self, ty, i, s):
        if ty == FETCH:
            head, _, body = s.partition(b'\n\n'); l = head.decode().split('\n'); self.asked.append((l[0], l[1], body.decode())); b = self.web.get(l[1])
            self.say(REPLY, i, (f'200\n{l[1]}\ntext/plain\n{len(b)}\n-\n\n{b}' if b is not None else f'404\n{l[1]}\n-\n-1\n-\n\n').encode())
    def docs(self):
        all, one = [], []
        for ty, a, b, i, s in list(self.got):
            if ty < 32: one.append((NAMES[ty], a, b, i, s.decode()))
            if ty == 0: all.append(one); one = []
        return all
    def text(self):
        d = self.docs(); return ''.join('\n' if x[0] == 'BLOCK' else x[4] if x[0] == 'TEXT' else '' for x in d[-1]) if d else ''
    def title(self): return next((x[4] for x in self.docs()[-1] if x[0] == 'TITLE'), '')
    def find(self, kind, words=''): return next((x[3] for x in self.docs()[-1] if x[0] == kind and words in x[4]), None)
    def tap(self, kind, words=''): self.say(TAP, self.find(kind, words) or 0)
    def shows(self, s, t=8): return self.wait(lambda: s in self.text(), t)
    def gone(self): return [x[4].decode() for x in self.got if x[0] == GO]


def page(html, **k):
    p = Page(html, **k); d = p.docs(); p.close(); return p, d[-1] if d else []


with tempfile.TemporaryFile() as f: p = Page('<p id=a>one<script>console.error("no"); document.getElementById("a").textContent = "two"</script>', log=f); ok('a message for a log file does not end the page', p.shows('two'), (p.p.poll(), p.text(), f.seek(0), f.read())); p.close()


def net(url, *args, script=False, first=None):
    n = Part(OUT + '/rbl-net', '--ca', OUT + '/cert.pem', *args)
    if first: n.say(GET, 1, f'GET\n{first}\n\n'.encode()); n.wait(lambda: n.got, 40); n.got.clear()
    n.say(GET, 7, f'GET\n{url}\n\n'.encode(), a=int(script)); n.wait(lambda: n.got, 40); n.close(); s = n.got[0][4] if n.got else b'\n' * 6
    head, _, body = s.partition(b'\n\n'); f = ['' if x == '-' else x for x in head.decode('utf-8', 'replace').split('\n')]
    return f + [''] * 5, body


WASM = 'AGFzbQEAAAABQAxgAABgBH9+fXwBfGAAAn9/YAJ/fwF/YAF+AX5gAX8BfGAAAX9gAX8Bf2ACf28AYAFvAW9gA39/fwF/YAF/AX4CJgQDZW52AmNiAAEDZW52A3R3bwACA2VudgFrA38AA2VudgFnA34BAxMSAwQFAgYABwcAAwcACAkKCwcHBAcCcAAEbwACBQQBAQEFBgYBfwFBBwsHkgEVBm1lbW9yeQIABXRhYmxlAQAEcmVmcwEBBWNvdW50AwIDYWRkAAIDYmlnAAMEYmFjawAEBHN3YXAABQFrAAYEYnVtcAAHBGdyb3cACARsb2FkAAkEdHJhcAAKA2RpdgALBGRlZXAADAdmb3JldmVyAA0Ea2VlcAAOBHNhbWUADwN2aWEAEANzdW0AEQNmaWIAEgkHAQBBAQsBAgrCARIHACAAIAFqCwcAIABCA34LFgAgAEJ7QwAAAD9EAAAAAAAAAkAQAAsEABABCwQAIwALCQAjAUIBfCQBCwYAIABAAAsHACAALQAACwMAAAsHACAAIAFtCwkAIAAQDEEBagsHAANADAALCwgAIAAgASYBCwQAIAALCwAgASACIAARAwALGgEBfgNAIAEgAK18IQEgAEEBayIADQALIAELBgAgABATCxwAIABBAkgEfyAABSAAQQFrEBMgAEECaxATagsLCwsBAEEICwVoZWxsbw=='   # tests/wasm.wat
DATA = bytes(range(256)) * 4096 * 6; SHA = hashlib.sha256(DATA).hexdigest()   # 6 MiB
class S(http.server.BaseHTTPRequestHandler):
    tag = '"one"'; cut = 0; slow = 0; ranges = []
    def download(self):
        """/dl/<name>: a file that can go on where it stopped; cut: the connection breaks after so many bytes, once"""
        at, r = 0, self.headers.get('Range'); S.ranges.append(r)
        if r and self.headers.get('If-Range') == S.tag and 'range' not in self.path: at = int(r[6:-1])
        elif 'badrange' in self.path and r: at = 5
        if at >= len(DATA): self.send_response(416); self.send_header('Content-Range', f'bytes */{len(DATA)}'); self.send_header('Content-Length', '0'); self.end_headers(); return
        self.send_response(206 if at else 200); self.send_header('Content-Type', 'application/zip'); self.send_header('ETag', S.tag); self.send_header('Content-Length', str(len(DATA) - at))
        if at: self.send_header('Content-Range', f'bytes {at}-{len(DATA) - 1}/{len(DATA)}')
        if 'named' in self.path: self.send_header('Content-Disposition', 'attachment; filename="../../../etc/evil\u202e.zip"'.encode().decode('latin-1'))
        self.end_headers(); end = S.cut or len(DATA); S.cut = 0
        try:
            for i in range(at, end, 65536): self.wfile.write(DATA[i:min(i + 65536, end)]); time.sleep(S.slow)
        except OSError: pass
        self.close_connection = True
    seen = []; sent = []; cookies = ''
    def log_message(self, *a): pass
    def do_POST(self): S.seen.append(self.path); S.sent.append(self.rfile.read(int(self.headers['Content-Length'])).decode()); self.page(b'<title>sent</title><p>thanks')
    def page(self, b): self.send_response(200); self.send_header('Content-Type', 'text/html'); self.send_header('Set-Cookie', 'a=b'); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
    def do_GET(self):
        S.cookies += self.headers.get('Cookie', '')
        if self.path.startswith('/dl/') and 'sha256' not in self.path: return self.download()
        S.seen.append(self.path); c, t, b = 200, 'text/html; charset=utf-8', b''
        if self.path == '/': b = b'<title>first</title>' + b'<p>line</p>' * 80 + b'<p><a href="/second">to the second page</a></p>' + b'<p>line</p>' * 80
        elif self.path == '/top': b = b'<title>top</title><p><a href="/second">to the second page</a></p>'
        elif self.path.startswith('/search?'): b = b'<title>Google Search</title><noscript><a href="/httpservice/retry/enablejs">x</a></noscript><p>If you have trouble' if 'plain' not in self.path else b'<title>results</title><p>one'
        elif self.path == '/second': b = b'<title>second</title><p>here'
        elif self.path == '/evil-title': b = b'<title>x\nask http://evil.example\r</title><p>here'
        elif self.path == '/form': b = b'<title>form</title><form action="/take?x=1" method=post><input name=q value=one><input type=hidden name=h value="2 3"><button name=b value=go>send</button></form>'
        elif self.path == '/js': b = b'<title>js</title><p id=p>no<script>fetch("/data").then(r=>r.json()).then(j=>{document.title=j.t})</script>'
        elif self.path == '/data': t = 'application/json'; b = b'{"t":"from the script"}'
        elif self.path == '/wasm': b = b'<title>wasm</title><p>no<script>const env={cb:()=>1,two:()=>[1,2],k:33,g:new WebAssembly.Global({value:"i64",mutable:true})};WebAssembly.instantiateStreaming(fetch("/m.wasm"),{env}).then(r=>{document.title="wasm says "+r.instance.exports.add(40,2)},e=>{document.title=e.message})</script>'
        elif self.path == '/m.wasm': t = 'application/wasm'; b = base64.b64decode(WASM)
        elif self.path == '/busy': b = b'<title>busy</title><p>here<script>setTimeout(()=>{for(;;);},300)</script>'
        elif self.path == '/eater': b = b'<title>eater</title><p>here<script>setTimeout(()=>{const a=[];for(;;)a.push(new Array(9999).fill(a.length))},300)</script>'
        elif self.path == '/latin': t = 'text/html; charset=iso-8859-1'; b = b'<title>caf\xe9</title><p>\x93caf\xe9\x94'
        elif self.path == '/file': t = 'application/zip'; b = b'PK' * 5000000
        elif self.path == '/big': b = b'<p>' + b'x' * (9 << 20)
        elif self.path == '/to-file': c = 302; self.redirect = 'file:///etc/passwd'
        elif self.path == '/right': b = f'<title>right</title><p><a href="/dl/a.zip">the file</a> sha256: {SHA.upper()}<p>other {"0" * 64}'.encode()
        elif self.path == '/wrong': b = f'<title>wrong</title><p><a href="/dl/b.zip">the file</a> sha256: {"0" * 64}<p>other {SHA}'.encode()
        elif self.path == '/dl/c.zip.sha256': t = 'text/plain'; b = f'{"1" * 64}  other.zip\n{SHA}  c.zip\n'.encode()
        elif self.path == '/dl/d.zip.sha256': b = f'<html>{"1" * 64}'.encode()
        elif self.path.startswith('/pic/'): f = self.path[5:].split('?')[0]; t = 'image/' + f.split('.')[-1]; b = FILES.get(f, b''); c = 200 if b else 404; time.sleep(2)
        elif self.path == '/pics': b = b'<title>pics</title><p>before<p><a href="/second"><img src="/pic/plain.jpg" width=300 height=150 alt="a flag"></a><p>between<p><img src="/pic/none.png" alt="words instead"><p>after<p id=end>'
        elif self.path == '/late': b = b'<title>late</title>' + b'<p><img src="/pic/plain.png?1">' + b'<p>line</p>' * 30 + b'<p><a href="/second">to the second page</a></p>' + b'<p>line</p>' * 30
        elif self.path == '/clock': b = b'<title>clock</title><p>here<script>let n=0;setInterval(()=>fetch("/tick?"+ ++n),100)</script>'
        elif self.path.startswith('/tick'): S.ticks = self.path[6:]
        elif self.path == '/swap': b = b'<title>swap</title><p>here<script>setTimeout(()=>location.href="/dl/one.zip",100);setTimeout(()=>location.href="/dl/two.zip",900)</script>'
        elif self.path == '/loop': c = 302; self.redirect = '/loop'
        self.send_response(c); self.send_header('Content-Type', t); self.send_header('Content-Length', str(len(b)))
        if c == 302: self.send_header('Location', self.redirect)
        self.end_headers()
        try: self.wfile.write(b)
        except OSError: pass


srv = http.server.ThreadingHTTPServer(('0.0.0.0', 0), S); threading.Thread(target=srv.serve_forever, daemon=True).start()
AT = f'http://127.0.0.1:{srv.server_port}'

# ---- the page part ----
r, o = page(open(HERE + '/pages/structure.html').read())
text = ''.join('\n' if x[0] == 'BLOCK' else x[4] if x[0] == 'TEXT' else '' for x in o); links = [x[4] for x in o if x[0] == 'LINK']
ok('a page ends well', o and o[-1][0] == 'END' and r.p.returncode == 0, r.err)
ok('a title without a head is not text too', [x[4] for x in page('<title>t</title><p>a')[1] if x[0] == 'TEXT'] == ['a'])
ok('title', o[0] == ('TITLE', 0, 0, 0, 'A test & more'), o[0])
ok('spaces', '\nSome bold, code and a link over lines. Nextfirstsecond' in text and 'one    two    three' in text, text)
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
    r, o = page(h); ok('page: ' + name, r.p.returncode == 0 and o and o[-1][0] == 'END', r.err)
t = time.time(); r, o = page('<div>' * 60000 + 'deep'); ok('60,000 elements in each other: ends by itself', r.p.returncode is not None and time.time() - t < 45, (r.p.returncode, r.err[-200:]))
r, o = page('<p>a</p>' * 400000); ok('a page over the limit ends there', o and o[-1][0] == 'END' and len(o) <= 200001, (len(o), r.err[-200:]))

# ---- scripts, taps, forms ----
JS = """<title>t</title><main><p id=p>old</p><button id=b>press</button><a href="/x" id=l>a link</a><label><input type=checkbox id=c>tick</label>
<form action="/find"><input name=q id=q><select name=s><option value=1>one<option value=2>two</select><input type=password name=w><button>go</button></form>
<details id=d><summary>more</summary><p>inside</p></details></main><script>
const $ = i => document.getElementById(i), say = s => $('p').textContent = s; let n = 0; say('new');
$('b').onclick = () => say('pressed ' + ++n); $('c').onchange = () => say('ticked ' + $('c').checked + document.querySelectorAll('input:checked').length);
$('l').addEventListener('click', e => { e.preventDefault(); say('link taken'); }); $('q').oninput = e => say('typed ' + e.target.value);
$('d').ontoggle = () => say('fold ' + $('d').open);</script>"""
p = Page('<div id=a>folded</div><div id=b>gone</div><script>document.getElementById("a").hidden = "until-found"; document.getElementById("b").hidden = true</script>'); ok('folded until found: shown', p.wait(lambda: 'gone' not in p.text()) and 'folded' in p.text(), p.text()); p.close()
LONG = '<title>long</title><p>first words <button>no</button><main><p id=p>old</p><ol>' + '<li>item of a long list, with a <a href="/x">link</a></li>' * 6000 + '</ol><p>last words</main><script>document.getElementById("p").textContent = "new"</script>'
p = Page(LONG); p.shows('new'); d = p.docs(); n = [x[3] for x in d[-1] if x[0] == 'BLOCK' and x[1] == 2]; say = lambda r: ''.join(x[4] for x in r if x[0] == 'TEXT')
ok('a long page: its beginning first', len(d) > 1 and 'old' in say(d[0]) and 'last words' not in say(d[0]) and not [x for x in d[0] if x[0] == 'BUTTON'], [len(x) for x in d])
ok('then all of it', 'new' in say(d[-1]) and 'last words' in say(d[-1]) and n == list(range(1, 6001)), (n[:3], n[-3:])); p.close()
p = Page(JS); ok('a script changes the page', p.shows('new') and 'old' not in p.text(), p.text())
p.tap('BUTTON', 'press'); one = p.shows('pressed 1'); p.tap('BUTTON', 'press'); ok('a button', one and p.shows('pressed 2'), p.text())
p.tap('CHECK'); ok('a tick box, and what selectors say of it', p.shows('ticked true1') and [x[1] for x in p.docs()[-1] if x[0] == 'CHECK'] == [1], p.text())
p.tap('LINK', '/x'); ok('a link its script takes', p.shows('link taken') and not p.gone(), (p.text(), p.gone()))
p.tap('BUTTON', 's: one'); p.shows('two', 5); d = p.docs()[-1]; p.say(TAP, next((d[k - 1][3] for k, x in enumerate(d) if x[0] == 'TEXT' and x[4] == 'two'), 0)); ok('a choice', p.wait(lambda: p.find('BUTTON', 's: two'), 5), p.docs()[-1])
p.say(TYPE, p.find('FIELD', 'q'), 'a b&c=é'.encode()); ok('a form is sent as browsers do', p.wait(p.gone) and p.gone()[0].startswith('GET\nhttps://site.example/find?q=a+b%26c%3D%C3%A9&s=2&w=\n'), p.gone()); ok('typing is told to the page', p.shows('typed a b'), p.text())
ok('no script errors', not p.err, p.err); p.close(); ok('ends when the view goes', p.p.returncode == 0)
p = Page('<p id=p>a</p><script src="/one.js"></script><script type=module>import {x} from "./two.js"; const r = await fetch("/data"); document.getElementById("p").textContent += x + await r.text() + new TextDecoder().decode(new TextEncoder().encode("é😀")).length</script>', web={'https://site.example/one.js': 'document.getElementById("p").textContent += "b"', 'https://site.example/dir/two.js': 'export const x = "c"', 'https://site.example/data': 'd'})
ok('scripts from outside, modules, fetch, text codes', p.shows('abcd3'), (p.text(), p.asked, p.err)); p.close()
p = Page("""<p id=p>-</p><script>
const out = [], say = f => { let r; try { r = f(); } catch (e) { r = e.name; } out.push(typeof r === 'bigint' ? r + 'n' : String(r)); };
const A = Uint8Array.from(atob('""" + WASM + """'), c => c.charCodeAt(0)), g = new WebAssembly.Global({value: 'i64', mutable: true}, 10n);
let E, b; const env = {cb: n => { if (n === 1) E.grow(1); if (n === 2) throw new TypeError('mine'); return n === 3 ? E.add(20, 3) + E.back(0) : 4.5; }, two: () => [1, 2], k: 33, g};
say(() => typeof WebAssembly); say(() => [WebAssembly.validate(A), WebAssembly.validate(A.slice(0, 200))]);
say(() => new WebAssembly.Module(new Uint8Array(9))); say(() => new WebAssembly.Instance(new WebAssembly.Module(A), {env: {}}));
E = new WebAssembly.Instance(new WebAssembly.Module(A), {env}).exports; b = E.memory.buffer;
say(() => E.add(40, 2)); say(() => E.big(-7n)); say(() => E.swap()); say(() => (E.bump(), g.value)); say(() => new TextDecoder().decode(new Uint8Array(b, 8, 5)));
say(() => b.transfer()); say(() => [E.back(1), b.byteLength, E.memory.buffer.byteLength, E.load(8)]); say(() => E.back(2)); say(() => E.back(3));
say(() => E.trap()); say(() => E.load(1e8)); say(() => E.deep(1)); say(() => E.via(1, 5, 6)); say(() => { const o = {}; E.keep(0, o); return E.refs.get(0) === o; });
say(() => new WebAssembly.Memory({initial: 60000})); say(() => E.sum(100000));
document.getElementById('p').textContent = out.join(' ');
setTimeout(() => { try { E.forever(); } catch { document.getElementById('p').textContent = 'caught'; } }, 500); setTimeout(() => { document.getElementById('p').textContent = 'alive ' + E.add(1, 2); }, 600);
</script>""")
WANT = 'object true,false CompileError LinkError 42 -21n 1,2 11n hello TypeError 4.5,0,131072,104 TypeError 27.5 RuntimeError RuntimeError RangeError 11 true RangeError 5000050000n'
ok('WebAssembly: calls both ways, memory, tables, errors, limits', p.shows(WANT), p.text() + p.err.decode()[-300:])
time.sleep(1); p.say(TAP, 0); ok('a module that never ends is stopped, the page goes on', p.shows('alive 3', 40), p.text()); p.close()
p = Page("""<p id=p></p><script>const l = [typeof std, typeof os, typeof __host, typeof require, typeof process, typeof bjson]; localStorage.a = 1; l.push(localStorage.a, document.cookie = 'a=b');
for (const u of ['https://bank.example/', 'file:///x', '//other.example/']) try { history.pushState(0, '', u); l.push('moved'); } catch { l.push('kept'); } document.getElementById('p').textContent = l</script>""")
ok('nothing of the system in reach, no foreign address shown', p.shows('undefined,undefined,undefined,undefined,undefined,undefined,1,a=b,kept,kept,kept') and not [x for x in p.got if x[0] == URL], (p.text(), p.err)); p.close()
p = Page('''<p id=p></p><script type=module>const l = [], t = (n, f) => { try { const r = f(); l.push(n + (r === undefined ? '' : '=' + r)); } catch (e) { l.push(n + '!' + e.message); } };
t('date', () => new Date(2026, 0, 2, 3).toISOString() + new Date().getTimezoneOffset()); t('text', () => new Date(0).toString().length > 9 && new Date(0).toLocaleString().length > 5 && Date.parse('26 Dec 2026') > 0);
t('random', () => Math.random() < 1 && crypto.getRandomValues(new Uint8Array(9)).length); t('uuid', () => crypto.randomUUID().length);
t('big', () => (3n ** 9999n).toString().length); t('memory', () => { let a = []; for (let i = 0; i < 40; i++) a = new Uint8Array(4 << 20); return a.length; }); t('sort', () => Array.from({length: 1e5}, () => Math.random()).sort()[0] < 1);
t('regex', () => /(\\p{L}+)$/u.exec('ab é')[1]); t('deep', () => { const f = n => f(n + 1); try { f(0); } catch { return 'caught'; } }); t('clone', () => structuredClone({a: [1]}).a[0]); t('gc', () => { new FinalizationRegistry(() => 0).register({}, 1); return new WeakRef({}).deref() !== 0; });
document.getElementById('p').textContent = l.join(' ');</script>'''); p.wait(lambda: 'gc' in p.text(), 20)
ok('the engine lives under the lock, whatever a script uses', 'gc=true' in p.text() and '!' not in p.text() and 'date=2026-01-02T03:00:00.000Z0 ' in p.text() and p.p.poll() is None, (p.text(), p.err, p.p.poll())); p.close()
p = Page('<p id=p>a</p><button id=b>x</button><script>for (let i = 0; i < 500; i++) setInterval(() => p.textContent = Math.random(), 0); b.onclick = () => document.title = "still here"</script>'.replace('p.t', 'document.getElementById("p").t').replace('b.on', 'document.getElementById("b").on'))
time.sleep(2); k = len(p.docs()); p.tap('BUTTON', 'x'); ok('500 endless timers: taps still arrive, few new pictures', p.wait(lambda: p.title() == 'still here', 10) and k < 40, (k, p.title())); p.close()
t = time.time(); p = Page('<p>first</p><script>for (;;);</script><script>document.title = "after"</script>', t=60); ok('an endless loop is stopped', p.wait(lambda: p.title() == 'after', 10) and 15 < time.time() - t < 45, (p.title(), time.time() - t)); p.close()
p = Page('<p>first</p><script>const a = []; for (;;) a.push(new Array(9999).fill(a.length))</script>', t=60); ok('a script that eats memory: the text stays', 'first' in p.text(), (p.text(), p.err[-200:])); p.close()

# ---- the network part ----
f, b = net(AT + '/second'); ok('own ports refused', f[4] == 'this address is not for a page' and not S.seen, (f, S.seen))
for u in ('http://localhost:%d/' % srv.server_port, 'http://0.0.0.0:%d/' % srv.server_port, 'http://[::1]:%d/' % srv.server_port, 'http://[::ffff:127.0.0.1]:%d/' % srv.server_port, 'http://2130706433:%d/' % srv.server_port):
    f, b = net(u); ok('refused: ' + u.split(':%d' % srv.server_port)[0], f[4] and not b and not S.seen, (f, S.seen))
for u in ('file:///etc/passwd', 'ftp://127.0.0.1/', 'gopher://127.0.0.1/', '/etc/passwd', ''):
    f, b = net(u, '--own-ports'); ok('refused: ' + (u or 'nothing'), f[4] and not b, f)
HOME = f'http://{socket.gethostbyname(socket.gethostname())}:{srv.server_port}'
f, b = net(HOME + '/second', script=True); ok("a page from outside cannot reach the network at home", f[4] and not b and not S.seen, (HOME, f, S.seen))
f, b = net(HOME + '/second', script=True, first=HOME + '/top'); ok('a page from home can', f[0] == '200' and b, f)
f, b = net(AT + '/second', '--own-ports'); ok('fetches', f[0] == '200' and f[1] == AT + '/second' and b.startswith(b'<title>second'), f)
f, b = net(AT + '/to-file', '--own-ports'); ok('sent on to a file: refused', f[4] and b'root' not in b, f)
f, b = net(AT + '/loop', '--own-ports'); ok('sent round in circles: ends', f[4] and S.seen.count('/loop') <= 11, f)
f, b = net(AT + '/file', '--own-ports'); ok('a file is only named', f[2] == 'application/zip' and f[3] == '10000000' and not b, (f, len(b)))
f, b = net(AT + '/big', '--own-ports'); ok('a page over 8 MiB is cut', len(b) <= 8 << 20 and f[4] == 'larger than 8 MiB', (len(b), f))

# ---- pictures: the decoder alone ----
PIC, PIXELS = 44, 36
class Pics(Part):
    def __init__(self): super().__init__(OUT + '/rbl-page', '--pictures'); self.n = 0
    def show(self, b, hint=0, column=656, tall=2560, ground='000000', t=15):
        self.n += 1; n = self.n; self.say(PIC, n, f'{hint} {column} {tall} {ground}\n'.encode() + b); self.wait(lambda: any(x[3] == n for x in self.got), t); s = next((x[4] for x in self.got if x[3] == n), None); self.got.clear()
        if not s: return s
        w, h = struct.unpack('<HH', s[:4]); return w, h, s[4:]
def at(r, x, y): v = struct.unpack_from('<H', r[2], (int(y * r[1]) * r[0] + int(x * r[0])) * 2)[0]; return v >> 11 << 3, (v >> 5 & 63) << 2, (v & 31) << 3
def near(c, want): return all(abs(a - b) < 26 for a, b in zip(c, want))
def flag(r): return near(at(r, .2, .3), (220, 30, 30)) and near(at(r, .8, .3), (30, 30, 220)) and near(at(r, .5, .95), (30, 200, 30))
FILES = {f: open(f'{HERE}/pictures/{f}', 'rb').read() for f in os.listdir(HERE + '/pictures')}; d = Pics()
for f in ('plain.jpg', 'progressive.jpg', 'plain.webp', 'plain.png', 'palette.png', 'large.jpg'): r = d.show(FILES[f]); ok('picture: ' + f, r and r[:2] == (656, 328) and flag(r), r and (r[:2], at(r, .2, .3), at(r, .8, .3), at(r, .5, .95)))
r = d.show(FILES['plain.png'], hint=60); ok('smaller', r and r[:2] == (120, 60) and flag(r), r and r[:2]); r = d.show(FILES['plain.png'], hint=300, column=2000); ok('larger', r and r[:2] == (600, 300) and flag(r), r and r[:2])
for f in ('logo.png', 'logo.webp'): r = d.show(FILES[f]); w = d.show(FILES[f], ground='ffffff'); ok('a black logo is seen on black and on white: ' + f, r and w and near(at(r, .5, .5), (0, 0, 0)) and at(r, .02, .02)[0] > 200 and at(w, .02, .02)[0] > 240, r and (at(r, .5, .5), at(r, .02, .02)))
ok('what it cannot show it says', all(d.show(b) == b'' for b in (FILES['moving.webp'], b'', b'GIF89a' + bytes(50), b'<svg/>', FILES['plain.png'][:60], FILES['plain.webp'][:90])) and d.p.poll() is None)
def png(w, h, rows=b'', kind=2, lace=0): p = lambda t, b: struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b)); return b'\x89PNG\r\n\x1a\n' + p(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, kind, 0, 0, lace)) + p(b'IDAT', zlib.compress(rows, 9)) + p(b'IEND', b'')
t = time.time(); r = [d.show(png(20000, 20000, bytes(60001 * 200))), d.show(png(2**31 - 1, 2**31 - 1)), d.show(png(15000, 15000, bytes(3 << 20), lace=1)), d.show(png(60, 20000, bytes(181 * 20000)))]; ok('pictures of absurd sizes', d.p.poll() is None and time.time() - t < 30 and r[:3] == [b''] * 3, ([x and len(x) for x in r], time.time() - t))
random.seed(1); died = 0; t = time.time()
for i in range(1500):
    b = bytearray(FILES[random.choice(['plain.jpg', 'progressive.jpg', 'plain.webp', 'logo.webp', 'plain.png', 'cmyk.jpg', 'moving.webp'])])
    for _ in range(random.choice([1, 3, 20])): b[random.randrange(len(b))] = random.randrange(256)
    if random.random() < .2: b = b[:random.randrange(len(b))]
    if d.show(bytes(b)) is None or d.p.poll() is not None: died += 1; d.close(); d = Pics()
ok('1500 damaged pictures', not died, died)
st = dict(l.split(':\t') for l in open(f'/proc/{d.p.pid}/status').read().split('\n') if ':\t' in l); ok('its lock', st['Seccomp'] == '2' and st['NoNewPrivs'] == '1' and st['CapEff'].strip('0') == '' and '28101' in st['Uid'], st); r = d.show(FILES['plain.jpg']); d.close(); ok('and it still works after all that', r and flag(r))

# ---- the lock: what a part taken over by a page can still do ----
def escape(part, what): r = subprocess.run([OUT + '/escape', part, what], capture_output=True, timeout=20); return r.returncode, r.stdout
SIGSYS = -31; ok('the lock lets a part live', escape('page', 'nothing') == escape('net', 'nothing') == (0, b'OUT\n'), escape('page', 'nothing'))
for what in ['read a file', 'read a file by ..', 'write a file', 'see processes', 'open a device', 'make a device', 'start a program', 'fork', 'make code', 'turn data into code', 'a socket', 'a raw socket', 'a kernel socket',
             'become root', 'kill', 'watch another program', "read another's memory", 'mount', 'leave the root', 'a world of its own', 'io_uring', 'bpf', 'a file in memory', 'restart the phone', "adb's port"]:
    r = escape('page', what); ok(f'page part, ended: {what}', r == (SIGSYS, b''), r)
    if what in ('a socket', "adb's port"): continue
    r = escape('net', what); ok(f'network part, ended or refused: {what}', r == (SIGSYS, b'') or (r == (1, b'no\n') and ('read' in what or 'see' in what or what == 'open a device')), r)
abi = ctypes.CDLL(None, use_errno=True).syscall(444, None, 0, 1)
if abi >= 4: r = escape('net', "adb's port"); ok("network part: adb's port", r == (1, b'no\n'), r)
else: print("--   network part: adb's port: this kernel has no Landlock, only rbl-net's own check holds")
p = Page('<p>x</p>'); st = open(f'/proc/{p.p.pid}/status').read()
ok('the page part: own user, no rights, filter on, an empty root, no network', 'Uid:\t28101\t28101\t28101\t28101' in st and 'CapEff:\t0000000000000000' in st and 'CapBnd:\t0000000000000000' in st and 'NoNewPrivs:\t1' in st and 'Seccomp:\t2' in st
   and os.listdir(f'/proc/{p.p.pid}/root/') == [] and 'eth0' not in open(f'/proc/{p.p.pid}/net/dev').read() and 'eth0' in open('/proc/net/dev').read() and sorted(os.listdir(f'/proc/{p.p.pid}/fd')) == ['0', '1', '2'], st); p.close()

# ---- a page part that is no longer ours sends rubbish: the view must live ----
fake = tempfile.mkdtemp()
for f in ('rbl-view', 'rbl-net', 'cert.pem'): shutil.copy(f'{OUT}/{f}', fake)
with open(fake + '/rbl-page', 'w') as f: f.write("""#!/usr/bin/python3 -I
import os, random, struct, sys, time
random.seed(int(open('%s/seed').read())); w = lambda b: os.write(1, b)
os.read(0, 100)
for _ in range(400):
    if '--pictures' in sys.argv: t = 36; s = struct.pack('<HH', random.choice([0, 1, 5, 656, 65535]), random.choice([0, 1, 5, 65535])) + bytes(random.choice([0, 2, 50, 6560])); w(struct.pack('<BBHIII', t, 0, 0, random.choice([0, 0, 1, 9, 2**31]), len(s) if random.random() < .97 else 2**32 - 1, 0) + s); continue
    t = random.choice([*range(13), 12, 12, 32, 33, 34, 35, 36, 77, 255]); s = random.choice([b'', b'x' * 30, bytes(random.randrange(256) for _ in range(40)), b'GET\\nhttp://[::1]:1/\\n\\n', '\u202e\U0001f600'.encode(), b'\\xf0\\x9f', b'a\\0b\\n\\n', b'9 9\\n%s/pic/plain.png\\nwords', b'2147483647 -1\\n%s/pic/logo.png\\n', b'0 0\\n%s/pic/large.jpg\\nx'])
    n = len(s) if random.random() < .97 else random.choice([0, 1, 2**31, 2**32 - 1, 9 << 20])
    w(struct.pack('<BBHIII', t, random.randrange(256), random.choice([0, 1, 6, 65535]), random.choice([0, 1, 5, 2**32 - 1]), n, 0) + s)
w(bytes(16)); time.sleep(1)
""" % (fake, AT, AT, AT))
os.chmod(fake + '/rbl-page', 0o755); real, host.OUT = host.OUT, fake; dead = []
for seed in range(40):
    open(fake + '/seed', 'w').write(str(seed))
    if seed % 10 == 0: v = host.View('--own-ports', AT + '/top')
    else: v.say('go ' + AT + '/second')
    time.sleep(.35); v.say('touch 300 400 1'); v.say('touch 300 400 0'); time.sleep(.05)
    if v.p.poll() is not None: dead.append((seed, v.p.returncode)); v = host.View('--own-ports', AT + '/top')
    if v.broken: dead.append((seed, 'broken letters'))
    if seed % 10 == 9: v.say('quit'); v.p.wait(5)
host.OUT = real; shutil.rmtree(fake); ok('the view lives through 40 pages of rubbish', not dead, dead); S.seen.clear(); began = time.time()

r, o = page('''<img src=a.png width=300 height=200 alt=one><img src=b.svg alt=two><img src="data:image/gif;base64,AAAA" data-src="c.jpg"><picture><source type=image/avif srcset=d.avif><source type=image/webp srcset="d1.webp 320w, d2.webp 800w, d3.webp 2000w"><img src=d.jpg></picture>
<a href=/x title=label><img src=e.png></a><img src=f.png width=16 height=16 alt=icon><img src="javascript:x" alt=js><img src="file:///etc/passwd" alt=file>'''); P = [x[4].split('\n') for x in o if x[0] == 'IMAGE']
ok('which pictures, and which of their sizes', P == [['300 200', 'https://site.example/dir/a.png', 'one'], ['0 0', 'https://site.example/dir/c.jpg', ''], ['0 0', 'https://site.example/dir/d2.webp', ''], ['0 0', 'https://site.example/dir/e.png', 'label']] and all(w in ''.join(x[4] for x in o if x[0] == 'TEXT') for w in ('two', 'icon', 'js', 'file')), P)

# ---- all together ----
v = host.View('--own-ports', '--paced', '--framed', AT + '/top'); v.wait(lambda: v.title == 'top', 10); time.sleep(1); n = v.n; v.say('go ' + AT + '/second'); time.sleep(.1); v.say('shown'); v.wait(lambda: v.title == 'second', 10)
ok('two pictures, one after the other', n and os.path.getsize(v.f) == 720 * 1280 * 8, (n, os.path.getsize(v.f))); v.say('back'); v.wait(lambda: v.title == 'top', 10); ok('back on the first page leads home', not v.homes and (v.say('back') or v.wait(lambda: v.homes, 5)), v.homes); v.p.kill(); v.p.wait()
v = host.View('--own-ports', AT + '/top'); ok('page on the screen', v.wait(lambda: v.pages == 1, 10) and v.title == 'top', v.title)
def text_of():   # the page's own part of the picture, without the scroll bar at its right
    b = open(v.f, 'rb').read(); return b''.join(b[y * host.W * 4:y * host.W * 4 + 680 * 4] for y in range(100, 960))
def tap(x, y): v.say(f'touch {x} {y} 1'); time.sleep(.08); v.say(f'touch {x} {y} 0')
v.settle(); tap(200, 138); ok('a tapped link opens', v.wait(lambda: v.title == 'second', 10), v.title)
v.settle(); tap(190, 1222); ok('back', v.wait(lambda: v.title == 'top', 10), v.title)
v.settle(); tap(300, 1120); ok('the address line asks for the keyboard', v.wait(lambda: v.asks, 5) and v.asks[0] == AT + '/top', v.asks)
v.say('go ' + AT + '/'); v.wait(lambda: v.title == 'first', 10); v.settle(); before = text_of()
for i in range(12): v.say(f'touch 360 {1000 - i * 33} 1'); time.sleep(.02)
v.say('touch 360 637 0'); v.settle(); there = text_of(); ok('scrolls', there != before)
v.say('go ' + AT + '/second'); v.wait(lambda: v.title == 'second', 10); v.say('back'); v.wait(lambda: v.title == 'first', 10); time.sleep(1.5); v.settle()
ok('back to the same place', text_of() == there and there != before)
v.say('go ' + AT + '/latin'); ok('older encodings', v.wait(lambda: v.title == 'café', 10), v.title)
n = len(v.asks); v.say('go ' + AT + '/evil-title'); v.wait(lambda: 'evil' in v.title, 10); ok('a title cannot speak for the browser', len(v.asks) == n and v.title.startswith('x'), (v.asks, v.title))
v.say('go ' + AT + '/file'); ok('a file is offered, the page stays', v.wait(lambda: v.offers == ['file'], 10) and 'evil' in v.title, (v.offers, v.title))
G = AT.replace('127.0.0.1', 'www.google.test')
for name, u in (('no results', '/search?hl=en&q=line%C3%A4+os%26x&sa=1'), ('robot check', '/sorry/index?continue=http://www.google.test/search%3Fhl%3Den%26q%3Dline%25C3%25A4%2Bos%2526x%26sa%3D1&q=EgTx')):
    v.say('go ' + AT + '/second'); v.wait(lambda: v.title == 'second', 10); v.say('go ' + G + u); there = v.wait(lambda: 'does not work' in v.title, 10); v.settle(); n = len(v.asks)
    for y in range(230, 420, 30): tap(200, y); time.sleep(.1)
    v.settle(); time.sleep(3); tap(300, 1120); v.wait(lambda: len(v.asks) > n, 5); ok('a search Google refuses goes on elsewhere: ' + name, there and v.asks[-1].startswith('https://search.brave.com/search?q=line%C3%A4+os%26x'), (v.title, v.asks[-1:]))
v.say('go ' + G + '/search?q=plain'); ok('one it answers is shown', v.wait(lambda: v.title == 'results', 10), v.title)
v.say('go ' + AT + '/js'); ok('a page with a script, all together', v.wait(lambda: v.title == 'from the script', 10), v.title)
v.say('go ' + AT + '/wasm'); ok('a WebAssembly module from the network, all together', v.wait(lambda: v.title == 'wasm says 42', 10), v.title)
v.say('go ' + AT + '/form'); v.wait(lambda: v.title == 'form', 10); v.settle(); tap(300, 148); ok('a tapped field asks for the keyboard', v.wait(lambda: v.edits, 5) and v.edits[-1].endswith(' one'), v.edits)
v.say(f'type {v.edits[-1].split()[0]} zwei' if v.edits else 'x'); ok('a form that posts', v.wait(lambda: v.title == 'sent', 10) and S.sent == ['q=zwei&h=2+3&b=go'] and '/take?x=1' in S.seen, (v.title, S.sent))
v.say('go ' + AT + '/second'); v.wait(lambda: v.title == 'second', 10); ok('no cookies', not S.cookies, S.cookies)
for bad_one in ('/busy', '/eater'):
    v.say('go ' + AT + bad_one); v.wait(lambda: v.title == bad_one[1:], 10); time.sleep(1.5); v.say('go ' + AT + '/top'); ok('away from a page that hangs: ' + bad_one, v.wait(lambda: v.title == 'top', 10), v.title)
for i in range(30): v.say('go ' + AT + ('/' if i % 2 else '/second')); time.sleep(.01)
ok('quick changes', v.wait(lambda: v.title == 'first', 15) and v.p.poll() is None, v.title); v.settle()

# ---- downloads ----
DL = '/tmp/downloads'
def here(): return sorted(os.listdir(DL))
def whole(n): return os.path.exists(f'{DL}/{n}') and open(f'{DL}/{n}', 'rb').read() == DATA
def offer(path, title=None):
    n = len(v.offers); v.say('go ' + AT + path)
    if title: v.wait(lambda: v.title == title, 10); v.settle(); tap(100, 108)
    return v.wait(lambda: len(v.offers) > n, 10)
def yes(): time.sleep(.7); tap(510, 1176)
def get(path, title=None, cut=0): n = len(v.saved); offer(path, title); S.cut = cut; yes(); v.wait(lambda: len(v.saved) > n, 30); return v.saved[-1] if len(v.saved) > n else None
offer('/dl/no.zip'); time.sleep(.7); tap(190, 1176); time.sleep(.4); ok('"not now" writes nothing', here() == [], here())
got = get('/right', 'right'); ok('download, checksum beside the link', got == f'right {DL}/a.zip' and whole('a.zip') and here() == ['a.zip'], (got, here()))
got = get('/wrong', 'wrong'); ok('a wrong checksum beside the link counts, not another one', got == f'wrong {DL}/b.zip', got)
got = get('/dl/c.zip'); ok('checksum from the site, the line of this file', got == f'right {DL}/c.zip', got)
got = get('/dl/d.zip'); ok('a page is no checksum', got == f'unknown {DL}/d.zip', got)
got = get('/dl/a.zip'); ok('a taken name gets a number', got == f'unknown {DL}/a (2).zip' and whole('a (2).zip'), got)
got = get('/dl/named'); ok('a name cannot leave the folder', got and os.path.dirname(got[8:]) == DL and '\u202e' not in got and not got[8:].split('/')[-1].startswith('.'), got)
got = get('/dl/%2e%2e%2f%2e%2e%2fx.zip'); ok('nor in the address', got and os.path.dirname(got[8:]) == DL, got)
os.symlink('/etc/passwd', DL + '/e.zip.part'); was = open('/etc/passwd').read(); got = get('/dl/e.zip'); ok('a link in the folder is not followed', got == f'unknown {DL}/e (2).zip' and open('/etc/passwd').read() == was, got); os.unlink(DL + '/e.zip.part')
S.ranges.clear(); got = get('/dl/f.zip', cut=2 << 20); ok('a broken connection goes on where it stopped', got == f'unknown {DL}/f.zip' and whole('f.zip') and S.ranges[-1] == f'bytes={2 << 20}-', (got, S.ranges))
S.ranges.clear(); got = get('/dl/norange.zip', cut=2 << 20); ok('a server that cannot go on: from the start', whole('norange.zip') and f'bytes={2 << 20}-' in S.ranges, (got, S.ranges))
offer('/dl/changed.zip'); S.cut = 2 << 20; yes(); time.sleep(.5); S.tag = '"two"'; ok('another file by now: from the start', v.wait(lambda: v.saved[-1].endswith('changed.zip'), 20) and whole('changed.zip'), v.saved[-1])
offer('/dl/badrange.zip'); S.cut = 2 << 20; yes(); time.sleep(.5); time.sleep(6); ok('an answer from another place is not taken', not os.path.exists(DL + '/badrange.zip'), here())
v.say('back'); tap(300, 1026); time.sleep(.5)
S.slow = .02; offer('/dl/g.zip'); yes(); time.sleep(1); v.say('quit'); v.p.wait(5); part = os.path.getsize(DL + '/g.zip.part'); S.slow = 0; S.ranges.clear()
ok('its beginning stays when the browser ends', 0 < part < len(DATA) and 'g.zip.part.txt' in here(), here())
v = host.View('--own-ports', AT + '/top'); v.wait(lambda: v.title == 'top', 10); v.settle(); n = len(v.saved); tap(300, 1026); time.sleep(.5); tap(200, 458); v.wait(lambda: len(v.saved) > n, 20); got = v.saved[-1] if v.saved else None; ok('and goes on after a restart', got == f'unknown {DL}/g.zip' and whole('g.zip') and f'bytes={part}-' in S.ranges and not [n for n in here() if n.startswith('g.zip.')], (got, part, S.ranges, here()))
v.say('back'); time.sleep(.3)
# RobustBoot shows another screen: everything goes on, nothing is drawn
S.slow = .02; n = len(v.saved); offer('/dl/bg.zip'); yes(); time.sleep(.5); v.say('go ' + AT + '/clock'); v.wait(lambda: v.title == 'clock', 10); v.say('hide'); time.sleep(.6); frames = v.n; v.loads.clear()
ok('hidden: the download goes on to its end', v.wait(lambda: len(v.saved) > n, 20) and whole('bg.zip'), v.saved[-1:]); ok('hidden: the host hears how far it is', len(v.loads) > 2 and v.loads[0].startswith('1 ') and v.loads[0].endswith(' bg.zip') and v.wait(lambda: v.loads[-1] == '0', 3), v.loads)
ok('hidden: nothing is drawn', v.n == frames, (frames, v.n)); time.sleep(1); v.say('show'); ok('shown again, the page went on too', v.wait(lambda: v.n > frames, 3) and v.title.startswith('clock') and int(S.ticks) > 15, (v.title, S.ticks)); S.slow = 0
os.mkdir('/tmp/stick'); subprocess.run(['mount', '-t', 'tmpfs', '-o', 'size=20m', 'tmpfs', '/tmp/stick'], check=True); v.say('downloads /tmp/stick'); S.slow = .02; offer('/dl/s.zip'); yes(); time.sleep(.6)
v.say('hide'); v.say('release'); ok('release: the storage can be unmounted', v.wait(lambda: v.released == 1, 5) and subprocess.run(['umount', '/tmp/stick']).returncode == 0); S.slow = 0; os.rmdir('/tmp/stick'); v.say('show')
v.say('quit'); v.p.wait(5); left = [os.unlink(f'{DL}/{x}') for x in here() if '.part' in x]; open(DL + '/z.zip.part', 'wb').write(DATA); open(DL + '/z.zip.part.txt', 'w').write(f'{AT}/dl/z.zip\n{S.tag}\n{len(DATA)}\n{SHA}\n')
v = host.View('--own-ports', AT + '/top'); v.wait(lambda: v.title == 'top', 10); v.settle(); tap(300, 1026); time.sleep(.5); tap(200, 458); ok('stopped right after the last byte: only the check is left', v.wait(lambda: v.saved, 10) and v.saved[0] == f'right {DL}/z.zip', (v.saved, here(), S.ranges[-3:])); v.say('back'); time.sleep(.3)
v.say('go ' + AT + '/top'); v.wait(lambda: v.title == 'top', 10); v.settle(); os.makedirs('/tmp/other', exist_ok=True); v.say('place SD card, Download'); offer('/dl/else.zip'); time.sleep(.7); tap(300, 1005); ok('another folder: the host is asked', v.wait(lambda: v.wheres == 1, 5), v.wheres)
n = len(v.offers); v.say('hide'); v.say('place SD card, other'); v.say('downloads /tmp/other'); time.sleep(.3); v.say('show'); ok('and the question comes back', v.wait(lambda: v.offers[n:] == ['else.zip'], 5), v.offers[n:]); yes(); ok('the file is in the folder chosen', v.wait(lambda: v.saved[-1].endswith('/tmp/other/else.zip'), 20) and v.keeps == ['1'] and not os.path.exists(DL + '/else.zip'), v.saved[-1:])
v.say('place SD card, Download'); v.say('downloads ' + DL); shutil.rmtree('/tmp/other')
n = len(v.offers); v.say('go ' + AT + '/swap'); time.sleep(2.5); ok('a page cannot swap the file in question', v.offers[n:] == ['one.zip'], v.offers[n:]); v.say('back')
os.mkdir('/tmp/small'); subprocess.run(['mount', '-t', 'tmpfs', '-o', 'size=1m', 'tmpfs', '/tmp/small'], check=True); v.say('downloads /tmp/small'); n = len(v.saved)
offer('/dl/h.zip'); yes(); time.sleep(2); ok('no room: it stops and says nothing is saved', len(v.saved) == n and v.p.poll() is None and not os.path.exists('/tmp/small/h.zip'), os.listdir('/tmp/small'))
v.say('downloads ' + DL); subprocess.run(['umount', '-l', '/tmp/small']); os.rmdir('/tmp/small')
v.say('go ' + AT + '/top'); v.wait(lambda: v.title == 'top', 10); v.settle()
# pictures in a page
def rgb(x, y): b = open(v.f, 'rb').read(); i = (y * host.W + x) * 4; return b[i + 2], b[i + 1], b[i]
v.say('go ' + AT + '/pics'); v.wait(lambda: v.title == 'pics', 10); time.sleep(.6); held = rgb(200, 198); time.sleep(2.5); v.settle()
ok('a picture in its place, its room was kept', near(rgb(100, 228), (220, 30, 30)) and near(rgb(500, 228), (30, 30, 220)) and held[0] < 40, (held, rgb(100, 228), rgb(500, 228)))
tap(200, 278); ok('a picture that is a link', v.wait(lambda: v.title == 'second', 10), v.title)
v.say('go ' + AT + '/late'); v.wait(lambda: v.title == 'late', 10); time.sleep(.3)
for i in range(12): v.say(f'touch 360 {900 - i * 33} 1'); time.sleep(.02)
v.say('touch 360 537 0'); time.sleep(.9); before = text_of(); n = S.seen.count('/pic/plain.png?1'); time.sleep(2.5); v.settle(); ok('what is read stays in its place when a picture above it comes', n == 1 and text_of() == before)
for i in range(3): v.say('touch 360 400 1'); [(v.say(f'touch 360 {400 + k * 60} 1'), time.sleep(.02)) for k in range(12)]; v.say('touch 360 1100 0'); time.sleep(.6)
ok('and the picture is there', near(rgb(100, 228), (220, 30, 30)), rgb(100, 228)); v.say('go ' + AT + '/top'); v.wait(lambda: v.title == 'top', 10); v.settle()
kids = [d for d in os.listdir('/proc') if d.isdigit() and os.path.exists(f'/proc/{d}/exe') and os.path.basename(os.readlink(f'/proc/{d}/exe')) in ('rbl-page', 'rbl-net')]
ok('no part is left behind but those of the open page', len(kids) <= 2, kids)
new = []
for at, ds, fs in os.walk('/'):
    if at == '/': ds[:] = [d for d in ds if d not in ('proc', 'sys', 'src', 'dev')]
    if at == DL: continue
    for n in fs:
        try:
            if os.lstat(f'{at}/{n}').st_mtime >= began: new.append(f'{at}/{n}')
        except OSError: pass
new += [n for n in os.listdir('/dev/shm') if '/dev/shm/' + n != v.f]
ok('nothing is kept on storage but what was downloaded', not new, new[:9])
v.say('quit'); ok('ends', v.p.wait(5) == 0)
print('all ok' if not bad else f'{bad} failed'); sys.exit(bad > 0)
