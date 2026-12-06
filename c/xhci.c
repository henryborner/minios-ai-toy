/* MiniOS 2.0 Polling USB xHCI 1.0+ HID Boot Protocol Keyboard & Mouse Driver.
 * 100% original MIT code.
 *
 * Covers modern PS/2-less UEFI laptops & desktops after ExitBootServices()
 * terminates firmware USB Legacy Emulation:
 *   - PCI Class 0C/03/30 discovery + 64-bit BAR0 MMIO mapping
 *   - BIOS/OS USBLEGSUP ownership handoff + HCRST reset
 *   - Optional Scratchpad Buffer Array (Intel/AMD real-hardware requirement)
 *   - DCBAA + Command Ring + Interrupter 0 Event Ring (polling, no MSI/IOAPIC)
 *   - Root Hub port enumeration: Enable Slot -> Address Device -> Descriptors
 *     -> Set Configuration -> HID Set Protocol(Boot) -> Configure Endpoint
 *   - Low-overhead 100 Hz PIT tick polling (1 memory read when idle) feeding
 *     PS/2 Set 1 scancodes and relative mouse events into existing kernel hooks.
 */
#include "xhci.h"
extern unsigned long long kernel_uptime_us(void);
#include "pci.h"

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long long u64;

/* Kernel input injection hooks implemented in c/kernel.c */
extern void kernel_inject_scancode(unsigned char sc);
extern void kernel_inject_mouse(int dx, int dy, unsigned char buttons, int wheel);

#define XHCI_BARRIER() __asm__ __volatile__("nop" : : : "memory")

#define XHCI_MMIO_LEN      0x10000u
#define XHCI_MAX_SLOTS     16u
#define XHCI_RING_TRBS     64u      /* 63 usable + 1 Link TRB */
#define XHCI_EVENT_TRBS    256u     /* 256 x 16 B = 4 KiB */
#define XHCI_MAX_DEVS      6u       /* Max USB HID devices (slots) */
#define XHCI_MAX_HIDS      8u       /* Max HID endpoints across all slots */

/* TRB types */
#define TRB_NORMAL         1u
#define TRB_SETUP          2u
#define TRB_DATA           3u
#define TRB_STATUS         4u
#define TRB_LINK           6u
#define TRB_ENABLE_SLOT    9u
#define TRB_DISABLE_SLOT   10u
#define TRB_ADDRESS_DEV    11u
#define TRB_CONFIG_EP      12u
#define TRB_EVAL_CTX       13u
#define TRB_TRANSFER_EVT   32u
#define TRB_CMD_COMP_EVT   33u

/* Completion codes */
#define CC_SUCCESS         1u
#define CC_SHORT_PACKET    13u

/* HID protocol types */
#define HID_PROTO_KBD      1u
#define HID_PROTO_MOUSE    2u

/* Core DMA pool (6 contiguous low pages = 24 KiB):
 *   +0x0000: DCBAA (2048 B) | +0x0800: ERST (16 B) | +0x0C00: Scratchpad Array
 *   +0x1000: Command Ring (64 x 16 B = 1024 B)
 *   +0x2000: Event Ring (256 x 16 B = 4096 B)
 *   +0x3000: Scratch Input Context (4096 B, reused synchronously)
 *   +0x4000: Control Transfer Data Buffer (4096 B)
 *   +0x5000: Reserved / future scratch (4096 B)
 */
#define CORE_OFF_DCBAA     0x0000u
#define CORE_OFF_ERST      0x0800u
#define CORE_OFF_SPARR     0x0C00u
#define CORE_OFF_CMD       0x1000u
#define CORE_OFF_EVT       0x2000u
#define CORE_OFF_INCTX     0x3000u
#define CORE_OFF_CTRLBUF   0x4000u
#define CORE_OFF_MSC_CBW   0x5000u  /* 31 B Command Block Wrapper */
#define CORE_OFF_MSC_CSW   0x5040u  /* 13 B Command Status Wrapper */
#define CORE_OFF_MSC_DATA  0x5200u  /* 512 B SCSI data / sector buffer */

/* Per-device DMA pool (2 contiguous low pages = 8 KiB per USB device):
 *   +0x0000: Output Device Context (up to 32 x 64 B = 2048 B)
 *   +0x1000: EP0 Control Ring (64 x 16 B = 1024 B)
 *   +0x1400: HID Intr Ring 0 (64 x 16 B = 1024 B)
 *   +0x1800: HID Intr Ring 1 (64 x 16 B = 1024 B)
 *   +0x1C00: HID Report Buf 0 (64 B)
 *   +0x1C40: HID Report Buf 1 (64 B)
 */
#define DEV_OFF_OUTCTX     0x0000u
#define DEV_OFF_EP0        0x1000u
#define DEV_OFF_INTR0      0x1400u
#define DEV_OFF_INTR1      0x1800u
#define DEV_OFF_RBUF0      0x1C00u
#define DEV_OFF_RBUF1      0x1C40u

struct xhci_ring {
    volatile u32 *trbs;
    u32           phys;
    u16           enq;
    u8            pcs;
    u8            pad;
};

struct xhci_hid_ep {
    u8               active;
    u8               proto;        /* HID_PROTO_KBD or HID_PROTO_MOUSE */
    u8               slot_id;
    u8               dci;          /* Interrupt IN endpoint DCI (2*ep + 1) */
    u16              mps;
    u16              report_len;
    u8              *report_virt;
    u32              report_phys;
    struct xhci_ring ring;
    u8               prev_mod;
    u8               prev_keys[6];
    u8               seen_rx;
    u8               rep_usage;
    u32              rep_next_tick;
};

/* Controller state */
static volatile u8  *xhci_mmio;
static u32           xhci_op_off;
static u32           xhci_db_off;
static u32           xhci_rt_off;
static u32           xhci_ctx_size;   /* 32 or 64 bytes */
static u32           xhci_max_ports;
static u32           xhci_max_slots;

static u8           *xhci_core_virt;
static u32           xhci_core_phys;
static u8           *xhci_devs_virt;  /* XHCI_MAX_DEVS * 2 pages */
static u32           xhci_devs_phys;

/* Scratchpad Buffer Array backing store (persists across controller retries). */
static u32           xhci_sp_phys;
static u32           xhci_sp_cap;

static struct xhci_ring xhci_cmd_ring;
static volatile u32 *xhci_ev_ring;
static u32           xhci_ev_phys;
static u16           xhci_ev_deq;
static u8            xhci_ev_ccs;

static struct xhci_hid_ep xhci_hids[XHCI_MAX_HIDS];
static u32           xhci_hid_count;
static volatile u8   xhci_ready;

/* USB Mass Storage Bulk-Only Transport state (single device). */
struct xhci_msc_dev {
    u8   present;
    u8   slot_id;
    u8   dci_out;
    u8   dci_in;
    u8   bulk_out;
    u8   bulk_in;
    u32  tag;
    u32  sectors;
    char model[44];
};

static struct xhci_msc_dev xhci_msc;
static struct xhci_ring    xhci_msc_out_ring;
static struct xhci_ring    xhci_msc_in_ring;
static volatile u8         xhci_busy;

static void xhci_dispatch_hid_event(u32 d2, u32 d3);

/* USB HID Keyboard Usage ID (0x00..0x65) -> PS/2 Set 1 make scancode.
 * Bit 7 (0x80) flags an 0xE0 extended scancode prefix.
 */
static const u8 hid_to_sc1[104] = {
    /* 0x00..0x03 */ 0x00, 0x00, 0x00, 0x00,
    /* 0x04..0x0F: A..L */
    0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23,
    0x17, 0x24, 0x25, 0x26,
    /* 0x10..0x1D: M..Z */
    0x32, 0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14,
    0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C,
    /* 0x1E..0x27: 1..9, 0 */
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,
    /* 0x28..0x2F: Enter, Esc, Bksp, Tab, Space, -, =, [ */
    0x1C, 0x01, 0x0E, 0x0F, 0x39, 0x0C, 0x0D, 0x1A,
    /* 0x30..0x38: ], \, non-US #, ;, ', `, ,, ., / */
    0x1B, 0x2B, 0x2B, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35,
    /* 0x39: CapsLock */
    0x3A,
    /* 0x3A..0x45: F1..F12 */
    0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58,
    /* 0x46..0x48: PrtScr(E0 37), ScrollLock, Pause */
    0xB7, 0x46, 0x00,
    /* 0x49..0x52: Ins, Home, PgUp, Del, End, PgDn, Right, Left, Down, Up (all E0) */
    0xD2, 0xC7, 0xC9, 0xD3, 0xCF, 0xD1, 0xCD, 0xCB, 0xD0, 0xC8,
    /* 0x53: NumLock */
    0x45,
    /* 0x54..0x63: Keypad /, *, -, +, Enter(E0), 1..9, 0, . */
    0xB5, 0x37, 0x4A, 0x4E, 0x9C,
    0x4F, 0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48, 0x49, 0x52, 0x53,
    /* 0x64..0x67: Non-US \ (0x56), App, Power, KP= */
    0x56, 0x00, 0x00, 0x00,
};

static const u8 hid_mod_sc1[8] = {
    0x1Du, /* bit 0: LCtrl  */
    0x2Au, /* bit 1: LShift */
    0x38u, /* bit 2: LAlt   */
    0x00u, /* bit 3: LGUI   */
    0x9Du, /* bit 4: RCtrl  (E0 1D) */
    0x36u, /* bit 5: RShift */
    0xB8u, /* bit 6: RAlt   (E0 38) */
    0x00u, /* bit 7: RGUI   */
};

static void xhci_memzero(void *dst, u32 len) {
    volatile u8 *p = (volatile u8 *)dst;
    for (u32 i = 0; i < len; i++)
        p[i] = 0;
}

static void xhci_memcpy(void *dst, const void *src, u32 len) {
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    for (u32 i = 0; i < len; i++)
        d[i] = s[i];
}

static u8 xhci_rd8(u32 off) {
    return *(volatile u8 *)(xhci_mmio + off);
}

static u32 xhci_rd32(u32 off) {
    return *(volatile u32 *)(xhci_mmio + off);
}

static void xhci_wr32(u32 off, u32 val) {
    *(volatile u32 *)(xhci_mmio + off) = val;
}

static void xhci_wr64(u32 off, u32 lo, u32 hi) {
    *(volatile u32 *)(xhci_mmio + off) = lo;
    *(volatile u32 *)(xhci_mmio + off + 4u) = hi;
}

static void xhci_delay_ticks(u32 dt) {
    u32 start = kernel_ticks();
    while ((u32)(kernel_ticks() - start) < dt)
        __asm__ __volatile__("pause");
}

/* Halt and reset the controller (USBCMD.RS=0 -> wait HCH -> HCRST). */
static void xhci_halt_reset(void) {
    if (!xhci_mmio)
        return;
    xhci_wr32(xhci_op_off + 0x00u, 0u);              /* Clear USBCMD.RS */
    u32 start = kernel_ticks();
    while (!(xhci_rd32(xhci_op_off + 0x04u) & 1u)) { /* Wait USBSTS.HCH == 1 */
        if ((u32)(kernel_ticks() - start) >= 200u)
            return;
        __asm__ __volatile__("pause");
    }
    xhci_wr32(xhci_op_off + 0x00u, 2u);              /* USBCMD.HCRST = 1 */
    start = kernel_ticks();
    while (xhci_rd32(xhci_op_off + 0x00u) & 2u) {    /* Wait HCRST == 0 */
        if ((u32)(kernel_ticks() - start) >= 500u)
            return;
        __asm__ __volatile__("pause");
    }
}

static void xhci_ring_init(struct xhci_ring *r, u8 *virt, u32 phys) {
    xhci_memzero(virt, XHCI_RING_TRBS * 16u);
    r->trbs = (volatile u32 *)virt;
    r->phys = phys;
    r->enq = 0;
    r->pcs = 1;
    r->pad = 0;
}

/* Push one TRB onto a 64-entry ring, transparently handling the Link TRB at #63. */
static u32 xhci_ring_push(struct xhci_ring *r, u32 dw0, u32 dw1, u32 dw2, u32 dw3) {
    u32 idx = r->enq;
    volatile u32 *t = r->trbs + idx * 4u;
    u32 trb_phys = r->phys + idx * 16u;

    t[0] = dw0;
    t[1] = dw1;
    t[2] = dw2;
    XHCI_BARRIER();
    t[3] = (dw3 & ~1u) | (u32)r->pcs;

    idx++;
    if (idx >= XHCI_RING_TRBS - 1u) {
        volatile u32 *lnk = r->trbs + (XHCI_RING_TRBS - 1u) * 4u;
        lnk[0] = r->phys;
        lnk[1] = 0u;
        lnk[2] = 0u;
        XHCI_BARRIER();
        /* Link TRB (type 6), Toggle Cycle (bit 1 = 1), Cycle = current pcs */
        lnk[3] = (TRB_LINK << 10) | (1u << 1) | (u32)r->pcs;
        r->pcs ^= 1u;
        idx = 0;
    }
    r->enq = (u16)idx;
    return trb_phys;
}

static void xhci_ring_db(u32 slot_id, u32 target) {
    XHCI_BARRIER();
    xhci_wr32(xhci_db_off + slot_id * 4u, target);
}

/* Pop one Event TRB from Interrupter 0's Event Ring if available. */
static int xhci_pop_event(u32 *out0, u32 *out1, u32 *out2, u32 *out3) {
    volatile u32 *ev = xhci_ev_ring + (u32)xhci_ev_deq * 4u;
    XHCI_BARRIER();
    u32 dw3 = ev[3];
    if ((dw3 & 1u) != (u32)xhci_ev_ccs)
        return 0;

    *out0 = ev[0];
    *out1 = ev[1];
    *out2 = ev[2];
    *out3 = dw3;

    xhci_ev_deq++;
    if (xhci_ev_deq >= XHCI_EVENT_TRBS) {
        xhci_ev_deq = 0;
        xhci_ev_ccs ^= 1u;
    }

    /* Advance ERDP and clear Event Handler Busy (EHB, bit 3). */
    u32 ir0 = xhci_rt_off + 0x20u;
    u32 erdp_lo = (xhci_ev_phys + (u32)xhci_ev_deq * 16u) | (1u << 3);
    xhci_wr64(ir0 + 0x18u, erdp_lo, 0u);
    return 1;
}

static int xhci_wait_cmd(u32 cmd_phys, u8 *out_slot, u8 *out_cc) {
    /* Wall clock: 10 million iterations of an event-ring read is only a few
     * milliseconds on a fast host, so the 150-tick budget below never got a
     * chance to apply - the same cap-wins-over-timeout bug as ata.c/nvme.c. */
    unsigned long long start = kernel_uptime_us();
    for (u32 spin = 0; spin < 400000000u; spin++) {
        u32 d0, d1, d2, d3;
        if (xhci_pop_event(&d0, &d1, &d2, &d3)) {
            u32 type = (d3 >> 10) & 0x3Fu;
            if (type == TRB_CMD_COMP_EVT && d0 == cmd_phys) {
                if (out_slot)
                    *out_slot = (u8)((d3 >> 24) & 0xFFu);
                if (out_cc)
                    *out_cc = (u8)((d2 >> 24) & 0xFFu);
                return ((d2 >> 24) & 0xFFu) == CC_SUCCESS ? 1 : 0;
            }
            if (type == TRB_TRANSFER_EVT)
                xhci_dispatch_hid_event(d2, d3);
            continue;
        }
        if ((spin & 0x3FFu) == 0u) {
            if (kernel_uptime_us() - start >= 1500000ull)
                return 0;
            __asm__ __volatile__("pause");
        }
    }
    return 0;
}

static int xhci_cmd(u32 dw0, u32 dw1, u32 dw2, u32 dw3, u8 *out_slot) {
    u32 ptr = xhci_ring_push(&xhci_cmd_ring, dw0, dw1, dw2, dw3);
    xhci_ring_db(0u, 0u);
    u8 cc = 0;
    return xhci_wait_cmd(ptr, out_slot, &cc);
}

/* Disable an enabled slot and clear its DCBAA entry so dev_v can be reused. */
static void xhci_disable_slot(u8 slot_id) {
    if (slot_id == 0u)
        return;
    (void)xhci_cmd(0u, 0u, 0u,
                   (TRB_DISABLE_SLOT << 10) | ((u32)slot_id << 24), 0);
    if (xhci_core_virt && slot_id <= xhci_max_slots) {
        volatile u32 *dcbaa = (volatile u32 *)(xhci_core_virt + CORE_OFF_DCBAA);
        dcbaa[(u32)slot_id * 2u]      = 0u;
        dcbaa[(u32)slot_id * 2u + 1u] = 0u;
    }
}

static int xhci_wait_xfer(u8 slot_id, u8 ep_id, u32 expect_trb_phys,
                          u32 *out_rem) {
    unsigned long long start = kernel_uptime_us();
    for (u32 spin = 0; spin < 400000000u; spin++) {
        u32 d0, d1, d2, d3;
        if (xhci_pop_event(&d0, &d1, &d2, &d3)) {
            u32 type = (d3 >> 10) & 0x3Fu;
            if (type == TRB_TRANSFER_EVT) {
                u8 eslot = (u8)((d3 >> 24) & 0xFFu);
                u8 eep   = (u8)((d3 >> 16) & 0x1Fu);
                u8 cc    = (u8)((d2 >> 24) & 0xFFu);
                if (eslot == slot_id && eep == ep_id &&
                    (expect_trb_phys == 0u || d0 == expect_trb_phys)) {
                    if (out_rem)
                        *out_rem = d2 & 0xFFFFFFu;
                    return (cc == CC_SUCCESS || cc == CC_SHORT_PACKET) ? 1 : 0;
                }
                /* Foreign (HID) completion while a bulk wait owns IRQ0 polling. */
                xhci_dispatch_hid_event(d2, d3);
            }
            continue;
        }
        if ((spin & 0x3FFu) == 0u) {
            if (kernel_uptime_us() - start >= 1500000ull)
                return 0;
            __asm__ __volatile__("pause");
        }
    }
    return 0;
}

/* Synchronous USB Control Transfer on EP0 (DCI 1). */
static int xhci_ctrl_xfer(u8 slot_id, struct xhci_ring *ep0,
                          u8 bmReqType, u8 bReq, u16 wVal, u16 wIdx,
                          u16 wLen, u32 data_phys, int is_in) {
    u32 trt = 0u;
    if (wLen > 0u)
        trt = is_in ? 3u : 2u;

    /* 1. Setup Stage TRB (IDT = 1) */
    u32 s_dw0 = (u32)bmReqType | ((u32)bReq << 8) | ((u32)wVal << 16);
    u32 s_dw1 = (u32)wIdx | ((u32)wLen << 16);
    u32 s_dw3 = (TRB_SETUP << 10) | (1u << 6) | (trt << 16);
    (void)xhci_ring_push(ep0, s_dw0, s_dw1, 8u, s_dw3);

    /* 2. Optional Data Stage TRB */
    if (wLen > 0u) {
        u32 d_dw3 = (TRB_DATA << 10) | (is_in ? (1u << 16) : 0u);
        (void)xhci_ring_push(ep0, data_phys, 0u, (u32)wLen, d_dw3);
    }

    /* 3. Status Stage TRB (IOC = 1; DIR=IN if no-data or OUT-data, else OUT) */
    u32 st_dir = (wLen == 0u || !is_in) ? (1u << 16) : 0u;
    u32 st_dw3 = (TRB_STATUS << 10) | (1u << 5) | st_dir;
    u32 st_phys = xhci_ring_push(ep0, 0u, 0u, 0u, st_dw3);

    xhci_ring_db(slot_id, 1u);
    return xhci_wait_xfer(slot_id, 1u, st_phys, 0);
}

/* ---- USB Mass Storage: Bulk-Only Transport + SCSI block layer ---- */

static int xhci_bulk_xfer(u8 slot_id, struct xhci_ring *ring, u8 dci,
                          u32 buf_phys, u32 len, u32 *out_rem) {
    u32 dw3 = (TRB_NORMAL << 10) | (1u << 5) | (1u << 2);
    u32 trb_phys = xhci_ring_push(ring, buf_phys, 0u, len, dw3);
    xhci_ring_db(slot_id, dci);
    return xhci_wait_xfer(slot_id, dci, trb_phys, out_rem);
}

static u32 xhci_be32(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}

/* Execute one BOT command: 31 B CBW OUT, optional data stage, 13 B CSW IN. */
static int xhci_msc_bot(const u8 *cdb, u8 cdb_len, u32 data_len, int is_in) {
    if (cdb_len == 0u || cdb_len > 16u)
        return 0;
    if (xhci_msc_out_ring.trbs == 0 || xhci_msc_in_ring.trbs == 0)
        return 0;

    u8 *cbw = xhci_core_virt + CORE_OFF_MSC_CBW;
    u8 *csw = xhci_core_virt + CORE_OFF_MSC_CSW;
    u32 cbw_phys = xhci_core_phys + CORE_OFF_MSC_CBW;
    u32 csw_phys = xhci_core_phys + CORE_OFF_MSC_CSW;
    u32 data_phys = xhci_core_phys + CORE_OFF_MSC_DATA;
    u32 tag = ++xhci_msc.tag;
    int data_ok = 1;
    int ok = 0;
    /* Block READ(10)/WRITE(10) must move exactly data_len bytes. */
    int exact_data = (data_len > 0u && (cdb[0] == 0x28u || cdb[0] == 0x2Au));
    u32 data_rem = 0u;
    u32 csw_rem = 0u;

    xhci_busy = 1u;

    xhci_memzero(cbw, 31u);
    cbw[0] = 0x55u;                  /* 0x43425355 little-endian */
    cbw[1] = 0x53u;
    cbw[2] = 0x42u;
    cbw[3] = 0x43u;
    cbw[4] = (u8)(tag & 0xFFu);
    cbw[5] = (u8)((tag >> 8) & 0xFFu);
    cbw[6] = (u8)((tag >> 16) & 0xFFu);
    cbw[7] = (u8)((tag >> 24) & 0xFFu);
    cbw[8] = (u8)(data_len & 0xFFu);
    cbw[9] = (u8)((data_len >> 8) & 0xFFu);
    cbw[10] = (u8)((data_len >> 16) & 0xFFu);
    cbw[11] = (u8)((data_len >> 24) & 0xFFu);
    cbw[12] = is_in ? 0x80u : 0x00u;
    cbw[13] = 0u;                    /* LUN 0 */
    cbw[14] = cdb_len;
    for (u32 i = 0; i < (u32)cdb_len; i++)
        cbw[15u + i] = cdb[i];

    if (xhci_bulk_xfer(xhci_msc.slot_id, &xhci_msc_out_ring, xhci_msc.dci_out,
                       cbw_phys, 31u, 0)) {
        if (data_len > 0u) {
            if (is_in)
                data_ok = xhci_bulk_xfer(xhci_msc.slot_id, &xhci_msc_in_ring,
                                         xhci_msc.dci_in, data_phys, data_len,
                                         &data_rem);
            else
                data_ok = xhci_bulk_xfer(xhci_msc.slot_id, &xhci_msc_out_ring,
                                         xhci_msc.dci_out, data_phys, data_len,
                                         &data_rem);
        }
        xhci_memzero(csw, 13u);
        if (data_ok && xhci_bulk_xfer(xhci_msc.slot_id, &xhci_msc_in_ring,
                                      xhci_msc.dci_in, csw_phys, 13u, &csw_rem)) {
            if (csw_rem == 0u &&
                csw[0] == 0x55u && csw[1] == 0x53u && csw[2] == 0x42u &&
                csw[3] == 0x53u &&
                csw[4] == (u8)(tag & 0xFFu) &&
                csw[5] == (u8)((tag >> 8) & 0xFFu) &&
                csw[6] == (u8)((tag >> 16) & 0xFFu) &&
                csw[7] == (u8)((tag >> 24) & 0xFFu) &&
                csw[12] == 0u &&
                (!exact_data ||
                 (data_rem == 0u &&
                  (csw[8] | csw[9] | csw[10] | csw[11]) == 0u)))
                ok = 1;
        }
    }

    xhci_busy = 0u;
    return ok;
}

/* Identify the LUN (TUR/INQUIRY/READ CAPACITY) once enumeration configures it. */
static int xhci_msc_probe_scsi(void) {
    int ready = 0;
    u8 rd[10];

    for (int attempt = 0; attempt < 3 && !ready; attempt++) {
        const u8 tur[6] = { 0x00u, 0u, 0u, 0u, 0u, 0u };
        if (xhci_msc_bot(tur, 6u, 0u, 0)) {
            ready = 1;
            break;
        }
        /* Clear a pending Unit Attention condition. */
        {
            const u8 rs[6] = { 0x03u, 0u, 0u, 0u, 18u, 0u };
            (void)xhci_msc_bot(rs, 6u, 18u, 1);
        }
        xhci_delay_ticks(2u);
    }
    if (!ready)
        return 0;

    /* INQUIRY: model string lives in bytes 8..31 (vendor + product). */
    {
        const u8 inq[6] = { 0x12u, 0u, 0u, 0u, 36u, 0u };
        if (!xhci_msc_bot(inq, 6u, 36u, 1))
            return 0;
        u8 *p = xhci_core_virt + CORE_OFF_MSC_DATA;
        u32 mlen = 24u;
        xhci_memzero(xhci_msc.model, 44u);
        for (u32 i = 0; i < 24u; i++)
            xhci_msc.model[i] = (char)p[8u + i];
        while (mlen > 0u && xhci_msc.model[mlen - 1u] == ' ')
            mlen--;
        xhci_msc.model[mlen] = '\0';
    }

    /* READ CAPACITY(10): big-endian last LBA + block length. */
    {
        const u8 rc[10] = { 0x25u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
        if (!xhci_msc_bot(rc, 10u, 8u, 1))
            return 0;
        u8 *p = xhci_core_virt + CORE_OFF_MSC_DATA;
        u32 last_lba = xhci_be32(p);
        u32 blk_len = xhci_be32(p + 4u);
        if (blk_len != 512u)
            return 0;
        /* 0xFFFFFFFF + 1 wraps to zero, which would report a 0-sector disk as
     * present.  Refuse capacities this 32-bit driver cannot address. */
    if (last_lba >= 0xFFFFFFFFu)
        return 0;
    xhci_msc.sectors = last_lba + 1u;
    }

    /* Reject hybrid bootable ISO images (PVD "CD001" at byte offset 32768). */
    xhci_memzero(rd, 10u);
    rd[0] = 0x28u;
    rd[5] = 64u;
    rd[8] = 1u;                      /* 1 block (bytes 7..8 = transfer length) */
    if (xhci_msc.sectors > 64u && xhci_msc_bot(rd, 10u, 512u, 1)) {
        const u8 *p = xhci_core_virt + CORE_OFF_MSC_DATA;
        if (p[1] == 'C' && p[2] == 'D' && p[3] == '0' &&
            p[4] == '0' && p[5] == '1') {
            serial_puts("[xhci] msc iso image skipped\r\n");
            return 0;
        }
    }

    xhci_msc.present = 1u;
    serial_puts("[xhci] msc sectors=");
    serial_u32(xhci_msc.sectors);
    serial_puts(" model=");
    serial_puts((const char *)xhci_msc.model);
    serial_puts("\r\n");
    return 1;
}

int xhci_msc_present(void) {
    return xhci_msc.present != 0u;
}

void xhci_msc_get_info(struct xhci_msc_info *out) {
    if (!out)
        return;
    out->present = xhci_msc.present ? 1u : 0u;
    out->sectors = xhci_msc.sectors;
    xhci_memzero(out->model, 44u);
    xhci_memcpy(out->model, xhci_msc.model, 44u);
}

int xhci_msc_read_sectors(unsigned int lba, unsigned int count, unsigned char *dst) {
    u8 cdb[10];
    if (!xhci_msc.present || !dst || count == 0u ||
        lba >= xhci_msc.sectors || count > xhci_msc.sectors - lba)
        return 0;
    u32 done = 0u;
    while (done < count) {
        u32 chunk = count - done;
        if (chunk > 6u) /* fits in page 5 (+0x5200..+0x5DFF, 3072 B, no page cross) */
            chunk = 6u;
        u32 cur = lba + done;
        u32 bytes = chunk * 512u;
        xhci_memzero(cdb, 10u);
        cdb[0] = 0x28u;              /* READ(10) */
        cdb[2] = (u8)(cur >> 24);
        cdb[3] = (u8)(cur >> 16);
        cdb[4] = (u8)(cur >> 8);
        cdb[5] = (u8)cur;
        cdb[7] = 0u;
        cdb[8] = (u8)chunk;
        if (!xhci_msc_bot(cdb, 10u, bytes, 1))
            return 0;
        xhci_memcpy(dst + done * 512u, xhci_core_virt + CORE_OFF_MSC_DATA, bytes);
        done += chunk;
    }
    return 1;
}

int xhci_msc_write_sectors(unsigned int lba, unsigned int count, const unsigned char *src) {
    u8 cdb[10];
    if (!xhci_msc.present || !src || count == 0u ||
        lba >= xhci_msc.sectors || count > xhci_msc.sectors - lba)
        return 0;
    u32 done = 0u;
    while (done < count) {
        u32 chunk = count - done;
        if (chunk > 6u)
            chunk = 6u;
        u32 cur = lba + done;
        u32 bytes = chunk * 512u;
        xhci_memcpy(xhci_core_virt + CORE_OFF_MSC_DATA, src + done * 512u, bytes);
        xhci_memzero(cdb, 10u);
        cdb[0] = 0x2Au;              /* WRITE(10) */
        cdb[2] = (u8)(cur >> 24);
        cdb[3] = (u8)(cur >> 16);
        cdb[4] = (u8)(cur >> 8);
        cdb[5] = (u8)cur;
        cdb[7] = 0u;
        cdb[8] = (u8)chunk;
        if (!xhci_msc_bot(cdb, 10u, bytes, 0))
            return 0;
        done += chunk;
    }
    return 1;
}

int xhci_msc_read_sector(unsigned int lba, unsigned char *dst) {
    return xhci_msc_read_sectors(lba, 1u, dst);
}

int xhci_msc_write_sector(unsigned int lba, const unsigned char *src) {
    return xhci_msc_write_sectors(lba, 1u, src);
}

int xhci_msc_flush(void) {
    u8 cdb[10];
    if (!xhci_msc.present)
        return 0;
    xhci_memzero(cdb, 10u);
    cdb[0] = 0x35u;                  /* SYNCHRONIZE CACHE(10) */
    (void)xhci_msc_bot(cdb, 10u, 0u, 0);
    return 1;
}

static void xhci_arm_hid(struct xhci_hid_ep *h) {
    /* Normal TRB (type 1) with IOC (bit 5) + ISP (bit 2) for short mouse packets. */
    u32 dw3 = (TRB_NORMAL << 10) | (1u << 5) | (1u << 2);
    (void)xhci_ring_push(&h->ring, h->report_phys, 0u, (u32)h->report_len, dw3);
    xhci_ring_db(h->slot_id, h->dci);
}

static void xhci_emit_sc1(u8 code, int is_break) {
    if (code == 0u)
        return;
    if (code & 0x80u)
        kernel_inject_scancode(0xE0u);
    u8 sc = (u8)(code & 0x7Fu);
    if (is_break)
        sc |= 0x80u;
    kernel_inject_scancode(sc);
}

static void xhci_handle_kbd_report(struct xhci_hid_ep *h, const u8 *buf) {
    /* RollOver / ErrorUndefined check in bytes 2..7 */
    for (int i = 2; i < 8; i++) {
        if (buf[i] == 1u)
            return;
    }

    if (!h->seen_rx) {
        h->seen_rx = 1u;
        serial_puts("[xhci] input kbd active\r\n");
    }

    /* 1. Modifier changes first (so Shift/Ctrl/Alt are set before key make). */
    u8 mod = buf[0];
    u8 diff = (u8)(mod ^ h->prev_mod);
    if (diff) {
        for (int b = 0; b < 8; b++) {
            if (diff & (1u << b)) {
                int pressed = (mod & (1u << b)) ? 1 : 0;
                xhci_emit_sc1(hid_mod_sc1[b], pressed ? 0 : 1);
            }
        }
        h->prev_mod = mod;
    }

    /* 2. Keys released since previous report. */
    for (int i = 0; i < 6; i++) {
        u8 old_u = h->prev_keys[i];
        if (old_u == 0u)
            continue;
        int still_held = 0;
        for (int j = 2; j < 8; j++) {
            if (buf[j] == old_u) {
                still_held = 1;
                break;
            }
        }
        if (!still_held && old_u == h->rep_usage)
            h->rep_usage = 0u;
        if (!still_held && old_u < sizeof(hid_to_sc1))
            xhci_emit_sc1(hid_to_sc1[old_u], 1);
    }

    /* 3. Keys newly pressed in this report. */
    for (int j = 2; j < 8; j++) {
        u8 new_u = buf[j];
        if (new_u == 0u)
            continue;
        int was_held = 0;
        for (int i = 0; i < 6; i++) {
            if (h->prev_keys[i] == new_u) {
                was_held = 1;
                break;
            }
        }
        if (!was_held && new_u < sizeof(hid_to_sc1)) {
            xhci_emit_sc1(hid_to_sc1[new_u], 0);
            if (new_u != 0x39u && new_u != 0x46u && new_u != 0x47u &&
                new_u != 0x48u && new_u != 0x53u) {
                h->rep_usage = new_u;
                h->rep_next_tick = kernel_ticks() + 40u;
            }
        }
    }

    if (h->rep_usage != 0u) {
        int present = 0;
        for (int j = 2; j < 8; j++) {
            if (buf[j] == h->rep_usage) {
                present = 1;
                break;
            }
        }
        if (!present)
            h->rep_usage = 0u;
    }

    for (int i = 0; i < 6; i++)
        h->prev_keys[i] = buf[2 + i];
}

static void xhci_handle_mouse_report(struct xhci_hid_ep *h, const u8 *buf, u32 len) {
    if (len < 3u)
        return;
    if (!h->seen_rx) {
        h->seen_rx = 1u;
        serial_puts("[xhci] input mouse active\r\n");
    }
    u8 buttons = buf[0] & 0x07u;
    int dx = (int)(signed char)buf[1];
    int dy = (int)(signed char)buf[2];
    int wheel = (len >= 4u) ? (int)(signed char)buf[3] : 0;
    kernel_inject_mouse(dx, dy, buttons, wheel);
}

/* Consume one Transfer Event: re-arm matching HID endpoint or ignore it. */
static void xhci_dispatch_hid_event(u32 d2, u32 d3) {
    u8 slot_id = (u8)((d3 >> 24) & 0xFFu);
    u8 ep_id   = (u8)((d3 >> 16) & 0x1Fu);
    u8 cc      = (u8)((d2 >> 24) & 0xFFu);
    u32 rem    = d2 & 0xFFFFFFu;

    for (u32 i = 0; i < xhci_hid_count; i++) {
        struct xhci_hid_ep *h = &xhci_hids[i];
        if (h->active && h->slot_id == slot_id && h->dci == ep_id) {
            if (cc == CC_SUCCESS || cc == CC_SHORT_PACKET) {
                u32 actual = (rem <= (u32)h->report_len)
                             ? ((u32)h->report_len - rem) : 0u;
                if (h->proto == HID_PROTO_KBD && actual >= 8u)
                    xhci_handle_kbd_report(h, h->report_virt);
                else if (h->proto == HID_PROTO_MOUSE && actual >= 3u)
                    xhci_handle_mouse_report(h, h->report_virt, actual);
            }
            xhci_arm_hid(h);
            break;
        }
    }
}

static u32 xhci_calc_interval(u32 speed, u8 bInterval) {
    if (speed == 1u || speed == 2u) {
        /* Full / Low speed: bInterval is in ms (1..255); convert to 125us frames. */
        u32 ms = bInterval ? (u32)bInterval : 10u;
        u32 val = ms * 8u;
        u32 exp = 0u;
        while ((1u << (exp + 1u)) <= val && exp < 10u)
            exp++;
        if (exp < 3u)
            exp = 3u;
        return exp;
    }
    /* High / Super speed: bInterval is 1..16 -> exponent = bInterval - 1. */
    u32 exp = bInterval ? (u32)(bInterval - 1u) : 3u;
    if (exp > 15u)
        exp = 15u;
    return exp;
}

static void xhci_bios_handoff(u32 hccparams1) {
    u32 off = ((hccparams1 >> 16) & 0xFFFFu) << 2;
    for (int guard = 0; guard < 32 && off != 0u && off + 8u <= XHCI_MMIO_LEN; guard++) {
        u32 cap = xhci_rd32(off);
        u8 id = (u8)(cap & 0xFFu);
        if (id == 1u) {
            /* USBLEGSUP: request OS ownership if BIOS currently owns it. */
            if (cap & (1u << 16)) {
                xhci_wr32(off, cap | (1u << 24));
                u32 start = kernel_ticks();
                while ((xhci_rd32(off) & (1u << 16)) != 0u) {
                    if ((u32)(kernel_ticks() - start) >= 100u)
                        break;
                    __asm__ __volatile__("pause");
                }
            }
            /* Disable all legacy SMIs and clear W1C status bits in USBLEGCTLSTS. */
            xhci_wr32(off + 4u, 0xE0000000u);
            break;
        }
        u32 next = ((cap >> 8) & 0xFFu) << 2;
        if (next == 0u)
            break;
        off += next;
    }
}

struct parsed_hid {
    u8  proto;
    u8  iface_num;
    u8  ep_num;
    u8  interval;
    u16 mps;
};

static int xhci_enumerate_port(u32 port, u32 dev_slot_idx) {
    u32 p_off = xhci_op_off + 0x400u + (port - 1u) * 0x10u;
    u32 psc = xhci_rd32(p_off);
    if (!(psc & 1u)) /* CCS == 0: nothing connected */
        return 0;

    /* Preserve PP/PIC/wake bits only; never write 1 to PED (bit 1) or W1C bits unintentionally. */
    u32 preserve = psc & 0x0E00C200u;

    /* Clear latched status change bits (17..23). */
    xhci_wr32(p_off, preserve | 0x00FE0000u);

    /* USB2 ports need Port Reset (PR = bit 4) to reach Enabled state (PED = bit 1). */
    if (!(psc & 2u)) {
        xhci_wr32(p_off, preserve | (1u << 4));
        u32 start = kernel_ticks();
        while ((u32)(kernel_ticks() - start) < 30u) {
            u32 cur = xhci_rd32(p_off);
            if ((cur & (1u << 21)) || !(cur & (1u << 4)))
                break;
            __asm__ __volatile__("pause");
        }
        psc = xhci_rd32(p_off);
        preserve = psc & 0x0E00C200u;
        xhci_wr32(p_off, preserve | 0x00FE0000u); /* Clear PRC + other changes */
        xhci_delay_ticks(2u);
        psc = xhci_rd32(p_off);
    }

    if ((psc & 3u) != 3u) /* Must be Connected & Enabled */
        return 0;

    u32 speed = (psc >> 10) & 0x0Fu;
    if (speed == 0u)
        return 0;

    u32 ep0_mps = 8u;
    if (speed == 3u)
        ep0_mps = 64u;
    else if (speed >= 4u)
        ep0_mps = 512u;

    /* 1. Enable Slot */
    u8 slot_id = 0;
    if (!xhci_cmd(0u, 0u, 0u, TRB_ENABLE_SLOT << 10, &slot_id))
        return 0;
    if (slot_id == 0u || slot_id > xhci_max_slots) {
        xhci_disable_slot(slot_id);
        return 0;
    }

    u8 *dev_v = xhci_devs_virt + dev_slot_idx * 8192u;
    u32 dev_p = xhci_devs_phys + dev_slot_idx * 8192u;
    xhci_memzero(dev_v, 8192u);

    /* Point DCBAA[slot_id] to Output Device Context. */
    volatile u32 *dcbaa = (volatile u32 *)(xhci_core_virt + CORE_OFF_DCBAA);
    dcbaa[(u32)slot_id * 2u]      = dev_p + DEV_OFF_OUTCTX;
    dcbaa[(u32)slot_id * 2u + 1u] = 0u;

    struct xhci_ring ep0_ring;
    xhci_ring_init(&ep0_ring, dev_v + DEV_OFF_EP0, dev_p + DEV_OFF_EP0);

    /* 2. Address Device (Slot Context + EP0 Context) */
    u8 *inctx = xhci_core_virt + CORE_OFF_INCTX;
    u32 inctx_p = xhci_core_phys + CORE_OFF_INCTX;
    xhci_memzero(inctx, 4096u);

    u32 *icc  = (u32 *)inctx;
    u32 *sctx = (u32 *)(inctx + 1u * xhci_ctx_size);
    u32 *ep0c = (u32 *)(inctx + 2u * xhci_ctx_size);

    icc[1]  = (1u << 0) | (1u << 1);            /* Add Slot + EP0 */
    sctx[0] = (1u << 27) | (speed << 20);       /* Context Entries=1, Speed */
    sctx[1] = (port << 16);                     /* Root Hub Port Number */
    ep0c[1] = (3u << 1) | (4u << 3) | (ep0_mps << 16); /* CErr=3, Ctrl, MPS */
    ep0c[2] = ep0_ring.phys | 1u;               /* TR Dequeue Ptr | DCS=1 */
    ep0c[3] = 0u;
    ep0c[4] = 8u;                               /* Average TRB Length = 8 */

    if (!xhci_cmd(inctx_p, 0u, 0u,
                  (TRB_ADDRESS_DEV << 10) | ((u32)slot_id << 24), 0)) {
        xhci_disable_slot(slot_id);
        return 0;
    }

    u8 *cbuf = xhci_core_virt + CORE_OFF_CTRLBUF;
    u32 cbuf_p = xhci_core_phys + CORE_OFF_CTRLBUF;

    /* 3. Read first 8 bytes of Device Descriptor to verify bMaxPacketSize0. */
    xhci_memzero(cbuf, 64u);
    if (!xhci_ctrl_xfer(slot_id, &ep0_ring, 0x80u, 6u, 0x0100u, 0u, 8u, cbuf_p, 1)) {
        xhci_disable_slot(slot_id);
        return 0;
    }

    u32 real_mps = cbuf[7];
    if (speed == 1u && real_mps != ep0_mps &&
        (real_mps == 8u || real_mps == 16u || real_mps == 32u || real_mps == 64u)) {
        ep0_mps = real_mps;
        xhci_memzero(inctx, 4096u);
        icc[1]  = (1u << 1);                    /* Evaluate EP0 Context only */
        ep0c[1] = (3u << 1) | (4u << 3) | (ep0_mps << 16);
        (void)xhci_cmd(inctx_p, 0u, 0u,
                       (TRB_EVAL_CTX << 10) | ((u32)slot_id << 24), 0);
    }

    /* 4. Read Configuration Descriptor header (9 bytes), then full descriptor. */
    xhci_memzero(cbuf, 512u);
    if (!xhci_ctrl_xfer(slot_id, &ep0_ring, 0x80u, 6u, 0x0200u, 0u, 9u, cbuf_p, 1)) {
        xhci_disable_slot(slot_id);
        return 0;
    }

    u16 total_len = (u16)cbuf[2] | ((u16)cbuf[3] << 8);
    u8 cfg_val = cbuf[5];
    if (total_len < 9u)
        total_len = 9u;
    if (total_len > 512u)
        total_len = 512u;

    if (!xhci_ctrl_xfer(slot_id, &ep0_ring, 0x80u, 6u, 0x0200u, 0u,
                        total_len, cbuf_p, 1)) {
        xhci_disable_slot(slot_id);
        return 0;
    }

    /* 5. Parse Interface & Endpoint descriptors for HID Boot Kbd / Mouse. */
    struct parsed_hid found[2];
    int found_n = 0;
    u8 cur_proto = 0;
    u8 cur_iface = 0;
    int cur_captured = 0;
    int cur_msc = 0;
    int msc_seen = 0;
    u8 msc_bulk_in = 0u;
    u8 msc_bulk_out = 0u;
    u16 msc_mps_in = 0u;
    u16 msc_mps_out = 0u;

    u32 pos = 0;
    while (pos + 2u <= total_len) {
        u8 dlen = cbuf[pos];
        u8 dtype = cbuf[pos + 1u];
        if (dlen < 2u || pos + dlen > total_len)
            break;

        if (dtype == 4u && dlen >= 9u) {
            if (cbuf[pos + 3u] != 0u) {
                /* Skip alternate settings (bAlternateSetting != 0). */
                cur_proto = 0u;
                cur_captured = 0;
                cur_msc = 0;
            } else {
            /* Interface Descriptor */
            u8 cls = cbuf[pos + 5u];
            u8 sub = cbuf[pos + 6u];
            u8 prt = cbuf[pos + 7u];
            cur_iface = cbuf[pos + 2u];
            cur_captured = 0;
            cur_msc = 0;
            if (cls == 3u && sub == 1u &&
                (prt == HID_PROTO_KBD || prt == HID_PROTO_MOUSE)) {
                cur_proto = prt;
            } else if (cls == 8u && sub == 6u && prt == 0x50u) {
                cur_proto = 0u;
                cur_msc = 1;
                msc_seen = 1;
            } else {
                cur_proto = 0u;
            }
            }
        } else if (dtype == 5u && dlen >= 7u && cur_msc) {
            /* Endpoint Descriptor for Mass Storage BOT interface. */
            u8 ep_addr = cbuf[pos + 2u];
            u8 bm_attr = cbuf[pos + 3u];
            u16 mps = (u16)cbuf[pos + 4u] | ((u16)cbuf[pos + 5u] << 8);
            if (((bm_attr & 0x03u) == 2u) && mps > 0u) {
                if (ep_addr & 0x80u) {
                    if (msc_bulk_in == 0u) {
                        msc_bulk_in = ep_addr & 0x0Fu;
                        msc_mps_in = mps;
                    }
                } else {
                    if (msc_bulk_out == 0u) {
                        msc_bulk_out = ep_addr & 0x0Fu;
                        msc_mps_out = mps;
                    }
                }
            }
        } else if (dtype == 5u && dlen >= 7u && cur_proto != 0u &&
                   !cur_captured && found_n < 2) {
            /* Endpoint Descriptor: Interrupt IN */
            u8 ep_addr = cbuf[pos + 2u];
            u8 bm_attr = cbuf[pos + 3u];
            if ((ep_addr & 0x80u) && ((bm_attr & 0x03u) == 3u)) {
                u8 ep_num = ep_addr & 0x0Fu;
                u16 mps = (u16)cbuf[pos + 4u] | ((u16)cbuf[pos + 5u] << 8);
                if (ep_num != 0u && mps >= 3u) {
                    found[found_n].proto = cur_proto;
                    found[found_n].iface_num = cur_iface;
                    found[found_n].ep_num = ep_num;
                    found[found_n].interval = cbuf[pos + 6u];
                    found[found_n].mps = mps;
                    found_n++;
                    cur_captured = 1;
                }
            }
        }
        pos += dlen;
    }

    if (found_n == 0) {
        if (msc_seen && msc_bulk_in != 0u && msc_bulk_out != 0u &&
            !xhci_msc.present) {
            /* Mass Storage BOT: Set Configuration. */
            if (!xhci_ctrl_xfer(slot_id, &ep0_ring, 0x00u, 9u, (u16)cfg_val,
                                0u, 0u, 0u, 0)) {
                xhci_disable_slot(slot_id);
                return 0;
            }

            u32 dci_out = (u32)msc_bulk_out * 2u;
            u32 dci_in = (u32)msc_bulk_in * 2u + 1u;
            u32 max_dci = dci_in > dci_out ? dci_in : dci_out;
            if (dci_in > 31u || dci_out > 31u) {
                xhci_disable_slot(slot_id);
                return 0;
            }

            xhci_memzero(inctx, 4096u);
            xhci_ring_init(&xhci_msc_out_ring, dev_v + DEV_OFF_INTR0,
                           dev_p + DEV_OFF_INTR0);
            xhci_ring_init(&xhci_msc_in_ring, dev_v + DEV_OFF_INTR1,
                           dev_p + DEV_OFF_INTR1);

            u32 *epco = (u32 *)(inctx + (1u + dci_out) * xhci_ctx_size);
            epco[0] = 0u;
            epco[1] = (3u << 1) | (2u << 3) |
                      ((u32)(msc_mps_out & 0x7FFu) << 16); /* CErr=3, Bulk OUT */
            epco[2] = xhci_msc_out_ring.phys | 1u;             /* DCS=1 */
            epco[3] = 0u;
            epco[4] = 512u;

            u32 *epci = (u32 *)(inctx + (1u + dci_in) * xhci_ctx_size);
            epci[0] = 0u;
            epci[1] = (3u << 1) | (6u << 3) |
                      ((u32)(msc_mps_in & 0x7FFu) << 16); /* CErr=3, Bulk IN */
            epci[2] = xhci_msc_in_ring.phys | 1u;             /* DCS=1 */
            epci[3] = 0u;
            epci[4] = 512u;

            icc[1] = (1u << 0) | (1u << dci_out) | (1u << dci_in);
            xhci_memcpy(sctx, dev_v + DEV_OFF_OUTCTX, xhci_ctx_size);
            sctx[0] = (sctx[0] & ~(0x1Fu << 27)) | (max_dci << 27);

            if (!xhci_cmd(inctx_p, 0u, 0u,
                          (TRB_CONFIG_EP << 10) | ((u32)slot_id << 24), 0)) {
                xhci_disable_slot(slot_id);
                return 0;
            }

            xhci_msc.slot_id = slot_id;
            xhci_msc.dci_out = (u8)dci_out;
            xhci_msc.dci_in = (u8)dci_in;
            xhci_msc.bulk_out = msc_bulk_out;
            xhci_msc.bulk_in = msc_bulk_in;

            if (!xhci_msc_probe_scsi()) {
                xhci_disable_slot(slot_id);
                xhci_memzero(&xhci_msc, (u32)sizeof(xhci_msc));
                return 0;
            }
            return 1;
        }
        xhci_disable_slot(slot_id);
        return 0;
    }

    /* 6. Set Configuration */
    if (!xhci_ctrl_xfer(slot_id, &ep0_ring, 0x00u, 9u, (u16)cfg_val, 0u, 0u, 0u, 0)) {
        xhci_disable_slot(slot_id);
        return 0;
    }

    /* 7. HID Set Protocol(0 = Boot) & Set Idle(0) per interface. */
    for (int i = 0; i < found_n; i++) {
        (void)xhci_ctrl_xfer(slot_id, &ep0_ring, 0x21u, 0x0Bu, 0u,
                             (u16)found[i].iface_num, 0u, 0u, 0);
        (void)xhci_ctrl_xfer(slot_id, &ep0_ring, 0x21u, 0x0Au, 0u,
                             (u16)found[i].iface_num, 0u, 0u, 0);
    }

    /* 8. Configure Interrupt IN Endpoint(s) via Configure Endpoint command. */
    xhci_memzero(inctx, 4096u);
    u32 add_flags = (1u << 0); /* Slot Context */
    u32 max_dci = 1u;

    struct xhci_ring intr_rings[2];
    for (int i = 0; i < found_n; i++) {
        u32 dci = (u32)found[i].ep_num * 2u + 1u;
        if (dci > 31u)
            continue;
        if (dci > max_dci)
            max_dci = dci;
        add_flags |= (1u << dci);

        u32 roff = (i == 0) ? DEV_OFF_INTR0 : DEV_OFF_INTR1;
        xhci_ring_init(&intr_rings[i], dev_v + roff, dev_p + roff);

        u32 *epc = (u32 *)(inctx + (1u + dci) * xhci_ctx_size);
        u32 iv = xhci_calc_interval(speed, found[i].interval);
        u32 mps = found[i].mps & 0x7FFu;
        epc[0] = (iv << 16);
        epc[1] = (3u << 1) | (7u << 3) | (mps << 16); /* CErr=3, Intr IN, MPS */
        epc[2] = intr_rings[i].phys | 1u;             /* TR Deq Ptr | DCS=1 */
        epc[3] = 0u;
        epc[4] = (mps << 16) | 8u;                    /* Max ESIT Payload | AvgLen */
    }

    icc[1] = add_flags;
    /* Copy current Output Slot Context and bump Context Entries to max_dci. */
    xhci_memcpy(sctx, dev_v + DEV_OFF_OUTCTX, xhci_ctx_size);
    sctx[0] = (sctx[0] & ~(0x1Fu << 27)) | (max_dci << 27);

    if (!xhci_cmd(inctx_p, 0u, 0u,
                  (TRB_CONFIG_EP << 10) | ((u32)slot_id << 24), 0)) {
        xhci_disable_slot(slot_id);
        return 0;
    }

    /* 9. Register HID endpoint(s) and arm first Interrupt IN transfer. */
    if (xhci_hid_count >= XHCI_MAX_HIDS) {
        xhci_disable_slot(slot_id);
        return 0;
    }
    int added = 0;
    for (int i = 0; i < found_n; i++) {
        if (xhci_hid_count >= XHCI_MAX_HIDS)
            break;
        struct xhci_hid_ep *h = &xhci_hids[xhci_hid_count++];
        xhci_memzero(h, (u32)sizeof(*h));
        h->active = 1u;
        h->proto = found[i].proto;
        h->slot_id = slot_id;
        h->dci = (u8)((u32)found[i].ep_num * 2u + 1u);
        h->mps = found[i].mps;
        h->report_len = (h->proto == HID_PROTO_KBD) ? 8u
                        : (found[i].mps < 8u ? found[i].mps : 8u);
        u32 boff = (i == 0) ? DEV_OFF_RBUF0 : DEV_OFF_RBUF1;
        h->report_virt = dev_v + boff;
        h->report_phys = dev_p + boff;
        h->ring = intr_rings[i];
        xhci_arm_hid(h);
        added++;

        serial_puts("[xhci] hid ");
        serial_puts(h->proto == HID_PROTO_KBD ? "kbd" : "mouse");
        serial_puts(" port=");
        serial_u32(port);
        serial_puts(" slot=");
        serial_u32(slot_id);
        serial_puts(" dci=");
        serial_u32(h->dci);
        serial_puts("\r\n");
    }
    if (added == 0) {
        xhci_disable_slot(slot_id);
        return 0;
    }
    return 1;
}

static int xhci_probe_controller(const struct pci_dev *dev) {
    int is_io = 0;
    u64 bar0 = pci_read_bar(dev, 0, &is_io);
    if (is_io || bar0 == 0ULL)
        return 0;

    pci_enable_bus_master_mmio(dev);

    volatile u8 *mmio = (volatile u8 *)kernel_mmio_map(bar0, XHCI_MMIO_LEN);
    if (!mmio)
        return 0;

    xhci_mmio = mmio;

    u32 caplength  = xhci_rd8(0x00u);
    u32 hcsparams1 = xhci_rd32(0x04u);
    u32 hcsparams2 = xhci_rd32(0x08u);
    u32 hccparams1 = xhci_rd32(0x10u);
    u32 dboff      = xhci_rd32(0x14u) & ~3u;
    u32 rtsoff     = xhci_rd32(0x18u) & ~0x1Fu;

    if (caplength < 0x20u || caplength >= 0x1000u ||
        dboff > XHCI_MMIO_LEN - (XHCI_MAX_SLOTS + 1u) * 4u ||
        rtsoff > XHCI_MMIO_LEN - 0x40u)
        return 0;

    xhci_op_off    = caplength;
    xhci_db_off    = dboff;
    xhci_rt_off    = rtsoff;
    xhci_ctx_size  = (hccparams1 & (1u << 2)) ? 64u : 32u;
    xhci_max_slots = hcsparams1 & 0xFFu;
    if (xhci_max_slots > XHCI_MAX_SLOTS)
        xhci_max_slots = XHCI_MAX_SLOTS;
    xhci_max_ports = (hcsparams1 >> 24) & 0xFFu;
    if (xhci_max_slots == 0u || xhci_max_ports == 0u)
        return 0;

    /* 1. BIOS -> OS ownership handoff (USBLEGSUP). */
    xhci_bios_handoff(hccparams1);

    /* 2. Stop & Reset Host Controller. */
    u32 cmd = xhci_rd32(xhci_op_off + 0x00u);
    cmd &= ~1u; /* Clear RS */
    xhci_wr32(xhci_op_off + 0x00u, cmd);
    u32 start = kernel_ticks();
    while (!(xhci_rd32(xhci_op_off + 0x04u) & 1u)) { /* Wait HCH == 1 */
        if ((u32)(kernel_ticks() - start) >= 50u)
            return 0;
        __asm__ __volatile__("pause");
    }

    xhci_wr32(xhci_op_off + 0x00u, 2u); /* HCRST = 1 */
    start = kernel_ticks();
    while ((xhci_rd32(xhci_op_off + 0x00u) & 2u) ||
           (xhci_rd32(xhci_op_off + 0x04u) & (1u << 11))) { /* Wait HCRST=0 & CNR=0 */
        if ((u32)(kernel_ticks() - start) >= 100u)
            return 0;
        __asm__ __volatile__("pause");
    }

    /* 3. Allocate DMA pools (once). */
    if (!xhci_core_virt) {
        xhci_core_virt = (u8 *)kernel_dma_alloc_low(6u, &xhci_core_phys);
        if (!xhci_core_virt)
            return 0;
    } else {
        xhci_memzero(xhci_core_virt, 6u * 4096u);
    }
    if (!xhci_devs_virt) {
        xhci_devs_virt = (u8 *)kernel_dma_alloc_low(XHCI_MAX_DEVS * 2u, &xhci_devs_phys);
        if (!xhci_devs_virt)
            return 0;
    } else {
        xhci_memzero(xhci_devs_virt, XHCI_MAX_DEVS * 8192u);
    }

    /* 4. Optional Scratchpad Buffers (required by real Intel/AMD xHCI). */
    u32 max_sp = (((hcsparams2 >> 21) & 0x1Fu) << 5) | ((hcsparams2 >> 27) & 0x1Fu);
    if (max_sp > 128u)
        return 0;
    if (max_sp > 0u) {
        if (max_sp > xhci_sp_cap) {
            if (!kernel_dma_alloc_low(max_sp, &xhci_sp_phys))
                return 0;
            xhci_sp_cap = max_sp;
        }
        volatile u32 *sp_arr = (volatile u32 *)(xhci_core_virt + CORE_OFF_SPARR);
        for (u32 i = 0; i < max_sp; i++) {
            sp_arr[i * 2u]      = xhci_sp_phys + i * 4096u;
            sp_arr[i * 2u + 1u] = 0u;
        }
        volatile u32 *dcbaa = (volatile u32 *)(xhci_core_virt + CORE_OFF_DCBAA);
        dcbaa[0] = xhci_core_phys + CORE_OFF_SPARR;
        dcbaa[1] = 0u;
    }

    /* 5. Program MaxSlotsEn, DCBAAP, Command Ring (CRCR), Event Ring (ERST/ERDP/ERSTBA). */
    xhci_wr32(xhci_op_off + 0x38u, xhci_max_slots); /* CONFIG */
    xhci_wr32(xhci_op_off + 0x14u, 0u);             /* DNCTRL */
    xhci_wr64(xhci_op_off + 0x30u, xhci_core_phys + CORE_OFF_DCBAA, 0u);

    xhci_ring_init(&xhci_cmd_ring,
                   xhci_core_virt + CORE_OFF_CMD,
                   xhci_core_phys + CORE_OFF_CMD);
    xhci_wr64(xhci_op_off + 0x18u, xhci_cmd_ring.phys | 1u, 0u); /* CRCR | RCS=1 */

    xhci_ev_ring = (volatile u32 *)(xhci_core_virt + CORE_OFF_EVT);
    xhci_ev_phys = xhci_core_phys + CORE_OFF_EVT;
    xhci_ev_deq  = 0;
    xhci_ev_ccs  = 1;

    volatile u32 *erst = (volatile u32 *)(xhci_core_virt + CORE_OFF_ERST);
    erst[0] = xhci_ev_phys;
    erst[1] = 0u;
    erst[2] = XHCI_EVENT_TRBS;
    erst[3] = 0u;

    u32 ir0 = xhci_rt_off + 0x20u;
    xhci_wr32(ir0 + 0x00u, 0u);                     /* IMAN: polling (IE=0) */
    xhci_wr32(ir0 + 0x04u, 0u);                     /* IMOD */
    xhci_wr32(ir0 + 0x08u, 1u);                     /* ERSTSZ = 1 segment */
    xhci_wr64(ir0 + 0x18u, xhci_ev_phys, 0u);       /* ERDP */
    xhci_wr64(ir0 + 0x10u, xhci_core_phys + CORE_OFF_ERST, 0u); /* ERSTBA */

    /* 6. Start Host Controller (USBCMD.RS = 1, polling mode). */
    xhci_wr32(xhci_op_off + 0x00u, 1u);
    start = kernel_ticks();
    while (xhci_rd32(xhci_op_off + 0x04u) & 1u) {   /* Wait HCH == 0 */
        if ((u32)(kernel_ticks() - start) >= 50u) {
            xhci_halt_reset();
            return 0;
        }
        __asm__ __volatile__("pause");
    }

    serial_puts("[xhci] ctrl ports=");
    serial_u32(xhci_max_ports);
    serial_puts(" slots=");
    serial_u32(xhci_max_slots);
    serial_puts(" csz=");
    serial_u32(xhci_ctx_size);
    serial_puts("\r\n");

    /* 7. Enumerate all Root Hub ports for HID Boot keyboards & mice. */
    xhci_hid_count = 0;
    u32 dev_idx = 0;
    for (u32 port = 1u; port <= xhci_max_ports && dev_idx < XHCI_MAX_DEVS; port++) {
        if (xhci_enumerate_port(port, dev_idx))
            dev_idx++;
    }

    if (xhci_hid_count > 0u)
        xhci_ready = 1u;
    if (xhci_hid_count > 0u || xhci_msc.present)
        return 1;
    xhci_halt_reset();
    return 0;
}

int xhci_init(void) {
    xhci_ready = 0u;
    xhci_hid_count = 0u;
    xhci_memzero(&xhci_msc, (u32)sizeof(xhci_msc));

    for (int idx = 0; idx < 4; idx++) {
        struct pci_dev dev;
        if (!pci_find_class_nth(0x0Cu, 0x03u, 0x30, idx, &dev))
            break;
        if (xhci_probe_controller(&dev))
            return 1;
    }
    return 0;
}

int xhci_active(void) {
    return xhci_ready != 0u;
}

/* Low-overhead Event Ring poller invoked from 100 Hz PIT IRQ0 (IF=0).
 * When no USB HID event is pending, executes only ONE memory read.
 */
void xhci_poll(void) {
    if (!xhci_ready || xhci_busy)
        return;

    for (int limit = 0; limit < 32; limit++) {
        u32 d0, d1, d2, d3;
        if (!xhci_pop_event(&d0, &d1, &d2, &d3))
            break;

        u32 type = (d3 >> 10) & 0x3Fu;
        if (type != TRB_TRANSFER_EVT)
            continue;

        xhci_dispatch_hid_event(d2, d3);
    }

    u32 now = kernel_ticks();
    for (u32 i = 0; i < xhci_hid_count; i++) {
        struct xhci_hid_ep *h = &xhci_hids[i];
        if (h->active && h->proto == HID_PROTO_KBD && h->rep_usage != 0u) {
            if ((int)(now - h->rep_next_tick) >= 0) {
                h->rep_next_tick = now + 5u; /* 50 ms (~20 chars/sec) */
                if (h->rep_usage < sizeof(hid_to_sc1))
                    xhci_emit_sc1(hid_to_sc1[h->rep_usage], 0);
            }
        }
    }
}
