/*
 * settings.c — 内核内建的「设置」页
 *
 * 位置：shell 里敲 `settings`（不是 classisland-settings，也不叫 wjz-settings）。
 * 数据：/etc/settings.conf，一行一个 key=value，键名和桌面端
 *       (desktop/crates/wjz-settings) 完全一致，两边改的是同一套语义。
 *       改动即时写回文件；/mnt 挂上 ext2 时再镜像一份到 /mnt/settings.conf，
 *       下次启动优先读 /mnt 那份，所以重启后设置还在。
 *
 * 操作：Esc 退出；↑↓ 选条目；Enter / ←→ 改值；鼠标点左侧导航切页、
 *       点右侧控件改值；右上角 × 关闭。
 */

#include "WJZKernel.h"
#include "fb.h"
#include "font.h"
#include "cursor.h"
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

/* ── 配色（浅色 / 深色两套，跟桌面端一样的 Fluent 语义） ───────── */

typedef struct {
    uint32_t base, pane, card, stroke, text, sub, accent, accent_dim, hover;
} KPal;

static KPal g_pal;

static void set_pal(int dark) {
    if (dark) {
        g_pal.base = 0x202020; g_pal.pane = 0x202020; g_pal.card = 0x2C2C2C;
        g_pal.stroke = 0x3A3A3A; g_pal.text = 0xF5F5F5; g_pal.sub = 0x9A9AA4;
        g_pal.accent = 0x4CC2FF; g_pal.accent_dim = 0x2A6E8C;
        g_pal.hover = 0x303030;
    } else {
        g_pal.base = 0xF3F3F3; g_pal.pane = 0xEDEDF2; g_pal.card = 0xFFFFFF;
        g_pal.stroke = 0xE2E2E8; g_pal.text = 0x1A1A1A; g_pal.sub = 0x66666C;
        g_pal.accent = 0x0078D4; g_pal.accent_dim = 0x8CC7F0;
        g_pal.hover = 0xE8E8EE;
    }
}

/* ── 条目表 ───────────────────────────────────────────────────
 * 键名和桌面端一一对应；opts 里就是界面上看到的文字。
 * 桌面端是数字序号落盘（0/1/2…），这里存同一个序号。 */

typedef enum { K_SWITCH, K_CHOICE, K_ACTION, K_INFO } KKind;

typedef struct {
    const char *key;
    const char *label;
    const char *desc;
    KKind kind;
    const char *opts[6];
    int nopts;
    int sec;
    int def;
} KItem;

#define N_ITEMS 21   /* 卡片数必须和下面 g_items 的条目数一致, 少了会静默丢条目 */
#define N_SEC   7

static const char *SEC_NAME[N_SEC] = { "启动", "显示", "外观", "输入", "关于", "账户", "开发者" };

static KItem g_items[N_ITEMS] = {
    /* 0 启动 */
    { "start_mode", "启动后进入", "进桌面还是进命令行", K_CHOICE,
      { "桌面", "命令行", "上次会话", 0 }, 3, 0, 0 },
    { "boot_log", "显示内核日志", "开机时打印初始化日志", K_SWITCH,
      { "关", "开", 0, 0 }, 2, 6, 0 },   /* 已移到「开发者」页 */
    { "selftest", "开机自检", "检查内存、磁盘和 USB", K_SWITCH,
      { "关", "开", 0, 0 }, 2, 0, 0 },
    { "crash_mode", "出错时的处理", "panic 之后怎么办", K_CHOICE,
      { "停在错误屏", "自动重启", "关机", 0 }, 3, 0, 0 },
    /* RTC 存的是 UTC (虚拟机和多数主板都是), date 要加上这个偏移才是本地时间。
     * 老机器 CMOS 里直接存本地时间的, 把它设成 UTC 就行。 */
    { "utc_offset", "时区", "RTC 是 UTC 时加上这个偏移才是本地时间", K_CHOICE,
      { "UTC-8", "UTC-4", "UTC", "UTC+4", "UTC+8" }, 5, 0, 4 },
    /* 1 显示 */
    { "resolution", "分辨率", "帧缓冲尺寸", K_CHOICE,
      { "1024x768", "1280x720", "800x600", 0 }, 3, 1, 0 },
    { "bpp", "颜色深度", "每像素多少位", K_CHOICE,
      { "32 位", "24 位", "16 位", 0 }, 3, 1, 0 },
    { "ui_scale", "界面缩放", "整体放大界面元素", K_CHOICE,
      { "100%", "125%", "150%", 0 }, 3, 1, 0 },
    { "cursor_size", "光标大小", "鼠标指针边长", K_CHOICE,
      { "小", "中", "大", 0 }, 3, 1, 1 },
    /* 2 外观 */
    { "theme", "颜色模式", "窗口和卡片的明暗", K_CHOICE,
      { "跟随系统", "明亮", "暗色", 0 }, 3, 2, 0 },
    { "anim", "界面动画", "页面切换动画", K_SWITCH,
      { "关", "开", 0, 0 }, 2, 2, 1 },
    { "bg_alpha", "背景不透明度", "桌面色底的深浅", K_CHOICE,
      { "0%", "25%", "50%", "100%" }, 4, 2, 1 },
    /* 3 输入 */
    { "layout", "键盘布局", "按哪个地区解释扫描码", K_CHOICE,
      { "US 101", "UK", "德语", 0 }, 3, 3, 0 },
    { "touch_abs", "触控绝对坐标", "触控屏按 HID 绝对坐标定位", K_SWITCH,
      { "关", "开", 0, 0 }, 2, 3, 1 },
    { "touch_flip_y", "触控上下翻转", "手指上下方向反了就打开它", K_SWITCH,
      { "关", "开", 0, 0 }, 2, 3, 0 },
    { "touch_flip_x", "触控左右翻转", "手指左右方向反了就打开它", K_SWITCH,
      { "关", "开", 0, 0 }, 2, 3, 0 },
    /* 5 账户 (都不落盘): 设备 ID / 注册状态 + 两个动作 */
    { "device_id", "设备 ID", "这台机器的唯一标识 (统计用)", K_INFO,
      { 0 }, 0, 5, 0 },
    { "reg_state", "注册状态", "注册后把设备和版本上报, 用来统计和推更新", K_INFO,
      { 0 }, 0, 5, 0 },
    { "register", "注册账号", "填用户名 + 邮箱, 同意后上报 (联网需先 net dhcp)", K_ACTION,
      { 0 }, 0, 5, 0 },
    { "update", "检查更新", "有新版本就装进另一个槽（没槽才下到 /mnt）", K_ACTION,
      { 0 }, 0, 5, 0 },
    /* 6 开发者: 默认整页隐藏, 只有解锁标记为 1 时才出现。
       dev_unlock 自己不画在页面上 (sec = -1), 只用来落盘。 */
    { "dev_unlock", "开发者模式", "解锁标记, 不显示在界面上", K_SWITCH,
      { "关", "开", 0, 0 }, 2, -1, 0 },
}; /* 21 items */

/* ── 状态 ───────────────────────────────────────────────────── */

#define CONF_ETC "/etc/settings.conf"
#define CONF_MNT "/mnt/settings.conf"

static int g_val[N_ITEMS];
static int g_sec;
static int g_sel;              /* 当前选中的条目下标 */
static int g_close;            /* 动作按钮要求退出设置页 */
static char g_status[64];
static int g_dark;

/* 开发者页默认隐藏: g_dev 只有 dev_unlock=1 时才为真 */
#define DEV_UNLOCK_IDX (N_ITEMS - 1)
#define DEV_SEC        6
static int g_dev;

/* 「关于」页版本号: 点三下开彩蛋, 所以要记住这块矩形 */
static int g_ver_x, g_ver_y, g_ver_w, g_ver_h;
static int g_ver_clicks;

#define SAVE_MAX (1024 * 4 * 768)
static uint8_t *g_screen_save;          /* 进入设置页时 malloc, 退出时 free */
static uint32_t g_save_bytes;

/* 行布局缓存：redraw 时算好，点击时查表 */
#define MAX_ROWS N_ITEMS
static int g_row_item[MAX_ROWS];
static int g_row_y[MAX_ROWS];
static int g_row_h[MAX_ROWS];
static int g_row_ctl_x[MAX_ROWS];
static int g_nrows;

#define MAX_NAV N_SEC
static int g_nav_y[MAX_NAV];
static int g_nav_h;

/* ── 文字绘制（和 browser.c 一样的字模路径） ─────────────────── */

static int utf8_next(const unsigned char *s, uint32_t *cp) {
    if (s[0] < 0x80) { *cp = s[0]; return 1; }
    if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(s[0] & 0x1F) << 6) | (s[1] & 0x3F);
        return 2;
    }
    if ((s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(s[0] & 0x0F) << 12)
           | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        return 3;
    }
    if ((s[0] & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 &&
        (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(s[0] & 0x07) << 18)
           | ((uint32_t)(s[1] & 0x3F) << 12)
           | ((uint32_t)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        return 4;
    }
    *cp = '?';
    return 1;
}

static int cp_w(uint32_t cp, int scale) { return (cp < 0x80 ? 8 : 16) * scale; }

static void draw_text(int x, int y, const char *s, int scale, uint32_t fg, uint32_t bg) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        uint32_t cp;
        int n = utf8_next(p, &cp);
        const uint8_t *g;
        int gw;
        if (cp < 0x80) { g = WJZKernel_font_ascii((uint8_t)cp); gw = 8; }
        else           { g = WJZKernel_font_cjk(cp);            gw = 16; }
        if (!g) { g = WJZKernel_font_ascii('?'); gw = 8; }
        for (int gy = 0; gy < 16 && g; gy++) {
            for (int gx = 0; gx < gw; gx++) {
                int on = (g[gy * ((gw + 7) / 8) + (gx >> 3)] >> (7 - (gx & 7))) & 1;
                for (int sy = 0; sy < scale; sy++)
                    for (int sx = 0; sx < scale; sx++)
                        WJZKernel_fb_putpixel((uint32_t)(x + gx * scale + sx),
                                              (uint32_t)(y + gy * scale + sy),
                                              on ? fg : bg);
            }
        }
        x += cp_w(cp, scale);
        p += n;
    }
}

static int text_w(const char *s, int scale) {
    const unsigned char *p = (const unsigned char *)s;
    int w = 0;
    while (*p) {
        uint32_t cp;
        int n = utf8_next(p, &cp);
        w += cp_w(cp, scale);
        p += n;
    }
    return w;
}

/* ── 控件绘制 ───────────────────────────────────────────────── */

static void fill(int x, int y, int w, int h, uint32_t c) {
    WJZKernel_fb_fill((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h, c);
}

static void draw_switch(int x, int y, int on) {
    int w = 40, h = 20;
    fill(x, y, w, h, on ? g_pal.accent : (g_dark ? 0x5A5A62 : 0xB6B6BE));
    /* 轨道两端各削掉一点，视觉上像圆角（帧缓冲没有抗锯齿，只能这样凑） */
    fill(x, y, 3, 3, g_pal.card);
    fill(x, y + h - 3, 3, 3, g_pal.card);
    fill(x + w - 3, y, 3, 3, g_pal.card);
    fill(x + w - 3, y + h - 3, 3, 3, g_pal.card);
    int kx = on ? x + w - 18 : x + 2;
    fill(kx, y + 2, 16, 16, 0xFFFFFF);
}

static void draw_choice(int x, int y, const char *value) {
    /* 白底描边小盒子，右边一个三角形 */
    fill(x, y, 150, 26, g_pal.card);
    fill(x, y, 150, 1, g_pal.stroke);
    fill(x, y + 25, 150, 1, g_pal.stroke);
    fill(x, y, 1, 26, g_pal.stroke);
    fill(x + 149, y, 1, 26, g_pal.stroke);
    draw_text(x + 10, y + 5, value, 1, g_pal.text, g_pal.card);
    fill(x + 130, y + 11, 9, 2, g_pal.sub);
    fill(x + 131, y + 13, 7, 2, g_pal.sub);
    fill(x + 132, y + 15, 5, 2, g_pal.sub);
    fill(x + 133, y + 17, 3, 2, g_pal.sub);
}

/* ── 配置文件读写 ───────────────────────────────────────────── */

static KItem *item_by_key(const char *key) {
    for (int i = 0; i < N_ITEMS; i++) {
        if (g_items[i].kind != K_SWITCH && g_items[i].kind != K_CHOICE)
            continue;                          /* 动作/只读条目不落盘 */
        if (strcmp(g_items[i].key, key) == 0) return &g_items[i];
    }
    return NULL;
}

static void apply_defaults(void) {
    for (int i = 0; i < N_ITEMS; i++) g_val[i] = g_items[i].def;
}

/* 读一个文件，把 key=value 填进来；文件不存在返回 -1 */
static int load_file(const char *path) {
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) return -1;

    char buf[4096];
    int n = (int)WJZKernel_vfs_read(fd, buf, sizeof(buf) - 1);
    WJZKernel_vfs_close(fd);
    if (n <= 0) return -1;
    buf[n] = 0;

    char *line = buf;
    while (*line) {
        char *eol = line;
        while (*eol && *eol != '\n' && *eol != '\r') eol++;
        int had_nl = (*eol != 0);
        *eol = 0;                       /* 先记下来再截断, 否则找不到下一行 */

        if (line[0] && line[0] != '#') {
            char *eq = line;
            while (*eq && *eq != '=') eq++;
            if (*eq == '=') {
                *eq = 0;
                KItem *it = item_by_key(line);
                if (it) {
                    int v = 0;
                    const char *s = eq + 1;
                    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
                    if (v < 0) v = 0;
                    if (v >= it->nopts) v = it->nopts - 1;
                    g_val[it - g_items] = v;
                }
            }
        }

        line = had_nl ? eol + 1 : eol;
        /* 跳过多余的回车 */
        while (*line == '\n' || *line == '\r') line++;
    }
    return 0;
}

static void load_all(void) {
    apply_defaults();
    /* /mnt 那份是用户改过、重启后还在的；没有就退回 initrd 里的默认文件 */
    if (load_file(CONF_MNT) != 0) load_file(CONF_ETC);
    g_dark = (g_val[8] == 2);
    g_dev = g_val[DEV_UNLOCK_IDX] != 0;
    set_pal(g_dark);
}

/* 这一页要不要出现在左侧导航里 */
static int sec_visible(int s) {
    if (s < 0 || s >= N_SEC) return 0;
    return s != DEV_SEC || g_dev;
}

static int next_sec(int s, int dir) {
    do { s = (s + dir + N_SEC) % N_SEC; } while (!sec_visible(s));
    return s;
}

static int build_conf(char *buf, int cap) {
    int len = 0;
    len += snprintf(buf + len, (size_t)(cap - len),
                    "# WJZOS settings (键名与 desktop/crates/wjz-settings 一致)\n");
    for (int i = 0; i < N_ITEMS && len < cap - 32; i++) {
        if (g_items[i].kind != K_SWITCH && g_items[i].kind != K_CHOICE) continue;
        len += snprintf(buf + len, (size_t)(cap - len),
                        "%s=%d\n", g_items[i].key, g_val[i]);
    }
    return len;
}

static int write_file(const char *path) {
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0x100 | 0x200, 0644); /* O_CREAT|O_TRUNC */
    if (fd < 0) return -1;

    char buf[1024];
    int len = build_conf(buf, (int)sizeof(buf));

    WJZKernel_vfs_write(fd, buf, (WJZKernel_size_t)len);
    WJZKernel_vfs_close(fd);
    return 0;
}

/* ext2 的 vfs_ops 只支持整文件读, 不支持 O_CREAT, 新建要用 ext2_create;
 * ext2_create 不允许覆盖已存在文件, 所以先 unlink 再建。
 * 这就是 /mnt/settings.conf 每次都被整份重写的原因。 */
static int mirror_file(void) {
    if (!WJZKernel_ext2_ready()) return -1;

    char buf[1024];
    int len = build_conf(buf, (int)sizeof(buf));

    WJZKernel_ext2_unlink(CONF_MNT);
    /* 注意: ext2_create 成功时返回新建 inode 号 (正数), 不是 0 */
    return WJZKernel_ext2_create(CONF_MNT, buf, (uint32_t)len, 0x81A4) > 0 ? 0 : -1;
}

static void save_all(void) {
    int ok = write_file(CONF_ETC) == 0;
    int mir = mirror_file();
    if (!ok)
        snprintf(g_status, sizeof(g_status), "写入失败");
    else if (mir == 0)
        snprintf(g_status, sizeof(g_status), "已写入 /etc 并镜像到 /mnt");
    else
        snprintf(g_status, sizeof(g_status), "已写入 /etc/settings.conf");
}

/* 账户页的只读值 */
static const char *info_value(const char *key) {
    if (strcmp(key, "device_id") == 0) return WJZKernel_account_device();
    if (strcmp(key, "reg_state") == 0)
        return WJZKernel_account_registered() ? "已注册" : "未注册";
    return "";
}

/* ── 绘制 ───────────────────────────────────────────────────── */

#define NAV_W  190
#define TOP_H  48
#define CARD_H 64
#define CARD_GAP 8
#define LEFT   (NAV_W + 24)
#define CTL_W  150

static int right_edge(void) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    return fb ? (int)fb->width - 24 : 1000;
}

static void redraw(void) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb) return;

    set_pal(g_val[8] == 2);
    WJZKernel_cursor_hide();

    fill(0, 0, (int)fb->width, (int)fb->height, g_pal.base);

    /* 顶栏 */
    fill(0, 0, (int)fb->width, TOP_H, g_pal.pane);
    draw_text(24, 12, "设置", 2, g_pal.text, g_pal.pane);
    {
        const char *tag = "settings.conf";
        int w = text_w(tag, 1);
        draw_text((int)fb->width - 40 - w, 16, tag, 1, g_pal.sub, g_pal.pane);
        draw_text((int)fb->width - 32, 10, "×", 2, g_pal.sub, g_pal.pane);
    }

    /* 左侧导航 */
    fill(0, TOP_H, NAV_W, (int)fb->height - TOP_H, g_pal.pane);
    g_nav_h = 40;
    g_ver_h = 0;                    /* 只有「关于」页会重新登记版本号矩形 */
    {
        int row = 0;
        for (int s = 0; s < N_SEC; s++) {
            if (!sec_visible(s)) continue;
            int y = TOP_H + 16 + row * (g_nav_h + 2);
            g_nav_y[s] = y;
            if (s == g_sec) {
                fill(4, y, NAV_W - 8, g_nav_h, g_pal.hover);
                fill(4, y + 8, 3, g_nav_h - 16, g_pal.accent);
            }
            uint32_t fg = (s == g_sec) ? g_pal.text : g_pal.sub;
            draw_text(40, y + 12, SEC_NAME[s], 1, fg, (s == g_sec) ? g_pal.hover : g_pal.pane);
            row++;
        }
    }

    /* 右侧内容 */
    {
        int x = LEFT;
        int w = right_edge() - x;
        int y = TOP_H + 22;
        draw_text(x, y, SEC_NAME[g_sec], 2, g_pal.text, g_pal.base);
        y += 44;

        g_nrows = 0;
        for (int i = 0; i < N_ITEMS; i++) {
            if (g_items[i].sec != g_sec) continue;

            fill(x, y, w, CARD_H, g_pal.card);
            fill(x, y, w, 1, g_pal.stroke);
            fill(x, y + CARD_H - 1, w, 1, g_pal.stroke);

            if (i == g_sel) fill(x, y, 3, CARD_H, g_pal.accent);

            draw_text(x + 18, y + 12, g_items[i].label, 1, g_pal.text, g_pal.card);
            draw_text(x + 18, y + 34, g_items[i].desc, 1, g_pal.sub, g_pal.card);

            int cy = y + (CARD_H - 20) / 2;
            if (g_items[i].kind == K_SWITCH) {
                draw_switch(right_edge() - 40, cy + 2, g_val[i] != 0);
                g_row_ctl_x[g_nrows] = right_edge() - 60;
            } else if (g_items[i].kind == K_INFO) {
                const char *v = info_value(g_items[i].key);
                int vw = text_w(v, 1);
                draw_text(right_edge() - 10 - vw, cy + 6, v,
                          1, g_pal.sub, g_pal.card);
                g_row_ctl_x[g_nrows] = right_edge() - 100;
            } else if (g_items[i].kind == K_ACTION) {
                int bx = right_edge() - 96;
                fill(bx, cy, 92, 26, g_pal.accent);
                draw_text(bx + 22, cy + 5, "执行", 1, 0xFFFFFF, g_pal.accent);
                g_row_ctl_x[g_nrows] = bx;
            } else {
                const char *v = g_items[i].opts[g_val[i]];
                draw_choice(right_edge() - CTL_W - 4, y + (CARD_H - 26) / 2, v);
                g_row_ctl_x[g_nrows] = right_edge() - CTL_W - 4;
            }

            g_row_item[g_nrows] = i;
            g_row_y[g_nrows] = y;
            g_row_h[g_nrows] = CARD_H;
            g_nrows++;
            y += CARD_H + CARD_GAP;
        }

        if (g_sec == 4) {   /* 关于页：只读信息 */
            const char *rows[4][2] = {
                { "版本",      "WJZOS " WJZ_VERSION },
                { "内核",      "WJZKernel · Multiboot2" },
                { "设置文件",  CONF_ETC },
                { "备用文件",  CONF_MNT " (ext2 挂上后镜像)" },
            };
            for (int r = 0; r < 4; r++) {
                fill(x, y, w, 52, g_pal.card);
                fill(x, y, w, 1, g_pal.stroke);
                fill(x, y + 51, w, 1, g_pal.stroke);
                draw_text(x + 18, y + 10, rows[r][0], 1, g_pal.text, g_pal.card);
                draw_text(x + 18, y + 28, rows[r][1], 1, g_pal.sub, g_pal.card);
                if (r == 0) {           /* 版本号: 点三下才有的东西 */
                    g_ver_x = x + 10;
                    g_ver_y = y + 24;
                    g_ver_w = w - 20;
                    g_ver_h = 24;
                }
                y += 60;
            }
        }
    }

    /* 底部提示 */
    {
        int hy = (int)fb->height - 24;
        fill(0, hy, (int)fb->width, 24, g_pal.pane);
        const char *hint = "Esc 退出 · Tab/数字切页 · ↑↓ 选择 · Enter/←→ 改值 · 鼠标点右侧控件 · 改动立即写盘";
        draw_text(16, hy + 4, hint, 1, g_pal.sub, g_pal.pane);
        if (g_status[0]) {
            int w = text_w(g_status, 1);
            draw_text((int)fb->width - 16 - w, hy + 4, g_status, 1, g_pal.accent, g_pal.pane);
        }
    }

    WJZKernel_cursor_show();
}

/* ── 屏幕备份 / 恢复 ────────────────────────────────────────── */
/*
 * 不再开 3MB 静态数组: 用 snap.c 的行程压缩, 一块 352KB 缓冲按需 malloc。
 * 压不下 (极花哨的画面) 或堆不够时 g_save_bytes = 0, 退出时走清屏退路。
 */

static void screen_save(void) {
    if (!g_screen_save) g_screen_save = (uint8_t *)malloc(WJZKernel_snap_cap());
    if (!g_screen_save) { g_save_bytes = 0; return; }
    int n = WJZKernel_snap_encode(g_screen_save, WJZKernel_snap_cap(), 0);
    g_save_bytes = (n > 0) ? (uint32_t)n : 0;
}

static void screen_restore(void) {
    if (g_screen_save && g_save_bytes)
        WJZKernel_snap_decode(g_screen_save, g_save_bytes, 0);
    if (g_screen_save) free(g_screen_save);
    g_screen_save = NULL;
    g_save_bytes = 0;
}

/* ── 弹窗类交互 ─────────────────────────────────────────────── */

/* 下载进度条: 百分比变了才重画, 免得 4KB 一次刷爆帧缓冲 */
static int g_dl_pct = -1;

static void download_progress_ui(uint32_t got, uint32_t total) {
    int pct = total ? (int)((uint64_t)got * 100 / total) : 0;
    if (pct == g_dl_pct) return;
    g_dl_pct = pct;

    char body[96];
    snprintf(body, sizeof(body), "%u / %u KB",
             (unsigned)(got / 1024), (unsigned)(total / 1024));
    WJZKernel_dialog_progress("正在下载更新", body, pct, g_dark);
}

/* 安装进度: 和下载共用一套对话框, 只是标题不同 */
static void install_progress_ui(uint32_t got, uint32_t total) {
    int pct = total ? (int)((uint64_t)got * 100 / total) : 0;
    if (pct == g_dl_pct) return;
    g_dl_pct = pct;

    char body[96];
    snprintf(body, sizeof(body), "%u / %u KB",
             (unsigned)(got / 1024), (unsigned)(total / 1024));
    WJZKernel_dialog_progress("正在安装更新", body, pct, g_dark);
}

/* 设置页里点「检查更新」: 查到新版本可以直接下到 /mnt 并校验 */
static void check_update_ui(void) {
    WJZKernel_dialog_busy("检查更新",
                          "正在连接更新服务器...\n网络慢的时候可能要几十秒。",
                          g_dark);

    char ver[32] = "";
    char dl[192] = "";
    char sha[80] = "";
    char err[96] = "";
    int rc = WJZKernel_account_check_update(ver, (int)sizeof(ver),
                                            dl, (int)sizeof(dl),
                                            sha, (int)sizeof(sha),
                                            err, (int)sizeof(err));

    redraw();   /* 把等待框擦掉, 留干净的页面给结果框 */

    if (rc != 0) {
        if (rc == -2) {
            WJZKernel_dialog("检查更新", "服务器清单里没有版本号，无法判断。",
                             "好的", 0, 0, g_dark, 0);
        } else {
            char body[280];
            snprintf(body, sizeof(body),
                     "连不上更新服务器\n%s\n\n地址可以用 account server 改；没联网先 net dhcp。",
                     err[0] ? err : "网络不通");
            WJZKernel_dialog("检查更新", body, "好的", 0, 0, g_dark, 0);
        }
        redraw();
        return;
    }

    if (WJZKernel_version_cmp(ver, WJZ_VERSION) <= 0) {
        WJZKernel_dialog("检查更新", "已是最新版本 " WJZ_VERSION "。",
                         "好的", 0, 0, g_dark, 0);
        redraw();
        return;
    }

    /*
     * 能写 A/B 槽时优先就地装: 不用 /mnt, 只下 4MB 内核 + initrd。
     * 这是 UTM/光盘这类没有数据盘的机器唯一能自更新的路子。
     */
    if (WJZKernel_bootslot_ready()) {
        char tgt = WJZKernel_bootslot_next();
        char body[320];
        snprintf(body, sizeof(body),
                 "发现新版本 %s\n当前版本 " WJZ_VERSION "\n\n"
                 "装进槽 %c (当前 %c)，只下内核和 initrd，装完重启生效。",
                 ver, tgt, WJZKernel_bootslot_running());
        int r = WJZKernel_dialog("检查更新", body, "安装", "稍后", 0, g_dark, 0);
        redraw();
        if (r != WJZ_DLG_PRIMARY) return;

        char ierr[128] = "";
        g_dl_pct = -1;
        WJZKernel_account_quiet(1);
        int irc = WJZKernel_account_install_update(ierr, (int)sizeof(ierr),
                                                   install_progress_ui);
        WJZKernel_account_quiet(0);
        g_dl_pct = -1;
        redraw();

        if (irc == 0) {
            char ok[320];
            snprintf(ok, sizeof(ok),
                     "已写入槽 %c，校验通过。\n"
                     "退出设置后在终端运行 reboot（UTM 里也可以点电源按钮重启），"
                     "下次就从 %s 启动。", tgt, ver);
            WJZKernel_dialog("安装完成", ok, "好的", 0, 0, g_dark, 0);
        } else {
            char bad[320];
            snprintf(bad, sizeof(bad), "%s", ierr[0] ? ierr : "写入槽失败");
            WJZKernel_dialog("安装失败", bad, "好的", 0, 0, g_dark, 0);
        }
        redraw();
        return;
    }

    if (!dl[0]) {
        WJZKernel_dialog("检查更新", "服务器清单里没有下载地址。",
                         "好的", 0, 0, g_dark, 0);
        redraw();
        return;
    }

    /* 没有槽只能整包下载; /mnt 没挂 ext2 时先说清楚, 别等点了才报错 */
    if (!WJZKernel_ext2_ready()) {
        char body[360];
        snprintf(body, sizeof(body),
                 "发现新版本 %s，但这台机器装不了:\n"
                 "· 这次是从只读光盘启动的，没有 A/B 槽\n"
                 "· 也没有挂 ext2 数据盘，/mnt 不能写\n\n"
                 "UTM 里把 ISO 设成 VirtIO 的可写磁盘再开机，就能直接在线安装；"
                 "或者去官网下载 " "%s" " 的新 ISO 换盘。", ver, ver);
        WJZKernel_dialog("检查更新", body, "好的", 0, 0, g_dark, 0);
        redraw();
        return;
    }

    char body[320];
    snprintf(body, sizeof(body),
             "发现新版本 %s\n当前版本 " WJZ_VERSION "\n\n下载到 /mnt 并校验 SHA256？",
             ver);
    int r = WJZKernel_dialog("检查更新", body, "下载", "稍后", 0, g_dark, 0);
    redraw();
    if (r != WJZ_DLG_PRIMARY) return;

    char path[128] = "";
    char derr[96] = "";
    g_dl_pct = -1;
    int drc = WJZKernel_account_download_update(ver, dl, sha,
                                                path, (int)sizeof(path),
                                                derr, (int)sizeof(derr),
                                                download_progress_ui);
    redraw();

    if (drc == 0) {
        char ok[320];
        if (sha[0]) snprintf(ok, sizeof(ok), "已保存到\n%s\nSHA256 校验通过。", path);
        else        snprintf(ok, sizeof(ok), "已保存到\n%s\n清单没给 SHA256，未校验。", path);
        WJZKernel_dialog("下载完成", ok, "好的", 0, 0, g_dark, 0);
    } else {
        char bad[320];
        snprintf(bad, sizeof(bad), "下载失败\n%s", derr[0] ? derr : "未知错误");
        WJZKernel_dialog("下载失败", bad, "好的", 0, 0, g_dark, 0);
    }
    redraw();
}

/* 版本号彩蛋: 弹「啥都没有」, 再点正文里的「没有」三下才解锁开发者页 */
static void about_egg(void) {
    int hits = 0;
    int r = WJZKernel_dialog("关于", "啥都没有", "好的", "确定", "没有",
                             g_dark, &hits);
    if (r == WJZ_DLG_HOT) {
        g_val[DEV_UNLOCK_IDX] = 1;
        g_dev = 1;
        save_all();
        snprintf(g_status, sizeof(g_status), "开发者选项已开启");
        redraw();                       /* 先把弹窗擦掉, 再弹提示条 */
        WJZKernel_toast("已打开开发者", 1400, g_dark);
    }
    redraw();
}

static void version_click(void) {
    g_ver_clicks++;
    if (g_ver_clicks >= 3) {
        g_ver_clicks = 0;
        about_egg();
    }
}

/* ── 改值 ───────────────────────────────────────────────────── */

static void cycle_item(int i, int dir) {
    if (i < 0 || i >= N_ITEMS) return;

    if (g_items[i].kind == K_INFO) return;      /* 只读 */
    if (g_items[i].kind == K_ACTION) {
        if (strcmp(g_items[i].key, "update") == 0) {
            check_update_ui();                  /* 页内弹窗, 不退出 */
            return;
        }
        WJZKernel_account_request(1);           /* 注册还要键盘输入, 交回终端 */
        g_close = 1;
        return;
    }

    int n = g_items[i].nopts;
    int v = g_val[i] + dir;
    if (v < 0) v = n - 1;
    if (v >= n) v = 0;
    g_val[i] = v;
    if (strcmp(g_items[i].key, "theme") == 0) g_dark = (v == 2);   /* 立即生效 */
    save_all();
    redraw();
}

static void select_first(void) {
    g_sel = -1;
    for (int i = 0; i < N_ITEMS; i++)
        if (g_items[i].sec == g_sec) { g_sel = i; break; }
}

static void move_sel(int dir) {
    int idxs[N_ITEMS], n = 0;
    for (int i = 0; i < N_ITEMS; i++)
        if (g_items[i].sec == g_sec) idxs[n++] = i;
    if (n == 0) return;
    int pos = 0;
    for (int k = 0; k < n; k++) if (idxs[k] == g_sel) pos = k;
    pos = (pos + dir + n) % n;
    g_sel = idxs[pos];
    redraw();
}

/* ── 主循环 ─────────────────────────────────────────────────── */

void WJZKernel_settings_run(void) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid) {
        WJZKernel_console_puts("设置页需要图形模式 (当前是 VGA 文本)。\n");
        return;
    }
    if ((uint64_t)fb->pitch * fb->height > SAVE_MAX) {
        WJZKernel_console_puts("分辨率过大, 设置页暂不支持。\n");
        return;
    }

    load_all();
    g_status[0] = 0;
    g_close = 0;
    g_sec = 0;
    select_first();

    /* 记住进来时的颜色模式: 退出时如果改过, 要把整个终端一起换掉 */
    int theme_idx = -1;
    for (int i = 0; i < N_ITEMS; i++)
        if (strcmp(g_items[i].key, "theme") == 0) { theme_idx = i; break; }
    int theme0 = theme_idx >= 0 ? g_val[theme_idx] : 0;

    WJZKernel_console_caret(0);      /* 整屏都是设置页, 别让终端光标浮在上面 */
    WJZKernel_cursor_hide();
    screen_save();
    redraw();
    WJZKernel_cursor_show();

    int prev_buttons = 0;

    for (;;) {
        if (g_close) break;
        WJZKernel_input_event_t ev;
        WJZKernel_input_read(&ev);

        if (ev.type == WJZKERNEL_EVENT_MOUSE) {
            if (ev.mouse.abs) WJZKernel_cursor_set(ev.mouse.abs_x, ev.mouse.abs_y);
            else               WJZKernel_cursor_move(ev.mouse.dx, ev.mouse.dy);

            uint32_t buttons = ev.mouse.buttons;
            if (ev.mouse.wheel != 0) {
                int n = ev.mouse.wheel > 0 ? ev.mouse.wheel : -ev.mouse.wheel;
                int dir = ev.mouse.wheel > 0 ? -1 : 1;
                if (n > 5) n = 5;
                for (int k = 0; k < n; k++) move_sel(dir);
                prev_buttons = (int)buttons;
                continue;
            }
            if (!prev_buttons && (buttons & 2)) {
                prev_buttons = (int)buttons;
                break;                                  /* 右键 = 返回/关闭 */
            }
            if (!prev_buttons && (buttons & 1)) {
                int32_t cx = 0, cy = 0;
                WJZKernel_cursor_position(&cx, &cy);

                if (cy < TOP_H && cx > (int32_t)fb->width - 44) {
                    prev_buttons = (int)buttons;
                    break;                                  /* 点 × 关闭 */
                }
                if (cx < NAV_W && cy >= TOP_H) {
                    for (int s = 0; s < N_SEC; s++) {
                        if (!sec_visible(s)) continue;
                        if (cy >= g_nav_y[s] && cy < g_nav_y[s] + g_nav_h) {
                            g_sec = s;
                            select_first();
                            g_status[0] = 0;
                            redraw();
                            break;
                        }
                    }
                } else if (g_sec == 4 && g_ver_h &&
                           cx >= g_ver_x && cx < g_ver_x + g_ver_w &&
                           cy >= g_ver_y && cy < g_ver_y + g_ver_h) {
                    version_click();                    /* 版本号连点 */
                } else {
                    for (int r = 0; r < g_nrows; r++) {
                        if (cy >= g_row_y[r] && cy < g_row_y[r] + g_row_h[r]) {
                            int i = g_row_item[r];
                            g_sel = i;
                            if (cx >= g_row_ctl_x[r]) cycle_item(i, +1);
                            else redraw();
                            break;
                        }
                    }
                }
            }
            prev_buttons = (int)buttons;
        } else if (ev.type == WJZKERNEL_EVENT_KEY) {
            if (!ev.key.pressed) continue;
            unsigned char ch = (unsigned char)ev.key.ch;

            if (ch == 27 || ch == 3) break;
            if (ch == '\t') {                       /* Tab 翻页, 跳过隐藏页 */
                g_sec = next_sec(g_sec, +1);
                select_first();
                redraw();
                continue;
            }
            if (ch >= '1' && ch < '1' + N_SEC) {    /* 数字直达某一页 */
                int want = ch - '1';
                if (sec_visible(want)) {
                    g_sec = want;
                    select_first();
                    redraw();
                }
                continue;
            }
            if (ch == WJZKERNEL_KEY_UP)   { move_sel(-1); continue; }
            if (ch == WJZKERNEL_KEY_DOWN) { move_sel(+1); continue; }
            if (ch == WJZKERNEL_KEY_LEFT)  { cycle_item(g_sel, -1); continue; }
            if (ch == WJZKERNEL_KEY_RIGHT) { cycle_item(g_sel, +1); continue; }
            if (ch == '\n' || ch == '\r' || ch == ' ') {
                if (g_sec == 4) version_click();    /* 关于页回车 = 点版本号 */
                else cycle_item(g_sel, +1);
                continue;
            }
        }
    }

    WJZKernel_cursor_hide();
    int restored = (g_save_bytes != 0);
    screen_restore();
    if (!restored) {                        /* 压缩不下/内存不够: 清屏重开, 不留花屏 */
        WJZKernel_console_clear();
        WJZKernel_console_puts("  已退出设置页 (屏幕太大, 未做画面还原)\n\n");
        WJZKernel_shell_prompt();
    }

    /* 颜色模式改过: 控制台和标签栏也跟着换, 旧字没法改色只能清屏重来 */
    if (theme_idx >= 0 && g_val[theme_idx] != theme0) {
        int light = (g_val[theme_idx] == 1);
        WJZKernel_console_set_color(light ? 0 : 7, light ? 15 : 0);
        WJZKernel_term_apply_theme(light);
        WJZKernel_console_clear();
        WJZKernel_console_puts(light
            ? "  颜色模式已切换为 明亮 (屏幕已重绘, 之前的输出已清掉)\n\n"
            : "  颜色模式已切换为 深色\n\n");
    }
    WJZKernel_cursor_show();
    WJZKernel_console_caret(1);
}

/* ── 开机读取（启动流程里按配置改行为） ─────────────────────────
 * 设置页本身自己读一次; 启动流程是另一份缓存: 抓到内存里那份之后
 * 无论后面页面怎么改, 开机行为都以读到的那份为准。 */

static int g_boot_cache[N_ITEMS];
static int g_boot_ready;

int WJZKernel_settings_preload(void) {
    load_all();                       /* /mnt 优先, /etc 兜底 */
    for (int i = 0; i < N_ITEMS; i++) g_boot_cache[i] = g_val[i];
    g_boot_ready = 1;
    return 0;
}

int WJZKernel_settings_boot(const char *key, int def) {
    if (!g_boot_ready) WJZKernel_settings_preload();
    for (int i = 0; i < N_ITEMS; i++)
        if (strcmp(g_items[i].key, key) == 0) return g_boot_cache[i];
    return def;
}

/* 实时值: 设置页里刚改过的项立即生效 (不用重启)。
 * 开机只读一次的项 (boot_log 之类) 仍用 settings_boot。 */
int WJZKernel_settings_live(const char *key, int def) {
    for (int i = 0; i < N_ITEMS; i++)
        if (strcmp(g_items[i].key, key) == 0) return g_val[i];
    return def;
}

/* 命令行/脚本改一项并立刻落盘 (设置页那一套的下半截) */
int WJZKernel_settings_set(const char *key, int val) {
    KItem *it = item_by_key(key);
    if (!it) return -1;
    int idx = (int)(it - g_items);
    if (it->kind == K_SWITCH) {
        if (val < 0) val = (g_val[idx] == 0) ? 1 : 0;   /* -1 = 翻转 */
        if (val > it->nopts - 1) val = it->nopts - 1;
        g_val[idx] = val;
    } else {
        if (val < 0 || val > it->nopts - 1) return -1;
        g_val[idx] = val;
    }
    save_all();
    return g_val[idx];
}

