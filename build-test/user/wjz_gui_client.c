/* wjz_gui_client.c —— 用户态 GUI 应用运行时
 *
 * 这个文件同时被 C 应用（browser / settings）和 Rust 应用（files/notes/calc/store，
 * 通过 ffi 里的同名 extern 函数）链接。它把绘制调用累积成显示列表，等应用进入
 * 事件等待前通过 SYS_GUI_SUBMIT 交给内核合成服务；输入事件从 SYS_GUI_EVENT 取。
 *
 * 应用进程没有 framebuffer、字体、中断控制器或其它应用的地址空间访问权。
 */
#include "wjz_gui_client.h"
#include <stdint.h>

static long sc6(long n, long a, long b, long c, long d, long e) {
    long ret;
    register long r10 __asm__("r10") = d;
    register long r8  __asm__("r8")  = e;
    __asm__ volatile ("int $0x80"
                      : "=a"(ret)
                      : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8)
                      : "rcx", "r11", "memory");
    return ret;
}
static long sc4(long n, long a, long b, long c, long d) {
    return sc6(n, a, b, c, d, 0);
}
static long sc3(long n, long a, long b, long c) {
    return sc6(n, a, b, c, 0, 0);
}
static long sc2(long n, long a, long b) {
    return sc6(n, a, b, 0, 0, 0);
}
static long sc1(long n, long a) {
    return sc6(n, a, 0, 0, 0, 0);
}

/* ── 小字符串工具（不依赖 libc） ───────────────────────────── */
static int u_strlen(const char *s) {
    int n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}
static int u_strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
static void u_copy(char *dst, const char *src, int cap) {
    int i = 0;
    if (cap <= 0) return;
    while (src && src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}
static void u_memcpy(void *d, const void *s, unsigned n) {
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    for (unsigned i = 0; i < n; i++) dd[i] = ss[i];
}
static void u_memset(void *d, int v, unsigned n) {
    unsigned char *dd = (unsigned char *)d;
    for (unsigned i = 0; i < n; i++) dd[i] = (unsigned char)v;
}

/* ── 显示列表缓冲 ──────────────────────────────────────────── */
static uint8_t g_dl[WJZ_GUI_FRAME_MAX] __attribute__((aligned(8)));
static uint32_t g_dl_len;
static int g_sid = -1;
static int g_app = -1;
static char g_arg[192];
static int g_prev_buttons;

static void dl_submit(void) {
    if (g_sid < 0 || g_dl_len == 0) return;
    sc3(WJZ_SYS_GUI_SUBMIT, g_sid, (long)(uintptr_t)g_dl, (long)g_dl_len);
    g_dl_len = 0;
}

static wjz_gui_cmd_t *dl_begin(uint32_t op, uint32_t extra) {
    uint32_t need = (uint32_t)(sizeof(wjz_gui_cmd_t) + extra + 3) & ~3u;
    if (g_sid < 0) return 0;
    if (g_dl_len + need > WJZ_GUI_FRAME_MAX) {
        /* 一帧太大就自动分段提交：合成服务按顺序执行，画面仍然完整 */
        if (g_dl_len > 0) dl_submit();
        if (need > WJZ_GUI_FRAME_MAX) return 0;
    }
    wjz_gui_cmd_t *c = (wjz_gui_cmd_t *)(void *)(g_dl + g_dl_len);
    u_memset(c, 0, need);
    c->op = op;
    c->size = need;
    g_dl_len += need;
    return c;
}

void wjz_gui_client_init(int app) {
    g_app = app;
    g_sid = (int)sc3(WJZ_SYS_GUI_ATTACH, app, WJZ_GUI_SCREEN_W, WJZ_GUI_SCREEN_H);
    g_dl_len = 0;
    g_prev_buttons = 0;
    g_arg[0] = 0;
    if (g_sid >= 0) sc2(WJZ_SYS_GUI_ARG, (long)(uintptr_t)g_arg, sizeof(g_arg));
}

int wjz_gui_client_sid(void) { return g_sid; }
const char *wjz_gui_client_arg(void) { return g_arg; }
void wjz_gui_client_flush(void) { dl_submit(); }

/* ── 绘制原语 ─────────────────────────────────────────────── */
void wjz_ui_size(int *w, int *h) {
    if (w) *w = WJZ_GUI_SCREEN_W;
    if (h) *h = WJZ_GUI_SCREEN_H;
}

void wjz_ui_fill(int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    wjz_gui_cmd_t *c = dl_begin(WJZ_GUI_OP_FILL, 0);
    if (!c) return;
    c->x = x; c->y = y; c->w = w; c->h = h; c->a = rgb;
}

void wjz_ui_blend(int x, int y, int w, int h, unsigned rgb, int alpha) {
    if (w <= 0 || h <= 0 || alpha <= 0) return;
    wjz_gui_cmd_t *c = dl_begin(WJZ_GUI_OP_BLEND, 0);
    if (!c) return;
    c->x = x; c->y = y; c->w = w; c->h = h; c->a = rgb; c->b = (uint32_t)alpha;
}

void wjz_ui_dim(int x, int y, int w, int h, int num, int den) {
    wjz_gui_cmd_t *c = dl_begin(WJZ_GUI_OP_DIM, 0);
    if (!c) return;
    c->x = x; c->y = y; c->w = w; c->h = h;
    c->a = (uint32_t)num; c->b = (uint32_t)den;
}

static void dl_text(int op, int x, int y, const char *s, int scale, unsigned fg, unsigned bg) {
    if (!s || !*s) return;
    int len = u_strlen(s);
    if (len > 1024) len = 1024;
    wjz_gui_cmd_t *c = dl_begin((uint32_t)op, (uint32_t)len);
    if (!c) return;
    c->x = x; c->y = y; c->w = scale; c->h = 0;
    c->a = fg; c->b = bg; c->c = (uint32_t)len;
    u_memcpy((uint8_t *)c + sizeof(wjz_gui_cmd_t), s, (unsigned)len);
}

void wjz_ui_text(int x, int y, const char *s, int scale, unsigned fg, unsigned bg) {
    if (scale <= 0) scale = 1;
    dl_text(WJZ_GUI_OP_TEXT, x, y, s, scale, fg, bg);
}

void wjz_ui_text_tr(int x, int y, const char *s, int scale, unsigned fg) {
    if (scale <= 0) scale = 1;
    dl_text(WJZ_GUI_OP_TEXT_TR, x, y, s, scale, fg, 0);
}

int wjz_ui_text_w(const char *s, int scale) {
    if (!s) return 0;
    int w = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        if (*p < 0x80) { w += 8 * scale; p += 1; }
        else if ((*p & 0xE0) == 0xC0) { w += 16 * scale; p += 2; }
        else if ((*p & 0xF0) == 0xE0) { w += 16 * scale; p += 3; }
        else if ((*p & 0xF8) == 0xF0) { w += 16 * scale; p += 4; }
        else { w += 8 * scale; p += 1; }
        if (!*p) break;
    }
    return w;
}

void wjz_ui_rrect_grad(int x, int y, int w, int h, int r, unsigned ct, unsigned cb) {
    wjz_gui_cmd_t *c = dl_begin(WJZ_GUI_OP_RRECT_GRAD, 0);
    if (!c) return;
    c->x = x; c->y = y; c->w = w; c->h = h; c->a = (uint32_t)r; c->b = ct; c->c = cb;
}

void wjz_ui_rrect_fill(int x, int y, int w, int h, int r, unsigned rgb) {
    wjz_gui_cmd_t *c = dl_begin(WJZ_GUI_OP_RRECT_FILL, 0);
    if (!c) return;
    c->x = x; c->y = y; c->w = w; c->h = h; c->a = (uint32_t)r; c->b = rgb;
}

void wjz_ui_rrect_blend(int x, int y, int w, int h, int r, unsigned rgb, int alpha) {
    wjz_gui_cmd_t *c = dl_begin(WJZ_GUI_OP_RRECT_BLEND, 0);
    if (!c) return;
    c->x = x; c->y = y; c->w = w; c->h = h;
    c->a = (uint32_t)r; c->b = rgb; c->c = (uint32_t)alpha;
}

void wjz_ui_img(int x, int y, int w, int h, int sw, int sh, const void *px565, int flags) {
    if (w <= 0 || h <= 0 || sw <= 0 || sh <= 0 || !px565) return;
    uint32_t n = (uint32_t)sw * (uint32_t)sh * 2u;
    wjz_gui_cmd_t *c = dl_begin(WJZ_GUI_OP_IMG, n);
    if (!c) return;
    c->x = x; c->y = y; c->w = w; c->h = h;
    c->a = (uint32_t)sw; c->b = (uint32_t)sh; c->c = (uint32_t)flags;
    u_memcpy((uint8_t *)c + sizeof(wjz_gui_cmd_t), px565, n);
}

/* 内核 Rust FFI 里用到的空操作 / 桌面辅助 */
void wjz_ui_cursor(int mode, int x, int y) { (void)mode; (void)x; (void)y; }
void wjz_ui_enter(void) { }
void wjz_ui_leave(void) { dl_submit(); }
int  wjz_ui_bg_save(void) { return 0; }
void wjz_ui_bg_restore(void) { }
void wjz_ui_bg_restore_rect(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
int  wjz_ui_home_save(void) { return 0; }
int  wjz_ui_home_restore(void) { return 0; }

/* ── 事件输入 ─────────────────────────────────────────────── */
int wjz_user_poll_event(wjz_gui_event_t *ev, int timeout_ms) {
    if (g_sid < 0 || !ev) return -1;
    u_memset(ev, 0, sizeof(*ev));
    return (int)sc3(WJZ_SYS_GUI_EVENT, g_sid, (long)(uintptr_t)ev, timeout_ms);
}

int wjz_user_wait_event(wjz_gui_event_t *ev) {
    return wjz_user_poll_event(ev, -1);
}

int wjz_ui_read(int *type, unsigned *key, int *ch, int *x, int *y, int *buttons, int *wheel) {
    dl_submit();
    if (g_sid < 0) return -1;
    for (;;) {
        wjz_gui_event_t ev;
        int rc = wjz_user_poll_event(&ev, -1);
        if (rc < 0) return -1;
        if (ev.type == WJZ_GUI_EV_FOCUS) continue;
        if (ev.type == WJZ_GUI_EV_KEY) {
            if (type) *type = 0;
            if (key) *key = ev.key;
            if (ch) *ch = ev.ch;
        } else {
            if (type) *type = 1;
            if (x) *x = ev.x;
            if (y) *y = ev.y;
            if (buttons) *buttons = ev.buttons;
            if (wheel) *wheel = ev.wheel;
            g_prev_buttons = ev.buttons;
        }
        return 0;
    }
}

/* 带 EV_COMMIT 整串文本出参的版本：type=3 时 text/tlen 带回投递的 UTF-8 串；
 * text_len==0 时 ch 为控制码（0x08 退格 / 0x0D 回车）。 */
static int read_ex(wjz_gui_event_t *ev, int timeout_ms, int *type, unsigned *key, int *ch,
                   int *x, int *y, int *buttons, int *wheel, char *text, int *tlen) {
    if (g_sid < 0) return -1;
    int rc = wjz_user_poll_event(ev, timeout_ms);
    if (rc < 0) return -1;
    if (ev->type == WJZ_GUI_EV_FOCUS) return 1;   /* 调用方继续等下一个 */
    if (type) *type = (int)ev->type;
    if (key) *key = ev->key;
    if (ch) *ch = ev->ch;
    if (x) *x = ev->x;
    if (y) *y = ev->y;
    if (buttons) *buttons = ev->buttons;
    if (wheel) *wheel = ev->wheel;
    if (text) text[0] = 0;
    if (tlen) *tlen = 0;
    if (ev->type == WJZ_GUI_EV_COMMIT) {
        if (text && tlen) {
            int n = ev->text_len;
            if (n > 63) n = 63;
            for (int i = 0; i < n; i++) text[i] = ev->text[i];
            text[n] = 0;
            *tlen = n;
        }
    }
    if (ev->type == WJZ_GUI_EV_MOUSE) g_prev_buttons = ev->buttons;
    return 0;
}

int wjz_ui_read_ex(int *type, unsigned *key, int *ch, int *x, int *y, int *buttons, int *wheel,
                   char *text, int *tlen) {
    dl_submit();
    for (;;) {
        wjz_gui_event_t ev;
        int rc = read_ex(&ev, -1, type, key, ch, x, y, buttons, wheel, text, tlen);
        if (rc < 0) return -1;
        if (rc == 0) return 0;
    }
}

int wjz_ui_poll_ex(int timeout_ms, int *type, unsigned *key, int *ch, int *x, int *y,
                   int *buttons, int *wheel, char *text, int *tlen) {
    dl_submit();
    wjz_gui_event_t ev;
    int rc = read_ex(&ev, timeout_ms, type, key, ch, x, y, buttons, wheel, text, tlen);
    if (rc < 0) return -1;
    return rc == 1 ? 1 : 0;
}

int wjz_ui_poll(int timeout_ms, int *type, unsigned *key, int *ch, int *x, int *y,
                int *buttons, int *wheel) {
    dl_submit();
    if (g_sid < 0) return 1;
    for (;;) {
        wjz_gui_event_t ev;
        int rc = wjz_user_poll_event(&ev, timeout_ms);
        if (rc != 0) return 1;
        if (ev.type == WJZ_GUI_EV_FOCUS) continue;
        if (ev.type == WJZ_GUI_EV_KEY) {
            if (type) *type = 0;
            if (key) *key = ev.key;
            if (ch) *ch = ev.ch;
        } else {
            if (type) *type = 1;
            if (x) *x = ev.x;
            if (y) *y = ev.y;
            if (buttons) *buttons = ev.buttons;
            if (wheel) *wheel = ev.wheel;
            g_prev_buttons = ev.buttons;
        }
        return 0;
    }
}

/* ── 时间与系统信息 ───────────────────────────────────────── */
int wjz_user_now_ms(void) { return (int)sc6(WJZ_SYS_NOW_MS, 0, 0, 0, 0, 0); }
int wjz_ui_now_ms(void) { return wjz_user_now_ms(); }
void wjz_user_yield(void) { sc1(3, 0); }
void wjz_user_exit(int code) {
    sc1(1, code);
    for (;;) { __asm__ volatile("pause"); }
}

static void civil_from_days(int64_t z, int *oy, int *om, int *od) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint64_t doe = (uint64_t)(z - era * 146097);
    uint64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yy = (int64_t)yoe + era * 400;
    uint64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    uint64_t mp = (5 * doy + 2) / 153;
    unsigned d = (unsigned)(doy - (153 * mp + 2) / 5 + 1);
    unsigned m = (unsigned)(mp < 10 ? mp + 3 : mp - 9);
    if (m <= 2) yy += 1;
    *oy = (int)yy; *om = (int)m; *od = (int)d;
}

int wjz_desk_time(int *y, int *mo, int *d, int *wd, int *hh, int *mm, int *tz) {
    static const int OFF_H[5] = { -8, -4, 0, 4, 8 };
    int64_t ts[2] = { 0, 0 };
    sc2(21, 0, (long)(uintptr_t)ts);       /* TIME_GET: out 在 rsi */
    int oi = (int)sc2(WJZ_SYS_SETTINGS_GET, (long)(uintptr_t)"utc_offset", 4);
    if (oi < 0 || oi > 4) oi = 4;
    int64_t secs = ts[0] + (int64_t)OFF_H[oi] * 3600;
    int64_t days = secs / 86400;
    int64_t rem = secs % 86400;
    if (rem < 0) { rem += 86400; days -= 1; }
    int yy, m, dd;
    civil_from_days(days, &yy, &m, &dd);
    if (y) *y = yy;
    if (mo) *mo = m;
    if (d) *d = dd;
    if (wd) *wd = (int)(((days % 7) + 7) % 7);
    if (hh) *hh = (int)(rem / 3600);
    if (mm) *mm = (int)((rem / 60) % 60);
    if (tz) *tz = OFF_H[oi];
    return ts[0] != 0 ? 1 : 0;
}

const char *wjz_desk_version(void) { return "0.1.21"; }
const char *wjz_desk_user(void) { return "WJZOS"; }

/* ── 文件系统 / 网络 / 商店 FFI ───────────────────────────── */
int wjz_ui_vfs_listdir(const char *path, int idx, char *name, int max, int *is_dir) {
    return (int)sc6(WJZ_SYS_VFS_LISTDIR, (long)(uintptr_t)path, idx,
                    (long)(uintptr_t)name, max, (long)(uintptr_t)is_dir);
}
int wjz_list_dir(const char *dir, int idx, char *name, int max, int *is_dir) {
    return wjz_ui_vfs_listdir(dir, idx, name, max, is_dir);
}
int wjz_path_exists(const char *path) {
    long fd = sc6(9, 0, (long)(uintptr_t)path, 0, 0, 0);   /* VFS_OPEN: 路径在 rsi */
    if (fd < 0) return 0;
    sc1(10, fd);
    return 1;
}
int wjz_load_file(const char *path, char *buf, int cap, int *out_len) {
    if (out_len) *out_len = 0;
    int n = 0;
    long rc = sc6(WJZ_SYS_LOAD_FILE, (long)(uintptr_t)path, (long)(uintptr_t)buf,
                  cap, (long)(uintptr_t)&n, 0);
    if (rc != 0) return (int)rc;
    if (out_len) *out_len = n;
    return 0;
}
int wjz_save_file(const char *path, const void *data, int len) {
    dl_submit();
    return (int)sc3(WJZ_SYS_SAVE_FILE, (long)(uintptr_t)path, (long)(uintptr_t)data, len);
}
int wjz_ext2_ready(void) { return (int)sc6(WJZ_SYS_EXT2_READY, 0, 0, 0, 0, 0); }
int wjz_net_ready(void) { return (int)sc6(WJZ_SYS_NET_READY, 0, 0, 0, 0, 0); }

static int g_arg_len_dummy;
int wjz_user_http_get(const char *url, char *out, int cap, int *out_len, int timeout_ms) {
    dl_submit();
    int n = 0;
    long rc = sc6(WJZ_SYS_HTTP_GET, (long)(uintptr_t)url, (long)(uintptr_t)out,
                  cap, timeout_ms, (long)(uintptr_t)&n);
    if (out_len) *out_len = n;
    (void)g_arg_len_dummy;
    return (int)rc;
}
int wjz_user_js_eval(const char *script, char *out, int cap) {
    return (int)sc6(WJZ_SYS_JS_EVAL, (long)(uintptr_t)script, (long)(uintptr_t)out, cap, 0, 0);
}
int wjz_http_get(const char *url, char *out, int cap, int *out_len) {
    return wjz_user_http_get(url, out, cap, out_len, 2000);
}

/* 取最近一次 HTTP 请求的状态码: 返回状态码; err 带回失败原因文本, redirect 带回 3xx 跳转码 */
int wjz_user_tls_version(void) { return (int)sc6(WJZ_SYS_TLS_VERSION, 0, 0, 0, 0, 0); }
int wjz_http_last_info(char *err, int cap, int *redirect) {
    int rv = (int)sc6(WJZ_SYS_HTTP_LAST_INFO, (long)(uintptr_t)err, cap,
                      (long)(uintptr_t)(redirect ? redirect : 0), 0, 0);
    return rv;
}

static char g_server[192];
const char *wjz_server(void) {
    g_server[0] = 0;
    sc2(WJZ_SYS_SERVER, (long)(uintptr_t)g_server, sizeof(g_server));
    return g_server;
}

void wjz_puts(const char *s) {
    int n = u_strlen(s);
    if (n > 0) sc6(0, 0, (long)(uintptr_t)s, n > 128 ? 128 : n, 0, 0);
}
void wjz_putc(int c) {
    char ch = (char)c;
    sc6(0, 0, (long)(uintptr_t)&ch, 1, 0, 0);
}
int wjz_run_file(const char *path) { (void)path; return 0; }
void wjz_desk_launch(int app) { (void)app; }
int wjz_desk_power(int action) { (void)action; return 0; }
void wjz_ui_dbg(int code) { (void)code; }
void wjz_panic_halt(const char *msg) {
    (void)msg;
    for (;;) { __asm__ volatile("hlt"); }
}
/* 应用间协作：文件进程请求用备忘录打开文本文件 */
int wjz_user_settings_get(const char *key, int def) {
    return (int)sc3(WJZ_SYS_SETTINGS_GET, (long)(uintptr_t)key, (long)def, 0);
}
int wjz_user_settings_set(const char *key, int val) {
    return (int)sc3(WJZ_SYS_SETTINGS_SET, (long)(uintptr_t)key, (long)val, 0);
}
int wjz_user_account_get(int kind, char *out, int cap) {
    return (int)sc6(WJZ_SYS_ACCOUNT_GET, (long)kind, (long)(uintptr_t)out, (long)cap, 0, 0);
}
void wjz_user_note_open(const char *path) {
    sc2(WJZ_SYS_GUI_NOTE_OPEN, (long)(uintptr_t)path, 0);
}
int wjz_user_take_note(char *buf, int cap) {
    return (int)sc2(WJZ_SYS_GUI_NOTE_TAKE, (long)(uintptr_t)buf, cap);
}
int wjz_user_gui_request(int app) {
    return (int)sc1(WJZ_SYS_GUI_REQUEST, (long)app);
}

/* 系统监视器：只读统计快照（48: a=ubuf, c=cap）；独立 GUI 包启动（49: a=app, b=id） */
int wjz_mon_info(char *buf, int cap) {
    return (int)sc4(WJZ_SYS_MON_INFO, (long)(uintptr_t)buf, 0, cap, 0);
}
int wjz_gui_run_pkg(int app, const char *id) {
    return (int)sc2(WJZ_SYS_GUI_RUN_PKG, (long)app, (long)(uintptr_t)id);
}
