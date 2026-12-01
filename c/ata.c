/* MiniOS 2.0 ATA/IDE 28-bit LBA PIO block driver.
 * 100% original MIT code. Polling PIO with nIEN=1 (no IRQ dependency).
 */
#include "ata.h"

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;

#define ATA_SR_BSY  0x80u
#define ATA_SR_DRDY 0x40u
#define ATA_SR_DF   0x20u
#define ATA_SR_DRQ  0x08u
#define ATA_SR_ERR  0x01u

#define ATA_CMD_READ_PIO    0x20u
#define ATA_CMD_WRITE_PIO   0x30u
#define ATA_CMD_CACHE_FLUSH 0xE7u
#define ATA_CMD_IDENTIFY    0xECu

#define ATA_POLL_LIMIT 200000u

static struct ata_info ata_dev;

static inline u8 ata_inb(u16 port) {
    u8 v;
    __asm__ __volatile__("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void ata_outb(u16 port, u8 v) {
    __asm__ __volatile__("outb %0, %1" : : "a"(v), "Nd"(port));
}

static inline u16 ata_inw(u16 port) {
    u16 v;
    __asm__ __volatile__("inw %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void ata_outw(u16 port, u16 v) {
    __asm__ __volatile__("outw %0, %1" : : "a"(v), "Nd"(port));
}

static void ata_io_delay(u16 ctrl) {
    (void)ata_inb(ctrl);
    (void)ata_inb(ctrl);
    (void)ata_inb(ctrl);
    (void)ata_inb(ctrl);
}

static int ata_wait_not_bsy(u16 io) {
    for (u32 i = 0; i < ATA_POLL_LIMIT; i++) {
        u8 s = ata_inb(io + 7);
        if (s == 0xFFu)
            return 0;
        if (!(s & ATA_SR_BSY))
            return 1;
    }
    return 0;
}

static int ata_wait_ready(u16 io, int want_drq) {
    for (u32 i = 0; i < ATA_POLL_LIMIT; i++) {
        u8 s = ata_inb(io + 7);
        if (s == 0xFFu)
            return 0;
        if (s & ATA_SR_BSY)
            continue;
        if (s & (ATA_SR_ERR | ATA_SR_DF))
            return 0;
        if (!want_drq || (s & ATA_SR_DRQ))
            return 1;
    }
    return 0;
}

static int ata_probe_one(u16 io, u16 ctrl, u8 slave) {
    /* Mask IDE IRQs on this channel so probing never triggers unhandled IRQ14/15. */
    ata_outb(ctrl, 0x02u);
    ata_outb(io + 6u, slave ? 0xB0u : 0xA0u);
    ata_io_delay(ctrl);

    if (ata_inb(io + 7u) == 0xFFu)
        return 0;

    ata_outb(io + 2u, 0u);
    ata_outb(io + 3u, 0u);
    ata_outb(io + 4u, 0u);
    ata_outb(io + 5u, 0u);
    ata_outb(io + 7u, ATA_CMD_IDENTIFY);
    ata_io_delay(ctrl);

    u8 s = ata_inb(io + 7u);
    if (s == 0u || s == 0xFFu)
        return 0;

    if (!ata_wait_not_bsy(io))
        return 0;

    /* Reject ATAPI (0x14/0xEB) or SATA (0x3C/0xC3) devices. */
    if (ata_inb(io + 4u) != 0u || ata_inb(io + 5u) != 0u)
        return 0;

    if (!ata_wait_ready(io, 1))
        return 0;

    u16 w60 = 0, w61 = 0;
    char model[44];
    for (int i = 0; i < 44; i++)
        model[i] = 0;

    for (u32 i = 0; i < 256u; i++) {
        u16 w = ata_inw(io);
        if (i >= 27u && i <= 46u) {
            u32 idx = (i - 27u) * 2u;
            u8 hi = (u8)(w >> 8);
            u8 lo = (u8)(w & 0xFFu);
            model[idx] = (hi >= 32u && hi < 127u) ? (char)hi : ' ';
            model[idx + 1u] = (lo >= 32u && lo < 127u) ? (char)lo : ' ';
        } else if (i == 60u) {
            w60 = w;
        } else if (i == 61u) {
            w61 = w;
        }
    }

    u32 sectors = ((u32)w61 << 16) | (u32)w60;
    if (sectors > 0x0FFFFFFFu)
        sectors = 0x0FFFFFFFu;
    if (sectors < 64u)
        return 0;

    int len = 40;
    while (len > 0 && (model[len - 1] == ' ' || model[len - 1] == 0))
        model[--len] = 0;

    ata_dev.present = 1u;
    ata_dev.sectors = sectors;
    ata_dev.io_base = io;
    ata_dev.ctrl_base = ctrl;
    ata_dev.slave = slave;
    for (int i = 0; i < 44; i++)
        ata_dev.model[i] = model[i];
    return 1;
}

int ata_init(void) {
    static const u16 io_ports[2] = { 0x1F0u, 0x170u };
    static const u16 ctrl_ports[2] = { 0x3F6u, 0x376u };

    ata_dev.present = 0u;
    ata_dev.sectors = 0u;
    ata_dev.io_base = 0u;
    ata_dev.ctrl_base = 0u;
    ata_dev.slave = 0u;
    for (int i = 0; i < 44; i++)
        ata_dev.model[i] = 0;

    for (int ch = 0; ch < 2; ch++) {
        for (u8 sl = 0; sl < 2u; sl++) {
            if (ata_probe_one(io_ports[ch], ctrl_ports[ch], sl))
                return 1;
        }
    }
    return 0;
}

int ata_present(void) {
    return ata_dev.present ? 1 : 0;
}

void ata_get_info(struct ata_info *out) {
    if (!out)
        return;
    *out = ata_dev;
}

static int ata_setup_lba28(u32 lba, u8 cmd) {
    u16 io = ata_dev.io_base;
    u16 ctrl = ata_dev.ctrl_base;
    if (!ata_dev.present || lba >= ata_dev.sectors || lba >= 0x10000000u)
        return 0;

    ata_outb(io + 6u, (u8)((ata_dev.slave ? 0xF0u : 0xE0u) | ((lba >> 24) & 0x0Fu)));
    ata_io_delay(ctrl);
    if (!ata_wait_not_bsy(io))
        return 0;

    ata_outb(io + 2u, 1u);
    ata_outb(io + 3u, (u8)(lba & 0xFFu));
    ata_outb(io + 4u, (u8)((lba >> 8) & 0xFFu));
    ata_outb(io + 5u, (u8)((lba >> 16) & 0xFFu));
    ata_outb(io + 7u, cmd);
    ata_io_delay(ctrl);
    return 1;
}

int ata_read_sector(unsigned int lba, unsigned char *dst) {
    if (!dst || !ata_setup_lba28(lba, ATA_CMD_READ_PIO))
        return 0;
    u16 io = ata_dev.io_base;
    if (!ata_wait_ready(io, 1))
        return 0;
    for (u32 i = 0; i < 256u; i++) {
        u16 w = ata_inw(io);
        dst[i * 2u] = (u8)(w & 0xFFu);
        dst[i * 2u + 1u] = (u8)(w >> 8);
    }
    ata_io_delay(ata_dev.ctrl_base);
    return 1;
}

int ata_write_sector(unsigned int lba, const unsigned char *src) {
    if (!src || !ata_setup_lba28(lba, ATA_CMD_WRITE_PIO))
        return 0;
    u16 io = ata_dev.io_base;
    if (!ata_wait_ready(io, 1))
        return 0;
    for (u32 i = 0; i < 256u; i++) {
        u16 w = (u16)src[i * 2u] | ((u16)src[i * 2u + 1u] << 8);
        ata_outw(io, w);
    }
    ata_io_delay(ata_dev.ctrl_base);
    return ata_wait_ready(io, 0);
}

int ata_flush(void) {
    if (!ata_dev.present)
        return 1;
    u16 io = ata_dev.io_base;
    u16 ctrl = ata_dev.ctrl_base;
    ata_outb(io + 6u, ata_dev.slave ? 0xB0u : 0xA0u);
    ata_io_delay(ctrl);
    ata_outb(io + 7u, ATA_CMD_CACHE_FLUSH);
    ata_io_delay(ctrl);
    return ata_wait_ready(io, 0);
}
