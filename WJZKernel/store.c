/* store.c —— 应用商店的 C 胶水层
 *
 * 商店逻辑本身是 Rust (ruststore/src/lib.rs)，编译成 staticlib 链进内核。
 * 这个文件只把内核里现成的能力包成几个平坦的 C 函数给 Rust 用：
 * 控制台输出、HTTP 下载、ext2 读写、运行用户态 ELF、列目录。
 *
 * 这样 Rust 那边不需要知道 vfs/ext2/task 的任何细节，也不会因为内核
 * ABI 变动而重编一大片代码。
 */
#include "WJZKernel.h"
#include "fb.h"
#include "font.h"
#include "cursor.h"
#include <string.h>
#include <stdlib.h>

/* http.c / net.c 里的实现没写进 WJZKernel.h，这里补声明 */
extern int WJZKernel_http_get_timeout(const char *url, char *out, int out_max, int *out_len,
                                      char *err, int err_max, int tmo_ms);
extern int WJZKernel_net_ready(void);

/* Rust 入口 */
extern void wjz_store_run(int argc, char **argv) __attribute__((weak));
extern void wjz_gui_request_app(int app);
extern int  wjz_gui_run_standalone_pkg(int app, const char *id, const char *arg);

#define STORE_DEST "/mnt/apps"
#define STORE_MAX  (512 * 1024)

static uint8_t s_store_chk[STORE_MAX];

/* ── 输出 ───────────────────────────────────────────── */
void wjz_puts(const char *s) { WJZKernel_console_puts(s); }
void wjz_putc(int c) { WJZKernel_console_putc((char)c); }

/* ── 网络 ───────────────────────────────────────────── */
int wjz_net_ready(void) { return WJZKernel_net_ready() ? 1 : 0; }

/* 商店的下载源: 用账户页里配置的上报地址, 别写死 10.0.2.2 */
const char *wjz_server(void) { return WJZKernel_account_endpoint(); }

int wjz_http_get(const char *url, char *out, int cap, int *out_len) {
    static char err[128];
    err[0] = 0;
    /* 商店走短超时: 服务器不在线时 2 秒内回退内置清单, 别把界面卡二十多秒 */
    int rc = WJZKernel_http_get_timeout(url, out, cap, out_len, err, (int)sizeof(err), 2000);
    if (rc != 0 && err[0]) WJZKernel_console_printf("  http: %s\n", err);
    return rc;
}

/* ── 文件 ───────────────────────────────────────────── */
int wjz_path_exists(const char *path) {
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) return 0;
    WJZKernel_vfs_close(fd);
    return 1;
}

static int store_ensure_dest(void) {
    if (!WJZKernel_ext2_ready()) return -1;
    if (WJZKernel_ext2_isdir(STORE_DEST)) return 0;
    int r = WJZKernel_ext2_mkdir(STORE_DEST);
    return r < 0 ? r : 0;
}

int wjz_ext2_ready(void) { return WJZKernel_ext2_ready(); }

/* 没有 ext2 盘时退到 /tmp (tmpfs)，重启就没了 —— 商店会在提示里说清楚 */
static int store_save_ramfs(const char *path, const void *data, int len) {
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0x100 | 0x200, 0644);
    if (fd < 0) return -3;
    int off = 0;
    while (off < len) {
        WJZKernel_ssize_t n = WJZKernel_vfs_write(fd, (const uint8_t *)data + off,
                                                  (WJZKernel_size_t)(len - off));
        if (n <= 0) break;
        off += (int)n;
    }
    WJZKernel_vfs_close(fd);
    if (off != len) return -5;

    fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) return -4;
    int total = 0;
    while (total < len) {
        WJZKernel_ssize_t n = WJZKernel_vfs_read(fd, s_store_chk + total, (WJZKernel_size_t)(len - total));
        if (n <= 0) break;
        total += (int)n;
    }
    WJZKernel_vfs_close(fd);
    if (total != len) return -5;
    return memcmp(s_store_chk, data, (size_t)len) == 0 ? 0 : -6;
}

int wjz_save_file(const char *path, const void *data, int len) {
    if (len <= 0 || len > STORE_MAX) return -1;

    if (!WJZKernel_ext2_ready()) {
        return store_save_ramfs(path, data, len);
    }
    if (store_ensure_dest() != 0) return -2;
    if (wjz_path_exists(path)) WJZKernel_ext2_unlink(path);

    int ino = WJZKernel_ext2_create(path, data, (uint32_t)len, 0x81ED);
    if (ino <= 0) return -3;

    /* 写回读校验: ext2 的位图/间接块最容易出错，读回来一致才算装上 */
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) return -4;
    int total = 0;
    while (total < len) {
        WJZKernel_ssize_t n = WJZKernel_vfs_read(fd, s_store_chk + total, (WJZKernel_size_t)(len - total));
        if (n <= 0) break;
        total += (int)n;
    }
    WJZKernel_vfs_close(fd);
    if (total != len) return -5;
    if (memcmp(s_store_chk, data, (size_t)len) != 0) return -6;
    return 0;
}

int wjz_list_dir(const char *dir, int idx, char *name, int max, int *is_dir) {
    return WJZKernel_ext2_listdir(dir, idx, name, max, is_dir);
}

/* 读一个文件到内存 (商店离线装包用: initrd 里的 /pkg/*.elf)。
 * 返回 0 成功, <0 打不开; *out_len 是读到的字节数。 */
int wjz_load_file(const char *path, char *buf, int cap, int *out_len) {
    if (out_len) *out_len = 0;
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) return -1;
    int total = 0;
    while (total < cap) {
        WJZKernel_ssize_t n = WJZKernel_vfs_read(fd, (uint8_t *)buf + total,
                                                 (WJZKernel_size_t)(cap - total));
        if (n <= 0) break;
        total += (int)n;
    }
    WJZKernel_vfs_close(fd);
    if (total <= 0) return -2;
    if (out_len) *out_len = total;
    return 0;
}

int wjz_run_file(const char *path) {
    char *cargv[2];
    cargv[0] = (char *)path;
    cargv[1] = NULL;
    WJZKernel_task_t *t = WJZKernel_task_create(path, cargv, NULL);
    if (!t) return -1;
    WJZKernel_sched_add(t);
    WJZKernel_task_wait_all();
    return 0;
}

void wjz_panic_halt(const char *msg) {
    WJZKernel_console_puts(msg);
    for (;;) __asm__ volatile("hlt");
}

/* shell 命令本身在 shell.c 里注册（那张命令表是 static），这里只提供
 * wjz_store_run 的实现依赖。store.c 在没链接 Rust 模块时也能单独编译。 */

/* ═══════════════════════════════════════════════════════════════
 *  图形界面薄封装 —— 给 Rust 商店的 UI 层用
 *
 *  Rust 那边只认像素和字符串，不认识 vfs/fb 的内部结构，所以把
 *  fill / text / 输入事件 / 光标 / 屏幕保存这几件事包成平坦的 C 函数。
 * ═══════════════════════════════════════════════════════════════ */

static int ui_utf8_next(const unsigned char *p, uint32_t *cp) {
    if (p[0] < 0x80) { *cp = p[0]; return 1; }
    if ((p[0] & 0xE0) == 0xC0) { *cp = ((uint32_t)(p[0] & 0x1F) << 6) | (p[1] & 0x3F); return 2; }
    if ((p[0] & 0xF0) == 0xE0) {
        *cp = ((uint32_t)(p[0] & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        return 3;
    }
    if ((p[0] & 0xF8) == 0xF0) {
        *cp = ((uint32_t)(p[0] & 0x07) << 18) | ((uint32_t)(p[1] & 0x3F) << 12) |
              ((uint32_t)(p[2] & 0x3F) << 6) | (p[3] & 0x3F);
        return 4;
    }
    *cp = p[0];
    return 1;
}

void wjz_ui_size(int *w, int *h) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid) { if (w) *w = 0; if (h) *h = 0; return; }
    if (w) *w = (int)fb->width;
    if (h) *h = (int)fb->height;
}

void wjz_ui_fill(int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    WJZKernel_fb_fill((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h, (uint32_t)rgb);
}

/* 一个码点画 16 行; 半角 8 宽、全角 16 宽, scale 可整数放大 */
void wjz_ui_text(int x, int y, const char *s, int scale, unsigned fg, unsigned bg) {
    if (!s) return;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        uint32_t cp;
        int n = ui_utf8_next(p, &cp);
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
        x += (cp < 0x80 ? 8 : 16) * scale;
        p += n;
    }
}

int wjz_ui_text_w(const char *s, int scale) {
    if (!s) return 0;
    const unsigned char *p = (const unsigned char *)s;
    int w = 0;
    while (*p) {
        uint32_t cp;
        int n = ui_utf8_next(p, &cp);
        w += (cp < 0x80 ? 8 : 16) * scale;
        p += n;
    }
    return w;
}

/* 透明底文字: 只画亮像素, 不碰背景 —— 叠在渐变壁纸/半透明栏上不留色块
 * (wjz_ui_text 会把 bg 也填上, 传 0 就是黑底, 旧桌面截图里那些黑框就是它) */
void wjz_ui_text_tr(int x, int y, const char *s, int scale, unsigned fg) {
    if (!s) return;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        uint32_t cp;
        int n = ui_utf8_next(p, &cp);
        const uint8_t *g;
        int gw;
        if (cp < 0x80) { g = WJZKernel_font_ascii((uint8_t)cp); gw = 8; }
        else           { g = WJZKernel_font_cjk(cp);            gw = 16; }
        if (!g) { g = WJZKernel_font_ascii('?'); gw = 8; }
        for (int gy = 0; gy < 16 && g; gy++) {
            for (int gx = 0; gx < gw; gx++) {
                int on = (g[gy * ((gw + 7) / 8) + (gx >> 3)] >> (7 - (gx & 7))) & 1;
                if (!on) continue;
                for (int sy = 0; sy < scale; sy++)
                    for (int sx = 0; sx < scale; sx++)
                        WJZKernel_fb_putpixel((uint32_t)(x + gx * scale + sx),
                                              (uint32_t)(y + gy * scale + sy), fg);
            }
        }
        x += (cp < 0x80 ? 8 : 16) * scale;
        p += n;
    }
}

/* 半透明叠色: 把 rgb 按 alpha (0..255) 混到目标矩形已有像素上。
 * 桌面用它画毛玻璃菜单栏 / Dock / 下拉菜单 / 关于本机窗口的阴影。 */
void wjz_ui_blend(int x, int y, int w, int h, unsigned rgb, int alpha) {
    if (w <= 0 || h <= 0 || alpha <= 0) return;
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid) return;
    if (alpha >= 255) {
        if (x < 0 || y < 0) return;
        WJZKernel_fb_fill((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h, (uint32_t)rgb);
        return;
    }
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x >= (int)fb->width || y >= (int)fb->height) return;
    if (x + w > (int)fb->width)  w = (int)fb->width - x;
    if (y + h > (int)fb->height) h = (int)fb->height - y;
    if (w <= 0 || h <= 0) return;

    int sr = (int)((rgb >> 16) & 0xFF);
    int sg = (int)((rgb >> 8) & 0xFF);
    int sb = (int)(rgb & 0xFF);
    int ia = 255 - alpha;
    for (int yy = y; yy < y + h; yy++) {
        for (int xx = x; xx < x + w; xx++) {
            uint32_t d = WJZKernel_fb_getpixel((uint32_t)xx, (uint32_t)yy);
            int dr = (int)((d >> 16) & 0xFF);
            int dg = (int)((d >> 8) & 0xFF);
            int db = (int)(d & 0xFF);
            int rr = (sr * alpha + dr * ia) / 255;
            int gg = (sg * alpha + dg * ia) / 255;
            int bb = (sb * alpha + db * ia) / 255;
            WJZKernel_fb_putpixel((uint32_t)xx, (uint32_t)yy,
                                  (uint32_t)((rr << 16) | (gg << 8) | bb));
        }
    }
}

/* 进/出全屏应用: 存屏幕、收终端光标和文本光标, 退出时原样还原。
 * 必须支持嵌套: 桌面 → 商店 → (退出商店回桌面) → (退出桌面回终端)，
 * 每层各自记住自己进来时的那一屏。 */
static uint8_t *s_ui_snap[4];
static uint32_t s_ui_snap_len[4];
static int s_ui_depth;

void wjz_ui_enter(void) {
    WJZKernel_cursor_hide();
    WJZKernel_console_caret(0);
    WJZKernel_console_screen_mute(1);
    if (s_ui_depth >= 4) { s_ui_depth++; return; }   /* 理论上到不了 */
    uint32_t cap = WJZKernel_snap_cap();
    uint8_t *buf = (uint8_t *)malloc(cap);
    uint32_t len = 0;
    if (buf) {
        int n = WJZKernel_snap_encode(buf, cap, 0);
        len = (n > 0) ? (uint32_t)n : 0;
    }
    s_ui_snap[s_ui_depth] = buf;
    s_ui_snap_len[s_ui_depth] = len;
    s_ui_depth++;
}

void wjz_ui_leave(void) {
    if (s_ui_depth <= 0) return;
    s_ui_depth--;
    if (s_ui_depth >= 4) return;
    uint8_t *buf = s_ui_snap[s_ui_depth];
    uint32_t len = s_ui_snap_len[s_ui_depth];
    if (buf && len) WJZKernel_snap_decode(buf, len, 0);
    if (buf) free(buf);
    s_ui_snap[s_ui_depth] = NULL;
    s_ui_snap_len[s_ui_depth] = 0;
    WJZKernel_console_caret(1);
    /* 还原的是进来前那一屏, 指针脚下存的还是本界面的旧像素: 用 refresh
     * 重新采一次底图, 不能 show (show 会把旧像素贴回新还原的画面上)。 */
    WJZKernel_cursor_refresh();
    /* 最后一层退出时才恢复屏幕输出: 桌面 → 商店 是两层嵌套,
     * 商店退出后桌面还在, 后台日志依旧不能糊上去。 */
    if (s_ui_depth == 0) {
        WJZKernel_console_screen_mute(0);
        /* 静音期间 shell 打的提示符没上屏, 回到终端得补一行,
         * 否则屏幕上只剩一个孤零零的光标。 */
        WJZKernel_shell_repaint();
    }
}

/* 0=藏 1=显示 2=定位 */
void wjz_ui_cursor(int mode, int x, int y) {
    if (mode == 0)      WJZKernel_cursor_hide();
    /* 1 用 refresh 而不是 show: 调用点多半刚整块重绘过,
     * show 会把重绘前存的背景贴回来, 屏幕上就多出一个色块。 */
    else if (mode == 1) WJZKernel_cursor_refresh();
    else                WJZKernel_cursor_set(x, y);
}

static int ui_cx = -1, ui_cy = -1;

/*
 * 阻塞读一个事件。给 Rust 的形态尽量扁平:
 *   type: 0=键盘 1=触摸 2=鼠标   key/ch: 键盘事件才有
 *   x/y: 鼠标/触摸落到屏幕上的位置(绝对像素)
 *   buttons: 按键掩码 bit0=左键 bit1=右键 bit2=中键; 触摸按下为 1
 *   wheel: 滚轮增量, 正=向上
 * 返回 0 表示读到事件, <0 表示没有输入设备。
 */
static int ui_emit_event(const WJZKernel_input_event_t *evp,
                         int *type, unsigned *key, int *ch, int *x, int *y,
                         int *buttons, int *wheel) {
    const WJZKernel_input_event_t ev = *evp;
    if (type) *type = (int)ev.type;
    if (key) *key = 0;
    if (ch) *ch = 0;
    if (buttons) *buttons = 0;
    if (wheel) *wheel = 0;

    if (ev.type == WJZKERNEL_EVENT_KEY) {
        if (key) *key = ev.key.keycode;
        if (ch) *ch = (unsigned char)ev.key.ch;
        return 0;
    }

    /* 鼠标: abs 走绝对坐标, 否则按增量移动, 位置由这里维护 */
    WJZKernel_FB *fb = WJZKernel_fb_get();
    int w = fb ? (int)fb->width : 1024;
    int h = fb ? (int)fb->height : 768;
    if (ui_cx < 0) { ui_cx = w / 2; ui_cy = h / 2; }
    if (ev.type == WJZKERNEL_EVENT_MOUSE) {
        if (ev.mouse.abs) { ui_cx = ev.mouse.abs_x; ui_cy = ev.mouse.abs_y; }
        /* dy 是 PS/2 语义 (向上为正), 屏幕坐标向下为正, 必须减不能加 ——
         * 加的话真实鼠标往上推、指针往下走。绝对坐标设备不走这条。 */
        else { ui_cx += ev.mouse.dx; ui_cy -= ev.mouse.dy; }
        if (buttons) *buttons = (int)(ev.mouse.buttons & 7);
        if (wheel) *wheel = ev.mouse.wheel;
    } else {                        /* 触摸 */
        ui_cx = ev.touch.x;
        ui_cy = ev.touch.y;
        if (buttons) *buttons = ev.touch.down ? 1 : 0;
    }
    if (ui_cx < 0) ui_cx = 0;
    if (ui_cy < 0) ui_cy = 0;
    if (ui_cx >= w) ui_cx = w - 1;
    if (ui_cy >= h) ui_cy = h - 1;
    WJZKernel_cursor_set(ui_cx, ui_cy);
    if (x) *x = ui_cx;
    if (y) *y = ui_cy;
    return 0;
}

int wjz_ui_read(int *type, unsigned *key, int *ch, int *x, int *y, int *buttons, int *wheel) {
    WJZKernel_input_event_t ev;
    ev.type = WJZKERNEL_EVENT_KEY;
    /* WJZKernel_input_read 成功返回 0（不是 1），负值才算失败 */
    if (WJZKernel_input_read(&ev) != 0) return -1;
    return ui_emit_event(&ev, type, key, ch, x, y, buttons, wheel);
}

/* ── 开发者模式: 每帧截图 ─────────────────────────────────────
 * 开关: settings.conf 的 frame_capture=1 (设置 → 开发者 → 每帧截图)。
 * UI 画完准备等输入时调用 WJZKernel_frame_tick():
 *   - 画面没变 (fb generation 没动) 直接返回, 不重复写盘
 *   - 画面变了就存一张 16 位 BMP (RGB565, 1024x768 约 1.5 MB)
 * 有 ext2 盘存 /mnt/frames/frame_0000001.bmp；没磁盘退到内存盘
 * /tmp/frames (重启会丢)。 */
#define FRAME_DIR_MNT  "/mnt/frames"
#define FRAME_DIR_TMP  "/tmp/frames"
#define FRAME_BMP_OFF  (14 + 40 + 12)   /* 54 字节头 + 3 个 16 位色掩码 */
#define FRAME_CHUNK    (8 * 4096)

static uint32_t g_frame_no;
static int      g_frame_scan_done;
static uint32_t g_frame_seen_gen;
static int      g_frame_gen_valid;
static uint32_t g_frame_last_hash;
static int      g_frame_last_valid;
static uint8_t g_frame_hdr[FRAME_BMP_OFF];
static uint8_t g_frame_chunk[FRAME_CHUNK];

static void frame_le16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void frame_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static uint32_t frame_unpack_ch(uint32_t v, uint8_t size, uint8_t pos) {
    uint32_t mask;
    if (size == 0) return 0;
    mask = (size >= 32) ? 0xFFFFFFFFu : ((1u << size) - 1u);
    v = (v >> pos) & mask;
    if (size < 8)       v <<= (8 - size);
    else if (size < 32) v >>= (size - 8);
    return v & 0xFF;
}

/* 16 位 BMP (RGB565, BI_BITFIELDS): 颜色比 8 位调色板准得多, 文件约 1.5MB。
 * 不分配整帧索引缓冲: 哈希和写盘都按 32KB 块流式生成像素, 避免堆耗尽。 */
static void frame_build_header(uint32_t w, uint32_t h, uint32_t stride) {
    uint8_t *p = g_frame_hdr;
    uint32_t dsize = stride * h;
    memset(p, 0, FRAME_BMP_OFF);

    p[0] = 'B'; p[1] = 'M';
    frame_le32(p + 2,  FRAME_BMP_OFF + dsize);
    frame_le32(p + 10, FRAME_BMP_OFF);
    frame_le32(p + 14, 40);
    frame_le32(p + 18, w);
    frame_le32(p + 22, h);
    frame_le16(p + 26, 1);
    frame_le16(p + 28, 16);
    frame_le32(p + 30, 3);              /* BI_BITFIELDS */
    frame_le32(p + 34, dsize);
    frame_le32(p + 38, 2835);
    frame_le32(p + 42, 2835);
    frame_le32(p + 46, 0);              /* clrused */
    frame_le32(p + 50, 0);
    frame_le32(p + 54, 0xF800);         /* R: 高 5 位 */
    frame_le32(p + 58, 0x07E0);         /* G: 中间 6 位 */
    frame_le32(p + 62, 0x001F);         /* B: 低 5 位 */
}

static int frame_fb_ok(WJZKernel_FB *fb) {
    if (!fb || !fb->valid) return 0;
    if (!fb->width || !fb->height || fb->width > 8192 || fb->height > 8192)
        return 0;
    return fb->bpp == 32 || fb->bpp == 24;
}

static uint16_t frame_pixel565(WJZKernel_FB *fb, uint32_t x, uint32_t y) {
    volatile uint8_t *row = (volatile uint8_t *)(uintptr_t)
        (fb->addr + (uint64_t)y * fb->pitch);
    uint32_t pix;
    if (fb->bpp == 32) {
        volatile uint32_t *p32 = (volatile uint32_t *)(uintptr_t)row;
        pix = p32[x];
    } else {
        volatile uint8_t *p = row + (uint64_t)x * 3;
        pix = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
              ((uint32_t)p[2] << 16);
    }
    uint32_t r = frame_unpack_ch(pix, fb->red_size,   fb->red_pos);
    uint32_t g = frame_unpack_ch(pix, fb->green_size, fb->green_pos);
    uint32_t b = frame_unpack_ch(pix, fb->blue_size,  fb->blue_pos);
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static uint32_t frame_hash_fb(WJZKernel_FB *fb) {
    uint32_t w = fb->width, h = fb->height;
    uint32_t hash = 2166136261u;
    hash = (hash ^ w) * 16777619u;
    hash = (hash ^ h) * 16777619u;
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            uint16_t v = frame_pixel565(fb, x, y);
            hash = (hash ^ v) * 16777619u;
        }
    }
    return hash;
}

/* 生成 BMP 像素区 [pixoff, pixoff+len) 的字节。行序按 BMP 自底向上。 */
static int frame_fill_pixels(WJZKernel_FB *fb, uint32_t stride,
                             uint32_t pixoff, uint8_t *dst, uint32_t len) {
    uint32_t w = fb->width, h = fb->height;
    uint32_t done = 0;
    while (done < len) {
        uint32_t pos = pixoff + done;
        uint32_t brow = pos / stride;
        uint32_t col = pos % stride;
        if (brow >= h) return -1;
        uint32_t sy = h - 1u - brow;
        uint32_t avail = stride - col;
        uint32_t left = len - done;
        if (avail > left) avail = left;
        while (avail > 0) {
            if (col >= w * 2u) {
                dst[done++] = 0;
                col++; avail--;
                continue;
            }
            uint32_t x = col >> 1;
            uint16_t v = frame_pixel565(fb, x, sy);
            if (col & 1u) {
                dst[done++] = (uint8_t)(v >> 8);
                col++; avail--;
            } else if (avail >= 2) {
                dst[done++] = (uint8_t)(v & 0xFF);
                dst[done++] = (uint8_t)(v >> 8);
                col += 2; avail -= 2;
            } else {
                dst[done++] = (uint8_t)(v & 0xFF);
                col++; avail--;
            }
        }
    }
    return 0;
}

static uint32_t frame_name_no(const char *nm) {
    if (!nm || strncmp(nm, "frame_", 6) != 0) return 0;
    const char *p = nm + 6;
    uint32_t v = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10u + (uint32_t)(*p - '0');
        p++;
        digits++;
        if (v > 9999999u) return 0;
    }
    if (!digits || strcmp(p, ".bmp") != 0) return 0;
    return v;
}

static void frame_scan_dir(const char *dir, int mnt) {
    uint32_t maxno = 0;
    for (int i = 0; i < 4096; i++) {
        char nm[64];
        int isdir = 0;
        int rc = mnt ? WJZKernel_ext2_listdir(dir, i, nm, (int)sizeof(nm), &isdir)
                     : WJZKernel_vfs_listdir(dir, i, nm, (int)sizeof(nm), &isdir);
        if (rc != 0) break;
        if (isdir) continue;
        uint32_t n = frame_name_no(nm);
        if (n > maxno) maxno = n;
    }
    g_frame_no = (maxno < 9999999u) ? maxno + 1u : 1u;
    g_frame_scan_done = 1;
}

static const char *frame_prepare_dir(int *out_mnt) {
    int mnt = WJZKernel_ext2_ready() ? 1 : 0;
    const char *dir = mnt ? FRAME_DIR_MNT : FRAME_DIR_TMP;

    if (mnt) {
        if (!WJZKernel_ext2_isdir(dir)) WJZKernel_ext2_mkdir(dir);
        if (!WJZKernel_ext2_isdir(dir)) return NULL;
    } else {
        if (!WJZKernel_vfs_is_dir(dir)) WJZKernel_vfs_mkdir(dir, 0755);
        if (!WJZKernel_vfs_is_dir(dir)) return NULL;
    }
    if (out_mnt) *out_mnt = mnt;
    return dir;
}

static int frame_fd_write(WJZKernel_fd_t fd, const void *buf, uint32_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    uint32_t off = 0;
    while (off < len) {
        WJZKernel_ssize_t n = WJZKernel_vfs_write(fd, p + off,
                                                  (WJZKernel_size_t)(len - off));
        if (n <= 0) return -1;
        off += (uint32_t)n;
    }
    return 0;
}

static int frame_write_ramfs(WJZKernel_FB *fb, const char *path,
                             uint32_t w, uint32_t h, uint32_t stride) {
    uint32_t dsize = stride * h;
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0x100 | 0x200, 0644);
    if (fd < 0) return -1;

    int ok = (frame_fd_write(fd, g_frame_hdr, FRAME_BMP_OFF) == 0);
    uint32_t off = 0;
    while (ok && off < dsize) {
        uint32_t n = dsize - off;
        if (n > FRAME_CHUNK) n = FRAME_CHUNK;
        if (frame_fill_pixels(fb, stride, off, g_frame_chunk, n) != 0 ||
            frame_fd_write(fd, g_frame_chunk, n) != 0) ok = 0;
        else off += n;
    }
    WJZKernel_vfs_close(fd);
    return ok ? 0 : -1;
}

static int frame_write_ext2(WJZKernel_FB *fb, const char *path,
                            uint32_t w, uint32_t h, uint32_t stride) {
    uint32_t dsize = stride * h;
    uint32_t total = FRAME_BMP_OFF + dsize;
    if (total <= FRAME_BMP_OFF) return -1;

    WJZKernel_ext2_unlink(path);     /* 已存在就先删, 允许覆盖 */
    int brc = WJZKernel_ext2_write_begin(path, total, 0x81A4);
    if (brc != 0) {
        WJZKernel_console_printf("[frame] begin fail %d\n", brc);
        return -1;
    }

    /* 按块对齐的 32KB 大块依次填 BMP 流, 让 ext2 连续分配并一次写多块 */
    uint32_t off = 0;
    while (off < total) {
        uint32_t n = total - off;
        if (n > FRAME_CHUNK) n = FRAME_CHUNK;

        uint32_t done = 0;
        while (done < n) {
            uint32_t at = off + done;
            if (at < FRAME_BMP_OFF) {
                uint32_t k = FRAME_BMP_OFF - at;
                if (k > n - done) k = n - done;
                memcpy(g_frame_chunk + done, g_frame_hdr + at, k);
                done += k;
            } else {
                uint32_t pixoff = at - FRAME_BMP_OFF;
                uint32_t k = n - done;
                if (frame_fill_pixels(fb, stride, pixoff,
                                      g_frame_chunk + done, k) != 0) {
                    WJZKernel_ext2_write_abort(path);
                    return -1;
                }
                done += k;
            }
        }

        int rc = WJZKernel_ext2_write_chunk(off, g_frame_chunk, n);
        if (rc != 0) {
            WJZKernel_console_printf("[frame] chunk fail off=%u rc=%d\n",
                                     (unsigned)off, rc);
            WJZKernel_ext2_write_abort(path);
            return -1;
        }
        off += n;
    }
    if (WJZKernel_ext2_write_end() != 0) {
        WJZKernel_console_printf("[frame] end fail\n");
        WJZKernel_ext2_unlink(path);
        return -1;
    }
    return 0;
}

void WJZKernel_frame_tick(void) {
    if (!WJZKernel_settings_live("frame_capture", 0)) return;
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!frame_fb_ok(fb)) return;

    uint32_t gen = WJZKernel_fb_generation();
    if (g_frame_gen_valid && gen == g_frame_seen_gen) return;
    g_frame_seen_gen = gen;
    g_frame_gen_valid = 1;

    uint32_t w = fb->width, h = fb->height;
    uint32_t stride = (w * 2u + 3u) & ~3u;
    uint32_t hash = frame_hash_fb(fb);
    if (g_frame_last_valid && hash == g_frame_last_hash) return;

    int mnt = 0;
    const char *dir = frame_prepare_dir(&mnt);
    if (!dir) return;
    if (!g_frame_scan_done) frame_scan_dir(dir, mnt);

    frame_build_header(w, h, stride);

    char path[96];
    if (g_frame_no == 0 || g_frame_no > 9999999u) g_frame_no = 1;
    snprintf(path, (int)sizeof(path), "%s/frame_%07u.bmp", dir,
             (unsigned)g_frame_no);

    int rc = mnt ? frame_write_ext2(fb, path, w, h, stride)
                 : frame_write_ramfs(fb, path, w, h, stride);
    if (rc == 0) {
        g_frame_last_hash = hash;
        g_frame_last_valid = 1;
        g_frame_no++;
    }
}

/* 非阻塞/限时等待事件: 给桌面动画和前台调度用。
 * 返回 0=读到事件, 1=超时没事件, -1=没有输入设备。 */
extern void WJZKernel_browser_tick(void);
int wjz_ui_poll(int timeout_ms, int *type, unsigned *key, int *ch, int *x, int *y,
                int *buttons, int *wheel) {
    WJZKernel_frame_tick();     /* 桌面每帧画完后在这里落盘 */
    WJZKernel_input_event_t ev;
    uint64_t t0 = WJZKernel_timer_monotonic_ns();
    uint64_t limit = (timeout_ms > 0) ? (uint64_t)timeout_ms * 1000000ULL : 0ULL;
    for (;;) {
        WJZKernel_input_usb_poll();
        WJZKernel_browser_tick();
        if (WJZKernel_input_poll(&ev, 1) > 0) {
            return ui_emit_event(&ev, type, key, ch, x, y, buttons, wheel);
        }
        if (limit == 0ULL) return 1;
        uint64_t now = WJZKernel_timer_monotonic_ns();
        if (now - t0 >= limit) return 1;
        WJZKernel_timer_sleep_ms(5);
    }
}

/* 单调毫秒时钟（动画用） */
int wjz_ui_now_ms(void) {
    return (int)(WJZKernel_timer_monotonic_ns() / 1000000ULL);
}

/* 把整块区域按 num/den 压暗（台前调度 / 启动动画背景用） */
void wjz_ui_dim(int x, int y, int w, int h, int num, int den) {
    if (x < 0 || y < 0 || w <= 0 || h <= 0) return;
    WJZKernel_fb_dim((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h,
                     (uint32_t)num, (uint32_t)den);
}

/* 帧缓冲背景快照：启动/关闭动画每帧只恢复卡片脏矩形，避免重画整张壁纸 */
int wjz_ui_bg_save(void) { return WJZKernel_fb_bg_save(); }
void wjz_ui_bg_restore(void) { WJZKernel_fb_bg_restore(); }
void wjz_ui_bg_restore_rect(int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (w > 0 && h > 0) WJZKernel_fb_bg_restore_rect((uint32_t)x, (uint32_t)y,
                                                      (uint32_t)w, (uint32_t)h);
}
int wjz_ui_home_save(void) { return WJZKernel_fb_home_save(); }
int wjz_ui_home_restore(void) { return WJZKernel_fb_home_restore(); }

/* 通用 VFS 列目录（ramfs + ext2 都走 VFS），返回 0 成功 */
int wjz_ui_vfs_listdir(const char *path, int idx, char *name, int max, int *is_dir) {
    return WJZKernel_vfs_listdir(path, idx, name, max, is_dir);
}
int wjz_ui_vfs_is_dir(const char *path) {
    return WJZKernel_vfs_is_dir(path) ? 1 : 0;
}

/* 非 GUI 构建（内核静态库）里的同名入口 */
int wjz_user_gui_request(int app) { wjz_gui_request_app(app); return 0; }

/* syscall 49 通路: 拉起已安装到本地的独立 GUI 包（monitor） */
int wjz_gui_run_pkg(int app, const char *id) { return wjz_gui_run_standalone_pkg(app, id, NULL); }

/* 内核静态库不使用监视器快照；该符号仅为满足 Rust extern 声明，用户态 ELF 侧由 wjz_gui_client.c 提供真实封装 */
int wjz_mon_info(char *buf, int cap) { (void)buf; (void)cap; return -1; }
