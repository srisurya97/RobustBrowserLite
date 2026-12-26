/* child.c: starting the locked parts and talking to them in records */
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "view.h"

char app_dir[512];
/* where a phone's cores are of two kinds: the fast ones (Linux gives each a capacity). A page is one long piece of work */
static void on_fast_cores(void) {
    cpu_set_t s;
    int most = 0, n = 0, all = 0;
    CPU_ZERO(&s);
    for (int i = 0; i < 64; i++) {
        char p[64], v[16] = "";
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpu_capacity", i);
        int f = open(p, O_RDONLY | O_CLOEXEC), c = f >= 0 && read(f, v, sizeof v - 1) > 0 ? atoi(v) : 0;
        if (f >= 0) close(f);
        if (!c) continue;
        all++;
        if (c > most) { most = c; n = 0; CPU_ZERO(&s); }
        if (c == most) { CPU_SET(i, &s); n++; }
    }
    if (n >= 2 && n < all && sched_setaffinity(0, sizeof s, &s)) {}
}
void child_end(child *c) {
    if (c->in >= 0) close(c->in);
    if (c->out >= 0) close(c->out);
    if (c->pid > 0) { kill(c->pid, SIGKILL); waitpid(c->pid, NULL, 0); }
    free(c->q); free(c->got);
    *c = (child){.in = -1, .out = -1};
}
void child_start(child *c, const char *name, char *const args[], int file) {
    int a[2], b[2];
    char path[640];
    child_end(c);
    snprintf(path, sizeof path, "%s/%s", app_dir, name);
    if (pipe2(a, O_CLOEXEC)) return;
    if (pipe2(b, O_CLOEXEC)) { close(a[0]); close(a[1]); return; }
    if (!(c->pid = fork())) {
        char *env[] = {"PATH=/none", NULL};
        dup2(a[0], 0); dup2(b[1], 1);
        if (file >= 0) { dup2(file, 3); fcntl(3, F_SETFD, 0); }
        /* the host's own work goes first, and if the memory ends it is these programs that go */
        int o = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
        if (o < 0 || write(o, "700", 3) != 3 || nice(5) == -1) {}
        if (!strcmp(name, "rbl-page")) on_fast_cores();
        execve(path, args, env);
        _exit(127);
    }
    close(a[0]); close(b[1]);
    c->in = a[1]; c->out = b[0];
    fcntl(c->in, F_SETFL, O_NONBLOCK); fcntl(c->out, F_SETFL, O_NONBLOCK);
}
static bool room(char **p, size_t *cap, size_t need) {
    size_t c = *cap ? *cap : 65536;
    if (need <= *cap) return true;
    while (c < need) c *= 2;
    char *m = realloc(*p, c);
    if (!m) return false;
    *p = m; *cap = c;
    return true;
}
void push(child *c) {
    while (c->in >= 0 && c->sent < c->nq) {
        ssize_t n = write(c->in, c->q + c->sent, c->nq - c->sent);
        if (n > 0) c->sent += (size_t)n;
        else if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
        else { close(c->in); c->in = -1; }
    }
    if (c->cq > 1 << 20) { free(c->q); c->q = NULL; c->cq = 0; }
    c->nq = c->sent = 0;
}
void tell2(child *c, uint8_t type, uint8_t a, uint32_t id, const char *s, size_t len, const char *s2, size_t len2) {
    rbl_rec r = {.type = type, .a = a, .id = id, .len = (uint32_t)(len + len2)};
    if (c->in < 0 || !room(&c->q, &c->cq, c->nq + sizeof r + len + len2)) return;
    memcpy(c->q + c->nq, &r, sizeof r); memcpy(c->q + c->nq + sizeof r, s, len);
    if (len2) memcpy(c->q + c->nq + sizeof r + len, s2, len2);
    c->nq += sizeof r + len + len2;
    push(c);
}
void tell_to(child *c, uint8_t type, uint8_t a, uint32_t id, const char *s, size_t len) { tell2(c, type, a, id, s, len, NULL, 0); }
/* reads what is there; false: the program has ended */
bool pull(child *c) {
    while (c->out >= 0) {
        if (c->ngot > 4 * (size_t)RBL_MAX_GOT) return false;
        if (!room(&c->got, &c->cap, c->ngot + 65536)) return false;
        ssize_t n = read(c->out, c->got + c->ngot, c->cap - c->ngot);
        if (n > 0) c->ngot += (size_t)n;
        else if (n < 0 && errno == EINTR) continue;
        else return n < 0 && errno == EAGAIN;
    }
    return false;
}
