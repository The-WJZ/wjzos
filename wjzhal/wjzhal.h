/*
 * wjzhal.h — WJZOS 硬件抽象层
 *
 * 替代所有 Linux /sys/ /proc/ 直接读取和 system() 调用
 * 用户态代码只调用这些 API，不再直接碰 Linux 特有路径
 */

#ifndef WJZHAL_H
#define WJZHAL_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ═══════════════════════════════════════════════════════════════
 *  电源管理
 * ═══════════════════════════════════════════════════════════════ */

typedef enum {
    WJZ_POWER_STATE_UNKNOWN,
    WJZ_POWER_STATE_CHARGING,
    WJZ_POWER_STATE_DISCHARGING,
    WJZ_POWER_STATE_FULL,
    WJZ_POWER_STATE_NOT_CHARGING,
} wjz_power_state_t;

typedef struct {
    int              percentage;    /* 0-100, -1 = 未知 */
    wjz_power_state_t state;
    int              time_to_full;  /* 秒, -1 = 未知 */
    int              time_to_empty; /* 秒, -1 = 未知 */
    bool             ac_connected;
} wjz_battery_info_t;

/* 获取电池信息 */
int wjz_hal_battery_get(wjz_battery_info_t *info);

/* 获取电池百分比 (快捷) */
int wjz_hal_battery_pct(void);

/* 是否正在充电 */
bool wjz_hal_battery_charging(void);

/* 获取 AC 电源状态 */
bool wjz_hal_ac_connected(void);

/* ═══════════════════════════════════════════════════════════════
 *  显示
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t refresh_hz;
    bool     connected;
    char     name[64];
} wjz_display_info_t;

/* 获取主显示器信息 */
int wjz_hal_display_get(wjz_display_info_t *info);

/* 获取屏幕亮度 (0-100) */
int wjz_hal_brightness_get(void);

/* 设置屏幕亮度 (0-100) */
int wjz_hal_brightness_set(int level);

/* ═══════════════════════════════════════════════════════════════
 *  音频
 * ═══════════════════════════════════════════════════════════════ */

/* 获取音量 (0-100) */
int wjz_hal_volume_get(void);

/* 设置音量 (0-100) */
int wjz_hal_volume_set(int level);

/* 是否静音 */
bool wjz_hal_mute_get(void);

/* 设置静音 */
int wjz_hal_mute_set(bool mute);

/* ═══════════════════════════════════════════════════════════════
 *  网络
 * ═══════════════════════════════════════════════════════════════ */

typedef enum {
    WJZ_NET_WIFI,
    WJZ_NET_ETHERNET,
    WJZ_NET_CELLULAR,
    WJZ_NET_BT,
} wjz_net_type_t;

typedef struct {
    wjz_net_type_t type;
    char           name[64];
    char           ssid[128];    /* WiFi only */
    int            signal;       /* 0-100 */
    bool           connected;
    char           ip[46];       /* IPv4 or IPv6 */
    uint64_t       rx_bytes;
    uint64_t       tx_bytes;
} wjz_net_info_t;

/* 获取默认网络接口信息 */
int wjz_hal_network_get(wjz_net_info_t *info);

/* WiFi 是否开启 */
bool wjz_hal_wifi_enabled(void);

/* 开关 WiFi */
int wjz_hal_wifi_enable(bool enable);

/* ═══════════════════════════════════════════════════════════════
 *  蓝牙
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    char    address[18];   /* "AA:BB:CC:DD:EE:FF" */
    char    name[256];
    int     rssi;
    bool    paired;
    bool    connected;
    bool    trusted;
} wjz_bt_device_t;

typedef void (*wjz_bt_scan_cb)(const wjz_bt_device_t *dev, void *userdata);

/* 蓝牙是否可用 */
bool wjz_hal_bt_available(void);

/* 蓝牙是否开启 */
bool wjz_hal_bt_enabled(void);

/* 开关蓝牙 */
int wjz_hal_bt_enable(bool enable);

/* 开始扫描 (异步, 通过回调返回设备) */
int wjz_hal_bt_scan_start(wjz_bt_scan_cb cb, void *userdata);

/* 停止扫描 */
int wjz_hal_bt_scan_stop(void);

/* 配对 */
int wjz_hal_bt_pair(const char *address);

/* 取消配对 */
int wjz_hal_bt_unpair(const char *address);

/* 连接 */
int wjz_hal_bt_connect(const char *address);

/* 断开 */
int wjz_hal_bt_disconnect(const char *address);

/* 发送文件 */
int wjz_hal_bt_send(const char *address, const char *filepath);

/* 获取已配对设备列表 */
int wjz_hal_bt_list_paired(wjz_bt_device_t *devices, int max_count);

/* ═══════════════════════════════════════════════════════════════
 *  蜂窝网络 / 电话 / 短信
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    bool  present;
    char  iccid[32];
    char  imsi[32];
    char  operator[64];
    int   signal;     /* 0-100 */
} wjz_sim_info_t;

typedef struct {
    char number[32];
    char name[128];
    int  duration;    /* 秒 */
    int  direction;   /* 0=incoming, 1=outgoing, 2=missed */
    uint64_t timestamp;
} wjz_call_info_t;

/* SIM 卡信息 */
int wjz_hal_sim_get(wjz_sim_info_t *info);

/* 拨号 */
int wjz_hal_phone_dial(const char *number);

/* 接听 */
int wjz_hal_phone_answer(void);

/* 挂断 */
int wjz_hal_phone_hangup(void);

/* 发送短信 */
int wjz_hal_sms_send(const char *number, const char *text);

/* ═══════════════════════════════════════════════════════════════
 *  相机
 * ═══════════════════════════════════════════════════════════════ */

typedef enum {
    WJZ_CAMERA_FACING_BACK,
    WJZ_CAMERA_FACING_FRONT,
} wjz_camera_facing_t;

/* 拍照, 保存到 path */
int wjz_hal_camera_capture(const char *path, wjz_camera_facing_t facing);

/* 开始录像 */
int wjz_hal_camera_record_start(const char *path, wjz_camera_facing_t facing);

/* 停止录像 */
int wjz_hal_camera_record_stop(void);

/* 切换前后摄像头 */
int wjz_hal_camera_switch(void);

/* ═══════════════════════════════════════════════════════════════
 *  传感器
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    float x, y, z;   /* m/s² */
} wjz_accel_data_t;

typedef struct {
    float x, y, z;   /* rad/s */
} wjz_gyro_data_t;

/* 加速度计 */
int wjz_hal_accel_get(wjz_accel_data_t *data);

/* 陀螺仪 */
int wjz_hal_gyro_get(wjz_gyro_data_t *data);

/* 自动旋转是否开启 */
bool wjz_hal_auto_rotate_get(void);

/* ═══════════════════════════════════════════════════════════════
 *  系统信息
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    char     hostname[256];
    char     os_name[64];
    char     os_version[64];
    char     kernel_version[64];
    char     arch[16];
    uint64_t mem_total_kb;
    uint64_t mem_available_kb;
    uint64_t disk_total_kb;
    uint64_t disk_free_kb;
    int      cpu_count;
    float    cpu_usage;   /* 0.0-1.0 */
    float    cpu_temp;    /* 摄氏度, -1 = 未知 */
} wjz_sys_info_t;

int wjz_hal_sysinfo_get(wjz_sys_info_t *info);

/* 获取主机名 */
const char* wjz_hal_hostname(void);

/* 设置主机名 */
int wjz_hal_hostname_set(const char *name);

/* ═══════════════════════════════════════════════════════════════
 *  进程管理 (替代 system/popen/fork+exec)
 * ═══════════════════════════════════════════════════════════════ */

/* 执行命令并获取输出 (替代 popen) */
int wjz_hal_exec_capture(const char *cmd, char *buf, size_t buf_size);

/* 执行命令 (替代 system(), 不关心输出) */
int wjz_hal_exec(const char *cmd);

/* 后台执行命令 */
int wjz_hal_exec_bg(const char *cmd);

/* 查找进程 (替代 pgrep) */
int wjz_hal_process_find(const char *name);

/* 获取进程列表 */
typedef struct {
    int   pid;
    int   ppid;
    char  name[64];
    float cpu_pct;
    uint64_t mem_kb;
    char  state[16];
} wjz_process_t;

int wjz_hal_process_list(wjz_process_t *list, int max_count);

/* ═══════════════════════════════════════════════════════════════
 *  应用管理
 * ═══════════════════════════════════════════════════════════════ */

/* 打开应用 (替代 system("am start") / system("gtk-launch")) */
int wjz_hal_app_launch(const char *app_id);

/* 安装包 */
int wjz_hal_app_install(const char *package_path);

/* 卸载包 */
int wjz_hal_app_uninstall(const char *app_id);

/* ═══════════════════════════════════════════════════════════════
 *  HTTP 客户端 (替代 popen("curl ..."))
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    int  status_code;
    char *body;         /* 需要 wjz_hal_http_free() 释放 */
    size_t body_len;
} wjz_http_response_t;

/* GET 请求 */
int wjz_hal_http_get(const char *url, wjz_http_response_t *resp);

/* POST 请求 */
int wjz_hal_http_post(const char *url, const char *content_type,
                      const char *body, size_t body_len,
                      wjz_http_response_t *resp);

/* 释放响应 */
void wjz_hal_http_free(wjz_http_response_t *resp);

/* ═══════════════════════════════════════════════════════════════
 *  加密 (替代 system("openssl ..."))
 * ═══════════════════════════════════════════════════════════════ */

/* SHA-256 哈希 */
int wjz_hal_sha256(const void *data, size_t len, uint8_t hash[32]);

/* HMAC-SHA256 */
int wjz_hal_hmac_sha256(const void *key, size_t key_len,
                        const void *data, size_t data_len,
                        uint8_t mac[32]);

/* RSA 签名 */
int wjz_hal_rsa_sign(const char *privkey_path,
                     const void *data, size_t len,
                     uint8_t *sig, size_t *sig_len);

/* RSA 验签 */
int wjz_hal_rsa_verify(const char *pubkey_path,
                       const void *data, size_t len,
                       const uint8_t *sig, size_t sig_len);

/* ═══════════════════════════════════════════════════════════════
 *  压缩 (链接纯用户态库, 不依赖系统命令)
 * ═══════════════════════════════════════════════════════════════ */

/* zstd 压缩 */
int wjz_hal_zstd_compress(const void *in, size_t in_len,
                          void *out, size_t out_size, int level);

/* zstd 解压 */
int wjz_hal_zstd_decompress(const void *in, size_t in_len,
                            void *out, size_t out_size);

/* gzip/zlib 压缩 */
int wjz_hal_gzip_compress(const void *in, size_t in_len,
                          void *out, size_t out_size, int level);

/* gzip/zlib 解压 */
int wjz_hal_gzip_decompress(const void *in, size_t in_len,
                            void *out, size_t out_size);

/* ═══════════════════════════════════════════════════════════════
 *  初始化
 * ═══════════════════════════════════════════════════════════════ */

/*
 * 后端类型: 决定 HAL 如何获取硬件信息
 * - WJZ_HAL_LINUX:  通过 /sys/ /proc/ 和命令行工具 (过渡期)
 * - WJZ_HAL_NATIVE: 通过自研内核 API (最终形态)
 * - WJZ_HAL_AUTO:   自动检测
 */
typedef enum {
    WJZ_HAL_AUTO = 0,
    WJZ_HAL_LINUX,
    WJZ_HAL_NATIVE,
} wjz_hal_backend_t;

/* 初始化 HAL */
int wjz_hal_init(wjz_hal_backend_t backend);

/* 关闭 HAL */
void wjz_hal_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* WJZHAL_H */
