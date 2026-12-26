/* picture.c: rbl-page --pictures. The bytes of a picture in, plain pixels of the size the page has room for out. Decoders are
 * where browsers were broken into most often: this program is locked like the page's own and sees nothing but pictures. */
#include <math.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>
#include <jpeglib.h>
#include <png.h>
#include <webp/decode.h>
#include "../format.h"
#include "../lock.h"

typedef struct { int hint, column, tall; uint32_t ground; } wish;      /* css width or 0; our widest and highest; the page's colour */
static jmp_buf out;
static void no(void) { longjmp(out, 1); }
static void *arena[8]; static int narena;            /* what one picture took, given back also after an error */
static void *get(size_t n, size_t of) { void *p = narena < 8 ? calloc(n, of) : NULL; if (!p) no(); return arena[narena++] = p; }

/* ---- rows in, scaled rows out: each new point is the mean of what lies under it (smaller) or between its neighbours (larger) ---- */
static struct { int sw, sh, w, h, row; float *line, *sum, kx, ky; uint8_t *px, *all; } z;
static bool size_for(const wish *q, int sw, int sh, int *w, int *h) {   /* two of our points for one of the site's */
    if (sw < 1 || sh < 1 || (!q->hint && (sw < 40 || sh < 24))) return false;      /* spacers, counters, icons */
    double k = 2.0 * (q->hint ? (double)q->hint / sw : 1.0);
    if (sw * k > q->column) k = (double)q->column / sw;
    if (sh * k > q->tall) k = (double)q->tall / sh;
    *w = (int)(sw * k + .5); *h = (int)(sh * k + .5);
    if (*w < 1) *w = 1;
    if (*h < 1) *h = 1;
    return true;
}
static void begin(int sw, int sh, int w, int h) {
    z.sw = sw; z.sh = sh; z.w = w; z.h = h; z.row = 0;
    z.px = get((size_t)w * (size_t)h, 4);
    z.kx = (float)sw / (float)w; z.ky = (float)sh / (float)h;
    if (w > sw || h > sh) z.all = get((size_t)sw * (size_t)sh, 4);
    else { z.all = NULL; z.line = get((size_t)w * 4, sizeof(float)); z.sum = get((size_t)w * 4, sizeof(float)); }
}
static uint8_t byte(float v) { return v <= 0 ? 0 : v >= 255 ? 255 : (uint8_t)(v + .5f); }
static void feed(const uint8_t *s) {                  /* a row, colours already multiplied by their opacity */
    int y = z.row++;
    if (y >= z.sh) return;
    if (z.all) { memcpy(z.all + (size_t)y * (size_t)z.sw * 4, s, (size_t)z.sw * 4); return; }
    for (int x = 0; x < z.w; x++) {
        float a = (float)x * z.kx, b = a + z.kx, t[4] = {0};
        int i = (int)a, e = (int)ceilf(b);
        if (e > z.sw) e = z.sw;
        for (; i < e; i++) {
            float f = ((float)(i + 1) < b ? (float)(i + 1) : b) - ((float)i > a ? (float)i : a);
            for (int c = 0; c < 4; c++) t[c] += f * s[i * 4 + c];
        }
        for (int c = 0; c < 4; c++) z.line[x * 4 + c] = t[c] / z.kx;
    }
    for (int d = (int)((float)y / z.ky); d < z.h && (float)d * z.ky < (float)(y + 1); d++) {
        float a = (float)d * z.ky, b = a + z.ky, f = ((float)(y + 1) < b ? (float)(y + 1) : b) - ((float)y > a ? (float)y : a);
        if (f > 0) for (int i = 0; i < z.w * 4; i++) z.sum[i] += f * z.line[i];
        if (b <= (float)(y + 1) + .001f || y == z.sh - 1) {
            uint8_t *o = z.px + (size_t)d * (size_t)z.w * 4;
            for (int i = 0; i < z.w * 4; i++) o[i] = byte(z.sum[i] / z.ky);
            memset(z.sum, 0, (size_t)z.w * 4 * sizeof(float));
        }
    }
}
static void larger(void) {
    for (int y = 0; y < z.h; y++) {
        float v = ((float)y + .5f) * z.ky - .5f; if (v < 0) v = 0;
        int y0 = (int)v, y1 = y0 + 1 < z.sh ? y0 + 1 : y0; float fy = v - (float)y0;
        for (int x = 0; x < z.w; x++) {
            float u = ((float)x + .5f) * z.kx - .5f; if (u < 0) u = 0;
            int x0 = (int)u, x1 = x0 + 1 < z.sw ? x0 + 1 : x0; float fx = u - (float)x0;
            if (y0 >= z.sh) y0 = y1 = z.sh - 1;
            if (x0 >= z.sw) x0 = x1 = z.sw - 1;
#define AT(X, Y) (float)z.all[((size_t)(Y) * (size_t)z.sw + (size_t)(X)) * 4 + (size_t)c]
            for (int c = 0; c < 4; c++) z.px[((size_t)y * (size_t)z.w + (size_t)x) * 4 + (size_t)c] = byte((AT(x0, y0) * (1 - fx) + AT(x1, y0) * fx) * (1 - fy) + (AT(x0, y1) * (1 - fx) + AT(x1, y1) * fx) * fy);
        }
    }
}
static void times_alpha(uint8_t *s, int n) { for (int i = 0; i < n; i++, s += 4) if (s[3] != 255) for (int c = 0; c < 3; c++) s[c] = (uint8_t)((s[c] * s[3] + 127) / 255); }

/* ---- the three kinds ---- */
static void j_no(j_common_ptr c) { (void)c; no(); }
static void j_quiet(j_common_ptr c, int level) { (void)c; (void)level; }
static struct jpeg_decompress_struct jd; static bool jd_open;
static void jpeg(const uint8_t *b, size_t n, const wish *q) {
    static struct jpeg_error_mgr e;
    int w, h;
    jd.err = jpeg_std_error(&e); e.error_exit = j_no; e.emit_message = j_quiet;
    jpeg_create_decompress(&jd); jd_open = true;
    jd.mem->max_memory_to_use = 64 << 20;
    jpeg_mem_src(&jd, b, (unsigned long)n);
    jpeg_read_header(&jd, TRUE);
    if (jd.image_width > 20000 || jd.image_height > 20000 || !size_for(q, (int)jd.image_width, (int)jd.image_height, &w, &h)) no();
    if (jd.progressive_mode && (uint64_t)jd.image_width * jd.image_height > 40000000) no();     /* these are held whole */
    jd.out_color_space = JCS_EXT_RGBA; jd.dct_method = JDCT_ISLOW;
    jd.scale_num = 8; jd.scale_denom = 8;
    for (unsigned k = 1; k < 8; k *= 2) if ((int)jd.image_width * (int)k / 8 >= w && (int)jd.image_height * (int)k / 8 >= h) { jd.scale_num = k; break; }   /* most of the work is not done at all */
    jpeg_start_decompress(&jd);
    begin((int)jd.output_width, (int)jd.output_height, w, h);
    uint8_t *row = get(jd.output_width, 4);
    while (jd.output_scanline < jd.output_height) { JSAMPROW r = row; if (jpeg_read_scanlines(&jd, &r, 1) != 1) no(); feed(row); }
}
static struct { const uint8_t *b; size_t n, at; } pin;
static void p_read(png_structp p, png_bytep to, png_size_t n) { (void)p; if (n > pin.n - pin.at) no(); memcpy(to, pin.b + pin.at, n); pin.at += n; }
static void p_no(png_structp p, png_const_charp m) { (void)p; (void)m; no(); }
static void p_quiet(png_structp p, png_const_charp m) { (void)p; (void)m; }
static png_structp ps; static png_infop pi;
static void png(const uint8_t *b, size_t n, const wish *q) {
    int w, h;
    pin.b = b; pin.n = n; pin.at = 0;
    if (!(ps = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, p_no, p_quiet)) || !(pi = png_create_info_struct(ps))) no();
    png_set_user_limits(ps, 20000, 20000); png_set_chunk_malloc_max(ps, 4 << 20); png_set_chunk_cache_max(ps, 64);
    png_set_read_fn(ps, NULL, p_read);
    png_read_info(ps, pi);
    int sw = (int)png_get_image_width(ps, pi), sh = (int)png_get_image_height(ps, pi);
    if (!size_for(q, sw, sh, &w, &h)) no();
    png_set_expand(ps); png_set_scale_16(ps); png_set_gray_to_rgb(ps); png_set_add_alpha(ps, 255, PNG_FILLER_AFTER);
    int passes = png_set_interlace_handling(ps);
    png_read_update_info(ps, pi);
    if (png_get_rowbytes(ps, pi) != (size_t)sw * 4) no();
    begin(sw, sh, w, h);
    if (passes == 1) {
        uint8_t *row = get((size_t)sw, 4);
        for (int y = 0; y < sh; y++) { png_read_row(ps, row, NULL); times_alpha(row, sw); feed(row); }
    } else {
        if ((int64_t)sw * sh > 16000000) no();
        uint8_t *all = get((size_t)sw * (size_t)sh, 4);
        for (int k = 0; k < passes; k++) for (int y = 0; y < sh; y++) png_read_row(ps, all + (size_t)y * (size_t)sw * 4, NULL);
        for (int y = 0; y < sh; y++) { times_alpha(all + (size_t)y * (size_t)sw * 4, sw); feed(all + (size_t)y * (size_t)sw * 4); }
    }
}
static void webp(const uint8_t *b, size_t n, const wish *q) {
    WebPDecoderConfig c;
    int w, h;
    if (!WebPInitDecoderConfig(&c) || WebPGetFeatures(b, n, &c.input) != VP8_STATUS_OK || c.input.has_animation) no();
    if ((int64_t)c.input.width * c.input.height > 40000000 || !size_for(q, c.input.width, c.input.height, &w, &h)) no();
    z.w = w; z.h = h; z.all = NULL; z.px = get((size_t)w * (size_t)h, 4);
    c.options.use_scaling = 1; c.options.scaled_width = w; c.options.scaled_height = h;
    c.output.colorspace = MODE_rgbA; c.output.is_external_memory = 1;
    c.output.u.RGBA.rgba = z.px; c.output.u.RGBA.stride = w * 4; c.output.u.RGBA.size = (size_t)w * (size_t)h * 4;
    if (WebPDecode(b, n, &c) != VP8_STATUS_OK) no();
}

/* on the page's ground; what is see-through and nearly of the ground's colour (a black logo on a black page) gets the other one */
static uint32_t ground(uint32_t page) {
    double sum = 0, seen = 0, all = (double)z.w * z.h;
    for (size_t i = 0; i < (size_t)z.w * (size_t)z.h; i++) { const uint8_t *p = z.px + i * 4; seen += p[3] / 255.0; sum += .3 * p[0] + .6 * p[1] + .1 * p[2]; }
    if (seen > all * .97 || seen < 1) return page;
    double light = .3 * (page >> 16 & 255) + .6 * (page >> 8 & 255) + .1 * (page & 255), own = sum / seen;
    return fabs(own - light) < 60 ? light < 128 ? 0xe6e6e6 : 0x1c1c1e : page;
}
static void send_all(const void *p, size_t n) { for (size_t k = 0; k < n;) { ssize_t w = write(1, (const char *)p + k, n - k); if (w <= 0) _exit(0); k += (size_t)w; } }
static bool read_all(void *p, size_t n) { for (size_t k = 0; k < n;) { ssize_t r = read(0, (char *)p + k, n - k); if (r <= 0) return false; k += (size_t)r; } return true; }
extern int jsimd_can_idct_islow(void);
int pictures(void) {
    static const uint8_t DOT[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};    /* 65536 colours without steps in a sky */
    struct rlimit mem = {288u << 20, 288u << 20};
    setrlimit(RLIMIT_DATA, &mem);
    jsimd_can_idct_islow();      /* libjpeg-turbo reads /proc/cpuinfo the first time: now, not behind the lock */
    lock_page();
    for (rbl_rec r; read_all(&r, sizeof r);) {
        if (r.len > RBL_MAX_GOT) return 4;
        uint8_t *volatile m = malloc(r.len + 1ul);
        if (!m || !read_all(m, r.len)) return 4;
        m[r.len] = 0;
        volatile bool good = false;
        if (r.type == M_PICTURE && !setjmp(out)) {
            wish q;
            int at = 0;
            unsigned g;
            if (sscanf((char *)m, "%d %d %d %x%n", &q.hint, &q.column, &q.tall, &g, &at) != 4 || m[at] != '\n' || q.hint < 0 || q.column < 16 || q.tall < 16 || q.column > 4096 || q.tall > 4096) no();
            q.ground = g;
            const uint8_t *b = m + at + 1;
            size_t n = r.len - (size_t)at - 1;
            if (n > 3 && b[0] == 0xff && b[1] == 0xd8) jpeg(b, n, &q);
            else if (n > 8 && !memcmp(b, "\x89PNG\r\n\x1a\n", 8)) png(b, n, &q);
            else if (n > 12 && !memcmp(b, "RIFF", 4) && !memcmp(b + 8, "WEBP", 4)) webp(b, n, &q);
            else no();
            if (z.all) larger();
            uint32_t bg = ground(q.ground);
            uint16_t *o = get((size_t)z.w * (size_t)z.h + 2, 2);
            o[0] = (uint16_t)z.w; o[1] = (uint16_t)z.h;
            for (int y = 0; y < z.h; y++) for (int x = 0; x < z.w; x++) {
                const uint8_t *p = z.px + ((size_t)y * (size_t)z.w + (size_t)x) * 4;
                int v[3], t = DOT[(y & 3) * 4 + (x & 3)];
                for (int c = 0; c < 3; c++) { v[c] = p[c] + (int)(bg >> (16 - 8 * c) & 255) * (255 - p[3]) / 255 + (c == 1 ? t / 4 : t / 2); if (v[c] > 255) v[c] = 255; }
                o[2 + (size_t)y * (size_t)z.w + (size_t)x] = (uint16_t)((v[0] >> 3) << 11 | (v[1] >> 2) << 5 | v[2] >> 3);
            }
            rbl_rec a = {.type = M_PIXELS, .id = r.id, .len = (uint32_t)(((size_t)z.w * (size_t)z.h + 2) * 2)};
            good = true;
            send_all(&a, sizeof a); send_all(o, a.len);
        }
        if (r.type == M_PICTURE && !good) { rbl_rec a = {.type = M_PIXELS, .id = r.id}; send_all(&a, sizeof a); }
        if (jd_open) { jpeg_destroy_decompress(&jd); jd_open = false; }
        if (ps) { png_destroy_read_struct(&ps, &pi, NULL); ps = NULL; pi = NULL; }
        while (narena) free(arena[--narena]);
        free(m);
    }
    return 0;
}
