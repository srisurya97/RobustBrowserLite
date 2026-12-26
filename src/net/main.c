/* rbl-net: fetches addresses for one page and what belongs to it. stdin: M_GET, stdout: M_GOT (format.h). It alone reaches the
 * network; it reads no page and draws nothing. Only http and https, never this device's own ports (adb, the remote screen),
 * and a page from outside cannot make it ask in the network at home. No cookies are kept. */
#include <arpa/inet.h>
#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <mbedtls/sha256.h>
#include <sys/stat.h>
#include <time.h>
#include "../format.h"
#include "../lock.h"

#define MAX_BODY (8u << 20)
typedef struct { CURL *h; uint32_t id; bool script, refused, file, attached; struct curl_slist *send; char *post, *head, *body; size_t nhead, nbody, cbody; } job;
static CURLM *multi;
static bool own_ok, home_ok;          /* home_ok: the page itself is from the network at home */
static int running;
static char agent[128];
static struct curl_blob ca;

static void out(const void *p, size_t n) {
    for (const char *s = p; n;) {
        ssize_t k = write(1, s, n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) _exit(0);
        s += k; n -= (size_t)k;
    }
}
static size_t line(char *to, size_t room, const char *s) {   /* one line: what a server says cannot start another */
    size_t n = 0;
    for (; s && *s && n + 2 < room; s++) if ((unsigned char)*s >= 0x20) to[n++] = *s;
    if (!n) to[n++] = '-';   /* never an empty line: that is where the body starts */
    to[n++] = '\n';
    return n;
}
static void answer(job *j, const char *err) {
    static char h[24576];
    long st = 0; char *url = NULL, *type = NULL; curl_off_t size = -1;
    if (j->h) {
        curl_easy_getinfo(j->h, CURLINFO_RESPONSE_CODE, &st);
        curl_easy_getinfo(j->h, CURLINFO_EFFECTIVE_URL, &url);
        curl_easy_getinfo(j->h, CURLINFO_CONTENT_TYPE, &type);
        curl_easy_getinfo(j->h, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &size);
    }
    size_t n = (size_t)snprintf(h, 32, "%ld\n", st);
    n += line(h + n, 8200, url); n += line(h + n, 300, type);
    n += (size_t)snprintf(h + n, 32, "%lld\n", (long long)size);
    n += line(h + n, 300, err);
    if (j->nhead && j->nhead < sizeof h - n - 2) { memcpy(h + n, j->head, j->nhead); n += j->nhead; }
    h[n++] = '\n';
    if (err) j->nbody = 0;
    rbl_rec r = {.type = M_GOT, .id = j->id, .len = (uint32_t)(n + j->nbody)};
    out(&r, sizeof r); out(h, n); out(j->body, j->nbody);
}
static void end(job *j) {
    if (j->h) curl_easy_cleanup(j->h);
    curl_slist_free_all(j->send); free(j->post); free(j->head); free(j->body); free(j);
}
static size_t on_body(char *p, size_t s, size_t n, void *u) {
    job *j = u;
    char *type = NULL;
    n *= s;
    curl_easy_getinfo(j->h, CURLINFO_CONTENT_TYPE, &type);
    if (!j->script && (j->attached || !type ? j->attached : strncasecmp(type, "text/", 5) && !strcasestr(type, "html") && !strcasestr(type, "xml") && !strcasestr(type, "json"))) {
        j->file = true;
        return CURL_WRITEFUNC_ERROR;   /* a file, not a page: the view says what it is */
    }
    if (j->nbody + n > MAX_BODY) return CURL_WRITEFUNC_ERROR;
    if (j->nbody + n > j->cbody) {
        size_t c = j->cbody ? j->cbody : 32768;
        while (c < j->nbody + n) c *= 2;
        char *m = realloc(j->body, c);
        if (!m) return CURL_WRITEFUNC_ERROR;
        j->body = m; j->cbody = c;
    }
    memcpy(j->body + j->nbody, p, n); j->nbody += n;
    return n;
}
static size_t on_head(char *p, size_t s, size_t n, void *u) {
    job *j = u;
    n *= s;
    if (n > 5 && !memcmp(p, "HTTP/", 5)) { j->nhead = 0; j->nbody = 0; j->attached = false; return n; }   /* a new answer after being sent on */
    size_t k = n;
    while (k && (p[k - 1] == '\r' || p[k - 1] == '\n')) k--;
    if (k > 20 && !strncasecmp(p, "content-disposition:", 20)) { size_t a = 20; while (a < k && p[a] == ' ') a++; j->attached = k - a >= 10 && !strncasecmp(p + a, "attachment", 10); }
    if (!k || !memchr(p, ':', k) || !strncasecmp(p, "set-cookie", 10) || j->nhead + k + 1 > 12000) return n;
    if (!j->head && !(j->head = malloc(12001))) return n;
    memcpy(j->head + j->nhead, p, k); j->nhead += k; j->head[j->nhead++] = '\n';
    return n;
}
static int where(const struct sockaddr *a) {   /* 2: this device, 1: the network at home, 0: outside */
    uint32_t ip;
    if (a->sa_family == AF_INET) ip = ntohl(((const struct sockaddr_in *)a)->sin_addr.s_addr);
    else if (a->sa_family != AF_INET6) return 2;
    else {
        const struct in6_addr *v = &((const struct sockaddr_in6 *)a)->sin6_addr;
        if (IN6_IS_ADDR_LOOPBACK(v) || IN6_IS_ADDR_UNSPECIFIED(v)) return 2;
        if (!IN6_IS_ADDR_V4MAPPED(v) && !IN6_IS_ADDR_V4COMPAT(v)) return IN6_IS_ADDR_LINKLOCAL(v) || (v->s6_addr[0] & 0xfe) == 0xfc;
        ip = (uint32_t)v->s6_addr[12] << 24 | (uint32_t)v->s6_addr[13] << 16 | (uint32_t)v->s6_addr[14] << 8 | v->s6_addr[15];
    }
    if (ip >> 24 == 127 || ip >> 24 == 0) return 2;
    return ip >> 24 == 10 || ip >> 20 == 0xac1 || ip >> 16 == 0xc0a8 || ip >> 16 == 0xa9fe || ip >> 22 == 0x191;
}
static curl_socket_t opens(void *u, curlsocktype t, struct curl_sockaddr *a) {   /* after the name is looked up: no trick with names */
    job *j = u;
    int w = where(&a->addr);
    (void)t;
    if ((w == 2 && !own_ok) || (w == 1 && j->script && !home_ok)) { j->refused = true; return CURL_SOCKET_BAD; }
    if (w && !j->script) home_ok = true;
    return socket(a->family, a->socktype | SOCK_CLOEXEC, a->protocol);
}
static void options(job *j, const char *url) {
    CURL *c = j->h;
    curl_easy_setopt(c, CURLOPT_PRIVATE, j);
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_USERAGENT, agent);
    curl_easy_setopt(c, CURLOPT_CAINFO_BLOB, &ca);
    curl_easy_setopt(c, CURLOPT_PROXY, "");
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 100L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 20L);
    curl_easy_setopt(c, CURLOPT_OPENSOCKETFUNCTION, opens); curl_easy_setopt(c, CURLOPT_OPENSOCKETDATA, j);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_body); curl_easy_setopt(c, CURLOPT_WRITEDATA, j);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_head); curl_easy_setopt(c, CURLOPT_HEADERDATA, j);
}
static void start(const rbl_rec *r, char *s) {   /* s: "METHOD\naddress\nName: value\n...\n\nbody" */
    job *j = calloc(1, sizeof *j);
    if (!j) _exit(4);
    j->id = r->id; j->script = r->a & 1;
    char *body = strstr(s, "\n\n"), *method = s, *url = strchr(s, '\n');
    size_t nb = 0;
    if (!url || !body || !(j->h = curl_easy_init())) { answer(j, "not a request"); end(j); return; }
    *url++ = 0; *body = 0; body += 2; nb = r->len - (size_t)(body - s);
    char *h = strchr(url, '\n');
    if (h) *h++ = 0;
    for (char *nl; h && *h; h = nl) { nl = strchr(h, '\n'); if (nl) *nl++ = 0; j->send = curl_slist_append(j->send, h); }
    CURL *c = j->h;
    options(j, url);
    if (j->send) curl_easy_setopt(c, CURLOPT_HTTPHEADER, j->send);
    if (!strcmp(method, "HEAD")) curl_easy_setopt(c, CURLOPT_NOBODY, 1L);
    else if (strcmp(method, "GET")) {
        if (!(j->post = malloc(nb + 1))) _exit(4);
        memcpy(j->post, body, nb);
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, j->post);
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)nb);
        if (strcmp(method, "POST")) curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
    }
    if (curl_multi_add_handle(multi, c)) { answer(j, "not started"); end(j); return; }
    running++;
}
static bool certificates(const char *path) {   /* into memory: after the lock there are no files */
    struct stat st;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    char *m = fd >= 0 && !fstat(fd, &st) && st.st_size > 0 && st.st_size < 4 << 20 ? malloc((size_t)st.st_size + 1) : NULL;
    size_t n = 0;
    for (ssize_t k; m && n < (size_t)st.st_size && (k = read(fd, m + n, (size_t)st.st_size - n)) > 0;) n += (size_t)k;
    if (fd >= 0) close(fd);
    if (!m || !n) return false;
    m[n] = 0;
    ca = (struct curl_blob){m, n + 1, CURL_BLOB_NOCOPY};     /* Mbed TLS wants the zero counted */
    return true;
}
/* ---- saving one file: descriptor 3, opened by the view; one request, then the end ---- */
static struct { curl_off_t from, part, all, at, whole; bool begun, full, told; int64_t last; char tag[300]; } sv;
static int64_t ms_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static void save_say(uint8_t type, const char *s) { rbl_rec r = {.type = type, .len = (uint32_t)strlen(s)}; out(&r, sizeof r); out(s, r.len); }
static void save_at(bool now) {
    char s[32];
    if (!now && ms_now() - sv.last < 250) return;
    sv.last = ms_now();
    snprintf(s, sizeof s, "%lld", (long long)sv.at);
    save_say(M_SAVE_AT, s);
}
static size_t save_head(char *p, size_t s, size_t n, void *u) {   /* what tells later whether it is still the same file */
    (void)u;
    n *= s;
    if (n > 5 && !memcmp(p, "HTTP/", 5)) { sv.tag[0] = 0; return n; }
    if (n > 23 && !strncasecmp(p, "content-range: bytes */", 23)) sv.all = strtoll(p + 23, NULL, 10);
    else if (n > 21 && !strncasecmp(p, "content-range: bytes ", 21)) sv.part = strtoll(p + 21, NULL, 10);
    size_t skip = !strncasecmp(p, "etag:", 5) ? 5 : !strncasecmp(p, "last-modified:", 14) && !*sv.tag ? 14 : 0;
    if (!skip || n <= skip) return n;
    while (skip < n && p[skip] == ' ') skip++;
    if (!strncmp(p + skip, "W/", 2)) return n;      /* a weak one does not promise the same bytes */
    snprintf(sv.tag, sizeof sv.tag, "%.*s", (int)strcspn(p + skip, "\r\n"), p + skip);
    return n;
}
static bool save_begin(job *j) {
    char h[9000], *url = NULL;
    size_t n;
    long st = 0; curl_off_t len = -1;
    curl_easy_getinfo(j->h, CURLINFO_RESPONSE_CODE, &st);
    curl_easy_getinfo(j->h, CURLINFO_EFFECTIVE_URL, &url);
    curl_easy_getinfo(j->h, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &len);
    sv.begun = true;
    if ((st != 200 && st != 206) || (st == 206 && sv.part != sv.from)) return false;
    sv.at = st == 206 ? sv.from : 0;                /* 200: the server sends all of it again, or it is another file now */
    sv.whole = len >= 0 ? sv.at + len : -1;
    if (ftruncate(3, sv.at) || lseek(3, sv.at, SEEK_SET) < 0) { sv.full = true; return false; }
    n = (size_t)snprintf(h, 32, "%ld\n", st);
    n += line(h + n, 8200, url);
    n += (size_t)snprintf(h + n, 64, "%lld\n%lld\n", (long long)sv.whole, (long long)sv.at);
    n += line(h + n, 300, sv.tag);
    h[n - 1] = 0;
    save_say(M_SAVE_HEAD, h);
    return true;
}
static size_t save_body(char *p, size_t s, size_t n, void *u) {
    n *= s;
    if (!sv.begun && !save_begin(u)) return CURL_WRITEFUNC_ERROR;
    for (size_t k = 0; k < n;) {
        ssize_t w = write(3, p + k, n - k);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) { sv.full = errno == ENOSPC || errno == EFBIG || errno == EDQUOT; return CURL_WRITEFUNC_ERROR; }
        k += (size_t)w; sv.at += w;
    }
    save_at(false);
    return n;
}
static int save(const char *from) {
    static char q[RBL_MAX_GET + 1];
    static char range[32], same[340];
    rbl_rec r;
    char err[128];
    struct stat have;
    job *j = calloc(1, sizeof *j);
    sv.from = strtoll(from, NULL, 10);
    if (!j || fread(&r, sizeof r, 1, stdin) != 1 || r.type != M_GET || r.len > RBL_MAX_GET || fread(q, 1, r.len, stdin) != r.len) return 4;
    char *tag = strchr(q, '\n');                    /* "address\nvalidator" */
    if (!tag || !(j->h = curl_easy_init())) return 4;
    *tag++ = 0;
    options(j, q);
    curl_easy_setopt(j->h, CURLOPT_ACCEPT_ENCODING, NULL);
    curl_easy_setopt(j->h, CURLOPT_WRITEFUNCTION, save_body);
    curl_easy_setopt(j->h, CURLOPT_HEADERFUNCTION, save_head);
    curl_easy_setopt(j->h, CURLOPT_BUFFERSIZE, 262144L);
    if (sv.from > 0 && *tag) {
        snprintf(range, sizeof range, "%lld-", (long long)sv.from); snprintf(same, sizeof same, "If-Range: %s", tag);
        curl_easy_setopt(j->h, CURLOPT_RANGE, range);
        j->send = curl_slist_append(NULL, same); curl_easy_setopt(j->h, CURLOPT_HTTPHEADER, j->send);
    }
    CURLcode e = curl_easy_perform(j->h);
    long st = 0;
    curl_easy_getinfo(j->h, CURLINFO_RESPONSE_CODE, &st);
    if (e == CURLE_OK && !sv.begun && st == 200) save_begin(j);   /* an empty file */
    if (st == 416 && sv.from > 0 && sv.all == sv.from && fstat(3, &have) == 0 && have.st_size == sv.from) {   /* it was all here already */
        char h[9000];
        size_t n = (size_t)snprintf(h, 32, "200\n");
        n += line(h + n, 8200, q);
        snprintf(h + n, 400, "%lld\n%lld\n%s", (long long)sv.from, (long long)sv.from, tag);
        save_say(M_SAVE_HEAD, h);
        snprintf(err, sizeof err, "-");
    } else if (st && st != 200 && st != 206) snprintf(err, sizeof err, "the server answered %ld", st);
    else if (j->refused) snprintf(err, sizeof err, "this address is not for a page");
    else if (sv.full) snprintf(err, sizeof err, "no room for it");
    else if (e != CURLE_OK) snprintf(err, sizeof err, "%s", curl_easy_strerror(e));
    else if (sv.whole >= 0 && sv.at != sv.whole) snprintf(err, sizeof err, "it ended too early");
    else if (fsync(3) && errno != EINVAL) snprintf(err, sizeof err, "it could not be written");
    else snprintf(err, sizeof err, "-");
    if (sv.begun) save_at(true);
    save_say(M_SAVE_END, err);
    return 0;
}
static int sum(void) {          /* what is really stored, read again by a program that saw nothing of the network */
    static unsigned char b[1 << 18];
    unsigned char d[32];
    char hex[65];
    mbedtls_sha256_context c;
    lock_reader();
    mbedtls_sha256_init(&c);
    if (mbedtls_sha256_starts(&c, 0)) return 4;
    for (;;) {
        ssize_t n = read(3, b, sizeof b);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { save_say(M_SAVE_END, "it could not be read"); return 0; }
        if (!n) break;
        if (mbedtls_sha256_update(&c, b, (size_t)n)) return 4;
        sv.at += n; save_at(false);
    }
    if (mbedtls_sha256_finish(&c, d)) return 4;
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    save_say(M_SUM, hex);
    return 0;
}
int main(int argc, char **argv) {
    const char *file = "/etc/ssl/cert.pem", *from = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--ca") && i + 1 < argc) file = argv[++i];
        else if (!strcmp(argv[i], "--own-ports")) own_ok = true;   /* the tests' server */
        else if (!strcmp(argv[i], "--save") && i + 1 < argc) from = argv[++i];
        else if (!strcmp(argv[i], "--sum")) return sum();
    }
    snprintf(agent, sizeof agent, "Mozilla/5.0 (Linux; Mobile) RobustBrowserLite/%s", RBL_VERSION);
    if (!certificates(file)) { fprintf(stderr, "no certificates: %s\n", file); return 3; }
    lock_net(own_ok, from != NULL);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    if (from) return save(from);
    if (!(multi = curl_multi_init())) return 3;
    curl_multi_setopt(multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, 8L);
    curl_multi_setopt(multi, CURLMOPT_MAX_HOST_CONNECTIONS, 4L);
    static char buf[sizeof(rbl_rec) + RBL_MAX_GET + 1];
    size_t have = 0;
    bool more = true;
    fcntl(0, F_SETFL, fcntl(0, F_GETFL) | O_NONBLOCK);
    while (more || running) {
        struct curl_waitfd w = {0, CURL_WAIT_POLLIN, 0};
        int still, left;
        curl_multi_poll(multi, &w, more, 1000, NULL);
        while (more) {
            ssize_t k = read(0, buf + have, sizeof buf - 1 - have);
            if (k < 0 && errno == EINTR) continue;
            if (k < 0 && errno == EAGAIN) break;
            if (k <= 0) { more = false; break; }
            have += (size_t)k;
            for (rbl_rec r; have >= sizeof r;) {
                memcpy(&r, buf, sizeof r);
                if (r.len > RBL_MAX_GET) return 4;
                size_t all = sizeof r + r.len;
                if (have < all) break;
                char keep = buf[all];
                buf[all] = 0;
                if (r.type == M_GET) start(&r, buf + sizeof r);
                buf[all] = keep;
                memmove(buf, buf + all, have -= all);
            }
        }
        curl_multi_perform(multi, &still);
        for (CURLMsg *m; (m = curl_multi_info_read(multi, &left));) {
            if (m->msg != CURLMSG_DONE) continue;
            job *j; CURLcode e = m->data.result;
            curl_easy_getinfo(m->easy_handle, CURLINFO_PRIVATE, &j);
            curl_multi_remove_handle(multi, j->h);
            answer(j, e == CURLE_OK || j->file ? NULL : j->refused ? "this address is not for a page" : e == CURLE_WRITE_ERROR ? "larger than 8 MiB" : curl_easy_strerror(e));
            end(j); running--;
        }
    }
    return 0;
}
