#ifndef MINIOS_PCI_H
#define MINIOS_PCI_H

/* MiniOS 2.0 PCI Configuration Space & Kernel Driver Infrastructure (MIT). */
struct pci_dev {
    unsigned char  bus;
    unsigned char  slot;
    unsigned char  func;
    unsigned char  prog_if;
    unsigned short vendor_id;
    unsigned short device_id;
    unsigned char  class_code;
    unsigned char  subclass;
    unsigned char  irq_line;
    unsigned char  header_type;
};

unsigned int       pci_read32(unsigned char bus, unsigned char slot,
                              unsigned char func, unsigned char off);
unsigned short     pci_read16(unsigned char bus, unsigned char slot,
                              unsigned char func, unsigned char off);
unsigned char      pci_read8 (unsigned char bus, unsigned char slot,
                              unsigned char func, unsigned char off);
void               pci_write32(unsigned char bus, unsigned char slot,
                               unsigned char func, unsigned char off,
                               unsigned int val);
void               pci_write16(unsigned char bus, unsigned char slot,
                               unsigned char func, unsigned char off,
                               unsigned short val);

/* Find the nth (0-based) PCI device matching class/subclass (and prog_if >= 0). */
int                pci_find_class_nth(unsigned char class_code,
                                      unsigned char subclass,
                                      int prog_if, int index,
                                      struct pci_dev *out);
int                pci_find_class(unsigned char class_code,
                                  unsigned char subclass,
                                  int prog_if, struct pci_dev *out);

/* Read 32-bit or 64-bit PCI BAR (bar_idx = 0..5). Sets *is_io = 1 if I/O BAR. */
unsigned long long pci_read_bar(const struct pci_dev *dev, int bar_idx, int *is_io);

/* Enable Memory Space (bit 1) and Bus Master (bit 2) in PCI Command register. */
void               pci_enable_bus_master_mmio(const struct pci_dev *dev);

/* Kernel driver helpers exported by c/kernel.c (PAE-safe MMIO + low DMA). */
void              *kernel_mmio_map(unsigned long long phys, unsigned int bytes);
void              *kernel_dma_alloc_low(unsigned int pages, unsigned int *out_phys);
unsigned int       kernel_ticks(void);
void               serial_puts(const char *s);
void               serial_u32(unsigned int v);

#endif /* MINIOS_PCI_H */
