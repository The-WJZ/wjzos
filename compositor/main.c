/*
 * WJZOS Compositor — main.c
 *
 * Entry point.  Replaces Sway as the Wayland compositor.
 *
 * Usage:
 *   wjzos-compositor [--config /etc/wjzos/compositor.json]
 *   WAYLAND_DISPLAY=wayland-1 wjzos-compositor
 *
 * Environment:
 *   WLR_DRM_DEVICES     — DRM device path (default: auto)
 *   WLR_BACKENDS        — backend priority (drm,wayland,x11)
 *   XKB_DEFAULT_LAYOUT  — keyboard layout (default: cn)
 */

#include "server.h"

#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <unistd.h>
#include <getopt.h>
#include <string.h>

static volatile sig_atomic_t quit = 0;

static void sig_handler(int sig) {
    (void)sig;
    quit = 1;
}

static void print_banner(void) {
    fprintf(stderr,
        "\n"
        "  ╔═══════════════════════════════════╗\n"
        "  ║   WJZOS Compositor v0.1.3         ║\n"
        "  ║   Wayland · DRM · wlroots         ║\n"
        "  ╚═══════════════════════════════════╝\n"
        "\n"
    );
}

int main(int argc, char *argv[]) {
    print_banner();

    /* Parse args */
    const char *config_path = "/etc/wjzos/compositor.json";
    static struct option long_opts[] = {
        {"config", required_argument, 0, 'c'},
        {"help",   no_argument,       0, 'h'},
        {0, 0, 0, 0}
    };
    int opt;
    while ((opt = getopt_long(argc, argv, "c:h", long_opts, NULL)) != -1) {
        switch (opt) {
        case 'c': config_path = optarg; break;
        case 'h':
            fprintf(stderr, "Usage: %s [--config path]\n", argv[0]);
            return 0;
        default:
            return 1;
        }
    }

    /* 设置通用默认值 */
    setenv("XKB_DEFAULT_LAYOUT", "cn", 0);
    setenv("XKB_DEFAULT_MODEL", "pc105", 0);

    /* Signals */
    signal(SIGINT,  sig_handler);
    signal(SIGTERM, sig_handler);
    signal(SIGPIPE, SIG_IGN);

    /* Init server */
    struct wjz_server server = {0};
    server.config_path = strdup(config_path);

    if (wjz_server_init(&server) != 0) {
        fprintf(stderr, "[compositor] 初始化失败\n");
        return 1;
    }

    /* Tell boot animation we're ready */
    unlink("/tmp/wjzos_boot_done");
    FILE *done = fopen("/tmp/wjzos_boot_done", "w");
    if (done) { fprintf(done, "1"); fclose(done); }

    fprintf(stderr, "[compositor] 运行中 (WAYLAND_DISPLAY=%s)\n",
            getenv("WAYLAND_DISPLAY") ?: "?");

    /* Main loop */
    wjz_server_run(&server);

    /* Cleanup */
    wjz_server_fini(&server);
    free(server.config_path);

    fprintf(stderr, "[compositor] 已退出\n");
    return 0;
}
