/*
 * login.c — 开机登录页 + 账户/密码管理
 *
 * 数据：/etc/passwd，一行一个账号，`名字:sha256(密码)的十六进制:uid`。
 *       密码哈希为空 = 免登录（默认的 wjz 就是这样，不破坏原有开机流程）；
 *       /mnt/passwd 存在时优先，和 settings.conf 一个套路。
 *
 * 流程：main.c 在终端初始化之后、shell 之前调 WJZKernel_login_run()。
 *       需要登录时整屏画登录页，3 次机会，全失败就停在登录页；
 *       不需要登录（没有 passwd 或密码为空）时直接返回，什么都不画。
 *
 * 密码输入不回显明文，只打 `*`。
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

#define PASSWD_ETC "/etc/passwd"
#define PASSWD_MNT "/mnt/passwd"
#define USER_MAX   32
#define PASS_MAX   64
#define HASH_MAX   72   /* 64 个十六进制 + 结尾 0, 留点余量 */
#define TRIES      3

static char s_user[USER_MAX] = "wjz";

const char *WJZKernel_login_user(void) { return s_user; }

/* ── 密码哈希 ─────────────────────────────────────────────────── */

static void to_hex(const uint8_t in[32], char out[65]) {
    static const char *H = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out[i * 2]     = H[in[i] >> 4];
        out[i * 2 + 1] = H[in[i] & 0x0F];
    }
    out[64] = 0;
}

static void hash_pw(const char *pw, char out[65]) {
    uint8_t d[32];
    WJZKernel_sha256(pw, (size_t)strlen(pw), d);
    to_hex(d, out);
}

/* ── 读 /etc/passwd ─────────────────────────────────────────────── */

static int read_all(const char *path, char *buf, int cap) {
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) return -1;
    int n = (int)WJZKernel_vfs_read(fd, buf, (WJZKernel_size_t)(cap - 1));
    WJZKernel_vfs_close(fd);
    if (n < 0) return -1;
    buf[n] = 0;
    return n;
}

/* 把 /mnt 和 /etc 的 passwd 合起来读: /mnt 优先 */
static int load_passwd(char *buf, int cap) {
    if (read_all(PASSWD_MNT, buf, cap) >= 0) return 0;
    if (read_all(PASSWD_ETC, buf, cap) >= 0) return 0;
    return -1;
}

/* 在 passwd 内容里找 user 这一行, 取出哈希(可能为空串). 返回 1=找到 */
static int lookup(const char *content, const char *user, char *hash, int hcap) {
    const char *p = content;
    while (*p) {
        const char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r') eol++;

        const char *c = p;
        while (c < eol && *c != ':') c++;
        if (c < eol && (size_t)(c - p) == strlen(user) &&
            memcmp(p, user, (size_t)(c - p)) == 0) {
            c++;                                   /* 跳过 ':' */
            int n = 0;
            while (c < eol && *c != ':' && n < hcap - 1) hash[n++] = *c++;
            hash[n] = 0;
            return 1;
        }

        p = eol;
        while (*p == '\n' || *p == '\r') p++;
    }
    return 0;
}

/* ── 备用: 密码为空 = 免登录 ─────────────────────────────────── */

static int need_login(void) {
    char buf[1024], hash[HASH_MAX];
    if (load_passwd(buf, (int)sizeof(buf)) != 0) return 0;
    if (!lookup(buf, s_user, hash, HASH_MAX)) return 0;
    return hash[0] != 0;
}

/* ── 输入 ─────────────────────────────────────────────────────── */

/* 读一行, mask=1 时只回显 '*'。返回 0 = Ctrl-C/EOF 放弃 */
static int read_field(char *buf, int cap, int mask) {
    int len = 0;
    for (;;) {
        int c = (unsigned char)WJZKernel_console_getchar();
        if (!c) continue;

        if (c == '\n' || c == '\r') { WJZKernel_console_putc('\n'); break; }
        if (c == 3 || c == 4) { WJZKernel_console_puts("^C\n"); return 0; }
        if (c == '\b' || c == 127) {
            if (len > 0) { len--; WJZKernel_console_putc('\b'); }
            continue;
        }
        if ((unsigned char)c < 32) continue;
        if ((unsigned char)c >= 0x80) continue;      /* 方向键等哨兵值 */
        if (len < cap - 1) {
            buf[len++] = (char)c;
            WJZKernel_console_putc(mask ? '*' : (char)c);
        }
    }
    buf[len] = 0;
    return 1;
}

/* ── 登录页 ───────────────────────────────────────────────────── */

static void draw_frame(int dark, int tries) {
    WJZKernel_console_set_color(dark ? 7 : 0, dark ? 0 : 15);
    WJZKernel_console_clear();

    WJZKernel_console_puts("\n\n");
    WJZKernel_console_puts("        +--------------------------------------+\n");
    WJZKernel_console_puts("        |                                      |\n");
    WJZKernel_console_puts("        |     W J Z O S   0 . 1 . 3            |\n");
    WJZKernel_console_puts("        |     登 录                            |\n");
    WJZKernel_console_puts("        |                                      |\n");
    WJZKernel_console_puts("        +--------------------------------------+\n\n");

    if (tries > 0 && tries < TRIES) {
        WJZKernel_console_set_color(12, dark ? 0 : 15);
        WJZKernel_console_printf("        用户名或密码不对, 还剩 %d 次\n\n", tries);
    }
    WJZKernel_console_set_color(dark ? 7 : 0, dark ? 0 : 15);
}

static int eq_hex(const char *a, const char *b) {
    for (int i = 0; i < 64; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'F') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'F') y = (char)(y - 'A' + 'a');
        if (x != y) return 0;
    }
    return a[64] == 0 && b[64] == 0;
}

/* 校验一次。返回 1 = 通过 */
static int check(const char *user, const char *pw) {
    char buf[1024], stored[HASH_MAX], calc[65];
    if (load_passwd(buf, (int)sizeof(buf)) != 0) return 1;   /* 没文件: 放行 */
    if (!lookup(buf, user, stored, HASH_MAX)) return 0;
    if (!stored[0]) return 1;                                /* 空密码 */
    hash_pw(pw, calc);
    if (strlen(stored) != 64) return 0;
    return eq_hex(stored, calc);
}

int WJZKernel_login_run(void) {
    int dark = !WJZKernel_term_theme_is_light();
    if (!need_login()) return 0;

    for (;;) {
        for (int t = TRIES; t > 0; t--) {
            char user[USER_MAX], pw[PASS_MAX];

            draw_frame(dark, t);

            WJZKernel_console_puts("        用户名 [默认 wjz]: ");
            if (!read_field(user, USER_MAX, 0)) continue;
            if (!user[0]) strcpy(user, "wjz");

            WJZKernel_console_puts("        密  码: ");
            if (!read_field(pw, PASS_MAX, 1)) continue;

            if (check(user, pw)) {
                strcpy(s_user, user);
                WJZKernel_console_set_color(dark ? 7 : 0, dark ? 0 : 15);
                WJZKernel_console_clear();
                WJZKernel_console_printf("\n  欢迎回来, %s。\n", s_user);
                return 0;
            }
        }

        /* 三次都错: 停在登录页, 回车重新给三次机会 */
        draw_frame(dark, 0);
        WJZKernel_console_set_color(12, dark ? 0 : 15);
        WJZKernel_console_puts("        登录失败 3 次, 停在登录页。\n");
        WJZKernel_console_puts("        回车重新来一次\n\n");
        WJZKernel_console_set_color(dark ? 7 : 0, dark ? 0 : 15);
        char dummy[PASS_MAX];
        read_field(dummy, PASS_MAX, 1);
    }
}

/* ── 改密码 (也供 shell 的 passwd 命令用) ─────────────────────── */

/* 把 passwd 内容里 user 那一行替换成 name:hash:uid, 没有就追加 */
static int build_passwd(const char *old, const char *user,
                        const char *hash, char *out, int cap) {
    int len = 0, done = 0;
    const char *p = old ? old : "";

    while (*p) {
        const char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r') eol++;

        const char *c = p;
        while (c < eol && *c != ':') c++;
        int is_me = (c < eol) && (size_t)(c - p) == strlen(user) &&
                    memcmp(p, user, (size_t)(c - p)) == 0;

        if (is_me) {
            if (!done && len < cap - 80) {
                len += snprintf(out + len, (size_t)(cap - len), "%s:%s:0\n", user, hash);
                done = 1;
            }
        } else if (eol > p && len < cap - 4) {
            int n = (int)(eol - p);
            if (len + n + 2 < cap) {
                memcpy(out + len, p, (size_t)n);
                len += n;
                out[len++] = '\n';
            }
        }

        p = eol;
        while (*p == '\n' || *p == '\r') p++;
    }

    if (!done && len < cap - 80)
        len += snprintf(out + len, (size_t)(cap - len), "%s:%s:0\n", user, hash);
    return len;
}

static int write_passwd(const char *user, const char *pw) {
    char hash[65], old[1024], out[1200];
    hash_pw(pw, hash);
    if (load_passwd(old, (int)sizeof(old)) != 0) old[0] = 0;
    int len = build_passwd(old, user, hash, out, (int)sizeof(out));

    /* /etc 在 ramfs 上: 追加写, 必须 O_TRUNC */
    WJZKernel_fd_t fd = WJZKernel_vfs_open(PASSWD_ETC, 0x100 | 0x200, 0644);
    if (fd >= 0) {
        WJZKernel_vfs_write(fd, out, (WJZKernel_size_t)len);
        WJZKernel_vfs_close(fd);
    }

    /* ext2: 整文件重建 */
    if (WJZKernel_ext2_ready()) {
        WJZKernel_ext2_unlink(PASSWD_MNT);
        WJZKernel_ext2_create(PASSWD_MNT, out, (uint32_t)len, 0x81A4);
    }
    return 0;
}

/* 非交互式改密码: 设置页的「账户 → 修改密码」对话框用这个 */
int WJZKernel_login_set_password(const char *pw) {
    write_passwd(WJZKernel_login_user(), pw);
    return 0;
}

void WJZKernel_login_passwd(void) {
    int dark = !WJZKernel_term_theme_is_light();
    char a[PASS_MAX], b[PASS_MAX];

    WJZKernel_console_set_color(dark ? 7 : 0, dark ? 0 : 15);
    WJZKernel_console_puts("  改密码 (直接回车 = 取消)\n");
    WJZKernel_console_puts("  新密码: ");
    if (!read_field(a, PASS_MAX, 1) || !a[0]) { WJZKernel_console_puts("  已取消\n"); return; }
    WJZKernel_console_puts("  再输一次: ");
    if (!read_field(b, PASS_MAX, 1)) return;

    if (strcmp(a, b) != 0) {
        WJZKernel_console_set_color(12, dark ? 0 : 15);
        WJZKernel_console_puts("  两次输入不一样, 没改。再试一次 `passwd`\n");
        WJZKernel_console_set_color(dark ? 7 : 0, dark ? 0 : 15);
        return;
    }

    write_passwd(WJZKernel_login_user(), a);

    WJZKernel_console_set_color(10, dark ? 0 : 15);
    WJZKernel_console_puts("  密码已更新, 写入 /etc/passwd");
    if (WJZKernel_ext2_ready()) WJZKernel_console_puts(" 并镜像到 /mnt/passwd");
    WJZKernel_console_puts(", 下次开机生效。\n");
    WJZKernel_console_set_color(dark ? 7 : 0, dark ? 0 : 15);
}
