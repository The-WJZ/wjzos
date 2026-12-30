/*
 * shell.c — WJZOS 内核终端 (内建 shell)
 *
 * 在上下文切换就绪之前, 由内核态 shell 直接接管机器:
 * 打印提示符 → 读一行 (带行编辑) → 分词 → 分发到命令表。
 *
 * 所有输出走 console.c (屏幕 + 串口镜像), 所有输入走键盘事件队列。
 *
 * 用户可见的字符串统一用中文: console 在图形模式下按 UTF-8 解码,
 * 用 8x16 ASCII / 16x16 GB2312 字模逐字贴图 (见 console.c / font.c)。
 * 只有 VGA 文本模式 (没有帧缓冲时的后备) 显示不了汉字, 会退化成 '?'。
 * 命令名本身保持 ASCII —— 这个终端还没有输入法。
 *
 * shell 自己维护一份 cwd —— VFS 目前没有 per-process 工作目录。
 */

#include "WJZKernel.h"
#include "net.h"
#include "html.h"
#include "gui.h"
#include "pci.h"
#include "py.h"
#include <stdint.h>
#include <string.h>
#include <time.h>

#define LINE_MAX   256
#define ARGS_MAX   16
#define CWD_MAX    128

/* shell 级当前目录 (VFS 没有 per-process cwd) */
static char g_cwd[CWD_MAX] = "/";

/* 1 = shell 正卡在 read_line 里等输入 (界面层退出时可以安全补提示符) */
static volatile int s_shell_waiting;

/* 供标签栏保存/恢复每个终端的工作目录 */
void WJZKernel_shell_cwd_get(char *out, int n) {
    if (!out || n <= 0) return;
    strncpy(out, g_cwd, (size_t)n - 1);
    out[n - 1] = '\0';
}

void WJZKernel_shell_set_cwd(const char *p) {
    if (!p || p[0] != '/') return;
    strncpy(g_cwd, p, CWD_MAX - 1);
    g_cwd[CWD_MAX - 1] = '\0';
}

/* ── 路径工具 ─────────────────────────────────────────────────── */

/* 把绝对路径规范化: 去掉 "." 和 "..", 合并重复的 '/'。
 * 只处理绝对路径; 结果不会比输入长。 */
static void path_normalize(char *path) {
    if (!path || path[0] != '/') return;

    char segs[16][64];
    int  n = 0;

    const char *p = path;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;

        char seg[64];
        int  si = 0;
        while (*p && *p != '/' && si < 63) seg[si++] = *p++;
        seg[si] = '\0';

        if (strcmp(seg, ".") == 0) continue;
        if (strcmp(seg, "..") == 0) { if (n > 0) n--; continue; }
        if (n < 16) {
            strncpy(segs[n], seg, 63);
            segs[n][63] = '\0';
            n++;
        }
    }

    char *o = path;
    *o++ = '/';
    for (int i = 0; i < n; i++) {
        if (i) *o++ = '/';
        const char *s = segs[i];
        while (*s) *o++ = *s++;
    }
    *o = '\0';
}

/* 把用户输入的路径解析成绝对路径 (相对路径接在 cwd 后) */
static void resolve_path(const char *in, char *out, int outlen) {
    if (!in || !*in) {
        strncpy(out, g_cwd, (size_t)outlen - 1);
        out[outlen - 1] = '\0';
        return;
    }
    if (in[0] == '/') {
        strncpy(out, in, (size_t)outlen - 1);
        out[outlen - 1] = '\0';
        path_normalize(out);
        return;
    }

    int n = 0;
    const char *base = g_cwd;
    while (*base && n < outlen - 1) out[n++] = *base++;
    if (n > 0 && out[n - 1] != '/' && n < outlen - 1) out[n++] = '/';
    while (*in && n < outlen - 1) out[n++] = *in++;
    out[n] = '\0';
    path_normalize(out);
}

/* 找出某路径命中的挂载点的文件系统类型 (镜像 vfs.c find_mount 的
 * 最长前缀匹配规则, 仅供显示用)。 */
static const char *mount_fstype_for(const char *path) {
    const char *best = NULL;
    int best_len = 0;
    int n = WJZKernel_vfs_mount_count();

    for (int i = 0; i < n; i++) {
        const char *fs = NULL;
        const char *mp = NULL;
        if (WJZKernel_vfs_mount_info(i, &fs, &mp) != 0) continue;
        if (!fs || !mp) continue;
        int len = (int)strlen(mp);
        if (len > 0 && strncmp(path, mp, (size_t)len) == 0 && len > best_len) {
            best = fs;
            best_len = len;
        }
    }
    return best;
}

/* 主题相关的取色 (定义在文件末尾附近的 banner 之前) */
static int sh_bg(void);
static int sh_fg(int dark, int light);

/* ── 行编辑 ───────────────────────────────────────────────────── */

/* 读一行。Ctrl-C 返回 0 并丢弃, Ctrl-D 在空行上返回 0。
 * 退格用 console 的 \b (它会真正擦掉屏上的字符)。
 *
 * 缓冲区属于"当前标签": 每次取字符后都重新问标签栏要一次, 因为
 * 鼠标可能在等待输入时切到别的标签, 缓冲区和长度都跟着换了。 */
static int read_line(void) {
    char *buf  = WJZKernel_term_line();
    int  *plen = WJZKernel_term_len();
    *plen = 0;
    buf[0] = '\0';
    s_shell_waiting = 1;                 /* 界面层据此判断要不要补提示符 */

    for (;;) {
        /* 输入法提交的 UTF-8 字节优先, 排队吐完之后才读键盘 */
        int c = WJZKernel_ime_pending();
        if (!c) {
            c = (unsigned char)WJZKernel_console_getchar();
            c = WJZKernel_ime_feed(c);          /* 0 = 被输入法吃掉 */
        }

        buf  = WJZKernel_term_line();
        plen = WJZKernel_term_len();
        int len = *plen;

        if (!c) continue;

        if (c == '\n' || c == '\r') {
            WJZKernel_console_putc('\n');
            buf[len] = '\0';
            s_shell_waiting = 0;
            return 1;
        }
        if (c == '\b' || c == 127) {
            if (len > 0) {
                int width = 1;
                if ((unsigned char)buf[len - 1] >= 0x80) {
                    /* UTF-8: 先退掉所有续字节, 再退首字节; 汉字占两格 */
                    while (len > 0 && ((unsigned char)buf[len - 1] & 0xC0) == 0x80) len--;
                    if (len > 0) len--;
                    width = 2;
                } else {
                    len--;
                }
                *plen = len;
                buf[len] = '\0';
                while (width-- > 0) WJZKernel_console_putc('\b');
            }
            continue;
        }
        if (c == 3) {                          /* Ctrl-C */
            WJZKernel_console_puts("^C\n");
            buf[0] = '\0';
            *plen = 0;
            s_shell_waiting = 0;
            return 0;
        }
        if (c == 4) {                          /* Ctrl-D */
            if (len == 0) { s_shell_waiting = 0; return 0; }
            continue;
        }
        if (c == '\t') c = ' ';
        if ((unsigned char)c < 32) continue;   /* 其余控制字符丢弃 */
        if ((unsigned char)c >= 0x80) continue; /* 方向键等哨兵值 */

        if (len < LINE_MAX - 1) {
            buf[len++] = (char)c;
            buf[len] = '\0';
            *plen = len;
            WJZKernel_console_putc((char)c);
        }
    }
}

/* ── 分词 ─────────────────────────────────────────────────────── */

/* 分词结果写到独立静态缓冲, 避免就地改写命令行带来的指针别名问题。
 * 双引号包裹的内容算一个参数 (空格保留); 反斜杠转义下一个字符。
 * 引号/反斜杠本身不进参数。 */
static char g_tok[ARGS_MAX][LINE_MAX];

static int split_args(char *line, char **argv, int max) {
    int argc = 0;
    char *p = line;

    while (*p && argc < max) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;

        char *o = g_tok[argc];
        int in_quote = 0;
        while (*p) {
            if (*p == '"') { in_quote = !in_quote; p++; continue; }
            if (*p == '\\' && *(p + 1)) { p++; *o++ = *p++; continue; }
            if ((*p == ' ' || *p == '\t') && !in_quote) break;
            *o++ = *p++;
        }
        *o = '\0';
        argv[argc] = g_tok[argc];
        argc++;
    }
    return argc;
}

/* ═══════════════════════════════════════════════════════════════
 *  命令实现
 * ═══════════════════════════════════════════════════════════════ */

static void print_padded(const char *s, int width) {
    int len = (int)strlen(s);
    WJZKernel_console_puts(s);
    for (int i = len; i < width; i++) WJZKernel_console_putc(' ');
}

static void cmd_clear(int argc, char **argv) {
    (void)argc; (void)argv;
    WJZKernel_console_clear();
}

static void cmd_echo(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (i > 1) WJZKernel_console_putc(' ');
        WJZKernel_console_puts(argv[i]);
    }
    WJZKernel_console_putc('\n');
}

static void cmd_version(int argc, char **argv) {
    (void)argc; (void)argv;
    WJZKernel_console_puts("WJZOS " WJZ_VERSION " x86_64\n");
    WJZKernel_console_printf("内核编译于 %s %s\n", __DATE__, __TIME__);
    WJZKernel_console_printf("已运行 %u 秒\n",
                             (unsigned)WJZKernel_timer_monotonic_sec());
}

static void cmd_ptr(int argc, char **argv) {
    const char *keys[3] = { "touch_flip_y", "touch_flip_x", "touch_abs" };
    const char *names[3] = { "上下翻转", "左右翻转", "绝对坐标" };

    if (argc >= 2) {
        const char *a = argv[1];
        int i = -1;
        if (!strcmp(a, "y") || !strcmp(a, "up") || !strcmp(a, "ud")) i = 0;
        else if (!strcmp(a, "x") || !strcmp(a, "lr")) i = 1;
        else if (!strcmp(a, "abs")) i = 2;
        if (i >= 0) WJZKernel_settings_set(keys[i], -1);
    }

    WJZKernel_console_puts("触控 (已写回 settings.conf):\n");
    for (int i = 0; i < 3; i++)
        WJZKernel_console_printf("  %-8s %s\n", names[i],
            WJZKernel_settings_live(keys[i], i == 2) ? "开" : "关");
    WJZKernel_console_puts("用法: touch y|x|abs  (切换一项, 立即生效不用重启)\n");
}

static void cmd_mem(int argc, char **argv) {
    (void)argc; (void)argv;
    uint64_t total = WJZKernel_mm_total_pages();
    uint64_t free_ = WJZKernel_mm_free_pages_count();
    uint64_t used  = (total > free_) ? (total - free_) : 0;

    WJZKernel_console_printf("内存: 总 %llu KB, 已用 %llu KB, 空闲 %llu KB\n",
        (unsigned long long)(total * WJZKERNEL_PAGE_SIZE / 1024),
        (unsigned long long)(used  * WJZKERNEL_PAGE_SIZE / 1024),
        (unsigned long long)(free_ * WJZKERNEL_PAGE_SIZE / 1024));
    WJZKernel_console_printf("      %llu 页, 空闲 %llu 页 (%llu%%)\n",
        (unsigned long long)total, (unsigned long long)free_,
        (unsigned long long)(total ? free_ * 100 / total : 0));
}

static void cmd_uptime(int argc, char **argv) {
    (void)argc; (void)argv;
    uint64_t sec = WJZKernel_timer_monotonic_sec();
    uint64_t ms  = WJZKernel_timer_monotonic_ns() / 1000000ULL;
    WJZKernel_console_printf("已运行 %llu 天 %llu:%02llu:%02llu (%llu 毫秒)\n",
        (unsigned long long)(sec / 86400),
        (unsigned long long)((sec / 3600) % 24),
        (unsigned long long)((sec / 60) % 60),
        (unsigned long long)(sec % 60),
        (unsigned long long)ms);
}

/* 秒 → 年月日 (Howard Hinnant 的 civil_from_days) */
static void civil_from_days(int64_t z, int *oy, unsigned *om, unsigned *od) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint64_t doe = (uint64_t)(z - era * 146097);
    uint64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yy  = (int64_t)yoe + era * 400;
    uint64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    uint64_t mp = (5 * doy + 2) / 153;
    unsigned d = (unsigned)(doy - (153 * mp + 2) / 5 + 1);
    unsigned m = (unsigned)(mp < 10 ? mp + 3 : mp - 9);
    if (m <= 2) yy += 1;
    *oy = (int)yy;
    *om = m;
    *od = d;
}

static void cmd_date(int argc, char **argv) {
    (void)argc; (void)argv;
    struct timespec ts;
    memset(&ts, 0, sizeof(ts));
    WJZKernel_timer_realtime(&ts);

    if (ts.tv_sec == 0) {
        WJZKernel_console_puts("注意: 实时时钟未同步, 显示为 1970 年起点\n");
    }

    /* RTC 里存的是 UTC (虚拟机和多数主板都是), 设置里的「时区」决定加多少 */
    static const int OFF_H[5] = { -8, -4, 0, 4, 8 };
    int oi = WJZKernel_settings_live("utc_offset", 4);
    if (oi < 0 || oi > 4) oi = 4;
    int64_t secs = ts.tv_sec + (int64_t)OFF_H[oi] * 3600;

    static const char *wday[] = {"四","五","六","日","一","二","三"};

    int64_t days = secs / 86400;
    int64_t rem  = secs % 86400;
    if (rem < 0) { rem += 86400; days -= 1; }

    int y; unsigned m, d;
    civil_from_days(days, &y, &m, &d);

    WJZKernel_console_printf("%d年%u月%u日 %02llu:%02llu:%02llu 星期%s (UTC%s%d)\n",
        y, m, d,
        (unsigned long long)(rem / 3600),
        (unsigned long long)((rem / 60) % 60),
        (unsigned long long)(rem % 60),
        wday[(int)(((days % 7) + 7) % 7)],
        OFF_H[oi] >= 0 ? "+" : "", OFF_H[oi]);
}

static void cmd_pwd(int argc, char **argv) {
    (void)argc; (void)argv;
    WJZKernel_console_printf("%s\n", g_cwd);
}

static const char *state_name(WJZKernel_task_state_t s) {
    switch (s) {
    case WJZKERNEL_TASK_RUNNING: return "运行";
    case WJZKERNEL_TASK_READY:   return "就绪";
    case WJZKERNEL_TASK_BLOCKED: return "阻塞";
    case WJZKERNEL_TASK_ZOMBIE:  return "僵尸";
    case WJZKERNEL_TASK_DEAD:    return "结束";
    }
    return "???";
}

static uint64_t task_rss_kb(WJZKernel_task_t *t) {
    if (t->vm_rss_kb > 0) return t->vm_rss_kb;
    uint64_t bytes = t->stack_size;
    if (t->brk > t->heap_base) bytes += t->brk - t->heap_base;
    return bytes / 1024;
}

static void cmd_ps(int argc, char **argv) {
    (void)argc; (void)argv;
    int n = WJZKernel_task_count();
    if (n <= 0) {
        WJZKernel_console_puts("没有任务\n");
        return;
    }

    WJZKernel_console_puts("  PID   PPID  状态   RSS KB  CPU毫秒   名称\n");
    for (int i = 0; i < n; i++) {
        WJZKernel_task_t *t = WJZKernel_task_at(i);
        if (!t) continue;
        WJZKernel_console_printf("%5u %5u  %-4s %7u %9u  %s\n",
            (unsigned)t->pid, (unsigned)t->ppid,
            state_name(t->state),
            (unsigned)task_rss_kb(t),
            (unsigned)(t->cpu_time_ns / 1000000ULL),
            t->name[0] ? t->name : "(未命名)");
    }
}

/* top: 一次性汇总（内存 + 任务快照），不做阻塞刷新循环 */
static void cmd_top(int argc, char **argv) {
    (void)argc; (void)argv;
    WJZKernel_console_puts("===== 内存 =====\n");
    cmd_mem(0, NULL);
    WJZKernel_console_puts("===== 任务 =====\n");
    cmd_ps(0, NULL);
}

static void cmd_ls(int argc, char **argv) {
    char path[CWD_MAX * 2];
    resolve_path(argc > 1 ? argv[1] : NULL, path, sizeof(path));

    if (!WJZKernel_vfs_is_dir(path)) {
        WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
        if (fd >= 0) {
            WJZKernel_vfs_close(fd);
            WJZKernel_console_printf("ls: %s 是文件, 不是目录\n", path);
        } else {
            WJZKernel_console_printf("ls: 无法访问 %s: 没有那个文件或目录\n", path);
        }
        return;
    }

    char name[256];
    int  is_dir = 0;
    int  shown = 0;

    for (int i = 0; ; i++) {
        if (WJZKernel_vfs_listdir(path, i, name, sizeof(name), &is_dir) != 0)
            break;
        /* 登记可点击条目: 目录可点, 普通文件只登记不响应 (防误 cd) */
        WJZKernel_click_record_entry(name, is_dir);
        if (is_dir) {
            WJZKernel_console_set_color(sh_fg(COL_LIGHTBLUE, COL_BLUE), sh_bg());
            WJZKernel_console_printf("%s/\n", name);
            WJZKernel_console_set_color(sh_fg(COL_LIGHTGRAY, COL_BLACK), sh_bg());
        } else {
            WJZKernel_console_printf("%s\n", name);
        }
        shown++;
    }

    /* 列当前目录时补一个可点的 `..` 返回上级 (listdir 本身不返回 . / ..) */
    if (argc <= 1 && strcmp(g_cwd, "/") != 0) {
        WJZKernel_click_record_entry("..", 1);
        WJZKernel_console_set_color(sh_fg(COL_LIGHTBLUE, COL_BLUE), sh_bg());
        WJZKernel_console_printf("../\n");
        WJZKernel_console_set_color(sh_fg(COL_LIGHTGRAY, COL_BLACK), sh_bg());
    }

    if (shown == 0) {
        const char *fs = mount_fstype_for(path);
        if (fs && strcmp(fs, "ramfs") != 0 && strcmp(fs, "tmpfs") != 0) {
            WJZKernel_console_printf("ls: %s 尚不支持列目录\n", fs);
        } else {
            WJZKernel_console_printf("%s: 空目录\n", path);
        }
    }
}

static void cmd_cat(int argc, char **argv) {
    if (argc < 2) {
        WJZKernel_console_puts("用法: cat <文件>\n");
        return;
    }
    char path[CWD_MAX * 2];
    resolve_path(argv[1], path, sizeof(path));

    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) {
        WJZKernel_console_printf("cat: 无法打开 %s\n", path);
        return;
    }

    char buf[128];
    uint64_t t0 = WJZKernel_timer_monotonic_ns();
    int lines = 0, bytes = 0;

    for (;;) {
        WJZKernel_ssize_t n = WJZKernel_vfs_read(fd, buf, sizeof(buf));
        if (n <= 0) break;
        bytes += (int)n;
        for (WJZKernel_ssize_t i = 0; i < n; i++) {
            unsigned char c = (unsigned char)buf[i];
            /* 文本直接回显, 其余字节转义成 \xNN */
            if (c == '\n' || c == '\t' || (c >= 32 && c < 127)) {
                WJZKernel_console_putc((char)c);
            } else {
                WJZKernel_console_printf("\\x%x", (unsigned)c);
            }
            if (c == '\n') lines++;
        }
    }
    WJZKernel_vfs_close(fd);

    /* 长文件报一下耗时: 屏幕滚动/重绘的开销全在这条路径上, 一句话就能
     * 看出性能有没有退化 (短文件就不啰嗦了) */
    if (lines >= 50) {
        uint64_t ms = (WJZKernel_timer_monotonic_ns() - t0) / 1000000ull;
        WJZKernel_console_printf("(%d 行 / %d 字节, 输出耗时 %d 毫秒)\n",
                                 lines, bytes, (int)ms);
    }
}

/* 切到目录: 0 成功, -1 不存在或不是目录。供 cd 命令与终端点击目录共用。 */
static int cd_to(const char *target) {
    char path[CWD_MAX * 2];
    resolve_path(target, path, sizeof(path));

    if (!WJZKernel_vfs_is_dir(path)) return -1;

    strncpy(g_cwd, path, CWD_MAX - 1);
    g_cwd[CWD_MAX - 1] = '\0';
    /* 同步给当前任务，run 创建的子任务会继承这个 cwd */
    WJZKernel_task_t *cur = WJZKernel_task_current();
    if (cur) {
        strncpy(cur->cwd, g_cwd, sizeof(cur->cwd) - 1);
        cur->cwd[sizeof(cur->cwd) - 1] = '\0';
    }
    return 0;
}

static void cmd_cd(int argc, char **argv) {
    const char *target = (argc > 1) ? argv[1] : "/";
    if (cd_to(target) != 0)
        WJZKernel_console_printf("cd: 没有这个目录: %s\n", target);
}

static void cmd_mkdir(int argc, char **argv) {
    if (argc < 2) {
        WJZKernel_console_puts("用法: mkdir <目录>\n");
        return;
    }
    char path[CWD_MAX * 2];
    resolve_path(argv[1], path, sizeof(path));
    int r = WJZKernel_vfs_mkdir(path, 0755);
    if (r != 0) WJZKernel_console_printf("mkdir: 失败 (%d)\n", r);
}

static void cmd_rm(int argc, char **argv) {
    if (argc < 2) {
        WJZKernel_console_puts("用法: rm <文件>\n");
        return;
    }
    char path[CWD_MAX * 2];
    resolve_path(argv[1], path, sizeof(path));
    int r = WJZKernel_vfs_unlink(path);
    if (r != 0) WJZKernel_console_printf("rm: 失败 (%d)\n", r);
}

static void cmd_touch(int argc, char **argv) {
    if (argc < 2) {
        WJZKernel_console_puts("用法: touch <文件>\n");
        return;
    }
    char path[CWD_MAX * 2];
    resolve_path(argv[1], path, sizeof(path));
    /* 0x100 = O_CREAT, 与 vfs.c 的 ramfs_open 约定一致 */
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0x100, 0644);
    if (fd < 0) {
        WJZKernel_console_printf("touch: 无法创建 %s\n", path);
        return;
    }
    WJZKernel_vfs_close(fd);
}

/* ── 写文件: ramfs 走 VFS 写, /mnt 走 ext2 整文件写 ─────────────── */

#define EDIT_MAX 24576
static char g_edit_buf[EDIT_MAX];

static int shell_write_file(const char *path, const void *data, uint32_t len,
                            uint16_t mode) {
    if (strncmp(path, "/mnt/", 5) == 0) {
        if (!WJZKernel_ext2_ready()) return -1;
        WJZKernel_ext2_unlink(path);   /* create 不允许重名, 覆盖前先删 */
        int ino = WJZKernel_ext2_create(path, data, len, mode);
        return ino > 0 ? 0 : -1;
    }

    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0x100 | 0x200, 0644);
    if (fd < 0) return -1;
    const char *p = (const char *)data;
    uint32_t left = len;
    while (left > 0) {
        WJZKernel_ssize_t n = WJZKernel_vfs_write(fd, p, left);
        if (n <= 0) {
            WJZKernel_vfs_close(fd);
            return -1;
        }
        p += n;
        left -= (uint32_t)n;
    }
    WJZKernel_vfs_close(fd);
    return 0;
}

static void cmd_write(int argc, char **argv) {
    if (argc < 2) {
        WJZKernel_console_puts("用法: write <文件> [文字...]  (覆盖写入, 自动补换行; 多行用 edit)\n");
        return;
    }
    char path[CWD_MAX * 2];
    resolve_path(argv[1], path, sizeof(path));

    static char buf[1024];
    int n = 0;
    for (int i = 2; i < argc; i++) {
        const char *p = argv[i];
        if (i > 2) {
            if (n >= (int)sizeof(buf) - 2) break;
            buf[n++] = ' ';
        }
        while (*p && n < (int)sizeof(buf) - 2) buf[n++] = *p++;
    }
    if (argc > 2) buf[n++] = '\n';
    buf[n] = '\0';

    if (shell_write_file(path, buf, (uint32_t)n, 0x81A4) != 0) {
        WJZKernel_console_printf("write: 写入失败 %s\n", path);
        return;
    }
    WJZKernel_console_printf("已写入 %s (%d 字节)\n", path, n);
}

static void cmd_edit(int argc, char **argv) {
    if (argc < 2) {
        WJZKernel_console_puts("用法: edit <文件>  (逐行输入, 单独一行 . 保存退出, Ctrl-C 取消)\n");
        return;
    }
    char path[CWD_MAX * 2];
    resolve_path(argv[1], path, sizeof(path));

    WJZKernel_console_printf("编辑 %s: 逐行输入, 单独一行 . 保存退出, Ctrl-C 取消\n", path);
    int used = 0, lines = 0, hit_limit = 0;
    for (;;) {
        WJZKernel_console_printf("%d> ", lines + 1);
        if (!read_line()) {
            WJZKernel_console_puts("已取消, 未修改文件\n");
            return;
        }
        char *line = WJZKernel_term_line();
        int len = *WJZKernel_term_len();
        if (len == 1 && line[0] == '.') break;
        if (used + len + 1 > EDIT_MAX) {
            hit_limit = 1;
            break;
        }
        memcpy(g_edit_buf + used, line, (size_t)len);
        used += len;
        g_edit_buf[used++] = '\n';
        lines++;
    }
    g_edit_buf[used] = '\0';
    if (shell_write_file(path, g_edit_buf, (uint32_t)used, 0x81A4) != 0) {
        WJZKernel_console_printf("edit: 写入失败 %s\n", path);
        return;
    }
    WJZKernel_console_printf("已写入 %s (%d 字节, %d 行)\n", path, used, lines);
    if (hit_limit)
        WJZKernel_console_printf("已达到 %d 字节上限, 后面的行没有保存\n", EDIT_MAX);
}

static void cmd_user(int argc, char **argv) {
    (void)argc; (void)argv;
    WJZKernel_user_demo();
}

static void cmd_browser(int argc, char **argv) {
    int rc = wjz_gui_run_standalone_pkg(5, "browser", argc > 1 ? argv[1] : NULL);
    if (rc == -2)
        WJZKernel_console_puts("浏览器未安装，请先在应用商店下载（browser 命令）\n");
    else if (rc != 0)
        WJZKernel_console_puts("浏览器进程启动失败\n");
}

static void cmd_settings(int argc, char **argv) {
    (void)argc; (void)argv;
    if (wjz_gui_run_standalone(4, "/pkg/ui/settings.elf", NULL) != 0)
        WJZKernel_console_puts("设置进程启动失败（/pkg/ui/settings.elf 不存在）\n");
}

static void cmd_register(int argc, char **argv) {
    (void)argc; (void)argv;
    WJZKernel_account_register();
}

static void cmd_update(int argc, char **argv) {
    /* update -d / update download: 查完直接下到 /mnt 并校验 */
    if (argc > 1 && (strcmp(argv[1], "-d") == 0 ||
                     strcmp(argv[1], "download") == 0)) {
        WJZKernel_account_update_download();
        return;
    }
    /* update -i / update install: 写进非当前 A/B 槽, 重启生效 */
    if (argc > 1 && (strcmp(argv[1], "-i") == 0 ||
                     strcmp(argv[1], "install") == 0)) {
        char err[128] = "";
        WJZKernel_console_puts("\n  安装更新到本机 A/B 槽...\n");
        int rc = WJZKernel_account_install_update(err, (int)sizeof(err), 0);
        if (rc != 0)
            WJZKernel_console_printf("  安装失败: %s\n", err[0] ? err : "未知错误");
        return;
    }
    WJZKernel_account_update();
}

static void cmd_account(int argc, char **argv) {
    if (argc >= 3 && strcmp(argv[1], "server") == 0) {
        WJZKernel_account_set_endpoint(argv[2]);
        WJZKernel_console_printf("上报地址已设为 %s (已写 /etc/account.conf)\n", argv[2]);
        return;
    }
    if (argc >= 2 && strcmp(argv[1], "help") == 0) {
        WJZKernel_console_puts("account          查看设备 ID / 注册状态 / 开机次数\n");
        WJZKernel_console_puts("account server X 把上报地址改成 X (ip:port 或完整 URL)\n");
        return;
    }
    WJZKernel_account_info();
}

/* ── run: 装载并运行一个用户态 ELF ────────────────────────────────
 * 文件系统里放着的 ELF (initrd 解出来的 /bin/xxx, 或 net get 下来的)
 * 直接跑起来: task_create 会建地址空间 + 逐页装载 + 伪造环 3 中断帧,
 * sched_add 把它排进就绪队列, etc. 之后再等它退出。
 */
static void cmd_run(int argc, char **argv) {
    if (argc < 2) {
        WJZKernel_console_puts("用法: run <ELF 路径>\n");
        return;
    }

    char path[CWD_MAX * 2];
    resolve_path(argv[1], path, sizeof(path));

    WJZKernel_console_printf("装载 %s ...\n", path);

    /* 把 ELF 名之后的其余参数原样转发给被加载程序 (与 cmd_python 一致)。
     * 没有这段, `run /bin/7zz a t.7z tsrc` 只会把程序名传给 7zz, 子命令丢失。 */
    char *cargv[16];
    int cn = 0;
    cargv[cn++] = path;
    for (int i = 2; i < argc && cn < 15; i++) cargv[cn++] = argv[i];
    cargv[cn] = NULL;

    WJZKernel_task_t *task = WJZKernel_task_create(path, cargv, NULL);
    if (!task) {
        WJZKernel_console_puts("创建任务失败 (原因见上面的 [ELF] 提示)\n");
        return;
    }

    WJZKernel_console_printf("任务 pid %d 就绪, 开始执行\n", (int)task->pid);
    WJZKernel_sched_add(task);

    /* 阻塞自己, 等它 (以及它的子进程) 全部结束 */
    WJZKernel_task_wait_all();

    WJZKernel_console_puts("[run] 进程已退出\n");
}

/* QuickJS 单线程脚本引擎（不是 Node.js）: /bin/quickjs [脚本.js| -e 表达式] */
static void cmd_quickjs(int argc, char **argv) {
    uint64_t sz = 0; int pdir = 0, pmode = 0;
    if (WJZKernel_vfs_path_info("/bin/quickjs", &sz, &pdir, &pmode) != 0) {
        WJZKernel_console_puts("quickjs 未安装: 找不到 /bin/quickjs\n");
        return;
    }
    char *cargv[32];
    int cn = 0;
    static char script[512];
    cargv[cn++] = "/bin/quickjs";
    if (argc >= 2 && argv[1][0] != '-') {
        resolve_path(argv[1], script, sizeof(script));
        cargv[cn++] = script;
        for (int i = 2; i < argc && cn < 31; i++) cargv[cn++] = argv[i];
    } else {
        for (int i = 1; i < argc && cn < 31; i++) cargv[cn++] = argv[i];
    }
    cargv[cn] = NULL;
    WJZKernel_task_t *task = WJZKernel_task_create("/bin/quickjs", cargv, NULL);
    if (!task) {
        WJZKernel_console_puts("quickjs 进程启动失败 (ELF 装载失败, 见上面的 [ELF] 提示)\n");
        return;
    }
    WJZKernel_sched_add(task);
    WJZKernel_task_wait_all();
}

/* ── 网络诊断 ────────────────────────────────────────────────── */

static void cmd_net(int argc, char **argv) {
    /* probe 必须在"网卡不可用"的早退之前: 它的用处正是诊断没驱动的网卡 */
    if (argc >= 2 && strcmp(argv[1], "probe") == 0) {
        WJZKernel_console_puts("识别 Marvell Yukon-2 网卡 (只读, 不做 DMA)...\n");
        int rc = WJZKernel_mv_identify();
        if (rc != 0) {
            WJZKernel_console_printf("识别失败 (rc=%d)\n", rc);
            WJZKernel_console_puts("  -1 没找到该型号  -2 BAR 不是 MMIO  -3 芯片不响应\n");
            WJZKernel_console_puts("先跑 `lspci` 确认网卡在不在、vendor:device 是多少。\n");
            return;
        }
        const uint8_t *mac = WJZKernel_mv_mac();
        WJZKernel_console_printf("型号      %s\n", WJZKernel_mv_name());
        WJZKernel_console_printf("芯片 ID   0x%02x\n", WJZKernel_mv_chip_id());
        WJZKernel_console_printf("MAC       %02x:%02x:%02x:%02x:%02x:%02x\n",
                                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        WJZKernel_console_printf("链路      %s\n",
                                 WJZKernel_mv_link() ? "已连接" : "未连接");
        WJZKernel_console_printf("速率      %d Mbps, %s双工\n",
                                 WJZKernel_mv_speed(),
                                 WJZKernel_mv_duplex() == 2 ? "全" :
                                 WJZKernel_mv_duplex() == 1 ? "半" : "未知");
        WJZKernel_console_puts("注意: 该型号目前只做到识别, 收发包驱动还没写。\n");
        return;
    }

    if (argc >= 2 && strcmp(argv[1], "up") == 0) {
        WJZKernel_console_puts("Marvell Yukon-2: 上电 + 自协商 + 描述符环\n");
        int rc = WJZKernel_mv_start();
        if (rc != 0) {
            if (rc > -100) {
                WJZKernel_console_printf("PHY 阶段失败于第 %d 步 (rc=%d)\n", -rc, rc);
                if (rc == -6) WJZKernel_console_puts("  -> 没有链路: 网线/交换机这一侧没通\n");
            } else {
                WJZKernel_console_printf("描述符环初始化失败 (rc=%d), -101 内存不足 / -102 描述符环分配失败\n", rc + 100);
            }
            return;
        }
        const uint8_t *m = WJZKernel_mv_mac();
        WJZKernel_console_printf("链路: %d Mbps %s双工, MAC %02x:%02x:%02x:%02x:%02x:%02x\n",
                                 WJZKernel_mv_speed(),
                                 WJZKernel_mv_duplex() == 2 ? "全" : "半",
                                 m[0], m[1], m[2], m[3], m[4], m[5]);

        if (WJZKernel_nic_use_marvell() != 0) {
            WJZKernel_console_puts("把网卡交给协议栈失败\n");
            return;
        }
        WJZKernel_net_nic_attached();
        WJZKernel_console_puts("网卡已接管, 正在 DHCP...\n");
        if (WJZKernel_dhcp_run(6000) == 0) {
            char b[20];
            WJZKernel_net_ip_to_str(WJZKernel_net_my_ip(), b, sizeof(b));
            WJZKernel_console_printf("拿到地址 %s\n", b);
            WJZKernel_console_puts("现在可以试: net info / net test / browser http://example.com/\n");
        } else {
            WJZKernel_console_puts("DHCP 没回应 (网卡通了但没要到地址)\n");
        }
        return;
    }

    if (!WJZKernel_net_ready()) {
        WJZKernel_console_puts("网卡不可用: ");
        WJZKernel_console_puts(WJZKernel_nic_diag());
        WJZKernel_console_puts("\n");
        WJZKernel_console_puts("排查: 虚拟机加 -device e1000; 真机看上面打印的 vendor:device。\n");
        return;
    }

    if (argc < 2 || strcmp(argv[1], "info") == 0) {
        WJZKernel_console_printf("网卡      %s\n", WJZKernel_nic_name());
        WJZKernel_console_printf("MAC       %s\n", WJZKernel_net_mac_str());
        WJZKernel_console_printf("链路      网线%s\n",
                                 WJZKernel_nic_link_up() ? "已连接" : "未连接/未检测到");
        WJZKernel_console_printf("IP        %s\n", WJZKernel_net_ip_str());
        char b1[16], b2[16], b3[16];
        WJZKernel_net_ip_to_str(WJZKernel_net_mask(), b1, sizeof(b1));
        WJZKernel_net_ip_to_str(WJZKernel_net_gateway(), b2, sizeof(b2));
        WJZKernel_net_ip_to_str(WJZKernel_net_dns(), b3, sizeof(b3));
        WJZKernel_console_printf("子网掩码  %s\n", b1);
        WJZKernel_console_printf("网关      %s\n", b2);
        WJZKernel_console_printf("DNS       %s\n", b3);
        WJZKernel_console_printf("地址来源  %s\n",
                                 WJZKernel_net_is_dhcp() ? "DHCP" : "静态回退 (QEMU 用户态网络)");
        return;
    }

    if (strcmp(argv[1], "dhcp") == 0) {
        char b[16];
        WJZKernel_console_puts("正在通过 DHCP 获取地址...\n");
        if (WJZKernel_dhcp_run(6000) == 0) {
            WJZKernel_net_ip_to_str(WJZKernel_net_my_ip(), b, sizeof(b));
            WJZKernel_console_printf("拿到地址 %s\n", b);
            WJZKernel_net_ip_to_str(WJZKernel_net_gateway(), b, sizeof(b));
            WJZKernel_console_printf("网关 %s\n", b);
        } else {
            WJZKernel_console_puts("DHCP 没有回应 (检查网线/交换机/是否 VLAN)\n");
        }
        return;
    }

    if (strcmp(argv[1], "ping") == 0) {
        if (argc < 3) {
            WJZKernel_console_puts("用法: net ping <IP>\n");
            return;
        }
        uint32_t ip;
        if (WJZKernel_net_resolve(argv[2], &ip, 4000) != 0) {
            WJZKernel_console_puts("解析失败\n");
            return;
        }
        int rtt = 0;
        WJZKernel_console_puts("正在 ping...\n");
        if (WJZKernel_net_ping(ip, 3000, &rtt) == 0)
            WJZKernel_console_printf("来自 %s 的回复: 时间=%d 毫秒\n",
                                     argv[2], rtt);
        else
            WJZKernel_console_puts("没有回应\n");
        return;
    }

    if (strcmp(argv[1], "dns") == 0) {
        if (argc < 3) {
            WJZKernel_console_puts("用法: net dns <域名>\n");
            return;
        }
        uint32_t ip;
        int t0 = (int)(WJZKernel_timer_monotonic_ns() / 1000000ull);
        if (WJZKernel_net_resolve(argv[2], &ip, 5000) != 0) {
            WJZKernel_console_puts("解析失败\n");
            return;
        }
        int t1 = (int)(WJZKernel_timer_monotonic_ns() / 1000000ull);
        char buf[16];
        WJZKernel_net_ip_to_str(ip, buf, sizeof(buf));
        WJZKernel_console_printf("%s -> %s (%d 毫秒)\n", argv[2], buf, t1 - t0);
        return;
    }

    if (strcmp(argv[1], "test") == 0) {
        /* 一条命令跑完整链路: 网关 ping -> DNS -> 取 example.com */
        int rtt = 0;
        char gws[16];
        WJZKernel_net_ip_to_str(WJZKernel_net_gateway(), gws, sizeof(gws));
        WJZKernel_console_printf("[1/3] ping 网关 %s ... ", gws);
        if (WJZKernel_net_ping(WJZKernel_net_gateway(), 3000, &rtt) == 0)
            WJZKernel_console_printf("通, %d 毫秒\n", rtt);
        else
            WJZKernel_console_puts("不通\n");

        uint32_t ip = 0;
        WJZKernel_console_puts("[2/3] DNS example.com ... ");
        if (WJZKernel_net_resolve("example.com", &ip, 5000) == 0) {
            char b[16];
            WJZKernel_net_ip_to_str(ip, b, sizeof(b));
            WJZKernel_console_printf("%s\n", b);
        } else {
            WJZKernel_console_puts("失败\n");
        }

        static char page[256 * 1024];
        static char arena[128 * 1024];
        static WJZKernel_html_block_t blocks[256];
        static WJZKernel_html_link_t  links[WJZKERNEL_HTML_MAX_LINKS];
        static char hrefs[4096];
        static int nlinks;
        char err[96];
        int len = 0;
        WJZKernel_console_puts("[3/3] GET http://example.com/ ...\n");
        int rc = WJZKernel_http_get("http://example.com/", page,
                                    (int)sizeof(page), &len, err, (int)sizeof(err));
        if (rc != 0) {
            WJZKernel_console_printf("失败: %s\n", err);
            return;
        }
        WJZKernel_console_printf("HTTP %d, %d 字节\n",
                                 WJZKernel_http_last_status(), len);
        char title[96];
        int nb = WJZKernel_html_parse(page, len, title, (int)sizeof(title),
                                      blocks, 256, arena, (int)sizeof(arena),
                                      links, WJZKERNEL_HTML_MAX_LINKS, &nlinks,
                                      hrefs, (int)sizeof(hrefs));
        WJZKernel_console_printf("标题: %s (%d 块)\n", title, nb);
        for (int i = 0; i < nb && i < 6; i++) {
            for (int k = 0; k < (int)blocks[i].len; k++)
                WJZKernel_console_putc(blocks[i].text[k]);
            WJZKernel_console_putc('\n');
        }
        WJZKernel_console_puts("网络全链路 OK\n");
        return;
    }

    if (strcmp(argv[1], "get") == 0) {
        if (argc < 3) {
            WJZKernel_console_puts("用法: net get <网址> [保存路径]\n");
            WJZKernel_console_puts("  只给网址      把网页正文打印到终端\n");
            WJZKernel_console_puts("  再给保存路径  把原始响应体存成文件\n");
            return;
        }
        static char page[256 * 1024];
        static char arena[128 * 1024];
        static WJZKernel_html_block_t blocks[256];
        static WJZKernel_html_link_t  links[WJZKERNEL_HTML_MAX_LINKS];
        static char hrefs[4096];
        static int nlinks;

        char err[96];
        int len = 0;
        int t0 = (int)(WJZKernel_timer_monotonic_ns() / 1000000ull);
        WJZKernel_console_printf("正在取 %s ...\n", argv[2]);
        int rc = WJZKernel_http_get(argv[2], page, (int)sizeof(page), &len,
                                    err, (int)sizeof(err));
        if (rc != 0) {
            WJZKernel_console_printf("失败: %s\n", err);
            return;
        }
        int t1 = (int)(WJZKernel_timer_monotonic_ns() / 1000000ull);
        WJZKernel_console_printf("HTTP %d, %d 字节, %d 毫秒\n",
                                 WJZKernel_http_last_status(), len, t1 - t0);

        /* 给了保存路径就落盘 (原始响应体, 不做 HTML 转文本)。
         * 这样 net get 下来的 ELF/脚本可以直接 `run` / `python`。 */
        if (argc >= 4) {
            char path[CWD_MAX * 2];
            resolve_path(argv[3], path, sizeof(path));

            WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0x100, 0644);
            if (fd < 0) {
                WJZKernel_console_printf("无法创建 %s (磁盘/内存不足?)\n", path);
                return;
            }

            int written = 0;
            if (len > 0) {
                WJZKernel_ssize_t n = WJZKernel_vfs_write(fd, page,
                                                          (WJZKernel_size_t)len);
                if (n < 0) WJZKernel_console_puts("写文件失败 (内存不足?)\n");
                else       written = (int)n;
            }
            WJZKernel_vfs_close(fd);

            WJZKernel_console_printf("已保存 %s (%d 字节)\n", path, written);
            return;
        }

        char title[96];
        int nb = WJZKernel_html_parse(page, len, title, (int)sizeof(title),
                                      blocks, 256, arena, (int)sizeof(arena),
                                      links, WJZKERNEL_HTML_MAX_LINKS, &nlinks,
                                      hrefs, (int)sizeof(hrefs));
        if (title[0]) WJZKernel_console_printf("标题: %s\n", title);
        int printed = 0;
        for (int i = 0; i < nb && printed < 4000; i++) {
            for (int k = 0; k < (int)blocks[i].len && printed < 4000; k++) {
                WJZKernel_console_putc(blocks[i].text[k]);
                printed++;
            }
            WJZKernel_console_putc('\n');
            printed++;
        }
        return;
    }

    WJZKernel_console_puts("用法: net [info|dhcp|probe|ping <IP>|dns <域名>|get <网址> [文件]|test]\n");
}

/* ── lspci: 列出 PCI 设备 (排障: 看网卡到底在不在、型号是什么) ── */

static int lspci_cb(WJZKernel_pci_dev_t *d, void *ctx) {
    (void)ctx;
    static const char hex[] = "0123456789abcdef";
    char id[10];
    id[0] = hex[(d->vendor >> 12) & 15];
    id[1] = hex[(d->vendor >> 8) & 15];
    id[2] = hex[(d->vendor >> 4) & 15];
    id[3] = hex[d->vendor & 15];
    id[4] = ':';
    id[5] = hex[(d->device >> 12) & 15];
    id[6] = hex[(d->device >> 8) & 15];
    id[7] = hex[(d->device >> 4) & 15];
    id[8] = hex[d->device & 15];
    id[9] = 0;

    WJZKernel_console_printf("%02x:%02x.%x  %s  class %02x:%02x  irq %d  bar %x/%x/%x\n",
                             d->bus, d->dev, d->func, id,
                             d->class_code, d->subclass, d->irq,
                             (unsigned)d->bar[0], (unsigned)d->bar[1],
                             (unsigned)d->bar[2]);
    return 0;
}

static void cmd_lspci(int argc, char **argv) {
    (void)argc; (void)argv;
    WJZKernel_console_puts("bus:dev.fn  vendor:device  class\n");
    WJZKernel_pci_scan(lspci_cb, NULL);
}

static void cmd_mount(int argc, char **argv) {
    /* mount <文件系统> <挂载点> —— 真的挂; 不带参数则列挂载表 */
    if (argc >= 3) {
        int rc = WJZKernel_vfs_mount(argv[1], argv[2], NULL);
        if (rc == 0)
            WJZKernel_console_printf("已挂载 %s 到 %s\n", argv[1], argv[2]);
        else
            WJZKernel_console_printf("挂载失败: %s 到 %s (未知文件系统或设备没就绪)\n",
                                     argv[1], argv[2]);
        return;
    }

    int n = WJZKernel_vfs_mount_count();
    if (n <= 0) {
        WJZKernel_console_puts("没有挂载点\n");
        return;
    }
    for (int i = 0; i < n; i++) {
        const char *fstype = NULL;
        const char *mp = NULL;
        if (WJZKernel_vfs_mount_info(i, &fstype, &mp) != 0) continue;
        WJZKernel_console_printf("%-8s 挂载于 %s\n",
            fstype ? fstype : "?", mp ? mp : "?");
    }
}

/* 块设备状态: 有没有 virtio-blk, 容量多大, I/O 有没有出错 */
static void cmd_blk(int argc, char **argv) {
    (void)argc; (void)argv;
    int n = WJZKernel_blk_count();
    if (n <= 0 || !WJZKernel_blk_present()) {
        WJZKernel_console_puts("没有块设备 (QEMU 启动时没加 -drive if=virtio)\n");
        return;
    }
    int boot_dev = WJZKernel_blk_boot_dev();
    int data_dev = WJZKernel_blk_data_dev();
    for (int i = 0; i < n; i++) {
        uint64_t cap = WJZKernel_blk_dev_capacity(i);   /* 单位 512B 扇区 */
        const char *role = "";
        if (i == boot_dev && i == data_dev) role = " [启动盘 + 数据盘]";
        else if (i == boot_dev) role = " [启动盘]";
        else if (i == data_dev) role = " [ext2 数据盘]";
        WJZKernel_console_printf("设备 %d: virtio-blk  容量: %lu 扇区 (%lu KB)%s\n",
                                 i, (unsigned long)cap, (unsigned long)(cap / 2), role);
    }
    WJZKernel_console_printf("ext2: %s\n",
                             WJZKernel_ext2_ready() ? "已识别" : "未识别");
    WJZKernel_console_printf("I/O 错误计数: %lu\n",
                             (unsigned long)WJZKernel_blk_io_errors());
}

static void cmd_sleep(int argc, char **argv) {
    if (argc < 2) {
        WJZKernel_console_puts("用法: sleep <毫秒>\n");
        return;
    }
    unsigned long ms = 0;
    for (const char *p = argv[1]; *p >= '0' && *p <= '9'; p++)
        ms = ms * 10 + (unsigned long)(*p - '0');
    if (ms > 60000) ms = 60000;              /* 上限 1 分钟 */
    WJZKernel_timer_sleep_ms(ms);
}

/* ── pkg: 本地包管理器 ────────────────────────────────────────────
 *
 * 仓库在 /pkg (initrd 里带进来), 安装目标在磁盘上的 /mnt/apps。
 * 为什么非要写到磁盘: 装到 ramfs 的东西重启就没了, 那叫"临时跑一下",
 * 不叫安装。写这一下需要 ext2 的创建 + 块分配 + 位图更新, 也就是
 * 这次改动真正打开的能力。
 */

#define PKG_REPO      "/pkg"
#define PKG_DEST_DISK "/mnt/apps"
#define PKG_DEST_RAM  "/tmp/apps"
#define PKG_MAX_BYTES (64 * 1024)

static uint8_t s_pkg_buf[PKG_MAX_BYTES];

/* 装到哪儿: 有可写 ext2 就装盘 (重启还在), 没有就退到 tmpfs。
 * iPad/UTM 这种只挂了 ISO 的机器没有 /mnt, 以前 install 直接拒绝、
 * run 又打不开文件, 看着像坏了 —— 现在两边行为一致: 内存盘也能用,
 * 只是提示"重启会丢"。 */
static const char *pkg_dest(void) {
    return WJZKernel_ext2_ready() ? PKG_DEST_DISK : PKG_DEST_RAM;
}

/* 把文件整读进给定缓冲, 返回字节数, <0 失败 */
static int pkg_slurp_into(const char *path, uint8_t *buf, int max) {
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) return -1;

    int off = 0;
    while (off < max) {
        WJZKernel_ssize_t n = WJZKernel_vfs_read(fd, buf + off,
                                                 (WJZKernel_size_t)(max - off));
        if (n < 0) { WJZKernel_vfs_close(fd); return -2; }
        if (n == 0) break;
        off += (int)n;
    }
    WJZKernel_vfs_close(fd);
    return off;
}

/* 把一个文件整读进 s_pkg_buf, 返回字节数, <0 失败 */
static int pkg_slurp(const char *path) {
    return pkg_slurp_into(path, s_pkg_buf, PKG_MAX_BYTES);
}

static int pkg_ensure_dest(void) {
    const char *d = pkg_dest();
    if (!WJZKernel_ext2_ready()) {
        /* 内存盘: 建 /tmp/apps, 已经存在时返回非 0 也无所谓 */
        WJZKernel_vfs_mkdir(d, 0755);
        return 0;
    }
    if (!WJZKernel_ext2_isdir(d)) {
        int r = WJZKernel_ext2_mkdir(d);
        if (r < 0) {
            WJZKernel_console_printf("建目录 %s 失败 (%d)\n", d, r);
            return -1;
        }
        WJZKernel_console_printf("已创建 %s\n", d);
    }
    return 0;
}

static int pkg_installed(const char *name) {
    char path[CWD_MAX * 2];
    snprintf(path, sizeof(path), "%s/%s.elf", pkg_dest(), name);
    WJZKernel_fd_t fd = WJZKernel_vfs_open(path, 0, 0);
    if (fd < 0) return 0;
    WJZKernel_vfs_close(fd);
    return 1;
}

/* 仓库索引里一段名字 (不带空格) 装没装 */
static int pkg_installed_span(const char *p, int len) {
    char name[128];
    if (len <= 0 || len >= (int)sizeof(name)) return 0;
    memcpy(name, p, (size_t)len);
    name[len] = 0;
    return pkg_installed(name);
}

static void pkg_print_repo(void) {
    int n = pkg_slurp(PKG_REPO "/index");
    if (n <= 0) {
        WJZKernel_console_puts("仓库是空的 (没有 /pkg/index)\n");
        return;
    }
    WJZKernel_console_puts("仓库:\n");
    int start = 0;
    for (int i = 0; i <= n; i++) {
        if (i == n || s_pkg_buf[i] == '\n') {
            if (i > start) {
                WJZKernel_console_puts("  ");
                for (int k = start; k < i; k++) WJZKernel_console_putc((char)s_pkg_buf[k]);
                /* 顺手标一下装没装 */
                int name_end = start;
                while (name_end < i && s_pkg_buf[name_end] != ' ') name_end++;
                WJZKernel_console_printf("   [%s]\n",
                    pkg_installed_span((const char *)s_pkg_buf + start, name_end - start)
                        ? "已安装" : "未安装");
            }
            start = i + 1;
        }
    }
}

static void pkg_list_installed(void) {
    const char *d = pkg_dest();
    if (!WJZKernel_ext2_ready()) {
        WJZKernel_console_printf("%s (内存盘, 重启会丢):\n", d);
        WJZKernel_console_puts("  用 ls " );
        WJZKernel_console_puts(d);
        WJZKernel_console_puts(" 看文件\n");
        return;
    }
    WJZKernel_console_puts(d);
    WJZKernel_console_puts(":\n");
    int shown = 0;
    for (int i = 0; i < 64; i++) {
        char name[128];
        int is_dir = 0;
        if (WJZKernel_ext2_listdir(d, i, name, sizeof(name), &is_dir) != 0) break;
        WJZKernel_console_puts("  ");
        WJZKernel_console_puts(name);
        WJZKernel_console_puts(is_dir ? "/\n" : "\n");
        shown++;
    }
    if (!shown) WJZKernel_console_puts("  (空)\n");
}

static void cmd_pkg(int argc, char **argv) {
    if (argc < 2) {
        WJZKernel_console_puts("用法: pkg [list|installed|install <名字>|remove <名字>|run <名字>|info <名字>]\n");
        WJZKernel_console_puts("  仓库: " PKG_REPO "   安装位置: "); 
        WJZKernel_console_puts(pkg_dest());
        WJZKernel_console_puts("\n");
        return;
    }

    const char *sub = argv[1];

    if (strcmp(sub, "list") == 0 || strcmp(sub, "search") == 0) {
        pkg_print_repo();
        return;
    }

    if (strcmp(sub, "installed") == 0) {
        pkg_list_installed();
        return;
    }

    if (argc < 3) {
        WJZKernel_console_printf("用法: pkg %s <名字>\n", sub);
        return;
    }

    const char *name = argv[2];
    char src[CWD_MAX * 2];
    char dst[CWD_MAX * 2];
    snprintf(src, sizeof(src), "%s/%s.elf", PKG_REPO, name);
    snprintf(dst, sizeof(dst), "%s/%s.elf", pkg_dest(), name);

    if (strcmp(sub, "install") == 0) {
        if (pkg_ensure_dest() != 0) return;

        int size = pkg_slurp(src);
        if (size < 0) {
            WJZKernel_console_printf("仓库里没有 %s (%s)\n", name, src);
            return;
        }

        /* 没有 ext2: 写内存盘。写法和商店一样, 写完读回来比对 */
        if (!WJZKernel_ext2_ready()) {
            if (pkg_installed(name)) WJZKernel_vfs_unlink(dst);
            WJZKernel_fd_t fd = WJZKernel_vfs_open(dst, 0x100 | 0x200, 0644);
            if (fd < 0) {
                WJZKernel_console_printf("写内存盘失败: 打不开 %s\n", dst);
                return;
            }
            int off = 0;
            while (off < size) {
                WJZKernel_ssize_t n = WJZKernel_vfs_write(fd,
                                       s_pkg_buf + off, (WJZKernel_size_t)(size - off));
                if (n <= 0) break;
                off += (int)n;
            }
            WJZKernel_vfs_close(fd);
            if (off != size) {
                WJZKernel_console_printf("写内存盘失败: 写入 %d / %d\n", off, size);
                return;
            }
            WJZKernel_console_printf("完成: %s (%d 字节, 装在内存盘, 重启会丢)\n", dst, size);
            return;
        }

        if (pkg_installed(name)) {
            /* 覆盖安装: 先删旧的, 免得目录里出现两条同名项 */
            WJZKernel_ext2_unlink(dst);
        }
        WJZKernel_console_printf("安装 %s (%d 字节) -> %s\n", name, size, dst);
        int ino = WJZKernel_ext2_create(dst, s_pkg_buf, (uint32_t)size, 0x81ED);
        if (ino <= 0) {
            WJZKernel_console_printf("写入磁盘失败 (%d)\n", ino);
            return;
        }
        /* 读回来逐字节核对: 写盘最容易出错的地方是位图/间接块, 只有
         * 读回来和原文件一模一样才算真的装上了 */
        static uint8_t chk[PKG_MAX_BYTES];
        int back = pkg_slurp_into(dst, chk, PKG_MAX_BYTES);
        if (back != size) {
            WJZKernel_console_printf("校验失败: 写入 %d, 读回 %d\n", size, back);
            return;
        }
        if (memcmp(s_pkg_buf, chk, (size_t)size) != 0) {
            WJZKernel_console_puts("校验失败: 读回的字节和原文件不一致\n");
            return;
        }
        WJZKernel_console_printf("完成, inode %d, 校验通过 (逐字节一致)。重启之后还在。\n", ino);
        return;
    }

    if (strcmp(sub, "run") == 0) {
        if (!pkg_installed(name)) {
            WJZKernel_console_printf("%s 还没装, 先 pkg install %s\n", name, name);
            return;
        }
        char *cargv[2];
        cargv[0] = dst;
        cargv[1] = NULL;
        WJZKernel_console_printf("启动 %s ...\n", dst);
        WJZKernel_task_t *task = WJZKernel_task_create(dst, cargv, NULL);
        if (!task) { WJZKernel_console_puts("启动失败\n"); return; }
        WJZKernel_sched_add(task);
        WJZKernel_task_wait_all();
        WJZKernel_console_puts("[pkg] 进程已退出\n");
        return;
    }

    if (strcmp(sub, "remove") == 0) {
        int r = WJZKernel_ext2_ready() ? WJZKernel_ext2_unlink(dst)
                                       : WJZKernel_vfs_unlink(dst);
        if (r < 0) WJZKernel_console_printf("卸载失败 (%d)\n", r);
        else WJZKernel_console_printf("已移除 %s\n", name);
        return;
    }

    if (strcmp(sub, "info") == 0) {
        int size = pkg_slurp(src);
        if (size > 0) WJZKernel_console_printf("仓库里的 %s: %d 字节\n", name, size);
        else WJZKernel_console_printf("仓库里没有 %s\n", name);

        if (!pkg_installed(name)) { WJZKernel_console_puts("未安装\n"); return; }
        int isz = pkg_slurp(dst);
        if (isz > 0) WJZKernel_console_printf("已安装: %s (%d 字节)\n", dst, isz);
        else WJZKernel_console_puts("未安装\n");
        return;
    }

    WJZKernel_console_printf("不认识的子命令: %s\n", sub);
}

/* ── Python (内置 MiniPy 解释器) ─────────────────────────────── */

static void cmd_python(int argc, char **argv) {
    /* 完整 CPython 3.15.3 (musl static-pie) 位于 initrd 的 /python/python。
     * 终端里的 python/py 命令启动它; 旧 MiniPy 只在没有完整解释器时提示。 */
    uint64_t psz = 0; int pdir = 0, pmode = 0;
    if (WJZKernel_vfs_path_info("/python/python", &psz, &pdir, &pmode) != 0) {
        WJZKernel_console_puts("完整 Python 未安装: 找不到 /python/python\n");
        return;
    }
    WJZKernel_console_printf("CPython 3.15.3 (WJZOS 终端, %llu KB)\n",
                             (unsigned long long)(psz / 1024));

    char *cargv[64];
    int cn = 0;
    cargv[cn++] = "/python/python";
    static char src[1024];
    static char script[512];
    if (argc >= 2) {
        if (strcmp(argv[1], "-c") == 0) {
            if (argc < 3) {
                WJZKernel_console_puts("用法: python -c \"代码\"\n");
                return;
            }
            int n = 0;
            for (int i = 2; i < argc; i++) {
                const char *p = argv[i];
                if (i > 2 && n < (int)sizeof(src) - 1) src[n++] = ' ';
                while (*p && n < (int)sizeof(src) - 1) src[n++] = *p++;
            }
            src[n] = 0;
            cargv[cn++] = "-c";
            cargv[cn++] = src;
        } else {
            resolve_path(argv[1], script, sizeof(script));
            cargv[cn++] = script;
            for (int i = 2; i < argc && cn < 63; i++) cargv[cn++] = argv[i];
        }
    }
    cargv[cn] = NULL;

    WJZKernel_task_t *task = WJZKernel_task_create("/python/python", cargv, NULL);
    if (!task) {
        WJZKernel_console_puts("Python 进程启动失败 (ELF 装载失败, 见上面的 [ELF] 提示)\n");
        return;
    }
    WJZKernel_sched_add(task);
    WJZKernel_task_wait_all();
}

static void cmd_poweroff(int argc, char **argv) {
    (void)argc; (void)argv;
    WJZKernel_console_puts("正在关机...\n");
    WJZKernel_power_action(WJZKERNEL_POWER_POWEROFF);
    WJZKernel_console_puts("关机失败 (ACPI 不可用)\n");
}

static void cmd_reboot(int argc, char **argv) {
    (void)argc; (void)argv;
    WJZKernel_console_puts("正在重启...\n");
    WJZKernel_power_action(WJZKERNEL_POWER_REBOOT);
    WJZKernel_console_puts("重启失败\n");
}

static void cmd_info(int argc, char **argv) {
    (void)argc; (void)argv;
    uint64_t total = WJZKernel_mm_total_pages();
    uint64_t free_ = WJZKernel_mm_free_pages_count();

    WJZKernel_console_puts("系统信息\n");
    WJZKernel_console_puts("  内核      WJZOS " WJZ_VERSION " (x86_64)\n");
    WJZKernel_console_printf("  运行时间  %u 秒\n",
                             (unsigned)WJZKernel_timer_monotonic_sec());
    WJZKernel_console_printf("  内存      %llu MB 总量 / %llu MB 空闲\n",
        (unsigned long long)(total * WJZKERNEL_PAGE_SIZE / (1024 * 1024)),
        (unsigned long long)(free_ * WJZKERNEL_PAGE_SIZE / (1024 * 1024)));
    WJZKernel_console_printf("  任务      %d\n", WJZKernel_task_count());
    WJZKernel_console_printf("  挂载点    %d\n", WJZKernel_vfs_mount_count());
    WJZKernel_console_printf("  中断深度  %d\n", WJZKernel_in_interrupt());
}

/* ── 命令表 ───────────────────────────────────────────────────── */

typedef struct {
    const char *name;
    const char *usage;
    const char *help;
    void (*fn)(int argc, char **argv);
} shell_cmd_t;

static void cmd_help(int argc, char **argv);

/* ── 应用商店 ──────────────────────────────────────────
 * 逻辑在 WJZKernel/ruststore (Rust, no_std staticlib)，store.c 是胶水。
 * 这里必须是强引用: 弱引用不会让链接器从 .a 里取出目标文件，
 * 结果就是符号永远为 0（踩过）。 */
extern void wjz_store_run(int argc, char **argv);
static void cmd_store(int argc, char **argv) {
    if (argc <= 1 || (argv[1] && strcmp(argv[1], "ui") == 0)) {
        if (wjz_gui_run_standalone(3, "/pkg/ui/store.elf", NULL) != 0)
            WJZKernel_console_puts("应用商店进程启动失败（/pkg/ui/store.elf 不存在）\n");
        return;
    }
    wjz_store_run(argc, argv);
}

/* 进图形桌面；桌面里点「终端」就回到这个提示符 */
static void cmd_desktop(int argc, char **argv) {
    (void)argc; (void)argv;
    WJZKernel_desktop();
}

static const shell_cmd_t g_commands[] = {
    { "help",     "help [命令]",      "列出可用命令",        cmd_help },
    { "clear",    "clear",            "清屏",                cmd_clear },
    { "echo",     "echo <文字...>",   "回显文字",            cmd_echo },
    { "info",     "info",             "系统概况",            cmd_info },
    { "mem",      "mem",              "内存使用情况",        cmd_mem },
    { "uptime",   "uptime",           "开机后经过的时间",    cmd_uptime },
    { "date",     "date",             "当前日期和时间",      cmd_date },
    { "ps",       "ps",               "列出任务",            cmd_ps },
    { "top",      "top",              "一次性汇总: 内存 + 任务快照", cmd_top },
    { "user",     "user",             "运行环 3 用户态演示", cmd_user },
    { "browser",  "browser [网址]",   "打开浏览器 (可直接带网址)", cmd_browser },
    { "settings", "settings",         "设置 (读写 /etc/settings.conf)", cmd_settings },
    { "register", "register",         "注册账号 (上报设备/版本, 统计使用量)", cmd_register },
    { "update",   "update [-d|-i]",  "检查更新; -d 下载到 /mnt 校验, -i 装进 A/B 槽", cmd_update },
    { "account",  "account",          "显示设备 ID / 注册状态 / 开机次数", cmd_account },
    { "run",      "run <ELF 路径>",   "装载并运行用户态 ELF",  cmd_run },
    { "pkg",      "pkg <子命令>",     "包管理器: list/installed/install/run/remove/info", cmd_pkg },
    { "store",    "store [ui]",       "应用商店 (Rust 图形界面): 空参进 UI, 也可 list/install", cmd_store },
    { "desktop",  "desktop",          "图形桌面 (图标启动商店/设置; 终端图标回来)", cmd_desktop },
    { "net",      "net [子命令]",      "网络: info/dhcp/probe/ping/dns/get/test", cmd_net },
    { "lspci",    "lspci",            "列出 PCI 设备 (排查网卡用)", cmd_lspci },
    { "python",   "python [脚本|-c 代码]", "运行完整 CPython 3.15.3", cmd_python },
    { "py",       "py [脚本|-c 代码]",    "同 python",           cmd_python },
        { "quickjs",  "quickjs [脚本.js| -e 表达式]", "QuickJS 单线程 JS 引擎（不是 Node.js）", cmd_quickjs },
    { "ls",       "ls [路径]",        "列出目录内容",        cmd_ls },
    { "cd",       "cd [路径]",        "切换目录",            cmd_cd },
    { "pwd",      "pwd",              "显示当前目录",        cmd_pwd },
    { "cat",      "cat <文件>",       "显示文件内容",        cmd_cat },
    { "mkdir",    "mkdir <目录>",     "创建目录",            cmd_mkdir },
    { "touch",    "touch <文件>",     "创建空文件",          cmd_touch },
    { "write",    "write <文件> [文字...]", "覆盖写入一行文字", cmd_write },
    { "edit",     "edit <文件>",      "逐行编辑文本 (单独一行 . 保存)", cmd_edit },
    { "rm",       "rm <文件>",        "删除文件",            cmd_rm },
    { "mount",    "mount [fs 挂载点]", "显示挂载表/挂载文件系统", cmd_mount },
    { "blk",      "blk",              "块设备状态 (容量/I/O 错误)", cmd_blk },
    { "sleep",    "sleep <毫秒>",     "休眠指定毫秒",        cmd_sleep },
    { "version",  "version",          "版本信息",            cmd_version },
    { "ptr",      "ptr [y|x|abs]",    "触控方向/绝对坐标开关 (立即生效)", cmd_ptr },
    { "reboot",   "reboot",           "重启机器",            cmd_reboot },
    { "poweroff", "poweroff",         "关机",                cmd_poweroff },
    { NULL, NULL, NULL, NULL }
};

static void cmd_help(int argc, char **argv) {
    if (argc > 1) {
        /* help <command>: 只显示该命令的用法 */
        for (int i = 0; g_commands[i].name; i++) {
            if (strcmp(g_commands[i].name, argv[1]) == 0) {
                WJZKernel_console_printf("%s - %s\n",
                    g_commands[i].usage, g_commands[i].help);
                return;
            }
        }
        WJZKernel_console_printf("没有这个命令: %s\n", argv[1]);
        return;
    }

    WJZKernel_console_puts("可用命令:\n");
    for (int i = 0; g_commands[i].name; i++) {
        WJZKernel_console_puts("  ");
        /* 命令名登记为可点击, 亮色 (浅青) 与普通说明文字区分开 */
        WJZKernel_click_record_cmd(g_commands[i].name);
        WJZKernel_console_set_color(sh_fg(COL_LIGHTCYAN, COL_CYAN), sh_bg());
        print_padded(g_commands[i].name, 10);
        WJZKernel_console_set_color(sh_fg(COL_LIGHTGRAY, COL_BLACK), sh_bg());
        WJZKernel_console_puts(g_commands[i].help);
        WJZKernel_console_putc('\n');
    }
    WJZKernel_console_puts("\n用 `help <命令>` 查看详细说明。\n");
}

/* ── 分发 ─────────────────────────────────────────────────────── */

static void execute(char *line) {
    /* 登记按历史行 serial 留存, 随回滚缓冲一起保留; 旧行被挤出时由
     * click_drop_before 自动清理, 这里不再整张表清空, 保证滚回历史仍可点。 */
    char *argv[ARGS_MAX];
    int argc = split_args(line, argv, ARGS_MAX);
    if (argc == 0) return;

    for (int i = 0; g_commands[i].name; i++) {
        if (strcmp(argv[0], g_commands[i].name) == 0) {
            g_commands[i].fn(argc, argv);
            return;
        }
    }
    WJZKernel_console_printf("%s: 命令未找到 (试试 `help`)\n", argv[0]);
}

/* ═══════════════════════════════════════════════════════════════
 *  入口
 * ═══════════════════════════════════════════════════════════════ */

/* 明亮主题下文本是黑字白底, 深色主题是浅灰字黑底; 下面几个取色按主题走 */
static int sh_bg(void) { return WJZKernel_term_theme_is_light() ? 15 : 0; }
static int sh_fg(int dark, int light) { return WJZKernel_term_theme_is_light() ? light : dark; }

/* 把路径按 shell 规则加引号回显: 含空格/引号/反斜杠/非 ASCII(中文) 时包双引号 */
static void print_quoted(const char *name) {
    int need = 0;
    const unsigned char *p = (const unsigned char *)name;
    for (; *p; p++)
        if (*p == ' ' || *p == '"' || *p == '\\' || *p >= 0x80) { need = 1; break; }
    if (!need) { WJZKernel_console_puts(name); return; }
    WJZKernel_console_putc('"');
    for (p = (const unsigned char *)name; *p; p++) {
        if (*p == '"' || *p == '\\') WJZKernel_console_putc('\\');
        WJZKernel_console_putc((char)*p);
    }
    WJZKernel_console_putc('"');
}

/* 点击 help 命令: 替换当前输入行内容并回显, 光标停在行尾, 回车即执行 */
void WJZKernel_shell_fill_input(const char *cmd) {
    char *buf = WJZKernel_term_line();
    int *plen = WJZKernel_term_len();
    int old = *plen;
    while (old-- > 0) WJZKernel_console_putc('\b');

    int n = 0;
    WJZKernel_console_set_color(sh_fg(COL_LIGHTCYAN, COL_CYAN), sh_bg());
    while (*cmd && n < LINE_MAX - 1) {
        buf[n] = *cmd;
        WJZKernel_console_putc(buf[n]);
        n++; cmd++;
    }
    WJZKernel_console_set_color(sh_fg(COL_LIGHTGRAY, COL_BLACK), sh_bg());
    buf[n] = '\0';
    *plen = n;
}

/* 点击 ls 目录项: 结束当前输入行, cd 进去, 重新列出目录并补提示符 */
void WJZKernel_shell_click_dir(const char *name) {
    WJZKernel_click_clear();            /* 旧目录条目映射先失效, 避免点到残留项 */
    WJZKernel_console_clear();          /* 清掉上一份列表, 新表从顶部开始刷新 */
    WJZKernel_console_puts("cd ");
    print_quoted(name);
    WJZKernel_console_putc('\n');

    if (cd_to(name) != 0) {
        WJZKernel_console_printf("cd: 没有这个目录: %s\n", name);
    } else {
        cmd_ls(0, NULL);
    }
    WJZKernel_shell_prompt();

    char *buf = WJZKernel_term_line();
    int *plen = WJZKernel_term_len();
    buf[0] = '\0';
    *plen = 0;
}

void WJZKernel_shell_banner(void) {
    /* 一行就够: 版本 + 唯一的入口提示。
     * 开机日志、自检、运行秒数这类信息都在 info / uptime / settings 里按需看,
     * 不做开场白 (以前的方框 banner + "内核就绪, 已运行 N 秒" 全是废话)。 */
    WJZKernel_console_set_color(sh_fg(COL_LIGHTCYAN, COL_BLUE), sh_bg());
    WJZKernel_console_puts("WJZOS " WJZ_VERSION);
    WJZKernel_console_set_color(sh_fg(COL_LIGHTGRAY, COL_BLACK), sh_bg());
    WJZKernel_console_puts("  输入 ");
    WJZKernel_console_set_color(sh_fg(COL_YELLOW, COL_BLUE), sh_bg());
    WJZKernel_console_puts("help");
    WJZKernel_console_set_color(sh_fg(COL_LIGHTGRAY, COL_BLACK), sh_bg());
    WJZKernel_console_puts(" 查看命令\n\n");
}

void WJZKernel_shell_prompt(void) {
    WJZKernel_console_set_color(sh_fg(COL_LIGHTGREEN, COL_GREEN), sh_bg());
    WJZKernel_console_puts("wjz");
    WJZKernel_console_set_color(sh_fg(COL_LIGHTGRAY, COL_BLACK), sh_bg());
    WJZKernel_console_puts("@os:");
    WJZKernel_console_set_color(sh_fg(COL_LIGHTBLUE, COL_BLUE), sh_bg());
    WJZKernel_console_printf("%s", g_cwd);
    WJZKernel_console_set_color(sh_fg(COL_LIGHTGRAY, COL_BLACK), sh_bg());
    WJZKernel_console_puts("# ");
}

void WJZKernel_shell(void) {
    WJZKernel_shell_banner();

    for (;;) {
        WJZKernel_shell_prompt();

        if (!read_line()) continue;             /* Ctrl-C / Ctrl-D */
        execute(WJZKernel_term_line());
    }
}

/* ── 从全屏界面回到终端时补一行提示符 ─────────────────────────
 * 静音期间 shell 打的提示符不上屏 (桌面/商店整屏占着), 退出界面后
 * 屏幕上只剩光标。这个函数只在 shell 正卡在 read_line 里等输入时
 * 才动作: 提示符 + 已经敲了一半的内容重画一遍, 用户不会看到空屏。 */
void WJZKernel_shell_repaint(void) {
    if (!s_shell_waiting) return;
    char *buf = WJZKernel_term_line();
    int len = *WJZKernel_term_len();
    WJZKernel_console_puts("\n");
    WJZKernel_shell_prompt();
    for (int i = 0; i < len; i++) WJZKernel_console_putc((char)buf[i]);
}
