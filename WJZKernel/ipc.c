/*
 * ipc.c — WJZOS 内核 IPC
 * 消息传递 + 共享内存 + 管道
 * 替代 Linux 的 pipe/socket/shmget
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

/* ═══════════════════════════════════════════════════════════════
 *  消息队列
 * ═══════════════════════════════════════════════════════════════ */

#define MAX_MSG_QUEUES 32  /* 内存优化: 消息队列数 */
#define MSG_QUEUE_SIZE 32  /* 内存优化: 每队列消息数 */

typedef struct {
    WJZKernel_ipc_message_t messages[MSG_QUEUE_SIZE];
    int head, tail, count;
    WJZKernel_pid_t owner;      /* 创建者 */
    WJZKernel_pid_t receiver;   /* 接收者 (0 = 任意) */
} msg_queue_t;

static msg_queue_t g_queues[MAX_MSG_QUEUES];

static msg_queue_t *find_queue(WJZKernel_pid_t from, WJZKernel_pid_t to) {
    for (int i = 0; i < MAX_MSG_QUEUES; i++) {
        if (g_queues[i].owner == from && g_queues[i].receiver == to)
            return &g_queues[i];
    }
    return NULL;
}

static msg_queue_t *get_or_create_queue(WJZKernel_pid_t from, WJZKernel_pid_t to) {
    msg_queue_t *q = find_queue(from, to);
    if (q) return q;

    for (int i = 0; i < MAX_MSG_QUEUES; i++) {
        if (g_queues[i].owner == 0) {
            g_queues[i].owner = from;
            g_queues[i].receiver = to;
            g_queues[i].head = 0;
            g_queues[i].tail = 0;
            g_queues[i].count = 0;
            return &g_queues[i];
        }
    }
    return NULL;
}

int WJZKernel_ipc_send(WJZKernel_pid_t to, const WJZKernel_ipc_message_t *msg) {
    msg_queue_t *q = get_or_create_queue(msg->sender, to);
    if (!q) return WJZKERNEL_ERR_NOMEM;

    if (q->count >= MSG_QUEUE_SIZE) return WJZKERNEL_ERR_BUSY;

    memcpy(&q->messages[q->tail], msg, sizeof(WJZKernel_ipc_message_t));
    q->tail = (q->tail + 1) % MSG_QUEUE_SIZE;
    q->count++;

    /* 唤醒接收者 */
    WJZKernel_task_t *receiver = WJZKernel_task_find(to);
    if (receiver && receiver->state == WJZKERNEL_TASK_BLOCKED) {
        receiver->state = WJZKERNEL_TASK_READY;
        WJZKernel_sched_add(receiver);
    }

    return WJZKERNEL_OK;
}

int WJZKernel_ipc_recv(WJZKernel_pid_t from, WJZKernel_ipc_message_t *msg, int timeout_ms) {
    WJZKernel_task_t *self = WJZKernel_task_current();
    if (!self) return WJZKERNEL_ERR_INVAL;

    /* 查找来自 from 的消息队列 */
    msg_queue_t *q = find_queue(from, self->pid);
    if (!q && timeout_ms == 0) return WJZKERNEL_ERR_NOENT;

    /* 非阻塞检查 */
    if (q && q->count > 0) {
        memcpy(msg, &q->messages[q->head], sizeof(WJZKernel_ipc_message_t));
        q->head = (q->head + 1) % MSG_QUEUE_SIZE;
        q->count--;
        return WJZKERNEL_OK;
    }

    if (timeout_ms == 0) return WJZKERNEL_ERR_NOENT;

    /* 阻塞等待 */
    self->state = WJZKERNEL_TASK_BLOCKED;
    WJZKernel_sched_remove(self);
    WJZKernel_sched_yield();

    /* 被唤醒后重试 */
    q = find_queue(from, self->pid);
    if (q && q->count > 0) {
        memcpy(msg, &q->messages[q->head], sizeof(WJZKernel_ipc_message_t));
        q->head = (q->head + 1) % MSG_QUEUE_SIZE;
        q->count--;
        return WJZKERNEL_OK;
    }

    return WJZKERNEL_ERR_NOENT;
}

/* ═══════════════════════════════════════════════════════════════
 *  共享内存
 * ═══════════════════════════════════════════════════════════════ */

#define MAX_SHM 32  /* 内存优化: 最大共享内存段 */

/* attach 的虚拟地址分配规则: virt = SHM_VIRT_BASE + id * PAGE_SIZE。
 * detach 要靠它从 addr 反查槽位, 两边必须用同一个常量。 */
#define SHM_VIRT_BASE 0x70000000ULL

static struct {
    uint32_t   id;
    void      *phys_addr;
    WJZKernel_size_t size;
    WJZKernel_pid_t  owner;
    int        ref_count;
} g_shm[MAX_SHM];
static uint32_t g_next_shm_id = 1;

uint32_t WJZKernel_shm_create(WJZKernel_size_t size) {
    (void)size;  /* TODO: 根据 size 分配多页 */
    int slot = -1;
    for (int i = 0; i < MAX_SHM; i++) {
        if (g_shm[i].id == 0) { slot = i; break; }
    }
    if (slot < 0) return 0;

    /* 分配物理页 */
    void *addr = WJZKernel_mm_alloc_pages(0);  /* 简化: 分配 1 页 */
    if (!addr) return 0;
    memset(addr, 0, WJZKERNEL_PAGE_SIZE);

    g_shm[slot].id = g_next_shm_id++;
    g_shm[slot].phys_addr = addr;
    g_shm[slot].size = WJZKERNEL_PAGE_SIZE;
    g_shm[slot].owner = WJZKernel_task_current()->pid;
    g_shm[slot].ref_count = 1;

    return g_shm[slot].id;
}

void *WJZKernel_shm_attach(uint32_t id) {
    for (int i = 0; i < MAX_SHM; i++) {
        if (g_shm[i].id == id) {
            g_shm[i].ref_count++;

            /* 映射到当前任务的地址空间 */
            WJZKernel_task_t *task = WJZKernel_task_current();
            uint64_t virt = SHM_VIRT_BASE + id * WJZKERNEL_PAGE_SIZE;  /* 简化地址分配 */
            WJZKernel_vmm_map(task->vmm, virt, (uint64_t)g_shm[i].phys_addr,
                        g_shm[i].size, WJZKERNEL_PROT_READ | WJZKERNEL_PROT_WRITE | 0x100);
            return (void *)virt;
        }
    }
    return NULL;
}

int WJZKernel_shm_detach(void *addr) {
    WJZKernel_task_t *task = WJZKernel_task_current();
    uint64_t virt = (uint64_t)addr;

    /* 按 attach 的地址规则反查槽位 (virt = SHM_VIRT_BASE + id*PAGE_SIZE)。
     * 原来这里是遍历所有非零槽位各减一次 ref_count, 只要系统里同时存在
     * 两个以上共享内存段, 就会互相错减, 让别处正在用的段被过早释放。 */
    int slot = -1;
    if (virt >= SHM_VIRT_BASE) {
        uint32_t id = (uint32_t)((virt - SHM_VIRT_BASE) / WJZKERNEL_PAGE_SIZE);
        for (int i = 0; i < MAX_SHM; i++) {
            if (g_shm[i].id == id && id != 0) { slot = i; break; }
        }
    }
    if (slot < 0) return WJZKERNEL_ERR_INVAL;

    /* 解映射 (物理页交给下面的引用计数决定何时释放) */
    if (task && task->vmm) {
        WJZKernel_vmm_unmap(task->vmm, virt, g_shm[slot].size);
    }

    /* 只减这一个槽位的引用计数 */
    if (g_shm[slot].ref_count > 0) {
        g_shm[slot].ref_count--;
    }
    if (g_shm[slot].ref_count == 0) {
        WJZKernel_mm_free_pages(g_shm[slot].phys_addr, 0);
        g_shm[slot].id = 0;
    }
    return WJZKERNEL_OK;
}

/* ═══════════════════════════════════════════════════════════════
 *  管道 (替代 Linux pipe)
 * ═══════════════════════════════════════════════════════════════ */

#define PIPE_BUF_SIZE 2048  /* 内存优化: 管道缓冲区 2KB */

typedef struct {
    char     buf[PIPE_BUF_SIZE];
    int      head, tail, count;
    WJZKernel_pid_t reader;
    WJZKernel_pid_t writer;
    bool     closed_read;
    bool     closed_write;
} pipe_t;

#define MAX_PIPES 32  /* 内存优化: 最大管道数 */
static pipe_t g_pipes[MAX_PIPES];

static WJZKernel_ssize_t pipe_read(void *file, void *buf, WJZKernel_size_t count,
                                   WJZKernel_off_t offset) {
    pipe_t *p = file;
    (void)offset;   /* 管道是先进先出, 偏移没有意义 */
    if (p->closed_write && p->count == 0) return 0;  /* EOF */

    /* 等待数据 */
    while (p->count == 0 && !p->closed_write) {
        WJZKernel_task_t *self = WJZKernel_task_current();
        self->state = WJZKERNEL_TASK_BLOCKED;
        WJZKernel_sched_remove(self);
        WJZKernel_sched_yield();
    }

    if (p->count == 0) return 0;

    /* 读取数据 */
    WJZKernel_size_t n = 0;
    uint8_t *out = buf;
    while (n < count && p->count > 0) {
        out[n++] = (uint8_t)p->buf[p->head];
        p->head = (p->head + 1) % PIPE_BUF_SIZE;
        p->count--;
    }

    /* 唤醒写者 */
    WJZKernel_task_t *writer = WJZKernel_task_find(p->writer);
    if (writer && writer->state == WJZKERNEL_TASK_BLOCKED) {
        writer->state = WJZKERNEL_TASK_READY;
        WJZKernel_sched_add(writer);
    }

    return n;
}

static WJZKernel_ssize_t pipe_write(void *file, const void *buf, WJZKernel_size_t count) {
    pipe_t *p = file;
    if (p->closed_read) return -1;

    /* 等待空间 */
    while (p->count >= PIPE_BUF_SIZE) {
        WJZKernel_task_t *self = WJZKernel_task_current();
        self->state = WJZKERNEL_TASK_BLOCKED;
        WJZKernel_sched_remove(self);
        WJZKernel_sched_yield();
    }

    /* 写入数据 */
    WJZKernel_size_t n = 0;
    const uint8_t *in = buf;
    while (n < count && p->count < PIPE_BUF_SIZE) {
        p->buf[p->tail] = in[n++];
        p->tail = (p->tail + 1) % PIPE_BUF_SIZE;
        p->count++;
    }

    /* 唤醒读者 */
    WJZKernel_task_t *reader = WJZKernel_task_find(p->reader);
    if (reader && reader->state == WJZKERNEL_TASK_BLOCKED) {
        reader->state = WJZKERNEL_TASK_READY;
        WJZKernel_sched_add(reader);
    }

    return n;
}

int WJZKernel_pipe_create(WJZKernel_fd_t *read_end, WJZKernel_fd_t *write_end) {
    int slot = -1;
    for (int i = 0; i < MAX_PIPES; i++) {
        if (g_pipes[i].reader == 0) { slot = i; break; }
    }
    if (slot < 0) return WJZKERNEL_ERR_NOMEM;

    pipe_t *p = &g_pipes[slot];
    memset(p, 0, sizeof(*p));
    p->reader = WJZKernel_task_current()->pid;
    p->writer = WJZKernel_task_current()->pid;

    /* 分配两个 fd */
    WJZKernel_task_t *task = WJZKernel_task_current();
    int rfd = -1, wfd = -1;
    for (int i = 0; i < WJZKERNEL_MAX_FD; i++) {
        if (!task->fds[i]) {
            if (rfd < 0) rfd = i;
            else if (wfd < 0) { wfd = i; break; }
        }
    }
    if (rfd < 0 || wfd < 0) return WJZKERNEL_ERR_NOMEM;

    /* 创建两个 vfs_file，共享同一个 pipe */
    extern WJZKernel_vfs_file_t g_files[];
    g_files[rfd].private = p;
    g_files[rfd].ref_count = 1;
    g_files[wfd].private = p;
    g_files[wfd].ref_count = 1;

    task->fds[rfd] = &g_files[rfd];
    task->fds[wfd] = &g_files[wfd];

    *read_end = rfd;
    *write_end = wfd;
    return WJZKERNEL_OK;
}
