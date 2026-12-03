/* MiniOS 2.0 Unified Block Device Abstraction (ATA IDE -> SATA AHCI -> NVMe).
 * 100% original MIT code.
 */
#include "blk.h"
#include "ata.h"
#include "ahci.h"
#include "nvme.h"
#include "xhci.h"

#define BLK_NONE 0
#define BLK_ATA  1
#define BLK_AHCI 2
#define BLK_NVME 3
#define BLK_USB  4

static int blk_backend = BLK_NONE;
static int blk_devs[4];
static int blk_dev_count = 0;

static void blk_copy_str(const char *src, char *dst, unsigned int cap) {
    unsigned int i = 0;
    while (i + 1u < cap && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

int blk_init(void) {
    blk_backend = BLK_NONE;
    blk_dev_count = 0;
    if (ata_init())
        blk_devs[blk_dev_count++] = BLK_ATA;
    if (nvme_init())
        blk_devs[blk_dev_count++] = BLK_NVME;
    if (ahci_init())
        blk_devs[blk_dev_count++] = BLK_AHCI;
    if (xhci_msc_present())
        blk_devs[blk_dev_count++] = BLK_USB;
    blk_backend = (blk_dev_count > 0) ? blk_devs[0] : BLK_NONE;
    return (blk_dev_count > 0) ? 1 : 0;
}

int blk_device_count(void) {
    return blk_dev_count;
}

int blk_select(int index) {
    if (index < 0 || index >= blk_dev_count)
        return 0;
    blk_backend = blk_devs[index];
    return 1;
}

int blk_present(void) {
    if (blk_backend == BLK_ATA)
        return ata_present();
    if (blk_backend == BLK_AHCI)
        return ahci_present();
    if (blk_backend == BLK_NVME)
        return nvme_present();
    if (blk_backend == BLK_USB)
        return xhci_msc_present();
    return 0;
}

void blk_get_info(struct blk_info *out) {
    if (!out)
        return;
    out->present = 0;
    out->sectors = 0;
    out->backend[0] = 0;
    out->model[0] = 0;

    if (blk_backend == BLK_ATA) {
        struct ata_info ai;
        ata_get_info(&ai);
        out->present = ai.present;
        out->sectors = ai.sectors;
        blk_copy_str("ATA", out->backend, sizeof(out->backend));
        blk_copy_str(ai.model, out->model, sizeof(out->model));
    } else if (blk_backend == BLK_AHCI) {
        struct ahci_info hi;
        ahci_get_info(&hi);
        out->present = hi.present;
        out->sectors = hi.sectors;
        blk_copy_str("AHCI", out->backend, sizeof(out->backend));
        blk_copy_str(hi.model, out->model, sizeof(out->model));
    } else if (blk_backend == BLK_NVME) {
        struct nvme_info ni;
        nvme_get_info(&ni);
        out->present = ni.present;
        out->sectors = ni.sectors;
        blk_copy_str("NVME", out->backend, sizeof(out->backend));
        blk_copy_str(ni.model, out->model, sizeof(out->model));
    } else if (blk_backend == BLK_USB) {
        struct xhci_msc_info mi;
        xhci_msc_get_info(&mi);
        out->present = mi.present;
        out->sectors = mi.sectors;
        blk_copy_str("USB", out->backend, sizeof(out->backend));
        blk_copy_str(mi.model, out->model, sizeof(out->model));
    }
}

int blk_read_sector(unsigned int lba, unsigned char *dst) {
    if (blk_backend == BLK_ATA)
        return ata_read_sector(lba, dst);
    if (blk_backend == BLK_AHCI)
        return ahci_read_sector(lba, dst);
    if (blk_backend == BLK_NVME)
        return nvme_read_sector(lba, dst);
    if (blk_backend == BLK_USB)
        return xhci_msc_read_sector(lba, dst);
    return 0;
}

int blk_write_sector(unsigned int lba, const unsigned char *src) {
    if (blk_backend == BLK_ATA)
        return ata_write_sector(lba, src);
    if (blk_backend == BLK_AHCI)
        return ahci_write_sector(lba, src);
    if (blk_backend == BLK_NVME)
        return nvme_write_sector(lba, src);
    if (blk_backend == BLK_USB)
        return xhci_msc_write_sector(lba, src);
    return 0;
}

int blk_read_sectors(unsigned int lba, unsigned int count, unsigned char *dst) {
    if (count == 0u)
        return 1;
    if (blk_backend == BLK_ATA)
        return ata_read_sectors(lba, count, dst);
    if (blk_backend == BLK_AHCI)
        return ahci_read_sectors(lba, count, dst);
    if (blk_backend == BLK_NVME)
        return nvme_read_sectors(lba, count, dst);
    if (blk_backend == BLK_USB)
        return xhci_msc_read_sectors(lba, count, dst);
    return 0;
}

int blk_write_sectors(unsigned int lba, unsigned int count, const unsigned char *src) {
    if (count == 0u)
        return 1;
    if (blk_backend == BLK_ATA)
        return ata_write_sectors(lba, count, src);
    if (blk_backend == BLK_AHCI)
        return ahci_write_sectors(lba, count, src);
    if (blk_backend == BLK_NVME)
        return nvme_write_sectors(lba, count, src);
    if (blk_backend == BLK_USB)
        return xhci_msc_write_sectors(lba, count, src);
    return 0;
}

int blk_flush(void) {
    if (blk_backend == BLK_ATA)
        return ata_flush();
    if (blk_backend == BLK_AHCI)
        return ahci_flush();
    if (blk_backend == BLK_NVME)
        return nvme_flush();
    if (blk_backend == BLK_USB)
        return xhci_msc_flush();
    return 0;
}
