// wasm.js: the WebAssembly names scripts know, over what wasm.c does. Every object here stands for one of wasm.c's.
export function webassembly(w) {
    const own = new WeakMap(), pub = new Map(), named = (o, n) => Object.defineProperty(o, Symbol.toStringTag, {value: n, configurable: true});
    const of = (o, C, what) => { const h = o instanceof C && own.get(o); if (!h) throw new TypeError(`WebAssembly: not a ${what}`); return h; };
    const err = n => { const C = {[n]: class extends Error {}}[n]; Object.defineProperty(C.prototype, 'name', {value: n, configurable: true, writable: true}); return C; };
    const CompileError = err('CompileError'), LinkError = err('LinkError'), RuntimeError = err('RuntimeError');
    w.errors(CompileError, LinkError, RuntimeError);
    const KIND = ['function', 'table', 'memory', 'global', 'tag'];
    const bytes = b => { if (b instanceof ArrayBuffer) return new Uint8Array(b); if (ArrayBuffer.isView(b)) return new Uint8Array(b.buffer, b.byteOffset, b.byteLength); throw new TypeError('WebAssembly: an ArrayBuffer or a view of one was expected'); };
    const shown = (kind, h) => { if (kind === 0) return h; if (!pub.has(h)) { const o = Object.create([, Table, Memory, Global][kind].prototype); own.set(o, h); pub.set(h, o); } return pub.get(h); };

    class Module {
        constructor(b) { own.set(this, w.module(bytes(b))); }
        static exports(m) { return w.exports(of(m, Module, 'Module')).map(([name, k]) => ({name, kind: KIND[k]})); }
        static imports(m) { return w.imports(of(m, Module, 'Module')).map(([module, name, k]) => ({module, name, kind: KIND[k]})); }
        static customSections(m, n) { if (n === undefined) throw new TypeError('WebAssembly: a name is needed'); return w.custom(of(m, Module, 'Module'), String(n)); }
    }
    class Instance {
        constructor(m, given) {
            const h = of(m, Module, 'Module'), want = w.imports(h);
            if (given !== undefined && Object(given) !== given || want.length && given === undefined) throw new TypeError('WebAssembly.Instance(): imports must be an object');
            const l = want.map(([module, name, k]) => {
                const from = given[module]; if (Object(from) !== from) throw new TypeError(`WebAssembly.Instance(): import "${module}" is not an object`);
                const v = from[name];
                return k > 0 && k < 4 && Object(v) === v ? own.get(v) ?? v : v;
            });
            const e = Object.create(null);
            for (const [name, k, o] of w.instance(h, l)) if (k < 4) Object.defineProperty(e, name, {value: shown(k, o), enumerable: true});
            Object.defineProperty(this, 'exports', {value: Object.freeze(e), enumerable: true, configurable: true});
        }
    }

    // a memory, table or global of a script's own is what a module with nothing else in it exports
    const leb = n => { const l = []; do { l.push(n & 127 | (n > 127 ? 128 : 0)); n = Math.floor(n / 128); } while (n); return l; };
    const section = (id, l) => [id, ...leb(l.length), ...l];
    const alone = (kind, id, l) => w.instance(w.module(new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, ...section(id, [1, ...l]), ...section(7, [1, 0, kind, 0])])), [])[0][2];
    const TYPE = {i32: 0x7f, i64: 0x7e, f32: 0x7d, f64: 0x7c, anyfunc: 0x70, funcref: 0x70, externref: 0x6f}, ZERO = {i32: [0x41, 0], i64: [0x42, 0], f32: [0x43, 0, 0, 0, 0], f64: [0x44, 0, 0, 0, 0, 0, 0, 0, 0], anyfunc: [0xd0, 0x70], funcref: [0xd0, 0x70], externref: [0xd0, 0x6f]};
    const size = (v, most, what) => { const n = Math.trunc(Number(v)); if (!(n >= 0 && n <= most)) throw new TypeError(`WebAssembly: ${what} is not a size that can be`); return n; };
    const limits = (d, most) => {
        if (Object(d) !== d) throw new TypeError('WebAssembly: a description was expected');
        const first = d.initial ?? d.minimum; if (first === undefined) throw new TypeError('WebAssembly: "initial" is needed');
        const a = size(first, most, 'initial'), b = d.maximum === undefined ? null : size(d.maximum, most, 'maximum');
        if (b !== null && b < a) throw new RangeError('WebAssembly: "maximum" is less than "initial"');
        return b === null ? [0, ...leb(a)] : [1, ...leb(a), ...leb(b)];
    };
    const made = (o, make) => { let h; try { h = make(); } catch (e) { throw e instanceof CompileError || e instanceof LinkError ? new RangeError(e.message) : e; } own.set(o, h); pub.set(h, o); return h; };
    class Memory {
        constructor(d) { const l = limits(d, 65536); if (d.shared) throw new TypeError('WebAssembly.Memory(): shared memories are not supported'); made(this, () => alone(2, 5, l)); }
        get buffer() { return w.buffer(of(this, Memory, 'Memory')); }
        grow(n) { return w.grow(of(this, Memory, 'Memory'), size(n, 0xffffffff, 'the number of pages')); }
    }
    const first = (v, a, type) => a.length || type !== 'externref' ? v ?? null : undefined;   // what is not given: undefined in a table of values, null in one of functions
    class Table {
        constructor(d, ...v) {
            const l = limits(d, 0xffffffff), t = String(d.element); if (t !== 'anyfunc' && t !== 'funcref' && t !== 'externref') throw new TypeError('WebAssembly.Table(): "element" must be anyfunc or externref');
            const h = made(this, () => alone(1, 4, [TYPE[t], ...l])), x = first(v[0], v, t);
            if (x !== null) for (let i = 0, n = w.size(h); i < n; i++) w.set(h, i, x);
        }
        get length() { return w.size(of(this, Table, 'Table')); }
        get(i) { return w.get(of(this, Table, 'Table'), size(i, 0xffffffff, 'the place')); }
        set(i, v = null) { w.set(of(this, Table, 'Table'), size(i, 0xffffffff, 'the place'), v); }
        grow(n, v = null) { return w.longer(of(this, Table, 'Table'), size(n, 0xffffffff, 'the number of places'), v); }
    }
    class Global {
        constructor(d, v) {
            if (Object(d) !== d) throw new TypeError('WebAssembly.Global(): a description was expected');
            const m = d.mutable ? 1 : 0, t = String(d.value); if (!Object.hasOwn(TYPE, t)) throw new TypeError('WebAssembly.Global(): "value" is not a type');
            const h = made(this, () => alone(3, 6, [TYPE[t], m, ...ZERO[t], 0x0b]));
            if (v !== undefined || (t === 'externref' && arguments.length > 1)) w.store(h, v, true);
        }
        get value() { return w.value(of(this, Global, 'Global')); }
        set value(v) { w.store(of(this, Global, 'Global'), v, false); }
        valueOf() { return this.value; }
    }

    const compile = async b => new Module(b);
    const instantiate = async (b, given) => { if (b instanceof Module) return new Instance(b, given); const module = await compile(b); return {module, instance: new Instance(module, given)}; };
    const coming = async r => {
        r = await r;
        if (typeof r?.arrayBuffer !== 'function' || !r.headers) throw new TypeError('WebAssembly: a Response was expected');
        if (!r.ok) throw new TypeError('WebAssembly: the answer was ' + r.status);
        if ((r.headers.get('content-type') ?? '').split(';')[0].trim().toLowerCase() !== 'application/wasm') throw new TypeError('WebAssembly: the type of the answer is not application/wasm');
        return r.arrayBuffer();
    };
    const W = {
        validate(b) { b = bytes(b); try { w.module(b); return true; } catch (e) { if (e instanceof CompileError) return false; throw e; } },
        compile, instantiate, async compileStreaming(r) { return compile(await coming(r)); }, async instantiateStreaming(r, given) { return instantiate(await coming(r), given); }
    };
    for (const [n, C] of Object.entries({Module, Instance, Memory, Table, Global})) named(C.prototype, 'WebAssembly.' + n);
    for (const [n, C] of Object.entries({Module, Instance, Memory, Table, Global, CompileError, LinkError, RuntimeError})) Object.defineProperty(W, n, {value: C, configurable: true, writable: true});
    return named(W, 'WebAssembly');
}
