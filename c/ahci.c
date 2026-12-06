/* MiniOS 2.0 SATA AHCI 1.0+ Synchronous Polling DMA Driver.
 * 100% original MIT code. Single command slot (Slot 0), 32-bit low DMA bounce
 * buffers (PAE-safe even with >4 GiB host RAM), LBA48 READ/WRITE/FLUSH EXT.
 */
#include "ahci.h"
#include "pci.h"

extern unsigned long long kernel_uptime_us(void);
/* Wall-clock budget for every port wait.  A spin count is not a timeout:
 * 500000 port reads is milliseconds on a fast host, so it cut the wait
 * short long before the intended 2 s - the same bug 4fb3d16 fixed in
 * ata.c and nvme.c. */
#define AHCI_WAIT_US 2000000ull

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long long u64;

/* HBA Generic Host Control registers (32-bit dword indices) */
#define HBA_CAP    (0x00u / 4u)
#define HBA_GHC    (0x04u / 4u)
#define HBA_IS     (0x08u / 4u)
#define HBA_PI     (0x0Cu / 4u)
#define HBA_CAP2   (0x24u / 4u)
#define HBA_BOHC   (0x28u / 4u)

#define GHC_AE     (1u << 31)
#define GHC_IE     (1u << 1)

/* Port registers (dword indices relative to port base 0x100 + port*0x80) */
#define P_CLB      (0x00u / 4u)
#define P_CLBU     (0x04u / 4u)
#define P_FB       (0x08u / 4u)
#define P_FBU      (0x0Cu / 4u)
#define P_IS       (0x10u / 4u)
#define P_IE       (0x14u / 4u)
#define P_CMD      (0x18u / 4u)
#define P_TFD      (0x20u / 4u)
#define P_SIG      (0x24u / 4u)
#define P_SSTS     (0x28u / 4u)
#define P_SERR     (0x30u / 4u)
#define P_CI       (0x38u / 4u)

#define PCMD_ST    (1u << 0)
#define PCMD_SUD   (1u << 1)
#define PCMD_POD   (1u << 2)
#define PCMD_FRE   (1u << 4)
#define PCMD_FR    (1u << 14)
#define PCMD_CR    (1u << 15)

#define PIS_TFES   (1u << 30)

#define TFD_ERR    (1u << 0)
#define TFD_BSY    (1u << 7)

#define SATA_SIG_ATA 0x00000101u

/* ATA commands issued via Register H2D FIS (0x27) */
#define ATA_CMD_IDENTIFY        0xECu
#define ATA_CMD_READ_DMA_EXT    0x25u
#define ATA_CMD_WRITE_DMA_EXT   0x35u
#define ATA_CMD_FLUSH_CACHE_EXT 0xEAu
#define ATA_CMD_FLUSH_CACHE     0xE7u

/* DMA layout inside a single 2-page (8 KiB) contiguous low buffer:
 *   0x0000..0x03FF (1024 B, 1024B aligned): Command List (32 x 32 B)
 *   0x0400..0x04FF ( 256 B,  256B aligned): Received FIS
 *   0x0500..0x05FF ( 256 B,  128B aligned): Command Table for Slot 0
 *   0x1000..0x1FFF (4096 B, 4096B aligned): Sector DMA Bounce Buffer
 */
#define OFF_CLB   0x0000u
#define OFF_FB    0x0400u
#define OFF_CTBA  0x0500u
#define OFF_DATA  0x1000u

static volatile u32 *ahci_abar;
static volatile u32 *ahci_port;
static u8           *ahci_dma_virt;
static u32           ahci_dma_phys;
static struct ahci_info ahci_dev;

static void ahci_memzero(void *dst, u32 len) {
    volatile u8 *p = (volatile u8 *)dst;
    for (u32 i = 0; i < len; i++)
        p[i] = 0;
}

static void ahci_memcpy(void *dst, const void *src, u32 len) {
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    for (u32 i = 0; i < len; i++)
        d[i] = s[i];
}

static int ahci_stop_port(volatile u32 *p) {
    u32 cmd = p[P_CMD];
    cmd &= ~(PCMD_ST | PCMD_FRE);
    p[P_CMD] = cmd;
    unsigned long long dl = kernel_uptime_us() + AHCI_WAIT_US;
    for (u32 i = 0;; i++) {
        u32 cur = p[P_CMD];
        if (!(cur & (PCMD_FR | PCMD_CR)))
            return 1;
        if ((i & 0x3FFu) == 0u && kernel_uptime_us() >= dl)
            return 0;
    }
}

static int ahci_start_port(volatile u32 *p) {
    unsigned long long dl = kernel_uptime_us() + AHCI_WAIT_US;
    for (u32 i = 0; i < 400000000u; i++) {
        if (!(p[P_CMD] & PCMD_CR))
            break;
        if ((i & 0x3FFu) == 0u && kernel_uptime_us() >= dl)
            break;
    }
    if (p[P_CMD] & PCMD_CR)
        return 0;
    u32 cmd = p[P_CMD];
    cmd |= (PCMD_FRE | PCMD_SUD | PCMD_POD);
    p[P_CMD] = cmd;
    cmd |= PCMD_ST;
    p[P_CMD] = cmd;
    return 1;
}

static void ahci_recover_port(volatile u32 *p) {
    ahci_stop_port(p);
    p[P_SERR] = p[P_SERR];
    p[P_IS] = p[P_IS];
    ahci_start_port(p);
}

static int ahci_exec_port(volatile u32 *p, u8 ata_cmd, u32 lba,
                          int is_write, u32 data_len) {
    if ((p[P_CI] & 1u) != 0u) {
        ahci_recover_port(p);
        return 0;
    }
    /* Wait for port Task File not busy (BSY=0x80, DRQ=0x08). */
    unsigned long long dl = kernel_uptime_us() + AHCI_WAIT_US;
    for (u32 i = 0; i < 400000000u; i++) {
        if (!(p[P_TFD] & 0x88u))
            break;
        if ((i & 0x3FFu) == 0u && kernel_uptime_us() >= dl)
            break;
    }
    if (p[P_TFD] & 0x88u)
        return 0;

    p[P_IS] = 0xFFFFFFFFu;

    /* Command Header 0 (32 bytes at OFF_CLB) */
    volatile u32 *hdr = (volatile u32 *)(ahci_dma_virt + OFF_CLB);
    u32 dw0 = 5u; /* CFL = 5 dwords (20-byte Register H2D FIS) */
    if (is_write)
        dw0 |= (1u << 6); /* W = Host-to-Device */
    if (data_len > 0u)
        dw0 |= (1u << 16); /* PRDTL = 1 entry */
    hdr[0] = dw0;
    hdr[1] = 0u; /* PRDBC */
    hdr[2] = ahci_dma_phys + OFF_CTBA;
    hdr[3] = 0u;
    hdr[4] = 0u; hdr[5] = 0u; hdr[6] = 0u; hdr[7] = 0u;

    /* Command Table (at OFF_CTBA) */
    u8 *ct = ahci_dma_virt + OFF_CTBA;
    ahci_memzero(ct, 0xA0u);

    /* Register H2D FIS */
    ct[0] = 0x27u; /* FIS_TYPE_REG_H2D */
    ct[1] = 0x80u; /* C = Command */
    ct[2] = ata_cmd;
    ct[4] = (u8)(lba & 0xFFu);
    ct[5] = (u8)((lba >> 8) & 0xFFu);
    ct[6] = (u8)((lba >> 16) & 0xFFu);
    ct[7] = (ata_cmd == ATA_CMD_IDENTIFY) ? 0x00u : 0x40u; /* LBA mode */
    ct[8] = (u8)((lba >> 24) & 0xFFu);
    ct[12] = (data_len > 0u) ? (u8)(data_len >> 9) : 0u; /* sector count (1..8) */

    if (data_len > 0u) {
        volatile u32 *prdt = (volatile u32 *)(ct + 0x80u);
        prdt[0] = ahci_dma_phys + OFF_DATA;
        prdt[1] = 0u;
        prdt[2] = 0u;
        prdt[3] = (data_len - 1u); /* DBC = byte count - 1 */
    }

    __asm__ __volatile__("nop" : : : "memory");
    p[P_CI] = 1u;

    /* Poll until Command Issue bit 0 clears or error fires. */
    unsigned long long t0 = kernel_uptime_us();
    for (u32 spin = 0; spin < 400000000u; spin++) {
        u32 is = p[P_IS];
        if (is & 0x78000000u) {
            p[P_IS] = is;
            ahci_recover_port(p);
            return 0;
        }
        if (!(p[P_CI] & 1u))
            break;
        if ((spin & 0x3FFFu) == 0u && (kernel_uptime_us() - t0) > 3000000ull) {
            ahci_recover_port(p);
            return 0;
        }
    }
    if (p[P_CI] & 1u) {
        ahci_recover_port(p);
        return 0;
    }
    if (p[P_IS] & 0x78000000u) {
        ahci_recover_port(p);
        return 0;
    }
    if (p[P_TFD] & (TFD_ERR | TFD_BSY)) {
        ahci_recover_port(p);
        return 0;
    }
    if (data_len > 0u && hdr[1] != data_len)
        return 0;
    return 1;
}

static int ahci_parse_identify(const u16 *id, u32 *out_sectors, char *out_model) {
    if ((id[106] & 0xC000u) == 0x4000u && (id[106] & (1u << 12)) != 0u) {
        u32 words_per_lsec = (u32)id[117] | ((u32)id[118] << 16);
        if (words_per_lsec > 256u)
            return 0;
    }
    u64 lba48 = 0ULL;
    if (id[83] & (1u << 10)) {
        lba48 = (u64)id[100]
              | ((u64)id[101] << 16)
              | ((u64)id[102] << 32)
              | ((u64)id[103] << 48);
    }
    u32 lba28 = (u32)id[60] | ((u32)id[61] << 16);
    if (lba48 > 0xFFFFFFFFULL)
        *out_sectors = 0xFFFFFFFFu;
    else if (lba48 > 0ULL)
        *out_sectors = (u32)lba48;
    else
        *out_sectors = lba28;

    int k = 0;
    for (int w = 27; w <= 46; w++) {
        char hi = (char)((id[w] >> 8) & 0xFFu);
        char lo = (char)(id[w] & 0xFFu);
        if (k < 40) out_model[k++] = hi ? hi : ' ';
        if (k < 40) out_model[k++] = lo ? lo : ' ';
    }
    while (k > 0 && out_model[k - 1] == ' ')
        k--;
    out_model[k] = 0;
    return 1;
}

static int ahci_looks_like_hybrid_iso(const u8 *mbr) {
    /* MiniOS-C.iso MBR signature 0x4D494E49 ("INIM") at 440 + part1 type 0x17. */
    if (mbr[510] == 0x55u && mbr[511] == 0xAAu &&
        mbr[440] == 0x49u && mbr[441] == 0x4Eu &&
        mbr[442] == 0x49u && mbr[443] == 0x4Du &&
        mbr[450] == 0x17u)
        return 1;
    return 0;
}

static int ahci_probe_port(u32 port_idx, u32 *out_sectors, char *out_model, int *is_iso) {
    volatile u32 *p = ahci_abar + (0x100u + port_idx * 0x80u) / 4u;
    u32 ssts = p[P_SSTS];
    u32 det = ssts & 0x0Fu;
    u32 ipm = (ssts >> 8) & 0x0Fu;
    if (det != 3u || ipm != 1u)
        return 0;
    if (p[P_SIG] != SATA_SIG_ATA)
        return 0;

    if (!ahci_stop_port(p))
        return 0;

    ahci_memzero(ahci_dma_virt, 0x2000u);
    p[P_CLB]  = ahci_dma_phys + OFF_CLB;
    p[P_CLBU] = 0u;
    p[P_FB]   = ahci_dma_phys + OFF_FB;
    p[P_FBU]  = 0u;
    p[P_IE]   = 0u;
    p[P_SERR] = 0xFFFFFFFFu;
    p[P_IS]   = 0xFFFFFFFFu;

    if (!ahci_start_port(p))
        return 0;

    if (!ahci_exec_port(p, ATA_CMD_IDENTIFY, 0u, 0, 512u)) {
        (void)ahci_stop_port(p);
        return 0;
    }

    u16 id[256];
    ahci_memcpy(id, ahci_dma_virt + OFF_DATA, 512u);
    u32 secs = 0;
    char model[44];
    if (!ahci_parse_identify(id, &secs, model)) {
        (void)ahci_stop_port(p);
        return 0;
    }
    if (secs == 0u) {
        (void)ahci_stop_port(p);
        return 0;
    }

    *is_iso = 0;
    if (!ahci_exec_port(p, ATA_CMD_READ_DMA_EXT, 0u, 0, 512u)) {
        (void)ahci_stop_port(p);
        return 0;
    }
    if (ahci_looks_like_hybrid_iso(ahci_dma_virt + OFF_DATA))
        *is_iso = 1;

    *out_sectors = secs;
    for (int i = 0; i < 44; i++)
        out_model[i] = model[i];
    return 1;
}

int ahci_init(void) {
    ahci_dev.present = 0;
    ahci_dev.sectors = 0;
    ahci_dev.port = 0;
    ahci_dev.model[0] = 0;
    ahci_abar = 0;
    ahci_port = 0;

    for (int ctrl = 0; ctrl < 4; ctrl++) {
        struct pci_dev dev;
        if (!pci_find_class_nth(0x01u, 0x06u, 0x01, ctrl, &dev))
            break;

        int is_io = 0;
        u64 abar_phys = pci_read_bar(&dev, 5, &is_io);
        if (is_io || abar_phys < 0x00100000ULL)
            continue;

        pci_enable_bus_master_mmio(&dev);
        volatile u32 *abar = (volatile u32 *)kernel_mmio_map(abar_phys, 0x1100u);
        if (!abar)
            continue;

        /* BIOS/OS Handoff if supported by HBA (CAP2 bit 0). */
        if (abar[HBA_CAP2] & 1u) {
            abar[HBA_BOHC] |= 2u; /* OOS = 1 */
            unsigned long long bdl = kernel_uptime_us() + AHCI_WAIT_US;
            for (u32 i = 0; i < 400000000u; i++) {
                if (!(abar[HBA_BOHC] & 1u))
                    break;
                if ((i & 0x3FFu) == 0u && kernel_uptime_us() >= bdl)
                    break;
            }
        }

        /* Enable AHCI mode, keep interrupts masked (polling). */
        abar[HBA_GHC] = (abar[HBA_GHC] | GHC_AE) & ~GHC_IE;

        if (!ahci_dma_virt) {
            ahci_dma_virt = (u8 *)kernel_dma_alloc_low(2u, &ahci_dma_phys);
            if (!ahci_dma_virt)
                return 0;
        }

        ahci_abar = abar;
        u32 pi = abar[HBA_PI];

        int fallback_port = -1;
        u32 fallback_secs = 0;
        char fallback_model[44];
        fallback_model[0] = 0;

        int chosen_port = -1;
        u32 chosen_secs = 0;
        char chosen_model[44];
        chosen_model[0] = 0;

        for (u32 port = 0; port < 32u; port++) {
            if (!(pi & (1u << port)))
                continue;
            u32 secs = 0;
            char model[44];
            int is_iso = 0;
            if (!ahci_probe_port(port, &secs, model, &is_iso))
                continue;
            if (!is_iso) {
                chosen_port = (int)port;
                chosen_secs = secs;
                for (int i = 0; i < 44; i++)
                    chosen_model[i] = model[i];
                break;
            }
            /* Keep hybrid ISO disk as fallback only if no data disk is found. */
            if (fallback_port < 0) {
                fallback_port = (int)port;
                fallback_secs = secs;
                for (int i = 0; i < 44; i++)
                    fallback_model[i] = model[i];
            }
            (void)ahci_stop_port(abar + (0x100u + port * 0x80u) / 4u);
        }

        if (chosen_port < 0 && fallback_port >= 0) {
            u32 secs = 0;
            char model[44];
            int dummy = 0;
            if (ahci_probe_port((u32)fallback_port, &secs, model, &dummy)) {
                chosen_port = fallback_port;
                chosen_secs = fallback_secs;
                for (int i = 0; i < 44; i++)
                    chosen_model[i] = fallback_model[i];
            }
        }

        if (chosen_port >= 0) {
            ahci_port = abar + (0x100u + (u32)chosen_port * 0x80u) / 4u;
            ahci_dev.present = 1u;
            ahci_dev.sectors = chosen_secs;
            ahci_dev.port = (u8)chosen_port;
            for (int i = 0; i < 44; i++)
                ahci_dev.model[i] = chosen_model[i];

            serial_puts("[ahci] port=");
            serial_u32((u32)chosen_port);
            serial_puts(" sectors=");
            serial_u32(chosen_secs);
            serial_puts(" model=");
            serial_puts(ahci_dev.model);
            serial_puts("\r\n");
            return 1;
        }
    }
    return 0;
}

int ahci_present(void) {
    return ahci_dev.present != 0u;
}

void ahci_get_info(struct ahci_info *out) {
    if (out)
        *out = ahci_dev;
}

int ahci_read_sectors(u32 lba, u32 count, u8 *dst) {
    if (!ahci_dev.present || !ahci_port || !dst || count == 0u ||
        lba >= ahci_dev.sectors || count > ahci_dev.sectors - lba)
        return 0;
    u32 done = 0u;
    while (done < count) {
        u32 chunk = count - done;
        if (chunk > 8u)
            chunk = 8u;
        u32 bytes = chunk * 512u;
        if (!ahci_exec_port(ahci_port, ATA_CMD_READ_DMA_EXT, lba + done, 0, bytes))
            return 0;
        ahci_memcpy(dst + done * 512u, ahci_dma_virt + OFF_DATA, bytes);
        done += chunk;
    }
    return 1;
}

int ahci_write_sectors(u32 lba, u32 count, const u8 *src) {
    if (!ahci_dev.present || !ahci_port || !src || count == 0u ||
        lba >= ahci_dev.sectors || count > ahci_dev.sectors - lba)
        return 0;
    u32 done = 0u;
    while (done < count) {
        u32 chunk = count - done;
        if (chunk > 8u)
            chunk = 8u;
        u32 bytes = chunk * 512u;
        ahci_memcpy(ahci_dma_virt + OFF_DATA, src + done * 512u, bytes);
        if (!ahci_exec_port(ahci_port, ATA_CMD_WRITE_DMA_EXT, lba + done, 1, bytes))
            return 0;
        done += chunk;
    }
    return 1;
}

int ahci_read_sector(u32 lba, u8 *dst) {
    return ahci_read_sectors(lba, 1u, dst);
}

int ahci_write_sector(u32 lba, const u8 *src) {
    return ahci_write_sectors(lba, 1u, src);
}

int ahci_flush(void) {
    if (!ahci_dev.present || !ahci_port)
        return 0;
    if (ahci_exec_port(ahci_port, ATA_CMD_FLUSH_CACHE_EXT, 0u, 0, 0u))
        return 1;
    return ahci_exec_port(ahci_port, ATA_CMD_FLUSH_CACHE, 0u, 0, 0u);
}
