#define _GNU_SOURCE
/*
 * WJZOS Init — service.c
 *
 * 服务管理器：管理系统服务的生命周期。
 * 支持服务依赖、自动重启、启动阶段管理。
 *
 * 服务配置目录: /etc/wjzos/services/
 * 每个服务一个 .conf 文件:
 *   [Service]
 *   name=udev
 *   exec=/sbin/udev
 *   stage=1
 *   auto_restart=true
 *   critical=true
 *   dependencies=...
 */

#include "service.h"
#include "property.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <time.h>
#include <poll.h>
#include <glib.h>

/* ── 服务链表头 ── */

static Service *service_list = NULL;
static int running = 0;
static int shutdown_requested = 0;

/* ── 启动阶段 ── */

static void boot_stage_1(void);
static void boot_stage_2(void);
static void boot_stage_3(void);
static void boot_stage_4(void);

/* ── 辅助函数 ── */

static char *str_trim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    char *end = s + strlen(s) - 1;
    while (end > s && (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r'))
        *end-- = '\0';
    return s;
}

static char **split_list(const char *s) {
    if (!s || !*s) return NULL;
    int count = 1;
    for (const char *p = s; *p; p++)
        if (*p == ',') count++;
    char **result = calloc(count + 1, sizeof(char *));
    char *copy = strdup(s);
    char *tok = strtok(copy, ",");
    int i = 0;
    while (tok && i < count) {
        result[i++] = strdup(str_trim(tok));
        tok = strtok(NULL, ",");
    }
    free(copy);
    return result;
}

static void free_strv(char **sv) {
    if (!sv) return;
    for (int i = 0; sv[i]; i++) free(sv[i]);
    free(sv);
}

/* ── 从 .conf 文件加载单个服务 ── */

static Service *load_service_file(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return NULL;

    Service *svc = calloc(1, sizeof(Service));
    svc->pid = -1;
    svc->state = SVC_STATE_STOPPED;
    svc->max_restarts = 3;
    svc->start_stage = 3;

    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char *s = str_trim(line);
        if (*s == '#' || *s == '[' || *s == '\0') continue;

        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = str_trim(s);
        char *val = str_trim(eq + 1);

        if (strcmp(key, "name") == 0)
            svc->name = strdup(val);
        else if (strcmp(key, "exec") == 0)
            svc->exec_path = strdup(val);
        else if (strcmp(key, "args") == 0)
            svc->exec_args = split_list(val);
        else if (strcmp(key, "stage") == 0)
            svc->start_stage = atoi(val);
        else if (strcmp(key, "auto_restart") == 0)
            svc->auto_restart = (strcmp(val, "true") == 0 || strcmp(val, "1") == 0);
        else if (strcmp(key, "critical") == 0)
            svc->critical = (strcmp(val, "true") == 0 || strcmp(val, "1") == 0);
        else if (strcmp(key, "max_restarts") == 0)
            svc->max_restarts = atoi(val);
        else if (strcmp(key, "dependencies") == 0)
            svc->dependencies = split_list(val);
        else if (strcmp(key, "stop_order") == 0)
            svc->stop_order = atoi(val);
    }
    fclose(f);

    if (!svc->name) {
        /* 从文件名推断: udev.conf → udev */
        const char *base = strrchr(path, '/');
        if (base) base++; else base = path;
        svc->name = strdup(base);
        char *dot = strrchr(svc->name, '.');
        if (dot) *dot = '\0';
    }

    if (!svc->exec_path) {
        g_warning("[service] 服务 %s 缺少 exec 路径", svc->name);
        free(svc->name);
        free(svc);
        return NULL;
    }

    return svc;
}

/* ── 公共 API ── */

int svc_load_config(const char *config_dir) {
    char services_dir[512];
    snprintf(services_dir, sizeof(services_dir), "%s/services", config_dir);

    DIR *dir = opendir(services_dir);
    if (!dir) {
        /* 尝试直接从 config_dir 加载 */
        dir = opendir(config_dir);
        if (!dir) {
            g_warning("[service] 无法打开配置目录: %s", config_dir);
            return -1;
        }
        snprintf(services_dir, sizeof(services_dir), "%s", config_dir);
    }

    int count = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (!g_str_has_suffix(ent->d_name, ".conf")) continue;

        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", services_dir, ent->d_name);

        Service *svc = load_service_file(path);
        if (svc) {
            svc->next = service_list;
            service_list = svc;
            count++;
            g_print("[service] 加载: %s (阶段 %d, exec=%s)\n",
                    svc->name, svc->start_stage, svc->exec_path);
        }
    }
    closedir(dir);

    g_print("[service] 共加载 %d 个服务\n", count);
    return count > 0 ? 0 : -1;
}

Service *svc_find(const char *name) {
    for (Service *s = service_list; s; s = s->next)
        if (strcmp(s->name, name) == 0) return s;
    return NULL;
}

int svc_start(Service *svc) {
    if (!svc || !svc->exec_path) return -1;

    if (svc->state == SVC_STATE_RUNNING) {
        g_print("[service] %s 已在运行\n", svc->name);
        return 0;
    }

    /* 检查依赖 */
    if (svc->dependencies) {
        for (int i = 0; svc->dependencies[i]; i++) {
            Service *dep = svc_find(svc->dependencies[i]);
            if (!dep || dep->state != SVC_STATE_RUNNING) {
                g_warning("[service] %s 依赖 %s 未就绪",
                          svc->name, svc->dependencies[i]);
                /* 尝试启动依赖 */
                if (dep) svc_start(dep);
            }
        }
    }

    svc->state = SVC_STATE_STARTING;
    g_print("[service] 启动 %s: %s\n", svc->name, svc->exec_path);

    pid_t pid = fork();
    if (pid < 0) {
        g_warning("[service] fork 失败: %s (%s)", svc->name, strerror(errno));
        svc->state = SVC_STATE_CRASHED;
        return -1;
    }

    if (pid == 0) {
        /* 子进程 */
        setsid();

        /* 构建 argv */
        char **argv;
        if (svc->exec_args) {
            int argc = 1;
            for (int i = 0; svc->exec_args[i]; i++) argc++;
            argv = calloc(argc + 1, sizeof(char *));
            argv[0] = svc->exec_path;
            for (int i = 0; svc->exec_args[i]; i++)
                argv[i + 1] = svc->exec_args[i];
        } else {
            argv = calloc(2, sizeof(char *));
            argv[0] = svc->exec_path;
        }

        /* 重定向 stdin/stdout/stderr 到 /dev/null */
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) close(devnull);
        }

        execv(svc->exec_path, argv);
        /* 如果 exec 失败 */
        fprintf(stderr, "[service] execv 失败: %s: %s\n",
                svc->exec_path, strerror(errno));
        _exit(127);
    }

    /* 父进程 */
    svc->pid = pid;
    svc->state = SVC_STATE_RUNNING;
    svc->restart_count = 0;
    g_print("[service] %s 已启动 (PID %d)\n", svc->name, pid);
    return 0;
}

int svc_stop(Service *svc) {
    if (!svc || svc->state != SVC_STATE_RUNNING) return -1;

    g_print("[service] 停止 %s (PID %d)\n", svc->name, svc->pid);
    svc->state = SVC_STATE_STOPPING;

    /* 先发 SIGTERM，给 3 秒优雅退出 */
    if (svc->pid > 0) {
        kill(svc->pid, SIGTERM);

        /* 等待子进程退出 */
        int status;
        for (int i = 0; i < 30; i++) {
            pid_t result = waitpid(svc->pid, &status, WNOHANG);
            if (result > 0) {
                svc->state = SVC_STATE_STOPPED;
                svc->pid = -1;
                return 0;
            }
            usleep(100000); /* 100ms */
        }

        /* 超时，强制 SIGKILL */
        g_warning("[service] %s 未响应 SIGTERM，发送 SIGKILL", svc->name);
        kill(svc->pid, SIGKILL);
        waitpid(svc->pid, &status, 0);
    }

    svc->state = SVC_STATE_STOPPED;
    svc->pid = -1;
    return 0;
}

int svc_restart(Service *svc) {
    if (!svc) return -1;
    svc_stop(svc);
    return svc_start(svc);
}

ServiceState svc_get_state(const Service *svc) {
    return svc ? svc->state : SVC_STATE_STOPPED;
}

/* ── 子进程回收 ── */

/*
 * [FIX] 信号处理中只设置标志，实际处理在主循环的 pause() 返回后。
 * 原实现调用了 g_print/g_warning/sleep/svc_start 等非异步安全函数。
 */
static volatile sig_atomic_t sigchld_received = 0;

static void sigchld_handler(int sig) {
    (void)sig;
    sigchld_received = 1;
}

/* 延迟重启队列：避免在主循环中 sleep 阻塞 PID 1 */
typedef struct PendingRestart {
    Service *svc;
    time_t   trigger_at;     /* unix timestamp when to restart */
    struct PendingRestart *next;
} PendingRestart;

static PendingRestart *pending_restarts = NULL;

static void enqueue_restart(Service *svc, int delay_sec) {
    PendingRestart *pr = calloc(1, sizeof(*pr));
    pr->svc = svc;
    pr->trigger_at = time(NULL) + delay_sec;
    pr->next = pending_restarts;
    pending_restarts = pr;
}

static void process_pending_restarts(void) {
    time_t now = time(NULL);
    PendingRestart **pp = &pending_restarts;
    while (*pp) {
        if (now >= (*pp)->trigger_at) {
            PendingRestart *cur = *pp;
            *pp = cur->next;
            svc_start(cur->svc);
            free(cur);
        } else {
            pp = &(*pp)->next;
        }
    }
}

/* 在主循环中调用的子进程回收函数 (异步安全) */
static void reap_children(void) {
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        /* 找到对应的服务 */
        for (Service *s = service_list; s; s = s->next) {
            if (s->pid == pid) {
                if (WIFEXITED(status)) {
                    int code = WEXITSTATUS(status);
                    if (code == 0) {
                        g_print("[service] %s 正常退出\n", s->name);
                    } else {
                        g_warning("[service] %s 异常退出 (code=%d)", s->name, code);
                    }
                } else if (WIFSIGNALED(status)) {
                    g_warning("[service] %s 被信号 %d 终止",
                              s->name, WTERMSIG(status));
                }

                s->pid = -1;
                s->state = SVC_STATE_CRASHED;

                /* 自动重启：延迟 1 秒，不阻塞主循环 */
                if (s->auto_restart && s->restart_count < s->max_restarts) {
                    s->restart_count++;
                    g_print("[service] %s 自动重启 (%d/%d) - 延迟 1 秒\n",
                            s->name, s->restart_count, s->max_restarts);
                    enqueue_restart(s, 1);
                } else if (s->critical && !shutdown_requested) {
                    g_warning("[service] 关键服务 %s 停止，系统将关闭", s->name);
                    running = 0;
                }
                break;
            }
        }
    }
}

/* ── 启动阶段实现 ── */

static void boot_stage_1(void) {
    g_print("\n[wjzos-init] ════════════════════════════════\n");
    g_print("[wjzos-init]  WJZOS INIT — 阶段 1: 内核服务\n");
    g_print("[wjzos-init] ════════════════════════════════\n\n");

    prop_set("wjzos.boot.stage", "1");

    /* 挂载基础文件系统 */
    if (mount("proc", "/proc", "proc", 0, NULL) != 0)
        g_warning("[wjzos-init] mount /proc 失败 (可能已挂载): %m");
    if (mount("sysfs", "/sys", "sysfs", 0, NULL) != 0)
        g_warning("[wjzos-init] mount /sys 失败 (可能已挂载): %m");
    if (mount("devtmpfs", "/dev", "devtmpfs", 0, NULL) != 0)
        g_warning("[wjzos-init] mount /dev 失败 (可能已挂载): %m");
    mkdir("/dev/pts", 0755);
    if (mount("devpts", "/dev/pts", "devpts", 0, NULL) != 0)
        g_warning("[wjzos-init] mount /dev/pts 失败: %m");
    if (mount("tmpfs", "/tmp", "tmpfs", MS_NOSUID | MS_NODEV, "size=512M") != 0)
        g_warning("[wjzos-init] mount /tmp 失败: %m");

    /* 启动阶段 1 的服务 */
    for (Service *s = service_list; s; s = s->next) {
        if (s->start_stage == 1) svc_start(s);
    }
}

static void boot_stage_2(void) {
    g_print("\n[wjzos-init] ════════════════════════════════\n");
    g_print("[wjzos-init]  WJZOS INIT — 阶段 2: 系统服务\n");
    g_print("[wjzos-init] ════════════════════════════════\n\n");

    prop_set("wjzos.boot.stage", "2");

    for (Service *s = service_list; s; s = s->next) {
        if (s->start_stage == 2) svc_start(s);
    }
}

static void boot_stage_3(void) {
    g_print("\n[wjzos-init] ════════════════════════════════\n");
    g_print("[wjzos-init]  WJZOS INIT — 阶段 3: 用户服务\n");
    g_print("[wjzos-init] ════════════════════════════════\n\n");

    prop_set("wjzos.boot.stage", "3");

    for (Service *s = service_list; s; s = s->next) {
        if (s->start_stage == 3) svc_start(s);
    }
}

static void boot_stage_4(void) {
    g_print("\n[wjzos-init] ════════════════════════════════\n");
    g_print("[wjzos-init]  WJZOS INIT — 阶段 4: 应用服务\n");
    g_print("[wjzos-init] ════════════════════════════════\n\n");

    prop_set("wjzos.boot.stage", "4");

    for (Service *s = service_list; s; s = s->next) {
        if (s->start_stage == 4) svc_start(s);
    }

    /* 通知开机动画系统就绪 */
    FILE *done = fopen("/tmp/wjzos_boot_done", "w");
    if (done) { fprintf(done, "1"); fclose(done); }

    prop_set("wjzos.sys.boot_completed", "1");
    prop_set("wjzos.boot.completed", "1");

    g_print("\n[wjzos-init] ════════════════════════════════\n");
    g_print("[wjzos-init]  WJZOS 启动完成\n");
    g_print("[wjzos-init] ════════════════════════════════\n\n");
}

/* ── 信号处理 ── */

static void on_sigterm(int sig) {
    (void)sig;
    shutdown_requested = 1;
    running = 0;
}

static void on_sigchld(int sig) {
    (void)sig;
    /* 在信号处理中只设置标志，实际处理在主循环 */
}

/* ── 服务管理器主循环 ── */

void svc_manager_run(void) {
    struct sigaction sa_chld = {0};
    sa_chld.sa_handler = sigchld_handler;
    sa_chld.sa_flags = SA_RESTART | SA_NOCLDSTOP;
    sigaction(SIGCHLD, &sa_chld, NULL);

    signal(SIGTERM, on_sigterm);
    signal(SIGINT, on_sigterm);

    running = 1;

    /* 按阶段启动 */
    boot_stage_1();
    boot_stage_2();
    boot_stage_3();
    boot_stage_4();

    /* 主循环：等待子进程事件 */
    while (running) {
        /* [FIX] 使用带超时的 poll 替代 pause，以便处理延迟重启队列 */
        struct pollfd pfd = { .fd = -1, .events = 0 };
        int timeout_ms = 1000; /* 默认 1 秒超时 */

        /* 计算到下一个 pending restart 的最短超时 */
        if (pending_restarts) {
            time_t now = time(NULL);
            time_t earliest = pending_restarts->trigger_at;
            for (PendingRestart *pr = pending_restarts->next; pr; pr = pr->next) {
                if (pr->trigger_at < earliest) earliest = pr->trigger_at;
            }
            long diff_ms = (earliest - now) * 1000;
            if (diff_ms < 50) diff_ms = 50;
            if (diff_ms < timeout_ms) timeout_ms = (int)diff_ms;
        }

        poll(&pfd, 0, timeout_ms);

        if (sigchld_received) {
            sigchld_received = 0;
            reap_children();
        }
        process_pending_restarts();
    }
}

void svc_manager_shutdown(void) {
    if (shutdown_requested) return;
    shutdown_requested = 1;

    g_print("\n[wjzos-init] 正在关闭所有服务...\n");

    /* 按 stop_order 排序后停止（这里简化为反序遍历） */
    /* 先停止高阶段的服务 */
    for (int stage = 4; stage >= 1; stage--) {
        for (Service *s = service_list; s; s = s->next) {
            if (s->start_stage == stage && s->state == SVC_STATE_RUNNING) {
                svc_stop(s);
            }
        }
    }

    g_print("[wjzos-init] 所有服务已停止\n");
}
