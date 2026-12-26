/* down.c: files that are saved. A sheet asks first; then a part of its own (rbl-net --save) writes into the one file opened
 * here, and another one (rbl-net --sum), which saw nothing of the network, reads it again for its checksum. While it is not
 * whole the file is <name>.part, and beside it <name>.part.txt says where it came from, so that it goes on after a restart. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <time.h>
#include <unistd.h>
#include "theme.h"
#include "view.h"

LV_FONT_DECLARE(rb_font_reg_32) LV_FONT_DECLARE(rb_font_reg_30) LV_FONT_DECLARE(rb_font_reg_26) LV_FONT_DECLARE(rb_font_light_46)
#define MOST 24
#define AT_ONCE 3
#define TRIES 8
#define STRIP 84
#define FAT 0x4d44
typedef enum { NONE, ASKED, WAITS, RUNS, AGAIN, PAUSED, STOPPED, CHECKS, LOOKS, DONE } state;   /* LOOKS: for a checksum the site offers */
typedef struct {
    state st;
    char url[URL_MAX_LEN], name[256], tag[300], why[200], sum[65], note[160];
    long long have, whole, seen_have;         /* whole -1: not known */
    int64_t seen, next;
    double speed;
    int tries, look;
    enum { NO_SUM, RIGHT, WRONG } verdict;
    child c;
    int fd, dir;                              /* its file and its folder, open while it needs them */
    char folder[512], place[80];
    sums s;
    lv_obj_t *line, *bar;
} dl;
static dl *L[MOST];
static char folder[512], place[80];
static dl *offer;
static lv_obj_t *sheet, *strip, *strip_l, *strip_r, *strip_bar, *list;
static bool dirty, hidden;
static char asked_place[80];                      /* where the file in question would have gone */
static bool keep_it = true;                       /* the tick: that folder also for the next ones */
static lv_obj_t *tick;
static bool again_wanted;                         /* a question that waits for another folder: asked again when that is there */
static char again_url[URL_MAX_LEN], again_name[300];
static long long again_size;
static sums again_sums;
static int64_t asked;

static int64_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
void down_look(bool white, uint32_t accent) { theme_set(white, accent); }
bool down_works(void) { return *folder; }

/* ---- names and numbers ---- */
static const char *size_of(long long n, char *b, size_t room) {
    if (n < 0) snprintf(b, room, "size unknown");
    else if (n < 1000000) snprintf(b, room, "%lld KB", (n + 999) / 1000);
    else if (n < 1000000000) snprintf(b, room, "%lld MB", n / 1000000);
    else snprintf(b, room, "%lld.%02lld GB", n / 1000000000, n / 10000000 % 100);
    return b;
}
static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
/* what a site calls a file becomes one plain name in our folder, whatever it holds */
static void name_from(const char *s, size_t n, bool percent, char out[256]) {
    size_t k = 0;
    for (size_t i = 0; i < n && k < 200; i++) {
        int c = (unsigned char)s[i];
        if (percent && c == '%' && i + 2 < n && hexval(s[i + 1]) >= 0 && hexval(s[i + 2]) >= 0) { c = hexval(s[i + 1]) * 16 + hexval(s[i + 2]); i += 2; }
        if (c < 0x20 || c == 0x7f || strchr("/\\:*?\"<>|", c)) c = '_';
        if (!k && (c == '.' || c == ' ' || c == '-')) c = '_';
        out[k++] = (char)c;
    }
    while (k && (out[k - 1] == ' ' || out[k - 1] == '.')) k--;
    out[k] = 0;
    /* only whole letters, and none that turn the writing round */
    char t[256]; size_t w = 0;
    for (size_t i = 0; i < k;) {
        unsigned char c = (unsigned char)out[i];
        size_t l = c < 0x80 ? 1 : c >= 0xc2 && c < 0xe0 ? 2 : c >= 0xe0 && c < 0xf0 ? 3 : c >= 0xf0 && c < 0xf5 ? 4 : 0;
        bool good = l && i + l <= k;
        for (size_t j = 1; good && j < l; j++) good = ((unsigned char)out[i + j] & 0xc0) == 0x80;
        if (!good) { t[w++] = '_'; i++; continue; }
        if (l == 3 && c == 0xe2 && ((unsigned char)out[i + 1] == 0x80 || (unsigned char)out[i + 1] == 0x81)) { i += l; continue; }
        memcpy(t + w, out + i, l); w += l; i += l;
    }
    t[w] = 0; memcpy(out, t, w + 1);
}
static void find_name(dl *d, const char *cd) {
    const char *q = cd ? strcasestr(cd, "filename*=") : NULL, *u = strstr(d->url, "://"), *e;
    *d->name = 0;
    if (q && (q = strstr(q, "''"))) name_from(q + 2, strcspn(q + 2, "; "), true, d->name);
    else if (cd && (q = strcasestr(cd, "filename="))) { q += 9; bool m = *q == '"'; name_from(q + m, strcspn(q + m, m ? "\"" : "; "), false, d->name); }
    if (!*d->name && u) {
        e = u + strcspn(u, "?#");
        for (const char *p = e; p > u + 3; p--) if (p[-1] == '/' && p != e) { name_from(p, (size_t)(e - p), true, d->name); break; }
    }
    if (!*d->name) snprintf(d->name, sizeof d->name, "download");
}
static bool there(const dl *d, const char *n) { struct stat st; return !fstatat(d->dir, n, &st, AT_SYMLINK_NOFOLLOW); }
static void suffixed(const char *n, const char *more, char *out, size_t room) { snprintf(out, room, "%s%s", n, more); }
static bool listed(const dl *d) { for (int i = 0; i < MOST; i++) if (L[i] && L[i] != d && L[i]->st != ASKED && !strcmp(L[i]->folder, d->folder) && !strcmp(L[i]->name, d->name)) return true; return false; }
/* <name>, or <name> (2) if that is taken by something else than this file's own beginning */
static void free_name(dl *d) {
    char base[256], n[300], p[320], *dot;
    snprintf(base, sizeof base, "%s", d->name);
    dot = strrchr(base, '.');
    if (dot && dot > base + 4 && !strncmp(dot - 4, ".tar", 4)) dot -= 4;
    if (dot == base) dot = NULL;
    for (int i = 2; i < 1000; i++) {
        suffixed(d->name, ".part", p, sizeof p);
        bool mine = !there(d, p);
        if (!mine) {
            char w[320], b[URL_MAX_LEN + 700] = "";
            suffixed(p, ".txt", w, sizeof w);
            int f = openat(d->dir, w, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
            ssize_t k = f >= 0 ? read(f, b, sizeof b - 1) : -1;
            if (f >= 0) close(f);
            char *t = k > 0 ? strchr(b, '\n') : NULL;
            if (t) { *t++ = 0; t[strcspn(t, "\n")] = 0; }
            if (t && !strcmp(b, d->url) && *t) {
                struct stat st;
                mine = !fstatat(d->dir, p, &st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode);
                if (mine) { d->have = st.st_size; snprintf(d->tag, sizeof d->tag, "%s", t); }
            }
        }
        if (mine && !there(d, d->name) && !listed(d)) return;
        d->have = 0; *d->tag = 0;
        snprintf(n, sizeof n, "%.*s (%d)%s", dot ? (int)(dot - base) : (int)strlen(base), base, i, dot ? dot : "");
        snprintf(d->name, sizeof d->name, "%s", n);
    }
}
static long long room_left(const dl *d, bool *fat) {
    struct statfs f;
    if (fstatfs(d->dir, &f)) return -1;
    *fat = (unsigned long)f.f_type == FAT;
    return (long long)f.f_bavail * (long long)f.f_bsize;
}

/* ---- one download's way ---- */
static void set(dl *d, state st, const char *why) { d->st = st; snprintf(d->why, sizeof d->why, "%s", why); dirty = true; }
static void let_go(dl *d) {
    if (d->fd >= 0) close(d->fd);
    if (d->dir >= 0) close(d->dir);
    d->fd = d->dir = -1;
}
/* the folder may be another one by now: then this file's is not there */
static bool take_folder(dl *d) { return d->dir >= 0 || (!strcmp(d->place, *d->place ? place : "") && (d->dir = open(d->folder, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0); }
static void drop(dl *d) {
    child_end(&d->c);
    let_go(d);
    for (int i = 0; i < MOST; i++) if (L[i] == d) L[i] = NULL;
    if (offer == d) offer = NULL;
    free(d);
    dirty = true;
}
static void like_folder(const dl *d, int fd) { struct stat st; if (!fstat(d->dir, &st) && !fchown(fd, st.st_uid, st.st_gid)) (void)fchmod(fd, 0664); }   /* whoever owns the folder owns the file */
static void remember_from(dl *d) {
    char p[320];
    suffixed(d->name, ".part.txt", p, sizeof p);
    int f = openat(d->dir, p, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (f < 0) return;
    dprintf(f, "%s\n%s\n%lld\n%s\n", d->url, d->tag, d->whole, d->s.hint);
    like_folder(d, f); close(f);
}
static void forget(dl *d, bool file_too) {
    char p[320];
    suffixed(d->name, ".part.txt", p, sizeof p); unlinkat(d->dir, p, 0);
    if (file_too) { suffixed(d->name, ".part", p, sizeof p); unlinkat(d->dir, p, 0); }
}
static void run(dl *d) {
    char p[320], from[32], q[URL_MAX_LEN + 400];
    struct stat st;
    if (!take_folder(d)) { set(d, STOPPED, "its folder is not the chosen one now, or its storage is not there"); return; }
    suffixed(d->name, ".part", p, sizeof p);
    if (d->fd < 0) {
        d->fd = openat(d->dir, p, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
        if (d->fd < 0) { snprintf(q, 180, "it cannot be saved here: %s", strerror(errno)); set(d, STOPPED, q); return; }
        like_folder(d, d->fd);
    }
    d->have = !fstat(d->fd, &st) && *d->tag ? st.st_size : 0;
    snprintf(from, sizeof from, "%lld", d->have);
    char *args[] = {"rbl-net", "--ca", ca, "--save", from, own_ports ? "--own-ports" : NULL, NULL};
    child_start(&d->c, "rbl-net", args, d->fd);
    int n = snprintf(q, sizeof q, "%s\n%s", d->url, d->tag);
    tell_to(&d->c, M_GET, 0, 0, q, (size_t)n);
    d->seen = ms(); d->seen_have = d->have; d->speed = 0;
    set(d, RUNS, "");
}
static void check(dl *d) {
    char *args[] = {"rbl-net", "--sum", NULL};
    child_start(&d->c, "rbl-net", args, d->fd);
    d->have = 0;
    set(d, CHECKS, "");
}
static void finish(dl *d) {
    child_end(&d->c);
    if (d->st == DONE) return;
    char p[320], full[1400];
    suffixed(d->name, ".part", p, sizeof p);
    if (there(d, d->name)) { forget(d, false); free_name(d); }      /* somebody put a file of that name there meanwhile */
    if (renameat(d->dir, p, d->dir, d->name)) { set(d, STOPPED, "it could not get its name"); return; }
    forget(d, false);
    fsync(d->dir);
    let_go(d);
    d->have = d->whole;
    set(d, DONE, "");
    snprintf(full, sizeof full, "%s %s/%s", d->verdict == RIGHT ? "right" : d->verdict == WRONG ? "wrong" : "unknown", d->folder, d->name);
    say("saved", full);
}
/* a file beside it, or the word mirrors understand: <address>.sha256, <address>?sha256 */
static void look(dl *d) {
    char q[URL_MAX_LEN + 40], u[URL_MAX_LEN];
    snprintf(u, sizeof u, "%s", d->url);
    bool more = strchr(u, '?') != NULL;
    if (d->look >= (more ? 0 : 2)) { finish(d); return; }
    char *args[] = {"rbl-net", "--ca", ca, own_ports ? "--own-ports" : NULL, NULL};
    int n = snprintf(q, sizeof q, "GET\n%s%s\n\n", u, d->look++ ? "?sha256" : ".sha256");
    child_start(&d->c, "rbl-net", args, -1);
    tell_to(&d->c, M_GET, 1, 1, q, (size_t)n);
    d->next = ms() + 15000;
    set(d, LOOKS, "");
}
static bool judge(dl *d, const char *want, const char *from) {
    d->verdict = !strcmp(want, d->sum) ? RIGHT : WRONG;
    snprintf(d->note, sizeof d->note, "%s", from);
    return d->verdict == RIGHT;
}
static void summed(dl *d, const char *hex) {
    snprintf(d->sum, sizeof d->sum, "%.64s", hex);
    if (*d->s.hint) { judge(d, d->s.hint, "the one beside the link"); finish(d); return; }
    for (int i = 0; i < d->s.npage; i++) if (judge(d, d->s.page[i], "the one on the page")) { finish(d); return; }
    d->verdict = NO_SUM; d->look = 0;
    look(d);
}
static void looked(dl *d, char *s) {   /* a small text with one checksum in it, or one in this file's line */
    char *b = strstr(s, "\n\n"), got[65] = "";
    int n = 0;
    if (*s == '2' && b && strlen(b) < 65536 && !strchr(b, '<')) {   /* not a page */
        for (char *l = strtok(b + 2, "\r\n"); l; l = strtok(NULL, "\r\n")) {
            size_t k = 0;
            for (char *p = l; *p && k < 64; p++) { k = 0; while (hexval(p[k]) >= 0) k++; if (k == 64) { char h[65]; for (int j = 0; j < 64; j++) h[j] = (char)(p[j] | (p[j] >= 'A' ? 32 : 0)); h[64] = 0; if (strstr(l, d->name)) { memcpy(got, h, 65); n = 1; goto found; } if (!n++) memcpy(got, h, 65); break; } if (k) p += k - 1; }
        }
    }
found:
    child_end(&d->c);
    if (n == 1) { judge(d, got, "the one the site gives"); finish(d); } else look(d);
}
static void ended(dl *d, const char *err) {
    child_end(&d->c);
    if (!strcmp(err, "-")) { if (d->whole < 0) d->whole = d->have; check(d); return; }
    if (strstr(err, "answered 416") && *d->tag) { *d->tag = 0; set(d, WAITS, ""); return; }   /* what is here does not fit it any more */
    if (strstr(err, "server answered 4") || strstr(err, "no room") || strstr(err, "not for a page") || strstr(err, "written") || d->tries >= TRIES) { set(d, STOPPED, err); return; }
    d->next = ms() + (2000LL << (d->tries < 5 ? d->tries : 5)); d->tries++;
    set(d, AGAIN, err);
}
static void words_of(dl *d) {   /* what its part says */
    bool alive = pull(&d->c);
    size_t at = 0;
    for (rbl_rec r; d->c.pid && d->c.ngot - at >= sizeof r;) {
        memcpy(&r, d->c.got + at, sizeof r);
        if (r.len > RBL_MAX_GOT) { alive = false; break; }
        if (d->c.ngot - at < sizeof r + r.len) break;
        char *s = malloc(r.len + 1ul);
        if (!s) break;
        memcpy(s, d->c.got + at + sizeof r, r.len); s[r.len] = 0;
        at += sizeof r + r.len;
        bool end = false;
        if (d->st == RUNS && r.type == M_SAVE_HEAD) {
            char *f[5] = {s};
            for (int i = 1; i < 5; i++) { f[i] = f[i - 1] ? strchr(f[i - 1], '\n') : NULL; if (f[i]) *f[i]++ = 0; }
            if (f[4]) { d->whole = atoll(f[2]); d->have = d->seen_have = atoll(f[3]); snprintf(d->tag, sizeof d->tag, "%s", strcmp(f[4], "-") ? f[4] : ""); remember_from(d); }
        } else if (r.type == M_SAVE_AT && (d->st == RUNS || d->st == CHECKS)) {
            d->have = atoll(s);
            if (d->st == RUNS && d->have > d->seen_have) d->tries = 0;
        } else if (r.type == M_SAVE_END && d->st == RUNS) { ended(d, s); end = true; }
        else if (r.type == M_SAVE_END && d->st == CHECKS) { child_end(&d->c); set(d, STOPPED, s); end = true; }
        else if (r.type == M_SUM && d->st == CHECKS) { child_end(&d->c); summed(d, s); end = true; }
        else if (r.type == M_GOT && d->st == LOOKS) { looked(d, s); end = true; }
        free(s);
        if (end) return;
    }
    if (at && d->c.got) memmove(d->c.got, d->c.got + at, d->c.ngot -= at);
    if (!alive) { state was = d->st; if (was == RUNS) ended(d, "the network part ended"); else { child_end(&d->c); if (was == LOOKS) look(d); else set(d, STOPPED, "it could not be checked"); } }
}

/* what an earlier start left unfinished in the folder is listed, paused */
void down_folder(const char *path) {
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR *dir = fd < 0 ? NULL : fdopendir(fd);
    if (!dir) { if (fd >= 0) close(fd); return; }
    snprintf(folder, sizeof folder, "%s", path);
    int slot = 0;
    for (struct dirent *e; (e = readdir(dir));) {
        size_t n = strlen(e->d_name);
        char b[URL_MAX_LEN + 700] = "", *f[4] = {b}, p[320];
        struct stat st;
        if (n < 10 || n > 250 || strcmp(e->d_name + n - 9, ".part.txt")) continue;
        int t = openat(fd, e->d_name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        ssize_t k = t >= 0 ? read(t, b, sizeof b - 1) : -1;
        if (t >= 0) close(t);
        for (int i = 1; i < 4; i++) { f[i] = f[i - 1] ? strchr(f[i - 1], '\n') : NULL; if (f[i]) *f[i]++ = 0; }
        if (k <= 0 || !f[3] || (strncmp(b, "https://", 8) && strncmp(b, "http://", 7))) continue;
        f[3][strcspn(f[3], "\n")] = 0;
        snprintf(p, sizeof p, "%.*s", (int)(n - 4), e->d_name);
        if (fstatat(fd, p, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode)) continue;
        while (slot < MOST && L[slot]) slot++;
        dl *d = slot < MOST ? calloc(1, sizeof *d) : NULL;
        if (!d) break;
        d->fd = d->dir = -1; d->c = (child){.in = -1, .out = -1};
        snprintf(d->name, sizeof d->name, "%.*s", (int)(n - 9), e->d_name);
        snprintf(d->folder, sizeof d->folder, "%s", folder); snprintf(d->place, sizeof d->place, "%s", place);
        snprintf(d->url, sizeof d->url, "%s", b); snprintf(d->tag, sizeof d->tag, "%s", f[1]);
        if (strlen(f[3]) == 64) snprintf(d->s.hint, sizeof d->s.hint, "%s", f[3]);
        d->have = st.st_size; d->whole = atoll(f[2]);
        if (listed(d)) { free(d); continue; }
        L[slot] = d;
        set(d, PAUSED, "");
    }
    closedir(dir);
}
/* the host needs the storage for itself: nothing of it stays open, what is unfinished can go on later */
void down_release(void) {
    for (int i = 0; i < MOST; i++) {
        dl *d = L[i];
        if (!d || d->st == DONE) continue;
        child_end(&d->c);
        if (d->fd >= 0) fsync(d->fd);
        let_go(d);
        if (d->st != ASKED && d->st != STOPPED) set(d, PAUSED, "");
    }
    down_back();
    *folder = 0;
    say("released", "");
}
/* on another screen of the host: all goes on, only nothing is drawn */
void down_hide(bool h) {
    hidden = h; dirty = true;
    if (!h && again_wanted) { again_wanted = false; down_offer(again_url, again_name, again_size, &again_sums); *asked_place = 0; }   /* also when the folder stayed as it was */
}

/* ---- the screens ---- */
static void line_of(dl *d, char *b, size_t room) {
    char x[32], y[32], t[48] = "";
    long long left = d->speed > 1000 && d->whole > d->have ? (long long)((double)(d->whole - d->have) / d->speed) : -1;
    int pc = d->whole > 0 ? (int)(d->have * 100 / d->whole) : 0;
    if (left >= 0) { if (left < 60) snprintf(t, sizeof t, ", %lld s left", left); else if (left < 5400) snprintf(t, sizeof t, ", %lld min left", (left + 30) / 60); else snprintf(t, sizeof t, ", %lld h left", (left + 1800) / 3600); }
    size_of(d->have, x, sizeof x); size_of(d->whole, y, sizeof y);
    if (d->st == WAITS) snprintf(b, room, "waits for the others");
    else if (d->st == RUNS && d->whole >= 0) snprintf(b, room, "%s of %s, %.1f MB/s%s", x, y, d->speed / 1e6, t);
    else if (d->st == RUNS) snprintf(b, room, "%s, %.1f MB/s", x, d->speed / 1e6);
    else if (d->st == AGAIN) { long long s = (d->next - ms() + 999) / 1000; snprintf(b, room, "%s. Goes on in %lld s", d->why, s > 0 ? s : 0); }
    else if (d->st == PAUSED && d->whole >= 0) snprintf(b, room, "paused at %s of %s", x, y);
    else if (d->st == PAUSED) snprintf(b, room, "paused at %s", x);
    else if (d->st == STOPPED) snprintf(b, room, "stopped: %s", d->why);
    else if (d->st == CHECKS) snprintf(b, room, "is being checked, %d %%", pc);
    else if (d->st == LOOKS) snprintf(b, room, "looks for its checksum");
    else snprintf(b, room, "%s, saved in %s", y, *d->place ? d->place : d->folder);
}
static void close_sheet(void) { if (sheet) { lv_obj_delete(sheet); sheet = NULL; } }
static void close_list(void) { if (list) { lv_obj_delete(list); list = NULL; } for (int i = 0; i < MOST; i++) if (L[i]) L[i]->line = L[i]->bar = NULL; }
static lv_obj_t *button(lv_obj_t *p, const char *s, bool first, int x, int y, int w, lv_event_cb_t cb, void *arg) {
    lv_obj_t *b = box(p, first ? TH.accent : TH.raised, R_TILE, x, y, w, 80);
    lv_obj_center(text(b, s, F_ROW, first ? th_on(TH.accent) : TH.text));
    tapped(b, cb, arg);
    return b;
}
static lv_obj_t *lines(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t c, int w, int *y) {   /* as high as it needs */
    lv_point_t z;
    lv_obj_t *l = text(p, s, f, c);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, w); lv_obj_set_pos(l, 32, *y);
    lv_text_get_size(&z, s, f, 0, 0, w, LV_TEXT_FLAG_NONE);
    *y += z.y;
    return l;
}
static lv_obj_t *thin_bar(lv_obj_t *p, int x, int y, int w) {
    lv_obj_t *b = lv_bar_create(p);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y); lv_obj_set_size(b, w, 8);
    lv_bar_set_range(b, 0, 1000);
    for (int i = 0; i < 2; i++) {
        lv_part_t part = i ? LV_PART_INDICATOR : LV_PART_MAIN;
        lv_obj_set_style_radius(b, 4, part); lv_obj_set_style_bg_opa(b, LV_OPA_COVER, part);
        lv_obj_set_style_bg_color(b, lv_color_hex(i ? TH.accent : TH.hair), part);
    }
    return b;
}
static void keep_not(void) { if (tick) { tick = NULL; say("keep", "0"); } }
static void on_tick(lv_event_t *e) { (void)e; keep_it = !keep_it; lv_obj_set_hidden(tick, !keep_it); }
static void on_no(lv_event_t *e) { (void)e; if (offer) drop(offer); close_sheet(); keep_not(); }
static void on_yes(lv_event_t *e) {
    (void)e;
    if (ms() - asked < 500) return;  /* a finger that was meant for the page */
    if (offer) { take_folder(offer); set(offer, WAITS, ""); }
    offer = NULL; close_sheet();
    if (tick) { tick = NULL; say("keep", keep_it ? "1" : "0"); }
}
static void on_pause(lv_event_t *e) { dl *d = lv_event_get_user_data(e); child_end(&d->c); set(d, PAUSED, ""); }
static void on_go(lv_event_t *e) { dl *d = lv_event_get_user_data(e); d->tries = 0; set(d, WAITS, ""); }
static void on_cancel(lv_event_t *e) { dl *d = lv_event_get_user_data(e); child_end(&d->c); if (take_folder(d)) forget(d, true); drop(d); }
static void on_clear(lv_event_t *e) { drop(lv_event_get_user_data(e)); }
static void on_where(lv_event_t *e) { (void)e; say("where", "0"); }   /* the host shows its folders: this program does not see them */
static void show_list(void) {
    int32_t was = list ? lv_obj_get_scroll_y(lv_obj_get_child(list, 1)) : 0;
    close_list();
    list = box(lv_screen_active(), TH.bg, 0, 0, 0, W, H - NAV);
    lv_obj_set_clickable(list, true);
    lv_obj_set_pos(text(list, "downloads", F_HEAD, TH.text), PAD, 12 + (76 - F_HEAD->line_height) / 2);
    lv_obj_t *in = box(list, TH.bg, 0, 0, HEAD_H, W, H - NAV - HEAD_H);
    lv_obj_set_scrollable(in, true); lv_obj_set_scroll_dir(in, LV_DIR_VER);
    int y = 0, w = W - 2 * PAD;
    if (*folder) {
        lv_obj_t *c = box(in, TH.card, R_CARD, PAD, 0, w, 100);
        lv_obj_set_style_border_width(c, 2, 0); lv_obj_set_style_border_color(c, lv_color_hex(TH.edge), 0);
        int at = 24, room = w - 64 - (*place ? 190 : 0);
        lines(c, "new files go into", F_SMALL, TH.muted, room, &at); at += 4;
        lines(c, *place ? place : folder, F_ROW, TH.text, room, &at); at += 24;
        if (at < 128) at = 128;
        if (*place) button(c, "change", false, w - 32 - 170, (at - 80) / 2, 170, on_where, NULL);
        lv_obj_set_height(c, at);
        y = at + 16;
    }
    const int top = y;
    for (int i = MOST - 1; i >= 0; i--) {
        dl *d = L[i];
        if (!d || d->st == ASKED) continue;
        lv_obj_t *c = box(in, TH.card, R_CARD, PAD, y, w, 100);
        lv_obj_set_style_border_width(c, 2, 0); lv_obj_set_style_border_color(c, lv_color_hex(TH.edge), 0);
        char s[400];
        int at = 26, half = (w - 64 - 16) / 2;
        lines(c, d->name, F_ROW, TH.text, w - 64, &at); at += 10;
        line_of(d, s, sizeof s);
        d->line = lines(c, s, F_SMALL, d->st == STOPPED ? th_ink(TH.danger) : TH.muted, w - 64, &at); at += 14;
        if (d->st != DONE) { d->bar = thin_bar(c, 32, at, w - 64); at += 8 + 22; }
        if (d->st == DONE) {
            if (d->verdict == RIGHT) { snprintf(s, sizeof s, "Its checksum is right: the same as %s.", d->note); lines(c, s, F_SMALL, th_ink(TH.ok), w - 64, &at); }
            else if (d->verdict == WRONG) { snprintf(s, sizeof s, "Its checksum is wrong: not the same as %s. Do not use this file.", d->note); lines(c, s, F_SMALL, th_ink(TH.danger), w - 64, &at); }
            else { lines(c, "The site names no checksum to compare it with. SHA-256 of the file:", F_SMALL, TH.muted, w - 64, &at); at += 6; lines(c, d->sum, F_SMALL, TH.text, w - 64, &at); }
            at += 20;
        }
        if (d->st == DONE) button(c, "clear from the list", false, 32, at, w - 64, on_clear, d);
        else if (d->st == CHECKS || d->st == LOOKS) at -= 80;
        else {
            bool on = d->st == RUNS || d->st == AGAIN || d->st == WAITS;
            button(c, on ? "pause" : "go on", !on, 32, at, half, on ? on_pause : on_go, d);
            button(c, "cancel", false, 32 + half + 16, at, half, on_cancel, d);
        }
        at += 80 + 28;
        lv_obj_set_height(c, at);
        y += at + 16;
    }
    if (y == top) lv_obj_set_pos(text(in, *folder ? "no downloads yet" : "no storage is there for downloads", F_ROW, TH.muted), PAD + 4, y + 14);
    lv_obj_update_layout(in);
    lv_obj_scroll_to_y(in, was, LV_ANIM_OFF);
}
static void on_strip(lv_event_t *e) { (void)e; show_list(); }
void down_list(void) { if (!sheet) show_list(); }
static void numbers(void) {   /* the parts of the screens that move, and the same for the host */
    dl *top = NULL;
    int n = 0, busy = 0, go = 0;
    char s[400];
    static char told[400];
    for (int i = 0; i < MOST; i++) {
        dl *d = L[i];
        if (!d || d->st == ASKED) continue;
        n++;
        if (d->st != DONE) busy++;
        if (d->st != DONE && d->st != PAUSED && d->st != STOPPED) go++;
        if (!top || (top->st == DONE && d->st != DONE) || (d->st == RUNS && top->st != RUNS)) top = d;
        if (d->line && d->st != DONE) { line_of(d, s, sizeof s); lv_label_set_text(d->line, s); }
        if (d->bar) lv_bar_set_value(d->bar, d->whole > 0 ? (int32_t)(d->have * 1000 / d->whole) : 0, LV_ANIM_OFF);
    }
    if (go) snprintf(s, sizeof s, "%d %d %s", go, top->whole > 0 ? (int)(top->have * 100 / top->whole) : -1, top->name); else snprintf(s, sizeof s, "0");
    if (strcmp(s, told) && (go || *told)) { snprintf(told, sizeof told, "%s", s); say("loads", s); }
    if (hidden) return;
    if (!n) { if (strip) { lv_obj_delete(strip); strip = NULL; page_height(0); } return; }
    if (!strip) {
        strip = box(lv_screen_active(), TH.card, R_TILE, PAD, H - BELOW - 10 - STRIP + 6, W - 2 * PAD, STRIP - 8);
        lv_obj_set_style_border_width(strip, 2, 0); lv_obj_set_style_border_color(strip, lv_color_hex(TH.edge), 0);
        strip_l = text(strip, "", F_SMALL, TH.text); lv_obj_set_pos(strip_l, 26, 16);
        lv_label_set_long_mode(strip_l, LV_LABEL_LONG_MODE_DOTS); lv_obj_set_size(strip_l, W - 2 * PAD - 52 - 210, F_SMALL->line_height);
        strip_r = text(strip, "", F_SMALL, TH.muted);
        strip_bar = thin_bar(strip, 26, STRIP - 8 - 20, W - 2 * PAD - 56);
        tapped(strip, on_strip, NULL);
        page_height(STRIP);
        if (list) lv_obj_move_foreground(list);
        if (sheet) lv_obj_move_foreground(sheet);
    }
    if (busy > 1) snprintf(s, sizeof s, "%d downloads", busy); else snprintf(s, sizeof s, "%s", top->name);
    lv_label_set_text(strip_l, s);
    int pc = top->whole > 0 ? (int)(top->have * 100 / top->whole) : 0;
    if (top->st == RUNS) snprintf(s, sizeof s, "%d %%, %.1f MB/s", pc, top->speed / 1e6);
    else snprintf(s, sizeof s, "%s", top->st == DONE ? top->verdict == RIGHT ? "checksum right" : top->verdict == WRONG ? "checksum wrong" : "saved" : top->st == STOPPED ? "stopped" : top->st == PAUSED ? "paused" : top->st == CHECKS || top->st == LOOKS ? "is checked" : "waits");
    lv_label_set_text(strip_r, s);
    lv_obj_set_style_text_color(strip_r, lv_color_hex(top->st == STOPPED || top->verdict == WRONG ? th_ink(TH.danger) : top->verdict == RIGHT ? th_ink(TH.ok) : TH.muted), 0);
    lv_obj_align(strip_r, LV_ALIGN_TOP_RIGHT, -26, 16);
    lv_bar_set_value(strip_bar, top->st == DONE ? 1000 : pc * 10, LV_ANIM_OFF);
}
/* asked while the question is open: the host shows its folders, then it is asked again */
static void on_other(lv_event_t *e) { (void)e; if (ms() - asked < 500) return; again_wanted = offer != NULL; tick = NULL; if (offer) { if (!*asked_place) snprintf(asked_place, sizeof asked_place, "%s", place); snprintf(again_url, sizeof again_url, "%s", offer->url); again_size = offer->whole; again_sums = offer->s; snprintf(again_name, sizeof again_name, "filename=\"%s\"", offer->name); drop(offer); } close_sheet(); say("where", "1"); }
void down_offer(const char *url, const char *cd, long long size, const sums *k) {
    char s[1500], a[32], b[32];
    int slot = -1, y = 32, w = W - 2 * PAD - 64;
    for (int i = 0; i < MOST; i++) if (L[i] && L[i]->st != DONE && L[i]->st != ASKED && !strcmp(L[i]->url, url) && !strcmp(L[i]->folder, folder)) {   /* that one is on its way already */
        if (*k->hint) L[i]->s = *k;
        if (!sheet) show_list();
        return;
    }
    if (sheet) return;               /* one question at a time: a page cannot put another file under the finger */
    close_list();
    for (int i = 0; i < MOST; i++) if (!L[i]) { slot = i; break; }
    if (slot < 0) for (int i = 0; i < MOST; i++) if (L[i]->st == DONE) { drop(L[i]); slot = i; break; }
    dl *d = slot < 0 ? NULL : calloc(1, sizeof *d);
    if (!d) return;
    L[slot] = offer = d;
    d->st = ASKED; d->fd = d->dir = -1; d->c = (child){.in = -1, .out = -1}; d->whole = size; d->s = *k;
    snprintf(d->url, sizeof d->url, "%s", url);
    snprintf(d->folder, sizeof d->folder, "%s", folder); snprintf(d->place, sizeof d->place, "%s", place);
    if (!take_folder(d)) { drop(d); return; }
    find_name(d, cd); free_name(d);
    bool fat = false;
    long long left = room_left(d, &fat), need = size < 0 ? -1 : size - d->have;

    sheet = box(lv_screen_active(), 0x000000, 0, 0, 0, W, H);
    lv_obj_set_style_bg_opa(sheet, LV_OPA_60, 0);
    lv_obj_set_clickable(sheet, true);
    lv_obj_t *c = box(sheet, TH.card, R_CARD, PAD, 0, W - 2 * PAD, 100);
    lv_obj_set_style_border_width(c, 2, 0); lv_obj_set_style_border_color(c, lv_color_hex(TH.edge), 0);
    lines(c, d->name, F_BIG, TH.text, w, &y); y += 14;
    snprintf(s, sizeof s, "%s from %.*s", size_of(size, a, sizeof a), (int)strcspn(host_of(url), "/?#"), host_of(url));
    lines(c, s, F_SMALL, TH.muted, w, &y); y += 6;
    snprintf(s, sizeof s, "into %s, %s free", *place ? place : folder, size_of(left, b, sizeof b));
    lines(c, s, F_SMALL, TH.muted, w, &y); y += 6;
    if (d->have) { snprintf(s, sizeof s, "%s of it are here already.", size_of(d->have, a, sizeof a)); lines(c, s, F_SMALL, TH.text, w, &y); y += 6; }
    if (*place) { y += 8; button(c, "another folder", false, 32, y, w, on_other, NULL); y += 80 + 10; }
    if (*asked_place && strcmp(asked_place, place)) {   /* it was changed for this file */
        lv_obj_t *r = box(c, TH.card, 0, 32, y, w, 64), *b = box(r, TH.card, 10, 0, 10, 44, 44);
        lv_obj_set_style_border_width(b, 3, 0); lv_obj_set_style_border_color(b, lv_color_hex(TH.muted), 0);
        tick = text(b, LV_SYMBOL_OK, F_ROW, th_ink(TH.accent)); lv_obj_center(tick);
        keep_it = true;
        lv_obj_align(text(r, "remember this folder", F_ROW, TH.text), LV_ALIGN_LEFT_MID, 62, 0);
        tapped(r, on_tick, NULL);
        y += 64 + 10;
    }
    if (*k->hint) { lines(c, "The page names its checksum: it will be compared.", F_SMALL, TH.muted, w, &y); y += 6; }
    if (need >= 0 && left >= 0 && need > left) { lines(c, "There is not enough room for it.", F_SMALL, th_ink(TH.warn), w, &y); y += 6; }
    if (fat && size > 0xffffffffLL) { lines(c, "This storage is FAT32: it cannot hold a file of 4 GB or more.", F_SMALL, th_ink(TH.warn), w, &y); y += 6; }
    if (!strncmp(url, "http://", 7) && !*k->hint) { lines(c, "The connection is not secure: somebody on the way could change the file.", F_SMALL, th_ink(TH.warn), w, &y); y += 6; }
    y += 20;
    int half = (w - 16) / 2;
    button(c, "not now", false, 32, y, half, on_no, NULL);
    button(c, d->have ? "go on" : "download", true, 32 + half + 16, y, half, on_yes, NULL);
    y += 80 + 32;
    lv_obj_set_height(c, y);
    lv_obj_set_y(c, H - y - PAD);
    asked = ms();
    say("offer", d->name);
}
void down_place(const char *w) { snprintf(place, sizeof place, "%s", w); dirty = true; }
bool down_back(void) {
    if (sheet) { if (offer) drop(offer); close_sheet(); keep_not(); return true; }
    if (list) { close_list(); return true; }
    return false;
}
void down_poll(void) {
    static int64_t drawn;
    int runs = 0;
    int64_t t = ms();
    for (int i = 0; i < MOST; i++) {
        dl *d = L[i];
        if (!d) continue;
        if (d->c.pid) { push(&d->c); words_of(d); }
        if (d->st == AGAIN && t >= d->next) d->st = WAITS;
        if (d->st == LOOKS && t >= d->next) { child_end(&d->c); look(d); }
        if (d->st == RUNS || d->st == CHECKS) runs++;
        if (d->st == RUNS && t - d->seen >= 1000) {
            double v = (double)(d->have - d->seen_have) * 1000 / (double)(t - d->seen);
            d->speed = d->speed > 0 ? d->speed * .6 + v * .4 : v;
            d->seen = t; d->seen_have = d->have;
        }
    }
    for (int i = 0; i < MOST && runs < AT_ONCE; i++) if (L[i] && L[i]->st == WAITS) { run(L[i]); runs++; }
    if ((dirty && !hidden) || t - drawn >= 500) {
        bool any = strip != NULL;
        for (int i = 0; i < MOST; i++) any |= L[i] && L[i]->st != ASKED;
        if (dirty && list && !hidden) { show_list(); }
        if (!hidden) dirty = false;
        drawn = t;
        if (any) numbers();
    }
}
void down_end(void) { for (int i = 0; i < MOST; i++) if (L[i]) { child_end(&L[i]->c); if (L[i]->fd >= 0) { fsync(L[i]->fd); close(L[i]->fd); } } }
