/* settings_app.c —— 独立用户态「设置」应用（ring-3 进程）
 *
 * 不访问 framebuffer / 字体 / 内核数据：所有绘制走 wjz_gui_client 的显示列表，
 * 配置读写走 SETTINGS_GET / SETTINGS_SET syscall（由内核 settings_core 落盘）。
 */
#include "wjz_gui_client.h"
#include <stdint.h>

extern int snprintf(char *buf, unsigned long n, const char *fmt, ...);
extern int strcmp(const char *a, const char *b);
extern int strlen(const char *s);

#define W 1024
#define H 768
#define TOP 44
#define CATS 5
#define MAX_ITEM 8

typedef struct {
    const char *key;
    const char *name;
    const char *desc;
    int kind;          /* 0 = switch, 1 = choice, 2 = info */
    int nopt;
    int def;
    const char *opt[5];
} SItem;

typedef struct {
    const char *name;
    int first;
    int count;
} SCat;

static const SItem ITEMS[] = {
    /* 0 启动 */
    { "start_mode", "启动后进入", "进桌面还是进命令行", 1, 3, 0, { "桌面", "命令行", "上次会话", 0, 0 } },
    { "selftest", "开机自检", "检查内存、磁盘和 USB", 0, 2, 0, { "关", "开", 0, 0, 0 } },
    { "crash_mode", "出错时的处理", "内核出错后怎么办", 1, 3, 0, { "停在错误屏", "自动重启", "关机", 0, 0 } },
    /* 1 显示 */
    { "resolution", "分辨率", "帧缓冲尺寸", 1, 3, 0, { "1024x768", "1280x720", "800x600", 0, 0 } },
    { "bpp", "颜色深度", "每像素多少位", 1, 3, 0, { "32 位", "24 位", "16 位", 0, 0 } },
    { "ui_scale", "界面缩放", "整体放大界面元素", 1, 3, 0, { "100%", "125%", "150%", 0, 0 } },
    { "cursor_size", "光标大小", "鼠标指针边长", 1, 3, 1, { "小", "中", "大", 0, 0 } },
    /* 2 外观 */
    { "theme", "颜色模式", "窗口和卡片的明暗", 1, 3, 0, { "跟随系统", "明亮", "暗色", 0, 0 } },
    { "anim", "界面动画", "页面切换动画", 0, 2, 1, { "关", "开", 0, 0, 0 } },
    { "bg_alpha", "背景不透明度", "桌面色底的深浅", 1, 4, 1, { "0%", "25%", "50%", "100%", 0 } },
    /* 3 输入 */
    { "layout", "键盘布局", "按哪个地区解释扫描码", 1, 3, 0, { "US 101", "UK", "德语", 0, 0 } },
    { "touch_abs", "触控绝对坐标", "触控屏按 HID 绝对坐标定位", 0, 2, 1, { "关", "开", 0, 0, 0 } },
    { "touch_flip_y", "触控上下翻转", "手指上下方向反了就打开它", 0, 2, 0, { "关", "开", 0, 0, 0 } },
    { "touch_flip_x", "触控左右翻转", "手指左右方向反了就打开它", 0, 2, 0, { "关", "开", 0, 0, 0 } },
    /* 4 开发者 */
    { "boot_log", "显示内核日志", "开机时打印初始化日志", 0, 2, 0, { "关", "开", 0, 0, 0 } },
    { "frame_capture", "每帧截图", "每帧保存到 /mnt/frames（无盘则 /tmp/frames）", 0, 2, 0, { "关", "开", 0, 0, 0 } },
};
#define NITEMS ((int)(sizeof(ITEMS) / sizeof(ITEMS[0])))

static const SCat CATS_TAB[CATS] = {
    { "启动", 0, 3 },
    { "显示", 3, 4 },
    { "外观", 7, 3 },
    { "输入", 10, 4 },
    { "开发者", 14, 2 },
};

static int g_val[NITEMS];
static int g_cat = 0;
static int g_sel = 0;
static int g_dirty = 1;

static int item_count(void) { return CATS_TAB[g_cat].count; }
static int item_index(int local) { return CATS_TAB[g_cat].first + local; }

static void load_all(void) {
    for (int i = 0; i < NITEMS; i++)
        g_val[i] = wjz_user_settings_get(ITEMS[i].key, ITEMS[i].def);
}

static void activate(int idx) {
    SItem *it = (SItem *)&ITEMS[idx];
    if (it->kind == 0) {
        g_val[idx] = g_val[idx] ? 0 : 1;
    } else if (it->kind == 1) {
        g_val[idx] = (g_val[idx] + 1) % it->nopt;
    } else {
        return;
    }
    wjz_user_settings_set(it->key, g_val[idx]);
    g_dirty = 1;
}

static void draw_pill(int x, int y, int on) {
    wjz_ui_rrect_fill(x, y, 60, 30, 15, on ? 0x34C759u : 0xCBD5E1u);
    wjz_ui_rrect_fill(on ? x + 31 : x + 3, y + 3, 24, 24, 12, 0xFFFFFFu);
}

static void draw(void) {
    char buf[128];
    /* 背景与顶栏 */
    wjz_ui_fill(0, 0, W, H, 0xF2F4F8u);
    wjz_ui_fill(0, 0, W, TOP, 0xFFFFFFu);
    wjz_ui_fill(0, TOP - 1, W, 1, 0xD6DCE6u);
    wjz_ui_text(24, 11, "设置", 2, 0x111827u, 0xFFFFFFu);
    wjz_ui_text_tr(986, 10, "X", 2, 0x64748Bu);

    /* 左侧分类 */
    wjz_ui_rrect_fill(20, 64, 184, 688, 16, 0xFFFFFFu);
    for (int i = 0; i < CATS; i++) {
        int y = 86 + i * 56;
        if (i == g_cat) {
            wjz_ui_rrect_fill(32, y, 160, 44, 11, 0x3B6FF6u);
            wjz_ui_text(54, y + 12, CATS_TAB[i].name, 1, 0xFFFFFFu, 0x3B6FF6u);
        } else {
            wjz_ui_text(54, y + 12, CATS_TAB[i].name, 1, 0x334155u, 0xFFFFFFu);
        }
    }

    /* 右侧内容卡片 */
    wjz_ui_rrect_fill(224, 64, 780, 688, 16, 0xFFFFFFu);
    wjz_ui_text(252, 86, CATS_TAB[g_cat].name, 2, 0x111827u, 0xFFFFFFu);

    if (g_cat == 4) {
        /* 开发者页底部附一个设备信息卡片 */
        wjz_ui_fill(252, 420, 720, 1, 0xE2E8F0u);
        wjz_ui_text(252, 440, "设备信息", 2, 0x111827u, 0xFFFFFFu);
        char dev[96];
        dev[0] = 0;
        wjz_user_account_get(0, dev, sizeof(dev));
        snprintf(buf, sizeof(buf), "系统版本  WJZOS 0.1.21");
        wjz_ui_text(252, 492, buf, 1, 0x475569u, 0xFFFFFFu);
        snprintf(buf, sizeof(buf), "设备 ID  %s", dev[0] ? dev : "-");
        wjz_ui_text(252, 524, buf, 1, 0x475569u, 0xFFFFFFu);
        wjz_ui_text(252, 556, "每帧截图用于调试图形渲染：打开后逐帧写入 /mnt/frames。", 1, 0x64748Bu, 0xFFFFFFu);
    }

    int n = item_count();
    for (int i = 0; i < n; i++) {
        int idx = item_index(i);
        const SItem *it = &ITEMS[idx];
        int y = 140 + i * 88;
        if (i == g_sel)
            wjz_ui_rrect_fill(240, y - 4, 748, 78, 12, 0xEEF4FFu);
        wjz_ui_text(260, y + 10, it->name, 1, 0x0F172Au, i == g_sel ? 0xEEF4FFu : 0xFFFFFFu);
        wjz_ui_text(260, y + 38, it->desc, 1, 0x64748Bu, i == g_sel ? 0xEEF4FFu : 0xFFFFFFu);

        if (it->kind == 0) {
            draw_pill(904, y + 20, g_val[idx] != 0);
            wjz_ui_text_tr(864, y + 27, g_val[idx] ? "开" : "关", 1, g_val[idx] ? 0x16A34Au : 0x64748Bu);
        } else if (it->kind == 1) {
            int v = g_val[idx];
            if (v < 0) v = 0;
            if (v >= it->nopt) v = it->nopt - 1;
            const char *s = it->opt[v];
            wjz_ui_rrect_fill(812, y + 18, 164, 38, 10, 0xE7EDF8u);
            int tw = wjz_ui_text_w(s, 1);
            wjz_ui_text(812 + (164 - tw) / 2, y + 29, s, 1, 0x1E3A8Au, 0xE7EDF8u);
        }
    }

    /* 底部操作提示 */
    const char *hint = "↑↓ 选择   Enter 切换   Tab 切分类   Esc 退出";
    int hw = wjz_ui_text_w(hint, 1);
    wjz_ui_text_tr((W - hw) / 2, 730, hint, 1, 0x94A3B8u);
}

static void change_cat(int dcat) {
    g_cat = (g_cat + dcat + CATS) % CATS;
    g_sel = 0;
    g_dirty = 1;
}

static void handle_key(int ch) {
    if (ch == 27) wjz_user_exit(0);
    if (ch == 9) { change_cat(1); return; }
    if (ch == 0x83) { if (g_sel > 0) { g_sel--; g_dirty = 1; } return; }
    if (ch == 0x84) { if (g_sel + 1 < item_count()) { g_sel++; g_dirty = 1; } return; }
    if (ch == 'k' || ch == 'K') { if (g_sel > 0) { g_sel--; g_dirty = 1; } return; }
    if (ch == 'j' || ch == 'J') { if (g_sel + 1 < item_count()) { g_sel++; g_dirty = 1; } return; }
    if (ch == '\r' || ch == '\n' || ch == ' ') {
        int idx = item_index(g_sel);
        if (idx < NITEMS) activate(idx);
        return;
    }
    if (ch == 'h' || ch == 'H') { change_cat(-1); return; }
    if (ch == 'l' || ch == 'L') { change_cat(1); return; }
}

static void handle_mouse(int x, int y, int buttons, int prev) {
    if ((buttons & 1) == 0 || (prev & 1) != 0) return;
    if (y < TOP) {
        if (x >= 960) wjz_user_exit(0);
        return;
    }
    /* 左侧分类 */
    if (x >= 30 && x < 194) {
        for (int i = 0; i < CATS; i++) {
            int ty = 86 + i * 56;
            if (y >= ty && y < ty + 44) { g_cat = i; g_sel = 0; g_dirty = 1; return; }
        }
    }
    /* 右侧条目 */
    if (x >= 240 && x < 988) {
        int n = item_count();
        for (int i = 0; i < n; i++) {
            int iy = 140 + i * 88 - 4;
            if (y >= iy && y < iy + 78) {
                g_sel = i;
                int idx = item_index(i);
                if (idx < NITEMS) activate(idx);
                g_dirty = 1;
                return;
            }
        }
    }
}

int wjz_c_main(void) {
    load_all();
    for (;;) {
        if (g_dirty) {
            draw();
            g_dirty = 0;
        }
        /* 先提交显示列表，再进入阻塞事件等待，桌面壳下一轮才能合成新帧 */
        wjz_gui_client_flush();
        wjz_gui_event_t ev;
        int rc = wjz_user_wait_event(&ev);
        if (rc < 0) break;
        if (ev.type == WJZ_GUI_EV_KEY) {
            handle_key(ev.ch);
        } else if (ev.type == WJZ_GUI_EV_MOUSE) {
            handle_mouse(ev.x, ev.y, ev.buttons, ev.prev_buttons);
        }
    }
    wjz_user_exit(0);
    return 0;
}