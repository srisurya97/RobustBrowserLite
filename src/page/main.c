/* rbl-page: one page and its scripts, in a process of its own. It opens nothing and asks for nothing: no file, no network, no
 * other program, and the kernel holds it to that (lock.h). What it wants goes out on stdout as records (format.h), what it gets comes in on stdin. */
#include <errno.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include "../format.h"
#include "../lock.h"
#include "quickjs.h"
#include "wasm.h"

#define TASK_MS 20000     /* processor time one piece of script may take */
#define SLEEP_MS 60000    /* nobody touched the page for so long: its timers rest until somebody does */
extern const uint32_t qjsc_page_size;
extern const uint8_t qjsc_page[];
static JSRuntime *rt;
static JSContext *cx;
static JSValue host, on;

/* ---- records in and out ---- */
typedef struct msg { struct msg *next; rbl_rec r; char *s; } msg;
static msg *later;        /* came in while a script waited for a module */
static void out(const void *p, size_t n) {
    for (const char *s = p; n;) {
        ssize_t k = write(1, s, n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) _exit(0);     /* the view is gone */
        s += k; n -= (size_t)k;
    }
}
static void put(uint8_t type, uint8_t a, uint32_t id, const char *s, size_t len) {
    rbl_rec r = {.type = type, .a = a, .id = id, .len = (uint32_t)len};
    out(&r, sizeof r); out(s, len);
}
static void in(void *p, size_t n) {
    for (char *s = p; n;) {
        ssize_t k = read(0, s, n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) _exit(0);
        s += k; n -= (size_t)k;
    }
}
static msg *take(void) {
    msg *m = calloc(1, sizeof *m);
    if (!m) _exit(4);
    in(&m->r, sizeof m->r);
    if (m->r.len > RBL_MAX_GOT + 65536 || !(m->s = malloc(m->r.len + 1ul))) _exit(4);
    in(m->s, m->r.len); m->s[m->r.len] = 0;
    return m;
}
static void drop(msg *m) { free(m->s); free(m); }

/* ---- time ---- */
static int64_t clock_ms(clockid_t c) { struct timespec t; clock_gettime(c, &t); return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static int64_t born, task;
static int too_long(JSContext *c, void *u) { (void)c; (void)u; return clock_ms(CLOCK_PROCESS_CPUTIME_ID) - task > TASK_MS; }
static bool too_late(void) { return too_long(NULL, NULL); }
static void fresh(void) { task = clock_ms(CLOCK_PROCESS_CPUTIME_ID); }

/* ---- the document, gathered and sent when it is new ---- */
static struct { char *p; size_t n, cap; size_t recs; } doc;
static uint64_t last_sum;
static size_t last_n;
static bool gather(const void *p, size_t n) {
    if (doc.n + n > doc.cap) {
        size_t c = doc.cap ? doc.cap : 65536;
        while (c < doc.n + n) c *= 2;
        char *m = realloc(doc.p, c);
        if (!m) return false;
        doc.p = m; doc.cap = c;
    }
    memcpy(doc.p + doc.n, p, n); doc.n += n;
    return true;
}
#define FN(name) static JSValue name(JSContext *c, JSValueConst self, int n, JSValueConst *v)
#define NEED(k) (void)self; if (n < (k)) return JS_ThrowTypeError(c, "%d values", (k))
FN(js_emit) {
    uint32_t a[4] = {0}; size_t len = 0;
    NEED(5);
    for (int i = 0; i < 4; i++) if (JS_ToUint32(c, &a[i], v[i])) return JS_EXCEPTION;
    if (doc.recs + 2 > RBL_MAX_RECS || doc.n > RBL_MAX_DOC - 65536) return JS_UNDEFINED;   /* over the limit: the page ends there */
    const char *s = JS_ToCStringLen(c, &len, v[4]);
    if (!s) return JS_EXCEPTION;
    if (doc.n + len < RBL_MAX_DOC - 256) {
        rbl_rec r = {.type = (uint8_t)a[0], .a = (uint8_t)a[1], .b = (uint16_t)a[2], .id = a[3], .len = (uint32_t)len};
        if (gather(&r, sizeof r) && gather(s, len)) doc.recs++;
    }
    JS_FreeCString(c, s);
    return JS_UNDEFINED;
}
FN(js_commit) {
    (void)c; NEED(0); (void)v;
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < doc.n; i++) h = (h ^ (uint8_t)doc.p[i]) * 1099511628211ull;
    if (h != last_sum || doc.n != last_n) { rbl_rec end = {0}; out(doc.p, doc.n); out(&end, sizeof end); last_sum = h; last_n = doc.n; }
    doc.n = doc.recs = 0;
    return JS_UNDEFINED;
}
FN(js_drop) { (void)c; NEED(0); (void)v; doc.n = doc.recs = 0; return JS_UNDEFINED; }
static JSValue sends(JSContext *c, uint8_t type, uint8_t a, uint32_t id, JSValueConst s) {
    size_t len;
    const char *p = JS_ToCStringLen(c, &len, s);
    if (!p) return JS_EXCEPTION;
    if (len <= RBL_MAX_GET) put(type, a, id, p, len);
    JS_FreeCString(c, p);
    return JS_UNDEFINED;
}
FN(js_fetch) { uint32_t id; NEED(2); if (JS_ToUint32(c, &id, v[0])) return JS_EXCEPTION; return sends(c, M_FETCH, 0, id, v[1]); }
FN(js_go) { NEED(1); return sends(c, M_GO, 0, 0, v[0]); }
FN(js_url) { NEED(2); return sends(c, M_URL, JS_ToBool(c, v[0]) > 0, 0, v[1]); }
FN(js_busy) { NEED(1); put(M_BUSY, JS_ToBool(c, v[0]) > 0, 0, "", 0); return JS_UNDEFINED; }
FN(js_now) { (void)v; NEED(0); return JS_NewInt64(c, clock_ms(CLOCK_MONOTONIC) - born); }
FN(js_log) { NEED(1); const char *s = JS_ToCString(c, v[0]); if (s) fprintf(stderr, "page: %.400s\n", s); JS_FreeCString(c, s); return JS_UNDEFINED; }
FN(js_text) {   /* bytes (ArrayBuffer, Uint8Array) as UTF-8 */
    size_t len; NEED(1);
    const uint8_t *b = JS_IsArrayBuffer(v[0]) ? JS_GetArrayBuffer(c, &len, v[0]) : JS_GetUint8Array(c, &len, v[0]);
    if (!b) { if (JS_HasException(c)) return JS_EXCEPTION; return JS_NewString(c, ""); }
    size_t mark = len >= 3 && !memcmp(b, "\xef\xbb\xbf", 3) ? 3 : 0;
    return JS_NewStringLen(c, (const char *)b + mark, len - mark);
}
FN(js_run) {   /* text, its address, is it a module */
    size_t len; NEED(3);
    const char *s = JS_ToCStringLen(c, &len, v[0]), *name = JS_ToCString(c, v[1]);
    JSValue r = JS_EXCEPTION;
    if (s && name && JS_ToBool(c, v[2]) > 0) {
        JSValue m = JS_Eval(c, s, len, name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (!JS_IsException(m)) {
            JSValue meta = JS_GetImportMeta(c, JS_VALUE_GET_PTR(m));
            JS_SetPropertyStr(c, meta, "url", JS_NewString(c, name)); JS_FreeValue(c, meta);
            r = JS_EvalFunction(c, m);
        }
    } else if (s && name) r = JS_Eval(c, s, len, name, JS_EVAL_TYPE_GLOBAL);
    JS_FreeCString(c, s); JS_FreeCString(c, name);
    if (JS_IsException(r)) {   /* stopped for its time: only this script ends, the next one gets its own */
        JSValue e = JS_GetException(c);
        if (JS_IsUncatchableError(e)) { JS_ClearUncatchableError(c, e); fresh(); }
        JS_Throw(c, e);
    }
    return r;
}

/* an answer from the network for a script: its number, its head as text, its body as the bytes it is */
static void answer(JSContext *c, const msg *m, JSValue *a) {
    const char *cut = memmem(m->s, m->r.len, "\n\n", 2);
    size_t head = cut ? (size_t)(cut - m->s) : m->r.len, at = cut ? head + 2 : head;
    a[0] = JS_NewUint32(c, m->r.id); a[1] = JS_NewStringLen(c, m->s, head); a[2] = JS_NewArrayBufferCopy(c, (const uint8_t *)m->s + at, m->r.len - at);
}

/* ---- modules: a script's import waits here until its text has come ---- */
static char *mod_name(JSContext *c, const char *base, const char *name, void *u) {
    (void)u;
    JSValue f = JS_GetPropertyStr(c, host, "resolve"), a[2] = {JS_NewString(c, base), JS_NewString(c, name)};
    JSValue r = JS_Call(c, f, host, 2, a);
    const char *s = JS_IsString(r) ? JS_ToCString(c, r) : NULL;
    char *m = s ? js_strdup(c, s) : NULL;
    if (!m && !JS_IsException(r)) JS_ThrowReferenceError(c, "no address for %s", name);
    JS_FreeCString(c, s); JS_FreeValue(c, r); JS_FreeValue(c, a[0]); JS_FreeValue(c, a[1]); JS_FreeValue(c, f);
    return m;
}
static JSModuleDef *mod_load(JSContext *c, const char *url, void *u) {
    (void)u;
    JSValue f = JS_GetPropertyStr(c, host, "have"), g = JS_GetPropertyStr(c, host, "early"), a = JS_NewString(c, url), t = JS_Call(c, f, host, 1, &a);
    while (JS_IsBool(t)) {   /* on the way: other scripts' texts are taken in meanwhile, everything else waits */
        msg *got = take();
        if (got->r.type == M_REPLY) {
            JSValue v[3], r;
            answer(c, got, v); r = JS_Call(c, g, host, 3, v);
            bool ours = JS_IsBool(r) && JS_ToBool(c, r) > 0;
            JS_FreeValue(c, r); JS_FreeValue(c, v[0]); JS_FreeValue(c, v[1]); JS_FreeValue(c, v[2]);
            if (ours) { drop(got); t = JS_Call(c, f, host, 1, &a); continue; }
        }
        msg **p = &later;
        while (*p) p = &(*p)->next;
        *p = got;
    }
    size_t len = 0;
    const char *s = JS_IsString(t) ? JS_ToCStringLen(c, &len, t) : NULL;
    JSModuleDef *m = NULL;
    if (s) {
        JSValue v = JS_Eval(c, s, len, url, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (!JS_IsException(v)) {
            m = JS_VALUE_GET_PTR(v);
            JSValue meta = JS_GetImportMeta(c, m);
            JS_SetPropertyStr(c, meta, "url", JS_NewString(c, url)); JS_FreeValue(c, meta);
            JS_FreeValue(c, v);
        }
    } else if (!JS_IsException(t)) JS_ThrowReferenceError(c, "%s did not come", url);
    JS_FreeCString(c, s);
    JS_FreeValue(c, t); JS_FreeValue(c, a); JS_FreeValue(c, f); JS_FreeValue(c, g);
    return m;
}

/* ---- the loop ---- */
static void complain(void) {
    JSValue e = JS_GetException(cx), st = JS_GetPropertyStr(cx, e, "stack");
    const char *m = JS_ToCString(cx, e), *w = JS_ToCString(cx, st);
    fprintf(stderr, "page: %.300s %.300s\n", m ? m : "?", w ? w : "");
    JS_FreeCString(cx, m); JS_FreeCString(cx, w); JS_FreeValue(cx, e); JS_FreeValue(cx, st);
}
static void jobs(void) { JSContext *c; fresh(); for (int r; (r = JS_ExecutePendingJob(rt, &c)) != 0;) if (r < 0) complain(); }
static int call(const char *name, int n, JSValue *a) {   /* host.on.<name>(...) as a number; -1 also for "nothing to do" */
    int32_t d = -1;
    fresh();
    JSValue f = JS_GetPropertyStr(cx, on, name), r = JS_Call(cx, f, on, n, a);
    if (JS_IsException(r)) complain();
    else if (JS_IsNumber(r)) JS_ToInt32(cx, &d, r);
    JS_FreeValue(cx, r); JS_FreeValue(cx, f);
    for (int i = 0; i < n; i++) JS_FreeValue(cx, a[i]);
    jobs();
    return d;
}
static bool opened;
static void handle(msg *m) {
    if (m->r.type == M_OPEN && !opened) {
        char *nl = memchr(m->s, '\n', m->r.len);
        if (nl) {
            JSValue a[2] = {JS_NewStringLen(cx, m->s, (size_t)(nl - m->s)), JS_NewStringLen(cx, nl + 1, m->r.len - (size_t)(nl + 1 - m->s))};
            free(m->s); m->s = NULL;
            opened = true;
            call("open", 2, a);
        }
    } else if (opened && m->r.type == M_REPLY) {
        JSValue a[3];
        answer(cx, m, a);
        free(m->s); m->s = NULL;
        call("reply", 3, a);
    } else if (opened && m->r.type == M_TYPE) {
        JSValue a[2] = {JS_NewUint32(cx, m->r.id), JS_NewStringLen(cx, m->s, m->r.len)};
        free(m->s); m->s = NULL;
        call("type", 2, a);
    } else if (opened && m->r.type == M_TAP) {
        JSValue a[1] = {JS_NewUint32(cx, m->r.id)};
        call("tap", 1, a);
    }
    drop(m);
}
int pictures(void);     /* picture.c */
int main(int argc, char **argv) {   /* argv[1]: MiB the page may use; the view knows how much is free */
    if (argc > 1 && !strcmp(argv[1], "--pictures")) return pictures();
    unsigned long most = argc > 1 ? strtoul(argv[1], NULL, 10) : 0;
    if (most < 64 || most > 4096) most = 256;
    born = clock_ms(CLOCK_MONOTONIC);
    struct rlimit mem = {(most + 128) << 20, (most + 128) << 20};
    setrlimit(RLIMIT_DATA, &mem);
    setenv("TZ", "UTC0", 1); tzset();     /* or the first Date would look for a time zone file; and a page need not know where the phone is */
    lock_page();
    if (!(rt = JS_NewRuntime()) || !(cx = JS_NewContext(rt))) return 3;
    JS_SetMemoryLimit(rt, most << 20);
    JS_SetMaxStackSize(rt, 4u << 20);
    JS_SetInterruptHandler(rt, too_long, NULL);
    JS_SetModuleLoaderFunc(rt, mod_name, mod_load, NULL);
    JSValue g = JS_GetGlobalObject(cx);
    host = JS_NewObject(cx);
    static const struct { const char *n; JSCFunction *f; int k; } F[] = {{"emit", js_emit, 5}, {"commit", js_commit, 0}, {"drop", js_drop, 0},
        {"fetch", js_fetch, 2}, {"go", js_go, 1}, {"url", js_url, 2}, {"busy", js_busy, 1}, {"now", js_now, 0}, {"log", js_log, 1}, {"run", js_run, 3}, {"text", js_text, 1}};
    for (size_t i = 0; i < sizeof F / sizeof *F; i++) JS_SetPropertyStr(cx, host, F[i].n, JS_NewCFunction(cx, F[i].f, F[i].n, F[i].k));
    JS_SetPropertyStr(cx, host, "most", JS_NewUint32(cx, (uint32_t)most));
    if (!wasm_start(cx, host, (uint64_t)most << 19, too_late)) return 3;     /* half of it for WebAssembly memories */
    JS_SetPropertyStr(cx, g, "__host", JS_DupValue(cx, host));
    fresh();
    JSValue f = JS_ReadObject(cx, qjsc_page, qjsc_page_size, JS_READ_OBJ_BYTECODE), r = JS_IsException(f) ? f : JS_EvalFunction(cx, f);
    if (JS_IsException(r)) { complain(); return 3; }
    on = JS_GetPropertyStr(cx, host, "on");
    for (int64_t touched = 0;;) {
        int64_t now = clock_ms(CLOCK_MONOTONIC);
        int wait = !opened || now - touched > SLEEP_MS ? -1 : call("tick", 0, NULL);
        struct pollfd p = {0, POLLIN, 0};
        if (later) wait = 0;
        if (poll(&p, 1, wait) < 0 && errno != EINTR) return 0;
        while (later) { msg *m = later; later = m->next; handle(m); }
        if (p.revents) {
            msg *m = take();
            touched = clock_ms(CLOCK_MONOTONIC);
            handle(m);
        }
    }
}
