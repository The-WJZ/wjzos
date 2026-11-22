/*
 * wjzposix.h — WJZOS POSIX 兼容层
 *
 * 将标准 POSIX/Linux API 映射到 WJZOS 自研内核 syscall
 * 现有代码只需 #include "wjzposix.h" 即可编译通过
 *
 * 策略：
 * - 纯 POSIX API (open/read/write/stat...) → 直接映射到 WJZOS syscall
 * - Linux 特有 API (signalfd/timerfd/inotify) → 用户态模拟实现
 * - GNU 扩展 (getline/getdelim) → 兼容实现
 */

#ifndef WJZPOSIX_H
#define WJZPOSIX_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* ═══════════════════════════════════════════════════════════════
 *  检测编译环境
 * ═══════════════════════════════════════════════════════════════ */

#ifdef __WJZOS__
/* 在自研内核上：需要全部替换 */
#define WJZ_POSIX_NATIVE 1
#else
/* 在 Linux 上：使用标准头文件，仅替换特有调用 */
#define WJZ_POSIX_NATIVE 0
#endif

/* ═══════════════════════════════════════════════════════════════
 *  WJZOS 自研内核 syscall 接口
 * ═══════════════════════════════════════════════════════════════ */

#if WJZ_POSIX_NATIVE

/* 自研 syscall 号 */
#define WJZ_SYS_EXIT        1
#define WJZ_SYS_TASK_CREATE 2
#define WJZ_SYS_TASK_WAIT   3
#define WJZ_SYS_TASK_KILL   4
#define WJZ_SYS_MSG_SEND    5
#define WJZ_SYS_MSG_RECV    6
#define WJZ_SYS_SHM_MAP     7
#define WJZ_SYS_SHM_UNMAP   8
#define WJZ_SYS_VFS_OPEN    9
#define WJZ_SYS_VFS_CLOSE   10
#define WJZ_SYS_VFS_READ    11
#define WJZ_SYS_VFS_WRITE   12
#define WJZ_SYS_VFS_SEEK    13
#define WJZ_SYS_VFS_STAT    14
#define WJZ_SYS_VFS_MKDIR   15
#define WJZ_SYS_VFS_UNLINK  16
#define WJZ_SYS_VFS_RENAME  17
#define WJZ_SYS_VFS_MOUNT   18
#define WJZ_SYS_DEV_IOCTL   19
#define WJZ_SYS_DEV_MMAP    20
#define WJZ_SYS_TIME_GET    21
#define WJZ_SYS_TIME_SLEEP  22
#define WJZ_SYS_SIGNAL_SEND 23
#define WJZ_SYS_SIGNAL_ACT  24
#define WJZ_SYS_POLL        25
#define WJZ_SYS_SCHED_YIELD 26
#define WJZ_SYS_POWER       27
#define WJZ_SYS_TASK_SELF   28

/* syscall 入口 */
static inline long wjz_syscall(long n, long a, long b, long c, long d) {
    register long r8 __asm__("r8") = d;
    register long rax __asm__("rax") = n;
    register long rdi __asm__("rdi") = a;
    register long rsi __asm__("rsi") = b;
    register long rdx __asm__("rdx") = c;
    __asm__ volatile("int $0x80"
        : "+r"(rax)
        : "r"(rdi), "r"(rsi), "r"(rdx), "r"(r8)
        : "memory");
    return rax;
}

/* ── 类型定义 (替代 Linux 头文件) ── */

typedef long ssize_t;
typedef long off_t;
typedef long pid_t;
typedef unsigned mode_t;
typedef int clockid_t;

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

#define O_RDONLY   0x0000
#define O_WRONLY   0x0001
#define O_RDWR    0x0002
#define O_CREAT   0x0100
#define O_TRUNC   0x0200
#define O_APPEND  0x0400
#define O_CLOEXEC 0x0800

#define STDIN_FILENO  0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2

#define AT_FDCWD (-100)

#define CLOCK_REALTIME  0
#define CLOCK_MONOTONIC 1

struct timespec {
    long tv_sec;
    long tv_nsec;
};

struct stat {
    uint64_t st_dev;
    uint64_t st_ino;
    mode_t   st_mode;
    uint32_t st_nlink;
    uint32_t st_uid;
    uint32_t st_gid;
    uint64_t st_rdev;
    int64_t  st_size;
    int64_t  st_blksize;
    int64_t  st_blocks;
    struct timespec st_atim;
    struct timespec st_mtim;
    struct timespec st_ctim;
};

/* ── POSIX 函数 → WJZOS syscall ── */

static inline ssize_t read(int fd, void *buf, size_t count) {
    return wjz_syscall(WJZ_SYS_VFS_READ, fd, (long)buf, count, 0);
}

static inline ssize_t write(int fd, const void *buf, size_t count) {
    return wjz_syscall(WJZ_SYS_VFS_WRITE, fd, (long)buf, count, 0);
}

static inline int close(int fd) {
    return (int)wjz_syscall(WJZ_SYS_VFS_CLOSE, fd, 0, 0, 0);
}

static inline int stat(const char *path, struct stat *st) {
    return (int)wjz_syscall(WJZ_SYS_VFS_STAT, AT_FDCWD, (long)path, (long)st, 0);
}

static inline int fstat(int fd, struct stat *st) {
    return (int)wjz_syscall(WJZ_SYS_VFS_STAT, fd, 0, (long)st, 1);
}

static inline int mkdir(const char *path, mode_t mode) {
    return (int)wjz_syscall(WJZ_SYS_VFS_MKDIR, AT_FDCWD, (long)path, mode, 0);
}

static inline int unlink(const char *path) {
    return (int)wjz_syscall(WJZ_SYS_VFS_UNLINK, AT_FDCWD, (long)path, 0, 0);
}

static inline int rename(const char *old, const char *new) {
    return (int)wjz_syscall(WJZ_SYS_VFS_RENAME, AT_FDCWD, (long)old, (long)new, 0);
}

static inline off_t lseek(int fd, off_t offset, int whence) {
    return wjz_syscall(WJZ_SYS_VFS_SEEK, fd, offset, whence, 0);
}

static inline int clock_gettime(clockid_t clk, struct timespec *ts) {
    return (int)wjz_syscall(WJZ_SYS_TIME_GET, clk, (long)ts, 0, 0);
}

static inline int nanosleep(const struct timespec *req, struct timespec *rem) {
    return (int)wjz_syscall(WJZ_SYS_TIME_SLEEP, (long)req, (long)rem, 0, 0);
}

static inline pid_t getpid(void) {
    return (pid_t)wjz_syscall(WJZ_SYS_TASK_SELF, 0, 0, 0, 0);
}

static inline void _exit(int status) {
    wjz_syscall(WJZ_SYS_EXIT, status, 0, 0, 0);
    __builtin_unreachable();
}

/* mmap */
#define PROT_NONE  0
#define PROT_READ  1
#define PROT_WRITE 2
#define PROT_EXEC  4

#define MAP_PRIVATE   0x02
#define MAP_SHARED    0x01
#define MAP_FIXED     0x10
#define MAP_ANONYMOUS 0x20

static inline void *mmap(void *addr, size_t length, int prot,
                         int flags, int fd, off_t offset) {
    return (void *)wjz_syscall(WJZ_SYS_SHM_MAP, (long)addr, length,
                               prot | flags, (long)&fd);
}

static inline int munmap(void *addr, size_t length) {
    return (int)wjz_syscall(WJZ_SYS_SHM_UNMAP, (long)addr, length, 0, 0);
}

/* poll */
#define POLLIN  0x001
#define POLLOUT 0x004
#define POLLERR 0x008

struct pollfd {
    int fd;
    short events;
    short revents;
};

static inline int poll(struct pollfd *fds, unsigned nfds, int timeout) {
    return (int)wjz_syscall(WJZ_SYS_POLL, (long)fds, nfds, timeout, 0);
}

/* ── 不需要内核支持的函数 (用户态实现) ── */

/* 简单的 string.h 实现 */
static inline size_t strlen(const char *s) {
    const char *p = s;
    while (*p) p++;
    return p - s;
}

static inline int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *(unsigned char *)a - *(unsigned char *)b;
}

static inline int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) { a++; b++; n--; }
    return n ? *(unsigned char *)a - *(unsigned char *)b : 0;
}

static inline char *strcpy(char *dst, const char *src) {
    char *d = dst;
    while ((*d++ = *src++));
    return dst;
}

static inline char *strncpy(char *dst, const char *src, size_t n) {
    char *d = dst;
    while (n && (*d++ = *src++)) n--;
    while (n--) *d++ = '\0';
    return dst;
}

static inline void *memcpy(void *dst, const void *src, size_t n) {
    char *d = dst;
    const char *s = src;
    while (n--) *d++ = *s++;
    return dst;
}

static inline void *memset(void *dst, int c, size_t n) {
    unsigned char *d = dst;
    while (n--) *d++ = (unsigned char)c;
    return dst;
}

static inline int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *p = a, *q = b;
    while (n--) {
        if (*p != *q) return *p - *q;
        p++; q++;
    }
    return 0;
}

static inline char *strchr(const char *s, int c) {
    while (*s) {
        if (*s == (char)c) return (char *)s;
        s++;
    }
    return NULL;
}

static inline char *strrchr(const char *s, int c) {
    const char *last = NULL;
    while (*s) {
        if (*s == (char)c) last = s;
        s++;
    }
    return (char *)last;
}

static inline char *strstr(const char *haystack, const char *needle) {
    if (!*needle) return (char *)haystack;
    for (; *haystack; haystack++) {
        const char *h = haystack, *n = needle;
        while (*h && *n && *h == *n) { h++; n++; }
        if (!*n) return (char *)haystack;
    }
    return NULL;
}

/* 简单的 stdlib.h */
static inline int atoi(const char *s) {
    int n = 0, sign = 1;
    while (*s == ' ') s++;
    if (*s == '-') { sign = -1; s++; }
    while (*s >= '0' && *s <= '9') n = n * 10 + (*s++ - '0');
    return n * sign;
}

static inline long atol(const char *s) {
    return (long)atoi(s);
}

/* 简单的 snprintf */
int snprintf(char *buf, size_t size, const char *fmt, ...);

#else
/* 在 Linux 上：使用标准头文件 */
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <time.h>
#include <poll.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <signal.h>
#endif /* WJZ_POSIX_NATIVE */

/* ═══════════════════════════════════════════════════════════════
 *  Linux 特有 API 兼容 (不论在哪个平台都需要)
 * ═══════════════════════════════════════════════════════════════ */

/* signalfd — 用户态模拟 */
#ifndef __WJZOS__
#include <sys/signalfd.h>
#else
#define SFD_NONBLOCK 0x800
#define SFD_CLOEXEC  0x80000

struct signalfd_siginfo {
    uint32_t ssi_signo;
    int32_t  ssi_errno;
    int32_t  ssi_code;
    uint32_t ssi_pid;
    uint32_t ssi_uid;
    int32_t  ssi_fd;
    uint32_t ssi_tid;
    uint32_t ssi_band;
    uint32_t ssi_overrun;
    uint32_t ssi_trapno;
    int32_t  ssi_status;
    int32_t  ssi_int;
    uint64_t ssi_ptr;
    uint64_t ssi_utime;
    uint64_t ssi_stime;
    uint64_t ssi_addr;
    uint16_t ssi_addr_lsb;
    uint8_t  pad[128 - 12*4 - 5*8 - 2];
};

/* signalfd 用户态实现: 用 pipe 模拟 */
static inline int signalfd(int fd, const void *mask, int flags) {
    (void)fd; (void)mask; (void)flags;
    int pipefd[2];
    if (pipe(pipefd) != 0) return -1;
    if (flags & SFD_NONBLOCK) { fcntl(pipefd[0], F_SETFL, O_NONBLOCK); }
    if (flags & SFD_CLOEXEC)  { fcntl(pipefd[0], F_SETFD, FD_CLOEXEC); }
    return pipefd[0];
}
#endif

/* timerfd */
#ifndef __WJZOS__
#include <sys/timerfd.h>
#else
#define TFD_NONBLOCK 0x800
#define TFD_CLOEXEC  0x80000

/* timerfd 用户态实现: 用 pipe 模拟 */
static inline int timerfd_create(int clockid, int flags) {
    (void)clockid; (void)flags;
    int pipefd[2];
    if (pipe(pipefd) != 0) return -1;
    if (flags & TFD_NONBLOCK) fcntl(pipefd[0], F_SETFL, O_NONBLOCK);
    if (flags & TFD_CLOEXEC)  fcntl(pipefd[0], F_SETFD, FD_CLOEXEC);
    return pipefd[0];
}

static inline int timerfd_settime(int fd, int flags,
                                  const struct itimerspec *new_val,
                                  struct itimerspec *old) {
    (void)fd; (void)flags; (void)old;
    /* 存储定时器间隔 — 真实实现需要内核定时器支持 */
    static struct itimerspec stored = {0};
    if (new_val) stored = *new_val;
    return 0;
}
#endif

/* inotify */
#ifndef __WJZOS__
#include <sys/inotify.h>
#else
#define IN_MODIFY    0x00000002
#define IN_CREATE    0x00000100
#define IN_DELETE    0x00000200
#define IN_MOVED_FROM 0x00000040
#define IN_MOVED_TO   0x00000080

/* inotify 用户态实现: 用 pipe 模拟 */
static inline int inotify_init(int flags) {
    (void)flags;
    int pipefd[2];
    if (pipe(pipefd) != 0) return -1;
    if (flags & 0x800) fcntl(pipefd[0], F_SETFL, O_NONBLOCK);
    if (flags & 0x80000) fcntl(pipefd[0], F_SETFD, FD_CLOEXEC);
    return pipefd[0];
}

static inline int inotify_add_watch(int fd, const char *path, uint32_t mask) {
    (void)fd; (void)path; (void)mask;
    /* 简化: 返回一个固定 watch id, 真实实现需要文件系统事件支持 */
    static int next_wd = 1;
    return next_wd++;
}

static inline int inotify_rm_watch(int fd, int wd) {
    (void)fd; (void)wd;
    return 0;
}
#endif

/* eventfd */
#ifndef __WJZOS__
#include <sys/eventfd.h>
#else
/* eventfd 用户态实现: 用 pipe 模拟 */
static inline int eventfd(unsigned int initval, int flags) {
    (void)initval; (void)flags;
    int pipefd[2];
    if (pipe(pipefd) != 0) return -1;
    if (flags & 0x800) fcntl(pipefd[0], F_SETFL, O_NONBLOCK);
    if (flags & 0x80000) fcntl(pipefd[0], F_SETFD, FD_CLOEXEC);
    /* 写入初始值 */
    uint64_t v = initval;
    write(pipefd[1], &v, sizeof(v));
    return pipefd[0];
}
#endif

/* ═══════════════════════════════════════════════════════════════
 *  fork/exec/waitpid 兼容
 * ═══════════════════════════════════════════════════════════════ */

#if WJZ_POSIX_NATIVE

/* WJZOS 使用 task_create 替代 fork+exec */
typedef struct {
    char *path;
    char **argv;
    char **envp;
} wjz_task_args_t;

static inline pid_t fork(void) {
    return (pid_t)wjz_syscall(WJZ_SYS_TASK_CREATE, 0, 0, 0, 0);
}

static inline int execv(const char *path, char *const argv[]) {
    return (int)wjz_syscall(WJZ_SYS_TASK_CREATE, (long)path, (long)argv, 0, 1);
}

static inline int execve(const char *path, char *const argv[], char *const envp[]) {
    return (int)wjz_syscall(WJZ_SYS_TASK_CREATE, (long)path, (long)argv, (long)envp, 1);
}

static inline int execvp(const char *file, char *const argv[]) {
    /* PATH 搜索 */
    const char *path_env = getenv("PATH");
    if (!path_env) path_env = "/usr/bin:/bin";
    char path_buf[512];
    const char *p = path_env;
    while (*p) {
        const char *colon = strchr(p, ':');
        size_t len = colon ? (size_t)(colon - p) : strlen(p);
        if (len + strlen(file) + 2 < sizeof(path_buf)) {
            memcpy(path_buf, p, len);
            path_buf[len] = '/';
            strcpy(path_buf + len + 1, file);
            execv(path_buf, argv);
            /* 如果 execv 返回, 说明这个路径不存在, 继续 */
        }
        p += len;
        if (*p == ':') p++;
    }
    return -1;
}

#define WNOHANG 1

static inline pid_t waitpid(pid_t pid, int *status, int options) {
    return (pid_t)wjz_syscall(WJZ_SYS_TASK_WAIT, pid, (long)status, options, 0);
}

static inline pid_t wait(int *status) {
    return waitpid(-1, status, 0);
}

#endif /* WJZ_POSIX_NATIVE */

/* ═══════════════════════════════════════════════════════════════
 *  信号兼容
 * ═══════════════════════════════════════════════════════════════ */

#if WJZ_POSIX_NATIVE

#define SIGTERM 15
#define SIGINT   2
#define SIGKILL  9
#define SIGCHLD 17
#define SIGPIPE 13
#define SIGUSR1 10
#define SIGUSR2 12

typedef void (*sighandler_t)(int);

static inline sighandler_t signal(int signum, sighandler_t handler) {
    /* 信号注册 — 存储到当前任务的信号处理表 */
    wjz_task_t *task = wjz_task_current();
    if (task && signum >= 0 && signum < 32) {
        sighandler_t old = (sighandler_t)task->signal_handlers[signum];
        task->signal_handlers[signum] = (void *)handler;
        return old;
    }
    return NULL;
}

static inline int kill(pid_t pid, int sig) {
    return (int)wjz_syscall(WJZ_SYS_TASK_KILL, pid, sig, 0, 0);
}

#endif /* WJZ_POSIX_NATIVE */

#endif /* WJZPOSIX_H */
