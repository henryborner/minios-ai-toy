#ifndef MINIOS_ATA_H
#define MINIOS_ATA_H

/* ATA/IDE PIO driver information block (LBA28). */
struct ata_info {
    unsigned int present;
    unsigned int sectors;
    unsigned short io_base;
    unsigned short ctrl_base;
    unsigned char slave;
    unsigned char _pad[3];
    char model[44];
};

int ata_init(void);
int ata_present(void);
void ata_get_info(struct ata_info *out);
int ata_read_sector(unsigned int lba, unsigned char *dst);
int ata_write_sector(unsigned int lba, const unsigned char *src);
int ata_read_sectors(unsigned int lba, unsigned int count, unsigned char *dst);
int ata_write_sectors(unsigned int lba, unsigned int count, const unsigned char *src);
int ata_flush(void);

#endif
