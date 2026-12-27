/* rbl-view: the browser's screen, and the part that starts the other two. It draws and reads touches; a site's code and
 * text reach it only as the records of format.h. docs/ARCHITECTURE.md has the whole picture.
 *
 *   rbl-view --frame <file> [--size 720x1280] [--white] [--accent a6b85c] [--ca file] [--own-ports] [--downloads folder] [--place its name] [--paced] [--framed] [address]
 * The picture is in <file>, 4 bytes a pixel (blue, green, red, nothing). Words on stdin and stdout, a line each:
 *   in:  touch <x> <y> <0|1>   go <address>   type <field> <words>   back   reload   downloads <folder>   place <its name>   quit
 *        hide                  another screen of the host is shown: pages and downloads go on, nothing is drawn
 *        show                  the browser's screen is back
 *        release               all files and folders are let go (before a storage is unmounted, formatted, or a restart): answered with released
 *   out: frame                 the picture changed
 *        ask <address>         the address line was tapped: the host shows its keyboard and answers with go
 *        edit <field> <kind> <value>   a field was tapped (kind 1: a password); the host answers with type
 *        page <title>          a page is on the screen
 *        ready                 it is loaded, its scripts have run
 *        offer <name>          a link led to a file: the sheet asks whether to save it
 *        saved <right|wrong|unknown> <path>   a download is finished, and what its checksum says
 *        where <0|1>             which folder for downloads (1: asked for one file, "keep" follows)? The host lets the user choose one and says place, downloads
 *        keep <0|1>              the folder just chosen: for the next ones too, or only for this file
 *        loads <n> <percent> <name>   n downloads are on their way, one of them so far (-1: not known); "loads 0": none is
 *        home                  the browser's screen is left: the host shows its own and answers with hide */
#include <errno.h>
#include <ctype.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "doc.h"
#include "theme.h"
#include "view.h"

LV_FONT_DECLARE(rb_font_reg_30) LV_FONT_DECLARE(rb_font_reg_26) LV_FONT_DECLARE(rb_font_reg_22) LV_FONT_DECLARE(rb_font_light_46)
LV_FONT_DECLARE(rb_font_reg_32)
#define VIEW_Y TOP
#define VIEW_H (H - VIEW_Y - BELOW - 10 - taken)

int W = 720, H = 1280, PAD = 32, TOP = 88, NAV = 116;
#define SEARCH "https://search.brave.com/search?q="       /* words in the address line; it answers this browser without a test for robots */
static bool framed;               /* the host draws the title, the border and the bar with back and home around it */
char ca[512];                    /* whom to trust: beside the programs, or --ca */
bool own_ports;
static int taken;
static bool changed;
static bool finger_moved;
static lv_obj_t *view, *page, *title_l, *url_l, *spin, *again;
static doc D;
static char now[URL_MAX_LEN], want[URL_MAX_LEN];
static struct { char *url; int32_t y; } hist[64];
static int nhist;
static enum { ANEW, STEP, BACK } way;     /* what the page on its way will be: the same place again, one further, one back */
static bool going_back;                  /* the page on the screen was reached backwards */
static int32_t back_y;
static sums near;                        /* the checksums beside the link that was tapped */

static child net = {.in = -1, .out = -1}, pg = {.in = -1, .out = -1};   /* the page on the screen: its network, its program */
static child nav = {.in = -1, .out = -1};                               /* the next one, on its way */

/* ---- showing a page ---- */
static int letter(const char *s) {   /* bytes of the UTF-8 letter here, 0 if it is none */
    const unsigned char *u = (const unsigned char *)s;
    int n = *u < 0x80 ? 1 : *u >= 0xc2 && *u < 0xe0 ? 2 : *u >= 0xe0 && *u < 0xf0 ? 3 : *u >= 0xf0 && *u < 0xf5 ? 4 : 0;
    for (int k = 1; k < n; k++) if ((u[k] & 0xc0) != 0x80) return 0;
    if ((*u == 0xe0 && u[1] < 0xa0) || (*u == 0xed && u[1] > 0x9f) || (*u == 0xf0 && u[1] < 0x90) || (*u == 0xf4 && u[1] > 0x8f)) return 0;
    return n;
}
void say(const char *word, const char *s) {   /* one line of whole letters: a title cannot start another */
    printf("%s ", word);
    for (int n; *s; s += n ? n : 1) if ((n = letter(s)) && (unsigned char)*s >= 0x20) fwrite(s, 1, (size_t)n, stdout);
    putchar('\n'); fflush(stdout);
}
static void title_fit(void);
static void busy(bool on) { lv_obj_set_hidden(spin, !on); lv_obj_set_hidden(again, on); }
const char *host_of(const char *u) {   /* without what stands before an @: that is not the site */
    const char *p = strstr(u, "://"), *a = p ? p + 3 : u, *e = a + strcspn(a, "/?#");
    for (const char *q = a; q < e; q++) if (*q == '@') a = q + 1;
    return a;
}
static void relayout(void) {
    doc_layout(&D, W);
    lv_obj_set_height(page, D.height > VIEW_H ? D.height : VIEW_H);
    lv_obj_invalidate(page);
}
static bool pics_changed; static uint32_t pics_when;
static uint32_t ms(void);
void pic_changed(void) { if (!pics_changed) pics_when = ms(); pics_changed = true; }
/* pictures came: what is being read stays where it is, though things above it grew */
static void relayout_still(void) {
    int32_t top = lv_obj_get_scroll_y(view), was = 0;
    const char *s = NULL;
    for (uint32_t i = 0; top > 0 && i < D.nrun; i++) if (D.runs[i].y >= top && D.runs[i].font != F_HEAD && D.runs[i].s >= D.mem && D.runs[i].s < D.mem + D.len) { s = D.runs[i].s; was = D.runs[i].y; break; }
    relayout();
    for (uint32_t i = 0; s && i < D.nrun; i++) if (D.runs[i].s <= s && s < D.runs[i].s + D.runs[i].len) { if (D.runs[i].y != was) { lv_obj_update_layout(view); lv_obj_scroll_to_y(view, top + D.runs[i].y - was, LV_ANIM_OFF); } break; }
}
static void near_pictures(void) {
    int32_t top = lv_obj_get_scroll_y(view);
    pic_fresh();
    for (uint32_t i = 0; i < D.npic; i++) { image *p = &D.pics[i]; pic_far(p->s, p->len, p->y > top + VIEW_H ? p->y - top - VIEW_H : p->y + p->h < top ? top - p->y - p->h : 0); }
}
static void to_y(int32_t y) { lv_obj_update_layout(view); lv_obj_scroll_to_y(view, y < 0 ? 0 : y, LV_ANIM_OFF); }
static bool anchor(const char *id) {
    int32_t y = doc_anchor(&D, id);
    if (y >= 0) to_y(y);
    return y >= 0;
}
static bool sought;  /* the place the address names (#...) is still to be found */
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
    if (!newer) { to_y(going_back ? back_y : 0); sought = h && !going_back && !anchor(h + 1); }
    else if (sought && h && !finger_moved) sought = !anchor(h + 1);
    else if (going_back && lv_obj_get_scroll_y(view) < back_y && !finger_moved) to_y(back_y);   /* what stood there has come */
    newer = true;
}
static char *rec(char *p, uint8_t type, uint8_t a, uint16_t b, const char *s) {
    rbl_rec r = {.type = type, .a = a, .b = b, .len = (uint32_t)strlen(s)};
    memcpy(p, &r, sizeof r); memcpy(p + sizeof r, s, r.len);
    return p + sizeof r + r.len;
}
static char way_on[URL_MAX_LEN];     /* where the button on a page of our own leads */
static void tell_on(const char *head, const char *text, const char *button) {   /* our own page: what went wrong, or what this is */
    char *m = malloc(strlen(head) + strlen(text) + strlen(button) + 9 * sizeof(rbl_rec)), *p = m;
    if (!m) return;
    p = rec(p, R_TITLE, 0, 0, head);
    p = rec(p, R_BLOCK, B_PARA, 0, ""); p = rec(p, R_TEXT, 0, 0, text);
    if (*button) { p = rec(p, R_BLOCK, B_PARA, 0, ""); char *b = p; p = rec(p, R_BUTTON, 2, 0, button); memcpy(b + offsetof(rbl_rec, id), &(uint32_t){1}, 4); }
    p = rec(p, R_END, 0, 0, "");
    newer = false;
    show(m, (size_t)(p - m));
    busy(false); say("ready", "");
}
static void tell(const char *head, const char *text) { tell_on(head, text, ""); }

/* ---- going somewhere ---- */
static bool posted, by_tap;           /* by_tap: the way there began with a tap in the page, not with an address */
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
    posted = req != NULL;
    child_start(&nav, "rbl-net", args, -1);
    if (req) tell_to(&nav, M_GET, 0, 0, req, len);
    else { char q[URL_MAX_LEN + 16]; int n = snprintf(q, sizeof q, "GET\n%s\n\n", u); tell_to(&nav, M_GET, 0, 0, q, (size_t)n); }
    lv_label_set_text(url_l, host_of(u));
    busy(true);
}
static void load(const char *url) { request(url, NULL, 0); }
static void remember(void) {
    if (!*now) return;
    if (nhist == 64) { free(hist[0].url); memmove(hist, hist + 1, 63 * sizeof *hist); nhist--; }
    hist[nhist].url = strdup(now); hist[nhist++].y = lv_obj_get_scroll_y(view);
}
static void search_for(char *u, size_t room, const char *words) {
    size_t k = (size_t)snprintf(u, room, "%s", SEARCH);
    for (const char *p = words; *p && k + 4 < room; p++)
        k += (size_t)snprintf(u + k, 4, strchr("-._~", *p) || (*p > 0 && isalnum((unsigned char)*p)) ? "%c" : *p == ' ' ? "+" : "%%%02X", (unsigned char)*p);
}
static void go(const char *url) {   /* from the address line or a link */
    char u[URL_MAX_LEN];
    while (*url == ' ') url++;
    if (!*url || strlen(url) > URL_MAX_LEN - 16) return;
    size_t n = strcspn(url, "/?#");
    if (!strstr(url, "://") && (memchr(url, ' ', n) || (!memchr(url, '.', n) && !memchr(url, ':', n) && strncmp(url, "localhost", n)))) {   /* words, not an address */
        search_for(u, sizeof u, url);
    } else snprintf(u, sizeof u, "%s%s", strstr(url, "://") ? "" : "https://", url);
    way = STEP; jumps = 0;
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
    if (finger_moved || jumps < 2) way = STEP; else way = ANEW;   /* a page that only sends on is no step back */
    char *h = strchr(u, '#');
    if (h || !strncmp(s, "GET\n", 4)) load(u); else request(u, s, len);
}
static void back(void) {
    if (!nhist) return;
    way = BACK;
    load(hist[nhist - 1].url);
}
static void reload(void) { if (*now) { way = ANEW; load(now); } }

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
/* the next page is there: the old one ends, its place becomes a step back or is left */
static void arrive(void) {
    going_back = false;
    if (way == STEP) remember();
    else if (way == BACK && nhist) { nhist--; going_back = true; back_y = hist[nhist].y; free(hist[nhist].url); }
    else if (*now && !strcmp(now, want)) { going_back = true; back_y = lv_obj_get_scroll_y(view); }   /* loaded again */
    child_end(&pg); child_end(&net); pic_clear(); *way_on = 0;
    net = nav; nav = (child){.in = -1, .out = -1};
    npage++;
}
static size_t unescape(char *o, size_t room, const char *s, const char *stop) {   /* %41 and + of an address, up to one of stop */
    size_t n = 0;
    for (unsigned c; *s && !strchr(stop, *s) && n + 1 < room; s++)
        if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2]) && sscanf(s + 1, "%2x", &c) == 1) { o[n++] = (char)c; s += 2; }
        else o[n++] = *s == '+' ? ' ' : *s;
    o[n] = 0;
    return n;
}
/* Google's search wants a test for robots this browser cannot show: a page without results, or one at /sorry/. The words are kept, for the other search */
static bool google_refuses(const char *body) {
    char from[URL_MAX_LEN], words[400] = "", text[900];
    const char *host = host_of(now), *path = strchr(host, '/'), *q = now;
    if (!path || strncmp(host, "www.google.", 11)) return false;
    bool sorry = !strncmp(path, "/sorry/", 7);
    if (!sorry && (strncmp(path, "/search?", 8) || !strstr(body, "/enablejs"))) return false;
    if (sorry && (q = strstr(now, "continue="))) { unescape(from, sizeof from, q + 9, "&#"); q = from; }   /* the search it was asked for */
    if (q) q = strchr(q, '?');
    while (q && strncmp(q + 1, "q=", 2)) q = strchr(q + 1, '&');
    if (q) unescape(words, sizeof words, q + 3, "&#");
    size_t n = strlen(words);
    while (n && !is_utf8(words, n)) words[--n] = 0;
    for (char *c = words; *c; c++) if ((unsigned char)*c < 0x20) *c = ' ';
    snprintf(text, sizeof text, "Google Search does not work in this browser: it asks for a robot check that only a full browser can show.%s%s", *words ? " You searched for: " : " Write your words into the address line: they are searched with Brave Search.", words);
    if (*words) search_for(way_on, sizeof way_on, words);
    tell_on("Google Search does not work here", text, *words ? "search with Brave Search" : "");
    return true;
}
static void page_came(char *p, size_t len) {   /* the page itself; p ends with a 0 */
    char *f[5], *end = p + len, text[1200], *heads;
    for (int i = 0; i < 5; i++) {
        char *nl = memchr(p, '\n', (size_t)(end - p));
        if (!nl) return;
        f[i] = p; *nl = 0; p = nl + 1;
        if (!strcmp(f[i], "-")) *f[i] = 0;
    }
    heads = p;
    char *b = *p == '\n' ? p + 1 : strstr(p, "\n\n");
    if (!b) return;
    if (*p != '\n') { b[1] = 0; b += 2; } else *p = 0;
    long long size = atoll(f[3]);
    bool html = !*f[2] || strcasestr(f[2], "html"), plain = !strncasecmp(f[2], "text/", 5) || strcasestr(f[2], "json") || strcasestr(f[2], "xml");
    char *h = strchr(want, '#'), *cd = strcasestr(heads, "content-disposition:"), at[URL_MAX_LEN];
    bool sent_as_file = cd && !strncasecmp(cd + 20 + strspn(cd + 20, " "), "attachment", 10);
    if (!*f[4] && ((!html && !plain) || sent_as_file) && down_works()) {   /* the page on the screen stays */
        if (cd) { cd += 20; cd[strcspn(cd, "\n")] = 0; }
        snprintf(at, sizeof at, "%s", posted ? f[1] : want);
        at[strcspn(at, "#")] = 0;
        child_end(&nav); busy(false);
        lv_label_set_text(url_l, *now ? host_of(now) : "enter an address");
        near.npage = by_tap ? doc_hashes(&D, near.page, HASHES) : 0;     /* a page speaks only for what it links to */
        if (!by_tap) *near.hint = 0;
        down_offer(at, cd, size, &near);
        return;
    }
    arrive();
    snprintf(now, sizeof now, "%s%s", *f[1] ? f[1] : want, h && !strchr(f[1], '#') ? h : "");
    if (*f[4]) { snprintf(text, sizeof text, "%s: %s.", host_of(now), f[4]); tell("this page did not open", text); return; }
    if ((!html && !plain) || sent_as_file) {
        if (size >= 0) snprintf(text, sizeof text, "%s, %lld.%lld MB.", f[2], size / 1000000, size / 100000 % 10);
        else snprintf(text, sizeof text, "%s.", f[2]);
        tell("a file, not a page", text); return;
    }
    if (google_refuses(b)) return;
    size_t n = (size_t)(end - b);
    if (!n) { snprintf(text, sizeof text, "%s answered %s, without a page.", host_of(now), f[0]); tell("an empty page", text); return; }
    char *own = is_utf8(b, n) ? NULL : to_utf8(b, n, &n);
    const char *src = own ? own : b;
    newer = false; finger_moved = false;
    if (html) {
        char most[16], *args[] = {"rbl-page", most, NULL}, url[URL_MAX_LEN + 1];
        int k = snprintf(url, sizeof url, "%s\n", now);
        snprintf(most, sizeof most, "%lu", page_memory());
        child_start(&pg, "rbl-page", args, -1);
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
    for (rbl_rec r; net.ngot - at >= sizeof r;) {
        memcpy(&r, net.got + at, sizeof r);
        if (r.len > RBL_MAX_GOT) { alive = false; break; }
        if (net.ngot - at < sizeof r + r.len) break;
        char *s = net.got + at + sizeof r;
        at += sizeof r + r.len;
        if (r.type != M_GOT) continue;
        if (r.id & PIC_ID) pic_got(r.id & ~PIC_ID, s, r.len);
        else if (r.id) tell_to(&pg, M_REPLY, 0, r.id, s, r.len);
    }
    if (at) memmove(net.got, net.got + at, net.ngot -= at);
    if (net.cap > 4 << 20 && !net.ngot) { free(net.got); net.got = NULL; net.cap = 0; }
    if (!alive) child_end(&net);
}
static void from_nav(void) {   /* the next page, or what a link led to */
    bool alive = pull(&nav);
    rbl_rec r = {.type = 0};
    if (nav.ngot >= sizeof r) memcpy(&r, nav.got, sizeof r);
    if (r.type == M_GOT && r.len <= RBL_MAX_GOT && nav.ngot >= sizeof r + r.len) {
        char *m = malloc(r.len + 1ul);
        if (!m) return;
        memcpy(m, nav.got + sizeof r, r.len); m[r.len] = 0;
        memmove(nav.got, nav.got + sizeof r + r.len, nav.ngot -= sizeof r + r.len);
        page_came(m, r.len); free(m);
    } else if (!alive || r.len > RBL_MAX_GOT) { child_end(&nav); arrive(); snprintf(now, sizeof now, "%s", want); tell("no answer", "The network part ended without an answer."); }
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
        if (r.type == M_FETCH && r.id && !(r.id & PIC_ID) && r.len <= RBL_MAX_GET) tell_to(&net, M_GET, 1, r.id, c, r.len);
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
static int32_t wide(const char *s, uint32_t n) {   /* a button's words */
    char b[256];
    lv_point_t z;
    snprintf(b, sizeof b, "%.*s", (int)n, s);
    lv_text_get_size(&z, b, F_ROW, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return z.x;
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
        if (t->r->type == R_BUTTON) {
            uint32_t n = t->r->len; bool cut = false;
            while (n && 48 + wide(t->s, n) + (cut ? lv_font_get_glyph_width(F_ROW, 0x2026, 0) : 0) > t->w + 2) { cut = true; do n--; while (n && (t->s[n] & 0xc0) == 0x80); }
            ld.text = t->s; ld.text_length = n;
            lv_draw_label(l, &ld, &(lv_area_t){a.x1 + 24, a.y1 + 20, a.x2 + 400, a.y2});
            if (cut) { int32_t x = a.x1 + 24 + wide(t->s, n); ld.text = "\xE2\x80\xA6"; ld.text_length = 3; lv_draw_label(l, &ld, &(lv_area_t){x, a.y1 + 20, x + 60, a.y2}); }
            continue;
        }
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
    lv_draw_image_dsc_t id;
    lv_draw_image_dsc_init(&id);
    for (uint32_t i = 0; i < D.npic; i++) {
        const image *p = &D.pics[i];
        lv_area_t a = {o.x1 + p->x, o.y1 + p->y, o.x1 + p->x + p->w - 1, o.y1 + p->y + p->h - 1};
        if (!p->w || a.y2 < clip.y1 || a.y1 > clip.y2) continue;
        const lv_image_dsc_t *px = pic_pixels(p->s, p->len);
        if (!px) { rd.bg_color = lv_color_hex(TH.card); rd.radius = R_IN; rd.border_width = 0; lv_draw_rect(l, &rd, &a); continue; }   /* its room */
        id.src = px; id.clip_radius = p->w > 120 && p->h > 80 ? R_IN : 0;
        lv_area_t c = a;
        a.x2 = a.x1 + (int32_t)px->header.w - 1; a.y2 = a.y1 + (int32_t)px->header.h - 1;
        if (narrow(l, &clip, &c)) lv_draw_image(l, &id, &a);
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
    finger_moved = true; jumps = 0; *near.hint = 0; by_tap = true;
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
    uint32_t link = best ? best->link : 0;
    for (uint32_t i = 0; i < D.npic; i++) {
        const image *k = &D.pics[i];
        int32_t dx = away(p.x, k->x, k->x + k->w), dy = away(p.y, k->y, k->y + k->h), d = dx > dy ? dx : dy;
        if (k->link && k->w && d < far) { far = d; link = k->link; }
    }
    if (th && !link && !pg.pid && th->r->type == R_BUTTON && *way_on) { char u[URL_MAX_LEN]; snprintf(u, sizeof u, "%s", way_on); go(u); return; }   /* on a page of our own */
    if (th && !link) {
        if (th->r->type == R_FIELD) {
            const char *nl = memchr(th->s, '\n', th->r->len);
            char v[4200];
            snprintf(v, sizeof v, "%u %u %.*s", (unsigned)th->r->id, th->r->a, (int)(th->r->len - (uint32_t)(nl + 1 - th->s)), th->r->a == 1 ? "" : nl + 1);
            say("edit", v);
        } else if (th->r->type == R_CHECK || th->r->a != 1) tell_to(&pg, M_TAP, 0, th->r->id, "", 0);
        return;
    }
    const item *k = link ? doc_link(&D, link) : NULL;
    if (!k || k->r->len >= URL_MAX_LEN) return;
    char u[URL_MAX_LEN];
    doc_hash(&D, link, near.hint);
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
static void on_back(lv_event_t *e) { (void)e; if (down_back()) return; if (nhist) back(); else say("home", ""); }
static void on_home(lv_event_t *e) { (void)e; say("home", ""); }
static void on_downloads(lv_event_t *e) { (void)e; down_list(); }
static void on_reload(lv_event_t *e) { (void)e; reload(); }
static void on_address(lv_event_t *e) { (void)e; say("ask", now); }
lv_obj_t *text(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t c) {
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(c), 0);
    return l;
}
lv_obj_t *box(lv_obj_t *p, uint32_t bg, int radius, int x, int y, int w, int h) {
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_pos(o, x, y); lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    return o;
}
void tapped(lv_obj_t *o, lv_event_cb_t cb, void *arg) {
    lv_obj_set_clickable(o, true);
    lv_obj_set_style_transform_pivot_x(o, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(o, LV_PCT(50), 0);
    lv_obj_set_style_transform_scale(o, 248, LV_STATE_PRESSED);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, arg);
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
    lv_obj_set_hidden(title_l, framed);

    const int side = framed ? 6 : PAD;
    b = box(s, TH.card, R_TILE, side, H - BELOW, W - 2 * side, ADDR);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(TH.edge), 0);
    tapped(b, on_address, NULL);
    url_l = text(b, "enter an address", F_ROW, TH.muted);
    lv_obj_set_size(url_l, W - 2 * side - 28 - 100 - 84, F_ROW->line_height);
    lv_label_set_long_mode(url_l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(url_l, LV_ALIGN_LEFT_MID, 26, 0);
    again = box(b, TH.card, 0, 0, 0, 88, ADDR - 8);
    lv_obj_align(again, LV_ALIGN_RIGHT_MID, -4, 0);
    lv_obj_set_style_radius(again, R_TILE - 4, 0);
    lv_obj_center(text(again, LV_SYMBOL_REFRESH, F_BIG, TH.text));
    tapped(again, on_reload, NULL);
    lv_obj_t *all = box(b, TH.card, 0, 0, 0, 88, ADDR - 8);
    lv_obj_align(all, LV_ALIGN_RIGHT_MID, -4 - 84, 0);
    lv_obj_set_style_radius(all, R_TILE - 4, 0);
    lv_obj_center(text(all, LV_SYMBOL_DOWNLOAD, F_BIG, TH.text));
    tapped(all, on_downloads, NULL);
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
    lv_obj_set_style_pad_right(view, framed ? 2 : 10, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(view, lv_color_hex(TH.muted), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(view, LV_OPA_50, LV_PART_SCROLLBAR);
    page = box(view, TH.bg, 0, 0, 0, W, VIEW_H);
    lv_obj_set_clickable(page, true);
    lv_obj_add_event_cb(page, draw_page, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_add_event_cb(page, tap_page, LV_EVENT_SHORT_CLICKED, NULL);

    if (framed) return;
    int w = (W - 2 * PAD - 20) / 2;
    b = box(s, TH.raised, R_TILE, PAD, H - NAV + 14, w, 88);
    lv_obj_center(text(b, LV_SYMBOL_LEFT "  back", F_BIG, TH.text));
    tapped(b, on_back, NULL);
    b = box(s, TH.raised, R_TILE, PAD + w + 20, H - NAV + 14, w, 88);
    lv_obj_center(text(b, "home", F_BIG, TH.text));
    tapped(b, on_home, NULL);
}
void page_height(int less) {   /* the strip of the downloads stands over the bar */
    if (taken == less) return;
    taken = less;
    lv_obj_set_height(view, VIEW_H);
    lv_obj_set_height(page, D.height > VIEW_H ? D.height : VIEW_H);
}

/* ---- picture, touch, words ---- */
static struct { int32_t x, y; bool down; } finger;
static void touch_read(lv_indev_t *i, lv_indev_data_t *d) {
    (void)i;
    d->point.x = finger.x; d->point.y = finger.y;
    d->state = finger.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static uint8_t *picture;     /* what was drawn last: of two pictures when the host is waited for */
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { (void)a; if (lv_display_flush_is_last(d)) { changed = true; picture = p; } lv_display_flush_ready(d); }
static uint32_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static bool hidden, paced;   /* paced: two pictures in the file, one after the other: "frame 0", "frame 1". While the host shows one the next is drawn
                                into the other, and is only told when the host has said "shown": it never shows half of one */
static uint32_t given;       /* when the picture was given to the host; 0: it has shown it */
static bool word(char *l, lv_indev_t *in) {
    int x, y, d;
    if (sscanf(l, "touch %d %d %d", &x, &y, &d) == 3) { finger.x = x; finger.y = y; finger.down = d; lv_indev_read(in); }
    else if (!strncmp(l, "go ", 3)) { while (down_back()) {} by_tap = false; go(l + 3); }
    else if (!strncmp(l, "type ", 5)) {   /* only into a field that is on the page now */
        char *w; unsigned long id = strtoul(l + 5, &w, 10);
        if (*w == ' ') w++;
        if (doc_field(&D, (uint32_t)id)) { finger_moved = true; jumps = 0; tell_to(&pg, M_TYPE, 0, (uint32_t)id, w, strlen(w)); }
    }
    else if (!strncmp(l, "downloads ", 10)) down_folder(l + 10);
    else if (!strncmp(l, "place ", 6)) down_place(l + 6);
    else if (!strcmp(l, "back")) { if (!down_back()) { if (framed && !nhist) say("home", ""); else back(); } }
    else if (!strcmp(l, "hide")) { hidden = true; finger.down = false; lv_indev_read(in); down_hide(true); }
    else if (!strcmp(l, "show")) { hidden = false; down_hide(false); lv_obj_invalidate(lv_screen_active()); }
    else if (!strcmp(l, "shown")) given = 0;
    else if (!strcmp(l, "release")) down_release();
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
        else if (!strcmp(argv[i], "--size") && more) { if (sscanf(argv[++i], "%dx%d", &W, &H) != 2 || W < 320 || H < 300 || W > 4096 || H > 4096) return 2; }
        else if (!strcmp(argv[i], "--accent") && more) accent = (uint32_t)strtoul(argv[++i], NULL, 16) & 0xffffff;
        else if (!strcmp(argv[i], "--ca") && more) snprintf(ca, sizeof ca, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--downloads") && more) down_folder(argv[++i]);
        else if (!strcmp(argv[i], "--place") && more) down_place(argv[++i]);
        else if (!strcmp(argv[i], "--white")) white = true;
        else if (!strcmp(argv[i], "--own-ports")) own_ports = true;
        else if (!strcmp(argv[i], "--paced")) paced = true;
        else if (!strcmp(argv[i], "--framed")) { framed = true; PAD = 14; TOP = 8; NAV = 0; }
        else if (*argv[i] != '-') first = argv[i];
        else { fprintf(stderr, "unknown: %s\n", argv[i]); return 2; }
    }
    ssize_t n = readlink("/proc/self/exe", app_dir, sizeof app_dir - 1);
    if (n <= 0 || !strrchr(app_dir, '/')) return 3;
    *strrchr(app_dir, '/') = 0;
    if (!*ca) snprintf(ca, sizeof ca, "%.490s/cert.pem", app_dir);
    signal(SIGPIPE, SIG_IGN);
    size_t bytes = (size_t)W * (size_t)H * 4;
    int fd = frame ? open(frame, O_RDWR | O_CREAT | O_CLOEXEC, 0600) : -1;
    if (paced) bytes *= 2;
    if (fd < 0 || ftruncate(fd, (off_t)bytes)) { fprintf(stderr, "--frame <file> that can be written\n"); return 2; }
    uint8_t *px = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (px == MAP_FAILED) return 3;
    theme_set(white, accent); down_look(white, accent); pic_ground(TH.bg);
    lv_init();
    lv_tick_set_cb(ms);
    lv_display_t *d = lv_display_create(W, H);
    lv_display_set_flush_cb(d, flush);
    size_t one = paced ? bytes / 2 : bytes;
    lv_display_set_buffers(d, px, paced ? (uint8_t *)px + one : NULL, (uint32_t)one, LV_DISPLAY_RENDER_MODE_DIRECT);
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
        if (given && ms() - given > 200) given = 0;
        uint32_t wait = hidden ? 250 : given && changed ? 30 : lv_timer_handler();
        if (changed && !given) {
            changed = false;
            if (paced) { given = ms() | 1; printf("frame %d\n", picture != px); } else puts("frame");
            fflush(stdout);
        }
        struct pollfd f[7] = {{0, POLLIN, 0}, {net.out, POLLIN, 0}, {pg.out, POLLIN, 0}, {net.sent < net.nq ? net.in : -1, POLLOUT, 0}, {pg.sent < pg.nq ? pg.in : -1, POLLOUT, 0},
                              {nav.out, POLLIN, 0}, {nav.sent < nav.nq ? nav.in : -1, POLLOUT, 0}};
        poll(f, 7, hidden ? 250 : wait > 30 ? 30 : (int)wait);
        push(&net); push(&pg); push(&nav);
        down_poll();
        if (!hidden) {
            if (pics_changed && ms() - pics_when > 120) { pics_changed = false; relayout_still(); }
            static uint32_t looked;
            if (D.npic && ms() - looked > 100) { looked = ms(); near_pictures(); }
        }
        pic_poll(&net);
        if (net.pid && f[1].revents) from_net();
        if (pg.pid && f[2].revents && f[2].fd == pg.out) from_page();
        if (nav.pid && f[5].revents && f[5].fd == nav.out) from_nav();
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
    down_end(); child_end(&nav); child_end(&net); child_end(&pg); pic_clear();
    return 0;
}
