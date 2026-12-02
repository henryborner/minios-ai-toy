#ifndef MINIOS_E1000_H
#define MINIOS_E1000_H

/* MiniOS 2.0 polling Intel e1000 (PCI 02/00, vendor 0x8086) driver (MIT). */
int  e1000_init(void);
int  e1000_present(void);
int  e1000_link_up(void);
void e1000_get_mac(unsigned char out[6]);
int  e1000_send(const unsigned char *frame, unsigned int len);
int  e1000_recv(unsigned char *out, unsigned int max_len);
void e1000_get_stats(unsigned int *tx_pkts, unsigned int *rx_pkts);

#endif /* MINIOS_E1000_H */
