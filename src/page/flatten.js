// flatten.js: a page's elements -> the records of format.h. Text in reading order with its structure (headings, lists,
// tables, links); a site's colours, columns and positions are left out on purpose. What is only there to move around the
// site (what stands before and after the main part, nav, footer, side lists) goes into folds.
const END = 0, TITLE = 1, BLOCK = 2, TEXT = 3, LINK = 4, LINK_END = 5, ANCHOR = 6, FOLD = 7, FOLD_END = 8;
const PARA = 0, HEAD = 1, ITEM = 2, PRE = 3, QUOTE = 4, ROW = 5, LINE = 6;
const BOLD = 1, CODE = 2, MUTED = 4;
const set = s => new Set(s.split(' '));
const SKIP = set('title script style noscript template svg head iframe object embed canvas audio video map dialog select datalist input textarea button math');
const BLOCKS = set('address article aside blockquote body center details dd div dl dt fieldset figcaption figure footer form h1 h2 h3 h4 h5 h6 header hgroup hr legend li main menu nav ol p pre section summary table tbody td tfoot th thead tr ul');
const INLINE = {b: BOLD, strong: BOLD, th: BOLD, dt: BOLD, legend: BOLD, summary: BOLD, code: CODE, kbd: CODE, samp: CODE, tt: CODE, small: MUTED, figcaption: MUTED};
const HIDDEN = /(^|[\s_-])(sr-only|visually-hidden|visuallyhidden|screen-reader-text|screenreader|show-for-sr|mw-editsection|noprint|d-none)($|\s)/;
const FOLDS = {nav: 'menu', footer: 'end of the page', aside: 'beside the page'};
const ROLES = {navigation: 'nav', contentinfo: 'footer', complementary: 'aside'};

// signs our fonts do not have, written with ones they have; emoji and joiners go
const plain = s => s.replace(/[\u200b-\u200f\u2028-\u202e\u2060-\u206f\ufeff\ufe00-\ufe0f]/g, '').replace(/[\u2010\u2011\u2212]/g, '-')
    .replace(/[\u2002-\u200a\u202f\u205f\u3000]/g, ' ').replace(/[\u2190]/g, '<-').replace(/[\u2192\u279c\u27a1]/g, '->')
    .replace(/[\u25cf\u25aa\u2219\u30fb]/g, '\u2022').replace(/[\u2713\u2714]/g, 'yes').replace(/[\u2717\u2718]/g, 'no')
    .replace(/[\u2032]/g, "'").replace(/[\u2033]/g, '"').replace(/[\ud800-\udbff][\udc00-\udfff]/g, '');

export function flatten(document, href, emit) {
    let block = null;                 // the open block: {kind, level, number}, sent with its first text
    let sent = false, space = false;  // text is in it; a space waits for the next word
    let fold = null;                  // a fold's name until its first text: an empty one is never sent
    let touching = false;             // a link ended and nothing came after it yet
    let link = null, linkOpen = false, links = 0, folded = false;
    const here = href.split('#')[0];
    const targets = new Set();
    for (const a of document.querySelectorAll('a[href]')) {
        const h = a.getAttribute('href');
        if (h.length > 1 && h[0] === '#') targets.add(decode(h.slice(1)));
    }
    function decode(s) { try { return decodeURIComponent(s); } catch { return s; } }
    function foldStart(name) { closeLink(); folded = true; fold = name; }
    function foldEnd() { closeLink(); if (fold === null) emit(FOLD_END, 0, 0, 0, ''); fold = null; folded = false; open(PARA); }
    function closeLink() { if (linkOpen) { emit(LINK_END, 0, 0, 0, ''); linkOpen = false; touching = sent; } }
    function open(kind, level = 0, number = 0) { closeLink(); block = {kind, level, number}; sent = touching = space = false; }
    function text(s, style) {
        if (!s) return;
        if (fold !== null) { emit(FOLD, 0, 0, 0, fold); fold = null; }
        if (!sent) { emit(BLOCK, block.kind, block.level, block.number, ''); sent = true; }
        if (link && !linkOpen) {
            if (touching && s[0] !== ' ') emit(TEXT, 0, 0, 0, '    ');   // two links side by side (buttons on the page) stay two
            emit(LINK, 0, 0, ++links, link); linkOpen = true;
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
        if (lead && link && !linkOpen) { emit(TEXT, 0, 0, 0, ' '); touching = false; text(s, style); }
        else text((lead ? ' ' : '') + s, style);
        space = tail;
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
        if (e.getAttribute('aria-hidden') === 'true' && !e.querySelector('a[href]')) return true;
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
    let inRow = 0, pending = false;
    function kids(e, style, depth) { for (let n = e.firstChild; n; n = n.nextSibling) node(n, style, depth); }
    function node(n, style, depth) {
        if (n.nodeType === 3) {
            const s = n.data;
            if (pending && s.trim()) { pending = false; space = false; emit(TEXT, MUTED, 0, 0, '  \u2022  '); }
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
        if (tag === 'img') { const alt = plain(e.getAttribute('alt') || '').trim(); if (alt && alt.length < 200) { space = true; words(alt + ' ', style | MUTED); } return; }
        style |= INLINE[tag] || 0;
        if (tag === 'a') {
            const to = e.hasAttribute('href') ? resolve(e.getAttribute('href')) : null, old = link;
            if (to) { closeLink(); link = to; }
            kids(e, style, depth);
            if (to) { closeLink(); link = old; }
            return;
        }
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
            if (ol) for (let p = e; p; p = p.previousElementSibling) if (p.localName === 'li') k++;
            open(ITEM, Math.max(1, depth), k); kids(e, style, depth);
        }
        else if (tag === 'ul' || tag === 'ol' || tag === 'menu') { open(PARA); kids(e, style, depth + 1); }
        else {
            // the first block inside a list item or a quote is still that item's line
            const keep = !sent && (block.kind === ITEM || block.kind === HEAD);
            const kind = tag === 'blockquote' ? QUOTE : outer.kind === QUOTE ? QUOTE : PARA;
            if (!keep) open(kind);
            kids(e, style, depth);
        }
        if (sent || block.kind !== outer.kind) open(outer.kind === QUOTE ? QUOTE : PARA);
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
    emit(END, 0, 0, 0, '');
}
