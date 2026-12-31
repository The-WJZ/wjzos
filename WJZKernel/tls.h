/*
 * tls.h — 最小 TLS 1.2 客户端
 */

#ifndef WJZKERNEL_TLS_H
#define WJZKERNEL_TLS_H

#include <stdint.h>

/* 在已经建好的 TCP 连接上完成握手。host 用于 SNI。0 = 成功 */
int WJZKernel_tls_open(const char *host);
int WJZKernel_tls_ready(void);
/* 最近一次握手失败原因（含证书校验失败详情） */
const char *WJZKernel_tls_last_error(void);

/* 写一段应用数据 (自动分记录) */
int WJZKernel_tls_write(const void *data, int len);

/* 读应用数据: >0 字节数, -1 = 连接结束/出错。不返回 0 (内部会等) */
int WJZKernel_tls_read(void *buf, int max);

void WJZKernel_tls_close(void);

/* 打开后握手细节打到串口 */
void WJZKernel_tls_set_debug(int on);

#endif
