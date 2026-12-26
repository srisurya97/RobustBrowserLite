/* rbl-view: the browser's screen, and the part that starts the other two. It draws and reads touches; a site's code and
 * text reach it only as the records of format.h. docs/DESIGN.md has the whole picture.
 *
 *   rbl-view --frame <file> [--size 720x1280] [--white] [--accent a6b85c] [--ca file] [--own-ports] [address]
 * The picture is in <file>, 4 bytes a pixel (blue, green, red, nothing). Words on stdin and stdout, a line each:
 *   in:  touch <x> <y> <0|1>   go <address>   type <field> <words>   back   reload   quit
 *   out: frame                 the picture changed
 *        ask <address>         the address line was tapped: the host shows its keyboard and answers with go
 *        edit <field> <kind> <value>   a field was tapped (kind 1: a password); the host answers with type
 *        page <title>          a page is on the screen
 *        ready                 it is loaded, its scripts have run
 *        home                  the browser is left */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "doc.h"
#include "theme.h"

LV_FONT_DECLARE(rb_font_reg_30) LV_FONT_DECLARE(rb_font_reg_26) LV_FONT_DECLARE(rb_font_reg_22) LV_FONT_DECLARE(rb_font_light_46)
LV_FONT_DECLARE(rb_font_reg_32)
#define PAD 32                  /* RobustBoot's screens: the edges, the row at the top, the bar at the bottom */
#define TOP 88
#define ADDR 88
#define NAV 116
#define VIEW_Y (TOP + ADDR + 14)
#define VIEW_H (H - VIEW_Y - NAV)
#define URL_MAX_LEN 4096

static int W = 720, H = 1280;
static char dir[512], ca[512] = "/etc/ssl/cert.pem";
static bool own_ports, changed;
static bool finger_moved;
static lv_obj_t *view, *page, *title_l, *url_l, *spin, *again;
static doc D;
static char now[URL_MAX_LEN], want[URL_MAX_LEN];
static struct { char *url; int32_t y; } hist[64];
static int nhist;
static bool going_back;
static int32_t back_y;

/* ---- a child program: records in, records out ---- */
typedef struct { pid_t pid; int in, out; char *q; size_t nq, sent, cq; char *got; size_t ngot, cap; } child;
static child net = {.in = -1, .out = -1}, pg = {.in = -1, .out = -1};

static void child_end(child *c) {
    if (c->in >= 0) close(c->in);
    if (c->out >= 0) close(c->out);
    if (c->pid > 0) { kill(c->pid, SIGKILL); waitpid(c->pid, NULL, 0); }
    free(c->q); free(c->got);
    *c = (child){.in = -1, .out = -1};
}
static void child_start(child *c, const char *name, char *const args[]) {
    int a[2], b[2];
    char path[640];
    child_end(c);
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (pipe2(a, O_CLOEXEC)) return;
    if (pipe2(b, O_CLOEXEC)) { close(a[0]); close(a[1]); return; }
    if (!(c->pid = fork())) {
        char *env[] = {"PATH=/none", NULL};
        dup2(a[0], 0); dup2(b[1], 1);
        execve(path, args, env);
        _exit(127);
    }
    close(a[0]); close(b[1]);
    c->in = a[1]; c->out = b[0];
    fcntl(c->in, F_SETFL, O_NONBLOCK); fcntl(c->out, F_SETFL, O_NONBLOCK);
}
static bool room(char **p, size_t *cap, size_t need) {
    size_t c = *cap ? *cap : 65536;
    if (need <= *cap) return true;
    while (c < need) c *= 2;
    char *m = realloc(*p, c);
    if (!m) return false;
    *p = m; *cap = c;
    return true;
}
static void push(child *c) {
    while (c->in >= 0 && c->sent < c->nq) {
        ssize_t n = write(c->in, c->q + c->sent, c->nq - c->sent);
        if (n > 0) c->sent += (size_t)n;
        else if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
        else { close(c->in); c->in = -1; }
    }
    if (c->cq > 1 << 20) { free(c->q); c->q = NULL; c->cq = 0; }
    c->nq = c->sent = 0;
}
static void tell2(child *c, uint8_t type, uint8_t a, uint32_t id, const char *s, size_t len, const char *s2, size_t len2) {
    rbl_rec r = {.type = type, .a = a, .id = id, .len = (uint32_t)(len + len2)};
    if (c->in < 0 || !room(&c->q, &c->cq, c->nq + sizeof r + len + len2)) return;
    memcpy(c->q + c->nq, &r, sizeof r); memcpy(c->q + c->nq + sizeof r, s, len);
    if (len2) memcpy(c->q + c->nq + sizeof r + len, s2, len2);
    c->nq += sizeof r + len + len2;
    push(c);
}
static void tell_to(child *c, uint8_t type, uint8_t a, uint32_t id, const char *s, size_t len) { tell2(c, type, a, id, s, len, NULL, 0); }
/* reads what is there; false: the program has ended */
static bool pull(child *c) {
    while (c->out >= 0) {
        if (c->ngot > 4 * (size_t)RBL_MAX_GOT) return false;
        if (!room(&c->got, &c->cap, c->ngot + 65536)) return false;
        ssize_t n = read(c->out, c->got + c->ngot, c->cap - c->ngot);
        if (n > 0) c->ngot += (size_t)n;
        else if (n < 0 && errno == EINTR) continue;
        else return n < 0 && errno == EAGAIN;
    }
    return false;
}

/* ---- showing a page ---- */
static int letter(const char *s) {   /* bytes of the UTF-8 letter here, 0 if it is none */
    const unsigned char *u = (const unsigned char *)s;
    int n = *u < 0x80 ? 1 : *u >= 0xc2 && *u < 0xe0 ? 2 : *u >= 0xe0 && *u < 0xf0 ? 3 : *u >= 0xf0 && *u < 0xf5 ? 4 : 0;
    for (int k = 1; k < n; k++) if ((u[k] & 0xc0) != 0x80) return 0;
    if ((*u == 0xe0 && u[1] < 0xa0) || (*u == 0xed && u[1] > 0x9f) || (*u == 0xf0 && u[1] < 0x90) || (*u == 0xf4 && u[1] > 0x8f)) return 0;
    return n;
}
static void say(const char *word, const char *s) {   /* one line of whole letters: a title cannot start another */
    printf("%s ", word);
    for (int n; *s; s += n ? n : 1) if ((n = letter(s)) && (unsigned char)*s >= 0x20) fwrite(s, 1, (size_t)n, stdout);
    putchar('\n'); fflush(stdout);
}
static void title_fit(void);
static void busy(bool on) { lv_obj_set_hidden(spin, !on); lv_obj_set_hidden(again, on); }
static const char *host_of(const char *u) {   /* without what stands before an @: that is not the site */
    const char *p = strstr(u, "://"), *a = p ? p + 3 : u, *e = a + strcspn(a, "/?#");
    for (const char *q = a; q < e; q++) if (*q == '@') a = q + 1;
    return a;
}
static void relayout(void) {
    doc_layout(&D, W);
    lv_obj_set_height(page, D.height > VIEW_H ? D.height : VIEW_H);
    lv_obj_invalidate(page);
}
static void to_y(int32_t y) { lv_obj_update_layout(view); lv_obj_scroll_to_y(view, y < 0 ? 0 : y, LV_ANIM_OFF); }
static void anchor(const char *id) {
    int32_t y = doc_anchor(&D, id);
    if (y >= 0) to_y(y);
}
static bool newer;   /* this page was shown before: it has changed itself */
static uint32_t npage;
static void show(char *mem, size_t len) {
    static char last[256];
    char t[256];
    doc old = D;
    if (!doc_read(&D, mem, len)) { doc_free(&old); return; }
    if (newer) doc_keep(&D, &old);
    doc_free(&old);
    relayout();
    snprintf(t, sizeof t, "%.*s", (int)(D.title_len < 200 ? D.title_len : 200), D.title_len ? D.title : host_of(now));
    lv_label_set_text(title_l, t);
    lv_label_set_text(url_l, host_of(now));
    title_fit();
    if (!newer || strcmp(t, last)) { snprintf(last, sizeof last, "%s", t); say("page", t); }
    char *h = strchr(now, '#');
    if (!newer) { to_y(going_back ? back_y : 0); if (h && !going_back) anchor(h + 1); }
    else if (going_back && lv_obj_get_scroll_y(view) < back_y && !finger_moved) to_y(back_y);   /* what stood there has come */
    newer = true;
}
static char *rec(char *p, uint8_t type, uint8_t a, uint16_t b, const char *s) {
    rbl_rec r = {.type = type, .a = a, .b = b, .len = (uint32_t)strlen(s)};
    memcpy(p, &r, sizeof r); memcpy(p + sizeof r, s, r.len);
    return p + sizeof r + r.len;
}
static void tell(const char *head, const char *text) {   /* our own page: what went wrong, or what this is */
    char *m = malloc(strlen(head) + strlen(text) + 6 * sizeof(rbl_rec)), *p = m;
    if (!m) return;
    p = rec(p, R_TITLE, 0, 0, head);
    p = rec(p, R_BLOCK, B_PARA, 0, ""); p = rec(p, R_TEXT, 0, 0, text); p = rec(p, R_END, 0, 0, "");
    newer = false;
    show(m, (size_t)(p - m));
    busy(false); say("ready", "");
}

/* ---- going somewhere ---- */
static int jumps;   /* pages that sent on to others since the last tap */
static lv_timer_t *patience; static char instead[URL_MAX_LEN];
static void impatient_no_more(void) { if (patience) { lv_timer_delete(patience); patience = NULL; } }
static void request(const char *url, const char *req, size_t len) {   /* a whole request as M_FETCH has it */
    char u[URL_MAX_LEN];
    snprintf(u, sizeof u, "%s", url);   /* url may be want itself */
    snprintf(want, sizeof want, "%s", u);
    char *h = strchr(u, '#');
    if (h) *h = 0;
    char *args[] = {"rbl-net", "--ca", ca, own_ports ? "--own-ports" : NULL, NULL};
    impatient_no_more();
    child_end(&pg);
    child_start(&net, "rbl-net", args);
    npage++;
    if (req) tell_to(&net, M_GET, 0, 0, req, len);
    else { char q[URL_MAX_LEN + 16]; int n = snprintf(q, sizeof q, "GET\n%s\n\n", u); tell_to(&net, M_GET, 0, 0, q, (size_t)n); }
    lv_label_set_text(url_l, host_of(u));
    busy(true);
}
static void load(const char *url) { request(url, NULL, 0); }
static void remember(void) {
    if (!*now) return;
    if (nhist == 64) { free(hist[0].url); memmove(hist, hist + 1, 63 * sizeof *hist); nhist--; }
    hist[nhist].url = strdup(now); hist[nhist++].y = lv_obj_get_scroll_y(view);
}
static void go(const char *url) {   /* from the address line or a link */
    char u[URL_MAX_LEN];
    while (*url == ' ') url++;
    if (!*url || strlen(url) > URL_MAX_LEN - 16) return;
    snprintf(u, sizeof u, "%s%s", strstr(url, "://") ? "" : "https://", url);
    going_back = false; jumps = 0;
    remember();
    load(u);
}
static bool web(const char *u) { return !strncmp(u, "http://", 7) || !strncmp(u, "https://", 8); }
/* the page wants to go somewhere: by a tap, a form or by itself */
static void sent_on(const char *s, size_t len) {
    char u[URL_MAX_LEN];
    const char *a = memchr(s, '\n', len), *e = a ? memchr(a + 1, '\n', len - (size_t)(a + 1 - s)) : NULL;
    if (!e || (size_t)(e - a) > sizeof u - 1) return;
    impatient_no_more();
    snprintf(u, sizeof u, "%.*s", (int)(e - a - 1), a + 1);
    if (*u == '#') { anchor(u + 1); return; }
    if (!web(u) || ++jumps > 10) return;
    if (finger_moved || jumps < 2) { going_back = false; remember(); }   /* a page that only sends on is no step back */
    char *h = strchr(u, '#');
    if (h || !strncmp(s, "GET\n", 4)) load(u); else request(u, s, len);
}
static void back(void) {
    if (!nhist) return;
    nhist--;
    going_back = true; back_y = hist[nhist].y;
    load(hist[nhist].url);
    free(hist[nhist].url);
}
static void reload(void) { if (*now) { going_back = true; back_y = lv_obj_get_scroll_y(view); load(now); } }

/* Windows-1252, which is what pages without UTF-8 are read as; the 27 signs that are not where Latin-1 has them */
static char *to_utf8(const char *s, size_t n, size_t *out) {
    static const uint16_t HI[32] = {0x20ac, 0x81, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0x8d, 0x17d, 0x8f,
                                    0x90, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0x9d, 0x17e, 0x178};
    char *m = malloc(n * 3 + 1), *p = m;
    for (size_t i = 0; m && i < n; i++) {
        uint32_t c = (uint8_t)s[i];
        if (c >= 0x80 && c < 0xa0) c = HI[c - 0x80];
        if (c < 0x80) *p++ = (char)c;
        else if (c < 0x800) { *p++ = (char)(0xc0 | c >> 6); *p++ = (char)(0x80 | (c & 63)); }
        else { *p++ = (char)(0xe0 | c >> 12); *p++ = (char)(0x80 | (c >> 6 & 63)); *p++ = (char)(0x80 | (c & 63)); }
    }
    *out = m ? (size_t)(p - m) : 0;
    return m;
}
static bool is_utf8(const char *s, size_t n) {
    for (size_t i = 0; i < n;) {
        uint8_t c = (uint8_t)s[i];
        size_t k = c < 0x80 ? 1 : c >> 5 == 6 ? 2 : c >> 4 == 14 ? 3 : c >> 3 == 30 ? 4 : 0;
        if (!k) return false;
        for (size_t j = 1; j < k && i + j < n; j++) if (((uint8_t)s[i + j] & 0xc0) != 0x80) return false;
        i += k;
    }
    return true;
}
static unsigned long page_memory(void) {   /* MiB: 60 % of what is free, 256 to 1024 */
    unsigned long kb = 0;
    char l[128];
    FILE *f = fopen("/proc/meminfo", "re");
    while (f && fgets(l, sizeof l, f)) if (sscanf(l, "MemAvailable: %lu", &kb) == 1) break;
    if (f) fclose(f);
    unsigned long m = kb / 1024 * 6 / 10;
    return m < 256 ? 256 : m > 1024 ? 1024 : m;
}
static void page_came(char *p, size_t len) {   /* the page itself; p ends with a 0 */
    char *f[5], *end = p + len, text[1200];
    for (int i = 0; i < 5; i++) {
        char *nl = memchr(p, '\n', (size_t)(end - p));
        if (!nl) return;
        f[i] = p; *nl = 0; p = nl + 1;
        if (!strcmp(f[i], "-")) *f[i] = 0;
    }
    char *b = *p == '\n' ? p + 1 : strstr(p, "\n\n");
    if (!b) return;
    if (*p != '\n') b += 2;
    long long size = atoll(f[3]);
    char *h = strchr(want, '#');
    snprintf(now, sizeof now, "%s%s", *f[1] ? f[1] : want, h && !strchr(f[1], '#') ? h : "");
    if (*f[4]) { snprintf(text, sizeof text, "%s: %s.", host_of(now), f[4]); tell("this page did not open", text); return; }
    bool html = !*f[2] || strcasestr(f[2], "html"), plain = !strncasecmp(f[2], "text/", 5) || strcasestr(f[2], "json") || strcasestr(f[2], "xml");
    if (!html && !plain) {
        if (size >= 0) snprintf(text, sizeof text, "%s, %lld.%lld MB.", f[2], size / 1000000, size / 100000 % 10);
        else snprintf(text, sizeof text, "%s.", f[2]);
        tell("a file, not a page", text); return;
    }
    size_t n = (size_t)(end - b);
    if (!n) { snprintf(text, sizeof text, "%s answered %s, without a page.", host_of(now), f[0]); tell("an empty page", text); return; }
    char *own = is_utf8(b, n) ? NULL : to_utf8(b, n, &n);
    const char *src = own ? own : b;
    newer = false; finger_moved = false;
    if (html) {
        char most[16], *args[] = {"rbl-page", most, NULL}, url[URL_MAX_LEN + 1];
        int k = snprintf(url, sizeof url, "%s\n", now);
        snprintf(most, sizeof most, "%lu", page_memory());
        child_start(&pg, "rbl-page", args);
        tell2(&pg, M_OPEN, 0, 0, url, (size_t)k, src, n);
    } else {
        char *m = malloc(n + 4 * sizeof(rbl_rec)), *q = m;
        if (m) {
            rbl_rec r = {.type = R_TEXT, .a = S_CODE, .len = (uint32_t)n};
            q = rec(q, R_BLOCK, B_PRE, 0, "");
            memcpy(q, &r, sizeof r); memcpy(q + sizeof r, src, n); q += sizeof r + n;
            q = rec(q, R_END, 0, 0, "");
            show(m, (size_t)(q - m)); busy(false); say("ready", "");
        }
    }
    free(own);
}
static bool same_site(const char *a, const char *b) {
    size_t n = (size_t)(host_of(a) - a);
    n += strcspn(a + n, "/?#");
    return !strncmp(a, b, n) && (!b[n] || strchr("/?#", b[n]));
}
/* every whole record that has come from a program */
static void from_net(void) {
    bool alive = pull(&net);
    size_t at = 0;
    uint32_t mine = npage;
    for (rbl_rec r; net.ngot - at >= sizeof r;) {
        memcpy(&r, net.got + at, sizeof r);
        if (r.len > RBL_MAX_GOT) { alive = false; break; }
        if (net.ngot - at < sizeof r + r.len) break;
        char *s = net.got + at + sizeof r;
        at += sizeof r + r.len;
        if (r.type != M_GOT) continue;
        if (r.id) { tell_to(&pg, M_REPLY, 0, r.id, s, r.len); continue; }
        char *m = malloc(r.len + 1ul);
        if (m) { memcpy(m, s, r.len); m[r.len] = 0; page_came(m, r.len); free(m); }
        if (mine != npage) return;
    }
    if (at) memmove(net.got, net.got + at, net.ngot -= at);
    if (net.cap > 4 << 20 && !net.ngot) { free(net.got); net.got = NULL; net.cap = 0; }
    if (!alive) { bool waits = net.pid && !pg.pid && !newer; child_end(&net); if (waits) { snprintf(now, sizeof now, "%s", want); tell("no answer", "The network part ended without an answer."); } }
}
static void from_page(void) {
    static size_t seen;        /* how far the records at the front, a document not yet whole, were looked at */
    static uint32_t of;
    bool alive = pull(&pg);
    uint32_t mine = npage;
    if (of != npage) { of = npage; seen = 0; }
    for (rbl_rec r; pg.ngot - seen >= sizeof r;) {
        memcpy(&r, pg.got + seen, sizeof r);
        if (r.len > RBL_MAX_DOC) { alive = false; break; }
        size_t all = sizeof r + r.len;
        if (pg.ngot - seen < all) break;
        char *s = pg.got + seen + sizeof r;
        if (r.type <= R_DOC_LAST) {
            seen += all;
            if (r.type != R_END) { if (seen > RBL_MAX_DOC + 65536) { alive = false; break; } continue; }
            char *m = malloc(seen);
            if (m) { memcpy(m, pg.got, seen); show(m, seen); }
            memmove(pg.got, pg.got + seen, pg.ngot -= seen); seen = 0;
            continue;
        }
        char *c = malloc(r.len + 1ul);
        if (c) { memcpy(c, s, r.len); c[r.len] = 0; }
        memmove(pg.got + seen, pg.got + seen + all, pg.ngot - seen - all); pg.ngot -= all;
        if (!c) continue;
        if (r.type == M_FETCH && r.id && r.len <= RBL_MAX_GET) tell_to(&net, M_GET, 1, r.id, c, r.len);
        else if (r.type == M_GO) sent_on(c, r.len);
        else if (r.type == M_BUSY) { busy(r.a); if (!r.a) say("ready", ""); }
        else if (r.type == M_URL && r.len < URL_MAX_LEN && web(c) && same_site(now, c) && strcmp(now, c)) {
            if (r.a && finger_moved) remember();
            snprintf(now, sizeof now, "%s", c); lv_label_set_text(url_l, host_of(now));
        }
        free(c);
        if (mine != npage) return;
    }
    if (pg.cap > 4 << 20 && !pg.ngot) { free(pg.got); pg.got = NULL; pg.cap = 0; }
    if (!alive) {   /* its program broke: what it showed stays, links still work */
        child_end(&pg); busy(false);
        if (!newer) tell("this page did not open", "The page part ended without a result."); else say("ready", "");
    }
}

/* ---- drawing the page: only what is on the screen ---- */
static bool narrow(lv_layer_t *l, const lv_area_t *clip, const lv_area_t *a) {   /* draw only inside a, too */
    lv_area_t c = {LV_MAX(clip->x1, a->x1), LV_MAX(clip->y1, a->y1), LV_MIN(clip->x2, a->x2), LV_MIN(clip->y2, a->y2)};
    if (c.x1 > c.x2 || c.y1 > c.y2) return false;
    l->_clip_area = c;
    return true;
}
static void draw_page(lv_event_t *e) {
    lv_layer_t *l = lv_event_get_layer(e);
    lv_area_t o, clip = l->_clip_area;
    lv_obj_get_coords(page, &o);
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_opa = rd.border_opa = LV_OPA_COVER;
    rd.border_color = lv_color_hex(TH.edge);
    for (uint32_t i = 0; i < D.ncard; i++) {
        lv_area_t a = {o.x1 + PAD, o.y1 + D.cards[i].y, o.x2 - PAD, o.y1 + D.cards[i].y + D.cards[i].h - 1};
        if (a.y2 < clip.y1 || a.y1 > clip.y2) continue;
        rd.bg_color = lv_color_hex(TH.card); rd.radius = R_CARD; rd.border_width = 2;
        lv_draw_rect(l, &rd, &a);
    }
    for (uint32_t i = 0; i < D.nline; i++) {
        int32_t y = o.y1 + D.lines[i];
        if (y < clip.y1 || y > clip.y2) continue;
        rd.bg_color = lv_color_hex(TH.hair); rd.radius = 0; rd.border_width = 0;
        lv_draw_rect(l, &rd, &(lv_area_t){o.x1 + PAD + 28, y, o.x2 - PAD - 28, y + 1});
    }
    lv_draw_label_dsc_t ld;
    lv_draw_label_dsc_init(&ld);
    ld.flag = LV_TEXT_FLAG_EXPAND; ld.text_local = 1;
    for (uint32_t i = 0; i < D.nbar; i++) {
        bar *b = &D.bars[i];
        lv_area_t a = {o.x1 + PAD, o.y1 + b->y, o.x2 - PAD, o.y1 + b->y + b->h - 1};
        if (a.y2 < clip.y1 || a.y1 > clip.y2) continue;
        rd.bg_color = lv_color_hex(TH.card); rd.radius = R_TILE; rd.border_width = 2;
        lv_draw_rect(l, &rd, &a);
        const item *it = &D.it[b->item];
        ld.font = F_ROW; ld.color = lv_color_hex(TH.text); ld.text = it->s; ld.text_length = it->r->len;
        lv_draw_label(l, &ld, &(lv_area_t){a.x1 + 28, a.y1 + 28, a.x2 - 80, a.y2});
        ld.color = lv_color_hex(TH.muted); ld.text = D.open[b->item] ? LV_SYMBOL_UP : LV_SYMBOL_DOWN; ld.text_length = 3;
        lv_draw_label(l, &ld, &(lv_area_t){a.x2 - 62, a.y1 + 28, a.x2 - 10, a.y2});
    }
    for (uint32_t i = 0; i < D.nthing; i++) {
        const thing *t = &D.things[i];
        lv_area_t a = {o.x1 + t->x, o.y1 + t->y, o.x1 + t->x + t->w - 1, o.y1 + t->y + t->h - 1};
        if (a.y2 < clip.y1 || a.y1 > clip.y2) continue;
        if (t->r->type == R_CHECK) {
            bool ring = t->r->a & 2, yes = t->r->a & 1;
            rd.bg_color = lv_color_hex(yes && !ring ? TH.accent : TH.bg); rd.border_color = lv_color_hex(yes ? TH.accent : TH.muted); rd.border_width = 4; rd.radius = ring ? 24 : R_IN;
            lv_draw_rect(l, &rd, &a);
            if (yes && ring) { rd.bg_color = lv_color_hex(TH.accent); rd.border_width = 0; lv_draw_rect(l, &rd, &(lv_area_t){a.x1 + 12, a.y1 + 12, a.x2 - 12, a.y2 - 12}); }
            else if (yes) { ld.font = F_SMALL; ld.color = lv_color_hex(th_on(TH.accent)); ld.text = LV_SYMBOL_OK; ld.text_length = 3; lv_draw_label(l, &ld, &(lv_area_t){a.x1 + 9, a.y1 + 8, a.x2, a.y2}); }
            rd.border_color = lv_color_hex(TH.edge);
            continue;
        }
        bool main_one = t->r->type == R_BUTTON && t->r->a == 2;
        rd.radius = R_TILE; rd.border_width = t->r->type == R_FIELD ? 2 : 0;
        rd.bg_color = lv_color_hex(t->r->type == R_FIELD ? TH.card : main_one ? TH.accent : TH.raised);
        lv_draw_rect(l, &rd, &a);
        ld.font = F_ROW; ld.color = lv_color_hex(main_one ? th_on(TH.accent) : t->r->a == 1 && t->r->type == R_BUTTON ? TH.muted : TH.text);
        if (t->r->type == R_BUTTON) { ld.text = t->s; ld.text_length = t->r->len; lv_area_t c = a; if (narrow(l, &clip, &c)) lv_draw_label(l, &ld, &(lv_area_t){a.x1 + 24, a.y1 + 20, a.x2 + 400, a.y2}); l->_clip_area = clip; continue; }
        const char *nl = memchr(t->s, '\n', t->r->len);
        uint32_t nv = t->r->len - (uint32_t)(nl + 1 - t->s);
        static const char STARS[] = "****************";
        if (!nv) { ld.color = lv_color_hex(TH.muted); ld.text = t->s; ld.text_length = (uint32_t)(nl - t->s); }
        else if (t->r->a == 1) { ld.text = STARS; ld.text_length = nv < 16 ? nv : 16; }
        else { const char *n2 = memchr(nl + 1, '\n', nv); ld.text = nl + 1; ld.text_length = n2 ? (uint32_t)(n2 - nl - 1) : nv; }
        lv_area_t c = {a.x1 + 26, a.y1, a.x2 - 26, a.y2};
        if (ld.text_length && narrow(l, &clip, &c)) lv_draw_label(l, &ld, &(lv_area_t){a.x1 + 26, a.y1 + 28, a.x2 + 4000, a.y2});
        l->_clip_area = clip;
    }
    /* runs are in reading order, so their y never falls: the first one on the screen by halving */
    uint32_t lo = 0, hi = D.nrun;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (o.y1 + D.runs[m].y + 80 < clip.y1) lo = m + 1; else hi = m; }
    for (uint32_t i = lo; i < D.nrun; i++) {
        const run *r = &D.runs[i];
        int32_t y = o.y1 + r->y, x = o.x1 + r->x;
        if (y > clip.y2 + 80) break;
        ld.font = r->font; ld.text = r->s; ld.text_length = r->len;
        ld.color = lv_color_hex(r->link && !doc_link(&D, r->link)->r->a ? th_ink(TH.accent) : r->style & S_MUTED ? TH.muted : TH.text);
        lv_area_t a = {x, y, x + r->w + 4, y + r->font->line_height - 1};
        lv_draw_label(l, &ld, &a);
        if (r->style & S_BOLD) { a.x1++; a.x2++; lv_draw_label(l, &ld, &a); }   /* the fonts have one weight: drawn twice */
    }
}
static void too_slow(lv_timer_t *t) { (void)t; patience = NULL; char u[URL_MAX_LEN]; snprintf(u, sizeof u, "%s", instead); if (*u == '#') anchor(u + 1); else go(u); }
static int32_t away(int32_t v, int32_t from, int32_t to) { return v < from ? from - v : v > to ? v - to : 0; }
static void tap_page(lv_event_t *e) {
    lv_point_t p;
    lv_area_t o;
    (void)e;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(page, &o);
    p.x -= o.x1; p.y -= o.y1;
    finger_moved = true; jumps = 0;
    for (uint32_t i = 0; i < D.nbar; i++)
        if (p.y >= D.bars[i].y && p.y < D.bars[i].y + D.bars[i].h) { D.open[D.bars[i].item] ^= 1; relayout(); return; }
    int32_t far = 26;         /* the nearest thing or link within a finger's width */
    const thing *th = NULL;
    for (uint32_t i = 0; i < D.nthing; i++) {
        const thing *t = &D.things[i];
        int32_t dx = away(p.x, t->x, t->x + t->w), dy = away(p.y, t->y, t->y + t->h), d = dx > dy ? dx : dy;
        if (d < far) { far = d; th = t; }
    }
    const run *best = NULL;
    for (uint32_t i = 0; i < D.nrun; i++) {
        const run *r = &D.runs[i];
        if (!r->link) continue;
        int32_t dx = away(p.x, r->x, r->x + r->w), dy = away(p.y, r->y, r->y + r->font->line_height), d = dx > dy ? dx : dy;
        if (d < far) { far = d; best = r; }
    }
    if (th && !best) {
        if (th->r->type == R_FIELD) {
            const char *nl = memchr(th->s, '\n', th->r->len);
            char v[4200];
            snprintf(v, sizeof v, "%u %u %.*s", (unsigned)th->r->id, th->r->a, (int)(th->r->len - (uint32_t)(nl + 1 - th->s)), th->r->a == 1 ? "" : nl + 1);
            say("edit", v);
        } else if (th->r->type == R_CHECK || th->r->a != 1) tell_to(&pg, M_TAP, 0, th->r->id, "", 0);
        return;
    }
    const item *k = best ? doc_link(&D, best->link) : NULL;
    if (!k || k->r->len >= URL_MAX_LEN) return;
    char u[URL_MAX_LEN];
    snprintf(u, sizeof u, "%.*s", (int)k->r->len, k->s);
    bool there = web(u) || *u == '#';
    if ((k->r->b || !there) && pg.pid) {      /* its script may do something else with the tap; if it does not answer, the link counts */
        tell_to(&pg, M_TAP, 0, k->r->id, "", 0);
        impatient_no_more();
        if (there && lv_obj_is_visible(spin)) { snprintf(instead, sizeof instead, "%s", u); patience = lv_timer_create(too_slow, 2500, NULL); lv_timer_set_repeat_count(patience, 1); }
        return;
    }
    if (*u == '#') anchor(u + 1); else if (there) go(u);
}

/* ---- the screen, as RobustBoot's own (core/rb-ui/src/screens/02-widgets.c): title, card, page, back and home ---- */
static void on_back(lv_event_t *e) { (void)e; if (nhist) back(); else say("home", ""); }
static void on_home(lv_event_t *e) { (void)e; say("home", ""); }
static void on_reload(lv_event_t *e) { (void)e; reload(); }
static void on_address(lv_event_t *e) { (void)e; say("ask", now); }
static lv_obj_t *text(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t c) {
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(c), 0);
    return l;
}
static lv_obj_t *box(lv_obj_t *p, uint32_t bg, int radius, int x, int y, int w, int h) {
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_pos(o, x, y); lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    return o;
}
static void tapped(lv_obj_t *o, lv_event_cb_t cb) {
    lv_obj_set_clickable(o, true);
    lv_obj_set_style_transform_pivot_x(o, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(o, LV_PCT(50), 0);
    lv_obj_set_style_transform_scale(o, 248, LV_STATE_PRESSED);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, NULL);
}
static void title_fit(void) {   /* a title longer than its room is written smaller, then with dots */
    lv_point_t z;
    lv_label_set_long_mode(title_l, LV_LABEL_LONG_MODE_CLIP);
    lv_text_get_size(&z, lv_label_get_text(title_l), F_HEAD, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const lv_font_t *f = z.x > W - 2 * PAD ? F_BIG : F_HEAD;
    lv_obj_set_style_text_font(title_l, f, 0);
    lv_obj_set_size(title_l, W - 2 * PAD, f->line_height);
    lv_obj_set_pos(title_l, PAD, 12 + (76 - f->line_height) / 2);
    lv_label_set_long_mode(title_l, LV_LABEL_LONG_MODE_DOTS);
}
static void screen(void) {
    lv_obj_t *s = lv_screen_active(), *b;
    lv_obj_set_style_bg_color(s, lv_color_hex(TH.bg), 0);
    lv_obj_set_scrollable(s, false);
    title_l = text(s, "browser", F_HEAD, TH.text);
    title_fit();

    b = box(s, TH.card, R_TILE, PAD, TOP, W - 2 * PAD, ADDR);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(TH.edge), 0);
    tapped(b, on_address);
    url_l = text(b, "enter an address", F_ROW, TH.muted);
    lv_obj_set_size(url_l, W - 2 * PAD - 28 - 100, F_ROW->line_height);
    lv_label_set_long_mode(url_l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(url_l, LV_ALIGN_LEFT_MID, 26, 0);
    again = box(b, TH.card, 0, 0, 0, 88, ADDR - 8);
    lv_obj_align(again, LV_ALIGN_RIGHT_MID, -4, 0);
    lv_obj_set_style_radius(again, R_TILE - 4, 0);
    lv_obj_center(text(again, LV_SYMBOL_REFRESH, F_BIG, TH.text));
    tapped(again, on_reload);
    spin = lv_spinner_create(b);
    lv_obj_set_size(spin, 40, 40);
    lv_obj_align(spin, LV_ALIGN_RIGHT_MID, -28, 0);
    lv_obj_set_style_arc_width(spin, 4, 0);
    lv_obj_set_style_arc_width(spin, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(spin, lv_color_hex(TH.hair), 0);
    lv_obj_set_style_arc_color(spin, lv_color_hex(TH.accent), LV_PART_INDICATOR);
    busy(false);

    view = box(s, TH.bg, 0, 0, VIEW_Y, W, VIEW_H);
    lv_obj_set_scrollable(view, true);
    lv_obj_set_scroll_dir(view, LV_DIR_VER);
    lv_obj_set_style_width(view, 6, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(view, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(view, 10, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(view, lv_color_hex(TH.muted), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(view, LV_OPA_50, LV_PART_SCROLLBAR);
    page = box(view, TH.bg, 0, 0, 0, W, VIEW_H);
    lv_obj_set_clickable(page, true);
    lv_obj_add_event_cb(page, draw_page, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_add_event_cb(page, tap_page, LV_EVENT_SHORT_CLICKED, NULL);

    int w = (W - 2 * PAD - 20) / 2;
    b = box(s, TH.raised, R_TILE, PAD, H - NAV + 14, w, 88);
    lv_obj_center(text(b, LV_SYMBOL_LEFT "  back", F_BIG, TH.text));
    tapped(b, on_back);
    b = box(s, TH.raised, R_TILE, PAD + w + 20, H - NAV + 14, w, 88);
    lv_obj_center(text(b, "home", F_BIG, TH.text));
    tapped(b, on_home);
}

/* ---- picture, touch, words ---- */
static struct { int32_t x, y; bool down; } finger;
static void touch_read(lv_indev_t *i, lv_indev_data_t *d) {
    (void)i;
    d->point.x = finger.x; d->point.y = finger.y;
    d->state = finger.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { (void)a; (void)p; if (lv_display_flush_is_last(d)) changed = true; lv_display_flush_ready(d); }
static uint32_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static bool word(char *l, lv_indev_t *in) {
    int x, y, d;
    if (sscanf(l, "touch %d %d %d", &x, &y, &d) == 3) { finger.x = x; finger.y = y; finger.down = d; lv_indev_read(in); }
    else if (!strncmp(l, "go ", 3)) go(l + 3);
    else if (!strncmp(l, "type ", 5)) {   /* only into a field that is on the page now */
        char *w; unsigned long id = strtoul(l + 5, &w, 10);
        if (*w == ' ') w++;
        if (doc_field(&D, (uint32_t)id)) { finger_moved = true; jumps = 0; tell_to(&pg, M_TYPE, 0, (uint32_t)id, w, strlen(w)); }
    }
    else if (!strcmp(l, "back")) back();
    else if (!strcmp(l, "reload")) reload();
    else if (!strcmp(l, "quit")) return false;
    return true;
}
int main(int argc, char **argv) {
    const char *frame = NULL, *first = NULL;
    uint32_t accent = ACCENTS[0].c;
    bool white = false;
    for (int i = 1; i < argc; i++) {
        bool more = i + 1 < argc;
        if (!strcmp(argv[i], "--frame") && more) frame = argv[++i];
        else if (!strcmp(argv[i], "--size") && more) { if (sscanf(argv[++i], "%dx%d", &W, &H) != 2 || W < 320 || H < 480 || W > 4096 || H > 4096) return 2; }
        else if (!strcmp(argv[i], "--accent") && more) accent = (uint32_t)strtoul(argv[++i], NULL, 16) & 0xffffff;
        else if (!strcmp(argv[i], "--ca") && more) snprintf(ca, sizeof ca, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--white")) white = true;
        else if (!strcmp(argv[i], "--own-ports")) own_ports = true;
        else if (*argv[i] != '-') first = argv[i];
        else { fprintf(stderr, "unknown: %s\n", argv[i]); return 2; }
    }
    ssize_t n = readlink("/proc/self/exe", dir, sizeof dir - 1);
    if (n <= 0 || !strrchr(dir, '/')) return 3;
    *strrchr(dir, '/') = 0;
    signal(SIGPIPE, SIG_IGN);
    size_t bytes = (size_t)W * (size_t)H * 4;
    int fd = frame ? open(frame, O_RDWR | O_CREAT | O_CLOEXEC, 0600) : -1;
    if (fd < 0 || ftruncate(fd, (off_t)bytes)) { fprintf(stderr, "--frame <file> that can be written\n"); return 2; }
    void *px = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (px == MAP_FAILED) return 3;
    theme_set(white, accent);
    lv_init();
    lv_tick_set_cb(ms);
    lv_display_t *d = lv_display_create(W, H);
    lv_display_set_flush_cb(d, flush);
    lv_display_set_buffers(d, px, NULL, (uint32_t)bytes, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_default(d);
    lv_display_set_theme(d, lv_theme_default_init(d, lv_color_hex(accent), lv_color_hex(accent), !white, F_ROW));
    lv_indev_t *in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, touch_read);
    screen();
    if (first) go(first);
    char buf[URL_MAX_LEN + 64];
    size_t have = 0;
    fcntl(0, F_SETFL, fcntl(0, F_GETFL) | O_NONBLOCK);
    for (;;) {
        uint32_t wait = lv_timer_handler();
        if (changed) { changed = false; puts("frame"); fflush(stdout); }
        struct pollfd f[5] = {{0, POLLIN, 0}, {net.out, POLLIN, 0}, {pg.out, POLLIN, 0}, {net.sent < net.nq ? net.in : -1, POLLOUT, 0}, {pg.sent < pg.nq ? pg.in : -1, POLLOUT, 0}};
        poll(f, 5, wait > 30 ? 30 : (int)wait);
        push(&net); push(&pg);
        if (net.pid && f[1].revents) from_net();
        if (pg.pid && f[2].revents && f[2].fd == pg.out) from_page();
        if (!f[0].revents) continue;
        ssize_t got = read(0, buf + have, sizeof buf - 1 - have);
        if (got == 0 || (got < 0 && errno != EAGAIN)) break;   /* the host is gone */
        if (got < 0) continue;
        have += (size_t)got;
        for (char *nl; (nl = memchr(buf, '\n', have));) {
            *nl = 0;
            bool on = word(buf, in);
            have -= (size_t)(nl + 1 - buf);
            memmove(buf, nl + 1, have);
            if (!on) goto out;
        }
        if (have == sizeof buf - 1) have = 0;   /* a line longer than any word */
    }
out:
    child_end(&net); child_end(&pg);
    return 0;
}
