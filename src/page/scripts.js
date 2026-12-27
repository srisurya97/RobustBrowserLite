// scripts.js: a page's scripts in the order browsers run them: those in the text one after another, then the deferred ones
// and the modules, the async ones when they are there. All are fetched at once at the start.
export function scripts(host, P) {
    const {document, ask, report, fire, base} = P, texts = new Map(), done = new WeakSet();
    let map = {}, n = 0;
    const waiting = new Set();
    const get = url => {   // address -> its text, fetched once
        if (!texts.has(url)) texts.set(url, new Promise(yes => { const id = ask('GET', url, [], '', r => { waiting.delete(id); const s = !r.error && r.status < 400 ? r.body : null; texts.set(url, s); yes(s); if (s) ahead(s, url); }); waiting.add(id); }));
        return texts.get(url);
    };
    // the imports at the start of a module, asked for all at once instead of when the engine comes to them
    const HEAD = /\s*(?:\/\*[^]*?\*\/|\/\/[^\n]*\n|["']use strict["'];?|(?:import|export)\s*(?:[\w$*{}\s,]*?\bfrom\s*|[\w$*{}\s,]*?\}\s*from\s*)?["']([^"'\n]+)["']\s*;?)/y;
    const ahead = (s, url) => { HEAD.lastIndex = 0; for (let m; (m = HEAD.exec(s));) if (m[1]) try { const u = host.resolve(url, m[1]); if (u) get(u); } catch {} };
    const full = (u, b = base()) => new URL(u, b).href;
    host.resolve = (from, name) => {   // an import's name -> its address
        if (map[name]) return full(map[name]);
        for (const k in map) if (k.endsWith('/') && name.startsWith(k)) return full(map[k] + name.slice(k.length));
        return /^([./]|[a-z]+:)/i.test(name) ? full(name, /^https?:/.test(from) ? from.split('#')[0] : base()) : null;
    };
    host.have = url => { const t = get(url); return t instanceof Promise ? true : t; };   // its text, true: on the way, null: it did not come
    host.early = (id, s, b) => waiting.has(id) && (P.answer(id, s, b), true);
    const kind = s => { const t = (s.getAttribute('type') ?? '').trim().toLowerCase(); return t === 'module' ? 'module' : !t || /^(text|application)\/(x-)?(java|ecma)script$/.test(t) ? 'classic' : t === 'importmap' ? 'map' : null; };
    async function run(s) {
        if (done.has(s)) return;
        done.add(s);
        const k = kind(s), src = s.getAttribute('src');
        if (!k || (k === 'classic' && s.hasAttribute('nomodule'))) return;
        if (k === 'map') { try { Object.assign(map, JSON.parse(s.textContent).imports); } catch {} return; }
        let url = null, code = s.textContent;
        if (src) { try { url = full(src); } catch { return; } code = await get(url); if (code === null) { fire(s, 'error'); return; } }
        P.setRunning(k === 'classic' ? s : null);
        try { const r = host.run(code, url ?? base() + '#script' + ++n, k === 'module'); P.setRunning(null); if (k === 'module') await r; } catch (e) { report(e); }
        P.setRunning(null);
        if (src) fire(s, 'load');
    }
    // scripts and style sheets that other scripts add: a sheet is only said to be there, its look is not used
    new MutationObserver(l => {
        for (const r of l) for (const e of r.addedNodes) if (e.nodeType === 1) for (const x of e.matches('script,link') ? [e] : e.querySelectorAll('script,link')) {
            if (!P.born.has(x)) continue;
            if (x.localName === 'script') run(x); else if (!done.has(x)) { done.add(x); setTimeout(() => fire(x, 'load'), 0); }
        }
    }).observe(document, {childList: true, subtree: true});
    return async () => {
        const all = [...document.querySelectorAll('script')], late = [];
        for (const s of all) if (kind(s) === 'map') await run(s);
        for (const s of all) { const src = s.getAttribute('src'); if (src && kind(s) && kind(s) !== 'map' && !s.hasAttribute('nomodule')) try { get(full(src)); } catch {} }
        for (const l of document.querySelectorAll('link[rel=modulepreload]')) try { get(full(l.getAttribute('href'))); } catch {}
        const loose = [];
        for (const s of all) {
            const m = kind(s) === 'module', src = s.hasAttribute('src');
            if (s.hasAttribute('async') && (src || m)) loose.push(run(s)); else if (m || (src && s.hasAttribute('defer'))) late.push(s); else await run(s);
        }
        P.setReady('interactive');
        for (const s of late) await run(s);
        fire(document, 'DOMContentLoaded', {bubbles: true});
        await Promise.race([Promise.all(loose), new Promise(y => setTimeout(y, 5000))]);
        P.setReady('complete'); fire(globalThis, 'load'); fire(globalThis, 'pageshow');
    };
}
