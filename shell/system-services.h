/*
 * system-services.h — WJZOS 系统服务核心层
 * 统一管理蓝牙、Wi-Fi、蜂窝、电源、权限等系统级服务
 */
#ifndef SYSTEM_SERVICES_H
#define SYSTEM_SERVICES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ─── 蓝牙 ─── */
typedef struct {
    char    name[64];
    char    address[18];
    int     rssi;
    bool    paired;
    bool    connected;
    int     type; /* 0=unknown, 1=audio, 2=keyboard, 3=mouse, 4=phone */
} BtDevice;

typedef void (*BtScanCallback)(BtDevice *dev, void *userdata);

int  svc_bt_init(void);
int  svc_bt_power(bool on);
int  svc_bt_scan_start(BtScanCallback cb, void *userdata);
int  svc_bt_scan_stop(void);
int  svc_bt_pair(const char *address);
int  svc_bt_unpair(const char *address);
int  svc_bt_connect(const char *address);
int  svc_bt_disconnect(const char *address);
int  svc_bt_get_devices(BtDevice *out, int max);
bool svc_bt_is_powered(void);
int  svc_bt_send_file(const char *address, const char *path);

/* ─── Wi-Fi ─── */
typedef struct {
    char    ssid[64];
    char    bssid[18];
    int     rssi;
    int     freq;
    bool    secured;
    bool    connected;
    bool    saved;
} WifiNetwork;

typedef void (*WifiScanCallback)(WifiNetwork *net, void *userdata);

int  svc_wifi_init(void);
int  svc_wifi_power(bool on);
int  svc_wifi_scan_start(WifiScanCallback cb, void *userdata);
int  svc_wifi_scan_stop(void);
int  svc_wifi_connect(const char *ssid, const char *password);
int  svc_wifi_disconnect(void);
int  svc_wifi_forget(const char *ssid);
int  svc_wifi_get_networks(WifiNetwork *out, int max);
bool svc_wifi_is_powered(void);
bool svc_wifi_is_connected(void);
const char *svc_wifi_get_ip(void);
const char *svc_wifi_get_ssid(void);
int  svc_wifi_get_signal(void); /* 0-100 */

/* ─── 蜂窝网络 ─── */
typedef struct {
    char    carrier[64];
    char    number[32];
    int     signal;     /* 0-4 */
    bool    registered;
    bool    data_enabled;
    int     network_type; /* 0=2G, 1=3G, 2=4G, 3=5G */
} CellularInfo;

int  svc_cellular_init(void);
int  svc_cellular_get_info(CellularInfo *info);
int  svc_cellular_set_data(bool enabled);
int  svc_cellular_get_signal(void);
bool svc_cellular_has_sim(void);
const char *svc_cellular_get_number(void);

/* ─── 电话 ─── */
typedef enum {
    CALL_INCOMING,
    CALL_OUTGOING,
    CALL_ACTIVE,
    CALL_ENDED,
    CALL_MISSED,
} CallState;

typedef void (*CallCallback)(CallState state, const char *number, void *userdata);

int  svc_phone_init(void);
int  svc_phone_dial(const char *number);
int  svc_phone_answer(void);
int  svc_phone_hangup(void);
int  svc_phone_reject(void);
int  svc_phone_set_mute(bool mute);
int  svc_phone_set_speaker(bool speaker);
int  svc_phone_get_call_log(char *out, int max_lines);
void svc_phone_set_callback(CallCallback cb, void *userdata);

/* ─── 短信 ─── */
typedef struct {
    char    number[32];
    char    body[1024];
    char    timestamp[32];
    bool    incoming;
    bool    read;
} SmsMessage;

int  svc_sms_init(void);
int  svc_sms_send(const char *number, const char *body);
int  svc_sms_get_messages(SmsMessage *out, int max, const char *number_filter);
int  svc_sms_get_unread_count(void);
void svc_sms_set_callback(void (*cb)(SmsMessage *msg, void *userdata), void *userdata);

/* ─── 相机 ─── */
typedef struct {
    int     width;
    int     height;
    int     fps;
    char    format[16]; /* "JPEG", "PNG", "NV12" */
} CameraMode;

int  svc_camera_init(void);
int  svc_camera_open(int camera_id); /* 0=后置, 1=前置 */
int  svc_camera_close(void);
int  svc_camera_capture(const char *output_path);
int  svc_camera_start_record(const char *output_path);
int  svc_camera_stop_record(void);
int  svc_camera_get_modes(CameraMode *out, int max);
int  svc_camera_set_mode(int index);
int  svc_camera_get_count(void);
int  svc_camera_switch(void); /* 前后切换 */

/* ─── 电源管理 ─── */
typedef struct {
    int     level;        /* 0-100 */
    bool    charging;
    bool    present;
    int     time_left;    /* 分钟 */
    char    status[32];   /* "Charging", "Discharging", "Full" */
} BatteryInfo;

int  svc_power_init(void);
int  svc_power_get_battery(BatteryInfo *info);
int  svc_power_set_brightness(int level); /* 0-100 */
int  svc_power_get_brightness(void);
int  svc_power_set_auto_brightness(bool enable);
int  svc_power_suspend(void);
int  svc_power_reboot(void);
int  svc_power_shutdown(void);
int  svc_power_set_screen_timeout(int seconds);
int  svc_power_get_screen_timeout(void);
void svc_power_set_callback(void (*cb)(BatteryInfo *info, void *userdata), void *userdata);

/* ─── 应用权限 ─── */
typedef enum {
    PERM_CAMERA       = 0,
    PERM_MICROPHONE   = 1,
    PERM_LOCATION     = 2,
    PERM_STORAGE      = 3,
    PERM_CONTACTS     = 4,
    PERM_PHONE        = 5,
    PERM_SMS          = 6,
    PERM_BLUETOOTH    = 7,
    PERM_NOTIFICATION = 8,
    PERM_CALENDAR     = 9,
    PERM_MAX          = 10,
} Permission;

typedef enum {
    PERM_DENIED      = 0,
    PERM_GRANTED     = 1,
    PERM_ASK         = 2, /* 未决定 */
} PermState;

int        svc_perm_init(void);
PermState  svc_perm_check(const char *app_id, Permission perm);
int        svc_perm_grant(const char *app_id, Permission perm);
int        svc_perm_revoke(const char *app_id, Permission perm);
int        svc_perm_reset(const char *app_id);
const char *svc_perm_name(Permission perm);

/* ─── 截屏 ─── */
int  svc_screenshot_capture(const char *output_path);
int  svc_screenshot_capture_area(int x, int y, int w, int h, const char *output_path);

/* ─── 录屏 ─── */
int  svc_screenrecord_start(const char *output_path, int fps);
int  svc_screenrecord_stop(void);
bool svc_screenrecord_is_recording(void);

/* ─── 剪贴板 ─── */
int  svc_clipboard_set_text(const char *text);
const char *svc_clipboard_get_text(void);
int  svc_clipboard_set_image(const char *path);
int  svc_clipboard_get_history(char *out, int max_entries);
int  svc_clipboard_clear(void);

/* ─── VPN ─── */
int  svc_vpn_init(void);
int  svc_vpn_connect(const char *config_path);
int  svc_vpn_disconnect(void);
bool svc_vpn_is_connected(void);
const char *svc_vpn_get_name(void);

/* ─── 防火墙 ─── */
int  svc_firewall_init(void);
int  svc_firewall_enable(bool enable);
int  svc_firewall_block_app(const char *app_id);
int  svc_firewall_unblock_app(const char *app_id);
int  svc_firewall_add_rule(const char *rule);
int  svc_firewall_get_rules(char *out, int max_lines);
bool svc_firewall_is_enabled(void);

/* ─── 系统更新 ─── */
typedef struct {
    char    version[32];
    char    date[32];
    char    size[16];
    char    changelog[1024];
    bool    available;
} UpdateInfo;

int  svc_updater_init(void);
int  svc_updater_check(UpdateInfo *info);
int  svc_updater_download(void);
int  svc_updater_install(void);
int  svc_updater_get_progress(void); /* 0-100 */

/* ─── 定位 ─── */
typedef struct {
    double  latitude;
    double  longitude;
    double  altitude;
    float   accuracy;
    float   speed;
    char    provider[16]; /* "gps", "network" */
} Location;

int  svc_location_init(void);
int  svc_location_get(Location *loc);
int  svc_location_start_updates(int interval_ms);
int  svc_location_stop_updates(void);
bool svc_location_is_enabled(void);
int  svc_location_set_enabled(bool enable);

/* ─── 初始化所有服务 ─── */
int  svc_all_init(void);
void svc_all_shutdown(void);

#endif /* SYSTEM_SERVICES_H */
