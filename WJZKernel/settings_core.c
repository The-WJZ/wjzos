/* settings_core.c —— 设置的条目表、/etc/settings.conf 读写与开机/实时读取接口。
 * UI 已独立到 apps/settings_ui.c；这里不依赖 framebuffer/font/cursor。 */
#include "WJZKernel.h"
#include "settings_core.h"
#include <stdint.h>
#include <string.h>
#include <stdio.h>

const char *SEC_NAME[N_SEC] = { "启动", "显示", "外观", "输入", "关于", "账户", "开发者" };

KItem g_items[N_ITEMS] = {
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
    { "frame_capture", "每帧截图", "每帧保存到 /mnt/frames（无磁盘则 /tmp/frames）", K_SWITCH,
      { "关", "开", 0, 0 }, 2, 6, 0 },
    { "dev_unlock", "开发者模式", "解锁标记, 不显示在界面上", K_SWITCH,
      { "关", "开", 0, 0 }, 2, -1, 0 },
}; /* 22 items */

#define CONF_ETC "/etc/settings.conf"
#define CONF_MNT "/mnt/settings.conf"

int g_val[N_ITEMS];
char g_status[64];
int g_dark;
int g_dev;

/* ── 配置文件读写 ───────────────────────────────────────────── */

KItem *settings_item_by_key(const char *key) {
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
                KItem *it = settings_item_by_key(line);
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

void settings_load_all(void) {
    apply_defaults();
    /* /mnt 那份是用户改过、重启后还在的；没有就退回 initrd 里的默认文件 */
    if (load_file(CONF_MNT) != 0) load_file(CONF_ETC);
    g_dark = (g_val[8] == 2);
    g_dev = g_val[DEV_UNLOCK_IDX] != 0;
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

void settings_save_all(void) {
    int ok = write_file(CONF_ETC) == 0;
    int mir = mirror_file();
    if (!ok)
        snprintf(g_status, sizeof(g_status), "写入失败");
    else if (mir == 0)
        snprintf(g_status, sizeof(g_status), "已写入 /etc 并镜像到 /mnt");
    else
        snprintf(g_status, sizeof(g_status), "已写入 /etc/settings.conf");
}

/* ── 开机读取（启动流程里按配置改行为） ─────────────────────────
 * 设置页本身自己读一次; 启动流程是另一份缓存: 抓到内存里那份之后
 * 无论后面页面怎么改, 开机行为都以读到的那份为准。 */

static int g_boot_cache[N_ITEMS];
static int g_boot_ready;

int WJZKernel_settings_preload(void) {
    settings_load_all();                       /* /mnt 优先, /etc 兜底 */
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
    KItem *it = settings_item_by_key(key);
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
    settings_save_all();
    return g_val[idx];
}
