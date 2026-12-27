// start.js: the page program's own script, turned into bytecode at build time. main.c gives `__host`: what goes out, and
// calls host.on when something comes in.
import './shims.js';
import 'core-js/web/url';
import 'core-js/web/url-search-params';
import {setup, glance} from './window.js';
import {scripts} from './scripts.js';
import {flatten} from './flatten.js';

const host = globalThis.__host; delete globalThis.__host;
let P, last = 0, cost = 0, stale = false, busy = false;

function send() {                 // the page as it is now; main.c drops it when nothing changed
    const t = host.now(); stale = false;
    try { flatten(P, host.emit); host.commit(); } catch (e) { host.drop(); P.report(e); }
    last = host.now(); cost = last - t;
}
const loading = v => { if (v !== busy) { busy = v; host.busy(v); } };
host.on = {
    open(url, html) {
        // an element takes about 550 bytes: of a page that would fill the memory only the beginning is read
        for (let i = -1, n = host.most * 950; (i = html.indexOf('<', i + 1)) >= 0;) if (!n--) { html = html.slice(0, i); break; }
        if (html.length > 250000) try {   // long: its beginning first, from where its main part starts
            const m = html.search(/<(main|article)[\s>]|<[a-z]+[^<>]*\srole="?main/i), at = (m > 0 && m < 200000 ? m : 0) + 80000;
            flatten(glance(url, html.slice(0, html.lastIndexOf('<', at))), host.emit); host.commit();
        } catch { host.drop(); }
        P = setup(host, url, html);
        const ids = new WeakMap(), byId = new Map(); let n = 0;
        P.id = e => { if (!ids.has(e)) { ids.set(e, ++n); byId.set(n, new WeakRef(e)); } return ids.get(e); };
        P.byId = i => byId.get(i)?.deref(); P.opened = new Set();
        const start = scripts(host, P);
        send(); loading(true);
        let done = false; const end = () => { if (done) return; done = true; stale = true; cost = 0; loading(false); };   // what the scripts made of it is shown at once
        start().catch(P.report).then(function wait() { P.waiting() ? setTimeout(wait, 100) : end(); });
        setTimeout(end, 30000);
    },
    reply(id, s, b) { P.answer(id, s, b); stale = true; },
    tap(id) {
        const e = P.byId(id); if (!e) return;
        if (e.localName === 'select') { P.opened.has(e) ? P.opened.delete(e) : P.opened.add(e); }
        else if (e.localName === 'option') { const s = e.closest('select'); P.opened.delete(s); P.choose(s, e); }
        else P.click(e);
        stale = true;
    },
    type(id, s) {
        const e = P.byId(id); if (!e) return;
        e.focus(); e.value = s; const o = {bubbles: true}, K = P.kinds;
        e.dispatchEvent(new K.InputEvent('input', {bubbles: true, data: s})); e.dispatchEvent(new K.Event('change', o));
        if (e.localName !== 'textarea') {   // Enter, as the keyboard's last key
            const k = {bubbles: true, cancelable: true, key: 'Enter', code: 'Enter', keyCode: 13, which: 13}, go = e.dispatchEvent(new K.KeyboardEvent('keydown', k)) && e.dispatchEvent(new K.KeyboardEvent('keypress', k)); e.dispatchEvent(new K.KeyboardEvent('keyup', k));
            if (go && e.form) { const by = [...e.form.elements].find(b => /^(submit|image)$/.test(b.type) && !b.hasAttribute('disabled')); if (by) by.click(); else e.form.requestSubmit(); }
        }
        stale = true;
    },
    tick() {                     // -> ms until it wants to be called again, -1: only when something comes in
        const t = P.timers(), wait = P.tick();
        if (P.timers() !== t || wait >= 0) stale = true;
        // a page that moves all the time is not read again more often than it takes
        const due = last + Math.max(200, cost * 8) - host.now();
        if (stale && due <= 0) send();
        return stale ? Math.max(5, wait < 0 ? due : Math.min(wait, Math.max(due, 5))) : wait;
    }
};
