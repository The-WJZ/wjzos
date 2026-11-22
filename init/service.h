/*
 * WJZOS Init — service.h
 *
 * 服务管理器：管理系统服务的生命周期。
 * 支持服务依赖、自动重启、启动阶段管理。
 */

#ifndef WJZ_INIT_SERVICE_H
#define WJZ_INIT_SERVICE_H

#include <stdbool.h>
#include <sys/types.h>

/* ── 服务状态 ── */

typedef enum {
    SVC_STATE_STOPPED,
    SVC_STATE_STARTING,
    SVC_STATE_RUNNING,
    SVC_STATE_STOPPING,
    SVC_STATE_CRASHED,
} ServiceState;

/* ── 服务结构 ── */

typedef struct Service {
    char            *name;          /* 服务名称 */
    char            *exec_path;     /* 可执行文件路径 */
    char            **exec_args;    /* 参数列表 */
    char            **dependencies; /* 依赖服务列表 */

    pid_t           pid;            /* 进程 ID */
    ServiceState    state;          /* 当前状态 */
    int             restart_count;  /* 重启次数 */
    int             max_restarts;   /* 最大重启次数 */
    bool            auto_restart;   /* 崩溃后自动重启 */
    bool            critical;       /* 关键服务（失败则系统停止） */

    int             start_stage;    /* 启动阶段 (1-4) */
    int             stop_order;     /* 停止顺序（数字小的先停止） */

    struct Service  *next;          /* 链表 */
} Service;

/* ── 服务管理器 API ── */

/**
 * 从配置目录加载服务定义
 * @param config_dir 配置目录路径 (如 /etc/wjzos)
 * @return 0 成功, -1 失败
 */
int svc_load_config(const char *config_dir);

/**
 * 查找服务
 * @param name 服务名称
 * @return 服务指针，未找到返回 NULL
 */
Service *svc_find(const char *name);

/**
 * 启动服务
 * @param svc 服务指针
 * @return 0 成功, -1 失败
 */
int svc_start(Service *svc);

/**
 * 停止服务
 * @param svc 服务指针
 * @return 0 成功, -1 失败
 */
int svc_stop(Service *svc);

/**
 * 重启服务
 * @param svc 服务指针
 * @return 0 成功, -1 失败
 */
int svc_restart(Service *svc);

/**
 * 运行服务管理器主循环
 * 按阶段启动服务，监控子进程
 */
void svc_manager_run(void);

/**
 * 关闭所有服务并退出
 */
void svc_manager_shutdown(void);

/**
 * 获取服务状态
 * @param svc 服务指针
 * @return 当前状态
 */
ServiceState svc_get_state(const Service *svc);

#endif /* WJZ_INIT_SERVICE_H */
