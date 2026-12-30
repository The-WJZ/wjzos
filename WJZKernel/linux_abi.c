/* linux_abi.c — Linux x86_64 系统调用翻译层 (最小但完整的 CPython 运行面)
 *
 * 入口: boot.S 的 syscall64_entry -> syscall_handler(main.c) -> 本文件。
 * 约定:
 *   regs 布局与 boot.S 完全一致:
 *   0 r15 1 r14 2 r13 3 r12 4 r11 5 r10 6 r9 7 r8 8 rbp
 *   9 rdi 10 rsi 11 rdx 12 rcx 13 rbx 14 rax
 *   返回值写 regs[14], 返回 0 表示继续当前帧; 退出时返回调度器给的新帧。
 */
#include "WJZKernel.h"

typedef uint64_t u64;
typedef int64_t  s64;
typedef uint32_t u32;
typedef int32_t  s32;
typedef uint16_t u16;
typedef uint8_t  u8;

#define RAX(r) ((r)[14])
#define ARG0(r) ((r)[9])
#define ARG1(r) ((r)[10])
#define ARG2(r) ((r)[11])
#define ARG3(r) ((r)[5])
#define ARG4(r) ((r)[7])
#define ARG5(r) ((r)[6])

#define LINUX_ENOSYS    38
#define LINUX_EINVAL    22
#define LINUX_ENOENT     2
#define LINUX_ENOMEM    12
#define LINUX_ERANGE    34
#define LINUX_ECHILD    10
#define LINUX_EACCES    13
#define LINUX_ENOTTY    25
#define LINUX_EEXIST    17
#define LINUX_EISDIR    21
#define LINUX_ENOTDIR   20

/* ── 小工具 ─────────────────────────────────────────────── */

static void wrmsr_linux(u32 msr, u64 val) {
    u32 lo = (u32)val, hi = (u32)(val >> 32);
    __asm__ volatile("wrmsr" : : "c"(msr), "a"(lo), "d"(hi));
}

static int copy_user_to_kernel(u64 uaddr, void *dst, u64 len) {
    if (len > 0x7FFFFFFFULL) return -1;
    if (len == 0) return 0;
    if (WJZKernel_user_range_ok(uaddr, len) == 0) return -1;
    memcpy(dst, (const void *)(uintptr_t)uaddr, (size_t)len);
    return 0;
}

static int copy_kernel_to_user(u64 uaddr, const void *src, u64 len) {
    if (len > 0x7FFFFFFFULL) return -1;
    if (len == 0) return 0;
    if (WJZKernel_user_range_ok(uaddr, len) == 0) return -1;
    memcpy((void *)(uintptr_t)uaddr, src, (size_t)len);
    return 0;
}

static int read_user_string(u64 uaddr, char *dst, int max) {
    if (!dst || max <= 1) return -1;
    int n = WJZKernel_user_read_string(uaddr, dst, max);
    if (n < 0) return -1;
    dst[max - 1] = 0;
    return n;
}

static int sys_ret_errno(void) { return -LINUX_ENOENT; }

/* 把相对/含 ./.. 的路径规范化为绝对路径 */
static void resolve_path(WJZKernel_task_t *task, const char *rel, char *out, int outsz) {
    char tmp[512];
    int n = 0;
    if (!rel || !rel[0]) {
        if (outsz > 0) out[0] = 0;
        return;
    }
    if (rel[0] == '/') {
        while (rel[n] && n < (int)sizeof(tmp) - 1) { tmp[n] = rel[n]; n++; }
    } else {
        const char *cwd = (task && task->cwd[0]) ? task->cwd : "/";
        int cl = (int)strlen(cwd);
        if (cl > (int)sizeof(tmp) - 2) cl = (int)sizeof(tmp) - 2;
        memcpy(tmp, cwd, (size_t)cl); n = cl;
        if (n == 0 || tmp[n - 1] != '/') tmp[n++] = '/';
        const char *p = rel;
        while (*p && n < (int)sizeof(tmp) - 1) tmp[n++] = *p++;
    }
    tmp[n] = 0;

    char res[512];
    int rl = 0;
    int i = 0;
    while (i < n) {
        while (i < n && tmp[i] == '/') i++;
        int start = i;
        while (i < n && tmp[i] != '/') i++;
        int len = i - start;
        if (len == 0) continue;
        if (len == 1 && tmp[start] == '.') continue;
        if (len == 2 && tmp[start] == '.' && tmp[start + 1] == '.') {
            while (rl > 0 && res[rl - 1] != '/') rl--;
            if (rl > 0) rl--;  /* 去掉斜杠 */
            continue;
        }
        if (rl + 1 + len >= (int)sizeof(res) - 1) break;
        res[rl++] = '/';
        memcpy(res + rl, tmp + start, (size_t)len);
        rl += len;
    }
    if (rl == 0) res[rl++] = '/';
    res[rl] = 0;
    if (outsz > 0) {
        int cp = rl < outsz - 1 ? rl : outsz - 1;
        memcpy(out, res, (size_t)cp);
        out[cp] = 0;
    }
}

/* ── fd 0/1/2 终端 ──────────────────────────────────────── */

static char g_tty_line[1024];
static int  g_tty_pos = 0;
static int  g_tty_len = 0;
static int  g_tty_eof = 0;

static int tty_read_line(char *out, int cap) {
    int n = 0;
    for (;;) {
        char c = WJZKernel_console_getchar();
        if (c == '\r') c = '\n';
        if (c == 3) {  /* Ctrl-C */
            WJZKernel_console_puts("^C\n");
            out[0] = '\n';
            g_tty_eof = 1;
            return 1;
        }
        if (c == 4) {  /* Ctrl-D */
            if (n == 0) { g_tty_eof = 1; return 0; }
            WJZKernel_console_putc('\n');
            out[n++] = '\n';
            return n;
        }
        if (c == '\n') {
            WJZKernel_console_putc('\n');
            if (n < cap - 1) out[n++] = '\n';
            else { out[cap - 2] = '\n'; n = cap - 1; }
            return n;
        }
        if (c == 127 || c == 8) {
            if (n > 0) { n--; WJZKernel_console_puts("\b \b"); }
            continue;
        }
        if (c == '\t' || (unsigned char)c >= 32) {
            if (n < cap - 2) {
                out[n++] = c;
                WJZKernel_console_putc(c);
            }
        }
    }
}

static s64 console_read(u64 ubuf, u64 count) {
    if (count == 0) return 0;
    if (count > 0x7FFFFFFFULL) count = 0x7FFFFFFFULL;
    if (g_tty_pos >= g_tty_len) {
        if (g_tty_eof) { g_tty_eof = 0; return 0; }
        int got = tty_read_line(g_tty_line, (int)sizeof(g_tty_line));
        g_tty_pos = 0;
        g_tty_len = got;
        if (got == 0) return 0;
    }
    int avail = g_tty_len - g_tty_pos;
    int want = (int)(count < (u64)avail ? count : (u64)avail);
    if (copy_kernel_to_user(ubuf, g_tty_line + g_tty_pos, (u64)want) != 0) return -LINUX_EINVAL;
    g_tty_pos += want;
    return want;
}

static s64 console_write(u64 ubuf, u64 count) {
    if (count == 0) return 0;
    char buf[256];
    u64 done = 0;
    while (done < count) {
        u64 chunk = count - done;
        if (chunk > sizeof(buf)) chunk = sizeof(buf);
        if (copy_user_to_kernel(ubuf + done, buf, chunk) != 0)
            return done ? (s64)done : -LINUX_EINVAL;
        for (u64 i = 0; i < chunk; i++) WJZKernel_console_putc(buf[i]);
        done += chunk;
    }
    return (s64)done;
}

/* ── Linux 结构体 ───────────────────────────────────────── */

struct linux_stat {
    u64 st_dev;
    u64 st_ino;
    u64 st_nlink;
    u32 st_mode;
    u32 st_uid;
    u32 st_gid;
    u32 __pad0;
    u64 st_rdev;
    s64 st_size;
    s64 st_blksize;
    s64 st_blocks;
    s64 st_atime;
    s64 st_atime_nsec;
    s64 st_mtime;
    s64 st_mtime_nsec;
    s64 st_ctime;
    s64 st_ctime_nsec;
    s64 __unused[3];
};

struct linux_dirent64 {
    u64 d_ino;
    s64 d_off;
    u16 d_reclen;
    u8  d_type;
    char d_name[1];
};

struct linux_utsname {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
    char domainname[65];
};

struct linux_timespec { s64 tv_sec; s64 tv_nsec; };
struct linux_timeval { s64 tv_sec; s64 tv_usec; };

static u64 g_fake_ino = 1;

static u64 path_ino(const char *path) {
    u64 h = 1469598103934665603ULL;
    if (!path) path = "";
    for (const unsigned char *p = (const unsigned char *)path; *p; p++) {
        h ^= *p;
        h *= 1099511628211ULL;
    }
    if (h == 0) h = 1;
    return h;
}

static void fill_stat_mode(struct linux_stat *st, u64 size, int is_dir, int mode) {
    memset(st, 0, sizeof(*st));
    st->st_dev = 1;
    st->st_nlink = is_dir ? 2 : 1;
    st->st_blksize = 4096;
    st->st_size = (s64)size;
    st->st_blocks = (s64)((size + 511) / 512);
    if (is_dir) st->st_mode = 0040000 | 0755;
    else if (mode && ((mode & 0170000) == 0020000)) st->st_mode = (u32)mode;
    else if (mode && ((mode & 0170000) == 0060000)) st->st_mode = (u32)mode;
    else st->st_mode = 0100000 | (u32)(mode ? (mode & 07777) : 0644);
    if (is_dir) st->st_mode = 0040000 | 0755;
    else if ((st->st_mode & 0170000) == 0) st->st_mode |= 0100000;
    uint64_t ns = WJZKernel_timer_monotonic_ns();
    st->st_atime = (s64)(ns / 1000000000ULL);
    st->st_mtime = st->st_atime;
    st->st_ctime = st->st_atime;
}

static int do_stat_path(const char *path, struct linux_stat *st) {
    u64 size = 0; int is_dir = 0, mode = 0;
    if (WJZKernel_vfs_path_info(path, &size, &is_dir, &mode) != 0) return -LINUX_ENOENT;
    fill_stat_mode(st, size, is_dir, mode);
    st->st_ino = path_ino(path);
    return 0;
}

static int do_stat_fd(int fd, struct linux_stat *st) {
    if (fd >= 0 && fd <= 2) {
        memset(st, 0, sizeof(*st));
        st->st_dev = 1; st->st_nlink = 1; st->st_mode = 0020666; st->st_blksize = 4096;
        st->st_ino = 100 + (u64)fd;
        return 0;
    }
    u64 size = 0; int is_dir = 0, mode = 0;
    if (WJZKernel_vfs_fd_info(fd, &size, &is_dir, &mode) != 0) return -LINUX_ENOENT;
    fill_stat_mode(st, size, is_dir, mode);
    const char *p = WJZKernel_vfs_fd_path(fd);
    st->st_ino = p ? path_ino(p) : (u64)(1000 + fd);
    return 0;
}

/* ── open flags 翻译 ────────────────────────────────────── */

static int open_linux(int dirfd, const char *rel, int lflags, int mode, WJZKernel_task_t *task) {
    (void)mode;
    char full[512];
    if (rel[0] == '/') resolve_path(task, rel, full, sizeof(full));
    else if (dirfd == -100) resolve_path(task, rel, full, sizeof(full));  /* AT_FDCWD */
    else {
        const char *dp = WJZKernel_vfs_fd_path(dirfd);
        if (dp && dp[0]) {
            char base[256];
            strncpy(base, dp, sizeof(base) - 1); base[sizeof(base) - 1] = 0;
            int bl = (int)strlen(base);
            if (bl < (int)sizeof(full) - 2) {
                strncpy(full, base, sizeof(full) - 1);
                int fl = (int)strlen(full);
                if (fl == 0 || full[fl - 1] != '/') full[fl++] = '/';
                strncpy(full + fl, rel, sizeof(full) - (size_t)fl - 1);
                full[sizeof(full) - 1] = 0;
                char norm[512]; resolve_path(task, full, norm, sizeof(norm));
                strncpy(full, norm, sizeof(full) - 1); full[sizeof(full) - 1] = 0;
            } else resolve_path(task, rel, full, sizeof(full));
        } else resolve_path(task, rel, full, sizeof(full));
    }

    int kflags = 0;
    if (lflags & 0x40)  kflags |= 0x100;   /* O_CREAT  -> 内核 0x100 */
    if (lflags & 0x200) kflags |= 0x200;   /* O_TRUNC  -> 内核 0x200 */
    WJZKernel_fd_t fd = WJZKernel_vfs_open(full, kflags, 0644);
    if (fd < 0) return -LINUX_ENOENT;
    return (int)fd;
}

/* ── 堆 / 内存 ──────────────────────────────────────────── */

static s64 do_brk(WJZKernel_task_t *task, u64 addr) {
    if (!task || !task->vmm) return (s64)task->brk;
    if (addr == 0) return (s64)task->brk;
    if (addr < task->heap_base) return (s64)task->brk;

    u64 old_end = task->heap_base + task->heap_size;
    if (addr > old_end) {
        u64 need_end = (addr + 4095ULL) & ~4095ULL;
        u64 map_start = old_end;
        while (map_start < need_end) {
            void *page = WJZKernel_mm_alloc_pages(0);
            if (!page) {
                /* 回滚本次已映射的页 */
                while (map_start > old_end) {
                    map_start -= 4096;
                    WJZKernel_vmm_unmap(task->vmm, map_start, 4096);
                }
                return (s64)task->brk;
            }
            memset(page, 0, 4096);
            if (WJZKernel_vmm_map(task->vmm, map_start, (u64)(uintptr_t)page, 4096,
                                  WJZKERNEL_PROT_READ | WJZKERNEL_PROT_WRITE | 0x100) != 0) {
                WJZKernel_mm_free_pages(page, 0);
                while (map_start > old_end) {
                    map_start -= 4096;
                    WJZKernel_vmm_unmap(task->vmm, map_start, 4096);
                }
                return (s64)task->brk;
            }
            map_start += 4096;
            task->heap_size += 4096;
        }
    }
    task->brk = addr;
    return (s64)task->brk;
}

static s64 do_mmap(WJZKernel_task_t *task, u64 addr, u64 len, int prot, int flags, int fd, u64 off) {
    (void)fd; (void)off;
    if (!task || !task->vmm || len == 0) return -LINUX_EINVAL;
    if (len > 0x40000000ULL) return -LINUX_ENOMEM;
    if (flags & 0x10) {  /* MAP_FIXED 使用指定地址 */
        if (addr < 0x8000000000ULL || addr >= 0x87F0000000ULL) return -LINUX_EINVAL;
    }
    int kprot = 0;
    if (prot & 1) kprot |= WJZKERNEL_PROT_READ;
    if (prot & 2) kprot |= WJZKERNEL_PROT_WRITE;
    if (prot & 4) kprot |= WJZKERNEL_PROT_EXEC;
    if (kprot == 0) kprot = WJZKERNEL_PROT_READ;
    void *r = WJZKernel_mmap(task->vmm, (void *)(uintptr_t)addr, len, kprot, flags, fd, (WJZKernel_off_t)off);
    if (!r) return -LINUX_ENOMEM;
    return (s64)(uintptr_t)r;
}

/* ── 目录枚举 ───────────────────────────────────────────── */

static s64 do_getdents64(WJZKernel_fd_t fd, u64 ubuf, u64 count) {
    const char *path = WJZKernel_vfs_fd_path(fd);
    if (!path || !path[0]) return -LINUX_EINVAL;
    if (count > 0x7FFFFFFFULL) count = 0x7FFFFFFFULL;
    if (count < 24) return -LINUX_EINVAL;

    s64 cur = WJZKernel_vfs_seek(fd, 0, 1);  /* SEEK_CUR */
    int idx = cur > 0 ? (int)cur : 0;
    u64 written = 0;
    char kbuf[1024];

    for (;;) {
        char name[256];
        int is_dir = 0;
        int r = WJZKernel_vfs_listdir(path, idx, name, sizeof(name), &is_dir);
        if (r != 0) break;
        int nlen = (int)strlen(name);
        int reclen = (19 + nlen + 1 + 7) & ~7;
        if (written + (u64)reclen > count) break;
        if (written + (u64)reclen > sizeof(kbuf)) break;

        struct linux_dirent64 *d = (struct linux_dirent64 *)(uintptr_t)(kbuf + written);
        d->d_ino = path_ino(name) ^ (u64)(idx + 1);
        d->d_off = (s64)(idx + 1);
        d->d_reclen = (u16)reclen;
        d->d_type = is_dir ? 4 : 8;
        memcpy(d->d_name, name, (size_t)nlen + 1);
        /* 补零到 8 字节对齐 */
        for (int i = 19 + nlen + 1; i < reclen; i++) kbuf[written + (u64)i] = 0;
        written += (u64)reclen;
        idx++;
    }

    if (written == 0) return 0;
    if (copy_kernel_to_user(ubuf, kbuf, written) != 0) return -LINUX_EINVAL;
    WJZKernel_vfs_seek(fd, (WJZKernel_off_t)idx, 0);  /* SEEK_SET 保存游标 */
    return (s64)written;
}

/* ── 退出 / 返回 ────────────────────────────────────────── */

static u64 finish_task(WJZKernel_task_t *task, int code, u64 self_rsp) {
    if (task->state != WJZKERNEL_TASK_ZOMBIE && task->state != WJZKERNEL_TASK_DEAD)
        WJZKernel_task_exit(task, code);
    return WJZKernel_sched_switch(self_rsp);
}

/* ── 主处理器 ───────────────────────────────────────────── */

uint64_t wjz_linux_syscall_handler(uint64_t *regs) {
    u64 self_rsp = (u64)(uintptr_t)regs;
    WJZKernel_task_t *task = WJZKernel_task_current();
    if (!task || !regs) return self_rsp;

    u64 n = RAX(regs);
    u64 a0 = ARG0(regs), a1 = ARG1(regs), a2 = ARG2(regs);
    u64 a3 = ARG3(regs), a4 = ARG4(regs), a5 = ARG5(regs);
    (void)a4; (void)a5;
    s64 ret = -LINUX_ENOSYS;
    char kpath[512], kpath2[512];

    switch (n) {
    case 0: {  /* read */
        int fd = (int)a0;
        if (fd == 0) { ret = console_read(a1, a2); break; }
        if (fd < 0 || fd >= WJZKERNEL_MAX_FD) { ret = -9; break; }
        if (a2 > 0x7FFFFFFFULL) a2 = 0x7FFFFFFFULL;
        if (a2 == 0) { ret = 0; break; }
        if (WJZKernel_user_range_ok(a1, a2) == 0) { ret = -LINUX_EINVAL; break; }
        s64 r = WJZKernel_vfs_read(fd, (void *)(uintptr_t)a1, a2);
        ret = (r < 0) ? -5 : r;
        break;
    }
    case 1: {  /* write */
        int fd = (int)a0;
        if (fd == 1 || fd == 2) { ret = console_write(a1, a2); break; }
        if (fd < 0 || fd >= WJZKERNEL_MAX_FD) { ret = -9; break; }
        if (a2 == 0) { ret = 0; break; }
        if (a2 > 0x7FFFFFFFULL) a2 = 0x7FFFFFFFULL;
        if (WJZKernel_user_range_ok(a1, a2) == 0) { ret = -LINUX_EINVAL; break; }
        s64 r = WJZKernel_vfs_write(fd, (const void *)(uintptr_t)a1, a2);
        ret = (r < 0) ? -5 : r;
        break;
    }
    case 2: {  /* open */
        if (read_user_string(a0, kpath, sizeof(kpath)) < 0) { ret = -LINUX_EINVAL; break; }
        ret = open_linux(-100, kpath, (int)a1, (int)a2, task);
        break;
    }
    case 257: {  /* openat */
        if (read_user_string(a1, kpath, sizeof(kpath)) < 0) { ret = -LINUX_EINVAL; break; }
        ret = open_linux((int)a0, kpath, (int)a2, (int)a3, task);
        break;
    }
    case 3: {  /* close */
        int fd = (int)a0;
        if (fd >= 0 && fd <= 2) { ret = 0; break; }
        if (fd < 0 || fd >= WJZKERNEL_MAX_FD) { ret = -9; break; }
        ret = (WJZKernel_vfs_close(fd) == 0) ? 0 : -9;
        break;
    }
    case 4:   /* stat */
    case 6: { /* lstat */
        if (read_user_string(a0, kpath, sizeof(kpath)) < 0) { ret = -LINUX_EINVAL; break; }
        char full[512]; resolve_path(task, kpath, full, sizeof(full));
        struct linux_stat st;
        ret = do_stat_path(full, &st);
        if (ret == 0) {
            if (copy_kernel_to_user(a1, &st, sizeof(st)) != 0) ret = -LINUX_EINVAL;
        }
        break;
    }
    case 5: {  /* fstat */
        struct linux_stat st;
        ret = do_stat_fd((int)a0, &st);
        if (ret == 0) {
            if (copy_kernel_to_user(a1, &st, sizeof(st)) != 0) ret = -LINUX_EINVAL;
        }
        break;
    }
    case 262: {  /* newfstatat */
        int dirfd = (int)a0;
        if (read_user_string(a1, kpath, sizeof(kpath)) < 0) { ret = -LINUX_EINVAL; break; }
        struct linux_stat st;
        char full[512];
        if ((a3 & 0x1000) && kpath[0] == 0) {  /* AT_EMPTY_PATH */
            ret = do_stat_fd(dirfd, &st);
        } else if (dirfd == -100 || kpath[0] == '/') {
            resolve_path(task, kpath, full, sizeof(full));
            ret = do_stat_path(full, &st);
        } else {
            const char *dp = WJZKernel_vfs_fd_path(dirfd);
            if (dp && dp[0]) {
                snprintf(full, sizeof(full), "%s/%s", dp, kpath);
                char norm[512]; resolve_path(task, full, norm, sizeof(norm));
                ret = do_stat_path(norm, &st);
            } else ret = do_stat_path(kpath, &st);
        }
        if (ret == 0) {
            if (copy_kernel_to_user(a2, &st, sizeof(st)) != 0) ret = -LINUX_EINVAL;
        }
        break;
    }
    case 332: {  /* statx — 让 musl 回退到 newfstatat */
        ret = -LINUX_ENOSYS;
        break;
    }
    case 21:   /* access */
    case 269: { /* faccessat */
        u64 p = (n == 21) ? a0 : a1;
        if (read_user_string(p, kpath, sizeof(kpath)) < 0) { ret = -LINUX_EINVAL; break; }
        char full[512]; resolve_path(task, kpath, full, sizeof(full));
        u64 size = 0; int is_dir = 0, mode = 0;
        ret = (WJZKernel_vfs_path_info(full, &size, &is_dir, &mode) == 0) ? 0 : -LINUX_ENOENT;
        break;
    }
    case 439: {  /* faccessat2 */
        if (read_user_string(a1, kpath, sizeof(kpath)) < 0) { ret = -LINUX_EINVAL; break; }
        char full[512]; resolve_path(task, kpath, full, sizeof(full));
        u64 size = 0; int is_dir = 0, mode = 0;
        ret = (WJZKernel_vfs_path_info(full, &size, &is_dir, &mode) == 0) ? 0 : -LINUX_ENOENT;
        break;
    }
    case 8: {  /* lseek */
        int fd = (int)a0;
        if (fd <= 2) { ret = -29; break; }  /* ESPIPE */
        s64 r = WJZKernel_vfs_seek(fd, (WJZKernel_off_t)(s64)a1, (int)a2);
        ret = (r < 0) ? -LINUX_EINVAL : r;
        break;
    }
    case 9: {  /* mmap */
        ret = do_mmap(task, a0, a1, (int)a2, (int)a3, (int)a4, a5);
        break;
    }
    case 10:  /* mprotect */
        ret = 0;
        break;
    case 11: {  /* munmap */
        if (WJZKernel_munmap(task->vmm, (void *)(uintptr_t)a0, a1) == 0) ret = 0;
        else ret = 0;
        break;
    }
    case 12: {  /* brk */
        ret = do_brk(task, a0);
        break;
    }
    case 25: {  /* mremap */
        ret = -LINUX_ENOSYS;
        break;
    }
    case 28:  /* madvise */
    case 27:  /* mincore */
        ret = 0;
        break;
    case 79: {  /* getcwd */
        const char *cwd = task->cwd[0] ? task->cwd : "/";
        u64 len = strlen(cwd) + 1;
        if (a1 < len) { ret = -LINUX_ERANGE; break; }
        if (copy_kernel_to_user(a0, cwd, len) != 0) { ret = -LINUX_EINVAL; break; }
        ret = (s64)len;
        break;
    }
    case 80: {  /* chdir */
        if (read_user_string(a0, kpath, sizeof(kpath)) < 0) { ret = -LINUX_EINVAL; break; }
        char full[512]; resolve_path(task, kpath, full, sizeof(full));
        u64 size = 0; int is_dir = 0, mode = 0;
        if (WJZKernel_vfs_path_info(full, &size, &is_dir, &mode) != 0 || !is_dir) {
            ret = -LINUX_ENOENT; break;
        }
        strncpy(task->cwd, full, sizeof(task->cwd) - 1);
        task->cwd[sizeof(task->cwd) - 1] = 0;
        ret = 0;
        break;
    }
    case 77: {  /* ftruncate — 内核 VFS 暂无 truncate; 桩 0 */
        ret = 0;
        break;
    }
    case 82: {  /* rename */
        if (read_user_string(a0, kpath, sizeof(kpath)) < 0 ||
            read_user_string(a1, kpath2, sizeof(kpath2)) < 0) { ret = -LINUX_EINVAL; break; }
        char o1[512], n1[512];
        resolve_path(task, kpath, o1, sizeof(o1));
        resolve_path(task, kpath2, n1, sizeof(n1));
        ret = (WJZKernel_vfs_rename(o1, n1) == 0) ? 0 : -LINUX_ENOENT;
        break;
    }
    case 83: {  /* mkdir */
        if (read_user_string(a0, kpath, sizeof(kpath)) < 0) { ret = -LINUX_EINVAL; break; }
        char fullm[512]; resolve_path(task, kpath, fullm, sizeof(fullm));
        ret = (WJZKernel_vfs_mkdir(fullm, (WJZKernel_mode_t)a1) == 0) ? 0 : -LINUX_ENOENT;
        break;
    }
    case 258: {  /* mkdirat(dirfd, pathname, mode) — musl 新构建 / 其他运行时使用 */
        int dirfd = (int)a0;
        if (read_user_string(a1, kpath, sizeof(kpath)) < 0) { ret = -LINUX_EINVAL; break; }
        char fullm[512];
        if (dirfd == -100 || kpath[0] == '/') {   /* AT_FDCWD 或绝对路径 */
            resolve_path(task, kpath, fullm, sizeof(fullm));
        } else {
            const char *dp = WJZKernel_vfs_fd_path((WJZKernel_fd_t)dirfd);
            if (dp && dp[0]) {
                char comb[512];
                int cn = 0;
                for (int i = 0; dp[i] && cn < (int)sizeof(comb) - 2; i++) comb[cn++] = dp[i];
                if (cn == 0 || comb[cn - 1] != '/') comb[cn++] = '/';
                for (int i = 0; kpath[i] && cn < (int)sizeof(comb) - 1; i++) comb[cn++] = kpath[i];
                comb[cn] = 0;
                resolve_path(task, comb, fullm, sizeof(fullm));
            } else {
                resolve_path(task, kpath, fullm, sizeof(fullm));
            }
        }
        ret = (WJZKernel_vfs_mkdir(fullm, (WJZKernel_mode_t)a2) == 0) ? 0 : -LINUX_ENOENT;
        break;
    }
    case 84:    /* rmdir: 内核 vfs 未区分目录删除, 先与 unlink 同入口 */
    case 87: {  /* unlink */
        if (read_user_string(a0, kpath, sizeof(kpath)) < 0) { ret = -LINUX_EINVAL; break; }
        char fulld[512]; resolve_path(task, kpath, fulld, sizeof(fulld));
        ret = (WJZKernel_vfs_unlink(fulld) == 0) ? 0 : -LINUX_ENOENT;
        break;
    }
    case 86:    /* link — 硬链接, 暂不支持 */
    case 88:    /* symlink — 符号链接, 暂不支持 */
        ret = -LINUX_ENOSYS;
        break;
    case 90:    /* chmod */
    case 92:    /* fchmod — 元数据操作, 桩 0 */
        ret = 0;
        break;
    case 95: {  /* umask — 无进程 umask 状态, 返回旧值 0 */
        ret = 0;
        break;
    }
    case 100: { /* times — 进程计时, 桩 0 */
        ret = 0;
        break;
    }
    case 203: { /* sched_setaffinity — 单核, 桩 0 */
        ret = 0;
        break;
    }
    case 280:   /* copy_file_range — 暂不支持 */
    case 307:   /* preadv2 — 暂不支持, 回退 pread64 */
        ret = -LINUX_ENOSYS;
        break;
    case 89: {  /* readlink */
        if (read_user_string(a0, kpath, sizeof(kpath)) < 0) { ret = -LINUX_EINVAL; break; }
        if (strcmp(kpath, "/proc/self/exe") == 0) {
            const char *exe = task->exe_path[0] ? task->exe_path : "/python/python";
            u64 l = strlen(exe);
            if (a2 == 0) { ret = -LINUX_EINVAL; break; }
            u64 cp = l < a2 ? l : a2;
            if (copy_kernel_to_user(a1, exe, cp) != 0) { ret = -LINUX_EINVAL; break; }
            ret = (s64)cp;
        } else if (strcmp(kpath, "/proc/self/cwd") == 0) {
            u64 l = strlen(task->cwd);
            if (a2 == 0) { ret = -LINUX_EINVAL; break; }
            u64 cp = l < a2 ? l : a2;
            if (copy_kernel_to_user(a1, task->cwd, cp) != 0) { ret = -LINUX_EINVAL; break; }
            ret = (s64)cp;
        } else {
            ret = -LINUX_ENOENT;
        }
        break;
    }
    case 217: {  /* getdents64 */
        ret = do_getdents64((WJZKernel_fd_t)a0, a1, a2);
        break;
    }
    case 16: {  /* ioctl */
        int fd = (int)a0;
        u64 req = a1;
        if (fd >= 0 && fd <= 2 && (req == 0x5401 || req == 0x5413)) {
            /* TCGETS/TCGETWINSIZE: 让 isatty() 为真, 走交互式 REPL */
            if (req == 0x5401) {
                u8 tio[36]; memset(tio, 0, sizeof(tio));
                /* Linux TCGETS 的 termios 是 36 字节(4x4 + 1 + c_cc[19]);
                 * glibc tcgetattr 把 36 字节缓冲放在 0x28 处就是栈金丝雀,
                 * 写多会触发 stack smashing detected。 */
                tio[12] = 0x8b; tio[13] = 0x05;  /* c_lflag: ICANON|ECHO|ISIG 等 */
                if (copy_kernel_to_user(a2, tio, sizeof(tio)) != 0) { ret = -LINUX_EINVAL; break; }
            } else {
                u16 ws[4] = { 24, 80, 0, 0 };
                if (copy_kernel_to_user(a2, ws, sizeof(ws)) != 0) { ret = -LINUX_EINVAL; break; }
            }
            ret = 0;
        } else ret = -LINUX_ENOTTY;
        break;
    }
    case 72: {  /* fcntl */
        int fd = (int)a0, cmd = (int)a1;
        if (cmd == 1) ret = 0;        /* F_GETFD */
        else if (cmd == 2) ret = 0;   /* F_SETFD */
        else if (cmd == 3) ret = (fd <= 2) ? 0 : 2;  /* F_GETFL (O_RDWR) */
        else if (cmd == 4) ret = 0;   /* F_SETFL */
        else ret = 0;
        break;
    }
    case 17:   /* pread64 */
    case 18: { /* pwrite64 */
        int fd = (int)a0;
        if (fd <= 2) { ret = -29; break; }
        s64 saved = WJZKernel_vfs_seek(fd, 0, 1);
        WJZKernel_vfs_seek(fd, (WJZKernel_off_t)(s64)a3, 0);
        if (a2 == 0) ret = 0;
        else if (WJZKernel_user_range_ok(a1, a2) == 0) ret = -LINUX_EINVAL;
        else if (n == 17) {
            s64 r = WJZKernel_vfs_read(fd, (void *)(uintptr_t)a1, a2);
            ret = r < 0 ? -5 : r;
        } else {
            s64 r = WJZKernel_vfs_write(fd, (const void *)(uintptr_t)a1, a2);
            ret = r < 0 ? -5 : r;
        }
        if (saved >= 0) WJZKernel_vfs_seek(fd, (WJZKernel_off_t)saved, 0);
        break;
    }
    case 19:   /* readv */
    case 20: { /* writev */
        int fd = (int)a0;
        int iovcnt = (int)a2;
        if (iovcnt < 0 || iovcnt > 1024) { ret = -LINUX_EINVAL; break; }
        s64 total = 0;
        for (int i = 0; i < iovcnt; i++) {
            u64 base = 0, len = 0;
            if (copy_user_to_kernel(a1 + (u64)i * 16, &base, 8) != 0 ||
                copy_user_to_kernel(a1 + (u64)i * 16 + 8, &len, 8) != 0) {
                ret = total ? total : -LINUX_EINVAL; break;
            }
            if (len == 0) continue;
            s64 one;
            /* musl stdio 的 fread/fwrite 走 readv/writev（缓冲区 + 用户缓冲两段 iovec）。
             * 以前只接了控制台 fd，普通文件返回 ENOSYS，导致 QuickJS 的 fread 拿不到
             * 数据、perror 报 "I/O error"；这里按 iovec 逐段走 VFS。 */
            if (n == 19) {
                if (fd == 0) one = console_read(base, len);
                else if (fd < 0 || fd >= WJZKERNEL_MAX_FD) one = -9;
                else if (len > 0x7FFFFFFFULL) one = -LINUX_EINVAL;
                else if (WJZKernel_user_range_ok(base, len) == 0) one = -LINUX_EINVAL;
                else {
                    s64 r = WJZKernel_vfs_read(fd, (void *)(uintptr_t)base, (WJZKernel_size_t)len);
                    one = (r < 0) ? -5 : r;
                }
            } else {
                if (fd == 1 || fd == 2) one = console_write(base, len);
                else if (fd < 0 || fd >= WJZKERNEL_MAX_FD) one = -9;
                else if (len > 0x7FFFFFFFULL) one = -LINUX_EINVAL;
                else if (WJZKernel_user_range_ok(base, len) == 0) one = -LINUX_EINVAL;
                else {
                    s64 r = WJZKernel_vfs_write(fd, (const void *)(uintptr_t)base, (WJZKernel_size_t)len);
                    one = (r < 0) ? -5 : r;
                }
            }
            if (one < 0) { ret = total ? total : one; break; }
            total += one;
            if ((u64)one < len) break;
        }
        ret = total;
        break;
    }
    case 14:  /* rt_sigprocmask */
    case 13:  /* rt_sigaction */
        ret = 0;
        break;
    case 131: {  /* sigaltstack */
        /* 返回 SS_DISABLE 的栈状态 */
        if (a1) { u64 ss[3] = { 0, 2, 0 }; copy_kernel_to_user(a1, ss, sizeof(ss)); }
        ret = 0;
        break;
    }
    case 158: {  /* arch_prctl */
        if (a0 == 0x1002 || a0 == 0x1001) {  /* ARCH_SET_FS / GS */
            if (a0 == 0x1002) {
                task->fs_base = a1;
                wrmsr_linux(0xC0000100, a1);
            }
            ret = 0;
        } else if (a0 == 0x1003 || a0 == 0x1004) {  /* GET_FS / GS */
            if (copy_kernel_to_user(a1, &task->fs_base, 8) != 0) ret = -LINUX_EINVAL;
            else ret = 0;
        } else ret = -LINUX_EINVAL;
        break;
    }
    case 218:  /* set_tid_address */
        ret = task->pid;
        break;
    case 273:  /* set_robust_list */
    case 274:  /* get_robust_list */
        ret = 0;
        break;
    case 334:  /* rseq */
        ret = -LINUX_ENOSYS;
        break;
    case 202:  /* futex */
        ret = 0;
        break;
    case 302: {  /* prlimit64 */
        /* 限制宽松处理: 写一个很大的值给调用方, 或返回 0 */
        if (a2 == 0 && a3) {
            u64 lim[2] = { ~0ULL, ~0ULL };
            if (copy_kernel_to_user(a3, lim, sizeof(lim)) != 0) { ret = -LINUX_EINVAL; break; }
        }
        ret = 0;
        break;
    }
    case 97:   /* getrlimit */
    case 98:   /* getrusage */
    case 99:   /* sysinfo */
        if (n == 99 && a0) {
            u8 si[112]; memset(si, 0, sizeof(si));
            u64 uptime = WJZKernel_timer_monotonic_sec();
            memcpy(si, &uptime, 8);
            u64 total_pages = WJZKernel_mm_total_pages();
            u64 free_pages = WJZKernel_mm_free_pages_count();
            u64 totalram = total_pages * 4096, freeram = free_pages * 4096;
            memcpy(si + 32, &totalram, 8);
            memcpy(si + 40, &freeram, 8);
            u16 procs = 1; memcpy(si + 80, &procs, 2);
            u32 unit = 1; memcpy(si + 104, &unit, 4);
            copy_kernel_to_user(a0, si, sizeof(si));
        } else if (n == 97 && a1) {
            u64 lim[2] = { ~0ULL, ~0ULL };
            copy_kernel_to_user(a1, lim, sizeof(lim));
        }
        ret = 0;
        break;
    case 204: {  /* sched_getaffinity */
        u64 len = a1;
        if (len > 128) len = 128;
        u8 mask[128]; memset(mask, 0, sizeof(mask));
        mask[0] = 1;
        if (a2 && len > 0) copy_kernel_to_user(a2, mask, len);
        ret = (s64)(len < 8 ? len : 8);
        break;
    }
    case 35: {  /* nanosleep */
        struct linux_timespec ts;
        if (copy_user_to_kernel(a0, &ts, sizeof(ts)) != 0) { ret = -LINUX_EINVAL; break; }
        if (ts.tv_sec > 0 || ts.tv_nsec > 0) {
            u64 ns = (u64)ts.tv_sec * 1000000000ULL + (u64)ts.tv_nsec;
            if (ns > 2000000000ULL) ns = 2000000000ULL;
            WJZKernel_timer_sleep_ns(ns);
        }
        if (a1) { struct linux_timespec z = {0,0}; copy_kernel_to_user(a1, &z, sizeof(z)); }
        ret = 0;
        break;
    }
    case 230: {  /* clock_nanosleep */
        ret = 0;
        break;
    }
    case 228: {  /* clock_gettime */
        int clk = (int)a0;
        struct linux_timespec ts;
        if (clk == 0) {  /* REALTIME */
            struct timespec kts;
            WJZKernel_timer_realtime(&kts);
            ts.tv_sec = (s64)kts.tv_sec;
            ts.tv_nsec = (s64)kts.tv_nsec;
        } else {
            u64 ns = WJZKernel_timer_monotonic_ns();
            ts.tv_sec = (s64)(ns / 1000000000ULL);
            ts.tv_nsec = (s64)(ns % 1000000000ULL);
        }
        if (copy_kernel_to_user(a1, &ts, sizeof(ts)) != 0) { ret = -LINUX_EINVAL; break; }
        ret = 0;
        break;
    }
    case 229: {  /* clock_getres */
        struct linux_timespec ts = { 0, 1000000 };
        if (a1) copy_kernel_to_user(a1, &ts, sizeof(ts));
        ret = 0;
        break;
    }
    case 96: {  /* gettimeofday */
        struct linux_timeval tv;
        struct timespec kts;
        WJZKernel_timer_realtime(&kts);
        tv.tv_sec = (s64)kts.tv_sec;
        tv.tv_usec = (s64)(kts.tv_nsec / 1000);
        if (a0) copy_kernel_to_user(a0, &tv, sizeof(tv));
        ret = 0;
        break;
    }
    case 201: {  /* time */
        struct timespec kts;
        WJZKernel_timer_realtime(&kts);
        if (a0) { s64 t = (s64)kts.tv_sec; copy_kernel_to_user(a0, &t, 8); }
        ret = (s64)kts.tv_sec;
        break;
    }
    case 318: {  /* getrandom */
        u64 len = a1;
        if (a2 & 1) ret = -LINUX_ENOSYS;  /* GRND_RANDOM */
        else if (len > 0x100000) len = 0x100000;
        else {
            u8 buf[256];
            u64 done = 0;
            u64 seed = WJZKernel_timer_monotonic_ns() ^ ((u64)task->pid << 32) ^ 0x9E3779B97F4A7C15ULL;
            while (done < len) {
                u64 chunk = len - done; if (chunk > sizeof(buf)) chunk = sizeof(buf);
                seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
                u64 x = seed;
                for (u64 i = 0; i < chunk; i++) { x = x * 6364136223846793005ULL + 1442695040888963407ULL; buf[i] = (u8)(x >> 33); }
                if (copy_kernel_to_user(a0 + done, buf, chunk) != 0) { ret = -LINUX_EINVAL; break; }
                done += chunk;
            }
            ret = (s64)done;
        }
        break;
    }
    case 63: {  /* uname */
        struct linux_utsname u;
        memset(&u, 0, sizeof(u));
        strcpy(u.sysname, "Linux");
        strcpy(u.nodename, "wjzos");
        strcpy(u.release, "6.12.0-wjzos");
        strcpy(u.version, "#1 WJZOS");
        strcpy(u.machine, "x86_64");
        strcpy(u.domainname, "(none)");
        if (copy_kernel_to_user(a0, &u, sizeof(u)) != 0) ret = -LINUX_EINVAL;
        else ret = 0;
        break;
    }
    case 24:  /* sched_yield */
        ret = 0;
        break;
    case 39:  /* getpid */
    case 186: /* gettid */
        ret = task->pid;
        break;
    case 110: /* getppid */
        ret = task->ppid;
        break;
    case 102: case 104: case 107: case 108:  /* getuid/gid/euid/egid */
        ret = 0;
        break;
    case 118: case 119:  /* getresuid/getresgid */
        if (a0) { u32 z = 0; copy_kernel_to_user(a0, &z, 4); }
        if (a1) copy_kernel_to_user(a1, &(u32){0}, 4);
        if (a2) copy_kernel_to_user(a2, &(u32){0}, 4);
        ret = 0;
        break;
    case 115: case 116:  /* getgroups: 只有组 0 */
        ret = 0;
        break;
    case 32:  /* dup */
        ret = -LINUX_ENOSYS;
        break;
    case 33:  /* dup2 */
    case 289: /* dup3 */
        ret = -LINUX_ENOSYS;
        break;
    case 22:  /* pipe */
    case 293: /* pipe2 */
        ret = -LINUX_ENOSYS;
        break;
    case 7:   /* poll */
        ret = 0;
        break;
    case 232: /* epoll_wait */
    case 281: /* epoll_pwait */
        ret = 0;
        break;
    case 288: /* epoll_create1 */
        ret = -LINUX_ENOSYS;
        break;
    case 157: /* prctl */
        ret = 0;
        break;
    case 200: /* tkill */
    case 234: /* tgkill */
    case 62: { /* kill */
        int sig = (n == 62) ? (int)a1 : (int)a2;
        if (sig == 6 || sig == 9 || sig == 15 || sig == 2) {
            WJZKernel_console_printf("\n[任务 %d 收到信号 %d, 结束]\n", task->pid, sig);
            return finish_task(task, 128 + sig, self_rsp);
        }
        ret = 0;
        break;
    }
    case 60:   /* exit */
    case 231:  /* exit_group */
        return finish_task(task, (int)a0, self_rsp);
    case 61: {  /* wait4 */
        /* 没有实现子进程等待, 直接返回无子进程 */
        ret = -LINUX_ECHILD;
        break;
    }
    case 57:  /* fork */
    case 58:  /* vfork */
    case 435: /* clone3 */
        ret = -LINUX_ENOSYS;
        break;
    case 59:  /* execve */
        ret = -LINUX_ENOSYS;
        break;
    case 322: /* execveat */
        ret = -LINUX_ENOSYS;
        break;
    default: {
        static int unknown_count = 0;
        if (unknown_count++ < 30)
            WJZKernel_console_printf("\n[LX] ENOSYS n=%llu pid=%d\n", (unsigned long long)n, task->pid);
        ret = -LINUX_ENOSYS;
        break;
    }
    }

    RAX(regs) = (u64)ret;
    return 0;
}