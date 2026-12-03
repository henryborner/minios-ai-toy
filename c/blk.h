#ifndef MINIOS_BLK_H
#define MINIOS_BLK_H

/* Unified MiniOS 2.0 block storage interface (ATA IDE / SATA AHCI / NVMe / USB). */
#define BLK_MAX_DEVS 4

struct blk_info {
    unsigned int present;
    unsigned int sectors;
    char backend[12];
    char model[44];
};

int  blk_init(void);
int  blk_present(void);
int  blk_device_count(void);
int  blk_select(int index);
int  blk_current(void);
void blk_get_info(struct blk_info *out);
int  blk_read_sector(unsigned int lba, unsigned char *dst);
int  blk_write_sector(unsigned int lba, const unsigned char *src);
int  blk_read_sectors(unsigned int lba, unsigned int count, unsigned char *dst);
int  blk_write_sectors(unsigned int lba, unsigned int count, const unsigned char *src);
int  blk_flush(void);

int  blk_dev_present(int index);
void blk_dev_get_info(int index, struct blk_info *out);
int  blk_dev_read_sector(int index, unsigned int lba, unsigned char *dst);
int  blk_dev_write_sector(int index, unsigned int lba, const unsigned char *src);
int  blk_dev_read_sectors(int index, unsigned int lba, unsigned int count, unsigned char *dst);
int  blk_dev_write_sectors(int index, unsigned int lba, unsigned int count, const unsigned char *src);
int  blk_dev_flush(int index);

#endif /* MINIOS_BLK_H */
