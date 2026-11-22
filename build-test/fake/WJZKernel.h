/* 测试用的最小 WJZKernel.h (主机上跑 DHCP 单测) */
#ifndef WJZKERNEL_H
#define WJZKERNEL_H
#include <stdint.h>
#include <stddef.h>

uint64_t WJZKernel_timer_monotonic_ns(void);
void     WJZKernel_timer_sleep_ms(uint64_t ms);

#endif
