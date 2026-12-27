/* wasm.c: WebAssembly for a page's scripts. wasm3 reads, checks and runs the modules, step by step: it makes no machine code, so the
 * lock (lock.h) stays as it is. wasm.js makes the names scripts know out of what is here. A page may give these functions anything,
 * in any order: every value is checked here, not there.
 * What an instance owns lives as long as the page does: another one may hold its functions in a table. */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "quickjs.h"
#include "wasm.h"
#include "m3_env.h"
#include "m3_exec_defs.h"
#include "m3_validate.h"

#define FN(name) static JSValue name(JSContext *c, JSValueConst self, int n, JSValueConst *v)
#define NEED(k) (void)self; if (n < (k)) return JS_ThrowTypeError(c, "%d values", (k))
#define STACK (1u << 20)          /* bytes for the values of the modules' functions */
enum { MODULE = 9 };              /* the other kinds have the numbers the format gives them: d_externalKind_... */
typedef struct {
    int kind;
    union { void *p; IM3Function f; IM3Memory m; IM3Table t; IM3Global g; IM3Module mod; };
    JSValue obj;                  /* its one object: a function, or what wasm.js puts its own around */
    JSValue buf;                  /* a memory's ArrayBuffer, while a script has one */
    uint8_t *at, *bytes; size_t len; bool used;
} thing;
static IM3Environment env;
static IM3Runtime run;
static JSClassID cls;
static JSValue errs[3], thrown;   /* CompileError, LinkError, RuntimeError; what a script threw under a module */
static uint64_t room;             /* bytes all memories together may have */
static int depth;                 /* > 0: values of a module are on their way */
static bool (*late)(void);
static const char IN_JS[] = "a script threw", TOO_LONG[] = "it took too long";
enum { COMPILE, LINK, RUNTIME };

/* ---- wasm3 asks here every 4096 loop turns and calls whether to go on ---- */
uint32_t rbl_turns;
M3Result m3_Yield(void) { return ++rbl_turns & 4095 || !late() ? NULL : TOO_LONG; }
M3Result rbl_stop(void) { return late() ? TOO_LONG : NULL; }

/* ---- pointer -> thing ---- */
typedef struct { struct { const void *k; thing *t; } *s; size_t n, cap; } map;
static map things, functions;     /* by wasm3's pointer; by the script's function */
static size_t slot_of(const map *m, const void *k) {
    size_t i = (size_t)(((uintptr_t)k >> 4) * 11400714819323198485ull) & (m->cap - 1);
    while (m->s[i].k && m->s[i].k != k) i = (i + 1) & (m->cap - 1);
    return i;
}
static thing *look(const map *m, const void *k) { return m->cap ? m->s[slot_of(m, k)].t : NULL; }
static bool keep(map *m, const void *k, thing *t) {
    if (m->n * 2 >= m->cap) {
        map b = {calloc(m->cap ? m->cap * 2 : 64, sizeof *b.s), m->n, m->cap ? m->cap * 2 : 64};
        if (!b.s) return false;
        for (size_t i = 0; i < m->cap; i++) if (m->s[i].k) b.s[slot_of(&b, m->s[i].k)] = m->s[i];
        free(m->s); *m = b;
    }
    size_t i = slot_of(m, k);
    m->s[i].k = k; m->s[i].t = t; m->n++;
    return true;
}

/* ---- what goes wrong ---- */
static JSValue fail(JSContext *c, int kind, const char *what, const char *more) {
    char s[256];
    if (!strncmp(what, "[trap] ", 7)) what += 7;
    snprintf(s, sizeof s, "%s%s%s", what, more ? ": " : "", more ? more : "");
    JSValue m = JS_NewString(c, s), e = JS_CallConstructor(c, errs[kind], 1, &m);
    JS_FreeValue(c, m);
    return JS_IsException(e) ? e : JS_Throw(c, e);
}
static JSValue trapped(JSContext *c, M3Result r) {
    if (r == IN_JS) { JSValue e = thrown; thrown = JS_UNDEFINED; return JS_Throw(c, e); }
    if (r == TOO_LONG) {          /* as main.c's own limit: no script catches it */
        JS_ThrowInternalError(c, "interrupted");
        JSValue e = JS_GetException(c);
        JS_SetUncatchableError(c, e);
        return JS_Throw(c, e);
    }
    if (r == m3Err_trapStackOverflow) return JS_ThrowRangeError(c, "Maximum call stack size exceeded");
    if (strstr(r, "memory limit") || strstr(r, "memory allocation") || strstr(r, "table elements limit")) return JS_ThrowRangeError(c, "WebAssembly: out of memory");
    return fail(c, RUNTIME, r, NULL);
}

/* ---- a script's values a module holds (externref): a number for each; those no module has any more go ---- */
static struct { JSValue v; bool used, seen; } *refs;
static size_t nrefs, capref, live, next_sweep = 256, first_free;
static void seen(const void *p) { uintptr_t i = (uintptr_t)p; if (i && i <= nrefs) refs[i - 1].seen = true; }
static void sweep(JSContext *c) {
    for (size_t i = 0; i < nrefs; i++) refs[i].seen = false;
    for (IM3Module m = run->modules; m; m = m->next) {
        for (u32 i = 0; i < m->numGlobals; i++) if (m->globals[i].type == c_m3Type_externref) seen(m->globals[i].refValue);
        for (u32 i = 0; i < m->numTables; i++) if (m->tables[i]->type == c_m3Type_externref) for (u32 k = 0; m->tables[i]->elements && k < m->tables[i]->size; k++) seen(m->tables[i]->elements[k]);
        for (u32 i = 0; i < m->numElementSegments; i++) if (m->elementSegments[i].type == c_m3Type_externref && m->elementSegments[i].resolved) for (u32 k = 0; k < m->elementSegments[i].numElements; k++) seen(m->elementSegments[i].resolved[k]);
    }
    for (size_t i = 0; i < nrefs; i++) if (refs[i].used && !refs[i].seen) { refs[i].used = false; live--; JSValue v = refs[i].v; refs[i].v = JS_UNDEFINED; JS_FreeValue(c, v); }
    first_free = 0; next_sweep = live * 2 < 256 ? 256 : live * 2;
}
static bool hold(JSContext *c, JSValueConst v, uint64_t *out) {
    while (first_free < nrefs && refs[first_free].used) first_free++;
    if (first_free == nrefs) {
        if (nrefs == capref) {
            size_t k = capref ? capref * 2 : 256;
            void *p = realloc(refs, k * sizeof *refs);
            if (!p) { JS_ThrowOutOfMemory(c); return false; }
            refs = p; capref = k;
        }
        nrefs++;
    }
    refs[first_free].v = JS_DupValue(c, v); refs[first_free].used = true;
    live++; *out = ++first_free;
    return true;
}
static void enter(JSContext *c) { if (!depth && live >= next_sweep) sweep(c); depth++; }

/* ---- things and their objects ---- */
static void gone(JSRuntime *r, JSValueConst o) {   /* only modules go; what the scripts hold of an instance stays */
    (void)r;
    thing *t = JS_GetOpaque(o, cls);
    if (!t || t->kind != MODULE) return;
    m3_FreeModule(t->mod);
    if (!t->used) free(t->bytes);
    free(t);
}
static thing *is(JSContext *c, JSValueConst v, int kind) {
    thing *t = JS_GetOpaque(v, cls);
    if (t && t->kind == kind) return t;
    JS_ThrowTypeError(c, "WebAssembly: not the right kind of object");
    return NULL;
}
static JSValue call(JSContext *c, IM3Function f, int n, JSValueConst *v);
static JSValue called(JSContext *c, JSValueConst self, int n, JSValueConst *v, int magic, JSValueConst *data) {
    (void)self; (void)magic;
    thing *t = JS_GetOpaque(data[0], cls);
    return t && t->kind == d_externalKind_function ? call(c, t->f, n, v) : JS_ThrowTypeError(c, "not a function");
}
static JSValue object(JSContext *c, int kind, void *p) {   /* the same one every time */
    thing *t = look(&things, p);
    if (t) return JS_DupValue(c, t->obj);
    JSValue o = JS_NewObjectClass(c, (int)cls);
    if (JS_IsException(o)) return o;
    if (!(t = calloc(1, sizeof *t))) { JS_FreeValue(c, o); return JS_ThrowOutOfMemory(c); }
    t->kind = kind; t->p = p; t->obj = o; t->buf = JS_UNDEFINED;
    JS_SetOpaque(o, t);
    if (kind == d_externalKind_function) {
        char name[16];
        snprintf(name, sizeof name, "%u", (unsigned)(t->f - t->f->module->functions));
        t->obj = JS_NewCFunctionData2(c, called, name, GetFuncTypeNumParams(t->f->funcType), 0, 1, &o);
        JS_FreeValue(c, o);
        if (JS_IsException(t->obj)) return JS_EXCEPTION;          /* the thing went into the failed function's data: a few bytes stay */
        if (!keep(&functions, JS_VALUE_GET_PTR(t->obj), t)) return JS_ThrowOutOfMemory(c);
    }
    if (!keep(&things, p, t)) return JS_ThrowOutOfMemory(c);
    return JS_DupValue(c, t->obj);
}
static thing *function(JSValueConst v) { return JS_IsObject(v) ? look(&functions, JS_VALUE_GET_PTR(v)) : NULL; }

/* ---- values ---- */
static bool to_wasm(JSContext *c, int type, JSValueConst v, uint64_t *out) {
    double d; int32_t i; int64_t l; float f;
    *out = 0;
    switch (type) {
    case c_m3Type_i32: if (JS_ToInt32(c, &i, v)) return false; memcpy(out, &i, 4); return true;
    case c_m3Type_i64:
        if (JS_IsNumber(v)) { JS_ThrowTypeError(c, "cannot convert a number to a BigInt"); return false; }
        if (JS_ToBigInt64(c, &l, v)) return false;
        memcpy(out, &l, 8); return true;
    case c_m3Type_f32: if (JS_ToFloat64(c, &d, v)) return false; f = (float)d; memcpy(out, &f, 4); return true;
    case c_m3Type_f64: if (JS_ToFloat64(c, &d, v)) return false; memcpy(out, &d, 8); return true;
    case c_m3Type_externref: return JS_IsNull(v) || hold(c, v, out);
    case c_m3Type_funcref: {
        thing *t = function(v);
        if (!t && !JS_IsNull(v)) { JS_ThrowTypeError(c, "WebAssembly: only its own functions and null can be here"); return false; }
        if (t) memcpy(out, &t->f, sizeof t->f);
        return true; }
    }
    JS_ThrowTypeError(c, "WebAssembly: a script has no such value");
    return false;
}
static JSValue from_wasm(JSContext *c, int type, const uint64_t *in) {
    int32_t i; int64_t l; float f; double d; IM3Function fn;
    switch (type) {
    case c_m3Type_i32: memcpy(&i, in, 4); return JS_NewInt32(c, i);
    case c_m3Type_i64: memcpy(&l, in, 8); return JS_NewBigInt64(c, l);
    case c_m3Type_f32: memcpy(&f, in, 4); return JS_NewFloat64(c, (double)f);
    case c_m3Type_f64: memcpy(&d, in, 8); return JS_NewFloat64(c, d);
    case c_m3Type_externref: return *in && *in <= nrefs && refs[*in - 1].used ? JS_DupValue(c, refs[*in - 1].v) : JS_NULL;
    case c_m3Type_funcref: memcpy(&fn, in, sizeof fn); return fn ? object(c, d_externalKind_function, Function_Implementation(fn)) : JS_NULL;
    }
    return JS_ThrowTypeError(c, "WebAssembly: a script has no such value");
}

/* ---- memories: a module can move one while it runs. Before any script runs again, ArrayBuffers of the old place are emptied ---- */
static thing **mems; static size_t nmems;
static uint8_t *place(const thing *t, size_t *len) { *len = t->m->mallocated ? t->m->mallocated->length : 0; return t->m->mallocated ? m3MemData(t->m->mallocated) : NULL; }
static void moved(JSContext *c, thing *t) {
    if (JS_IsUndefined(t->buf)) return;
    JS_DetachArrayBuffer(c, t->buf); JS_FreeValue(c, t->buf); t->buf = JS_UNDEFINED;
}
static void look_at_memories(JSContext *c) {
    for (size_t i = 0; i < nmems; i++) { size_t l; uint8_t *p = place(mems[i], &l); if (p != mems[i]->at || l != mems[i]->len) moved(c, mems[i]); }
}
FN(js_buffer) {
    NEED(1);
    thing *t = is(c, v[0], d_externalKind_memory);
    if (!t) return JS_EXCEPTION;
    look_at_memories(c);
    if (JS_IsUndefined(t->buf)) {
        bool known = false;
        for (size_t i = 0; i < nmems; i++) known |= mems[i] == t;
        if (!known) {
            thing **m = realloc(mems, (nmems + 1) * sizeof *m);
            if (!m) return JS_ThrowOutOfMemory(c);
            mems = m; mems[nmems++] = t;
        }
        t->at = place(t, &t->len);
        if (!t->at) return JS_ThrowRangeError(c, "WebAssembly: this memory is not there");
        JSValue b = JS_NewArrayBuffer(c, t->at, t->len, 0, NULL, NULL, false);
        if (JS_IsException(b)) return b;
        t->buf = b;
    }
    return JS_DupValue(c, t->buf);
}
/* ArrayBuffer.prototype.transfer and its kin would hand a memory's place to a buffer this file knows nothing of: not for these */
static JSValue transfer(JSContext *c, JSValueConst self, int n, JSValueConst *v, int magic, JSValueConst *data) {
    (void)magic;
    for (size_t i = 0; JS_IsObject(self) && i < nmems; i++)
        if (JS_IsObject(mems[i]->buf) && JS_VALUE_GET_PTR(mems[i]->buf) == JS_VALUE_GET_PTR(self)) return JS_ThrowTypeError(c, "a WebAssembly memory cannot be transferred");
    return JS_Call(c, data[0], self, n, v);
}
FN(js_grow) {
    uint32_t by; NEED(2);
    if (JS_ToUint32(c, &by, v[1])) return JS_EXCEPTION;
    thing *t = is(c, v[0], d_externalKind_memory);
    if (!t) return JS_EXCEPTION;
    uint64_t old = t->m->numPages;
    if (by > 65536 || old + by > 65536 || (by && ResizeMemory(run, t->m, old + by))) return JS_ThrowRangeError(c, "WebAssembly.Memory.grow(): not so much");
    moved(c, t); look_at_memories(c);
    return JS_NewInt64(c, (int64_t)old);
}

/* ---- calls, both ways ---- */
#define FEW 16
static JSValue call(JSContext *c, IM3Function f, int n, JSValueConst *v) {
    IM3FuncType t = f->funcType;
    int na = GetFuncTypeNumParams(t), nr = GetFuncTypeNumResults(t), most = na > nr ? na : nr;
    uint64_t few[FEW] = {0}, *a = few; const void *fewp[FEW], **p = fewp;
    JSValue r = JS_EXCEPTION;
    if (most > FEW && (!(a = calloc((size_t)most, sizeof *a)) | !(p = malloc((size_t)most * sizeof *p)))) { r = JS_ThrowOutOfMemory(c); if (a == few) a = NULL; if (p == fewp) p = NULL; goto out; }
    for (int i = 0; i < most; i++) p[i] = &a[i];
    enter(c);
    bool ok = true;
    for (int i = 0; ok && i < na; i++) ok = to_wasm(c, GetFuncTypeParamType(t, (u16)i), i < n ? v[i] : JS_UNDEFINED, &a[i]);
    if (ok) {
        M3Result e = f->compiled ? NULL : CompileFunction(f);
        if (!e) e = m3_Call(f, (uint32_t)na, p);
        look_at_memories(c);
        if (!e) { memset(a, 0, (size_t)most * sizeof *a); e = m3_GetResults(f, (uint32_t)nr, p); }
        if (e) r = trapped(c, e);
        else if (nr == 0) r = JS_UNDEFINED;
        else if (nr == 1) r = from_wasm(c, GetFuncTypeResultType(t, 0), a);
        else {
            r = JS_NewArray(c);
            for (int i = 0; i < nr && !JS_IsException(r); i++) {
                JSValue x = from_wasm(c, GetFuncTypeResultType(t, (u16)i), &a[i]);
                if (JS_IsException(x) || JS_DefinePropertyValueUint32(c, r, (uint32_t)i, x, JS_PROP_C_W_E) < 0) { JS_FreeValue(c, r); r = JS_EXCEPTION; }
            }
        }
    }
    depth--;
out:
    if (a != few) free(a);
    if (p != fewp) free(p);
    return r;
}
static const void *to_js(IM3Runtime rt, IM3ImportContext x, uint64_t *sp, void *mem) {   /* a module calls a script's function */
    (void)mem;
    JSContext *c = rt->userdata;
    IM3FuncType t = x->function->funcType;
    int na = GetFuncTypeNumParams(t), nr = GetFuncTypeNumResults(t), got = 0;
    JSValue few[FEW], *a = few, r = JS_EXCEPTION;
    uint64_t one[FEW], *res = one;
    bool ok = false;
    look_at_memories(c);
    if ((na > FEW && !(a = malloc((size_t)na * sizeof *a))) || (nr > FEW && !(res = malloc((size_t)nr * sizeof *res)))) { JS_ThrowOutOfMemory(c); goto out; }
    for (; got < na; got++) if (JS_IsException(a[got] = from_wasm(c, GetFuncTypeParamType(t, (u16)got), &sp[nr + got]))) goto out;
    r = JS_Call(c, *(JSValue *)x->userdata, JS_UNDEFINED, na, a);
    if (JS_IsException(r)) goto out;
    if (nr == 1) ok = to_wasm(c, GetFuncTypeResultType(t, 0), r, &res[0]);
    else if (nr > 1) {
        JSValue len = JS_IsArray(r) ? JS_GetPropertyStr(c, r, "length") : JS_UNDEFINED; int32_t k = -1;
        if (JS_IsNumber(len)) JS_ToInt32(c, &k, len);
        JS_FreeValue(c, len);
        ok = k == nr;
        if (!ok) JS_ThrowTypeError(c, "WebAssembly: a list of %d values was expected", nr);
        for (int i = 0; ok && i < nr; i++) { JSValue e = JS_GetPropertyUint32(c, r, (uint32_t)i); ok = !JS_IsException(e) && to_wasm(c, GetFuncTypeResultType(t, (u16)i), e, &res[i]); JS_FreeValue(c, e); }
    } else ok = true;
    if (ok) for (int i = 0; i < nr; i++) sp[i] = res[i];
out:
    while (got-- > 0) JS_FreeValue(c, a[got]);
    JS_FreeValue(c, r);
    if (a != few) free(a);
    if (res != one) free(res);
    if (ok) return NULL;
    JS_FreeValue(c, thrown); thrown = JS_GetException(c);
    return IN_JS;
}

/* ---- modules ---- */
static bool ready(JSContext *c) {   /* nothing of this takes memory until a page uses it */
    if (run) return true;
    if (!env) env = m3_NewEnvironment();
    if (env) run = m3_NewRuntime(env, STACK, c);
    if (!run) { JS_ThrowOutOfMemory(c); return false; }
    m3_SetResourceLimit(run, c_m3Limit_MemoryBytes, room);
    m3_SetResourceLimit(run, c_m3Limit_TableElements, 4u << 20);
    return true;
}
static M3Result check(IM3Module m) {   /* every function's body: wasm3 alone would look at one only when it is called first */
    M3Result r = NULL;
    for (u32 i = 0; !r && i < m->numMemories; i++) if (m->memories[i]->isShared || m->memories[i]->isMemory64) r = "this kind of memory is not supported";
    m->runtime = run;
    for (u32 i = m->numFuncImports; !r && i < m->numFunctions; i++) r = late() ? TOO_LONG : ValidateFunction(&m->functions[i]);
    m->runtime = NULL;
    return r;
}
FN(js_module) {   /* its bytes (Uint8Array) */
    size_t len; NEED(1);
    if (!ready(c)) return JS_EXCEPTION;
    const uint8_t *b = JS_GetUint8Array(c, &len, v[0]);
    if (!b) return JS_EXCEPTION;
    if (len < 8 || len > UINT32_MAX) return fail(c, COMPILE, "this is not a WebAssembly module", NULL);
    thing *t = calloc(1, sizeof *t);
    if (!t || !(t->bytes = malloc(len))) { free(t); return JS_ThrowOutOfMemory(c); }
    memcpy(t->bytes, b, len);
    t->kind = MODULE; t->len = len; t->buf = t->obj = JS_UNDEFINED;
    M3Result r = m3_ParseModule(env, &t->mod, t->bytes, (uint32_t)len);
    if (!r) r = check(t->mod);
    JSValue o = r == TOO_LONG ? trapped(c, r) : r ? fail(c, COMPILE, r, NULL) : JS_NewObjectClass(c, (int)cls);
    if (JS_IsException(o)) { m3_FreeModule(t->mod); free(t->bytes); free(t); return o; }
    JS_SetOpaque(o, t);
    return o;
}
static bool row(JSContext *c, JSValue list, uint32_t *n, const char *a, const char *b, int kind, JSValue x) {
    JSValue r = JS_NewArray(c);
    bool ok = !JS_IsException(r) && !JS_IsException(x); uint32_t i = 0;
    if (ok && a) ok = JS_DefinePropertyValueUint32(c, r, i++, JS_NewString(c, a), JS_PROP_C_W_E) >= 0;
    ok = ok && JS_DefinePropertyValueUint32(c, r, i++, JS_NewString(c, b), JS_PROP_C_W_E) >= 0 && JS_DefinePropertyValueUint32(c, r, i++, JS_NewInt32(c, kind), JS_PROP_C_W_E) >= 0;
    if (ok) { ok = JS_DefinePropertyValueUint32(c, r, i, x, JS_PROP_C_W_E) >= 0; x = JS_UNDEFINED; }
    if (ok) return JS_DefinePropertyValueUint32(c, list, (*n)++, r, JS_PROP_C_W_E) >= 0;
    JS_FreeValue(c, x); JS_FreeValue(c, r);
    return false;
}
#define IMPORT(e, kind) (ok = row(c, l, &k, (e)->import.moduleUtf8, (e)->import.fieldUtf8, kind, JS_UNDEFINED))
FN(js_imports) {   /* [[module, name, kind]...]: functions, tables, memories, globals, tags; js_instance wants the values in this order */
    NEED(1);
    thing *t = is(c, v[0], MODULE);
    if (!t) return JS_EXCEPTION;
    IM3Module m = t->mod; JSValue l = JS_NewArray(c); uint32_t k = 0; bool ok = !JS_IsException(l);
    for (u32 i = 0; ok && i < m->numFuncImports; i++) IMPORT(&m->functions[i], d_externalKind_function);
    for (u32 i = 0; ok && i < m->numTables; i++) if (m->tables[i]->imported) IMPORT(m->tables[i], d_externalKind_table);
    for (u32 i = 0; ok && i < m->numMemories; i++) if (m->memories[i]->imported) IMPORT(m->memories[i], d_externalKind_memory);
    for (u32 i = 0; ok && i < m->numGlobals; i++) if (m->globals[i].imported) IMPORT(&m->globals[i], d_externalKind_global);
    for (u32 i = 0; ok && i < m->numTags; i++) if (m->tags[i].imported) IMPORT(&m->tags[i], d_externalKind_tag);
    if (ok) return l;
    JS_FreeValue(c, l);
    return JS_EXCEPTION;
}
static JSValue exports(JSContext *c, IM3Module m, bool made) {   /* [[name, kind, object]...] */
    JSValue l = JS_NewArray(c); uint32_t k = 0; bool ok = !JS_IsException(l);
    for (u32 i = 0; ok && i < m->numExports; i++) {
        M3Export *e = &m->exports[i]; void *p = NULL;
        if (made) switch (e->kind) {
        case d_externalKind_function: p = Function_Implementation(&m->functions[e->index]); break;
        case d_externalKind_table: p = m->tables[e->index]; break;
        case d_externalKind_memory: p = m->memories[e->index]; break;
        case d_externalKind_global: p = m->globals[e->index].resolved ? m->globals[e->index].resolved : &m->globals[e->index]; break;
        }
        ok = row(c, l, &k, NULL, e->name, e->kind, p ? object(c, e->kind, p) : JS_UNDEFINED);
    }
    if (ok) return l;
    JS_FreeValue(c, l);
    return JS_EXCEPTION;
}
FN(js_exports) { NEED(1); thing *t = is(c, v[0], MODULE); return t ? exports(c, t->mod, false) : JS_EXCEPTION; }

static bool fits(uint64_t size, bool has, uint64_t max, uint64_t least, bool want, uint64_t most) { return size >= least && (!want || (has && max <= most)); }
FN(js_instance) {   /* module, [values for its imports] */
    NEED(2);
    thing *t = is(c, v[0], MODULE), *x;
    IM3Module m = NULL;
    if (!t) return JS_EXCEPTION;
    M3Result r = m3_ParseModule(env, &m, t->bytes, (uint32_t)t->len);
    if (r) return trapped(c, r);
    uint32_t nf = m->numFuncImports, k = 0;
    JSValue **fns = calloc(nf + 1ul, sizeof *fns), got = JS_UNDEFINED, out = JS_EXCEPTION;
    if (!fns) { m3_FreeModule(m); return JS_ThrowOutOfMemory(c); }
    const char *who = NULL, *why = NULL;
    enter(c);
#define NEXT(e) do { JS_FreeValue(c, got); got = JS_GetPropertyUint32(c, v[1], k++); if (JS_IsException(got)) goto drop; who = (e)->import.fieldUtf8; x = JS_GetOpaque(got, cls); } while (0)
#define SAY(what) do { why = (what); goto drop; } while (0)
    for (u32 i = 0; i < nf; i++) {
        IM3Function f = &m->functions[i];
        NEXT(f);
        if ((x = function(got))) {
            if (x->f->funcType != f->funcType) SAY("a function with other values");
            f->resolved = Function_Implementation(x->f);
        } else {
            if (!JS_IsFunction(c, got)) SAY("not a function");
            if (!(fns[i] = malloc(sizeof **fns))) SAY("no memory");
            *fns[i] = JS_DupValue(c, got);
        }
    }
    for (u32 i = 0; i < m->numTables; i++) {
        IM3Table a = m->tables[i];
        if (!a->imported) continue;
        NEXT(a);
        if (!x || x->kind != d_externalKind_table) SAY("not a WebAssembly.Table");
        if (x->t->type != a->type || x->t->isTable64 != a->isTable64 || !fits(x->t->size, x->t->hasMax, x->t->maxSize, a->initSize, a->hasMax, a->maxSize)) SAY("a table of another kind or size");
        m3_Free(a->elements); FreeImportInfo(&a->import); m3_Free(a);
        m->tables[i] = x->t;
    }
    for (u32 i = 0; i < m->numMemories; i++) {
        IM3Memory a = m->memories[i];
        if (!a->imported) continue;
        NEXT(a);
        if (!x || x->kind != d_externalKind_memory) SAY("not a WebAssembly.Memory");
        if (Memory_PageSize(x->m) != Memory_PageSize(a) || !fits(x->m->numPages, x->m->hasMax, x->m->maxPages, a->initPages, a->hasMax, a->maxPages)) SAY("a memory of another size");
        FreeMemoryBlock(a); FreeImportInfo(&a->import); m3_Free(a);
        m->memories[i] = x->m;
    }
    for (u32 i = 0; i < m->numGlobals; i++) {
        IM3Global a = &m->globals[i];
        if (!a->imported) continue;
        NEXT(a);
        if (x && x->kind == d_externalKind_global) {
            if (x->g->type != a->type || x->g->isMutable != a->isMutable) SAY("a global of another kind");
            a->resolved = x->g;
        } else {
            uint64_t val;
            if (a->isMutable) SAY("not a WebAssembly.Global");
            if (a->type == c_m3Type_i64 ? !JS_IsBigInt(got) : a->type <= c_m3Type_f64 && !JS_IsNumber(got)) SAY("a value of another kind");
            if (!to_wasm(c, a->type, got, &val)) goto drop;
            memcpy(&a->i64Value, &val, 8);
        }
    }
    for (u32 i = 0; i < m->numTags; i++) if (m->tags[i].imported) { who = m->tags[i].import.fieldUtf8; SAY("tags from a script are not supported"); }
    /* linked by hand above: wasm3 would look for the names among all modules that are there */
    IM3Module others = run->modules;
    run->modules = NULL;
    r = m3_LoadModule(run, m);
    t->used = true;               /* its bytes are read as long as the instance is there */
    run->modules = m; m->next = others;
    for (u32 i = 0; i < nf; i++) if (fns[i] && !r) { r = CompileRawFunction(m, &m->functions[i], to_js, fns[i]); fns[i] = NULL; }
    if (r) { strstr(r, "limit") || strstr(r, "alloc") || strstr(r, "out of bounds") ? trapped(c, r) : fail(c, LINK, r, NULL); goto done; }
    if (m->startFunction >= 0) {
        IM3Function f = Function_Implementation(&m->functions[m->startFunction]);
        m->startFunction = -1;
        JSValue s = call(c, f, 0, NULL);
        if (JS_IsException(s)) goto done;
        JS_FreeValue(c, s);
    }
    out = exports(c, m, true);
    goto done;
drop:
    if (why) fail(c, LINK, why, who);
    for (u32 i = 0; i < nf; i++) if (fns[i]) { JS_FreeValue(c, *fns[i]); free(fns[i]); }
    m3_FreeModule(m);
done:
    depth--;
    JS_FreeValue(c, got); free(fns);
    return out;
}
FN(js_custom) {   /* module, name -> [ArrayBuffer...] */
    size_t want; NEED(2);
    thing *t = is(c, v[0], MODULE);
    const char *name = t ? JS_ToCStringLen(c, &want, v[1]) : NULL;
    if (!name) return JS_EXCEPTION;
    JSValue l = JS_NewArray(c); uint32_t k = 0;
    for (bytes_t p = t->bytes + 8, end = t->bytes + t->len; p < end;) {
        uint8_t id = *p++; u32 len, nl;
        if (ReadLEB_u32(&len, &p, end) || len > (size_t)(end - p)) break;
        bytes_t stop = p + len, q = p;
        if (!id && !ReadLEB_u32(&nl, &q, stop) && nl <= (size_t)(stop - q) && nl == want && !memcmp(q, name, nl)) JS_DefinePropertyValueUint32(c, l, k++, JS_NewArrayBufferCopy(c, q + nl, (size_t)(stop - q) - nl), JS_PROP_C_W_E);
        p = stop;
    }
    JS_FreeCString(c, name);
    return l;
}

/* ---- tables and globals ---- */
FN(js_size) { NEED(1); thing *t = is(c, v[0], d_externalKind_table); return t ? JS_NewUint32(c, t->t->size) : JS_EXCEPTION; }
FN(js_get) {
    uint32_t i; NEED(2);
    if (JS_ToUint32(c, &i, v[1])) return JS_EXCEPTION;
    thing *t = is(c, v[0], d_externalKind_table);
    if (!t) return JS_EXCEPTION;
    if (i >= t->t->size) return JS_ThrowRangeError(c, "WebAssembly.Table.get(): no such place");
    uint64_t x = (uint64_t)(uintptr_t)t->t->elements[i];
    return from_wasm(c, t->t->type, &x);
}
FN(js_set) {
    uint32_t i; uint64_t x; NEED(3);
    if (JS_ToUint32(c, &i, v[1])) return JS_EXCEPTION;
    thing *t = is(c, v[0], d_externalKind_table);
    if (!t) return JS_EXCEPTION;
    enter(c); depth--;
    if (!to_wasm(c, t->t->type, v[2], &x)) return JS_EXCEPTION;
    if (i >= t->t->size) return JS_ThrowRangeError(c, "WebAssembly.Table.set(): no such place");
    t->t->elements[i] = (void *)(uintptr_t)x;
    return JS_UNDEFINED;
}
FN(js_longer) {   /* table, by how much, with what */
    uint32_t by; uint64_t x; NEED(3);
    if (JS_ToUint32(c, &by, v[1])) return JS_EXCEPTION;
    thing *t = is(c, v[0], d_externalKind_table);
    if (!t || !to_wasm(c, t->t->type, v[2], &x)) return JS_EXCEPTION;
    IM3Table a = t->t;
    uint32_t old = a->size, most = a->hasMax ? a->maxSize : d_m3MaxSaneTableSize;
    if (by > most || old > most - by || by > run->tableElementsLimit - run->tableElementsUsed) return JS_ThrowRangeError(c, "WebAssembly.Table.grow(): not so much");
    if (by) {
        void **e = realloc(a->elements, (size_t)(old + by) * sizeof *e);
        if (!e) return JS_ThrowRangeError(c, "WebAssembly.Table.grow(): no memory");
        a->elements = e; a->size += by; run->tableElementsUsed += by;
        for (uint32_t i = old; i < a->size; i++) e[i] = (void *)(uintptr_t)x;
    }
    return JS_NewUint32(c, old);
}
FN(js_value) { NEED(1); thing *t = is(c, v[0], d_externalKind_global); if (!t) return JS_EXCEPTION; uint64_t x; memcpy(&x, &t->g->i64Value, 8); return from_wasm(c, t->g->type, &x); }
FN(js_store) {   /* global, value, true: its first one */
    uint64_t x; NEED(3);
    thing *t = is(c, v[0], d_externalKind_global);
    if (!t) return JS_EXCEPTION;
    if (!t->g->isMutable && JS_ToBool(c, v[2]) <= 0) return JS_ThrowTypeError(c, "WebAssembly.Global: this one does not change");
    enter(c); depth--;
    if (!to_wasm(c, t->g->type, v[1], &x)) return JS_EXCEPTION;
    memcpy(&t->g->i64Value, &x, 8);
    return JS_UNDEFINED;
}
FN(js_errors) { NEED(3); for (int i = 0; i < 3; i++) { JS_FreeValue(c, errs[i]); errs[i] = JS_DupValue(c, v[i]); } return JS_UNDEFINED; }

bool wasm_start(JSContext *c, JSValueConst host, uint64_t most, bool (*too_late)(void)) {
    static const JSClassDef def = {"WebAssembly", .finalizer = gone};
    static const struct { const char *n; JSCFunction *f; int k; } F[] = {{"errors", js_errors, 3}, {"module", js_module, 1}, {"imports", js_imports, 1}, {"exports", js_exports, 1},
        {"instance", js_instance, 2}, {"custom", js_custom, 2}, {"buffer", js_buffer, 1}, {"grow", js_grow, 2}, {"size", js_size, 1}, {"get", js_get, 2}, {"set", js_set, 3}, {"longer", js_longer, 3},
        {"value", js_value, 1}, {"store", js_store, 3}};
    late = too_late; room = most; thrown = errs[0] = errs[1] = errs[2] = JS_UNDEFINED;
    JS_NewClassID(JS_GetRuntime(c), &cls);
    if (JS_NewClass(JS_GetRuntime(c), cls, &def)) return false;
    JSValue w = JS_NewObject(c), g = JS_GetGlobalObject(c), ab = JS_GetPropertyStr(c, g, "ArrayBuffer"), p = JS_GetPropertyStr(c, ab, "prototype");
    for (size_t i = 0; i < sizeof F / sizeof *F; i++) JS_SetPropertyStr(c, w, F[i].n, JS_NewCFunction(c, F[i].f, F[i].n, F[i].k));
    JS_SetPropertyStr(c, host, "wasm", w);
    static const char *const T[] = {"transfer", "transferToFixedLength", "transferToImmutable"};
    bool ok = true;
    for (size_t i = 0; i < sizeof T / sizeof *T; i++) {
        JSValue f = JS_GetPropertyStr(c, p, T[i]);
        if (JS_IsFunction(c, f)) ok &= JS_DefinePropertyValueStr(c, p, T[i], JS_NewCFunctionData2(c, transfer, T[i], 0, 0, 1, &f), JS_PROP_C_W_E & ~JS_PROP_ENUMERABLE) >= 0;
        JS_FreeValue(c, f);
    }
    JS_FreeValue(c, p); JS_FreeValue(c, ab); JS_FreeValue(c, g);
    return ok;
}
