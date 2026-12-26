/* format.h: what the page part hands to the view part (docs/DESIGN.md, "The document"). A page is a list of records:
 * a 16 byte head and len bytes of UTF-8 without an end sign. The view trusts nothing in it: unknown types are skipped,
 * lengths are checked, a page over the limits ends there. */
#ifndef RBL_FORMAT_H
#define RBL_FORMAT_H
#include <stdint.h>

typedef struct { uint8_t type, a; uint16_t b; uint32_t id, len, zero; } rbl_rec;   /* little endian, as arm64 is */

enum { R_END, R_TITLE, R_BLOCK, R_TEXT, R_LINK, R_LINK_END, R_ANCHOR, R_FOLD, R_FOLD_END };
/* R_BLOCK: a = kind, b = heading level or list depth, id = number in an ordered list (0: a dot) */
enum { B_PARA, B_HEAD, B_ITEM, B_PRE, B_QUOTE, B_ROW, B_LINE };
/* R_TEXT: a = style bits */
enum { S_BOLD = 1, S_CODE = 2, S_MUTED = 4 };

#define RBL_MAX_RECS 200000u
#define RBL_MAX_DOC (8u << 20)
#endif
