/*
 * time.h — WJZOS 内核自带的时间类型
 *
 * 为什么自己带一份:
 *   WJZKernel.h 里 `WJZKernel_timer_realtime(struct timespec *ts)` 需要
 *   `struct timespec`, timer.c 用到 `time_t`。这两个本来由宿主系统的
 *   <time.h> 提供 (glibc / MinGW), 但内核是 -ffreestanding, 换到
 *   clang --target=x86_64-unknown-none 就没有这个头了。
 *
 *   放在 WJZKernel/ 下靠 -I. 让三个平台都命中同一份, 保证布局一致。
 *
 * 只声明内核真正用到的东西 —— 全仓扫描结果:
 *   time_t          timer.c  (ts->tv_sec 的类型)
 *   struct timespec WJZKernel.h 的 timer_realtime 原型 + timer.c 实现
 * 其余 POSIX 时间接口 (localtime/mktime/strftime/clock_gettime) 内核
 * 一概不用, 所以这里不提供。
 */

#ifndef WJZKERNEL_TIME_H
#define WJZKERNEL_TIME_H

#include <stdint.h>

/* 秒数。用 64 位带符号, 与 POSIX/系统 time_t 对齐,
 * 这样 (time_t)total 这类显式转换在任何平台上都不会溢出。 */
typedef int64_t time_t;

/* 纳秒级时间戳。布局与 POSIX struct timespec 一致:
 * tv_sec  = 秒 (>= 0)
 * tv_nsec = 余下的纳秒, 取值 [0, 999999999] */
struct timespec {
    time_t tv_sec;
    long   tv_nsec;
};

#endif /* WJZKERNEL_TIME_H */
