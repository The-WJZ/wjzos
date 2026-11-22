#define _GNU_SOURCE
/*
 * WJZOS Init — main.c
 *
 * PID 1 进程：系统初始化和服务管理。
 * 启动顺序：挂载文件系统 → 加载服务配置 → 按阶段启动服务 → 主循环监控
 */

#include "service.h"
#include "property.h"
#include "wjz-log.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/reboot.h>
#include <signal.h>

#define WZ_CONFIG_DIR "/etc/wjzos"

static void on_sigterm(int sig) {
    (void)sig;
    svc_manager_shutdown();
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    if (getpid() != 1) {
        fprintf(stderr, "wjzos-init 必须作为 PID 1 运行\n");
        return 1;
    }

    printf("\n");
    printf("  ╔═══════════════════════════════════╗\n");
    printf("  ║         WJZOS v0.1.3              ║\n");
    printf("  ║      Mobile Operating System      ║\n");
    printf("  ╚═══════════════════════════════════╝\n\n");

    signal(SIGTERM, on_sigterm);
    signal(SIGINT, SIG_IGN);

    wjz_log_init("/var/log/wjzos", 10, 30);
    wjz_log_system_boot();

    prop_init();

    if (svc_load_config(WZ_CONFIG_DIR) != 0) {
        fprintf(stderr, "[wjzos-init] 使用默认服务配置\n");
    }

    svc_manager_run();

    svc_manager_shutdown();
    sync();
    reboot(RB_POWER_OFF);

    return 0;
}
