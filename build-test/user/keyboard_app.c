/*
 * keyboard_app.c —— WJZOS 虚拟键盘（独立用户态 ELF，方案 B 叠加层，槽位 7）
 *
 * 职责边界（与内核无关，全部业务逻辑在本进程内）：
 *   · 无声调拼音输入 + 编辑距离容错 + 常用模糊音（zh/z、ch/c、sh/s、in/ing、an/ang、en/eng）
 *   · 深色主题：拼音 26 键 / 候选栏 / 空格·退格·回车 / 地球键语言菜单 / 中英切换
 *   · 点选候选上屏；整串 UTF-8 通过 SYS_GUI_COMMIT(50) 投递给当前焦点应用
 *
 * 本进程不直接写 framebuffer、不碰其它应用内存；绘制走显示列表，事件走 GUI_EVENT。
 * 编译：见 build_keyboard.sh（APP_ID=7，入口 wjz_app_keyboard_main）。
 */
#include "wjz_gui_client.h"
#include <stdint.h>
#include <stddef.h>

/* ── 调色板（深色，参考 iPad 键盘截图；不使用苹果 logo） ─────────────── */
#define COL_PANEL   0x171B26u
#define COL_KEY     0x2E3444u
#define COL_KEY_HI  0x3D4557u
#define COL_ACCENT  0x3D7BF0u
#define COL_TEXT    0xF2F5FAu
#define COL_SUB     0x9AA3B5u
#define COL_CAND    0x222838u
#define COL_SPECIAL 0x262C3Au

/* ── 拼音词典（无声调；先内置精简常用词，后续可由词典包替换） ────────── */
struct dict_entry { const char *py; const char *han; };
static const struct dict_entry DICT[] = {
    { "nihao",    "你好" },
    { "zaijian",  "再见" },
    { "xiexie",   "谢谢" },
    { "duibuqi",  "对不起" },
    { "meiguanxi","没关系" },
    { "bukesiqi", "不客气" },
    { "shi",      "是" },
    { "bushi",    "不是" },
    { "hao",      "好" },
    { "buhao",    "不好" },
    { "ma",       "吗" },
    { "wo",       "我" },
    { "ni",       "你" },
    { "ta",       "他" },
    { "tamen",    "他们" },
    { "women",    "我们" },
    { "nimen",    "你们" },
    { "shenme",   "什么" },
    { "zenme",    "怎么" },
    { "nali",     "哪里" },
    { "shijian",  "时间" },
    { "jintian",  "今天" },
    { "mingtian", "明天" },
    { "zuotian",  "昨天" },
    { "gongzuo",  "工作" },
    { "xuexi",    "学习" },
    { "diannao",  "电脑" },
    { "shouji",   "手机" },
    { "zhongguo", "中国" },
    { "beijing",  "北京" },
    { "shanghai", "上海" },
    { "tianqi",   "天气" },
    { "chifan",   "吃饭" },
    { "heshui",   "喝水" },
    { "shuijiao", "睡觉" },
    { "kaihui",   "开会" },
    { "bangzhu",  "帮助" },
    { "guanbi",   "关闭" },
    { "dakai",    "打开" },
    { "shangdian","商店" },
    { "shucai",   "蔬菜" },
    { "shuiguo",  "水果" },
    { "pingguo",  "苹果" },
    { "xiangjiao","香蕉" },
    { "putao",    "葡萄" },
    { "xihongshi","西红柿" },
    { "luyin",    "录音" },
    { "xiangce",  "相册" },
    { "yinyue",   "音乐" },
    { "dianying", "电影" },
    { "youxi",    "游戏" },
    { "tubiao",   "图标" },
    { "shezhi",   "设置" },
    { "jianpan",  "键盘" },
    { "shurufa",  "输入法" },
    { "yingyu",   "英语" },
    { "hanyu",    "汉语" },
    { "zhongwen", "中文" },
    { "wenjian",  "文件" },
    { "mulu",     "目录" },
    { "wenjianjia","文件夹" },
    { "anquan",   "安全" },
    { "wangluo",  "网络" },
    { "denglu",   "登录" },
    { "zhuce",    "注册" },
    { "mima",     "密码" },
    { "yonghu",   "用户" },
    { "xinxi",    "信息" },
    { "xiaoxi",   "消息" },
    { "tongzhi",  "通知" },
    { "shenpi",   "审批" },
    { "jihua",    "计划" },
    { "riqi",     "日期" },
    { "nian",     "年" },
    { "yue",      "月" },
    { "ri",       "日" },
    { "shangwu",  "上午" },
    { "xiawu",    "下午" },
    { "zaoshang", "早上" },
    { "wanshang", "晚上" },
    { "zhongwu",  "中午" },
    { "jianchi",  "坚持" },
    { "nuli",     "努力" },
    { "chengji",  "成绩" },
    { "kaoshi",   "考试" },
    { "fanhui",   "返回" },
    { "qianjin",  "前进" },
    { "jiankang", "健康" },
    { "kuaile",   "快乐" },
    { "gaoxing",  "高兴" },
    { "bixing",   "步行" },
    { "qiche",    "汽车" },
    { "huoche",   "火车" },
    { "feiji",    "飞机" },
    { "chuzhou",  "出差" },
    { "lvxing",   "旅行" },
};
#define NDICT (sizeof(DICT) / sizeof(DICT[0]))

/* ── 状态 ──────────────────────────────────────────────────────── */
enum { MODE_PY = 0, MODE_EN = 1 };
static int  g_mode = MODE_PY;
static char g_py[32];
static int  g_py_n;
static char g_cand[8][16];
static int  g_cand_n;
static int  g_menu_open;
static int  g_hi_key = -1;

/* ── 极简字符串工具 ────────────────────────────────────────────── */
static int s_len(const char *s) { int n = 0; while (s && s[n]) n++; return n; }
static int s_eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

/* 模糊音归一化：zh→z ch→c sh→s；ang→an eng→en ing→in；小写 */
static void fold(const char *in, char *out, int cap) {
    int i = 0, o = 0;
    while (in[i] && o < cap - 1) {
        char c = in[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c == 'z' && in[i+1] == 'h') { out[o++] = 'z'; i += 2; continue; }
        if (c == 'c' && in[i+1] == 'h') { out[o++] = 'c'; i += 2; continue; }
        if (c == 's' && in[i+1] == 'h') { out[o++] = 's'; i += 2; continue; }
        if (c == 'a' && in[i+1] == 'n' && in[i+2] == 'g') { out[o++]='a'; out[o++]='n'; i+=3; continue; }
        if (c == 'e' && in[i+1] == 'n' && in[i+2] == 'g') { out[o++]='e'; out[o++]='n'; i+=3; continue; }
        if (c == 'i' && in[i+1] == 'n' && in[i+2] == 'g') { out[o++]='i'; out[o++]='n'; i+=3; continue; }
        out[o++] = c; i++;
    }
    out[o] = 0;
}

/* 受限编辑距离（漏字母 / 相邻打错 / 多字母），上限 d 即提前退出 */
static int lev(const char *a, const char *b, int limit) {
    int la = s_len(a), lb = s_len(b);
    if (la - lb > limit || lb - la > limit) return limit + 1;
    int prev[32], cur[32];
    for (int j = 0; j <= lb; j++) prev[j] = j;
    for (int i = 1; i <= la; i++) {
        cur[0] = i;
        int rowmin = cur[0];
        for (int j = 1; j <= lb; j++) {
            int cost = (a[i-1] == b[j-1]) ? 0 : 1;
            int v = prev[j-1] + cost;
            int d = prev[j] + 1; if (d < v) v = d;
            d = cur[j-1] + 1;    if (d < v) v = d;
            cur[j] = v;
            if (v < rowmin) rowmin = v;
        }
        if (rowmin > limit) return limit + 1;
        for (int j = 0; j <= lb; j++) prev[j] = cur[j];
    }
    return prev[lb];
}

/* 候选打分：0 完全一致 / 1 前缀 / 2 距离 1 / 3 距离 2；-1 不入选 */
static int score(const char *key, const char *q) {
    char fk[32], fq[32];
    fold(key, fk, sizeof(fk));
    fold(q,  fq, sizeof(fq));
    if (!s_eq(fk, fq)) return 0;
    if (s_len(fq) >= 2 && s_len(fk) > s_len(fq)) {
        int i = 0;
        while (fq[i] && fk[i] == fq[i]) i++;
        if (i == s_len(fq)) return 1;
    }
    int d = lev(fk, fq, 2);
    if (d <= 1) return 2;
    if (s_len(fk) >= 5 && d == 2) return 3;
    return -1;
}

static void rebuild_cands(void) {
    g_cand_n = 0;
    if (g_py_n == 0) return;
    int rank[128]; const char *han[128]; int n = 0;
    for (unsigned i = 0; i < NDICT && n < 128; i++) {
        int r = score(DICT[i].py, g_py);
        if (r < 0) continue;
        int dup = 0;
        for (int k = 0; k < n; k++) if (!s_eq(han[k], DICT[i].han)) { dup = 1; break; }
        if (dup) continue;
        rank[n] = r; han[n] = DICT[i].han; n++;
    }
    for (int i = 0; i < n - 1; i++)
        for (int j = i + 1; j < n; j++)
            if (rank[j] < rank[i]) {
                int tr = rank[i]; rank[i] = rank[j]; rank[j] = tr;
                const char *th = han[i]; han[i] = han[j]; han[j] = th;
            }
    for (int i = 0; i < n && g_cand_n < 8; i++) {
        int h = 0; while (han[i][h] && h < 15) { g_cand[g_cand_n][h] = han[i][h]; h++; }
        g_cand[g_cand_n][h] = 0;
        g_cand_n++;
    }
}

/* ── 提交到焦点应用 ────────────────────────────────────────────── */
/* syscall 48: (target=-1=焦点, ubuf, len)；ubuf=0 时 len 为控制码 */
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
static void commit_text(const char *s) {
    if (!s || !*s) return;
    sc6(WJZ_SYS_GUI_COMMIT, -1, (long)(uintptr_t)s, s_len(s), 0, 0);
}
static void commit_ctrl(int ch) {
    sc6(WJZ_SYS_GUI_COMMIT, -1, 0, ch, 0, 0);
}

/* ── 布局 ─────────────────────────────────────────────────────── */
#define SW 1024
#define PANEL_Y 470
#define PANEL_H (768 - PANEL_Y)
#define GAP 8
#define KEY_H 52

static int row_y(int row) { return PANEL_Y + 44 + GAP + row * (KEY_H + GAP); }

/* 第三行（zxcvbnm）自定义布局：地球 + 7 字母 + 退格，与 paint() 保持一致 */
static void row3_rect(int idx, int *x, int *y, int *w, int *h) {
    int margin = 10, gw = 70, bw = 92, gap = GAP;
    int avail = SW - margin * 2 - gw - bw - gap * 8;
    int kw = avail / 7;
    *x = margin + gw + gap + idx * (kw + gap);
    *y = row_y(2); *w = kw; *h = KEY_H;
}

static void key_rect(int row, int idx, int n, int *x, int *y, int *w, int *h) {
    int margin = 10;
    int avail = SW - margin * 2 - GAP * (n - 1);
    int kw = avail / n;
    int total = kw * n + GAP * (n - 1);
    int x0 = (SW - total) / 2;
    *x = x0 + idx * (kw + GAP);
    *y = row_y(row); *w = kw; *h = KEY_H;
}

static const char *ROW1 = "qwertyuiop";
static const char *ROW2 = "asdfghjkl";
static const char *ROW3 = "zxcvbnm";

static void draw_key(int x, int y, int w, int h, const char *label, int hi, int accent) {
    unsigned bg = accent ? COL_ACCENT : (hi ? COL_KEY_HI : COL_KEY);
    wjz_ui_rrect_fill(x, y, w, h, 8, bg);
    int tw = wjz_ui_text_w(label, 1);
    wjz_ui_text(x + (w - tw) / 2, y + h / 2 - 8, label, 1, COL_TEXT, 0);
}

static void paint(void) {
    wjz_ui_fill(0, PANEL_Y, SW, PANEL_H, COL_PANEL);

    /* 候选栏 */
    wjz_ui_fill(0, PANEL_Y, SW, 44, COL_CAND);
    if (g_mode == MODE_PY) {
        int cx = 14;
        if (g_py_n) {
            wjz_ui_text(cx, PANEL_Y + 13, g_py, 1, COL_SUB, 0);
            cx += wjz_ui_text_w(g_py, 1) + 16;
        }
        for (int i = 0; i < g_cand_n; i++) {
            int cw = wjz_ui_text_w(g_cand[i], 2) + 24;
            wjz_ui_rrect_fill(cx, PANEL_Y + 7, cw, 30, 8, COL_KEY);
            wjz_ui_text(cx + 12, PANEL_Y + 13, g_cand[i], 2, COL_TEXT, 0);
            cx += cw + 8;
            if (cx > SW - 40) break;
        }
    } else {
        wjz_ui_text(14, PANEL_Y + 13, "English\0", 1, COL_SUB, 0);
    }

    for (int i = 0; ROW1[i]; i++) {
        int x, y, w, h; key_rect(0, i, 10, &x, &y, &w, &h);
        char kb[2] = { ROW1[i], 0 };
        draw_key(x, y, w, h, kb, g_hi_key == 100 + i, 0);
    }
    for (int i = 0; ROW2[i]; i++) {
        int x, y, w, h; key_rect(1, i, 9, &x, &y, &w, &h);
        char kb[2] = { ROW2[i], 0 };
        draw_key(x, y, w, h, kb, g_hi_key == 100 + i, 0);
    }
    /* 第三行：地球 + 字母 + 退格 */
    {
        int margin = 10, gw = 70, bw = 92;
        int avail = SW - margin * 2 - gw - bw - GAP * 8;
        int kw = avail / 7;
        int x = margin, y = row_y(2);
        wjz_ui_rrect_fill(x, y, gw, KEY_H, 8, COL_SPECIAL);
        wjz_ui_text(x + gw/2 - 16, y + KEY_H/2 - 8, "地球\0", 1, COL_TEXT, 0);
        x += gw + GAP;
        for (int i = 0; ROW3[i]; i++) {
            char kb[2] = { ROW3[i], 0 };
            draw_key(x, y, kw, KEY_H, kb, g_hi_key == 200 + i, 0);
            x += kw + GAP;
        }
        wjz_ui_rrect_fill(x, y, bw, KEY_H, 8, COL_SPECIAL);
        wjz_ui_text(x + bw/2 - 20, y + KEY_H/2 - 8, "退格\0", 1, COL_TEXT, 0);
    }
    /* 第四行：123 / 中英 / 空格 / 回车 */
    {
        int y = row_y(3);
        int l = 92, r = 100, gap = GAP;
        int sw = SW - 20 - l - l - r - gap * 3;   /* 空格键宽度：给 回车 留出屏内空间 */
        int x = 10;
        wjz_ui_rrect_fill(x, y, l, KEY_H, 8, COL_SPECIAL);
        wjz_ui_text(x + l/2 - 20, y + KEY_H/2 - 8, "123\0", 1, COL_TEXT, 0);
        x += l + gap;
        wjz_ui_rrect_fill(x, y, l, KEY_H, 8, COL_SPECIAL);
        const char *lab = (g_mode == MODE_PY) ? "中英\0" : "中英\0";
        int lw = wjz_ui_text_w(lab, 1);
        wjz_ui_text(x + (l - lw) / 2, y + KEY_H/2 - 8, lab, 1, COL_TEXT, 0);
        x += l + gap;
        wjz_ui_rrect_fill(x, y, sw, KEY_H, 8, COL_KEY);
        wjz_ui_text(x + sw/2 - 16, y + KEY_H/2 - 8, "空格\0", 1, COL_SUB, 0);
        x += sw + gap;
        wjz_ui_rrect_fill(x, y, r, KEY_H, 8, COL_ACCENT);
        wjz_ui_text(x + r/2 - 20, y + KEY_H/2 - 8, "回车\0", 1, COL_TEXT, 0);
    }

    /* 地球菜单 */
    if (g_menu_open) {
        int my = PANEL_Y - 96;
        wjz_ui_rrect_fill(SW - 260, my, 240, 88, 12, COL_CAND);
        wjz_ui_rrect_fill(SW - 248, my + 10, 216, 30, 8, COL_KEY);
        wjz_ui_text(SW - 232, my + 16, "拼音输入\0", 1, COL_TEXT, 0);
        wjz_ui_rrect_fill(SW - 248, my + 48, 216, 30, 8, COL_KEY);
        wjz_ui_text(SW - 232, my + 54, "English\0", 1, COL_TEXT, 0);
    }
}

static int hit(int x, int y, int rx, int ry, int rw, int rh) {
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void on_click(int x, int y) {
    /* 菜单优先 */
    if (g_menu_open) {
        int my = PANEL_Y - 96;
        if (hit(x, y, SW - 248, my + 10, 216, 30)) { g_mode = MODE_PY; g_menu_open = 0; }
        else if (hit(x, y, SW - 248, my + 48, 216, 30)) { g_mode = MODE_EN; g_menu_open = 0; }
        else g_menu_open = 0;
        return;
    }

    /* 候选栏点选 */
    if (g_mode == MODE_PY && y >= PANEL_Y && y < PANEL_Y + 44 && g_cand_n > 0) {
        int cx = 14;
        if (g_py_n) cx += wjz_ui_text_w(g_py, 1) + 16;
        for (int i = 0; i < g_cand_n; i++) {
            int cw = wjz_ui_text_w(g_cand[i], 2) + 24;
            if (hit(x, y, cx, PANEL_Y + 7, cw, 30)) {
                commit_text(g_cand[i]);
                g_py_n = 0; g_py[0] = 0; g_cand_n = 0;
                return;
            }
            cx += cw + 8;
            if (cx > SW - 40) break;
        }
    }

    /* 第三行特殊键：地球 / 退格 */
    {
        int margin = 10, gw = 70, bw = 92;
        int avail = SW - margin * 2 - gw - bw - GAP * 8;
        int kw = avail / 7;
        int ry = row_y(2);
        if (hit(x, y, margin, ry, gw, KEY_H)) { g_menu_open = 1; return; }
        int bx = margin + gw + GAP + 7 * (kw + GAP) - GAP;
        if (hit(x, y, bx, ry, bw, KEY_H)) {
            if (g_py_n > 0) { g_py_n--; g_py[g_py_n] = 0; rebuild_cands(); }
            else commit_ctrl(0x08);
            return;
        }
    }

    /* 第四行（注意：局部键位坐标用 bx/by，不能遮蔽 on_click 入参 x/y） */
    {
        int by = row_y(3);
        int l = 92, r = 100, gap = GAP;
        int sw = SW - 20 - l - l - r - gap * 3;   /* 空格键宽度：给 回车 留出屏内空间 */
        int bx = 10;
        if (hit(x, y, bx, by, l, KEY_H)) { return; }           /* 123：二期符号层 */
        bx += l + gap;
        if (hit(x, y, bx, by, l, KEY_H)) {
            g_mode = (g_mode == MODE_PY) ? MODE_EN : MODE_PY;
            return;
        }
        bx += l + gap;
        if (hit(x, y, bx, by, sw, KEY_H)) {                     /* 空格 */
            if (g_mode == MODE_EN) { commit_text(" "); return; }
            if (g_cand_n > 0) { commit_text(g_cand[0]); g_py_n = 0; g_py[0] = 0; g_cand_n = 0; }
            else commit_text(" ");
            return;
        }
        bx += sw + gap;
        if (hit(x, y, bx, by, r, KEY_H)) { commit_ctrl(0x0D); return; }
    }

    /* 字母键 */
    const char *rows[3] = { ROW1, ROW2, ROW3 };
    for (int r = 0; r < 3; r++) {
        const char *row = rows[r];
        int n = 0; while (row[n]) n++;
        for (int i = 0; row[i]; i++) {
            int rx, ry, rw, rh;
            if (r == 2) row3_rect(i, &rx, &ry, &rw, &rh);
            else key_rect(r, i, n, &rx, &ry, &rw, &rh);
            if (hit(x, y, rx, ry, rw, rh)) {
                if (g_mode == MODE_EN) {
                    char kb[2] = { row[i], 0 };
                    commit_text(kb);
                } else if (g_py_n < 31) {
                    g_py[g_py_n++] = row[i]; g_py[g_py_n] = 0;
                    rebuild_cands();
                }
                return;
            }
        }
    }
}

void wjz_app_keyboard_main(void) {
    wjz_gui_client_init(WJZ_GUI_APP_KBD);
    g_py_n = 0; g_py[0] = 0; g_cand_n = 0; g_menu_open = 0;

    /* 先把键盘面板画出第一帧，否则桌面合成器拿不到初始画面（要等第一次输入才会 paint） */
    paint();
    wjz_gui_client_flush();

    for (;;) {
        wjz_gui_event_t ev;
        if (wjz_user_wait_event(&ev) < 0) break;
        if (ev.type == WJZ_GUI_EV_MOUSE) {
            int left = (ev.buttons & 1) != 0;
            int prev = (ev.prev_buttons & 1) != 0;
            if (left && !prev) on_click(ev.x, ev.y);
        } else {
            if (ev.type == WJZ_GUI_EV_KEY) {
                if (ev.ch == 27) break;   /* Esc 关闭键盘叠加层 */
            }
        }
        paint();
        wjz_gui_client_flush();
    }
    wjz_user_exit(0);
}
