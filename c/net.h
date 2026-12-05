#ifndef MINIOS_NET_H
#define MINIOS_NET_H

/* MiniOS 2.0 lightweight polling Ethernet/ARP/IPv4/ICMP/UDP/DNS/TCP stack (MIT). */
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
int  net_dns_resolve(const char *host, unsigned int dns_ip, unsigned short dns_port,
                     unsigned int timeout_ms, unsigned int *out_ip);
int  net_tcp_connect(unsigned int dst_ip, unsigned short dst_port, unsigned int timeout_ms);
int  net_tcp_send(int handle, const unsigned char *data, unsigned int len, unsigned int timeout_ms);
int  net_tcp_recv(int handle, unsigned char *out, unsigned int max_len, unsigned int timeout_ms);
int  net_tcp_close(int handle);
void net_tcp_set_owner(int handle, unsigned int pid);
int  net_tcp_is_owner(int handle, unsigned int pid);
void net_tcp_release_owner(unsigned int pid, int may_transmit);

#endif /* MINIOS_NET_H */
