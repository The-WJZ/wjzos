/*
 * net.h — 网卡驱动 + 最小 TCP/IP 协议栈接口
 */

#ifndef WJZKERNEL_NET_H
#define WJZKERNEL_NET_H

#include <stdint.h>

/* ── 网卡层 (drivers/net.c) ──────────────────────────────────── */

int            WJZKernel_nic_init(void);
int            WJZKernel_nic_ready(void);
int            WJZKernel_nic_link_up(void);
const uint8_t *WJZKernel_nic_mac(void);
const char    *WJZKernel_nic_name(void);
const char    *WJZKernel_nic_diag(void);   /* 探测失败原因 / 未驱动的型号 */
int            WJZKernel_nic_send(const void *frame, int len);

/* 由 
et up 调用: 把已经初始化好的 Marvell 网卡交给协议栈 */
int            WJZKernel_nic_use_marvell(void);

/* 网卡换人之后同步 MAC / 就绪标志 */
void           WJZKernel_net_nic_attached(void);
void           WJZKernel_nic_poll(void);
void           WJZKernel_nic_poll_irq(void);

/* ── 协议栈入口 (net.c) ──────────────────────────────────────── */

void WJZKernel_net_input(const uint8_t *frame, int len);
int  WJZKernel_net_init(void);
int  WJZKernel_net_ready(void);
void WJZKernel_net_poll(void);

void        WJZKernel_net_get_ip(uint8_t ip[4]);
const char *WJZKernel_net_ip_str(void);
const char *WJZKernel_net_mac_str(void);

/* ── 地址配置 (DHCP / 静态) ──────────────────────────────────── */

void     WJZKernel_net_set_config(uint32_t ip, uint32_t mask,
                                  uint32_t gw, uint32_t dns);
uint32_t WJZKernel_net_my_ip(void);
uint32_t WJZKernel_net_gateway(void);
uint32_t WJZKernel_net_dns(void);
uint32_t WJZKernel_net_mask(void);

/* 没有 IP 时的原始发送 (DHCP 专用: 源 IP 可以是 0.0.0.0) */
int WJZKernel_net_send_raw(uint32_t src_ip, uint32_t dst_ip,
                           const uint8_t *dst_mac, uint8_t proto,
                           const uint8_t *payload, int len);

/* 本轮启动是否已经通过 DHCP 拿到过地址 (0 = 用的是静态回退地址) */
int WJZKernel_net_is_dhcp(void);

/* ── DHCP (dhcp.c) ──────────────────────────────────────────── */

/* 同步跑一次 DISCOVER/REQUEST。返回 0 = 拿到地址。 */
int      WJZKernel_dhcp_run(int timeout_ms);
void     WJZKernel_dhcp_input(const uint8_t *p, int len);
int      WJZKernel_dhcp_waiting(void);
uint32_t WJZKernel_dhcp_lease_seconds(void);

/* ── Marvell Yukon-2 识别 (drivers/marvell.c) ──────────────────
 * 只读识别: 芯片型号 / MAC / PHY 链路速率。不做 DMA 收发。 */
int            WJZKernel_mv_is_marvell(uint16_t vendor, uint16_t device);
int            WJZKernel_mv_identify(void);      /* 0 = 识别成功 */
int            WJZKernel_mv_link_up(void);      /* PHY/MAC 上电+自协商, 0 = 链路通 */

/* ── Marvell 收发包 (drivers/marvell_net.c) ───────────────────
 * 描述符环/状态环全部在 marvell_net.c; 这里只暴露网卡驱动接口。 */
int  WJZKernel_mv_net_init(void);
int  WJZKernel_mv_net_ready(void);
int  WJZKernel_mv_hw_send(const void *frame, int len);
void WJZKernel_mv_hw_poll(void);
int  WJZKernel_mv_start(void);          /* link_up + 描述符环 */
uintptr_t WJZKernel_mv_mmio_base(void);
int            WJZKernel_mv_present(void);
int            WJZKernel_mv_chip_id(void);
const uint8_t *WJZKernel_mv_mac(void);
const char    *WJZKernel_mv_name(void);
int            WJZKernel_mv_link(void);
int            WJZKernel_mv_speed(void);          /* 10/100/1000 */
int            WJZKernel_mv_duplex(void);         /* 0 未知, 1 半, 2 全 */
const char    *WJZKernel_mv_devname(uint16_t device);

int WJZKernel_net_ping(uint32_t ip, int timeout_ms, int *rtt_ms);
int WJZKernel_net_resolve(const char *name, uint32_t *ip, int timeout_ms);
int WJZKernel_net_parse_ip(const char *s, uint32_t *ip);
void WJZKernel_net_ip_to_str(uint32_t ip, char *out, int out_max);

/* 同一时间只支持一条 TCP 连接 (浏览器只需要一条) */
int  WJZKernel_net_tcp_connect(uint32_t ip, uint16_t port, int timeout_ms);
int  WJZKernel_net_tcp_send(const void *data, int len, int timeout_ms);
/* 返回 >0 = 读到的字节数, 0 = 超时/暂时没有, -1 = 对端已关闭 */
int  WJZKernel_net_tcp_recv(void *buf, int max, int timeout_ms);
void WJZKernel_net_tcp_close(void);

/* ── HTTP (http.c) ───────────────────────────────────────────── */

/* 返回 0 成功, <0 失败 (err 里放原因)。
 * out 是网页正文 (可能被截断), 自动处理 Content-Length / chunked。 */
int WJZKernel_http_get(const char *url, char *out, int out_max, int *out_len,
                       char *err, int err_max);

/* 从 http.c 拿一下最近一次响应的状态码 (调试用) */
int WJZKernel_http_last_status(void);

/* 流式下载: 正文按块交给 sink, 不占大缓冲。只支持 http:// + Content-Length。
 * on_start 拿总长度并准备落盘 (返回非 0 中止); on_data 返回非 0 中止。 */
typedef struct {
    int (*on_start)(int total, void *ud);
    int (*on_data)(const void *data, int len, void *ud);
    void *ud;
} WJZKernel_http_sink_t;

int WJZKernel_http_download(const char *url, const WJZKernel_http_sink_t *sink,
                            int *out_len, char *err, int err_max);

#endif
