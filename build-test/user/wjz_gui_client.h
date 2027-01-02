/* wjz_gui_client.h —— 用户态 GUI 应用客户端（显示列表 + GUI 事件） */
#ifndef WJZ_GUI_CLIENT_H
#define WJZ_GUI_CLIENT_H

#include "../../WJZKernel/gui_proto.h"

void wjz_gui_client_init(int app);
int  wjz_gui_client_sid(void);
const char *wjz_gui_client_arg(void);
void wjz_gui_client_flush(void);

/* 与内核 wjz_ui_* 相同签名的一组 UI 原语（写入显示列表，由合成服务绘制） */
void wjz_ui_size(int *w, int *h);
void wjz_ui_fill(int x, int y, int w, int h, unsigned rgb);
void wjz_ui_blend(int x, int y, int w, int h, unsigned rgb, int alpha);
void wjz_ui_text(int x, int y, const char *s, int scale, unsigned fg, unsigned bg);
void wjz_ui_text_tr(int x, int y, const char *s, int scale, unsigned fg);
int  wjz_ui_text_w(const char *s, int scale);
void wjz_ui_dim(int x, int y, int w, int h, int num, int den);
void wjz_ui_rrect_grad(int x, int y, int w, int h, int r, unsigned ct, unsigned cb);
void wjz_ui_rrect_fill(int x, int y, int w, int h, int r, unsigned rgb);
void wjz_ui_rrect_blend(int x, int y, int w, int h, int r, unsigned rgb, int alpha);
/* px565: sw*sh 个 RGB565 小端像素；flags bit0=1 最近邻，bit0=0 双线性 */
void wjz_ui_img(int x, int y, int w, int h, int sw, int sh, const void *px565, int flags);

/* 事件与系统辅助（C 应用直接用这几个） */
int  wjz_user_wait_event(wjz_gui_event_t *ev);
int  wjz_user_poll_event(wjz_gui_event_t *ev, int timeout_ms);
/* wjz_ui_read / poll 多出 text/tlen 出参：EV_COMMIT(3) 整串 UTF-8 由 text 带回 */
int  wjz_ui_read_ex(int *type, unsigned *key, int *ch, int *x, int *y, int *buttons, int *wheel,
                    char *text, int *tlen);
int  wjz_ui_poll_ex(int timeout_ms, int *type, unsigned *key, int *ch, int *x, int *y,
                    int *buttons, int *wheel, char *text, int *tlen);
int  wjz_user_http_get(const char *url, char *out, int cap, int *out_len, int timeout_ms);
int  wjz_user_js_eval(const char *script, char *out, int cap);
int  wjz_http_last_info(char *err, int cap, int *redirect);
int  wjz_user_now_ms(void);
void wjz_user_exit(int code);
void wjz_user_yield(void);
void wjz_user_note_open(const char *path);
int  wjz_user_take_note(char *buf, int cap);
int  wjz_user_settings_get(const char *key, int def);
int  wjz_user_settings_set(const char *key, int val);
int  wjz_user_account_get(int kind, char *out, int cap);
int  wjz_user_gui_request(int app);

/* 系统监视器：只读统计快照（48）；独立 GUI 包启动（49） */
int  wjz_mon_info(char *buf, int cap);
int  wjz_user_tls_version(void);
int  wjz_gui_run_pkg(int app, const char *id);

#endif