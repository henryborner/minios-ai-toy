/* MiniOS 2.0 PCI Configuration Space Access (Mechanism #1: 0xCF8/0xCFC).
 * 100% original MIT code.
 */
#include "pci.h"

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long long u64;

#define PCI_CFG_ADDR 0x0CF8u
#define PCI_CFG_DATA 0x0CFCu

static inline void pci_outl(u16 port, u32 val) {
    __asm__ __volatile__("outl %0, %1" : : "a"(val), "d"(port));
}

static inline void pci_outw(u16 port, u16 val) {
    __asm__ __volatile__("outw %0, %1" : : "a"(val), "d"(port));
}

static inline u32 pci_inl(u16 port) {
    u32 val;
    __asm__ __volatile__("inl %1, %0" : "=a"(val) : "d"(port));
    return val;
}

static u32 pci_addr(u8 bus, u8 slot, u8 func, u8 off) {
    return 0x80000000u
         | ((u32)bus << 16)
         | ((u32)(slot & 31u) << 11)
         | ((u32)(func & 7u) << 8)
         | ((u32)(off & 0xFCu));
}

u32 pci_read32(u8 bus, u8 slot, u8 func, u8 off) {
    pci_outl(PCI_CFG_ADDR, pci_addr(bus, slot, func, off));
    return pci_inl(PCI_CFG_DATA);
}

u16 pci_read16(u8 bus, u8 slot, u8 func, u8 off) {
    u32 v = pci_read32(bus, slot, func, off);
    return (u16)((v >> ((off & 2u) * 8u)) & 0xFFFFu);
}

u8 pci_read8(u8 bus, u8 slot, u8 func, u8 off) {
    u32 v = pci_read32(bus, slot, func, off);
    return (u8)((v >> ((off & 3u) * 8u)) & 0xFFu);
}

void pci_write32(u8 bus, u8 slot, u8 func, u8 off, u32 val) {
    pci_outl(PCI_CFG_ADDR, pci_addr(bus, slot, func, off));
    pci_outl(PCI_CFG_DATA, val);
}

void pci_write16(u8 bus, u8 slot, u8 func, u8 off, u16 val) {
    pci_outl(PCI_CFG_ADDR, pci_addr(bus, slot, func, off));
    pci_outw((u16)(PCI_CFG_DATA + (off & 2u)), val);
}

int pci_find_class_nth(u8 class_code, u8 subclass, int prog_if,
                       int index, struct pci_dev *out) {
    int found = 0;
    for (u32 bus = 0; bus < 256u; bus++) {
        for (u32 slot = 0; slot < 32u; slot++) {
            u32 id0 = pci_read32((u8)bus, (u8)slot, 0u, 0x00u);
            if ((id0 & 0xFFFFu) == 0xFFFFu)
                continue;
            u8 hdr0 = pci_read8((u8)bus, (u8)slot, 0u, 0x0Eu);
            u32 max_fn = (hdr0 & 0x80u) ? 8u : 1u;
            for (u32 fn = 0; fn < max_fn; fn++) {
                u32 id = (fn == 0u) ? id0 : pci_read32((u8)bus, (u8)slot, (u8)fn, 0x00u);
                if ((id & 0xFFFFu) == 0xFFFFu)
                    continue;
                u32 cls = pci_read32((u8)bus, (u8)slot, (u8)fn, 0x08u);
                u8 cc = (u8)((cls >> 24) & 0xFFu);
                u8 sc = (u8)((cls >> 16) & 0xFFu);
                u8 pi = (u8)((cls >> 8) & 0xFFu);
                if (cc != class_code || sc != subclass)
                    continue;
                if (prog_if >= 0 && (int)pi != prog_if)
                    continue;
                if (found == index) {
                    if (out) {
                        out->bus         = (u8)bus;
                        out->slot        = (u8)slot;
                        out->func        = (u8)fn;
                        out->prog_if     = pi;
                        out->vendor_id   = (u16)(id & 0xFFFFu);
                        out->device_id   = (u16)((id >> 16) & 0xFFFFu);
                        out->class_code  = cc;
                        out->subclass    = sc;
                        out->irq_line    = pci_read8((u8)bus, (u8)slot, (u8)fn, 0x3Cu);
                        out->header_type = (u8)(pci_read8((u8)bus, (u8)slot, (u8)fn, 0x0Eu) & 0x7Fu);
                    }
                    return 1;
                }
                found++;
            }
        }
    }
    return 0;
}

int pci_find_class(u8 class_code, u8 subclass, int prog_if, struct pci_dev *out) {
    return pci_find_class_nth(class_code, subclass, prog_if, 0, out);
}

u64 pci_read_bar(const struct pci_dev *dev, int bar_idx, int *is_io) {
    if (!dev || bar_idx < 0 || bar_idx > 5)
        return 0ULL;
    u8 off = (u8)(0x10u + (u32)bar_idx * 4u);
    u32 lo = pci_read32(dev->bus, dev->slot, dev->func, off);
    if (lo & 1u) {
        if (is_io)
            *is_io = 1;
        return (u64)(lo & 0xFFFFFFFCu);
    }
    if (is_io)
        *is_io = 0;
    u64 base = (u64)(lo & 0xFFFFFFF0u);
    if (((lo >> 1) & 3u) == 2u && bar_idx < 5) {
        u32 hi = pci_read32(dev->bus, dev->slot, dev->func, (u8)(off + 4u));
        base |= ((u64)hi << 32);
    }
    return base;
}

void pci_enable_bus_master_mmio(const struct pci_dev *dev) {
    if (!dev)
        return;
    u16 cmd = pci_read16(dev->bus, dev->slot, dev->func, 0x04u);
    cmd |= 0x0006u; /* Memory Space (bit 1) | Bus Master (bit 2) */
    pci_write16(dev->bus, dev->slot, dev->func, 0x04u, cmd);
}
