/* pic.c: the pictures of the page on the screen. Those near what is seen are fetched by the page's own network part, turned into
 * pixels by a locked program (rbl-page --pictures) and kept in memory only; the farthest ones make room. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "view.h"
#include "src/misc/cache/instance/lv_image_cache.h"

#define MOST 1500
#define KEEP (40u << 20)
#define AT_ONCE 4
#define PATIENCE 12000
typedef struct { uint32_t key; enum { NEW, ASKED, DECODES, READY, NONE } st; int css_w, css_h, w, h; int32_t far; bool seen; char *url; char *px; lv_image_dsc_t d; } pic;
static pic *P[MOST];
static int np;
static child dec = {.in = -1, .out = -1};
static int decodes = -1;                       /* the one the decoder has */
static int64_t since;
static size_t held;
static struct { uint32_t key; int w, h; } known[512];     /* sizes of pictures seen before: back finds its place */
static int nknown;
static uint32_t ground;
static struct { char *s; uint32_t len; int id; } *wait_q; static int nwait;

static int64_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
void pic_ground(uint32_t c) { ground = c; }
static void unload(pic *p) { if (!p->px) return; lv_image_cache_drop(&p->d); held -= p->d.data_size; free(p->px); p->px = NULL; }
void pic_clear(void) {
    for (int i = 0; i < np; i++) { unload(P[i]); free(P[i]->url); free(P[i]); }
    for (int i = 0; i < nwait; i++) free(wait_q[i].s);
    free(wait_q); wait_q = NULL; nwait = np = 0; decodes = -1;
    child_end(&dec);
}
/* s: "width height\naddress\nwords instead", as R_IMAGE has it */
static pic *find(const char *s, uint32_t len) {
    const char *u = memchr(s, '\n', len), *e = u ? memchr(u + 1, '\n', len - (size_t)(u + 1 - s)) : NULL;
    uint32_t key = 2166136261u;
    char num[32];
    if (!e || u - s > 24 || e - u > URL_MAX_LEN - 16) return NULL;
    for (const char *p = s; p < e; p++) key = (key ^ (uint8_t)*p) * 16777619u;
    for (int i = 0; i < np; i++) if (P[i]->key == key && strlen(P[i]->url) == (size_t)(e - u - 1) && !memcmp(P[i]->url, u + 1, (size_t)(e - u - 1))) return P[i];
    pic *p = np < MOST ? calloc(1, sizeof *p) : NULL;
    if (!p) return NULL;
    p->key = key; p->url = strndup(u + 1, (size_t)(e - u - 1));
    if (!p->url) { free(p); return NULL; }
    snprintf(num, sizeof num, "%.*s", (int)(u - s), s);
    if (sscanf(num, "%d %d", &p->css_w, &p->css_h) != 2 || p->css_w < 0 || p->css_h < 0 || p->css_w > 10000 || p->css_h > 10000) p->css_w = p->css_h = 0;
    for (int i = 0; i < 512; i++) if (known[i].key == key && known[i].w) { p->w = known[i].w; p->h = known[i].h; }
    P[np++] = p;
    return p;
}
/* the room it takes; false: it is not there, its words are shown */
bool pic_size(const char *s, uint32_t len, int32_t column, int32_t *w, int32_t *h) {
    pic *p = find(s, len);
    if (!p || p->st == NONE) return false;
    if (p->w) { *w = p->w; *h = p->h; }
    else if (p->css_w && p->css_h) {
        double k = 2; int32_t tall = 2 * H;
        if (p->css_w * k > W - 2 * PAD) k = (double)(W - 2 * PAD) / p->css_w;
        if (p->css_h * k > tall) k = (double)tall / p->css_h;
        *w = (int32_t)(p->css_w * k + .5); *h = (int32_t)(p->css_h * k + .5);
    } else { *w = *h = 0; return true; }     /* not known yet: it takes no room, and it is asked for */
    if (*w > column) { *h = (int32_t)((int64_t)*h * column / *w); *w = column; }
    if (*w < 1) *w = 1;
    if (*h < 1) *h = 1;
    return true;
}
const lv_image_dsc_t *pic_pixels(const char *s, uint32_t len) { pic *p = find(s, len); return p && p->px ? &p->d : NULL; }

static void feed(void) {      /* one after another to the decoder */
    char *args[] = {"rbl-page", "--pictures", NULL}, head[96];
    if (decodes >= 0 || !nwait) return;
    if (!dec.pid) child_start(&dec, "rbl-page", args, -1);
    int n = snprintf(head, sizeof head, "%d %d %d %06x\n", P[wait_q[0].id]->css_w, W - 2 * PAD, 2 * H, (unsigned)ground);
    decodes = wait_q[0].id; since = ms();
    tell2(&dec, M_PICTURE, 0, (uint32_t)decodes, head, (size_t)n, wait_q[0].s, wait_q[0].len);
    free(wait_q[0].s);
    memmove(wait_q, wait_q + 1, (size_t)--nwait * sizeof *wait_q);
}
void pic_got(uint32_t id, const char *s, uint32_t len) {   /* from the network part, as M_GOT */
    if (id >= (uint32_t)np || P[id]->st != ASKED) return;
    const char *b = memmem(s, len, "\n\n", 2);
    void *m = NULL;
    if (len > 4 && !memcmp(s, "200\n", 4) && b && (m = realloc(wait_q, (size_t)(nwait + 1) * sizeof *wait_q))) {
        wait_q = m; b += 2;
        uint32_t n = len - (uint32_t)(b - s);
        if ((wait_q[nwait].s = malloc(n + 1ul))) {
            memcpy(wait_q[nwait].s, b, n); wait_q[nwait].len = n; wait_q[nwait++].id = (int)id;
            P[id]->st = DECODES; feed();
            return;
        }
    }
    P[id]->st = NONE; pic_changed();
}
static void none(void) { if (decodes >= 0) { P[decodes]->st = NONE; pic_changed(); } decodes = -1; }
static void pixels(void) {
    bool alive = pull(&dec);
    rbl_rec r;
    while (dec.ngot >= sizeof r) {
        memcpy(&r, dec.got, sizeof r);
        if (r.len > RBL_MAX_GOT) { alive = false; break; }
        if (dec.ngot < sizeof r + r.len) break;
        uint16_t z[2] = {0, 0};
        if (r.type == M_PIXELS && (int)r.id == decodes) {
            pic *p = P[decodes];
            if (r.len >= 4) memcpy(z, dec.got + sizeof r, 4);
            uint32_t n = r.len >= 4 ? r.len - 4 : 0;
            if (z[0] && z[1] && z[0] <= W && z[1] <= 2 * H && n == (uint32_t)z[0] * z[1] * 2 && (p->px = malloc(n))) {
                memcpy(p->px, dec.got + sizeof r + 4, n);
                p->d = (lv_image_dsc_t){.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = z[0], .h = z[1], .stride = z[0] * 2u}, .data_size = n, .data = (const uint8_t *)p->px};
                held += n; p->st = READY; p->w = z[0]; p->h = z[1];
                known[nknown].key = p->key; known[nknown].w = p->w; known[nknown].h = p->h; nknown = (nknown + 1) % 512;
                decodes = -1; pic_changed();
            } else none();
        }
        memmove(dec.got, dec.got + sizeof r + r.len, dec.ngot -= sizeof r + r.len);
    }
    if (!alive) { child_end(&dec); none(); }      /* a picture that breaks its program: the next one gets a new one */
}
/* called for every picture of the page, with how far it is from what is seen (0: on the screen) */
void pic_far(const char *s, uint32_t len, int32_t far) { pic *p = find(s, len); if (p && (!p->seen || far < p->far)) { p->far = far; p->seen = true; } }
void pic_poll(child *net) {
    int asked = 0;
    if (dec.pid) { push(&dec); pixels(); }
    if (decodes >= 0 && ms() - since > PATIENCE) { child_end(&dec); none(); }
    feed();
    for (int i = 0; i < np; i++) asked += P[i]->st == ASKED || P[i]->st == DECODES;
    while (asked < AT_ONCE && net->pid) {
        pic *best = NULL; int id = 0;
        for (int i = 0; i < np; i++) if (P[i]->seen && P[i]->st == NEW && P[i]->far < 2 * H && (!best || P[i]->far < best->far)) { best = P[i]; id = i; }
        if (!best) break;
        char q[URL_MAX_LEN + 80];
        int n = snprintf(q, sizeof q, "GET\n%s\nAccept: image/webp,image/png,image/jpeg;q=0.9\n\n", best->url);
        tell_to(net, M_GET, 1, PIC_ID | (uint32_t)id, q, (size_t)n);
        best->st = ASKED; asked++;
    }
    while (held > KEEP) {
        pic *most = NULL;
        for (int i = 0; i < np; i++) if (P[i]->px && (!most || P[i]->far > most->far)) most = P[i];
        if (!most || most->far <= 0) break;
        unload(most); most->st = NEW;
        if (most->far < 2 * H) most->far = 2 * H;       /* not asked for again until it comes nearer */
    }
}
void pic_fresh(void) { for (int i = 0; i < np; i++) P[i]->seen = false; }
