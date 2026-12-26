#!/usr/bin/env python3
"""RobustBoot's side of the browser for work on a computer: starts rbl-view, shows its picture, hands it touches.
Runs in the build container (tools/window.sh, tools/shot.sh).

  host.py window                                            a page for the computer's browser with the phone's screen in it
  host.py shot <out.png> <address> [word ...]               one picture once the page is there; words go to rbl-view after it,
                                                            each waits for the picture: "touch 100 200", "drag 600 200", "down 5" (screens),
                                                            "type words" (into the field touched before), "wait" (for the next page), "sleep 5"
"""
import http.server, json, os, struct, subprocess, sys, threading, time, urllib.parse, zlib
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.environ.get('RBL_OUT', os.path.join(HERE, '..', 'out'))
W, H = 720, 1280


class View:
    def __init__(self, *args):
        self.f = '/dev/shm/rbl-frame-%d' % os.getpid(); self.saved = []; self.offers = []; self.loads = []; self.released = self.homes = 0
        os.makedirs('/tmp/downloads', exist_ok=True)
        self.p = subprocess.Popen([os.path.join(OUT, 'rbl-view'), '--frame', self.f, '--size', f'{W}x{H}', '--ca', os.path.join(OUT, 'cert.pem'), '--downloads', '/tmp/downloads', *args],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE); self.broken = False
        self.n = self.pages = self.readys = self.wheres = 0; self.asks = []; self.keeps = []; self.edits = []; self.title = ''; self.c = threading.Condition()
        threading.Thread(target=self.listen, daemon=True).start()

    def listen(self):
        for l in self.p.stdout:
            try: l = l.decode()
            except UnicodeDecodeError: self.broken = True; continue
            w, _, r = l.rstrip('\n').partition(' ')
            with self.c:
                if w == 'frame': self.n += 1
                elif w == 'page': self.pages += 1; self.title = r
                elif w == 'ready': self.readys += 1
                elif w == 'edit': self.edits.append(r)
                elif w == 'ask': self.asks.append(r)
                elif w == 'offer': self.offers.append(r)
                elif w == 'loads': self.loads.append(r)
                elif w == 'released': self.released += 1
                elif w == 'home': self.homes += 1
                elif w == 'keep': self.keeps.append(r)
                elif w == 'where': self.wheres += 1
                elif w == 'saved': self.saved.append(r)
                self.c.notify_all()

    def say(self, s):
        self.p.stdin.write((s.replace('\n', ' ') + '\n').encode()); self.p.stdin.flush()

    def wait(self, ok, t):
        with self.c: return self.c.wait_for(ok, t)

    def settle(self):
        while True:
            n = self.n; time.sleep(.25)
            if n == self.n: return

    def png(self, level=1):
        b = open(self.f, 'rb').read(); rows = bytearray(H * (W * 3 + 1)); rgb = bytearray(W * H * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = b[2::4], b[1::4], b[0::4]
        for y in range(H): rows[y * (W * 3 + 1) + 1:(y + 1) * (W * 3 + 1)] = rgb[y * W * 3:(y + 1) * W * 3]
        def part(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
        return b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 2, 0, 0, 0)) + part(b'IDAT', zlib.compress(bytes(rows), level)) + part(b'IEND', b'')

    def memory(self):   # MiB now: the three parts together, by what each really holds
        n = 0; parts = {}
        for d in filter(str.isdigit, os.listdir('/proc')):
            try:
                if os.path.basename(os.readlink(f'/proc/{d}/exe')).startswith('rbl-'):
                    k = next(int(l.split()[1]) for l in open(f'/proc/{d}/smaps_rollup') if l.startswith('Pss:')); n += k
                    parts[os.path.basename(os.readlink(f'/proc/{d}/exe'))[4:]] = parts.get(os.path.basename(os.readlink(f'/proc/{d}/exe'))[4:], 0) + k // 1024
            except (OSError, StopIteration): pass
        self.parts = parts; return n / 1024


def shot(out, url, *words):
    more = [w for w in words if w.startswith('--')]; words = [w for w in words if not w.startswith('--')]
    t = time.time(); v = View(*more, url); peak = [0.0]
    def watch():
        while v.p.poll() is None: peak[0] = max(peak[0], v.memory()); time.sleep(.02)
    threading.Thread(target=watch, daemon=True).start()
    if not v.wait(lambda: v.pages or v.offers, 60): sys.exit('no page')
    t1 = time.time() - t; v.wait(lambda: v.readys or v.offers, 40); t2 = time.time() - t; v.settle()
    for w in words:
        a = w.split(); n = v.readys
        if a[0] == 'touch': v.say(f'touch {a[1]} {a[2]} 1'); time.sleep(.08); v.say(f'touch {a[1]} {a[2]} 0'); time.sleep(.5)
        elif a[0] == 'drag':
            for i in range(21): v.say(f'touch 360 {int(a[1]) + (int(a[2]) - int(a[1])) * i // 20} 1'); time.sleep(.016)
            v.say(f'touch 360 {a[2]} 0'); time.sleep(.8)
        elif a[0] == 'down':   # that many screens further
            for _ in range(int(a[1])):
                for i in range(9): v.say(f'touch 360 {1100 - i * 108} 1'); time.sleep(.006)
                v.say('touch 360 236 0'); time.sleep(.12)
        elif a[0] == 'type': v.say(f'type {v.edits[-1].split()[0]} ' + w[5:]); time.sleep(.5)
        elif a[0] == 'sleep': time.sleep(float(a[1])); continue
        elif a[0] == 'wait': v.wait(lambda: v.readys > n, 30)
        else: v.say(w)
        v.settle()
    open(out, 'wb').write(v.png(9)); now = v.memory(); v.say('quit')
    if 'page' not in v.parts: print('THE PAGE PART HAS ENDED')
    print(f'{t1:.1f} s to the first text, {t2:.1f} s to all, {peak[0]:.0f} MiB at most, {now:.0f} MiB when shown {v.parts}: {v.title}')


PAGE = b'''<!DOCTYPE html><meta charset=utf-8><title>RobustBrowserLite</title><style>body{background:#1a1a1c;color:#ddd;font:15px system-ui;margin:0;
display:flex;flex-direction:column;align-items:center;gap:10px;padding:12px}img{height:calc(100vh - 80px);border-radius:18px;user-select:none;touch-action:none}
form{display:flex;gap:8px;width:420px}input{flex:1;background:#000;color:#fff;border:1px solid #555;border-radius:8px;padding:8px}</style>
<form><input id=a aria-label=address placeholder="address"><button id=b>go</button></form><img id=i draggable=false alt="the browser's screen"><script>
const i=document.getElementById('i'),a=document.getElementById('a'),b=document.getElementById('b');let field='',n=0,down=false,last=0;
const say=s=>fetch('/say',{method:'POST',body:s});
document.forms[0].onsubmit=e=>{e.preventDefault();say((field?'type '+field+' ':'go ')+a.value);field='';a.type='text';b.textContent='go';a.blur()};
const at=(e,d)=>{const r=i.getBoundingClientRect();say(`touch ${Math.round((e.clientX-r.left)*720/r.width)} ${Math.round((e.clientY-r.top)*1280/r.height)} ${d}`)};
i.onpointerdown=e=>{down=true;i.setPointerCapture(e.pointerId);at(e,1)};i.onpointermove=e=>{if(down&&Date.now()-last>15){last=Date.now();at(e,1)}};
i.onpointerup=i.onpointercancel=e=>{if(down){down=false;at(e,0)}};
(async()=>{for(;;){try{const r=await(await fetch('/next?'+n)).json();if(r.ask!==null){a.value=r.ask;a.focus();a.select()}
if(r.edit!==null){const [f,k]=r.edit.split(' ');field=f;a.type=k==='1'?'password':'text';a.value=r.edit.slice(f.length+k.length+2);b.textContent='enter';a.focus();a.select()}
if(r.n!==n){n=r.n;const f=await(await fetch('/frame?'+n)).blob();const u=URL.createObjectURL(f);await new Promise(o=>{i.onload=i.onerror=o;i.src=u});URL.revokeObjectURL(u)}}
catch{await new Promise(o=>setTimeout(o,1000))}}})()</script>'''


def window(port=8790):
    v = View()
    class S(http.server.BaseHTTPRequestHandler):
        protocol_version = 'HTTP/1.1'
        def log_message(self, *a): pass
        def out(self, b, t):
            self.send_response(200); self.send_header('Content-Type', t); self.send_header('Content-Length', str(len(b))); self.send_header('Cache-Control', 'no-store'); self.end_headers(); self.wfile.write(b)
        def do_GET(self):
            p, _, q = self.path.partition('?')
            if p == '/': self.out(PAGE, 'text/html')
            elif p == '/frame': self.out(v.png(), 'image/png')
            elif p == '/next':
                v.wait(lambda: v.n != int(q or 0) or v.asks or v.edits, 20)
                self.out(json.dumps({'n': v.n, 'ask': v.asks.pop(0) if v.asks else None, 'edit': v.edits.pop(0) if v.edits else None}).encode(), 'application/json')
            else: self.send_error(404)
        def do_POST(self):
            # only our own page may send: another site open in the same browser cannot
            o = self.headers.get('Origin', '')
            if urllib.parse.urlparse(o).netloc != self.headers.get('Host'): return self.send_error(403)
            v.say(self.rfile.read(min(int(self.headers.get('Content-Length', 0)), 8192)).decode('utf-8', 'replace')); self.out(b'ok', 'text/plain')
    http.server.ThreadingHTTPServer(('0.0.0.0', port), S).serve_forever()


if __name__ == '__main__':
    if sys.argv[1:2] == ['shot'] and len(sys.argv) > 3: shot(*sys.argv[2:])
    elif sys.argv[1:2] == ['window']: window()
    else: sys.exit(__doc__)
