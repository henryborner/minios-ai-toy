/* MiniOS 2.0 lightweight polling network stack: Ethernet + ARP + IPv4 + ICMP + UDP (MIT). */
#include "net.h"
#include "e1000.h"
#include "pci.h"

extern unsigned int kernel_ticks(void);
extern void kernel_net_idle(void);

#define NET_ETH_ARP 0x0806u
#define NET_ETH_IP  0x0800u
#define NET_IP_ICMP 1u
#define NET_IP_UDP  17u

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
    net_mac_copy(o, req + 6);
    net_mac_copy(o + 6, net_mac);
    net_wr16(o + 12, NET_ETH_ARP);
    net_wr16(o + 14, 1u);
    net_wr16(o + 16, NET_ETH_IP);
    o[18] = 6u;
    o[19] = 4u;
    net_wr16(o + 20, 2u);                         /* reply */
    net_mac_copy(o + 22, net_mac);
    net_wr32(o + 28, net_ip);
    net_mac_copy(o + 32, req + 6);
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
    if (len < 14u) return;
    et = net_rd16(f + 12);
    if (et == NET_ETH_ARP) {
        if (len < 42u) return;
        if (net_rd16(f + 16) != NET_ETH_IP) return;
        if (f[18] != 6u || f[19] != 4u) return;
        net_arp_store(net_rd32(f + 28), f + 22);
        if (net_rd16(f + 20) == 1u && net_rd32(f + 38) == net_ip) {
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
    unsigned int frag;

    if (len < 34u) return;
    if ((ip[0] >> 4) != 4u) return;
    ihl = (unsigned int)(ip[0] & 0x0Fu) * 4u;
    if (ihl < 20u) return;
    if (14u + ihl > len) return;
    tot = net_rd16(ip + 2);
    avail = len - 14u;
    if (tot > avail) tot = avail;
    if (tot < ihl) return;
    frag = net_rd16(ip + 6) & 0x1FFFu;
    if (frag != 0u) return;
    if (ip[9] == NET_IP_ICMP && net_rd32(ip + 16) == net_ip) {
        net_icmp_handle(f, net_rd32(ip + 12), ip, ihl, tot - ihl);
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
        if (tot > avail) tot = avail;
        if (tot < ihl + 8u) continue;
        if (ip[9] != NET_IP_UDP) continue;
        if (net_rd32(ip + 12) != dst_ip) continue;
        if (net_rd32(ip + 16) != net_ip) continue;
        udp = ip + ihl;
        if (dst_port != 0u && net_rd16(udp + 0) != (unsigned int)dst_port) continue;
        if (net_rd16(udp + 2) != (unsigned int)src_port) continue;
        rlen = net_rd16(udp + 4);
        if (rlen < 8u) continue;
        if (rlen > tot - ihl) rlen = tot - ihl;
        dlen = rlen - 8u;
        if (dlen > rx_cap) dlen = rx_cap;
        for (i = 0u; i < dlen; i++) rx[i] = udp[8u + i];
        return (int)dlen;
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
