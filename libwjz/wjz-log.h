#ifndef WJZ_LOG_H
#define WJZ_LOG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

/* ─── 日志级别 ─── */
typedef enum {
    WJZ_LOG_TRACE   = 0,
    WJZ_LOG_DEBUG   = 1,
    WJZ_LOG_INFO    = 2,
    WJZ_LOG_ACTION  = 3,   /* 用户操作 (核心) */
    WJZ_LOG_WARN    = 4,
    WJZ_LOG_ERROR   = 5,
    WJZ_LOG_FATAL   = 6,
} WjzLogLevel;

/* ─── 日志分类 ─── */
typedef enum {
    WJZ_CAT_SYSTEM    = 0,  /* 系统事件 (启动/关机/重启) */
    WJZ_CAT_APP       = 1,  /* 应用操作 (打开/关闭/切换) */
    WJZ_CAT_INPUT     = 2,  /* 输入事件 (点击/滑动/键盘) */
    WJZ_CAT_FILE      = 3,  /* 文件操作 (创建/删除/修改) */
    WJZ_CAT_NET       = 4,  /* 网络操作 (连接/断开/请求) */
    WJZ_CAT_SETTING   = 5,  /* 设置变更 (亮度/音量/Wi-Fi) */
    WJZ_CAT_PKG       = 6,  /* 包管理 (安装/卸载/更新) */
    WJZ_CAT_SECURITY  = 7,  /* 安全事件 (权限/认证) */
    WJZ_CAT_SHELL     = 8,  /* Shell 操作 (通知/启动器) */
    WJZ_CAT_AI        = 9,  /* AI 助手操作 */
    WJZ_CAT_MAX       = 10,
} WjzLogCategory;

/* ─── 日志条目 ─── */
typedef struct {
    uint64_t       id;            /* 自增 ID */
    time_t         timestamp;     /* 时间戳 */
    WjzLogLevel    level;         /* 日志级别 */
    WjzLogCategory category;      /* 分类 */
    const char    *component;     /* 来源组件 (如 "settings", "shell") */
    const char    *action;        /* 操作名称 (如 "open_app", "change_brightness") */
    const char    *detail;        /* 详细信息 (如 "打开终端", "亮度 80%") */
    const char    *user;          /* 操作用户 (如 "wjz") */
    const char    *extra;         /* 额外 JSON 数据 (可选) */
} WjzLogEntry;

/* ─── 初始化与关闭 ─── */

/**
 * 初始化日志系统。
 * log_dir: 日志存储目录 (如 "/var/log/wjzos")
 * max_size_mb: 单个日志文件最大大小 (MB)，超过自动轮转
 * max_files: 最多保留的日志文件数
 * 返回 0=成功, -1=失败。
 */
int wjz_log_init(const char *log_dir, int max_size_mb, int max_files);

/**
 * 关闭日志系统，刷新缓冲区。
 */
void wjz_log_close(void);

/* ─── 写入日志 ─── */

/**
 * 写入一条日志。
 * 这是核心 API，所有日志都通过此函数写入。
 */
void wjz_log_write(WjzLogLevel level, WjzLogCategory category,
                    const char *component, const char *action,
                    const char *detail, const char *extra);

/**
 * 便捷宏：自动填充 __FILE__ 的组件名。
 */
#define wjz_log(level, cat, action, detail) \
    wjz_log_write(level, cat, __FILE__, action, detail, NULL)

#define wjz_log_action(cat, action, detail) \
    wjz_log_write(WJZ_LOG_ACTION, cat, __FILE__, action, detail, NULL)

/* ─── 用户操作快捷宏 ─── */

/* 应用操作 */
#define wjz_log_app_open(app_name) \
    wjz_log_write(WJZ_LOG_ACTION, WJZ_CAT_APP, "shell", "open_app", app_name, NULL)
#define wjz_log_app_close(app_name) \
    wjz_log_write(WJZ_LOG_ACTION, WJZ_CAT_APP, "shell", "close_app", app_name, NULL)
#define wjz_log_app_switch(from, to) \
    wjz_log_write(WJZ_LOG_ACTION, WJZ_CAT_APP, "shell", "switch_app", to, from)

/* 设置变更 */
#define wjz_log_setting_change(setting, value) \
    wjz_log_write(WJZ_LOG_ACTION, WJZ_CAT_SETTING, "settings", setting, value, NULL)

/* 文件操作 */
#define wjz_log_file_op(operation, path) \
    wjz_log_write(WJZ_LOG_ACTION, WJZ_CAT_FILE, "files", operation, path, NULL)

/* 包管理 */
#define wjz_log_pkg_install(pkg) \
    wjz_log_write(WJZ_LOG_ACTION, WJZ_CAT_PKG, "wpk", "install", pkg, NULL)
#define wjz_log_pkg_remove(pkg) \
    wjz_log_write(WJZ_LOG_ACTION, WJZ_CAT_PKG, "wpk", "remove", pkg, NULL)

/* 网络操作 */
#define wjz_log_net_connect(ssid) \
    wjz_log_write(WJZ_LOG_ACTION, WJZ_CAT_NET, "network", "connect", ssid, NULL)
#define wjz_log_net_disconnect(ssid) \
    wjz_log_write(WJZ_LOG_ACTION, WJZ_CAT_NET, "network", "disconnect", ssid, NULL)

/* 安全事件 */
#define wjz_log_auth(user, success) \
    wjz_log_write(WJZ_LOG_ACTION, WJZ_CAT_SECURITY, "auth", \
                  success ? "login_ok" : "login_fail", user, NULL)

/* AI 操作 */
#define wjz_log_ai_query(query) \
    wjz_log_write(WJZ_LOG_ACTION, WJZ_CAT_AI, "ai", "query", query, NULL)
#define wjz_log_ai_action(action, detail) \
    wjz_log_write(WJZ_LOG_ACTION, WJZ_CAT_AI, "ai", action, detail, NULL)

/* 系统事件 */
#define wjz_log_system_boot() \
    wjz_log_write(WJZ_LOG_INFO, WJZ_CAT_SYSTEM, "init", "boot", "系统启动", NULL)
#define wjz_log_system_shutdown() \
    wjz_log_write(WJZ_LOG_INFO, WJZ_CAT_SYSTEM, "init", "shutdown", "系统关机", NULL)
#define wjz_log_system_reboot() \
    wjz_log_write(WJZ_LOG_INFO, WJZ_CAT_SYSTEM, "init", "reboot", "系统重启", NULL)

/* ─── 查询日志 ─── */

/**
 * 日志查询过滤器。
 * 任何字段为 0/NULL 表示不过滤。
 */
typedef struct {
    time_t         time_from;     /* 起始时间 */
    time_t         time_to;       /* 结束时间 */
    WjzLogLevel    min_level;     /* 最低级别 */
    WjzLogCategory category;      /* 分类 (-1=全部) */
    const char    *component;     /* 来源组件 (NULL=全部) */
    const char    *action;        /* 操作名称 (NULL=全部) */
    const char    *search;        /* 全文搜索关键词 */
    int            limit;         /* 最多返回条数 (0=不限) */
} WjzLogFilter;

/**
 * 日志查询回调。返回 true 继续，false 停止。
 */
typedef bool (*WjzLogCallback)(const WjzLogEntry *entry, void *userdata);

/**
 * 查询日志。
 * filter: 过滤条件
 * callback: 每条日志的回调
 * userdata: 传递给回调的用户数据
 * 返回匹配的日志条数。
 */
int wjz_log_query(const WjzLogFilter *filter, WjzLogCallback callback, void *userdata);

/**
 * 获取今日操作统计。
 * 返回各类操作的数量。
 */
typedef struct {
    int total;                     /* 总操作数 */
    int by_category[WJZ_CAT_MAX]; /* 按分类统计 */
    int app_opens;                 /* 应用打开次数 */
    int file_ops;                  /* 文件操作次数 */
    int setting_changes;           /* 设置变更次数 */
    int net_events;                /* 网络事件次数 */
    int pkg_ops;                   /* 包管理操作次数 */
    int ai_queries;                /* AI 查询次数 */
} WjzLogStats;

int wjz_log_get_stats(time_t from, time_t to, WjzLogStats *stats);

/* ─── 日志文件管理 ─── */

/**
 * 手动轮转日志文件。
 */
int wjz_log_rotate(void);

/**
 * 清理超过指定天数的旧日志。
 */
int wjz_log_cleanup(int days);

/**
 * 获取当前日志文件路径。
 */
const char *wjz_log_get_path(void);

/**
 * 获取日志目录总大小 (字节)。
 */
uint64_t wjz_log_get_size(void);

/* ─── 加密导出 ─── */

/**
 * 一键导出加密日志文件。
 * 将所有日志文件打包并用密码加密为单个 .wjzlog 文件。
 * output_path: 输出文件路径 (如 "/tmp/wjzos-logs.wjzlog")
 * password: 加密密码
 * 返回 0=成功, -1=失败。
 */
int wjz_log_export_encrypted(const char *output_path, const char *password);

/**
 * 获取日志文件列表。
 * paths: 输出路径数组 (调用者分配)
 * max: 数组最大容量
 * 返回实际文件数。
 */
int wjz_log_list_files(char paths[][512], int max);

/* ─── 级别/分类名称 ─── */

const char *wjz_log_level_str(WjzLogLevel level);
const char *wjz_log_category_str(WjzLogCategory cat);
const char *wjz_log_category_icon(WjzLogCategory cat);

#endif /* WJZ_LOG_H */
