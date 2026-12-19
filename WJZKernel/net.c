/*
 * net.c — 最小 TCP/IP 协议栈 (IPv4 + ARP + ICMP + UDP + TCP + DNS)
 *
 * 定位: 让浏览器能真的取回网页。只做客户端需要的部分, 不做分片重组、
 * 不做路由, 所有等待都是同步轮询 (net_poll)。
 *
 * 网络参数按 QEMU 用户态网络写死:
 *   本机 10.0.2.15/24   网关 10.0.2.2   DNS 10.0.2.3
 * 真实硬件上还需要 DHCP, 以后再补。
 */

#include "WJZKernel.h"
#include "net.h"
#include <stdint.h>
#include <string.h>

#define ETH_HDR      14
#define MAX_FRAME    1600
#define ARP_CACHE    8
#define TCP_RBUF     (256 * 1024)
#define DNS_BUF      768

#define IPPROTO_ICMP 1
#define IPPROTO_TCP  6
#define IPPROTO_UDP  17

#define TCP_FIN 0x01
#define TCP_SYN 0x02
#define TCP_RST 0x04
#define TCP_PSH 0x08
#define TCP_ACK 0x10

static uint8_t  g_my_mac[6];
static uint32_t g_my_ip;
static uint32_t g_mask;
static uint32_t g_gw;
static uint32_t g_dns;
static int      g_ready;
static int      g_is_dhcp;         /* 1 = 地址来自 DHCP */
static char     g_ip_str[16];

static uint16_t g_ip_id;
static uint16_t g_port_seq = 40000;

/* ── 小工具 ─────────────────────────────────────────────────── */

static inline uint16_t be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static inline uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static inline void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}

static inline void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v & 0xFF);
}

static int now_ms(void) {
    return (int)(WJZKernel_timer_monotonic_ns() / 1000000ull);
}

void WJZKernel_net_poll(void) {
    WJZKernel_nic_poll();
}

static uint32_t csum_add(uint32_t sum, const uint8_t *p, int n) {
    int i;
    for (i = 0; i + 1 < n; i += 2)
        sum += ((uint32_t)p[i] << 8) | p[i + 1];
    if (n & 1)
        sum += (uint32_t)p[n - 1] << 8;
    return sum;
}

static uint16_t csum_fold(uint32_t sum) {
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)(~sum & 0xFFFF);
}

static uint16_t ip_checksum(const uint8_t *h, int len) {
    return csum_fold(csum_add(0, h, len));
}

/* ── 链路层 ─────────────────────────────────────────────────── */

static int eth_send(const uint8_t *dst, uint16_t type,
                    const uint8_t *payload, int plen) {
    uint8_t frame[MAX_FRAME];
    if (ETH_HDR + plen > MAX_FRAME) return -1;
    memcpy(frame, dst, 6);
    memcpy(frame + 6, g_my_mac, 6);
    put16(frame + 12, type);
    memcpy(frame + ETH_HDR, payload, (size_t)plen);
    return WJZKernel_nic_send(frame, ETH_HDR + plen);
}

/* ── ARP ────────────────────────────────────────────────────── */

typedef struct {
    uint32_t ip;
    uint8_t  mac[6];
    int      valid;
    int      stamp;
} arp_entry_t;

static arp_entry_t g_arp[ARP_CACHE];

static arp_entry_t *arp_find(uint32_t ip) {
    for (int i = 0; i < ARP_CACHE; i++)
        if (g_arp[i].valid && g_arp[i].ip == ip) return &g_arp[i];
    return NULL;
}

static void arp_store(uint32_t ip, const uint8_t *mac) {
    int slot = -1, oldest = 0;
    for (int i = 0; i < ARP_CACHE; i++) {
        if (g_arp[i].valid && g_arp[i].ip == ip) { slot = i; break; }
        if (!g_arp[i].valid) { slot = i; break; }
        if (g_arp[i].stamp < g_arp[oldest].stamp) oldest = i;
    }
    if (slot < 0) slot = oldest;
    g_arp[slot].ip = ip;
    memcpy(g_arp[slot].mac, mac, 6);
    g_arp[slot].valid = 1;
    g_arp[slot].stamp = now_ms();
}

static void arp_send_request(uint32_t ip) {
    uint8_t pkt[28];
    uint8_t bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    put16(pkt + 0, 1);            /* htype: ethernet */
    put16(pkt + 2, 0x0800);       /* ptype: IPv4 */
    pkt[4] = 6;
    pkt[5] = 4;
    put16(pkt + 6, 1);            /* op: request */
    memcpy(pkt + 8, g_my_mac, 6);
    put32(pkt + 14, g_my_ip);
    memset(pkt + 18, 0, 6);
    put32(pkt + 24, ip);
    eth_send(bcast, 0x0806, pkt, 28);
}

static void arp_input(const uint8_t *p, int len) {
    if (len < 28) return;
    if (be16(p + 2) != 0x0800 || p[4] != 6 || p[5] != 4) return;
    uint16_t op = be16(p + 6);
    uint32_t sip = be32(p + 14);
    arp_store(sip, p + 8);

    if (op == 1 && be32(p + 24) == g_my_ip) {
        /* 有人问我们, 回一个 */
        uint8_t r[28];
        put16(r + 0, 1);
        put16(r + 2, 0x0800);
        r[4] = 6;
        r[5] = 4;
        put16(r + 6, 2);
        memcpy(r + 8, g_my_mac, 6);
        put32(r + 14, g_my_ip);
        memcpy(r + 18, p + 8, 6);
        put32(r + 24, sip);
        eth_send(p + 8, 0x0806, r, 28);
    }
}

static int arp_resolve(uint32_t ip, uint8_t *mac_out, int timeout_ms) {
    /* 网关和本机网段内的地址走同一条路; 别的地址交给网关转发 */
    uint32_t target = ip;
    if ((ip & g_mask) != (g_my_ip & g_mask)) target = g_gw;

    arp_entry_t *e = arp_find(target);
    if (e) { memcpy(mac_out, e->mac, 6); return 0; }

    int t0 = now_ms();
    while (now_ms() - t0 < timeout_ms) {
        arp_send_request(target);
        int t1 = now_ms();
        while (now_ms() - t1 < 300) {
            WJZKernel_nic_poll();
            e = arp_find(target);
            if (e) { memcpy(mac_out, e->mac, 6); return 0; }
            if (now_ms() - t0 >= timeout_ms) break;
        }
    }
    return -1;
}

/* ── IP ─────────────────────────────────────────────────────── */

static int ip_send_frame(uint32_t src, uint32_t dst, uint8_t proto,
                         const uint8_t *payload, int plen,
                         const uint8_t *dst_mac) {
    uint8_t pkt[MAX_FRAME];

    if (20 + plen > MAX_FRAME) return -1;
    uint8_t mac[6];
    if (dst_mac) {
        memcpy(mac, dst_mac, 6);
    } else if (arp_resolve(dst, mac, 1500) != 0) {
        return -2;
    }

    pkt[0] = 0x45;
    pkt[1] = 0;
    put16(pkt + 2, (uint16_t)(20 + plen));
    put16(pkt + 4, g_ip_id++);
    put16(pkt + 6, 0x4000);       /* DF */
    pkt[8] = 64;
    pkt[9] = proto;
    put16(pkt + 10, 0);
    put32(pkt + 12, src);
    put32(pkt + 16, dst);
    put16(pkt + 10, ip_checksum(pkt, 20));

    memcpy(pkt + 20, payload, (size_t)plen);
    return eth_send(mac, 0x0800, pkt, 20 + plen);
}

static int ip_send(uint32_t dst, uint8_t proto, const uint8_t *payload, int plen) {
    return ip_send_frame(g_my_ip, dst, proto, payload, plen, NULL);
}

/* DHCP 专用: 还没有 IP 的时候也要能发包 (源 0.0.0.0, 目的广播) */
int WJZKernel_net_send_raw(uint32_t src_ip, uint32_t dst_ip,
                           const uint8_t *dst_mac, uint8_t proto,
                           const uint8_t *payload, int len) {
    if (!g_ready) return -1;
    return ip_send_frame(src_ip, dst_ip, proto, payload, len, dst_mac);
}

/* ── ICMP ───────────────────────────────────────────────────── */

static volatile int g_ping_done;
static volatile uint16_t g_ping_seq;
static volatile int g_ping_stamp;

static void icmp_input(uint32_t src, const uint8_t *p, int len) {
    if (len < 8) return;
    uint8_t type = p[0];
    if (type == 0 && be16(p + 6) == g_ping_seq) {   /* echo reply */
        g_ping_done = 1;
        g_ping_stamp = now_ms();
        return;
    }
    if (type == 8) {                                 /* echo request: 回一个 */
        uint8_t r[64];
        if (len > (int)sizeof(r)) len = (int)sizeof(r);
        memcpy(r, p, (size_t)len);
        r[0] = 0;
        r[2] = r[3] = 0;
        put16(r + 2, csum_fold(csum_add(0, r, len)));
        ip_send(src, IPPROTO_ICMP, r, len);
    }
}

int WJZKernel_net_ping(uint32_t ip, int timeout_ms, int *rtt_ms) {
    uint8_t pkt[32];
    g_ping_seq++;
    g_ping_done = 0;
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 8;
    put16(pkt + 4, 0x1234);
    put16(pkt + 6, g_ping_seq);
    for (int i = 8; i < 32; i++) pkt[i] = (uint8_t)(i * 7);
    put16(pkt + 2, csum_fold(csum_add(0, pkt, 32)));

    int t0 = now_ms();
    if (ip_send(ip, IPPROTO_ICMP, pkt, 32) != 0) return -2;
    while (now_ms() - t0 < timeout_ms) {
        WJZKernel_nic_poll();
        if (g_ping_done) {
            if (rtt_ms) *rtt_ms = g_ping_stamp - t0;
            return 0;
        }
    }
    return -1;
}

/* ── UDP ────────────────────────────────────────────────────── */

static uint16_t g_dns_port;

static int udp_send(uint32_t dst, uint16_t sport, uint16_t dport,
                    const uint8_t *data, int len) {
    uint8_t pkt[MAX_FRAME];
    if (8 + len > MAX_FRAME) return -1;
    put16(pkt + 0, sport);
    put16(pkt + 2, dport);
    put16(pkt + 4, (uint16_t)(8 + len));
    put16(pkt + 6, 0);              /* checksum 可选, 填 0 */
    memcpy(pkt + 8, data, (size_t)len);
    return ip_send(dst, IPPROTO_UDP, pkt, 8 + len);
}

/* ── DNS ────────────────────────────────────────────────────── */

static volatile int g_dns_done;
static volatile int g_dns_ok;
static volatile uint32_t g_dns_ip;
static volatile uint16_t g_dns_id;

static int dns_skip_name(const uint8_t *p, int len, int off) {
    while (off < len) {
        uint8_t c = p[off];
        if (c == 0) return off + 1;
        if ((c & 0xC0) == 0xC0) return off + 2;
        off += 1 + c;
    }
    return -1;
}

static void dns_input(const uint8_t *p, int len) {
    if (len < 12) return;
    if (be16(p + 0) != g_dns_id) return;
    if (!(be16(p + 2) & 0x8000)) return;      /* 不是应答 */
    if (be16(p + 6) == 0) { g_dns_done = 1; g_dns_ok = 0; return; }

    uint16_t qd = be16(p + 4), an = be16(p + 6);
    int off = 12;
    for (int i = 0; i < qd; i++) {
        off = dns_skip_name(p, len, off);
        if (off < 0) return;
        off += 4;
    }
    for (int i = 0; i < an && off > 0 && off + 10 <= len; i++) {
        off = dns_skip_name(p, len, off);
        if (off < 0 || off + 10 > len) return;
        uint16_t type = be16(p + off);
        uint16_t rdlen = be16(p + off + 8);
        off += 10;
        if (off + rdlen > len) return;
        if (type == 1 && rdlen == 4) {
            g_dns_ip = be32(p + off);
            g_dns_ok = 1;
            g_dns_done = 1;
            return;
        }
        off += rdlen;
    }
    g_dns_done = 1;
}

int WJZKernel_net_parse_ip(const char *s, uint32_t *ip) {
    uint32_t v = 0;
    int part = 0, digits = 0;
    int val = 0;
    for (const char *p = s; ; p++) {
        if (*p >= '0' && *p <= '9') {
            val = val * 10 + (*p - '0');
            if (++digits > 3 || val > 255) return -1;
        } else if (*p == '.' || *p == 0) {
            if (!digits) return -1;
            v = (v << 8) | (uint32_t)val;
            part++;
            val = 0;
            digits = 0;
            if (*p == 0) break;
            if (part >= 4) return -1;
        } else {
            return -1;
        }
    }
    if (part != 4) return -1;
    *ip = v;
    return 0;
}

void WJZKernel_net_ip_to_str(uint32_t ip, char *out, int out_max) {
    if (out_max < 8) { if (out_max) out[0] = 0; return; }
    int n = 0;
    for (int i = 3; i >= 0; i--) {
        unsigned b = (ip >> (i * 8)) & 0xFF;
        char tmp[4];
        int k = 0;
        if (b == 0) tmp[k++] = '0';
        while (b) { tmp[k++] = (char)('0' + b % 10); b /= 10; }
        while (k > 0 && n < out_max - 1) out[n++] = tmp[--k];
        if (i && n < out_max - 1) out[n++] = '.';
    }
    out[n] = 0;
}

int WJZKernel_net_resolve(const char *name, uint32_t *ip, int timeout_ms) {
    if (WJZKernel_net_parse_ip(name, ip) == 0) return 0;

    uint8_t q[DNS_BUF];
    int n = 0;
    g_dns_id = (uint16_t)(now_ms() * 7 + 1234);
    put16(q, g_dns_id);
    put16(q + 2, 0x0100);          /* recursion desired */
    put16(q + 4, 1);               /* qdcount */
    put16(q + 6, 0);
    put16(q + 8, 0);
    put16(q + 10, 0);
    n = 12;

    const char *p = name;
    while (*p) {
        const char *dot = strchr(p, '.');
        int l = dot ? (int)(dot - p) : (int)strlen(p);
        if (l <= 0 || l > 63 || n + l + 6 > DNS_BUF) return -1;
        q[n++] = (uint8_t)l;
        memcpy(q + n, p, (size_t)l);
        n += l;
        if (!dot) break;
        p = dot + 1;
    }
    q[n++] = 0;
    put16(q + n, 1);               /* type A */
    put16(q + n + 2, 1);           /* class IN */
    n += 4;

    g_dns_done = 0;
    g_dns_ok = 0;
    g_dns_port = g_port_seq++;

    int t0 = now_ms();
    int last_tx = -1000;
    while (now_ms() - t0 < timeout_ms) {
        if (now_ms() - last_tx >= 600) {
            udp_send(g_dns, g_dns_port, 53, q, n);
            last_tx = now_ms();
        }
        WJZKernel_nic_poll();
        if (g_dns_done) {
            if (g_dns_ok) { *ip = g_dns_ip; return 0; }
            return -2;
        }
    }
    return -1;
}

/* ── TCP ────────────────────────────────────────────────────── */

typedef struct {
    int      active;
    int      connected;
    int      closed;
    uint32_t rip;
    uint16_t lport, rport;
    uint32_t snd_nxt;
    uint32_t snd_una;
    uint32_t rcv_nxt;
    uint8_t  rbuf[TCP_RBUF];
    int      rlen, rpos;
} tcp_conn_t;

static tcp_conn_t g_tcp;
static int g_tcp_seq = 1;

static int tcp_send_seg(uint32_t seq, uint32_t ack, uint8_t flags,
                        const uint8_t *data, int len) {
    uint8_t pkt[1500];
    if (20 + len > (int)sizeof(pkt)) return -1;

    put16(pkt + 0, g_tcp.lport);
    put16(pkt + 2, g_tcp.rport);
    put32(pkt + 4, seq);
    put32(pkt + 8, ack);
    pkt[12] = 0x50;                /* data offset 5, 高 4 位 */
    pkt[13] = flags;
    put16(pkt + 14, 8192);         /* window */
    put16(pkt + 16, 0);
    put16(pkt + 18, 0);
    if (len) memcpy(pkt + 20, data, (size_t)len);

    /* 伪首部校验和 */
    uint32_t sum = 0;
    uint8_t ph[12];
    put32(ph, g_my_ip);
    put32(ph + 4, g_tcp.rip);
    ph[8] = 0;
    ph[9] = IPPROTO_TCP;
    put16(ph + 10, (uint16_t)(20 + len));
    sum = csum_add(sum, ph, 12);
    sum = csum_add(sum, pkt, 20 + len);
    put16(pkt + 16, csum_fold(sum));

    return ip_send(g_tcp.rip, IPPROTO_TCP, pkt, 20 + len);
}

static void tcp_ack_now(void) {
    tcp_send_seg(g_tcp.snd_nxt, g_tcp.rcv_nxt, TCP_ACK, NULL, 0);
}

static void tcp_input(const uint8_t *ip, int len) {
    if (!g_tcp.active || len < 20) return;
    int ihl = (ip[0] & 0x0F) * 4;
    const uint8_t *t = ip + ihl;
    int tlen = len - ihl;
    if (tlen < 20) return;

    if (be16(t + 0) != g_tcp.rport || be16(t + 2) != g_tcp.lport) return;

    int off = (t[12] >> 4) * 4;
    if (off < 20 || off > tlen) return;
    uint8_t flags = t[13];
    uint32_t seq = be32(t + 4);
    uint32_t ack = be32(t + 8);
    int seglen = tlen - off;

    if (flags & TCP_RST) {
        g_tcp.closed = 1;
        g_tcp.connected = 0;
        return;
    }

    if ((flags & TCP_SYN) && (flags & TCP_ACK)) {
        if (!g_tcp.connected) {
            g_tcp.snd_una = ack;
            g_tcp.rcv_nxt = seq + 1;
            g_tcp.connected = 1;
            tcp_ack_now();
        }
        return;
    }

    if (flags & TCP_ACK) {
        if ((int32_t)(ack - g_tcp.snd_una) > 0) g_tcp.snd_una = ack;
    }

    if (seglen > 0) {
        if (seq == g_tcp.rcv_nxt) {
            int space = TCP_RBUF - g_tcp.rlen;
            int take = seglen < space ? seglen : space;
            if (take > 0) {
                memcpy(g_tcp.rbuf + g_tcp.rlen, t + off, (size_t)take);
                g_tcp.rlen += take;
            }
            /* 缓冲塞不下时只确认真正收下的字节数: 以前不管收没收到都把
             * rcv_nxt 推满, 等于替对端确认了被丢掉的数据, 下载会静默缺一段。 */
            g_tcp.rcv_nxt = seq + (uint32_t)take;
            tcp_ack_now();
        } else if ((int32_t)(seq - g_tcp.rcv_nxt) < 0) {
            tcp_ack_now();               /* 重复段 */
        }
        /* 乱序段直接丢掉: 局域网上极少发生 */
    }

    if (flags & TCP_FIN) {
        /* 只有 FIN 落在已收到的数据末尾才算真的结束。
         * 以前不管顺序直接 closed, 中间丢过段时会把还没收到的数据
         * 一起"确认"掉, 下载就在 90% 处报连接中断。 */
        uint32_t end = seq + (uint32_t)seglen;
        if (end == g_tcp.rcv_nxt) {
            g_tcp.rcv_nxt = end + 1;
            g_tcp.closed = 1;
        }
        tcp_ack_now();
    }
}

int WJZKernel_net_tcp_connect(uint32_t ip, uint16_t port, int timeout_ms) {
    memset(&g_tcp, 0, sizeof(g_tcp));
    g_tcp.active = 1;
    g_tcp.rip = ip;
    g_tcp.rport = port;
    g_tcp.lport = g_port_seq++;
    uint32_t isn = (uint32_t)(now_ms() * 100000) + (uint32_t)(g_tcp_seq++ * 7919);
    g_tcp.snd_una = isn;
    g_tcp.snd_nxt = isn + 1;
    g_tcp.rcv_nxt = 0;

    int t0 = now_ms();
    int last_tx = -1000;
    while (now_ms() - t0 < timeout_ms) {
        if (!g_tcp.connected && now_ms() - last_tx >= 600) {
            /* 重传必须用同一个序号, 否则对端记住的 rcv_nxt 会对不上 */
            tcp_send_seg(isn, 0, TCP_SYN, NULL, 0);
            last_tx = now_ms();
        }
        WJZKernel_nic_poll();
        if (g_tcp.connected) return 0;
        if (g_tcp.closed) return -2;
    }
    g_tcp.active = 0;
    return -1;
}

int WJZKernel_net_tcp_send(const void *data, int len, int timeout_ms) {
    const uint8_t *p = (const uint8_t *)data;
    if (!g_tcp.active || !g_tcp.connected) return -1;

    while (len > 0) {
        int chunk = len > 1000 ? 1000 : len;
        uint32_t seq = g_tcp.snd_nxt;
        int ok = -1;
        for (int attempt = 0; attempt < 3 && ok != 0; attempt++) {
            if (tcp_send_seg(seq, g_tcp.rcv_nxt, TCP_ACK | TCP_PSH, p, chunk) != 0)
                return -2;
            g_tcp.snd_nxt = seq + (uint32_t)chunk;

            int t0 = now_ms();
            while (now_ms() - t0 < timeout_ms) {
                WJZKernel_nic_poll();
                if ((int32_t)(g_tcp.snd_una - g_tcp.snd_nxt) >= 0) { ok = 0; break; }
                if (g_tcp.closed) return -3;
            }
        }
        if (ok != 0) return -1;
        p += chunk;
        len -= chunk;
    }
    return 0;
}

int WJZKernel_net_tcp_recv(void *buf, int max, int timeout_ms) {
    if (!g_tcp.active) return -1;

    int t0 = now_ms();
    for (;;) {
        if (g_tcp.rpos < g_tcp.rlen) {
            int n = g_tcp.rlen - g_tcp.rpos;
            if (n > max) n = max;
            memcpy(buf, g_tcp.rbuf + g_tcp.rpos, (size_t)n);
            g_tcp.rpos += n;
            if (g_tcp.rpos == g_tcp.rlen) { g_tcp.rpos = g_tcp.rlen = 0; }
            return n;
        }
        if (g_tcp.closed) return -1;
        if (now_ms() - t0 >= timeout_ms) return 0;
        WJZKernel_nic_poll();
    }
}

void WJZKernel_net_tcp_close(void) {
    if (!g_tcp.active) return;
    if (g_tcp.connected) {
        for (int i = 0; i < 2; i++) {
            tcp_send_seg(g_tcp.snd_nxt, g_tcp.rcv_nxt, TCP_FIN | TCP_ACK, NULL, 0);
            g_tcp.snd_nxt++;
            int t0 = now_ms();
            while (now_ms() - t0 < 100) {
                WJZKernel_nic_poll();
                if (g_tcp.closed) break;
            }
        }
    }
    g_tcp.active = 0;
}

/* ── IP 分发 ────────────────────────────────────────────────── */

static void ip_input(const uint8_t *p, int len) {
    if (len < 20 || (p[0] >> 4) != 4) return;
    int ihl = (p[0] & 0x0F) * 4;
    if (ihl < 20 || ihl > len) return;
    int total = be16(p + 2);
    if (total > len) total = len;
    uint32_t dst = be32(p + 16);
    /* DHCP 期间我们还没有 IP, 服务器可能把 OFFER 发到"将要分配的地址"、
     * 255.255.255.255 或 0.0.0.0, 这时不能按"目的 IP 不是本机"丢掉。 */
    if (dst != g_my_ip && dst != 0xFFFFFFFFu && !WJZKernel_dhcp_waiting()) return;

    uint8_t proto = p[9];
    const uint8_t *payload = p + ihl;
    int plen = total - ihl;

    if (proto == IPPROTO_ICMP) icmp_input(be32(p + 12), payload, plen);
    else if (proto == IPPROTO_UDP && plen >= 8) {
        uint16_t sport = be16(payload);
        uint16_t dport = be16(payload + 2);
        if (dport == 68 || sport == 67) {
            WJZKernel_dhcp_input(payload + 8, plen - 8);
        } else if (sport == 53 && dport == g_dns_port) {
            dns_input(payload + 8, plen - 8);
        }
    } else if (proto == IPPROTO_TCP) {
        tcp_input(p, total);
    }
}

void WJZKernel_net_input(const uint8_t *f, int len) {
    if (len < ETH_HDR) return;
    /* 只收发给本机/广播的帧 */
    if (memcmp(f, g_my_mac, 6) != 0 && f[0] != 0xFF && !(f[0] & 1)) return;

    uint16_t type = be16(f + 12);
    if (type == 0x0806) arp_input(f + ETH_HDR, len - ETH_HDR);
    else if (type == 0x0800) ip_input(f + ETH_HDR, len - ETH_HDR);
}

/* ── 初始化 / 查询 ──────────────────────────────────────────── */

int WJZKernel_net_init(void) {
    int rc = WJZKernel_nic_init();
    if (rc != 0) return rc;

    memcpy(g_my_mac, WJZKernel_nic_mac(), 6);

    /* 先放一份 QEMU 用户态网络的默认地址。
     * 这样即使 DHCP 没跑通, 在 `-netdev user` 下浏览器依然能用
     * (slirp 的固定网段就是 10.0.2.0/24)。真机/DHCP 环境下面
     * 会被 WJZKernel_dhcp_run() 覆盖掉。 */
    g_my_ip = (10u << 24) | (0u << 16) | (2u << 8) | 15u;
    g_mask  = 0xFFFFFF00u;
    g_gw    = (10u << 24) | (0u << 16) | (2u << 8) | 2u;
    g_dns   = (10u << 24) | (0u << 16) | (2u << 8) | 3u;
    WJZKernel_net_ip_to_str(g_my_ip, g_ip_str, sizeof(g_ip_str));
    g_ready = 1;

    /* 真的去要一个地址。超时 4 秒: 拉不到也不影响开机。 */
    if (WJZKernel_dhcp_run(4000) == 0) g_is_dhcp = 1;

    return 0;
}

void WJZKernel_net_set_config(uint32_t ip, uint32_t mask,
                              uint32_t gw, uint32_t dns) {
    if (ip)   g_my_ip = ip;
    if (mask) g_mask = mask;
    g_gw = gw;
    g_dns = dns ? dns : gw;
    WJZKernel_net_ip_to_str(g_my_ip, g_ip_str, sizeof(g_ip_str));
}

/* 外部驱动 (Marvell 等) 接管网卡后调用: 同步 MAC 并标记就绪。
 * 地址仍走 DHCP, 所以这里不碰 IP/网关。 */
void WJZKernel_net_nic_attached(void) {
    const uint8_t *m = WJZKernel_nic_mac();
    if (m) memcpy(g_my_mac, m, 6);
    g_ready = 1;
}

uint32_t WJZKernel_net_my_ip(void)  { return g_my_ip; }
uint32_t WJZKernel_net_gateway(void) { return g_gw; }
uint32_t WJZKernel_net_dns(void)     { return g_dns; }
uint32_t WJZKernel_net_mask(void)    { return g_mask; }
int      WJZKernel_net_is_dhcp(void) { return g_is_dhcp; }

int WJZKernel_net_ready(void) {
    return g_ready;
}

void WJZKernel_net_get_ip(uint8_t ip[4]) {
    ip[0] = (uint8_t)(g_my_ip >> 24);
    ip[1] = (uint8_t)(g_my_ip >> 16);
    ip[2] = (uint8_t)(g_my_ip >> 8);
    ip[3] = (uint8_t)(g_my_ip);
}

const char *WJZKernel_net_ip_str(void) {
    return g_ip_str;
}

const char *WJZKernel_net_mac_str(void) {
    static char out[18];
    static const char hex[] = "0123456789abcdef";
    int n = 0;
    for (int i = 0; i < 6; i++) {
        if (i) out[n++] = ':';
        out[n++] = hex[g_my_mac[i] >> 4];
        out[n++] = hex[g_my_mac[i] & 15];
    }
    out[n] = 0;
    return out;
}
