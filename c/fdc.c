/* Runtime 1.44 MB floppy driver: IRQ6 + 8237 DMA channel 2, CHS reads. */
#include "fdc.h"

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;

extern unsigned long long kernel_uptime_us(void);

#define FDC_DOR   0x3F2
#define FDC_MSR   0x3F4
#define FDC_FIFO  0x3F5
#define FDC_CCR   0x3F7

/* Low conventional memory, outside the kernel image/BSS and below 0x10000.
   One full 18-sector track fits below the 64 KB ISA DMA boundary. */
#define FDC_DMA_BUF    0x00008000u
#define FDC_TRACK_SIZE 9216u
#define FDC_TRACK_SECS 18u

static volatile u8 fdc_irq_seen;
static volatile u8 fdc_hold_irq;
static volatile u8 fdc_fail_next;
static u8 fdc_ready;
static u8 cur_cyl;
static u8 cur_head;
static u8 cache_cyl;
static u8 cache_head;
static u8 cache_valid;

static inline u8 inb(u16 port) {
    u8 v;
    __asm__ __volatile__("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void outb(u16 port, u8 v) {
    __asm__ __volatile__("outb %0, %1" : : "a"(v), "Nd"(port));
}

void fdc_on_irq(void) {
    if (fdc_hold_irq)
        return;
    fdc_irq_seen = 1;
}

void fdc_set_hold(int hold) {
    fdc_hold_irq = hold ? 1 : 0;
    if (hold)
        fdc_irq_seen = 0;
}

void fdc_release_hold(void) {
    fdc_hold_irq = 0;
    fdc_irq_seen = 1;
}

void fdc_invalidate(void) {
    cache_valid = 0;
}

static void delay_ms(int ms);

void fdc_inject_fault(void) {
    fdc_fail_next = 1;
}

static void fdc_reset_controller(void) {
    fdc_irq_seen = 0;
    outb(FDC_DOR, 0x00);
    delay_ms(20);
    outb(FDC_DOR, 0x1C);
    outb(FDC_CCR, 0x00);        /* 500 kbps MFM for 1.44 MB HD */
    fdc_ready = 0;
    cache_valid = 0;
    delay_ms(200);
}

static void delay_ms(int ms) {
    if (ms <= 0)
        return;
    unsigned long long dl = kernel_uptime_us() + (unsigned long long)(u32)ms * 1000ull;
    while (kernel_uptime_us() < dl) {}
}

extern int kernel_fdc_wait(int ms);

static int wait_irq(int ms) {
    if (fdc_irq_seen)
        return 1;
    if (kernel_fdc_wait(ms))
        return fdc_irq_seen;
    unsigned long long dl = kernel_uptime_us() + (unsigned long long)(ms > 0 ? (u32)ms : 0u) * 1000ull;
    while (kernel_uptime_us() < dl) {
        if (fdc_irq_seen)
            return 1;
    }
    return fdc_irq_seen;
}

static int wait_msr(u8 mask, u8 value) {
    /* A count of port reads is not a timeout: a million of them is a few
     * hundred milliseconds on a fast host, while a single floppy command may
     * legitimately take half a second. */
    unsigned long long dl = kernel_uptime_us() + 2000000ull;
    for (u32 i = 0;; i++) {
        if ((inb(FDC_MSR) & mask) == value)
            return 1;
        if ((i & 0x3FFu) == 0u && kernel_uptime_us() >= dl)
            return 0;
    }
}

static int fdc_write(u8 v) {
    if (!wait_msr(0xC0, 0x80))
        return 0;
    outb(FDC_FIFO, v);
    return 1;
}

static int fdc_read_byte(void) {
    if (!wait_msr(0xC0, 0xC0))
        return -1;
    return inb(FDC_FIFO);
}

static int fdc_sense(void) {
    if (!fdc_write(0x08))
        return -1;
    int st0 = fdc_read_byte();
    if (st0 < 0 || st0 == 0x80)
        return st0;
    (void)fdc_read_byte();
    return st0;
}

static void dma_prepare(u32 bytes, int write) {
    u32 count = bytes - 1;
    outb(0x0A, 0x06);           /* mask channel 2 (0x04 | ch2) */
    outb(0x0C, 0xFF);           /* clear flip-flop */
    outb(0x04, (u8)(FDC_DMA_BUF & 0xFF));
    outb(0x04, (u8)((FDC_DMA_BUF >> 8) & 0xFF));
    outb(0x81, (u8)((FDC_DMA_BUF >> 16) & 0xFF));
    outb(0x0C, 0xFF);
    outb(0x05, (u8)(count & 0xFF));
    outb(0x05, (u8)((count >> 8) & 0xFF));
    outb(0x0B, write ? 0x4A : 0x46); /* memory read/write, single, ch2 */
    outb(0x0A, 0x02);           /* unmask channel 2 (0x00 | ch2) */
}

static int fdc_recalibrate(void) {
    cache_valid = 0;
    fdc_irq_seen = 0;
    if (!fdc_write(0x07) || !fdc_write(0x00))
        return 0;
    if (!wait_irq(2000)) {
        fdc_ready = 0;
        cur_cyl = 0xFF;
        return 0;
    }
    fdc_sense();
    cur_cyl = 0;
    cur_head = 0;
    return 1;
}

static int fdc_seek(u8 cyl, u8 head) {
    if (fdc_ready && cyl == cur_cyl && head == cur_head)
        return 1;
    fdc_irq_seen = 0;
    if (!fdc_write(0x0F) ||
        !fdc_write(head ? 0x04 : 0x00) ||
        !fdc_write(cyl)) {
        fdc_ready = 0;
        cur_cyl = 0xFF;
        return 0;
    }
    if (!wait_irq(2000)) {
        fdc_ready = 0;
        cur_cyl = 0xFF;
        return 0;
    }
    fdc_sense();
    cur_cyl = cyl;
    cur_head = head;
    return 1;
}

int fdc_init(void) {
    if (fdc_ready)
        return 1;

    fdc_irq_seen = 0;
    outb(FDC_DOR, 0x00);
    delay_ms(30);
    outb(FDC_DOR, 0x1C);        /* motor 0, normal, DMA/IRQ */
    outb(FDC_CCR, 0x00);        /* 500 kbps MFM for 1.44 MB HD */
    delay_ms(200);

    if (!wait_irq(3000))
        return 0;
    for (int i = 0; i < 4; i++) {
        if (fdc_sense() == 0x80)
            break;
    }

    fdc_write(0x03);            /* specify */
    fdc_write(0xDF);
    fdc_write(0x02);

    if (!fdc_recalibrate())
        return 0;
    fdc_ready = 1;
    return 1;
}

static int fdc_read_track(u8 cyl, u8 head) {
    if (cache_valid && cache_cyl == cyl && cache_head == head)
        return 1;
    if (!fdc_seek(cyl, head))
        return 0;

    dma_prepare(FDC_TRACK_SIZE, 0);
    fdc_irq_seen = 0;

    if (!fdc_write(0x46) ||       /* READ DATA, MT=0, multi-sector */
        !fdc_write(head ? 0x04 : 0x00) ||
        !fdc_write(cyl) ||
        !fdc_write(head) ||
        !fdc_write(1) ||
        !fdc_write(0x02) ||       /* 512-byte sectors */
        !fdc_write(FDC_TRACK_SECS) ||
        !fdc_write(0x1B) ||
        !fdc_write(0xFF))
        return 0;

    if (!wait_irq(3000))
        return 0;

    u8 st0 = (u8)fdc_read_byte();
    u8 st1 = (u8)fdc_read_byte();
    (void)fdc_read_byte();
    (void)fdc_read_byte();
    (void)fdc_read_byte();
    (void)fdc_read_byte();
    (void)fdc_read_byte();
    if ((st0 & 0xC0) != 0 || (st1 & 0x20))
        return 0;

    cache_cyl = cyl;
    cache_head = head;
    cache_valid = 1;
    return 1;
}

extern int kernel_fdc_lock(void);
extern void kernel_fdc_unlock(void);

int fdc_read_sector(u32 lba, u8 *dst) {
    if (!kernel_fdc_lock())
        return 0;
    extern int fdc_read_sector_locked(u32 lba, u8 *dst);
    int r;
    if (fdc_fail_next) {
        fdc_fail_next = 0;
        r = 0;
    } else {
        r = fdc_read_sector_locked(lba, dst);
    }
    if (!r) {
        fdc_reset_controller();
        r = fdc_read_sector_locked(lba, dst);
    }
    kernel_fdc_unlock();
    return r;
}

int fdc_read_sector_locked(u32 lba, u8 *dst) {
    if (lba >= 2880)
        return 0;
    if (!fdc_init())
        return 0;

    u32 track = lba / 18;
    u8 cyl = (u8)(track / 2);
    u8 head = (u8)(track % 2);
    u8 sector = (u8)(lba % 18 + 1);
    u32 index = lba % 18;

    if (fdc_read_track(cyl, head)) {
        const u8 *src = (const u8 *)FDC_DMA_BUF + index * 512;
        for (int i = 0; i < 512; i++)
            dst[i] = src[i];
        return 1;
    }

    /* Fallback to the original single-sector path. */
    cache_valid = 0;
    if (!fdc_seek(cyl, head))
        return 0;

    dma_prepare(512, 0);
    fdc_irq_seen = 0;

    if (!fdc_write(0x46) ||
        !fdc_write(head ? 0x04 : 0x00) ||
        !fdc_write(cyl) ||
        !fdc_write(head) ||
        !fdc_write(sector) ||
        !fdc_write(0x02) ||
        !fdc_write(sector) ||
        !fdc_write(0x1B) ||
        !fdc_write(0xFF))
        return 0;

    if (!wait_irq(3000))
        return 0;

    u8 st0 = (u8)fdc_read_byte();
    u8 st1 = (u8)fdc_read_byte();
    (void)fdc_read_byte();
    (void)fdc_read_byte();
    (void)fdc_read_byte();
    (void)fdc_read_byte();
    (void)fdc_read_byte();
    if ((st0 & 0xC0) != 0 || st1 & 0x20)
        return 0;

    const u8 *src = (const u8 *)FDC_DMA_BUF;
    for (int i = 0; i < 512; i++)
        dst[i] = src[i];
    return 1;
}

int fdc_write_sector(u32 lba, const u8 *src) {
    if (!kernel_fdc_lock())
        return 0;
    extern int fdc_write_sector_locked(u32 lba, const u8 *src);
    int r = fdc_write_sector_locked(lba, src);
    kernel_fdc_unlock();
    return r;
}

int fdc_write_sector_locked(u32 lba, const u8 *src) {
    if (lba >= 2880)
        return 0;
    if (!fdc_init())
        return 0;

    u32 track = lba / 18;
    u8 cyl = (u8)(track / 2);
    u8 head = (u8)(track % 2);
    u8 sector = (u8)(lba % 18 + 1);
    if (!fdc_seek(cyl, head))
        return 0;

    cache_valid = 0;            /* FDC_DMA_BUF is about to be overwritten */
    u8 *dma = (u8 *)FDC_DMA_BUF;
    for (int i = 0; i < 512; i++)
        dma[i] = src[i];
    dma_prepare(512, 1);
    fdc_irq_seen = 0;

    if (!fdc_write(0x45) ||       /* WRITE DATA, MFM */
        !fdc_write(head ? 0x04 : 0x00) ||
        !fdc_write(cyl) ||
        !fdc_write(head) ||
        !fdc_write(sector) ||
        !fdc_write(0x02) ||       /* 512-byte sector */
        !fdc_write(sector) ||     /* EOT */
        !fdc_write(0x1B) ||
        !fdc_write(0xFF))
        return 0;

    if (!wait_irq(3000))
        return 0;

    u8 st0 = (u8)fdc_read_byte();
    u8 st1 = (u8)fdc_read_byte();
    (void)fdc_read_byte();
    (void)fdc_read_byte();
    (void)fdc_read_byte();
    (void)fdc_read_byte();
    (void)fdc_read_byte();
    return (st0 & 0xC0) == 0 && (st1 & 0x20) == 0;
}




