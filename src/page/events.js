// events.js: events as browsers have them (down from the window, at the element, up again), in place of LinkeDOM's simple ones.
const all = new WeakMap();   // target -> type -> [{f, capture, once}]
let nowEvent;

export class Event {
    #stop = 0; #prevented = false; #passive = false;
    static { this.run = (e, target, path) => {
        e.target = target; e.srcElement = target; e.#stop = 0; e.composedPath = () => path.slice(); e.isTrusted ??= false;
        const at = (t, phase, want) => {
            const l = all.get(t)?.get(e.type);
            e.currentTarget = t; e.eventPhase = phase;
            for (const h of l ? l.slice() : []) {
                if (want !== null && h.capture !== want) continue;
                if (h.gone) continue;
                if (h.once) remove(t, e.type, h.f, h.capture);
                e.#passive = h.passive;
                try { typeof h.f === 'function' ? h.f.call(t, e) : h.f.handleEvent(e); } catch (x) { report(x); }
                e.#passive = false;
                if (e.#stop === 2) return;
            }
            const on = want !== true && (t['on' + e.type] ?? attribute(t, 'on' + e.type));
            if (typeof on === 'function' && !l?.some(h => h.f === on)) try { if (on.call(t, e) === false) e.preventDefault(); } catch (x) { report(x); }
        };
        const old = nowEvent; nowEvent = e;
        for (let i = path.length - 1; i > 0 && !e.#stop; i--) at(path[i], 1, true);
        if (!e.#stop) at(target, 2, null);
        if (e.bubbles) for (let i = 1; i < path.length && !e.#stop; i++) at(path[i], 3, false);
        nowEvent = old; e.currentTarget = null; e.eventPhase = 0;
        return !e.#prevented;
    }; }
    constructor(type, o = {}) {
        this.type = String(type); this.bubbles = !!o?.bubbles; this.cancelable = !!o?.cancelable; this.composed = !!o?.composed;
        this.timeStamp = performance.now(); this.target = null; this.currentTarget = null; this.eventPhase = 0;
        for (const k in o) if (!(k in this)) this[k] = o[k];
    }
    get defaultPrevented() { return this.#prevented; }
    get returnValue() { return !this.#prevented; }
    set returnValue(v) { if (!v) this.preventDefault(); }
    get cancelBubble() { return this.#stop > 0; }
    set cancelBubble(v) { if (v) this.stopPropagation(); }
    preventDefault() { if (this.cancelable && !this.#passive) this.#prevented = true; }
    stopPropagation() { this.#stop = Math.max(this.#stop, 1); }
    stopImmediatePropagation() { this.#stop = 2; }
    initEvent(t, b, c) { this.type = t; this.bubbles = !!b; this.cancelable = !!c; }
    composedPath() { return []; }
}
for (const [k, v] of Object.entries({NONE: 0, CAPTURING_PHASE: 1, AT_TARGET: 2, BUBBLING_PHASE: 3})) Event[k] = Event.prototype[k] = v;
const kind = (name, Base, defaults = {}) => ({[name]: class extends Base { constructor(t, o) { super(t, {...defaults, ...o}); } }})[name];
const UIEvent = kind('UIEvent', Event, {detail: 0, view: null});
const MouseEvent = kind('MouseEvent', UIEvent, {button: 0, buttons: 0, clientX: 0, clientY: 0, pageX: 0, pageY: 0, screenX: 0, screenY: 0, ctrlKey: false, shiftKey: false, altKey: false, metaKey: false, relatedTarget: null});
export const kinds = {Event, UIEvent, MouseEvent,
    CustomEvent: class CustomEvent extends Event { constructor(t, o) { super(t, o); this.detail = o?.detail ?? null; } initCustomEvent(t, b, c, d) { this.initEvent(t, b, c); this.detail = d; } },
    PointerEvent: kind('PointerEvent', MouseEvent, {pointerId: 1, pointerType: 'touch', isPrimary: true}),
    KeyboardEvent: kind('KeyboardEvent', UIEvent, {key: '', code: '', keyCode: 0, which: 0, ctrlKey: false, shiftKey: false, altKey: false, metaKey: false, repeat: false}),
    InputEvent: kind('InputEvent', UIEvent, {data: null, inputType: 'insertText'}), FocusEvent: kind('FocusEvent', UIEvent, {relatedTarget: null}),
    TouchEvent: kind('TouchEvent', UIEvent, {touches: [], changedTouches: []}), WheelEvent: kind('WheelEvent', MouseEvent, {deltaX: 0, deltaY: 0}),
    SubmitEvent: kind('SubmitEvent', Event, {submitter: null}), PopStateEvent: kind('PopStateEvent', Event, {state: null}), HashChangeEvent: kind('HashChangeEvent', Event),
    MessageEvent: kind('MessageEvent', Event, {data: null, origin: '', ports: []}), ErrorEvent: kind('ErrorEvent', Event, {message: '', error: null}),
    ProgressEvent: kind('ProgressEvent', Event, {loaded: 0, total: 0, lengthComputable: false}), StorageEvent: kind('StorageEvent', Event), PageTransitionEvent: kind('PageTransitionEvent', Event, {persisted: false}),
    AnimationEvent: kind('AnimationEvent', Event), TransitionEvent: kind('TransitionEvent', Event), PromiseRejectionEvent: kind('PromiseRejectionEvent', Event), ToggleEvent: kind('ToggleEvent', Event),
    ClipboardEvent: kind('ClipboardEvent', Event), DragEvent: kind('DragEvent', MouseEvent), BeforeUnloadEvent: kind('BeforeUnloadEvent', Event)};

let report = () => {};
export const onError = f => { report = f; };
export const current = () => nowEvent;
function attribute(t, name) {   // onclick="..." in the page
    const code = t.getAttribute?.(name);
    if (!code) return null;
    try { return new Function('event', code); } catch (e) { report(e); return null; }
}
const flag = o => typeof o === 'boolean' ? o : !!o?.capture;
export function add(t, type, f, o) {
    if (!f) return;
    const m = all.get(t) ?? all.set(t, new Map()).get(t), l = m.get(type) ?? m.set(type, []).get(type), capture = flag(o);
    if (l.some(h => h.f === f && h.capture === capture)) return;
    l.push({f, capture, once: !!o?.once, passive: !!o?.passive});
    o?.signal?.addEventListener('abort', () => remove(t, type, f, capture));
}
export function remove(t, type, f, o) {
    const l = all.get(t)?.get(type), i = l ? l.findIndex(h => h.f === f && h.capture === flag(o)) : -1;
    if (i >= 0) l.splice(i, 1)[0].gone = true;
}
export const listens = (t, type) => !!all.get(t)?.get(type)?.length || typeof t['on' + type] === 'function' || !!t.hasAttribute?.('on' + type);
export function send(t, e, window) {
    const path = [t];
    for (let n = t.nodeType ? t : null; n;) { n = n.parentNode ?? n.host ?? null; if (n) path.push(n); }
    if (t.nodeType && path[path.length - 1].nodeType === 9 && e.type !== 'load') path.push(window);
    return Event.run(e, t, path);
}
// for things that are no elements: AbortSignal, XMLHttpRequest, the window
export class Target {
    addEventListener(t, f, o) { add(this, t, f, o); }
    removeEventListener(t, f, o) { remove(this, t, f, o); }
    dispatchEvent(e) { return send(this, e, globalThis); }
}
