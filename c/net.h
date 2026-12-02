#ifndef MINIOS_NET_H
#define MINIOS_NET_H

/* MiniOS 2.0 lightweight polling Ethernet/ARP/IPv4/ICMP/UDP stack (MIT). */
struct net_info {
    unsigned int present, link_up, ip, gateway, netmask, tx_pkts, rx_pkts;
    unsigned char mac[6], pad[2];
};

void net_init(void);
void net_get_info(struct net_info *out);
int  net_set_cfg(unsigned int ip, unsigned int gateway, unsigned int netmask);
void net_poll_once(unsigned int max_pkts);
int  net_ping(unsigned int dst_ip, unsigned int timeout_ms, unsigned int *out_rtt_ms);
int  net_udp_exchange(unsigned int dst_ip, unsigned short src_port, unsigned short dst_port,
                      const unsigned char *tx, unsigned int tx_len,
                      unsigned char *rx, unsigned int rx_cap, unsigned int timeout_ms);

#endif /* MINIOS_NET_H */
