/* rbl-net: fetches one address. stdin: the address. stdout: "status", "address after redirects", "type", "size" (-1: not
 * said), "error", an empty line, then the body. It alone reaches the network; it reads no page and draws nothing.
 * Only http and https, never this device's own ports (adb, the remote screen), never a file. */
#include <arpa/inet.h>
#include <curl/curl.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_PAGE (8u << 20)
static CURL *h;
static bool head_sent, own_ok, refused;
static size_t got;

static void line(const char *s) {   /* one line: what a server says cannot start another */
    for (; s && *s; s++) if ((unsigned char)*s >= 0x20) putchar(*s);
    putchar('\n');
}
static void head(const char *err) {
    long st = 0; char *url = NULL, *type = NULL; curl_off_t size = -1;
    if (head_sent) return;
    head_sent = true;
    curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &st);
    curl_easy_getinfo(h, CURLINFO_EFFECTIVE_URL, &url);
    curl_easy_getinfo(h, CURLINFO_CONTENT_TYPE, &type);
    curl_easy_getinfo(h, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &size);
    printf("%ld\n", st); line(url); line(type); printf("%lld\n", (long long)size); line(err); putchar('\n');
}
static size_t body(char *p, size_t s, size_t n, void *u) {
    (void)u;
    char *type = NULL;
    head(NULL);
    curl_easy_getinfo(h, CURLINFO_CONTENT_TYPE, &type);
    if (type && strncasecmp(type, "text/", 5) && !strcasestr(type, "html") && !strcasestr(type, "xml") && !strcasestr(type, "json"))
        return CURL_WRITEFUNC_ERROR;   /* a file, not a page: the view says what it is */
    if ((got += s * n) > MAX_PAGE) return CURL_WRITEFUNC_ERROR;
    return fwrite(p, s, n, stdout);
}
static bool own(const struct sockaddr *a) {
    if (a->sa_family == AF_INET) {
        uint32_t ip = ntohl(((const struct sockaddr_in *)a)->sin_addr.s_addr);
        return ip >> 24 == 127 || ip >> 24 == 0;
    }
    if (a->sa_family != AF_INET6) return true;
    const struct in6_addr *v = &((const struct sockaddr_in6 *)a)->sin6_addr;
    if (IN6_IS_ADDR_V4MAPPED(v) || IN6_IS_ADDR_V4COMPAT(v)) return v->s6_addr[12] == 127 || v->s6_addr[12] == 0;
    return IN6_IS_ADDR_LOOPBACK(v) || IN6_IS_ADDR_UNSPECIFIED(v);
}
static curl_socket_t opens(void *u, curlsocktype t, struct curl_sockaddr *a) {   /* after the name is looked up: no trick with names */
    (void)u; (void)t;
    if (!own_ok && own(&a->addr)) { refused = true; return CURL_SOCKET_BAD; }
    return socket(a->family, a->socktype | SOCK_CLOEXEC, a->protocol);
}
int main(int argc, char **argv) {
    char url[8192], agent[128];
    const char *ca = "/etc/ssl/cert.pem";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--ca") && i + 1 < argc) ca = argv[++i];
        else if (!strcmp(argv[i], "--own-ports")) own_ok = true;   /* the tests' server */
    }
    if (!fgets(url, sizeof url, stdin)) return 2;
    url[strcspn(url, "\r\n")] = 0;
    snprintf(agent, sizeof agent, "Mozilla/5.0 (Linux; Mobile) RobustBrowserLite/%s", RBL_VERSION);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    if (!(h = curl_easy_init())) return 3;
    curl_easy_setopt(h, CURLOPT_URL, url);
    curl_easy_setopt(h, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(h, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(h, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(h, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(h, CURLOPT_USERAGENT, agent);
    curl_easy_setopt(h, CURLOPT_CAINFO, ca);
    curl_easy_setopt(h, CURLOPT_PROXY, "");
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_LIMIT, 100L);
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_TIME, 20L);
    curl_easy_setopt(h, CURLOPT_OPENSOCKETFUNCTION, opens);
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, body);
    CURLcode r = curl_easy_perform(h);
    head(r == CURLE_OK ? NULL : refused ? "this address is the device itself" : curl_easy_strerror(r));
    fflush(stdout);
    return r != CURLE_OK;
}
