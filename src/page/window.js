// window.js: what a page's scripts find around them. Everything that leaves this process goes through `host` (main.c): fetches,
// going to an address. Nothing is kept: storage and cookies end with the page.
import {aliases} from './node_modules/css-select/dist/pseudo-selectors/aliases.js';
import {pseudos} from './node_modules/css-select/dist/pseudo-selectors/pseudos.js';
import {parseHTML} from 'linkedom';
import {add, remove, send, listens, kinds, Target, onError, current} from './events.js';
import {webassembly} from './wasm.js';

const {Event, ProgressEvent, MouseEvent} = kinds;
export const W = globalThis;
// states a selector may ask for that the selector library does not know, or reads from the text instead of what was tapped
delete aliases.checked;
Object.assign(pseudos, {checked: e => e.localName === 'option' ? e.selected : e.checked === true, focus: e => e === e.ownerDocument.activeElement, 'focus-visible': e => e === e.ownerDocument.activeElement,
    'focus-within': e => e.contains(e.ownerDocument.activeElement), defined: () => true, open: e => e.hasAttribute('open')});
for (const n of ['modal', 'popover-open', 'fullscreen', 'target', 'autofill', '-webkit-autofill', 'invalid', 'user-invalid']) pseudos[n] = () => false;

// the library knows a class for these but makes plain elements of them
import {HTMLClasses} from './node_modules/linkedom/esm/shared/html-classes.js';
import {htmlClasses, registerHTMLClass} from './node_modules/linkedom/esm/shared/register-html-class.js';
for (const l of `Area area|Audio audio|Base base|Body body|BR br|DList dl|Data data|DataList datalist|Details details|Div div|Embed embed|FieldSet fieldset|Font font|Form form|Head head|HR hr|Html html|Label label|Legend legend|LI li|Map map|Menu menu|Meter meter|Mod ins del|OList ol|Object object|OptGroup optgroup|Output output|Paragraph p|Param param|Picture picture|Pre pre|Progress progress|Quote blockquote q|Span span|TableCaption caption|TableCell td th|Table table|TableRow tr|Track track|UList ul|Video video`.split('|')) {
    const [c, ...tags] = l.split(' '), C = HTMLClasses[`HTML${c}Element`];
    if (C) registerHTMLClass(tags.filter(t => !htmlClasses.has(t)), C);
}

const wrap = s => /<html[\s>]/i.test(s) ? s : '<!DOCTYPE html><html><head></head><body>' + s + '</body></html>';
// only to look at: the beginning of a long page, shown while all of it is read. No scripts, nothing in it can be pressed but its links
export const glance = (href, html) => {
    const {document} = parseHTML(wrap(html)), b = document.querySelector('base[href]')?.getAttribute('href'); let base = href;
    if (b) try { base = new URL(b, href).href; } catch {}
    for (const e of document.querySelectorAll('input,select,textarea,button')) e.remove();
    return {document, base: () => base, address: () => href, listens: () => false, id: () => 0};
};

export const setup = (host, href, html) => {
    const log = host.log;
    // ---- timers ----
    let timers = [], nextTimer = 1;
    const timer = (f, ms, args, every) => { const id = nextTimer++; ms = Math.max(every ? 50 : 0, +ms || 0); timers.push({id, at: host.now() + ms, f, args, every: every ? ms : 0}); return id; };
    const stopTimer = id => { timers = timers.filter(t => t.id !== id); };
    const call = (f, ...a) => { try { return typeof f === 'function' ? f(...a) : (0, eval)(String(f)); } catch (e) { report(e); } };
    function report(e) { log('script: ' + (e?.message ?? e) + ' ' + String(e?.stack ?? '').split('\n')[0].trim()); }
    onError(report);
    const tick = () => {
        const now = host.now(), due = timers.filter(t => t.at <= now).sort((a, b) => a.at - b.at || a.id - b.id);
        for (const t of due) {
            if (!timers.includes(t)) continue;
            if (t.every) t.at = Math.max(now, t.at + t.every); else stopTimer(t.id);
            call(t.f, ...t.args);
        }
        return timers.length ? Math.max(0, Math.min(...timers.map(t => t.at)) - host.now()) : -1;
    };

    // ---- the network ----
    const waiting = new Map(); let nextFetch = 1;
    const ask = (method, url, headers, body, done) => { const id = nextFetch++; waiting.set(id, done); host.fetch(id, [method, url, ...headers].join('\n') + '\n\n' + (body ?? '')); return id; };
    const answer = (id, s, b) => {
        const done = waiting.get(id); if (!done) return;
        waiting.delete(id);
        const h = s.split('\n'); let t;
        done({status: +h[0], url: h[1] === '-' ? '' : h[1], error: h[4] === '-' ? '' : h[4], headers: h.slice(5), bytes: b, get body() { return t ??= host.text(b); }});
    };
    const full = u => new URL(String(u?.url ?? u), document.baseURI).href;
    class Headers {
        #m = new Map();
        constructor(i) { if (i) for (const [k, v] of i instanceof Headers || Array.isArray(i) ? i : Object.entries(i)) this.append(k, v); }
        append(k, v) { k = String(k).toLowerCase(); this.#m.set(k, this.#m.has(k) ? this.#m.get(k) + ', ' + v : String(v)); }
        set(k, v) { this.#m.set(String(k).toLowerCase(), String(v)); }
        get(k) { return this.#m.get(String(k).toLowerCase()) ?? null; }
        has(k) { return this.#m.has(String(k).toLowerCase()); }
        delete(k) { this.#m.delete(String(k).toLowerCase()); }
        forEach(f) { this.#m.forEach((v, k) => f(v, k, this)); }
        entries() { return this.#m.entries(); } keys() { return this.#m.keys(); } values() { return this.#m.values(); }
        [Symbol.iterator]() { return this.#m.entries(); }
    }
    class FormData {
        #l = [];
        constructor(form, by) { if (form) this.#l = fields(form, by); }
        append(k, v) { this.#l.push([String(k), String(v)]); } set(k, v) { this.delete(k); this.append(k, v); } delete(k) { this.#l = this.#l.filter(e => e[0] !== k); }
        get(k) { return this.#l.find(e => e[0] === k)?.[1] ?? null; } getAll(k) { return this.#l.filter(e => e[0] === k).map(e => e[1]); } has(k) { return this.#l.some(e => e[0] === k); }
        forEach(f) { this.#l.forEach(([k, v]) => f(v, k, this)); } entries() { return this.#l[Symbol.iterator](); } keys() { return this.#l.map(e => e[0])[Symbol.iterator](); } values() { return this.#l.map(e => e[1])[Symbol.iterator](); }
        [Symbol.iterator]() { return this.entries(); }
    }
    const bodyOf = (b, h) => {
        if (b == null || typeof b === 'string') return b;
        if (b instanceof FormData || b instanceof URLSearchParams) { if (!h.has('content-type')) h.set('content-type', 'application/x-www-form-urlencoded;charset=UTF-8'); return new URLSearchParams([...b]).toString(); }
        if (b instanceof Blob) return b.s;
        if (b instanceof ArrayBuffer || ArrayBuffer.isView(b)) return new TextDecoder().decode(b);
        return String(b);
    };
    // what a body holds: text as it is, everything else as the bytes it is
    const bytesOf = x => x instanceof ArrayBuffer ? x.slice(0) : ArrayBuffer.isView(x) ? new Uint8Array(x.buffer, x.byteOffset, x.byteLength).slice().buffer : new TextEncoder().encode(x).buffer;
    const hold = (b, h) => b instanceof ArrayBuffer || ArrayBuffer.isView(b) ? bytesOf(b) : b instanceof Blob ? b.raw : bodyOf(b, h);
    const binary = s => { const a = new Uint8Array(s.length); for (let i = 0; i < a.length; i++) a[i] = s.charCodeAt(i); return a; };
    class Body {
        constructor(s) { this.raw = s ?? ''; this.bodyUsed = false; }
        get s() { return typeof this.raw === 'string' ? this.raw : host.text(this.raw); }
        async text() { this.bodyUsed = true; return this.s; } async json() { this.bodyUsed = true; return JSON.parse(this.s); }
        async arrayBuffer() { this.bodyUsed = true; return bytesOf(this.raw); } async blob() { return new Blob([this.raw], {type: this.headers.get('content-type') ?? ''}); }
        async formData() { const f = new FormData(); new URLSearchParams(this.s).forEach((v, k) => f.append(k, v)); return f; }
    }
    class Request extends Body { constructor(u, o = {}) { const h = new Headers(o.headers ?? u?.headers); super(bodyOf(o.body, h) ?? u?.s); this.url = full(u); this.method = (o.method ?? u?.method ?? 'GET').toUpperCase(); this.headers = h; this.signal = o.signal ?? u?.signal ?? null; } clone() { return new Request(this); } }
    class Response extends Body {
        constructor(b, o = {}) { const h = new Headers(o.headers); super(hold(b, h)); this.status = o.status ?? 200; this.statusText = o.statusText ?? ''; this.ok = this.status >= 200 && this.status < 300; this.headers = h; this.url = ''; this.redirected = false; this.type = 'basic'; }
        clone() { const r = new Response(this.raw, this); r.url = this.url; return r; }
        static json(v, o) { return new Response(JSON.stringify(v), o); } static error() { return new Response('', {status: 0}); }
    }
    const headerLines = h => [...h].filter(([k]) => !/^(cookie|host|origin|referer|user-agent|content-length|connection|transfer-encoding|proxy-.*|sec-.*)$/.test(k)).map(([k, v]) => `${k}: ${String(v).replace(/[\r\n]/g, ' ')}`);
    const respond = (r, u) => { const x = new Response(null, {status: r.status, headers: r.headers.map(l => { const i = l.indexOf(':'); return [l.slice(0, i), l.slice(i + 1).trim()]; })}); x.raw = r.bytes; x.url = r.url || u; x.redirected = !!r.url && r.url !== u; return x; };
    const fetch = (u, o) => new Promise((yes, no) => {
        const q = new Request(u, o), stop = () => no(q.signal.reason ?? new DOMException('stopped', 'AbortError'));
        if (q.signal?.aborted) return stop();
        q.signal?.addEventListener('abort', stop);
        if (q.url.startsWith('data:')) { const i = q.url.indexOf(','); const kind = q.url.slice(5, i), b = decodeURIComponent(q.url.slice(i + 1)); return yes(new Response(/;base64$/.test(kind) ? binary(atob(b)) : b, {headers: {'content-type': kind.replace(/;base64$/, '') || 'text/plain'}})); }
        ask(q.method, q.url, headerLines(q.headers), q.s, r => r.error ? no(new TypeError('network: ' + r.error)) : yes(respond(r, q.url)));
    });
    class XMLHttpRequest extends Target {
        readyState = 0; status = 0; statusText = ''; responseText = ''; response = ''; responseType = ''; responseURL = ''; timeout = 0; withCredentials = false; upload = new Target(); #h = new Headers(); #r = new Headers(); #dead = false;
        open(m, u) { this.method = String(m).toUpperCase(); this.address = full(u); this.#h = new Headers(); this.#to(1); }
        setRequestHeader(k, v) { this.#h.append(k, v); } getResponseHeader(k) { return this.#r.get(k); } getAllResponseHeaders() { return [...this.#r].map(([k, v]) => `${k}: ${v}\r\n`).join(''); } overrideMimeType() {}
        abort() { this.#dead = true; } #to(n) { this.readyState = n; this.dispatchEvent(new Event('readystatechange')); }
        send(b) {
            b = bodyOf(b, this.#h);
            ask(this.method, this.address, headerLines(this.#h), b, r => {
                if (this.#dead) return;
                const x = respond(r, this.address); this.#r = x.headers; this.status = r.error ? 0 : r.status; this.responseURL = x.url; this.responseText = this.responseType === 'arraybuffer' || this.responseType === 'blob' ? '' : r.body;
                try { this.response = this.responseType === 'json' ? JSON.parse(r.body) : this.responseType === 'arraybuffer' ? r.bytes : this.responseType === 'blob' ? new Blob([r.bytes], {type: x.headers.get('content-type') ?? ''}) : this.responseType === 'document' ? new DOMParser().parseFromString(r.body, 'text/html') : r.body; } catch { this.response = null; }
                this.#to(2); this.#to(3); this.#to(4);
                const p = {loaded: r.bytes.byteLength, total: r.bytes.byteLength, lengthComputable: true};
                this.dispatchEvent(new ProgressEvent(r.error ? 'error' : 'load', p)); this.dispatchEvent(new ProgressEvent('loadend', p));
            });
        }
    }
    Object.assign(XMLHttpRequest, {UNSENT: 0, OPENED: 1, HEADERS_RECEIVED: 2, LOADING: 3, DONE: 4});
    class Blob {
        constructor(l = [], o = {}) {
            const p = l.map(x => x instanceof Blob ? x.raw : x instanceof ArrayBuffer || ArrayBuffer.isView(x) ? bytesOf(x) : String(x));
            if (p.every(x => typeof x === 'string')) { this.raw = p.join(''); this.size = new TextEncoder().encode(this.raw).length; }
            else { const b = p.map(x => new Uint8Array(typeof x === 'string' ? bytesOf(x) : x)), a = new Uint8Array(b.reduce((n, x) => n + x.length, 0)); let n = 0; for (const x of b) { a.set(x, n); n += x.length; } this.raw = a.buffer; this.size = n; }
            this.type = o.type ?? '';
        }
        get s() { return typeof this.raw === 'string' ? this.raw : host.text(this.raw); }
        async text() { return this.s; } async arrayBuffer() { return bytesOf(this.raw); } slice(a, b, t) { return new Blob([bytesOf(this.raw).slice(a, b)], {type: t}); }
    }
    class File extends Blob { constructor(l, n, o) { super(l, o); this.name = n; this.lastModified = 0; } }
    class AbortSignal extends Target { aborted = false; reason = undefined; throwIfAborted() { if (this.aborted) throw this.reason; } static timeout(ms) { const c = new AbortController(); timer(() => c.abort(new DOMException('too late', 'TimeoutError')), ms, []); return c.signal; } static abort(r) { const c = new AbortController(); c.abort(r); return c.signal; } static any(l) { const c = new AbortController(); for (const s of l) s.aborted ? c.abort(s.reason) : s.addEventListener('abort', () => c.abort(s.reason)); return c.signal; } }
    class AbortController { signal = new AbortSignal(); abort(r) { if (this.signal.aborted) return; this.signal.aborted = true; this.signal.reason = r ?? new DOMException('stopped', 'AbortError'); this.signal.dispatchEvent(new Event('abort')); } }

    // ---- the document ----
    const dom = parseHTML(wrap(html)), document = dom.document, L = dom.window;
    const none = () => {}, ElementP = L.HTMLElement.prototype, define = (o, k, get, set = none) => Object.defineProperty(o, k, {get, set, configurable: true, enumerable: true});
    for (let p = ElementP; p; p = Object.getPrototypeOf(p)) if (Object.hasOwn(p, 'dispatchEvent')) Object.assign(p, {addEventListener(t, f, o) { add(this, t, f, o); }, removeEventListener(t, f, o) { remove(this, t, f, o); }, dispatchEvent(e) { return send(this, e, W); }});
    for (const k of ['addEventListener', 'removeEventListener', 'dispatchEvent']) if (document[k] !== ElementP[k]) Object.defineProperty(document, k, {value: ElementP[k], configurable: true, writable: true});
    const zero = () => ({x: 0, y: 0, top: 0, left: 0, right: 0, bottom: 0, width: 0, height: 0, toJSON() { return {}; }}), first = document.querySelector('base[href]');
    let base = href; if (first) try { base = new URL(first.getAttribute('href'), href).href; } catch {}
    let active = null, running = null;
    const link = {protocol: 1, host: 1, hostname: 1, port: 1, pathname: 1, search: 1, hash: 1, origin: 1};
    for (const C of [L.HTMLAnchorElement, L.HTMLAreaElement]) if (C) {
        define(C.prototype, 'href', function () { const h = this.getAttribute('href'); if (h === null) return ''; try { return new URL(h, base).href; } catch { return h; } }, function (v) { this.setAttribute('href', v); });
        for (const k in link) define(C.prototype, k, function () { try { return new URL(this.href)[k]; } catch { return ''; } }, k === 'origin' ? none : function (v) { try { const u = new URL(this.href); u[k] = v; this.setAttribute('href', u.href); } catch {} });
        C.prototype.toString = function () { return this.href; };
    }
    for (const [C, k] of [[L.HTMLScriptElement, 'src'], [L.HTMLImageElement, 'src'], [L.HTMLLinkElement, 'href'], [L.HTMLIFrameElement, 'src']])
        if (C) define(C.prototype, k, function () { const v = this.getAttribute(k); if (!v) return ''; try { return new URL(v, base).href; } catch { return v; } }, function (v) { this.setAttribute(k, v); });
    const on = (C, k, a = k) => C && define(C.prototype, k, function () { return this.hasAttribute(a); }, function (v) { v ? this.setAttribute(a, '') : this.removeAttribute(a); });
    // fields: what is typed or ticked is not the attribute
    const typed = new WeakMap(), ticked = new WeakMap(), textual = C => define(C.prototype, 'value', function () { return typed.get(this) ?? (this.localName === 'textarea' ? this.textContent : this.getAttribute('value') ?? (/^(checkbox|radio)$/.test(this.getAttribute('type') ?? '') ? 'on' : '')); }, function (v) { typed.set(this, String(v ?? '')); });
    textual(L.HTMLInputElement); textual(L.HTMLTextAreaElement);
    define(L.HTMLInputElement.prototype, 'checked', function () { return ticked.get(this) ?? this.hasAttribute('checked'); }, function (v) {
        ticked.set(this, !!v);
        if (v && this.type === 'radio' && this.name) for (const o of (this.form ?? document).querySelectorAll('input[type=radio]')) if (o !== this && o.name === this.name) ticked.set(o, false);
    });
    define(L.HTMLInputElement.prototype, 'type', function () { return (this.getAttribute('type') ?? 'text').toLowerCase(); }, function (v) { this.setAttribute('type', v); });
    define(L.HTMLButtonElement.prototype, 'type', function () { return (this.getAttribute('type') ?? 'submit').toLowerCase(); }, function (v) { this.setAttribute('type', v); });
    on(L.HTMLInputElement, 'defaultChecked', 'checked'); on(L.HTMLInputElement, 'required'); on(L.HTMLInputElement, 'readOnly', 'readonly'); on(L.HTMLInputElement, 'multiple');
    if (L.HTMLDetailsElement) on(L.HTMLDetailsElement, 'open');
    const Select = L.HTMLSelectElement, options = s => [...s.querySelectorAll('option')], chosen = new WeakMap();
    const picked = s => { const l = options(s); return l.includes(chosen.get(s)) ? chosen.get(s) : l.find(o => o.hasAttribute('selected')) ?? l.find(o => !o.hasAttribute('disabled')) ?? null; };
    define(L.HTMLOptionElement.prototype, 'value', function () { return this.getAttribute('value') ?? this.textContent.trim(); }, function (v) { this.setAttribute('value', v); });
    define(L.HTMLOptionElement.prototype, 'selected', function () { const s = this.closest('select'); return !!s && picked(s) === this; }, function (v) { const s = this.closest('select'); if (v && s) chosen.set(s, this); });
    define(L.HTMLOptionElement.prototype, 'text', function () { return this.textContent.trim(); });
    define(Select.prototype, 'value', function () { return picked(this)?.value ?? ''; }, function (v) { const o = options(this).find(x => x.value === String(v)); if (o) chosen.set(this, o); });
    define(Select.prototype, 'selectedIndex', function () { return options(this).indexOf(picked(this)); }, function (i) { const o = options(this)[i]; if (o) chosen.set(this, o); });
    define(Select.prototype, 'selectedOptions', function () { const o = picked(this); return o ? [o] : []; });
    define(Select.prototype, 'type', () => 'select-one');
    const controls = f => [...document.querySelectorAll('input,select,textarea,button')].filter(e => e.form === f);
    for (const C of [L.HTMLInputElement, L.HTMLButtonElement, Select, L.HTMLTextAreaElement]) define(C.prototype, 'form', function () { const id = this.getAttribute('form'); return id ? document.getElementById(id) : this.closest('form'); });
    function fields(form, by) {
        const l = [];
        for (const e of controls(form)) {
            const n = e.getAttribute('name');
            if (!n || e.hasAttribute('disabled') || (e.localName === 'button' || /^(submit|button|reset|image|file)$/.test(e.type) ? e !== by : /^(checkbox|radio)$/.test(e.type) && !e.checked)) continue;
            l.push([n, e.value ?? '']);
        }
        return l;
    }
    define(L.HTMLButtonElement.prototype, 'value', function () { return this.getAttribute('value') ?? ''; }, function (v) { this.setAttribute('value', v); });
    const submit = (form, by) => {
        const at = by?.getAttribute('formaction') || form.getAttribute('action') || href, how = (by?.getAttribute('formmethod') || form.getAttribute('method') || 'get').toLowerCase(), u = new URL(at, base), q = new URLSearchParams(fields(form, by)).toString();
        if (how === 'dialog') return;
        if (how === 'post') return go('POST\n' + u.href + '\ncontent-type: application/x-www-form-urlencoded\n\n' + q);
        u.search = q; go('GET\n' + u.href + '\n\n');
    };
    const Form = L.HTMLFormElement;
    Object.assign(Form.prototype, {submit() { submit(this); }, requestSubmit(by) { if (this.dispatchEvent(new kinds.SubmitEvent('submit', {bubbles: true, cancelable: true, submitter: by ?? null}))) submit(this, by); }, reset() { for (const e of controls(this)) { typed.delete(e); ticked.delete(e); chosen.delete(e); } }, checkValidity: () => true, reportValidity: () => true});
    define(Form.prototype, 'elements', function () { const l = controls(this); for (const e of l) { const n = e.getAttribute('name') || e.id; if (n && !(n in l)) l[n] = e; } l.namedItem = n => l[n] ?? null; return l; });
    define(Form.prototype, 'action', function () { return new URL(this.getAttribute('action') ?? '', base).href; }, function (v) { this.setAttribute('action', v); });
    define(Form.prototype, 'method', function () { return (this.getAttribute('method') ?? 'get').toLowerCase(); }, function (v) { this.setAttribute('method', v); });
    // what an element does by itself when it is clicked and nobody stops it
    const act = e => {
        for (let n = e; n && n.nodeType === 1; n = n.parentNode) {
            const t = n.localName;
            if (t === 'a' && n.hasAttribute('href')) { const h = n.getAttribute('href').trim(); if (/^javascript:/i.test(h)) call(decodeURIComponent(h.slice(11))); else if (h[0] === '#') location.hash = h; else go('GET\n' + n.href + '\n\n'); return; }
            if (t === 'summary') { const d = n.closest('details'); if (d) { d.open = !d.open; d.dispatchEvent(new kinds.ToggleEvent('toggle')); timer(look, 0, []); } return; }
            if (t === 'label') { const c = n.hasAttribute('for') ? document.getElementById(n.getAttribute('for')) : n.querySelector('input,select,textarea,button'); if (c && c !== e && !c.contains(e)) c.click(); return; }
            if (t === 'button' || (t === 'input' && /^(submit|image|reset)$/.test(n.type))) { const f = n.form; if (f) { if (n.type === 'reset') f.reset(); else if (n.type === 'submit' || n.type === 'image') f.requestSubmit(n); } return; }
            if (t === 'input') return;
        }
    };
    const click = e => {
        if (e.hasAttribute('disabled')) return;
        const box = e.localName === 'input' && /^(checkbox|radio)$/.test(e.type), was = box && e.checked;
        if (box) e.checked = e.type === 'radio' ? true : !was;
        const o = {bubbles: true, cancelable: true, composed: true, view: W, detail: 1, isTrusted: true};
        for (const [C, n] of [['PointerEvent', 'pointerdown'], ['MouseEvent', 'mousedown'], ['PointerEvent', 'pointerup'], ['MouseEvent', 'mouseup']]) e.dispatchEvent(new kinds[C](n, o));
        const go = e.dispatchEvent(new MouseEvent('click', o));
        if (box) { if (!go) ticked.set(e, was); else if (e.checked !== was) for (const n of ['input', 'change']) e.dispatchEvent(new Event(n, {bubbles: true})); }
        else if (go) act(e);
    };
    Object.assign(ElementP, {click() { click(this); }, focus() { if (active === this) return; active?.blur?.(); active = this; this.dispatchEvent(new kinds.FocusEvent('focus')); this.dispatchEvent(new kinds.FocusEvent('focusin', {bubbles: true})); }, blur() { if (active !== this) return; active = null; this.dispatchEvent(new kinds.FocusEvent('blur')); this.dispatchEvent(new kinds.FocusEvent('focusout', {bubbles: true})); }, scrollIntoView: none, scrollTo: none, scroll: none, scrollBy: none, animate: () => ({finished: Promise.resolve(), cancel: none, finish: none, play: none, pause: none, addEventListener: none}), getAnimations: () => [], getBoundingClientRect: zero, getClientRects: () => [], select: none, setSelectionRange: none, checkValidity: () => true, setCustomValidity: none, showPopover: none, hidePopover: none, attachInternals() { return {setFormValue: none, setValidity: none, states: new Set()}; }, show() { this.open = true; }, showModal() { this.open = true; }, close() { this.open = false; this.dispatchEvent(new Event('close')); }, requestFullscreen: async () => {}, setPointerCapture: none, releasePointerCapture: none, hasPointerCapture: () => false, checkVisibility: () => true});
    for (const k of ['offsetWidth', 'offsetHeight', 'offsetTop', 'offsetLeft', 'clientWidth', 'clientHeight', 'clientTop', 'clientLeft', 'scrollWidth', 'scrollHeight']) define(ElementP, k, () => 0, none);
    for (const k of ['scrollTop', 'scrollLeft']) define(ElementP, k, () => 0, none);
    define(ElementP, 'offsetParent', function () { return this.parentElement; });
    define(ElementP, 'innerText', function () { return this.textContent; }, function (v) { this.textContent = v; });
    Object.defineProperty(L.HTMLElement, 'observedAttributes', {value: [], writable: true, configurable: true});   // pages set their own
    for (let p = ElementP; p; p = Object.getPrototypeOf(p)) if (p === ElementP || Object.hasOwn(p, 'hidden')) define(p, 'hidden', function () { return this.getAttribute('hidden') === 'until-found' ? 'until-found' : this.hasAttribute('hidden'); }, function (v) { v === 'until-found' ? this.setAttribute('hidden', v) : this.toggleAttribute('hidden', !!v); });

    // ---- the address and the steps back ----
    const at = new URL(href); let state = null, steps = 1;
    const go = q => { host.go(q); };
    const goto = v => { const u = new URL(String(v), base); if (u.href.split('#')[0] === at.href.split('#')[0] && u.hash) location.hash = u.hash; else go('GET\n' + u.href + '\n\n'); };
    const location = {assign: goto, replace: goto, reload() { go('GET\n' + at.href + '\n\n'); }, toString: () => at.href, ancestorOrigins: []};
    for (const k of ['href', 'protocol', 'host', 'hostname', 'port', 'pathname', 'search']) define(location, k, () => at[k], v => { if (k === 'href') return goto(v); const u = new URL(at.href); u[k] = v; goto(u.href); });
    define(location, 'origin', () => at.origin);
    define(location, 'hash', () => at.hash, v => { const old = at.href; at.hash = v; if (at.href === old) return go('GET\n' + at.href + '\n\n'); host.url(1, at.href); go('GET\n' + (at.hash || '#') + '\n\n'); W.dispatchEvent(new kinds.HashChangeEvent('hashchange', {oldURL: old, newURL: at.href})); });
    const step = (push, s, u) => { state = s; if (u != null) { const n = new URL(String(u), base); if (n.origin !== at.origin) throw new DOMException('another site', 'SecurityError'); at.href = n.href; if (!first) base = at.href; } if (push) steps++; host.url(push, at.href); };
    const history = {pushState(s, _, u) { step(1, s, u); }, replaceState(s, _, u) { step(0, s, u); }, back: none, forward: none, go(n) { if (!n) location.reload(); }, scrollRestoration: 'auto'};
    define(history, 'state', () => state); define(history, 'length', () => steps);
    const store = () => { const m = new Map(), s = {getItem: k => m.get(String(k)) ?? null, setItem(k, v) { m.set(String(k), String(v)); }, removeItem(k) { m.delete(String(k)); }, clear() { m.clear(); }, key: i => [...m.keys()][i] ?? null}; define(s, 'length', () => m.size); return new Proxy(s, {get: (t, k) => k in t ? t[k] : m.get(k), set(t, k, v) { m.set(k, String(v)); return true; }, has: (t, k) => k in t || m.has(k), deleteProperty(t, k) { m.delete(k); return true; }, ownKeys: () => [...m.keys()], getOwnPropertyDescriptor: (t, k) => m.has(k) ? {value: m.get(k), enumerable: true, configurable: true, writable: true} : undefined}); };
    const cookies = new Map();

    const props = {defaultView: () => W, location: [() => location, goto], URL: () => at.href, documentURI: () => at.href, baseURI: () => base, referrer: () => '', domain: () => at.hostname, activeElement: () => active ?? document.body, currentScript: () => running, readyState: () => ready, visibilityState: () => 'visible', hidden: () => false, compatMode: () => 'CSS1Compat', characterSet: () => 'UTF-8', charset: () => 'UTF-8', contentType: () => 'text/html', scrollingElement: () => document.documentElement, styleSheets: () => [], adoptedStyleSheets: [() => [], none], fonts: () => ({ready: Promise.resolve(), load: async () => [], check: () => true, addEventListener: none}), fullscreenElement: () => null, forms: () => document.querySelectorAll('form'), links: () => document.querySelectorAll('a[href]'), images: () => document.querySelectorAll('img'), scripts: () => document.querySelectorAll('script'),
        cookie: [() => [...cookies].map(([k, v]) => k + '=' + v).join('; '), v => { const [p] = String(v).split(';'), i = p.indexOf('='); if (/;\s*(max-age=(0|-)|expires=Thu, 01 Jan 1970)/i.test(v)) cookies.delete(p.slice(0, i).trim()); else if (i > 0) cookies.set(p.slice(0, i).trim(), p.slice(i + 1).trim()); }],
        title: [() => document.querySelector('title')?.textContent.trim() ?? '', v => { let t = document.querySelector('title'); if (!t) { t = document.createElement('title'); document.head?.appendChild(t); } t.textContent = v; }]};
    for (const k in props) Array.isArray(props[k]) ? define(document, k, ...props[k]) : define(document, k, props[k], none);
    let ready = 'loading';
    const newDocument = (s, t) => { const d = parseHTML(wrap(s)).document; if (t) d.title = t; define(d, 'defaultView', () => null); return d; };
    const create = document.createElement.bind(document), born = new WeakSet();
    const put = (name, value) => Object.defineProperty(document, name, {value, configurable: true, writable: true});
    put('createElement', (n, o) => { const e = create(String(n).toLowerCase(), o); if (/^(script|link)$/.test(e.localName)) born.add(e); return e; });
    put('createEvent', () => new Event('')); put('hasFocus', () => true); put('getElementsByName', n => [...document.querySelectorAll('[name]')].filter(e => e.getAttribute('name') === String(n))); document.adoptedStyleSheets = []; put('execCommand', () => false); put('getSelection', () => null); put('elementFromPoint', () => null); put('elementsFromPoint', () => []); put('getAnimations', () => []); put('open', () => document); put('close', none);
    put('write', (...s) => { const t = create('template'); t.innerHTML = s.join(''); const f = [...t.childNodes]; if (running?.parentNode) for (const n of f) running.parentNode.insertBefore(n, running); else document.body?.append(...f); }); put('writeln', (...s) => document.write(...s, '\n'));
    put('implementation', {createHTMLDocument: t => newDocument('', t), hasFeature: () => true, createDocument: () => newDocument('')});
    put('importNode', (n, deep) => n.cloneNode(deep)); put('adoptNode', n => { n.remove?.(); return n; });
    for (const o of [document, ElementP]) if (!('onbeforematch' in o)) define(o, 'onbeforematch', () => null);   // what is folded "until found" is shown here (flatten.js)
    if (!document.querySelector) throw new Error('no document');

    // ---- the window's own names ----
    // "tell me when it is in view": everything on the page is, but not what lies in a closed fold
    const watching = new Set(), r40 = {...zero(), width: 360, height: 40, right: 360, bottom: 40};
    const inView = e => { for (let n = e; n && n.nodeType === 1; n = n.parentNode) { if (n.hasAttribute('hidden')) return false; const d = n.parentNode; if (d?.localName === 'details' && n.localName !== 'summary' && !d.hasAttribute('open')) return false; } return true; };
    class Watcher {
        constructor(f) { this.f = f; this.l = new Map(); }
        observe(e) { if (!this.l.has(e)) { this.l.set(e, false); watching.add(this); if (inView(e)) timer(look, 0, []); } }
        unobserve(e) { this.l.delete(e); } disconnect() { this.l.clear(); watching.delete(this); } takeRecords() { return []; }
        look() { const l = []; for (const [e, told] of this.l) if (!told && inView(e)) { this.l.set(e, true); l.push({target: e, isIntersecting: true, intersectionRatio: 1, boundingClientRect: r40, intersectionRect: r40, rootBounds: null, contentRect: r40, borderBoxSize: [{inlineSize: 360, blockSize: 40}], contentBoxSize: [{inlineSize: 360, blockSize: 40}], time: performance.now()}); } if (l.length) call(this.f, l, this); }
    }
    const look = () => { for (const w of [...watching]) w.look(); };
    class Silent { observe() {} unobserve() {} disconnect() {} takeRecords() { return []; } }
    class DOMParser { parseFromString(s, t) { return /xml/.test(t) && !/html/.test(t) ? new L.DOMParser().parseFromString(s, t) : newDocument(s); } }
    class MessageChannel { constructor() { const p = [new Target(), new Target()]; p.forEach((a, i) => { a.postMessage = d => timer(() => p[1 - i].dispatchEvent(new kinds.MessageEvent('message', {data: d})), 0, []); a.start = a.close = none; }); [this.port1, this.port2] = p; } }
    class Image { constructor() { return document.createElement('img'); } }
    const style = e => new Proxy({}, {get: (_, k) => k === 'getPropertyValue' ? n => e?.style?.getPropertyValue?.(n) ?? '' : k === 'display' ? e?.style?.display || 'block' : k === 'visibility' ? 'visible' : typeof k === 'string' ? e?.style?.[k] ?? '' : undefined});
    const nav = {userAgent: 'Mozilla/5.0 (Linux; Mobile) RobustBrowserLite', appName: 'Netscape', appVersion: '5.0', product: 'Gecko', vendor: '', platform: 'Linux aarch64', language: 'en', languages: ['en'], onLine: true, cookieEnabled: true, maxTouchPoints: 5, hardwareConcurrency: 2, doNotTrack: '1', plugins: [], mimeTypes: [], sendBeacon: () => true, clipboard: {writeText: async () => {}, readText: async () => ''}, permissions: {query: async () => ({state: 'denied'})}, javaEnabled: () => false};
    const quiet = Object.fromEntries('log info warn debug trace table group groupCollapsed groupEnd time timeEnd timeLog count assert dir clear'.split(' ').map(k => [k, none])); quiet.error = (...a) => log('console: ' + a.map(x => x?.message ?? String(x)).join(' ').slice(0, 300));
    const media = q => { const m = new Target(), w = /max-width:\s*([\d.]+)(px|em|rem)/.exec(q), i = /min-width:\s*([\d.]+)(px|em|rem)/.exec(q), px = r => +r[1] * (r[2] === 'px' ? 1 : 16); m.media = q; m.matches = !/print|hover:\s*hover|reduced-transparency/.test(q) && (!w || px(w) >= 360) && (!i || px(i) <= 360) && !/prefers-color-scheme:\s*light/.test(q) && (!!(w || i) || /screen|dark|coarse|reduce|all/.test(q)); m.onchange = null; m.addListener = m.removeListener = none; return m; };
    for (const k of Reflect.ownKeys(L)) if (typeof k === 'string' && /^[A-Z]/.test(k) && typeof L[k] === 'function' && !(k in W)) try { W[k] = L[k]; } catch {}
    for (const k of 'Element HTMLElement Node Document DocumentFragment Text Comment CharacterData ShadowRoot SVGElement MutationObserver NodeFilter NodeList HTMLUnknownElement customElements DocumentType Attr Range TreeWalker CSSStyleSheet'.split(' ')) try { if (L[k]) W[k] = L[k]; } catch {}
    for (const n of 'a abbr article aside audio base body br button canvas data details dialog div dl fieldset form h1 head hr html iframe img input label legend li link main map meta object ol option p picture pre progress script select slot source span style table template textarea time title track ul video'.split(' ')) { const e = create(n), c = {a: 'Anchor', br: 'BR', div: 'Div', dl: 'DList', h1: 'Heading', hr: 'HR', iframe: 'IFrame', img: 'Image', li: 'LI', ol: 'OList', p: 'Paragraph', textarea: 'TextArea', ul: 'UList', fieldset: 'FieldSet'}[n] ?? n[0].toUpperCase() + n.slice(1); if (!W[`HTML${c}Element`]) W[`HTML${c}Element`] = e.constructor; }
    const stub = name => ({[name]: class extends Target { constructor() { super(); throw new Error(name + ' is not here'); } }})[name];
    const names = {...kinds, window: W, self: W, top: W, parent: W, frames: W, document, location, history, navigator: nav, fetch, Headers, Request, Response, FormData, XMLHttpRequest, Blob, File, AbortController, AbortSignal, EventTarget: Target, DOMParser, MessageChannel, Image, Option: class { constructor(t, v) { const o = document.createElement('option'); o.textContent = t ?? ''; if (v != null) o.setAttribute('value', v); return o; } },
        WebAssembly: webassembly(host.wasm),
        CSSStyleSheet: class { cssRules = []; insertRule(r, i = 0) { this.cssRules.splice(i, 0, {cssText: r}); return i; } deleteRule(i) { this.cssRules.splice(i, 1); } replaceSync() {} async replace() { return this; } },
        localStorage: store(), sessionStorage: store(), Storage: class {}, IntersectionObserver: Watcher, ResizeObserver: Watcher, PerformanceObserver: Silent, ReportingObserver: Silent, Worker: stub('Worker'), SharedWorker: stub('SharedWorker'), WebSocket: stub('WebSocket'), EventSource: stub('EventSource'), BroadcastChannel: class extends Target { postMessage() {} close() {} },
        setTimeout: (f, ms, ...a) => timer(f, ms, a, false), setInterval: (f, ms, ...a) => timer(f, ms, a, true), clearTimeout: stopTimer, clearInterval: stopTimer, setImmediate: (f, ...a) => timer(f, 0, a, false),
        requestAnimationFrame: f => timer(() => f(performance.now()), 33, [], false), cancelAnimationFrame: stopTimer, requestIdleCallback: f => timer(() => f({didTimeout: false, timeRemaining: () => 10}), 20, [], false), cancelIdleCallback: stopTimer,
        getComputedStyle: style, matchMedia: media, getSelection: () => null, console: quiet, alert: none, confirm: () => false, prompt: () => null, open: u => { if (u) goto(u); return null; }, close: none, stop: none, print: none, focus: none, blur: none, scrollTo: none, scrollBy: none, scroll: none, postMessage: d => timer(() => W.dispatchEvent(new kinds.MessageEvent('message', {data: d, origin: at.origin, source: W})), 0, []),
        innerWidth: 360, innerHeight: 640, outerWidth: 360, outerHeight: 640, devicePixelRatio: 2, scrollX: 0, scrollY: 0, pageXOffset: 0, pageYOffset: 0, screenX: 0, screenY: 0, screen: {width: 360, height: 640, availWidth: 360, availHeight: 640, colorDepth: 24, orientation: {type: 'portrait-primary', angle: 0, addEventListener: none}}, visualViewport: Object.assign(new Target(), {width: 360, height: 640, scale: 1, offsetTop: 0, offsetLeft: 0}), isSecureContext: at.protocol === 'https:', origin: at.origin, name: '', closed: false, length: 0, crossOriginIsolated: false,
        addEventListener: (t, f, o) => add(W, t, f, o), removeEventListener: (t, f, o) => remove(W, t, f, o), dispatchEvent: e => send(W, e, W), CSS: {supports: () => false, escape: s => String(s).replace(/[^\w-]/g, c => '\\' + c)}, reportError: report, trustedTypes: undefined};
    if (!W.crypto) names.crypto = {getRandomValues: a => { const b = new Uint8Array(a.buffer, a.byteOffset, a.byteLength); for (let i = 0; i < b.length; i++) b[i] = Math.random() * 256; return a; }, randomUUID: () => 'xxxxxxxx-xxxx-4xxx-8xxx-xxxxxxxxxxxx'.replace(/x/g, () => (Math.random() * 16 | 0).toString(16)), subtle: undefined};
    if (!W.structuredClone) names.structuredClone = v => { const m = new Map(), c = x => { if (x === null || typeof x !== 'object') { if (typeof x === 'function') throw new DOMException('cannot be copied', 'DataCloneError'); return x; } if (m.has(x)) return m.get(x); if (x instanceof Date) return new Date(x); if (x instanceof RegExp) return new RegExp(x); if (x instanceof ArrayBuffer) return x.slice(0); if (ArrayBuffer.isView(x)) return new x.constructor(x); if (x instanceof Map) { const r = new Map(); m.set(x, r); x.forEach((v, k) => r.set(c(k), c(v))); return r; } if (x instanceof Set) { const r = new Set(); m.set(x, r); x.forEach(v => r.add(c(v))); return r; } const r = Array.isArray(x) ? [] : {}; m.set(x, r); for (const k of Object.keys(x)) r[k] = c(x[k]); return r; }; return c(v); };
    for (const k in names) Object.defineProperty(W, k, {value: names[k], configurable: true, writable: true, enumerable: k !== 'closed'});
    Object.defineProperty(W, 'location', {get: () => location, set: goto, configurable: true}); Object.defineProperty(W, 'event', {get: current, set: none, configurable: true});
    Object.assign(performance, {mark: () => ({}), measure: () => ({}), getEntriesByType: () => [], getEntriesByName: () => [], getEntries: () => [], clearMarks: none, clearMeasures: none, navigation: {type: 0}, timing: {navigationStart: 0}});
    return {document, tick, answer, ask, report, click, options, picked, choose(s, o) { chosen.set(s, o); for (const n of ['input', 'change']) s.dispatchEvent(new Event(n, {bubbles: true})); },
        base: () => base, address: () => at.href, setReady(v) { ready = v; document.dispatchEvent(new Event('readystatechange')); }, setRunning(s) { running = s; }, born, timers: () => timers.length, waiting: () => waiting.size, listens, fire: (t, n, o) => t.dispatchEvent(new Event(n, o)), kinds};
};
