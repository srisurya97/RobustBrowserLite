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
#include "../format.h"
#include "../lock.h"

#define MAX_BODY (8u << 20)
typedef struct { CURL *h; uint32_t id; bool script, refused, file; struct curl_slist *send; char *post, *head, *body; size_t nhead, nbody, cbody; } job;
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
    if (!j->script && type && strncasecmp(type, "text/", 5) && !strcasestr(type, "html") && !strcasestr(type, "xml") && !strcasestr(type, "json")) {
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
    if (n > 5 && !memcmp(p, "HTTP/", 5)) { j->nhead = 0; j->nbody = 0; return n; }   /* a new answer after being sent on */
    size_t k = n;
    while (k && (p[k - 1] == '\r' || p[k - 1] == '\n')) k--;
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
int main(int argc, char **argv) {
    const char *file = "/etc/ssl/cert.pem";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--ca") && i + 1 < argc) file = argv[++i];
        else if (!strcmp(argv[i], "--own-ports")) own_ok = true;   /* the tests' server */
    }
    snprintf(agent, sizeof agent, "Mozilla/5.0 (Linux; Mobile) RobustBrowserLite/%s", RBL_VERSION);
    if (!certificates(file)) { fprintf(stderr, "no certificates: %s\n", file); return 3; }
    lock_net(own_ok);
    curl_global_init(CURL_GLOBAL_DEFAULT);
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
