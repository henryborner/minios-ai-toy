/* MiniOS 2.0 Minimal Synchronous Polling NVMe 1.0+ Driver.
 * 100% original MIT code. Single Admin SQ/CQ + single I/O SQ/CQ (QID 1),
 * 32-bit low DMA buffers (PAE-safe even with >4 GiB RAM), supports both
 * native 512-byte LBA and 4096-byte LBA (transparent 512-byte RMW).
 */
#include "nvme.h"
#include "pci.h"

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long long u64;

/* NVMe Controller MMIO Registers (byte offsets) */
#define NVME_REG_CAP_LO   0x0000u
#define NVME_REG_CAP_HI   0x0004u
#define NVME_REG_VS       0x0008u
#define NVME_REG_INTMS    0x000Cu
#define NVME_REG_CC       0x0014u
#define NVME_REG_CSTS     0x001Cu
#define NVME_REG_AQA      0x0024u
#define NVME_REG_ASQ_LO   0x0028u
#define NVME_REG_ASQ_HI   0x002Cu
#define NVME_REG_ACQ_LO   0x0030u
#define NVME_REG_ACQ_HI   0x0034u
#define NVME_REG_DBS      0x1000u

/* CC bits */
#define NVME_CC_EN        (1u << 0)
#define NVME_CC_CSS_NVM   (0u << 4)
#define NVME_CC_MPS_4K    (0u << 7)
#define NVME_CC_AMS_RR    (0u << 11)
#define NVME_CC_IOSQES_64 (6u << 16)
#define NVME_CC_IOCQES_16 (4u << 20)

/* CSTS bits */
#define NVME_CSTS_RDY     (1u << 0)
#define NVME_CSTS_CFS     (1u << 1)

/* Admin opcodes */
#define NVME_ADM_CREATE_SQ    0x01u
#define NVME_ADM_CREATE_CQ    0x05u
#define NVME_ADM_IDENTIFY     0x06u
#define NVME_ADM_SET_FEATURES 0x09u

/* NVM I/O opcodes */
#define NVME_IO_FLUSH         0x00u
#define NVME_IO_WRITE         0x01u
#define NVME_IO_READ          0x02u

/* Queue geometry (16 entries per queue, each queue in its own 4 KiB page) */
#define NVME_Q_DEPTH          16u

/* DMA layout inside 5 contiguous low pages (20 KiB):
 *   Page 0 (+0x0000): Admin SQ (16 x 64 B = 1024 B)
 *   Page 1 (+0x1000): Admin CQ (16 x 16 B =  256 B)
 *   Page 2 (+0x2000): I/O   SQ (16 x 64 B = 1024 B)
 *   Page 3 (+0x3000): I/O   CQ (16 x 16 B =  256 B)
 *   Page 4 (+0x4000): 4 KiB Data / Identify Bounce Buffer
 */
#define OFF_ADM_SQ  0x0000u
#define OFF_ADM_CQ  0x1000u
#define OFF_IO_SQ   0x2000u
#define OFF_IO_CQ   0x3000u
#define OFF_DATA    0x4000u

#define NVME_MMIO_LEN 0x4000u

#define NVME_BARRIER() __asm__ __volatile__("nop" : : : "memory")

struct nvme_queue {
    volatile u32 *sq;       /* 64 B (16 dword) entries */
    volatile u32 *cq;       /* 16 B ( 4 dword) entries */
    u32           sq_phys;
    u32           cq_phys;
    u16           qid;
    u16           sq_tail;
    u16           cq_head;
    u8            cq_phase;
    u8            pad;
};

static volatile u32 *nvme_mmio;
static u32           nvme_db_stride;
static u8           *nvme_dma_virt;
static u32           nvme_dma_phys;
static struct nvme_queue nvme_adm_q;
static struct nvme_queue nvme_io_q;
static u16           nvme_next_cid;
static struct nvme_info nvme_dev;
static u32           nvme_lba_shift; /* 9 for 512B, 12 for 4096B */

static void nvme_memzero(void *dst, u32 len) {
    volatile u8 *p = (volatile u8 *)dst;
    for (u32 i = 0; i < len; i++)
        p[i] = 0;
}

static void nvme_memcpy(void *dst, const void *src, u32 len) {
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    for (u32 i = 0; i < len; i++)
        d[i] = s[i];
}

static u32 nvme_rd32(u32 off) {
    return nvme_mmio[off >> 2];
}

static void nvme_wr32(u32 off, u32 val) {
    nvme_mmio[off >> 2] = val;
}

static void nvme_ring_sq_db(u16 qid, u16 tail) {
    u32 off = NVME_REG_DBS + (2u * (u32)qid) * nvme_db_stride;
    NVME_BARRIER();
    nvme_wr32(off, (u32)tail);
}

static void nvme_ring_cq_db(u16 qid, u16 head) {
    u32 off = NVME_REG_DBS + (2u * (u32)qid + 1u) * nvme_db_stride;
    NVME_BARRIER();
    nvme_wr32(off, (u32)head);
}

static int nvme_wait_rdy(int want_rdy, u32 timeout_ticks) {
    /* Uniform with the other drivers: the budget decides, a spin cap only
     * guards against a clock that stands still. */
    extern unsigned long long kernel_uptime_us(void);
    unsigned long long start_us = kernel_uptime_us();
    unsigned long long budget_us = (unsigned long long)timeout_ticks * 10000ull;
    for (u32 spin = 0; spin < 400000000u; spin++) {
        u32 csts = nvme_rd32(NVME_REG_CSTS);
        if (csts & NVME_CSTS_CFS)
            return 0;
        int rdy = (csts & NVME_CSTS_RDY) ? 1 : 0;
        if (rdy == want_rdy)
            return 1;
        if ((spin & 0x3FFu) == 0u) {
            if ((kernel_uptime_us() - start_us) >= budget_us)
                return 0;
            __asm__ __volatile__("pause");
        }
    }
    return 0;
}

static void nvme_queue_reset(struct nvme_queue *q, u16 qid,
                             u8 *sq_v, u32 sq_p, u8 *cq_v, u32 cq_p) {
    nvme_memzero(sq_v, 4096u);
    nvme_memzero(cq_v, 4096u);
    q->sq = (volatile u32 *)sq_v;
    q->cq = (volatile u32 *)cq_v;
    q->sq_phys = sq_p;
    q->cq_phys = cq_p;
    q->qid = qid;
    q->sq_tail = 0;
    q->cq_head = 0;
    q->cq_phase = 1;
    q->pad = 0;
}

static u8 nvme_faulted = 0u;

static int nvme_fault(void) {
    nvme_wr32(NVME_REG_CC, 0u);
    nvme_faulted = 1u;
    nvme_dev.present = 0u;
    return 0;
}

/* Submit one 64-byte command and synchronously poll its completion entry
 * strictly against the monotonic microsecond clock (no fixed spin cap that
 * cuts off early during a slow host fsync).  A genuine wall-clock timeout
 * leaves an in-flight SQE whose late CQE would desync cq_head, so it must
 * fault the controller rather than keep using a desynchronized queue. */
static int nvme_submit_wait(struct nvme_queue *q, u8 opcode, u32 nsid,
                            u32 prp1, u32 cdw10, u32 cdw11, u32 cdw12,
                            u32 timeout_ms) {
    extern u64 kernel_uptime_us(void);
    if (nvme_faulted)
        return 0;
    u16 cid = ++nvme_next_cid;
    if (cid == 0u)
        cid = ++nvme_next_cid;

    volatile u32 *sqe = q->sq + ((u32)q->sq_tail * 16u);
    for (u32 i = 0; i < 16u; i++)
        sqe[i] = 0u;

    sqe[0]  = (u32)opcode | ((u32)cid << 16);
    sqe[1]  = nsid;
    sqe[6]  = prp1;
    sqe[7]  = 0u;
    sqe[10] = cdw10;
    sqe[11] = cdw11;
    sqe[12] = cdw12;

    q->sq_tail = (u16)((q->sq_tail + 1u) & (NVME_Q_DEPTH - 1u));
    nvme_ring_sq_db(q->qid, q->sq_tail);

    u64 deadline = kernel_uptime_us() + (u64)timeout_ms * 1000ULL;
    volatile u32 *cqe = q->cq + ((u32)q->cq_head * 4u);
    for (u32 spin = 0;; spin++) {
        NVME_BARRIER();
        u32 dw3 = cqe[3];
        u8 phase = (u8)((dw3 >> 16) & 1u);
        if (phase == q->cq_phase) {
            u16 done_cid = (u16)(dw3 & 0xFFFFu);
            u16 status = (u16)((dw3 >> 17) & 0x7FFFu);

            q->cq_head = (u16)((q->cq_head + 1u) & (NVME_Q_DEPTH - 1u));
            if (q->cq_head == 0u)
                q->cq_phase ^= 1u;
            nvme_ring_cq_db(q->qid, q->cq_head);

            if (status != 0u) {
                /* Diagnostic only: an error completion is a different failure
                 * from the timeout below, and saying which one it was is the
                 * difference between a driver bug and a slow host. */
                extern void serial_puts(const char *s);
                const char *hx = "0123456789ABCDEF";
                char m[48];
                int n = 0;
                const char *t = "[nvme] status=";
                while (*t) m[n++] = *t++;
                m[n++] = hx[(status >> 8) & 15u];
                m[n++] = hx[(status >> 4) & 15u];
                m[n++] = hx[status & 15u];
                m[n++] = ' ';
                m[n++] = 'o';
                m[n++] = 'p';
                m[n++] = '=';
                m[n++] = hx[(opcode >> 4) & 15u];
                m[n++] = hx[opcode & 15u];
                m[n++] = '\r';
                m[n++] = '\n';
                m[n] = 0;
                serial_puts(m);
                return 0;
            }
            if (done_cid != cid) {
                /* A CQE for another command means the queue is
                 * desynchronized; fault the controller instead of
                 * handing out bogus data to later I/O. */
                (void)nvme_fault();
                return 0;
            }
            return 1;
        }
        if ((spin & 0xFFu) == 0u) {
            if (kernel_uptime_us() >= deadline) {
                extern void serial_puts(const char *s);
                const char *hx = "0123456789ABCDEF";
                char m[32];
                int n = 0;
                const char *t = "[nvme] timeout op=";
                while (*t) m[n++] = *t++;
                m[n++] = hx[(opcode >> 4) & 15u];
                m[n++] = hx[opcode & 15u];
                m[n++] = '\r';
                m[n++] = '\n';
                m[n] = 0;
                serial_puts(m);
                return nvme_fault();
            }
            __asm__ __volatile__("pause");
        }
    }
}

static int nvme_submit(struct nvme_queue *q, u8 opcode, u32 nsid,
                       u32 prp1, u32 cdw10, u32 cdw11, u32 cdw12) {
    return nvme_submit_wait(q, opcode, nsid, prp1, cdw10, cdw11, cdw12,
                            5000u);
}

static void nvme_parse_model(const u8 *id_ctrl, char *out) {
    /* Identify Controller bytes 24..63 are 40 ASCII chars, space-padded. */
    for (int i = 0; i < 40; i++) {
        u8 ch = id_ctrl[24 + i];
        out[i] = (ch >= 0x20u && ch < 0x7Fu) ? (char)ch : ' ';
    }
    int end = 40;
    while (end > 0 && out[end - 1] == ' ')
        end--;
    out[end] = 0;
}

static int nvme_rw_blocks(u8 opcode, u32 lba_lo, u32 nblocks) {
    if (nblocks == 0u)
        return 0;
    return nvme_submit(&nvme_io_q, opcode, nvme_dev.nsid,
                       nvme_dma_phys + OFF_DATA,
                       lba_lo, 0u, nblocks - 1u);
}

static int nvme_rw_block(u8 opcode, u32 lba_lo) {
    return nvme_rw_blocks(opcode, lba_lo, 1u);
}

static int nvme_probe_controller(const struct pci_dev *dev) {
    /* A fault latch left over from a previous controller must not poison
     * this probe. */
    nvme_faulted = 0u;
    int is_io = 0;
    u64 bar0 = pci_read_bar(dev, 0, &is_io);
    if (is_io || bar0 == 0ULL)
        return 0;

    pci_enable_bus_master_mmio(dev);

    volatile u32 *mmio = (volatile u32 *)kernel_mmio_map(bar0, NVME_MMIO_LEN);
    if (!mmio)
        return 0;

    nvme_mmio = mmio;

    u32 cap_lo = nvme_rd32(NVME_REG_CAP_LO);
    u32 cap_hi = nvme_rd32(NVME_REG_CAP_HI);
    u32 mqes   = (cap_lo & 0xFFFFu) + 1u;
    u32 dstrd  = cap_hi & 0x0Fu;
    u32 mpsmin = (cap_hi >> 16) & 0x0Fu;
    u32 to_500ms = (cap_lo >> 24) & 0xFFu;

    /* Require 4 KiB page support, >=16 queue depth, and doorbells within 16 KiB. */
    if (mpsmin != 0u || mqes < NVME_Q_DEPTH || dstrd > 9u)
        return 0;

    nvme_db_stride = 4u << dstrd;
    if (NVME_REG_DBS + 4u * nvme_db_stride > NVME_MMIO_LEN)
        return 0;

    /* Timeout ticks (100 Hz PIT): max(500, to_500ms * 50), capped at 2000 ticks. */
    u32 rdy_ticks = to_500ms * 50u;
    if (rdy_ticks < 500u)
        rdy_ticks = 500u;
    if (rdy_ticks > 2000u)
        rdy_ticks = 2000u;

    /* Mask all legacy interrupts (polling mode). */
    nvme_wr32(NVME_REG_INTMS, 0xFFFFFFFFu);

    /* 1. Reset controller: CC.EN = 0 -> wait CSTS.RDY == 0. */
    u32 cc = nvme_rd32(NVME_REG_CC);
    if (cc & NVME_CC_EN)
        nvme_wr32(NVME_REG_CC, cc & ~NVME_CC_EN);
    if (!nvme_wait_rdy(0, rdy_ticks))
        return 0;

    /* 2. Allocate 5 contiguous low DMA pages (reused across probes if any). */
    if (!nvme_dma_virt) {
        nvme_dma_virt = (u8 *)kernel_dma_alloc_low(5u, &nvme_dma_phys);
        if (!nvme_dma_virt)
            return 0;
    }

    nvme_queue_reset(&nvme_adm_q, 0u,
                     nvme_dma_virt + OFF_ADM_SQ, nvme_dma_phys + OFF_ADM_SQ,
                     nvme_dma_virt + OFF_ADM_CQ, nvme_dma_phys + OFF_ADM_CQ);
    nvme_queue_reset(&nvme_io_q, 1u,
                     nvme_dma_virt + OFF_IO_SQ,  nvme_dma_phys + OFF_IO_SQ,
                     nvme_dma_virt + OFF_IO_CQ,  nvme_dma_phys + OFF_IO_CQ);
    nvme_next_cid = 0u;

    /* 3. Program AQA, ASQ, ACQ, then enable CC.EN = 1 -> wait CSTS.RDY == 1. */
    u32 aqa = ((NVME_Q_DEPTH - 1u) << 16) | (NVME_Q_DEPTH - 1u);
    nvme_wr32(NVME_REG_AQA, aqa);
    nvme_wr32(NVME_REG_ASQ_LO, nvme_adm_q.sq_phys);
    nvme_wr32(NVME_REG_ASQ_HI, 0u);
    nvme_wr32(NVME_REG_ACQ_LO, nvme_adm_q.cq_phys);
    nvme_wr32(NVME_REG_ACQ_HI, 0u);

    u32 cc_new = NVME_CC_EN | NVME_CC_CSS_NVM | NVME_CC_MPS_4K |
                 NVME_CC_AMS_RR | NVME_CC_IOSQES_64 | NVME_CC_IOCQES_16;
    nvme_wr32(NVME_REG_CC, cc_new);
    if (!nvme_wait_rdy(1, rdy_ticks))
        goto fail_disable;

    /* 4. Admin Identify Controller (CNS = 1). */
    nvme_memzero(nvme_dma_virt + OFF_DATA, 4096u);
    if (!nvme_submit(&nvme_adm_q, NVME_ADM_IDENTIFY, 0u,
                     nvme_dma_phys + OFF_DATA, 1u /* CNS=1 */, 0u, 0u))
        goto fail_disable;

    char model[44];
    nvme_parse_model(nvme_dma_virt + OFF_DATA, model);
    u32 nn = *(const u32 *)(nvme_dma_virt + OFF_DATA + 516u);
    if (nn == 0u)
        goto fail_disable;
    if (nn > 8u)
        nn = 8u;

    /* 5. Find first active namespace with 512 B or 4096 B LBA size. */
    u32 found_nsid = 0u;
    u32 found_sectors_512 = 0u;
    u32 found_shift = 9u;
    u32 found_lba_bytes = 512u;

    for (u32 nsid = 1u; nsid <= nn; nsid++) {
        nvme_memzero(nvme_dma_virt + OFF_DATA, 4096u);
        if (!nvme_submit(&nvme_adm_q, NVME_ADM_IDENTIFY, nsid,
                         nvme_dma_phys + OFF_DATA, 0u /* CNS=0 */, 0u, 0u))
            continue;

        u32 nsze_lo = *(const u32 *)(nvme_dma_virt + OFF_DATA + 0u);
        u32 nsze_hi = *(const u32 *)(nvme_dma_virt + OFF_DATA + 4u);
        if (nsze_lo == 0u && nsze_hi == 0u)
            continue;

        u8 flbas = nvme_dma_virt[OFF_DATA + 26u] & 0x0Fu;
        u8 nlbaf = nvme_dma_virt[OFF_DATA + 25u];
        if (flbas > nlbaf)
            continue;
        u32 lbaf = *(const u32 *)(nvme_dma_virt + OFF_DATA + 128u + (u32)flbas * 4u);
        if ((lbaf & 0xFFFFu) != 0u) /* non-zero metadata size unsupported */
            continue;
        u32 lbads = (lbaf >> 16) & 0xFFu;
        if (lbads != 9u && lbads != 12u)
            continue;

        u32 secs512;
        if (lbads == 9u) {
            secs512 = (nsze_hi != 0u) ? 0xFFFFFFFFu : nsze_lo;
        } else {
            /* 4096 B logical blocks -> 8 x 512 B sectors each. */
            if (nsze_hi != 0u || nsze_lo > 0x1FFFFFFFu)
                secs512 = 0xFFFFFFFFu;
            else
                secs512 = nsze_lo << 3;
        }

        found_nsid = nsid;
        found_sectors_512 = secs512;
        found_shift = lbads;
        found_lba_bytes = 1u << lbads;
        break;
    }

    if (found_nsid == 0u)
        goto fail_disable;

    /* 6. Set Features: Number of Queues (FID=0x07, request 1 SQ + 1 CQ). */
    (void)nvme_submit(&nvme_adm_q, NVME_ADM_SET_FEATURES, 0u,
                      0u, 0x07u, 0x00000000u, 0u);

    /* 7. Create I/O CQ (QID=1, PC=1, IEN=0) and I/O SQ (QID=1, CQID=1, PC=1). */
    u32 q_cdw10 = ((NVME_Q_DEPTH - 1u) << 16) | 1u;
    if (!nvme_submit(&nvme_adm_q, NVME_ADM_CREATE_CQ, 0u,
                     nvme_io_q.cq_phys, q_cdw10, 1u /* PC=1 */, 0u))
        goto fail_disable;
    if (!nvme_submit(&nvme_adm_q, NVME_ADM_CREATE_SQ, 0u,
                     nvme_io_q.sq_phys, q_cdw10, (1u << 16) | 1u /* CQID=1, PC=1 */, 0u))
        goto fail_disable;

    nvme_dev.present = 1u;
    nvme_dev.sectors = found_sectors_512;
    nvme_dev.nsid = found_nsid;
    nvme_dev.lba_bytes = found_lba_bytes;
    nvme_lba_shift = found_shift;
    for (int i = 0; i < 44; i++)
        nvme_dev.model[i] = model[i];

    serial_puts("[nvme] nsid=");
    serial_u32(found_nsid);
    serial_puts(" sectors=");
    serial_u32(found_sectors_512);
    serial_puts(" lba=");
    serial_u32(found_lba_bytes);
    serial_puts(" model=");
    serial_puts(nvme_dev.model);
    serial_puts("\r\n");
    return 1;

fail_disable:
    /* Leave no controller running with live ASQ/ACQ pointers into our DMA
     * pages, so a later probe or reset starts from a clean state. */
    nvme_wr32(NVME_REG_CC, 0u);
    (void)nvme_wait_rdy(0u, rdy_ticks);
    return 0;
}

int nvme_init(void) {
    nvme_faulted = 0u;
    nvme_dev.present = 0u;
    nvme_dev.sectors = 0u;
    nvme_dev.nsid = 0u;
    nvme_dev.lba_bytes = 512u;
    nvme_dev.model[0] = 0;

    for (int idx = 0; idx < 4; idx++) {
        struct pci_dev dev;
        if (!pci_find_class_nth(0x01u, 0x08u, 0x02, idx, &dev))
            break;
        if (nvme_probe_controller(&dev))
            return 1;
    }
    return 0;
}

int nvme_present(void) {
    return (nvme_dev.present && !nvme_faulted) ? 1 : 0;
}

void nvme_get_info(struct nvme_info *out) {
    if (out)
        *out = nvme_dev;
}

int nvme_read_sectors(u32 lba, u32 count, u8 *dst) {
    if (!nvme_dev.present || !dst || count == 0u ||
        lba >= nvme_dev.sectors || count > nvme_dev.sectors - lba)
        return 0;
    u32 done = 0u;
    if (nvme_lba_shift == 9u) {
        while (done < count) {
            u32 chunk = count - done;
            if (chunk > 8u)
                chunk = 8u;
            if (!nvme_rw_blocks(NVME_IO_READ, lba + done, chunk))
                return 0;
            nvme_memcpy(dst + done * 512u, nvme_dma_virt + OFF_DATA, chunk * 512u);
            done += chunk;
        }
        return 1;
    }
    /* 4096-byte logical block: read each covered 4 KiB block once. */
    while (done < count) {
        u32 cur = lba + done;
        u32 blk = cur >> 3;
        u32 sub_sec = cur & 7u;
        u32 chunk = 8u - sub_sec;
        if (chunk > count - done)
            chunk = count - done;
        if (!nvme_rw_block(NVME_IO_READ, blk))
            return 0;
        nvme_memcpy(dst + done * 512u, nvme_dma_virt + OFF_DATA + (sub_sec << 9), chunk * 512u);
        done += chunk;
    }
    return 1;
}

int nvme_write_sectors(u32 lba, u32 count, const u8 *src) {
    if (!nvme_dev.present || !src || count == 0u ||
        lba >= nvme_dev.sectors || count > nvme_dev.sectors - lba)
        return 0;
    u32 done = 0u;
    if (nvme_lba_shift == 9u) {
        while (done < count) {
            u32 chunk = count - done;
            if (chunk > 8u)
                chunk = 8u;
            nvme_memcpy(nvme_dma_virt + OFF_DATA, src + done * 512u, chunk * 512u);
            if (!nvme_rw_blocks(NVME_IO_WRITE, lba + done, chunk))
                return 0;
            done += chunk;
        }
        return 1;
    }
    /* 4096-byte logical block: full aligned 8-sector blocks bypass RMW. */
    while (done < count) {
        u32 cur = lba + done;
        u32 blk = cur >> 3;
        u32 sub_sec = cur & 7u;
        u32 chunk = 8u - sub_sec;
        if (chunk > count - done)
            chunk = count - done;
        if (sub_sec == 0u && chunk == 8u) {
            nvme_memcpy(nvme_dma_virt + OFF_DATA, src + done * 512u, 4096u);
            if (!nvme_rw_block(NVME_IO_WRITE, blk))
                return 0;
        } else {
            if (!nvme_rw_block(NVME_IO_READ, blk))
                return 0;
            nvme_memcpy(nvme_dma_virt + OFF_DATA + (sub_sec << 9), src + done * 512u, chunk * 512u);
            if (!nvme_rw_block(NVME_IO_WRITE, blk))
                return 0;
        }
        done += chunk;
    }
    return 1;
}

int nvme_read_sector(u32 lba, u8 *dst) {
    return nvme_read_sectors(lba, 1u, dst);
}

int nvme_write_sector(u32 lba, const u8 *src) {
    return nvme_write_sectors(lba, 1u, src);
}

int nvme_flush(void) {
    extern void serial_puts(const char *s);
    if (!nvme_dev.present) {
        serial_puts("[nvme] flush: controller not present\r\n");
        return 0;
    }
    /* True 30 s wall-clock budget via monotonic clock. */
    if (!nvme_submit_wait(&nvme_io_q, NVME_IO_FLUSH, nvme_dev.nsid,
                          0u, 0u, 0u, 0u, 30000u)) {
        serial_puts("[nvme] flush: FLUSH command failed\r\n");
        return 0;
    }
    return 1;
}
