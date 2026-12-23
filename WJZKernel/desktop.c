/* desktop.c —— 图形桌面入口（薄胶水层）
 *
 * 桌面本身已经用 Rust 重写，在 WJZKernel/ruststore/src/desktop.rs 里
 * （macOS 风格：半透明菜单栏 / 渐变山峦壁纸 / 桌面图标 / 居中毛玻璃 Dock）。
 * 这里只留内核侧的事实接口 —— 时间时区、版本号、用户名、启动应用 ——
 * 以及唯一入口 WJZKernel_desktop()。
 *
 * 绘制全部走 store.c 里的 wjz_ui_* 封装（fill/text_tr/blend/enter/leave/
 * cursor/read），Rust 那边不认识 framebuffer / settings / account 的内部结构。
 */
#include "WJZKernel.h"
#include <string.h>

extern void wjz_desktop_run(void);
/* 商店入口在 ruststore 里，shell.c 已有强引用，这里直接调 */
extern void wjz_store_run(int argc, char **argv);

/* 秒 → 年月日 (Howard Hinnant 的 civil_from_days，和 shell.c 的 date 命令一致) */
static void civil_from_days(int64_t z, int *oy, int *om, int *od) {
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
    *om = (int)m;
    *od = (int)d;
}

/* 本地日期时间给菜单栏时钟用:
 *   y/mo/d  公历日期; wd 0=周四 1=周五 2=周六 3=周日 4=周一 5=周二 6=周三
 *   hh/mm   本地时分; tz 小时偏移 (-8/-4/0/+4/+8)
 * 返回 1 表示 RTC 不是 1970 起点 (未同步时时钟仍会显示, 调用方决定是否提示)。 */
int wjz_desk_time(int *y, int *mo, int *d, int *wd,
                  int *hh, int *mm, int *tz) {
    struct timespec ts;
    memset(&ts, 0, sizeof(ts));
    WJZKernel_timer_realtime(&ts);

    static const int OFF_H[5] = { -8, -4, 0, 4, 8 };
    int oi = WJZKernel_settings_live("utc_offset", 4);
    if (oi < 0 || oi > 4) oi = 4;
    int64_t secs = ts.tv_sec + (int64_t)OFF_H[oi] * 3600;

    int64_t days = secs / 86400;
    int64_t rem  = secs % 86400;
    if (rem < 0) { rem += 86400; days -= 1; }

    int yy, m, dd;
    civil_from_days(days, &yy, &m, &dd);

    if (y)  *y  = yy;
    if (mo) *mo = m;
    if (d)  *d  = dd;
    if (wd) *wd = (int)(((days % 7) + 7) % 7);
    if (hh) *hh = (int)(rem / 3600);
    if (mm) *mm = (int)((rem / 60) % 60);
    if (tz) *tz = OFF_H[oi];
    return ts.tv_sec != 0 ? 1 : 0;
}

const char *wjz_desk_version(void) { return WJZ_VERSION; }
const char *wjz_desk_user(void)    { return WJZKernel_account_name(); }

/* 0=应用商店 1=设置; 终端(2) 由 Rust 直接退出桌面回到命令行, 不走这里 */
void wjz_desk_launch(int app) {
    if (app == 0) {
        char *argv[2];
        argv[0] = (char *)"store";
        argv[1] = NULL;
        wjz_store_run(1, argv);
    } else if (app == 1) {
        WJZKernel_settings_run();
    }
}

/* 电源菜单: action 1=重启 2=关机 3=挂起 (与 WJZKERNEL_POWER_* 一致) */
int wjz_desk_power(int action) {
    return WJZKernel_power_action(action);
}

void WJZKernel_desktop(void) {
    wjz_desktop_run();
}