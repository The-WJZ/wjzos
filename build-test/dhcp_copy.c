/*
 * dhcp.c — 最小 DHCP 客户端
 *
 * 之前的协议栈把地址写死成 QEMU 用户态网络的那一套 (10.0.2.15/24,
 * 网关 10.0.2.2, DNS 10.0.2.3), 在真机上插网线永远不通 —— 因为真实网络
 * 里没有 10.0.2.x 这一段, 也没有人替你做地址转换。
 *
 * 这里实现 DHCP 的最小客户端 (RFC 2131):
 *   1. 广播 DHCPDISCOVER        0.0.0.0:68 -> 255.255.255.255:67
 *   2. 收 DHCPOFFER             (里面带服务器给出的 IP / 掩码 / 网关 / DNS)
 *   3. 广播 DHCPREQUEST         确认要这个地址
 *   4. 收 DHCPACK               配置生效
 *
 * 全程同步轮询 (WJZKernel_nic_poll), 不用中断, 失败不致命。
 * 拿到地址后写回 net.c 的全局配置; 拿不到就保持原来的静态配置。
 */

#include "WJZKernel.h"
#include "net.h"
#include <stdint.h>
#include <string.h>

#define DHCP_CLIENT_PORT 68
#define DHCP_SERVER_PORT 67
#define DHCP_MAGIC       0x63825363u
#define DHCP_BUF         576

#define DHCPDISCOVER 1
#define DHCPOFFER    2
#define DHCPREQUEST  3
#define DHCPDECLINE  4
#define DHCPACK      5
#define DHCPNAK      6

typedef struct {
    uint8_t  op, htype, hlen, hops;
    uint32_t xid;
    uint16_t secs, flags;
    uint32_t ciaddr, yiaddr, siaddr, giaddr;
    uint8_t  chaddr[16];
    uint8_t  sname[64];
    uint8_t  file[128];
    uint32_t magic;                 /* 注意: 网络序写入, 这里只是占位 */
} __attribute__((packed)) dhcp_hdr_t;

/* 一次交互的状态 */
static uint32_t g_xid;
static uint32_t g_offered_ip;
static uint32_t g_server_ip;
static uint32_t g_mask;
static uint32_t g_gw;
static uint32_t g_dns;
static uint32_t g_lease_sec;
static int      g_got_offer;
static int      g_got_ack;
static int      g_waiting;          /* DHCP 进行中: net.c 据此放宽收包过滤 */

int WJZKernel_dhcp_waiting(void) {
    return g_waiting;
}

/* ═══════════════════════════════════════════════════════════════
 *  组包
 * ═══════════════════════════════════════════════════════════════ */

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}
static uint32_t get_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static int build(uint8_t *buf, int type, int with_request) {
    memset(buf, 0, DHCP_BUF);

    dhcp_hdr_t *h = (dhcp_hdr_t *)buf;
    h->op = 1;              /* BOOTREQUEST */
    h->htype = 1;           /* Ethernet */
    h->hlen = 6;
    h->hops = 0;
    put_be32(buf + 4, g_xid);
    /* flags = 0x8000: 要求服务器广播回复 (我们还没有 IP, 收不了单播) */
    buf[10] = 0x80;
    buf[11] = 0x00;
    memcpy(buf + 28, WJZKernel_nic_mac(), 6);
    put_be32(buf + 236, DHCP_MAGIC);

    int o = 240;
    buf[o++] = 53; buf[o++] = 1; buf[o++] = (uint8_t)type;   /* message type */

    /* 请求的参数: 子网掩码 / 路由 / DNS / 域名 / 租期 */
    buf[o++] = 55; buf[o++] = 5;
    buf[o++] = 1; buf[o++] = 3; buf[o++] = 6; buf[o++] = 15; buf[o++] = 51;

    if (with_request) {
        buf[o++] = 50; buf[o++] = 4;
        put_be32(buf + o, g_offered_ip);
        o += 4;
        buf[o++] = 54; buf[o++] = 4;
        put_be32(buf + o, g_server_ip);
        o += 4;
    }

    buf[o++] = 255;         /* end */
    return o;
}

/* UDP 头 + 交给 IP 层 */
static int send_dhcp(const uint8_t *payload, int len) {
    uint8_t udp[600];
    if (len + 8 > (int)sizeof(udp)) return -1;
    udp[0] = (uint8_t)(DHCP_CLIENT_PORT >> 8);
    udp[1] = (uint8_t)(DHCP_CLIENT_PORT & 0xFF);
    udp[2] = 0;             /* dest port 67 */
    udp[3] = DHCP_SERVER_PORT;
    udp[4] = (uint8_t)((len + 8) >> 8);
    udp[5] = (uint8_t)((len + 8) & 0xFF);
    udp[6] = 0;             /* checksum 0 = 不校验 (IPv4 允许) */
    udp[7] = 0;
    memcpy(udp + 8, payload, (size_t)len);

    static const uint8_t bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    return WJZKernel_net_send_raw(0, 0xFFFFFFFFu, bcast, 17, udp, len + 8);
}

/* ═══════════════════════════════════════════════════════════════
 *  解包
 * ═══════════════════════════════════════════════════════════════ */

void WJZKernel_dhcp_input(const uint8_t *p, int len) {
    if (len < 240) return;
    if (p[0] != 2) return;                          /* BOOTREPLY */
    if (get_be32(p + 4) != g_xid) return;           /* 不是我们这一轮 */
    if (get_be32(p + 236) != DHCP_MAGIC) return;
    if (memcmp(p + 28, WJZKernel_nic_mac(), 6) != 0) return;

    int type = 0;
    uint32_t mask = 0, gw = 0, dns = 0, server = 0, lease = 0;

    int o = 240;
    while (o < len) {
        uint8_t opt = p[o++];
        if (opt == 255) break;
        if (opt == 0) continue;                     /* pad */
        if (o >= len) break;
        int l = p[o++];
        if (l <= 0 || o + l > len) break;
        const uint8_t *v = p + o;
        switch (opt) {
        case 53: if (l >= 1) type = v[0]; break;
        case 54: if (l >= 4) server = get_be32(v); break;
        case 1:  if (l >= 4) mask = get_be32(v); break;
        case 3:  if (l >= 4) gw = get_be32(v); break;
        case 6:  if (l >= 4) dns = get_be32(v); break;
        case 51: if (l >= 4) lease = get_be32(v); break;
        default: break;
        }
        o += l;
    }

    uint32_t yiaddr = get_be32(p + 16);

    if (type == DHCPOFFER) {
        if (yiaddr) g_offered_ip = yiaddr;
        if (server) g_server_ip = server;
        if (mask) g_mask = mask;
        if (gw)   g_gw = gw;
        if (dns)  g_dns = dns;
        if (lease) g_lease_sec = lease;
        g_got_offer = 1;
        return;
    }
    if (type == DHCPACK) {
        if (yiaddr) g_offered_ip = yiaddr;
        if (server) g_server_ip = server;
        if (mask) g_mask = mask;
        if (gw)   g_gw = gw;
        if (dns)  g_dns = dns;
        if (lease) g_lease_sec = lease;
        g_got_ack = 1;
        return;
    }
    if (type == DHCPNAK) {
        g_got_offer = 0;
        g_got_ack = 0;
        return;
    }
}

/* ═══════════════════════════════════════════════════════════════
 *  主流程
 * ═══════════════════════════════════════════════════════════════ */

static int wait_ms(int ms) {
    /* 轮询等待: 网络都是同步的, 不能真的 sleep 掉 */
    uint64_t t0 = WJZKernel_timer_monotonic_ns();
    uint64_t want = (uint64_t)ms * 1000000ull;
    while (WJZKernel_timer_monotonic_ns() - t0 < want) {
        WJZKernel_nic_poll();
        WJZKernel_timer_sleep_ms(1);
    }
    return 0;
}

/* 返回 0 = 成功拿到地址; <0 = 失败 (保持原配置) */
int WJZKernel_dhcp_run(int timeout_ms) {
    if (!WJZKernel_nic_ready()) return -1;

    g_got_offer = 0;
    g_got_ack = 0;
    g_offered_ip = 0;
    g_server_ip = 0;
    g_mask = 0;
    g_gw = 0;
    g_dns = 0;
    g_lease_sec = 0;

    /* 随机 xid: 用 MAC + 当前时间凑一个, 不必强随机 */
    uint64_t now = WJZKernel_timer_monotonic_ns();
    const uint8_t *mac = WJZKernel_nic_mac();
    g_xid = (uint32_t)(now ^ ((uint64_t)mac[2] << 24) ^
                       ((uint64_t)mac[3] << 16) ^ ((uint64_t)mac[5] << 8));
    if (!g_xid) g_xid = 0x12345678u;

    g_waiting = 1;

    uint8_t buf[DHCP_BUF];
    int len = build(buf, DHCPDISCOVER, 0);

    int elapsed = 0;
    int rc = -1;

    /* ── 阶段一: DISCOVER → OFFER ── */
    while (elapsed < timeout_ms) {
        send_dhcp(buf, len);
        int slice = 0;
        while (slice < 1000 && elapsed < timeout_ms) {
            wait_ms(50);
            slice += 50;
            elapsed += 50;
            if (g_got_offer) break;
        }
        if (g_got_offer) break;
    }

    if (g_got_offer) {
        /* ── 阶段二: REQUEST → ACK ── */
        if (!g_mask) g_mask = 0xFFFFFF00u;          /* 服务器没给就按 /24 */
        len = build(buf, DHCPREQUEST, 1);
        int elapsed2 = 0;
        while (elapsed2 < 3000) {
            send_dhcp(buf, len);
            int slice = 0;
            while (slice < 1000 && elapsed2 < 3000) {
                wait_ms(50);
                slice += 50;
                elapsed2 += 50;
                if (g_got_ack) break;
            }
            if (g_got_ack) break;
        }
        if (g_got_ack && g_offered_ip) {
            if (!g_dns) g_dns = g_gw;
            WJZKernel_net_set_config(g_offered_ip, g_mask, g_gw, g_dns);
            rc = 0;
        }
    }

    g_waiting = 0;
    return rc;
}

uint32_t WJZKernel_dhcp_lease_seconds(void) {
    return g_lease_sec;
}
