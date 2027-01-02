/*
 * gui_proto.h —— 内核显示合成服务 ↔ 用户态 GUI 应用的最小 ABI
 *
 * 用户进程不直接碰 framebuffer / 字体 / 输入设备，只做两件事：
 *   1. 通过 SYS_GUI_SUBMIT 提交一帧显示列表（固定 40 字节头 + 内联字符串）
 *   2. 通过 SYS_GUI_EVENT 阻塞等待桌面转发的事件
 * 真正的像素合成、裁剪、字模光栅化都由内核显示合成服务完成。
 */
#ifndef WJZ_GUI_PROTO_H
#define WJZ_GUI_PROTO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WJZ_GUI_SCREEN_W      1024
#define WJZ_GUI_SCREEN_H      768
#define WJZ_GUI_FRAME_MAX     (128 * 1024)
#define WJZ_GUI_MAX_CLIENTS   8
#define WJZ_GUI_MAX_SURFACES  8

/* 应用槽位（与桌面 APPS 索引一致；5 浏览器，6 系统监视器，7 虚拟键盘叠加层） */
#define WJZ_GUI_APP_FILES     0
#define WJZ_GUI_APP_NOTES     1
#define WJZ_GUI_APP_CALC      2
#define WJZ_GUI_APP_STORE     3
#define WJZ_GUI_APP_SETTINGS  4
#define WJZ_GUI_APP_BROWSER   5
#define WJZ_GUI_APP_MONITOR   6
#define WJZ_GUI_APP_KBD       7

/* 事件类型 */
#define WJZ_GUI_EV_KEY        0
#define WJZ_GUI_EV_MOUSE      1
#define WJZ_GUI_EV_FOCUS      2
#define WJZ_GUI_EV_COMMIT     3   /* 通用文本投递：整串 UTF-8 放 text[]，不拆单字节 */

typedef struct {
    int32_t  type;
    int32_t  ch;           /* 键: 翻译后的字符；鼠标: 0；COMMIT: 控制码(0x08/0x0D) */
    uint32_t key;          /* 键: 扫描码 */
    int32_t  x;            /* 鼠标: 屏幕绝对坐标 */
    int32_t  y;
    int32_t  buttons;      /* 鼠标: 当前按键位图 */
    int32_t  prev_buttons; /* 鼠标: 上一帧按键位图 */
    int32_t  wheel;        /* 鼠标: 滚轮增量 */
    int32_t  text_len;     /* EV_COMMIT: text[] 有效字节数 */
    char     text[64];     /* EV_COMMIT: UTF-8 整串（NUL 结尾） */
} wjz_gui_event_t;

/* 显示列表操作码 */
enum {
    WJZ_GUI_OP_FILL       = 1,  /* x,y,w,h; a=rgb */
    WJZ_GUI_OP_BLEND      = 2,  /* x,y,w,h; a=rgb, b=alpha */
    WJZ_GUI_OP_TEXT       = 3,  /* x,y, w=scale; a=fg, b=bg, c=len; payload=utf8 */
    WJZ_GUI_OP_TEXT_TR    = 4,  /* x,y, w=scale; a=fg, c=len; payload=utf8 */
    WJZ_GUI_OP_DIM        = 5,  /* x,y,w,h; a=num, b=den */
    WJZ_GUI_OP_RRECT_GRAD = 6,  /* x,y,w,h; a=radius, b=ctop, c=cbottom */
    WJZ_GUI_OP_RRECT_FILL = 7,  /* x,y,w,h; a=radius, b=rgb */
    WJZ_GUI_OP_RRECT_BLEND= 8,  /* x,y,w,h; a=radius, b=rgb, c=alpha */
    /* x,y,w,h 为目标矩形；a=src_w, b=src_h, c=flags（bit0=1 最近邻，bit0=0 双线性）。
     * payload 紧跟 40 字节 wjz_gui_cmd_t 头之后，是 src_w*src_h 个 RGB565
     * 小端像素（每像素 2 字节）。 */
    WJZ_GUI_OP_IMG       = 9
};

typedef struct {
    uint32_t op;
    uint32_t size;         /* 本条指令总字节数（含 40 字节头，4 字节对齐） */
    int32_t  x, y, w, h;
    uint32_t a, b, c, d;
} wjz_gui_cmd_t;           /* 40 bytes */

/* 监视器快照（只读，由 SYS_MON_INFO 回填用户缓冲） */
#define WJZ_MON_TASK_NAME_LEN 24

typedef struct {
    uint32_t task_count;
    uint32_t total_pages;
    uint32_t free_pages;
    uint32_t heap_used;    /* bytes */
    uint32_t heap_total;   /* bytes */
    uint32_t pad;
} wjz_mon_header_t;         /* 24 bytes */

typedef struct {
    uint32_t pid;
    uint32_t ppid;
    uint32_t state;        /* 0 运行 1 就绪 2 阻塞 3 僵尸 4 结束 */
    uint32_t rss_kb;
    uint32_t cpu_ms;
    char     name[WJZ_MON_TASK_NAME_LEN];
} wjz_mon_task_t;           /* 20 + 24 = 44 bytes */

/* 新系统调用号（与 WJZKernel.h 对齐） */
#define WJZ_SYS_VFS_LISTDIR    13
#define WJZ_SYS_VFS_ISDIR      14
#define WJZ_SYS_LOAD_FILE      15
#define WJZ_SYS_SAVE_FILE      16
#define WJZ_SYS_EXT2_READY     17
#define WJZ_SYS_SETTINGS_GET   18
#define WJZ_SYS_SETTINGS_SET   19
#define WJZ_SYS_ACCOUNT_GET    20
#define WJZ_SYS_HTTP_GET       29
#define WJZ_SYS_HTTP_LAST_INFO 33  /* (err_buf, cap, redirect_out*) -> 最近状态码 */
#define WJZ_SYS_NOW_MS         30
#define WJZ_SYS_NET_READY      31
#define WJZ_SYS_SERVER         32
#define WJZ_SYS_GUI_ATTACH     40
#define WJZ_SYS_GUI_SUBMIT     41
#define WJZ_SYS_GUI_EVENT      42
#define WJZ_SYS_GUI_CLOSE      43
#define WJZ_SYS_GUI_ARG        44
#define WJZ_SYS_GUI_NOTE_OPEN   45
#define WJZ_SYS_GUI_NOTE_TAKE   46
#define WJZ_SYS_GUI_REQUEST     47
#define WJZ_SYS_TLS_VERSION    60
#define WJZ_SYS_MON_INFO       48
#define WJZ_SYS_GUI_RUN_PKG    49
#define WJZ_SYS_GUI_COMMIT     50  /* (target_app, ubuf, len) 投递 UTF-8 整串 */
#define WJZ_SYS_GUI_FOCUS_GET  51  /* () -> 当前焦点 app id */
#define WJZ_SYS_GUI_FOCUS_SET  52  /* (app) 桌面登记前台焦点 */
#define WJZ_SYS_JS_EVAL        53  /* (script, out_buf, cap) -> 捕获输出字节数 (运行 /bin/quickjs -e) */

#ifdef __cplusplus
}
#endif

#endif /* WJZ_GUI_PROTO_H */