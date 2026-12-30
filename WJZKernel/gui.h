/*
 * gui.h —— 内核显示合成服务 / GUI 应用进程管理
 */
#ifndef WJZ_GUI_H
#define WJZ_GUI_H

#include <stdint.h>

/* ── 给 syscall_handler 的入口 ─────────────────────────────── */
int  wjz_gui_sys_attach(int app, int w, int h);
int  wjz_gui_sys_submit(int sid, uint64_t user_cmds, uint32_t len);
int  wjz_gui_sys_event(int sid, uint64_t user_ev, int timeout_ms);
int  wjz_gui_sys_close(int sid);

/* ── 给桌面壳 / shell 的管理接口（内核态） ─────────────────── */
void wjz_gui_yield(void);                          /* 内核任务主动让出 CPU 给用户进程 */
void wjz_gui_service(void);                         /* 回收退出的应用、检查断连 */
int  wjz_gui_launch(int app, const char *path, const char *arg);
int  wjz_gui_kill(int app);
int  wjz_gui_slot(int app);                         /* 活着的 client 槽位，或 -1 */
int  wjz_gui_alive(int app);                        /* 存在 client/正在启动 */
uint32_t wjz_gui_frame_seq(int sid);
void wjz_gui_render(int sid);                       /* 把最新显示列表合成到 fb */
void wjz_gui_send_mouse(int app, int x, int y, int buttons, int prev_buttons, int wheel);
void wjz_gui_send_key(int app, uint32_t key, int ch);
void wjz_gui_send_focus(int app);

/* 通用文本投递 / 焦点登记（键盘叠加层用的最小通用通道） */
int  wjz_gui_focus_get(void);
void wjz_gui_focus_set(int app);
int  wjz_gui_sys_commit(int target, uint64_t ubuf, int len);
int  wjz_gui_take_arg(int app, char *buf, int cap); /* 读出启动参数 */

/* 终端里直接跑（如 browser 命令）：进入图形、拉起进程、转发输入直到退出 */
int  wjz_gui_run_standalone(int app, const char *path, const char *arg);

/* 商店安装的包在 /mnt/apps/<id>.elf（无盘时 /tmp/<id>.elf） */
int  wjz_gui_pkg_installed(const char *id);
int  wjz_gui_launch_pkg(int app, const char *id, const char *arg);
int  wjz_gui_run_standalone_pkg(int app, const char *id, const char *arg);

/* 应用商店里点「运行」：请求桌面壳在商店退出后切到对应应用 */
void wjz_gui_request_app(int app);
int  wjz_gui_take_request(void);

/* 应用间打开文本文件请求（文件 → 备忘录） */
void wjz_gui_request_note(const char *path);
int  wjz_gui_pending_note(void);
int  wjz_gui_take_note(char *buf, int cap);

/* 内核初始化时调用，清空连接表 */
void wjz_gui_init(void);

#endif /* WJZ_GUI_H */