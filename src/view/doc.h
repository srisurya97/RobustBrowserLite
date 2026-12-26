/* doc.h: a page's records read once and laid out for a width. */
#ifndef RBL_DOC_H
#define RBL_DOC_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lvgl.h"
#include "../format.h"

typedef struct { const rbl_rec *r; const char *s; } item;                 /* a record in the page's own memory */
typedef struct { const char *s; uint32_t len; int32_t x, y, w; const lv_font_t *font; uint8_t style; uint32_t link; bool head; } run;
typedef struct { int32_t x, y, w, h; const rbl_rec *r; const char *s; } thing;   /* a button, tick box or field */
typedef struct { int32_t x, y, w, h; const char *s; uint32_t len, link; } image;
typedef struct { int32_t y, h; } card;                                   /* behind a table or code, as RobustBoot's lists */
typedef struct { int32_t y, h; uint32_t item; } bar;                      /* a fold's line, tapped to open it */
typedef struct {
    char *mem; size_t len;
    item *it; uint32_t nit;
    run *runs; uint32_t nrun, crun;
    bar *bars; uint32_t nbar, cbar;
    thing *things; uint32_t nthing, cthing;
    image *pics; uint32_t npic, cpic;
    card *cards; uint32_t ncard, ccard;
    int32_t *lines; uint32_t nline, cline;                                /* y of thin lines */
    bool *open;                                                           /* per item: this fold is open */
    const char *title; uint32_t title_len;
    int32_t width, height;
} doc;

bool doc_read(doc *d, char *mem, size_t len);   /* takes mem over */
void doc_layout(doc *d, int32_t width);
void doc_keep(doc *d, const doc *old);          /* the same folds stay open in the page's newer state */
void doc_free(doc *d);
const thing *doc_field(const doc *d, uint32_t id);
const item *doc_link(const doc *d, uint32_t item);        /* a run's link */
int32_t doc_anchor(const doc *d, const char *id);         /* its y, -1: not there */
void doc_hash(const doc *d, uint32_t link, char out[65]); /* the SHA-256 that stands beside a link, or nothing */
int doc_hashes(const doc *d, char (*out)[65], int max);   /* all of them */
#endif
