#ifndef MINIOS_XHCI_H
#define MINIOS_XHCI_H

/* MiniOS 2.0 Polling USB xHCI HID Boot Protocol Keyboard & Mouse Driver (MIT). */
int  xhci_init(void);
void xhci_poll(void);
int  xhci_active(void);

/* USB Mass Storage (BOT + SCSI) block device API. */
struct xhci_msc_info {
    unsigned int present;
    unsigned int sectors;
    char         model[44];
};

int  xhci_msc_present(void);
void xhci_msc_get_info(struct xhci_msc_info *out);
int  xhci_msc_read_sector(unsigned int lba, unsigned char *dst);
int  xhci_msc_write_sector(unsigned int lba, const unsigned char *src);
int  xhci_msc_read_sectors(unsigned int lba, unsigned int count, unsigned char *dst);
int  xhci_msc_write_sectors(unsigned int lba, unsigned int count, const unsigned char *src);
int  xhci_msc_flush(void);

#endif /* MINIOS_XHCI_H */
