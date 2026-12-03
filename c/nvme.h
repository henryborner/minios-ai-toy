#ifndef MINIOS_NVME_H
#define MINIOS_NVME_H

/* MiniOS 2.0 Synchronous Polling NVMe Driver (MIT). */
struct nvme_info {
    unsigned int present;
    unsigned int sectors;       /* Total 512-byte sectors (capped at 32-bit) */
    unsigned int nsid;          /* Active namespace ID (usually 1) */
    unsigned int lba_bytes;     /* Native logical block size (512 or 4096) */
    char         model[44];
};

int  nvme_init(void);
int  nvme_present(void);
void nvme_get_info(struct nvme_info *out);
int  nvme_read_sector(unsigned int lba, unsigned char *dst);
int  nvme_write_sector(unsigned int lba, const unsigned char *src);
int  nvme_read_sectors(unsigned int lba, unsigned int count, unsigned char *dst);
int  nvme_write_sectors(unsigned int lba, unsigned int count, const unsigned char *src);
int  nvme_flush(void);

#endif /* MINIOS_NVME_H */
