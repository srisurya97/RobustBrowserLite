#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "doc.h"
#include "theme.h"
#include "view.h"

LV_FONT_DECLARE(rb_font_light_46) LV_FONT_DECLARE(rb_font_reg_32) LV_FONT_DECLARE(rb_font_reg_30) LV_FONT_DECLARE(rb_font_reg_26)
LV_FONT_DECLARE(rb_font_mono_24)
#define EDGE PAD         /* free at the left and right */
extern int PAD;
#define IN 28            /* inside a card */
#define BAR_H 92

static bool grow(void *arr, uint32_t *cap, uint32_t n, size_t each) {
    if (n < *cap) return true;
    uint32_t c = *cap ? *cap * 2 : 256;
    void *m = realloc(*(void **)arr, c * each);
    if (!m) return false;
    *(void **)arr = m; *cap = c;
    return true;
}
bool doc_read(doc *d, char *mem, size_t len) {
    uint32_t cap = 0;
    memset(d, 0, sizeof *d);
    d->mem = mem; d->len = len;
    for (size_t at = 0; at + sizeof(rbl_rec) <= len && d->nit < RBL_MAX_RECS;) {
        rbl_rec r;
        memcpy(&r, mem + at, sizeof r);
        if (r.type == R_END || r.len > len - at - sizeof r) break;
        if (!grow(&d->it, &cap, d->nit, sizeof *d->it)) return false;
        /* heads lie at any address in the bytes: a copy that is aligned */
        rbl_rec *own = malloc(sizeof r);
        if (!own) return false;
        *own = r;
        d->it[d->nit].r = own; d->it[d->nit].s = mem + at + sizeof r;
        if (r.type == R_TITLE && !d->title) { d->title = mem + at + sizeof r; d->title_len = r.len; }
        d->nit++;
        at += sizeof r + r.len;
    }
    d->open = calloc(d->nit + 1, sizeof *d->open);
    return d->open != NULL;
}
void doc_free(doc *d) {
    for (uint32_t i = 0; i < d->nit; i++) free((void *)d->it[i].r);
    free(d->it); free(d->runs); free(d->bars); free(d->things); free(d->pics); free(d->cards); free(d->lines); free(d->open); free(d->mem);
    memset(d, 0, sizeof *d);
}
static bool same(const item *a, const item *b) { return a->r->type == b->r->type && a->r->len == b->r->len && !memcmp(a->s, b->s, a->r->len); }
void doc_keep(doc *d, const doc *old) {
    uint32_t k = 0;
    for (uint32_t i = 0; i < d->nit; i++) {
        if (d->it[i].r->type != R_FOLD) continue;
        for (uint32_t j = k; j < old->nit; j++) if (old->it[j].r->type == R_FOLD && same(&d->it[i], &old->it[j])) { d->open[i] = old->open[j]; k = j + 1; break; }
    }
}
const thing *doc_field(const doc *d, uint32_t id) {
    for (uint32_t i = 0; i < d->nthing; i++) if (d->things[i].r->type == R_FIELD && d->things[i].r->id == id) return &d->things[i];
    return NULL;
}
/* ---- UTF-8, checked: a broken byte counts as one sign ---- */
static uint32_t next(const char *s, uint32_t len, uint32_t *i) {
    const uint8_t *u = (const uint8_t *)s + *i;
    uint32_t left = len - *i, n = *u < 0x80 ? 1 : *u >> 5 == 6 ? 2 : *u >> 4 == 14 ? 3 : *u >> 3 == 30 ? 4 : 1, c = *u;
    if (n > left) n = 1;
    for (uint32_t k = 1; k < n; k++) if ((u[k] & 0xc0) != 0x80) n = 1;
    if (n == 2) c = (u[0] & 31u) << 6 | (u[1] & 63u);
    else if (n == 3) c = (u[0] & 15u) << 12 | (u[1] & 63u) << 6 | (u[2] & 63u);
    else if (n == 4) c = (u[0] & 7u) << 18 | (u[1] & 63u) << 12 | (u[2] & 63u) << 6 | (u[3] & 63u);
    *i += n;
    return c;
}
/* ---- layout ---- */
typedef struct { doc *d; int32_t x, y, left, right, lh; uint32_t first, thing1, pic1; int32_t tall; bool any; } pen;

static void line_end(pen *p, int32_t lh) {   /* runs of one line stand on one base line */
    doc *d = p->d;
    int32_t base = 0, in = p->tall > lh ? (p->tall - lh) / 2 : 0;   /* words stand in the middle beside a button */
    if (p->tall > lh) lh = p->tall;
    for (uint32_t i = p->first; i < d->nrun; i++) {
        int32_t up = d->runs[i].font->line_height - d->runs[i].font->base_line;
        if (up > base) base = up;
    }
    for (uint32_t i = p->first; i < d->nrun; i++) d->runs[i].y = p->y + in + base - (d->runs[i].font->line_height - d->runs[i].font->base_line);
    for (uint32_t i = p->thing1; i < d->nthing; i++) d->things[i].y = p->y + (lh - d->things[i].h) / 2;
    for (uint32_t i = p->pic1; i < d->npic; i++) d->pics[i].y = p->y + (lh - d->pics[i].h) / 2;
    p->thing1 = d->nthing; p->pic1 = d->npic; p->tall = 0;
    p->y += lh; p->x = p->left; p->first = d->nrun; p->any = false;
}
static void put(pen *p, const char *s, uint32_t len, int32_t w, const lv_font_t *f, uint8_t style, uint32_t link, bool head) {
    doc *d = p->d;
    run *l = d->nrun > p->first ? &d->runs[d->nrun - 1] : NULL;
    if (l && l->s + l->len == s && l->font == f && l->style == style && l->link == link) { l->len += len; l->w += w; }
    else if (grow(&d->runs, &d->crun, d->nrun, sizeof *d->runs))
        d->runs[d->nrun++] = (run){s, len, p->x, p->y, w, f, style, link, head};
    p->x += w; p->any = true;
}
static void words(pen *p, const char *s, uint32_t len, const lv_font_t *f, uint8_t style, uint32_t link, bool head, bool pre) {
    for (uint32_t i = 0; i < len;) {
        uint32_t from = i, c = 0, k = i;
        int32_t w = 0;
        if (s[i] == '\n') { line_end(p, p->lh); i++; continue; }
        if (s[i] == ' ') {
            w = lv_font_get_glyph_width(f, ' ', 0);
            if (p->any || pre) put(p, s + i, 1, w, f, style, link, head);
            i++;
            continue;
        }
        while (k < len && s[k] != ' ' && s[k] != '\n') { c = next(s, len, &k); w += lv_font_get_glyph_width(f, c, 0); }
        if (p->x + w > p->right && p->any && !pre) line_end(p, p->lh);
        if (p->x + w <= p->right) { put(p, s + from, k - from, w, f, style, link, head); i = k; continue; }
        while (i < k) {   /* longer than a line (addresses, checksums): broken where the line ends */
            uint32_t at = i;
            w = lv_font_get_glyph_width(f, next(s, len, &i), 0);
            if (p->x + w > p->right && p->any) line_end(p, p->lh);
            put(p, s + at, i - at, w, f, style, link, head);
        }
    }
}
void doc_layout(doc *d, int32_t width) {
    static char mark[4096][12];   /* numbers of ordered lists */
    static uint32_t marks;
    pen p = {.d = d, .y = 20, .left = EDGE, .x = EDGE, .right = width - EDGE};
    uint8_t kind = B_PARA, level = 0, last = 255;
    uint32_t link = 0;
    bool in = false, boxed = false;   /* a block with text is open; a card is */
    d->nrun = d->nbar = d->nline = d->ncard = d->nthing = d->npic = 0; d->width = width; marks = 0;
    for (uint32_t i = 0; i < d->nit; i++) {
        const rbl_rec *r = d->it[i].r;
        const char *s = d->it[i].s;
        bool ends = r->type == R_BLOCK || r->type == R_FOLD || r->type == R_FOLD_END || r->type == R_FIELD;
        if (ends && in) {
            line_end(&p, p.lh);
            last = kind; in = false; link = 0;
        }
        /* rows of a table are one card with thin lines between them, code is a card too: both end with the first other block */
        if (ends && boxed && !(r->type == R_BLOCK && r->a == last)) {
            d->cards[d->ncard - 1].h = p.y + 20 - d->cards[d->ncard - 1].y;
            p.y += 24; boxed = false;
        }
        if (r->type == R_FOLD) {
            if (grow(&d->bars, &d->cbar, d->nbar, sizeof *d->bars)) d->bars[d->nbar++] = (bar){p.y + 12, BAR_H, i};
            p.y += BAR_H + 34; last = 255;
            if (!d->open[i]) while (i + 1 < d->nit && d->it[i + 1].r->type != R_FOLD_END) i++;
        } else if (r->type == R_BLOCK) {
            kind = r->a; level = (uint8_t)(r->b > 6 ? 6 : r->b);
            if (kind == B_LINE) {
                if (grow(&d->lines, &d->cline, d->nline, sizeof *d->lines)) d->lines[d->nline++] = p.y + 20;
                p.y += 40; last = 255; continue;
            }
            in = true;
            p.lh = kind == B_HEAD ? (level < 3 ? 58 : 44) : kind == B_PRE ? 32 : 42;
            bool box = kind == B_ROW || kind == B_PRE, more = boxed;
            p.right = width - EDGE - (box ? IN : 0);
            p.left = EDGE + (box ? IN : kind == B_ITEM ? 36 * (level ? level : 1) + 4 : kind == B_QUOTE ? 32 : 0);
            if (box && !more && grow(&d->cards, &d->ccard, d->ncard, sizeof *d->cards)) {
                d->cards[d->ncard++] = (card){p.y + 20, 0}; p.y += 40; boxed = true;
            } else if (more && kind == B_ROW) {
                if (grow(&d->lines, &d->cline, d->nline, sizeof *d->lines)) d->lines[d->nline++] = p.y + 14;
                p.y += 30;
            } else p.y += box || last == 255 ? 0 : kind == B_HEAD ? 34 : kind == B_ITEM && last == B_ITEM ? (r->id == UINT32_MAX ? 2 : 10) : 18;
            p.x = p.left; p.first = d->nrun; p.thing1 = d->nthing; p.pic1 = d->npic; p.tall = 0; p.any = false;
            if (kind == B_ITEM && r->id != UINT32_MAX) {
                const char *m = "•";
                if (r->id && marks < 4096) { snprintf(mark[marks], sizeof mark[0], "%u.", (unsigned)r->id); m = mark[marks++]; }
                int32_t w = 0;
                for (uint32_t k = 0, n = (uint32_t)strlen(m); k < n;) w += lv_font_get_glyph_width(F_ROW, next(m, n, &k), 0);
                p.x = p.left - w - 12;
                if (p.x < 6) p.x = 6;
                put(&p, m, (uint32_t)strlen(m), w, F_ROW, S_MUTED, 0, false);
                p.x = p.left; p.any = false;
            }
        } else if (r->type == R_FIELD) {
            const char *nl = memchr(s, '\n', r->len);
            if (!nl) continue;
            if (grow(&d->things, &d->cthing, d->nthing, sizeof *d->things)) d->things[d->nthing++] = (thing){EDGE, p.y + 14, width - 2 * EDGE, 92, r, s};
            p.y += 14 + 92; last = B_PARA; p.thing1 = d->nthing;
        } else if ((r->type == R_BUTTON || r->type == R_CHECK) && in) {
            int32_t w = 48, h = 48;
            if (r->type == R_BUTTON) { w = 48; h = 76; for (uint32_t k = 0; k < r->len;) w += lv_font_get_glyph_width(F_ROW, next(s, r->len, &k), 0); }
            if (w > p.right - p.left) w = p.right - p.left;
            if (p.any && d->nrun > p.first && d->runs[d->nrun - 1].x + d->runs[d->nrun - 1].w == p.x) p.x += 16;   /* right after a word */
            if (p.x + w > p.right && p.any) line_end(&p, p.lh);
            if (grow(&d->things, &d->cthing, d->nthing, sizeof *d->things)) d->things[d->nthing++] = (thing){p.x, p.y, w, h, r, s};
            p.x += w + (r->type == R_BUTTON ? 12 : 8); p.any = true;
            if (h + 12 > p.tall) p.tall = h + 12;
        } else if (r->type == R_IMAGE && in) {
            int32_t w, h;
            const char *u = memchr(s, '\n', r->len), *alt = u ? memchr(u + 1, '\n', r->len - (size_t)(u + 1 - s)) : NULL;
            if (!alt++) continue;
            if (!pic_size(s, r->len, p.right - p.left, &w, &h)) { words(&p, alt, r->len - (uint32_t)(alt - s), F_SMALL, S_MUTED, link, false, false); continue; }
            if (p.x + w > p.right && p.any) line_end(&p, p.lh);
            if (grow(&d->pics, &d->cpic, d->npic, sizeof *d->pics)) d->pics[d->npic++] = (image){p.x, p.y, w, h, s, r->len, link};
            if (!w) continue;
            p.x += w + 12; p.any = true;
            if (h + 16 > p.tall) p.tall = h + 16;
        } else if (r->type == R_LINK) link = i + 1;
        else if (r->type == R_LINK_END) link = 0;
        else if (r->type == R_TEXT && in) {
            bool head = kind == B_HEAD, pre = kind == B_PRE;
            const lv_font_t *f = head ? (level < 3 ? F_HEAD : F_BIG) : r->a & S_CODE ? F_CODE : r->a & S_MUTED ? F_SMALL : F_ROW;
            words(&p, s, r->len, f, head ? (level < 3 ? 0 : S_BOLD) : r->a, link, head, pre);
        }
    }
    if (in) line_end(&p, p.lh);
    if (boxed) { d->cards[d->ncard - 1].h = p.y + 20 - d->cards[d->ncard - 1].y; p.y += 24; }
    d->height = p.y + 80;
}
const item *doc_link(const doc *d, uint32_t n) { return n && n <= d->nit && d->it[n - 1].r->type == R_LINK ? &d->it[n - 1] : NULL; }
int32_t doc_anchor(const doc *d, const char *id) {
    size_t n = strlen(id);
    for (uint32_t i = 0; i < d->nit; i++) {
        if (d->it[i].r->type != R_ANCHOR || d->it[i].r->len != n || memcmp(d->it[i].s, id, n)) continue;
        /* the first text at or after it that is laid out */
        for (uint32_t k = 0; k < d->nrun; k++) if (d->runs[k].s > d->it[i].s && d->runs[k].s < d->mem + d->len) return d->runs[k].y - 16;
        return d->height;
    }
    return -1;
}
/* ---- checksums a page names ---- */
static bool is_hex(char c) { return (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'f'); }
static uint32_t hash_at(const char *s, uint32_t n, uint32_t from, char out[65]) {   /* the next 64 hex signs that stand alone; 0: none, else where it ends */
    for (uint32_t i = from, k; i < n; i = k + 1) {
        for (k = i; k < n && is_hex(s[k]); k++) {}
        if (k - i != 64 || (i && (s[i - 1] | 32) >= 'a' && (s[i - 1] | 32) <= 'z')) continue;
        for (int j = 0; j < 64; j++) out[j] = (char)(s[i + (uint32_t)j] | (s[i + (uint32_t)j] >= 'A' ? 32 : 0));
        out[64] = 0;
        return k;
    }
    return 0;
}
void doc_hash(const doc *d, uint32_t link, char out[65]) {
    *out = 0;
    for (uint32_t i = link; i && i < d->nit; i++) {   /* until the next link, or what is no longer about this one */
        const rbl_rec *r = d->it[i].r;
        if ((r->type == R_LINK && r->len) || r->type == R_FOLD || r->type == R_FOLD_END) return;
        if (r->type == R_BLOCK && (r->a == B_HEAD || r->a == B_ROW || (r->a == B_ITEM && r->id != UINT32_MAX))) return;
        if (r->type == R_TEXT && hash_at(d->it[i].s, r->len, 0, out)) return;
    }
}
int doc_hashes(const doc *d, char (*out)[65], int max) {
    int n = 0;
    for (uint32_t i = 0; i < d->nit; i++)
        for (uint32_t at = 0; n < max && d->it[i].r->type == R_TEXT && (at = hash_at(d->it[i].s, d->it[i].r->len, at, out[n]));) n++;
    return n;
}
