// flatten.js: a page's elements -> the records of format.h. Text in reading order with its structure (headings, lists,
// tables, links); a site's colours, columns and positions are left out on purpose. What is only there to move around the
// site (what stands before and after the main part, nav, footer, side lists) goes into folds.
const TITLE = 1, BLOCK = 2, TEXT = 3, LINK = 4, LINK_END = 5, ANCHOR = 6, FOLD = 7, FOLD_END = 8, BUTTON = 9, CHECK = 10, FIELD = 11, IMAGE = 12;
const PARA = 0, HEAD = 1, ITEM = 2, PRE = 3, QUOTE = 4, ROW = 5, LINE = 6;
const BOLD = 1, CODE = 2, MUTED = 4;
const set = s => new Set(s.split(' '));
const SKIP = set('title script style noscript template svg head iframe object embed canvas audio video map datalist math');
const BLOCKS = set('address article aside blockquote body center details dd div dl dt fieldset figcaption figure footer form h1 h2 h3 h4 h5 h6 header hgroup hr legend li main menu nav ol p pre section summary table tbody td tfoot th thead tr ul');
const INLINE = {b: BOLD, strong: BOLD, th: BOLD, dt: BOLD, legend: BOLD, summary: BOLD, code: CODE, kbd: CODE, samp: CODE, tt: CODE, small: MUTED, figcaption: MUTED};
const HIDDEN = /(^|[\s_-])(sr-only|visually-hidden|visuallyhidden|screen-reader-text|screenreader|show-for-sr|mw-editsection|noprint|d-none|material-icons[\w-]*|material-symbols[\w-]*)($|\s)/;
const SPREAD = /(^|[\s-])(flex|grid|row)($|[\s-])/;
const FOLDS = {nav: 'menu', footer: 'end of the page', aside: 'beside the page'};
const ROLES = {navigation: 'nav', contentinfo: 'footer', complementary: 'aside'};

// signs our fonts do not have, written with ones they have; emoji and joiners go
const plain = s => s.replace(/[\u200b-\u200f\u2028-\u202e\u2060-\u206f\ufeff\ufe00-\ufe0f]/g, '').replace(/[\u2010\u2011\u2212]/g, '-')
    .replace(/[\u2002-\u200a\u202f\u205f\u3000]/g, ' ').replace(/[\u2190]/g, '<-').replace(/[\u2192\u279c\u27a1]/g, '->')
    .replace(/[\u25cf\u25aa\u2219\u30fb]/g, '\u2022').replace(/[\u2713\u2714]/g, 'yes').replace(/[\u2717\u2718]/g, 'no')
    .replace(/[\u2032]/g, "'").replace(/\u203a/g, '>').replace(/\u2039/g, '<').replace(/[\u2033]/g, '"').replace(/[\ud800-\udbff][\udc00-\udfff]/g, '');

// P: window.js's side of the page (what is chosen, who listens, numbers for the elements that can be tapped)
export function flatten(P, emit) {
    const {document} = P, href = P.base(), page = P.address(), scripted = P.listens(document, 'click') || P.listens(globalThis, 'click');
    let block = null;                 // the open block: {kind, level, number}, sent with its first text
    let sent = false, space = false;  // text is in it; a space waits for the next word
    let fold = null;                  // a fold's name until its first text: an empty one is never sent
    let touching = false;             // a link ended and nothing came after it yet
    let link = null, linkOpen = false, folded = false;   // link: {id, to, plain, script}
    const here = page.split('#')[0];
    const targets = new Set();
    for (const a of document.querySelectorAll('a[href]')) {
        const h = a.getAttribute('href');
        if (h.length > 1 && h[0] === '#') targets.add(decode(h.slice(1)));
    }
    function decode(s) { try { return decodeURIComponent(s); } catch { return s; } }
    function foldStart(name) { closeLink(); folded = true; fold = name; }
    function foldEnd() { closeLink(); if (fold === null) emit(FOLD_END, 0, 0, 0, ''); fold = null; folded = false; open(PARA); }
    function closeLink() { if (linkOpen) { emit(LINK_END, 0, 0, 0, ''); linkOpen = false; touching = sent; } }
    const counted = new WeakMap();    // list -> [its last counted item, that one's number]
    let item = 0;                     // inside a list item: its further blocks stand under it
    function open(kind, level = 0, number = 0) {
        if (kind === PARA && item) { kind = ITEM; level = item; number = -1; }
        closeLink(); block = {kind, level, number}; sent = touching = space = false; }
    function text(s, style) {
        if (!s) return;
        if (fold !== null) { emit(FOLD, 0, 0, 0, fold); fold = null; }
        if (!sent) { emit(BLOCK, block.kind, block.level, block.number, ''); sent = true; }
        if (link && !linkOpen) {
            if (touching && !link.prose && s[0] !== ' ') emit(TEXT, 0, 0, 0, '    ');   // two links side by side (buttons on the page) stay two
            emit(LINK, link.plain ? 1 : 0, link.script ? 1 : 0, link.id, link.to); linkOpen = true;
        }
        touching = false;
        emit(TEXT, style, 0, 0, s);
    }
    function words(s, style) {        // HTML's white space: any run of it is one space, none at a block's start
        s = plain(s).replace(/[\s\u00a0]+/g, ' ');
        if (s === '') return;
        if (s === ' ') { space = true; return; }
        const lead = (space || s[0] === ' ') && sent, tail = s[s.length - 1] === ' ';
        s = s.trim();
        if (lead && link && !linkOpen) { emit(TEXT, 0, 0, 0, touching && !link.prose ? '    ' : ' '); touching = false; text(s, style); }
        else text((lead ? ' ' : '') + s, style);
        space = tail;
    }
    // a picture: the address of the size nearest to our 656 points, of a kind the decoder knows
    const NOT = /\.(svgz?|gif|avif|jxl|heic|ico|bmp|tiff?)$/i, KIND = /^image\/(jpe?g|pjpeg|png|webp)$/i;
    function fromSet(s) {
        let best = null, much = 0;
        for (const m of s.matchAll(/\s*(\S*[^\s,])(?:\s+([\d.]+)([wx])[^,]*)?\s*(?:,|$)/g)) {
            const n = m[2] ? +m[2] * (m[3] === 'x' ? 328 : 1) : 328;
            if (!best || (much < 640 ? n > much : n >= 640 && n < much)) { best = m[1]; much = n; }
        }
        return best;
    }
    function usable(h) {
        try { const u = new URL(h.trim(), href); return (u.protocol === 'https:' || u.protocol === 'http:') && !NOT.test(u.pathname) && u.href.length < 4000 ? u.href : null; } catch { return null; }
    }
    function choose(e) {
        const at = k => e.getAttribute(k) || '', of = [];
        if (e.parentNode?.localName === 'picture') for (const s of e.parentNode.children) if (s.localName === 'source' && (!s.hasAttribute('type') || KIND.test(s.getAttribute('type'))) && !/prefers-color-scheme:\s*light/.test(s.getAttribute('media') || '')) of.push(fromSet(s.getAttribute('srcset') || s.getAttribute('data-srcset') || ''));
        const lazy = [at('data-srcset') && fromSet(at('data-srcset')), at('data-src'), at('data-lazy-src'), at('data-original')], own = [at('srcset') && fromSet(at('srcset')), at('src')];
        of.push(...own.some(x => x && !x.startsWith('data:')) && !lazy.some(x => x) ? own : [...lazy, ...own]);
        for (const x of of) { const u = x && usable(x); if (u) return u; }
        return null;
    }
    const css = (e, k) => { const a = /^\s*(\d+)(px)?\s*$/.exec(e.getAttribute(k) || ''), b = new RegExp('(?:^|;)\\s*' + k + '\\s*:\\s*(\\d+)(?:\\.\\d+)?px').exec(e.getAttribute('style') || ''); return Math.min(9999, +(b || a || [0, 0])[1]); };
    function picture(e, style) {      // false: not one that can be shown, its words are
        const w = css(e, 'width'), h = css(e, 'height');
        if ((w && w < 40) || (h && h < 24) || inRow) return false;
        const u = choose(e);
        if (!u) return false;
        const alt = short(plain(e.getAttribute('alt') || link?.label || ''), 200);
        if (fold !== null) { emit(FOLD, 0, 0, 0, fold); fold = null; }
        if (!sent) { emit(BLOCK, block.kind, block.level, block.number, ''); sent = true; }
        if (link && !linkOpen) { emit(LINK, link.plain ? 1 : 0, link.script ? 1 : 0, link.id, link.to); linkOpen = true; }
        emit(IMAGE, 0, 0, 0, w + ' ' + h + '\n' + u + '\n' + alt); touching = false; space = true;
        return true;
    }
    function resolve(h) {
        h = h.trim();
        if (h[0] === '#') return h.length > 1 ? '#' + decode(h.slice(1)) : null;
        try {
            const u = new URL(h, href);
            if (u.protocol !== 'http:' && u.protocol !== 'https:') return null;
            return u.hash.length > 1 && u.href.split('#')[0] === here ? '#' + decode(u.hash.slice(1)) : u.href;
        } catch { return null; }
    }
    function hidden(e) {
        if (e.hasAttribute('hidden') && e.getAttribute('hidden') !== 'until-found') return true;
        if (e.getAttribute('aria-hidden') === 'true' && !e.querySelector('a[href],button')) return true;
        if (e.localName === 'dialog' && !e.hasAttribute('open')) return true;
        const st = e.getAttribute('style');
        return (st && /display\s*:\s*none|visibility\s*:\s*hidden/i.test(st)) || HIDDEN.test(e.getAttribute('class') || '');
    }
    function foldName(e, tag) {
        const as = ROLES[e.getAttribute('role')] || tag;
        if (folded || !FOLDS[as] || e.querySelector('h1,main,article')) return null;
        if (e.querySelectorAll('a[href]').length < 4) return null;
        const own = e.getAttribute('aria-label');
        return plain(own || FOLDS[as]).trim().slice(0, 60) || FOLDS[as];
    }
    const listens = e => P.listens(e, 'click') || P.listens(e, 'mousedown') || P.listens(e, 'pointerdown');
    const heard = e => { if (scripted) return true; for (let n = e; n && n.nodeType === 1; n = n.parentNode) if (listens(n)) return true; return false; };
    const short = (s, n) => { s = s.replace(/\s+/g, ' ').trim(); return s.length > n ? s.slice(0, n - 1).trim() + '\u2026' : s; };
    const FILE = /\.(zip|img|apk|xz|gz|bz2|zst|7z|tar|iso|bin|md5|sha256|asc|sig|txt|pdf|json)$/i;
    // a link that is only a picture: what it is called, or that it is a file
    const unseen = (e, to) => { const n = e.getAttribute('aria-label') || e.getAttribute('title'); if (n) return short(plain(n), 60); try { return to && to[0] !== '#' && FILE.test(new URL(to).pathname) ? 'download' : ''; } catch { return ''; } };
    const label = e => short(plain(e.getAttribute('aria-label') || visible(e) || e.getAttribute('title') || e.getAttribute('value') || ''), 40);
    function visible(e) { let s = ''; for (let n = e.firstChild; n; n = n.nextSibling) { if (n.nodeType === 3) s += n.data; else if (n.nodeType === 1 && !SKIP.has(n.localName) && !hidden(n)) s += n.localName === 'img' ? n.getAttribute('alt') ?? '' : ' ' + visible(n) + ' '; } return s; }
    function thing(type, a, id, s) {  // a button or tick box stands in the line, like a word
        closeLink(); touching = false;
        if (fold !== null) { emit(FOLD, 0, 0, 0, fold); fold = null; }
        if (!sent) { emit(BLOCK, block.kind, block.level, block.number, ''); sent = true; }
        emit(type, a, 0, id, s); space = true;
    }
    const says = e => { for (let n = e?.firstChild; n; n = n.nextSibling) if (n.nodeType === 3 && /[^\s|\u00b7\u2022,]/.test(n.data)) return true; return false; };   // words of its own
    function within(e, l, style, depth) {   // all of e is one link
        const old = link; closeLink(); link = l; l.prose = says(e.parentNode); kids(e, style, depth); closeLink(); link = old;
    }
    function control(e, tag) {
        const off = e.hasAttribute('disabled'), t = tag === 'input' ? e.type : tag;
        if (t === 'hidden' || t === 'file' || t === 'range' || t === 'color') return;
        if (t === 'checkbox' || t === 'radio') return thing(CHECK, (e.checked ? 1 : 0) | (t === 'radio' ? 2 : 0), P.id(e), '');
        if (t === 'button' || t === 'submit' || t === 'reset' || t === 'image') {
            const s = label(e) || (tag === 'input' ? {submit: 'send', reset: 'clear'}[t] ?? '' : '');
            if (s && (e.form || (!off && heard(e)))) thing(BUTTON, off ? 1 : e.form && e.type === 'submit' ? 2 : 0, P.id(e), s);
            return;
        }
        if (off) return;
        const own = e.id && [...document.querySelectorAll('label[for]')].find(l => l.getAttribute('for') === e.id);
        const name = plain(e.getAttribute('aria-label') || e.getAttribute('placeholder') || (own && own.textContent) || e.getAttribute('title') || e.getAttribute('name') || '').replace(/\s+/g, ' ').trim().slice(0, 80);
        if (tag === 'select') {              // closed: a button with what is chosen; open: its choices as links
            const l = P.options(e), now = P.picked(e);
            thing(BUTTON, 0, P.id(e), (name ? name + ': ' : '') + plain(now ? now.text : '') + (P.opened.has(e) ? '  \uf077' : '  \uf078'));
            if (P.opened.has(e)) for (const o of l) { if (o.hasAttribute('disabled')) continue; open(ITEM, 1); link = {id: P.id(o), to: '', plain: o !== now, script: true}; words(o.text || '-', o === now ? BOLD : 0); closeLink(); link = null; }
            open(PARA); return;
        }
        open(PARA); if (fold !== null) { emit(FOLD, 0, 0, 0, fold); fold = null; }
        emit(FIELD, t === 'password' ? 1 : tag === 'textarea' ? 2 : 0, 0, P.id(e), name + '\n' + e.value.slice(0, 4000)); open(PARA);
    }
    function row(tr, style) {         // a table's row: its cells one after another in one block
        open(ROW);
        for (const c of tr.children) {
            if (hidden(c)) continue;
            const before = sent;
            if (before) { closeLink(); pending = true; }
            inRow++; walk(c, style | (c.localName === 'th' ? BOLD : 0)); inRow--;
            pending = false;
        }
    }
    let host = null;                  // whose own inner tree is being read
    let inRow = 0, pending = false;
    function kids(e, style, depth) {
        const inner = e.shadowRoot;
        if (inner?.firstChild) { const old = host; host = e; for (let n = inner.firstChild; n; n = n.nextSibling) node(n, style, depth); host = old; return; }
        if (e.localName === 'slot' && host) { const h = host; host = null; for (let n = h.firstChild; n; n = n.nextSibling) node(n, style, depth); host = h; return; }
        const apart = SPREAD.test(e.getAttribute?.('class') || '') && !says(e);   // its parts stand side by side, not as one word
        for (let n = e.firstChild; n; n = n.nextSibling) { node(n, style, depth); if (apart && n.nodeType === 1) space = true; }
    }
    function node(n, style, depth) {
        if (n.nodeType === 3) {
            const s = n.data;
            if (pending && s.trim()) { pending = space = touching = false; emit(TEXT, MUTED, 0, 0, '  \u2022  '); }
            if (block.kind === PRE) { text(plain(s.replace(/\r/g, '').replace(/\t/g, '    ')), CODE); return; }
            words(s, style);
        } else if (n.nodeType === 1) walk(n, style, depth);
    }
    function walk(e, style = 0, depth = 0) {
        const tag = e.localName;
        if (SKIP.has(tag) || hidden(e)) return;
        const id = e.getAttribute('id') || (tag === 'a' && e.getAttribute('name'));
        if (id && targets.has(id)) emit(ANCHOR, 0, 0, 0, id);
        if (tag === 'br') { if (block.kind === PRE) text('\n', CODE); else if (inRow) space = true; else open(block.kind === ITEM ? PARA : block.kind, block.level); return; }
        if (tag === 'img') { if (picture(e, style)) return; const alt = plain(e.getAttribute('alt') || '').trim(); if (alt && alt.length < 200) { space = true; words(alt + ' ', style | MUTED); } return; }
        style |= INLINE[tag] || 0;
        if (tag === 'a') {
            const to = e.hasAttribute('href') ? resolve(e.getAttribute('href')) : null;
            const script = heard(e);
            const name = to !== null && !visible(e).trim() ? unseen(e, to) : '';
            if (name && !inRow && [...e.querySelectorAll('img')].some(i => choose(i))) within(e, {id: P.id(e), to, plain: false, script, label: name}, style, depth);
            else if (name) { closeLink(); link = {id: P.id(e), to, plain: false, script}; space = true; words(name, style); closeLink(); link = null; space = true; }
            else if (to !== null || listens(e) || e.hasAttribute('role')) within(e, {id: P.id(e), to: to ?? '', plain: false, script}, style, depth); else kids(e, style, depth);
            return;
        }
        if (tag === 'input' && link && /^(checkbox|radio)$/.test(e.type)) return;
        if (tag === 'input' || tag === 'button' || tag === 'select' || tag === 'textarea') return control(e, tag);
        if (!link && tag !== 'body' && e !== main) {
            const role = e.getAttribute('role');
            if (tag === 'summary' || (listens(e) && !e.querySelector('a[href],button,input,select,textarea') && e.textContent.trim().length < 300)) {
                const l = {id: P.id(e), to: '', plain: false, script: true};
                if (role === 'button' || tag === 'summary') { const s = label(e); if (s) { if (tag === 'summary') open(PARA); thing(BUTTON, 0, l.id, s + (tag === 'summary' ? e.parentNode.hasAttribute('open') ? '  \uf077' : '  \uf078' : '')); } if (tag === 'summary') open(PARA); return; }
                if (visible(e).trim()) { if (BLOCKS.has(tag) && !inRow && block.kind !== ITEM) open(PARA); within(e, l, style, depth); if (BLOCKS.has(tag) && !inRow) open(PARA); return; }
            }
            if (tag === 'label') { const c = e.hasAttribute('for') ? document.getElementById(e.getAttribute('for')) : e.querySelector('input'); if (c && /^(checkbox|radio)$/.test(c.type)) { const inside = e.contains(c); if (inside) { control(c, 'input'); space = true; } within(e, {id: P.id(c), to: '', plain: true, script: true}, style, depth); return; } }
        }
        if (tag === 'details' && !e.hasAttribute('open')) { for (const c of e.children) if (c.localName === 'summary') { walk(c, style, depth); break; } return; }
        if (inRow || !BLOCKS.has(tag)) {   // in a row everything stays on the row
            const apart = inRow && BLOCKS.has(tag); if (apart) space = true;
            kids(e, style, depth); if (apart) space = true;
            return;
        }
        if (e === main) {
            foldEnd(); kids(e, style, depth); foldStart('end of the page'); open(PARA);
            return;
        }
        const name = foldName(e, tag);
        if (name) foldStart(name);
        const outer = block;
        if (tag === 'hr') { if (fold === null) emit(BLOCK, LINE, 0, 0, ''); open(PARA); }
        else if (tag === 'tr') row(e, style);
        else if (/^h[1-6]$/.test(tag)) { open(HEAD, +tag[1]); kids(e, style, depth); }
        else if (tag === 'pre') { open(PRE); kids(e, style, depth); }
        else if (tag === 'li') {
            const ol = e.parentNode?.localName === 'ol'; let k = 0;
            if (ol) { const [to, n] = counted.get(e.parentNode) ?? [null, 0]; for (let p = e; p && p !== to; p = p.previousElementSibling) if (p.localName === 'li') k++; k += n; counted.set(e.parentNode, [e, k]); }
            const was = item; item = 0; open(ITEM, Math.max(1, depth), k); item = Math.max(1, depth); kids(e, style, depth); item = was;
        }
        else if (tag === 'ul' || tag === 'ol' || tag === 'menu') { open(PARA); kids(e, style, depth + 1); }
        else {
            // the first block inside a list item or a quote is still that item's line
            const keep = !sent && (block.kind === ITEM || block.kind === HEAD);
            const kind = tag === 'blockquote' ? QUOTE : outer.kind === QUOTE ? QUOTE : PARA;
            if (!keep) open(kind);
            kids(e, style, depth);
        }
        if (sent || block !== outer) open(outer.kind === QUOTE ? QUOTE : PARA);
        if (name) foldEnd();
    }
    open(PARA);
    const t = document.querySelector('title');
    emit(TITLE, 0, 0, 0, plain(t ? t.textContent : '').replace(/\s+/g, ' ').trim());
    // the main part, when the page names one and it holds most of what is worth reading
    let main = document.querySelector('main,[role=main]');
    if (main && (hidden(main) || !BLOCKS.has(main.localName) || main.textContent.trim().length < 200)) main = null;
    if (main) foldStart('menu');
    if (document.body) kids(document.body, 0, 0);
    if (main) foldEnd();
    closeLink();
}
