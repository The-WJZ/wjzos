/*
 * wjzipc.h — WJZOS 自研轻量 IPC
 *
 * 替代 D-Bus，用于 Shell 组件间通信
 * 支持：服务注册、消息发送/接收、信号广播、事件轮询
 */

#ifndef WJZIPC_H
#define WJZIPC_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ═══════════════════════════════════════════════════════════════
 *  消息类型
 * ═══════════════════════════════════════════════════════════════ */

typedef enum {
    WJZ_IPC_METHOD_CALL   = 1,   /* 请求-响应 */
    WJZ_IPC_METHOD_REPLY  = 2,
    WJZ_IPC_SIGNAL        = 3,   /* 广播信号 */
    WJZ_IPC_PROPERTY_GET  = 4,   /* 属性读取 */
    WJZ_IPC_PROPERTY_SET  = 5,   /* 属性设置 */
    WJZ_IPC_PROPERTY_CHANGED = 6,
} wjz_ipc_type_t;

/* ═══════════════════════════════════════════════════════════════
 *  预定义服务 ID
 * ═══════════════════════════════════════════════════════════════ */

#define WJZ_SVC_NONE          0
#define WJZ_SVC_POWER         1    /* 电源管理服务 */
#define WJZ_SVC_BLUETOOTH     2    /* 蓝牙服务 */
#define WJZ_SVC_NETWORK       3    /* 网络服务 */
#define WJZ_SVC_DISPLAY       4    /* 显示服务 */
#define WJZ_SVC_AUDIO         5    /* 音频服务 */
#define WJZ_SVC_PHONE         6    /* 电话服务 */
#define WJZ_SVC_SMS           7    /* 短信服务 */
#define WJZ_SVC_CAMERA        8    /* 相机服务 */
#define WJZ_SVC_NOTIFICATION  9    /* 通知服务 */
#define WJZ_SVC_MEDIA         10   /* 媒体播放服务 (替代 MPRIS) */
#define WJZ_SVC_INPUT         11   /* 输入法服务 */
#define WJZ_SVC_CLIPBOARD     12   /* 剪贴板服务 */
#define WJZ_SVC_LOCATION      13   /* 定位服务 */
#define WJZ_SVC_UPDATER       14   /* 更新服务 */
#define WJZ_SVC_PERMISSION    15   /* 权限管理服务 */
#define WJZ_SVC_APP_MANAGER   16   /* 应用管理服务 */
#define WJZ_SVC_USER_START    100  /* 用户自定义服务起始 ID */

/* ═══════════════════════════════════════════════════════════════
 *  消息头
 * ═══════════════════════════════════════════════════════════════ */

#define WJZ_IPC_MAGIC  0x574A5A00  /* "WJZ\0" */
#define WJZ_IPC_MAX_PAYLOAD  (1024 * 1024)  /* 1MB */

typedef struct __attribute__((packed)) {
    uint32_t magic;           /* WJZ_IPC_MAGIC */
    uint16_t version;         /* 协议版本 */
    uint16_t type;            /* wjz_ipc_type_t */
    uint32_t service_id;      /* 目标服务 */
    uint32_t method_id;       /* 方法/信号 ID */
    uint32_t serial;          /* 请求序列号 (用于匹配 reply) */
    uint32_t reply_serial;    /* 回复对应的请求序列号 */
    uint32_t payload_len;     /* payload 长度 */
    /* 紧跟 payload_len 字节的 payload */
} wjz_ipc_header_t;

/* ═══════════════════════════════════════════════════════════════
 *  消息
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    wjz_ipc_header_t header;
    void            *payload;     /* 可变长 payload */
    size_t           payload_capacity;
} wjz_ipc_msg_t;

/* 创建消息 */
wjz_ipc_msg_t* wjz_ipc_msg_new(wjz_ipc_type_t type,
                                uint32_t service_id,
                                uint32_t method_id);

/* 释放消息 */
void wjz_ipc_msg_free(wjz_ipc_msg_t *msg);

/* 设置 payload */
int wjz_ipc_msg_set_payload(wjz_ipc_msg_t *msg,
                            const void *data, size_t len);

/* 添加字符串参数 */
int wjz_ipc_msg_add_string(wjz_ipc_msg_t *msg, const char *str);

/* 添加整数参数 */
int wjz_ipc_msg_add_int32(wjz_ipc_msg_t *msg, int32_t val);

/* 添加 64 位整数 */
int wjz_ipc_msg_add_int64(wjz_ipc_msg_t *msg, int64_t val);

/* 从 payload 解析参数 */
const char* wjz_ipc_msg_get_string(const wjz_ipc_msg_t *msg, int index);
int32_t     wjz_ipc_msg_get_int32(const wjz_ipc_msg_t *msg, int index);
int64_t     wjz_ipc_msg_get_int64(const wjz_ipc_msg_t *msg, int index);

/* ═══════════════════════════════════════════════════════════════
 *  服务端 API
 * ═══════════════════════════════════════════════════════════════ */

/* 方法处理回调 */
typedef void (*wjz_ipc_method_handler_t)(
    const wjz_ipc_msg_t *request,
    wjz_ipc_msg_t **reply,
    void *userdata
);

/* 服务描述 */
typedef struct {
    uint32_t service_id;
    const char *name;
    wjz_ipc_method_handler_t handler;
    void *userdata;
} wjz_ipc_service_t;

/* 注册服务 */
int wjz_ipc_register(const wjz_ipc_service_t *svc);

/* 注销服务 */
int wjz_ipc_unregister(uint32_t service_id);

/* ═══════════════════════════════════════════════════════════════
 *  客户端 API
 * ═══════════════════════════════════════════════════════════════ */

/* 同步方法调用 (阻塞等待回复) */
int wjz_ipc_call(uint32_t service_id, uint32_t method_id,
                 const wjz_ipc_msg_t *request,
                 wjz_ipc_msg_t **reply);

/* 异步方法调用 */
typedef void (*wjz_ipc_reply_cb)(const wjz_ipc_msg_t *reply, void *userdata);

int wjz_ipc_call_async(uint32_t service_id, uint32_t method_id,
                       const wjz_ipc_msg_t *request,
                       wjz_ipc_reply_cb cb, void *userdata);

/* ═══════════════════════════════════════════════════════════════
 *  信号 (广播)
 * ═══════════════════════════════════════════════════════════════ */

/* 信号监听回调 */
typedef void (*wjz_ipc_signal_cb)(const wjz_ipc_msg_t *msg, void *userdata);

/* 订阅信号 */
int wjz_ipc_signal_connect(uint32_t service_id, uint32_t signal_id,
                           wjz_ipc_signal_cb cb, void *userdata);

/* 取消订阅 */
int wjz_ipc_signal_disconnect(uint32_t service_id, uint32_t signal_id,
                              wjz_ipc_signal_cb cb);

/* 发送信号 (仅服务端) */
int wjz_ipc_signal_emit(uint32_t service_id, uint32_t signal_id,
                        const wjz_ipc_msg_t *msg);

/* ═══════════════════════════════════════════════════════════════
 *  事件循环集成
 * ═══════════════════════════════════════════════════════════════ */

/* 获取 IPC 文件描述符 (用于 poll/epoll/select) */
int wjz_ipc_fd(void);

/* 处理一个待处理的消息 (非阻塞) */
int wjz_ipc_dispatch(void);

/* 主循环 (阻塞, 直到 wjz_ipc_quit()) */
int wjz_ipc_run(void);

/* 退出主循环 */
void wjz_ipc_quit(void);

/* 与 GLib 主循环集成 (可选) */
#ifdef GLIB_H
void wjz_ipc_attach_glib(GMainContext *ctx);
#endif

/* ═══════════════════════════════════════════════════════════════
 *  初始化
 * ═══════════════════════════════════════════════════════════════ */

/* 初始化 IPC 系统 (客户端) */
int wjz_ipc_init(void);

/* 初始化 IPC 系统 (服务端/守护进程) */
int wjz_ipc_init_server(void);

/* 关闭 IPC */
void wjz_ipc_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* WJZIPC_H */
