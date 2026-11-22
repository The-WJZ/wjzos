/*
 * system-services.c — WJZOS 系统服务层 (改造版)
 *
 * 改造要点：
 * - 所有 system("bluetoothctl ...") → wjz_hal_bt_*()
 * - 所有 /sys/ 读取 → wjz_hal_battery_*() / wjz_hal_sysinfo_*()
 * - 所有 popen("curl ...") → wjz_hal_http_*()
 * - 所有 system("pgrep ...") → wjz_hal_process_find()
 * - D-Bus/MPRIS → wjz_ipc_*()
 */

#include "system-services.h"
#include "wjzhal.h"
#include "wjzipc.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ═══════════════════════════════════════════════════════════════
 *  蓝牙
 * ═══════════════════════════════════════════════════════════════ */

int svc_bt_init(void) {
    wjz_hal_init(WJZ_HAL_AUTO);
    return wjz_hal_bt_available() ? 0 : -1;
}

int svc_bt_power(bool on) {
    return wjz_hal_bt_enable(on);
}

static BtScanCallback g_bt_scan_cb = NULL;
static void *g_bt_scan_userdata = NULL;

static void hal_bt_scan_cb(const wjz_bt_device_t *dev, void *userdata) {
    if (!g_bt_scan_cb || !dev) return;
    BtDevice d = {0};
    strncpy(d.name, dev->name, sizeof(d.name) - 1);
    strncpy(d.address, dev->address, sizeof(d.address) - 1);
    d.rssi = dev->rssi;
    d.paired = dev->paired;
    d.connected = dev->connected;
    d.type = 0;
    g_bt_scan_cb(&d, g_bt_scan_userdata);
}

int svc_bt_scan_start(BtScanCallback cb, void *userdata) {
    g_bt_scan_cb = cb;
    g_bt_scan_userdata = userdata;
    return wjz_hal_bt_scan_start(hal_bt_scan_cb, NULL);
}

int svc_bt_scan_stop(void) {
    return wjz_hal_bt_scan_stop();
}

int svc_bt_pair(const char *address) {
    return wjz_hal_bt_pair(address);
}

int svc_bt_unpair(const char *address) {
    return wjz_hal_bt_unpair(address);
}

int svc_bt_connect(const char *address) {
    return wjz_hal_bt_connect(address);
}

int svc_bt_disconnect(const char *address) {
    return wjz_hal_bt_disconnect(address);
}

int svc_bt_get_devices(BtDevice *out, int max) {
    wjz_bt_device_t devs[32];
    int n = wjz_hal_bt_list_paired(devs, max < 32 ? max : 32);
    for (int i = 0; i < n; i++) {
        strncpy(out[i].name, devs[i].name, sizeof(out[i].name) - 1);
        strncpy(out[i].address, devs[i].address, sizeof(out[i].address) - 1);
        out[i].rssi = devs[i].rssi;
        out[i].paired = devs[i].paired;
        out[i].connected = devs[i].connected;
        out[i].type = 0;
    }
    return n;
}

bool svc_bt_is_powered(void) {
    return wjz_hal_bt_enabled();
}

int svc_bt_send_file(const char *address, const char *path) {
    return wjz_hal_bt_send(address, path);
}

/* ═══════════════════════════════════════════════════════════════
 *  Wi-Fi
 * ═══════════════════════════════════════════════════════════════ */

int svc_wifi_init(void) {
    return 0;
}

int svc_wifi_power(bool on) {
    return wjz_hal_wifi_enable(on);
}

int svc_wifi_scan_start(WifiScanCallback cb, void *userdata) {
    (void)cb; (void)userdata;
    return 0;
}

int svc_wifi_scan_stop(void) {
    return 0;
}

int svc_wifi_connect(const char *ssid, const char *password) {
    (void)ssid; (void)password;
    return 0;
}

int svc_wifi_disconnect(void) {
    return 0;
}

int svc_wifi_forget(const char *ssid) {
    (void)ssid;
    return 0;
}

int svc_wifi_get_networks(WifiNetwork *out, int max) {
    (void)out; (void)max;
    return 0;
}

bool svc_wifi_is_powered(void) {
    return wjz_hal_wifi_enabled();
}

bool svc_wifi_is_connected(void) {
    wjz_net_info_t info;
    if (wjz_hal_network_get(&info) == 0) return info.connected;
    return false;
}

const char *svc_wifi_get_ip(void) {
    static char ip[46] = {0};
    wjz_net_info_t info;
    if (wjz_hal_network_get(&info) == 0) {
        strncpy(ip, info.ip, sizeof(ip) - 1);
        return ip;
    }
    return "";
}

const char *svc_wifi_get_ssid(void) {
    static char ssid[128] = {0};
    wjz_net_info_t info;
    if (wjz_hal_network_get(&info) == 0) {
        strncpy(ssid, info.ssid, sizeof(ssid) - 1);
        return ssid;
    }
    return "";
}

int svc_wifi_get_signal(void) {
    wjz_net_info_t info;
    if (wjz_hal_network_get(&info) == 0) return info.signal;
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  蜂窝网络
 * ═══════════════════════════════════════════════════════════════ */

int svc_cellular_init(void) {
    return 0;
}

int svc_cellular_get_info(CellularInfo *info) {
    if (!info) return -1;
    wjz_sim_info_t sim;
    memset(info, 0, sizeof(*info));
    if (wjz_hal_sim_get(&sim) == 0) {
        info->registered = sim.present;
        strncpy(info->carrier, sim.operator, sizeof(info->carrier) - 1);
        info->signal = sim.signal;
    }
    return 0;
}

int svc_cellular_set_data(bool enabled) {
    (void)enabled;
    return 0;
}

int svc_cellular_get_signal(void) {
    return 0;
}

bool svc_cellular_has_sim(void) {
    wjz_sim_info_t sim;
    return wjz_hal_sim_get(&sim) == 0 && sim.present;
}

const char *svc_cellular_get_number(void) {
    return "";
}

/* ═══════════════════════════════════════════════════════════════
 *  电话
 * ═══════════════════════════════════════════════════════════════ */

int svc_phone_init(void) {
    return 0;
}

int svc_phone_dial(const char *number) {
    return wjz_hal_phone_dial(number);
}

int svc_phone_answer(void) {
    return wjz_hal_phone_answer();
}

int svc_phone_hangup(void) {
    return wjz_hal_phone_hangup();
}

int svc_phone_reject(void) {
    return wjz_hal_phone_hangup();
}

int svc_phone_set_mute(bool mute) {
    (void)mute;
    return 0;
}

int svc_phone_set_speaker(bool speaker) {
    (void)speaker;
    return 0;
}

int svc_phone_get_call_log(char *out, int max_lines) {
    (void)out; (void)max_lines;
    return 0;
}

static CallCallback g_call_cb = NULL;
static void *g_call_userdata = NULL;

void svc_phone_set_callback(CallCallback cb, void *userdata) {
    g_call_cb = cb;
    g_call_userdata = userdata;
    (void)g_call_cb; (void)g_call_userdata;
}

/* ═══════════════════════════════════════════════════════════════
 *  短信
 * ═══════════════════════════════════════════════════════════════ */

int svc_sms_init(void) {
    return 0;
}

int svc_sms_send(const char *number, const char *body) {
    return wjz_hal_sms_send(number, body);
}

int svc_sms_get_messages(SmsMessage *out, int max, const char *number_filter) {
    (void)out; (void)max; (void)number_filter;
    return 0;
}

int svc_sms_get_unread_count(void) {
    return 0;
}

void svc_sms_set_callback(void (*cb)(SmsMessage *msg, void *userdata), void *userdata) {
    (void)cb; (void)userdata;
}

/* ═══════════════════════════════════════════════════════════════
 *  相机
 * ═══════════════════════════════════════════════════════════════ */

int svc_camera_init(void) {
    return 0;
}

int svc_camera_open(int camera_id) {
    (void)camera_id;
    return 0;
}

int svc_camera_close(void) {
    return 0;
}

int svc_camera_capture(const char *output_path) {
    return wjz_hal_camera_capture(output_path, WJZ_CAMERA_FACING_BACK);
}

int svc_camera_start_record(const char *output_path) {
    return wjz_hal_camera_record_start(output_path, WJZ_CAMERA_FACING_BACK);
}

int svc_camera_stop_record(void) {
    return wjz_hal_camera_record_stop();
}

int svc_camera_get_modes(CameraMode *out, int max) {
    (void)out; (void)max;
    return 0;
}

int svc_camera_set_mode(int index) {
    (void)index;
    return 0;
}

int svc_camera_get_count(void) {
    return 1;
}

int svc_camera_switch(void) {
    return wjz_hal_camera_switch();
}

/* ═══════════════════════════════════════════════════════════════
 *  电源管理
 * ═══════════════════════════════════════════════════════════════ */

int svc_power_init(void) {
    return 0;
}

int svc_power_get_battery(BatteryInfo *info) {
    if (!info) return -1;
    wjz_battery_info_t bat;
    memset(info, 0, sizeof(*info));
    if (wjz_hal_battery_get(&bat) == 0) {
        info->level = bat.percentage;
        info->charging = (bat.state == WJZ_POWER_STATE_CHARGING);
        info->present = true;
        info->time_left = bat.time_to_full;
        switch (bat.state) {
            case WJZ_POWER_STATE_CHARGING: strncpy(info->status, "Charging", 31); break;
            case WJZ_POWER_STATE_DISCHARGING: strncpy(info->status, "Discharging", 31); break;
            case WJZ_POWER_STATE_FULL: strncpy(info->status, "Full", 31); break;
            default: strncpy(info->status, "Unknown", 31); break;
        }
    }
    return 0;
}

int svc_power_set_brightness(int level) {
    return wjz_hal_brightness_set(level);
}

int svc_power_get_brightness(void) {
    return wjz_hal_brightness_get();
}

int svc_power_set_auto_brightness(bool enable) {
    (void)enable;
    return 0;
}

int svc_power_suspend(void) {
    return wjz_hal_exec("systemctl suspend");
}

int svc_power_reboot(void) {
    return wjz_hal_exec("reboot");
}

int svc_power_shutdown(void) {
    return wjz_hal_exec("shutdown -h now");
}

int svc_power_set_screen_timeout(int seconds) {
    (void)seconds;
    return 0;
}

int svc_power_get_screen_timeout(void) {
    return 300;
}

void svc_power_set_callback(void (*cb)(BatteryInfo *info, void *userdata), void *userdata) {
    (void)cb; (void)userdata;
}

/* ═══════════════════════════════════════════════════════════════
 *  应用权限
 * ═══════════════════════════════════════════════════════════════ */

int svc_perm_init(void) {
    return 0;
}

PermState svc_perm_check(const char *app_id, Permission perm) {
    (void)app_id; (void)perm;
    return PERM_ASK;
}

int svc_perm_grant(const char *app_id, Permission perm) {
    (void)app_id; (void)perm;
    return 0;
}

int svc_perm_revoke(const char *app_id, Permission perm) {
    (void)app_id; (void)perm;
    return 0;
}

int svc_perm_reset(const char *app_id) {
    (void)app_id;
    return 0;
}

const char *svc_perm_name(Permission perm) {
    switch (perm) {
        case PERM_CAMERA: return "camera";
        case PERM_MICROPHONE: return "microphone";
        case PERM_LOCATION: return "location";
        case PERM_STORAGE: return "storage";
        case PERM_CONTACTS: return "contacts";
        case PERM_PHONE: return "phone";
        case PERM_SMS: return "sms";
        case PERM_BLUETOOTH: return "bluetooth";
        case PERM_NOTIFICATION: return "notification";
        case PERM_CALENDAR: return "calendar";
        default: return "unknown";
    }
}

/* ═══════════════════════════════════════════════════════════════
 *  截屏
 * ═══════════════════════════════════════════════════════════════ */

int svc_screenshot_capture(const char *output_path) {
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "grim %s 2>/dev/null || scrot %s 2>/dev/null", output_path, output_path);
    return wjz_hal_exec(cmd);
}

int svc_screenshot_capture_area(int x, int y, int w, int h, const char *output_path) {
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "grim -g '%d,%d %dx%d' %s 2>/dev/null", x, y, w, h, output_path);
    return wjz_hal_exec(cmd);
}

/* ═══════════════════════════════════════════════════════════════
 *  录屏
 * ═══════════════════════════════════════════════════════════════ */

static bool g_recording = false;

int svc_screenrecord_start(const char *output_path, int fps) {
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "wf-recorder -f %s -r %d &", output_path, fps);
    int rc = wjz_hal_exec_bg(cmd);
    if (rc == 0) g_recording = true;
    return rc;
}

int svc_screenrecord_stop(void) {
    int rc = wjz_hal_exec("pkill -INT wf-recorder 2>/dev/null");
    g_recording = false;
    return rc;
}

bool svc_screenrecord_is_recording(void) {
    return g_recording;
}

/* ═══════════════════════════════════════════════════════════════
 *  剪贴板
 * ═══════════════════════════════════════════════════════════════ */

int svc_clipboard_set_text(const char *text) {
    (void)text;
    return 0;
}

const char *svc_clipboard_get_text(void) {
    return "";
}

int svc_clipboard_set_image(const char *path) {
    (void)path;
    return 0;
}

int svc_clipboard_get_history(char *out, int max_entries) {
    (void)out; (void)max_entries;
    return 0;
}

int svc_clipboard_clear(void) {
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  VPN
 * ═══════════════════════════════════════════════════════════════ */

int svc_vpn_init(void) {
    return 0;
}

int svc_vpn_connect(const char *config_path) {
    (void)config_path;
    return 0;
}

int svc_vpn_disconnect(void) {
    return 0;
}

bool svc_vpn_is_connected(void) {
    return false;
}

const char *svc_vpn_get_name(void) {
    return "";
}

/* ═══════════════════════════════════════════════════════════════
 *  防火墙
 * ═══════════════════════════════════════════════════════════════ */

int svc_firewall_init(void) {
    return 0;
}

int svc_firewall_enable(bool enable) {
    (void)enable;
    return 0;
}

int svc_firewall_block_app(const char *app_id) {
    (void)app_id;
    return 0;
}

int svc_firewall_unblock_app(const char *app_id) {
    (void)app_id;
    return 0;
}

int svc_firewall_add_rule(const char *rule) {
    (void)rule;
    return 0;
}

int svc_firewall_get_rules(char *out, int max_lines) {
    (void)out; (void)max_lines;
    return 0;
}

bool svc_firewall_is_enabled(void) {
    return false;
}

/* ═══════════════════════════════════════════════════════════════
 *  系统更新
 * ═══════════════════════════════════════════════════════════════ */

int svc_updater_init(void) {
    return 0;
}

int svc_updater_check(UpdateInfo *info) {
    (void)info;
    return 0;
}

int svc_updater_download(void) {
    return 0;
}

int svc_updater_install(void) {
    return 0;
}

int svc_updater_get_progress(void) {
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  定位
 * ═══════════════════════════════════════════════════════════════ */

int svc_location_init(void) {
    return 0;
}

int svc_location_get(Location *loc) {
    (void)loc;
    return -1;
}

int svc_location_start_updates(int interval_ms) {
    (void)interval_ms;
    return 0;
}

int svc_location_stop_updates(void) {
    return 0;
}

bool svc_location_is_enabled(void) {
    return false;
}

int svc_location_set_enabled(bool enable) {
    (void)enable;
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  初始化所有服务
 * ═══════════════════════════════════════════════════════════════ */

int svc_all_init(void) {
    wjz_hal_init(WJZ_HAL_AUTO);
    wjz_ipc_init();
    svc_bt_init();
    svc_wifi_init();
    svc_cellular_init();
    svc_phone_init();
    svc_sms_init();
    svc_camera_init();
    svc_power_init();
    svc_perm_init();
    svc_vpn_init();
    svc_firewall_init();
    svc_updater_init();
    svc_location_init();
    return 0;
}

void svc_all_shutdown(void) {
    wjz_ipc_shutdown();
    wjz_hal_shutdown();
}
