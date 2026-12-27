/* format.h: what the three programs say to each other (docs/ARCHITECTURE.md). Everything is a record: a 16 byte head and len bytes
 * after it. No program trusts another one's: lengths are checked, unknown types skipped. */
#ifndef RBL_FORMAT_H
#define RBL_FORMAT_H
#include <stdint.h>

typedef struct { uint8_t type, a; uint16_t b; uint32_t id, len, zero; } rbl_rec;   /* little endian, as arm64 is */

/* ---- a document, page to view: R_TITLE ... R_END; a page that changes sends a new one ---- */
enum { R_END, R_TITLE, R_BLOCK, R_TEXT, R_LINK, R_LINK_END, R_ANCHOR, R_FOLD, R_FOLD_END, R_BUTTON, R_CHECK, R_FIELD, R_IMAGE, R_DOC_LAST = 31,
/* page to view, any time */
    M_FETCH = 32,  /* id; "METHOD\naddress\nName: value\n...\n\nbody" */
    M_GO,          /* the page wants to go: as M_FETCH */
    M_BUSY,        /* a: 1 it still loads, 0 done */
    M_URL = 35,    /* its script changed the address; a: 1 a new step, 0 in place */
/* rbl-page --pictures, to view: id; width and height (16 bit each), then their pixels (RGB565); empty: it cannot be shown */
    M_PIXELS,
/* view to page */
    M_OPEN = 40,   /* "address\nhtml" */
    M_REPLY,       /* id; as M_GOT */
    M_TAP,         /* id of a link, button or tick box */
    M_TYPE,        /* id of a field; what was typed */
    M_PICTURE,     /* to --pictures: id; "css width or 0, widest, highest, colour under it\n" and the file's bytes */
/* view to net, net to view */
    M_GET = 50,    /* id; a: 1 a script asked for it; as M_FETCH */
    M_GOT = 51,    /* id; "status\naddress\ntype\nsize\nerror\nname: value\n...\n\nbody"; what is not known: "-" */
/* rbl-net with one file to write (--save) or to read (--sum), to view; numbers as words */
    M_SAVE_HEAD = 60, /* "status\naddress\nwhole size or -1\nstarts at\nvalidator" */
    M_SAVE_AT,     /* bytes that are in the file */
    M_SAVE_END,    /* "-", or what went wrong */
    M_SUM };       /* SHA-256 of the file */
/* R_BLOCK: a = kind, b = heading level or list depth, id = number in an ordered list (0: a dot, -1: more of the same item) */
enum { B_PARA, B_HEAD, B_ITEM, B_PRE, B_QUOTE, B_ROW, B_LINE };
/* R_TEXT: a = style bits.  R_LINK: id, address (none: only its script knows), b = 1 its script wants to see the tap, a = 1 plain colour
 * R_BUTTON: id, words, a = 1 off, 2 the form's main one.  R_CHECK: id, a = 1 ticked, 2 a ring (one of several)
 * R_FIELD: id, a = 0 text, 1 password, 2 several lines, "name\nvalue"
 * R_IMAGE: "css width height\naddress\nwords instead"; 0: not said */
enum { S_BOLD = 1, S_CODE = 2, S_MUTED = 4 };

#define RBL_MAX_RECS 200000u
#define RBL_MAX_DOC (8u << 20)
#define RBL_MAX_GET (1u << 20)      /* a request with what a form sends */
#define RBL_MAX_GOT ((8u << 20) + 65536u)
#endif
