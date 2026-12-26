/* rbl-page: one page, in a process of its own. stdin: the address, a line end, the HTML in UTF-8. stdout: the records of
 * format.h. It opens nothing and asks for nothing: no file, no network, no other program. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include "../format.h"
#include "quickjs.h"

extern const uint32_t qjsc_page_size;
extern const uint8_t qjsc_page[];
static size_t sent, recs;

static JSValue emit(JSContext *c, JSValueConst self, int n, JSValueConst *v) {
    uint32_t a[4] = {0};
    size_t len = 0;
    (void)self;
    if (n < 5) return JS_ThrowTypeError(c, "emit: five values");
    for (int i = 0; i < 4; i++) if (JS_ToUint32(c, &a[i], v[i])) return JS_EXCEPTION;
    const char *s = JS_ToCStringLen(c, &len, v[4]);
    if (!s) return JS_EXCEPTION;
    if (++recs >= RBL_MAX_RECS || (sent += sizeof(rbl_rec) + len) > RBL_MAX_DOC - 64) {
        JS_FreeCString(c, s);
        return JS_ThrowRangeError(c, "page too large");
    }
    rbl_rec r = {.type = (uint8_t)a[0], .a = (uint8_t)a[1], .b = (uint16_t)a[2], .id = a[3], .len = (uint32_t)len};
    fwrite(&r, sizeof r, 1, stdout);
    fwrite(s, 1, len, stdout);
    JS_FreeCString(c, s);
    return JS_UNDEFINED;
}
static char *slurp(size_t *n) {
    size_t cap = 1 << 18, got;
    char *b = malloc(cap + 1);
    *n = 0;
    while (b && (got = fread(b + *n, 1, cap - *n, stdin)) > 0)
        if ((*n += got) == cap) { char *m = realloc(b, (cap *= 2) + 1); if (!m) { free(b); return NULL; } b = m; }
    if (b) b[*n] = 0;
    return b;
}
int main(void) {
    size_t n;
    char *in = slurp(&n), *nl = in ? memchr(in, '\n', n) : NULL;
    if (!nl) return 2;
    struct rlimit cpu = {20, 20};   /* a page that never ends costs 20 s of one core, no more */
    setrlimit(RLIMIT_CPU, &cpu);
    JSRuntime *rt = JS_NewRuntime();
    JSContext *c = rt ? JS_NewContext(rt) : NULL;
    if (!c) return 3;
    JS_SetMemoryLimit(rt, 160u << 20);
    JS_SetMaxStackSize(rt, 4u << 20);
    JSValue g = JS_GetGlobalObject(c);
    JS_SetPropertyStr(c, g, "__url", JS_NewStringLen(c, in, (size_t)(nl - in)));
    JS_SetPropertyStr(c, g, "__html", JS_NewStringLen(c, nl + 1, n - (size_t)(nl + 1 - in)));
    JS_SetPropertyStr(c, g, "__emit", JS_NewCFunction(c, emit, "emit", 5));
    free(in);
    JSValue f = JS_ReadObject(c, qjsc_page, qjsc_page_size, JS_READ_OBJ_BYTECODE);
    JSValue r = JS_IsException(f) ? f : JS_EvalFunction(c, f);
    int bad = JS_IsException(r);
    if (bad) {   /* what was sent stays readable; the reason goes to the log */
        JSValue e = JS_GetException(c), st = JS_GetPropertyStr(c, e, "stack");
        const char *m = JS_ToCString(c, e), *w = JS_ToCString(c, st);
        fprintf(stderr, "page: %s %s\n", m ? m : "?", w ? w : "");
        rbl_rec end = {0};
        fwrite(&end, sizeof end, 1, stdout);
    }
    fflush(stdout);
    _Exit(bad);   /* the process ends here: the kernel frees it all at once */
}
