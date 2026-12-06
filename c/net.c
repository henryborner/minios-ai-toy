/* MiniOS 2.0 lightweight polling network stack: Ethernet + ARP + IPv4 + ICMP + UDP (MIT). */
#include "net.h"
#include "e1000.h"
#include "pci.h"

extern unsigned int kernel_ticks(void);
extern void kernel_net_idle(void);

#define NET_ETH_ARP 0x0806u
#define NET_ETH_IP  0x0800u
#define NET_IP_ICMP 1u
#define NET_IP_TCP  6u
#define NET_IP_UDP  17u
#define NET_DNS_DEFAULT 0x0A000203u /* 10.0.2.3 (QEMU SLIRP DNS) */
#define NET_TCP_MAX     2u
#define NET_TCP_RX_CAP  8192u
#define TCP_FL_FIN      0x01u
#define TCP_FL_SYN      0x02u
#define TCP_FL_RST      0x04u
#define TCP_FL_PSH      0x08u
#define TCP_FL_ACK      0x10u
#define TCP_ST_CLOSED      0u
#define TCP_ST_SYN_SENT    1u
#define TCP_ST_ESTABLISHED 2u
#define TCP_ST_CLOSE_WAIT  3u
#define TCP_ST_FIN_WAIT    4u

#define NET_FRAME_MAX 1600u
#define NET_ARP_SLOTS 8u

struct net_arp_entry {
    unsigned int ip;
    unsigned char mac[6];
    unsigned char valid;
    unsigned char pad;
};

/* File-scope frame buffers (no large stack arrays / VLA). */
static unsigned char net_tx_buf[NET_FRAME_MAX];
static unsigned char net_rx_buf[NET_FRAME_MAX];
static unsigned char net_scratch[64];
static unsigned char net_udp_buf[1408];
static unsigned char net_tcp_tx[1460];
static unsigned char net_dns_q[280];
static unsigned char net_dns_r[512];

struct net_tcp_conn {
    unsigned char in_use;
    unsigned char state;
    unsigned char peer_fin;
    unsigned char peer_rst;
    unsigned char dst_mac[6];
    unsigned short src_port;
    unsigned short dst_port;
    unsigned int dst_ip;
    unsigned int owner_pid;
    unsigned int snd_una;
    unsigned int snd_nxt;
    unsigned int rcv_nxt;
    unsigned int last_win;
    unsigned int rx_head;
    unsigned int rx_tail;
    unsigned int rx_cnt;
    unsigned char rx_buf[NET_TCP_RX_CAP];
};
static struct net_tcp_conn net_tcps[NET_TCP_MAX];
static unsigned short net_ephemeral_port = 49152u;
static void net_tcp_handle(unsigned int src_ip, const unsigned char *tcp, unsigned int tcp_len);

static unsigned int net_ip = 0x0A00020Fu;      /* 10.0.2.15 */
static unsigned int net_gw = 0x0A000202u;      /* 10.0.2.2  */
static unsigned int net_mask = 0xFFFFFF00u;    /* 255.255.255.0 */
static unsigned char net_mac[6];
static unsigned int net_present = 0u;
static unsigned int net_link = 0u;
static unsigned int net_ip_id = 0u;
static unsigned int net_ping_seq = 0u;
static unsigned int net_arp_rr = 0u;
static struct net_arp_entry net_arp_tab[NET_ARP_SLOTS];

static void net_dispatch(const unsigned char *f, unsigned int len);
static void net_handle_ip(const unsigned char *f, unsigned int len);
static void net_icmp_handle(const unsigned char *f, unsigned int src_ip,
                            const unsigned char *ip, unsigned int ihl,
                            unsigned int icmp_len);

static unsigned int net_rd16(const unsigned char *p)
{
    return ((unsigned int)p[0] << 8) | (unsigned int)p[1];
}

static unsigned int net_rd32(const unsigned char *p)
{
    return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) |
           ((unsigned int)p[2] << 8) | (unsigned int)p[3];
}

static void net_wr16(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)(v & 0xFFu);
}

static void net_wr32(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)((v >> 16) & 0xFFu);
    p[2] = (unsigned char)((v >> 8) & 0xFFu);
    p[3] = (unsigned char)(v & 0xFFu);
}

static void net_zero(unsigned char *p, unsigned int n)
{
    unsigned int i;
    for (i = 0u; i < n; i++) p[i] = 0u;
}

static void net_mac_copy(unsigned char *d, const unsigned char *s)
{
    unsigned int i;
    for (i = 0u; i < 6u; i++) d[i] = s[i];
}

/* RFC 1071 16-bit one's complement checksum. */
static unsigned int net_cksum(const unsigned char *p, unsigned int len)
{
    unsigned int sum = 0u;
    while (len > 1u) {
        sum += ((unsigned int)p[0] << 8) | (unsigned int)p[1];
        p += 2;
        len -= 2u;
    }
    if (len != 0u) sum += (unsigned int)p[0] << 8;
    while ((sum >> 16) != 0u) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (~sum) & 0xFFFFu;
}

static int net_arp_lookup(unsigned int ip, unsigned char *out)
{
    unsigned int i;
    for (i = 0u; i < NET_ARP_SLOTS; i++) {
        if (net_arp_tab[i].valid != 0u && net_arp_tab[i].ip == ip) {
            net_mac_copy(out, net_arp_tab[i].mac);
            return 1;
        }
    }
    return 0;
}

static void net_arp_store(unsigned int ip, const unsigned char *mac)
{
    unsigned int i;
    for (i = 0u; i < NET_ARP_SLOTS; i++) {
        if (net_arp_tab[i].valid != 0u && net_arp_tab[i].ip == ip) {
            net_mac_copy(net_arp_tab[i].mac, mac);
            return;
        }
    }
    for (i = 0u; i < NET_ARP_SLOTS; i++) {
        if (net_arp_tab[i].valid == 0u) {
            net_arp_tab[i].ip = ip;
            net_mac_copy(net_arp_tab[i].mac, mac);
            net_arp_tab[i].valid = 1u;
            return;
        }
    }
    i = net_arp_rr;
    net_arp_rr = (net_arp_rr + 1u) % NET_ARP_SLOTS;
    net_arp_tab[i].ip = ip;
    net_mac_copy(net_arp_tab[i].mac, mac);
    net_arp_tab[i].valid = 1u;
}

static void net_arp_send_req(unsigned int target_ip)
{
    unsigned char *o = net_tx_buf;
    unsigned int i;
    net_zero(o, 42u);
    for (i = 0u; i < 6u; i++) o[i] = 0xFFu;      /* broadcast */
    net_mac_copy(o + 6, net_mac);
    net_wr16(o + 12, NET_ETH_ARP);
    net_wr16(o + 14, 1u);                         /* htype */
    net_wr16(o + 16, NET_ETH_IP);                 /* ptype */
    o[18] = 6u;
    o[19] = 4u;
    net_wr16(o + 20, 1u);                         /* request */
    net_mac_copy(o + 22, net_mac);
    net_wr32(o + 28, net_ip);
    net_zero(o + 32, 6u);
    net_wr32(o + 38, target_ip);
    (void)e1000_send(o, 42u);
}

static void net_arp_reply(const unsigned char *req, unsigned int sender_ip)
{
    unsigned char *o = net_tx_buf;
    net_zero(o, 42u);
    net_mac_copy(o, req + 22);
    net_mac_copy(o + 6, net_mac);
    net_wr16(o + 12, NET_ETH_ARP);
    net_wr16(o + 14, 1u);
    net_wr16(o + 16, NET_ETH_IP);
    o[18] = 6u;
    o[19] = 4u;
    net_wr16(o + 20, 2u);                         /* reply */
    net_mac_copy(o + 22, net_mac);
    net_wr32(o + 28, net_ip);
    net_mac_copy(o + 32, req + 22);
    net_wr32(o + 38, sender_ip);
    (void)e1000_send(o, 42u);
}

static int net_emit_ip(const unsigned char *dst_mac, unsigned int src_ip,
                       unsigned int dst_ip, unsigned int proto,
                       const unsigned char *data, unsigned int dlen)
{
    unsigned char *o = net_tx_buf;
    unsigned int i;
    net_mac_copy(o, dst_mac);
    net_mac_copy(o + 6, net_mac);
    net_wr16(o + 12, NET_ETH_IP);
    o[14] = 0x45u;
    o[15] = 0u;
    net_wr16(o + 16, 20u + dlen);
    net_wr16(o + 18, net_ip_id & 0xFFFFu);
    net_ip_id++;
    net_wr16(o + 20, 0u);
    o[22] = 64u;
    o[23] = (unsigned char)proto;
    net_wr16(o + 24, 0u);
    net_wr32(o + 26, src_ip);
    net_wr32(o + 30, dst_ip);
    net_wr16(o + 24, net_cksum(o + 14, 20u));
    for (i = 0u; i < dlen; i++) o[34u + i] = data[i];
    return e1000_send(o, 34u + dlen);
}

static unsigned int net_ms_to_ticks(unsigned int ms)
{
    unsigned int t;
    if (ms == 0u) return 1u;
    if (ms > 10000u) ms = 10000u;
    t = (ms + 9u) / 10u;
    return t ? t : 1u;
}

static int net_arp_resolve(unsigned int ip, unsigned int timeout_ms, unsigned char *out_mac)
{
    unsigned int t0;
    unsigned int len;
    unsigned int wait_ticks = net_ms_to_ticks(timeout_ms);
    unsigned int idle_spins = 0u;
    if (net_arp_lookup(ip, out_mac)) return 1;
    net_arp_send_req(ip);
    t0 = kernel_ticks();
    while ((kernel_ticks() - t0) < wait_ticks) {
        len = (unsigned int)e1000_recv(net_rx_buf, NET_FRAME_MAX);
        if (len != 0u) {
            idle_spins = 0u;
            net_dispatch(net_rx_buf, len);
            if (net_arp_lookup(ip, out_mac)) return 1;
        } else {
            idle_spins++;
            if (idle_spins >= 64u) {
                idle_spins = 0u;
                kernel_net_idle();
            }
        }
    }
    return 0;
}

static unsigned int net_next_hop(unsigned int dst_ip)
{
    if ((dst_ip & net_mask) == (net_ip & net_mask)) return dst_ip;
    return net_gw;
}

static void net_dispatch(const unsigned char *f, unsigned int len)
{
    unsigned int et;
    unsigned int op;
    if (len < 14u) return;
    et = net_rd16(f + 12);
    if (et == NET_ETH_ARP) {
        if (len < 42u) return;
        if (net_rd16(f + 14) != 1u) return;       /* htype Ethernet */
        if (net_rd16(f + 16) != NET_ETH_IP) return;
        if (f[18] != 6u || f[19] != 4u) return;
        op = net_rd16(f + 20);
        if (op != 1u && op != 2u) return;
        net_arp_store(net_rd32(f + 28), f + 22);
        if (op == 1u && net_rd32(f + 38) == net_ip) {
            net_arp_reply(f, net_rd32(f + 28));
        }
    } else if (et == NET_ETH_IP) {
        net_handle_ip(f, len);
    }
}

static void net_handle_ip(const unsigned char *f, unsigned int len)
{
    const unsigned char *ip = f + 14;
    unsigned int ihl;
    unsigned int tot;
    unsigned int avail;

    if (len < 34u) return;
    if ((ip[0] >> 4) != 4u) return;
    ihl = (unsigned int)(ip[0] & 0x0Fu) * 4u;
    if (ihl < 20u) return;
    if (14u + ihl > len) return;
    tot = net_rd16(ip + 2);
    avail = len - 14u;
    if (tot > avail) return;
    if (tot < ihl) return;
    if ((net_rd16(ip + 6) & 0x3FFFu) != 0u) return;
    if (net_cksum(ip, ihl) != 0u) return;
    if (ip[9] == NET_IP_ICMP && net_rd32(ip + 16) == net_ip) {
        net_icmp_handle(f, net_rd32(ip + 12), ip, ihl, tot - ihl);
    } else if (ip[9] == NET_IP_TCP && net_rd32(ip + 16) == net_ip) {
        net_tcp_handle(net_rd32(ip + 12), ip + ihl, tot - ihl);
    }
}

static void net_icmp_handle(const unsigned char *f, unsigned int src_ip,
                            const unsigned char *ip, unsigned int ihl,
                            unsigned int icmp_len)
{
    const unsigned char *icmp = ip + ihl;
    unsigned char *o = net_tx_buf;
    unsigned int i;

    if (icmp_len < 8u) return;
    if (icmp[0] != 8u) return;                    /* Echo Request only */
    if (icmp_len > 1472u) icmp_len = 1472u;

    net_mac_copy(o, f + 6);
    net_mac_copy(o + 6, net_mac);
    net_wr16(o + 12, NET_ETH_IP);
    for (i = 0u; i < icmp_len; i++) o[34u + i] = icmp[i];
    o[34] = 0u;                                    /* Echo Reply */
    o[36] = 0u;
    o[37] = 0u;
    net_wr16(o + 36, net_cksum(o + 34, icmp_len));
    o[14] = 0x45u;
    o[15] = 0u;
    net_wr16(o + 16, 20u + icmp_len);
    net_wr16(o + 18, 0u);
    net_wr16(o + 20, 0u);
    o[22] = 64u;
    o[23] = (unsigned char)NET_IP_ICMP;
    net_wr16(o + 24, 0u);
    net_wr32(o + 26, net_ip);
    net_wr32(o + 30, src_ip);
    net_wr16(o + 24, net_cksum(o + 14, 20u));
    (void)e1000_send(o, 34u + icmp_len);
}

static int net_check_ping_reply(const unsigned char *f, unsigned int len,
                                unsigned int src_ip, unsigned int id,
                                unsigned int seq)
{
    const unsigned char *ip;
    const unsigned char *icmp;
    unsigned int ihl;
    unsigned int tot;

    if (len < 42u) return 0;
    if (net_rd16(f + 12) != NET_ETH_IP) return 0;
    ip = f + 14;
    if ((ip[0] >> 4) != 4u) return 0;
    ihl = (unsigned int)(ip[0] & 0x0Fu) * 4u;
    if (ihl < 20u) return 0;
    tot = net_rd16(ip + 2);
    if (tot < ihl + 8u) return 0;
    if (14u + tot > len) return 0;
    if ((net_rd16(ip + 6) & 0x3FFFu) != 0u) return 0;
    if (net_cksum(ip, ihl) != 0u) return 0;
    if (ip[9] != NET_IP_ICMP) return 0;
    if (net_rd32(ip + 12) != src_ip) return 0;
    icmp = ip + ihl;
    if (icmp[0] != 0u) return 0;
    if (net_rd16(icmp + 4) != (id & 0xFFFFu)) return 0;
    if (net_rd16(icmp + 6) != (seq & 0xFFFFu)) return 0;
    return 1;
}

int net_ping(unsigned int dst_ip, unsigned int timeout_ms, unsigned int *out_rtt_ms)
{
    unsigned char mac[6];
    unsigned int nh;
    unsigned int id;
    unsigned int seq;
    unsigned int t0;
    unsigned int len;
    unsigned int i;
    unsigned int arp_ms;
    unsigned int wait_ticks;
    unsigned int idle_spins;

    if (net_present == 0u) return 0;
    nh = net_next_hop(dst_ip);
    arp_ms = (timeout_ms > 0u && timeout_ms < 1000u) ? timeout_ms : 1000u;
    if (!net_arp_resolve(nh, arp_ms, mac)) return 0;

    id = kernel_ticks() & 0xFFFFu;
    net_ping_seq++;
    seq = net_ping_seq & 0xFFFFu;

    net_zero(net_scratch, 24u);
    net_scratch[0] = 8u;                           /* Echo Request */
    net_scratch[1] = 0u;
    net_wr16(net_scratch + 2, 0u);
    net_wr16(net_scratch + 4, id);
    net_wr16(net_scratch + 6, seq);
    for (i = 0u; i < 16u; i++) net_scratch[8u + i] = (unsigned char)(0x10u + i);
    net_wr16(net_scratch + 2, net_cksum(net_scratch, 24u));

    (void)net_emit_ip(mac, net_ip, dst_ip, NET_IP_ICMP, net_scratch, 24u);
    t0 = kernel_ticks();
    wait_ticks = net_ms_to_ticks(timeout_ms);
    idle_spins = 0u;

    while ((kernel_ticks() - t0) < wait_ticks) {
        len = (unsigned int)e1000_recv(net_rx_buf, NET_FRAME_MAX);
        if (len == 0u) {
            idle_spins++;
            if (idle_spins >= 64u) {
                idle_spins = 0u;
                kernel_net_idle();
            }
            continue;
        }
        idle_spins = 0u;
        net_dispatch(net_rx_buf, len);
        if (net_check_ping_reply(net_rx_buf, len, dst_ip, id, seq)) {
            if (out_rtt_ms != (unsigned int *)0) {
                *out_rtt_ms = (kernel_ticks() - t0) * 10u;
            }
            return 1;
        }
    }
    return 0;
}

int net_udp_exchange(unsigned int dst_ip, unsigned short src_port, unsigned short dst_port,
                     const unsigned char *tx, unsigned int tx_len,
                     unsigned char *rx, unsigned int rx_cap, unsigned int timeout_ms)
{
    unsigned char mac[6];
    unsigned int nh;
    unsigned int t0;
    unsigned int ulen;
    unsigned int i;
    unsigned int arp_ms;
    unsigned int wait_ticks;
    unsigned int idle_spins;

    if (net_present == 0u) return -1;
    if (tx_len > 1400u) return -1;
    nh = net_next_hop(dst_ip);
    arp_ms = (timeout_ms > 0u && timeout_ms < 1000u) ? timeout_ms : 1000u;
    if (!net_arp_resolve(nh, arp_ms, mac)) return -1;

    ulen = 8u + tx_len;
    net_wr16(net_udp_buf + 0, (unsigned int)src_port);
    net_wr16(net_udp_buf + 2, (unsigned int)dst_port);
    net_wr16(net_udp_buf + 4, ulen);
    net_wr16(net_udp_buf + 6, 0u);                 /* checksum 0 valid in IPv4 */
    for (i = 0u; i < tx_len; i++) net_udp_buf[8u + i] = tx[i];

    (void)net_emit_ip(mac, net_ip, dst_ip, NET_IP_UDP, net_udp_buf, ulen);
    t0 = kernel_ticks();
    wait_ticks = net_ms_to_ticks(timeout_ms);
    idle_spins = 0u;

    while ((kernel_ticks() - t0) < wait_ticks) {
        const unsigned char *ip;
        const unsigned char *udp;
        unsigned int len;
        unsigned int ihl;
        unsigned int tot;
        unsigned int avail;
        unsigned int rlen;
        unsigned int dlen;

        len = (unsigned int)e1000_recv(net_rx_buf, NET_FRAME_MAX);
        if (len == 0u) {
            idle_spins++;
            if (idle_spins >= 64u) {
                idle_spins = 0u;
                kernel_net_idle();
            }
            continue;
        }
        idle_spins = 0u;
        net_dispatch(net_rx_buf, len);
        if (len < 42u) continue;
        if (net_rd16(net_rx_buf + 12) != NET_ETH_IP) continue;
        ip = net_rx_buf + 14;
        if ((ip[0] >> 4) != 4u) continue;
        ihl = (unsigned int)(ip[0] & 0x0Fu) * 4u;
        if (ihl < 20u) continue;
        if (14u + ihl + 8u > len) continue;
        tot = net_rd16(ip + 2);
        avail = len - 14u;
        if (tot > avail) continue;
        if (tot < ihl + 8u) continue;
        if ((net_rd16(ip + 6) & 0x3FFFu) != 0u) continue;
        if (net_cksum(ip, ihl) != 0u) continue;
        if (ip[9] != NET_IP_UDP) continue;
        if (net_rd32(ip + 12) != dst_ip) continue;
        if (net_rd32(ip + 16) != net_ip) continue;
        udp = ip + ihl;
        if (dst_port != 0u && net_rd16(udp + 0) != (unsigned int)dst_port) continue;
        if (net_rd16(udp + 2) != (unsigned int)src_port) continue;
        rlen = net_rd16(udp + 4);
        if (rlen < 8u) continue;
        if (rlen > tot - ihl) continue;
        dlen = rlen - 8u;
        if (dlen > rx_cap) dlen = rx_cap;
        for (i = 0u; i < dlen; i++) rx[i] = udp[8u + i];
        return (int)dlen;
    }
    return -1;
}


static unsigned int net_tcp_cksum(unsigned int src_ip, unsigned int dst_ip,
                                  const unsigned char *seg, unsigned int len)
{
    unsigned int sum = 0u;
    unsigned int i = 0u;

    sum += (src_ip >> 16) & 0xFFFFu;
    sum += src_ip & 0xFFFFu;
    sum += (dst_ip >> 16) & 0xFFFFu;
    sum += dst_ip & 0xFFFFu;
    sum += NET_IP_TCP;
    sum += len & 0xFFFFu;
    while (i + 1u < len) {
        sum += ((unsigned int)seg[i] << 8) | (unsigned int)seg[i + 1u];
        i += 2u;
    }
    if (i < len) {
        sum += (unsigned int)seg[i] << 8;
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    return (~sum) & 0xFFFFu;
}

static int net_tcp_send_seg(struct net_tcp_conn *c, unsigned int flags,
                            unsigned int seq, const unsigned char *data,
                            unsigned int dlen)
{
    unsigned int hdr_len = (flags & TCP_FL_SYN) ? 24u : 20u;
    unsigned int win = (NET_TCP_RX_CAP > c->rx_cnt) ? (NET_TCP_RX_CAP - c->rx_cnt) : 0u;
    unsigned int i;

    if (dlen > 1400u) dlen = 1400u;
    net_zero(net_tcp_tx, hdr_len);
    net_wr16(net_tcp_tx + 0, (unsigned int)c->src_port);
    net_wr16(net_tcp_tx + 2, (unsigned int)c->dst_port);
    net_wr32(net_tcp_tx + 4, seq);
    net_wr32(net_tcp_tx + 8, (flags & TCP_FL_ACK) ? c->rcv_nxt : 0u);
    net_tcp_tx[12] = (unsigned char)((hdr_len / 4u) << 4);
    net_tcp_tx[13] = (unsigned char)(flags & 0x3Fu);
    net_wr16(net_tcp_tx + 14, win > 65535u ? 65535u : win);
    /* Remember what the peer was last told, so net_tcp_recv() can notice when
     * the window has opened far enough to be worth a Window Update. */
    c->last_win = (win > 65535u) ? 65535u : win;
    if (flags & TCP_FL_SYN) {
        /* MSS option = 1400 */
        net_tcp_tx[20] = 2u;
        net_tcp_tx[21] = 4u;
        net_wr16(net_tcp_tx + 22, 1400u);
    }
    for (i = 0u; i < dlen; i++) {
        net_tcp_tx[hdr_len + i] = data[i];
    }
    net_wr16(net_tcp_tx + 16,
             net_tcp_cksum(net_ip, c->dst_ip, net_tcp_tx, hdr_len + dlen));
    return net_emit_ip(c->dst_mac, net_ip, c->dst_ip, NET_IP_TCP,
                       net_tcp_tx, hdr_len + dlen);
}

static void net_tcp_handle(unsigned int src_ip, const unsigned char *tcp, unsigned int tcp_len)
{
    unsigned int sport, dport, seq, ack, doff, flags, dlen, i;
    const unsigned char *payload;
    struct net_tcp_conn *c = (struct net_tcp_conn *)0;

    if (tcp_len < 20u) return;
    doff = ((unsigned int)(tcp[12] >> 4)) * 4u;
    if (doff < 20u || doff > tcp_len) return;
    if (net_tcp_cksum(src_ip, net_ip, tcp, tcp_len) != 0u) return;
    sport = net_rd16(tcp + 0);
    dport = net_rd16(tcp + 2);
    seq = net_rd32(tcp + 4);
    ack = net_rd32(tcp + 8);
    flags = (unsigned int)tcp[13];
    payload = tcp + doff;
    dlen = tcp_len - doff;

    for (i = 0u; i < NET_TCP_MAX; i++) {
        if (net_tcps[i].in_use &&
            net_tcps[i].dst_ip == src_ip &&
            (unsigned int)net_tcps[i].dst_port == sport &&
            (unsigned int)net_tcps[i].src_port == dport) {
            c = &net_tcps[i];
            break;
        }
    }
    if (c == (struct net_tcp_conn *)0) return;

    if (flags & TCP_FL_RST) {
        if (c->state == TCP_ST_SYN_SENT) {
            if ((flags & TCP_FL_ACK) && ack == c->snd_nxt) {
                c->peer_rst = 1u;
                c->state = TCP_ST_CLOSED;
            }
        } else if ((int)(seq - c->rcv_nxt) >= 0 &&
                   (int)(seq - c->rcv_nxt) <= (int)NET_TCP_RX_CAP) {
            c->peer_rst = 1u;
            c->state = TCP_ST_CLOSED;
        }
        return;
    }

    if (c->state == TCP_ST_SYN_SENT) {
        if ((flags & (TCP_FL_SYN | TCP_FL_ACK)) == (TCP_FL_SYN | TCP_FL_ACK) &&
            ack == c->snd_nxt) {
            c->snd_una = ack;
            c->rcv_nxt = seq + 1u;
            c->state = TCP_ST_ESTABLISHED;
            (void)net_tcp_send_seg(c, TCP_FL_ACK, c->snd_nxt, (const unsigned char *)0, 0u);
        }
        return;
    }

    if (flags & TCP_FL_ACK) {
        if ((int)(ack - c->snd_una) > 0 && (int)(c->snd_nxt - ack) >= 0) {
            c->snd_una = ack;
        }
    }

    if (c->state == TCP_ST_ESTABLISHED || c->state == TCP_ST_FIN_WAIT) {
        int need_ack = 0;
        if (dlen > 0u) {
            if (seq == c->rcv_nxt) {
                unsigned int space = NET_TCP_RX_CAP - c->rx_cnt;
                unsigned int take = dlen < space ? dlen : space;
                for (i = 0u; i < take; i++) {
                    c->rx_buf[c->rx_head] = payload[i];
                    c->rx_head = (c->rx_head + 1u) % NET_TCP_RX_CAP;
                    c->rx_cnt++;
                }
                c->rcv_nxt += take;
                need_ack = 1;
            } else if ((int)(c->rcv_nxt - seq) > 0) {
                unsigned int overlap = c->rcv_nxt - seq;
                if (overlap < dlen) {
                    unsigned int rem = dlen - overlap;
                    unsigned int space = NET_TCP_RX_CAP - c->rx_cnt;
                    unsigned int take = rem < space ? rem : space;
                    for (i = 0u; i < take; i++) {
                        c->rx_buf[c->rx_head] = payload[overlap + i];
                        c->rx_head = (c->rx_head + 1u) % NET_TCP_RX_CAP;
                        c->rx_cnt++;
                    }
                    c->rcv_nxt += take;
                }
                need_ack = 1;
            } else {
                need_ack = 1;
            }
        }
        if ((flags & TCP_FL_FIN) && (seq + dlen) == c->rcv_nxt) {
            c->rcv_nxt += 1u;
            c->peer_fin = 1u;
            if (c->state == TCP_ST_ESTABLISHED)
                c->state = TCP_ST_CLOSE_WAIT;
            need_ack = 1;
        }
        if (c->state == TCP_ST_ESTABLISHED &&
            (flags & (TCP_FL_SYN | TCP_FL_ACK)) == (TCP_FL_SYN | TCP_FL_ACK))
            need_ack = 1;
        if (need_ack) {
            (void)net_tcp_send_seg(c, TCP_FL_ACK, c->snd_nxt, (const unsigned char *)0, 0u);
        }
        if (c->state == TCP_ST_FIN_WAIT && (int)(c->snd_una - c->snd_nxt) >= 0 && c->peer_fin)
            c->state = TCP_ST_CLOSED;
    } else if (c->state == TCP_ST_CLOSE_WAIT && (flags & TCP_FL_FIN)) {
        (void)net_tcp_send_seg(c, TCP_FL_ACK, c->snd_nxt, (const unsigned char *)0, 0u);
    }
}

int net_tcp_connect(unsigned int dst_ip, unsigned short dst_port, unsigned int timeout_ms)
{
    unsigned char mac[6];
    unsigned int nh, arp_ms, t0, last_tx, wait_ticks, idle_spins, i;
    int slot = -1;
    struct net_tcp_conn *c;

    if (net_present == 0u || dst_ip == 0u || dst_port == 0u) return -1;
    for (i = 0u; i < NET_TCP_MAX; i++) {
        if (!net_tcps[i].in_use) {
            slot = (int)i;
            break;
        }
    }
    if (slot < 0) return -1;

    nh = net_next_hop(dst_ip);
    arp_ms = (timeout_ms > 0u && timeout_ms < 1000u) ? timeout_ms : 1000u;
    if (!net_arp_resolve(nh, arp_ms, mac)) return -1;

    c = &net_tcps[slot];
    net_zero((unsigned char *)c, (unsigned int)sizeof(*c));
    c->in_use = 1u;
    c->state = TCP_ST_SYN_SENT;
    c->dst_ip = dst_ip;
    c->dst_port = dst_port;
    net_mac_copy(c->dst_mac, mac);
    net_ephemeral_port++;
    if (net_ephemeral_port < 49152u) net_ephemeral_port = 49152u;
    c->src_port = net_ephemeral_port;
    c->snd_una = (kernel_ticks() << 16) ^ ((unsigned int)c->src_port * 2654435761u);
    c->snd_nxt = c->snd_una + 1u;

    (void)net_tcp_send_seg(c, TCP_FL_SYN, c->snd_una, (const unsigned char *)0, 0u);
    t0 = kernel_ticks();
    last_tx = t0;
    wait_ticks = net_ms_to_ticks(timeout_ms ? timeout_ms : 4000u);
    idle_spins = 0u;

    while ((kernel_ticks() - t0) < wait_ticks) {
        unsigned int len = (unsigned int)e1000_recv(net_rx_buf, NET_FRAME_MAX);
        if (len > 0u) {
            idle_spins = 0u;
            net_dispatch(net_rx_buf, len);
            if (c->state == TCP_ST_ESTABLISHED)
                return slot;
            if (c->peer_rst) {
                c->in_use = 0u;
                return -1;
            }
        }
        if ((kernel_ticks() - last_tx) >= 50u) {
            last_tx = kernel_ticks();
            (void)net_tcp_send_seg(c, TCP_FL_SYN, c->snd_una, (const unsigned char *)0, 0u);
        }
        idle_spins++;
        if (idle_spins >= 64u) {
            idle_spins = 0u;
            kernel_net_idle();
        }
    }
    c->in_use = 0u;
    return -1;
}

int net_tcp_send(int handle, const unsigned char *data, unsigned int len, unsigned int timeout_ms)
{
    struct net_tcp_conn *c;
    unsigned int sent = 0u;
    unsigned int wait_ticks = net_ms_to_ticks(timeout_ms ? timeout_ms : 4000u);

    if (handle < 0 || (unsigned int)handle >= NET_TCP_MAX) return -1;
    c = &net_tcps[handle];
    if (!c->in_use || c->peer_rst || c->state != TCP_ST_ESTABLISHED) return -1;

    while (sent < len) {
        unsigned int chunk = len - sent;
        unsigned int seg_seq, target_seq, t0, last_tx, idle_spins;
        if (chunk > 1360u) chunk = 1360u;
        seg_seq = c->snd_nxt;
        target_seq = seg_seq + chunk;
        c->snd_nxt = target_seq;
        (void)net_tcp_send_seg(c, TCP_FL_PSH | TCP_FL_ACK, seg_seq, data + sent, chunk);
        t0 = kernel_ticks();
        last_tx = t0;
        idle_spins = 0u;
        while ((int)(target_seq - c->snd_una) > 0) {
            unsigned int rlen;
            if (c->peer_rst || (kernel_ticks() - t0) >= wait_ticks) {
                /* Give the sequence space back.  snd_nxt was advanced so the
                 * peer could acknowledge this segment, but if the wait failed
                 * nothing is known to have been delivered; leaving snd_nxt
                 * ahead of snd_una would put a permanent hole in the stream
                 * and every later segment would be rejected as out of order.
                 * If the data did arrive and only the ACK was lost, resending
                 * it is exactly what TCP expects. */
                c->snd_nxt = c->snd_una;
                return sent > 0u ? (int)sent : -1;
            }
            rlen = (unsigned int)e1000_recv(net_rx_buf, NET_FRAME_MAX);
            if (rlen > 0u) {
                idle_spins = 0u;
                net_dispatch(net_rx_buf, rlen);
            }
            if ((kernel_ticks() - last_tx) >= 40u) {
                last_tx = kernel_ticks();
                (void)net_tcp_send_seg(c, TCP_FL_PSH | TCP_FL_ACK, seg_seq, data + sent, chunk);
            }
            idle_spins++;
            if (idle_spins >= 64u) {
                idle_spins = 0u;
                kernel_net_idle();
            }
        }
        sent += chunk;
    }
    return (int)sent;
}

int net_tcp_recv(int handle, unsigned char *out, unsigned int max_len, unsigned int timeout_ms)
{
    struct net_tcp_conn *c;
    unsigned int t0, wait_ticks, idle_spins, n, i;

    if (handle < 0 || (unsigned int)handle >= NET_TCP_MAX || max_len == 0u) return -1;
    c = &net_tcps[handle];
    if (!c->in_use) return -1;

    t0 = kernel_ticks();
    wait_ticks = net_ms_to_ticks(timeout_ms ? timeout_ms : 4000u);
    idle_spins = 0u;

    while (c->rx_cnt == 0u) {
        unsigned int rlen;
        if (c->peer_fin) return 0;
        if (c->peer_rst) return -1;
        if ((kernel_ticks() - t0) >= wait_ticks) return -1;
        rlen = (unsigned int)e1000_recv(net_rx_buf, NET_FRAME_MAX);
        if (rlen > 0u) {
            idle_spins = 0u;
            net_dispatch(net_rx_buf, rlen);
            continue;
        }
        idle_spins++;
        if (idle_spins >= 64u) {
            idle_spins = 0u;
            kernel_net_idle();
        }
    }

    n = c->rx_cnt < max_len ? c->rx_cnt : max_len;
    for (i = 0u; i < n; i++) {
        out[i] = c->rx_buf[c->rx_tail];
        c->rx_tail = (c->rx_tail + 1u) % NET_TCP_RX_CAP;
        c->rx_cnt--;
    }

    /* Window update.  Every segment we send carries the free space, but the
     * only thing that makes us send one is data arriving - so a peer that
     * filled this 8 KiB ring keeps being told win=0 and waits for its
     * zero-window persist timer before sending again.  Now that the
     * application has drained some of it, tell the peer once the window has
     * opened by more than an MSS (the usual threshold, to avoid an ACK per
     * read()). */
    if (!c->peer_rst && !c->peer_fin && c->state != TCP_ST_CLOSED && c->state != TCP_ST_SYN_SENT) {
        unsigned int free_now = NET_TCP_RX_CAP - c->rx_cnt;
        if (free_now > c->last_win && (free_now - c->last_win) >= 1360u)
            (void)net_tcp_send_seg(c, TCP_FL_ACK, c->snd_nxt,
                                   (const unsigned char *)0, 0u);
    }
    return (int)n;
}

int net_tcp_close(int handle)
{
    struct net_tcp_conn *c;
    unsigned int t0, idle_spins;

    if (handle < 0 || (unsigned int)handle >= NET_TCP_MAX) return -1;
    c = &net_tcps[handle];
    if (!c->in_use) return 0;

    if (!c->peer_rst && (c->state == TCP_ST_ESTABLISHED || c->state == TCP_ST_CLOSE_WAIT)) {
        /* Coming from CLOSE_WAIT means the peer's FIN already arrived: this is
         * LAST_ACK, and the close completes when *our* FIN is acknowledged.
         * Waiting for a second FIN (as the old code did, by waiting for
         * TCP_ST_CLOSED) could never happen there - the peer only sends a
         * plain ACK - so every such close sat out the full 15-tick timeout. */
        unsigned int fin_seq = c->snd_nxt;
        c->snd_nxt += 1u;
        c->state = TCP_ST_FIN_WAIT;
        (void)net_tcp_send_seg(c, TCP_FL_FIN | TCP_FL_ACK, fin_seq, (const unsigned char *)0, 0u);
        t0 = kernel_ticks();
        idle_spins = 0u;
        while ((kernel_ticks() - t0) < 15u && !c->peer_rst &&
               (int)(c->snd_una - (fin_seq + 1u)) < 0) {
            unsigned int rlen = (unsigned int)e1000_recv(net_rx_buf, NET_FRAME_MAX);
            if (rlen > 0u) {
                idle_spins = 0u;
                net_dispatch(net_rx_buf, rlen);
                continue;
            }
            idle_spins++;
            if (idle_spins >= 64u) {
                idle_spins = 0u;
                kernel_net_idle();
            }
        }
    }
    c->in_use = 0u;
    c->owner_pid = 0u;
    c->state = TCP_ST_CLOSED;
    return 0;
}

void net_tcp_set_owner(int handle, unsigned int pid)
{
    if (handle < 0 || (unsigned int)handle >= NET_TCP_MAX) return;
    if (net_tcps[handle].in_use)
        net_tcps[handle].owner_pid = pid;
}

int net_tcp_is_owner(int handle, unsigned int pid)
{
    if (handle < 0 || (unsigned int)handle >= NET_TCP_MAX) return 0;
    return net_tcps[handle].in_use &&
           (net_tcps[handle].owner_pid == 0u || net_tcps[handle].owner_pid == pid);
}

void net_tcp_release_owner(unsigned int pid, int may_transmit)
{
    unsigned int i;
    if (pid == 0u) return;
    for (i = 0u; i < NET_TCP_MAX; i++) {
        if (net_tcps[i].in_use && net_tcps[i].owner_pid == pid) {
            /* Tell the peer before dropping the state, otherwise it keeps a
             * half-open connection until its own keepalive gives up. */
            if (may_transmit && !net_tcps[i].peer_rst &&
                (net_tcps[i].state == TCP_ST_ESTABLISHED ||
                 net_tcps[i].state == TCP_ST_CLOSE_WAIT ||
                 net_tcps[i].state == TCP_ST_FIN_WAIT))
                (void)net_tcp_send_seg(&net_tcps[i], TCP_FL_RST | TCP_FL_ACK,
                                       net_tcps[i].snd_nxt,
                                       (const unsigned char *)0, 0u);
            net_tcps[i].in_use = 0u;
            net_tcps[i].owner_pid = 0u;
            net_tcps[i].state = TCP_ST_CLOSED;
        }
    }
}

static int net_dns_skip_name(const unsigned char *buf, unsigned int len, unsigned int off)
{
    unsigned int steps = 0u;
    while (off < len && steps < 128u) {
        unsigned char b = buf[off];
        if (b == 0u) return (int)(off + 1u);
        if ((b & 0xC0u) == 0xC0u) {
            if (off + 1u >= len) return -1;
            return (int)(off + 2u);
        }
        if ((b & 0xC0u) != 0u) return -1;
        off += 1u + (unsigned int)b;
        steps++;
    }
    return -1;
}

int net_dns_resolve(const char *host, unsigned int dns_ip, unsigned short dns_port,
                    unsigned int timeout_ms, unsigned int *out_ip)
{
    unsigned int id, pos, label_start, label_len, qdcount, ancount, i;
    unsigned short sport;
    int rlen, off;
    const char *p;

    if (!host || !host[0] || !out_ip || net_present == 0u) return -1;
    if (dns_ip == 0u) dns_ip = NET_DNS_DEFAULT;
    if (dns_port == 0u) dns_port = 53u;

    id = (kernel_ticks() ^ 0x5A3Cu) & 0xFFFFu;
    if (id == 0u) id = 1u;
    net_zero(net_dns_q, 12u);
    net_wr16(net_dns_q + 0, id);
    net_wr16(net_dns_q + 2, 0x0100u);
    net_wr16(net_dns_q + 4, 1u);

    pos = 12u;
    p = host;
    while (*p) {
        if (*p == '.') { p++; continue; }
        label_start = pos++;
        label_len = 0u;
        while (*p && *p != '.') {
            if (pos >= 256u || label_len >= 63u) return -1;
            net_dns_q[pos++] = (unsigned char)*p++;
            label_len++;
        }
        net_dns_q[label_start] = (unsigned char)label_len;
    }
    if (pos + 5u > sizeof(net_dns_q)) return -1;
    net_dns_q[pos++] = 0u;
    net_wr16(net_dns_q + pos, 1u);
    pos += 2u;
    net_wr16(net_dns_q + pos, 1u);
    pos += 2u;

    net_ephemeral_port++;
    if (net_ephemeral_port < 49152u) net_ephemeral_port = 49152u;
    sport = net_ephemeral_port;

    rlen = net_udp_exchange(dns_ip, sport, dns_port, net_dns_q, pos,
                            net_dns_r, (unsigned int)sizeof(net_dns_r),
                            timeout_ms ? timeout_ms : 3000u);
    if (rlen < 12) return -1;
    if (net_rd16(net_dns_r + 0) != id) return -1;
    if ((net_dns_r[2] & 0x80u) == 0u) return -1;
    if ((net_dns_r[3] & 0x0Fu) != 0u) return -1;

    qdcount = net_rd16(net_dns_r + 4);
    ancount = net_rd16(net_dns_r + 6);
    off = 12;
    for (i = 0u; i < qdcount; i++) {
        off = net_dns_skip_name(net_dns_r, (unsigned int)rlen, (unsigned int)off);
        if (off < 0 || (unsigned int)off + 4u > (unsigned int)rlen) return -1;
        off += 4;
    }
    for (i = 0u; i < ancount; i++) {
        unsigned int rtype, rclass, rdlen;
        off = net_dns_skip_name(net_dns_r, (unsigned int)rlen, (unsigned int)off);
        if (off < 0 || (unsigned int)off + 10u > (unsigned int)rlen) return -1;
        rtype = net_rd16(net_dns_r + off);
        rclass = net_rd16(net_dns_r + off + 2);
        rdlen = net_rd16(net_dns_r + off + 8);
        off += 10;
        if ((unsigned int)off + rdlen > (unsigned int)rlen) return -1;
        if (rtype == 1u && rclass == 1u && rdlen == 4u) {
            *out_ip = net_rd32(net_dns_r + off);
            return 0;
        }
        off += (int)rdlen;
    }
    return -1;
}

void net_init(void)
{
    net_ip = 0x0A00020Fu;
    net_gw = 0x0A000202u;
    net_mask = 0xFFFFFF00u;
    net_ip_id = 0u;
    net_ping_seq = 0u;
    net_arp_rr = 0u;
    net_zero((unsigned char *)net_arp_tab, (unsigned int)sizeof(net_arp_tab));
    net_zero((unsigned char *)net_tcps, (unsigned int)sizeof(net_tcps));
    net_present = e1000_present() ? 1u : 0u;
    net_link = e1000_link_up() ? 1u : 0u;
    e1000_get_mac(net_mac);
}

void net_get_info(struct net_info *out)
{
    unsigned int tx;
    unsigned int rx;
    unsigned int i;
    if (out == (struct net_info *)0) return;
    out->present = e1000_present() ? 1u : 0u;
    out->link_up = e1000_link_up() ? 1u : 0u;
    out->ip = net_ip;
    out->gateway = net_gw;
    out->netmask = net_mask;
    tx = 0u;
    rx = 0u;
    e1000_get_stats(&tx, &rx);
    out->tx_pkts = tx;
    out->rx_pkts = rx;
    for (i = 0u; i < 6u; i++) out->mac[i] = net_mac[i];
    out->pad[0] = 0u;
    out->pad[1] = 0u;
}

int net_set_cfg(unsigned int ip, unsigned int gateway, unsigned int netmask)
{
    if (ip == 0u || netmask == 0u) return -1;
    net_ip = ip;
    net_gw = gateway;
    net_mask = netmask;
    net_arp_rr = 0u;
    net_zero((unsigned char *)net_arp_tab, (unsigned int)sizeof(net_arp_tab));
    return 0;
}

void net_poll_once(unsigned int max_pkts)
{
    unsigned int len;
    unsigned int n;

    if (net_present == 0u) return;
    if (max_pkts == 0u) max_pkts = 16u;
    net_link = e1000_link_up() ? 1u : 0u;
    for (n = 0u; n < max_pkts; n++) {
        len = (unsigned int)e1000_recv(net_rx_buf, NET_FRAME_MAX);
        if (len == 0u) break;
        net_dispatch(net_rx_buf, len);
    }
}
