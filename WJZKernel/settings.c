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

typedef enum { K_SWITCH, K_CHOICE, K_ACTION } KKind;

typedef struct {
    const char *key;
    const char *label;
    const char *desc;
    KKind kind;
    const char *opts[4];
    int nopts;
    int sec;
    int def;
} KItem;

#define N_ITEMS 14
#define N_SEC   6

static const char *SEC_NAME[N_SEC] = { "启动", "显示", "外观", "输入", "关于", "账户" };

static KItem g_items[N_ITEMS] = {
    /* 0 启动 */
    { "start_mode", "启动后进入", "进桌面还是进命令行", K_CHOICE,
      { "桌面", "命令行", "上次会话", 0 }, 3, 0, 0 },
    { "boot_log", "显示内核日志", "开机时打印初始化日志", K_SWITCH,
      { "关", "开", 0, 0 }, 2, 0, 1 },
    { "selftest", "开机自检", "检查内存、磁盘和 USB", K_SWITCH,
      { "关", "开", 0, 0 }, 2, 0, 1 },
    { "crash_mode", "出错时的处理", "panic 之后怎么办", K_CHOICE,
      { "停在错误屏", "自动重启", "关机", 0 }, 3, 0, 0 },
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
    /* 5 账户 (这个不落盘, 是个动作) */
    { "account", "修改密码", "为当前账户设置新密码 (SHA-256 存 /etc/passwd)", K_ACTION,
      { 0 }, 0, 5, 0 },
}; /* 14 items */

/* ── 状态 ───────────────────────────────────────────────────── */

#define CONF_ETC "/etc/settings.conf"
#define CONF_MNT "/mnt/settings.conf"

static int g_val[N_ITEMS];
static int g_sec;
static int g_sel;              /* 当前选中的条目下标 */
static char g_status[64];
static int g_dark;

#define SAVE_MAX (1024 * 4 * 768)
static uint8_t g_screen_save[SAVE_MAX];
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
        if (g_items[i].kind == K_ACTION) continue;   /* 动作条目不落盘 */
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
    set_pal(g_dark);
}

static int build_conf(char *buf, int cap) {
    int len = 0;
    len += snprintf(buf + len, (size_t)(cap - len),
                    "# WJZOS settings (键名与 desktop/crates/wjz-settings 一致)\n");
    for (int i = 0; i < N_ITEMS && len < cap - 32; i++) {
        if (g_items[i].kind == K_ACTION) continue;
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
    for (int s = 0; s < N_SEC; s++) {
        int y = TOP_H + 16 + s * (g_nav_h + 2);
        g_nav_y[s] = y;
        if (s == g_sec) {
            fill(4, y, NAV_W - 8, g_nav_h, g_pal.hover);
            fill(4, y + 8, 3, g_nav_h - 16, g_pal.accent);
        }
        uint32_t fg = (s == g_sec) ? g_pal.text : g_pal.sub;
        draw_text(40, y + 12, SEC_NAME[s], 1, fg, (s == g_sec) ? g_pal.hover : g_pal.pane);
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
            } else if (g_items[i].kind == K_ACTION) {
                /* 动作行: 一颗按钮 */
                int bx = right_edge() - 96;
                fill(bx, cy, 92, 26, g_pal.accent);
                draw_text(bx + 22, cy + 5, "修改", 1, 0xFFFFFF, g_pal.accent);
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
                { "版本",      "WJZOS 0.1.3" },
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

static void screen_save(void) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb) return;
    uint64_t need = (uint64_t)fb->pitch * fb->height;
    if (need > SAVE_MAX) need = SAVE_MAX;
    g_save_bytes = (uint32_t)need;
    const uint8_t *src = (const uint8_t *)(uintptr_t)fb->addr;
    for (uint32_t i = 0; i < g_save_bytes; i++) g_screen_save[i] = src[i];
}

static void screen_restore(void) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !g_save_bytes) return;
    uint8_t *dst = (uint8_t *)(uintptr_t)fb->addr;
    for (uint32_t i = 0; i < g_save_bytes; i++) dst[i] = g_screen_save[i];
}

/* ── 改值 ───────────────────────────────────────────────────── */

/* ── 改密码对话框 ─────────────────────────────────────────────
 * 设置页里的「账户 → 修改密码」: 画一个居中小窗, 两次输入一致性检查,
 * 成功后交给 login.c 的 WJZKernel_login_set_password() 落盘 + 镜像。 */

static void dlg_field(int x, int y, int w, const char *val,
                      const char *label, int focus) {
    draw_text(x, y, label, 1, g_pal.text, g_pal.card);
    int fy = y + 20;
    uint32_t edge = focus ? g_pal.accent : g_pal.stroke;
    fill(x, fy, w, 30, g_pal.base);
    fill(x, fy, w, 1, edge);
    fill(x, fy + 29, w, 1, edge);
    fill(x, fy, 1, 30, edge);
    fill(x + w - 1, fy, 1, 30, edge);

    char stars[40];
    int n = (int)strlen(val);
    if (n > 39) n = 39;
    for (int i = 0; i < n; i++) stars[i] = '*';
    stars[n] = 0;
    draw_text(x + 10, fy + 7, stars, 1, g_pal.text, g_pal.base);
}

static void dlg_draw(const char *a, const char *b, int step, const char *msg) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb) return;

    int w = 520, h = 250;
    int ox = ((int)fb->width - w) / 2, oy = ((int)fb->height - h) / 2;

    fill(ox - 6, oy - 6, w + 12, h + 12, g_pal.base);      /* 盖住底下的页面 */
    fill(ox, oy, w, h, g_pal.card);
    fill(ox, oy, w, 1, g_pal.stroke);
    fill(ox, oy + h - 1, w, 1, g_pal.stroke);
    fill(ox, oy, 1, h, g_pal.stroke);
    fill(ox + w - 1, oy, 1, h, g_pal.stroke);

    draw_text(ox + 24, oy + 18, "修改密码", 2, g_pal.text, g_pal.card);
    dlg_field(ox + 24, oy + 60, w - 48, a, "新密码", step == 0);
    dlg_field(ox + 24, oy + 118, w - 48, b, "再输一次", step == 1);

    if (msg) draw_text(ox + 24, oy + h - 58, msg, 1, g_pal.accent, g_pal.card);
    draw_text(ox + 24, oy + h - 34, "Enter 确认 · Esc 取消", 1, g_pal.sub, g_pal.card);
}

static int password_dialog(void) {
    char a[40] = { 0 }, b[40] = { 0 };
    int la = 0, lb = 0, step = 0;
    const char *msg = NULL;

    WJZKernel_cursor_hide();
    for (;;) {
        dlg_draw(a, b, step, msg);

        WJZKernel_input_event_t ev;
        WJZKernel_input_read(&ev);
        if (ev.type != WJZKERNEL_EVENT_KEY || !ev.key.pressed) continue;

        unsigned char ch = (unsigned char)ev.key.ch;
        if (ch == 27) { WJZKernel_cursor_show(); return 0; }
        if (ch == '\b' || ch == 127) {
            if (step == 0 && la > 0) { a[--la] = 0; }
            else if (step == 1 && lb > 0) { b[--lb] = 0; }
            continue;
        }
        if (ch == '\n' || ch == '\r') {
            if (step == 0) {
                if (la == 0) { msg = "新密码不能为空"; continue; }
                step = 1; msg = NULL; continue;
            }
            if (strcmp(a, b) != 0) {
                msg = "两次输入不一致, 请重来";
                la = lb = 0; a[0] = b[0] = 0; step = 0;
                continue;
            }
            WJZKernel_login_set_password(a);
            strcpy(g_status, "密码已写入 /etc/passwd");
            WJZKernel_cursor_show();
            return 1;
        }
        if (ch < 32 || ch >= 0x80) continue;
        if (step == 0 && la < 39) { a[la++] = (char)ch; a[la] = 0; }
        else if (step == 1 && lb < 39) { b[lb++] = (char)ch; b[lb] = 0; }
    }
}

static void cycle_item(int i, int dir) {
    if (i < 0 || i >= N_ITEMS) return;
    if (g_items[i].kind == K_ACTION) {       /* 动作: 弹对话框 */
        password_dialog();
        redraw();
        return;
    }
    int n = g_items[i].nopts;
    int v = g_val[i] + dir;
    if (v < 0) v = n - 1;
    if (v >= n) v = 0;
    g_val[i] = v;
    if (i == 8) g_dark = (v == 2);   /* theme 立即生效 */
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
    g_sec = 0;
    select_first();

    /* 记住进来时的颜色模式: 退出时如果改过, 要把整个终端一起换掉 */
    int theme_idx = -1;
    for (int i = 0; i < N_ITEMS; i++)
        if (strcmp(g_items[i].key, "theme") == 0) { theme_idx = i; break; }
    int theme0 = theme_idx >= 0 ? g_val[theme_idx] : 0;

    WJZKernel_cursor_hide();
    screen_save();
    redraw();
    WJZKernel_cursor_show();

    int prev_buttons = 0;

    for (;;) {
        WJZKernel_input_event_t ev;
        WJZKernel_input_read(&ev);

        if (ev.type == WJZKERNEL_EVENT_MOUSE) {
            if (ev.mouse.abs) WJZKernel_cursor_set(ev.mouse.abs_x, ev.mouse.abs_y);
            else               WJZKernel_cursor_move(ev.mouse.dx, ev.mouse.dy);

            uint32_t buttons = ev.mouse.buttons;
            if (!prev_buttons && (buttons & 1)) {
                int32_t cx = 0, cy = 0;
                WJZKernel_cursor_position(&cx, &cy);

                if (cy < TOP_H && cx > (int32_t)fb->width - 44) {
                    prev_buttons = (int)buttons;
                    break;                                  /* 点 × 关闭 */
                }
                if (cx < NAV_W && cy >= TOP_H) {
                    for (int s = 0; s < N_SEC; s++) {
                        if (cy >= g_nav_y[s] && cy < g_nav_y[s] + g_nav_h) {
                            g_sec = s;
                            select_first();
                            g_status[0] = 0;
                            redraw();
                            break;
                        }
                    }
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
            if (ch == '\t') {                       /* Tab 翻页 */
                g_sec = (g_sec + 1) % N_SEC;
                select_first();
                redraw();
                continue;
            }
            if (ch >= '1' && ch < '1' + N_SEC) {    /* 数字直达某一页 */
                g_sec = ch - '1';
                select_first();
                redraw();
                continue;
            }
            if (ch == WJZKERNEL_KEY_UP)   { move_sel(-1); continue; }
            if (ch == WJZKERNEL_KEY_DOWN) { move_sel(+1); continue; }
            if (ch == WJZKERNEL_KEY_LEFT)  { cycle_item(g_sel, -1); continue; }
            if (ch == WJZKERNEL_KEY_RIGHT) { cycle_item(g_sel, +1); continue; }
            if (ch == '\n' || ch == '\r' || ch == ' ') {
                cycle_item(g_sel, +1);
                continue;
            }
        }
    }

    WJZKernel_cursor_hide();
    screen_restore();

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

