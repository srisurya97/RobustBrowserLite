// shims.js: names the libraries look for when they load and QuickJS does not have. Loaded before them.
// Intl, English only and short: 26 Dec 2026, 1,234, "3 days ago"
if (!globalThis.Intl) {
    const opt = () => ({locale: 'en', timeZone: 'UTC', numberingSystem: 'latn', calendar: 'gregory'}), months = 'Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec'.split(' '), two = n => String(n).padStart(2, '0');
    const make = (f, more = {}) => { const C = function (l, o) { if (!(this instanceof C)) return new C(l, o); this.o = o ?? {}; this.format = (...a) => f(this.o, ...a); }; C.prototype.resolvedOptions = function () { return {...opt(), ...this.o}; }; C.prototype.formatToParts = function (...a) { return [{type: 'literal', value: this.format(...a)}]; }; C.supportedLocalesOf = () => ['en']; Object.assign(C.prototype, more); return C; };
    const day = (o, d) => { d = new Date(d ?? Date.now()); if (isNaN(d)) throw new RangeError('no date'); const t = `${two(d.getUTCHours())}:${two(d.getUTCMinutes())}`, x = `${d.getUTCDate()} ${months[d.getUTCMonth()]} ${d.getUTCFullYear()}`, clock = o.hour || o.timeStyle, date = o.day || o.month || o.year || o.dateStyle || o.weekday; return clock && !date ? t : clock ? x + ' ' + t : x; };
    globalThis.Intl = {DateTimeFormat: make(day), getCanonicalLocales: l => [].concat(l ?? 'en'), supportedValuesOf: () => [],
        NumberFormat: make((o, n) => { const p = o.style === 'percent', d = o.maximumFractionDigits ?? (p ? 0 : 3); let s = Number(p ? n * 100 : n).toFixed(Math.min(d, 20)); if (s.includes('.')) s = s.replace(/0+$/, '').replace(/\.$/, ''); if (o.useGrouping !== false) s = s.replace(/^-?\d+/, x => x.replace(/\B(?=(\d{3})+$)/g, ',')); return s + (p ? '%' : ''); }),
        RelativeTimeFormat: make((o, n, u) => { u = String(u).replace(/s$/, ''); const a = Math.abs(n), w = `${a} ${u}${a === 1 ? '' : 's'}`; return n < 0 || Object.is(n, -0) ? w + ' ago' : 'in ' + w; }),
        ListFormat: make((o, l) => [...l].join(', ')), DurationFormat: make((o, d) => Object.entries(d).filter(e => e[1]).map(e => e[1] + ' ' + e[0]).join(' ')), DisplayNames: make((o, x) => x, {of: x => x}),
        PluralRules: make(() => '', {select: n => n === 1 ? 'one' : 'other'}), Collator: make(() => '', {compare: (a, b) => a < b ? -1 : a > b ? 1 : 0}),
        Segmenter: make(() => '', {segment: s => [...s].map((c, i) => ({segment: c, index: i}))})};
}
if (!globalThis.TextEncoder) {
    globalThis.TextEncoder = class { encoding = 'utf-8'; encode(s = '') { const b = unescape(encodeURIComponent(String(s).replace(/[\ud800-\udbff](?![\udc00-\udfff])|(?<![\ud800-\udbff])[\udc00-\udfff]/g, '\ufffd'))), a = new Uint8Array(b.length); for (let i = 0; i < b.length; i++) a[i] = b.charCodeAt(i); return a; } encodeInto(s, to) { const a = this.encode(s).subarray(0, to.length); to.set(a); return {read: s.length, written: a.length}; } };
    globalThis.TextDecoder = class { encoding = 'utf-8'; decode(v) { if (!v) return ''; const a = v instanceof ArrayBuffer ? new Uint8Array(v) : new Uint8Array(v.buffer, v.byteOffset, v.byteLength); let s = ''; for (let i = 0; i < a.length;) { const c = a[i++], n = c < 0x80 ? 0 : c >> 5 === 6 ? 1 : c >> 4 === 14 ? 2 : c >> 3 === 30 ? 3 : -1; let p = n < 0 ? 0xfffd : n ? c & (0x3f >> n) : c; for (let k = 0; k < n; k++) { if ((a[i] & 0xc0) !== 0x80) { p = 0xfffd; break; } p = p << 6 | a[i++] & 63; } s += String.fromCodePoint(p > 0x10ffff ? 0xfffd : p); } return s.replace(/^\ufeff/, ''); } };
}
if (!globalThis.console) globalThis.console = {log() {}, info() {}, warn() {}, error() {}, debug() {}};
