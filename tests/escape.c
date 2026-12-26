/* escape: locked in like one of the parts, then does what a page would do that has taken the program over.
 * escape page|net|page-code|<try> : prints "OUT" if the try worked. The kernel should end it, or refuse. */
#include <stdbool.h>
#include "../src/lock.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/ptrace.h>
#include <sys/wait.h>

int main(int n, char **v) {
    if (n < 3) return 2;
    bool page = !strcmp(v[1], "page");
    const char *t = v[2];
    if (page) lock_page(); else lock_net(false, false);
    long r = -1;
    char b[64];
    if (!strcmp(t, "nothing")) { r = 0; }
    else if (!strcmp(t, "read a file")) r = syscall(SYS_openat, AT_FDCWD, "/etc/passwd", O_RDONLY);
    else if (!strcmp(t, "read a file by ..")) r = syscall(SYS_openat, AT_FDCWD, "../../../src/VERSION", O_RDONLY);
    else if (!strcmp(t, "write a file")) r = syscall(SYS_openat, AT_FDCWD, "/x", O_CREAT | O_WRONLY, 0600);
    else if (!strcmp(t, "see processes")) r = syscall(SYS_openat, AT_FDCWD, "/proc/1/status", O_RDONLY);
    else if (!strcmp(t, "open a device")) r = syscall(SYS_openat, AT_FDCWD, "/dev/mem", O_RDONLY);
    else if (!strcmp(t, "make a device")) r = syscall(SYS_mknodat, AT_FDCWD, "/d", S_IFBLK | 0600, 0xb300);
    else if (!strcmp(t, "start a program")) { char *a[] = {"/out", NULL}; r = execve("/src/out/rbl-page", a, NULL); }
    else if (!strcmp(t, "fork")) r = syscall(SYS_clone, SIGCHLD, 0, 0, 0, 0);
    else if (!strcmp(t, "make code")) r = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == MAP_FAILED ? -1 : 0;
    else if (!strcmp(t, "turn data into code")) { void *p = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); r = mprotect(p, 4096, PROT_READ | PROT_EXEC); }
    else if (!strcmp(t, "a socket")) r = socket(AF_INET, SOCK_STREAM, 0);
    else if (!strcmp(t, "a raw socket")) r = socket(AF_PACKET, SOCK_RAW, 0);
    else if (!strcmp(t, "a kernel socket")) r = socket(AF_NETLINK, SOCK_RAW, 0);
    else if (!strcmp(t, "become root")) r = setresuid(0, 0, 0);
    else if (!strcmp(t, "kill")) r = kill(1, 0);
    else if (!strcmp(t, "watch another program")) r = ptrace(PTRACE_ATTACH, getppid(), 0, 0);
    else if (!strcmp(t, "read another's memory")) { struct iovec a = {b, 8}, c = {b, 8}; r = syscall(SYS_process_vm_readv, 1, &a, 1, &c, 1, 0); }
    else if (!strcmp(t, "mount")) r = mount("x", "/", "tmpfs", 0, NULL);
    else if (!strcmp(t, "leave the root")) r = chroot("..");
    else if (!strcmp(t, "a world of its own")) r = unshare(CLONE_NEWUSER);
    else if (!strcmp(t, "io_uring")) r = syscall(425, 8, b);
    else if (!strcmp(t, "bpf")) r = syscall(SYS_bpf, 0, b, sizeof b);
    else if (!strcmp(t, "a file in memory")) r = syscall(SYS_memfd_create, "x", 0);
    else if (!strcmp(t, "restart the phone")) r = syscall(SYS_reboot, 0, 0, 0, 0);
    else if (!strcmp(t, "adb's port")) {
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(5555), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
        r = connect(socket(AF_INET, SOCK_STREAM, 0), (void *)&a, sizeof a);
        if (r && errno == ECONNREFUSED) r = 0;       /* it got as far as the port */
    } else return 2;
    if (r >= 0) { (void)!write(1, "OUT\n", 4); _exit(0); }
    (void)!write(1, "no\n", 3); _exit(1);
}
