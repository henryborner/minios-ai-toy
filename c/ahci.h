#ifndef MINIOS_AHCI_H
#define MINIOS_AHCI_H

/* MiniOS 2.0 SATA AHCI 1.0+ Polling DMA Block Driver (MIT). */
struct ahci_info {
    unsigned int  present;
    unsigned int  sectors;
    unsigned char port;
    unsigned char _pad[3];
    char          model[44];
};

int  ahci_init(void);
int  ahci_present(void);
void ahci_get_info(struct ahci_info *out);
int  ahci_read_sector(unsigned int lba, unsigned char *dst);
int  ahci_write_sector(unsigned int lba, const unsigned char *src);
int  ahci_read_sectors(unsigned int lba, unsigned int count, unsigned char *dst);
int  ahci_write_sectors(unsigned int lba, unsigned int count, const unsigned char *src);
int  ahci_flush(void);

#endif /* MINIOS_AHCI_H */
