/*
 * WJZKernel — WJZOS 微内核骨架
 *
 * 这是自研内核的最小可运行框架
 * 替代 Linux 内核，提供进程管理、内存管理、VFS、IPC、设备驱动
 *
 * 当前状态: 骨架代码，定义接口和数据结构
 * 完整实现需要 20,000+ 行 C 代码
 */

#ifndef WJZKERNEL_H
#define WJZKERNEL_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <time.h>

/* 版本号只在这里写一次: 注册上报、更新清单、设置页、开机画面全用它。
 * 换版本时改这里 + build-test/version.txt (服务端清单也读那个文件)。 */
#define WJZ_VERSION "0.1.22"

/* ═══════════════════════════════════════════════════════════════
 *  klib — 内核自带的 freestanding libc 子集 (klib.c)
 *  内核以 -nostdlib 链接，不依赖任何 libc；
 *  字符串函数 (memcpy/strlen/strcmp 等) 由 <string.h> 提供原型、klib.c 提供实现。
 * ═══════════════════════════════════════════════════════════════ */

int snprintf(char *buf, size_t size, const char *fmt, ...);
int atoi(const char *s);

/* 点分版本号比较 (klib.c): a<b 负数, 相等 0, a>b 正数 */
int WJZKernel_version_cmp(const char *a, const char *b);

/* x86 port I/O (inline asm) -- shared by all kernel drivers so each
 * driver does not re-declare its own outb/inb (this used to cause
 * "undefined reference to inb/outb" in drivers/input.c). */
static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}
static inline uint8_t inb(uint16_t port) {
    uint8_t val;
    __asm__ volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}
static inline void outw(uint16_t port, uint16_t val) {
    __asm__ volatile("outw %0, %1" : : "a"(val), "Nd"(port));
}
static inline uint16_t inw(uint16_t port) {
    uint16_t val;
    __asm__ volatile("inw %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}
static inline void outl(uint16_t port, uint32_t val) {
    __asm__ volatile("outl %0, %1" : : "a"(val), "Nd"(port));
}
static inline uint32_t inl(uint16_t port) {
    uint32_t val;
    __asm__ volatile("inl %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}
/* 老式 ISA 芯片 (8259 PIC / 8253 PIT) 在连续写命令与数据之间需要一点
 * 总线延迟, 否则真机上 ICW 会被吞掉, 导致中断线根本不通。QEMU 不敏感。
 * 往未用的 0x80 (POST) 端口写一字节, 约 1us。 */
static inline void io_wait(void) {
    __asm__ volatile("outb %%al, $0x80" : : "a"(0));
}
/* ═══════════════════════════════════════════════════════════════
 *  基础类型
 * ═══════════════════════════════════════════════════════════════ */

typedef int64_t  WJZKernel_ssize_t;
typedef uint64_t WJZKernel_size_t;
typedef int64_t  WJZKernel_off_t;
typedef int32_t  WJZKernel_pid_t;
typedef uint32_t WJZKernel_uid_t;
typedef uint32_t WJZKernel_gid_t;
typedef uint32_t WJZKernel_mode_t;
typedef int32_t  WJZKernel_fd_t;
typedef uint64_t WJZKernel_time_t;

/* 错误码 */
#define WJZKERNEL_OK           0
#define WJZKERNEL_ERR_NOMEM   -1
#define WJZKERNEL_ERR_NOENT   -2
#define WJZKERNEL_ERR_PERM    -3
#define WJZKERNEL_ERR_BUSY    -4
#define WJZKERNEL_ERR_INVAL   -5
#define WJZKERNEL_ERR_NOSYS   -6
#define WJZKERNEL_ERR_IO      -7
#define WJZKERNEL_ERR_FAULT   -8
#define WJZKERNEL_ERR_NOSPC   -9
#define WJZKERNEL_ERR_EXIST   -10
#define WJZKERNEL_ERR_NOSUP   -11

/* ═══════════════════════════════════════════════════════════════
 *  内存管理
 * ═══════════════════════════════════════════════════════════════ */

#define WJZKERNEL_PAGE_SIZE  4096
#define WJZKERNEL_PAGE_SHIFT 12

/* 页分配器 */
typedef struct WJZKernel_page_alloc {
    uint64_t *bitmap;       /* 位图: 1=空闲, 0=已用 */
    uint64_t  total_pages;
    uint64_t  free_pages;
    uint64_t  base_addr;    /* 物理内存起始地址 */
} WJZKernel_page_alloc_t;

/* 初始化内存管理 */
void WJZKernel_mm_init(uint64_t mem_base, uint64_t mem_size);

/* 物理内存可用区段 (来自 multiboot2 内存图, 由 main.c 解析) */
typedef struct WJZKernel_mem_region {
    uint64_t base;
    uint64_t size;
} WJZKernel_mem_region_t;

/* 按内存图里的多个可用区段初始化页分配器 (真机内存有空洞时必须走这条)。
 * 只接受 4GB 以下的区段 —— boot.S 只 identity map 了 4GB。 */
void WJZKernel_mm_init_regions(const WJZKernel_mem_region_t *regions, int n);

/* 登记一段"别分出去"的物理内存 (bootloader 放的 initrd/module)。
 * 必须在 WJZKernel_mm_init_regions 之前调用: 建空闲链时会整块跳过。 */
void WJZKernel_mm_reserve(uint64_t base, uint64_t size);

/* 探测到的可用区段 (info 命令用来显示内存布局) */
int WJZKernel_mm_region_count(void);
int WJZKernel_mm_region_info(int i, uint64_t *base, uint64_t *size);

/* 分配物理页 */
void *WJZKernel_mm_alloc_pages(int order);  /* order=0 → 1页, order=1 → 2页, ... */

/* 释放物理页 */
void WJZKernel_mm_free_pages(void *addr, int order);

/* 物理页总量 / 空闲量 (供 mem 等命令显示)。
 * 原先只有 main.c 用 extern 局部声明顶着, shell.c 也要用, 收进头文件。 */
uint64_t WJZKernel_mm_total_pages(void);
uint64_t WJZKernel_mm_free_pages_count(void);

/* 虚拟内存 (页表管理) */
typedef struct WJZKernel_vmm {
    uint64_t *pml4;         /* 页表基址 (x86_64) */
    uint64_t  brk;          /* 堆顶 */
    uint64_t  stack_top;    /* 栈顶 */
} WJZKernel_vmm_t;

/* 创建地址空间 */
WJZKernel_vmm_t *WJZKernel_vmm_create(void);

/* 映射虚拟地址 */
int WJZKernel_vmm_map(WJZKernel_vmm_t *vmm, uint64_t virt, uint64_t phys,
                uint64_t size, uint32_t flags);

/* 取消映射 */
int WJZKernel_vmm_unmap(WJZKernel_vmm_t *vmm, uint64_t virt, uint64_t size);

/* 用户态 mmap */
#define WJZKERNEL_PROT_NONE   0
#define WJZKERNEL_PROT_READ   1
#define WJZKERNEL_PROT_WRITE  2
#define WJZKERNEL_PROT_EXEC   4

#define WJZKERNEL_MAP_PRIVATE   0x02
#define WJZKERNEL_MAP_SHARED    0x01
#define WJZKERNEL_MAP_FIXED     0x10
#define WJZKERNEL_MAP_ANONYMOUS 0x20

void *WJZKernel_mmap(WJZKernel_vmm_t *vmm, void *addr, WJZKernel_size_t len,
               int prot, int flags, int fd, WJZKernel_off_t offset);

int WJZKernel_munmap(WJZKernel_vmm_t *vmm, void *addr, WJZKernel_size_t len);

/* ═══════════════════════════════════════════════════════════════
 *  进程管理
 * ═══════════════════════════════════════════════════════════════ */

typedef enum {
    WJZKERNEL_TASK_RUNNING,
    WJZKERNEL_TASK_READY,
    WJZKERNEL_TASK_BLOCKED,
    WJZKERNEL_TASK_ZOMBIE,
    WJZKERNEL_TASK_DEAD,
} WJZKernel_task_state_t;

#define WJZKERNEL_MAX_FD 128   /* 内存优化: 每进程最大 fd 数 */
#define WJZKERNEL_MAX_ENV 32    /* 内存优化: 环境变量数 */

typedef struct WJZKernel_task {
    WJZKernel_pid_t         pid;
    WJZKernel_pid_t         ppid;
    WJZKernel_task_state_t  state;
    char              name[64];
    char              exe_path[256];

    /* CPU 上下文 */
    struct {
        uint64_t rax, rbx, rcx, rdx;
        uint64_t rsi, rdi, rbp, rsp;
        uint64_t r8, r9, r10, r11;
        uint64_t r12, r13, r14, r15;
        uint64_t rip, rflags;
        uint64_t cs, ds, es, fs, gs, ss;
    } regs;

    /* 内存 */
    WJZKernel_vmm_t    *vmm;
    uint64_t      stack_base;
    uint64_t      stack_size;

    /* 内核栈: 从环 3 进来时 CPU 用它 (TSS.rsp0)。
     * kstack_rsp 是上次被切走时保存的中断帧位置 —— 切回来就从这个
     * 地址出栈 + iretq。0 表示还没有保存过 (新建任务) 或不使用。 */
    uint64_t      kstack_top;
    uint64_t      kstack_rsp;

    /* true = 运行在环 3 的用户任务 */
    bool          is_user;
    /* 用户态入口 / 栈顶 (仅 is_user) */
    uint64_t      user_entry;
    uint64_t      user_stack_top;
    /* 堆 */
    uint64_t      heap_base;
    uint64_t      heap_size;
    uint64_t      brk;          /* 堆顶 (sys_brk 使用) */

    /* 文件描述符表 */
    struct WJZKernel_vfs_file *fds[WJZKERNEL_MAX_FD];

    /* 信号 */
    uint64_t      signal_mask;
    uint64_t      signal_pending;
    void         *signal_handlers[32];

    /* 调度 */
    int           priority;       /* 0-31, 0=最高 */
    uint64_t      time_slice_ns;
    uint64_t      cpu_time_ns;
    WJZKernel_task_state_t sched_state;

    /* 关系 */
    struct WJZKernel_task *parent;
    struct WJZKernel_task *next_sibling;
    struct WJZKernel_task *first_child;

    /* Linux 兼容 */
    bool          is_linux_elf;
    void         *linux_syscall_handler;
    uint64_t      fs_base;          /* Linux TLS base (arch_prctl ARCH_SET_FS) */
    uint64_t      mmap_base;        /* 匿名 mmap 的下一段虚拟地址 */
    char          cwd[256];
    uint8_t       fpu_state[512] __attribute__((aligned(16)));
    uint64_t      elf_phdr;         /* 装载后的程序头虚拟地址 (for auxv) */
    uint32_t      elf_phent;
    uint32_t      elf_phnum;

    /* 统计 */
    uint64_t      vm_rss_kb;
    uint64_t      create_time;
    uint64_t      exit_code;

    /* 链表 */
    struct WJZKernel_task *sched_next;
    struct WJZKernel_task *hash_next;
} WJZKernel_task_t;

/* 创建进程 */
WJZKernel_task_t *WJZKernel_task_create(const char *path, char *const argv[],
                             char *const envp[]);

/* 退出进程 */
void WJZKernel_task_exit(WJZKernel_task_t *task, int exit_code);
void WJZKernel_task_notify_parent(WJZKernel_task_t *task);

/* 等待子进程 */
WJZKernel_pid_t WJZKernel_task_wait(WJZKernel_pid_t pid, int *status, int options);

/* 发送信号 */
int WJZKernel_task_kill(WJZKernel_pid_t pid, int signal);

/* 把当前正在跑的内核态代码 (shell) 登记成 0 号任务, 让它可以被抢占 */
WJZKernel_task_t *WJZKernel_task_register_kernel(const char *name);

/* 阻塞当前任务, 直到所有子进程结束 */
void WJZKernel_task_wait_all(void);

/* 回收僵尸任务占用的内核栈和页表 (不能在它自己栈上调用) */
void WJZKernel_task_reap(WJZKernel_task_t *task);

/* 获取当前任务 */
WJZKernel_task_t *WJZKernel_task_current(void);

/* 查找任务 */
WJZKernel_task_t *WJZKernel_task_find(WJZKernel_pid_t pid);

/* ═══════════════════════════════════════════════════════════════
 *  VFS (虚拟文件系统)
 * ═══════════════════════════════════════════════════════════════ */

typedef struct WJZKernel_vfs_ops {
    int      (*open)(const char *path, int flags, WJZKernel_mode_t mode, void **out);
    int      (*close)(void *file);
    /* read 带 offset: 以前签名里没有偏移, 于是 ramfs_read 每次从文件头
     * 重新拷, vfs_read 也不推进 fd 的 offset —— `cat` 因此永远读不完
     * (调用方还在 while(n>0)), ELF 装载器每读一块也都从头开始。
     * 现在由 vfs_read 把 fd 的偏移传进来, 返回后按实际读到的字节推进。 */
    WJZKernel_ssize_t (*read)(void *file, void *buf, WJZKernel_size_t count,
                              WJZKernel_off_t offset);
    WJZKernel_ssize_t (*write)(void *file, const void *buf, WJZKernel_size_t count,
                                 WJZKernel_off_t offset);
    WJZKernel_off_t   (*seek)(void *file, WJZKernel_off_t offset, int whence);
    int      (*stat)(const char *path, void *st);
    int      (*mkdir)(const char *path, WJZKernel_mode_t mode);
    int      (*unlink)(const char *path);
    int      (*rename)(const char *old, const char *new);
    int      (*ioctl)(void *file, unsigned long cmd, void *arg);
    void    *(*mmap)(void *file, void *addr, WJZKernel_size_t len,
                     int prot, int flags, WJZKernel_off_t offset);
} WJZKernel_vfs_ops_t;

typedef struct WJZKernel_vfs_mount {
    char              mountpoint[256];
    const char       *fstype;
    WJZKernel_vfs_ops_t    *ops;
    void             *private;
    struct WJZKernel_vfs_mount *next;
} WJZKernel_vfs_mount_t;

typedef struct WJZKernel_vfs_file {
    WJZKernel_vfs_mount_t  *mount;
    void             *private;
    int               flags;
    WJZKernel_off_t         offset;
    int               ref_count;
    char              path[256];
} WJZKernel_vfs_file_t;

/* VFS 初始化 */
void WJZKernel_vfs_init(void);

/* 挂载文件系统 */
int WJZKernel_vfs_mount(const char *fstype, const char *mountpoint, void *data);

/* 打开文件 */
WJZKernel_fd_t WJZKernel_vfs_open(const char *path, int flags, WJZKernel_mode_t mode);

/* 关闭文件 */
int WJZKernel_vfs_close(WJZKernel_fd_t fd);

/* 读文件 */
WJZKernel_ssize_t WJZKernel_vfs_read(WJZKernel_fd_t fd, void *buf, WJZKernel_size_t count);

/* 写文件 */
WJZKernel_ssize_t WJZKernel_vfs_write(WJZKernel_fd_t fd, const void *buf, WJZKernel_size_t count);

/* seek */
WJZKernel_off_t WJZKernel_vfs_seek(WJZKernel_fd_t fd, WJZKernel_off_t offset, int whence);

/* stat */
int WJZKernel_vfs_stat(const char *path, void *st);

/* 给 Linux ABI / CPython 用的小型元数据接口:
 * size = 文件字节数, is_dir = 目录标志, mode = 0777/0666 风格 */
int WJZKernel_vfs_path_info(const char *path, uint64_t *size, int *is_dir, int *mode);
int WJZKernel_vfs_fd_info(WJZKernel_fd_t fd, uint64_t *size, int *is_dir, int *mode);
const char *WJZKernel_vfs_fd_path(WJZKernel_fd_t fd);

/* mkdir */
int WJZKernel_vfs_mkdir(const char *path, WJZKernel_mode_t mode);

/* unlink */
int WJZKernel_vfs_unlink(const char *path);

/* rename */
int WJZKernel_vfs_rename(const char *old, const char *new);

/* ioctl */
int WJZKernel_vfs_ioctl(WJZKernel_fd_t fd, unsigned long cmd, void *arg);

/* ═══════════════════════════════════════════════════════════════
 *  IPC (进程间通信)
 * ═══════════════════════════════════════════════════════════════ */

/* 消息传递 */
typedef struct {
    WJZKernel_pid_t  sender;
    WJZKernel_pid_t  receiver;
    uint32_t   type;
    uint32_t   id;
    void      *data;
    uint32_t   data_len;
} WJZKernel_ipc_message_t;

int WJZKernel_ipc_send(WJZKernel_pid_t to, const WJZKernel_ipc_message_t *msg);
int WJZKernel_ipc_recv(WJZKernel_pid_t from, WJZKernel_ipc_message_t *msg, int timeout_ms);

/* 共享内存 */
typedef struct {
    uint32_t  id;
    void     *addr;
    WJZKernel_size_t size;
    WJZKernel_pid_t owner;
} WJZKernel_shm_t;

uint32_t WJZKernel_shm_create(WJZKernel_size_t size);
void *WJZKernel_shm_attach(uint32_t id);
int WJZKernel_shm_detach(void *addr);

/* 管道 */
int WJZKernel_pipe_create(WJZKernel_fd_t *read_end, WJZKernel_fd_t *write_end);

/* ═══════════════════════════════════════════════════════════════
 *  调度器
 * ═══════════════════════════════════════════════════════════════ */

/* 多级反馈队列调度器 */
typedef struct {
    WJZKernel_task_t *queues[32];    /* 32 个优先级队列 */
    int         current_level;
    uint64_t    time_slice[32]; /* 每级时间片 (ns) */
} WJZKernel_sched_t;

/* 初始化调度器 */
void WJZKernel_sched_init(void);

/* 添加任务到调度 */
void WJZKernel_sched_add(WJZKernel_task_t *task);

/* 从调度移除 */
void WJZKernel_sched_remove(WJZKernel_task_t *task);

/* 调度下一个任务 */
WJZKernel_task_t *WJZKernel_sched_next(void);

/* 时钟中断处理 */
void WJZKernel_sched_tick(void);

/* 主调度循环 (只在没有可运行任务时作为 idle 使用) */
void WJZKernel_sched_run(void);

/* 让出 CPU。内核态与用户态都可以调用 (内部走 int 0x20) */
void WJZKernel_sched_yield(void);

/* 由中断/系统调用入口调用: 传入当前帧的 rsp, 返回下一个任务该用的
 * rsp。两个值相等表示没有切换。 */
uint64_t WJZKernel_sched_switch(uint64_t rsp);

/* 请求在本次中断返回时重新调度 (中断里不能自己切栈) */
void WJZKernel_sched_need_resched(void);

/* 是否有待处理的调度请求 (中断返回前查询) */
int WJZKernel_sched_resched_pending(void);

/* 当前是否没有任何可运行任务 */
int WJZKernel_sched_idle_ready(void);

/* ═══════════════════════════════════════════════════════════════
 *  CPU / 特权级 (cpu.c)
 * ═══════════════════════════════════════════════════════════════ */

/* 装 TSS 并 ltr (必须在 idt_init 之后、任何用户任务之前) */
void WJZKernel_cpu_init(void);

/* 每个任务切换时更新 TSS.rsp0 */
void WJZKernel_tss_set_rsp0(uint64_t rsp0);

/* 内核启动页表的 PML4[0] 项 (内核 4GB 直映射), 供进程页表共享 */
uint64_t WJZKernel_kernel_pml4_entry0(void);

/* 内核 PML4 的物理地址 (内核任务切回来时用) */
uint64_t WJZKernel_cpu_kernel_cr3(void);

/* 加载页表 (物理地址 == 虚拟地址) */
void WJZKernel_cpu_set_cr3(uint64_t pml4_phys);

/* ═══════════════════════════════════════════════════════════════
 *  设备驱动框架
 * ═══════════════════════════════════════════════════════════════ */

typedef enum {
    WJZKERNEL_DEV_DISPLAY,
    WJZKERNEL_DEV_INPUT,
    WJZKERNEL_DEV_STORAGE,
    WJZKERNEL_DEV_NETWORK,
    WJZKERNEL_DEV_AUDIO,
    WJZKERNEL_DEV_SENSOR,
} WJZKernel_dev_type_t;

typedef struct WJZKernel_device {
    WJZKernel_dev_type_t type;
    char           name[64];
    uint32_t       vendor_id;
    uint32_t       device_id;

    /* 设备操作 */
    int  (*probe)(struct WJZKernel_device *dev);
    int  (*open)(struct WJZKernel_device *dev);
    void (*close)(struct WJZKernel_device *dev);
    int  (*ioctl)(struct WJZKernel_device *dev, uint32_t cmd, void *arg);
    void (*isr)(struct WJZKernel_device *dev);  /* 中断处理 */

    void *private;
    struct WJZKernel_device *next;
} WJZKernel_device_t;

/* 注册设备 */
int WJZKernel_device_register(WJZKernel_device_t *dev);

/* 查找设备 */
WJZKernel_device_t *WJZKernel_device_find(WJZKernel_dev_type_t type, int index);

/* ═══════════════════════════════════════════════════════════════
 *  显示驱动 (DRM 直接操作)
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t format;
    void    *map_addr;
    uint32_t fb_id;
    uint32_t handle;
} WJZKernel_framebuffer_t;

typedef struct {
    int                drm_fd;
    uint32_t           crtc_id;
    uint32_t           connector_id;
    WJZKernel_framebuffer_t  fb[2];  /* 双缓冲 */
    int                current_fb;
} WJZKernel_display_t;

/* 初始化显示 */
int WJZKernel_display_init(WJZKernel_display_t *disp);

/* 模式设置 */
int WJZKernel_display_set_mode(WJZKernel_display_t *disp, uint32_t w, uint32_t h, uint32_t hz);

/* 创建帧缓冲 */
int WJZKernel_display_create_fb(WJZKernel_display_t *disp, WJZKernel_framebuffer_t *fb,
                          uint32_t w, uint32_t h);

/* 页面翻转 */
int WJZKernel_display_page_flip(WJZKernel_display_t *disp);

/* ═══════════════════════════════════════════════════════════════
 *  输入驱动 (libinput 替代)
 * ═══════════════════════════════════════════════════════════════ */

typedef enum {
    WJZKERNEL_EVENT_KEY,
    WJZKERNEL_EVENT_TOUCH,
    WJZKERNEL_EVENT_MOUSE,
} WJZKernel_event_type_t;

typedef struct {
    WJZKernel_event_type_t type;
    uint64_t         timestamp_ns;
    union {
        struct { uint32_t keycode; bool pressed; char ch; } key;
        struct { int32_t x, y; uint32_t slot; bool down; } touch;
        struct { int32_t dx, dy; uint32_t buttons; int32_t wheel; int32_t abs_x, abs_y; uint8_t abs; } mouse;
    };
} WJZKernel_input_event_t;

/* 初始化输入 */
int WJZKernel_input_init(void);
/* 读取一个事件 (阻塞) */
int WJZKernel_input_read(WJZKernel_input_event_t *event);

/* 非阻塞轮询 */
int WJZKernel_input_poll(WJZKernel_input_event_t *events, int max_events);

/* PS/2 鼠标专用: 取最早一个鼠标事件。有事件返回 1 并写入 dx / dy / buttons,
 * 队列为空返回 0。(事件同时也会进入 WJZKernel_input_* 队列) */
int WJZKernel_mouse_poll(int *dx, int *dy, uint8_t *buttons);

/* 底层总线读取 (drivers/i2c.c, drivers/usb.c)。
 * 两者都是骨架: i2c_read 失败时必须清零 buf, usb_read 失败时返回 0,
 * 否则 drivers/input.c 会解析未初始化的栈缓冲区。 */
int i2c_read(uint8_t addr, uint8_t *buf, size_t len);
int usb_read(int dev, uint8_t *buf, size_t len);

/* UHCI + USB HID (drivers/usb.c)。0 = 成功, <0 = 没有可用控制器/设备 */
int WJZKernel_usb_init(void);
int WJZKernel_usb_hid_count(void);       /* 已启用的 HID 设备个数 */
int WJZKernel_usb_hid_kind(int idx);     /* 1 = 键盘, 2 = 鼠标, 3 = 绝对坐标数位板/触控, 0 = 空槽 */
int WJZKernel_usb_hid_poll(int idx, uint8_t *out, int max);

/* 从 HID 报告描述符里解析出的绝对坐标字段 (UTM/usb-tablet 这类 proto=0 的设备)。
 * 字段位置以"报告内的位偏移"给出, 0 位起算。 */
typedef struct {
    int btn_off, btn_n;                  /* 按键位偏移 / 位数 */
    int x_off, x_size, x_lmin, x_lmax;
    int y_off, y_size, y_lmin, y_lmax;
    int wheel_off, wheel_size, wheel_lmin, wheel_lmax;  /* 滚轮 (usage 0x38, 有则 >0) */
    int report_id;
} WJZKernel_hid_abs_t;

/* 取某个 HID 槽的绝对坐标布局; 不是绝对指针返回 0 */
int WJZKernel_usb_hid_abs(int idx, WJZKernel_hid_abs_t *out);

/* 空闲时由 input_read 调用: 拉一次 USB 键盘 */
void WJZKernel_input_usb_poll(void);

/* ═══════════════════════════════════════════════════════════════
 *  定时器
 * ═══════════════════════════════════════════════════════════════ */

/* 获取单调时钟 (纳秒) */
/* 中断子系统 (idt.c) */
void WJZKernel_idt_init(void);

/* 当前是否身处中断上下文 (0=普通, >0=中断嵌套中) */
int  WJZKernel_in_interrupt(void);

/* 注册 IRQ0-15 处理函数 (idt.c)。IRQ0 由 timer.c 使用。 */
void irq_register(int irq, void (*handler)(void));

uint64_t WJZKernel_timer_monotonic_ns(void);

/* 获取单调时钟 (秒) */
uint64_t WJZKernel_timer_monotonic_sec(void);

/* 获取实时时钟 */
void WJZKernel_timer_realtime(struct timespec *ts);

/* 睡眠 */
void WJZKernel_timer_sleep_ns(uint64_t ns);
void WJZKernel_timer_sleep_ms(uint64_t ms);

/* 高精度定时器 */
typedef void (*WJZKernel_timer_cb)(void *userdata);

uint32_t WJZKernel_timer_add(uint64_t interval_ns, WJZKernel_timer_cb cb, void *userdata);
void WJZKernel_timer_remove(uint32_t id);

/* 启动 PIT 时钟并打开中断 (timer.c)。必须在 kernel_main 早期调用。 */
void WJZKernel_timer_init(void);

/* 由时钟中断驱动, 检查到期的 WJZKernel_timer_add 定时器 (timer.c) */
void WJZKernel_timer_fire(void);

/* ═══════════════════════════════════════════════════════════════
 *  电源管理
 * ═══════════════════════════════════════════════════════════════ */

#define WJZKERNEL_POWER_REBOOT   1
#define WJZKERNEL_POWER_POWEROFF 2
#define WJZKERNEL_POWER_SUSPEND  3

int WJZKernel_power_action(int action);

/* ═══════════════════════════════════════════════════════════════
 *  内核控制台 (console.c) — VGA 文本模式 80x25
 *
 *  输出同时写屏幕和串口: 屏幕给用户, 串口给模拟器 -serial 调试。
 * ═══════════════════════════════════════════════════════════════ */

/* VGA 16 色 (供 console_set_color 使用) */
#define COL_BLACK          0
#define COL_BLUE           1
#define COL_GREEN          2
#define COL_CYAN           3
#define COL_RED            4
#define COL_MAGENTA        5
#define COL_BROWN          6
#define COL_LIGHTGRAY      7
#define COL_DARKGRAY       8
#define COL_LIGHTBLUE      9
#define COL_LIGHTGREEN     10
#define COL_LIGHTCYAN      11
#define COL_LIGHTRED       12
#define COL_LIGHTMAGENTA   13
#define COL_YELLOW         14
#define COL_WHITE          15

void WJZKernel_console_init(void);
void WJZKernel_console_clear(void);
void WJZKernel_console_set_color(int fg, int bg);

/* 文本光标 (图形模式下自己画的插入符, 等待输入时闪烁):
 * 图形程序 (浏览器/设置页/开机动画) 进来时关掉, 退出时打开。 */
void WJZKernel_console_caret(int on);
int  WJZKernel_console_caret_is_on(void);
/* 1 = 屏幕静音 (全屏图形程序占屏时用), 0 = 正常输出 */
void WJZKernel_console_screen_mute(int on);

/* 把"攒着还没画"的输出立刻刷到屏幕上。
 * 图形模式下长输出是攒够一批再滚屏的 (逐行滚要整屏搬一遍, 太贵),
 * 所以需要立刻看到内容时 (比如要等人敲键盘) 主动调一下。 */
void WJZKernel_console_flush(void);
void WJZKernel_console_putc(char c);
void WJZKernel_console_puts(const char *s);
void WJZKernel_console_printf(const char *fmt, ...);
void WJZKernel_console_get_cursor(int *x, int *y);
void WJZKernel_console_set_cursor(int x, int y);

/* 像素坐标 → 控制台格子; ok=0 表示不在终端文本区内 (标签栏/桌面等) */
void WJZKernel_console_cell_at(int x, int y, int *row, int *col, int *ok);

/* 回滚缓冲: 屏幕行 ↔ 历史行序号 serial; 滚轮; 清空历史 */
void WJZKernel_console_serial_at_row(int row, int *serial, int *ok);
int  WJZKernel_console_current_serial(void);
void WJZKernel_console_wheel(int wheel);
void WJZKernel_console_reset_history(void);

/* 终端可点击区域映射 (click.c): help 命令名 / ls 目录项可点 */
void WJZKernel_click_clear(void);
void WJZKernel_click_drop_before(int min_serial);
void WJZKernel_click_record_cmd(const char *name);
void WJZKernel_click_record_entry(const char *name, int is_dir);
void WJZKernel_click_mouse(int x, int y, uint32_t buttons);

/* 顶部留白: 给标签栏让出最上面 px 像素 (只影响图形模式) */
void WJZKernel_console_set_top_inset(int px);
int  WJZKernel_console_top_inset(void);

/* 阻塞读一个 ASCII 字符 (来自键盘事件队列) */
char WJZKernel_console_getchar(void);

/* ═══════════════════════════════════════════════════════════════
 *  内核终端 (shell.c)
 * ═══════════════════════════════════════════════════════════════ */

void WJZKernel_shell_banner(void);
void WJZKernel_shell(void);            /* 不返回 (poweroff/reboot 除外) */
/* 全屏界面退出、控制台重新出声时补一行提示符。
 * shell 不在等输入 (正跑命令) 时什么也不做。 */
void WJZKernel_shell_repaint(void);

void WJZKernel_shell_prompt(void);

/* cwd 存取 (标签栏按标签保存/恢复工作目录) */
void WJZKernel_shell_cwd_get(char *out, int n);
void WJZKernel_shell_set_cwd(const char *p);

/* 终端点击动作 (shell.c): 把命令填入输入行; 进入目录并刷新列表 */
void WJZKernel_shell_fill_input(const char *cmd);
void WJZKernel_shell_click_dir(const char *name);

/* ═══════════════════════════════════════════════════════════════
 *  终端标签栏 (term.c)
 * ═══════════════════════════════════════════════════════════════ */

void WJZKernel_term_init(void);

/* 鼠标事件 (buttons bit0 = 左键); 内部处理悬停/切换/新建标签 */
void WJZKernel_term_mouse(uint32_t buttons);

/* 切换标签栏配色 (settings.conf 的 theme): 1 = 明亮, 0 = 深色 */
void WJZKernel_term_apply_theme(int light);
int  WJZKernel_term_theme_is_light(void);

/* account.c — 账号注册 / 使用统计 / 检查更新 (和登录无关) */
void        WJZKernel_account_boot(void);
void        WJZKernel_account_register(void);
void        WJZKernel_account_update(void);
void        WJZKernel_account_info(void);
const char *WJZKernel_account_device(void);
int         WJZKernel_account_registered(void);
int         WJZKernel_account_boots(void);
const char *WJZKernel_account_name(void);
void        WJZKernel_account_request(int what);
int         WJZKernel_account_take_after(void);
void        WJZKernel_account_set_endpoint(const char *url);

/* 只查不打印: 0 = 拿到版本号, -1 = 网络不通, -2 = 清单里没有 version。
 * ver/dl/sha 由调用方给缓冲; err 可为 NULL。 */
int         WJZKernel_account_check_update(char *ver, int vcap,
                                           char *dl, int dcap,
                                           char *sha, int scap,
                                           char *err, int ecap);

/* 把更新下载到 /mnt/wjzos-<ver>.iso 并校验 SHA256。
 * prog 可为 NULL; saved 返回落盘路径。0 = 成功且校验通过,
 * -1 = 下载/写盘失败, -2 = SHA256 不一致 (文件已删)。 */
int         WJZKernel_account_download_update(const char *ver, const char *url,
                                              const char *expect_sha,
                                              char *saved, int scap,
                                              char *err, int ecap,
                                              void (*prog)(uint32_t got, uint32_t total));

/* 命令行 `update -d`: 查 + 下 + 校验, 进度打在控制台 */
void        WJZKernel_account_update_download(void);

/* ═══════════════════════════════════════════════════════════════
 *  系统弹窗 / 开机动画 (dialog.c, bootanim.c)
 * ═══════════════════════════════════════════════════════════════ */

#define WJZ_DLG_CLOSED     0   /* Esc / 右上角 */
#define WJZ_DLG_PRIMARY    1   /* 第一个按钮 ("好的") */
#define WJZ_DLG_SECONDARY  2   /* 第二个按钮 ("确定") */
#define WJZ_DLG_HOT        3   /* 正文热词被点了 3 下 (彩蛋) */

/* 模态弹窗: hotword 为正文里可点击的热词, 点满 3 次返回 WJZ_DLG_HOT;
 * hot_clicks 可为 NULL。没有帧缓冲时退回控制台打印并直接返回 1。 */
int  WJZKernel_dialog(const char *title, const char *body,
                      const char *btn1, const char *btn2,
                      const char *hotword, int dark, int *hot_clicks);

/* 无按钮的等待框, 画完立即返回 (不阻塞) */
void WJZKernel_dialog_busy(const char *title, const char *body, int dark);

/* 带进度条的等待框, percent 0–100, 每次重画整个面板 */
void WJZKernel_dialog_progress(const char *title, const char *body,
                               int percent, int dark);

/* 底部短提示, 停留 hold_ms 后返回; 调用方随后自己重画页面 */
void WJZKernel_toast(const char *text, int hold_ms, int dark);

/* 开机动画: 大字 WJZOS + 进度条, 约 1.2 秒; 无帧缓冲时直接返回 */
void WJZKernel_boot_animation(void);

/* 当前标签的行编辑缓冲区与长度 */
char *WJZKernel_term_line(void);
int  *WJZKernel_term_len(void);

/* ═══════════════════════════════════════════════════════════════
 *  中文输入法 (ime.c, libchewing)
 * ═══════════════════════════════════════════════════════════════ */

/* Ctrl+Space 在键盘驱动里映射成这个控制字符 (避开 0x00 修饰键过滤) */
#define WJZKERNEL_KEY_CTRL_SPACE 0x1F

/* 方向键 / 翻页键: ASCII 表里没有对应字符, 用 0x80 以上的哨兵值。
 * 终端会忽略它们 (控制台只处理 ASCII + 输入法), 浏览器用来滚动。 */
#define WJZKERNEL_KEY_UP   0x81
#define WJZKERNEL_KEY_DOWN 0x82
#define WJZKERNEL_KEY_LEFT 0x83
#define WJZKERNEL_KEY_RIGHT 0x84
#define WJZKERNEL_KEY_PGUP 0x85
#define WJZKERNEL_KEY_PGDN 0x86
#define WJZKERNEL_KEY_HOME 0x87
#define WJZKERNEL_KEY_END  0x88

int  WJZKernel_ime_init(void);      /* 0 = 成功 */
int  WJZKernel_ime_feed(int key);   /* 返回要给终端处理的键, 0 = 已吃掉 */
int  WJZKernel_ime_pending(void);   /* 取一个已提交的 UTF-8 字节, 0 = 没有 */
int  WJZKernel_ime_active(void);    /* 输入法是否打开 */

/* 内核堆统计 (heap.c) */
void WJZKernel_heap_stats(size_t *used, size_t *total);

/* ═══════════════════════════════════════════════════════════════
 *  目录遍历 / 挂载表 / 任务遍历 (供 shell 使用)
 * ═══════════════════════════════════════════════════════════════ */

/* 列出 path 下第 index 个条目; 返回 0 成功, 非 0 表示列举结束 */
int WJZKernel_vfs_listdir(const char *path, int index,
                          char *name_out, int name_len, int *is_dir);

/* 路径是否是目录 (1/0)。挂载点在挂载时已建好同名目录节点。 */
int WJZKernel_vfs_is_dir(const char *path);

int WJZKernel_vfs_mount_count(void);
int WJZKernel_vfs_mount_info(int index, const char **fstype,
                             const char **mountpoint);

/* ═══════════════════════════════════════════════════════════════
 *  initrd (cpio newc, 由 bootloader 当 multiboot module 交过来)
 * ═══════════════════════════════════════════════════════════════ */

/* 把内存里的 cpio newc 解到 ramfs; 返回写入的文件数, <0 失败 */
int WJZKernel_initrd_load(uint64_t base, uint64_t size);

/* ═══════════════════════════════════════════════════════════════
 *  块设备 (virtio_blk.c) + 只读 ext2 (ext2.c)
 *
 *  这是这块内核第一套"真的从磁盘读"的存储路径: 之前所有文件系统
 *  都是内存里的 (ramfs/tmpfs/procfs/devfs), 重启等于全部丢失。
 * ═══════════════════════════════════════════════════════════════ */

/* 初始化所有 virtio-blk; 0=至少有一块, <0=一块都没有 */
int      WJZKernel_virtio_blk_init(void);
int      WJZKernel_blk_present(void);

/* 盘数与按盘操作 (多盘: ISO 启动盘 + ext2 数据盘) */
int      WJZKernel_blk_count(void);
int      WJZKernel_blk_data_dev(void);     /* ext2 数据盘, -1 表示没有 */
int      WJZKernel_blk_boot_dev(void);     /* ISO9660 启动盘, -1 表示没有 */
int      WJZKernel_blk_select(int dev);    /* 切换默认盘 */
uint64_t WJZKernel_blk_dev_capacity(int dev);

/* 容量, 单位 512 字节扇区 */
uint64_t WJZKernel_blk_capacity(void);

/* 读扇区 (lba 起 count 个 512 字节); 0=成功 */
int      WJZKernel_blk_read(uint64_t lba, void *buf, uint32_t count);

/* 写扇区; 0=成功 */
int      WJZKernel_blk_write(uint64_t lba, const void *buf, uint32_t count);

int      WJZKernel_blk_read_dev(int dev, uint64_t lba, void *buf, uint32_t count);
int      WJZKernel_blk_write_dev(int dev, uint64_t lba, const void *buf, uint32_t count);

uint64_t WJZKernel_blk_io_errors(void);

/* ISO9660 只读路径查找 (iso9660.c): 返回 extent 的 2048 字节扇区号与文件大小 */
int      WJZKernel_iso_find(const char *path, uint32_t *out_lba, uint32_t *out_size);
int      WJZKernel_iso_read(uint32_t lba, uint32_t size, uint32_t off, void *buf, uint32_t len);

/* A/B 内核槽 (bootslot.c): ISO 当可写启动盘时, 原地写非当前槽 */
int      WJZKernel_bootslot_init(void);
int      WJZKernel_bootslot_ready(void);
char     WJZKernel_bootslot_running(void);
char     WJZKernel_bootslot_next(void);
void     WJZKernel_bootslot_set_running(char letter);
int      WJZKernel_bootslot_begin(char letter, int kind);   /* 0=内核 1=initrd */
int      WJZKernel_bootslot_write(const void *data, uint32_t len);
int      WJZKernel_bootslot_end(void);
void     WJZKernel_bootslot_abort(void);
int      WJZKernel_bootslot_commit(char letter);

/* 把服务器上的内核/initrd 写进非当前 A/B 槽 (account.c) */
int      WJZKernel_account_install_update(char *err, int ecap,
                                          void (*prog)(uint32_t, uint32_t));
/* 装更新时临时静默控制台回显, 免得画到 UI 上 */
void     WJZKernel_account_quiet(int on);

/* 当前上报地址 (完整 http://...), 商店用它拼自己的清单地址 */
const char *WJZKernel_account_endpoint(void);

/* 探测 ext2 超级块; 0=是 ext2 且参数已就绪 */
int      WJZKernel_ext2_probe(void);
int      WJZKernel_ext2_ready(void);
void     WJZKernel_ext2_set_prefix(const char *mountpoint);

/* VFS 挂载 / 列目录 / 判断目录用 */
extern struct WJZKernel_vfs_ops WJZKernel_ext2_ops;
int      WJZKernel_ext2_listdir(const char *path, int index,
                                char *name_out, int name_len, int *is_dir);
int      WJZKernel_ext2_isdir(const char *path);

/* 写路径: 建文件 (整文件写) / 建目录 / 删文件。返回 inode 号, <0 失败 */
int      WJZKernel_ext2_create(const char *path, const void *data,
                               uint32_t size, uint16_t mode);
int      WJZKernel_ext2_mkdir(const char *path);
int      WJZKernel_ext2_unlink(const char *path);

/* 增量写: begin 先按总大小建空 inode, 之后从 0 顺序 write_chunk,
 * end 回写 i_blocks; abort 删掉半成品。 */
int      WJZKernel_ext2_write_begin(const char *path, uint32_t size, uint16_t mode);
int      WJZKernel_ext2_write_chunk(uint32_t off, const void *data, uint32_t len);
int      WJZKernel_ext2_write_end(void);
void     WJZKernel_ext2_write_abort(const char *path);

/* ── SHA-256 (sha256.c): 下载完校验镜像用 ─────────────────────── */
typedef struct {
    uint32_t h[8];
    uint64_t total;              /* 已喂入字节数 */
    uint8_t  buf[64];
    uint32_t n;
} WJZKernel_sha256_ctx;

void WJZKernel_sha256_init(WJZKernel_sha256_ctx *c);
void WJZKernel_sha256_update(WJZKernel_sha256_ctx *c, const void *data, uint32_t len);
void WJZKernel_sha256_final(WJZKernel_sha256_ctx *c, uint8_t out[32]);


int WJZKernel_task_count(void);
WJZKernel_task_t *WJZKernel_task_at(int index);

/* ═══════════════════════════════════════════════════════════════
 *  用户态 (usermode.c / userprog.S)
 *
 *  用户空间放在 PML4[1] 起 (512GB), 内核的 4GB 直映射在 PML4[0],
 *  两者页表项互不重叠 —— 每个进程只换自己的 PML4[1], PML4[0] 复制
 *  自内核, 所以切 CR3 内核依然可见。
 * ═══════════════════════════════════════════════════════════════ */

#define WJZKERNEL_USER_CODE_BASE   0x0000008000400000ULL
#define WJZKERNEL_USER_STACK_TOP   0x0000008800000000ULL
#define WJZKERNEL_USER_STACK_SIZE  (2ULL * 1024 * 1024)

/* 系统调用号 (int 0x80, rax=号, rdi/rsi/rdx/r10 传参; r8=第五参) */
#define WJZKERNEL_SYS_WRITE          0
#define WJZKERNEL_SYS_EXIT           1
#define WJZKERNEL_SYS_YIELD          3
#define WJZKERNEL_SYS_VFS_LISTDIR    13
#define WJZKERNEL_SYS_VFS_ISDIR      14
#define WJZKERNEL_SYS_LOAD_FILE      15
#define WJZKERNEL_SYS_SAVE_FILE      16
#define WJZKERNEL_SYS_EXT2_READY     17
#define WJZKERNEL_SYS_SETTINGS_GET   18
#define WJZKERNEL_SYS_SETTINGS_SET   19
#define WJZKERNEL_SYS_ACCOUNT_GET    20
#define WJZKERNEL_SYS_HTTP_GET       29
#define WJZKERNEL_SYS_NOW_MS         30
#define WJZKERNEL_SYS_NET_READY      31
#define WJZKERNEL_SYS_SERVER         32
#define WJZKERNEL_SYS_HTTP_LAST_INFO 33  /* (err_buf, cap, redirect_out*) -> 最近状态码 */
#define WJZKERNEL_SYS_GUI_ATTACH     40
#define WJZKERNEL_SYS_GUI_SUBMIT     41
#define WJZKERNEL_SYS_GUI_EVENT      42
#define WJZKERNEL_SYS_GUI_CLOSE      43
#define WJZKERNEL_SYS_GUI_ARG        44
#define WJZKERNEL_SYS_GUI_NOTE_OPEN  45
#define WJZKERNEL_SYS_GUI_NOTE_TAKE  46
#define WJZKERNEL_SYS_GUI_REQUEST    47
#define WJZKERNEL_SYS_TLS_VERSION    60
#define WJZKERNEL_SYS_MON_INFO       48
#define WJZKERNEL_SYS_GUI_RUN_PKG    49
#define WJZKERNEL_SYS_GUI_COMMIT     50
#define WJZKERNEL_SYS_GUI_FOCUS_GET  51
#define WJZKERNEL_SYS_GUI_FOCUS_SET  52

/* 起一个用户态演示任务: tag 是它每轮打印的字符 ('A'/'B'...) */
WJZKernel_task_t *WJZKernel_user_spawn(const char *name, char tag);

/* 起一个故意写内核地址的任务, 用来验证缺页保护 */
WJZKernel_task_t *WJZKernel_user_spawn_fault(const char *name);

/* 跑一遍完整演示 (在 shell 里调用, 会阻塞 shell 直到全部结束) */
void WJZKernel_user_demo(void);

/* 把用户地址的字符串复制到内核缓冲, 防越界 (返回长度, <0 失败) */
int WJZKernel_user_read_string(uint64_t uaddr, char *dst, int max);

/* 按长度复制用户缓冲 (dst 容量需为 len+1, 末尾补 0) */
int WJZKernel_user_read_buf(uint64_t uaddr, char *dst, int len);

/* 整段校验: [uaddr, uaddr+len) 是否全在用户已映射页内 (1=合法) */
int WJZKernel_user_range_ok(uint64_t uaddr, uint64_t len);

/* 严格整段读 (有一个字节非法就整体失败, 不截断); 返回 len 或 -1 */
int WJZKernel_user_read_buf_strict(uint64_t uaddr, char *dst, int len);

/* 内核 → 用户, 先整段校验再拷; 返回 len 或 -1 */
int WJZKernel_user_write_buf(uint64_t uaddr, const char *src, int len);

/* ═══════════════════════════════════════════════════════════════
 *  浏览器外壳 (browser.c)
 * ═══════════════════════════════════════════════════════════════ */

/* 进入浏览器界面; 返回时原样恢复终端画面 */
void WJZKernel_browser_run(const char *url);   /* url = NULL 时打开起始页 */

/* ═══════════════════════════════════════════════════════════════
 *  设置页 (settings.c) — 读写 /etc/settings.conf
 * ═══════════════════════════════════════════════════════════════ */

/* 进入设置界面; 退出后恢复原画面。键名与桌面端 wjz-settings 一致 */
void WJZKernel_settings_run(void);
/* 图形桌面：壁纸 + 图标（应用商店 / 设置 / 终端），点「终端」或按 Esc 回命令行 */
void WJZKernel_desktop(void);

/* 开机用: 读一次 /etc/settings.conf (/mnt 优先) 缓存起来;
 * 之后 WJZKernel_settings_boot(key, def) 取某个键的序号值。 */
int  WJZKernel_settings_preload(void);
int  WJZKernel_settings_boot(const char *key, int def);
/* 实时值: 设置页改完立即生效的项 (触控方向等) 用这个 */
int  WJZKernel_settings_live(const char *key, int def);
/* 改一项并立即落盘; val=-1 表示开关翻转 */
int  WJZKernel_settings_set(const char *key, int val);
/* 开发者模式「每帧截图」: 开关打开且画面有变化时保存一张 BMP */
void WJZKernel_frame_tick(void);

/* ═══════════════════════════════════════════════════════════════
 *  屏幕快照 (snap.c) — 行程压缩, 一块缓冲几十 KB 而不是 3MB
 * ═══════════════════════════════════════════════════════════════ */

uint32_t WJZKernel_snap_cap(void);
int WJZKernel_snap_encode(uint8_t *out, uint32_t cap, int y0);
int WJZKernel_snap_decode(const uint8_t *in, uint32_t len, int y0);

/* ═══════════════════════════════════════════════════════════════
 *  内核入口
 * ═══════════════════════════════════════════════════════════════ */

void kernel_main(void);

#endif /* WJZKERNEL_H */
