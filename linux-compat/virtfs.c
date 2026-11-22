/*
 * linux-compat/virtfs.c — 虚拟文件系统
 * 为 Linux 应用提供 /proc /sys /dev 兼容
 */

#include "../WJZKernel/WJZKernel.h"
#include <stdint.h>
#include <string.h>
#include <stdio.h>

/* ═══════════════════════════════════════════════════════════════
 *  /proc 兼容
 * ═══════════════════════════════════════════════════════════════ */

static WJZKernel_ssize_t proc_self_exe_read(void *buf, WJZKernel_size_t count) {
    WJZKernel_task_t *task = WJZKernel_task_current();
    WJZKernel_size_t len = strlen(task->exe_path);
    if (len > count) len = count;
    memcpy(buf, task->exe_path, len);
    return len;
}

static WJZKernel_ssize_t proc_pid_status_read(WJZKernel_pid_t pid, void *buf, WJZKernel_size_t count) {
    WJZKernel_task_t *task = WJZKernel_task_find(pid);
    if (!task) return -1;

    char tmp[1024];
    int len = snprintf(tmp, sizeof(tmp),
        "Name:\t%s\n"
        "State:\t%d\n"
        "Pid:\t%d\n"
        "PPid:\t%d\n"
        "Threads:\t1\n"
        "VmSize:\t%lu kB\n"
        "VmRSS:\t%lu kB\n",
        task->name, task->state, task->pid, task->ppid,
        task->heap_size / 1024, task->vm_rss_kb);

    if (len > (int)count) len = count;
    memcpy(buf, tmp, len);
    return len;
}

static WJZKernel_ssize_t proc_pid_maps_read(WJZKernel_pid_t pid, void *buf, WJZKernel_size_t count) {
    (void)pid;  /* TODO: 返回指定进程的内存映射 */
    /* 简化的内存映射信息 */
    const char *maps =
        "00400000-00500000 r-xp 00000000 00:00 0  /usr/bin/app\n"
        "7ffff7000-7ffff8000 rw-p 00000000 00:00 0  [stack]\n";
    WJZKernel_size_t len = strlen(maps);
    if (len > count) len = count;
    memcpy(buf, maps, len);
    return len;
}

static WJZKernel_ssize_t proc_meminfo_read(void *buf, WJZKernel_size_t count) {
    const char *data =
        "MemTotal:        2048000 kB\n"
        "MemFree:         1024000 kB\n"
        "MemAvailable:    1536000 kB\n"
        "Buffers:           64000 kB\n"
        "Cached:           256000 kB\n"
        "SwapCached:            0 kB\n"
        "Active:           512000 kB\n"
        "Inactive:         384000 kB\n"
        "SwapTotal:             0 kB\n"
        "SwapFree:              0 kB\n";
    WJZKernel_size_t len = strlen(data);
    if (len > count) len = count;
    memcpy(buf, data, len);
    return len;
}

static WJZKernel_ssize_t proc_stat_read(void *buf, WJZKernel_size_t count) {
    const char *data =
        "cpu  1000 0 2000 50000 500 0 100 0 0 0\n"
        "cpu0 1000 0 2000 50000 500 0 100 0 0 0\n"
        "intr 100000\n"
        "ctxt 500000\n"
        "btime 1700000000\n"
        "processes 100\n"
        "procs_running 1\n"
        "procs_blocked 0\n";
    WJZKernel_size_t len = strlen(data);
    if (len > count) len = count;
    memcpy(buf, data, len);
    return len;
}

static WJZKernel_ssize_t proc_version_read(void *buf, WJZKernel_size_t count) {
    const char *data = "WJZOS version 0.1.3 (WJZKernel@wjzos) #1 SMP PREEMPT_DYNAMIC\n";
    WJZKernel_size_t len = strlen(data);
    if (len > count) len = count;
    memcpy(buf, data, len);
    return len;
}

static WJZKernel_ssize_t proc_cpuinfo_read(void *buf, WJZKernel_size_t count) {
    const char *data =
        "processor\t: 0\n"
        "vendor_id\t: WJZOS\n"
        "model name\t: WJZOS Virtual CPU\n"
        "cpu MHz\t\t: 2400.000\n"
        "cache size\t: 8192 KB\n"
        "cpu cores\t: 4\n"
        "bogomips\t: 4800.00\n"
        "\n"
        "processor\t: 1\n"
        "vendor_id\t: WJZOS\n"
        "model name\t: WJZOS Virtual CPU\n"
        "cpu MHz\t\t: 2400.000\n"
        "cache size\t: 8192 KB\n"
        "cpu cores\t: 4\n"
        "bogomips\t: 4800.00\n";
    WJZKernel_size_t len = strlen(data);
    if (len > count) len = count;
    memcpy(buf, data, len);
    return len;
}

/* ═══════════════════════════════════════════════════════════════
 *  /sys 兼容
 * ═══════════════════════════════════════════════════════════════ */

/* wjzhal 位于用户态, 内核态链接不到这些符号。此前这里只有 extern 声明
 * 加调用, 全仓无任何定义, 一旦 liblinux-compat 参与最终链接就是
 * undefined reference。这里给出弱定义作内核侧占位; 将来若改成通过
 * IPC 查询真实电池状态, 只需要提供一个强定义即可覆盖。 */
__attribute__((weak)) int wjz_hal_battery_pct(void) { return -1; }
__attribute__((weak)) bool wjz_hal_battery_charging(void) { return false; }

static WJZKernel_ssize_t sys_power_capacity_read(void *buf, WJZKernel_size_t count) {
    int pct = wjz_hal_battery_pct();
    char tmp[16];
    int len = snprintf(tmp, sizeof(tmp), "%d\n", pct >= 0 ? pct : 100);
    if (len > (int)count) len = count;
    memcpy(buf, tmp, len);
    return len;
}

static WJZKernel_ssize_t sys_power_status_read(void *buf, WJZKernel_size_t count) {
    const char *data = "Full\n";
    WJZKernel_size_t len = strlen(data);
    if (len > count) len = count;
    memcpy(buf, data, len);
    return len;
}

/* ═══════════════════════════════════════════════════════════════
 *  /dev 兼容
 * ═══════════════════════════════════════════════════════════════ */

static WJZKernel_ssize_t dev_null_read(void *buf, WJZKernel_size_t count) { (void)buf; (void)count; return 0; }
static WJZKernel_ssize_t dev_null_write(const void *buf, WJZKernel_size_t count) { (void)buf; return count; }

static WJZKernel_ssize_t dev_zero_read(void *buf, WJZKernel_size_t count) {
    memset(buf, 0, count);
    return count;
}

static WJZKernel_ssize_t dev_urandom_read(void *buf, WJZKernel_size_t count) {
    static uint64_t seed = 0x123456789ABCDEF0ULL;
    uint8_t *p = buf;
    for (WJZKernel_size_t i = 0; i < count; i++) {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        p[i] = (seed >> 33) & 0xFF;
    }
    return count;
}

static WJZKernel_ssize_t dev_random_read(void *buf, WJZKernel_size_t count) {
    return dev_urandom_read(buf, count);
}

/* ═══════════════════════════════════════════════════════════════
 *  路由表
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    const char *path;
    WJZKernel_ssize_t (*read)(void *buf, WJZKernel_size_t count);
    WJZKernel_ssize_t (*write)(const void *buf, WJZKernel_size_t count);
} virtfs_route_t;

static virtfs_route_t routes[] = {
    /* /proc */
    { "/proc/self/exe",    proc_self_exe_read,    NULL },
    { "/proc/meminfo",     proc_meminfo_read,     NULL },
    { "/proc/stat",        proc_stat_read,        NULL },
    { "/proc/version",     proc_version_read,     NULL },
    { "/proc/cpuinfo",     proc_cpuinfo_read,     NULL },

    /* /sys */
    { "/sys/class/power_supply/BAT0/capacity", sys_power_capacity_read, NULL },
    { "/sys/class/power_supply/BAT0/status",   sys_power_status_read,   NULL },

    /* /dev */
    { "/dev/null",         dev_null_read,         dev_null_write },
    { "/dev/zero",         dev_zero_read,         NULL },
    { "/dev/urandom",      dev_urandom_read,      NULL },
    { "/dev/random",       dev_random_read,       NULL },

    { NULL, NULL, NULL }
};

/* ═══════════════════════════════════════════════════════════════
 *  VFS 操作接口
 * ═══════════════════════════════════════════════════════════════ */

/* 缓冲区 */
#define VIRTFS_BUF_SIZE 4096
static char g_buf[VIRTFS_BUF_SIZE];
static WJZKernel_size_t g_buf_len = 0;
static WJZKernel_size_t g_buf_pos = 0;

static int virtfs_open(const char *path, int flags, WJZKernel_mode_t mode, void **out) {
    (void)flags; (void)mode;

    /* 查找路由 */
    for (int i = 0; routes[i].path; i++) {
        if (strcmp(path, routes[i].path) == 0) {
            /* 读取内容到缓冲区 */
            g_buf_len = routes[i].read(g_buf, VIRTFS_BUF_SIZE);
            g_buf_pos = 0;
            *out = (void *)(intptr_t)i;
            return 0;
        }
    }

    /* /proc/[pid]/... 模式匹配 */
    if (strncmp(path, "/proc/", 6) == 0) {
        const char *rest = path + 6;
        /* 检查是否是数字 (pid) */
        WJZKernel_pid_t pid = 0;
        while (*rest >= '0' && *rest <= '9') pid = pid * 10 + (*rest++ - '0');
        if (*rest == '/') {
            rest++;
            if (strcmp(rest, "status") == 0) {
                g_buf_len = proc_pid_status_read(pid, g_buf, VIRTFS_BUF_SIZE);
                g_buf_pos = 0;
                *out = (void *)(intptr_t)1000;
                return 0;
            }
            if (strcmp(rest, "maps") == 0) {
                g_buf_len = proc_pid_maps_read(pid, g_buf, VIRTFS_BUF_SIZE);
                g_buf_pos = 0;
                *out = (void *)(intptr_t)1001;
                return 0;
            }
        }
    }

    return -1;
}

static WJZKernel_ssize_t virtfs_read(void *file, void *buf, WJZKernel_size_t count) {
    (void)file;
    WJZKernel_size_t remaining = g_buf_len - g_buf_pos;
    if (remaining == 0) return 0;
    if (count > remaining) count = remaining;
    memcpy(buf, g_buf + g_buf_pos, count);
    g_buf_pos += count;
    return count;
}

static WJZKernel_ssize_t virtfs_write(void *file, const void *buf, WJZKernel_size_t count) {
    intptr_t idx = (intptr_t)file;
    if (idx >= 0 && routes[idx].write) {
        return routes[idx].write(buf, count);
    }
    return -1;
}

/* 注册到 VFS */
void linux_compat_virtfs_init(void) {
    /* 挂载 /proc */
    WJZKernel_vfs_mount("procfs", "/proc", NULL);

    /* 挂载 /sys */
    WJZKernel_vfs_mount("sysfs", "/sys", NULL);

    /* 挂载 /dev */
    WJZKernel_vfs_mount("devfs", "/dev", NULL);
}
