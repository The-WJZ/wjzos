/*
 * gui.c —— 内核显示合成服务（Window/Compositor Service）
 *
 * 职责边界：
 *   1. 每个 GUI 应用是一个独立的 ring-3 ELF 进程（独立页表 / 内核栈 / PID）
 *   2. 应用不直接访问 framebuffer / 字体 / 输入设备，只提交「显示列表」
 *   3. 本模块负责：
 *        - 应用进程的拉起、存活检测、回收、强杀
 *        - 每个应用的显示列表缓冲区与事件队列（IPC 通道）
 *        - 把显示列表合成到内核 framebuffer（裁剪、字模、圆角）
 *   4. 输入事件由桌面壳按焦点转发到这里，再由应用通过 SYS_GUI_EVENT 取走
 */

#include "WJZKernel.h"
#include "gui.h"
#include "gui_proto.h"
#include "fb.h"
#include "cursor.h"
#include <stdint.h>
#include <string.h>

/* store.c 里的图形原语（内核上下文） */
extern void wjz_ui_fill(int x, int y, int w, int h, unsigned rgb);
extern void wjz_ui_blend(int x, int y, int w, int h, unsigned rgb, int alpha);
extern void wjz_ui_text(int x, int y, const char *s, int scale, unsigned fg, unsigned bg);
extern void wjz_ui_text_tr(int x, int y, const char *s, int scale, unsigned fg);
extern void wjz_ui_dim(int x, int y, int w, int h, int num, int den);
extern int  wjz_ui_poll(int timeout_ms, int *type, unsigned *key, int *ch,
                        int *x, int *y, int *buttons, int *wheel);
extern void wjz_ui_enter(void);
extern void wjz_ui_leave(void);
extern void WJZKernel_fb_blit_565(int dx, int dy, int dw, int dh, const uint8_t *src,
                                 int sw, int sh, int smooth);

typedef struct {
    int used;
    int app;
    WJZKernel_pid_t pid;
    int w, h;
    uint32_t cmd_len;
    uint32_t seq;
    int dirty;
    wjz_gui_event_t evq[32];
    int ev_head, ev_tail, ev_count;
} gui_client_t;

static gui_client_t g_clients[WJZ_GUI_MAX_CLIENTS];
/* 每个应用的提交缓冲：128KB × 6 ≈ 768KB 静态 BSS（按需缺页，不占镜像体积） */
static uint8_t g_frames[WJZ_GUI_MAX_CLIENTS][WJZ_GUI_FRAME_MAX] __attribute__((aligned(8)));

/* 启动参数与启动中 PID */
static char g_args[WJZ_GUI_MAX_SURFACES][192];
static WJZKernel_pid_t g_pending_pid[WJZ_GUI_MAX_SURFACES];
static uint64_t g_pending_tick[WJZ_GUI_MAX_SURFACES];
static char g_note_req[192];

void wjz_gui_request_note(const char *path) {
    int i = 0;
    if (!path) { g_note_req[0] = 0; return; }
    while (path[i] && i < (int)sizeof(g_note_req) - 1) { g_note_req[i] = path[i]; i++; }
    g_note_req[i] = 0;
}
int wjz_gui_pending_note(void) { return g_note_req[0] != 0; }
int wjz_gui_take_note(char *buf, int cap) {
    if (!buf || cap <= 0) return -1;
    int n = 0;
    while (g_note_req[n] && n < cap - 1) { buf[n] = g_note_req[n]; n++; }
    buf[n] = 0;
    g_note_req[0] = 0;
    return n;
}

void wjz_gui_init(void) {
    memset(g_clients, 0, sizeof(g_clients));
    memset(g_args, 0, sizeof(g_args));
    memset(g_pending_pid, 0, sizeof(g_pending_pid));
    memset(g_pending_tick, 0, sizeof(g_pending_tick));
    memset(g_note_req, 0, sizeof(g_note_req));
}

/* ═══════════════════════════════════════════════════════════════
 *  进程 / 连接表管理
 * ═══════════════════════════════════════════════════════════════ */

static int app_index_ok(int app) {
    return app >= 0 && app < WJZ_GUI_MAX_SURFACES;
}

static gui_client_t *slot_find_app(int app) {
    for (int i = 0; i < WJZ_GUI_MAX_CLIENTS; i++) {
        if (g_clients[i].used && g_clients[i].app == app) return &g_clients[i];
    }
    return NULL;
}

static int slot_index(gui_client_t *c) {
    return c ? (int)(c - g_clients) : -1;
}

static gui_client_t *slot_find_owned(int sid, WJZKernel_pid_t pid) {
    if (sid < 0 || sid >= WJZ_GUI_MAX_CLIENTS) return NULL;
    gui_client_t *c = &g_clients[sid];
    if (!c->used || c->pid != pid) return NULL;
    return c;
}

static void slot_clear(gui_client_t *c) {
    if (!c) return;
    memset(c, 0, sizeof(*c));
}

static void wake_owner(gui_client_t *c) {
    if (!c || !c->pid) return;
    WJZKernel_task_t *t = WJZKernel_task_find(c->pid);
    if (t && t->state == WJZKERNEL_TASK_BLOCKED) {
        t->state = WJZKERNEL_TASK_READY;
        WJZKernel_sched_add(t);
    }
}

static void reap_if_dead_pending(int app) {
    if (!app_index_ok(app)) return;
    WJZKernel_pid_t pid = g_pending_pid[app];
    if (!pid) return;
    WJZKernel_task_t *t = WJZKernel_task_find(pid);
    if (!t || t->state == WJZKERNEL_TASK_DEAD) {
        g_pending_pid[app] = 0;
        g_pending_tick[app] = 0;
        return;
    }
    if (t->state == WJZKERNEL_TASK_ZOMBIE) {
        WJZKernel_task_reap(t);
        g_pending_pid[app] = 0;
        g_pending_tick[app] = 0;
    }
}

void wjz_gui_yield(void) {
    WJZKernel_sched_yield();
}

void wjz_gui_service(void) {
    for (int app = 0; app < WJZ_GUI_MAX_SURFACES; app++) {
        reap_if_dead_pending(app);

        gui_client_t *c = slot_find_app(app);
        if (c) {
            WJZKernel_task_t *t = WJZKernel_task_find(c->pid);
            if (!t || t->state == WJZKERNEL_TASK_DEAD) {
                slot_clear(c);
            } else if (t->state == WJZKERNEL_TASK_ZOMBIE) {
                /* 应用自己退出（如按 Esc / 点 ×）：回收后立刻释放 GUI 槽位 */
                WJZKernel_task_reap(t);
                if (g_pending_pid[app] == c->pid) g_pending_pid[app] = 0;
                slot_clear(c);
            }
        }
    }
}

int wjz_gui_launch(int app, const char *path, const char *arg) {
    if (!app_index_ok(app) || !path) return -1;
    wjz_gui_service();
    if (slot_find_app(app) || g_pending_pid[app]) return 0;

    strncpy(g_args[app], arg ? arg : "", sizeof(g_args[app]) - 1);
    g_args[app][sizeof(g_args[app]) - 1] = 0;

    WJZKernel_task_t *t = WJZKernel_task_create(path, NULL, NULL);
    if (!t) {
        g_args[app][0] = 0;
        return -1;
    }
    g_pending_pid[app] = t->pid;
    g_pending_tick[app] = WJZKernel_timer_monotonic_ns();
    WJZKernel_sched_add(t);
    return 0;
}

int wjz_gui_kill(int app) {
    if (!app_index_ok(app)) return -1;
    wjz_gui_service();

    gui_client_t *c = slot_find_app(app);
    WJZKernel_pid_t pid = c ? c->pid : g_pending_pid[app];
    if (pid) {
        WJZKernel_task_t *t = WJZKernel_task_find(pid);
        if (t && t->state != WJZKERNEL_TASK_DEAD &&
            t->state != WJZKERNEL_TASK_ZOMBIE) {
            WJZKernel_task_kill(pid, 9);
        } else if (t && t->state == WJZKERNEL_TASK_ZOMBIE) {
            WJZKernel_task_reap(t);
        }
    }
    if (c) slot_clear(c);
    if (g_pending_pid[app] == pid) g_pending_pid[app] = 0;
    wjz_gui_service();
    return 0;
}

int wjz_gui_slot(int app) {
    if (!app_index_ok(app)) return -1;
    wjz_gui_service();
    gui_client_t *c = slot_find_app(app);
    return slot_index(c);
}

int wjz_gui_alive(int app) {
    if (!app_index_ok(app)) return 0;
    wjz_gui_service();
    if (slot_find_app(app)) return 1;
    if (g_pending_pid[app]) return 1;
    return 0;
}

uint32_t wjz_gui_frame_seq(int sid) {
    if (sid < 0 || sid >= WJZ_GUI_MAX_CLIENTS) return 0;
    return g_clients[sid].used ? g_clients[sid].seq : 0;
}

int wjz_gui_take_arg(int app, char *buf, int cap) {
    if (!app_index_ok(app) || !buf || cap <= 0) return -1;
    int n = 0;
    while (g_args[app][n] && n < cap - 1) { buf[n] = g_args[app][n]; n++; }
    buf[n] = 0;
    return n;
}

int wjz_gui_arg_by_pid(WJZKernel_pid_t pid, char *buf, int cap) {
    if (!buf || cap <= 0) return -1;
    for (int i = 0; i < WJZ_GUI_MAX_CLIENTS; i++) {
        if (g_clients[i].used && g_clients[i].pid == pid)
            return wjz_gui_take_arg(g_clients[i].app, buf, cap);
    }
    for (int app = 0; app < WJZ_GUI_MAX_SURFACES; app++) {
        if (g_pending_pid[app] == pid) return wjz_gui_take_arg(app, buf, cap);
    }
    return -1;
}

/* ═══════════════════════════════════════════════════════════════
 *  事件队列
 * ═══════════════════════════════════════════════════════════════ */

static void event_push(gui_client_t *c, const wjz_gui_event_t *ev) {
    if (!c || !c->used) return;
    if (c->ev_count >= 32) {
        c->ev_head = (c->ev_head + 1) % 32;
        c->ev_count--;
    }
    c->evq[c->ev_tail] = *ev;
    c->ev_tail = (c->ev_tail + 1) % 32;
    c->ev_count++;
    wake_owner(c);
}

static void event_push_app(int app, const wjz_gui_event_t *ev) {
    gui_client_t *c = slot_find_app(app);
    if (c) event_push(c, ev);
}

void wjz_gui_send_mouse(int app, int x, int y, int buttons, int prev_buttons, int wheel) {
    wjz_gui_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = WJZ_GUI_EV_MOUSE;
    ev.x = x; ev.y = y;
    ev.buttons = buttons;
    ev.prev_buttons = prev_buttons;
    ev.wheel = wheel;
    event_push_app(app, &ev);
}

void wjz_gui_send_key(int app, uint32_t key, int ch) {
    wjz_gui_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = WJZ_GUI_EV_KEY;
    ev.key = key;
    ev.ch = ch;
    event_push_app(app, &ev);
}

void wjz_gui_send_focus(int app) {
    wjz_gui_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = WJZ_GUI_EV_FOCUS;
    event_push_app(app, &ev);
}


/* ══════════════════════════════════════════════════════════════
 *  焦点登记与通用文本投递（不认识拼音/候选等业务，业务全在键盘 ELF）
 * ══════════════════════════════════════════════════════════════ */

static int g_focus_app = -1;

int wjz_gui_focus_get(void) { return g_focus_app; }

void wjz_gui_focus_set(int app) {
    if (app_index_ok(app) || app < 0) g_focus_app = app;
}

int wjz_gui_sys_commit(int target, uint64_t ubuf, int len) {
    if (target < 0 || !app_index_ok(target)) target = g_focus_app;
    if (target < 0 || !app_index_ok(target)) return -1;

    wjz_gui_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = WJZ_GUI_EV_COMMIT;

    /* ubuf == 0：投递控制键（len 即控制码：0x08 退格 / 0x0D 回车） */
    if (!ubuf) {
        ev.ch = len;
        ev.text_len = 0;
        event_push_app(target, &ev);
        return 0;
    }
    if (len <= 0 || len > (int)sizeof(ev.text) - 1) return -1;
    if (!WJZKernel_user_range_ok(ubuf, (uint32_t)len)) return -3;

    char text[sizeof(ev.text)];
    int n = WJZKernel_user_read_buf(ubuf, text, len);
    if (n < 0) return -3;
    text[n] = 0;
    ev.text_len = n;
    memcpy(ev.text, text, (size_t)n);
    ev.text[n] = 0;
    event_push_app(target, &ev);
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  系统调用实现
 * ═══════════════════════════════════════════════════════════════ */

int wjz_gui_sys_attach(int app, int w, int h) {
    if (!app_index_ok(app)) return -1;
    WJZKernel_task_t *task = WJZKernel_task_current();
    if (!task || !task->is_user) return -1;

    wjz_gui_service();
    /* 同一个应用只能有一个活着的窗口；重复 attach 返回旧槽位 */
    gui_client_t *old = slot_find_app(app);
    if (old) {
        if (old->pid == task->pid) return slot_index(old);
        return -1;          /* 该应用已在另一个进程里运行 */
    }

    if (w <= 0 || w > WJZ_GUI_SCREEN_W) w = WJZ_GUI_SCREEN_W;
    if (h <= 0 || h > WJZ_GUI_SCREEN_H) h = WJZ_GUI_SCREEN_H;

    for (int i = 0; i < WJZ_GUI_MAX_CLIENTS; i++) {
        gui_client_t *c = &g_clients[i];
        WJZKernel_task_t *t = WJZKernel_task_find(c->pid);
        if (!c->used || !t || t->state == WJZKERNEL_TASK_DEAD) {
            slot_clear(c);
            c->used = 1;
            c->app = app;
            c->pid = task->pid;
            c->w = w;
            c->h = h;
            c->seq = 0;
            c->cmd_len = 0;
            c->dirty = 0;
            c->ev_head = c->ev_tail = c->ev_count = 0;
            if (g_pending_pid[app] == task->pid) g_pending_pid[app] = 0;
            return i;
        }
    }
    return -2;
}

int wjz_gui_sys_submit(int sid, uint64_t user_cmds, uint32_t len) {
    WJZKernel_task_t *task = WJZKernel_task_current();
    if (!task) return -1;
    gui_client_t *c = slot_find_owned(sid, task->pid);
    if (!c) return -1;
    if (len == 0) return 0;
    if (len > WJZ_GUI_FRAME_MAX) return -2;
    if (!WJZKernel_user_range_ok(user_cmds, len)) return -3;

    memcpy(g_frames[sid], (const void *)(uintptr_t)user_cmds, len);
    c->cmd_len = len;
    c->seq++;
    if (c->seq == 0) c->seq = 1;
    c->dirty = 1;
    return 0;
}

int wjz_gui_sys_event(int sid, uint64_t user_ev, int timeout_ms) {
    WJZKernel_task_t *task = WJZKernel_task_current();
    if (!task) return -1;
    if (!WJZKernel_user_range_ok(user_ev, sizeof(wjz_gui_event_t))) return -3;

    uint64_t deadline = 0;
    if (timeout_ms > 0)
        deadline = WJZKernel_timer_monotonic_ns() + (uint64_t)timeout_ms * 1000000ULL;

    for (;;) {
        gui_client_t *c = slot_find_owned(sid, task->pid);
        if (!c) return -1;

        if (c->ev_count > 0) {
            wjz_gui_event_t ev = c->evq[c->ev_head];
            c->ev_head = (c->ev_head + 1) % 32;
            c->ev_count--;
            if (WJZKernel_user_write_buf(user_ev, (const char *)&ev, (int)sizeof(ev)) < 0)
                return -3;
            return 0;
        }

        if (timeout_ms == 0) return -2;

        if (timeout_ms < 0) {
            /* 真正阻塞：从就绪队列摘掉，等桌面转发事件时唤醒 */
            if (task->state == WJZKERNEL_TASK_RUNNING) {
                task->state = WJZKERNEL_TASK_BLOCKED;
                WJZKernel_sched_remove(task);
            }
            WJZKernel_sched_yield();
            /* 被唤醒（或被信号踢醒）后回到循环顶部重查 */
            if (c && c->used) continue;
            continue;
        }

        /* 带超时：保持可运行态，主动让出 CPU 等下一拍或事件唤醒 */
        if (WJZKernel_timer_monotonic_ns() >= deadline) return -2;
        WJZKernel_sched_yield();
    }
}

int wjz_gui_sys_close(int sid) {
    WJZKernel_task_t *task = WJZKernel_task_current();
    if (!task) return -1;
    gui_client_t *c = slot_find_owned(sid, task->pid);
    if (!c) return -1;
    slot_clear(c);
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  显示列表合成
 * ═══════════════════════════════════════════════════════════════ */

static int gui_isqrt(int v) {
    if (v <= 0) return 0;
    int bit = 1 << 20;
    while (bit > v) bit >>= 2;
    int n = v, r = 0;
    while (bit != 0) {
        if (n >= r + bit) { n -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}

static uint32_t gui_mix(uint32_t a, uint32_t b, int t, int total) {
    if (total <= 0) return a;
    if (t < 0) t = 0;
    if (t > total) t = total;
    int ar = (int)((a >> 16) & 0xFF), ag = (int)((a >> 8) & 0xFF), ab = (int)(a & 0xFF);
    int br = (int)((b >> 16) & 0xFF), bg = (int)((b >> 8) & 0xFF), bb = (int)(b & 0xFF);
    int r = ar + (br - ar) * t / total;
    int g = ag + (bg - ag) * t / total;
    int bl = ab + (bb - ab) * t / total;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

static int gui_rr_dx(int i, int h, int r) {
    if (r <= 0) return 0;
    int dy = -1;
    if (i < r) dy = r - 1 - i;
    else if (i >= h - r) dy = i - (h - r);
    if (dy < 0) return 0;
    int v = r * r - dy * dy;
    if (v <= 0) return r;
    return r - gui_isqrt(v);
}

static void gui_rrect_grad(int x, int y, int w, int h, int r, uint32_t ct, uint32_t cb) {
    if (w <= 0 || h <= 0) return;
    int rr = r;
    if (rr * 2 > h) rr = h / 2;
    if (rr * 2 > w) rr = w / 2;
    int total = h > 1 ? h - 1 : 1;
    for (int i = 0; i < h; i++) {
        int dx = gui_rr_dx(i, h, rr);
        int ww = w - 2 * dx;
        if (ww > 0) wjz_ui_fill(x + dx, y + i, ww, 1, gui_mix(ct, cb, i, total));
    }
}

static void gui_rrect_fill(int x, int y, int w, int h, int r, uint32_t col) {
    if (w <= 0 || h <= 0) return;
    int rr = r;
    if (rr * 2 > h) rr = h / 2;
    if (rr * 2 > w) rr = w / 2;
    for (int i = 0; i < h; i++) {
        int dx = gui_rr_dx(i, h, rr);
        int ww = w - 2 * dx;
        if (ww > 0) wjz_ui_fill(x + dx, y + i, ww, 1, col);
    }
}

static void gui_rrect_blend(int x, int y, int w, int h, int r, uint32_t col, int alpha) {
    if (w <= 0 || h <= 0) return;
    int rr = r;
    if (rr * 2 > h) rr = h / 2;
    if (rr * 2 > w) rr = w / 2;
    for (int i = 0; i < h; i++) {
        int dx = gui_rr_dx(i, h, rr);
        int ww = w - 2 * dx;
        if (ww > 0) wjz_ui_blend(x + dx, y + i, ww, 1, col, alpha);
    }
}

static void gui_draw_text(const wjz_gui_cmd_t *cmd, const uint8_t *payload, int transparent) {
    int len = (int)cmd->c;
    if (len <= 0) return;
    const uint8_t *src = payload;
    int remaining = len;
    int x = cmd->x;
    int y = cmd->y;
    int scale = cmd->w;
    char tmp[1024];

    while (remaining > 0) {
        int n = remaining > (int)sizeof(tmp) - 1 ? (int)sizeof(tmp) - 1 : remaining;
        /* 不切断 UTF-8 多字节字符 */
        if (n < remaining) {
            int k = n;
            while (k > 0 && (src[k] & 0xC0) == 0x80) k--;
            if (k > 0) n = k;
        }
        memcpy(tmp, src, (size_t)n);
        tmp[n] = 0;
        if (transparent) wjz_ui_text_tr(x, y, tmp, scale, cmd->a);
        else             wjz_ui_text(x, y, tmp, scale, cmd->a, cmd->b);
        /* 计算这一段宽度（与 store.c 中文字宽度规则一致） */
        int adv = 0;
        for (int i = 0; i < n; ) {
            unsigned char b = (unsigned char)src[i];
            int step = (b < 0x80) ? 1 : ((b & 0xE0) == 0xC0 ? 2 : ((b & 0xF0) == 0xE0 ? 3 : 4));
            if (i + step > n) break;
            adv += (b < 0x80 ? 8 : 16) * scale;
            i += step;
        }
        x += adv;
        src += n;
        remaining -= n;
    }
}

/* OP_IMG: 把 payload 里的 RGB565 小端位图缩放绘制到目标矩形 */
static void gui_draw_img(const wjz_gui_cmd_t *cmd, const uint8_t *payload) {
    int sw = (int)cmd->a, sh = (int)cmd->b;
    if (sw <= 0 || sh <= 0) return;
    /* payload 需要的字节数；超出本条指令剩余空间直接返回，防越界 */
    uint32_t need = (uint32_t)sw * (uint32_t)sh * 2u;
    if (need > cmd->size - sizeof(wjz_gui_cmd_t)) return;
    WJZKernel_fb_blit_565(cmd->x, cmd->y, cmd->w, cmd->h, payload, sw, sh,
                          (cmd->c & 1) ? 0 : 1);
}

void wjz_gui_render(int sid) {
    if (sid < 0 || sid >= WJZ_GUI_MAX_CLIENTS) return;
    gui_client_t *c = &g_clients[sid];
    if (!c->used || c->cmd_len == 0) return;

    const uint8_t *base = g_frames[sid];
    uint32_t len = c->cmd_len;
    uint32_t off = 0;
    while (off + sizeof(wjz_gui_cmd_t) <= len) {
        wjz_gui_cmd_t cmd;
        memcpy(&cmd, base + off, sizeof(cmd));
        if (cmd.size < sizeof(wjz_gui_cmd_t) || off + cmd.size > len) break;

        switch (cmd.op) {
        case WJZ_GUI_OP_FILL:
            wjz_ui_fill(cmd.x, cmd.y, cmd.w, cmd.h, cmd.a);
            break;
        case WJZ_GUI_OP_BLEND:
            wjz_ui_blend(cmd.x, cmd.y, cmd.w, cmd.h, cmd.a, (int)cmd.b);
            break;
        case WJZ_GUI_OP_TEXT:
            gui_draw_text(&cmd, base + off + sizeof(cmd), 0);
            break;
        case WJZ_GUI_OP_TEXT_TR:
            gui_draw_text(&cmd, base + off + sizeof(cmd), 1);
            break;
        case WJZ_GUI_OP_DIM:
            wjz_ui_dim(cmd.x, cmd.y, cmd.w, cmd.h, (int)cmd.a, (int)cmd.b);
            break;
        case WJZ_GUI_OP_RRECT_GRAD:
            gui_rrect_grad(cmd.x, cmd.y, cmd.w, cmd.h, (int)cmd.a, cmd.b, cmd.c);
            break;
        case WJZ_GUI_OP_RRECT_FILL:
            gui_rrect_fill(cmd.x, cmd.y, cmd.w, cmd.h, (int)cmd.a, cmd.b);
            break;
        case WJZ_GUI_OP_RRECT_BLEND:
            gui_rrect_blend(cmd.x, cmd.y, cmd.w, cmd.h, (int)cmd.a, cmd.b, (int)cmd.c);
            break;
        case WJZ_GUI_OP_IMG:
            gui_draw_img(&cmd, base + off + sizeof(cmd));
            break;
        default:
            break;
        }
        off += cmd.size;
    }
    c->dirty = 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  应用商店安装包（/mnt/apps 或 /tmp）与跨进程启动请求
 * ═══════════════════════════════════════════════════════════════ */

static int gui_vfs_exists(const char *path) {
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) return 0;
    WJZKernel_vfs_close(fd);
    return 1;
}

/* 拼出 <dir>/<id>.elf，成功返回 1 */
static int gui_pkg_try(const char *dir, const char *id, char *out, int cap) {
    int n = 0;
    while (dir[n] && n < cap - 1) { out[n] = dir[n]; n++; }
    if (n + 1 >= cap) return 0;
    out[n++] = '/';
    for (int i = 0; id[i] && n < cap - 1; i++) out[n++] = id[i];
    const char *suf = ".elf";
    for (int i = 0; suf[i] && n < cap - 1; i++) out[n++] = suf[i];
    out[n] = 0;
    return gui_vfs_exists(out);
}

static int gui_pkg_path(const char *id, char *out, int cap) {
    if (!id || !id[0] || cap < 32) return 0;
    if (gui_pkg_try("/mnt/apps", id, out, cap)) return 1;
    if (gui_pkg_try("/tmp/apps", id, out, cap)) return 1;
    if (gui_pkg_try("/tmp", id, out, cap)) return 1;
    if (gui_pkg_try("/pkg/ui", id, out, cap)) return 1;
    return 0;
}

int wjz_gui_pkg_installed(const char *id) {
    char path[96];
    return gui_pkg_path(id, path, (int)sizeof(path));
}

int wjz_gui_launch_pkg(int app, const char *id, const char *arg) {
    char path[96];
    if (!gui_pkg_path(id, path, (int)sizeof(path))) return -2;
    return wjz_gui_launch(app, path, arg);
}

static int g_request_app = -1;

void wjz_gui_request_app(int app) {
    if (app >= 0 && app < WJZ_GUI_MAX_SURFACES) g_request_app = app;
}

int wjz_gui_take_request(void) {
    int a = g_request_app;
    g_request_app = -1;
    return a;
}

/* ═══════════════════════════════════════════════════════════════
 *  终端里的独立全屏运行（browser 命令）
 * ═══════════════════════════════════════════════════════════════ */

int wjz_gui_run_standalone(int app, const char *path, const char *arg) {
    if (!app_index_ok(app) || !path) return -1;

    wjz_gui_service();
    if (wjz_gui_alive(app)) wjz_gui_kill(app);

    wjz_ui_enter();
    if (wjz_gui_launch(app, path, arg) != 0) {
        wjz_ui_leave();
        return -1;
    }

    int sid = -1;
    uint32_t last_seq = 0;
    int have_frame = 0;
    int prev_buttons = 0;
    uint64_t t0 = WJZKernel_timer_monotonic_ns();

    for (;;) {
        wjz_gui_service();
        sid = wjz_gui_slot(app);

        if (sid < 0) {
            /* 还没 attach：最多等 5 秒；进程提前死掉就退出 */
            if (!wjz_gui_alive(app)) break;
            if (WJZKernel_timer_monotonic_ns() - t0 > 5000000000ULL) {
                wjz_gui_kill(app);
                break;
            }
            /* 内核任务不会被打断，必须主动让出 CPU，新拉起的用户进程才能运行并 attach */
            WJZKernel_sched_yield();
            WJZKernel_timer_sleep_ms(10);
            continue;
        }

        uint32_t seq = wjz_gui_frame_seq(sid);
        if (seq != last_seq) {
            WJZKernel_cursor_hide();
            wjz_gui_render(sid);
            WJZKernel_cursor_show();
            last_seq = seq;
            have_frame = 1;
        }

        int type = 0, ch = 0, x = 0, y = 0, buttons = 0, wheel = 0;
        unsigned key = 0;
        int got = wjz_ui_poll(15, &type, &key, &ch, &x, &y, &buttons, &wheel);
        if (got == 0) {
            if (type == WJZ_GUI_EV_KEY) {
                if (ch == 3) { wjz_gui_kill(app); break; }
                wjz_gui_send_key(app, key, ch);
            } else {
                wjz_gui_send_mouse(app, x, y, buttons, prev_buttons, wheel);
                prev_buttons = buttons;
            }
        }
        (void)have_frame;
        WJZKernel_sched_yield();
    }

    wjz_gui_kill(app);
    wjz_ui_leave();
    return 0;
}

int wjz_gui_run_standalone_pkg(int app, const char *id, const char *arg) {
    char path[96];
    if (!gui_pkg_path(id, path, (int)sizeof(path))) return -2;
    return wjz_gui_run_standalone(app, path, arg);
}
