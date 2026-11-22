/*
 * wjzipc.c — WJZOS 自研 IPC 实现
 *
 * 使用 Unix domain socket 实现消息传递
 * 替代 D-Bus，更轻量、更简单
 */

#include "wjzipc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>
#include <pthread.h>

#define WJZ_IPC_SOCKET_PATH "/tmp/wjz-ipc.sock"
#define WJZ_IPC_MAX_SERVICES 64
#define WJZ_IPC_MAX_SIGNALS  128
#define WJZ_IPC_LISTEN_BACKLOG 16

/* ── 内部状态 ── */

static int g_server_fd = -1;
static int g_client_fd = -1;
static bool g_is_server = false;
static bool g_running = false;
static uint32_t g_next_serial = 1;

/* 服务注册表 */
static struct {
    uint32_t id;
    const char *name;
    wjz_ipc_method_handler_t handler;
    void *userdata;
} g_services[WJZ_IPC_MAX_SERVICES];
static int g_service_count = 0;

/* 信号订阅表 */
static struct {
    uint32_t service_id;
    uint32_t signal_id;
    wjz_ipc_signal_cb cb;
    void *userdata;
} g_signals[WJZ_IPC_MAX_SIGNALS];
static int g_signal_count = 0;

/* 异步调用等待表 */
#define WJZ_IPC_MAX_PENDING 32
static struct {
    uint32_t serial;
    wjz_ipc_reply_cb cb;
    void *userdata;
    bool used;
} g_pending[WJZ_IPC_MAX_PENDING];

/* 互斥锁 */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

/* ── 内部工具 ── */

static uint32_t next_serial(void) {
    return __sync_fetch_and_add(&g_next_serial, 1);
}

static int send_msg(int fd, const wjz_ipc_msg_t *msg) {
    /* 发送 header */
    ssize_t n = write(fd, &msg->header, sizeof(msg->header));
    if (n != sizeof(msg->header)) return -1;

    /* 发送 payload */
    if (msg->header.payload_len > 0 && msg->payload) {
        n = write(fd, msg->payload, msg->header.payload_len);
        if (n != (ssize_t)msg->header.payload_len) return -1;
    }
    return 0;
}

static wjz_ipc_msg_t* recv_msg(int fd) {
    wjz_ipc_msg_t *msg = calloc(1, sizeof(wjz_ipc_msg_t));
    if (!msg) return NULL;

    /* 读 header */
    ssize_t n = read(fd, &msg->header, sizeof(msg->header));
    if (n != sizeof(msg->header)) { free(msg); return NULL; }

    /* 验证 magic */
    if (msg->header.magic != WJZ_IPC_MAGIC) { free(msg); return NULL; }

    /* 读 payload */
    if (msg->header.payload_len > 0) {
        if (msg->header.payload_len > WJZ_IPC_MAX_PAYLOAD) { free(msg); return NULL; }
        msg->payload = malloc(msg->header.payload_len);
        msg->payload_capacity = msg->header.payload_len;
        if (!msg->payload) { free(msg); return NULL; }

        size_t remaining = msg->header.payload_len;
        char *p = msg->payload;
        while (remaining > 0) {
            n = read(fd, p, remaining);
            if (n <= 0) { free(msg->payload); free(msg); return NULL; }
            remaining -= n;
            p += n;
        }
    }

    return msg;
}

/* ═══════════════════════════════════════════════════════════════
 *  消息 API
 * ═══════════════════════════════════════════════════════════════ */

wjz_ipc_msg_t* wjz_ipc_msg_new(wjz_ipc_type_t type,
                                uint32_t service_id,
                                uint32_t method_id) {
    wjz_ipc_msg_t *msg = calloc(1, sizeof(wjz_ipc_msg_t));
    if (!msg) return NULL;

    msg->header.magic = WJZ_IPC_MAGIC;
    msg->header.version = 1;
    msg->header.type = type;
    msg->header.service_id = service_id;
    msg->header.method_id = method_id;
    msg->header.serial = next_serial();

    return msg;
}

void wjz_ipc_msg_free(wjz_ipc_msg_t *msg) {
    if (msg) {
        free(msg->payload);
        free(msg);
    }
}

int wjz_ipc_msg_set_payload(wjz_ipc_msg_t *msg,
                            const void *data, size_t len) {
    if (len > WJZ_IPC_MAX_PAYLOAD) return -1;

    void *p = realloc(msg->payload, len);
    if (!p) return -1;

    msg->payload = p;
    memcpy(msg->payload, data, len);
    msg->header.payload_len = len;
    msg->payload_capacity = len;
    return 0;
}

/* Payload 格式: [uint32_t type][data] 循环
 * type: 0=string, 1=int32, 2=int64
 */

int wjz_ipc_msg_add_string(wjz_ipc_msg_t *msg, const char *str) {
    size_t slen = strlen(str) + 1;
    size_t needed = msg->header.payload_len + sizeof(uint32_t) + sizeof(uint32_t) + slen;

    void *p = realloc(msg->payload, needed);
    if (!p) return -1;
    msg->payload = p;
    msg->payload_capacity = needed;

    char *cur = (char *)msg->payload + msg->header.payload_len;
    *(uint32_t *)cur = 0;  /* type = string */
    cur += sizeof(uint32_t);
    *(uint32_t *)cur = slen;
    cur += sizeof(uint32_t);
    memcpy(cur, str, slen);

    msg->header.payload_len = needed;
    return 0;
}

int wjz_ipc_msg_add_int32(wjz_ipc_msg_t *msg, int32_t val) {
    size_t needed = msg->header.payload_len + sizeof(uint32_t) + sizeof(int32_t);

    void *p = realloc(msg->payload, needed);
    if (!p) return -1;
    msg->payload = p;
    msg->payload_capacity = needed;

    char *cur = (char *)msg->payload + msg->header.payload_len;
    *(uint32_t *)cur = 1;  /* type = int32 */
    cur += sizeof(uint32_t);
    *(int32_t *)cur = val;

    msg->header.payload_len = needed;
    return 0;
}

int wjz_ipc_msg_add_int64(wjz_ipc_msg_t *msg, int64_t val) {
    size_t needed = msg->header.payload_len + sizeof(uint32_t) + sizeof(int64_t);

    void *p = realloc(msg->payload, needed);
    if (!p) return -1;
    msg->payload = p;
    msg->payload_capacity = needed;

    char *cur = (char *)msg->payload + msg->header.payload_len;
    *(uint32_t *)cur = 2;  /* type = int64 */
    cur += sizeof(uint32_t);
    *(int64_t *)cur = val;

    msg->header.payload_len = needed;
    return 0;
}

/* 参数迭代器 */
typedef struct {
    const void *data;
    size_t len;
    size_t offset;
    int index;
} msg_iter_t;

static bool iter_next(msg_iter_t *it, uint32_t *type,
                      const void **val, size_t *vlen) {
    if (it->offset + sizeof(uint32_t) > it->len) return false;

    *type = *(uint32_t *)((char *)it->data + it->offset);
    it->offset += sizeof(uint32_t);

    if (*type == 0) {  /* string */
        if (it->offset + sizeof(uint32_t) > it->len) return false;
        *vlen = *(uint32_t *)((char *)it->data + it->offset);
        it->offset += sizeof(uint32_t);
        if (it->offset + *vlen > it->len) return false;
        *val = (char *)it->data + it->offset;
        it->offset += *vlen;
    } else if (*type == 1) {  /* int32 */
        if (it->offset + sizeof(int32_t) > it->len) return false;
        *val = (char *)it->data + it->offset;
        *vlen = sizeof(int32_t);
        it->offset += sizeof(int32_t);
    } else if (*type == 2) {  /* int64 */
        if (it->offset + sizeof(int64_t) > it->len) return false;
        *val = (char *)it->data + it->offset;
        *vlen = sizeof(int64_t);
        it->offset += sizeof(int64_t);
    } else {
        return false;
    }

    it->index++;
    return true;
}

const char* wjz_ipc_msg_get_string(const wjz_ipc_msg_t *msg, int index) {
    msg_iter_t it = { msg->payload, msg->header.payload_len, 0, -1 };
    uint32_t type; const void *val; size_t vlen;
    while (iter_next(&it, &type, &val, &vlen)) {
        if (it.index == index && type == 0) return (const char *)val;
    }
    return NULL;
}

int32_t wjz_ipc_msg_get_int32(const wjz_ipc_msg_t *msg, int index) {
    msg_iter_t it = { msg->payload, msg->header.payload_len, 0, -1 };
    uint32_t type; const void *val; size_t vlen;
    while (iter_next(&it, &type, &val, &vlen)) {
        if (it.index == index && type == 1) return *(const int32_t *)val;
    }
    return 0;
}

int64_t wjz_ipc_msg_get_int64(const wjz_ipc_msg_t *msg, int index) {
    msg_iter_t it = { msg->payload, msg->header.payload_len, 0, -1 };
    uint32_t type; const void *val; size_t vlen;
    while (iter_next(&it, &type, &val, &vlen)) {
        if (it.index == index && type == 2) return *(const int64_t *)val;
    }
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  服务端 API
 * ═══════════════════════════════════════════════════════════════ */

int wjz_ipc_register(const wjz_ipc_service_t *svc) {
    pthread_mutex_lock(&g_lock);
    if (g_service_count >= WJZ_IPC_MAX_SERVICES) {
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
    g_services[g_service_count].id = svc->service_id;
    g_services[g_service_count].name = svc->name;
    g_services[g_service_count].handler = svc->handler;
    g_services[g_service_count].userdata = svc->userdata;
    g_service_count++;
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int wjz_ipc_unregister(uint32_t service_id) {
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_service_count; i++) {
        if (g_services[i].id == service_id) {
            g_services[i] = g_services[--g_service_count];
            pthread_mutex_unlock(&g_lock);
            return 0;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return -1;
}

/* ═══════════════════════════════════════════════════════════════
 *  客户端 API
 * ═══════════════════════════════════════════════════════════════ */

int wjz_ipc_call(uint32_t service_id, uint32_t method_id,
                 const wjz_ipc_msg_t *request,
                 wjz_ipc_msg_t **reply) {
    if (g_client_fd < 0) return -1;

    /* 构造请求 */
    wjz_ipc_msg_t *req = wjz_ipc_msg_new(WJZ_IPC_METHOD_CALL, service_id, method_id);
    if (request && request->payload) {
        wjz_ipc_msg_set_payload(req, request->payload, request->header.payload_len);
    }

    /* 发送 */
    if (send_msg(g_client_fd, req) != 0) {
        wjz_ipc_msg_free(req);
        return -1;
    }
    uint32_t serial = req->header.serial;
    wjz_ipc_msg_free(req);

    /* 等待回复 */
    wjz_ipc_msg_t *rep = recv_msg(g_client_fd);
    if (!rep) return -1;

    if (rep->header.type != WJZ_IPC_METHOD_REPLY ||
        rep->header.reply_serial != serial) {
        wjz_ipc_msg_free(rep);
        return -1;
    }

    *reply = rep;
    return 0;
}

int wjz_ipc_call_async(uint32_t service_id, uint32_t method_id,
                       const wjz_ipc_msg_t *request,
                       wjz_ipc_reply_cb cb, void *userdata) {
    if (g_client_fd < 0) return -1;

    wjz_ipc_msg_t *req = wjz_ipc_msg_new(WJZ_IPC_METHOD_CALL, service_id, method_id);
    if (request && request->payload) {
        wjz_ipc_msg_set_payload(req, request->payload, request->header.payload_len);
    }

    /* 记录到 pending 表 */
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < WJZ_IPC_MAX_PENDING; i++) {
        if (!g_pending[i].used) {
            g_pending[i].serial = req->header.serial;
            g_pending[i].cb = cb;
            g_pending[i].userdata = userdata;
            g_pending[i].used = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_lock);

    int rc = send_msg(g_client_fd, req);
    wjz_ipc_msg_free(req);
    return rc;
}

/* ═══════════════════════════════════════════════════════════════
 *  信号 API
 * ═══════════════════════════════════════════════════════════════ */

int wjz_ipc_signal_connect(uint32_t service_id, uint32_t signal_id,
                           wjz_ipc_signal_cb cb, void *userdata) {
    pthread_mutex_lock(&g_lock);
    if (g_signal_count >= WJZ_IPC_MAX_SIGNALS) {
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
    g_signals[g_signal_count].service_id = service_id;
    g_signals[g_signal_count].signal_id = signal_id;
    g_signals[g_signal_count].cb = cb;
    g_signals[g_signal_count].userdata = userdata;
    g_signal_count++;
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int wjz_ipc_signal_disconnect(uint32_t service_id, uint32_t signal_id,
                              wjz_ipc_signal_cb cb) {
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_signal_count; i++) {
        if (g_signals[i].service_id == service_id &&
            g_signals[i].signal_id == signal_id &&
            g_signals[i].cb == cb) {
            g_signals[i] = g_signals[--g_signal_count];
            pthread_mutex_unlock(&g_lock);
            return 0;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return -1;
}

int wjz_ipc_signal_emit(uint32_t service_id, uint32_t signal_id,
                        const wjz_ipc_msg_t *msg) {
    /* 通知所有本地订阅者 */
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_signal_count; i++) {
        if (g_signals[i].service_id == service_id &&
            g_signals[i].signal_id == signal_id) {
            g_signals[i].cb(msg, g_signals[i].userdata);
        }
    }
    pthread_mutex_unlock(&g_lock);

    /* 如果是服务端，广播给所有连接的客户端 */
    if (g_is_server && g_client_fd >= 0) {
        wjz_ipc_msg_t *sig = wjz_ipc_msg_new(WJZ_IPC_SIGNAL, service_id, signal_id);
        if (msg && msg->payload) {
            wjz_ipc_msg_set_payload(sig, msg->payload, msg->header.payload_len);
        }
        send_msg(g_client_fd, sig);
        wjz_ipc_msg_free(sig);
    }

    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  消息处理
 * ═══════════════════════════════════════════════════════════════ */

static void handle_incoming(wjz_ipc_msg_t *msg) {
    switch (msg->header.type) {
    case WJZ_IPC_METHOD_CALL: {
        /* 查找服务处理 */
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < g_service_count; i++) {
            if (g_services[i].id == msg->header.service_id) {
                wjz_ipc_method_handler_t handler = g_services[i].handler;
                void *ud = g_services[i].userdata;
                pthread_mutex_unlock(&g_lock);

                wjz_ipc_msg_t *reply = NULL;
                handler(msg, &reply, ud);

                if (reply) {
                    reply->header.type = WJZ_IPC_METHOD_REPLY;
                    reply->header.reply_serial = msg->header.serial;
                    send_msg(g_client_fd, reply);
                    wjz_ipc_msg_free(reply);
                }
                wjz_ipc_msg_free(msg);
                return;
            }
        }
        pthread_mutex_unlock(&g_lock);
        break;
    }

    case WJZ_IPC_METHOD_REPLY: {
        /* 匹配异步调用 */
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < WJZ_IPC_MAX_PENDING; i++) {
            if (g_pending[i].used &&
                g_pending[i].serial == msg->header.reply_serial) {
                wjz_ipc_reply_cb cb = g_pending[i].cb;
                void *ud = g_pending[i].userdata;
                g_pending[i].used = false;
                pthread_mutex_unlock(&g_lock);
                cb(msg, ud);
                wjz_ipc_msg_free(msg);
                return;
            }
        }
        pthread_mutex_unlock(&g_lock);
        break;
    }

    case WJZ_IPC_SIGNAL: {
        /* 分发给订阅者 */
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < g_signal_count; i++) {
            if (g_signals[i].service_id == msg->header.service_id &&
                g_signals[i].signal_id == msg->header.method_id) {
                g_signals[i].cb(msg, g_signals[i].userdata);
            }
        }
        pthread_mutex_unlock(&g_lock);
        break;
    }

    default:
        break;
    }

    wjz_ipc_msg_free(msg);
}

/* ═══════════════════════════════════════════════════════════════
 *  事件循环
 * ═══════════════════════════════════════════════════════════════ */

int wjz_ipc_fd(void) {
    return g_is_server ? g_server_fd : g_client_fd;
}

int wjz_ipc_dispatch(void) {
    int fd = wjz_ipc_fd();
    if (fd < 0) return -1;

    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    if (poll(&pfd, 1, 0) <= 0) return 0;

    wjz_ipc_msg_t *msg = recv_msg(fd);
    if (!msg) return -1;

    handle_incoming(msg);
    return 1;
}

int wjz_ipc_run(void) {
    g_running = true;
    while (g_running) {
        int fd = wjz_ipc_fd();
        if (fd < 0) break;

        struct pollfd pfd = { .fd = fd, .events = POLLIN };
        int ret = poll(&pfd, 1, 1000);
        if (ret < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (ret == 0) continue;

        wjz_ipc_msg_t *msg = recv_msg(fd);
        if (!msg) break;

        handle_incoming(msg);
    }
    return 0;
}

void wjz_ipc_quit(void) {
    g_running = false;
}

/* ═══════════════════════════════════════════════════════════════
 *  初始化
 * ═══════════════════════════════════════════════════════════════ */

int wjz_ipc_init(void) {
    g_client_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (g_client_fd < 0) return -1;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, WJZ_IPC_SOCKET_PATH, sizeof(addr.sun_path) - 1);

    if (connect(g_client_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(g_client_fd);
        g_client_fd = -1;
        return -1;
    }

    /* 非阻塞 */
    fcntl(g_client_fd, F_SETFL, O_NONBLOCK);

    g_is_server = false;
    return 0;
}

int wjz_ipc_init_server(void) {
    unlink(WJZ_IPC_SOCKET_PATH);

    g_server_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (g_server_fd < 0) return -1;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, WJZ_IPC_SOCKET_PATH, sizeof(addr.sun_path) - 1);

    if (bind(g_server_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(g_server_fd);
        g_server_fd = -1;
        return -1;
    }

    if (listen(g_server_fd, WJZ_IPC_LISTEN_BACKLOG) != 0) {
        close(g_server_fd);
        g_server_fd = -1;
        return -1;
    }

    g_is_server = true;
    return 0;
}

void wjz_ipc_shutdown(void) {
    if (g_client_fd >= 0) { close(g_client_fd); g_client_fd = -1; }
    if (g_server_fd >= 0) { close(g_server_fd); g_server_fd = -1; }
    unlink(WJZ_IPC_SOCKET_PATH);
    g_running = false;
}
