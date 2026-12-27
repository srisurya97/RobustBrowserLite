/* lock.h: a program locks itself in before it reads anything from outside; there is no way back. What holds then, by the kernel:
 *   files     an empty, read-only root of its own (for the network part with resolv.conf and hosts in it)
 *   network   the page part: a network of its own with nothing in it. The network part: ordinary web ports only, where the
 *             kernel has Landlock
 *   rights    a user of its own that owns nothing, no capabilities, no new ones
 *   calls     only the listed system calls; any other ends the program. No starting of programs, no new machine code
 * If a step fails the program does not run at all. Needs root to begin with. */
#ifndef RBL_LOCK_H
#define RBL_LOCK_H
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sched.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#define LOCK_PAGE_ID 28101
#define LOCK_NET_ID 28102

static void lock_fail(const char *what) { fprintf(stderr, "not locked in (%s: %s): not started\n", what, strerror(errno)); _exit(9); }
#define LOCK(x) do { if (x) lock_fail(#x); } while (0)

#ifdef LOCK_TELL   /* builds for finding out what a list lacks: say the call's number instead of ending silently */
#define LOCK_NO SECCOMP_RET_TRAP
static void lock_told(int s, siginfo_t *i, void *u) { (void)s; (void)u; fprintf(stderr, "LOCK: system call %d\n", i->si_syscall); _exit(31); }
#else
#define LOCK_NO SECCOMP_RET_KILL_PROCESS
#endif
#define L_ARG(n) (uint32_t)offsetof(struct seccomp_data, args[n])     /* the lower half: arm64 is little endian */
#define L_LOAD(at) BPF_STMT(BPF_LD | BPF_W | BPF_ABS, (at))
#define L_RET(v) BPF_STMT(BPF_RET | BPF_K, (v))
#define L_YES(nr) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_##nr, 0, 1), L_RET(SECCOMP_RET_ALLOW)
#define L_ERR(nr, e) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_##nr, 0, 1), L_RET(SECCOMP_RET_ERRNO | (e))
#define L_NOT(nr, arg, bits) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_##nr, 0, 4), L_LOAD(L_ARG(arg)), \
    BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, (bits), 0, 1), L_RET(LOCK_NO), L_RET(SECCOMP_RET_ALLOW)          /* allowed without these bits */
#define L_IS2(nr, arg, a, b) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_##nr, 0, 5), L_LOAD(L_ARG(arg)), \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (a), 1, 0), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (b), 0, 1), L_RET(SECCOMP_RET_ALLOW), L_RET(LOCK_NO)
#define L_START L_LOAD((uint32_t)offsetof(struct seccomp_data, arch)), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_AARCH64, 1, 0), \
    L_RET(SECCOMP_RET_KILL_PROCESS), L_LOAD((uint32_t)offsetof(struct seccomp_data, nr))
#define L_BOTH L_YES(read), L_YES(write), L_YES(readv), L_YES(writev), L_YES(ppoll), L_YES(futex), L_YES(clock_gettime), L_YES(gettimeofday), \
    L_YES(munmap), L_YES(mremap), L_YES(madvise), L_YES(brk), L_NOT(mmap, 2, PROT_EXEC), L_NOT(mprotect, 2, PROT_EXEC), \
    L_YES(getrandom), L_YES(rt_sigreturn), L_YES(rt_sigprocmask), L_YES(exit), L_YES(exit_group)

static inline void lock_calls(const struct sock_filter *f, size_t n) {
    struct sock_fprog p = {(unsigned short)n, (struct sock_filter *)(uintptr_t)f};
#ifdef LOCK_TELL
    struct sigaction a = {.sa_sigaction = lock_told, .sa_flags = SA_SIGINFO};
    sigaction(SIGSYS, &a, NULL);
#endif
    LOCK(prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &p));
}
static inline void lock_limit(int what, rlim_t n) { struct rlimit r = {n, n}; LOCK(setrlimit((__typeof__(RLIMIT_CORE))what, &r)); }
static inline char *lock_text(const char *path) {   /* a small text file before the files are gone; NULL if there is none */
    static const size_t max = 65536;
    char *s = NULL;
    FILE *f = fopen(path, "re");
    if (f && (s = malloc(max))) s[fread(s, 1, max - 1, f)] = 0;
    if (f) fclose(f);
    return s;
}
static inline void lock_put(const char *path, const char *s) {
    FILE *f = s ? fopen(path, "we") : NULL;
    if (f) { fputs(s, f); fclose(f); }
}
/* the empty root, moved over the old one: works from an initramfs too, where pivot_root does not */
static inline void lock_world(int spaces, uid_t id, const char *resolv, const char *hosts, bool file) {   /* file: descriptor 3 stays open */
    unsigned from = file ? 4 : 3;
    errno = 0;
    LOCK(syscall(SYS_close_range, from, ~0u, 0) && errno != ENOSYS);
    if (errno == ENOSYS) for (unsigned i = from; i < 1024; i++) close((int)i);
    LOCK(unshare(CLONE_NEWNS | spaces));
    LOCK(mount(NULL, "/", NULL, MS_REC | MS_SLAVE, NULL));   /* nothing of ours goes out; a storage the host takes away goes from here too */
    LOCK(mount("empty", "/tmp", "tmpfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, "size=256k,mode=755"));
    LOCK(chdir("/tmp"));
    if (resolv || hosts) { LOCK(mkdir("etc", 0755)); lock_put("etc/resolv.conf", resolv); lock_put("etc/hosts", hosts); }
    LOCK(mount(NULL, "/tmp", NULL, MS_REMOUNT | MS_BIND | MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL));
    LOCK(mount(".", "/", NULL, MS_MOVE, NULL));
    LOCK(chroot(".") || chdir("/"));
    for (int c = 0; c < 64; c++) prctl(PR_CAPBSET_DROP, c, 0, 0, 0);
    LOCK(setgroups(0, NULL) || setresgid(id, id, id) || setresuid(id, id, id));
    LOCK(setresuid(0, 0, 0) == 0);
    LOCK(prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) || prctl(PR_SET_DUMPABLE, 0, 0, 0, 0));
    lock_limit(RLIMIT_CORE, 0);
    signal(SIGXFSZ, SIG_IGN);   /* a message for a log file is then only lost; without this it would end the program */
    if (!file) lock_limit(RLIMIT_FSIZE, 0);
}

static inline void lock_page(void) {
    static const struct sock_filter f[] = {L_START, L_BOTH, L_RET(LOCK_NO)};
    lock_world(CLONE_NEWNET, LOCK_PAGE_ID, NULL, NULL, false);
    lock_limit(RLIMIT_NOFILE, 3); lock_limit(RLIMIT_NPROC, 0);
    lock_calls(f, sizeof f / sizeof *f);
}
/* reads descriptor 3 and says something about it: nothing else */
static inline void lock_reader(void) {
    static const struct sock_filter f[] = {L_START, L_BOTH, L_YES(lseek), L_RET(LOCK_NO)};
    LOCK(lseek(3, 0, SEEK_SET) < 0);
    lock_world(CLONE_NEWNET, LOCK_PAGE_ID, NULL, NULL, true);
    lock_limit(RLIMIT_NOFILE, 4); lock_limit(RLIMIT_NPROC, 0); lock_limit(RLIMIT_FSIZE, 0);
    lock_calls(f, sizeof f / sizeof *f);
}

/* the web's usual ports; what listens on this device (adb, the remote screen) uses others */
static inline bool lock_ports(void) {
    static const uint16_t web[] = {53, 80, 443, 591, 3000, 4443, 5000, 5001, 8000, 8008, 8080, 8081, 8088, 8096, 8123, 8443, 8888, 9000, 9090, 9443};
    struct { uint64_t fs, net; } all = {0, 2};       /* LANDLOCK_ACCESS_NET_CONNECT_TCP */
    struct __attribute__((packed)) { uint64_t allowed, port; } r = {2, 0};
    long abi = syscall(444, NULL, 0, 1);             /* landlock_create_ruleset(VERSION) */
    if (abi < 4) return false;                       /* before Linux 6.7, or not built in: rbl-net's own check remains */
    int fd = (int)syscall(444, &all, sizeof all, 0);
    LOCK(fd < 0);
    for (size_t i = 0; i < sizeof web / sizeof *web; i++) { r.port = web[i]; LOCK(syscall(445, fd, 2, &r, 0)); }
    LOCK(prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) || syscall(446, fd, 0));
    close(fd);
    return true;
}
static inline void lock_net(bool any_port, bool file) {   /* file: descriptor 3 is a file to save into, the only one it can write */
    static const struct sock_filter f[] = {L_START, L_BOTH,
        L_YES(close), L_YES(fcntl), L_YES(ioctl), L_YES(lseek), L_YES(fstat), L_YES(newfstatat), L_NOT(openat, 2, O_WRONLY | O_RDWR | O_CREAT),
        L_IS2(socket, 0, AF_INET, AF_INET6), L_YES(connect), L_YES(bind), L_YES(sendto), L_YES(recvfrom), L_YES(sendmsg), L_YES(recvmsg), L_YES(sendmmsg), L_YES(recvmmsg),
        L_YES(shutdown), L_YES(getsockopt), L_YES(setsockopt), L_YES(getsockname), L_YES(getpeername), L_YES(eventfd2), L_YES(pipe2), L_YES(socketpair),
        /* the threads that look up names: only as threads, never as new programs */
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_clone, 0, 4), L_LOAD(L_ARG(0)), BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, CLONE_THREAD, 0, 1), L_RET(SECCOMP_RET_ALLOW), L_RET(LOCK_NO),
        L_ERR(clone3, ENOSYS), L_YES(set_robust_list), L_YES(set_tid_address), L_YES(sched_yield), L_YES(membarrier), L_YES(rt_sigaction), L_YES(gettid), L_YES(getpid), L_YES(tkill), L_YES(nanosleep), L_YES(clock_nanosleep), L_YES(getuid), L_YES(geteuid), L_YES(getgid), L_YES(getegid),
        L_YES(ftruncate), L_YES(fsync),
        L_RET(LOCK_NO)};
    char *resolv = lock_text("/etc/resolv.conf"), *hosts = lock_text("/etc/hosts");
    lock_world(0, LOCK_NET_ID, resolv ? resolv : "", hosts, file);
    free(resolv); free(hosts);
    lock_limit(RLIMIT_NOFILE, 128); lock_limit(RLIMIT_NPROC, 256);
    if (!any_port) lock_ports();
    lock_calls(f, sizeof f / sizeof *f);
}
#endif
