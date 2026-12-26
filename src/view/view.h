/* view.h: what the files of rbl-view share */
#ifndef RBL_VIEW_H
#define RBL_VIEW_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include "lvgl.h"
#include "../format.h"

#define URL_MAX_LEN 4096
extern int PAD, TOP, NAV;       /* the edges, the row at the top, the bar at the bottom: as RobustBoot's screens, or none of them inside a frame (--framed) */
#define HEAD_H 88               /* a heading's row */
#define ADDR 88                 /* the address line, at the bottom, in the thumb's reach */
#define BELOW (NAV + ADDR + (NAV ? 0 : 6))      /* what stands under the page */

/* child.c: records in, records out */
typedef struct { pid_t pid; int in, out; char *q; size_t nq, sent, cq; char *got; size_t ngot, cap; } child;
extern char app_dir[512];                         /* where the programs are */
void child_start(child *c, const char *name, char *const args[], int file);   /* file: becomes its descriptor 3, or -1 */
void child_end(child *c);
void push(child *c);
bool pull(child *c);                              /* reads what is there; false: the program has ended */
void tell2(child *c, uint8_t type, uint8_t a, uint32_t id, const char *s, size_t len, const char *s2, size_t len2);
void tell_to(child *c, uint8_t type, uint8_t a, uint32_t id, const char *s, size_t len);

/* main.c */
extern int W, H;
extern char ca[512];
extern bool own_ports;
void say(const char *word, const char *s);        /* a line to the host */
const char *host_of(const char *url);
lv_obj_t *text(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t c);
lv_obj_t *box(lv_obj_t *p, uint32_t bg, int radius, int x, int y, int w, int h);
void tapped(lv_obj_t *o, lv_event_cb_t cb, void *arg);
void page_height(int less);                       /* so much of the page's height is taken */

/* pic.c; s, len: an R_IMAGE's text */
#define PIC_ID 0x80000000u                        /* requests for pictures, beside the page's own */
void pic_ground(uint32_t colour);
void pic_clear(void);
bool pic_size(const char *s, uint32_t len, int32_t column, int32_t *w, int32_t *h);
const lv_image_dsc_t *pic_pixels(const char *s, uint32_t len);
void pic_got(uint32_t id, const char *s, uint32_t len);
void pic_far(const char *s, uint32_t len, int32_t far);
void pic_fresh(void);
void pic_poll(child *net);
void pic_changed(void);                           /* main.c: sizes or pixels came */

/* down.c */
#define HASHES 64
typedef struct { char hint[65], page[HASHES][65]; int npage; } sums;   /* SHA-256 beside the link, and all others of the page */
void down_offer(const char *url, const char *disposition, long long size, const sums *s);
void down_folder(const char *path);
void down_place(const char *words);               /* what the host calls that folder */
bool down_back(void);                             /* closes what is open; false: nothing was */
void down_poll(void);
void down_release(void);
void down_hide(bool hidden);
void down_end(void);
bool down_works(void);
void down_list(void);                             /* the screen with all of them */
void down_look(bool white, uint32_t accent);      /* theme.h keeps its colours per file */
#endif
