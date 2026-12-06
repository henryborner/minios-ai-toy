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

#define ATA_WAIT_US 5000000ULL /* 5 s wall-clock via monotonic clock */

static struct ata_info ata_dev;
static u8  ata_use_lba;
static u16 ata_heads;
static u16 ata_spt;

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

/* Poll strictly against the kernel monotonic microsecond clock (no fixed
 * iteration cap that cuts off early when a host fsync takes tens of ms). */
/* Diagnostic only: name the status byte a wait gave up on, so a stuck-BSY
 * (0xA0/0x80-style) can be told apart from a floating bus or an error. */
static void ata_dbg_stuck(const char *tag, u8 status) {
    extern void serial_puts(const char *s);
    const char *h = "0123456789ABCDEF";
    char m[56];
    int n = 0;
    while (*tag && n < 40)
        m[n++] = *tag++;
    m[n++] = '0';
    m[n++] = 'x';
    m[n++] = h[(status >> 4) & 15u];
    m[n++] = h[status & 15u];
    m[n++] = '\r';
    m[n++] = '\n';
    m[n] = 0;
    serial_puts(m);
}

static int ata_wait_not_bsy(u16 io) {
    extern unsigned long long kernel_uptime_us(void);
    unsigned long long deadline = kernel_uptime_us() + ATA_WAIT_US;
    u8 s = 0xFFu;
    for (u32 i = 0;; i++) {
        s = ata_inb(io + 7);
        if (s == 0xFFu) {
            ata_dbg_stuck("[ata] wait_not_bsy: floating bus, status=", s);
            return 0;
        }
        if (!(s & ATA_SR_BSY))
            return 1;
        if ((i & 0x3Fu) == 0u) {
            if (kernel_uptime_us() >= deadline) {
                ata_dbg_stuck("[ata] wait_not_bsy: still BSY, status=", s);
                return 0;
            }
            __asm__ __volatile__("pause");
        }
    }
}

static int ata_wait_idle(u16 io, u16 ctrl) {
    extern unsigned long long kernel_uptime_us(void);
    unsigned long long deadline = kernel_uptime_us() + ATA_WAIT_US;
    for (u32 i = 0;; i++) {
        u8 st = ata_inb(io + 7);
        if (st == 0xFFu)
            st = ata_inb(ctrl);
        if ((st & (ATA_SR_BSY | ATA_SR_DRQ)) == 0u)
            return 1;
        if ((i & 0x3Fu) == 0u) {
            if (kernel_uptime_us() >= deadline)
                return 0;
            __asm__ __volatile__("pause");
        }
    }
}

static int ata_wait_ready(u16 io, int want_drq) {
    extern unsigned long long kernel_uptime_us(void);
    unsigned long long deadline = kernel_uptime_us() + ATA_WAIT_US;
    for (u32 i = 0;; i++) {
        u8 s = ata_inb(io + 7);
        if (s == 0xFFu)
            return 0;
        if (s & ATA_SR_BSY) {
            if ((i & 0x3Fu) == 0u) {
                if (kernel_uptime_us() >= deadline)
                    return 0;
                __asm__ __volatile__("pause");
            }
            continue;
        }
        if (s & (ATA_SR_ERR | ATA_SR_DF))
            return 0;
        if (!want_drq || (s & ATA_SR_DRQ))
            return 1;
        if ((i & 0x3Fu) == 0u) {
            if (kernel_uptime_us() >= deadline)
                return 0;
            __asm__ __volatile__("pause");
        }
    }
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

    u16 w1 = 0, w3 = 0, w6 = 0, w49 = 0, w60 = 0, w61 = 0;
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
        } else if (i == 1u) {
            w1 = w;
        } else if (i == 3u) {
            w3 = w;
        } else if (i == 6u) {
            w6 = w;
        } else if (i == 49u) {
            w49 = w;
        } else if (i == 60u) {
            w60 = w;
        } else if (i == 61u) {
            w61 = w;
        }
    }

    u32 lba_secs = ((u32)w61 << 16) | (u32)w60;
    u32 sectors = 0;
    u8 use_lba = 0;
    if ((w49 & 0x0200u) && lba_secs >= 64u) {
        sectors = lba_secs;
        use_lba = 1u;
    } else if (w1 > 0u && w3 > 0u && w3 <= 16u && w6 > 0u && w6 <= 63u) {
        sectors = (u32)w1 * (u32)w3 * (u32)w6;
        use_lba = 0u;
    }
    if (sectors > 0x0FFFFFFFu)
        sectors = 0x0FFFFFFFu;
    if (sectors < 64u)
        return 0;

    int len = 40;
    while (len > 0 && (model[len - 1] == ' ' || model[len - 1] == 0))
        model[--len] = 0;

    ata_use_lba = use_lba;
    ata_heads = w3;
    ata_spt = w6;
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

    ata_use_lba = 0u;
    ata_heads = 0u;
    ata_spt = 0u;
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

static int ata_setup_lba28(u32 lba, u8 sec_cnt, u8 cmd) {
    u16 io = ata_dev.io_base;
    u16 ctrl = ata_dev.ctrl_base;
    if (!ata_dev.present || sec_cnt == 0u || lba >= ata_dev.sectors ||
        (u32)sec_cnt > ata_dev.sectors - lba || lba + (u32)sec_cnt > 0x10000000u)
        return 0;

    if (!ata_wait_idle(io, ctrl))
        return 0;

    if (ata_use_lba) {
        ata_outb(io + 6u, (u8)((ata_dev.slave ? 0xF0u : 0xE0u) | ((lba >> 24) & 0x0Fu)));
        ata_io_delay(ctrl);
        if (!ata_wait_not_bsy(io))
            return 0;

        ata_outb(io + 2u, sec_cnt);
        ata_outb(io + 3u, (u8)(lba & 0xFFu));
        ata_outb(io + 4u, (u8)((lba >> 8) & 0xFFu));
        ata_outb(io + 5u, (u8)((lba >> 16) & 0xFFu));
    } else {
        if (ata_heads == 0u || ata_spt == 0u || sec_cnt != 1u)
            return 0;
        u32 track = lba / (u32)ata_spt;
        u32 sect = (lba % (u32)ata_spt) + 1u;
        u32 head = track % (u32)ata_heads;
        u32 cyl = track / (u32)ata_heads;
        ata_outb(io + 6u, (u8)((ata_dev.slave ? 0xB0u : 0xA0u) | (head & 0x0Fu)));
        ata_io_delay(ctrl);
        if (!ata_wait_not_bsy(io))
            return 0;

        ata_outb(io + 2u, 1u);
        ata_outb(io + 3u, (u8)sect);
        ata_outb(io + 4u, (u8)(cyl & 0xFFu));
        ata_outb(io + 5u, (u8)((cyl >> 8) & 0xFFu));
    }
    ata_outb(io + 7u, cmd);
    ata_io_delay(ctrl);
    return 1;
}

int ata_read_sectors(unsigned int lba, unsigned int count, unsigned char *dst) {
    if (!dst || count == 0u || !ata_dev.present ||
        lba >= ata_dev.sectors || count > ata_dev.sectors - lba)
        return 0;
    u16 io = ata_dev.io_base;
    u32 max_chunk = ata_use_lba ? 8u : 1u;
    u32 done = 0u;
    while (done < count) {
        u32 chunk = count - done;
        if (chunk > max_chunk)
            chunk = max_chunk;
        if (!ata_setup_lba28(lba + done, (u8)chunk, ATA_CMD_READ_PIO))
            return 0;
        for (u32 s = 0; s < chunk; s++) {
            if (!ata_wait_ready(io, 1))
                return 0;
            u8 *p = dst + (done + s) * 512u;
            for (u32 i = 0; i < 256u; i++) {
                u16 w = ata_inw(io);
                p[i * 2u] = (u8)(w & 0xFFu);
                p[i * 2u + 1u] = (u8)(w >> 8);
            }
            ata_io_delay(ata_dev.ctrl_base);
        }
        if (!ata_wait_ready(io, 0))
            return 0;
        done += chunk;
    }
    return 1;
}

int ata_write_sectors(unsigned int lba, unsigned int count, const unsigned char *src) {
    if (!src || count == 0u || !ata_dev.present ||
        lba >= ata_dev.sectors || count > ata_dev.sectors - lba)
        return 0;
    u16 io = ata_dev.io_base;
    u32 max_chunk = ata_use_lba ? 8u : 1u;
    u32 done = 0u;
    while (done < count) {
        u32 chunk = count - done;
        if (chunk > max_chunk)
            chunk = max_chunk;
        if (!ata_setup_lba28(lba + done, (u8)chunk, ATA_CMD_WRITE_PIO))
            return 0;
        for (u32 s = 0; s < chunk; s++) {
            if (!ata_wait_ready(io, 1))
                return 0;
            const u8 *p = src + (done + s) * 512u;
            for (u32 i = 0; i < 256u; i++) {
                u16 w = (u16)p[i * 2u] | ((u16)p[i * 2u + 1u] << 8);
                ata_outw(io, w);
            }
            ata_io_delay(ata_dev.ctrl_base);
        }
        if (!ata_wait_ready(io, 0))
            return 0;
        done += chunk;
    }
    return 1;
}

int ata_read_sector(unsigned int lba, unsigned char *dst) {
    return ata_read_sectors(lba, 1u, dst);
}

int ata_write_sector(unsigned int lba, const unsigned char *src) {
    return ata_write_sectors(lba, 1u, src);
}

int ata_flush(void) {
    if (!ata_dev.present)
        return 1;
    extern void serial_puts(const char *s);
    u16 io = ata_dev.io_base;
    u16 ctrl = ata_dev.ctrl_base;
    if (!ata_wait_idle(io, ctrl))
        return 0;
    ata_outb(io + 6u, ata_dev.slave ? 0xB0u : 0xA0u);
    ata_io_delay(ctrl);
    ata_outb(io + 7u, ATA_CMD_CACHE_FLUSH);
    ata_io_delay(ctrl);
    if (!ata_wait_not_bsy(io)) {
        serial_puts("[ata] flush: wait_not_bsy timed out\r\n");
        return 0;
    }
    u8 s = ata_inb(io + 7u);
    if (s & ATA_SR_ERR) {
        u8 err = ata_inb(io + 1u);
        /* Pre-ATA-4 drives abort FLUSH CACHE (0xE7) with ABRT (bit 2). */
        if (err & 0x04u)
            return 1;
        serial_puts("[ata] flush: device error\r\n");
        return 0;
    }
    if (s & ATA_SR_DF) {
        serial_puts("[ata] flush: device fault\r\n");
        return 0;
    }
    return 1;
}
