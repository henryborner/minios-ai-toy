/* MiniOS 2.0 Unified Block Device Abstraction (ATA IDE -> NVMe -> SATA AHCI -> USB).
 * Supports up to BLK_MAX_DEVS simultaneous block devices.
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

static int blk_devs[BLK_MAX_DEVS];
static int blk_dev_count = 0;
static int blk_cur_idx = 0;

static int blk_kind_at(int index) {
    if (index < 0 || index >= blk_dev_count)
        return BLK_NONE;
    return blk_devs[index];
}

static void blk_copy_str(const char *src, char *dst, unsigned int cap) {
    unsigned int i = 0;
    while (i + 1u < cap && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

int blk_init(void) {
    blk_dev_count = 0;
    blk_cur_idx = 0;
    if (ata_init() && blk_dev_count < BLK_MAX_DEVS)
        blk_devs[blk_dev_count++] = BLK_ATA;
    if (nvme_init() && blk_dev_count < BLK_MAX_DEVS)
        blk_devs[blk_dev_count++] = BLK_NVME;
    if (ahci_init() && blk_dev_count < BLK_MAX_DEVS)
        blk_devs[blk_dev_count++] = BLK_AHCI;
    if (xhci_msc_present() && blk_dev_count < BLK_MAX_DEVS)
        blk_devs[blk_dev_count++] = BLK_USB;
    return (blk_dev_count > 0) ? 1 : 0;
}

int blk_device_count(void) {
    return blk_dev_count;
}

int blk_select(int index) {
    if (index < 0 || index >= blk_dev_count)
        return 0;
    blk_cur_idx = index;
    return 1;
}

int blk_current(void) {
    return (blk_dev_count > 0) ? blk_cur_idx : -1;
}

int blk_dev_present(int index) {
    int kind = blk_kind_at(index);
    if (kind == BLK_ATA)
        return ata_present();
    if (kind == BLK_AHCI)
        return ahci_present();
    if (kind == BLK_NVME)
        return nvme_present();
    if (kind == BLK_USB)
        return xhci_msc_present();
    return 0;
}

void blk_dev_get_info(int index, struct blk_info *out) {
    if (!out)
        return;
    out->present = 0;
    out->sectors = 0;
    out->backend[0] = 0;
    out->model[0] = 0;

    int kind = blk_kind_at(index);
    if (kind == BLK_ATA) {
        struct ata_info ai;
        ata_get_info(&ai);
        out->present = ai.present;
        out->sectors = ai.sectors;
        blk_copy_str("ATA", out->backend, sizeof(out->backend));
        blk_copy_str(ai.model, out->model, sizeof(out->model));
    } else if (kind == BLK_AHCI) {
        struct ahci_info hi;
        ahci_get_info(&hi);
        out->present = hi.present;
        out->sectors = hi.sectors;
        blk_copy_str("AHCI", out->backend, sizeof(out->backend));
        blk_copy_str(hi.model, out->model, sizeof(out->model));
    } else if (kind == BLK_NVME) {
        struct nvme_info ni;
        nvme_get_info(&ni);
        out->present = ni.present;
        out->sectors = ni.sectors;
        blk_copy_str("NVME", out->backend, sizeof(out->backend));
        blk_copy_str(ni.model, out->model, sizeof(out->model));
    } else if (kind == BLK_USB) {
        struct xhci_msc_info mi;
        xhci_msc_get_info(&mi);
        out->present = mi.present;
        out->sectors = mi.sectors;
        blk_copy_str("USB", out->backend, sizeof(out->backend));
        blk_copy_str(mi.model, out->model, sizeof(out->model));
    }
}

int blk_dev_read_sector(int index, unsigned int lba, unsigned char *dst) {
    int kind = blk_kind_at(index);
    if (kind == BLK_ATA)
        return ata_read_sector(lba, dst);
    if (kind == BLK_AHCI)
        return ahci_read_sector(lba, dst);
    if (kind == BLK_NVME)
        return nvme_read_sector(lba, dst);
    if (kind == BLK_USB)
        return xhci_msc_read_sector(lba, dst);
    return 0;
}

int blk_dev_write_sector(int index, unsigned int lba, const unsigned char *src) {
    int kind = blk_kind_at(index);
    if (kind == BLK_ATA)
        return ata_write_sector(lba, src);
    if (kind == BLK_AHCI)
        return ahci_write_sector(lba, src);
    if (kind == BLK_NVME)
        return nvme_write_sector(lba, src);
    if (kind == BLK_USB)
        return xhci_msc_write_sector(lba, src);
    return 0;
}

int blk_dev_read_sectors(int index, unsigned int lba, unsigned int count, unsigned char *dst) {
    if (count == 0u)
        return 1;
    int kind = blk_kind_at(index);
    if (kind == BLK_ATA)
        return ata_read_sectors(lba, count, dst);
    if (kind == BLK_AHCI)
        return ahci_read_sectors(lba, count, dst);
    if (kind == BLK_NVME)
        return nvme_read_sectors(lba, count, dst);
    if (kind == BLK_USB)
        return xhci_msc_read_sectors(lba, count, dst);
    return 0;
}

int blk_dev_write_sectors(int index, unsigned int lba, unsigned int count, const unsigned char *src) {
    if (count == 0u)
        return 1;
    int kind = blk_kind_at(index);
    if (kind == BLK_ATA)
        return ata_write_sectors(lba, count, src);
    if (kind == BLK_AHCI)
        return ahci_write_sectors(lba, count, src);
    if (kind == BLK_NVME)
        return nvme_write_sectors(lba, count, src);
    if (kind == BLK_USB)
        return xhci_msc_write_sectors(lba, count, src);
    return 0;
}

int blk_dev_flush(int index) {
    int kind = blk_kind_at(index);
    if (kind == BLK_ATA)
        return ata_flush();
    if (kind == BLK_AHCI)
        return ahci_flush();
    if (kind == BLK_NVME)
        return nvme_flush();
    if (kind == BLK_USB)
        return xhci_msc_flush();
    return 0;
}

int blk_present(void) {
    return blk_dev_present(blk_cur_idx);
}

void blk_get_info(struct blk_info *out) {
    blk_dev_get_info(blk_cur_idx, out);
}

int blk_read_sector(unsigned int lba, unsigned char *dst) {
    return blk_dev_read_sector(blk_cur_idx, lba, dst);
}

int blk_write_sector(unsigned int lba, const unsigned char *src) {
    return blk_dev_write_sector(blk_cur_idx, lba, src);
}

int blk_read_sectors(unsigned int lba, unsigned int count, unsigned char *dst) {
    return blk_dev_read_sectors(blk_cur_idx, lba, count, dst);
}

int blk_write_sectors(unsigned int lba, unsigned int count, const unsigned char *src) {
    return blk_dev_write_sectors(blk_cur_idx, lba, count, src);
}

int blk_flush(void) {
    return blk_dev_flush(blk_cur_idx);
}
