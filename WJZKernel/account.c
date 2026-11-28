/*
 * account.c — 账号注册 / 使用统计 / 检查更新
 *
 * 和登录无关: 这里没有密码、没有登录页。目的是
 *   ① 生成一个设备 ID, 记录开机次数 (本地统计"多少人/多少台在用")
 *   ② 用户可以注册一个账号 (名字 + 邮箱), 把设备 ID + 版本上报到服务器
 *   ③ 从服务器拉最新版本信息, 提示有没有更新
 *
 * 数据: /etc/account.conf，一行一个 key=value；ext2 挂上 /mnt 后镜像一份
 *       /mnt/account.conf, 下次启动优先读那份 (和 settings.conf 一致)。
 *
 * 上报走 HTTP GET + 查询参数 (内核的 http.c 只有 GET):
 *   <endpoint>/api/register?device=..&name=..&email=..&ver=..&boots=..
 *   <endpoint>/api/latest?ver=..&device=..
 * endpoint 可在 account.conf 里改, 默认 http://10.0.2.2:8080 (QEMU 里就是宿主机)。
 */

#include "WJZKernel.h"
#include "net.h"
#include <stdint.h>
#include <string.h>

#define ACC_ETC "/etc/account.conf"
#define ACC_MNT "/mnt/account.conf"

#define DEV_MAX   24
#define NAME_MAX  40
#define MAIL_MAX  64
#define URL_MAX   96

static char s_device[DEV_MAX];
static char s_name[NAME_MAX];
static char s_email[MAIL_MAX];
static char s_endpoint[URL_MAX];
static int  s_registered;
static int  s_boots;
static int  s_loaded;

/* 设置页「账户」页按完按钮后要执行的动作: 0 无, 1 注册, 2 检查更新 */
static int  s_after;

int WJZKernel_account_take_after(void) {
    int v = s_after;
    s_after = 0;
    return v;
}

/* ── 设备 ID ─────────────────────────────────────────────────── */

/* 没网卡时也要有个稳定的名字: 用 monotonic 秒数 + 固定盐做 FNV */
static void make_device_id(void) {
    uint32_t h = 0x811C9DC5u;
    const char *mac = WJZKernel_net_mac_str();
    if (mac && mac[0]) {
        for (const char *p = mac; *p; p++) { h ^= (uint32_t)(*p); h *= 16777619u; }
    } else {
        uint32_t t = (uint32_t)WJZKernel_timer_monotonic_sec();
        h ^= t; h *= 16777619u;
    }
    h ^= 0x574A5A4Fu;                      /* "WJZO" */
    h *= 16777619u;

    uint32_t h2 = h ^ 0x9E3779B9u;
    h2 ^= h2 >> 13; h2 *= 0x85EBCA6Bu; h2 ^= h2 >> 11;
    snprintf(s_device, sizeof(s_device), "%08x%08x", h, h2);
}

/* ── 配置文件 ───────────────────────────────────────────────── */

static int read_all(const char *path, char *buf, int cap) {
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) return -1;
    int n = (int)WJZKernel_vfs_read(fd, buf, (WJZKernel_size_t)(cap - 1));
    WJZKernel_vfs_close(fd);
    if (n < 0) return -1;
    buf[n] = 0;
    return n;
}

static void set_str(char *dst, int cap, const char *src) {
    int n = 0;
    while (src[n] && n < cap - 1) { dst[n] = src[n]; n++; }
    dst[n] = 0;
}

static int atoi_simple(const char *s);

static void load_file(const char *path) {
    char buf[512];
    if (read_all(path, buf, (int)sizeof(buf)) <= 0) return;

    char *line = buf;
    while (*line) {
        char *eol = line;
        while (*eol && *eol != '\n' && *eol != '\r') eol++;
        int had = (*eol != 0);
        *eol = 0;

        if (line[0] && line[0] != '#') {
            char *eq = line;
            while (*eq && *eq != '=') eq++;
            if (*eq == '=') {
                *eq = 0;
                const char *v = eq + 1;
                if (!strcmp(line, "device_id"))        set_str(s_device, DEV_MAX, v);
                else if (!strcmp(line, "name"))        set_str(s_name, NAME_MAX, v);
                else if (!strcmp(line, "email"))       set_str(s_email, MAIL_MAX, v);
                else if (!strcmp(line, "endpoint"))    set_str(s_endpoint, URL_MAX, v);
                else if (!strcmp(line, "registered"))  s_registered = (*v == '1');
                else if (!strcmp(line, "boots"))       s_boots = atoi_simple(v);
            }
        }
        line = had ? eol + 1 : eol;
        while (*line == '\n' || *line == '\r') line++;
    }
}

static int atoi_simple(const char *s) {
    int v = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return v;
}

static void save_all(void) {
    char buf[512];
    int len = snprintf(buf, sizeof(buf),
                       "# WJZOS account / telemetry\n"
                       "device_id=%s\n"
                       "name=%s\n"
                       "email=%s\n"
                       "registered=%d\n"
                       "boots=%d\n"
                       "endpoint=%s\n",
                       s_device, s_name, s_email, s_registered,
                       s_boots, s_endpoint);

    WJZKernel_fd_t fd = WJZKernel_vfs_open(ACC_ETC, 0x100 | 0x200, 0644);
    if (fd >= 0) {
        WJZKernel_vfs_write(fd, buf, (WJZKernel_size_t)len);
        WJZKernel_vfs_close(fd);
    }

    if (WJZKernel_ext2_ready()) {
        WJZKernel_ext2_unlink(ACC_MNT);
        /* ext2_create 成功返回新 inode 号, 不是 0 */
        WJZKernel_ext2_create(ACC_MNT, buf, (uint32_t)len, 0x81A4);
    }
}

/* ── 开机: 读配置 + 计数 ─────────────────────────────────────── */

void WJZKernel_account_boot(void) {
    if (s_loaded) return;

    set_str(s_endpoint, URL_MAX, "http://192.168.1.221:8080");
    s_boots = 0;

    /* /mnt 优先, /etc 兜底 */
    load_file(ACC_MNT);
    load_file(ACC_ETC);

    if (!s_device[0]) make_device_id();
    s_boots++;
    s_loaded = 1;

    save_all();
}

const char *WJZKernel_account_device(void) {
    if (!s_loaded) WJZKernel_account_boot();
    return s_device;
}

int WJZKernel_account_registered(void) {
    if (!s_loaded) WJZKernel_account_boot();
    return s_registered;
}

int  WJZKernel_account_boots(void) {
    if (!s_loaded) WJZKernel_account_boot();
    return s_boots;
}

const char *WJZKernel_account_name(void) {
    if (!s_loaded) WJZKernel_account_boot();
    return s_name;
}

/* 控制台 printf 不支持 %.Ns, 要截断就自己来 */
static void puts_cap(const char *s, int cap) {
    char chunk[257];
    int n = 0;
    while (*s && n < cap) {
        int m = 0;
        while (*s && m < 256 && n < cap) { chunk[m++] = *s++; n++; }
        chunk[m] = 0;
        WJZKernel_console_puts(chunk);
    }
}

/* ── 输入 ─────────────────────────────────────────────────────── */

static int read_line_into(char *buf, int cap) {
    int len = 0;
    for (;;) {
        int c = (unsigned char)WJZKernel_console_getchar();
        if (!c) continue;
        if (c == '\n' || c == '\r') { WJZKernel_console_putc('\n'); break; }
        if (c == 3 || c == 4) { WJZKernel_console_puts("^C\n"); return 0; }
        if (c == '\b' || c == 127) { if (len > 0) { len--; WJZKernel_console_putc('\b'); } continue; }
        if ((unsigned char)c < 32) continue;
        if ((unsigned char)c >= 0x80) continue;
        if (len < cap - 1) { buf[len++] = (char)c; WJZKernel_console_putc((char)c); }
    }
    buf[len] = 0;
    return 1;
}

/* URL 里不能直接塞空格和特殊字符, 简单做一层 %XX */
static void url_escape(const char *in, char *out, int cap) {
    int n = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && n < cap - 4; p++) {
        unsigned char c = *p;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out[n++] = (char)c;
        } else if (c == ' ') {
            out[n++] = '+';
        } else {
            out[n++] = '%';
            out[n++] = (char)('0' + (c >> 4));
            out[n++] = (char)('0' + (c & 0x0F));
        }
    }
    out[n] = 0;
}

/* ── 注册向导 ─────────────────────────────────────────────────── */

void WJZKernel_account_register(void) {
    int light = WJZKernel_term_theme_is_light();
    WJZKernel_console_set_color(light ? 0 : 7, light ? 15 : 0);

    WJZKernel_account_boot();

    WJZKernel_console_puts("\n  注册账号 (只用来统计使用量和推送系统更新)\n");
    WJZKernel_console_printf("  设备 ID: %s   已开机 %d 次\n\n", s_device, s_boots);
    WJZKernel_console_puts("  会发送: 设备 ID、用户名、邮箱、系统版本 (0.1.3)、开机次数。\n");
    WJZKernel_console_puts("  Ctrl-C 可以取消。\n\n");

    char name[NAME_MAX], email[MAIL_MAX], ok[8];
    WJZKernel_console_puts("  用户名: ");
    if (!read_line_into(name, NAME_MAX) || !name[0]) {
        WJZKernel_console_puts("  已取消\n"); return;
    }
    WJZKernel_console_puts("  邮箱  : ");
    if (!read_line_into(email, MAIL_MAX) || !email[0]) {
        WJZKernel_console_puts("  已取消\n"); return;
    }
    WJZKernel_console_puts("  同意发送这些统计信息吗? [y/N]: ");
    if (!read_line_into(ok, (int)sizeof(ok))) return;
    if (ok[0] != 'y' && ok[0] != 'Y') {
        WJZKernel_console_puts("  没有同意, 什么都没发, 也没保存。\n");
        return;
    }

    set_str(s_name, NAME_MAX, name);
    set_str(s_email, MAIL_MAX, email);

    char en[NAME_MAX * 3], ee[MAIL_MAX * 3], url[URL_MAX + 320];
    url_escape(s_name, en, (int)sizeof(en));
    url_escape(s_email, ee, (int)sizeof(ee));
    snprintf(url, sizeof(url),
             "%s/api/register?device=%s&name=%s&email=%s&ver=0.1.3&boots=%d",
             s_endpoint, s_device, en, ee, s_boots);

    WJZKernel_console_puts("\n  正在上报...\n");
    static char resp[1024];
    int rlen = 0;
    char err[96];
    err[0] = 0;
    int rc = WJZKernel_http_get(url, resp, (int)sizeof(resp), &rlen, err, (int)sizeof(err));

    if (rc == 0) {
        s_registered = 1;
        WJZKernel_console_set_color(light ? 2 : 10, light ? 15 : 0);
        WJZKernel_console_printf("  注册成功 (HTTP %d)。服务器回复: ",
                                 WJZKernel_http_last_status());
        puts_cap(resp, 120);
        WJZKernel_console_puts("\n");
    } else {
        WJZKernel_console_set_color(light ? 4 : 12, light ? 15 : 0);
        WJZKernel_console_printf("  上报失败: %s\n", err[0] ? err : "网络不通");
        WJZKernel_console_puts("  账号信息已保存在本机 (/etc/account.conf), 联网后再跑一次 `register`。\n");
        WJZKernel_console_puts("  还没联网的话, 先跑 net dhcp 拿地址。\n");
    }
    WJZKernel_console_set_color(light ? 0 : 7, light ? 15 : 0);

    save_all();
}

/* ── 检查更新 ─────────────────────────────────────────────────── */

void WJZKernel_account_update(void) {
    int light = WJZKernel_term_theme_is_light();
    WJZKernel_console_set_color(light ? 0 : 7, light ? 15 : 0);

    WJZKernel_account_boot();

    char url[URL_MAX + 160];
    snprintf(url, sizeof(url), "%s/api/latest?ver=0.1.3&device=%s",
             s_endpoint, s_device);

    WJZKernel_console_printf("\n  检查更新: %s\n", url);

    static char resp[2048];
    int rlen = 0;
    char err[96];
    err[0] = 0;
    int rc = WJZKernel_http_get(url, resp, (int)sizeof(resp), &rlen, err, (int)sizeof(err));

    if (rc != 0) {
        WJZKernel_console_set_color(light ? 4 : 12, light ? 15 : 0);
        WJZKernel_console_printf("  连不上更新服务器: %s\n", err[0] ? err : "网络不通");
        WJZKernel_console_puts("  地址可用 `account server <ip:port>` 改; 没联网先 net dhcp。\n");
    } else {
        WJZKernel_console_set_color(light ? 2 : 10, light ? 15 : 0);
        WJZKernel_console_printf("  HTTP %d, 服务器清单:\n", WJZKernel_http_last_status());
        WJZKernel_console_set_color(light ? 0 : 7, light ? 15 : 0);
        puts_cap(resp, 900);
        WJZKernel_console_puts("\n");
        WJZKernel_console_puts("  当前版本 0.1.3 —— 清单里有更高版本就说明该更新了。\n");
    }
    WJZKernel_console_set_color(light ? 0 : 7, light ? 15 : 0);
}

/* ── 概况 ─────────────────────────────────────────────────────── */

void WJZKernel_account_info(void) {
    WJZKernel_account_boot();
    WJZKernel_console_printf("  设备 ID   : %s\n", s_device);
    WJZKernel_console_printf("  注册状态  : %s\n", s_registered ? "已注册" : "未注册");
    WJZKernel_console_printf("  用户名    : %s\n", s_name[0] ? s_name : "(空)");
    WJZKernel_console_printf("  邮箱      : %s\n", s_email[0] ? s_email : "(空)");
    WJZKernel_console_printf("  开机次数  : %d\n", s_boots);
    WJZKernel_console_printf("  上报地址  : %s\n", s_endpoint);
}

/* 设置页按钮用: 只记下动作, 页面退出后由 shell 执行 */
void WJZKernel_account_request(int what) {
    s_after = what;
}

/* 改上报地址。可以用完整 URL, 也可以只给 ip[:port], 自动补 http:// */
void WJZKernel_account_set_endpoint(const char *url) {
    WJZKernel_account_boot();

    char buf[URL_MAX];
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0)
        snprintf(buf, sizeof(buf), "http://%s", url);
    else
        snprintf(buf, sizeof(buf), "%s", url);

    set_str(s_endpoint, URL_MAX, buf);
    save_all();
}
