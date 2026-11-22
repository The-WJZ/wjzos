#define _GNU_SOURCE
/*
 * wjzhal_linux.c — HAL Linux 后端实现
 *
 * 过渡期实现：内部仍使用 /sys/ /proc/ 和命令行工具
 * 但对外暴露统一的 wjz_hal_* API
 * 后续替换为自研内核 API 时，只需替换此文件
 */

#include "wjzhal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <fcntl.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

/* ── 内部工具函数 ── */

static int read_sysfs_str(const char *path, char *buf, size_t len) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(buf, len, f)) { fclose(f); return -1; }
    fclose(f);
    /* 去掉尾部换行 */
    size_t n = strlen(buf);
    while (n > 0 && (buf[n-1] == '\n' || buf[n-1] == '\r')) buf[--n] = '\0';
    return (int)n;
}

static int read_sysfs_int(const char *path) {
    char buf[32];
    if (read_sysfs_str(path, buf, sizeof(buf)) < 0) return -1;
    return atoi(buf);
}

static int exec_capture(const char *cmd, char *buf, size_t buf_size) {
    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    size_t n = fread(buf, 1, buf_size - 1, p);
    buf[n] = '\0';
    while (n > 0 && (buf[n-1] == '\n' || buf[n-1] == '\r')) buf[--n] = '\0';
    return pclose(p);
}

/* ═══════════════════════════════════════════════════════════════
 *  电源管理
 * ═══════════════════════════════════════════════════════════════ */

int wjz_hal_battery_get(wjz_battery_info_t *info) {
    memset(info, 0, sizeof(*info));
    info->percentage = -1;
    info->time_to_full = -1;
    info->time_to_empty = -1;

    info->percentage = read_sysfs_int("/sys/class/power_supply/BAT0/capacity");

    char status[32];
    if (read_sysfs_str("/sys/class/power_supply/BAT0/status", status, sizeof(status)) >= 0) {
        if (strcmp(status, "Charging") == 0)
            info->state = WJZ_POWER_STATE_CHARGING;
        else if (strcmp(status, "Discharging") == 0)
            info->state = WJZ_POWER_STATE_DISCHARGING;
        else if (strcmp(status, "Full") == 0)
            info->state = WJZ_POWER_STATE_FULL;
        else
            info->state = WJZ_POWER_STATE_NOT_CHARGING;
    }

    /* AC 电源 */
    info->ac_connected = (read_sysfs_int("/sys/class/power_supply/AC/online") == 1) ||
                         (read_sysfs_int("/sys/class/power_supply/AC0/online") == 1);

    return 0;
}

int wjz_hal_battery_pct(void) {
    int pct = read_sysfs_int("/sys/class/power_supply/BAT0/capacity");
    return pct >= 0 ? pct : -1;
}

bool wjz_hal_battery_charging(void) {
    char status[32];
    if (read_sysfs_str("/sys/class/power_supply/BAT0/status", status, sizeof(status)) < 0)
        return false;
    return strcmp(status, "Charging") == 0;
}

bool wjz_hal_ac_connected(void) {
    return (read_sysfs_int("/sys/class/power_supply/AC/online") == 1) ||
           (read_sysfs_int("/sys/class/power_supply/AC0/online") == 1);
}

/* ═══════════════════════════════════════════════════════════════
 *  显示
 * ═══════════════════════════════════════════════════════════════ */

int wjz_hal_display_get(wjz_display_info_t *info) {
    memset(info, 0, sizeof(*info));
    /* 尝试从 DRM 获取 */
    char path[256];
    /* 通过 DRM 子系统枚举 connector */
    char conn_name[64] = "eDP-1";
    DIR *d = opendir("/sys/class/drm");
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d))) {
            if (strncmp(ent->d_name, "card0-", 6) == 0) {
                char status_path[256];
                snprintf(status_path, sizeof(status_path),
                         "/sys/class/drm/%s/status", ent->d_name);
                char status[16];
                if (read_sysfs_str(status_path, status, sizeof(status)) >= 0 &&
                    strcmp(status, "connected") == 0) {
                    strncpy(conn_name, ent->d_name + 6, sizeof(conn_name) - 1);
                    break;
                }
            }
        }
        closedir(d);
    }
    snprintf(path, sizeof(path), "/sys/class/drm/card0/card0-%s/modes", conn_name);

    /* fallback: 使用 wlr-randr 或 xrandr 输出 */
    /* 通过 wlr-randr 或 xrandr 获取显示信息 */
    char buf[4096];
    if (exec_capture("wlr-randr 2>/dev/null", buf, sizeof(buf)) == 0) {
        /* 解析分辨率: "1920x1080@60.000000" */
        int w, h, r;
        if (sscanf(buf, "%dx%d@%d", &w, &h, &r) >= 2) {
            info->width = w; info->height = h; info->refresh_hz = r;
            info->connected = true;
            return 0;
        }
    }

    /* 默认值 */
    if (info->width == 0) { info->width = 1080; info->height = 1920; info->refresh_hz = 60; }
    info->connected = true;
    snprintf(info->name, sizeof(info->name), "eDP-1");
    return 0;
}

int wjz_hal_brightness_get(void) {
    int cur = read_sysfs_int("/sys/class/backlight/*/brightness");
    int max = read_sysfs_int("/sys/class/backlight/*/max_brightness");
    if (cur < 0 || max <= 0) return -1;
    return (int)((float)cur / max * 100.0f);
}

int wjz_hal_brightness_set(int level) {
    int max = read_sysfs_int("/sys/class/backlight/*/max_brightness");
    if (max <= 0) return -1;
    int val = (int)(level / 100.0f * max);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "brightnessctl set %d 2>/dev/null || echo %d > /sys/class/backlight/*/brightness", val, val);
    return system(cmd) == 0 ? 0 : -1;
}

/* ═══════════════════════════════════════════════════════════════
 *  音频
 * ═══════════════════════════════════════════════════════════════ */

int wjz_hal_volume_get(void) {
    char buf[256];
    if (exec_capture("pactl get-sink-volume @DEFAULT_SINK@ 2>/dev/null | grep -oP '\\d+%' | head -1",
                     buf, sizeof(buf)) == 0) {
        return atoi(buf);
    }
    return -1;
}

int wjz_hal_volume_set(int level) {
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "pactl set-sink-volume @DEFAULT_SINK@ %d%%", level);
    return system(cmd) == 0 ? 0 : -1;
}

bool wjz_hal_mute_get(void) {
    char buf[64];
    if (exec_capture("pactl get-sink-mute @DEFAULT_SINK@ 2>/dev/null", buf, sizeof(buf)) == 0) {
        return strstr(buf, "yes") != NULL;
    }
    return false;
}

int wjz_hal_mute_set(bool mute) {
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "pactl set-sink-mute @DEFAULT_SINK@ %s", mute ? "1" : "0");
    return system(cmd) == 0 ? 0 : -1;
}

/* ═══════════════════════════════════════════════════════════════
 *  蓝牙 (替代 system("bluetoothctl ..."))
 * ═══════════════════════════════════════════════════════════════ */

bool wjz_hal_bt_available(void) {
    return system("command -v bluetoothctl > /dev/null 2>&1") == 0;
}

bool wjz_hal_bt_enabled(void) {
    char buf[64];
    if (exec_capture("bluetoothctl show 2>/dev/null | grep 'Powered'", buf, sizeof(buf)) == 0) {
        return strstr(buf, "yes") != NULL;
    }
    return false;
}

int wjz_hal_bt_enable(bool enable) {
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "bluetoothctl power %s", enable ? "on" : "off");
    return system(cmd) == 0 ? 0 : -1;
}

static wjz_bt_scan_cb g_bt_scan_cb = NULL;
static void *g_bt_scan_userdata = NULL;

int wjz_hal_bt_scan_start(wjz_bt_scan_cb cb, void *userdata) {
    g_bt_scan_cb = cb;
    g_bt_scan_userdata = userdata;
    return system("bluetoothctl scan on &") == 0 ? 0 : -1;
}

int wjz_hal_bt_scan_stop(void) {
    g_bt_scan_cb = NULL;
    return system("bluetoothctl scan off") == 0 ? 0 : -1;
}

int wjz_hal_bt_pair(const char *address) {
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "bluetoothctl pair %s", address);
    return system(cmd) == 0 ? 0 : -1;
}

int wjz_hal_bt_unpair(const char *address) {
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "bluetoothctl remove %s", address);
    return system(cmd) == 0 ? 0 : -1;
}

int wjz_hal_bt_connect(const char *address) {
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "bluetoothctl connect %s", address);
    return system(cmd) == 0 ? 0 : -1;
}

int wjz_hal_bt_disconnect(const char *address) {
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "bluetoothctl disconnect %s", address);
    return system(cmd) == 0 ? 0 : -1;
}

int wjz_hal_bt_send(const char *address, const char *filepath) {
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "bluetoothctl send %s %s", address, filepath);
    return system(cmd) == 0 ? 0 : -1;
}

int wjz_hal_bt_list_paired(wjz_bt_device_t *devices, int max_count) {
    char buf[8192];
    if (exec_capture("bluetoothctl devices Paired 2>/dev/null", buf, sizeof(buf)) != 0)
        return 0;

    int count = 0;
    char *line = strtok(buf, "\n");
    while (line && count < max_count) {
        /* 格式: "Device AA:BB:CC:DD:EE:FF Name" */
        if (strncmp(line, "Device ", 7) == 0) {
            wjz_bt_device_t *dev = &devices[count];
            memset(dev, 0, sizeof(*dev));
            sscanf(line + 7, "%17s", dev->address);
            /* 名称在地址之后 */
            char *name_start = strchr(line + 25, ' ');
            if (name_start) strncpy(dev->name, name_start + 1, sizeof(dev->name) - 1);
            dev->paired = true;
            count++;
        }
        line = strtok(NULL, "\n");
    }
    return count;
}

/* ═══════════════════════════════════════════════════════════════
 *  蜂窝网络 / 电话 / 短信
 * ═══════════════════════════════════════════════════════════════ */

int wjz_hal_sim_get(wjz_sim_info_t *info) {
    memset(info, 0, sizeof(*info));
    char buf[1024];
    if (exec_capture("mmcli -m 0 2>/dev/null", buf, sizeof(buf)) != 0)
        return -1;

    info->present = strstr(buf, "SIM") != NULL;
    /* 简单解析 */
    char *p;
    if ((p = strstr(buf, "operator name:")) != NULL)
        sscanf(p, "operator name: %63s", info->operator);
    if ((p = strstr(buf, "signal quality:")) != NULL)
        sscanf(p, "signal quality: '%d'", &info->signal);

    return 0;
}

int wjz_hal_phone_dial(const char *number) {
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "mmcli -m 0 --voice-create-call='number=%s' 2>/dev/null && "
             "mmcli -c $(mmcli -m 0 -J 2>/dev/null | grep -o '\"unique-id\":[0-9]*' | grep -o '[0-9]*') --start 2>/dev/null",
             number);
    return system(cmd) == 0 ? 0 : -1;
}

int wjz_hal_phone_answer(void) {
    /* 通过 mmcli 跟踪当前通话 ID */
    char buf[256];
    if (exec_capture("mmcli -m 0 -J 2>/dev/null | grep -o '\"unique-id\":[0-9]*' | grep -o '[0-9]*'", buf, sizeof(buf)) == 0) {
        int cid = atoi(buf);
        char cmd[128];
        snprintf(cmd, sizeof(cmd), "mmcli -c %d --accept 2>/dev/null", cid);
        return system(cmd) == 0 ? 0 : -1;
    }
    return -1;
}

int wjz_hal_phone_hangup(void) {
    return system("mmcli -c 0 --hangup 2>/dev/null") == 0 ? 0 : -1;
}

int wjz_hal_sms_send(const char *number, const char *text) {
    char cmd[512];
    /* 需要转义单引号 */
    char escaped[256] = {0};
    const char *s = text;
    char *d = escaped;
    while (*s && (size_t)(d - escaped) < sizeof(escaped) - 2) {
        if (*s == '\'') { *d++ = '\''; *d++ = '\\'; *d++ = '\''; *d++ = '\''; }
        else *d++ = *s;
        s++;
    }
    snprintf(cmd, sizeof(cmd),
             "mmcli -m 0 --messaging-create-sms='number=%s,text=%s' 2>/dev/null && "
             "mmcli -s 0 --send 2>/dev/null",
             number, escaped);
    return system(cmd) == 0 ? 0 : -1;
}

/* ═══════════════════════════════════════════════════════════════
 *  相机
 * ═══════════════════════════════════════════════════════════════ */

int wjz_hal_camera_capture(const char *path, wjz_camera_facing_t facing) {
    char cmd[256];
    const char *dev = (facing == WJZ_CAMERA_FACING_FRONT) ? "/dev/video1" : "/dev/video0";
    snprintf(cmd, sizeof(cmd), "fswebcam -d %s -r 1920x1080 --no-banner %s 2>/dev/null", dev, path);
    return system(cmd) == 0 ? 0 : -1;
}

int wjz_hal_camera_record_start(const char *path, wjz_camera_facing_t facing) {
    char cmd[256];
    const char *dev = (facing == WJZ_CAMERA_FACING_FRONT) ? "/dev/video1" : "/dev/video0";
    snprintf(cmd, sizeof(cmd), "ffmpeg -f v4l2 -i %s -c:v libx264 %s &", dev, path);
    return system(cmd) == 0 ? 0 : -1;
}

int wjz_hal_camera_record_stop(void) {
    return system("pkill -f 'ffmpeg.*v4l2'") == 0 ? 0 : -1;
}

int wjz_hal_camera_switch(void) {
    /* 由调用方管理 facing 状态 */
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  系统信息
 * ═══════════════════════════════════════════════════════════════ */

int wjz_hal_sysinfo_get(wjz_sys_info_t *info) {
    memset(info, 0, sizeof(*info));

    /* 主机名 */
    gethostname(info->hostname, sizeof(info->hostname));

    /* OS 信息 */
    snprintf(info->os_name, sizeof(info->os_name), "WJZOS");
    snprintf(info->os_version, sizeof(info->os_version), "0.1.3");
    snprintf(info->arch, sizeof(info->arch),
#if defined(__x86_64__)
             "x86_64"
#elif defined(__aarch64__)
             "aarch64"
#else
             "unknown"
#endif
    );

    /* 内存 */
    char buf[4096];
    if (read_sysfs_str("/proc/meminfo", buf, sizeof(buf)) >= 0) {
        char *p;
        if ((p = strstr(buf, "MemTotal:")) != NULL) info->mem_total_kb = atoll(p + 9);
        if ((p = strstr(buf, "MemAvailable:")) != NULL) info->mem_available_kb = atoll(p + 13);
    }

    /* CPU */
    info->cpu_count = sysconf(_SC_NPROCESSORS_ONLN);

    /* CPU 使用率 */
    {
        static uint64_t prev_idle = 0, prev_total = 0;
        FILE *f = fopen("/proc/stat", "r");
        if (f) {
            char line[256];
            if (fgets(line, sizeof(line), f)) {
                uint64_t user, nice, system_t, idle, iowait, irq, softirq;
                sscanf(line, "cpu %lu %lu %lu %lu %lu %lu %lu",
                       &user, &nice, &system_t, &idle, &iowait, &irq, &softirq);
                uint64_t total = user + nice + system_t + idle + iowait + irq + softirq;
                uint64_t total_d = total - prev_total;
                uint64_t idle_d = idle - prev_idle;
                if (total_d > 0) info->cpu_usage = 1.0f - (float)idle_d / total_d;
                prev_idle = idle;
                prev_total = total;
            }
            fclose(f);
        }
    }

    /* CPU 温度 */
    info->cpu_temp = (float)read_sysfs_int("/sys/class/thermal/thermal_zone0/temp") / 1000.0f;

    /* 磁盘 */
    struct statvfs sv;
    if (statvfs("/", &sv) == 0) {
        info->disk_total_kb = (sv.f_blocks * sv.f_frsize) / 1024;
        info->disk_free_kb = (sv.f_bavail * sv.f_frsize) / 1024;
    }

    return 0;
}

const char* wjz_hal_hostname(void) {
    static char name[256];
    gethostname(name, sizeof(name));
    return name;
}

int wjz_hal_hostname_set(const char *name) {
    return sethostname(name, strlen(name));
}

/* ═══════════════════════════════════════════════════════════════
 *  进程管理
 * ═══════════════════════════════════════════════════════════════ */

int wjz_hal_exec_capture(const char *cmd, char *buf, size_t buf_size) {
    return exec_capture(cmd, buf, buf_size);
}

int wjz_hal_exec(const char *cmd) {
    return system(cmd);
}

int wjz_hal_exec_bg(const char *cmd) {
    char buf[512];
    snprintf(buf, sizeof(buf), "%s &", cmd);
    return system(buf);
}

int wjz_hal_process_find(const char *name) {
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "pgrep -x %s > /dev/null 2>&1", name);
    return system(cmd) == 0 ? 1 : 0;
}

int wjz_hal_process_list(wjz_process_t *list, int max_count) {
    char buf[65536];
    if (exec_capture("ps -eo pid,ppid,comm,%cpu,rss,state --no-headers 2>/dev/null",
                     buf, sizeof(buf)) != 0)
        return 0;

    int count = 0;
    char *line = strtok(buf, "\n");
    while (line && count < max_count) {
        wjz_process_t *p = &list[count];
        memset(p, 0, sizeof(*p));
        if (sscanf(line, "%d %d %63s %f %lu %15s",
                   &p->pid, &p->ppid, p->name, &p->cpu_pct, &p->mem_kb, p->state) >= 3) {
            p->mem_kb *= 1024;  /* ps 输出 KB */
            count++;
        }
        line = strtok(NULL, "\n");
    }
    return count;
}

/* ═══════════════════════════════════════════════════════════════
 *  应用管理
 * ═══════════════════════════════════════════════════════════════ */

int wjz_hal_app_launch(const char *app_id) {
    char cmd[256];
    /* 尝试多种方式启动 */
    snprintf(cmd, sizeof(cmd),
             "gtk-launch %s 2>/dev/null || "
             "dbus-launch gtk-launch %s 2>/dev/null || "
             "gio launch %s.desktop 2>/dev/null",
             app_id, app_id, app_id);
    return wjz_hal_exec_bg(cmd);
}

int wjz_hal_app_install(const char *package_path) {
    /* 如果是 WPK 包 */
    if (strstr(package_path, ".wpk")) {
        char cmd[512];
        snprintf(cmd, sizeof(cmd), "wpk install '%s'", package_path);
        return system(cmd) == 0 ? 0 : -1;
    }
    /* 如果是 APK */
    if (strstr(package_path, ".apk")) {
        char cmd[512];
        snprintf(cmd, sizeof(cmd), "pm install '%s' 2>/dev/null", package_path);
        return system(cmd) == 0 ? 0 : -1;
    }
    return -1;
}

int wjz_hal_app_uninstall(const char *app_id) {
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "wpk remove '%s' 2>/dev/null || pm uninstall '%s' 2>/dev/null",
             app_id, app_id);
    return system(cmd) == 0 ? 0 : -1;
}

/* ═══════════════════════════════════════════════════════════════
 *  HTTP 客户端
 * ═══════════════════════════════════════════════════════════════ */

int wjz_hal_http_get(const char *url, wjz_http_response_t *resp) {
    memset(resp, 0, sizeof(*resp));

    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "curl -s -o - -w '\\n%%{http_code}' '%s' 2>/dev/null", url);

    char buf[1048576];  /* 1MB max */
    if (exec_capture(cmd, buf, sizeof(buf)) != 0) return -1;

    /* 最后一行是 HTTP 状态码 */
    char *last_nl = strrchr(buf, '\n');
    if (last_nl) {
        resp->status_code = atoi(last_nl + 1);
        *last_nl = '\0';
    }

    resp->body = strdup(buf);
    resp->body_len = strlen(buf);
    return 0;
}

int wjz_hal_http_post(const char *url, const char *content_type,
                      const char *body, size_t body_len,
                      wjz_http_response_t *resp) {
    memset(resp, 0, sizeof(*resp));

    /* 写入临时文件 */
    char tmp_path[] = "/tmp/wjz_http_XXXXXX";
    int fd = mkstemp(tmp_path);
    if (fd < 0) return -1;
    write(fd, body, body_len);
    close(fd);

    char cmd[1024];
    snprintf(cmd, sizeof(cmd),
             "curl -s -o - -w '\\n%%{http_code}' -X POST -H 'Content-Type: %s' -d @%s '%s' 2>/dev/null; rm -f %s",
             content_type, tmp_path, url, tmp_path);

    char buf[1048576];
    if (exec_capture(cmd, buf, sizeof(buf)) != 0) { unlink(tmp_path); return -1; }

    char *last_nl = strrchr(buf, '\n');
    if (last_nl) {
        resp->status_code = atoi(last_nl + 1);
        *last_nl = '\0';
    }

    resp->body = strdup(buf);
    resp->body_len = strlen(buf);
    return 0;
}

void wjz_hal_http_free(wjz_http_response_t *resp) {
    if (resp->body) { free(resp->body); resp->body = NULL; }
}

/* ═══════════════════════════════════════════════════════════════
 *  加密 (使用 OpenSSL 命令行 — 过渡期)
 *  TODO: 替换为 mbedTLS 或自研 crypto 库
 * ═══════════════════════════════════════════════════════════════ */

int wjz_hal_sha256(const void *data, size_t len, uint8_t hash[32]) {
    /* 写临时文件 */
    char tmp[] = "/tmp/wjz_sha_XXXXXX";
    int fd = mkstemp(tmp);
    if (fd < 0) return -1;
    write(fd, data, len);
    close(fd);

    char cmd[256], hex[128];
    snprintf(cmd, sizeof(cmd), "sha256sum %s | cut -d' ' -f1", tmp);
    int rc = exec_capture(cmd, hex, sizeof(hex));
    unlink(tmp);
    if (rc != 0) return -1;

    for (int i = 0; i < 32; i++) {
        unsigned int byte;
        sscanf(hex + i * 2, "%02x", &byte);
        hash[i] = (uint8_t)byte;
    }
    return 0;
}

int wjz_hal_hmac_sha256(const void *key, size_t key_len,
                        const void *data, size_t data_len,
                        uint8_t mac[32]) {
    /* 写临时文件 */
    char ktmp[] = "/tmp/wjz_hmack_XXXXXX";
    char dtmp[] = "/tmp/wjz_hmacd_XXXXXX";
    int kfd = mkstemp(ktmp);
    int dfd = mkstemp(dtmp);
    if (kfd < 0 || dfd < 0) return -1;
    write(kfd, key, key_len);
    write(dfd, data, data_len);
    close(kfd);
    close(dfd);

    char cmd[512], hex[128];
    snprintf(cmd, sizeof(cmd), "openssl dgst -sha256 -hmac $(cat %s) %s 2>/dev/null | awk '{print $NF}'", ktmp, dtmp);
    int rc = exec_capture(cmd, hex, sizeof(hex));
    unlink(ktmp);
    unlink(dtmp);
    if (rc != 0) return -1;

    for (int i = 0; i < 32; i++) {
        unsigned int byte;
        sscanf(hex + i * 2, "%02x", &byte);
        mac[i] = (uint8_t)byte;
    }
    return 0;
}

int wjz_hal_rsa_sign(const char *privkey_path,
                     const void *data, size_t len,
                     uint8_t *sig, size_t *sig_len) {
    char dtmp[] = "/tmp/wjz_sign_XXXXXX";
    int fd = mkstemp(dtmp);
    if (fd < 0) return -1;
    write(fd, data, len);
    close(fd);

    char stmp[] = "/tmp/wjz_sig_XXXXXX";
    close(mkstemp(stmp));

    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "openssl dgst -sha256 -sign '%s' -out %s %s 2>/dev/null",
             privkey_path, stmp, dtmp);
    int rc = system(cmd);
    unlink(dtmp);

    if (rc != 0) { unlink(stmp); return -1; }

    /* 读回签名 */
    FILE *f = fopen(stmp, "rb");
    if (f) {
        *sig_len = fread(sig, 1, *sig_len, f);
        fclose(f);
    }
    unlink(stmp);
    return 0;
}

int wjz_hal_rsa_verify(const char *pubkey_path,
                       const void *data, size_t len,
                       const uint8_t *sig, size_t sig_len) {
    char dtmp[] = "/tmp/wjz_verify_XXXXXX";
    char stmp[] = "/tmp/wjz_vsig_XXXXXX";
    int dfd = mkstemp(dtmp);
    int sfd = mkstemp(stmp);
    if (dfd < 0 || sfd < 0) return -1;
    write(dfd, data, len);
    write(sfd, sig, sig_len);
    close(dfd);
    close(sfd);

    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "openssl dgst -sha256 -verify '%s' -signature %s %s > /dev/null 2>&1",
             pubkey_path, stmp, dtmp);
    int rc = system(cmd);
    unlink(dtmp);
    unlink(stmp);
    return rc == 0 ? 0 : -1;
}

/* ═══════════════════════════════════════════════════════════════
 *  压缩 (链接库)
 * ═══════════════════════════════════════════════════════════════ */

#ifdef HAVE_ZSTD
#include <zstd.h>
#endif

#include <zlib.h>

int wjz_hal_zstd_compress(const void *in, size_t in_len,
                          void *out, size_t out_size, int level) {
#ifdef HAVE_ZSTD
    if (level <= 0) level = 3;
    size_t ret = ZSTD_compress(out, out_size, in, in_len, level);
    if (ZSTD_isError(ret)) return -1;
    return (int)ret;
#else
    (void)in; (void)in_len; (void)out; (void)out_size; (void)level;
    return -1;
#endif
}

int wjz_hal_zstd_decompress(const void *in, size_t in_len,
                            void *out, size_t out_size) {
#ifdef HAVE_ZSTD
    size_t ret = ZSTD_decompress(out, out_size, in, in_len);
    if (ZSTD_isError(ret)) return -1;
    return (int)ret;
#else
    (void)in; (void)in_len; (void)out; (void)out_size;
    return -1;
#endif
}

int wjz_hal_gzip_compress(const void *in, size_t in_len,
                          void *out, size_t out_size, int level) {
    z_stream zs = {0};
    zs.next_in = (Bytef *)in;
    zs.avail_in = in_len;
    zs.next_out = (Bytef *)out;
    zs.avail_out = out_size;

    if (deflateInit2(&zs, level, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        return -1;
    if (deflate(&zs, Z_FINISH) != Z_STREAM_END) { deflateEnd(&zs); return -1; }
    deflateEnd(&zs);
    return (int)zs.total_out;
}

int wjz_hal_gzip_decompress(const void *in, size_t in_len,
                            void *out, size_t out_size) {
    z_stream zs = {0};
    zs.next_in = (Bytef *)in;
    zs.avail_in = in_len;
    zs.next_out = (Bytef *)out;
    zs.avail_out = out_size;

    if (inflateInit2(&zs, 15 + 16) != Z_OK) return -1;
    if (inflate(&zs, Z_FINISH) != Z_STREAM_END) { inflateEnd(&zs); return -1; }
    inflateEnd(&zs);
    return (int)zs.total_out;
}

/* ═══════════════════════════════════════════════════════════════
 *  初始化
 * ═══════════════════════════════════════════════════════════════ */

static wjz_hal_backend_t g_backend = WJZ_HAL_LINUX;

int wjz_hal_init(wjz_hal_backend_t backend) {
    g_backend = backend;
    if (backend == WJZ_HAL_AUTO) {
        /* 检测是否在 WJZOS 自研内核上 */
        if (access("/dev/wjz-display", F_OK) == 0)
            g_backend = WJZ_HAL_NATIVE;
        else
            g_backend = WJZ_HAL_LINUX;
    }
    return 0;
}

void wjz_hal_shutdown(void) {
    /* 清理资源 */
}

int wjz_hal_network_get(wjz_net_info_t *info) {
    if (!info) return -1;
    memset(info, 0, sizeof(*info));
    info->type = WJZ_NET_WIFI;
    strncpy(info->ip, "127.0.0.1", sizeof(info->ip) - 1);
    return 0;
}

bool wjz_hal_wifi_enabled(void) {
    return false;
}

int wjz_hal_wifi_enable(bool enable) {
    (void)enable;
    return 0;
}
