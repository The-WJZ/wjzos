/*
 * vfs.c — WJZOS 虚拟文件系统
 * 替代 Linux VFS，提供 open/read/write/close/stat/mkdir/unlink
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

/* freestanding 环境下提供 strtok_r_local */
static bool is_delim(char c, const char *delim) {
    while (*delim) { if (c == *delim) return true; delim++; }
    return false;
}
static char *strtok_r_local(char *str, const char *delim, char **saveptr) {
    /* 这里以前是 `if (!str) str = *saveptr;` 然后直接 *str —— 当
     * saveptr 已经是 NULL 时会解引用空指针 (UB)。clang -O2 因此认定
     * "str 一定非空", 把调用方的 while (token) 优化成了死循环:
     * 表现是 mkdir 用名字 NULL 无限建节点, 直到把物理内存吃光
     * (之后 libchewing、网卡驱动全部因分配失败而初始化不了)。 */
    if (!str) {
        if (!saveptr || !*saveptr) return NULL;
        str = *saveptr;
    }
    while (*str && is_delim(*str, delim)) str++;
    if (*str == '\0') { *saveptr = NULL; return NULL; }
    char *start = str;
    while (*str && !is_delim(*str, delim)) str++;
    if (*str) { *str = '\0'; *saveptr = str + 1; } else { *saveptr = NULL; }
    return start;
}

/* ═══════════════════════════════════════════════════════════════
 *  挂载表
 * ═══════════════════════════════════════════════════════════════ */

#define MAX_MOUNTS 8    /* 内存优化: 最大挂载点 (8 × ~300B ≈ 2.4KB) */

static WJZKernel_vfs_mount_t g_mounts[MAX_MOUNTS];
static int g_mount_count = 0;

/* 文件表 */
#define MAX_FILES 512   /* 内存优化: 最大文件数 (512 × ~48B ≈ 24KB) */
static WJZKernel_vfs_file_t g_files[MAX_FILES];

/* ═══════════════════════════════════════════════════════════════
 *  Ramfs — 内存文件系统
 * ═══════════════════════════════════════════════════════════════ */

typedef struct ramfs_node {
    char name[256];
    bool is_dir;
    void *data;
    uint64_t size;
    uint64_t capacity;
    struct ramfs_node *parent;
    struct ramfs_node *children;
    struct ramfs_node *next_sibling;
} ramfs_node_t;

static ramfs_node_t ramfs_root;

static ramfs_node_t *ramfs_find(ramfs_node_t *dir, const char *name) {
    ramfs_node_t *n = dir->children;
    while (n) {
        if (strcmp(n->name, name) == 0) return n;
        n = n->next_sibling;
    }
    return NULL;
}

static ramfs_node_t *ramfs_create(ramfs_node_t *dir, const char *name, bool is_dir) {
    /* 空名字直接拒绝: 兜底闸门, 防止路径解析异常时一路建节点吃光内存 */
    if (!name || !name[0]) return NULL;
    ramfs_node_t *n = WJZKernel_mm_alloc_pages(0);  /* 简化分配 */
    if (!n) return NULL;
    memset(n, 0, sizeof(*n));
    strncpy(n->name, name, 255);
    n->is_dir = is_dir;
    n->parent = dir;
    n->next_sibling = dir->children;
    dir->children = n;
    return n;
}

/* 把路径解析到 ramfs 节点; 找不到返回 NULL。
 * 从 ramfs_open 里提取出来, 供 open 和 listdir 共用。 */
static ramfs_node_t *ramfs_lookup(const char *path) {
    if (!path) return NULL;
    ramfs_node_t *node = &ramfs_root;
    char buf[512];
    strncpy(buf, path, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';      /* strncpy 不保证截断时补 \0 */

    char *saveptr = NULL;
    char *token = strtok_r_local(buf, "/", &saveptr);
    while (token) {
        ramfs_node_t *next = ramfs_find(node, token);
        if (!next) return NULL;
        node = next;
        token = strtok_r_local(NULL, "/", &saveptr);
    }
    return node;
}

static int ramfs_open(const char *path, int flags, WJZKernel_mode_t mode, void **out) {
    (void)mode;  /* TODO: 应用权限 */
    /* 解析路径 */
    ramfs_node_t *node = &ramfs_root;
    char buf[512];
    strncpy(buf, path, sizeof(buf) - 1);
    char *saveptr;
    char *token = strtok_r_local(buf, "/", &saveptr);

    while (token) {
        ramfs_node_t *next = ramfs_find(node, token);
        if (!next) {
            if (flags & 0x100) {  /* O_CREAT */
                next = ramfs_create(node, token, false);
            }
            if (!next) return -1;
        }
        node = next;
        token = strtok_r_local(NULL, "/", &saveptr);
    }

    if (flags & 0x200) {  /* O_TRUNC */
        node->size = 0;
    }

    *out = node;
    return 0;
}

static WJZKernel_ssize_t ramfs_read(void *file, void *buf, WJZKernel_size_t count,
                                    WJZKernel_off_t offset) {
    ramfs_node_t *n = file;
    if (n->is_dir) return -1;

    /* 到文件尾必须返回 0, 否则读循环 (cat / load_elf) 会一直转下去 */
    if (offset < 0) return -1;
    if ((uint64_t)offset >= n->size) return 0;

    uint64_t avail = n->size - (uint64_t)offset;
    if (count > avail) count = (WJZKernel_size_t)avail;

    memcpy(buf, (const char *)n->data + offset, count);
    return (WJZKernel_ssize_t)count;
}

static WJZKernel_ssize_t ramfs_write(void *file, const void *buf, WJZKernel_size_t count,
                                     WJZKernel_off_t offset) {
    ramfs_node_t *n = file;
    if (n->is_dir) return -1;
    if (offset < 0) return -1;

    /* 支持带偏移覆盖写: 7-Zip 会先顺序写再 pwrite/lseek 回填归档头尾。
     * 以前忽略 offset 一律追加, 回填会把文件越写越长, 归档因此损坏。 */
    uint64_t off = (uint64_t)offset;
    uint64_t end = off + count;
    if (end < off || end > (32ULL * 1024 * 1024)) return -1;

    uint64_t need = end > n->size ? end : n->size;
    if (need > n->capacity) {
        uint32_t order = 0;
        while (((uint64_t)WJZKERNEL_PAGE_SIZE << order) < need && order < 13) order++;
        uint64_t cap = (uint64_t)WJZKERNEL_PAGE_SIZE << order;
        if (need > cap) return -1;

        void *new_data = WJZKernel_mm_alloc_pages((int)order);
        if (!new_data) return -1;
        memset(new_data, 0, cap);

        if (n->data) {
            memcpy(new_data, n->data, n->size);
            uint64_t old_cap = n->capacity ? n->capacity : WJZKERNEL_PAGE_SIZE;
            uint32_t oorder = 0;
            while (((uint64_t)WJZKERNEL_PAGE_SIZE << oorder) < old_cap && oorder < 13) oorder++;
            WJZKernel_mm_free_pages(n->data, (int)oorder);
        }
        n->data = new_data;
        n->capacity = cap;
    }

    if (off > n->size)
        memset((char *)n->data + n->size, 0, off - n->size);
    if (count)
        memcpy((char *)n->data + off, buf, count);
    if (end > n->size) n->size = end;
    return (WJZKernel_ssize_t)count;
}

static WJZKernel_vfs_ops_t ramfs_ops = {
    .open = ramfs_open,
    .read = ramfs_read,
    .write = ramfs_write,
};

/* ═══════════════════════════════════════════════════════════════
 *  Procfs — /proc 文件系统
 * ═══════════════════════════════════════════════════════════════ */

static int procfs_open(const char *path, int flags, WJZKernel_mode_t mode, void **out) {
    (void)flags; (void)mode;
    *out = (void *)path;  /* 路径作为 private data */
    return 0;
}

/* procfs 的内容是每次现生成的, 没有真实存储: 这里先把内容准备好,
 * 再按 offset 切片。以前不看 offset, 读第二遍就会把同样的内容再给一次,
 * 读循环永远退不出去。 */
static WJZKernel_ssize_t procfs_read(void *file, void *buf, WJZKernel_size_t count,
                                     WJZKernel_off_t offset) {
    const char *path = file;
    const char *data = NULL;
    char tmp[512];
    int len = 0;

    if (strcmp(path, "/proc/meminfo") == 0) {
        uint64_t total = WJZKernel_mm_total_pages();
        uint64_t free_ = WJZKernel_mm_free_pages_count();
        len = snprintf(tmp, sizeof(tmp),
            "MemTotal:       %llu kB\n"
            "MemFree:        %llu kB\n"
            "MemAvailable:   %llu kB\n",
            (unsigned long long)(total * WJZKERNEL_PAGE_SIZE / 1024),
            (unsigned long long)(free_  * WJZKERNEL_PAGE_SIZE / 1024),
            (unsigned long long)(free_  * WJZKERNEL_PAGE_SIZE / 1024));
        data = tmp;
    } else if (strncmp(path, "/proc/", 6) == 0) {
        /* /proc/[pid]/... */
        WJZKernel_pid_t pid = atoi(path + 6);
        WJZKernel_task_t *task = WJZKernel_task_find(pid);
        if (!task) return -1;

        const char *sub = strchr(path + 6, '/');
        if (!sub) return -1;

        if (strcmp(sub, "/status") == 0) {
            len = snprintf(tmp, sizeof(tmp),
                "Name:\t%s\nState:\t%d\nPid:\t%d\nPPid:\t%d\n",
                task->name, task->state, task->pid, task->ppid);
            data = tmp;
        } else if (strcmp(sub, "/cmdline") == 0) {
            data = task->exe_path;
            len = (int)strlen(task->exe_path);
        }
    }

    if (!data) return -1;
    if (offset < 0 || offset >= len) return 0;

    if ((uint64_t)count > (uint64_t)(len - offset)) count = (WJZKernel_size_t)(len - offset);
    memcpy(buf, data + offset, count);
    return (WJZKernel_ssize_t)count;
}

static WJZKernel_vfs_ops_t procfs_ops = {
    .open = procfs_open,
    .read = procfs_read,
};

/* ═══════════════════════════════════════════════════════════════
 *  Devfs — /dev 文件系统
 * ═══════════════════════════════════════════════════════════════ */

static WJZKernel_ssize_t devnull_read(void *f, void *buf, WJZKernel_size_t cnt,
                                      WJZKernel_off_t off) { (void)f; (void)buf; (void)cnt; (void)off; return 0; }
static WJZKernel_ssize_t devnull_write(void *f, const void *buf, WJZKernel_size_t cnt) { (void)f; (void)buf; return cnt; }
static WJZKernel_ssize_t devzero_read(void *f, void *buf, WJZKernel_size_t cnt,
                                      WJZKernel_off_t off) { (void)f; (void)off; memset(buf, 0, cnt); return cnt; }

static WJZKernel_ssize_t devurandom_read(void *f, void *buf, WJZKernel_size_t cnt,
                                         WJZKernel_off_t off) {
    (void)f; (void)off;
    static uint64_t seed = 0x123456789ABCDEF0ULL;
    uint8_t *p = buf;
    for (WJZKernel_size_t i = 0; i < cnt; i++) {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        p[i] = (seed >> 33) & 0xFF;
    }
    return cnt;
}

static int devfs_open(const char *path, int flags, WJZKernel_mode_t mode, void **out) {
    (void)flags; (void)mode;
    *out = (void *)path;
    return 0;
}

static WJZKernel_ssize_t devfs_read(void *file, void *buf, WJZKernel_size_t count,
                                    WJZKernel_off_t offset) {
    const char *path = file;
    if (strcmp(path, "/dev/null") == 0) return 0;
    if (strcmp(path, "/dev/zero") == 0) { memset(buf, 0, count); return count; }
    if (strcmp(path, "/dev/urandom") == 0) return devurandom_read(NULL, buf, count, offset);
    return -1;
}

static WJZKernel_ssize_t devfs_write(void *file, const void *buf, WJZKernel_size_t count,
                                     WJZKernel_off_t offset) {
    (void)offset;
    const char *path = file;
    if (strcmp(path, "/dev/null") == 0) return count;
    if (strcmp(path, "/dev/console") == 0 || strcmp(path, "/dev/tty") == 0) {
        /* 输出到串口 */
        extern void serial_putc(char c);
        const char *p = buf;
        for (WJZKernel_size_t i = 0; i < count; i++) {
            if (p[i] == '\n') serial_putc('\r');
            serial_putc(p[i]);
        }
        return count;
    }
    return -1;
}

static WJZKernel_vfs_ops_t devfs_ops = {
    .open = devfs_open,
    .read = devfs_read,
    .write = devfs_write,
};

/* ═══════════════════════════════════════════════════════════════
 *  VFS 公共接口
 * ═══════════════════════════════════════════════════════════════ */

void WJZKernel_vfs_init(void) {
    g_mount_count = 0;
    memset(g_files, 0, sizeof(g_files));
    memset(&ramfs_root, 0, sizeof(ramfs_root));
    ramfs_root.is_dir = true;
    strcpy(ramfs_root.name, "/");
}

int WJZKernel_vfs_mount(const char *fstype, const char *mountpoint, void *data) {
    if (g_mount_count >= MAX_MOUNTS) return -1;
    if (!fstype || !mountpoint) return -1;

    /* 先清零再填字段: 以前 g_mount_count++ 发生在 fstype 校验之前,
     * 遇到不认识的文件系统会留下一个 ops 是野值的挂载点, 之后
     * find_mount 一旦命中它就直接解引用, 内核当场崩。 */
    WJZKernel_vfs_mount_t *m = &g_mounts[g_mount_count];
    memset(m, 0, sizeof(*m));
    strncpy(m->mountpoint, mountpoint, sizeof(m->mountpoint) - 1);
    m->mountpoint[sizeof(m->mountpoint) - 1] = '\0';
    m->fstype  = fstype;
    m->private = data;

    if (strcmp(fstype, "ramfs") == 0 || strcmp(fstype, "tmpfs") == 0) {
        m->ops = &ramfs_ops;
    } else if (strcmp(fstype, "procfs") == 0) {
        m->ops = &procfs_ops;
    } else if (strcmp(fstype, "devfs") == 0) {
        m->ops = &devfs_ops;
    } else if (strcmp(fstype, "sysfs") == 0) {
        m->ops = &procfs_ops;  /* sysfs 暂用 procfs 代替 */
    } else if (strcmp(fstype, "ext2") == 0) {
        /* 只读 ext2: 必须真的探测到磁盘上的 ext2, 否则不给挂 */
        if (!WJZKernel_ext2_ready()) return -1;
        WJZKernel_ext2_set_prefix(mountpoint);
        m->ops = &WJZKernel_ext2_ops;
    } else {
        return -1;             /* 校验通过才计入 mount_count */
    }

    g_mount_count++;

    /* 在根 ramfs 里建出挂载点对应的目录节点。否则 ramfs 根下没有
     * "proc" "dev" 这些条目, `ls /` 会看不到它们, 而且 cd /proc 也
     * 会因为找不到节点而失败。路由仍由 find_mount 的最长前缀匹配
     * 决定, 这里只是让挂载点在目录列举里可见。 */
    if (strcmp(mountpoint, "/") != 0) WJZKernel_vfs_mkdir(mountpoint, 0755);

    return 0;
}

static WJZKernel_vfs_mount_t *find_mount(const char *path) {
    WJZKernel_vfs_mount_t *best = NULL;
    int best_len = 0;
    for (int i = 0; i < g_mount_count; i++) {
        int len = strlen(g_mounts[i].mountpoint);
        if (strncmp(path, g_mounts[i].mountpoint, len) == 0 && len > best_len) {
            best = &g_mounts[i];
            best_len = len;
        }
    }
    return best;
}

WJZKernel_fd_t WJZKernel_vfs_open(const char *path, int flags, WJZKernel_mode_t mode) {
    WJZKernel_task_t *task = WJZKernel_task_current();

    /* 0/1/2 留给 stdin/stdout/stderr; Linux ABI 进程里尤其不能把
     * 第一个打开的文件分配成 fd 0, 否则会被误当成标准输入。 */
    WJZKernel_fd_t fd = -1;
    for (int i = 3; i < WJZKERNEL_MAX_FD; i++) {
        if (!g_files[i].mount) { fd = i; break; }
    }
    if (fd < 0) return -1;

    /* 查找挂载点 */
    WJZKernel_vfs_mount_t *m = find_mount(path);
    if (!m || !m->ops->open) return -1;

    void *private = NULL;
    if (m->ops->open(path, flags, mode, &private) != 0) return -1;

    g_files[fd].mount = m;
    g_files[fd].private = private;
    g_files[fd].flags = flags;
    g_files[fd].offset = 0;
    g_files[fd].ref_count = 1;
    strncpy(g_files[fd].path, path, sizeof(g_files[fd].path) - 1);
    g_files[fd].path[sizeof(g_files[fd].path) - 1] = '\0';

    /* 记录到任务的 fd 表 */
    if (task) task->fds[fd] = &g_files[fd];

    return fd;
}

int WJZKernel_vfs_close(WJZKernel_fd_t fd) {
    if (fd < 0 || fd >= WJZKERNEL_MAX_FD || !g_files[fd].mount) return -1;

    g_files[fd].ref_count--;
    if (g_files[fd].ref_count <= 0) {
        if (g_files[fd].mount->ops->close)
            g_files[fd].mount->ops->close(g_files[fd].private);
        memset(&g_files[fd], 0, sizeof(WJZKernel_vfs_file_t));
    }

    WJZKernel_task_t *task = WJZKernel_task_current();
    if (task) task->fds[fd] = NULL;

    return 0;
}

WJZKernel_ssize_t WJZKernel_vfs_read(WJZKernel_fd_t fd, void *buf, WJZKernel_size_t count) {
    if (fd < 0 || fd >= WJZKERNEL_MAX_FD || !g_files[fd].mount) return -1;
    if (!g_files[fd].mount->ops->read) return -1;

    /* 把 fd 自己的偏移交下去, 读到多少就把偏移推进多少。
     * 少了这一步, 所有"边读边处理"的地方都会反复读同一个开头。 */
    WJZKernel_off_t off = g_files[fd].offset;
    WJZKernel_ssize_t n = g_files[fd].mount->ops->read(g_files[fd].private,
                                                      buf, count, off);
    if (n > 0) g_files[fd].offset = off + n;
    return n;
}

WJZKernel_ssize_t WJZKernel_vfs_write(WJZKernel_fd_t fd, const void *buf, WJZKernel_size_t count) {
    if (fd < 0 || fd >= WJZKERNEL_MAX_FD || !g_files[fd].mount) return -1;
    if (!g_files[fd].mount->ops->write) return -1;
    WJZKernel_off_t off = g_files[fd].offset;
    WJZKernel_ssize_t n = g_files[fd].mount->ops->write(g_files[fd].private,
                                                        buf, count, off);
    if (n > 0) g_files[fd].offset = off + n;
    return n;
}

WJZKernel_off_t WJZKernel_vfs_seek(WJZKernel_fd_t fd, WJZKernel_off_t offset, int whence) {
    if (fd < 0 || fd >= WJZKERNEL_MAX_FD || !g_files[fd].mount) return -1;
    switch (whence) {
    case 0: g_files[fd].offset = offset; break;  /* SEEK_SET */
    case 1: g_files[fd].offset += offset; break;  /* SEEK_CUR */
    case 2: {                                    /* SEEK_END */
        uint64_t size = 0; int is_dir = 0, mode = 0;
        if (WJZKernel_vfs_fd_info(fd, &size, &is_dir, &mode) == 0)
            g_files[fd].offset = (WJZKernel_off_t)size + offset;
        else
            g_files[fd].offset = offset;
        break;
    }
    default: return -1;
    }
    if (g_files[fd].offset < 0) g_files[fd].offset = 0;
    return g_files[fd].offset;
}

int WJZKernel_vfs_mkdir(const char *path, WJZKernel_mode_t mode) {
    (void)mode;  /* TODO: 应用权限 */
    /* 在 ramfs 中创建目录 */
    ramfs_node_t *node = &ramfs_root;
    char buf[512];
    strncpy(buf, path, sizeof(buf) - 1);
    char *saveptr = NULL;
    char *token = strtok_r_local(buf, "/", &saveptr);
    while (token) {
        ramfs_node_t *next = ramfs_find(node, token);
        if (!next) next = ramfs_create(node, token, true);
        if (!next) return -1;
        node = next;
        token = strtok_r_local(NULL, "/", &saveptr);
    }
    node->is_dir = true;
    return 0;
}

int WJZKernel_vfs_unlink(const char *path) {
    /* 从父目录中移除节点 */
    ramfs_node_t *node = &ramfs_root;
    char buf[512];
    strncpy(buf, path, sizeof(buf) - 1);
    char *saveptr;
    char *token = strtok_r_local(buf, "/", &saveptr);
    char *last_name = NULL;
    ramfs_node_t *parent = NULL;

    while (token) {
        parent = node;
        last_name = token;
        node = ramfs_find(node, token);
        if (!node) return -1;
        token = strtok_r_local(NULL, "/", &saveptr);
    }

    if (!parent || !last_name) return -1;

    /* 从父目录的子链表中移除 */
    ramfs_node_t **pp = &parent->children;
    while (*pp && *pp != node) pp = &(*pp)->next_sibling;
    if (*pp) {
        *pp = node->next_sibling;
        if (node->data) WJZKernel_mm_free_pages(node->data, 0);
        WJZKernel_mm_free_pages(node, 0);
        return 0;
    }
    return -1;
}

int WJZKernel_vfs_rename(const char *old, const char *new) {
    if (!old || !new || !old[0] || !new[0]) return -1;
    char obuf[512], nbuf[512];
    strncpy(obuf, old, sizeof(obuf) - 1); obuf[sizeof(obuf) - 1] = '\0';
    strncpy(nbuf, new, sizeof(nbuf) - 1); nbuf[sizeof(nbuf) - 1] = '\0';
    size_t ol = strlen(obuf), nl = strlen(nbuf);
    while (ol > 1 && obuf[ol - 1] == '/') obuf[--ol] = '\0';
    while (nl > 1 && nbuf[nl - 1] == '/') nbuf[--nl] = '\0';
    if (strcmp(obuf, nbuf) == 0) return 0;
    /* 拆出父目录与末级名字 */
    char *os = strrchr(obuf, '/');
    char *ns = strrchr(nbuf, '/');
    if (!os || !ns || os[1] == '\0' || ns[1] == '\0') return -1;
    const char *oleaf = os + 1;
    const char *nleaf = ns + 1;
    *os = '\0'; *ns = '\0';
    const char *oparent_path = obuf[0] ? obuf : "/";
    const char *nparent_path = nbuf[0] ? nbuf : "/";
    ramfs_node_t *src = ramfs_lookup(old);
    ramfs_node_t *oparent = ramfs_lookup(oparent_path);
    ramfs_node_t *nparent = ramfs_lookup(nparent_path);
    if (!src || !oparent || !nparent || !oparent->is_dir || !nparent->is_dir) return -1;
    /* 禁止把目录移动到自己的子孙下 */
    for (ramfs_node_t *p = nparent; p; p = p->parent)if (p == src) return -1;
    ramfs_node_t *dst = ramfs_find(nparent, nleaf);
    if (dst) {
        if (dst == src) return 0;
        if (dst->is_dir || src->is_dir) return -1;
        /* 目标为普通文件: 覆盖前先移除旧目标 */
        ramfs_node_t **pp = &nparent->children;
        while (*pp && *pp != dst) pp = &(*pp)->next_sibling;
        if (!*pp) return -1;
        *pp = dst->next_sibling;
        if (dst->data) WJZKernel_mm_free_pages(dst->data, 0);
        WJZKernel_mm_free_pages(dst, 0);
    }
    ramfs_node_t **sp = &oparent->children;
    while (*sp && *sp != src) sp = &(*sp)->next_sibling;
    if (!*sp) return -1;
    *sp = src->next_sibling;
    strncpy(src->name, nleaf, sizeof(src->name) - 1);
    src->name[sizeof(src->name) - 1] = '\0';
    src->parent = nparent;
    src->next_sibling = nparent->children;
    nparent->children = src;
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  stat / ioctl (syscalls 表直接依赖, 之前只有声明没有实现)
 * ═══════════════════════════════════════════════════════════════ */

int WJZKernel_vfs_stat(const char *path, void *st) {
    if (!path || !st) return WJZKERNEL_ERR_INVAL;

    WJZKernel_vfs_mount_t *m = find_mount(path);
    if (!m) return WJZKERNEL_ERR_NOENT;
    if (!m->ops || !m->ops->stat) return WJZKERNEL_ERR_NOSYS;

    return m->ops->stat(path, st);
}

/* ── 给 Linux ABI 的轻量 stat 信息 ─────────────────────────────
 * 只给 CPython / musl 提供它们真正会看的字段: 大小、是否目录、权限位。
 * ramfs 是主要来源 (initrd 解包出来的 /python、脚本、配置都在这里),
 * procfs/devfs 给一个可读的占位值。 */
int WJZKernel_vfs_path_info(const char *path, uint64_t *size, int *is_dir, int *mode) {
    if (!path) return WJZKERNEL_ERR_INVAL;
    if (size) *size = 0;
    if (is_dir) *is_dir = 0;
    if (mode) *mode = 0;

    WJZKernel_vfs_mount_t *m = find_mount(path);
    if (!m) return WJZKERNEL_ERR_NOENT;

    if (m->fstype && (strcmp(m->fstype, "ramfs") == 0 || strcmp(m->fstype, "tmpfs") == 0)) {
        ramfs_node_t *n = ramfs_lookup(path);
        if (!n) return WJZKERNEL_ERR_NOENT;
        if (is_dir) *is_dir = n->is_dir ? 1 : 0;
        if (size) *size = n->is_dir ? 0 : n->size;
        if (mode) *mode = n->is_dir ? 040755 : 0100644;
        return 0;
    }
    if (m->fstype && strcmp(m->fstype, "ext2") == 0) {
        int d = WJZKernel_ext2_isdir(path);
        if (is_dir) *is_dir = d;
        if (mode) *mode = d ? 040755 : 0100644;
        if (size) *size = 0;
        return 0;
    }
    /* procfs / sysfs / devfs: 当作可读文件 */
    if (is_dir) *is_dir = WJZKernel_vfs_is_dir(path);
    if (mode) *mode = (*is_dir) ? 040755 : 0100444;
    if (size) *size = 0;
    return 0;
}

int WJZKernel_vfs_fd_info(WJZKernel_fd_t fd, uint64_t *size, int *is_dir, int *mode) {
    if (fd < 0 || fd >= WJZKERNEL_MAX_FD || !g_files[fd].mount)
        return WJZKERNEL_ERR_INVAL;
    if (size) *size = 0;
    if (is_dir) *is_dir = 0;
    if (mode) *mode = 0;

    WJZKernel_vfs_mount_t *m = g_files[fd].mount;
    if (m->fstype && (strcmp(m->fstype, "ramfs") == 0 || strcmp(m->fstype, "tmpfs") == 0)) {
        ramfs_node_t *n = (ramfs_node_t *)g_files[fd].private;
        if (!n) return WJZKERNEL_ERR_NOENT;
        if (is_dir) *is_dir = n->is_dir ? 1 : 0;
        if (size) *size = n->is_dir ? 0 : n->size;
        if (mode) *mode = n->is_dir ? 040755 : 0100644;
        return 0;
    }
    return WJZKernel_vfs_path_info(g_files[fd].path, size, is_dir, mode);
}

const char *WJZKernel_vfs_fd_path(WJZKernel_fd_t fd) {
    if (fd < 0 || fd >= WJZKERNEL_MAX_FD || !g_files[fd].mount) return NULL;
    return g_files[fd].path;
}

int WJZKernel_vfs_ioctl(WJZKernel_fd_t fd, unsigned long cmd, void *arg) {
    if (fd < 0 || fd >= WJZKERNEL_MAX_FD || !g_files[fd].mount)
        return WJZKERNEL_ERR_INVAL;
    if (!g_files[fd].mount->ops || !g_files[fd].mount->ops->ioctl)
        return WJZKERNEL_ERR_NOSYS;

    return g_files[fd].mount->ops->ioctl(g_files[fd].private, cmd, arg);
}

/* ═══════════════════════════════════════════════════════════════
 *  目录遍历 / 挂载表 (供 shell 的 ls、mount 命令使用)
 *
 *  注: 这里直接读 ramfs 的树, 没有走 mount->ops.readdir。
 *  等 procfs/devfs 也要支持列目录时, 应把 readdir 加进
 *  WJZKernel_vfs_ops_t 并让三种文件系统各自实现。
 * ═══════════════════════════════════════════════════════════════ */

int WJZKernel_vfs_listdir(const char *path, int index,
                          char *name_out, int name_len, int *is_dir) {
    if (!path || index < 0) return WJZKERNEL_ERR_INVAL;

    /* 挂载点上如果挂的是 ext2, 目录内容在磁盘上, 交给 ext2 读 */
    WJZKernel_vfs_mount_t *m = find_mount(path);
    if (m && m->fstype && strcmp(m->fstype, "ext2") == 0)
        return WJZKernel_ext2_listdir(path, index, name_out, name_len, is_dir);

    ramfs_node_t *dir = ramfs_lookup(path);
    if (!dir || !dir->is_dir) return WJZKERNEL_ERR_NOENT;

    ramfs_node_t *n = dir->children;
    int i = 0;
    while (n) {
        if (i == index) {
            if (name_out && name_len > 0) {
                strncpy(name_out, n->name, (size_t)name_len - 1);
                name_out[name_len - 1] = '\0';
            }
            if (is_dir) *is_dir = n->is_dir;
            return WJZKERNEL_OK;
        }
        i++;
        n = n->next_sibling;
    }
    return WJZKERNEL_ERR_NOENT;      /* index 越界 = 列举结束 */
}

/* 路径是否指向一个目录。
 * 挂载点在 mount 时已经在 ramfs 里建了同名目录节点, 所以
 * /proc /dev /tmp 这类路径也能正确返回 1。 */
int WJZKernel_vfs_is_dir(const char *path) {
    if (!path) return 0;

    WJZKernel_vfs_mount_t *m = find_mount(path);
    if (m && m->fstype && strcmp(m->fstype, "ext2") == 0)
        return WJZKernel_ext2_isdir(path);

    ramfs_node_t *n = ramfs_lookup(path);
    return (n && n->is_dir) ? 1 : 0;
}

int WJZKernel_vfs_mount_count(void) {
    return g_mount_count;
}

int WJZKernel_vfs_mount_info(int index, const char **fstype, const char **mountpoint) {
    if (index < 0 || index >= g_mount_count) return WJZKERNEL_ERR_INVAL;
    if (fstype)    *fstype    = g_mounts[index].fstype;
    if (mountpoint) *mountpoint = g_mounts[index].mountpoint;
    return WJZKERNEL_OK;
}
