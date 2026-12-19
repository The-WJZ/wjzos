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

static int load_file(const char *path) {
    char buf[512];
    if (read_all(path, buf, (int)sizeof(buf)) <= 0) return 0;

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
    return 1;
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

    /* 站点/更新服务现在跑在 80 端口 (site/serve.cmd -> reg_server.py 80) */
    set_str(s_endpoint, URL_MAX, "http://192.168.1.221");
    s_boots = 0;

    /* /mnt 优先, /etc 兜底: /mnt 有配置就不再读 initrd 里的旧值 */
    if (!load_file(ACC_MNT)) load_file(ACC_ETC);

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
    WJZKernel_console_puts("  会发送: 设备 ID、用户名、邮箱、系统版本 (" WJZ_VERSION ")、开机次数。\n");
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
             "%s/api/register?device=%s&name=%s&email=%s&ver=" WJZ_VERSION "&boots=%d",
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

/* 从清单 JSON 里取一个字符串字段: "key": "value"。
 * 只认字符串, 够用就行 —— 清单是我们自己发的, 不做通用 JSON 解析。 */
static int json_field(const char *js, const char *key, char *out, int cap) {
    char pat[40];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(js, pat);
    if (!p) return 0;
    p = strchr(p + strlen(pat), ':');
    if (!p) return 0;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '"') return 0;
    p++;
    int n = 0;
    while (*p && *p != '"' && n < cap - 1) out[n++] = *p++;
    out[n] = 0;
    return n > 0;
}

void WJZKernel_account_update(void) {
    int light = WJZKernel_term_theme_is_light();
    WJZKernel_console_set_color(light ? 0 : 7, light ? 15 : 0);

    WJZKernel_account_boot();

    char url[URL_MAX + 160];
    snprintf(url, sizeof(url), "%s/api/latest?ver=" WJZ_VERSION "&device=%s",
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

        /* 自己比对版本号: 只把清单原样贴出来等于让人肉眼看 JSON */
        char srv[32] = "";
        char dl[192] = "";
        if (json_field(resp, "version", srv, (int)sizeof(srv))) {
            if (WJZKernel_version_cmp(srv, WJZ_VERSION) <= 0) {
                WJZKernel_console_puts("  已是最新版本 (" WJZ_VERSION ")。\n");
            } else {
                WJZKernel_console_set_color(light ? 4 : 14, light ? 15 : 0);
                WJZKernel_console_printf("  有新版本 %s (当前 " WJZ_VERSION ")。\n", srv);
                WJZKernel_console_set_color(light ? 0 : 7, light ? 15 : 0);
                if (json_field(resp, "url", dl, (int)sizeof(dl))) {
                    WJZKernel_console_printf("  完整镜像: %s\n", dl);
                    WJZKernel_console_puts("  当前系统跑在只读光盘上, 换内核请下载后换盘/换 U 盘启动。\n");
                }
            }
        } else {
            WJZKernel_console_puts("  清单里没有 version 字段, 无法判断。\n");
        }
    }
    WJZKernel_console_set_color(light ? 0 : 7, light ? 15 : 0);
}

/* 设置页「检查更新」用: 只查不打印, 结果交给弹窗。
 * 返回 0 = 拿到版本号; -1 = 网络不通; -2 = 清单里没有 version 字段。 */
int WJZKernel_account_check_update(char *ver, int vcap,
                                   char *dl, int dcap,
                                   char *sha, int scap,
                                   char *err, int ecap) {
    WJZKernel_account_boot();

    char url[URL_MAX + 160];
    snprintf(url, sizeof(url), "%s/api/latest?ver=" WJZ_VERSION "&device=%s",
             s_endpoint, s_device);

    static char resp[2048];
    int rlen = 0;
    char e_local[96];
    if (!err || ecap <= 0) { err = e_local; ecap = (int)sizeof(e_local); }
    err[0] = 0;

    int rc = WJZKernel_http_get(url, resp, (int)sizeof(resp), &rlen, err, ecap);
    if (rc != 0) return -1;

    if (!json_field(resp, "version", ver, vcap)) return -2;
    if (dl && dcap > 0) {
        dl[0] = 0;
        json_field(resp, "url", dl, dcap);
    }
    if (sha && scap > 0) {
        sha[0] = 0;
        json_field(resp, "sha256", sha, scap);
    }
    return 0;
}

/* ── 下载更新到 /mnt 并校验 ───────────────────────────────────── */

static struct {
    char path[128];
    uint32_t total, off;
    int began;                  /* write_begin 成功过; 失败时只清自己建的文件 */
    WJZKernel_sha256_ctx sha;
    void (*prog)(uint32_t, uint32_t);
} g_dl;

static int dl_on_start(int total, void *ud) {
    (void)ud;
    if (total <= 0) return -1;
    g_dl.total = (uint32_t)total;
    g_dl.off = 0;
    g_dl.began = 0;
    WJZKernel_sha256_init(&g_dl.sha);

    /* 旧文件 (上次下的同版本) 先删掉, create 不允许重名 */
    WJZKernel_ext2_unlink(g_dl.path);
    if (WJZKernel_ext2_write_begin(g_dl.path, (uint32_t)total, 0x81A4) != 0) {
        g_dl.total = 0;
        return -1;
    }
    g_dl.began = 1;
    if (g_dl.prog) g_dl.prog(0, g_dl.total);
    return 0;
}

static int dl_on_data(const void *data, int len, void *ud) {
    (void)ud;
    if (len <= 0) return 0;
    if (WJZKernel_ext2_write_chunk(g_dl.off, data, (uint32_t)len) != 0) return -1;
    WJZKernel_sha256_update(&g_dl.sha, data, (uint32_t)len);
    g_dl.off += (uint32_t)len;
    if (g_dl.prog) g_dl.prog(g_dl.off, g_dl.total);
    return 0;
}

static int hex_equal_ci(const char *a, const char *b) {
    if (!a || !b || strlen(a) != strlen(b)) return 0;
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'F') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'F') y = (char)(y - 'A' + 'a');
        if (x != y) return 0;
    }
    return 1;
}

static void bytes_to_hex(const uint8_t *in, int n, char *out) {
    static const char *H = "0123456789abcdef";
    for (int i = 0; i < n; i++) {
        out[i * 2]     = H[in[i] >> 4];
        out[i * 2 + 1] = H[in[i] & 15];
    }
    out[n * 2] = 0;
}

int WJZKernel_account_download_update(const char *ver, const char *url,
                                      const char *expect_sha,
                                      char *saved, int scap,
                                      char *err, int ecap,
                                      void (*prog)(uint32_t got, uint32_t total)) {
    if (err && ecap > 0) err[0] = 0;
    if (saved && scap > 0) saved[0] = 0;

    if (!WJZKernel_ext2_ready()) {
        if (err) snprintf(err, (size_t)ecap, "磁盘没有挂载 ext2，无法保存到 /mnt");
        return -1;
    }
    if (!ver || !ver[0] || !url || !url[0]) {
        if (err) snprintf(err, (size_t)ecap, "版本号或下载地址为空");
        return -1;
    }

    /* 版本号来自服务器清单, 只接受字母数字点横线, 防止拼出奇怪的路径 */
    char safe[24];
    int sn = 0;
    for (const char *p = ver; *p && sn < (int)sizeof(safe) - 1; p++) {
        char c = *p;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
            (c >= 'A' && c <= 'Z') || c == '.' || c == '-')
            safe[sn++] = c;
        else break;
    }
    safe[sn] = 0;
    if (!safe[0]) {
        if (err) snprintf(err, (size_t)ecap, "版本号格式不对");
        return -1;
    }

    snprintf(g_dl.path, sizeof(g_dl.path), "/mnt/wjzos-%s.iso", safe);
    g_dl.prog = prog;
    g_dl.total = 0;
    g_dl.off = 0;

    WJZKernel_http_sink_t sink;
    sink.on_start = dl_on_start;
    sink.on_data  = dl_on_data;
    sink.ud       = 0;

    int got = 0;
    int rc = WJZKernel_http_download(url, &sink, &got, err, ecap);
    if (rc != 0) {
        if (g_dl.began) {
            WJZKernel_ext2_write_abort(g_dl.path);
            g_dl.began = 0;
        }
        return -1;
    }

    if (WJZKernel_ext2_write_end() != 0) {
        WJZKernel_ext2_write_abort(g_dl.path);
        g_dl.began = 0;
        if (err) snprintf(err, (size_t)ecap, "写回文件信息失败");
        return -1;
    }
    g_dl.began = 0;

    uint8_t digest[32];
    char hex[65];
    WJZKernel_sha256_final(&g_dl.sha, digest);
    bytes_to_hex(digest, 32, hex);

    /* 清单里没给哈希就只提示, 不拦下载 */
    if (expect_sha && expect_sha[0] && !hex_equal_ci(hex, expect_sha)) {
        WJZKernel_ext2_write_abort(g_dl.path);      /* 校验失败的文件不留 */
        if (err) {
            snprintf(err, (size_t)ecap,
                     "SHA256 不一致：期望 %.12s…，实际 %.12s…",
                     expect_sha, hex);
        }
        return -2;
    }

    if (saved && scap > 0) snprintf(saved, (size_t)scap, "%s", g_dl.path);
    if (prog) prog((uint32_t)got, (uint32_t)got);
    return 0;
}

/* ── 安装到 ISO 启动盘的 A/B 槽 ─────────────────────────────── */

static struct {
    int      kind;          /* 0=内核 1=initrd */
    char     letter;
    uint32_t total, off;
    WJZKernel_sha256_ctx sha;
    void (*prog)(uint32_t, uint32_t);
} g_isl;

static int isl_on_start(int total, void *ud) {
    (void)ud;
    if (total <= 0) return -1;
    g_isl.total = (uint32_t)total;
    g_isl.off = 0;
    WJZKernel_sha256_init(&g_isl.sha);
    if (WJZKernel_bootslot_begin(g_isl.letter, g_isl.kind) != 0) return -1;
    if (g_isl.prog) g_isl.prog(0, g_isl.total);
    return 0;
}

static int isl_on_data(const void *data, int len, void *ud) {
    (void)ud;
    if (len <= 0) return 0;
    if (WJZKernel_bootslot_write(data, (uint32_t)len) != 0) return -1;
    WJZKernel_sha256_update(&g_isl.sha, data, (uint32_t)len);
    g_isl.off += (uint32_t)len;
    if (g_isl.prog) g_isl.prog(g_isl.off, g_isl.total);
    return 0;
}

/* 下载一个文件到槽, 返回 0; 失败 err 带原因 */
static int isl_fetch(const char *url, char letter, int kind, const char *want_sha,
                     char *err, int ecap) {
    if (!url || !url[0]) {
        if (err) snprintf(err, (size_t)ecap, "清单缺少%s地址", kind ? "initrd" : "内核");
        return -1;
    }
    g_isl.letter = letter;
    g_isl.kind = kind;

    WJZKernel_http_sink_t sink;
    sink.on_start = isl_on_start;
    sink.on_data  = isl_on_data;
    sink.ud       = 0;

    int got = 0;
    int rc = WJZKernel_http_download(url, &sink, &got, err, ecap);
    if (rc != 0) {
        WJZKernel_bootslot_abort();
        return -1;
    }
    if (WJZKernel_bootslot_end() != 0) {
        if (err) snprintf(err, (size_t)ecap, "写槽失败 (槽位不够大?)");
        return -1;
    }

    uint8_t digest[32];
    char hex[65];
    WJZKernel_sha256_final(&g_isl.sha, digest);
    bytes_to_hex(digest, 32, hex);
    if (want_sha && want_sha[0] && !hex_equal_ci(hex, want_sha)) {
        if (err) snprintf(err, (size_t)ecap,
                          "%s SHA256 不一致 (期望 %.12s… 实际 %.12s…)",
                          kind ? "initrd" : "内核", want_sha, hex);
        return -2;                     /* 不切槽, 旧槽仍可启动 */
    }
    return 0;
}

/*
 * 设置页里调用安装时, 控制台回显会把字画到 UI 上, 用它临时关掉。
 */
static int s_quiet_ui;
void WJZKernel_account_quiet(int on) { s_quiet_ui = on ? 1 : 0; }

/*
 * `update -i`: 把服务器上的内核/initrd 写进非当前槽, 校验后切槽。
 * 前提是"混合 ISO 作为可写 virtio 硬盘"启动; 光盘启动会明确报错。
 */
int WJZKernel_account_install_update(char *err, int ecap,
                                     void (*prog)(uint32_t, uint32_t)) {
    if (err && ecap > 0) err[0] = 0;
    if (!WJZKernel_bootslot_ready()) {
        if (err) snprintf(err, (size_t)ecap,
                          "当前不是从可写 ISO 硬盘启动, 没有 A/B 槽");
        return -1;
    }

    char url[URL_MAX + 96];
    snprintf(url, sizeof(url), "%s/api/latest?ver=" WJZ_VERSION "&device=%s",
             s_endpoint, s_device);
    static char resp[2048];
    int rlen = 0;
    int rc = WJZKernel_http_get(url, resp, (int)sizeof(resp), &rlen, err, ecap);
    if (rc != 0) return -1;

    char ver[32] = "", ku[192] = "", ks[80] = "", iu[192] = "", is[80] = "";
    if (!json_field(resp, "version", ver, (int)sizeof(ver))) {
        if (err) snprintf(err, (size_t)ecap, "清单里没有 version");
        return -2;
    }
    json_field(resp, "kernel_url", ku, (int)sizeof(ku));
    json_field(resp, "kernel_sha256", ks, (int)sizeof(ks));
    json_field(resp, "initrd_url", iu, (int)sizeof(iu));
    json_field(resp, "initrd_sha256", is, (int)sizeof(is));
    if (!ku[0] || !iu[0]) {
        if (err) snprintf(err, (size_t)ecap, "服务器清单还是整 ISO 格式, 没有内核/initrd 地址");
        return -2;
    }

    char letter = WJZKernel_bootslot_next();
    if (!s_quiet_ui)
        WJZKernel_console_printf("  目标槽: %c (当前 %c), 版本 %s\n",
                                 letter, WJZKernel_bootslot_running(), ver);

    g_isl.prog = prog;
    rc = isl_fetch(ku, letter, 0, ks, err, ecap);
    if (rc != 0) {
        if (err) {
            char tmp[96];
            snprintf(tmp, sizeof(tmp), "内核: %s", err);
            snprintf(err, (size_t)ecap, "%s", tmp);
        }
        return rc;
    }
    if (!s_quiet_ui) {
        WJZKernel_console_puts("  内核写入完成, SHA256 ");
        WJZKernel_console_puts(ks[0] ? "通过\n" : "未提供, 跳过\n");
    }

    rc = isl_fetch(iu, letter, 1, is, err, ecap);
    if (rc != 0) {
        if (err) {
            char tmp[96];
            snprintf(tmp, sizeof(tmp), "initrd: %s", err);
            snprintf(err, (size_t)ecap, "%s", tmp);
        }
        return rc;
    }
    if (!s_quiet_ui) {
        WJZKernel_console_puts("  initrd 写入完成, SHA256 ");
        WJZKernel_console_puts(is[0] ? "通过\n" : "未提供, 跳过\n");
    }

    if (WJZKernel_bootslot_commit(letter) != 0) {
        if (err) snprintf(err, (size_t)ecap, "切换启动槽失败");
        return -3;
    }
    if (!s_quiet_ui)
        WJZKernel_console_printf("  已切到槽 %c。运行 reboot 从新内核启动。\n", letter);
    return 0;
}

/* 命令行 `update -d`: 查 + 下 + 校验, 进度打在控制台 */
static int g_upd_last_pct;

static void console_dl_prog(uint32_t got, uint32_t total) {
    int pct = total ? (int)((uint64_t)got * 100 / total) : 0;
    if (pct / 10 == g_upd_last_pct / 10 && pct != 100) return;
    g_upd_last_pct = pct;
    WJZKernel_console_printf("  %3d%%  %u / %u KB\n", pct,
                             (unsigned)(got / 1024), (unsigned)(total / 1024));
}

void WJZKernel_account_update_download(void) {
    char ver[32] = "", dl[192] = "", sha[80] = "", err[96] = "";

    WJZKernel_console_puts("\n  检查更新...\n");
    int rc = WJZKernel_account_check_update(ver, (int)sizeof(ver),
                                            dl, (int)sizeof(dl),
                                            sha, (int)sizeof(sha),
                                            err, (int)sizeof(err));
    if (rc != 0) {
        WJZKernel_console_printf("  检查失败: %s\n", err[0] ? err : "网络不通");
        return;
    }
    if (WJZKernel_version_cmp(ver, WJZ_VERSION) <= 0) {
        WJZKernel_console_puts("  已是最新版本 (" WJZ_VERSION ")。\n");
        return;
    }

    WJZKernel_console_printf("  有新版本 %s (当前 " WJZ_VERSION ")。\n", ver);
    WJZKernel_console_printf("  下载: %s\n", dl);
    if (!dl[0]) {
        WJZKernel_console_puts("  清单里没有下载地址。\n");
        return;
    }

    char path[128];
    g_upd_last_pct = -1;
    rc = WJZKernel_account_download_update(ver, dl, sha, path, (int)sizeof(path),
                                           err, (int)sizeof(err), console_dl_prog);
    if (rc == 0) {
        WJZKernel_console_printf("  已保存: %s\n", path);
        if (sha[0]) WJZKernel_console_puts("  SHA256 校验通过。\n");
        else        WJZKernel_console_puts("  清单没给 SHA256, 未校验。\n");
        WJZKernel_console_puts("  当前系统跑在只读光盘上，换内核请把这个 ISO 写到 U 盘/换盘启动。\n");
    } else {
        WJZKernel_console_printf("  下载失败: %s\n", err[0] ? err : "未知错误");
    }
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

/* 商店等模块要拼自己的 URL, 只读地拿一下当前上报地址 */
const char *WJZKernel_account_endpoint(void) { return s_endpoint; }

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
