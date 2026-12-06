/* MiniOS 2.0 Polling Intel e1000 Ethernet Driver (MIT, 100% original).
 *
 * Scope:
 *   - PCI class 02/00 discovery, vendor 0x8086 (QEMU 0x100E and 0x10D3)
 *   - BAR0 128 KiB MMIO window via kernel_mmio_map() (PAE safe)
 *   - Software reset, MAC from RAL0/RAH0 with EERD EEPROM fallback, SLU
 *   - 9 physically contiguous low DMA pages: 8 RX + 8 TX descriptors and
 *     8 x 2 KiB RX buffers + 8 x 2 KiB TX buffers
 *   - Fully polling TX/RX, no interrupts, no MSI, no IOAPIC
 *
 * MiniCC self-host compatible: no VLA, no compound literals, no packed
 * bitfields, no 64-bit division, no empty inline assembly templates.
 */
#include "e1000.h"

extern unsigned long long kernel_uptime_us(void);
#include "pci.h"

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long long u64;

#define E1000_BARRIER() __asm__ __volatile__("nop" : : : "memory")

#define E1000_MMIO_LEN   0x20000u   /* 128 KiB BAR0 window */
#define E1000_RX_DESC    8u
#define E1000_TX_DESC    8u
#define E1000_DESC_SZ    16u
#define E1000_RING_LEN   (E1000_RX_DESC * E1000_DESC_SZ)  /* 128 B */

/* DMA page offsets inside the 9-page block. */
#define E1000_OFF_RX_RING 0x0000u
#define E1000_OFF_TX_RING 0x0800u
#define E1000_OFF_RX_BUF  0x1000u
#define E1000_OFF_TX_BUF  0x5000u
#define E1000_BUF_SIZE    2048u

/* Register offsets (BAR0). */
#define E1000_CTRL   0x0000u
#define E1000_STATUS 0x0008u
#define E1000_EERD   0x0014u
#define E1000_ICR    0x00C0u
#define E1000_IMC    0x00D8u
#define E1000_RCTL   0x0100u
#define E1000_TCTL   0x0400u
#define E1000_TIPG   0x0410u
#define E1000_RDBAL  0x2800u
#define E1000_RDBAH  0x2804u
#define E1000_RDLEN  0x2808u
#define E1000_RDH    0x2810u
#define E1000_RDT    0x2818u
#define E1000_TDBAL  0x3800u
#define E1000_TDBAH  0x3804u
#define E1000_TDLEN  0x3808u
#define E1000_TDH    0x3810u
#define E1000_TDT    0x3818u
#define E1000_MTA    0x5200u
#define E1000_RAL0   0x5400u
#define E1000_RAH0   0x5404u

static volatile u32 *e1000_mmio;
static int           e1000_ok;
static u8            e1000_mac[6];
static volatile u32 *e1000_rx_ring;
static volatile u32 *e1000_tx_ring;
static u32           e1000_rx_phys;
static u32           e1000_tx_phys;
static u8           *e1000_dma;
static u32           e1000_dma_phys;
static u32           e1000_rx_cur;
static u32           e1000_tx_cur;
static u32           e1000_tx_pkts;
static u32           e1000_rx_pkts;
static u32           e1000_rx_dropped;
static int           e1000_is_82574;
static int           e1000_rx_drop_tail;

static void e1000_wr(u32 off, u32 val)
{
    e1000_mmio[off >> 2] = val;
    E1000_BARRIER();
}

static u32 e1000_rd(u32 off)
{
    u32 v = e1000_mmio[off >> 2];
    E1000_BARRIER();
    return v;
}

/* Poll until (reg & mask) == 0, bounded by wall-clock ticks and a spin cap. */
static int e1000_wait_clear(u32 off, u32 mask, u32 ticks)
{
    /* Same rule as the rest of the driver: the tick budget decides, and the
     * iteration count is only a guard against a clock that stands still.  The
     * old `spin > 1000000` won on a fast host and turned the budget into a
     * few milliseconds. */
    unsigned long long dl = kernel_uptime_us() + (unsigned long long)ticks * 10000ull;
    for (u32 spin = 0; spin < 400000000u; spin++) {
        if ((e1000_rd(off) & mask) == 0u)
            return 1;
        if ((spin & 0x3FFu) == 0u && kernel_uptime_us() >= dl)
            return 0;
    }
    return 0;
}

/* Read one 16-bit EEPROM word through EERD (poll DONE, tolerate bit 1). */
static int e1000_eeprom_read(u8 addr, u16 *out)
{
    u32 i;
    u32 v;

    if (e1000_is_82574) {
        e1000_wr(E1000_EERD, ((u32)addr << 2) | 1u);
    } else {
        e1000_wr(E1000_EERD, ((u32)addr << 8) | 1u);
    }
    /* Wall clock, not a read count: MMIO reads are fast enough that 100000 of
     * them finish well inside the time an EEPROM word really needs, and the
     * cap then becomes the timeout instead of the budget. */
    unsigned long long dl = kernel_uptime_us() + 100000ull;
    for (i = 0u;; i++) {
        v = e1000_rd(E1000_EERD);
        if (e1000_is_82574 ? ((v & 0x2u) != 0u) : ((v & 0x10u) != 0u)) {
            *out = (u16)(v >> 16);
            return 1;
        }
        if ((i & 0x3FFu) == 0u && kernel_uptime_us() >= dl)
            return 0;
    }
}

static void e1000_mac_from_eeprom(void)
{
    u16 w0 = 0u;
    u16 w1 = 0u;
    u16 w2 = 0u;
    int ok = 1;

    if (!e1000_eeprom_read(0u, &w0))
        ok = 0;
    if (!e1000_eeprom_read(1u, &w1))
        ok = 0;
    if (!e1000_eeprom_read(2u, &w2))
        ok = 0;
    if (!ok)
        return;
    e1000_mac[0] = (u8)(w0 & 0xFFu);
    e1000_mac[1] = (u8)((w0 >> 8) & 0xFFu);
    e1000_mac[2] = (u8)(w1 & 0xFFu);
    e1000_mac[3] = (u8)((w1 >> 8) & 0xFFu);
    e1000_mac[4] = (u8)(w2 & 0xFFu);
    e1000_mac[5] = (u8)((w2 >> 8) & 0xFFu);
}

static void e1000_log_mac(void)
{
    const char *hx = "0123456789ABCDEF";
    u32 i;
    char t[4];
    int link = 0;

    link = (int)((e1000_rd(E1000_STATUS) & 0x2u) != 0u);
    serial_puts("[e1000] mac=");
    for (i = 0u; i < 6u; i++) {
        t[0] = hx[(e1000_mac[i] >> 4) & 0x0Fu];
        t[1] = hx[e1000_mac[i] & 0x0Fu];
        if (i == 5u) {
            t[2] = '\0';
        } else {
            t[2] = ':';
            t[3] = '\0';
        }
        serial_puts(t);
    }
    if (link)
        serial_puts(" link=1\r\n");
    else
        serial_puts(" link=0\r\n");
}

static int e1000_dev_supported(u16 did)
{
    switch (did) {
    case 0x1000u: case 0x1001u: case 0x1004u: case 0x1008u:
    case 0x1009u: case 0x100Cu: case 0x100Du: case 0x100Eu:
    case 0x100Fu: case 0x1010u: case 0x1011u: case 0x1012u:
    case 0x1013u: case 0x1014u: case 0x1015u: case 0x1016u:
    case 0x1017u: case 0x1018u: case 0x1019u: case 0x101Au:
    case 0x101Du: case 0x101Eu: case 0x1026u: case 0x1027u:
    case 0x1028u: case 0x1075u: case 0x1076u: case 0x1077u:
    case 0x1078u: case 0x1079u: case 0x107Au: case 0x107Bu:
    case 0x107Cu: case 0x10D3u:
        return 1;
    default:
        return 0;
    }
}

int e1000_init(void)
{
    struct pci_dev dev;
    int idx;
    int is_io = 0;
    unsigned long long bar = 0ULL;
    void *mmio = 0;
    u32 ctrl;
    u32 ral;
    u32 rah;
    u8 saved[6];
    int have_mac = 0;
    u32 i;

    if (e1000_mmio)
        return e1000_ok;

    for (idx = 0; idx < 8; idx++) {
        if (!pci_find_class_nth(0x02u, 0x00u, -1, idx, &dev))
            break;
        if (dev.vendor_id != 0x8086u || !e1000_dev_supported(dev.device_id))
            continue;
        is_io = 0;
        bar = pci_read_bar(&dev, 0, &is_io);
        if (is_io)
            continue;
        bar &= 0xFFFFFFFFFFFFF000ULL;
        if (bar == 0ULL)
            continue;
        mmio = kernel_mmio_map(bar, E1000_MMIO_LEN);
        if (mmio) {
            pci_enable_bus_master_mmio(&dev);
            break;
        }
    }
    if (!mmio)
        return 0;

    e1000_is_82574 = (dev.device_id == 0x10D3u);
    e1000_rx_drop_tail = 0;
    e1000_mmio = (volatile u32 *)mmio;
    e1000_tx_pkts = 0u;
    e1000_rx_pkts = 0u;
    e1000_rx_cur = 0u;
    e1000_tx_cur = 0u;
    for (i = 0u; i < 6u; i++)
        e1000_mac[i] = 0u;

    /* Mask all interrupts, capture any pre-programmed MAC. */
    e1000_wr(E1000_IMC, 0xFFFFFFFFu);
    ral = e1000_rd(E1000_RAL0);
    rah = e1000_rd(E1000_RAH0);
    saved[0] = (u8)(ral & 0xFFu);
    saved[1] = (u8)((ral >> 8) & 0xFFu);
    saved[2] = (u8)((ral >> 16) & 0xFFu);
    saved[3] = (u8)((ral >> 24) & 0xFFu);
    saved[4] = (u8)(rah & 0xFFu);
    saved[5] = (u8)((rah >> 8) & 0xFFu);
    for (i = 0u; i < 6u; i++) {
        if (saved[i] != 0u)
            have_mac = 1;
    }
    if (have_mac) {
        for (i = 0u; i < 6u; i++)
            e1000_mac[i] = saved[i];
    }

    /* Software reset. */
    ctrl = e1000_rd(E1000_CTRL);
    e1000_wr(E1000_CTRL, ctrl | (1u << 26));
    (void)e1000_wait_clear(E1000_CTRL, (1u << 26), 20u);
    e1000_wr(E1000_IMC, 0xFFFFFFFFu);
    (void)e1000_rd(E1000_ICR);

    /* EEPROM fallback, then program the receive address registers. */
    if (!have_mac)
        e1000_mac_from_eeprom();
    ral = ((u32)e1000_mac[0]) | ((u32)e1000_mac[1] << 8) |
          ((u32)e1000_mac[2] << 16) | ((u32)e1000_mac[3] << 24);
    rah = ((u32)e1000_mac[4]) | ((u32)e1000_mac[5] << 8) | (1u << 31);
    e1000_wr(E1000_RAL0, ral);
    e1000_wr(E1000_RAH0, rah);

    /* Set Link Up, clear ISOLATE / PHY reset / VLAN modes. */
    ctrl = e1000_rd(E1000_CTRL);
    ctrl = (ctrl | (1u << 6)) & ~((1u << 3) | (1u << 30) | (1u << 31));
    e1000_wr(E1000_CTRL, ctrl);

    /* Clear the multicast table array (128 entries). */
    for (i = 0u; i < 128u; i++)
        e1000_wr(E1000_MTA + (i << 2), 0u);

    /* 9 contiguous low DMA pages. */
    e1000_dma = (u8 *)kernel_dma_alloc_low(9u, &e1000_dma_phys);
    if (!e1000_dma) {
        e1000_mmio = 0;
        return 0;
    }
    e1000_ok = 0;
    e1000_rx_ring = (volatile u32 *)(void *)(e1000_dma + E1000_OFF_RX_RING);
    e1000_tx_ring = (volatile u32 *)(void *)(e1000_dma + E1000_OFF_TX_RING);
    e1000_rx_phys = e1000_dma_phys + E1000_OFF_RX_RING;
    e1000_tx_phys = e1000_dma_phys + E1000_OFF_TX_RING;

    for (i = 0u; i < E1000_RX_DESC; i++) {
        volatile u32 *d = e1000_rx_ring + (i << 2);
        d[0] = e1000_dma_phys + E1000_OFF_RX_BUF + i * E1000_BUF_SIZE;
        d[1] = 0u;
        d[2] = 0u;
        d[3] = 0u;
    }
    for (i = 0u; i < E1000_TX_DESC; i++) {
        volatile u32 *d = e1000_tx_ring + (i << 2);
        d[0] = e1000_dma_phys + E1000_OFF_TX_BUF + i * E1000_BUF_SIZE;
        d[1] = 0u;
        d[2] = 0u;
        d[3] = 1u;  /* DD set: initial slots appear free */
    }
    E1000_BARRIER();

    /* Receive: enable, 2 KiB buffers, broadcast accept, strip CRC. */
    e1000_wr(E1000_RDBAL, e1000_rx_phys);
    e1000_wr(E1000_RDBAH, 0u);
    e1000_wr(E1000_RDLEN, E1000_RING_LEN);
    e1000_wr(E1000_RDH, 0u);
    e1000_wr(E1000_RDT, E1000_RX_DESC - 1u);
    e1000_wr(E1000_RCTL, (1u << 1) | (1u << 15) | (1u << 26));

    /* Transmit: enable, pad short frames, 16/64 byte IPG. */
    e1000_wr(E1000_TDBAL, e1000_tx_phys);
    e1000_wr(E1000_TDBAH, 0u);
    e1000_wr(E1000_TDLEN, E1000_RING_LEN);
    e1000_wr(E1000_TDH, 0u);
    e1000_wr(E1000_TDT, 0u);
    e1000_wr(E1000_TCTL, (1u << 1) | (1u << 3) | (0x10u << 4) | (0x40u << 12));
    e1000_wr(E1000_TIPG, 0x0060200Au);

    e1000_ok = 1;
    e1000_log_mac();
    return 1;
}

int e1000_present(void)
{
    return e1000_ok;
}

int e1000_link_up(void)
{
    if (!e1000_ok)
        return 0;
    return (int)((e1000_rd(E1000_STATUS) & 0x2u) != 0u);
}

void e1000_get_mac(unsigned char out[6])
{
    u32 i;

    if (!out)
        return;
    for (i = 0u; i < 6u; i++)
        out[i] = e1000_mac[i];
}

int e1000_send(const unsigned char *frame, unsigned int len)
{
    volatile u32 *d;
    u8 *buf;
    u32 i;
    u32 n;

    if (!e1000_ok || !frame)
        return 0;
    if (len < 14u || len > 1514u)
        return 0;

    i = e1000_tx_cur;
    d = e1000_tx_ring + (i << 2);
    buf = e1000_dma + E1000_OFF_TX_BUF + i * E1000_BUF_SIZE;
    if ((d[3] & 1u) == 0u ||
        ((i + 1u) & (E1000_TX_DESC - 1u)) ==
            (e1000_rd(E1000_TDH) & (E1000_TX_DESC - 1u)))
        return 0;
    for (n = 0u; n < len; n++)
        buf[n] = frame[n];

    E1000_BARRIER();
    d[2] = (u32)len | (0x0Bu << 24);  /* EOP | IFCS | RS */
    d[3] = 0u;
    E1000_BARRIER();
    e1000_tx_cur = (i + 1u) & (E1000_TX_DESC - 1u);
    e1000_wr(E1000_TDT, e1000_tx_cur);

    /* 500 ms of wall clock.  The extra "spin > 2000000" guard won that race on
     * a fast host (a few milliseconds of descriptor reads), so the 50-tick
     * budget it was meant to guard never actually applied. */
    unsigned long long deadline_us = kernel_uptime_us() + 500000ull;
    while ((d[3] & 1u) == 0u) {
        if (kernel_uptime_us() >= deadline_us)
            break;
    }
    if ((d[3] & 1u) == 0u)
        return 0;
    e1000_tx_pkts++;
    return 1;
}

int e1000_recv(unsigned char *out, unsigned int max_len)
{
    volatile u32 *d;
    u8 *buf;
    u32 i;
    u32 len;
    u32 n;

    if (!e1000_ok || !out || max_len == 0u)
        return 0;

    i = e1000_rx_cur;
    d = e1000_rx_ring + (i << 2);

    while ((d[3] & 1u) != 0u) {   /* DD: descriptor done */
        len = d[2] & 0xFFFFu;
        if ((d[3] & 2u) == 0u) {  /* EOP: not the end of a frame */
            e1000_rx_drop_tail = 1;
            d[3] = 0u;
            E1000_BARRIER();
            e1000_wr(E1000_RDT, i);
            e1000_rx_cur = (i + 1u) & (E1000_RX_DESC - 1u);
            e1000_rx_dropped++;
            i = e1000_rx_cur;
            d = e1000_rx_ring + (i << 2);
            continue;
        }
        if (e1000_rx_drop_tail) {  /* matching EOP tail of a dropped frame */
            e1000_rx_drop_tail = 0;
            d[3] = 0u;
            E1000_BARRIER();
            e1000_wr(E1000_RDT, i);
            e1000_rx_cur = (i + 1u) & (E1000_RX_DESC - 1u);
            e1000_rx_dropped++;
            i = e1000_rx_cur;
            d = e1000_rx_ring + (i << 2);
            continue;
        }
        /* Legacy RX Errors byte is bits 15:8. */
        if ((d[3] & 0x0000FF00u) != 0u || len == 0u || len > E1000_BUF_SIZE) {
            d[3] = 0u;
            E1000_BARRIER();
            e1000_wr(E1000_RDT, i);
            e1000_rx_cur = (i + 1u) & (E1000_RX_DESC - 1u);
            e1000_rx_dropped++;
            i = e1000_rx_cur;
            d = e1000_rx_ring + (i << 2);
            continue;
        }

        buf = e1000_dma + E1000_OFF_RX_BUF + i * E1000_BUF_SIZE;
        n = (len < max_len) ? len : max_len;
        for (len = 0u; len < n; len++)
            out[len] = buf[len];

        d[3] = 0u;
        E1000_BARRIER();
        e1000_wr(E1000_RDT, i);
        e1000_rx_cur = (i + 1u) & (E1000_RX_DESC - 1u);
        e1000_rx_pkts++;
        return (int)n;
    }
    return 0;
}

void e1000_get_stats(unsigned int *tx_pkts, unsigned int *rx_pkts)
{
    if (tx_pkts)
        *tx_pkts = e1000_tx_pkts;
    if (rx_pkts)
        *rx_pkts = e1000_rx_pkts;
}
