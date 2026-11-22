/*
 * dhcp_test.c — 在主机上验 DHCP 客户端的状态机与选项解析
 *
 * 做法: 提供一个假网卡, 在 send_raw 里按"服务器"的角色立即回包,
 * 然后检查 WJZKernel_net_set_config 收到的地址对不对。
 *
 * 编译: bash build-test/dhcp.sh
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "net.h"

/* ── 被测代码需要的桩 ─────────────────────────────────────── */

static uint8_t  g_mac[6] = { 0x02, 0x00, 0x00, 0x12, 0x34, 0x56 };
static uint64_t g_now_ns;
static int      g_send_count;
static int      g_inject_offer;
static int      g_inject_ack;
static int      g_expect_request;     /* 收到 REQUEST 时置位 */

static uint32_t g_cfg_ip, g_cfg_mask, g_cfg_gw, g_cfg_dns;
static int      g_cfg_calls;

int WJZKernel_nic_ready(void) { return 1; }
const uint8_t *WJZKernel_nic_mac(void) { return g_mac; }
const char *WJZKernel_nic_name(void) { return "fake0"; }
const char *WJZKernel_nic_diag(void) { return ""; }
int WJZKernel_nic_link_up(void) { return 1; }
void WJZKernel_nic_poll(void) { }

uint64_t WJZKernel_timer_monotonic_ns(void) { return g_now_ns; }
void WJZKernel_timer_sleep_ms(uint64_t ms) { g_now_ns += ms * 1000000ull; }

void WJZKernel_net_set_config(uint32_t ip, uint32_t mask,
                              uint32_t gw, uint32_t dns) {
    g_cfg_ip = ip; g_cfg_mask = mask; g_cfg_gw = gw; g_cfg_dns = dns;
    g_cfg_calls++;
}

/* 构造一个 BOOTREPLY, 注入给 DHCP 客户端 */
void WJZKernel_dhcp_input(const uint8_t *p, int len);

static uint32_t be32(uint32_t v) {
    return ((v & 0xFF) << 24) | ((v & 0xFF00) << 8) |
           ((v >> 8) & 0xFF00) | ((v >> 24) & 0xFF);
}

static void build_reply(uint8_t *buf, uint32_t xid, int type,
                        uint32_t yiaddr, uint32_t server,
                        uint32_t mask, uint32_t gw, uint32_t dns) {
    memset(buf, 0, 576);
    buf[0] = 2;             /* BOOTREPLY */
    buf[1] = 1;
    buf[2] = 6;
    uint32_t x = be32(xid);
    memcpy(buf + 4, &x, 4);
    uint32_t y = be32(yiaddr);
    memcpy(buf + 16, &y, 4);
    memcpy(buf + 28, g_mac, 6);
    uint8_t cookie[4] = { 0x63, 0x82, 0x53, 0x63 };
    memcpy(buf + 236, cookie, 4);

    int o = 240;
    buf[o++] = 53; buf[o++] = 1; buf[o++] = (uint8_t)type;
    buf[o++] = 54; buf[o++] = 4;
    uint32_t s = be32(server); memcpy(buf + o, &s, 4); o += 4;
    if (mask) { buf[o++] = 1; buf[o++] = 4; uint32_t v = be32(mask); memcpy(buf + o, &v, 4); o += 4; }
    if (gw)   { buf[o++] = 3; buf[o++] = 4; uint32_t v = be32(gw);   memcpy(buf + o, &v, 4); o += 4; }
    if (dns)  { buf[o++] = 6; buf[o++] = 4; uint32_t v = be32(dns);  memcpy(buf + o, &v, 4); o += 4; }
    buf[o++] = 51; buf[o++] = 4;
    uint32_t lease = be32(3600); memcpy(buf + o, &lease, 4); o += 4;
    buf[o++] = 255;
}

/* 从 DHCP 报文里取出 xid 和消息类型, 供假服务器判断 */
static uint32_t pkt_xid(const uint8_t *p) {
    return ((uint32_t)p[4] << 24) | ((uint32_t)p[5] << 16) |
           ((uint32_t)p[6] << 8) | p[7];
}

static int find_opt(const uint8_t *pkt, int len, int want) {
    int o = 240;
    while (o < len) {
        int opt = pkt[o++];
        if (opt == 255) break;
        if (opt == 0) continue;
        if (o >= len) break;
        int l = pkt[o++];
        if (opt == want && l >= 1) return pkt[o];
        o += l;
    }
    return -1;
}

/* 假网卡发送: 模拟 DHCP 服务器应答 */
static uint8_t g_reply[600];

int WJZKernel_net_send_raw(uint32_t src_ip, uint32_t dst_ip,
                           const uint8_t *dst_mac, uint8_t proto,
                           const uint8_t *payload, int len) {
    (void)src_ip; (void)dst_ip; (void)dst_mac; (void)proto;
    if (len < 240) return -1;
    const uint8_t *dhcp = payload + 8;     /* 跳过 UDP 头 */
    int dlen = len - 8;

    int type = find_opt(dhcp, dlen, 53);
    uint32_t xid = pkt_xid(dhcp);
    g_send_count++;

    if (type == 1 && g_inject_offer) {            /* DISCOVER -> OFFER */
        build_reply(g_reply, xid, 2, 0xC0A80132, 0xC0A80101,
                    0xFFFFFF00, 0xC0A80101, 0x08080808);
        WJZKernel_dhcp_input(g_reply, 576);
    } else if (type == 3 && g_inject_ack) {       /* REQUEST -> ACK */
        g_expect_request = 1;
        build_reply(g_reply, xid, 5, 0xC0A80132, 0xC0A80101,
                    0xFFFFFF00, 0xC0A80101, 0x08080808);
        WJZKernel_dhcp_input(g_reply, 576);
    }
    return 0;
}

/* ── 从 dhcp.c 复制过来的实现 (构建脚本会先 cp) ───────────── */

#include "dhcp_copy.c"

/* ── 测试 ─────────────────────────────────────────────────── */

static int failures;
static void check(const char *what, int ok) {
    printf("%s %s\n", ok ? "[ok]  " : "[FAIL]", what);
    if (!ok) failures++;
}

static void test_full_lease(void) {
    printf("\n== 用例 1: DISCOVER/OFFER/REQUEST/ACK 全流程 ==\n");
    g_send_count = 0; g_cfg_calls = 0; g_expect_request = 0;
    g_inject_offer = 1; g_inject_ack = 1;
    int rc = WJZKernel_dhcp_run(4000);
    check("dhcp_run 返回 0", rc == 0);
    check("发出了 DISCOVER 和 REQUEST", g_send_count >= 2);
    check("回包是 REQUEST", g_expect_request == 1);
    check("set_config 被调用一次", g_cfg_calls == 1);
    check("IP    = 192.168.1.50", g_cfg_ip == 0xC0A80132);
    check("掩码  = 255.255.255.0", g_cfg_mask == 0xFFFFFF00);
    check("网关  = 192.168.1.1", g_cfg_gw == 0xC0A80101);
    check("DNS   = 8.8.8.8", g_cfg_dns == 0x08080808);
}

static void test_no_server(void) {
    printf("\n== 用例 2: 没有任何服务器回应 (应超时失败, 不改配置) ==\n");
    g_send_count = 0; g_cfg_calls = 0;
    g_inject_offer = 0; g_inject_ack = 0;
    int rc = WJZKernel_dhcp_run(1200);
    check("返回 -1", rc == -1);
    check("没有改配置", g_cfg_calls == 0);
    check("确实重发过 DISCOVER", g_send_count >= 1);
}

static void test_wrong_xid(void) {
    printf("\n== 用例 3: xid 不匹配的包要被丢掉 ==\n");
    uint8_t bad[576];
    build_reply(bad, 0xDEADBEEF, 2, 0x01020304, 0x01020304,
                0xFFFFFF00, 0x01020304, 0x01010101);
    /* 用一个不可能命中的 xid 注入: 应被忽略 */
    WJZKernel_dhcp_input(bad, 576);
    check("坏包没有触发 offer 状态", g_got_offer == 0);

    uint8_t nak[576];
    build_reply(nak, 0xDEADBEEF, 6, 0, 0, 0, 0, 0);
    WJZKernel_dhcp_input(nak, 576);
    check("NAK 也不会让状态变脏", g_got_ack == 0);
}

int main(void) {
    test_full_lease();
    test_no_server();
    test_wrong_xid();
    printf("\n%s (%d 个失败)\n", failures ? "测试失败" : "全部通过", failures);
    return failures ? 1 : 0;
}
