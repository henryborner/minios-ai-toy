/* =============================================================================
 *  MiniOS 2.0 - 32-bit protected-mode C kernel (graphical shell)
 *  Assembly: boot.asm, entry.asm, interrupts.asm.
 * ============================================================================= */

#include "gui.h"
#include "frame_alloc_search.h"
#include "memmap_normalize.h"

/* pusha frame layout: EDI ESI EBP ESP EBX EDX ECX EAX. */
#define SYS_ARG1(f) (((u32 *)(f))[4]) /* EBX */
#define SYS_ARG2(f) (((u32 *)(f))[6]) /* ECX */
#define SYS_ARG3(f) (((u32 *)(f))[5]) /* EDX */
#define SYS_RET(f)  (((u32 *)(f))[7]) /* EAX */
#include "fdc.h"
#include "pci.h"
#include "xhci.h"
#include "blk.h"
#include "fat32.h"
#include "umpz.h"
#include "e1000.h"
#include "net.h"
#include "sb16.h"
#include "kmutex.h"
#include "vfs.h"

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef unsigned long long u64;

/* Freestanding memory intrinsics required by LLVM/Clang under -Oz for struct copies. */
void *memcpy(void *dst, const void *src, u32 n) {
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    while (n--) *d++ = *s++;
    return dst;
}
void *memmove(void *dst, const void *src, u32 n) {
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else if (d > s) {
        d += n; s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}
void *memset(void *dst, int c, u32 n) {
    u8 *d = (u8 *)dst;
    while (n--) *d++ = (u8)c;
    return dst;
}

char cpu[13];
volatile u32 ticks;
int scr_w = 320;
int scr_h = 200;
u8 vbe_active = 0;
u8 vbe_bpp = 8;
volatile u8 *vbe_lfb = 0;
u32 vbe_pitch = 320;
u32 vbe_phys_base = 0x000A0000u;
volatile int mouse_x = 160;
volatile int mouse_y = 100;
volatile int mouse_buttons = 0;
static u32 irq_save_flags(void);
static void irq_restore_flags(u32 flags);
void serial_u32(u32 v);
int kernel_fdc_lock(void);
void kernel_fdc_unlock(void);
int kernel_ata_lock(void);
void kernel_ata_unlock(void);
static int hd_vol_index(const char *s) {
    if (!s || !s[0] || s[1] != ':')
        return -1;
    char c = s[0];
    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    if (c >= 'D' && c <= (char)('D' + FAT32_MAX_VOLS - 1))
        return (int)(c - 'D');
    return -1;
}
static int is_hd_path(const char *s) {
    return hd_vol_index(s) >= 0;
}
static const char *strip_c_drive(const char *s) {
    if (s && (s[0] == 'C' || s[0] == 'c') && s[1] == ':') {
        s += 2;
        while (*s == '/' || *s == '\\')
            s++;
    }
    return s;
}
static const char *path_basename(const char *s) {
    if (!s)
        return "";
    const char *base = s;
    for (const char *p = s; *p; p++) {
        if (*p == '/' || *p == '\\' || *p == ':')
            base = p + 1;
    }
    return base;
}
static void copy_cstr(const char *src, char *dst, u32 cap) {
    u32 i = 0;
    if (src) {
        while (i + 1 < cap && src[i]) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = 0;
}
#define SIGINT       1u
#define SIGTERM      2u
#define SIGSTOP      4u
#define SIGCONT      8u
#define SIGCHLD      16u
#define SIGKILL      32u
#define SIG_TERM_MASK SIGTERM
int task_stop_pid(u32 pid);
int task_bg_pid(u32 pid);
int task_kill_pid(u32 pid);
static void task_signal_console(int cid, u8 sig);
static int console_kill_fg_child(int cid);
static int pipe_block_op(int id, int write, u8 *buf, u32 len);
static int pipe_read(int id, u8 *buf, u32 max);
static void wake_fdc_tasks(void);
static void sched_yield(void);
static int next_ready(void);
static int sched_block_current(void);
static volatile u8 scheduler_active;
u32 heap_used;

static u8 heap[64 * 1024];

void *kernel_alloc_pages_zero(u32 pages);
void kernel_free_pages_ptr(void *p, u32 pages);
#define KBD_BUF_SIZE 4096u
#define KBD_BUF_MASK 4095u
static volatile u16 (*kbd_buf)[KBD_BUF_SIZE];
static volatile u16 *kbd_head, *kbd_tail;
static int kbd_console_count;

int kernel_kbd_resize(int n) {
    if (n <= kbd_console_count)
        return 1;
    u32 buf_pages = ((u32)n * KBD_BUF_SIZE * (u32)sizeof(u16) + 4095u) / 4096u;
    u32 vec_pages = ((u32)n * (u32)sizeof(u16) + 4095u) / 4096u;
    volatile u16 (*nb)[KBD_BUF_SIZE] = (volatile u16 (*)[KBD_BUF_SIZE])kernel_alloc_pages_zero(buf_pages);
    volatile u16 *nh = (volatile u16 *)kernel_alloc_pages_zero(vec_pages);
    volatile u16 *nt = (volatile u16 *)kernel_alloc_pages_zero(vec_pages);
    if (!nb || !nh || !nt) {
        if (nb) kernel_free_pages_ptr((void *)nb, buf_pages);
        if (nh) kernel_free_pages_ptr((void *)nh, vec_pages);
        if (nt) kernel_free_pages_ptr((void *)nt, vec_pages);
        return 0;
    }
    u32 flags;
    __asm__ __volatile__("pushf; pop %0; cli" : "=r"(flags));
    int old = kbd_console_count;
    volatile u16 (*ob)[KBD_BUF_SIZE] = kbd_buf;
    volatile u16 *oh = kbd_head;
    volatile u16 *ot = kbd_tail;
    for (int i = 0; i < n; i++) {
        nh[i] = nt[i] = 0;
        for (u32 j = 0; j < KBD_BUF_SIZE; j++)
            nb[i][j] = 0;
    }
    if (ob) {
        for (int i = 0; i < old; i++) {
            nh[i] = oh[i];
            nt[i] = ot[i];
            for (u32 j = 0; j < KBD_BUF_SIZE; j++)
                nb[i][j] = ob[i][j];
        }
    }
    kbd_buf = nb;
    kbd_head = nh;
    kbd_tail = nt;
    kbd_console_count = n;
    if (ob) {
        u32 old_vec_pages = ((u32)old * (u32)sizeof(u16) + 4095u) / 4096u;
        kernel_free_pages_ptr((void *)ob, ((u32)old * KBD_BUF_SIZE * (u32)sizeof(u16) + 4095u) / 4096u);
        kernel_free_pages_ptr((void *)oh, old_vec_pages);
        kernel_free_pages_ptr((void *)ot, old_vec_pages);
    }
    irq_restore_flags(flags);
    return 1;
}
static volatile u8 gui_special_q[16];
static volatile u8 gui_special_head;
static volatile u8 gui_special_tail;

static void gui_special_push(u8 code) {
    u8 next = (u8)((gui_special_head + 1u) & 15u);
    if (next != gui_special_tail) {
        gui_special_q[gui_special_head] = code;
        gui_special_head = next;
    }
}

static int gui_special_pop(u8 *out) {
    u32 flags = irq_save_flags();
    if (gui_special_tail == gui_special_head) {
        irq_restore_flags(flags);
        return 0;
    }
    *out = gui_special_q[gui_special_tail];
    gui_special_tail = (u8)((gui_special_tail + 1u) & 15u);
    irq_restore_flags(flags);
    return 1;
}
static int current_console_id(void);
static int console_has_live_task(int cid);
static void sched_yield(void);
static void module_wait_key(int cid);
static u8 shift_down, shift_left_down, shift_right_down;
static u8 ctrl_down, ctrl_left_down, ctrl_right_down;
static u8 alt_down, alt_left_down, alt_right_down;
static u8 numlock_on = 1, capslock_on, scrolllock_on;
static u8 extended, pause_seq;
static volatile u8 ctrl_seen;
static u8 key_debug;
static volatile u8 kbd_led_state = 2, kbd_led_dirty = 1;

static volatile u8 mouse_cycle;
static volatile u8 mouse_packet[4];
static volatile u8 mouse_packet_size = 3;

struct k_mouse_ev { int x, y, dx, dy; u8 buttons; };
static volatile struct k_mouse_ev mouse_q[16];
static volatile u8 mouse_qhead;
static volatile u8 mouse_qtail;

static volatile u8 kill_fg_q[8];
static volatile u8 kill_fg_head;
static volatile u8 kill_fg_tail;
static volatile int mouse_wheel_accum;

static int mouse_delta_add(int a, int b) {
    int s = a + b;
    if (s > 32767) s = 32767;
    if (s < -32768) s = -32768;
    return s;
}

static void mouse_q_push(int x, int y, int dx, int dy, u8 buttons) {
    if (mouse_qhead != mouse_qtail) {
        u8 prev = (u8)((mouse_qhead - 1u) & 15u);
        if (mouse_q[prev].buttons == buttons) {
            mouse_q[prev].x = x;
            mouse_q[prev].y = y;
            mouse_q[prev].dx = mouse_delta_add(mouse_q[prev].dx, dx);
            mouse_q[prev].dy = mouse_delta_add(mouse_q[prev].dy, dy);
            return;
        }
    }
    u8 next = (u8)((mouse_qhead + 1u) & 15u);
    if (next != mouse_qtail) {
        mouse_q[mouse_qhead].x = x;
        mouse_q[mouse_qhead].y = y;
        mouse_q[mouse_qhead].dx = dx;
        mouse_q[mouse_qhead].dy = dy;
        mouse_q[mouse_qhead].buttons = buttons;
        mouse_qhead = next;
    } else if (mouse_qhead != mouse_qtail) {
        /* Queue full on a button transition: preserve the latest button state
         * in the newest slot so button releases are never lost.  Relative
         * motion accumulated since the last poll is folded in as well. */
        u8 prev = (u8)((mouse_qhead - 1u) & 15u);
        mouse_q[prev].x = x;
        mouse_q[prev].y = y;
        mouse_q[prev].dx = mouse_delta_add(mouse_q[prev].dx, dx);
        mouse_q[prev].dy = mouse_delta_add(mouse_q[prev].dy, dy);
        mouse_q[prev].buttons = buttons;
    }
}

static int mouse_wheel_pop(void) {
    u32 flags = irq_save_flags();
    int dz = mouse_wheel_accum;
    mouse_wheel_accum = 0;
    irq_restore_flags(flags);
    return dz;
}

static int mouse_q_pop(int *x, int *y, int *dx, int *dy, int *buttons) {
    u32 flags = irq_save_flags();
    if (mouse_qtail == mouse_qhead) {
        irq_restore_flags(flags);
        return 0;
    }
    *x = mouse_q[mouse_qtail].x;
    *y = mouse_q[mouse_qtail].y;
    *dx = mouse_q[mouse_qtail].dx;
    *dy = mouse_q[mouse_qtail].dy;
    *buttons = (int)mouse_q[mouse_qtail].buttons;
    mouse_qtail = (u8)((mouse_qtail + 1u) & 15u);
    irq_restore_flags(flags);
    return 1;
}

/* -----------------------------------------------------------------------------
 * I/O
 * ----------------------------------------------------------------------------- */
static inline u8 inb(u16 port) {
    u8 v;
    __asm__ __volatile__("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void outb(u16 port, u8 v) {
    __asm__ __volatile__("outb %0, %1" : : "a"(v), "Nd"(port));
}

static inline void io_wait(void) {
    outb(0x80, 0);
}

static inline void wrmsr(u32 msr, u32 lo, u32 hi) {
    __asm__ __volatile__("wrmsr" : : "c"(msr), "a"(lo), "d"(hi));
}

static inline void rdmsr(u32 msr, u32 *lo, u32 *hi) {
    __asm__ __volatile__("rdmsr" : "=a"(*lo), "=d"(*hi) : "c"(msr));
}

static int cpu_has_mtrr(void) {
    u32 a = 1, b, c, d;
    __asm__ __volatile__("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    return (d & (1u << 12)) != 0;
}

static u32 cpu_max_phys_mask_hi(void) {
    u32 a = 0x80000000u, b, c, d;
    __asm__ __volatile__("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    u32 bits = 36u;
    if (a >= 0x80000008u) {
        a = 0x80000008u;
        __asm__ __volatile__("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
        u32 pa = a & 0xFFu;
        if (pa >= 32u && pa <= 52u)
            bits = pa;
    }
    if (bits <= 32u)
        return 0u;
    return (1u << (bits - 32u)) - 1u;
}

/* Mark a 4 MiB-aligned physical span as write-combining if the CPU exposes
   a free variable MTRR and WC support. */
static int mtrr_wc_4m(u32 phys) {
    if (!cpu_has_mtrr())
        return 0;
    u32 cap_lo, cap_hi;
    rdmsr(0xFE, &cap_lo, &cap_hi);
    if (!(cap_lo & (1u << 10)))
        return 0;
    int count = (int)(cap_lo & 0xFF);
    if (count > 8)
        count = 8;
    u32 base_aligned = phys & 0xFFC00000u;
    u32 mask_hi_val = cpu_max_phys_mask_hi();
    int free_idx = -1;
    for (int i = 0; i < count; i++) {
        u32 base_lo, base_hi, mask_lo, mask_hi;
        rdmsr(0x200u + (u32)i * 2u, &base_lo, &base_hi);
        rdmsr(0x201u + (u32)i * 2u, &mask_lo, &mask_hi);
        if (mask_lo & 0x800u) {
            if ((base_lo & 0xFFC00000u) == base_aligned && base_hi == 0u &&
                (base_lo & 0xFFu) == 1u)
                return 1;
            continue;
        }
        if (free_idx < 0)
            free_idx = i;
    }
    if (free_idx < 0)
        return 0;
    /* Type 1 = Write-Combining (WC); type 6 is Write-Back. */
    wrmsr(0x200u + (u32)free_idx * 2u, base_aligned | 1u, 0u);
    wrmsr(0x201u + (u32)free_idx * 2u, 0xFFC00800u, mask_hi_val);
    u32 def_lo, def_hi;
    rdmsr(0x2FF, &def_lo, &def_hi);
    wrmsr(0x2FF, def_lo | 0x800u, def_hi);
    return 1;
}

/* COM1, 115200 8N1. */
#define COM1 0x3F8
static u8 serial_ready;

static void serial_init(void) {
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x01);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xC7);
    outb(COM1 + 4, 0x0B);
    serial_ready = 1;
}

#define KLOG_SIZE 16384u
#define KLOG_MASK (KLOG_SIZE - 1u)
static char klog_buf[KLOG_SIZE];
static u32 klog_head;

static void klog_putc(char ch) {
    if (ch == '\r')
        return;
    klog_buf[klog_head & KLOG_MASK] = ch;
    klog_head++;
}

static void serial_putc_raw(char ch) {
    if (!serial_ready)
        return;
    while (!(inb(COM1 + 5) & 0x20)) {}
    outb(COM1, (u8)ch);
}

static void serial_putc(char ch) {
    klog_putc(ch);
    serial_putc_raw(ch);
}

void serial_puts(const char *s) {
    while (*s)
        serial_putc(*s++);
}

static int serial_getc(void) {
    if (!serial_ready)
        return -1;
    while (!(inb(COM1 + 5) & 0x01)) {
        __asm__ __volatile__("sti");
        __asm__ __volatile__("hlt");
    }
    return (int)inb(COM1);
}

static inline void interrupts_on(void) {
    __asm__ __volatile__("sti");
}

void machine_halt(void) {
    for (;;)
        __asm__ __volatile__("cli; hlt");
}

static inline void outw(u16 port, u16 val) {
    __asm__ __volatile__("outw %0, %1" : : "a"(val), "Nd"(port));
}

void machine_reboot(void) {
    outb(0x64, 0xFE);
    machine_halt();
}

void machine_shutdown(void) {
    __asm__ __volatile__("cli");
    /* ACPI S5 power-off: QEMU (PIIX4), Bochs/legacy QEMU, VirtualBox. */
    outw(0x604, 0x2000);
    outw(0xB004, 0x2000);
    outw(0x4004, 0x3400);
    machine_halt();
}

static u8 rtc_cmos_read(u8 reg) {
    outb(0x70, (u8)(0x80u | reg));
    return inb(0x71);
}

static u8 rtc_bcd_to_bin(u8 v) {
    return (u8)(((v >> 4) * 10u) + (v & 0x0Fu));
}

void kernel_rtc_read(struct kernel_rtc *out) {
    if (!out)
        return;
    u8 sec = 0, min = 0, hour = 0, day = 1, mon = 1, yr = 0, cent = 20, regb = 0;
    for (int retry = 0; retry < 8; retry++) {
        for (int wait = 0; wait < 10000; wait++) {
            if (!(rtc_cmos_read(0x0Au) & 0x80u))
                break;
        }
        u8 s1 = rtc_cmos_read(0x00u);
        u8 m1 = rtc_cmos_read(0x02u);
        u8 h1 = rtc_cmos_read(0x04u);
        u8 d1 = rtc_cmos_read(0x07u);
        u8 mo1 = rtc_cmos_read(0x08u);
        u8 y1 = rtc_cmos_read(0x09u);
        u8 c1 = rtc_cmos_read(0x32u);
        u8 b1 = rtc_cmos_read(0x0Bu);

        for (int wait = 0; wait < 10000; wait++) {
            if (!(rtc_cmos_read(0x0Au) & 0x80u))
                break;
        }
        sec = rtc_cmos_read(0x00u);
        min = rtc_cmos_read(0x02u);
        hour = rtc_cmos_read(0x04u);
        day = rtc_cmos_read(0x07u);
        mon = rtc_cmos_read(0x08u);
        yr = rtc_cmos_read(0x09u);
        cent = rtc_cmos_read(0x32u);
        regb = rtc_cmos_read(0x0Bu);
        if (sec == s1 && min == m1 && hour == h1 && day == d1 &&
            mon == mo1 && yr == y1 && cent == c1 && regb == b1)
            break;
    }
    u8 pm = (u8)(hour & 0x80u);
    hour &= 0x7Fu;
    if (!(regb & 0x04u)) {
        sec = rtc_bcd_to_bin(sec);
        min = rtc_bcd_to_bin(min);
        hour = rtc_bcd_to_bin(hour);
        day = rtc_bcd_to_bin(day);
        mon = rtc_bcd_to_bin(mon);
        yr = rtc_bcd_to_bin(yr);
        cent = rtc_bcd_to_bin(cent);
    }
    if (!(regb & 0x02u)) {
        if (pm && hour < 12u)
            hour = (u8)(hour + 12u);
        else if (!pm && hour == 12u)
            hour = 0u;
    }
    if (cent < 19u || cent > 99u)
        cent = 20u;
    if (yr > 99u)
        yr = (u8)(yr % 100u);
    if (mon < 1u) mon = 1u;
    if (mon > 12u) mon = 12u;
    if (day < 1u) day = 1u;
    if (day > 31u) day = 31u;
    if (hour > 23u) hour = 23u;
    if (min > 59u) min = 59u;
    if (sec > 59u) sec = 59u;

    u16 full_year = (u16)((u16)cent * 100u + (u16)yr);
    static const u8 t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    int y = (int)full_year - (mon < 3u ? 1 : 0);
    out->year = full_year;
    out->month = mon;
    out->day = day;
    out->hour = hour;
    out->minute = min;
    out->second = sec;
    out->wday = (u8)((y + y / 4 - y / 100 + y / 400 + t[mon - 1] + day) % 7);
    out->_pad = 0;
}

void *kmalloc(u32 size) {
    size = (size + 3) & ~3u;
    if (heap_used + size > sizeof(heap))
        return 0;
    void *p = &heap[heap_used];
    heap_used += size;
    return p;
}

/* -----------------------------------------------------------------------------
 * KBC helpers
 * ----------------------------------------------------------------------------- */
static int kbc_wait_input(void) {
    for (int i = 0; i < 100000; i++) {
        u8 st = inb(0x64);
        if (st == 0xFF)
            return 0;
        if (!(st & 2))
            return 1;
    }
    return 0;
}

static int kbc_wait_output(void) {
    for (int i = 0; i < 100000; i++) {
        u8 st = inb(0x64);
        if (st == 0xFF)
            return 0;
        if (st & 1)
            return 1;
    }
    return 0;
}

static void kbc_cmd(u8 cmd) {
    if (kbc_wait_input())
        outb(0x64, cmd);
}

static void kbc_data(u8 data) {
    if (kbc_wait_input())
        outb(0x60, data);
}

static int kbc_read(void) {
    if (!kbc_wait_output())
        return -1;
    return inb(0x60);
}

static void kbc_flush(void) {
    for (int i = 0; i < 64; i++) {
        if (!(inb(0x64) & 1))
            break;
        (void)inb(0x60);
    }
}

static void mouse_send(u8 b) {
    kbc_cmd(0xD4);
    kbc_data(b);
}

static void mouse_init(void) {
    if (inb(0x64) == 0xFF) {
        serial_puts("[mouse] no 8042\r\n");
        return;
    }
    kbc_flush();
    kbc_cmd(0xA8);          /* enable auxiliary device */

    kbc_cmd(0x20);          /* read controller config */
    int cfg = kbc_read();
    if (cfg >= 0) {
        u8 c = (u8)cfg;
        c |= 0x43;          /* IRQ1 + IRQ12 + Set1 translation on (UEFI-safe) */
        c &= (u8)~0x30;     /* keyboard & aux clocks on */
        kbc_cmd(0x60);
        kbc_data(c);
    }

    mouse_send(0xF6);       /* set defaults before wheel probing */
    (void)kbc_read();

    /* IntelliMouse magic sample-rate sequence, then read Device ID. */
    const u8 rates[3] = { 200, 100, 80 };
    for (int i = 0; i < 3; i++) {
        mouse_send(0xF3);
        (void)kbc_read();
        mouse_send(rates[i]);
        (void)kbc_read();
    }
    mouse_send(0xF2);
    (void)kbc_read();
    int id = kbc_read();
    if (id == 3)
        mouse_packet_size = 4;
    else
        mouse_packet_size = 3;
    serial_puts("[mouse] id=");
    serial_putc(id >= 0 && id <= 9 ? (char)('0' + id) : '?');
    serial_puts(" packet=");
    serial_putc((char)('0' + mouse_packet_size));
    serial_puts("\r\n");

    /* Restore high 200 Hz reporting rate (IntelliMouse probe leaves it at 80 Hz). */
    mouse_send(0xF3);
    (void)kbc_read();
    mouse_send(200);
    (void)kbc_read();

    mouse_send(0xF4);       /* enable data reporting */
    (void)kbc_read();
    mouse_cycle = 0;
    kbc_flush();
}

/* -----------------------------------------------------------------------------
 * Keyboard
 * ----------------------------------------------------------------------------- */
static const char keymap[128] = {
    [0x01] = 27, [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4',
    [0x06] = '5', [0x07] = '6', [0x08] = '7', [0x09] = '8', [0x0A] = '9',
    [0x0B] = '0', [0x0C] = '-', [0x0D] = '=', [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r', [0x14] = 't',
    [0x15] = 'y', [0x16] = 'u', [0x17] = 'i', [0x18] = 'o', [0x19] = 'p',
    [0x1A] = '[', [0x1B] = ']', [0x1C] = '\n',
    [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f', [0x22] = 'g',
    [0x23] = 'h', [0x24] = 'j', [0x25] = 'k', [0x26] = 'l', [0x27] = ';',
    [0x28] = '\'', [0x29] = '`', [0x2B] = '\\',
    [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v', [0x30] = 'b',
    [0x31] = 'n', [0x32] = 'm', [0x33] = ',', [0x34] = '.', [0x35] = '/',
    [0x39] = ' ', [0x56] = '\\'
};

static char shift_char(char ch);

enum { KBD_US, KBD_UK, KBD_DVORAK, KBD_COLEMAK };
static u8 kbd_layout = KBD_US;

static const char *kbd_layout_name(void) {
    if (kbd_layout == KBD_UK) return "uk";
    if (kbd_layout == KBD_DVORAK) return "dvorak";
    if (kbd_layout == KBD_COLEMAK) return "colemak";
    return "us";
}

int kernel_keymap_set(const char *name) {
    const char *want = name;
    if (want[0] == 'u' && want[1] == 's' && want[2] == 0)
        kbd_layout = KBD_US;
    else if (want[0] == 'u' && want[1] == 'k' && want[2] == 0)
        kbd_layout = KBD_UK;
    else if (want[0] == 'd' && want[1] == 'v' && want[2] == 'o' &&
             want[3] == 'r' && want[4] == 'a' && want[5] == 'k' &&
             want[6] == 0)
        kbd_layout = KBD_DVORAK;
    else if (want[0] == 'c' && want[1] == 'o' && want[2] == 'l' &&
             want[3] == 'e' && want[4] == 'm' && want[5] == 'a' &&
             want[6] == 'k' && want[7] == 0)
        kbd_layout = KBD_COLEMAK;
    else
        return 0;
    if (key_debug)
        serial_puts("KEYMAP set\r\n");
    return 1;
}

const char *kernel_keymap_name(void) {
    return kbd_layout_name();
}

static char kbd_base_char(u8 sc) {
    if (kbd_layout == KBD_DVORAK) {
        switch (sc) {
            case 0x10: return '\''; case 0x11: return ','; case 0x12: return '.';
            case 0x13: return 'p'; case 0x14: return 'y'; case 0x15: return 'f';
            case 0x16: return 'g'; case 0x17: return 'c'; case 0x18: return 'r';
            case 0x19: return 'l'; case 0x1A: return '/'; case 0x1B: return '=';
            case 0x1E: return 'a'; case 0x1F: return 'o'; case 0x20: return 'e';
            case 0x21: return 'u'; case 0x22: return 'i'; case 0x23: return 'd';
            case 0x24: return 'h'; case 0x25: return 't'; case 0x26: return 'n';
            case 0x27: return 's'; case 0x28: return '-';
            case 0x2C: return ';'; case 0x2D: return 'q'; case 0x2E: return 'j';
            case 0x2F: return 'k'; case 0x30: return 'x'; case 0x31: return 'b';
            case 0x32: return 'm'; case 0x33: return 'w'; case 0x34: return 'v';
            case 0x35: return 'z';
            default: break;
        }
    } else if (kbd_layout == KBD_COLEMAK) {
        switch (sc) {
            case 0x10: return 'q'; case 0x11: return 'w'; case 0x12: return 'f';
            case 0x13: return 'p'; case 0x14: return 'g'; case 0x15: return 'j';
            case 0x16: return 'l'; case 0x17: return 'u'; case 0x18: return 'y';
            case 0x19: return ';'; case 0x1A: return '['; case 0x1B: return ']';
            case 0x1E: return 'a'; case 0x1F: return 'r'; case 0x20: return 's';
            case 0x21: return 't'; case 0x22: return 'd'; case 0x23: return 'h';
            case 0x24: return 'n'; case 0x25: return 'e'; case 0x26: return 'i';
            case 0x27: return 'o'; case 0x28: return '\'';
            case 0x2C: return 'z'; case 0x2D: return 'x'; case 0x2E: return 'c';
            case 0x2F: return 'v'; case 0x30: return 'b'; case 0x31: return 'k';
            case 0x32: return 'm'; case 0x33: return ','; case 0x34: return '.';
            case 0x35: return '/';
            default: break;
        }
    } else if (kbd_layout == KBD_UK) {
        switch (sc) {
            case 0x03: return '2'; case 0x04: return '3';
            case 0x1A: return '['; case 0x1B: return ']';
            case 0x27: return ';'; case 0x28: return '\'';
            case 0x29: return '`'; case 0x2B: return '#';
            case 0x56: return '\\';
            default: break;
        }
    }
    return keymap[sc];
}

static char kbd_shift_char(u8 sc) {
    char base = kbd_base_char(sc);
    if (base >= 'a' && base <= 'z')
        return (char)(base - 32);
    if (kbd_layout == KBD_UK) {
        switch (sc) {
            case 0x03: return '"';
            case 0x04: return '#'; /* ASCII fallback for UK pound */
            case 0x29: return '~'; /* ASCII fallback for UK not-sign */
            case 0x28: return '@';
            case 0x1A: return '{';
            case 0x1B: return '}';
            case 0x27: return ':';
            case 0x2B: return '~';
            case 0x56: return '|';
            default: break;
        }
    }
    return shift_char(base);
}

static void wake_kbd_tasks(int c);

static void key_debug_byte(const char *tag, u8 v) {
    const char *h = "0123456789ABCDEF";
    serial_puts(tag);
    serial_putc(h[v >> 4]);
    serial_putc(h[v & 15]);
    serial_puts("\r\n");
}

int kernel_key_debug_toggle(void) {
    key_debug = !key_debug;
    serial_puts(key_debug ? "KEYDEBUG on\r\n" : "KEYDEBUG off\r\n");
    return key_debug;
}

static void keyboard_led_sync(void) {
    kbd_led_state = (u8)((scrolllock_on ? 1u : 0u) |
                         (numlock_on ? 2u : 0u) |
                         (capslock_on ? 4u : 0u));
    kbd_led_dirty = 1;
    if (key_debug)
        key_debug_byte("KBD LED=", kbd_led_state);
}

void kernel_keyboard_led_poll(void) {
    if (!kbd_led_dirty)
        return;
    u32 flags;
    __asm__ __volatile__("pushf; pop %0; cli" : "=r"(flags));
    u8 state = kbd_led_state;
    kbd_led_dirty = 0;
    /* 0xED (Set LEDs) is a PS/2 keyboard command sent to data port 0x60,
     * not an 8042 controller command on port 0x64. */
    kbc_data(0xED);
    for (int i = 0; i < 4000; i++) {
        u8 st = inb(0x64);
        if ((st & 0x21u) == 0x01u) {
            (void)inb(0x60);
            break;
        }
    }
    kbc_data(state);
    for (int i = 0; i < 4000; i++) {
        u8 st = inb(0x64);
        if ((st & 0x21u) == 0x01u) {
            (void)inb(0x60);
            break;
        }
    }
    __asm__ __volatile__("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
}

void kernel_kbd_inject(int cid, const char *s) {
    if (!s || cid < 0 || cid >= kbd_console_count)
        return;
    u32 flags = irq_save_flags();
    while (*s) {
        u16 next = (u16)((kbd_head[cid] + 1u) & KBD_BUF_MASK);
        if (next == kbd_tail[cid])
            break;
        kbd_buf[cid][kbd_head[cid]] = (u16)(u8)*s++;
        kbd_head[cid] = next;
    }
    wake_kbd_tasks(cid);
    irq_restore_flags(flags);
}

static int console_has_killable_fg_child(int cid);

#define KEY_SHIFT   0xF0
#define KEY_CTRL    0xF1
#define KEY_ALT     0xF2

/* Key-up entries share the per-console queue with key-down entries.  Bit 15
 * marks a release; bits 8..14 still carry the modifier mask. */
#define KBD_EV_RELEASE 0x8000u
#define KBD_EV_KEY(e)     ((u8)((e) & 0xFFu))
#define KBD_EV_MODS(e)    ((u8)(((e) >> 8) & 0x7Fu))
#define KBD_EV_IS_UP(e)   (((e) & KBD_EV_RELEASE) != 0u)

static u8 key_down_val[256];
static u16 kbd_make_sc = 0xFFFF;

static void kbd_push_entry(u8 ch, u8 mods, int release) {
    int c = gui_focused_console();
    if (c < 0 || c >= kbd_console_count)
        c = 0;
    u16 next = (u16)((kbd_head[c] + 1u) & KBD_BUF_MASK);
    if (next != kbd_tail[c]) {
        kbd_buf[c][kbd_head[c]] = (u16)ch | ((u16)mods << 8) |
                                  (release ? KBD_EV_RELEASE : 0u);
        kbd_head[c] = next;
    }
    wake_kbd_tasks(c);
    gui_console_on_input(c);
}

static void kbd_push(u8 ch) {
    if (key_debug)
        key_debug_byte("KBD CH=", ch);
    if (kbd_make_sc != 0xFFFF)
        key_down_val[kbd_make_sc] = ch;
    int c = gui_focused_console();
    if (c < 0 || c >= kbd_console_count)
        c = 0;
    if (ch == 28 && console_has_killable_fg_child(c)) {
        /* Defer actual task_kill_pid() out of IRQ1 to Task 0 so PIC EOI,
         * FAT32 flush locks, PMM, and GUI redraws never run inside an ISR. */
        u8 next = (u8)((kill_fg_head + 1u) & 7u);
        if (next != kill_fg_tail) {
            kill_fg_q[kill_fg_head] = (u8)c;
            kill_fg_head = next;
        }
        return;
    }
    if (ch == 3)
        task_signal_console(c, SIGINT);
    u8 mods = (u8)((shift_down ? 1u : 0u) | (ctrl_down ? 2u : 0u) | (alt_down ? 4u : 0u));
    kbd_push_entry(ch, mods, 0);
}

/* Key-up is only interesting to a canvas that owns keyboard capture.  It must
 * not run the Ctrl-C / Ctrl-Break side effects that kbd_push performs. */
static void kbd_push_release(u8 ch) {
    if (key_debug)
        key_debug_byte("KBD UP=", ch);
    u8 mods = (u8)((shift_down ? 1u : 0u) | (ctrl_down ? 2u : 0u) | (alt_down ? 4u : 0u));
    kbd_push_entry(ch, mods, 1);
}

static int kbd_has_press(int cid) {
    if (cid < 0 || cid >= kbd_console_count)
        return 0;
    u16 t = kbd_tail[cid];
    while (t != kbd_head[cid]) {
        if (!KBD_EV_IS_UP(kbd_buf[cid][t]))
            return 1;
        t = (u16)((t + 1u) & KBD_BUF_MASK);
    }
    return 0;
}

#define KEY_UP      0xF7
#define KEY_DOWN    0xF8
#define KEY_LEFT    0xF9
#define KEY_RIGHT   0xFA
#define KEY_HOME    0xFB
#define KEY_END     0xFC
#define KEY_DEL     0xFD
#define KEY_PGUP    0xFE
#define KEY_PGDN    0xFF
#define KEY_INSERT  0xF6
#define KEY_PAUSE   0xF4
#define KEY_PRINT   0xF5
#define KEY_F1  0xE1
#define KEY_F2  0xE2
#define KEY_F3  0xE3
#define KEY_F4  0xE4
#define KEY_F5  0xE5
#define KEY_F6  0xE6
#define KEY_F7  0xE7
#define KEY_F8  0xE8
#define KEY_F9  0xE9
#define KEY_F10 0xEA
#define KEY_F11 0xEB
#define KEY_F12 0xEC

static char shift_char(char ch) {
    switch (ch) {
        case '1': return '!'; case '2': return '@'; case '3': return '#';
        case '4': return '$'; case '5': return '%'; case '6': return '^';
        case '7': return '&'; case '8': return '*'; case '9': return '(';
        case '0': return ')'; case '-': return '_'; case '=': return '+';
        case '[': return '{'; case ']': return '}'; case '\\': return '|';
        case ';': return ':'; case '\'': return '"'; case '`': return '~';
        case ',': return '<'; case '.': return '>'; case '/': return '?';
        default:
            if (ch >= 'a' && ch <= 'z')
                return (char)(ch - 32);
            return ch;
    }
}

static const u8 k_fspec[10] = { 1, 2, 3, 4, 5, 6, 9, 10, 11, 12 };

static void keyboard_scancode(u8 sc) {
    if (key_debug)
        key_debug_byte("KBD SC=", sc);
    int canvas_kbd = gui_canvas_keyboard();
    kbd_make_sc = 0xFFFF;
    if (pause_seq) {
        if (sc == 0xC5) {
            pause_seq = 0;
            kbd_push(KEY_PAUSE);
        }
        return;
    }
    if (sc == 0xE1) {
        pause_seq = 1;
        return;
    }
    if (sc == 0xE0) {
        extended = 1;
        return;
    }
    if (extended) {
        extended = 0;
        if (sc == 0x1D) {
            ctrl_right_down = 1;
            ctrl_down = 1;
            ctrl_seen = 1;
            kbd_make_sc = canvas_kbd ? (u16)(0x80u | 0x1Du) : 0xFFFF;
            if (canvas_kbd)
                kbd_push(KEY_CTRL);
            return;
        }
        if (sc == 0x9D) {
            ctrl_right_down = 0;
            ctrl_down = ctrl_left_down || ctrl_right_down;
            ctrl_seen = 1;
            if (!ctrl_down) {
                u8 kv = key_down_val[0x80u | 0x1Du];
                key_down_val[0x80u | 0x1Du] = 0;
                if (kv)
                    kbd_push_release(kv);
            }
            return;
        }
        if (sc == 0x38) {
            alt_right_down = 1;
            alt_down = 1;
            kbd_make_sc = canvas_kbd ? (u16)(0x80u | 0x38u) : 0xFFFF;
            if (canvas_kbd)
                kbd_push(KEY_ALT);
            return;
        }
        if (sc == 0xB8) {
            alt_right_down = 0;
            alt_down = alt_left_down || alt_right_down;
            if (!alt_down) {
                u8 kv = key_down_val[0x80u | 0x38u];
                key_down_val[0x80u | 0x38u] = 0;
                if (kv)
                    kbd_push_release(kv);
            }
            return;
        }
        if (sc & 0x80) {
            u8 make = (u8)(0x80u | (sc & 0x7F));
            u8 kv = key_down_val[make];
            key_down_val[make] = 0;
            if (kv)
                kbd_push_release(kv);
            return;
        }
        kbd_make_sc = canvas_kbd ? (u16)(0x80u | sc) : 0xFFFF;
        if (sc == 0x1C)
            kbd_push('\n');
        else if (sc == 0x35)
            kbd_push('/');
        else if (sc == 0x37)
            kbd_push(KEY_PRINT);
        else if (sc == 0x48) kbd_push(KEY_UP);
        else if (sc == 0x50) kbd_push(KEY_DOWN);
        else if (sc == 0x4B) kbd_push(KEY_LEFT);
        else if (sc == 0x4D) kbd_push(KEY_RIGHT);
        else if (sc == 0x47) kbd_push(KEY_HOME);
        else if (sc == 0x4F) kbd_push(KEY_END);
        else if (sc == 0x53) kbd_push(KEY_DEL);
        else if (sc == 0x49) {
            if (!gui_canvas_keyboard() && shift_down) { gui_special_push(15); return; }
            kbd_push(KEY_PGUP);
        } else if (sc == 0x51) {
            if (!gui_canvas_keyboard() && shift_down) { gui_special_push(16); return; }
            kbd_push(KEY_PGDN);
        } else if (sc == 0x52) kbd_push(KEY_INSERT);
        return;
    }
    if (sc & 0x80) {
        u8 make = sc & 0x7F;
        int held = 0;
        if (make == 0x2A) {
            shift_left_down = 0;
            shift_down = shift_left_down || shift_right_down;
            held = shift_down;
        } else if (make == 0x36) {
            shift_right_down = 0;
            shift_down = shift_left_down || shift_right_down;
            held = shift_down;
        } else if (make == 0x38) {
            alt_left_down = 0;
            alt_down = alt_left_down || alt_right_down;
            held = alt_down;
        } else if (make == 0x1D) {
            ctrl_left_down = 0;
            ctrl_down = ctrl_left_down || ctrl_right_down;
            ctrl_seen = 1;
            held = ctrl_down;
        }
        if (!held) {
            u8 kv = key_down_val[make];
            key_down_val[make] = 0;
            if (kv)
                kbd_push_release(kv);
        }
        return;
    }
    kbd_make_sc = canvas_kbd ? sc : 0xFFFF;
    if (sc == 0x38) {
        alt_left_down = 1;
        alt_down = 1;
        if (canvas_kbd)
            kbd_push(KEY_ALT);
        return;
    }
    if (ctrl_down && alt_down && sc >= 0x02 && sc <= 0x05) {
        kbd_layout = (u8)(sc - 0x02);
        if (key_debug)
            serial_puts("KEYMAP set\r\n");
        return;
    }
    if (sc == 0x3A) {
        capslock_on = !capslock_on;
        keyboard_led_sync();
        return;
    }
    if (sc == 0x46) {
        scrolllock_on = !scrolllock_on;
        keyboard_led_sync();
        return;
    }
    if (sc == 0x0F && alt_down) {
        gui_special_push(shift_down ? 8 : 7);
        return;
    }
    if (sc == 0x2A) {
        shift_left_down = 1;
        shift_down = 1;
        if (canvas_kbd)
            kbd_push(KEY_SHIFT);
        return;
    }
    if (sc == 0x36) {
        shift_right_down = 1;
        shift_down = 1;
        if (canvas_kbd)
            kbd_push(KEY_SHIFT);
        return;
    }
    if (sc == 0x45) {
        numlock_on = !numlock_on;
        keyboard_led_sync();
        return;
    }
    if (sc == 0x37) {
        kbd_push('*');
        return;
    }
    if (sc >= 0x47 && sc <= 0x53) {
        if (numlock_on) {
            if (sc == 0x47) kbd_push('7');
            else if (sc == 0x48) kbd_push('8');
            else if (sc == 0x49) kbd_push('9');
            else if (sc == 0x4A) kbd_push('-');
            else if (sc == 0x4B) kbd_push('4');
            else if (sc == 0x4C) kbd_push('5');
            else if (sc == 0x4D) kbd_push('6');
            else if (sc == 0x4E) kbd_push('+');
            else if (sc == 0x4F) kbd_push('1');
            else if (sc == 0x50) kbd_push('2');
            else if (sc == 0x51) kbd_push('3');
            else if (sc == 0x52) kbd_push('0');
            else if (sc == 0x53) kbd_push('.');
        } else {
            if (sc == 0x47) kbd_push(KEY_HOME);
            else if (sc == 0x48) kbd_push(KEY_UP);
            else if (sc == 0x49) {
                if (!gui_canvas_keyboard() && shift_down) { gui_special_push(15); return; }
                kbd_push(KEY_PGUP);
            }
            else if (sc == 0x4A) kbd_push('-');
            else if (sc == 0x4B) kbd_push(KEY_LEFT);
            else if (sc == 0x4D) kbd_push(KEY_RIGHT);
            else if (sc == 0x4E) kbd_push('+');
            else if (sc == 0x4F) kbd_push(KEY_END);
            else if (sc == 0x50) kbd_push(KEY_DOWN);
            else if (sc == 0x51) {
                if (!gui_canvas_keyboard() && shift_down) { gui_special_push(16); return; }
                kbd_push(KEY_PGDN);
            }
            else if (sc == 0x52) kbd_push(KEY_INSERT);
            else if (sc == 0x53) kbd_push(KEY_DEL);
        }
        return;
    }
    if (sc == 0x1D) {
        ctrl_left_down = 1;
        ctrl_down = 1;
        ctrl_seen = 1;
        if (canvas_kbd)
            kbd_push(KEY_CTRL);
        return;
    }
    if (sc >= 0x3B && sc <= 0x44) {
        int fi = (int)(sc - 0x3B);
        if (gui_canvas_keyboard() && !alt_down)
            kbd_push((u8)(KEY_F1 + fi));
        else
            gui_special_push(k_fspec[fi]);
        return;
    }
    if (sc == 0x57 || sc == 0x58) {
        int fi = (sc == 0x57) ? 10 : 11;
        if (gui_canvas_keyboard() && !alt_down)
            kbd_push((u8)(KEY_F1 + fi));
        else
            gui_special_push((u8)(fi == 10 ? 13 : 14));
        return;
    }

    char base = kbd_base_char(sc);
    if (!base)
        return;
    char ch = base;
    /* A 3D game that owns both keyboard capture and the mouse grab wants raw
     * Ctrl+W/A/S/D, not the legacy Ctrl+letter control codes.  Apps that only
     * capture the keyboard keep the old behavior (Ctrl+C still quits). */
    int game_keys = canvas_kbd && gui_canvas_mouse_locked();
    if (ctrl_down && !game_keys) {
        if (!gui_canvas_keyboard() && shift_down && base == 'c') {
            gui_special_push(17);
            return;
        }
        if (!gui_canvas_keyboard() && shift_down && base == 'v') {
            gui_special_push(18);
            return;
        }
        if (base >= 'a' && base <= 'z') {
            kbd_push((u8)(base - 'a' + 1));
            return;
        }
        if (base == '[') {
            kbd_push(27);
            return;
        }
        if (base == '\\') {
            kbd_push(28);
            return;
        }
    }
    if (base >= 'a' && base <= 'z') {
        if (shift_down != capslock_on)
            ch = (char)(base - 32);
    } else if (shift_down) {
        ch = kbd_shift_char(sc);
    }
    kbd_push((u8)ch);
}

static void mouse_byte(u8 data) {
    u8 cycle = mouse_cycle;
    if (cycle == 0 && !(data & 0x08)) {
        mouse_cycle = 0;
        return;
    }
    mouse_packet[cycle] = data;
    cycle++;
    if (cycle < mouse_packet_size) {
        mouse_cycle = cycle;
        return;
    }
    cycle = 0;
    mouse_cycle = 0;

    u8 flags = mouse_packet[0];
    if (flags & 0xC0)
        return;
    int dx = (signed char)mouse_packet[1];
    int dy = (signed char)mouse_packet[2];
    mouse_buttons = flags & 7;
    if (gui_canvas_mouse_locked()) {
        /* Raw relative mode: leave the absolute cursor frozen and feed the
         * GUI screen-space deltas (PS/2 +dy points up). */
        mouse_q_push(mouse_x, mouse_y, dx, -dy, (u8)(mouse_buttons & 7));
    } else {
        int nx = mouse_x + dx;
        int ny = mouse_y - dy;
        int max_y = scr_h - 1;
        if (nx < 0) nx = 0;
        if (nx >= scr_w) nx = scr_w - 1;
        if (ny < 0) ny = 0;
        if (ny > max_y) ny = max_y;
        mouse_x = nx;
        mouse_y = ny;
        mouse_q_push(nx, ny, 0, 0, (u8)(mouse_buttons & 7));
    }

    if (mouse_packet_size == 4) {
        int dz = mouse_packet[3] & 0x0F;
        if (dz & 8)
            dz -= 16;
        if (dz)
            mouse_wheel_accum += dz;
    }
}

void irq1_handler(void) {
    u8 st = inb(0x64);
    if (st & 0x01u) {
        u8 sc = inb(0x60);
        if (st & 0x20u)
            mouse_byte(sc);
        else
            keyboard_scancode(sc);
    }
    outb(0x20, 0x20);
}

void irq5_handler(void) {
    sb16_irq_handler();
    outb(0x20, 0x20);
}

void irq6_handler(void) {
    fdc_on_irq();
    wake_fdc_tasks();
    outb(0x20, 0x20);
}

/* -----------------------------------------------------------------------------
 * Mouse
 * ----------------------------------------------------------------------------- */
void irq12_handler(void) {
    u8 st = inb(0x64);
    if (st & 0x01u) {
        u8 data = inb(0x60);
        if (st & 0x20u)
            mouse_byte(data);
        else
            keyboard_scancode(data);
    }
    outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

/* Input injection hooks for USB xHCI HID drivers (c/xhci.c). */
void kernel_inject_scancode(u8 sc) {
    u32 flags = irq_save_flags();
    keyboard_scancode(sc);
    irq_restore_flags(flags);
}

void kernel_inject_mouse(int dx, int dy, u8 buttons, int wheel) {
    u32 flags = irq_save_flags();
    if (gui_canvas_mouse_locked()) {
        /* USB HID boot mice already report screen-space deltas (+dy down). */
        mouse_q_push(mouse_x, mouse_y, dx, dy, buttons & 7u);
    } else {
        int nx = mouse_x + dx;
        int ny = mouse_y + dy; /* USB HID Boot Mouse: +dy is downward */
        int max_y = scr_h - 1;
        if (nx < 0) nx = 0;
        if (nx >= scr_w) nx = scr_w - 1;
        if (ny < 0) ny = 0;
        if (ny > max_y) ny = max_y;
        mouse_x = nx;
        mouse_y = ny;
        mouse_q_push(nx, ny, 0, 0, buttons & 7u);
    }
    mouse_buttons = buttons & 7u;
    if (wheel)
        mouse_wheel_accum += wheel;
    irq_restore_flags(flags);
}

/* -----------------------------------------------------------------------------
 * IDT / PIC / PIT
 * ----------------------------------------------------------------------------- */
struct idt_entry {
    u16 base_lo;
    u16 selector;
    u8  zero;
    u8  flags;
    u16 base_hi;
} __attribute__((packed));

struct idt_ptr {
    u16 limit;
    u32 base;
} __attribute__((packed));

static struct idt_entry idt[256];
static struct idt_ptr idtp;

extern void irq0_stub(void);
extern void irq1_stub(void);
extern void irq5_stub(void);
extern void irq6_stub(void);
extern void irq12_stub(void);
extern void syscall_stub(void);
extern void isr_default(void);
extern u32 exc_stubs[32];
extern void run_user(u32 entry, u32 user_stack);
extern void user_exit_to_kernel(void);
extern void scheduler_start(u32 first_task_esp);
extern void scheduler_exit_to_kernel(void);
extern void switch_to(u32 task_esp);
extern void swtch(u32 *old_kesp, u32 new_kesp);
extern void task_first_entry(void);
extern const u8 user_blob_start[];
extern const u8 user_blob_end[];

static void idt_set_flags(int n, u32 handler, u8 flags) {
    idt[n].base_lo = (u16)(handler & 0xFFFF);
    idt[n].selector = 0x08;
    idt[n].zero = 0;
    idt[n].flags = flags;
    idt[n].base_hi = (u16)(handler >> 16);
}

static void idt_set(int n, u32 handler) {
    idt_set_flags(n, handler, 0x8E);
}

static void idt_set_task_gate(int n, u16 selector, u8 flags) {
    idt[n].base_lo = 0;
    idt[n].selector = selector;
    idt[n].zero = 0;
    idt[n].flags = flags;
    idt[n].base_hi = 0;
}

static void sched_timer_tick(u32 *frame);

static volatile u8 runtime_busy;

static void gui_poll_runtime(void) {
    static u32 last_frame;
    static u32 last_blink;
    int changed = 0;
    u8 special;
    while (gui_special_pop(&special)) {
        gui_special(special);
        changed = 1;
    }
    int mx, my, mdx, mdy, mb;
    while (mouse_q_pop(&mx, &my, &mdx, &mdy, &mb)) {
        gui_mouse_event_ex(mx, my, mdx, mdy, mb);
        changed = 1;
    }

    int cid = gui_focused_console();
    if (cid < 0 || cid >= kbd_console_count)
        cid = 0;
    int ring0_runtime = runtime_busy && !scheduler_active;
    if (!scheduler_active && !ring0_runtime &&
        (gui_runtime_keyboard_wanted() || !console_has_live_task(cid))) {
        while (kbd_tail[cid] != kbd_head[cid]) {
            u16 kev = kbd_buf[cid][kbd_tail[cid]];
            kbd_tail[cid] = (u16)((kbd_tail[cid] + 1u) & KBD_BUF_MASK);
            gui_key_ex2(KBD_EV_KEY(kev), KBD_EV_MODS(kev),
                        !KBD_EV_IS_UP(kev));
            changed = 1;
        }
    }

    u32 blink = ticks / 50;
    int periodic = blink != last_blink;
    if (periodic)
        last_blink = blink;
    if (changed || periodic) {
        gui_redraw();
        last_frame = ticks;
    } else if (gui_dirty_pending() && (u32)(ticks - last_frame) >= 2) {
        gui_redraw();
        last_frame = ticks;
    }
}

void irq0_handler(u32 *frame) {
    ticks++;
    outb(0x20, 0x20);
    xhci_poll();
    if (runtime_busy)
        gui_poll_runtime();
    sched_timer_tick(frame);
}

static void pic_remap(void) {
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait();
    outb(0xA1, 0x28); io_wait();
    outb(0x21, 0x04); io_wait();
    outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait();
    outb(0xA1, 0x01); io_wait();

    outb(0x21, 0x98);       /* IRQ0, IRQ1, cascade IRQ2, IRQ5 (SB16), IRQ6 (FDC) */
    outb(0xA1, 0xEF);       /* IRQ12 (mouse) */
}

static void pit_init(void) {
    u32 divisor = 11932;
    outb(0x43, 0x36);
    outb(0x40, (u8)(divisor & 0xFF));
    outb(0x40, (u8)(divisor >> 8));
}

/* -----------------------------------------------------------------------------
 * High-resolution monotonic clock (PIT-ch2 calibrated RDTSC with PIT-ch0 fallback)
 * ----------------------------------------------------------------------------- */
static u32 clock_tsc_khz;
static u64 clock_tsc_boot;
static u64 clock_last_us;

static u64 udiv64_32(u64 num, u32 den) {
    u32 hi = (u32)(num >> 32);
    u32 lo = (u32)num;
    u32 q_hi = 0, q_lo, rem;
    if (hi >= den) {
        q_hi = hi / den;
        hi = hi % den;
    }
    __asm__("divl %2" : "=a"(q_lo), "=d"(rem) : "r"(den), "a"(lo), "d"(hi));
    return ((u64)q_hi << 32) | (u64)q_lo;
}

static inline u64 rdtsc64(void) {
    u32 lo, hi;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | (u64)lo;
}

static int cpu_has_tsc(void) {
    u32 f1, f2;
    __asm__ __volatile__(
        "pushfl; popl %0; movl %0, %1; xorl $0x200000, %1;"
        "pushl %1; popfl; pushfl; popl %1; pushl %0; popfl"
        : "=&r"(f1), "=&r"(f2) : : "cc");
    if (((f1 ^ f2) & 0x200000u) == 0u)
        return 0;
    u32 a, b, c, d;
    __asm__ __volatile__("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1u));
    (void)a; (void)b; (void)c;
    return (d & (1u << 4)) != 0u;
}

static void clock_init(void) {
    clock_tsc_khz = 0;
    clock_tsc_boot = 0;
    clock_last_us = 0;
    if (cpu_has_tsc()) {
        /* Calibrate RDTSC against PIT Channel 2 one-shot (~10.000 ms, 11932 ticks
         * at 1,193,182 Hz). Keep speaker data bit (bit 1) cleared so it is silent. */
        u8 p61 = inb(0x61);
        outb(0x61, (u8)(p61 & ~0x03u));
        outb(0x43, 0xB0u);              /* ch2, lobyte/hibyte, mode 0 */
        outb(0x42, (u8)(11932u & 0xFFu));
        outb(0x42, (u8)(11932u >> 8));
        outb(0x61, (u8)((p61 & ~0x02u) | 0x01u));
        u64 t0 = rdtsc64();
        u32 iters = 0;
        while ((inb(0x61) & 0x20u) == 0u && iters < 5000000u)
            iters++;
        u64 t1 = rdtsc64();
        outb(0x61, (u8)(p61 & ~0x03u));
        if (iters < 5000000u && t1 > t0) {
            u64 dt = t1 - t0;
            if (dt >= 10000ULL && dt <= 0xFFFFFFFFULL) {
                clock_tsc_khz = (u32)dt / 10u;
                clock_tsc_boot = t1;
            }
        }
    }
    if (clock_tsc_khz > 0u) {
        serial_puts("[clock] RDTSC calibrated: ");
        u32 mhz = (clock_tsc_khz + 500u) / 1000u;
        char buf[16];
        int n = 0;
        u32 v = mhz ? mhz : clock_tsc_khz;
        do { buf[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v && n < 15);
        while (n > 0) serial_putc(buf[--n]);
        serial_puts(mhz ? " MHz (PIT ch2)\r\n" : " kHz (PIT ch2)\r\n");
    } else {
        serial_puts("[clock] PIT ch0 fallback\r\n");
    }
}

u64 kernel_uptime_us(void) {
    u32 flags = irq_save_flags();
    u64 us;
    if (clock_tsc_khz > 0u) {
        u64 now = rdtsc64();
        u64 delta = (now >= clock_tsc_boot) ? (now - clock_tsc_boot) : 0ULL;
        u64 ms = udiv64_32(delta, clock_tsc_khz);
        u32 rem = (u32)(delta - ms * (u64)clock_tsc_khz);
        us = ms * 1000ULL + udiv64_32((u64)rem * 1000ULL, clock_tsc_khz);
    } else {
        u32 t = ticks;
        outb(0x43, 0x00u);              /* latch ch0 */
        u32 lo = inb(0x40);
        u32 hi = inb(0x40);
        u32 cnt = (hi << 8) | lo;
        if (cnt > 11932u) cnt = 11932u;
        u32 sub_us = ((11932u - cnt) * 10000u) / 11932u;
        us = (u64)t * 10000ULL + (u64)sub_us;
    }
    if (us < clock_last_us)
        us = clock_last_us;
    clock_last_us = us;
    irq_restore_flags(flags);
    return us;
}

void kernel_udelay(u32 us) {
    u64 target = kernel_uptime_us() + (u64)us;
    while (kernel_uptime_us() < target)
        __asm__ __volatile__("pause");
}

static void interrupts_setup(void) {
    __asm__ __volatile__("cli");

    for (int i = 0; i < 256; i++)
        idt_set(i, (u32)isr_default);
    for (int i = 0; i < 32; i++)
        idt_set(i, exc_stubs[i]);
    idt_set_task_gate(8, 0x30, 0x85);
    idt_set(0x20, (u32)irq0_stub);
    idt_set(0x21, (u32)irq1_stub);
    idt_set(0x25, (u32)irq5_stub);
    idt_set(0x26, (u32)irq6_stub);
    idt_set(0x2C, (u32)irq12_stub);

    idtp.limit = (u16)(sizeof(idt) - 1);
    idtp.base = (u32)&idt;
    __asm__ __volatile__("lidt %0" : : "m"(idtp));

    pic_remap();
    pit_init();
}

/* -----------------------------------------------------------------------------
 * GDT / TSS / Ring 3
 * ----------------------------------------------------------------------------- */
struct gdt_entry {
    u16 limit_lo;
    u16 base_lo;
    u8  base_mid;
    u8  access;
    u8  gran;
    u8  base_hi;
} __attribute__((packed));

struct gdt_ptr_t {
    u16 limit;
    u32 base;
} __attribute__((packed));

struct tss_entry {
    u32 prev_tss;
    u32 esp0;
    u32 ss0;
    u32 esp1;
    u32 ss1;
    u32 esp2;
    u32 ss2;
    u32 cr3;
    u32 eip;
    u32 eflags;
    u32 eax, ecx, edx, ebx, esp, ebp, esi, edi;
    u32 es, cs, ss, ds, fs, gs;
    u32 ldt;
    u16 trap;
    u16 iomap_base;
} __attribute__((packed));

static struct gdt_entry gdt[7];
static struct gdt_ptr_t gdtp;
static struct tss_entry tss;
static struct tss_entry df_tss;
static u8 df_stack[4096] __attribute__((aligned(16)));
static u8 tss_loaded;
static u8 gdt_ready;

#define VBE_VIRT_BASE 0xE0000000u
#define VBE_PD3_INDEX ((VBE_VIRT_BASE - 0xC0000000u) >> 21)
int vbe_wc;

struct vbe_boot_info {
    u8  magic[4];
    u16 width;
    u16 height;
    u16 pitch;
    u8  bpp;
    u8  active;
    u32 phys_base;
} __attribute__((packed));

struct vbe2_boot_info {
    u8  magic[4];   /* "VBE2" (UEFI GOP 64-bit LFB handoff at 0x00000500) */
    u16 width;
    u16 height;
    u16 pitch;
    u8  bpp;
    u8  flags;      /* bit0: reserved (0=BGRX/XRGB) */
    u32 phys_lo;
    u32 phys_hi;
    u32 reserved;
} __attribute__((packed));

static void gdt_set(int n, u32 base, u32 limit, u8 access, u8 gran) {
    gdt[n].limit_lo = (u16)(limit & 0xFFFF);
    gdt[n].base_lo = (u16)(base & 0xFFFF);
    gdt[n].base_mid = (u8)((base >> 16) & 0xFF);
    gdt[n].access = access;
    gdt[n].gran = (u8)(((limit >> 16) & 0x0F) | (gran & 0xF0));
    gdt[n].base_hi = (u8)((base >> 24) & 0xFF);
}

static void gdt_install(void) {
    if (gdt_ready)
        return;
    for (int i = 0; i < 7; i++) {
        gdt[i].limit_lo = 0;
        gdt[i].base_lo = 0;
        gdt[i].base_mid = 0;
        gdt[i].access = 0;
        gdt[i].gran = 0;
        gdt[i].base_hi = 0;
    }
    gdt_set(1, 0, 0xFFFFF, 0x9A, 0xCF);     /* kernel code */
    gdt_set(2, 0, 0xFFFFF, 0x92, 0xCF);     /* kernel data */
    gdt_set(3, 0, 0xFFFFF, 0xFA, 0xCF);     /* user code, DPL3 */
    gdt_set(4, 0, 0xFFFFF, 0xF2, 0xCF);     /* user data, DPL3 */

    u8 *p = (u8 *)&tss;
    for (unsigned i = 0; i < sizeof(tss); i++)
        p[i] = 0;
    tss.ss0 = 0x10;
    tss.esp0 = 0x00080000;                  /* separate ring0 stack */
    tss.iomap_base = (u16)sizeof(tss);
    gdt_set(5, (u32)&tss, (u32)(sizeof(tss) - 1), 0x89, 0x00);
    gdt_set(6, (u32)&df_tss, (u32)(sizeof(df_tss) - 1), 0x89, 0x00);

    gdtp.limit = (u16)(sizeof(gdt) - 1);
    gdtp.base = (u32)&gdt;
    __asm__ __volatile__(
        "lgdt %0\n\t"
        "movw $0x10, %%ax\n\t"
        "movw %%ax, %%ds\n\t"
        "movw %%ax, %%es\n\t"
        "movw %%ax, %%fs\n\t"
        "movw %%ax, %%gs\n\t"
        "movw %%ax, %%ss\n\t"
        "ljmp $0x08, $1f\n\t"
        "1:\n\t"
        : : "m"(gdtp) : "eax", "memory"
    );

    if (!tss_loaded) {
        u16 tr = 0x28;
        __asm__ __volatile__("ltr %0" : : "rm"(tr));
        tss_loaded = 1;
    }
    gdt_ready = 1;
}

/* -----------------------------------------------------------------------------
 * 3-level x86 PAE Paging (CR4.PAE=1, 64-bit PDE/PTE, >4 GiB physical RAM):
 *   PDPT[0]: 0x00000000..0x3FFFFFFF (per-task: 0..4 MiB kernel, 4..1024 MiB user)
 *   PDPT[1]: 0x40000000..0x7FFFFFFF (shared direct map phys 0..1 GiB, 2 MiB pages)
 *   PDPT[2]: 0x80000000..0xBFFFFFFF (shared direct map phys 1..2 GiB, 2 MiB pages)
 *   PDPT[3]: 0xC0000000..0xFFFFFFFF (shared: 2..2.5 GiB direct, VBE, 4K low direct, kmap)
 * ----------------------------------------------------------------------------- */
#define PAE_ADDR_MASK       0x000FFFFFFFFFF000ULL
#define FRAME_POOL_START    0x00800000u
#define LOW_POOL_END        0x01000000u
#define HIGH_POOL_START     0x01000000u
#define LOWMEM_MAX          0xA0000000ULL
#define LOWMEM_MAX_PAGES    ((u32)(LOWMEM_MAX >> 12))
#define MAX_PHYS_PAE        0x1000000000ULL          /* 64 GiB max managed RAM */
#define MAX_FRAME_PAGES     ((u32)(MAX_PHYS_PAE >> 12))
#define DIRECT_PHYS_START   0x00400000u
#define DIRECT_BASE         0xF0000000u
#define LOW_DIRECT_PD3_IDX  ((DIRECT_BASE - 0xC0000000u) >> 21)
#define LOW_DIRECT_PT_COUNT 6u                       /* 6 * 2 MiB = 12 MiB */
#define HIGH_BASE           0x40000000u
#define KMAP_BASE           0xF8000000u
#define KMAP_PD3_IDX        ((KMAP_BASE - 0xC0000000u) >> 21)
#define KMAP_SLOTS          32u
#define MMIO_BASE           0xE2000000u
#define MMIO_PD3_IDX        ((MMIO_BASE - 0xC0000000u) >> 21)
#define MMIO_MAX_PAGES      512u

static u64 kern_pd1[512] __attribute__((aligned(4096)));
static u64 kern_pd2[512] __attribute__((aligned(4096)));
static u64 kern_pd3[512] __attribute__((aligned(4096)));
static u64 direct_pt[LOW_DIRECT_PT_COUNT][512] __attribute__((aligned(4096)));
static u64 kmap_pt[512] __attribute__((aligned(4096)));
static u64 mmio_pt[512] __attribute__((aligned(4096)));
static u32 kmap_used_mask;
static u32 mmio_next_slot;

static u64 boot_pdpt[4] __attribute__((aligned(32)));
static u64 boot_pd0[512] __attribute__((aligned(4096)));
static u64 boot_pt0[2][512] __attribute__((aligned(4096)));
static u64 page_table1[512] __attribute__((aligned(4096)));

static void init_shared_pae_pds(void) {
    for (u32 i = 0; i < 512; i++) {
        kern_pd1[i] = ((u64)i << 21) | 0x083ULL;
        kern_pd2[i] = (0x40000000ULL + ((u64)i << 21)) | 0x083ULL;
        kern_pd3[i] = 0;
        kmap_pt[i] = 0;
        mmio_pt[i] = 0;
    }
    for (u32 i = 0; i < 256; i++)
        kern_pd3[i] = (0x80000000ULL + ((u64)i << 21)) | 0x083ULL;
    for (u32 i = 0; i < LOW_DIRECT_PT_COUNT; i++)
        kern_pd3[LOW_DIRECT_PD3_IDX + i] = (u64)(u32)direct_pt[i] | 0x003ULL;
    kern_pd3[KMAP_PD3_IDX] = (u64)(u32)kmap_pt | 0x003ULL;
    kern_pd3[MMIO_PD3_IDX] = (u64)(u32)mmio_pt | 0x003ULL;
    kmap_used_mask = 0;
    mmio_next_slot = 0;
}

static void enable_pae(void) {
    u32 cr4;
    __asm__ __volatile__("mov %%cr4, %0" : "=r"(cr4));
    cr4 &= ~((1u << 20) | (1u << 21)); /* Clear SMEP/SMAP if left by firmware */
    cr4 |= 0x00000030u; /* CR4.PAE (bit 5) | CR4.PSE (bit 4) */
    __asm__ __volatile__("mov %0, %%cr4" : : "r"(cr4));
}

static void paging_install(void) {
    for (int i = 0; i < 512; i++) {
        boot_pd0[i] = 0;
        boot_pt0[0][i] = (u64)((u32)i * 0x1000u) | 0x003ULL;
        boot_pt0[1][i] = (u64)(0x200000u + (u32)i * 0x1000u) | 0x003ULL;
        page_table1[i] = (u64)(0x400000u + (u32)i * 0x1000u) | 0x003ULL;
    }
    for (int i = 0; i < 4; i++)
        page_table1[i] |= 0x004ULL;                 /* user code + stack */

    boot_pd0[0] = (u64)(u32)boot_pt0[0] | 0x003ULL; /* supervisor 0-2 MB */
    boot_pd0[1] = (u64)(u32)boot_pt0[1] | 0x003ULL; /* supervisor 2-4 MB */
    boot_pd0[2] = (u64)(u32)page_table1 | 0x007ULL; /* user-capable 4-6 MB */
    boot_pdpt[0] = (u64)(u32)boot_pd0 | 0x001ULL;
    boot_pdpt[1] = (u64)(u32)kern_pd1 | 0x001ULL;
    boot_pdpt[2] = (u64)(u32)kern_pd2 | 0x001ULL;
    boot_pdpt[3] = (u64)(u32)kern_pd3 | 0x001ULL;

    /* Switch to the identity mapping before touching 0x400000. */
    __asm__ __volatile__("mov %0, %%cr3" : : "r"((u32)boot_pdpt));

    u32 len = (u32)(user_blob_end - user_blob_start);
    if (len > 4096)
        len = 4096;
    u8 *dst = (u8 *)0x400000;
    for (u32 i = 0; i < len; i++)
        dst[i] = user_blob_start[i];

    u32 cr0;
    __asm__ __volatile__("mov %%cr0, %0" : "=r"(cr0));
    if (!(cr0 & 0x80000000u)) {
        enable_pae();
        cr0 |= 0x80000000u;
        __asm__ __volatile__("mov %0, %%cr0" : : "r"(cr0));
    }
}

/* -----------------------------------------------------------------------------
 * Read-only program pack, loaded by the boot sector at 0x70000.
 * ----------------------------------------------------------------------------- */
#define PACK_BASE 0x00070000u
#define PACK_SIZE 32768u
#define PACK_MAX_ENTRIES 32

struct pack_header {
    u8 magic[4];
    u16 count;
    u16 reserved;
} __attribute__((packed));

struct pack_entry {
    char name[16];
    u32 offset;
    u32 size;
} __attribute__((packed));

static u8 pack_ready;
static u16 pack_count;

static struct pack_entry *pack_entry_at(int i) {
    return (struct pack_entry *)(PACK_BASE + sizeof(struct pack_header) +
                                 (u32)i * sizeof(struct pack_entry));
}

static u8 upper_char(u8 c) {
    if (c >= 'a' && c <= 'z')
        return (u8)(c - 32);
    return c;
}

static int pack_init(void) {
    if (pack_ready)
        return 1;
    struct pack_header *h = (struct pack_header *)PACK_BASE;
    if (h->magic[0] != 'M' || h->magic[1] != 'P' ||
        h->magic[2] != 'K' || h->magic[3] != '1')
        return 0;
    if (h->count == 0 || h->count > PACK_MAX_ENTRIES)
        return 0;
    for (int i = 0; i < h->count; i++) {
        struct pack_entry *e = pack_entry_at(i);
        if (e->offset > PACK_SIZE || e->size > PACK_SIZE - e->offset)
            return 0;
    }
    pack_count = h->count;
    pack_ready = 1;
    return 1;
}

static int pack_name_eq(const struct pack_entry *e, const char *name) {
    for (int i = 0; i < 16; i++) {
        u8 a = (u8)e->name[i];
        u8 b = (u8)name[i];
        if (a == 0 && b == 0)
            return 1;
        if (a == 0 || b == 0)
            return 0;
        if (upper_char(a) != upper_char(b))
            return 0;
    }
    return 1;
}

static int pack_find(const char *name) {
    if (!pack_init())
        return -1;
    for (int i = 0; i < pack_count; i++) {
        if (pack_name_eq(pack_entry_at(i), name))
            return i;
    }
    return -1;
}

void list_programs(void) {
    if (!pack_init()) {
        gui_sys_print("[pack] no valid program pack.\n");
        return;
    }
    gui_sys_print("[pack] programs:\n");
    for (int i = 0; i < pack_count; i++) {
        struct pack_entry *e = pack_entry_at(i);
        char name[17];
        for (int j = 0; j < 16; j++)
            name[j] = e->name[j];
        name[16] = 0;
        gui_sys_print("  \x1b[36m");
        gui_sys_print(name);
        gui_sys_print("\x1b[0m\n");
    }
}

/* -----------------------------------------------------------------------------
 * Runtime MiniFS at LBA 200: header, directory, file data.
 * ----------------------------------------------------------------------------- */
#define FS_LBA 584u
#define FS_MAX_ENTRIES 64
#define FS_MAX_FILE 4096

struct fs_header {
    u8 magic[4];
    u16 count;
    u16 reserved;
} __attribute__((packed));

struct fs_entry {
    char name[16];
    u32 start_lba;
    u32 size;
} __attribute__((packed));

static u8 fs_dir[2048];
static u8 fs_sector[512];

/* -----------------------------------------------------------------------------
 * Optional "MRAM" Ramdisk MiniFS handoff block at 0x00001820.
 * Allows CD-ROM / USB-HDD / UEFI bootloaders to preload MiniFS into RAM (<2.5 GiB)
 * so the kernel runs without any ISA floppy controller.
 * ----------------------------------------------------------------------------- */
#define MRAM_BOOT_ADDR      0x00001820u
#define MRAM_FLAG_NO_FLOPPY 0x00000001u

struct mram_boot_info {
    u8  magic[4];   /* "MRAM" */
    u32 phys_base;  /* 4K-aligned physical address, < LOWMEM_MAX */
    u32 byte_len;   /* 512B-aligned MiniFS byte length */
    u32 base_lba;   /* logical LBA mapped to offset 0 (default FS_LBA=584) */
    u32 flags;      /* bit0: no floppy controller / skip SaveFS FDC probe */
} __attribute__((packed));

static u8  mram_active;
static u32 mram_phys_base;
static u32 mram_byte_len;
static u32 mram_base_lba;
static u32 mram_flags;

static int mram_no_floppy(void) {
    return mram_active && (mram_flags & MRAM_FLAG_NO_FLOPPY);
}

static int minifs_read_sector(u32 lba, u8 *dst) {
    if (mram_active && lba >= mram_base_lba) {
        u32 rel = lba - mram_base_lba;
        if (rel <= (mram_byte_len >> 9) - 1u) {
            const u8 *src = (const u8 *)(HIGH_BASE + mram_phys_base + (rel << 9));
            for (u32 i = 0; i < 512u; i++)
                dst[i] = src[i];
            return 1;
        }
        if (mram_flags & MRAM_FLAG_NO_FLOPPY)
            return 0;
    }
    if (mram_no_floppy())
        return 0;
    return fdc_read_sector(lba, dst);
}

static int fs_name_eq(const struct fs_entry *e, const char *name) {
    for (int i = 0; i < 16; i++) {
        u8 a = (u8)e->name[i];
        u8 b = (u8)name[i];
        if (a == 0 && b == 0)
            return 1;
        if (a == 0 || b == 0)
            return 0;
        if (upper_char(a) != upper_char(b))
            return 0;
    }
    return 1;
}

static int fs_load_dir(void) {
    if (!minifs_read_sector(FS_LBA, fs_dir))
        return 0;
    struct fs_header *h = (struct fs_header *)fs_dir;
    if (h->magic[0] != 'M' || h->magic[1] != 'F' ||
        h->magic[2] != 'S' || h->magic[3] != '1')
        return 0;
    if (h->count == 0 || h->count > FS_MAX_ENTRIES)
        return 0;
    u32 dir_sectors = (sizeof(*h) + (u32)h->count * sizeof(struct fs_entry) + 511) / 512;
    if (dir_sectors > 4)
        return 0;
    for (u32 s = 1; s < dir_sectors; s++) {
        if (!minifs_read_sector(FS_LBA + s, fs_sector))
            return 0;
        for (int i = 0; i < 512; i++)
            fs_dir[s * 512 + i] = fs_sector[i];
    }
    return 1;
}

void list_disk_files(void) {
    if (!kernel_fdc_lock())
        return;
    if (!fs_load_dir()) {
        kernel_fdc_unlock();
        gui_sys_print("[disk] MiniFS read failed.\n");
        return;
    }
    struct fs_header *h = (struct fs_header *)fs_dir;
    struct fs_entry *entries = (struct fs_entry *)(fs_dir + sizeof(*h));
    gui_sys_print("\x1b[36m[disk] MiniFS files:\x1b[0m\n");
    for (int i = 0; i < h->count; i++) {
        char name[17];
        for (int j = 0; j < 16; j++)
            name[j] = entries[i].name[j];
        name[16] = 0;
        gui_sys_print("  \x1b[36m");
        gui_sys_print(name);
        gui_sys_print("\x1b[0m\n");
    }
    kernel_fdc_unlock();
}

/* -----------------------------------------------------------------------------
 * Kernel-module ABI for the MicroPython bring-up.
 * Module is linked at 0x100000; heap at 0x200000; size max 1 MB.
 * ----------------------------------------------------------------------------- */
#define MODULE_BASE 0x00100000u
#define MODULE_MAX  0x00100000u
#define MODULE_HEAP 0x00200000u
#define MODULE_HEAP_SIZE 0x00100000u
/* M15: the staging window is physical 4 MiB, reached through the shared direct
 * map (see BIG_CODE_STAGE below).  The old out-of-place UMPZ scratch path still
 * uses MODULE_HEAP when a compressed payload cannot share the window. */
#define UMPZ_STAGE_PHYS 0xF0000000u

struct module_header {
    u8 magic[4];
    u32 entry_offset;
    u32 image_size;
    u32 bss_size;
    u32 heap_size;
    u32 ro_size;
} __attribute__((packed));

/* Phase 2A: MiniOS executable format `MEX1`.  A 64-byte header is followed by
 * the loadable payload, which loads at BIG_USER_CODE (0x00400000).  The payload
 * is byte-compatible with a UMP1 image (including its 24-byte header), so the
 * MiniCC runtime blobs need no relinking.  MEX1 files may additionally be
 * wrapped in UMPZ; the normal VFS load path inflates them first. */
#define MINIOS_ABI_VERSION 1u
#define MEX_FLAG_CLI   0x00000001u
#define MEX_FLAG_GUI   0x00000002u
#define MEX_FLAG_SLIM  0x00000004u

struct mex1_header {
    u8  magic[4];          /* 0x00: "MEX1" */
    u16 abi_ver;           /* 0x04: minimum required MiniOS ABI */
    u16 header_size;       /* 0x06: 64 */
    u32 flags;             /* 0x08: MEX_FLAG_* */
    u32 entry_offset;      /* 0x0C: entry offset from 0x00400000 */
    u32 image_size;        /* 0x10: loadable payload bytes after header */
    u32 bss_size;          /* 0x14: zero-filled bytes after image */
    u32 heap_size;         /* 0x18: initial heap hint */
    u32 ro_size;           /* 0x1C: shared read-only prefix (0 = private) */
    char app_name[16];     /* 0x20: NUL-terminated task/app name */
    u32 payload_crc32;     /* 0x30: optional Adler-32/CRC32 (0 = unchecked) */
    u32 reserved[3];       /* 0x34..0x3F: zero */
} __attribute__((packed));

_Static_assert(sizeof(struct mex1_header) == 64,
               "MEX1 header must stay exactly 64 bytes");

/* SYS_SPAWN_EX (39) request, mirrored by <minios.h>. */
struct minios_spawn_req {
    const char *name;
    const char **argv;
    u32 argc;
    int console_id;        /* -1 = inherit caller's console */
    int pipe_in;           /* -1 = none, 0..3 = pipe id */
    int pipe_out;          /* -1 = none, 0..3 = pipe id */
    u32 flags;             /* reserved, 0 */
};

struct minios_api {
    u32 version;
    void (*puts)(const char *s);
    void (*putc)(char c);
    u32 (*ticks_ms)(void);
    int (*getchar)(void);
    u8 *heap;
    u32 heap_size;
    void (*write)(const char *s, u32 len);
};

static int fs_load_file_to_locked(const char *name, u8 *dst, u32 max, u32 *out_size) {
    if (!fs_load_dir())
        return 0;
    struct fs_header *h = (struct fs_header *)fs_dir;
    struct fs_entry *entries = (struct fs_entry *)(fs_dir + sizeof(*h));
    for (int i = 0; i < h->count; i++) {
        struct fs_entry *e = &entries[i];
        if (!fs_name_eq(e, name))
            continue;
        if (e->size > max)
            return 0;
        u32 sectors = (e->size + 511) / 512;
        u32 done = 0;
        for (u32 s = 0; s < sectors; s++) {
            if (!minifs_read_sector(e->start_lba + s, fs_sector))
                return 0;
            u32 chunk = e->size - done;
            if (chunk > 512)
                chunk = 512;
            for (u32 j = 0; j < chunk; j++)
                dst[done + j] = fs_sector[j];
            done += chunk;
        }
        *out_size = e->size;
        return 1;
    }
    return 0;
}

static int fs_load_file_to_raw(const char *name, u8 *dst, u32 max, u32 *out_size) {
    /* Resolve through the mount table like every other path since K10.  The
     * old is_hd_path() test sent an unmounted letter such as H: down the
     * floppy branch, where it failed with a misleading ENOENT instead of
     * ENODEV. */
    int mi = vfs_resolve_mount_index(name);
    if (mi < 0)
        return 0; /* unmounted letter: report failure, do not try the floppy */
    if (mi >= 1) {
        if (!kernel_ata_lock())
            return 0;
        int r = fat32_load_file_to(name, dst, max, out_size);
        kernel_ata_unlock();
        return r;
    }
    name = strip_c_drive(name);
    if (!kernel_fdc_lock())
        return 0;
    int r = fs_load_file_to_locked(name, dst, max, out_size);
    kernel_fdc_unlock();
    return r;
}

/* M12a: transparently expand UMPZ images on the module load path.  Plain
 * files pass through umpz_maybe_inflate() untouched.  The fixed MODULE_HEAP
 * scratch is only 1 MiB, so a large image whose compressed stream cannot share
 * the 4 MiB staging window falls back to a temporary 2 MiB frame-pool scratch. */
static void *direct_ptr(u32 phys);
static u32 frame_alloc_pages(u32 pages);
static void frame_free_pages(u32 base, u32 pages);

static int umpz_inflate_stage(u8 *dst, u32 max, u32 *out_size) {
    if (umpz_maybe_inflate_scratch(dst, max, (u8 *)MODULE_HEAP,
                                   MODULE_HEAP_SIZE, out_size))
        return 1;
    u32 spages = 512u; /* 2 MiB temporary scratch */
    u32 sp = frame_alloc_pages(spages);
    if (!sp)
        return 0;
    int r = umpz_maybe_inflate_scratch(dst, max, (u8 *)direct_ptr(sp),
                                       spages * 0x1000u, out_size);
    frame_free_pages(sp, spages);
    return r;
}

static int fs_load_file_to(const char *name, u8 *dst, u32 max, u32 *out_size) {
    if (!fs_load_file_to_raw(name, dst, max, out_size))
        return 0;
    if (dst == (u8 *)UMPZ_STAGE_PHYS)
        return umpz_inflate_stage(dst, max, out_size);
    return umpz_maybe_inflate(dst, max, out_size);
}

static void module_puts(const char *s) {
    gui_sys_print(s);
}

static void module_write(const char *s, u32 len) {
    gui_sys_write(s, len);
}

static void module_putc(char c) {
    char b[2];
    b[0] = c;
    b[1] = 0;
    gui_sys_print(b);
}

static u32 module_ticks_ms(void) {
    return ticks * 10;
}

static int module_getchar(void);

int run_module(const char *name) {
    u32 size = 0;
    if (!fs_load_file_to(name, (u8 *)MODULE_BASE, MODULE_MAX, &size)) {
        gui_sys_print("[mod] load failed.\n");
        return 0;
    }

    struct module_header *h = (struct module_header *)MODULE_BASE;
    if (h->magic[0] != 'M' || h->magic[1] != 'P' ||
        h->magic[2] != 'M' || h->magic[3] != '1') {
        gui_sys_print("[mod] bad header.\n");
        return 0;
    }
    if (h->image_size > size || h->entry_offset >= h->image_size ||
        h->image_size > MODULE_MAX || h->bss_size > MODULE_MAX - h->image_size) {
        gui_sys_print("[mod] bad sizes.\n");
        return 0;
    }

    u8 *bss = (u8 *)(MODULE_BASE + h->image_size);
    for (u32 i = 0; i < h->bss_size; i++)
        bss[i] = 0;

    u32 heap_size = h->heap_size;
    if (heap_size == 0 || heap_size > MODULE_HEAP_SIZE)
        heap_size = MODULE_HEAP_SIZE;

    struct minios_api api;
    api.version = 1;
    api.puts = module_puts;
    api.putc = module_putc;
    api.ticks_ms = module_ticks_ms;
    api.getchar = module_getchar;
    api.heap = (u8 *)MODULE_HEAP;
    api.heap_size = heap_size;
    api.write = module_write;

    void (*entry)(struct minios_api *) =
        (void (*)(struct minios_api *))(MODULE_BASE + h->entry_offset);
    runtime_busy = 1;
    entry(&api);
    runtime_busy = 0;
    gui_sys_print("[mod] returned to kernel.\n");
    return 1;
}

/* -----------------------------------------------------------------------------
 * Tasks: up to four slots, each with its own page directory.
 * ----------------------------------------------------------------------------- */
#define TASK_INIT_CAP 16
#define TASK_FREE    0
#define TASK_READY   1
#define TASK_RUNNING 2
#define TASK_DONE    3
#define TASK_BLOCKED 4
#define TASK_STOPPED 5
#define WAIT_NONE    0xFFFFFFFFu
#define TIME_SLICE_TICKS 1

/* The loader's staging window is physical 4 MiB..8 MiB, aliased through the
 * shared direct map at BIG_CODE_STAGE.  Only the on-disk image is staged;
 * .bss is allocated directly as zero pages in the target task's page table. */
#define BIG_CODE_PHYS    0x00400000u
#define BIG_CODE_STAGE   0xF0000000u
#define BIG_CODE_STAGE_MAX 0x00400000u
#define BIG_IMAGE_MAX    0x01400000u
_Static_assert(DIRECT_BASE + (BIG_CODE_PHYS - DIRECT_PHYS_START) == BIG_CODE_STAGE,
               "staging alias drifted away from the direct map");
_Static_assert(BIG_CODE_PHYS + BIG_CODE_STAGE_MAX <= FRAME_POOL_START,
               "staging window overlaps the frame pool");
/* A 20 MiB Ring-3 image+bss window (0x400000..0x1800000).  The 256 KiB stack
 * sits above it; the heap starts at 0x1A00000 and can grow to 128 MiB. */
_Static_assert(UMPZ_STAGE_PHYS == BIG_CODE_STAGE,
               "UMPZ staging window drifted away from BIG_CODE_STAGE");
#define BIG_USER_CODE    0x00400000u
#define BIG_USER_STACK   0x01900000u
#define BIG_USER_HEAP    0x01A00000u
#define HEAP_VIRT_BASE   0x01A00000u
#define USER_PAE_PDE_START 2u
#define USER_PAE_PDE_END   511u
#define USER_END           0x40000000u
#define HEAP_VIRT_MAX      0x09A00000u /* 128 MiB from HEAP_VIRT_BASE */
#define BIG_STACK_PAGES  64
#define BIG_HEAP_PAGES   256
#define BIG_STACK_SIZE   (BIG_STACK_PAGES * 0x1000u)
#define BIG_HEAP_SIZE    (BIG_HEAP_PAGES * 0x1000u)

/* Kernel pipes: a small fixed pool of 4 KiB ring buffers.  Each pipe end is
 * reference counted (readers / writers) and a task can hold extra references
 * through pipe_dup_r/w; see the pipe section for the full rules. */
#define NPIPES 4

/* Address space shared by the threads of one process.  Stage A has exactly
 * one task per vmspace (refs==1); user threads (stage B) will share it.
 * The fields are the ones that used to live in struct task: code/heap/stack
 * mappings, the PAE page directory and the shared read-only image slot. */
struct vmspace {
    u16 refs;
    u8 shared_ro;
    u64 *pd;
    u32 pd_phys;
    u32 cr3;
    u32 code_phys;
    u32 stack_phys;
    u32 stack_va;
    u32 heap_phys;
    u16 code_pages;
    u16 code_ro_pages;
    u16 stack_pages;
    u16 pad0;
    u32 heap_pages;
    u32 pid;
};
static struct vmspace vm0;      /* static fake vm for task 0 (kernel task) */

struct task {
    u32 esp;
    u32 kesp;
    u32 *tf;
    struct vmspace *vm;
    u8 *kstack;
    u16 kstack_pages;
    struct fd_entry *fds;
    u32 kstack_top;
    u8 joinable;
    u8 join_taken;
    u32 join_tid;
    u8  state;
    char name[16];
    u32 pid;
    u32 parent_pid;
    u32 waiting_pid;
    u32 wait_pipe;
    u32 wait_status;
    u32 sleep_until;
    u32 wait_futex_addr;   /* nonzero while a futex wait is pending */
    u8  futex_wake_reason; /* 0 woken, 1 timeout, 2 SIGINT interrupt */
    u32 exit_code;
    u32 cpu_ticks;
    u32 canvas_handle;     /* v2.1 bound canvas; 0 = legacy default */
    u32 modal_stack[4];    /* v2.1 app-modal stack; top is blocking */
    u8  modal_depth;
    u8 console_id;
    u8 reap_pending;
    u8 stop_prev_state;
    u8 kill_pending;
    u8 sig_pending;
    u8 frames_freed;
    u8 freeing;
    u32 sig_ignored;
    u8 wait_kbd;
    u8 wait_fdc;
    u8 wait_canvas;
    kmutex_t *wait_mutex;
    u8 wait_pipe_write;
    u8 pipe_w_id;
    u8 pipe_r_id;
    u8 stdio_in_pipe;
    u8 stdio_out_pipe;
    u8 pipe_dup_r[NPIPES]; /* extra read references held by this task */
    u8 pipe_dup_w[NPIPES]; /* extra write references held by this task */
    u8 bg;
    u8 is_shell;
    u8 esc_seq[4];
    u8 esc_pos;
    u8 esc_len;
    int last_errno;
    u8 fpu[108];
};

#define K_EPERM   1
#define K_ENOENT  2
#define K_EIO     5
#define K_EBADF   9
#define K_ENOMEM  12
#define K_EACCES  13
#define K_EFAULT  14
#define K_EBUSY   16
#define K_EEXIST  17
#define K_EXDEV   18
#define K_ENODEV  19
#define K_ENOTDIR 20
#define K_EISDIR  21
#define K_EINVAL  22
#define K_EMFILE  24
#define K_ENOSPC  28
#define K_EROFS   30
#define K_ENOSYS  38

static struct task *tasks;
static int last_created_slot = -1;
static int task_cap;
static int current_task;

static void task_set_errno(int err) {
    if (tasks && current_task >= 0 && current_task < task_cap)
        tasks[current_task].last_errno = err;
}

static int task_get_errno(void) {
    if (tasks && current_task >= 0 && current_task < task_cap)
        return tasks[current_task].last_errno;
    return 0;
}
static u32 quantum_ticks;
static u8 task0_kstack[8192] __attribute__((aligned(16)));

static int module_getchar(void) {
    static u8 fallback_seq[4];
    static u8 fallback_pos, fallback_len;
    u8 *seq = fallback_seq;
    u8 *seq_pos = &fallback_pos;
    u8 *seq_len = &fallback_len;
    int has_task = scheduler_active && current_task > 0 && current_task < task_cap;
    if (has_task) {
        if (tasks[current_task].stdio_in_pipe != 0) {
            u8 b = 0;
            int r = pipe_block_op((int)tasks[current_task].stdio_in_pipe - 1, 0, &b, 1);
            return (r == 1) ? (int)b : -1;
        }
        if (tasks[current_task].bg)
            return -1;
        seq = tasks[current_task].esc_seq;
        seq_pos = &tasks[current_task].esc_pos;
        seq_len = &tasks[current_task].esc_len;
    }
    for (;;) {
        if (*seq_pos < *seq_len)
            return (int)seq[(*seq_pos)++];
        if (gui_canvas_keyboard()) {
            sched_yield();
            continue;
        }
        int cid = current_console_id();
        if (cid < 0 || cid >= kbd_console_count)
            cid = 0;
        while (kbd_tail[cid] != kbd_head[cid]) {
            u16 kev = kbd_buf[cid][kbd_tail[cid]];
            kbd_tail[cid] = (u16)((kbd_tail[cid] + 1u) & KBD_BUF_MASK);
            if (KBD_EV_IS_UP(kev))
                continue;
            u8 ch = KBD_EV_KEY(kev);
            if (ch >= 0xF1 && ch <= 0xF6)
                continue;
            if (ch == KEY_PGUP || ch == KEY_PGDN)
                continue;

            *seq_len = 0;
            *seq_pos = 0;
            seq[0] = 27;
            seq[1] = '[';
            if (ch == KEY_UP) {
                seq[2] = 'A'; *seq_len = 3;
            } else if (ch == KEY_DOWN) {
                seq[2] = 'B'; *seq_len = 3;
            } else if (ch == KEY_RIGHT) {
                seq[2] = 'C'; *seq_len = 3;
            } else if (ch == KEY_LEFT) {
                seq[2] = 'D'; *seq_len = 3;
            } else if (ch == KEY_HOME) {
                seq[2] = 'H'; *seq_len = 3;
            } else if (ch == KEY_END) {
                seq[2] = 'F'; *seq_len = 3;
            } else if (ch == KEY_DEL) {
                seq[2] = '3'; seq[3] = '~'; *seq_len = 4;
            } else {
                return (int)ch;
            }
            *seq_pos = 1;
            return (int)seq[0];
        }
        module_wait_key(cid);
    }
}

/* M20: up to four independent shared read-only module images.  A slot is in
 * use while phys != 0; tasks[].shared_ro stores the 1-based slot index so a
 * zero-initialised task naturally means "no shared mapping".  refs counts
 * live tasks; a slot with refs == 0 may be reused for another module. */
#define SHARED_RO_SLOTS 4
struct shared_ro_slot {
    char name[16];
    u32 phys;
    u32 pages;
    u32 image;
    u32 refs;
    /* Fingerprint of the cached bytes: name+image alone let a same-sized
     * C:/APP.MEX share the pages of a running D:/APP.MEX, or of a rebuilt
     * file that happens to have the same name and sizes. */
    u32 hash;
};
static struct shared_ro_slot shared_ro_slots[SHARED_RO_SLOTS];
static int name16_eq(const char *a, const char *b);

static void wake_fdc_tasks(void) {
    for (int t = 0; t < task_cap; t++) {
        if (tasks[t].state == TASK_BLOCKED && tasks[t].wait_fdc) {
            tasks[t].wait_fdc = 0;
            tasks[t].sleep_until = 0;
            tasks[t].state = TASK_READY;
        }
    }
}

void kernel_fdc_wake(void) {
    wake_fdc_tasks();
}

static kmutex_t k_fdc_mtx = KMUTEX_INIT;
static kmutex_t k_ata_mtx = KMUTEX_INIT;
static kmutex_t k_net_mtx = KMUTEX_INIT;
/* Serialises the BIG_CODE_PHYS staging window.  KMUTEX_INIT like the others: a
 * zeroed kmutex has owner == 0, so task 0 would look like it already held it
 * and any other task would wait forever; it is in k_all_mutexes[] so a task
 * dying while staging does not leave it held. */
static kmutex_t k_mod_mtx = KMUTEX_INIT;

static kmutex_t *k_all_mutexes[4] = {
    &k_fdc_mtx,
    &k_ata_mtx,
    &k_net_mtx,
    &k_mod_mtx
};

static void kmutex_wake_waiter(kmutex_t *m) {
    for (int t = 0; t < task_cap; t++) {
        if (tasks[t].state == TASK_BLOCKED && tasks[t].wait_mutex == m) {
            tasks[t].wait_mutex = 0;
            tasks[t].state = TASK_READY;
            break;
        }
    }
}

static int kmutex_lock(kmutex_t *m) {
    if (!m || current_task < 0 || current_task >= task_cap)
        return 0;
    for (;;) {
        u32 flags = irq_save_flags();
        if (m->owner < 0 || m->owner == current_task) {
            m->owner = current_task;
            m->depth++;
            m->acquires++;
            if (m->trace) {
                serial_puts(current_task == 0 ? "T0 ACQUIRED\r\n" :
                            "LOCK ACQ pid ");
                if (current_task != 0)
                    serial_u32(tasks[current_task].pid);
                serial_puts("\r\n");
            }
            irq_restore_flags(flags);
            return 1;
        }
        if (current_task == 0) {
            m->contends++;
            if (m->trace) {
                serial_puts("T0 CONTEND owner ");
                serial_u32(tasks[m->owner].pid);
                serial_puts("\r\n");
            }
        }
        tasks[current_task].wait_mutex = m;
        tasks[current_task].state = TASK_BLOCKED;
        if (!sched_block_current()) {
            tasks[current_task].wait_mutex = 0;
            tasks[current_task].state = TASK_READY;
            irq_restore_flags(flags);
            if (current_task == 0) {
                __asm__ __volatile__("sti");
                __asm__ __volatile__("pause");
                continue;
            }
            return 0;
        }
        irq_restore_flags(flags);
    }
}

static int kmutex_trylock(kmutex_t *m) {
    if (!m || current_task < 0 || current_task >= task_cap)
        return 0;
    u32 flags = irq_save_flags();
    if (m->owner < 0 || m->owner == current_task) {
        m->owner = current_task;
        m->depth++;
        m->acquires++;
        irq_restore_flags(flags);
        return 1;
    }
    irq_restore_flags(flags);
    return 0;
}

static void kmutex_unlock(kmutex_t *m) {
    if (!m)
        return;
    u32 flags = irq_save_flags();
    if (m->owner == current_task) {
        if (m->depth > 0)
            m->depth--;
        if (m->depth == 0) {
            if (m->trace) {
                serial_puts("LOCK REL pid ");
                serial_u32(tasks[current_task].pid);
                serial_puts("\r\n");
            }
            m->owner = -1;
            kmutex_wake_waiter(m);
        }
    }
    irq_restore_flags(flags);
}

static void kmutex_release_owner(kmutex_t *m, int slot) {
    if (!m)
        return;
    u32 flags = irq_save_flags();
    if (m->owner == slot) {
        m->owner = -1;
        m->depth = 0;
        kmutex_wake_waiter(m);
    }
    irq_restore_flags(flags);
}

static void kmutex_release_task_all(int slot) {
    for (u32 i = 0; i < (u32)(sizeof(k_all_mutexes) / sizeof(k_all_mutexes[0])); i++)
        kmutex_release_owner(k_all_mutexes[i], slot);
}

void kernel_fdc_trace(int on) { k_fdc_mtx.trace = on ? 1u : 0u; }
u32 kernel_fdc_owner(void) { return k_fdc_mtx.owner > 0 ? tasks[k_fdc_mtx.owner].pid : 0; }
u32 kernel_fdc_contends(void) { return k_fdc_mtx.contends; }
int kernel_fdc_lock(void) { return kmutex_lock(&k_fdc_mtx); }
void kernel_fdc_unlock(void) { kmutex_unlock(&k_fdc_mtx); }
void kernel_fdc_release_owner(int slot) { kmutex_release_owner(&k_fdc_mtx, slot); }

int kernel_ata_lock(void) { return kmutex_lock(&k_ata_mtx); }
void kernel_ata_unlock(void) { kmutex_unlock(&k_ata_mtx); }

/* Serialises the BIG_CODE_PHYS staging window.  Staging runs with interrupts
 * enabled (the disk drivers need them), so two tasks spawning at once would
 * otherwise load their images into the same buffer and launch from whichever
 * wrote last. */
static int kernel_mod_lock(void) { return kmutex_lock(&k_mod_mtx); }
static void kernel_mod_unlock(void) { kmutex_unlock(&k_mod_mtx); }

static int kernel_net_lock(void) { return kmutex_lock(&k_net_mtx); }
static int kernel_net_trylock(void) { return kmutex_trylock(&k_net_mtx); }
static void kernel_net_unlock(void) { kmutex_unlock(&k_net_mtx); }

void kernel_net_idle(void) {
    u32 flags = irq_save_flags();
    if (next_ready() >= 0) {
        sched_yield();
        irq_restore_flags(flags);
        return;
    }
    if (flags & 0x200u) {
        __asm__ __volatile__("sti");
        __asm__ __volatile__("hlt");
    } else {
        __asm__ __volatile__("pause");
    }
    irq_restore_flags(flags);
}

int kernel_fdc_wait(int ms) {
    if (!scheduler_active || current_task < 0 || current_task >= task_cap)
        return 0;
    u32 flags = irq_save_flags();
    if (!(flags & 0x200u)) {
        irq_restore_flags(flags);
        return 0;
    }
    tasks[current_task].wait_fdc = 1;
    tasks[current_task].sleep_until = ticks + (u32)(ms / 10 + 1);
    tasks[current_task].state = TASK_BLOCKED;
    if (!sched_block_current()) {
        tasks[current_task].wait_fdc = 0;
        tasks[current_task].sleep_until = 0;
        tasks[current_task].state = TASK_READY;
        irq_restore_flags(flags);
        return 0;
    }
    irq_restore_flags(flags);
    tasks[current_task].wait_fdc = 0;
    tasks[current_task].sleep_until = 0;
    return 1;
}

static void wake_kbd_tasks(int c) {
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state == TASK_BLOCKED && tasks[t].wait_kbd == (u8)(c + 1)) {
            tasks[t].wait_kbd = 0;
            tasks[t].state = TASK_READY;
        }
    }
}
static u32 next_pid = 1;
static u8 fpu_default[108];
static int fpu_default_ready;

static void fpu_task_default(u8 *dst) {
    if (!fpu_default_ready) {
        __asm__ __volatile__("fninit");
        __asm__ __volatile__("fsave %0" : "=m"(fpu_default));
        fpu_default_ready = 1;
    }
    for (int i = 0; i < 108; i++)
        dst[i] = fpu_default[i];
}

int kernel_current_task_slot(void) {
    if (scheduler_active && current_task >= 0 && current_task < task_cap)
        return current_task;
    return -1;
}

u32 kernel_current_pid(void) {
    if (scheduler_active && current_task >= 0 && current_task < task_cap)
        return tasks[current_task].pid;
    return 0;
}

u32 kernel_current_canvas_handle(void) {
    if (scheduler_active && current_task >= 0 && current_task < task_cap)
        return tasks[current_task].canvas_handle;
    return 0;
}

u32 kernel_current_modal_handle(void) {
    if (scheduler_active && current_task >= 0 && current_task < task_cap &&
        tasks[current_task].modal_depth > 0)
        return tasks[current_task].modal_stack[tasks[current_task].modal_depth - 1];
    return 0;
}

u32 kernel_modal_for_pid(u32 pid) {
    if (!pid)
        return 0;
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state != TASK_FREE && tasks[t].state != TASK_DONE &&
            tasks[t].pid == pid && tasks[t].modal_depth > 0)
            return tasks[t].modal_stack[tasks[t].modal_depth - 1];
    }
    return 0;
}

static void kernel_modal_push(int slot, u32 handle) {
    if (slot <= 0 || slot >= task_cap)
        return;
    if (tasks[slot].modal_depth >= 4u)
        return;
    tasks[slot].modal_stack[tasks[slot].modal_depth++] = handle;
}

static void kernel_modal_remove(u32 handle) {
    int t = current_task;
    if (t <= 0 || t >= task_cap)
        return;
    int d = tasks[t].modal_depth;
    for (int i = 0; i < d; i++) {
        if (tasks[t].modal_stack[i] != handle)
            continue;
        for (int j = i; j + 1 < d; j++)
            tasks[t].modal_stack[j] = tasks[t].modal_stack[j + 1];
        tasks[t].modal_depth--;
        return;
    }
}

/* A parent destroy recursively closes child modal windows; drop any handles
 * whose canvas is no longer open so the modal stack cannot keep blocking. */
static void kernel_modal_prune_current(void) {
    int t = current_task;
    if (t <= 0 || t >= task_cap)
        return;
    for (int i = (int)tasks[t].modal_depth - 1; i >= 0; i--) {
        if (gui_canvas_handle_ok(tasks[t].modal_stack[i]))
            continue;
        for (int j = i; j + 1 < (int)tasks[t].modal_depth; j++)
            tasks[t].modal_stack[j] = tasks[t].modal_stack[j + 1];
        tasks[t].modal_depth--;
    }
}

int kernel_task_console(void) {
    if (scheduler_active && current_task > 0 && current_task < task_cap)
        return tasks[current_task].console_id;
    return -1;
}

static int current_console_id(void) {
    if (scheduler_active && current_task >= 0 && current_task < task_cap) {
        u8 cid = tasks[current_task].console_id;
        return (cid < kbd_console_count) ? (int)cid : 0;
    }
    return gui_focused_console();
}

int scheduler_active_now(void) {
    return scheduler_active;
}

int kernel_runtime_busy(void) {
    return runtime_busy;
}

static int console_has_live_task(int cid);

int kernel_console_has_live(int cid) {
    return console_has_live_task(cid);
}

static int console_has_live_task(int cid) {
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state != TASK_FREE && tasks[t].state != TASK_DONE &&
            tasks[t].console_id == cid)
            return 1;
    }
    return 0;
}

#define MAX_FDS 32
struct fd_entry {
    u8 used;
    u8 kind;            /* 0 = MiniFS read-only, 1 = RAMFS, 2 = FAT32 */
    u8 writable;
    u8 append;
    u8 mount_idx;       /* index into vfs_mounts[] */
    u8 pad0;
    u16 ram_index;
    u32 start_lba;
    u32 size;
    u32 offset;
    char name[16];
    struct fat32_file fat;
};
_Static_assert(sizeof(struct fd_entry) * MAX_FDS <= 4096,
               "FD table must fit in one 4 KB page");


#define RAMFILE_INIT_CAP 32
struct kpipe {
    u32 phys;
    u32 owner_pid;   /* who may destroy or close it; 0 = unowned */
    u16 head, tail, count;
    u16 pad0;
    u32 readers;     /* read-end references = init_r + task held refs */
    u32 writers;     /* write-end references = init_w + task held refs */
    u32 gen;         /* bumped on free; stops stale blocked waiters */
    u8 init_r;       /* floating read ref created by reset, not yet taken */
    u8 init_w;       /* floating write ref created by reset, not yet taken */
    u8 used;
    u8 pad1;
};
static struct kpipe pipes[NPIPES];
/* Dynamic RAMFS: zero static BSS, grows file table and per-file page tables on demand. */
#define RAMFILE_MAX_PAGES 236
struct ramfile {
    u8 used;
    char name[16];
    u32 size;
    u64 *pages;
    u32 page_cap;
    u32 page_buf_pages;
};
static struct ramfile *ramfiles;
static int ramfile_cap;
static u32 ramfile_buf_pages;
static volatile u8 fs_snapshot_busy;
static int fs_sync_owner = -1;

static u64 task_kernel_pt[2][512] __attribute__((aligned(4096)));

/* Dynamically allocated E820 physical frame bitmaps (0 static BSS). */
static u32 *frame_bitmap;
static u32 *frame_alloc_bitmap;
static u32 frame_max_pages;
static u32 frame_total;
static u32 frame_used;
static u8 frames_ready;

/* Never modified while active: safe kernel mapping used during task setup. */
static u64 sched_safe_pdpt[4] __attribute__((aligned(32)));
static u64 sched_safe_pd0[512] __attribute__((aligned(4096)));
static u64 sched_safe_pt[2][512] __attribute__((aligned(4096)));
static u8 sched_safe_ready;

static void set_cr3(u32 value) {
    __asm__ __volatile__("mov %0, %%cr3" : : "r"(value));
}

static inline void frame_invlpg(u32 va) {
    __asm__ __volatile__("invlpg (%0)" : : "r"(va) : "memory");
}

static void *direct_ptr(u32 phys) {
    if (phys < LOW_POOL_END)
        return (void *)(DIRECT_BASE + (phys - DIRECT_PHYS_START));
    return (void *)(HIGH_BASE + phys);
}

/* Temporary HIGHMEM mapping window for physical pages >= LOWMEM_MAX (incl. >4 GiB). */
static void *kmap_page(u64 phys) {
    u64 base = phys & PAE_ADDR_MASK;
    if (base < LOWMEM_MAX)
        return direct_ptr((u32)base);
    u32 flags = irq_save_flags();
    u32 slot = KMAP_SLOTS;
    for (u32 i = 0; i < KMAP_SLOTS; i++) {
        if (!(kmap_used_mask & (1u << i))) {
            kmap_used_mask |= (1u << i);
            slot = i;
            break;
        }
    }
    if (slot == KMAP_SLOTS) {
        irq_restore_flags(flags);
        return 0;
    }
    u32 va = KMAP_BASE + (slot << 12);
    kmap_pt[slot] = base | 0x003ULL;
    frame_invlpg(va);
    irq_restore_flags(flags);
    return (void *)va;
}

static void kunmap_page(void *p) {
    u32 va = (u32)p;
    if (va < KMAP_BASE || va >= KMAP_BASE + (KMAP_SLOTS << 12))
        return;
    u32 slot = (va - KMAP_BASE) >> 12;
    u32 flags = irq_save_flags();
    kmap_pt[slot] = 0;
    frame_invlpg(va);
    kmap_used_mask &= ~(1u << slot);
    irq_restore_flags(flags);
}

static void frame_init(void) {
    if (frames_ready)
        return;

    for (u32 t = 0; t < LOW_DIRECT_PT_COUNT; t++) {
        for (u32 i = 0; i < 512; i++) {
            u32 phys = DIRECT_PHYS_START + (t << 21) + (i << 12);
            direct_pt[t][i] = (u64)phys | 0x003ULL;
        }
    }

    frame_total = 0;
    frame_used = 0;

    volatile u32 *magic = (volatile u32 *)0x1800u;
    volatile u16 *version = (volatile u16 *)0x1804u;
    volatile u16 *status = (volatile u16 *)0x1806u;
    volatile u16 *count = (volatile u16 *)0x1808u;
    volatile u16 *stride = (volatile u16 *)0x180Au;
    int n = 0;
    if (*magic == 0x414D454Du && *version == 1 &&
        (*status == 1 || *status == 2) && *stride == 24) {
        n = *count;
        if (n > 64) n = 64;
    }
    memmap_entry entries[64];
    u64 top_phys = (u64)LOW_POOL_END;
    for (int i = 0; i < n; i++) {
        volatile u32 *e = (volatile u32 *)(0x5000u + (u32)i * 24u);
        entries[i].base_lo = e[0];
        entries[i].base_hi = e[1];
        entries[i].len_lo = e[2];
        entries[i].len_hi = e[3];
        entries[i].type = e[4];
        if (entries[i].type == 1) {
            u64 base = ((u64)entries[i].base_hi << 32) | entries[i].base_lo;
            u64 len  = ((u64)entries[i].len_hi  << 32) | entries[i].len_lo;
            if (len > 0 && base < MAX_PHYS_PAE) {
                u64 end = base + len;
                if (end < base || end > MAX_PHYS_PAE)
                    end = MAX_PHYS_PAE;
                if (end > top_phys)
                    top_phys = end;
            }
        }
    }
    frame_max_pages = (((u32)(top_phys >> 12)) + 31u) & ~31u;
    if (frame_max_pages > MAX_FRAME_PAGES)
        frame_max_pages = MAX_FRAME_PAGES;
    u32 bm_words = (frame_max_pages + 31u) / 32u;
    u32 bm_pages = (bm_words * 4u + 4095u) / 4096u;
    u32 bm_phys = FRAME_POOL_START;
    frame_bitmap = (u32 *)direct_ptr(bm_phys);
    frame_alloc_bitmap = (u32 *)direct_ptr(bm_phys + bm_pages * 0x1000u);
    for (u32 i = 0; i < bm_words; i++)
        frame_alloc_bitmap[i] = 0;
    frame_total = memmap_build(frame_bitmap, frame_max_pages,
                               (bm_phys / 0x1000u) + bm_pages * 2u, entries, n);
    if (frame_total == 0)
        serial_puts("[mm] no usable E820 memory\n");

    /* Optional "MRAM" Ramdisk MiniFS reservation (CD/USB/UEFI boot). */
    const volatile struct mram_boot_info *mi =
        (const volatile struct mram_boot_info *)MRAM_BOOT_ADDR;
    if (mi->magic[0] == 'M' && mi->magic[1] == 'R' &&
        mi->magic[2] == 'A' && mi->magic[3] == 'M' &&
        (mi->phys_base & 0xFFFu) == 0u &&
        mi->byte_len >= 512u && (mi->byte_len & 511u) == 0u &&
        mi->byte_len <= 16u * 1024u * 1024u &&
        mi->phys_base >= 0x00400000u &&
        (u64)mi->phys_base + (u64)mi->byte_len <= LOWMEM_MAX) {
        u32 bm_end = bm_phys + bm_pages * 2u * 0x1000u;
        u32 mr_end = mi->phys_base + mi->byte_len;
        int overlap_bm = !(mr_end <= bm_phys || mi->phys_base >= bm_end);
        const u8 *hdr = (const u8 *)(HIGH_BASE + mi->phys_base);
        if (!overlap_bm && hdr[0] == 'M' && hdr[1] == 'F' &&
            hdr[2] == 'S' && hdr[3] == '1') {
            mram_active = 1;
            mram_phys_base = mi->phys_base;
            mram_byte_len = mi->byte_len;
            mram_base_lba = mi->base_lba;
            mram_flags = mi->flags;
            u32 first_pg = mram_phys_base >> 12;
            u32 last_pg = (mram_phys_base + mram_byte_len + 0xFFFu) >> 12;
            if (last_pg > frame_max_pages)
                last_pg = frame_max_pages;
            for (u32 pg = first_pg; pg < last_pg; pg++) {
                u32 mask = 1u << (pg & 31u);
                if (!(frame_bitmap[pg >> 5] & mask)) {
                    frame_bitmap[pg >> 5] |= mask;
                    if (frame_total > 0)
                        frame_total--;
                }
            }
            serial_puts("[mram] phys=");
            serial_u32(mram_phys_base);
            serial_puts(" len=");
            serial_u32(mram_byte_len);
            serial_puts(" lba=");
            serial_u32(mram_base_lba);
            serial_puts(" flags=");
            serial_u32(mram_flags);
            serial_puts("\r\n");
        }
    }
    frames_ready = 1;
}

static u32 frame_fail_after;
void kernel_mem_fail_after(u32 n) { frame_fail_after = n; }

static u64 frame_alloc_from64(u32 pages, u32 first_page, u32 last_page) {
    u32 flags = irq_save_flags();
    if (frame_fail_after) {
        if (frame_fail_after == 1) {
            frame_fail_after = 0;
            irq_restore_flags(flags);
            return 0;
        }
        frame_fail_after--;
    }
    if (pages == 0 || pages > frame_total - frame_used) {
        irq_restore_flags(flags);
        return 0;
    }
    if (last_page > frame_max_pages)
        last_page = frame_max_pages;
    if (first_page >= last_page) {
        irq_restore_flags(flags);
        return 0;
    }
    u32 start = frame_find_run_from(frame_bitmap, last_page, pages,
                                    first_page);
    if (start == 0xFFFFFFFFu || start + pages > last_page) {
        irq_restore_flags(flags);
        return 0;
    }
    for (u32 j = 0; j < pages; j++) {
        u32 bit = start + j;
        frame_bitmap[bit / 32] |= (1u << (bit % 32));
        frame_alloc_bitmap[bit / 32] |= (1u << (bit % 32));
        u64 phys = (u64)bit << 12;
        if (phys >= (u64)DIRECT_PHYS_START && phys < (u64)LOW_POOL_END) {
            u32 idx = ((u32)phys - DIRECT_PHYS_START) >> 12;
            u64 *pte = &direct_pt[idx >> 9][idx & 511u];
            if (!(*pte & 1ULL)) {
                *pte = phys | 0x003ULL;
                frame_invlpg(DIRECT_BASE + ((u32)phys - DIRECT_PHYS_START));
            }
        }
    }
    frame_used += pages;
    irq_restore_flags(flags);
    return (u64)start << 12;
}

/* Always returns a 32-bit LOWMEM physical address (< LOWMEM_MAX = 2.5 GiB). */
static u32 frame_alloc_pages(u32 pages) {
    u32 hi_end = frame_max_pages < LOWMEM_MAX_PAGES ? frame_max_pages : LOWMEM_MAX_PAGES;
    u64 p = frame_alloc_from64(pages, HIGH_POOL_START >> 12, hi_end);
    if (!p)
        p = frame_alloc_from64(pages, FRAME_POOL_START >> 12, LOW_POOL_END >> 12);
    return (u32)p;
}

/* Prefers HIGHMEM (>= LOWMEM_MAX, incl. >4 GiB) before falling back to LOWMEM. */
static u64 frame_alloc_any_pages(u32 pages) {
    u64 p = 0;
    if (frame_max_pages > LOWMEM_MAX_PAGES)
        p = frame_alloc_from64(pages, LOWMEM_MAX_PAGES, frame_max_pages);
    if (!p)
        p = (u64)frame_alloc_pages(pages);
    return p;
}

static u32 frame_alloc_low_pages(u32 pages) {
    return (u32)frame_alloc_from64(pages, FRAME_POOL_START >> 12,
                                   LOW_POOL_END >> 12);
}

static void frame_free_pages64(u64 base, u32 pages) {
    if (pages == 0 || (base & 0xFFFULL) || base >= MAX_PHYS_PAE)
        return;
    u32 flags = irq_save_flags();
    u32 start = (u32)(base >> 12);
    if (start + pages > frame_max_pages) {
        irq_restore_flags(flags);
        return;
    }
    for (u32 j = 0; j < pages; j++) {
        u32 bit = start + j;
        if (!(frame_bitmap[bit / 32] & (1u << (bit % 32))) ||
            !(frame_alloc_bitmap[bit / 32] & (1u << (bit % 32)))) {
            irq_restore_flags(flags);
            return;
        }
    }
    for (u32 j = 0; j < pages; j++) {
        u32 bit = start + j;
        frame_bitmap[bit / 32] &= ~(1u << (bit % 32));
        frame_alloc_bitmap[bit / 32] &= ~(1u << (bit % 32));
    }
    frame_used -= pages;
    irq_restore_flags(flags);
}

static void frame_free_pages(u32 base, u32 pages) {
    frame_free_pages64((u64)base, pages);
}

static void frame_zero64(u64 phys, u32 pages) {
    if (phys + ((u64)pages << 12) <= LOWMEM_MAX) {
        u8 *p = (u8 *)direct_ptr((u32)phys);
        for (u32 i = 0; i < pages * 0x1000u; i++)
            p[i] = 0;
        return;
    }
    for (u32 pg = 0; pg < pages; pg++) {
        u8 *p = (u8 *)kmap_page(phys + ((u64)pg << 12));
        if (p) {
            for (u32 i = 0; i < 4096u; i++)
                p[i] = 0;
            kunmap_page(p);
        }
    }
}

static void frame_zero(u32 phys, u32 pages) {
    frame_zero64((u64)phys, pages);
}

u32 kernel_free_frames(void) {
    return frame_total - frame_used;
}

u32 kernel_total_frames(void) {
    return frame_total;
}

/* Map a 64-bit physical PCI MMIO BAR region into the shared uncacheable
 * 2 MiB PAE MMIO window (0xE2000000..0xE21FFFFF). */
void *kernel_mmio_map(u64 phys, u32 bytes) {
    if (bytes == 0u || phys >= 0x0008000000000000ULL)
        return 0;
    u64 page_base = phys & PAE_ADDR_MASK;
    u32 page_off = (u32)(phys & 0xFFFULL);
    u64 pages64 = ((u64)page_off + (u64)bytes + 0xFFFULL) >> 12;
    if (pages64 == 0ULL || pages64 > (u64)(MMIO_MAX_PAGES - mmio_next_slot))
        return 0;
    u32 pages = (u32)pages64;
    u32 slot = mmio_next_slot;
    mmio_next_slot += pages;
    for (u32 i = 0; i < pages; i++) {
        u64 pa = page_base + ((u64)i << 12);
        mmio_pt[slot + i] = pa | 0x01BULL; /* Present | RW | PWT | PCD */
        frame_invlpg(MMIO_BASE + ((slot + i) << 12));
    }
    return (void *)(MMIO_BASE + (slot << 12) + page_off);
}

/* Allocate physically contiguous zeroed 32-bit DMA pages (< LOWMEM_MAX). */
void *kernel_dma_alloc_low(u32 pages, u32 *out_phys) {
    if (pages == 0u)
        return 0;
    u32 phys = frame_alloc_low_pages(pages);
    if (!phys)
        phys = frame_alloc_pages(pages);
    if (!phys)
        return 0;
    frame_zero(phys, pages);
    if (out_phys)
        *out_phys = phys;
    return direct_ptr(phys);
}

u32 kernel_ticks(void) {
    return ticks;
}

static int task_guard_pte(u8 *base, int present);

int kernel_mem_selftest(void) {
    u32 initial = kernel_free_frames();
    u32 pages[64];
    u32 allocated = 0;
    int unique_ok = 1;
    for (u32 i = 0; i < 64; i++) {
        u32 p = frame_alloc_pages(1);
        if (!p)
            break;
        for (u32 j = 0; j < allocated; j++)
            if (pages[j] == p)
                unique_ok = 0;
        pages[allocated++] = p;
        u8 *v = (u8 *)direct_ptr(p);
        *(u32 *)v = 0xA5A50000u | i;
        *(u32 *)(v + 4092) = 0x5A5A0000u | i;
    }
    int data_ok = 1;
    for (u32 i = 0; i < allocated; i++) {
        u8 *v = (u8 *)direct_ptr(pages[i]);
        if (*(u32 *)v != (0xA5A50000u | i) ||
            *(u32 *)(v + 4092) != (0x5A5A0000u | i))
            data_ok = 0;
    }
    for (u32 i = 0; i < allocated; i++)
        frame_free_pages(pages[i], 1);
    u32 after_first_free = kernel_free_frames();
    if (allocated)
        frame_free_pages(pages[0], 1); /* must be rejected */
    if (kernel_free_frames() != after_first_free)
        data_ok = 0;

    u32 high_ok = 0;
    u32 high = frame_alloc_pages(2049);
    if (high) {
        u32 last = high + 2048u * 0x1000u;
        if (last >= 0x01000000u) {
            u8 *v = (u8 *)direct_ptr(last);
            *(u32 *)v = 0xC001D00Du;
            high_ok = *(u32 *)v == 0xC001D00Du;
        }
        frame_free_pages(high, 2049);
    }

    u32 high512_ok = 1;
    if (frame_max_pages > (0x20000000u >> 12)) {
        high512_ok = 0;
        u64 hp = frame_alloc_from64(1, 0x20000000u >> 12,
                                    frame_max_pages < LOWMEM_MAX_PAGES
                                        ? frame_max_pages : LOWMEM_MAX_PAGES);
        if (hp) {
            u8 *v = (u8 *)direct_ptr((u32)hp);
            *(u32 *)v = 0x51200000u;
            high512_ok = *(u32 *)v == 0x51200000u;
            frame_free_pages64(hp, 1);
        }
    }

    /* PAE >4 GiB HIGHMEM kmap selftest when RAM above 4 GiB is present. */
    u32 pae4g_ok = 1;
    if (frame_max_pages > 0x100000u) {
        pae4g_ok = 0;
        u64 p4g = frame_alloc_from64(1, 0x100000u, frame_max_pages);
        if (p4g >= 0x100000000ULL) {
            u8 *v = (u8 *)kmap_page(p4g);
            if (v) {
                *(u32 *)v = 0x4A340000u;
                *(u32 *)(v + 4092) = 0xCAFE4000u;
                pae4g_ok = (*(u32 *)v == 0x4A340000u &&
                            *(u32 *)(v + 4092) == 0xCAFE4000u);
                kunmap_page(v);
            }
            frame_free_pages64(p4g, 1);
        }
    }

    u32 guard_ok = 0, cr3_before = 0, cr3_after = 0;
    u32 gp = frame_alloc_low_pages(1);
    if (gp) {
        __asm__ __volatile__("mov %%cr3, %0" : "=r"(cr3_before));
        u8 *gv = (u8 *)direct_ptr(gp);
        if (task_guard_pte(gv, 0)) {
            u32 idx = (gp - DIRECT_PHYS_START) >> 12;
            u32 cleared = !(direct_pt[idx >> 9][idx & 511u] & 1ULL);
            if (task_guard_pte(gv, 1)) {
                u32 restored_pte = (u32)(direct_pt[idx >> 9][idx & 511u] & 1ULL);
                guard_ok = cleared && restored_pte;
            }
        }
        __asm__ __volatile__("mov %%cr3, %0" : "=r"(cr3_after));
        cr3_before = cr3_before == cr3_after;
        frame_free_pages(gp, 1);
    }
    u32 restored = kernel_free_frames();
    char buf[96];
    char *p = buf;
    const char *s = "initial=";
    while (*s) *p++ = *s++;
    u32 vals[4] = { initial, allocated, restored,
                    (unique_ok && data_ok && high_ok && high512_ok &&
                     pae4g_ok && guard_ok && cr3_before) };
    for (int k = 0; k < 4; k++) {
        char tmp[12];
        int n = 0;
        u32 v = vals[k];
        if (!v) tmp[n++] = '0';
        while (v) { tmp[n++] = (char)('0' + v % 10); v /= 10; }
        while (n) *p++ = tmp[--n];
        if (k == 0) { *p++=' '; *p++='a'; *p++='l'; *p++='l'; *p++='o'; *p++='c'; *p++='='; }
        if (k == 1) { *p++=' '; *p++='r'; *p++='e'; *p++='s'; *p++='t'; *p++='='; }
        if (k == 2) { *p++=' '; *p++='o'; *p++='k'; *p++='='; }
    }
    *p = 0;
    gui_sys_print("MEMTEST ");
    gui_sys_print(buf);
    gui_sys_print("\n");
    serial_puts("MEMTEST ");
    serial_puts(buf);
    serial_puts("\r\n");
    return allocated == 64 && unique_ok && data_ok && restored == initial;
}

/* Used by the GUI for large optional buffers after paging/direct-map init. */
void *kernel_alloc_pages_zero(u32 pages) {
    u32 phys = frame_alloc_pages(pages);
    if (!phys)
        return 0;
    frame_zero(phys, pages);
    return direct_ptr(phys);
}

void kernel_free_pages_ptr(void *p, u32 pages) {
    if (!p || (u32)p < HIGH_BASE)
        return;
    u32 v = (u32)p;
    u32 phys;
    if (v >= DIRECT_BASE)
        phys = DIRECT_PHYS_START + (v - DIRECT_BASE);
    else
        phys = v - HIGH_BASE;
    frame_free_pages(phys, pages);
}

static void *kernel_alloc_low_pages_zero(u32 pages) {
    u32 phys = frame_alloc_low_pages(pages);
    if (!phys)
        return 0;
    frame_zero(phys, pages);
    return direct_ptr(phys);
}

static void task_system_init(void) {
    if (!sched_safe_ready) {
        for (u32 t = 0; t < LOW_DIRECT_PT_COUNT; t++) {
            for (u32 i = 0; i < 512; i++) {
                u32 phys = DIRECT_PHYS_START + (t << 21) + (i << 12);
                direct_pt[t][i] = (u64)phys | 0x003ULL;
            }
        }
        init_shared_pae_pds();
        for (u32 i = 0; i < 512; i++) {
            sched_safe_pt[0][i] = (u64)(i * 0x1000u) | 0x003ULL;
            sched_safe_pt[1][i] = (u64)(0x200000u + i * 0x1000u) | 0x003ULL;
            sched_safe_pd0[i] = 0;
        }
        sched_safe_pd0[0] = (u64)(u32)sched_safe_pt[0] | 0x003ULL;
        sched_safe_pd0[1] = (u64)(u32)sched_safe_pt[1] | 0x003ULL;
        sched_safe_pdpt[0] = (u64)(u32)sched_safe_pd0 | 0x001ULL;
        sched_safe_pdpt[1] = (u64)(u32)kern_pd1 | 0x001ULL;
        sched_safe_pdpt[2] = (u64)(u32)kern_pd2 | 0x001ULL;
        sched_safe_pdpt[3] = (u64)(u32)kern_pd3 | 0x001ULL;
        enable_pae();
        sched_safe_ready = 1;
    }
    set_cr3((u32)sched_safe_pdpt);

    for (u32 i = 0; i < 512; i++) {
        task_kernel_pt[0][i] = (u64)(i * 0x1000u) | 0x003ULL;
        task_kernel_pt[1][i] = (u64)(0x200000u + i * 0x1000u) | 0x003ULL;
    }

    u32 cr0;
    __asm__ __volatile__("mov %%cr0, %0" : "=r"(cr0));
    if (!(cr0 & 0x80000000u)) {
        cr0 |= 0x80000000u;
        __asm__ __volatile__("mov %0, %%cr0" : : "r"(cr0));
    }
    frame_init();
}

static u64 user_unmap_page(int slot, u32 va);
static void user_maybe_free_table(int slot, u32 va);

static void task_free_heap(int slot) {
    for (u32 i = 0; i < tasks[slot].vm->heap_pages; i++) {
        u32 va = HEAP_VIRT_BASE + i * 0x1000u;
        u64 phys = user_unmap_page(slot, va);
        if (phys)
            frame_free_pages64(phys, 1);
        user_maybe_free_table(slot, va);
    }
    tasks[slot].vm->heap_pages = 0;
    tasks[slot].vm->heap_phys = 0;
}

static void task_tables_grow(void) {
    int ncap = task_cap ? task_cap * 2 : TASK_INIT_CAP;
    u32 bytes = (u32)(ncap * sizeof(struct task));
    u32 pages = (bytes + 4095u) / 4096u;
    struct task *nt = (struct task *)kernel_alloc_pages_zero(pages);
    if (!nt)
        return;
    u32 flags;
    __asm__ __volatile__("pushf; pop %0; cli" : "=r"(flags));
    int old_cap = task_cap;
    struct task *old = tasks;
    for (int i = 0; i < old_cap; i++)
        nt[i] = old[i];
    tasks = nt;
    task_cap = ncap;
    if (old)
        kernel_free_pages_ptr(old,
            ((u32)(old_cap * sizeof(struct task)) + 4095u) / 4096u);
    irq_restore_flags(flags);
}

static void task_tables_init(void) {
    if (task_cap)
        return;
    task_tables_grow();
}

static int task_alloc_slot(void) {
    task_tables_init();
    for (int t = 1; t < task_cap; t++)
        if (tasks[t].state == TASK_FREE) {
            tasks[t].canvas_handle = 0;
            return t;
        }
    int old = task_cap;
    task_tables_grow();
    return task_cap > old ? old : -1;
}

static inline void brk_invlpg(u32 va);

static u64 *user_pte_ptr(int slot, u32 va) {
    u32 pde = va >> 21;
    if (slot < 0 || slot >= task_cap || !tasks[slot].vm || !tasks[slot].vm->pd ||
        pde < USER_PAE_PDE_START || pde > USER_PAE_PDE_END)
        return 0;
    u64 pde_val = tasks[slot].vm->pd[pde];
    if (!(pde_val & 1ULL))
        return 0;
    u64 *pt = (u64 *)direct_ptr((u32)(pde_val & PAE_ADDR_MASK));
    return &pt[(va >> 12) & 511u];
}

static u64 user_pte_get(int slot, u32 va) {
    u64 *pte = user_pte_ptr(slot, va);
    return pte ? *pte : 0;
}

static int user_write_u8(int slot, u32 va, u8 val) {
    u64 pte = user_pte_get(slot, va);
    if (!(pte & 1ULL))
        return 0;
    u8 *pg = (u8 *)kmap_page(pte & PAE_ADDR_MASK);
    if (!pg)
        return 0;
    pg[va & 0xFFFu] = val;
    kunmap_page(pg);
    return 1;
}

static int user_write_u32(int slot, u32 va, u32 val) {
    u64 pte = user_pte_get(slot, va);
    if (!(pte & 1ULL))
        return 0;
    u8 *pg = (u8 *)kmap_page(pte & PAE_ADDR_MASK);
    if (!pg)
        return 0;
    *(u32 *)(pg + (va & 0xFFFu)) = val;
    kunmap_page(pg);
    return 1;
}

static int user_ensure_table(int slot, u32 va) {
    u32 pde = va >> 21;
    if (slot < 0 || slot >= task_cap || !tasks[slot].vm || !tasks[slot].vm->pd ||
        pde < USER_PAE_PDE_START || pde > USER_PAE_PDE_END)
        return 0;
    if (tasks[slot].vm->pd[pde] & 1ULL)
        return 1;
    u32 phys = frame_alloc_pages(1);
    if (!phys)
        return 0;
    frame_zero(phys, 1);
    tasks[slot].vm->pd[pde] = (u64)phys | 0x007ULL;
    return 1;
}

static int user_map_page(int slot, u32 va, u64 phys, u32 flags) {
    if (va < BIG_USER_CODE || va >= USER_END ||
        !user_ensure_table(slot, va))
        return 0;
    u64 *pte = user_pte_ptr(slot, va);
    if (!pte)
        return 0;
    *pte = (phys & PAE_ADDR_MASK) | (u64)flags;
    if (slot == current_task)
        brk_invlpg(va);
    return 1;
}

static u64 user_unmap_page(int slot, u32 va) {
    u64 *pte = user_pte_ptr(slot, va);
    if (!pte)
        return 0;
    u64 phys = *pte & PAE_ADDR_MASK;
    if (!(*pte & 1ULL))
        return 0;
    *pte = 0;
    if (slot == current_task)
        brk_invlpg(va);
    return phys;
}

static void user_maybe_free_table(int slot, u32 va) {
    u32 pde = va >> 21;
    if (slot < 0 || slot >= task_cap || !tasks[slot].vm || !tasks[slot].vm->pd ||
        pde < USER_PAE_PDE_START || pde > USER_PAE_PDE_END)
        return;
    u64 pde_val = tasks[slot].vm->pd[pde];
    if (!(pde_val & 1ULL))
        return;
    u32 phys = (u32)(pde_val & PAE_ADDR_MASK);
    u64 *pt = (u64 *)direct_ptr(phys);
    for (int i = 0; i < 512; i++)
        if (pt[i] & 1ULL)
            return;
    tasks[slot].vm->pd[pde] = 0;
    if (slot == current_task)
        brk_invlpg(va & 0xFFE00000u);
    if (phys)
        frame_free_pages(phys, 1);
}

static void free_user_range(int slot, u32 va, u32 pages) {
    for (u32 i = 0; i < pages; i++) {
        u64 p = user_unmap_page(slot, va + i * 0x1000u);
        if (p)
            frame_free_pages64(p, 1);
        user_maybe_free_table(slot, va + i * 0x1000u);
    }
}

static void user_free_tables(int slot) {
    if (!tasks[slot].vm || !tasks[slot].vm->pd)
        return;
    for (u32 pde = USER_PAE_PDE_START; pde <= USER_PAE_PDE_END; pde++) {
        u64 pde_val = tasks[slot].vm->pd[pde];
        if (pde_val & 1ULL) {
            u32 phys = (u32)(pde_val & PAE_ADDR_MASK);
            tasks[slot].vm->pd[pde] = 0;
            if (slot == current_task)
                brk_invlpg(pde << 21);
            frame_free_pages(phys, 1);
        }
    }
}

static int task_fill_pd(int slot) {
    /* 2 contiguous LOWMEM pages: page 0 = pd0[512], page 1 = pdpt[4]. */
    u32 pd_phys = frame_alloc_pages(2);
    if (!pd_phys)
        return 0;
    frame_zero(pd_phys, 2);
    tasks[slot].vm->pd = (u64 *)direct_ptr(pd_phys);
    tasks[slot].vm->pd_phys = pd_phys;
    tasks[slot].vm->pd[0] = (u64)(u32)task_kernel_pt[0] | 0x003ULL;
    tasks[slot].vm->pd[1] = (u64)(u32)task_kernel_pt[1] | 0x003ULL;
    u64 *pdpt = (u64 *)direct_ptr(pd_phys + 0x1000u);
    pdpt[0] = (u64)pd_phys | 0x001ULL;
    pdpt[1] = (u64)(u32)kern_pd1 | 0x001ULL;
    pdpt[2] = (u64)(u32)kern_pd2 | 0x001ULL;
    pdpt[3] = (u64)(u32)kern_pd3 | 0x001ULL;
    return 1;
}

/* Stage A: address-space objects.  vm_alloc is called by the two low-level
 * task creators (task_create / task_create_big_ex) right after a slot has
 * been allocated.  The vmspace owns every page-table/code/stack/heap field
 * that used to live in struct task; the task holds one reference until its
 * slot is retired (or a failed creation aborts the slot). */
static int vm_alloc(int slot) {
    if (slot <= 0 || slot >= task_cap || tasks[slot].vm)
        return 0;
    /* One zeroed kernel page holds the vmspace.  Allocation is bounded only
     * by the free-frame pool (the object is returned in vm_put_slot when the
     * last reference goes away); there is no fixed number of address spaces. */
    struct vmspace *v = (struct vmspace *)kernel_alloc_pages_zero(1);
    if (!v)
        return 0;
    v->refs = 1;
    tasks[slot].vm = v;
    return 1;
}

/* Drop this slot's reference to its address space.  When the last reference
 * goes away all address-space resources are freed.  The slot must still point
 * at vm while the freeing runs: the page-table helpers resolve the page
 * directory through tasks[slot].vm.  The pointer is cleared before return.
 * Callers must not be preemptible. */
static void vm_put_slot(int slot) {
    struct vmspace *vm = tasks[slot].vm;
    if (!vm)
        return;
    if (vm->refs == 0) {        /* guard against a double put wrapping u16 */
        tasks[slot].vm = 0;
        return;
    }
    if (--vm->refs > 0) {
        tasks[slot].vm = 0;
        return;
    }
    if (vm->shared_ro >= 1 && vm->shared_ro <= SHARED_RO_SLOTS) {
        struct shared_ro_slot *sh = &shared_ro_slots[vm->shared_ro - 1];
        if (sh->refs)
            sh->refs--;
        if (!sh->refs && sh->phys) {
            frame_free_pages(sh->phys, sh->pages);
            sh->phys = 0;
            sh->pages = 0;
            sh->image = 0;
            sh->name[0] = 0;
        }
        vm->shared_ro = 0;
    }
    if (vm->code_phys)
        frame_free_pages(vm->code_phys, vm->code_pages);
    else if (vm->code_pages) {
        /* Large task: image/BSS pages are individually allocated, so walk
         * the private tail.  Shared RO pages are owned by shared_ro_slots. */
        for (u16 i = vm->code_ro_pages; i < vm->code_pages; i++) {
            u32 va = BIG_USER_CODE + (u32)i * 0x1000u;
            u64 p = user_unmap_page(slot, va);
            if (p)
                frame_free_pages64(p, 1);
            user_maybe_free_table(slot, va);
        }
    }
    if (vm->stack_va)
        free_user_range(slot, vm->stack_va, vm->stack_pages);
    task_free_heap(slot);
    user_free_tables(slot);
    if (vm->pd)
        kernel_free_pages_ptr(vm->pd, 2);
    vm->pd = 0;
    vm->pd_phys = 0;
    vm->cr3 = 0;
    vm->code_phys = 0;
    vm->stack_phys = 0;
    vm->heap_phys = 0;
    vm->code_pages = 0;
    vm->code_ro_pages = 0;
    vm->stack_pages = 0;
    vm->heap_pages = 0;
    vm->shared_ro = 0;
    vm->refs = 0;
    vm->pid = 0;
    tasks[slot].vm = 0;
    kernel_free_pages_ptr(vm, 1);   /* the vmspace object itself */
}

static void vbe_init(void) {
    const volatile struct vbe_boot_info *vi =
        (const volatile struct vbe_boot_info *)0x00000500u;
    const volatile struct vbe2_boot_info *v2 =
        (const volatile struct vbe2_boot_info *)0x00000500u;
    vbe_active = 0;
    vbe_bpp = 8;
    vbe_lfb = 0;
    vbe_pitch = 320;
    vbe_phys_base = 0x000A0000u;
    for (u32 k = 0; k < 8; k++)
        kern_pd3[VBE_PD3_INDEX + k] = 0;
    scr_w = 320;
    scr_h = 200;

    int is_vbe1 = (vi->magic[0] == 'V' && vi->magic[1] == 'B' &&
                   vi->magic[2] == 'E' && vi->magic[3] == '1');
    int is_vbe2 = (v2->magic[0] == 'V' && v2->magic[1] == 'B' &&
                   v2->magic[2] == 'E' && v2->magic[3] == '2');

    if (is_vbe1 || is_vbe2) {
        u16 w = is_vbe2 ? v2->width : vi->width;
        u16 h = is_vbe2 ? v2->height : vi->height;
        u16 raw_pitch = is_vbe2 ? v2->pitch : vi->pitch;
        u8 bpp = is_vbe2 ? v2->bpp : vi->bpp;
        u64 phys64 = is_vbe2
            ? (((u64)v2->phys_hi << 32) | (u64)v2->phys_lo)
            : (u64)vi->phys_base;
        u32 max_n2m = is_vbe2 ? 8u : 4u;

        if (w >= 640 && w <= 1280 && h >= 480 && h <= 1024 &&
            (bpp == 32 || bpp == 8) && phys64 >= 0x00100000ULL &&
            phys64 < 0x0008000000000000ULL) {
            u32 bpp_bytes = (bpp == 32) ? 4u : 1u;
            u64 map_base64 = phys64 & ~0x1FFFFFULL;
            u32 map_off = (u32)(phys64 - map_base64);
            u32 pitch = raw_pitch ? (u32)raw_pitch : (u32)w * bpp_bytes;
            u32 fb_bytes = pitch * (u32)h;
            u32 n2m = (map_off + fb_bytes + 0x001FFFFFu) >> 21;
            if (n2m >= 1u && n2m <= max_n2m &&
                (is_vbe2 || map_base64 + ((u64)n2m << 21) <= 0x100000000ULL)) {
                vbe_wc = (map_base64 < 0x100000000ULL)
                    ? mtrr_wc_4m((u32)(map_base64 & 0xFFC00000ULL))
                    : 0;
                for (u32 k = 0; k < n2m; k++) {
                    u64 mb = map_base64 + ((u64)k << 21);
                    int wc = 0;
                    if (mb < 0x100000000ULL)
                        wc = (k == 0) ? vbe_wc : mtrr_wc_4m((u32)(mb & 0xFFC00000ULL));
                    kern_pd3[VBE_PD3_INDEX + k] = mb | (wc ? 0x083ULL : 0x09BULL);
                }
                set_cr3((u32)sched_safe_pdpt);

                vbe_active = 1;
                vbe_bpp = bpp;
                vbe_lfb = (volatile u8 *)(VBE_VIRT_BASE + map_off);
                vbe_pitch = pitch;
                vbe_phys_base = (u32)phys64;
                scr_w = (int)w;
                scr_h = (int)h;
                if (is_vbe2) {
                    serial_puts("[vbe2] ");
                    serial_u32(w);
                    serial_putc('x');
                    serial_u32(h);
                    serial_puts(" pitch=");
                    serial_u32(pitch);
                    serial_puts(" phys_hi=");
                    serial_u32(v2->phys_hi);
                    serial_puts(" phys_lo=");
                    serial_u32(v2->phys_lo);
                    serial_puts("\r\n");
                }
            }
        }
    }
    mouse_x = scr_w / 2;
    mouse_y = scr_h / 2;
}

static void task_free_frames(int slot);
static void task_abort_slot(int slot);
static void pipe_release_task(int slot);

static void task_init_kernel_context(int slot, u32 *frame) {
    u32 *ks = (u32 *)((u32)frame - 24);
    for (int i = 0; i < 5; i++)
        ks[i] = 0;
    ks[0] = 0x002;
    ks[5] = (u32)task_first_entry;
    tasks[slot].kesp = (u32)ks;
    tasks[slot].tf = frame;
    tasks[slot].esp = (u32)frame;
}

static void task_set_name(int slot, const char *name) {
    int i = 0;
    while (i < 15 && name[i]) {
        tasks[slot].name[i] = name[i];
        i++;
    }
    tasks[slot].name[i] = 0;
}

static int task_guard_pte(u8 *base, int present) {
    u32 v = (u32)base;
    if (v < DIRECT_BASE)
        return 0;
    u32 idx = (v - DIRECT_BASE) >> 12;
    if (idx >= (u32)LOW_DIRECT_PT_COUNT * 512u)
        return 0;
    direct_pt[idx >> 9][idx & 511u] =
        present ? ((u64)(DIRECT_PHYS_START + (idx << 12)) | 0x003ULL) : 0ULL;
    u32 va = DIRECT_BASE + (idx << 12);
    __asm__ __volatile__("invlpg (%0)" : : "r"(va) : "memory");
    return 1;
}

/* Per-task kernel resources: guarded kernel stack + private fd table page.
 * Shared by ordinary processes and user threads; the caller decides whether
 * a fresh page directory is needed (task_alloc_runtime adds task_fill_pd). */
static int task_alloc_thread_res(int slot, int kpages) {
    tasks[slot].kstack = (u8 *)kernel_alloc_low_pages_zero((u32)(kpages + 1));
    tasks[slot].kstack_pages = (u16)(kpages + 1);
    tasks[slot].fds = (struct fd_entry *)kernel_alloc_low_pages_zero(1);
    if (!tasks[slot].kstack || !tasks[slot].fds)
        return 0;
    /* Lowest page is a guard: present=0 in the shared direct map. */
    task_guard_pte(tasks[slot].kstack, 0);
    for (int f = 0; f < MAX_FDS; f++)
        tasks[slot].fds[f].used = 0;
    return 1;
}

static int task_alloc_runtime(int slot, int kpages) {
    if (!task_alloc_thread_res(slot, kpages))
        return 0;
    return task_fill_pd(slot);
}

static int task_create(const char *name, const u8 *src, const u8 *end) {
    int slot = task_alloc_slot();
    if (slot < 0)
        return -1;

    u32 len = (u32)(end - src);
    if (len == 0 || len > 4096)
        return -1;
    if (!vm_alloc(slot))
        return -1;
    u32 code = frame_alloc_pages(1);
    u32 stack = frame_alloc_pages(1);
    if (!code || !stack || !task_alloc_runtime(slot, 1)) {
        if (code) frame_free_pages(code, 1);
        if (stack) frame_free_pages(stack, 1);
        task_abort_slot(slot);
        return -1;
    }

    u8 *codev = (u8 *)direct_ptr(code);
    u8 *stackv = (u8 *)direct_ptr(stack);
    for (u32 i = 0; i < 4096; i++) {
        codev[i] = 0;
        stackv[i] = 0;
    }
    for (u32 i = 0; i < len; i++)
        codev[i] = src[i];

    tasks[slot].vm->stack_va = 0x00401000u;
    tasks[slot].vm->stack_pages = 1;
    if (!user_map_page(slot, 0x00400000u, code, 0x007) ||
        !user_map_page(slot, 0x00401000u, stack, 0x007)) {
        frame_free_pages(code, 1);
        frame_free_pages(stack, 1);
        task_abort_slot(slot);
        return -1;
    }

    u32 top = (u32)(tasks[slot].kstack + tasks[slot].kstack_pages * 4096);
    u32 *frame = (u32 *)(top - 52);
    for (int i = 0; i < 13; i++)
        frame[i] = 0;
    frame[8] = 0x00400000;
    frame[9] = 0x1B;
    frame[10] = 0x202;
    frame[11] = 0x00402000;
    frame[12] = 0x23;

    task_init_kernel_context(slot, frame);
    tasks[slot].kstack_top = top;
    tasks[slot].vm->cr3 = tasks[slot].vm->pd_phys + 0x1000u;
    tasks[slot].vm->code_phys = code;
    tasks[slot].vm->stack_phys = 0;
    tasks[slot].vm->heap_phys = 0;
    tasks[slot].vm->code_pages = 1;
    tasks[slot].vm->stack_pages = 1;
    tasks[slot].vm->heap_pages = 0;
    tasks[slot].vm->shared_ro = 0;
    tasks[slot].state = TASK_READY;
    tasks[slot].reap_pending = 0;
    tasks[slot].frames_freed = 0;
    tasks[slot].joinable = 0;
    tasks[slot].join_taken = 0;
    tasks[slot].join_tid = 0;
    tasks[slot].stop_prev_state = 0;
    tasks[slot].pid = next_pid++;
    tasks[slot].vm->pid = tasks[slot].pid;
    tasks[slot].parent_pid = 0;
    tasks[slot].waiting_pid = WAIT_NONE;
    tasks[slot].wait_status = 0;
    tasks[slot].sleep_until = 0;
    tasks[slot].wait_futex_addr = 0;
    tasks[slot].futex_wake_reason = 0;
    tasks[slot].exit_code = 0;
    tasks[slot].cpu_ticks = 0;
    tasks[slot].wait_pipe = 0;
    tasks[slot].wait_pipe_write = 0;
    tasks[slot].pipe_w_id = 0;
    tasks[slot].pipe_r_id = 0;
    tasks[slot].stdio_in_pipe = 0;
    tasks[slot].stdio_out_pipe = 0;
    for (int di = 0; di < NPIPES; di++) {
        tasks[slot].pipe_dup_r[di] = 0;
        tasks[slot].pipe_dup_w[di] = 0;
    }
    tasks[slot].bg = 0;
    tasks[slot].is_shell = 0;
    tasks[slot].esc_pos = 0;
    tasks[slot].esc_len = 0;
    tasks[slot].console_id = (u8)gui_focused_console();
    tasks[slot].kill_pending = 0;
    tasks[slot].sig_pending = 0;
    tasks[slot].sig_ignored = 0;
    tasks[slot].wait_kbd = 0;
    tasks[slot].wait_fdc = 0;
    tasks[slot].wait_canvas = 0;
    tasks[slot].wait_mutex = 0;
    fpu_task_default(tasks[slot].fpu);
    task_set_name(slot, name);
    last_created_slot = slot;
    return slot;
}

/* Map image/BSS pages in 64-page contiguous batches.  A failed batch is
 * halved down to one page, so fragmentation degrades instead of failing the
 * whole load; teardown still frees page by page. */
#define BIG_MAP_BATCH 64u
static int map_alloc_pages(int slot, u32 va, u32 first_page, u32 count,
                           const u8 *src, u32 image, int copy_image) {
    u32 i = 0;
    while (i < count) {
        u32 req = count - i;
        if (req > BIG_MAP_BATCH)
            req = BIG_MAP_BATCH;
        u32 got = 0;
        u32 base = 0;
        while (req > 0) {
            base = frame_alloc_pages(req);
            if (base) {
                got = req;
                break;
            }
            req >>= 1;
        }
        if (!base)
            return 0;
        frame_zero(base, got);
        for (u32 j = 0; j < got; j++) {
            u32 page = first_page + i + j;
            u8 *dst = (u8 *)direct_ptr(base + j * 0x1000u);
            if (copy_image) {
                u32 off = page * 0x1000u;
                if (off < image) {
                    u32 n = image - off;
                    if (n > 0x1000u)
                        n = 0x1000u;
                    for (u32 k = 0; k < n; k++)
                        dst[k] = src[off + k];
                }
            }
            if (!user_map_page(slot, va + (i + j) * 0x1000u,
                               (u64)(base + j * 0x1000u), 0x007)) {
                for (u32 k = j; k < got; k++)
                    frame_free_pages64((u64)(base + k * 0x1000u), 1);
                return 0;
            }
        }
        i += got;
    }
    return 1;
}

/* Phase 2A: create a large Ring-3 task from an explicit image pointer.  `src`
 * points at the first loadable byte (the UMP1 image or the MEX1 payload), so
 * MEX1 can share the exact UMP1 mapping/sharing machinery. */
static int task_create_big_ex(const char *name, const u8 *src, u32 image,
                              u32 bss, u32 entry, u32 ro_size) {
    int slot = task_alloc_slot();
    if (slot < 0)
        return -1;
    if (!vm_alloc(slot))
        return -1;
    tasks[slot].vm->code_phys = 0;
    tasks[slot].vm->code_pages = 0;
    tasks[slot].vm->code_ro_pages = 0;
    if (image > BIG_IMAGE_MAX || bss > BIG_IMAGE_MAX - image || !src) {
        task_abort_slot(slot);
        return -1;
    }

    u32 image_pages = (image + 4095u) / 4096u;
    u32 code_pages = (image + bss + 4095u) / 4096u;
    if (code_pages == 0 || code_pages > BIG_IMAGE_MAX / 4096u) {
        task_abort_slot(slot);
        return -1;
    }
    u32 ro_pages = 0;
    if (ro_size > 0 && ro_size <= image)
        ro_pages = (ro_size + 4095u) / 4096u;
    if (ro_pages > image_pages) {
        task_abort_slot(slot);
        return -1;
    }
    /* Shared RO is a physical contiguous copy; keep it for small modules only.
     * A multi-megabyte Xash image is loaded page-by-page instead, so it never
     * depends on a large contiguous low-memory block. */
    if (ro_pages > 256u)
        ro_pages = 0;
    int use_shared = ro_pages > 0;
    int sro = -1;
    u32 ro_hash = 0u;
    if (use_shared) {
        u32 hn = ro_pages * 0x1000u;
        if (hn > image)
            hn = image;
        ro_hash = 2166136261u;
        for (u32 i = 0; i < hn; i++) {
            ro_hash ^= src[i];
            ro_hash *= 16777619u;
        }
        for (int s = 0; s < SHARED_RO_SLOTS; s++) {
            if (shared_ro_slots[s].phys &&
                shared_ro_slots[s].pages == ro_pages &&
                shared_ro_slots[s].image == image &&
                shared_ro_slots[s].hash == ro_hash &&
                name16_eq(shared_ro_slots[s].name, name)) {
                sro = s;
                break;
            }
        }
        if (sro < 0) {
            for (int s = 0; s < SHARED_RO_SLOTS; s++) {
                if (shared_ro_slots[s].phys == 0) {
                    sro = s;
                    break;
                }
            }
        }
        if (sro < 0) {
            for (int s = 0; s < SHARED_RO_SLOTS; s++) {
                if (shared_ro_slots[s].refs == 0) {
                    if (shared_ro_slots[s].phys)
                        frame_free_pages(shared_ro_slots[s].phys,
                                         shared_ro_slots[s].pages);
                    shared_ro_slots[s].phys = 0;
                    shared_ro_slots[s].pages = 0;
                    shared_ro_slots[s].image = 0;
                    shared_ro_slots[s].name[0] = 0;
                    sro = s;
                    break;
                }
            }
        }
        if (sro < 0) {
            use_shared = 0;
            ro_pages = 0;
        }
    }

    if (!task_alloc_runtime(slot, 2)) {
        task_abort_slot(slot);
        return -1;
    }
    tasks[slot].vm->heap_pages = 0;
    tasks[slot].vm->stack_va = BIG_USER_STACK;
    tasks[slot].vm->stack_pages = 0;
    tasks[slot].vm->stack_phys = 0;

    if (use_shared && shared_ro_slots[sro].phys == 0) {
        u32 sp = frame_alloc_pages(ro_pages);
        if (!sp) {
            /* Contiguous RO cache failed: fall back to private pages. */
            use_shared = 0;
            ro_pages = 0;
            sro = -1;
        } else {
            shared_ro_slots[sro].phys = sp;
            u8 *dst = (u8 *)direct_ptr(sp);
            u32 total = ro_pages * 0x1000u;
            u32 copy = (image < total) ? image : total;
            for (u32 i = 0; i < copy; i++)
                dst[i] = src[i];
            for (u32 i = copy; i < total; i++)
                dst[i] = 0;
            int ni = 0;
            while (ni < 15 && name[ni]) {
                shared_ro_slots[sro].name[ni] = name[ni];
                ni++;
            }
            shared_ro_slots[sro].name[ni] = 0;
            shared_ro_slots[sro].pages = ro_pages;
            shared_ro_slots[sro].image = image;
            shared_ro_slots[sro].hash = ro_hash;
            shared_ro_slots[sro].refs = 0;
        }
    }
    for (u32 i = 0; i < ro_pages; i++) {
        if (sro < 0 ||
            !user_map_page(slot, BIG_USER_CODE + i * 0x1000u,
                           shared_ro_slots[sro].phys + i * 0x1000u, 0x005))
            goto map_fail;
    }

    /* Private image pages (and all pages when shared RO was disabled). */
    if (!map_alloc_pages(slot, BIG_USER_CODE + ro_pages * 0x1000u, ro_pages,
                         image_pages - ro_pages, src, image, 1))
        goto map_fail;

    /* .bss is never staged: allocate zero pages directly in the task window. */
    if (!map_alloc_pages(slot, BIG_USER_CODE + image_pages * 0x1000u,
                         image_pages, code_pages - image_pages,
                         (const u8 *)0, 0, 0))
        goto map_fail;

    for (u32 i = 0; i < BIG_STACK_PAGES; i++) {
        u64 sp = frame_alloc_any_pages(1);
        if (!sp)
            goto map_fail;
        frame_zero64(sp, 1);
        tasks[slot].vm->stack_pages = i + 1;
        if (!user_map_page(slot, BIG_USER_STACK + i * 0x1000u, sp, 0x007)) {
            frame_free_pages64(sp, 1);
            tasks[slot].vm->stack_pages = i;
            goto map_fail;
        }
    }
    for (u32 i = 0; i < BIG_HEAP_PAGES; i++) {
        u64 hp = frame_alloc_any_pages(1);
        if (!hp)
            goto map_fail;
        frame_zero64(hp, 1);
        tasks[slot].vm->heap_pages = i + 1;
        if (!user_map_page(slot, BIG_USER_HEAP + i * 0x1000u, hp, 0x007)) {
            frame_free_pages64(hp, 1);
            tasks[slot].vm->heap_pages = i;
            goto map_fail;
        }
    }

    u32 top = (u32)(tasks[slot].kstack + tasks[slot].kstack_pages * 4096);
    u32 *frame = (u32 *)(top - 52);
    for (int i = 0; i < 13; i++)
        frame[i] = 0;
    frame[8] = BIG_USER_CODE + entry;
    frame[9] = 0x1B;
    frame[10] = 0x202;
    /* ESP points one past the last mapped stack byte; rt_start reads argc at
     * [esp].  Put an explicit argc=0 four bytes below the top so no-argument
     * launches do not fault on an unmapped page. */
    frame[11] = BIG_USER_STACK + BIG_STACK_PAGES * 0x1000 - 4;
    frame[12] = 0x23;
    (void)user_write_u32(slot, frame[11], 0);

    task_init_kernel_context(slot, frame);
    tasks[slot].kstack_top = top;
    tasks[slot].vm->cr3 = tasks[slot].vm->pd_phys + 0x1000u;
    tasks[slot].vm->code_phys = 0;
    tasks[slot].vm->stack_phys = 0;
    tasks[slot].vm->heap_phys = 0;
    tasks[slot].vm->code_pages = (u16)code_pages;
    tasks[slot].vm->code_ro_pages = (u16)ro_pages;
    tasks[slot].vm->stack_pages = BIG_STACK_PAGES;
    tasks[slot].vm->heap_pages = BIG_HEAP_PAGES;
    tasks[slot].vm->shared_ro = (use_shared && ro_pages > 0 && sro >= 0)
                                ? (u8)(sro + 1)
                                : 0;
    if (tasks[slot].vm->shared_ro)
        shared_ro_slots[sro].refs++;
    tasks[slot].state = TASK_READY;
    tasks[slot].reap_pending = 0;
    tasks[slot].frames_freed = 0;
    tasks[slot].joinable = 0;
    tasks[slot].join_taken = 0;
    tasks[slot].join_tid = 0;
    tasks[slot].stop_prev_state = 0;
    tasks[slot].pid = next_pid++;
    tasks[slot].vm->pid = tasks[slot].pid;
    tasks[slot].parent_pid = 0;
    tasks[slot].waiting_pid = WAIT_NONE;
    tasks[slot].wait_status = 0;
    tasks[slot].sleep_until = 0;
    tasks[slot].wait_futex_addr = 0;
    tasks[slot].futex_wake_reason = 0;
    tasks[slot].exit_code = 0;
    tasks[slot].cpu_ticks = 0;
    tasks[slot].wait_pipe = 0;
    tasks[slot].wait_pipe_write = 0;
    tasks[slot].pipe_w_id = 0;
    tasks[slot].pipe_r_id = 0;
    tasks[slot].stdio_in_pipe = 0;
    tasks[slot].stdio_out_pipe = 0;
    for (int di = 0; di < NPIPES; di++) {
        tasks[slot].pipe_dup_r[di] = 0;
        tasks[slot].pipe_dup_w[di] = 0;
    }
    tasks[slot].bg = 0;
    tasks[slot].is_shell = 0;
    tasks[slot].esc_pos = 0;
    tasks[slot].esc_len = 0;
    tasks[slot].console_id = (u8)gui_focused_console();
    tasks[slot].kill_pending = 0;
    tasks[slot].sig_pending = 0;
    tasks[slot].sig_ignored = 0;
    tasks[slot].wait_kbd = 0;
    tasks[slot].wait_fdc = 0;
    tasks[slot].wait_canvas = 0;
    tasks[slot].wait_mutex = 0;
    fpu_task_default(tasks[slot].fpu);
    for (int f = 0; f < MAX_FDS; f++)
        tasks[slot].fds[f].used = 0;
    task_set_name(slot, name);
    last_created_slot = slot;
    return slot;

map_fail:
    for (u32 i = ro_pages; i < code_pages; i++) {
        u32 va = BIG_USER_CODE + i * 0x1000u;
        u64 p = user_unmap_page(slot, va);
        if (p)
            frame_free_pages64(p, 1);
        user_maybe_free_table(slot, va);
    }
    if (use_shared && sro >= 0 && shared_ro_slots[sro].phys &&
        shared_ro_slots[sro].refs == 0) {
        frame_free_pages(shared_ro_slots[sro].phys,
                         shared_ro_slots[sro].pages);
        shared_ro_slots[sro].phys = 0;
        shared_ro_slots[sro].pages = 0;
        shared_ro_slots[sro].image = 0;
        shared_ro_slots[sro].name[0] = 0;
    }
    task_abort_slot(slot);
    return -1;
}

/* Compatibility wrapper for UMP1 images staged at BIG_CODE_PHYS.  Only the
 * 24-byte UMP1 header carries ro_size at offset 20.  Legacy 20-byte assembly
 * modules (utest/big512/bigarg) point entry_offset at 20, so their first
 * instruction would otherwise be misread as ro_size and a read-only alias
 * would break their writable data. */
static int task_create_big(const char *name, u32 image, u32 bss, u32 entry) {
    const struct module_header *mh =
        (const struct module_header *)BIG_CODE_STAGE;
    u32 ro = 0;
    if (mh->magic[0] == 'U' && mh->magic[1] == 'M' &&
        mh->magic[2] == 'P' && mh->magic[3] == '1' &&
        mh->entry_offset >= 24 &&
        mh->ro_size > 0 && mh->ro_size <= image)
        ro = mh->ro_size;
    return task_create_big_ex(name, (const u8 *)BIG_CODE_STAGE, image, bss,
                              entry, ro);
}

static void start_tasks(int first) {
    (void)first;
    __asm__ __volatile__("sti");
}

static void sched_init_task0(void) {
    task_tables_init();
    memset(&vm0, 0, sizeof(vm0));
    vm0.refs = 1;
    tasks[0].vm = &vm0;
    tasks[0].state = TASK_RUNNING;
    task_set_name(0, "kernel");
    tasks[0].vm->cr3 = (u32)sched_safe_pdpt;
    tasks[0].vm->pd = sched_safe_pd0;
    tasks[0].kstack = task0_kstack;
    tasks[0].kstack_pages = 2;
    tasks[0].kstack_top = (u32)task0_kstack + sizeof(task0_kstack);
    tasks[0].console_id = 0;
    tasks[0].pid = 0;
    tasks[0].kesp = 0;
    tasks[0].tf = 0;
    fpu_task_default(tasks[0].fpu);
    current_task = 0;
    scheduler_active = 1;
    tss.esp0 = 0x00080000u;
    set_cr3((u32)sched_safe_pdpt);
}

static int next_ready(void) {
    static int rr_cursor = 1;
    if (current_task == 0) {
        for (int k = 0; k < task_cap - 1; k++) {
            int t = 1 + (rr_cursor - 1 + k) % (task_cap - 1);
            if (tasks[t].state == TASK_READY) {
                rr_cursor = (t % (task_cap - 1)) + 1;
                return t;
            }
        }
        return -1;
    }
    for (int k = 1; k < task_cap; k++) {
        int t = (current_task + k) % task_cap;
        if (t == 0)
            continue;
        if (tasks[t].state == TASK_READY)
            return t;
    }
    if (tasks[0].state == TASK_READY)
        return 0;
    return -1;
}

static u32 sched_switch_seq;

static void sched_switch(int next) {
    int prev = current_task;
    if (next == prev) {
        tasks[next].state = TASK_RUNNING;
        return;
    }
    if (prev >= 0 && prev < task_cap && tasks[prev].state != TASK_DONE)
        __asm__ __volatile__("fsave %0" : "=m"(tasks[prev].fpu));
    if (next == 0) {
        tss.esp0 = 0x00080000u;
        set_cr3((u32)sched_safe_pdpt);
    } else {
        __asm__ __volatile__("frstor %0" : : "m"(tasks[next].fpu));
        tss.esp0 = tasks[next].kstack_top;
        set_cr3(tasks[next].vm->cr3);
    }
    current_task = next;
    tasks[next].state = TASK_RUNNING;
    quantum_ticks = 0;
    sched_switch_seq++;
    swtch(&tasks[prev].kesp, tasks[next].kesp);
}

static void module_wait_key(int cid) {
    __asm__ __volatile__("cli");
    if (kbd_has_press(cid)) {
        __asm__ __volatile__("sti");
        return;
    }
    tasks[current_task].wait_kbd = (u8)(cid + 1);
    tasks[current_task].state = TASK_BLOCKED;
    sched_yield();
    __asm__ __volatile__("sti");
}

static u32 task0_fdc_blocks;

static int sched_block_current(void) {
    int me = current_task;
    if (!scheduler_active || me < 0 || me >= task_cap)
        return 0;
    tasks[me].state = TASK_BLOCKED;
    int next = next_ready();
    if (next < 0 || next == me) {
        tasks[me].state = TASK_RUNNING;
        return 0;
    }
    if (me == 0)
        task0_fdc_blocks++;
    sched_switch(next);
    return 1;
}

u32 kernel_task0_fdc_blocks(void) {
    return task0_fdc_blocks;
}

static void sched_yield(void) {
    if (current_task == 0) {
        tasks[0].state = TASK_READY;
    } else if (tasks[current_task].state == TASK_RUNNING) {
        tasks[current_task].state = TASK_READY;
    }
    for (;;) {
        int next = next_ready();
        if (next >= 0) {
            sched_switch(next);
            return;
        }
        if (current_task == 0) {
            tasks[0].state = TASK_RUNNING;
            return;
        }
        if (tasks[current_task].state != TASK_BLOCKED) {
            tasks[current_task].state = TASK_RUNNING;
            return;
        }
        /* Blocked user task with no runnable peer (e.g. task 0 blocked on I/O):
         * halt with interrupts enabled until an IRQ wakes us or a peer. */
        __asm__ __volatile__("sti; hlt; cli");
    }
}

/* Called from a user syscall while waiting for task0 to reap a DONE task.
 * Plain sched_yield() returns immediately if no other task is READY; with
 * interrupts still off inside the syscall that could spin forever when task0
 * itself is blocked.  If no context switch happened, open a short interrupt
 * window and halt once so timer IRQs can make progress. */
static void thread_wait_yield(void) {
    u32 seq = sched_switch_seq;
    sched_yield();
    if (sched_switch_seq == seq && current_task != 0)
        __asm__ __volatile__("sti; hlt; cli");
}

static void __attribute__((unused)) switch_task(int next) {
    if (current_task >= 0 && current_task < task_cap)
        __asm__ __volatile__("fsave %0" : "=m"(tasks[current_task].fpu));
    __asm__ __volatile__("frstor %0" : : "m"(tasks[next].fpu));
    current_task = next;
    tasks[next].state = TASK_RUNNING;
    quantum_ticks = 0;
    tss.esp0 = tasks[next].kstack_top;
    set_cr3(tasks[next].vm->cr3);
    switch_to(tasks[next].esp);
    for (;;) {}
}

static void task_free_frames(int slot) {
    u32 flags = irq_save_flags();
    if (slot <= 0 || slot >= task_cap || slot == current_task ||
        tasks[slot].frames_freed || tasks[slot].freeing) {
        irq_restore_flags(flags);
        return;
    }
    tasks[slot].freeing = 1;
    tasks[slot].canvas_handle = 0;
    tasks[slot].modal_depth = 0;
    irq_restore_flags(flags);
    if (fs_sync_owner == slot) {
        fs_sync_owner = -1;
        fs_snapshot_busy = 0;
    }
    kmutex_release_task_all(slot);
    /* Flush the dying task's dirty FAT32 descriptors.  This used to run only
     * when k_ata_mtx happened to be free, so a task that exited while another
     * one held the disk lock had its directory entries and cluster chain
     * updates dropped on the floor.  Wait for the lock instead. */
    if (fat32_mounted() && tasks[slot].fds && kernel_ata_lock()) {
        for (int f = 0; f < MAX_FDS; f++) {
            if (tasks[slot].fds[f].used && tasks[slot].fds[f].kind == 2 &&
                tasks[slot].fds[f].fat.dirty)
                (void)fat32_close(&tasks[slot].fds[f].fat);
        }
        kernel_ata_unlock();
    }
    pipe_release_task(slot);
    /* Everything address-space related (code/stack/heap pages, the shared RO
     * slot, user page tables and the PD) is released by vm_put_slot() when the
     * last task referring to the vmspace retires.  Frames freed here are the
     * per-thread ones: kstack and the fd table page. */
    if (slot > 0) {
        if (tasks[slot].kstack) {
            task_guard_pte(tasks[slot].kstack, 1);
            kernel_free_pages_ptr(tasks[slot].kstack, tasks[slot].kstack_pages);
        }
        if (tasks[slot].fds)
            kernel_free_pages_ptr(tasks[slot].fds, 1);
        tasks[slot].kstack = 0;
        tasks[slot].fds = 0;
        tasks[slot].kstack_pages = 0;
    }
    flags = irq_save_flags();
    tasks[slot].frames_freed = 1;
    tasks[slot].freeing = 0;
    irq_restore_flags(flags);
}

/* Abort a slot whose creation failed before it ever ran: free whatever
 * per-thread resources were allocated and drop the vm reference.  Unlike
 * task_retire_slot this does not require the DONE witness. */
static void task_abort_slot(int slot) {
    if (slot <= 0 || slot >= task_cap)
        return;
    /* The slot may be a fully created TASK_READY child whose argv build just
     * failed.  Make it non-runnable *before* task_free_frames(), which can
     * sleep in kernel_ata_lock: the scheduler must never pick a half-built
     * child.  DONE + reap_pending==0 + parent_pid==0 is invisible to the
     * scheduler, the reaper, wait and the kill scanners. */
    u32 flags = irq_save_flags();
    tasks[slot].state = TASK_DONE;
    tasks[slot].reap_pending = 0;
    tasks[slot].parent_pid = 0;
    irq_restore_flags(flags);
    task_free_frames(slot);
    tasks[slot].stop_prev_state = 0;
    tasks[slot].joinable = 0;
    tasks[slot].join_taken = 0;
    tasks[slot].join_tid = 0;
    tasks[slot].waiting_pid = WAIT_NONE;
    tasks[slot].wait_status = 0;
    tasks[slot].wait_futex_addr = 0;
    tasks[slot].futex_wake_reason = 0;
    if (tasks[slot].vm)
        vm_put_slot(slot);
    /* FREE only after vm_put_slot cleared the vm pointer: task_alloc_slot
     * must never see a FREE slot with vm != 0. */
    tasks[slot].state = TASK_FREE;
    tasks[slot].reap_pending = 0;
    tasks[slot].frames_freed = 0;
}

/* A DONE task may leave its slot for parent wait / join.  These two helpers
 * define the one true retirement predicate and the one true FREE transition:
 * the slot's vmspace reference is dropped only here. */
static int task_can_retire(int t) {
    return tasks[t].state == TASK_DONE && tasks[t].frames_freed &&
           !tasks[t].freeing && tasks[t].parent_pid == 0 &&
           !(tasks[t].joinable && !tasks[t].join_taken);
}

/* Un-waited leader zombies must not pin their whole address space (stage A
 * keeps the pre-refactor behavior: the memory is released as soon as frames
 * are reaped).  Worker threads (joinable) keep the vm until join. */
static void task_drop_vm(int t) {
    if (!tasks[t].vm || tasks[t].joinable)
        return;
    vm_put_slot(t);
}

/* The only place that turns a DONE task slot into TASK_FREE. */
static void task_retire_slot(int t) {
    if (tasks[t].state == TASK_FREE)
        return;
    tasks[t].state = TASK_FREE;
    tasks[t].reap_pending = 0;
    tasks[t].frames_freed = 0;
    tasks[t].joinable = 0;
    tasks[t].join_taken = 0;
    tasks[t].join_tid = 0;
    tasks[t].wait_futex_addr = 0;
    tasks[t].futex_wake_reason = 0;
    if (tasks[t].vm)
        vm_put_slot(t);
}

static void task_finish_dead(int slot);

static void task_reap_done(void) {
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state != TASK_DONE || !tasks[t].reap_pending || tasks[t].freeing)
            continue;
        task_finish_dead(t);
        if (!tasks[t].frames_freed)
            task_free_frames(t);
        if (tasks[t].state != TASK_DONE || !tasks[t].frames_freed || tasks[t].freeing)
            continue;
        u32 retire_flags = irq_save_flags();
        tasks[t].reap_pending = 0;
        if (task_can_retire(t))
            task_retire_slot(t);
        else
            task_drop_vm(t);
        irq_restore_flags(retire_flags);
    }
}

static int find_pid(u32 pid) {
    for (int t = 0; t < task_cap; t++) {
        if (tasks[t].state != TASK_FREE && tasks[t].pid == pid)
            return t;
    }
    return -1;
}

static void wake_parent(int child_slot) {
    u32 parent_pid = tasks[child_slot].parent_pid;
    if (parent_pid == 0)
        return;
    int parent = find_pid(parent_pid);
    if (parent < 0)
        return;
    if (!(tasks[parent].sig_ignored & SIGCHLD))
        tasks[parent].sig_pending |= SIGCHLD;
    u32 wait_pid = tasks[parent].waiting_pid;
    if ((tasks[parent].state == TASK_BLOCKED ||
         tasks[parent].state == TASK_STOPPED) &&
        wait_pid != WAIT_NONE &&
        (wait_pid == 0 || wait_pid == tasks[child_slot].pid)) {
        tasks[parent].wait_status = tasks[child_slot].exit_code;
        tasks[parent].waiting_pid = WAIT_NONE;
        /* Exit status has been delivered to the blocked waiter: detach parent
         * so the child slot is reaped instead of leaking as a zombie. */
        tasks[child_slot].parent_pid = 0;
        if (task_can_retire(child_slot))
            task_retire_slot(child_slot);
        if (tasks[parent].state == TASK_STOPPED)
            tasks[parent].stop_prev_state = TASK_READY;
        else
            tasks[parent].state = TASK_READY;
    }
}

static void task_exit(u32 status);
static void adopt_children(int slot);

static u32 irq_save_flags(void) {
    u32 flags;
    __asm__ __volatile__("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static void irq_restore_flags(u32 flags) {
    __asm__ __volatile__("pushl %0; popfl" : : "r"(flags) : "memory");
}

static int task0_wanted(void) {
    extern int gui_dirty_pending(void);
    if (mouse_qtail != mouse_qhead || mouse_wheel_accum != 0 ||
        gui_special_tail != gui_special_head ||
        kill_fg_tail != kill_fg_head || gui_dirty_pending())
        return 1;
    for (int t = 1; t < task_cap; t++)
        if (tasks[t].state == TASK_DONE && tasks[t].reap_pending)
            return 1;
    return (ticks & 3) == 0;
}

static void sched_timer_tick(u32 *frame) {
    if (!scheduler_active)
        return;

    if (current_task >= 0 && current_task < task_cap)
        tasks[current_task].cpu_ticks++;

    for (int t = 0; t < task_cap; t++) {
        if (tasks[t].state == TASK_BLOCKED && tasks[t].sleep_until != 0 &&
            (int)(ticks - tasks[t].sleep_until) >= 0) {
            tasks[t].sleep_until = 0;
            tasks[t].wait_fdc = 0;
            tasks[t].wait_canvas = 0;
            if (tasks[t].wait_futex_addr != 0) {
                tasks[t].wait_futex_addr = 0;
                tasks[t].futex_wake_reason = 1; /* timed out */
            }
            tasks[t].state = TASK_READY;
        }
    }

    if ((frame[9] & 3) != 3 || current_task == 0)
        return;

    if (tasks[current_task].kill_pending) {
        tasks[current_task].kill_pending = 0;
        task_exit(0xFFFFu);
    }
    if (tasks[current_task].sig_pending & SIG_TERM_MASK) {
        tasks[current_task].sig_pending &= (u8)~SIG_TERM_MASK;
        tasks[current_task].kill_pending = 0;
        task_exit(0xFFFFu);
    }

    int slice = TIME_SLICE_TICKS;
    if (tasks[current_task].console_id == (u8)gui_focused_console())
        slice *= 2;
    quantum_ticks++;
    if (quantum_ticks < (u32)slice)
        return;
    quantum_ticks = 0;

    tasks[current_task].state = TASK_READY;
    int next = -1;
    if (task0_wanted() && tasks[0].state == TASK_READY)
        next = 0;
    if (next < 0) {
        for (int k = 1; k < task_cap; k++) {
            int t = (current_task + k) % task_cap;
            if (t == 0)
                continue;
            if (tasks[t].state == TASK_READY) {
                next = t;
                break;
            }
        }
    }
    if (next < 0 && tasks[0].state == TASK_READY)
        next = 0;
    if (next >= 0 && next != current_task)
        sched_switch(next);
    else
        tasks[current_task].state = TASK_RUNNING;
}

static void task_yield(u32 frame) {
    (void)frame;
    if (scheduler_active)
        sched_yield();
}

/* Sending a TCP RST writes the shared transmit buffer, so only do it when the
 * net lock is ours; the connection slots are released either way. */
static void task_release_io_owners(u32 pid) {
    int net_locked = kernel_net_trylock();
    net_tcp_release_owner(pid, net_locked);
    if (net_locked)
        kernel_net_unlock();
    sb16_release_owner(pid);
}

static u8 console_prompt_pending[8];

static void request_console_prompt(int cid) {
    if (cid >= 0 && cid < 8)
        console_prompt_pending[cid] = 1;
}

static void flush_console_prompts(void) {
    extern void gui_prompt_console(int cid);
    for (int i = 0; i < 8; i++) {
        if (!console_prompt_pending[i])
            continue;
        console_prompt_pending[i] = 0;
        gui_prompt_console(i);
    }
}

/* Wake every task blocked in SYS_THREAD JOIN on this thread's tid.  The
 * caller (an exiting worker) holds interrupts off; waking a joiner only flips
 * it to TASK_READY, the joiner itself re-checks and claims the exit status. */
static void thread_wake_joiners(int slot) {
    u32 tid = tasks[slot].pid;
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state == TASK_BLOCKED && tasks[t].join_tid == tid)
            tasks[t].state = TASK_READY;
    }
}

/* Mark a live task dead without freeing its frames synchronously.  The task0
 * reaper (task_reap_done) runs task_finish_dead + task_free_frames later; a
 * task whose state is DONE is never selected by the scheduler again.  Used
 * for external kills and for every other thread when the leader exits. */
static void task_mark_dead(int t, u32 status) {
    if (t <= 0 || t >= task_cap || t == current_task)
        return;
    if (tasks[t].state == TASK_FREE)
        return;
    /* A killed sleeper must not be counted by a later FUTEX_WAKE (the state
     * check already excludes it; clearing the fields keeps the invariant). */
    tasks[t].wait_futex_addr = 0;
    tasks[t].futex_wake_reason = 0;
    if (tasks[t].state == TASK_DONE) {
        /* Already a zombie: abandon an unclaimed join so it can retire. */
        if (tasks[t].joinable && !tasks[t].join_taken)
            tasks[t].joinable = 0;
        tasks[t].reap_pending = 1;
        return;
    }
    tasks[t].state = TASK_DONE;
    tasks[t].exit_code = status;
    tasks[t].reap_pending = 1;
    tasks[t].frames_freed = 0;
    tasks[t].kill_pending = 0;
    thread_wake_joiners(t);
    wake_parent(t);
}

/* Leader exit: every other task sharing the vm is killed and abandoned.
 * Only state/wakeup changes here; frames are freed by the reaper later. */
static void vm_abandon_others(struct vmspace *vm, int except_slot) {
    if (!vm)
        return;
    for (int t = 1; t < task_cap; t++) {
        if (t == except_slot || tasks[t].vm != vm || tasks[t].state == TASK_FREE)
            continue;
        if (tasks[t].state == TASK_DONE) {
            tasks[t].joinable = 0;
            tasks[t].reap_pending = 1;
            continue;
        }
        task_mark_dead(t, 0xFFFFu);
        tasks[t].joinable = 0;
        tasks[t].reap_pending = 1;
    }
}

/* External kill of a group leader: mark every member of the group dead
 * (including the leader, whose wake_parent notifies its waiting parent). */
static void vm_kill_all(struct vmspace *vm) {
    if (!vm)
        return;
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].vm != vm || tasks[t].state == TASK_FREE)
            continue;
        if (tasks[t].state == TASK_DONE) {
            tasks[t].joinable = 0;
            tasks[t].reap_pending = 1;
            continue;
        }
        task_mark_dead(t, 0xFFFFu);
        tasks[t].joinable = 0;
        tasks[t].reap_pending = 1;
    }
}

static void task_exit(u32 status) {
    int me = current_task;
    int cid = tasks[me].console_id;
    /* Only a leader represents the process.  Workers (joinable) just exit. */
    if (!tasks[me].joinable && tasks[me].vm)
        vm_abandon_others(tasks[me].vm, me);
    adopt_children(me);
    pipe_release_task(me);
    task_release_io_owners(tasks[me].pid);
    tasks[me].exit_code = status;
    tasks[me].state = TASK_DONE;
    tasks[me].reap_pending = 1;
    tasks[me].frames_freed = 0;
    if (tasks[me].joinable)
        thread_wake_joiners(me);
    wake_parent(me);
    /* The current kernel stack must stay mapped until we switch away. */
    set_cr3((u32)sched_safe_pdpt);
    extern void gui_canvas_release_owner(u32 pid);
    tasks[me].canvas_handle = 0;
    tasks[me].modal_depth = 0;
    gui_canvas_release_owner(tasks[me].pid);
    if (cid >= 0 && !console_has_live_task(cid))
        request_console_prompt(cid);
    if (me != 0) {
        for (;;) {
            int next = (tasks[0].state == TASK_READY) ? 0 : next_ready();
            if (next >= 0 && next != me)
                sched_switch(next);
            __asm__ __volatile__("sti; hlt; cli");
        }
    }
    for (;;) {
        __asm__ __volatile__("sti; hlt");
    }
}

#define CRASH_HEADER_LBA 2820u
#define CRASH_DATA_LBA   2821u
static char crash_log[512];
static u32 crash_log_len;

static void bsod_putc(int *x, int *y, char ch) {
    if (crash_log_len + 1 < sizeof(crash_log))
        crash_log[crash_log_len++] = ch;
    volatile u8 *base;
    u32 pitch;
    int width, height;
    if (vbe_active && vbe_lfb) {
        base = vbe_lfb;
        pitch = vbe_pitch;
        width = scr_w;
        height = scr_h;
    } else {
        base = (volatile u8 *)0x000A0000;
        pitch = 320;
        width = 320;
        height = 200;
    }
    if (ch == '\n' || *x + 8 > width) {
        *x = 8;
        *y += 10;
    }
    if (ch == '\n' || *y + 8 > height)
        return;
    if (ch < 32 || ch > 126)
        ch = '?';
    extern const u8 *gui_font8_glyph(u8 ch);
    const u8 *glyph = gui_font8_glyph((u8)ch);
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++)
            if (glyph[r] & (0x80u >> c)) {
                if (vbe_active && vbe_bpp == 32)
                    *(volatile u32 *)(base + (u32)(*y + r) * pitch + (u32)(*x + c) * 4u) = 0x00FFFFFFu;
                else
                    base[(*y + r) * pitch + *x + c] = 15;
            }
    *x += 8;
}

static void bsod_puts(int *x, int *y, const char *s) {
    while (*s)
        bsod_putc(x, y, *s++);
}

static void bsod_hex(int *x, int *y, const char *label, u32 v) {
    static const char h[] = "0123456789ABCDEF";
    bsod_puts(x, y, label);
    bsod_puts(x, y, "0x");
    for (int i = 28; i >= 0; i -= 4)
        bsod_putc(x, y, h[(v >> i) & 15]);
    bsod_putc(x, y, '\n');
}

static void crash_disk_dump(u32 vector) {
    u8 sector[512];
    for (int i = 0; i < 512; i++)
        sector[i] = 0;
    sector[0] = 'M'; sector[1] = 'C'; sector[2] = 'R'; sector[3] = '1';
    for (int i = 0; i < 4; i++)
        sector[4 + i] = (u8)(vector >> (i * 8));
    u32 n = crash_log_len;
    u32 first = n > 496 ? 496 : n;
    for (int i = 0; i < 4; i++)
        sector[8 + i] = (u8)(n >> (i * 8));
    for (u32 i = 0; i < first; i++)
        sector[16 + i] = (u8)crash_log[i];
    scheduler_active = 0;
    runtime_busy = 0;
    k_fdc_mtx.owner = -1;
    k_fdc_mtx.depth = 0;
    if (mram_no_floppy()) {
        serial_puts("BSOD disk dump skipped (ramdisk boot)\r\n");
        return;
    }
    outb(0x21, 0xB9);           /* IRQ0, cascade, IRQ6 only */
    outb(0xA1, 0xFF);
    __asm__ __volatile__("sti");
    serial_puts("BSOD disk dump LBA=2820\r\n");
    int ok = fdc_write_sector(CRASH_HEADER_LBA, sector);
    if (ok && n > 496) {
        for (int i = 0; i < 512; i++)
            sector[i] = 0;
        for (u32 i = 496; i < n; i++)
            sector[i - 496] = (u8)crash_log[i];
        ok = fdc_write_sector(CRASH_DATA_LBA, sector);
    }
    __asm__ __volatile__("cli");
    serial_puts(ok ? "BSOD disk dump OK\r\n" : "BSOD disk dump FAILED\r\n");
}

/* Is the 4 KiB page containing `addr` present in the address space that is
 * currently loaded?  The BSOD backtrace follows EBP, which on a corrupted
 * stack is an arbitrary number, and taking a second fault inside the fault
 * handler turns a useful dump into a reboot - so every dereference has to be
 * proved mapped first.
 *
 * The walk itself cannot fault: it dereferences page tables through the 4 KiB
 * direct map, and page tables always come from the frame pool (>= 8 MiB),
 * which is inside the window direct_ptr() maps.  A PDPE/PDE that is present
 * but points at a garbage physical address still lands somewhere the direct
 * map covers, so the Present checks below bound the walk, they are not the
 * only thing keeping it alive.
 *
 * PAE CR3 only guarantees 32-byte alignment, and boot_pdpt is declared
 * aligned(32) rather than page aligned, so the low 5 bits are the only ones
 * that may be dropped.
 *
 * Page tables themselves can sit below DIRECT_PHYS_START - boot_pdpt lives in
 * kernel .bss at ~1-3 MiB - and direct_ptr() only defines the window from
 * 4 MiB upwards (it would hand back an address below DIRECT_BASE that is not
 * mapped).  Everything under 4 MiB is identity mapped, so use the physical
 * address directly there. */
static const void *bsod_phys_ptr(u32 phys) {
    if (phys < DIRECT_PHYS_START)
        return (const void *)phys;
    return direct_ptr(phys);
}

static int bsod_page_present(u32 addr) {
    u32 cr3;
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(cr3));
    const u64 *pdpt = (const u64 *)bsod_phys_ptr(cr3 & 0xFFFFFFE0u);
    u64 pdpe = pdpt[(addr >> 30) & 3u];
    if ((pdpe & 1ULL) == 0)
        return 0;
    const u64 *pd = (const u64 *)bsod_phys_ptr((u32)(pdpe & PAE_ADDR_MASK));
    u64 pde = pd[(addr >> 21) & 0x1FFu];
    if ((pde & 1ULL) == 0)
        return 0;
    if ((pde & 0x80ULL) != 0)          /* 2 MiB page: covers the whole range */
        return 1;
    const u64 *pt = (const u64 *)bsod_phys_ptr((u32)(pde & PAE_ADDR_MASK));
    return (pt[(addr >> 12) & 0x1FFu] & 1ULL) != 0;
}

static void bsod_show(u32 vector, u32 *frame) {
    __asm__ __volatile__("cli");
    crash_log_len = 0;
    __asm__ __volatile__(
        "movw $0x10, %%ax; movw %%ax, %%ds; movw %%ax, %%es;"
        "movw %%ax, %%fs; movw %%ax, %%gs; movw %%ax, %%ss"
        : : : "eax");
    volatile u8 *base;
    u32 pitch;
    int width, height;
    if (vbe_active && vbe_lfb) {
        base = vbe_lfb; pitch = vbe_pitch;
        width = scr_w; height = scr_h;
    } else {
        base = (volatile u8 *)0x000A0000; pitch = 320;
        width = 320; height = 200;
    }
    for (int yy = 0; yy < height; yy++)
        for (int xx = 0; xx < width; xx++) {
            if (vbe_active && vbe_bpp == 32)
                *(volatile u32 *)(base + (u32)yy * pitch + (u32)xx * 4u) = 0x000078D4u;
            else
                base[(u32)yy * pitch + (u32)xx] = 1;
        }
    int x = 8, y = 8;
    bsod_puts(&x, &y, "MiniOS KERNEL PANIC\n\n");
    bsod_hex(&x, &y, "vector: ", vector);
    u32 cr2 = 0;
    __asm__ __volatile__("mov %%cr2, %0" : "=r"(cr2));
    bsod_hex(&x, &y, "cr2:    ", cr2);
    if (frame) {
        bsod_hex(&x, &y, "error:  ", frame[9]);
        bsod_hex(&x, &y, "eip:    ", frame[10]);
        bsod_hex(&x, &y, "cs:     ", frame[11]);
        bsod_hex(&x, &y, "esp:    ", (u32)&frame[12]);
        bsod_hex(&x, &y, "edi:    ", frame[0]);
        bsod_hex(&x, &y, "esi:    ", frame[1]);
        bsod_hex(&x, &y, "ebp:    ", frame[2]);
        bsod_hex(&x, &y, "ebx:    ", frame[4]);
        bsod_hex(&x, &y, "edx:    ", frame[5]);
        bsod_hex(&x, &y, "ecx:    ", frame[6]);
        bsod_hex(&x, &y, "eax:    ", frame[7]);
        u32 bp = frame[2];
        for (int depth = 0; depth < 6; depth++) {
            /* A kernel stack is either task 0's static one just under 4 MiB,
             * or a Ring-3 task's, which is allocated from the frame pool and
             * therefore lives in the 12 MiB 4 KiB direct window at
             * DIRECT_BASE.  Both are legitimate EBP values - the original
             * "bp < 0x3FFFF0" only admitted the first, which is why a fault
             * taken on a task's kernel stack never produced a single bt line.
             * The 8-byte tail keeps bp + 4 inside the window. */
            int in_low_kstack = (bp >= 0x10000u && bp < 0x3FFFF0u);
            int in_dir_kstack = (bp >= DIRECT_BASE &&
                                 bp < DIRECT_BASE + (LOW_POOL_END - DIRECT_PHYS_START) - 8u);
            if ((bp & 3u) != 0u || (!in_low_kstack && !in_dir_kstack))
                break;
            /* bp+4 can straddle into the next 4 KiB page, which may be one of
             * the task guard pages - check both ends before touching memory. */
            if (!bsod_page_present(bp) || !bsod_page_present(bp + 4u))
                break;
            u32 next_bp = *(const u32 *)bp;
            u32 ret_ip = *(const u32 *)(bp + 4u);
            if (ret_ip == 0u)
                break;
            char lbl[8];
            lbl[0] = 'b'; lbl[1] = 't'; lbl[2] = (char)('0' + depth);
            lbl[3] = ':'; lbl[4] = ' '; lbl[5] = ' '; lbl[6] = ' '; lbl[7] = 0;
            bsod_hex(&x, &y, lbl, ret_ip);
            if (next_bp <= bp)
                break;
            bp = next_bp;
        }
    } else {
        bsod_puts(&x, &y, "double fault task gate\n");
        bsod_hex(&x, &y, "old eip: ", tss.eip);
        bsod_hex(&x, &y, "old esp: ", tss.esp);
        bsod_hex(&x, &y, "old cr3: ", tss.cr3);
    }
    bsod_puts(&x, &y, "\nSystem halted. Reboot required.\n");
    serial_puts("BSOD vector=");
    serial_puts("0x");
    const char *h = "0123456789ABCDEF";
    for (int i = 28; i >= 0; i -= 4)
        serial_putc((char)h[(vector >> i) & 15]);
    serial_puts("\r\n");
    if (crash_log_len < sizeof(crash_log))
        crash_log[crash_log_len] = 0;
    serial_puts(crash_log);
    serial_puts("\r\n");
    crash_disk_dump(vector);
    for (;;) {
        __asm__ __volatile__("cli");
        __asm__ __volatile__("hlt");
    }
}

void bsod_entry(void) {
    bsod_show(8, 0);
}

void exception_handler(u32 *frame) {
    u32 vector = frame[8];
    u32 cs = frame[11];

    if (scheduler_active && (cs & 3) == 3) {
        gui_sys_print("[fault] Ring3 task killed; returning to shell.\n");
        task_exit(0xDEADu);
    }

    bsod_show(vector, frame);
}

static char *ps_str(char *p, const char *s) {
    while (*s)
        *p++ = *s++;
    return p;
}

static char *ps_u32w(char *p, u32 v, int width) {
    char b[12];
    int n = 0;
    if (v == 0)
        b[n++] = '0';
    while (v) {
        b[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    int digits = n;
    while (n)
        *p++ = b[--n];
    while (digits < width) {
        *p++ = ' ';
        digits++;
    }
    return p;
}

static char *ps_strw(char *p, const char *s, int width) {
    int n = 0;
    while (s[n]) {
        *p++ = s[n++];
        width--;
    }
    while (width-- > 0)
        *p++ = ' ';
    return p;
}

void task_ps(void) {
    gui_sys_print("PID  PPID  CON  STATE  PAGES  CPU    NAME\n");
    serial_puts("PS\r\nPID  PPID  CON  STATE  PAGES  CPU    NAME\r\n");
    for (int t = 0; t < task_cap; t++) {
        if (tasks[t].state == TASK_FREE || tasks[t].state == TASK_DONE)
            continue;
        char line[96];
        char *p = line;
        p = ps_u32w(p, tasks[t].pid, 3);
        *p++ = ' '; *p++ = ' ';
        p = ps_u32w(p, tasks[t].parent_pid, 4);
        *p++ = ' '; *p++ = ' ';
        p = ps_u32w(p, (u32)tasks[t].console_id + 1, 3);
        *p++ = ' '; *p++ = ' ';
        const char *state = "?";
        if (tasks[t].state == TASK_READY) state = "READY";
        else if (tasks[t].state == TASK_RUNNING) state = "RUN";
        else if (tasks[t].state == TASK_BLOCKED) state = "BLOCK";
        else if (tasks[t].state == TASK_STOPPED) state = "STOP";
        p = ps_strw(p, state, 5);
        *p++ = ' '; *p++ = ' ';
        p = ps_u32w(p, (u32)tasks[t].vm->code_pages + tasks[t].vm->stack_pages +
                         tasks[t].vm->heap_pages, 5);
        *p++ = ' '; *p++ = ' ';
        p = ps_u32w(p, tasks[t].cpu_ticks, 5);
        *p++ = ' '; *p++ = ' ';
        p = ps_str(p, tasks[t].name);
        *p = 0;
        gui_sys_print(line);
        gui_sys_print("\n");
        serial_puts(line);
        serial_puts("\r\n");
    }
}

int kernel_task_snapshot(int index, u32 *pid, int *console, u32 *state,
                         u32 *pages, char *name) {
    int n = 0;
    for (int t = 0; t < task_cap; t++) {
        if (tasks[t].state == TASK_FREE || tasks[t].state == TASK_DONE)
            continue;
        if (n++ != index)
            continue;
        *pid = tasks[t].pid;
        *console = tasks[t].console_id + 1;
        *state = tasks[t].state;
        *pages = tasks[t].vm->code_pages + tasks[t].vm->stack_pages + tasks[t].vm->heap_pages;
        for (int j = 0; j < 16; j++)
            name[j] = tasks[t].name[j];
        return 1;
    }
    return 0;
}

u32 kernel_task_cpu(u32 pid) {
    int t = find_pid(pid);
    return t >= 0 ? tasks[t].cpu_ticks : 0;
}

int task_signal_pid(u32 pid, u8 sig) {
    int t = find_pid(pid);
    if (t <= 0 || t >= task_cap)
        return 0;
    if (tasks[t].state == TASK_FREE || tasks[t].state == TASK_DONE)
        return 0;
    if (sig & SIGKILL)
        return task_kill_pid(pid) ? 1 : 0;
    if (sig & SIGTERM) {
        if (tasks[t].sig_ignored & SIGTERM)
            return 1;
        return task_kill_pid(pid) ? 1 : 0;
    }
    if (sig & SIGSTOP)
        return task_stop_pid(pid) ? 1 : 0;
    if (sig & SIGCONT) {
        int r = task_bg_pid(pid);
        return r == 0 ? 0 : 1;
    }
    u32 flags = irq_save_flags();
    if (tasks[t].state == TASK_FREE || tasks[t].state == TASK_DONE) {
        irq_restore_flags(flags);
        return 0;
    }
    if ((sig & (SIGINT | SIGCHLD)) &&
        (tasks[t].sig_ignored & sig)) {
        irq_restore_flags(flags);
        return 1;
    }
    tasks[t].sig_pending |= sig;
    if (sig & SIGINT) {
        tasks[t].sleep_until = 0;
        tasks[t].wait_kbd = 0;
        tasks[t].wait_fdc = 0;
        tasks[t].wait_canvas = 0;
        tasks[t].wait_mutex = 0;
        tasks[t].waiting_pid = WAIT_NONE;
        tasks[t].wait_pipe = 0;
        tasks[t].wait_pipe_write = 0;
        if (tasks[t].wait_futex_addr != 0) {
            tasks[t].wait_futex_addr = 0;
            tasks[t].futex_wake_reason = 2; /* SIGINT interrupt */
        }
        /* A stopped process stays stopped: Ctrl+C must not quietly resume
         * something the user suspended.  The signal stays pending and is
         * delivered when SIGCONT brings it back. */
        if (tasks[t].state != TASK_STOPPED)
            tasks[t].state = TASK_READY;
    }
    irq_restore_flags(flags);
    return 1;
}

static int console_fg_slot(int cid) {
    int best_active = -1;
    u32 best_active_pid = 0;
    int best_any = -1;
    u32 best_any_pid = 0;
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state == TASK_FREE || tasks[t].state == TASK_DONE)
            continue;
        if (tasks[t].bg || (int)tasks[t].console_id != cid || tasks[t].joinable)
            continue;
        if (tasks[t].pid >= best_any_pid) {
            best_any = t;
            best_any_pid = tasks[t].pid;
        }
        if (tasks[t].waiting_pid == WAIT_NONE && tasks[t].pid >= best_active_pid) {
            best_active = t;
            best_active_pid = tasks[t].pid;
        }
    }
    return best_active >= 0 ? best_active : best_any;
}

int kernel_console_has_fg_child(int cid) {
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state == TASK_FREE || tasks[t].state == TASK_DONE)
            continue;
        if (!tasks[t].bg && !tasks[t].is_shell && (int)tasks[t].console_id == cid)
            return 1;
    }
    return 0;
}

int kernel_console_has_shell(int cid) {
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state == TASK_FREE || tasks[t].state == TASK_DONE)
            continue;
        if (tasks[t].is_shell && (int)tasks[t].console_id == cid)
            return 1;
    }
    return 0;
}

static int console_has_killable_fg_child(int cid) {
    int fg = console_fg_slot(cid);
    return fg > 0 && !tasks[fg].is_shell && tasks[fg].waiting_pid == WAIT_NONE;
}

static int console_kill_fg_child(int cid) {
    int fg = console_fg_slot(cid);
    if (fg <= 0 || tasks[fg].is_shell || tasks[fg].waiting_pid != WAIT_NONE)
        return 0;
    u32 pid = tasks[fg].pid;
    if (task_kill_pid(pid)) {
        gui_sys_print_console(cid, "^\\[killed]\n");
        return 1;
    }
    return 0;
}

static void task_signal_console(int cid, u8 sig) {
    int signaled = 0;
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state == TASK_FREE || tasks[t].state == TASK_DONE)
            continue;
        if (tasks[t].bg || (int)tasks[t].console_id != cid || tasks[t].joinable)
            continue;
        if (tasks[t].waiting_pid == WAIT_NONE) {
            task_signal_pid(tasks[t].pid, sig);
            signaled = 1;
        }
    }
    if (!signaled) {
        int fg = console_fg_slot(cid);
        if (fg > 0)
            task_signal_pid(tasks[fg].pid, sig);
    }
}

int task_kill_pid(u32 pid) {
    int target = -1;
    if (pid == 0)
        return 0;
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state != TASK_FREE && tasks[t].state != TASK_DONE &&
            tasks[t].pid == pid) {
            target = t;
            break;
        }
    }
    if (target < 0)
        return 0;

    if (target == current_task) {
        tasks[target].kill_pending = 1;
        return 2;
    }
    /* v1: a working thread may not kill its own leader (it could not safely
     * mark itself DONE and return to user mode).  External kill(leader) is
     * the supported way to tear down a thread group. */
    if (tasks[target].vm && tasks[target].vm == tasks[current_task].vm &&
        !tasks[target].joinable && tasks[current_task].joinable)
        return 0;
    if (tasks[target].vm && !tasks[target].joinable) {
        /* A leader's death ends the whole process: mark all members dead;
         * task_mark_dead wakes the waiting parent and the task0 reaper does
         * the sleeping cleanup/frame release later. */
        vm_kill_all(tasks[target].vm);
        return 1;
    }
    /* Kill exactly this worker thread; joiners get 0xFFFF. */
    task_mark_dead(target, 0xFFFFu);
    return 1;
}

int kernel_kill_console_task(int console) {
    int fg = console_fg_slot(console);
    if (fg > 0)
        return task_kill_pid(tasks[fg].pid);
    return 0;
}

int task_stop_pid(u32 pid) {
    int t = find_pid(pid);
    if (t <= 0 || pid == 0 || tasks[t].state == TASK_FREE ||
        tasks[t].state == TASK_DONE)
        return 0;
    u32 flags = irq_save_flags();
    if (tasks[t].state == TASK_FREE || tasks[t].state == TASK_DONE) {
        irq_restore_flags(flags);
        return 0;
    }
    if (tasks[t].state == TASK_STOPPED) {
        irq_restore_flags(flags);
        return 2;
    }
    tasks[t].stop_prev_state = tasks[t].state;
    tasks[t].sig_pending |= SIGSTOP;
    tasks[t].state = TASK_STOPPED;
    int self_stop = (t == current_task);
    irq_restore_flags(flags);
    if (self_stop)
        sched_yield();
    return 1;
}

static int pipe_wait_ready(int id, int write);

int task_bg_pid(u32 pid) {
    int t = find_pid(pid);
    if (t <= 0 || pid == 0 || tasks[t].state == TASK_FREE ||
        tasks[t].state == TASK_DONE)
        return 0;
    u32 flags = irq_save_flags();
    if (tasks[t].state == TASK_FREE || tasks[t].state == TASK_DONE) {
        irq_restore_flags(flags);
        return 0;
    }
    if (tasks[t].state != TASK_STOPPED) {
        irq_restore_flags(flags);
        return 2;
    }
    u8 prev = tasks[t].stop_prev_state;
    tasks[t].stop_prev_state = 0;
    tasks[t].sig_pending = (u8)((tasks[t].sig_pending & ~SIGSTOP) | SIGCONT);
    if (prev == TASK_BLOCKED) {
        if (tasks[t].wait_futex_addr != 0) {
            if (tasks[t].sleep_until != 0 &&
                (int)(ticks - tasks[t].sleep_until) >= 0) {
                tasks[t].sleep_until = 0;
                tasks[t].wait_futex_addr = 0;
                tasks[t].futex_wake_reason = 1; /* deadline passed while stopped */
                tasks[t].state = TASK_READY;
            } else {
                tasks[t].state = TASK_BLOCKED; /* absolute deadline still pending */
            }
        } else if (tasks[t].waiting_pid != WAIT_NONE) {
            if (tasks[t].waiting_pid == 0) {
                int live = 0;
                int exited = -1;
                for (int c = 1; c < task_cap; c++) {
                    if (tasks[c].parent_pid != tasks[t].pid)
                        continue;
                    if (tasks[c].state != TASK_FREE &&
                        tasks[c].state != TASK_DONE) {
                        live = 1;
                        break;
                    }
                    if (tasks[c].state == TASK_DONE && exited < 0)
                        exited = c;
                }
                if (live) {
                    tasks[t].state = TASK_BLOCKED;
                } else {
                    if (exited >= 0)
                        tasks[t].wait_status = tasks[exited].exit_code;
                    tasks[t].waiting_pid = WAIT_NONE;
                    tasks[t].state = TASK_READY;
                }
            } else {
                int child = find_pid(tasks[t].waiting_pid);
                if (child >= 0 && tasks[child].state != TASK_DONE &&
                    tasks[child].state != TASK_FREE) {
                    tasks[t].state = TASK_BLOCKED;
                } else {
                    if (child >= 0)
                        tasks[t].wait_status = tasks[child].exit_code;
                    tasks[t].waiting_pid = WAIT_NONE;
                    tasks[t].state = TASK_READY;
                }
            }
        } else if (tasks[t].wait_mutex) {
            tasks[t].wait_mutex = 0;
            tasks[t].state = TASK_READY;
        } else if (tasks[t].wait_fdc) {
            tasks[t].wait_fdc = 0;
            tasks[t].sleep_until = 0;
            tasks[t].state = TASK_READY;
        } else if (tasks[t].wait_canvas) {
            tasks[t].wait_canvas = 0;
            tasks[t].sleep_until = 0;
            tasks[t].state = TASK_READY;
        } else if (tasks[t].wait_kbd != 0) {
            int cid = (int)tasks[t].wait_kbd - 1;
            if (cid >= 0 && cid < kbd_console_count &&
                kbd_has_press(cid)) {
                tasks[t].wait_kbd = 0;
                tasks[t].state = TASK_READY;
            } else {
                tasks[t].state = TASK_BLOCKED;
            }
        } else if (tasks[t].wait_pipe != 0) {
            int pid_ = (int)tasks[t].wait_pipe - 1;
            if (pipe_wait_ready(pid_, tasks[t].wait_pipe_write)) {
                tasks[t].wait_pipe = 0;
                tasks[t].wait_pipe_write = 0;
                tasks[t].state = TASK_READY;
            } else {
                tasks[t].state = TASK_BLOCKED;
            }
        } else if (tasks[t].sleep_until != 0) {
            if ((int)(ticks - tasks[t].sleep_until) < 0) {
                tasks[t].state = TASK_BLOCKED;
            } else {
                tasks[t].sleep_until = 0;
                tasks[t].state = TASK_READY;
            }
        } else {
            tasks[t].state = TASK_READY;
        }
    } else {
        tasks[t].state = TASK_READY;
    }
    irq_restore_flags(flags);
    return 1;
}

static int run_user_module_ex(const char *name, int argc,
                              const char *const *argv);

/* Forward declarations: the implementations live next to the RAMFS helpers. */
static int ramfile_find(const char *name);
static int ramfile_rw(struct ramfile *r, u32 off, u8 *buf, u32 len, int wr);
static int ramfs_load_file_to(const char *name, u8 *dst, u32 max,
                              u32 *out_size);
static int vfs_load_file_to(const char *name, u8 *dst, u32 max,
                            u32 *out_size, int *out_from_ramfs);

static int image_is_ump1(const u8 *p, u32 size) {
    return size >= 20 && p[0] == 'U' && p[1] == 'M' && p[2] == 'P' && p[3] == '1';
}

static int ump1_header_ok(const struct module_header *h, u32 size) {
    return h->image_size <= size && h->entry_offset < h->image_size &&
           h->image_size <= BIG_IMAGE_MAX &&
           h->bss_size <= BIG_IMAGE_MAX - h->image_size;
}

static int image_is_mex1(const u8 *p, u32 size) {
    return size >= 64 && p[0] == 'M' && p[1] == 'E' &&
           p[2] == 'X' && p[3] == '1';
}

static int mex1_header_ok(const struct mex1_header *h, u32 size) {
    if (size < 64)
        return 0;
    if (h->magic[0] != 'M' || h->magic[1] != 'E' ||
        h->magic[2] != 'X' || h->magic[3] != '1')
        return 0;
    if (h->abi_ver < 1 || h->abi_ver > MINIOS_ABI_VERSION)
        return 0;
    if (h->header_size < 64 || h->header_size > size)
        return 0;
    if (h->image_size == 0 || h->image_size > size - h->header_size)
        return 0;
    if (h->entry_offset >= h->image_size)
        return 0;
    if (h->image_size > BIG_IMAGE_MAX)
        return 0;
    if (h->bss_size > BIG_IMAGE_MAX - h->image_size)
        return 0;
    if (h->ro_size > h->image_size)
        return 0;
    return 1;
}

/* Shared loader for the four execution paths: the image is already staged at
 * BIG_CODE_PHYS.  Recognises MEX1, UMP1 and legacy raw binaries (<= 4096 B). */
static const char *staged_task_name(const struct mex1_header *mx,
                                    const char *fallback) {
    static char name[16];
    if (!mx->app_name[0])
        return fallback;
    int i = 0;
    while (i < 15 && mx->app_name[i]) {
        name[i] = mx->app_name[i];
        i++;
    }
    name[i] = 0;
    return name;
}

static int task_create_staged(const char *name, u32 size, int *out_big,
                              u32 *out_sb, u32 *out_st) {
    u8 *base = (u8 *)BIG_CODE_STAGE;
    int big = 1;
    u32 sb = BIG_USER_STACK;
    u32 st = BIG_USER_STACK + BIG_STACK_SIZE;
    int slot = -1;

    const char *base_name = path_basename(name);
    if (image_is_mex1(base, size)) {
        struct mex1_header *mx = (struct mex1_header *)base;
        if (!mex1_header_ok(mx, size)) {
            if (mx->abi_ver > MINIOS_ABI_VERSION)
                gui_sys_print("[mex] unsupported ABI version.\n");
            else
                gui_sys_print("[mex] bad header.\n");
        } else {
            slot = task_create_big_ex(staged_task_name(mx, base_name),
                                      base + mx->header_size,
                                      mx->image_size, mx->bss_size,
                                      mx->entry_offset, mx->ro_size);
        }
    } else if (image_is_ump1(base, size)) {
        struct module_header *h = (struct module_header *)base;
        if (!ump1_header_ok(h, size)) {
            gui_sys_print("[user-mod] bad UMP1 header.\n");
        } else {
            slot = task_create_big(base_name, h->image_size, h->bss_size,
                                   h->entry_offset);
        }
    } else if (size <= FS_MAX_FILE) {
        big = 0;
        slot = task_create(base_name, base, base + size);
        if (slot >= 0) {
            sb = tasks[slot].vm->stack_va;
            st = tasks[slot].vm->stack_va + tasks[slot].vm->stack_pages * 0x1000u;
        }
    } else {
        gui_sys_print("[disk] binary too large (need UMP1/MEX1).\n");
    }
    if (out_big)
        *out_big = big;
    if (out_sb)
        *out_sb = sb;
    if (out_st)
        *out_st = st;
    return slot;
}

static int name_is_py(const char *name) {
    int n = 0;
    while (name[n]) n++;
    return n >= 3 && name[n - 3] == '.' &&
           (name[n - 2] == 'P' || name[n - 2] == 'p') &&
           (name[n - 1] == 'Y' || name[n - 1] == 'y');
}

static int task_spawn_user(const char *name) {
    if (!scheduler_active || current_task < 0 || current_task >= task_cap)
        return 0;
    char kpath[256];
    copy_cstr(name, kpath, sizeof(kpath));
    if (name_is_py(kpath)) {
        const char *argv[2] = { "py", kpath };
        int ok = run_user_module_ex("MPY.BIN", 2, argv);
        __asm__ __volatile__("cli");
        if (!ok)
            return 0;
        int child = last_created_slot;
        if (child <= 0 || child >= task_cap)
            return 0;
        tasks[child].parent_pid = tasks[current_task].pid;
        tasks[child].console_id = tasks[current_task].console_id;
        return (int)tasks[child].pid;
    }
    u32 size = 0;
    int child = -1;
    u8 *base = (u8 *)BIG_CODE_STAGE;
    if (!kernel_mod_lock())
        return 0;
    __asm__ __volatile__("sti");
    int ok = vfs_load_file_to(kpath, base, BIG_CODE_STAGE_MAX, &size, 0);
    __asm__ __volatile__("cli");
    if (ok && size == 0)
        ok = 0;
    int big;
    u32 sb, st;
    child = ok ? task_create_staged(kpath, size, &big, &sb, &st) : -1;
    kernel_mod_unlock();
    if (child < 0)
        return 0;
    tasks[child].parent_pid = tasks[current_task].pid;
    tasks[child].console_id = tasks[current_task].console_id;
    return (int)tasks[child].pid;
}

static int user_str_ok(u32 ptr, u32 max);

/* Copy a user-space argv array onto a child's user stack. */
static int build_user_args_on_stack(int slot, u32 argc, u32 uargv,
                                    u32 stack_base, u32 stack_top) {
    if (argc > 32 || tasks[slot].vm->stack_va == 0)
        return 0;
    u32 sp = stack_top;
    u32 ptrs[32];

    for (u32 i = 0; i < argc; i++) {
        u32 up = ((const u32 *)uargv)[i];
        if (!user_str_ok(up, 256))
            return 0;
        int len = 0;
        while (len < 256 && *(volatile u8 *)(up + (u32)len) != 0)
            len++;
        if (len == 256)
            return 0;
        sp -= (u32)len + 1;
        if (sp < stack_base + 64)
            return 0;
        for (int j = 0; j <= len; j++) {
            if (!user_write_u8(slot, sp + (u32)j, *(volatile u8 *)(up + (u32)j)))
                return 0;
        }
        ptrs[i] = sp;
    }
    sp &= ~3u;
    if (sp < stack_base + 64u + (argc + 2u) * 4u)
        return 0;
    sp -= 4;
    if (!user_write_u32(slot, sp, 0))
        return 0;
    for (int i = (int)argc - 1; i >= 0; i--) {
        sp -= 4;
        if (!user_write_u32(slot, sp, ptrs[i]))
            return 0;
    }
    sp -= 4;
    if (!user_write_u32(slot, sp, argc))
        return 0;
    ((u32 *)tasks[slot].esp)[11] = sp;
    return 1;
}

static int stage_module_for_spawn(const char *name, u32 *out_size);
/* stage + create as one critical section: the create reads the staging window
 * that stage() wrote, so the lock has to span both. */
static int stage_and_create(const char *name, int *out_big, u32 *out_sb, u32 *out_st);

static int task_spawn_args(const char *name, u32 argv, u32 argc) {
    if (!scheduler_active || current_task < 0 || current_task >= task_cap)
        return 0;
    if (argc > 32 || (argc > 0 && (argv < 0x400000 || argv >= USER_END)))
        return 0;
    u32 stack_base = BIG_USER_STACK;
    u32 stack_top = BIG_USER_STACK + BIG_STACK_SIZE;
    int big;
    int child = stage_and_create(name, &big, &stack_base, &stack_top);
    if (child < 0)
        return 0;
    tasks[child].parent_pid = tasks[current_task].pid;
    tasks[child].console_id = tasks[current_task].console_id;

    if (!build_user_args_on_stack(child, argc, argv, stack_base, stack_top)) {
        task_abort_slot(child);
        return 0;
    }
    return (int)tasks[child].pid;
}

static int task_wait_block(u32 want_pid, int nohang, u32 frame) {
    u32 my_pid = tasks[current_task].pid;
    int child = -1;
    for (int t = 0; t < task_cap; t++) {
        if (tasks[t].state == TASK_FREE || tasks[t].parent_pid != my_pid)
            continue;
        if (want_pid != 0 && tasks[t].pid != want_pid)
            continue;
        child = t;
        if (tasks[t].state == TASK_DONE)
            break;
    }
    if (child < 0)
        return -1;
    if (tasks[child].state == TASK_DONE) {
        u32 status = tasks[child].exit_code;
        u32 child_pid = tasks[child].pid;
        tasks[child].parent_pid = 0;
        /* Frames are freed by the task0 reaper only; this waiter must not
         * sleep inside task_free_frames (it could be killed mid-way). */
        for (;;) {
            u32 flags = irq_save_flags();
            if (tasks[child].state != TASK_DONE || tasks[child].pid != child_pid) {
                irq_restore_flags(flags);
                break;
            }
            if (!tasks[child].freeing && tasks[child].frames_freed &&
                task_can_retire(child)) {
                task_retire_slot(child);
                irq_restore_flags(flags);
                break;
            }
            irq_restore_flags(flags);
            thread_wait_yield();
        }
        SYS_RET(frame) = status;
        return 0;
    }
    if (nohang) {
        SYS_RET(frame) = 0xFFFFFFFEu;
        return 0;
    }

    tasks[current_task].waiting_pid = want_pid;
    tasks[current_task].state = TASK_BLOCKED;
    sched_yield();
    SYS_RET(frame) = tasks[current_task].wait_status;
    tasks[current_task].wait_status = 0;
    return 0;
}

static void adopt_children(int slot) {
    u32 pid = tasks[slot].pid;
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state != TASK_FREE && tasks[t].parent_pid == pid) {
            tasks[t].parent_pid = 0;
            /* A DONE child that was already reaped has reap_pending==0, so
             * the reaper will not look at it again: retire it here. */
            if (task_can_retire(t))
                task_retire_slot(t);
        }
    }
}

/* Deferred exit bookkeeping for a DONE task (idempotent; task_exit already
 * did the same work for a self-exit, while externally marked-dead tasks only
 * get it here from the reaper / waiter / joiner). */
static void task_finish_dead(int slot) {
    if (slot <= 0 || slot >= task_cap || tasks[slot].state == TASK_FREE)
        return;
    u32 pid = tasks[slot].pid;
    int cid = tasks[slot].console_id;
    adopt_children(slot);
    task_release_io_owners(pid);
    extern void gui_canvas_release_owner(u32 pid);
    tasks[slot].canvas_handle = 0;
    tasks[slot].modal_depth = 0;
    gui_canvas_release_owner(pid);
    if (cid >= 0 && !console_has_live_task(cid))
        request_console_prompt(cid);
}

static void task_sleep_block(u32 ms, u32 frame) {
    if (ms == 0) {
        SYS_RET(frame) = 0;
        return;
    }
    tasks[current_task].state = TASK_BLOCKED;
    tasks[current_task].sleep_until = ticks + ms / 10 + 1;
    SYS_RET(frame) = 0;
    sched_yield();
}

void kernel_wake_canvas_owner(u32 pid) {
    if (pid == 0u || !scheduler_active)
        return;
    u32 flags = irq_save_flags();
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state == TASK_BLOCKED && tasks[t].wait_canvas &&
            tasks[t].pid == pid) {
            tasks[t].wait_canvas = 0;
            tasks[t].sleep_until = 0;
            tasks[t].state = TASK_READY;
            break;
        }
    }
    irq_restore_flags(flags);
}

static void task_canvas_wait_any_block(u32 ms, u32 frame) {
    u32 pid = tasks[current_task].pid;
    u32 flags = irq_save_flags();
    if (gui_canvas_has_event_any(pid)) {
        irq_restore_flags(flags);
        SYS_RET(frame) = 1u;
        return;
    }
    if (ms == 0u || !scheduler_active ||
        current_task <= 0 || current_task >= task_cap) {
        irq_restore_flags(flags);
        SYS_RET(frame) = 0u;
        return;
    }
    if (ms > 60000u)
        ms = 60000u;
    tasks[current_task].wait_canvas = 1;
    tasks[current_task].sleep_until = ticks + ms / 10u + 1u;
    tasks[current_task].state = TASK_BLOCKED;
    irq_restore_flags(flags);
    sched_yield();
    flags = irq_save_flags();
    tasks[current_task].wait_canvas = 0;
    tasks[current_task].sleep_until = 0;
    int has = gui_canvas_has_event_any(tasks[current_task].pid);
    irq_restore_flags(flags);
    SYS_RET(frame) = has ? 1u : 0u;
}

static void task_canvas_wait_block(u32 ms, u32 frame) {
    u32 flags = irq_save_flags();
    if (gui_canvas_has_event()) {
        irq_restore_flags(flags);
        SYS_RET(frame) = 1u;
        return;
    }
    if (ms == 0u || !scheduler_active ||
        current_task <= 0 || current_task >= task_cap) {
        irq_restore_flags(flags);
        SYS_RET(frame) = 0u;
        return;
    }
    if (ms > 60000u)
        ms = 60000u;
    tasks[current_task].wait_canvas = 1;
    tasks[current_task].sleep_until = ticks + ms / 10u + 1u;
    tasks[current_task].state = TASK_BLOCKED;
    irq_restore_flags(flags);
    sched_yield();
    flags = irq_save_flags();
    tasks[current_task].wait_canvas = 0;
    tasks[current_task].sleep_until = 0;
    int has = gui_canvas_has_event();
    irq_restore_flags(flags);
    SYS_RET(frame) = has ? 1u : 0u;
}

int run_pack_program(const char *name) {
    int idx = pack_find(name);
    if (idx < 0) {
        gui_sys_print("[pack] program not found.\n");
        return 0;
    }
    struct pack_entry *e = pack_entry_at(idx);
    const u8 *src = (const u8 *)(PACK_BASE + e->offset);
    const u8 *end = src + e->size;

    __asm__ __volatile__("cli");
    gdt_install();
    idt_set_flags(0x80, (u32)syscall_stub, 0xEE);
    /* Task 0 already owns scheduler state; do not clear peers. */

    int slot = task_create(name, src, end);
    if (slot < 0) {
        gui_sys_print("[task] no free task slot.\n");
        __asm__ __volatile__("sti");
        return 0;
    }
    start_tasks(slot);
    return 1;
}

void run_task_demo(void) {
    int ai = pack_find("A.BIN");
    int bi = pack_find("B.BIN");
    int ci = pack_find("C.BIN");
    if (ai < 0 || bi < 0 || ci < 0) {
        gui_sys_print("[pack] A.BIN/B.BIN/C.BIN missing.\n");
        return;
    }
    struct pack_entry *ae = pack_entry_at(ai);
    struct pack_entry *be = pack_entry_at(bi);
    struct pack_entry *ce = pack_entry_at(ci);
    const u8 *as = (const u8 *)(PACK_BASE + ae->offset);
    const u8 *bs = (const u8 *)(PACK_BASE + be->offset);
    const u8 *cs = (const u8 *)(PACK_BASE + ce->offset);

    __asm__ __volatile__("cli");
    gdt_install();
    idt_set_flags(0x80, (u32)syscall_stub, 0xEE);
    /* Task 0 already owns scheduler state; do not clear peers. */

    int a = task_create("A.BIN", as, as + ae->size);
    int b = task_create("B.BIN", bs, bs + be->size);
    int c = task_create("C.BIN", cs, cs + ce->size);
    if (a < 0 || b < 0 || c < 0) {
        gui_sys_print("[task] cannot create tasks.\n");
        __asm__ __volatile__("sti");
        return;
    }

    start_tasks(a);
}

static int build_args_on_stack(int slot, u32 argc, const char *const *argv,
                               u32 stack_base, u32 stack_top) {
    if (argc > 32 || tasks[slot].vm->stack_va == 0)
        return 0;
    u32 sp = stack_top;
    u32 ptrs[32];

    for (u32 i = 0; i < argc; i++) {
        const char *s = argv[i];
        if (!s)
            return 0;
        int len = 0;
        while (len < 256 && s[len])
            len++;
        if (len == 256)
            return 0;
        sp -= (u32)len + 1;
        if (sp < stack_base + 64)
            return 0;
        for (int j = 0; j <= len; j++) {
            if (!user_write_u8(slot, sp + (u32)j, (u8)s[j]))
                return 0;
        }
        ptrs[i] = sp;
    }
    sp &= ~3u;
    if (sp < stack_base + 64u + (argc + 2u) * 4u)
        return 0;
    sp -= 4;
    if (!user_write_u32(slot, sp, 0))
        return 0;
    for (int i = (int)argc - 1; i >= 0; i--) {
        sp -= 4;
        if (!user_write_u32(slot, sp, ptrs[i]))
            return 0;
    }
    sp -= 4;
    if (!user_write_u32(slot, sp, argc))
        return 0;
    ((u32 *)tasks[slot].esp)[11] = sp;
    return 1;
}

#define WARM_CACHE_SLOTS 4
struct warm_module {
    u8 used;
    char name[16];
    u32 phys;
    u32 pages;
    u32 size;
};
static struct warm_module warm_modules[WARM_CACHE_SLOTS];
volatile u32 user_module_last_ticks;
volatile u32 user_module_cold_ticks;
volatile u32 user_module_warm_ticks;
volatile u32 user_module_last_size;
volatile u8 user_module_cache_hit;

static int warm_name_eq(const char *a, const char *b) {
    for (int i = 0; i < 16; i++) {
        u8 ca = (u8)a[i];
        u8 cb = (u8)b[i];
        if (ca == 0 && cb == 0)
            return 1;
        if (ca == 0 || cb == 0)
            return 0;
        if (upper_char(ca) != upper_char(cb))
            return 0;
    }
    return 1;
}

static int warm_find(const char *name) {
    for (int i = 0; i < WARM_CACHE_SLOTS; i++) {
        if (warm_modules[i].used && warm_name_eq(warm_modules[i].name, name))
            return i;
    }
    return -1;
}

static void warm_store(const char *name, u32 size) {
    int slot = -1;
    for (int i = 0; i < WARM_CACHE_SLOTS; i++) {
        if (!warm_modules[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0 || size == 0 || size > BIG_CODE_STAGE_MAX)
        return;
    u32 pages = (size + 0xFFFu) / 0x1000u;
    u32 phys = frame_alloc_pages(pages);
    if (!phys)
        return;
    u8 *dst = (u8 *)direct_ptr(phys);
    const u8 *src = (const u8 *)BIG_CODE_STAGE;
    for (u32 i = 0; i < size; i++)
        dst[i] = src[i];
    warm_modules[slot].used = 1;
    warm_modules[slot].phys = phys;
    warm_modules[slot].pages = pages;
    warm_modules[slot].size = size;
    for (int i = 0; i < 16; i++)
        warm_modules[slot].name[i] = name[i];
}

static void warm_copy(int slot, u32 size) {
    const u8 *src = (const u8 *)direct_ptr(warm_modules[slot].phys);
    u8 *dst = (u8 *)BIG_CODE_STAGE;
    for (u32 i = 0; i < size; i++)
        dst[i] = src[i];
}

static int warm_cache_eligible(const char *name) {
    return warm_name_eq(name, "MPY.BIN") ||
           warm_name_eq(name, "CC.BIN") ||
           warm_name_eq(name, "CC.MEX") ||
           warm_name_eq(name, "SHELL.MEX");
}

/* Stage a module into BIG_CODE_PHYS under cli, using warm_modules for the
 * core system binaries while always giving RAMFS priority. */
static int stage_module_for_spawn(const char *name, u32 *out_size) {
    u32 size = 0;
    int from_ramfs = 0;
    char kpath[256];
    copy_cstr(name, kpath, sizeof(kpath));
    if (is_hd_path(kpath)) {
        __asm__ __volatile__("sti");
        int ok = fs_load_file_to(kpath, (u8 *)BIG_CODE_STAGE, BIG_CODE_STAGE_MAX, &size);
        __asm__ __volatile__("cli");
        if (!ok || size == 0)
            return 0;
        *out_size = size;
        return 1;
    }
    const char *cname = strip_c_drive(kpath);
    if (ramfile_find(cname) >= 0) {
        __asm__ __volatile__("sti");
        int ok = ramfs_load_file_to(cname, (u8 *)BIG_CODE_STAGE, BIG_CODE_STAGE_MAX, &size);
        __asm__ __volatile__("cli");
        if (!ok || size == 0)
            return 0;
        from_ramfs = 1;
    } else {
        int cache = warm_find(cname);
        if (cache >= 0) {
            size = warm_modules[cache].size;
            warm_copy(cache, size);
        } else {
            __asm__ __volatile__("sti");
            int ok = fs_load_file_to(cname, (u8 *)BIG_CODE_STAGE, BIG_CODE_STAGE_MAX, &size);
            __asm__ __volatile__("cli");
            if (!ok || size == 0)
                return 0;
            if (!from_ramfs && warm_cache_eligible(cname))
                warm_store(cname, size);
        }
    }
    *out_size = size;
    return 1;
}

static int stage_and_create(const char *name, int *out_big, u32 *out_sb, u32 *out_st) {
    u32 size = 0;
    int slot = -1;
    if (!kernel_mod_lock())
        return -1;
    if (stage_module_for_spawn(name, &size) && size != 0)
        slot = task_create_staged(name, size, out_big, out_sb, out_st);
    kernel_mod_unlock();
    return slot;
}

int kernel_spawn_shell(int cid, int is_login) {
    if (!scheduler_active || cid < 0 || cid >= kbd_console_count)
        return 0;
    u32 flags = irq_save_flags();
    __asm__ __volatile__("cli");
    int big;
    u32 sb, st;
    int slot = stage_and_create("SHELL.MEX", &big, &sb, &st);
    if (slot < 0) {
        irq_restore_flags(flags);
        return 0;
    }
    tasks[slot].parent_pid = 0;
    tasks[slot].console_id = (u8)cid;
    tasks[slot].is_shell = 1;
    tasks[slot].bg = 0;
    const char *argv[2];
    argv[0] = "shell";
    int argc = 1;
    if (is_login)
        argv[argc++] = "--login";
    if (!build_args_on_stack(slot, (u32)argc, argv, sb, st)) {
        task_abort_slot(slot);
        irq_restore_flags(flags);
        return 0;
    }
    int pid = (int)tasks[slot].pid;
    irq_restore_flags(flags);
    return pid;
}

int kernel_spawn_desktop(void) {
    if (!scheduler_active)
        return 0;
    u32 flags = irq_save_flags();
    __asm__ __volatile__("cli");
    int big;
    u32 sb, st;
    int slot = stage_and_create("FILES.MEX", &big, &sb, &st);
    if (slot < 0) {
        irq_restore_flags(flags);
        return 0;
    }
    tasks[slot].parent_pid = 0;
    tasks[slot].console_id = 0xFFu;
    tasks[slot].is_shell = 0;
    tasks[slot].bg = 1;
    const char *argv[2] = { "files", "--desktop" };
    if (!build_args_on_stack(slot, 2u, argv, sb, st)) {
        task_abort_slot(slot);
        irq_restore_flags(flags);
        return 0;
    }
    int pid = (int)tasks[slot].pid;
    irq_restore_flags(flags);
    return pid;
}

/* Launch a GUI app with no console window (console_id = 0xFF).  Used by the
 * AUTOEXEC.APP boot hook and equivalent to the desktop's icon launcher. */
static int kernel_spawn_bg_app(const char *name) {
    if (!scheduler_active || !name || !name[0])
        return 0;
    u32 flags = irq_save_flags();
    __asm__ __volatile__("cli");
    int big;
    u32 sb, st;
    int slot = stage_and_create(name, &big, &sb, &st);
    if (slot < 0) {
        irq_restore_flags(flags);
        return 0;
    }
    tasks[slot].parent_pid = 0;
    tasks[slot].console_id = 0xFFu;
    tasks[slot].is_shell = 0;
    tasks[slot].bg = 1;
    if (!build_args_on_stack(slot, 0u, (const char *const *)0, sb, st)) {
        task_abort_slot(slot);
        irq_restore_flags(flags);
        return 0;
    }
    int pid = (int)tasks[slot].pid;
    irq_restore_flags(flags);
    return pid;
}

static int run_user_module_ex(const char *name, int argc,
                              const char *const *argv) {
    u32 start_ticks = ticks;
    u32 size = 0;
    int cache = warm_find(name);
    int cache_hit = 0;
    int from_ramfs = 0;

    if (ramfile_find(name) >= 0) {
        /* RAMFS wins over the disk copy and the warm cache: never run a
         * stale image after a recompile. */
        if (!ramfs_load_file_to(name, (u8 *)BIG_CODE_STAGE, BIG_CODE_STAGE_MAX,
                                &size)) {
            gui_sys_print("[user-mod] load failed.\n");
            return 0;
        }
        from_ramfs = 1;
    } else if (cache >= 0) {
        size = warm_modules[cache].size;
    } else if (!fs_load_file_to(name, (u8 *)BIG_CODE_STAGE, BIG_CODE_STAGE_MAX, &size)) {
        gui_sys_print("[user-mod] load failed.\n");
        return 0;
    }

    __asm__ __volatile__("cli");
    gdt_install();
    idt_set_flags(0x80, (u32)syscall_stub, 0xEE);
    /* Task 0 already owns scheduler state; do not clear peers. */

    if (!from_ramfs && cache >= 0) {
        warm_copy(cache, size);
        cache_hit = 1;
    }

    u8 *base = (u8 *)BIG_CODE_STAGE;
    if (size == 0 ||
        (!image_is_mex1(base, size) && !image_is_ump1(base, size) &&
         size > FS_MAX_FILE)) {
        gui_sys_print("[user-mod] bad header.\n");
        __asm__ __volatile__("sti");
        return 0;
    }

    if (!cache_hit && !from_ramfs)
        warm_store(name, size);

    int big;
    u32 sb, st;
    int slot = task_create_staged(name, size, &big, &sb, &st);
    if (slot < 0) {
        gui_sys_print("[user-mod] cannot create task.\n");
        __asm__ __volatile__("sti");
        return 0;
    }
    if (argc > 0 &&
        !build_args_on_stack(slot, (u32)argc, argv, sb, st)) {
        task_abort_slot(slot);
        gui_sys_print("[user-mod] argv does not fit.\n");
        __asm__ __volatile__("sti");
        return 0;
    }
    u32 elapsed = ticks - start_ticks;
    user_module_last_ticks = elapsed;
    if (cache_hit)
        user_module_warm_ticks = elapsed;
    else
        user_module_cold_ticks = elapsed;
    user_module_last_size = size;
    user_module_cache_hit = (u8)cache_hit;
    start_tasks(slot);
    return 1;
}

int run_two_python(const char *a, const char *b) {
    u32 size = 0;
    if (!fs_load_file_to("MPY.BIN", (u8 *)BIG_CODE_STAGE, BIG_CODE_STAGE_MAX, &size)) {
        gui_sys_print("[py2] MPY.BIN load failed.\n");
        return 0;
    }
    struct module_header *h = (struct module_header *)BIG_CODE_STAGE;
    if (h->magic[0] != 'U' || h->magic[1] != 'M' ||
        h->magic[2] != 'P' || h->magic[3] != '1' ||
        h->image_size > size || h->bss_size > BIG_IMAGE_MAX - h->image_size) {
        gui_sys_print("[py2] bad MPY.BIN header.\n");
        return 0;
    }
    int s0 = task_create_big("MPY.BIN", h->image_size, h->bss_size, h->entry_offset);
    int s1 = task_create_big("MPY.BIN", h->image_size, h->bss_size, h->entry_offset);
    if (s0 < 0 || s1 < 0) {
        if (s0 >= 0) { task_abort_slot(s0); }
        if (s1 >= 0) { task_abort_slot(s1); }
        gui_sys_print("[py2] no dual big slots.\n");
        return 0;
    }
    const char *a0[2] = { "py", a };
    const char *a1[2] = { "py", b };
    if (!build_args_on_stack(s0, 2, a0, BIG_USER_STACK,
                             BIG_USER_STACK + BIG_STACK_SIZE) ||
        !build_args_on_stack(s1, 2, a1, BIG_USER_STACK,
                             BIG_USER_STACK + BIG_STACK_SIZE)) {
        task_abort_slot(s0);
        task_abort_slot(s1);
        gui_sys_print("[py2] args failed.\n");
        return 0;
    }
    tasks[s0].console_id = 0;
    tasks[s1].console_id = 1;
    __asm__ __volatile__("cli");
    start_tasks(s0);
    __asm__ __volatile__("sti");
    return 1;
}

int run_three_python(const char *a, const char *b, const char *c) {
    u32 size = 0;
    if (!fs_load_file_to("MPY.BIN", (u8 *)BIG_CODE_STAGE, BIG_CODE_STAGE_MAX, &size)) {
        gui_sys_print("[py3] MPY.BIN load failed.\n");
        return 0;
    }
    struct module_header *h = (struct module_header *)BIG_CODE_STAGE;
    if (h->magic[0] != 'U' || h->magic[1] != 'M' ||
        h->magic[2] != 'P' || h->magic[3] != '1' ||
        h->image_size > size || h->bss_size > BIG_IMAGE_MAX - h->image_size) {
        gui_sys_print("[py3] bad MPY.BIN header.\n");
        return 0;
    }
    int slots[3];
    for (int i = 0; i < 3; i++)
        slots[i] = task_create_big("MPY.BIN", h->image_size, h->bss_size, h->entry_offset);
    for (int i = 0; i < 3; i++)
        if (slots[i] < 0) {
            for (int j = 0; j < 3; j++)
                if (slots[j] >= 0) {
                    task_abort_slot(slots[j]);
                }
            gui_sys_print("[py3] no three big slots.\n");
            return 0;
        }
    const char *av[3][2] = { { "py", a }, { "py", b }, { "py", c } };
    for (int i = 0; i < 3; i++) {
        if (!build_args_on_stack(slots[i], 2, av[i], BIG_USER_STACK,
                                 BIG_USER_STACK + BIG_STACK_SIZE)) {
            for (int j = 0; j < 3; j++) {
                task_abort_slot(slots[j]);
            }
            gui_sys_print("[py3] args failed.\n");
            return 0;
        }
        tasks[slots[i]].console_id = (u8)i;
    }
    __asm__ __volatile__("cli");
    start_tasks(slots[0]);
    __asm__ __volatile__("sti");
    return 1;
}

int run_four_python(const char *a, const char *b, const char *c, const char *d) {
    u32 size = 0;
    if (!fs_load_file_to("MPY.BIN", (u8 *)BIG_CODE_STAGE, BIG_CODE_STAGE_MAX, &size))
        return 0;
    struct module_header *h = (struct module_header *)BIG_CODE_STAGE;
    if (h->magic[0] != 'U' || h->magic[1] != 'M' ||
        h->magic[2] != 'P' || h->magic[3] != '1' ||
        h->image_size > size || h->bss_size > BIG_IMAGE_MAX - h->image_size)
        return 0;
    int slots[4];
    for (int i = 0; i < 4; i++)
        slots[i] = task_create_big("MPY.BIN", h->image_size, h->bss_size,
                                   h->entry_offset);
    for (int i = 0; i < 4; i++)
        if (slots[i] < 0) {
            for (int j = 0; j < 4; j++)
                if (slots[j] >= 0) {
                    task_abort_slot(slots[j]);
                }
            gui_sys_print("[py4] no four big slots.\n");
            return 0;
        }
    const char *av[4][2] = { { "py", a }, { "py", b }, { "py", c }, { "py", d } };
    for (int i = 0; i < 4; i++) {
        if (!build_args_on_stack(slots[i], 2, av[i], BIG_USER_STACK,
                                 BIG_USER_STACK + BIG_STACK_SIZE)) {
            for (int j = 0; j < 4; j++) {
                task_abort_slot(slots[j]);
            }
            gui_sys_print("[py4] args failed.\n");
            return 0;
        }
        tasks[slots[i]].console_id = (u8)i;
    }
    __asm__ __volatile__("cli");
    start_tasks(slots[0]);
    __asm__ __volatile__("sti");
    return 1;
}

int run_n_python(const char *const *names, int n) {
    if (n < 1 || n > 8)
        return 0;
    u32 size = 0;
    if (!fs_load_file_to("MPY.BIN", (u8 *)BIG_CODE_STAGE, BIG_CODE_STAGE_MAX, &size))
        return 0;
    struct module_header *h = (struct module_header *)BIG_CODE_STAGE;
    if (h->magic[0] != 'U' || h->magic[1] != 'M' ||
        h->magic[2] != 'P' || h->magic[3] != '1' ||
        h->image_size > size || h->bss_size > BIG_IMAGE_MAX - h->image_size)
        return 0;
    int slots[8];
    for (int i = 0; i < n; i++) {
        slots[i] = task_create_big("MPY.BIN", h->image_size, h->bss_size,
                                   h->entry_offset);
        if (slots[i] >= 0)
            tasks[slots[i]].console_id = (u8)i;
    }
    for (int i = 0; i < n; i++)
        if (slots[i] < 0) {
            for (int j = 0; j < n; j++)
                if (slots[j] >= 0) {
                    task_abort_slot(slots[j]);
                }
            return 0;
        }
    const char *av[8][2];
    for (int i = 0; i < n; i++) {
        av[i][0] = "py";
        av[i][1] = names[i];
    }
    for (int i = 0; i < n; i++) {
        if (!build_args_on_stack(slots[i], 2, av[i], BIG_USER_STACK,
                                 BIG_USER_STACK + BIG_STACK_SIZE)) {
            for (int j = 0; j < n; j++) {
                task_abort_slot(slots[j]);
            }
            return 0;
        }
        tasks[slots[i]].console_id = (u8)i;
    }
    __asm__ __volatile__("cli");
    start_tasks(slots[0]);
    __asm__ __volatile__("sti");
    return 1;
}

int run_user_module(const char *name) {
    return run_user_module_ex(name, 0, 0);
}

int run_user_module_args(const char *name, int argc, const char *const *argv) {
    return run_user_module_ex(name, argc, argv);
}

int exec_file_args(const char *name, int argc, const char *const *argv) {
    u32 size = 0;
    u8 *base = (u8 *)BIG_CODE_STAGE;

    if (!vfs_load_file_to(name, base, BIG_CODE_STAGE_MAX, &size, 0)) {
        gui_sys_print("[disk] file not found or read failed.\n");
        return 0;
    }
    if (size == 0) {
        gui_sys_print("[disk] empty file.\n");
        return 0;
    }

    __asm__ __volatile__("cli");
    gdt_install();
    idt_set_flags(0x80, (u32)syscall_stub, 0xEE);
    /* Task 0 already owns scheduler state; do not clear peers. */

    int slot = -1;
    int big;
    u32 sb, st;
    slot = task_create_staged(name, size, &big, &sb, &st);
    if (slot >= 0 && argc > 0 &&
        !build_args_on_stack(slot, (u32)argc, argv, sb, st)) {
        task_abort_slot(slot);
        gui_sys_print("[disk] argv does not fit.\n");
        __asm__ __volatile__("sti");
        return 0;
    }
    if (slot < 0) {
        gui_sys_print("[task] no free task slot or bad image.\n");
        __asm__ __volatile__("sti");
        return 0;
    }
    start_tasks(slot);
    return 1;
}

int exec_disk(const char *name) {
    return exec_file_args(name, 0, 0);
}

static int name16_eq(const char *a, const char *b) {
    for (int i = 0; i < 16; i++) {
        u8 ca = (u8)a[i];
        u8 cb = (u8)b[i];
        if (ca == 0 && cb == 0)
            return 1;
        if (ca == 0 || cb == 0)
            return 0;
        if (upper_char(ca) != upper_char(cb))
            return 0;
    }
    return 1;
}

static void wake_pipe_tasks(int id) {
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state == TASK_BLOCKED && tasks[t].wait_pipe == (u32)(id + 1)) {
            tasks[t].wait_pipe = 0;
            tasks[t].wait_pipe_write = 0;
            tasks[t].state = TASK_READY;
        }
    }
}

static int pipe_wait_ready(int id, int write);

/* ------------------------------------------------------------------------- */
/* Kernel pipes: endpoint reference counting                                 */
/*                                                                           */
/* Each pipe has a read end and a write end.  Every end is reference counted */
/* (`readers` / `writers`): reset() creates one floating reference per end   */
/* (`init_r` / `init_w`) that the first task taking the end over converts    */
/* into its own reference; later holders add one.  A task holds an end as    */
/* its primary slot (pipe_r_id / pipe_w_id) or through the extra references  */
/* created by dup (pipe_dup_r[] / pipe_dup_w[]).  A close only drops what    */
/* the caller actually holds, so one holder leaving never cuts off another.  */
/* EOF / EPIPE happen when the last writer / last reader goes away.          */
/* ------------------------------------------------------------------------- */

static int pipe_task_holds(int t, int id, int write) {
    if (t < 0 || t >= task_cap)
        return 0;
    if (write)
        return tasks[t].pipe_w_id == (u8)(id + 1) || tasks[t].pipe_dup_w[id] != 0;
    return tasks[t].pipe_r_id == (u8)(id + 1) || tasks[t].pipe_dup_r[id] != 0;
}

/* Includes TASK_DONE slots: a task not yet finally freed still owns its refs. */
static int pipe_any_holder(int id, int write) {
    for (int t = 1; t < task_cap; t++)
        if (pipe_task_holds(t, id, write))
            return 1;
    return 0;
}

static void pipe_zero_task_refs(int t, int id) {
    if (t < 0 || t >= task_cap)
        return;
    if (tasks[t].pipe_r_id == (u8)(id + 1))
        tasks[t].pipe_r_id = 0;
    if (tasks[t].pipe_w_id == (u8)(id + 1))
        tasks[t].pipe_w_id = 0;
    if (tasks[t].stdio_in_pipe == (u8)(id + 1))
        tasks[t].stdio_in_pipe = 0;
    if (tasks[t].stdio_out_pipe == (u8)(id + 1))
        tasks[t].stdio_out_pipe = 0;
    tasks[t].pipe_dup_r[id] = 0;
    tasks[t].pipe_dup_w[id] = 0;
}

static void pipe_free(int id) {
    if (id < 0 || id >= NPIPES)
        return;
    u32 flags = irq_save_flags();
    for (int t = 1; t < task_cap; t++)
        pipe_zero_task_refs(t, id);
    if (pipes[id].phys) {
        frame_free_pages(pipes[id].phys, 1);
        pipes[id].phys = 0;
    }
    pipes[id].head = pipes[id].tail = pipes[id].count = 0;
    pipes[id].readers = 0;
    pipes[id].writers = 0;
    pipes[id].init_r = 0;
    pipes[id].init_w = 0;
    pipes[id].owner_pid = 0u;
    pipes[id].used = 0;
    pipes[id].gen++;
    wake_pipe_tasks(id);
    irq_restore_flags(flags);
}

/* After a count changed: wake waiters, free the slot once nobody can use it. */
static void pipe_after_change(int id) {
    if (!pipes[id].used)
        return;
    if (pipes[id].readers == 0 && pipes[id].writers == 0)
        pipe_free(id);
    else
        wake_pipe_tasks(id);
}

/* Give task `t` a reference on one end.  1 = success.  The caller is the
 * trusted kernel side (spawn / console bind): permission was checked on the
 * caller before the request reached us. */
static int pipe_grant(int t, int id, int write) {
    if (id < 0 || id >= NPIPES || t < 1 || t >= task_cap || !pipes[id].used)
        return 0;
    if (pipe_task_holds(t, id, write))
        return 1;
    u32 *cnt = write ? &pipes[id].writers : &pipes[id].readers;
    u8 *init = write ? &pipes[id].init_w : &pipes[id].init_r;
    if (*cnt == 0)
        return 0;
    u8 *primary = write ? &tasks[t].pipe_w_id : &tasks[t].pipe_r_id;
    if (*primary != 0 && *primary != (u8)(id + 1)) {
        /* The task's primary slot already names another pipe.  Keep that
         * reference alive by moving it into the dup counter. */
        int old = (int)*primary - 1;
        u8 *olddup = write ? &tasks[t].pipe_dup_w[old]
                           : &tasks[t].pipe_dup_r[old];
        if (*olddup == 0xFF)
            return 0;
        (*olddup)++;
    }
    *primary = (u8)(id + 1);
    if (*init) {
        *init = 0; /* take over the floating reset reference */
    } else {
        (*cnt)++;
    }
    return 1;
}

static int pipe_claim(int id, int write) {
    int t = current_task;
    if (id < 0 || id >= NPIPES || t <= 0 || t >= task_cap || !pipes[id].used)
        return 0;
    if (pipe_task_holds(t, id, write))
        return 1;
    if (pipes[id].owner_pid != 0u && pipes[id].owner_pid != tasks[t].pid)
        return 0;
    return pipe_grant(t, id, write);
}

/* Drop one reference the current task holds on an end, or a still-floating
 * owner reference.  Returns 0 on success, -1 when the caller holds nothing
 * on that end. */
static int pipe_close_self(int id, int write) {
    int t = current_task;
    if (id < 0 || id >= NPIPES || t <= 0 || t >= task_cap || !pipes[id].used)
        return -1;
    int holds;
    if (write)
        holds = (tasks[t].pipe_w_id == (u8)(id + 1)) + tasks[t].pipe_dup_w[id];
    else
        holds = (tasks[t].pipe_r_id == (u8)(id + 1)) + tasks[t].pipe_dup_r[id];
    if (holds > 0) {
        if (write) {
            if (tasks[t].pipe_dup_w[id] > 0)
                tasks[t].pipe_dup_w[id]--;
            else
                tasks[t].pipe_w_id = 0;
            pipes[id].writers--;
            if (tasks[t].pipe_w_id != (u8)(id + 1) && tasks[t].pipe_dup_w[id] == 0 &&
                tasks[t].stdio_out_pipe == (u8)(id + 1))
                tasks[t].stdio_out_pipe = 0;
        } else {
            if (tasks[t].pipe_dup_r[id] > 0)
                tasks[t].pipe_dup_r[id]--;
            else
                tasks[t].pipe_r_id = 0;
            pipes[id].readers--;
            if (tasks[t].pipe_r_id != (u8)(id + 1) && tasks[t].pipe_dup_r[id] == 0 &&
                tasks[t].stdio_in_pipe == (u8)(id + 1))
                tasks[t].stdio_in_pipe = 0;
        }
        pipe_after_change(id);
        return 0;
    }
    /* Owner without a held reference (the shell's failure cleanup): only a
     * reset reference that nobody has taken over can be released. */
    if (pipes[id].owner_pid == tasks[t].pid) {
        u8 *init = write ? &pipes[id].init_w : &pipes[id].init_r;
        if (*init) {
            *init = 0;
            if (write)
                pipes[id].writers--;
            else
                pipes[id].readers--;
            pipe_after_change(id);
        }
        return 0;
    }
    return -1;
}

static int pipe_dup(int id, int write) {
    int t = current_task;
    if (id < 0 || id >= NPIPES || t <= 0 || t >= task_cap || !pipes[id].used)
        return -1;
    if (write ? pipes[id].writers == 0 : pipes[id].readers == 0)
        return -1;
    if (!pipe_task_holds(t, id, write) && pipes[id].owner_pid != tasks[t].pid)
        return -1;
    u8 *d = write ? &tasks[t].pipe_dup_w[id] : &tasks[t].pipe_dup_r[id];
    if (*d == 0xFF)
        return -1;
    (*d)++;
    if (write)
        pipes[id].writers++;
    else
        pipes[id].readers++;
    return 0;
}

static int pipe_reset(int id) {
    if (id < 0 || id >= NPIPES)
        return -1;
    pipe_free(id);
    u32 flags = irq_save_flags();
    pipes[id].used = 1;
    pipes[id].readers = 1;
    pipes[id].writers = 1;
    pipes[id].init_r = 1;
    pipes[id].init_w = 1;
    pipes[id].owner_pid = (current_task > 0 && current_task < task_cap)
                              ? tasks[current_task].pid : 0u;
    irq_restore_flags(flags);
    return 0;
}

/* A task may touch a pipe when it owns it, holds either end, or when the
 * pipe has no owner (kernel-context reset) -- plus creating a free slot. */
static int pipe_may_use(int id) {
    if (id < 0 || id >= NPIPES)
        return 0;
    if (current_task <= 0 || current_task >= task_cap)
        return 1; /* kernel context */
    if (!pipes[id].used)
        return 1; /* a free slot: creating it is what op 0 is for */
    if (pipes[id].owner_pid == 0u)
        return 1; /* unowned */
    if (pipes[id].owner_pid == tasks[current_task].pid)
        return 1;
    if (pipe_task_holds(current_task, id, 0) ||
        pipe_task_holds(current_task, id, 1))
        return 1;
    return 0;
}

int kernel_pipe_alloc(void) {
    u32 flags = irq_save_flags();
    int r = -1;
    for (int id = 0; id < NPIPES; id++) {
        if (!pipes[id].used) {
            r = (pipe_reset(id) == 0) ? id : -1;
            break;
        }
    }
    irq_restore_flags(flags);
    return r;
}

static int pipe_write(int id, const u8 *buf, u32 len) {
    if (id < 0 || id >= NPIPES || !pipes[id].used ||
        pipes[id].writers == 0 || pipes[id].readers == 0)
        return -1;
    if (!pipes[id].phys) {
        pipes[id].phys = frame_alloc_pages(1);
        if (!pipes[id].phys)
            return -1;
        frame_zero(pipes[id].phys, 1);
    }
    u8 *p = (u8 *)direct_ptr(pipes[id].phys);
    u32 n = 0;
    while (n < len && pipes[id].count < 0x1000u) {
        p[pipes[id].head] = buf[n++];
        pipes[id].head = (u16)((pipes[id].head + 1) & 0xFFF);
        pipes[id].count++;
    }
    if (n)
        wake_pipe_tasks(id);
    return (int)n;
}

static int pipe_read(int id, u8 *buf, u32 max) {
    if (id < 0 || id >= NPIPES || !pipes[id].used || pipes[id].readers == 0)
        return -1;
    if (!pipes[id].phys) {
        if (pipes[id].writers == 0 && pipes[id].count == 0)
            return -1;
        return 0;
    }
    u8 *p = (u8 *)direct_ptr(pipes[id].phys);
    u32 n = 0;
    while (n < max && pipes[id].count) {
        buf[n++] = p[pipes[id].tail];
        pipes[id].tail = (u16)((pipes[id].tail + 1) & 0xFFF);
        pipes[id].count--;
    }
    if (n)
        wake_pipe_tasks(id);
    if (n == 0 && pipes[id].writers == 0)
        return -1;
    return (int)n;
}

static int pipe_wait_ready(int id, int write) {
    if (id < 0 || id >= NPIPES || !pipes[id].used)
        return 1;
    if (write)
        return pipes[id].readers == 0 || pipes[id].count < 0x1000u;
    return pipes[id].count > 0 || pipes[id].writers == 0;
}

/* Release every reference the exiting task holds, then settle the pipes it
 * owned: a pipe nobody holds is freed; otherwise the owner is forgotten and
 * any reset reference still floating on either end is released so other
 * holders observe EOF/EPIPE instead of waiting forever. */
static void pipe_release_task(int slot) {
    if (slot < 0 || slot >= task_cap)
        return;
    u32 flags = irq_save_flags();
    u32 pid = tasks[slot].pid;
    for (int id = 0; id < NPIPES; id++) {
        int r = (tasks[slot].pipe_r_id == (u8)(id + 1)) + tasks[slot].pipe_dup_r[id];
        int w = (tasks[slot].pipe_w_id == (u8)(id + 1)) + tasks[slot].pipe_dup_w[id];
        if (!pipes[id].used)
            continue;
        if (r | w) {
            pipes[id].readers = (pipes[id].readers > (u32)r)
                                    ? pipes[id].readers - (u32)r : 0;
            pipes[id].writers = (pipes[id].writers > (u32)w)
                                    ? pipes[id].writers - (u32)w : 0;
            pipe_after_change(id);
        }
    }
    tasks[slot].pipe_r_id = 0;
    tasks[slot].pipe_w_id = 0;
    tasks[slot].stdio_in_pipe = 0;
    tasks[slot].stdio_out_pipe = 0;
    for (int id = 0; id < NPIPES; id++) {
        tasks[slot].pipe_dup_r[id] = 0;
        tasks[slot].pipe_dup_w[id] = 0;
    }
    for (int id = 0; id < NPIPES; id++) {
        if (!pipes[id].used || pipes[id].owner_pid == 0u ||
            pipes[id].owner_pid != pid)
            continue;
        if (!pipe_any_holder(id, 0) && !pipe_any_holder(id, 1)) {
            pipe_free(id);
            continue;
        }
        pipes[id].owner_pid = 0u;
        if (pipes[id].init_r) {
            pipes[id].init_r = 0;
            if (pipes[id].readers)
                pipes[id].readers--;
        }
        if (pipes[id].init_w) {
            pipes[id].init_w = 0;
            if (pipes[id].writers)
                pipes[id].writers--;
        }
        pipe_after_change(id);
    }
    irq_restore_flags(flags);
}

static int pipe_block_op(int id, int write, u8 *buf, u32 len) {
    if (id < 0 || id >= NPIPES)
        return -1;
    if (len == 0)
        return 0;
    u32 gen = pipes[id].gen;
    for (;;) {
        u32 flags = irq_save_flags();
        int n = write ? pipe_write(id, buf, len)
                      : pipe_read(id, buf, len);
        if (n != 0 || pipe_wait_ready(id, write)) {
            if (write && n == 0 && pipes[id].readers == 0)
                n = -1;
            irq_restore_flags(flags);
            return n;
        }
        if (current_task < 0 || current_task >= task_cap) {
            irq_restore_flags(flags);
            return -1;
        }
        tasks[current_task].wait_pipe = (u32)(id + 1);
        tasks[current_task].wait_pipe_write = (u8)write;
        tasks[current_task].state = TASK_BLOCKED;
        irq_restore_flags(flags);
        sched_yield();
        /* A reset/free while we slept invalidates this wait: the new
         * incumbent pipe must not be read or written by a stale waiter. */
        if (pipes[id].gen != gen) {
            tasks[current_task].wait_pipe = 0;
            tasks[current_task].wait_pipe_write = 0;
            return -1;
        }
        tasks[current_task].wait_pipe = 0;
        tasks[current_task].wait_pipe_write = 0;
    }
}

int kernel_pipe_abort(int id) {
    if (id < 0 || id >= NPIPES)
        return 0;
    pipe_free(id);
    return 1;
}

int kernel_pipe_bind_console(int console, int id, int write) {
    if (id < 0 || id >= NPIPES || console < 0 || !pipes[id].used)
        return 0;
    u32 flags = irq_save_flags();
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state == TASK_FREE || tasks[t].state == TASK_DONE)
            continue;
        if ((int)tasks[t].console_id != console)
            continue;
        u8 ok = (u8)pipe_grant(t, id, write);
        irq_restore_flags(flags);
        return ok ? 1 : 0;
    }
    if (write) {
        if (pipes[id].init_w && pipes[id].writers) {
            pipes[id].init_w = 0;
            pipes[id].writers--;
            pipe_after_change(id);
        }
    } else {
        if (pipes[id].init_r && pipes[id].readers) {
            pipes[id].init_r = 0;
            pipes[id].readers--;
            pipe_after_change(id);
        }
    }
    irq_restore_flags(flags);
    return 0;
}

static int ramfiles_grow(void) {
    int ncap = ramfile_cap ? ramfile_cap * 2 : RAMFILE_INIT_CAP;
    u32 bytes = (u32)ncap * (u32)sizeof(struct ramfile);
    u32 pages = (bytes + 4095u) / 4096u;
    struct ramfile *nr = (struct ramfile *)kernel_alloc_pages_zero(pages);
    if (!nr)
        return 0;
    for (int i = 0; i < ramfile_cap; i++)
        nr[i] = ramfiles[i];
    if (ramfiles)
        kernel_free_pages_ptr(ramfiles, ramfile_buf_pages);
    ramfiles = nr;
    ramfile_cap = ncap;
    ramfile_buf_pages = pages;
    return 1;
}

static int ramfile_ensure_pages(struct ramfile *r, u32 need) {
    if (need <= r->page_cap)
        return 1;
    u32 ncap = r->page_cap ? r->page_cap : 64u;
    while (ncap < need)
        ncap *= 2u;
    u32 bytes = ncap * 8u;
    u32 bpages = (bytes + 4095u) / 4096u;
    u64 *np = (u64 *)kernel_alloc_pages_zero(bpages);
    if (!np)
        return 0;
    for (u32 i = 0; i < r->page_cap; i++)
        np[i] = r->pages[i];
    if (r->pages)
        kernel_free_pages_ptr(r->pages, r->page_buf_pages);
    r->pages = np;
    r->page_cap = ncap;
    r->page_buf_pages = bpages;
    return 1;
}

static int ramfile_find(const char *name) {
    for (int i = 0; i < ramfile_cap; i++) {
        if (ramfiles[i].used && name16_eq(ramfiles[i].name, name))
            return i;
    }
    return -1;
}

static void ramfile_free_from(struct ramfile *r, int first) {
    if (!r || !r->pages)
        return;
    for (u32 p = (u32)first; p < r->page_cap; p++) {
        if (r->pages[p]) {
            frame_free_pages64(r->pages[p], 1);
            r->pages[p] = 0;
        }
    }
    if (first == 0) {
        kernel_free_pages_ptr(r->pages, r->page_buf_pages);
        r->pages = 0;
        r->page_cap = 0;
        r->page_buf_pages = 0;
    }
}

static int ramfile_rw(struct ramfile *r, u32 off, u8 *buf, u32 len, int wr) {
    if (!r || off + len < off)
        return -1;
    if (wr && fs_snapshot_busy)
        return -1;
    u32 done = 0;
    while (done < len) {
        u32 pos = off + done;
        u32 page = pos >> 12;
        u32 in = pos & 0xFFFu;
        u32 chunk = 0x1000u - in;
        if (chunk > len - done)
            chunk = len - done;
        if (wr) {
            if (!ramfile_ensure_pages(r, page + 1u))
                return (int)done;
            if (!r->pages[page]) {
                u64 p = frame_alloc_any_pages(1);
                if (!p)
                    return (int)done;
                frame_zero64(p, 1);
                r->pages[page] = p;
            }
        }
        if (page < r->page_cap && r->pages && r->pages[page]) {
            u8 *pg = (u8 *)kmap_page(r->pages[page]);
            if (!pg)
                return (int)done;
            u8 *dst = pg + in;
            if (wr)
                for (u32 i = 0; i < chunk; i++)
                    dst[i] = buf[done + i];
            else
                for (u32 i = 0; i < chunk; i++)
                    buf[done + i] = dst[i];
            kunmap_page(pg);
        } else if (!wr) {
            for (u32 i = 0; i < chunk; i++)
                buf[done + i] = 0;
        }
        done += chunk;
    }
    return (int)done;
}

/* Read the first non-blank line of a small RAMFS text file.  AUTOEXEC.APP is a
 * one-line launcher: the path of the GUI app to start without a console. */
static int ramfile_read_line(const char *name, char *buf, u32 max) {
    int idx = ramfile_find(name);
    if (idx < 0 || !buf || max < 2u)
        return 0;
    struct ramfile *r = &ramfiles[idx];
    u32 n = r->size;
    if (n >= max)
        n = max - 1u;
    if (n && ramfile_rw(r, 0, (u8 *)buf, n, 0) != (int)n)
        return 0;
    buf[n] = 0;
    u32 start = 0;
    while (start < n &&
           (buf[start] == ' ' || buf[start] == '\t' ||
            buf[start] == '\r' || buf[start] == '\n'))
        start++;
    u32 end = start;
    while (end < n && buf[end] && buf[end] != '\r' && buf[end] != '\n')
        end++;
    while (end > start && (buf[end - 1u] == ' ' || buf[end - 1u] == '\t'))
        end--;
    u32 len = end - start;
    for (u32 i = 0; i < len; i++)
        buf[i] = buf[start + i];
    buf[len] = 0;
    return len > 0u;
}

/* RAMFS-first load helper: a matching RAMFS name always shadows MiniFS. */
static int ramfs_load_file_to(const char *name, u8 *dst, u32 max,
                              u32 *out_size) {
    int idx = ramfile_find(name);
    if (idx < 0)
        return 0;
    struct ramfile *r = &ramfiles[idx];
    if (r->size > max)
        return 0;
    u32 n = r->size;
    if (n && ramfile_rw(r, 0, dst, n, 0) != (int)n)
        return 0;
    *out_size = n;
    /* M15: same out-of-place UMPZ path as fs_load_file_to(). */
    if (dst == (u8 *)UMPZ_STAGE_PHYS)
        return umpz_inflate_stage(dst, max, out_size);
    return umpz_maybe_inflate(dst, max, out_size);
}

static int vfs_load_file_to(const char *name, u8 *dst, u32 max, u32 *out_size,
                            int *out_from_ramfs) {
    if (out_from_ramfs)
        *out_from_ramfs = 0;
    if (is_hd_path(name))
        return fs_load_file_to(name, dst, max, out_size);
    name = strip_c_drive(name);
    if (ramfile_find(name) >= 0) {
        if (!ramfs_load_file_to(name, dst, max, out_size))
            return 0;
        if (out_from_ramfs)
            *out_from_ramfs = 1;
        return 1;
    }
    return fs_load_file_to(name, dst, max, out_size);
}

/* Phase 2A: RAMFS-first existence probe that never loads file bytes. */
int vfs_file_exists(const char *name) {
    if (!name || !name[0])
        return 0;
    if (is_hd_path(name)) {
        if (!kernel_ata_lock())
            return 0;
        unsigned int sz = 0, kind = 0;
        int ok = (fat32_stat(name, &sz, &kind) == 0 && kind == FAT32_KIND_FILE);
        kernel_ata_unlock();
        return ok;
    }
    name = strip_c_drive(name);
    if (ramfile_find(name) >= 0)
        return 1;
    if (!kernel_fdc_lock())
        return 0;
    int found = 0;
    if (fs_load_dir()) {
        struct fs_header *h = (struct fs_header *)fs_dir;
        struct fs_entry *entries = (struct fs_entry *)(fs_dir + sizeof(*h));
        for (int i = 0; i < h->count; i++) {
            if (fs_name_eq(&entries[i], name)) {
                found = 1;
                break;
            }
        }
    }
    kernel_fdc_unlock();
    return found;
}

static int ramfile_create(const char *name) {
    if (fs_snapshot_busy) {
        task_set_errno(K_EBUSY);
        return -1;
    }
    int idx = -1;
    for (int i = 0; i < ramfile_cap; i++) {
        if (!ramfiles[i].used) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        int old_cap = ramfile_cap;
        if (!ramfiles_grow())
            return -1;
        idx = old_cap;
    }
    ramfiles[idx].used = 1;
    ramfiles[idx].size = 0;
    ramfiles[idx].pages = 0;
    ramfiles[idx].page_cap = 0;
    ramfiles[idx].page_buf_pages = 0;
    for (int i = 0; i < 16; i++)
        ramfiles[idx].name[i] = 0;
    for (int i = 0; i < 15 && name[i]; i++)
        ramfiles[idx].name[i] = name[i];
    return idx;
}

static void ramfile_delete(int idx) {
    if (fs_snapshot_busy)
        return;
    if (idx < 0 || idx >= ramfile_cap || !ramfiles[idx].used)
        return;
    ramfile_free_from(&ramfiles[idx], 0);
    ramfiles[idx].used = 0;
    for (int t = 0; t < task_cap; t++) {
        if (!tasks[t].fds)
            continue;
        for (int f = 0; f < MAX_FDS; f++) {
            if (tasks[t].fds[f].used && tasks[t].fds[f].kind == 1 &&
                tasks[t].fds[f].ram_index == idx)
                tasks[t].fds[f].used = 0;
        }
    }
}

static int make_demo_script(const char *name, char letter) {
    int old = ramfile_find(name);
    if (old >= 0)
        ramfile_delete(old);
    int idx = ramfile_create(name);
    if (idx < 0)
        return 0;
    char body[128];
    int n = 0;
    const char *p = "import time\nfor i in range(8):\n    print('";
    while (*p) body[n++] = *p++;
    body[n++] = letter;
    body[n++] = '\''; body[n++] = ','; body[n++] = ' '; body[n++] = 'i';
    body[n++] = ')'; body[n++] = '\n';
    p = "    time.sleep_ms(150)\n";
    while (*p) body[n++] = *p++;
    struct ramfile *r = &ramfiles[idx];
    if (ramfile_rw(r, 0, (u8 *)body, (u32)n, 1) != n) {
        ramfile_delete(idx);
        return 0;
    }
    r->size = (u32)n;
    return 1;
}

int prepare_long_script(void) {
    int old = ramfile_find("LONG.PY");
    if (old >= 0)
        ramfile_delete(old);
    int idx = ramfile_create("LONG.PY");
    if (idx < 0)
        return 0;
    char body[128];
    int n = 0;
    const char *p = "import time\nfor i in range(1000):\n    print('L', i)\n";
    while (*p) body[n++] = *p++;
    p = "    time.sleep_ms(100)\n";
    while (*p) body[n++] = *p++;
    struct ramfile *r = &ramfiles[idx];
    if (ramfile_rw(r, 0, (u8 *)body, (u32)n, 1) != n) {
        ramfile_delete(idx);
        return 0;
    }
    r->size = (u32)n;
    return 1;
}

int run_demo_n(int n) {
    static const char *files[8] = {
        "PYA.PY", "PYB.PY", "PYC.PY", "PYD.PY",
        "PYE.PY", "PYF.PY", "PYG.PY", "PYH.PY"
    };
    if (n < 1 || n > 8)
        return 0;
    for (int i = 0; i < n; i++)
        if (!make_demo_script(files[i], (char)('A' + i)))
            return 0;
    return run_n_python(files, n);
}

static int make_cpu_script(const char *name) {
    int old = ramfile_find(name);
    if (old >= 0)
        ramfile_delete(old);
    int idx = ramfile_create(name);
    if (idx < 0)
        return 0;
    const char *body = "i = 0\nwhile True:\n    i += 1\n";
    int n = 0;
    while (body[n]) n++;
    struct ramfile *r = &ramfiles[idx];
    if (ramfile_rw(r, 0, (u8 *)body, (u32)n, 1) != n) {
        ramfile_delete(idx);
        return 0;
    }
    r->size = (u32)n;
    return 1;
}

int prepare_cpu_scripts(void) {
    return make_cpu_script("CPUA.PY") && make_cpu_script("CPUB.PY");
}

static int make_pipe_script(const char *name, const char *body) {
    int old = ramfile_find(name);
    if (old >= 0)
        return 1;               /* Reuse live scripts; a running task may hold them. */
    int idx = ramfile_create(name);
    if (idx < 0)
        return 0;
    int n = 0;
    while (body[n]) n++;
    struct ramfile *r = &ramfiles[idx];
    if (ramfile_rw(r, 0, (u8 *)body, (u32)n, 1) != n) {
        ramfile_delete(idx);
        return 0;
    }
    r->size = (u32)n;
    return 1;
}

int prepare_pipe_scripts(void) {
    const char *prod =
        "import time, sys\n"
        "from minios import pipe_write, pipe_close\n"
        "pid = int(sys.argv[1])\n"
        "for i in range(100):\n"
        "    if pipe_write(pid, 'line %d\\n' % i) < 0:\n"
        "        break\n"
        "    time.sleep_ms(100)\n"
        "pipe_close(pid)\n";
    const char *cons =
        "import sys\n"
        "from minios import pipe_read\n"
        "pid = int(sys.argv[1])\n"
        "while True:\n"
        "    d = pipe_read(pid, 64)\n"
        "    if not d:\n"
        "        break\n"
        "    print(d)\n";
    return make_pipe_script("PPROD.PY", prod) &&
           make_pipe_script("PCONS.PY", cons);
}

int prepare_gc_script(void) {
    return make_pipe_script("GCTEST.PY",
        "print('gc start')\n"
        "a = bytearray(8 * 1024 * 1024)\n"
        "a[0] = 65\n"
        "a[-1] = 66\n"
        "print('gc ok', len(a), a[0], a[-1])\n");
}

int prepare_regress_scripts(void) {
    const char *child =
        "from minios import exit_status\n"
        "exit_status(5)\n";
    const char *reg =
        "import os\n"
        "from minios import spawn, wait, serial_write\n"
        "def R(*a):\n"
        "    s = 'REGRESS ' + ' '.join(str(x) for x in a)\n"
        "    print(s)\n"
        "    serial_write((s + '\\n').encode())\n"
        "try:\n"
        "    a = open('BIGA.TXT', 'w')\n"
        "    a.write('A' * 33000)\n"
        "    a.close()\n"
        "    b = open('BIGB.TXT', 'w')\n"
        "    b.write('B' * 33000)\n"
        "    b.close()\n"
        "    try:\n"
        "        os.sync()\n"
        "        R('SYNC_UNEXPECTED_OK')\n"
        "    except Exception:\n"
        "        R('SYNC_FAIL')\n"
        "finally:\n"
        "    try: os.unlink('BIGA.TXT')\n"
        "    except Exception: pass\n"
        "    try: os.unlink('BIGB.TXT')\n"
        "    except Exception: pass\n"
        "f = open('APP.TXT', 'w')\n"
        "f.write('0')\n"
        "f.close()\n"
        "a = open('APP.TXT', 'a')\n"
        "b = open('APP.TXT', 'a')\n"
        "a.write('A')\n"
        "b.write('B')\n"
        "a.close()\n"
        "b.close()\n"
        "f = open('APP.TXT')\n"
        "R('APPEND', f.read())\n"
        "f.close()\n"
        "f = open('SEEK.TXT', 'w')\n"
        "f.write('12')\n"
        "f.close()\n"
        "a = open('SEEK.TXT', 'r+')\n"
        "b = open('SEEK.TXT', 'a')\n"
        "b.write('3')\n"
        "b.close()\n"
        "R('SEEKEND', a.seek(0, 2))\n"
        "a.close()\n"
        "p1 = spawn('CHILD5.PY')\n"
        "p2 = spawn('CHILD5.PY')\n"
        "R('CHILDREN', p1, p2)\n"
        "s1 = wait(p1, 0)\n"
        "s2 = wait(p2, 0)\n"
        "R('STATUSES', s1, s2)\n";
    return make_pipe_script("CHILD5.PY", child) &&
           make_pipe_script("REGRESS.PY", reg);
}

int prepare_lockhold_script(void) {
    return make_pipe_script("LOCKHOLD.PY",
        "from minios import fdc_lock_test\n"
        "print('holder start')\n"
        "r = fdc_lock_test(3000)\n"
        "print('holder done', r)\n");
}

int prepare_locktest_script(void) {
    return make_pipe_script("LOCKTEST.PY",
        "from minios import fdc_lock_test\n"
        "print('lock test start')\n"
        "r = fdc_lock_test(10000)\n"
        "print('lock test done', r)\n");
}

int prepare_fdctest_script(void) {
    return make_pipe_script("FDCTEST.PY",
        "from minios import fdc_test\n"
        "print('fdc test start')\n"
        "r = fdc_test(10000)\n"
        "print('fdc test woke', r)\n");
}

int prepare_disk_script(void) {
    return make_pipe_script("DISKREAD.PY",
        "import time\n"
        "from minios import read_file\n"
        "print('disk start')\n"
        "time.sleep_ms(5000)\n"
        "d = read_file('HELLO.BIN')\n"
        "print('disk len', len(d))\n");
}

int prepare_proc_scripts(void) {
    const char *child =
        "import time\n"
        "time.sleep_ms(600)\n"
        "print('child done')\n";
    const char *parent =
        "import time\n"
        "from minios import spawn, wait\n"
        "p = spawn('CHILD.PY')\n"
        "print('spawn', p)\n"
        "print('nohang', wait(p, 1))\n"
        "time.sleep_ms(200)\n"
        "print('wait', wait(p, 0))\n";
    const char *orphan =
        "import time\n"
        "print('orphan start')\n"
        "time.sleep_ms(800)\n"
        "print('orphan done')\n";
    const char *parento =
        "from minios import spawn\n"
        "p = spawn('ORPHAN.PY')\n"
        "print('parent spawned', p)\n";
    return make_pipe_script("CHILD.PY", child) &&
           make_pipe_script("PARENT.PY", parent) &&
           make_pipe_script("ORPHAN.PY", orphan) &&
           make_pipe_script("PARENTO.PY", parento);
}

int prepare_full_scripts(void) {
    const char *prod =
        "import sys\n"
        "from minios import pipe_write, pipe_close\n"
        "pid = int(sys.argv[1])\n"
        "data = b'X' * 512\n"
        "for i in range(16):\n"
        "    if pipe_write(pid, data) < 0:\n"
        "        break\n"
        "pipe_close(pid)\n";
    const char *cons =
        "import sys, time\n"
        "from minios import pipe_read, pipe_close_read\n"
        "pid = int(sys.argv[1])\n"
        "time.sleep_ms(5000)\n"
        "while True:\n"
        "    d = pipe_read(pid, 512)\n"
        "    if not d:\n"
        "        break\n"
        "pipe_close_read(pid)\n";
    return make_pipe_script("PFULLP.PY", prod) &&
           make_pipe_script("PFULLC.PY", cons);
}

int run_four_demo(void) {
    return run_demo_n(4);
}

int serial_upload_file(const char *name) {
    int idx = ramfile_find(name);
    if (idx < 0)
        idx = ramfile_create(name);
    if (idx < 0)
        return 0;
    char saved_name[16];
    for (int i = 0; i < 16; i++)
        saved_name[i] = ramfiles[idx].name[i];
    ramfile_free_from(&ramfiles[idx], 0);
    ramfiles[idx].size = 0;
    u8 tmp[256];
    u32 n = 0, tn = 0;
    int ok = 1;
    u8 old_busy = runtime_busy;
    runtime_busy = 1;
    gui_sys_print("[serial] send bytes, end with Ctrl-Z...\n");
    while (n + tn < RAMFILE_MAX_PAGES * 0x1000u) {
        int ch = serial_getc();
        if (ch < 0 || ch == 0x1A)
            break;
        tmp[tn++] = (u8)ch;
        if (tn == sizeof(tmp)) {
            if (idx >= ramfile_cap || !ramfiles[idx].used ||
                !name16_eq(ramfiles[idx].name, saved_name)) {
                ok = 0;
                break;
            }
            if (ramfile_rw(&ramfiles[idx], n, tmp, tn, 1) != (int)tn) {
                ok = 0;
                break;
            }
            n += tn;
            tn = 0;
        }
    }
    if (ok && tn) {
        if (idx < ramfile_cap && ramfiles[idx].used &&
            name16_eq(ramfiles[idx].name, saved_name) &&
            ramfile_rw(&ramfiles[idx], n, tmp, tn, 1) == (int)tn)
            n += tn;
        else
            ok = 0;
    }
    runtime_busy = old_busy;
    if (idx < ramfile_cap && ramfiles[idx].used &&
        name16_eq(ramfiles[idx].name, saved_name))
        ramfiles[idx].size = n;
    gui_sys_print(ok ? "[serial] upload done: " : "[serial] upload failed: ");
    if (n >= 100000) gui_sys_print("?");
    else {
        char b[12];
        int i = 0;
        u32 v = n;
        if (!v) b[i++] = '0';
        while (v) { b[i++] = (char)('0' + v % 10); v /= 10; }
        while (i) gui_sys_print((char[]){ b[--i], 0 });
    }
    gui_sys_print(" bytes.\n");
    return ok;
}

static int serial_u32_buf(char *b, int i, u32 v) {
    char t[12];
    int n = 0;
    do {
        t[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n)
        b[i++] = t[--n];
    return i;
}

static int serial_hex_buf(char *b, int i, u32 v) {
    static const char hx[] = "0123456789abcdef";
    for (int s = 28; s >= 0; s -= 4)
        b[i++] = hx[(v >> s) & 0xFu];
    return i;
}

/* Phase 2A: binary-safe serial upload.  Reads exactly `expected_size` raw
 * bytes from COM1 (0x1A is just data) and stores them in RAMFS while computing
 * the Adler-32 checksum.  The host `minios-sdk.py push` waits for READY. */
int serial_upload_binary(const char *name, u32 expected_size) {
    if (!name || !name[0] || expected_size == 0 ||
        expected_size > RAMFILE_MAX_PAGES * 0x1000u)
        return 0;
    int idx = ramfile_find(name);
    if (idx < 0)
        idx = ramfile_create(name);
    if (idx < 0)
        return 0;
    char saved_name[16];
    for (int i = 0; i < 16; i++)
        saved_name[i] = ramfiles[idx].name[i];
    ramfile_free_from(&ramfiles[idx], 0);
    ramfiles[idx].size = 0;

    char msg[80];
    int mi = 0;
    const char *p = "[serial] ready binary ";
    while (*p)
        msg[mi++] = *p++;
    mi = serial_u32_buf(msg, mi, expected_size);
    msg[mi++] = '\n';
    msg[mi] = 0;
    gui_sys_print(msg);
    serial_puts("[serial] READY\n");

    u8 tmp[256];
    u32 n = 0, tn = 0;
    u32 s1 = 1, s2 = 0;
    u8 old_busy = runtime_busy;
    runtime_busy = 1;
    while (n + tn < expected_size) {
        int ch = serial_getc();
        if (ch < 0)
            break;
        u8 byte = (u8)ch;
        s1 = (s1 + byte) % 65521u;
        s2 = (s2 + s1) % 65521u;
        tmp[tn++] = byte;
        if (tn == sizeof(tmp)) {
            if (idx >= ramfile_cap || !ramfiles[idx].used ||
                !name16_eq(ramfiles[idx].name, saved_name))
                break;
            if (ramfile_rw(&ramfiles[idx], n, tmp, tn, 1) != (int)tn)
                break;
            n += tn;
            tn = 0;
        }
    }
    if (tn && idx < ramfile_cap && ramfiles[idx].used &&
        name16_eq(ramfiles[idx].name, saved_name) &&
        ramfile_rw(&ramfiles[idx], n, tmp, tn, 1) == (int)tn)
        n += tn;
    runtime_busy = old_busy;
    if (idx < ramfile_cap && ramfiles[idx].used &&
        name16_eq(ramfiles[idx].name, saved_name))
        ramfiles[idx].size = n;

    u32 adler = (s2 << 16) | s1;
    int ok = (n == expected_size);
    mi = 0;
    p = ok ? "[serial] uploadb OK " : "[serial] uploadb FAIL ";
    while (*p)
        msg[mi++] = *p++;
    for (int j = 0; j < 15 && name[j]; j++)
        msg[mi++] = name[j];
    msg[mi++] = ' ';
    mi = serial_u32_buf(msg, mi, n);
    msg[mi++] = ' ';
    mi = serial_hex_buf(msg, mi, adler);
    msg[mi++] = '\n';
    msg[mi] = 0;
    gui_sys_print(msg);
    serial_puts(msg);
    return ok;
}

int serial_download_file(const char *name) {    int idx = ramfile_find(name);
    if (idx < 0)
        return 0;
    struct ramfile *r = &ramfiles[idx];
    serial_puts("<<<FILE ");
    for (int i = 0; i < 16 && r->name[i]; i++)
        serial_putc(r->name[i]);
    serial_puts(">>>\n");
    u8 tmp[256];
    for (u32 i = 0; i < r->size; ) {
        u32 n = r->size - i;
        if (n > sizeof(tmp)) n = sizeof(tmp);
        if (ramfile_rw(r, i, tmp, n, 0) != (int)n)
            break;
        for (u32 j = 0; j < n; j++)
            serial_putc((char)tmp[j]);
        i += n;
    }
    serial_puts("\n<<<END>>>\n");
    return 1;
}

void serial_info(void) {
    serial_puts("MiniOS COM1 115200 8N1 ready\r\n");
}

void serial_u32(u32 v) {
    char b[12];
    int n = 0;
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n)
        serial_putc(b[--n]);
}

void serial_selftest_result(int ok) {
    serial_puts(ok ? "[selftest] PASS\r\n" : "[selftest] FAIL\r\n");
}

void serial_metrics(void) {
    extern u32 kernel_free_frames(void);
    extern u32 kernel_total_frames(void);
    serial_puts("[metrics] free=");
    serial_u32(kernel_free_frames());
    serial_puts(" total=");
    serial_u32(kernel_total_frames());
    serial_puts(" heap=");
    serial_u32(heap_used);
    serial_puts("\r\n");
}

/* -----------------------------------------------------------------------------
 * SaveFS: snapshot RAMFS into the tail of the floppy.
 * ----------------------------------------------------------------------------- */
#define SAVE_HEADER_LBA  2560u
#define SAVE_DATA_LBA    2561u
#define SAVE_DATA_SECTORS 259u
#define SAVE_MAGIC "MSV1"

struct savefs_entry {
    char name[16];
    u32 size;
    u32 start_lba;
    u32 crc;
} __attribute__((packed));

struct savefs_header {
    char magic[4];
    u32 generation;
    u32 count;
    u32 header_crc;
    struct savefs_entry entries[16];
} __attribute__((packed));

static u32 savefs_generation;

static u32 crc32_bytes(u32 crc, const u8 *p, u32 len) {
    for (u32 i = 0; i < len; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return crc;
}

static u32 crc32_finish(u32 crc) {
    return ~crc;
}

#define SAVE3_HEADER_A 2560u
#define SAVE3_DATA_A   2561u
#define SAVE3_HEADER_B 2690u
#define SAVE3_DATA_B   2691u
#define SAVE3_SECTORS  129u
static int savefs_active = -1;

static int save3_read_header(u32 lba, struct savefs_header *h) {
    if (!fdc_read_sector(lba, fs_sector))
        return 0;
    u8 *hp = (u8 *)h;
    for (u32 i = 0; i < sizeof(*h); i++)
        hp[i] = fs_sector[i];
    return 1;
}

static int save3_check(struct savefs_header *h, u32 data_lba) {
    if (h->magic[0] != 'M' || h->magic[1] != 'S' ||
        h->magic[2] != 'V' || h->magic[3] != '3')
        return 0;
    u32 crc = h->header_crc;
    h->header_crc = 0;
    if (crc32_finish(crc32_bytes(0xFFFFFFFFu, (u8 *)h, sizeof(*h))) != crc)
        return 0;
    if (h->count > 16)
        return 0;
    for (u32 i = 0; i < h->count; i++) {
        u32 sec = (h->entries[i].size + 511u) / 512u;
        if (h->entries[i].size > RAMFILE_MAX_PAGES * 0x1000u)
            return 0;
        if (h->entries[i].start_lba < data_lba ||
            h->entries[i].start_lba + sec > data_lba + SAVE3_SECTORS)
            return 0;
    }
    return 1;
}

static int save3_load(struct savefs_header *h) {
    int made[16], n = 0;
    for (u32 i = 0; i < h->count; i++) {
        int idx = ramfile_create(h->entries[i].name);
        if (idx < 0)
            goto fail;
        made[n++] = idx;
        struct ramfile *r = &ramfiles[idx];
        u32 done = 0, crc = 0xFFFFFFFFu;
        u32 sec = (h->entries[i].size + 511u) / 512u;
        for (u32 s = 0; s < sec; s++) {
            if (!fdc_read_sector(h->entries[i].start_lba + s, fs_sector))
                goto fail;
            u32 chunk = h->entries[i].size - done;
            if (chunk > 512) chunk = 512;
            if (ramfile_rw(r, done, fs_sector, chunk, 1) != (int)chunk)
                goto fail;
            crc = crc32_bytes(crc, fs_sector, chunk);
            done += chunk;
        }
        if (crc32_finish(crc) != h->entries[i].crc)
            goto fail;
        r->size = h->entries[i].size;
    }
    return 1;
fail:
    for (int i = 0; i < n; i++)
        ramfile_delete(made[i]);
    return 0;
}

/* Hold the FDC lock across the whole MSV3 snapshot: fdc_write_sector() only
 * locks per sector, so without an outer lock a concurrent MiniFS reader could
 * clobber the shared fs_sector[] buffer between sectors and corrupt the image.
 * kmutex_lock is re-entrant for the owning task. */
static int savefs_sync_locked(void) {
    if (fs_snapshot_busy)
        return 0;
    fs_snapshot_busy = 1;
    fs_sync_owner = current_task;

    struct savefs_header h;
    u8 *hp = (u8 *)&h;
    for (u32 i = 0; i < sizeof(h); i++)
        hp[i] = 0;
    h.magic[0] = 'M'; h.magic[1] = 'S'; h.magic[2] = 'V'; h.magic[3] = '3';

    u32 total = 0, count = 0;
    for (int i = 0; i < ramfile_cap; i++) {
        if (!ramfiles[i].used)
            continue;
        if (count >= 16 || ramfiles[i].size > RAMFILE_MAX_PAGES * 0x1000u)
            goto fail;
        total += (ramfiles[i].size + 511u) / 512u;
        count++;
    }
    if (total > SAVE3_SECTORS)
        goto fail;

    int target = (savefs_active == 0) ? 1 : 0;
    u32 hdr_lba = target ? SAVE3_HEADER_B : SAVE3_HEADER_A;
    u32 data_lba = target ? SAVE3_DATA_B : SAVE3_DATA_A;
    u32 lba = data_lba;
    count = 0;
    for (int i = 0; i < ramfile_cap; i++) {
        if (!ramfiles[i].used)
            continue;
        struct ramfile *r = &ramfiles[i];
        u32 sec = (r->size + 511u) / 512u;
        if (lba + sec > data_lba + SAVE3_SECTORS)
            goto fail;
        u32 crc = 0xFFFFFFFFu;
        for (u32 s = 0; s < sec; s++) {
            for (int j = 0; j < 512; j++)
                fs_sector[j] = 0;
            u32 chunk = r->size - s * 512u;
            if (chunk > 512) chunk = 512;
            if (ramfile_rw(r, s * 512u, fs_sector, chunk, 0) != (int)chunk)
                goto fail;
            crc = crc32_bytes(crc, fs_sector, chunk);
            if (!fdc_write_sector(lba + s, fs_sector))
                goto fail;
        }
        for (int j = 0; j < 16; j++)
            h.entries[count].name[j] = r->name[j];
        h.entries[count].size = r->size;
        h.entries[count].start_lba = lba;
        h.entries[count].crc = crc32_finish(crc);
        count++;
        lba += sec;
    }
    h.count = count;
    h.generation = ++savefs_generation;
    h.header_crc = crc32_finish(crc32_bytes(0xFFFFFFFFu, hp, sizeof(h)));
    for (int j = 0; j < 512; j++)
        fs_sector[j] = 0;
    for (u32 j = 0; j < sizeof(h); j++)
        fs_sector[j] = hp[j];
    if (!fdc_write_sector(hdr_lba, fs_sector))
        goto fail;
    savefs_active = target;
    fs_snapshot_busy = 0;
    fs_sync_owner = -1;
    return 1;

fail:
    fs_snapshot_busy = 0;
    fs_sync_owner = -1;
    return 0;
}

static int savefs_sync(void) {
    if (mram_no_floppy())
        return 0;
    if (!kernel_fdc_lock())
        return 0;
    int r = savefs_sync_locked();
    kernel_fdc_unlock();
    return r;
}

static int savefs_restore(void) {
    if (mram_no_floppy())
        return 0;
    struct savefs_header a, b;
    int va = save3_read_header(SAVE3_HEADER_A, &a) && save3_check(&a, SAVE3_DATA_A);
    int vb = save3_read_header(SAVE3_HEADER_B, &b) && save3_check(&b, SAVE3_DATA_B);
    if (va || vb) {
        struct savefs_header *pick = 0;
        if (va && (!vb || a.generation >= b.generation))
            pick = &a;
        else
            pick = &b;
        u32 gen = pick->generation;
        if (save3_load(pick)) {
            savefs_generation = gen;
            savefs_active = (pick == &a) ? 0 : 1;
            return 1;
        }
        if (pick == &a && vb && save3_load(&b)) {
            savefs_generation = b.generation;
            savefs_active = 1;
            return 1;
        }
        if (pick == &b && va && save3_load(&a)) {
            savefs_generation = a.generation;
            savefs_active = 0;
            return 1;
        }
        return 0;
    }

    /* Legacy single-slot MSV1/MSV2 import. */
    struct savefs_header h;
    if (!save3_read_header(SAVE_HEADER_LBA, &h))
        return 0;
    if (h.magic[0] != 'M' || h.magic[1] != 'S' ||
        h.magic[2] != 'V' || (h.magic[3] != '1' && h.magic[3] != '2'))
        return 0;
    u32 stored = h.header_crc;
    h.header_crc = 0;
    u32 hdr_len = (h.magic[3] == '1')
        ? (u32)(16 + 8 * sizeof(struct savefs_entry))
        : (u32)sizeof(h);
    if (crc32_finish(crc32_bytes(0xFFFFFFFFu, (u8 *)&h, hdr_len)) != stored)
        return 0;
    u32 max_entries = h.magic[3] == '1' ? 8u : 16u;
    if (h.count > max_entries)
        return 0;
    for (u32 i = 0; i < h.count; i++) {
        if (h.entries[i].size > RAMFILE_MAX_PAGES * 0x1000u)
            return 0;
        u32 sec = (h.entries[i].size + 511u) / 512u;
        if (h.entries[i].start_lba < SAVE_DATA_LBA ||
            h.entries[i].start_lba + sec > SAVE_DATA_LBA + SAVE_DATA_SECTORS)
            return 0;
    }
    savefs_generation = h.generation;
    savefs_active = -1;
    return save3_load(&h);
}

void sync_savefs(void) {
    if (mram_no_floppy()) {
        gui_sys_print("[savefs] disabled (ramdisk boot).\n");
        return;
    }
    if (savefs_sync())
        gui_sys_print("[savefs] snapshot written.\n");
    else
        gui_sys_print("[savefs] snapshot FAILED.\n");
}

int kernel_pipe_reset(int id) {
    return pipe_reset(id);
}

int kernel_pipe_ls(int id) {
    int any = 0;
    for (int i = 0; i < ramfile_cap; i++) {
        if (!ramfiles[i].used)
            continue;
        for (int j = 0; j < 16 && ramfiles[i].name[j]; j++)
            pipe_write(id, (const u8 *)&ramfiles[i].name[j], 1);
        pipe_write(id, (const u8 *)"\n", 1);
        any = 1;
    }
    char names[FS_MAX_ENTRIES][17];
    int count = 0;
    if (kernel_fdc_lock()) {
        if (fs_load_dir()) {
            struct fs_header *h = (struct fs_header *)fs_dir;
            struct fs_entry *entries = (struct fs_entry *)(fs_dir + sizeof(*h));
            for (u32 i = 0; i < h->count && count < FS_MAX_ENTRIES; i++) {
                for (int j = 0; j < 16; j++)
                    names[count][j] = entries[i].name[j];
                names[count][16] = 0;
                count++;
            }
        }
        kernel_fdc_unlock();
    }
    for (int i = 0; i < count; i++) {
        for (int j = 0; j < 16 && names[i][j]; j++)
            pipe_write(id, (const u8 *)&names[i][j], 1);
        pipe_write(id, (const u8 *)"\n", 1);
        any = 1;
    }
    __asm__ __volatile__("sti");
    return any;
}

void list_ram_files(void) {
    int any = 0;
    for (int i = 0; i < ramfile_cap; i++) {
        if (!ramfiles[i].used)
            continue;
        if (!any) {
            gui_sys_print("\x1b[32m[ramfs] files:\x1b[0m\n");
            any = 1;
        }
        char name[17];
        for (int j = 0; j < 16; j++)
            name[j] = ramfiles[i].name[j];
        name[16] = 0;
        gui_sys_print("  \x1b[36m");
        gui_sys_print(name);
        gui_sys_print("\x1b[0m\n");
    }
    if (!any)
        gui_sys_print("\x1b[90m[ramfs] empty.\x1b[0m\n");
}

#define O_CREAT 1
#define O_TRUNC 2
#define O_WRITE 4
#define O_APPEND 8

static const struct vfs_mount vfs_mounts[VFS_MAX_MOUNTS];

static int fd_alloc_slot(void) {
    if (current_task < 0 || current_task >= task_cap || !tasks[current_task].fds)
        return -1;
    for (int f = 0; f < MAX_FDS; f++) {
        if (!tasks[current_task].fds[f].used)
            return f;
    }
    return -1;
}

static int fd_open(const char *name) {
    if (current_task < 0 || current_task >= task_cap || !tasks[current_task].fds)
        return -1;
    char kpath[256];
    copy_cstr(name, kpath, sizeof(kpath));
    int f = fd_alloc_slot();
    if (f < 0) {
        task_set_errno(K_EMFILE);
        return -1;
    }
    int mi = vfs_resolve_mount_index(kpath);
    if (mi < 0) {
        task_set_errno(K_ENODEV);
        return -1;
    }
    const struct vfs_mount *mnt = &vfs_mounts[mi];
    struct fd_entry *e = &tasks[current_task].fds[f];
    memset(e, 0, sizeof(*e));
    if (mnt->ops->open_ro(mnt->vol_idx, kpath, e) != 0)
        return -1;
    e->used = 1;
    e->mount_idx = (u8)mi;
    return f + 1;
}

static int fd_open_ex(const char *name, u32 flags) {
    if (current_task < 0 || current_task >= task_cap || !tasks[current_task].fds)
        return -1;
    char kpath[256];
    copy_cstr(name, kpath, sizeof(kpath));
    int f = fd_alloc_slot();
    if (f < 0) {
        task_set_errno(K_EMFILE);
        return -1;
    }
    int mi = vfs_resolve_mount_index(kpath);
    if (mi < 0) {
        task_set_errno(K_ENODEV);
        return -1;
    }
    const struct vfs_mount *mnt = &vfs_mounts[mi];
    struct fd_entry *e = &tasks[current_task].fds[f];
    memset(e, 0, sizeof(*e));
    if (mnt->ops->open_ex(mnt->vol_idx, kpath, flags, e) != 0)
        return -1;
    e->used = 1;
    e->mount_idx = (u8)mi;
    return f + 1;
}

static int fd_read(int fd, u8 *buf, u32 len) {
    if (fd < 1 || fd > MAX_FDS || current_task < 0 || current_task >= task_cap ||
        !tasks[current_task].fds) {
        task_set_errno(K_EBADF);
        return -1;
    }
    struct fd_entry *f = &tasks[current_task].fds[fd - 1];
    if (!f->used || f->mount_idx >= VFS_MAX_MOUNTS) {
        task_set_errno(K_EBADF);
        return -1;
    }
    return vfs_mounts[f->mount_idx].ops->read(f, buf, len);
}

static int fd_write(int fd, const u8 *buf, u32 len) {
    if (fd < 1 || fd > MAX_FDS || current_task < 0 || current_task >= task_cap ||
        !tasks[current_task].fds) {
        task_set_errno(K_EBADF);
        return -1;
    }
    struct fd_entry *f = &tasks[current_task].fds[fd - 1];
    if (!f->used || f->mount_idx >= VFS_MAX_MOUNTS) {
        task_set_errno(K_EBADF);
        return -1;
    }
    if (!f->writable) {
        task_set_errno(K_EACCES);
        return -1;
    }
    return vfs_mounts[f->mount_idx].ops->write(f, buf, len);
}

struct user_sysinfo {
    u32 ticks;
    u32 uptime_s;
    u32 free_frames;
    u32 total_frames;
    u32 heap_used;
    u32 tasks;
    u32 last_module_ticks;
};

struct user_canvas_event {
    u32 type;
    int x, y;
    u32 buttons;
    u32 key;
    u32 closed;
    u32 width, height;
};

struct user_stat {
    u32 size;
    u32 kind;
};

struct user_dirent {
    char name[128];
    u32 size;
    u32 kind;
};

struct user_taskinfo {
    u32 pid;
    u32 state;
    u32 pages;
    u32 console;
    char name[16];
};

struct user_diskinfo {
    u32 present;
    u32 mounted;
    u32 total_sectors;
    u32 total_kb;
    u32 free_kb;
    u32 cluster_bytes;
    char model[44];
    char label[16];
};

static int sys_readdir(u32 index, struct user_dirent *out) {
    u32 pos = 0;
    for (int i = 0; i < ramfile_cap; i++) {
        if (!ramfiles[i].used)
            continue;
        if (pos == index) {
            for (int j = 0; j < 128; j++)
                out->name[j] = 0;
            for (int j = 0; j < 16; j++)
                out->name[j] = ramfiles[i].name[j];
            out->size = ramfiles[i].size;
            out->kind = 2;
            return 1;
        }
        pos++;
    }

    __asm__ __volatile__("sti");
    int found = 0;
    if (kernel_fdc_lock()) {
        if (fs_load_dir()) {
            struct fs_header *h = (struct fs_header *)fs_dir;
            struct fs_entry *entries = (struct fs_entry *)(fs_dir + sizeof(*h));
            for (int i = 0; i < h->count; i++) {
                if (ramfile_find(entries[i].name) >= 0)
                    continue;
                if (pos == index) {
                    for (int j = 0; j < 128; j++)
                        out->name[j] = 0;
                    for (int j = 0; j < 16; j++)
                        out->name[j] = entries[i].name[j];
                    out->size = entries[i].size;
                    out->kind = 1;
                    found = 1;
                    break;
                }
                pos++;
            }
        }
        kernel_fdc_unlock();
    }
    __asm__ __volatile__("cli");
    return found;
}

/* ---- VFS backend 0: C: (RAMFS overlay + MiniFS floppy) ---- */
static int vfs_c_open_ro(int vol_idx, const char *kpath, struct fd_entry *e) {
    (void)vol_idx;
    const char *name = strip_c_drive(kpath);
    __asm__ __volatile__("sti");
    if (!kernel_fdc_lock()) {
        __asm__ __volatile__("cli");
        return -1;
    }
    if (!fs_load_dir()) {
        kernel_fdc_unlock();
        __asm__ __volatile__("cli");
        return -1;
    }
    struct fs_header *h = (struct fs_header *)fs_dir;
    struct fs_entry *entries = (struct fs_entry *)(fs_dir + sizeof(*h));
    for (int i = 0; i < h->count; i++) {
        if (!fs_name_eq(&entries[i], name))
            continue;
        e->kind = 0;
        e->writable = 0;
        e->append = 0;
        e->ram_index = 0;
        e->start_lba = entries[i].start_lba;
        e->size = entries[i].size;
        e->offset = 0;
        for (int j = 0; j < 16; j++)
            e->name[j] = entries[i].name[j];
        kernel_fdc_unlock();
        __asm__ __volatile__("cli");
        return 0;
    }
    kernel_fdc_unlock();
    __asm__ __volatile__("cli");
    task_set_errno(K_ENOENT);
    return -1;
}

static int vfs_c_open_ex(int vol_idx, const char *kpath, unsigned int flags, struct fd_entry *e) {
    const char *raw_name = strip_c_drive(kpath);
    if (!raw_name[0]) {
        task_set_errno(K_EINVAL);
        return -1;
    }
    if (fs_snapshot_busy && (flags & (O_CREAT | O_TRUNC))) {
        task_set_errno(K_EBUSY);
        return -1;
    }
    char name[16];
    int ni = 0;
    for (; ni < 15 && raw_name[ni]; ni++)
        name[ni] = raw_name[ni];
    name[ni] = 0;
    int ri = ramfile_find(name);
    if (ri >= 0) {
        e->kind = 1;
        e->writable = (flags & O_WRITE) ? 1 : 0;
        e->append = (flags & O_APPEND) ? 1 : 0;
        e->ram_index = (u16)ri;
        e->start_lba = 0;
        e->size = ramfiles[ri].size;
        e->offset = 0;
        if ((flags & O_TRUNC) && e->writable) {
            ramfile_free_from(&ramfiles[ri], 0);
            ramfiles[ri].size = 0;
            e->size = 0;
        }
        for (int j = 0; j < 16; j++)
            e->name[j] = ramfiles[ri].name[j];
        return 0;
    }
    if (flags & O_CREAT) {
        ri = ramfile_create(name);
        if (ri < 0)
            return -1;
        e->kind = 1;
        e->writable = 1;
        e->append = (flags & O_APPEND) ? 1 : 0;
        e->ram_index = (u16)ri;
        e->start_lba = 0;
        e->size = 0;
        e->offset = 0;
        for (int j = 0; j < 16; j++)
            e->name[j] = ramfiles[ri].name[j];
        return 0;
    }
    if (flags & O_WRITE) {
        task_set_errno(K_ENOENT);
        return -1;
    }
    return vfs_c_open_ro(vol_idx, kpath, e);
}

static int vfs_c_read(struct fd_entry *f, unsigned char *buf, unsigned int len) {
    if (f->kind == 1) {
        if (f->ram_index >= ramfile_cap || !ramfiles[f->ram_index].used)
            return -1;
        struct ramfile *r = &ramfiles[f->ram_index];
        if (f->offset >= r->size)
            return 0;
        u32 n = r->size - f->offset;
        if (n > len)
            n = len;
        int got = ramfile_rw(r, f->offset, buf, n, 0);
        if (got < 0)
            return -1;
        f->offset += (u32)got;
        f->size = r->size;
        return got;
    }
    u32 done = 0;
    __asm__ __volatile__("sti");
    if (!kernel_fdc_lock()) {
        __asm__ __volatile__("cli");
        return -1;
    }
    while (done < len && f->offset < f->size) {
        u32 lba = f->start_lba + f->offset / 512;
        if (!minifs_read_sector(lba, fs_sector)) {
            kernel_fdc_unlock();
            __asm__ __volatile__("cli");
            return -1;
        }
        u32 in_sector = f->offset % 512;
        u32 chunk = 512 - in_sector;
        if (chunk > f->size - f->offset)
            chunk = f->size - f->offset;
        if (chunk > len - done)
            chunk = len - done;
        for (u32 i = 0; i < chunk; i++)
            buf[done + i] = fs_sector[in_sector + i];
        f->offset += chunk;
        done += chunk;
    }
    kernel_fdc_unlock();
    __asm__ __volatile__("cli");
    return (int)done;
}

static int vfs_c_write(struct fd_entry *f, const unsigned char *buf, unsigned int len) {
    if (f->kind != 1)
        return -1;
    if (f->ram_index >= ramfile_cap || !ramfiles[f->ram_index].used)
        return -1;
    struct ramfile *r = &ramfiles[f->ram_index];
    if (fs_snapshot_busy) {
        task_set_errno(K_EBUSY);
        return -1;
    }
    if (f->append)
        f->offset = r->size;
    if (len == 0)
        return 0;
    if (f->offset + len > RAMFILE_MAX_PAGES * 0x1000u)
        return -1;
    int wrote = ramfile_rw(r, f->offset, (u8 *)buf, len, 1);
    if (wrote < 0)
        return -1;
    f->offset += (u32)wrote;
    if (f->offset > r->size)
        r->size = f->offset;
    f->size = r->size;
    return wrote;
}

static int vfs_c_seek(struct fd_entry *f, int offset, int whence) {
    int base = 0;
    if (whence == 0) base = 0;
    else if (whence == 1) base = (int)f->offset;
    else if (whence == 2) {
        if (f->kind == 1 && f->ram_index < ramfile_cap &&
            ramfiles[f->ram_index].used) {
            f->size = ramfiles[f->ram_index].size;
            base = (int)f->size;
        } else {
            base = (int)f->size;
        }
    } else return -1;
    int next = base + offset;
    if (next < 0 || (u32)next > f->size)
        return -1;
    f->offset = (u32)next;
    return next;
}

static int vfs_c_close(struct fd_entry *f) {
    (void)f;
    return 0;
}

static int vfs_c_stat(int vol_idx, const char *kpath, struct user_stat *out) {
    (void)vol_idx;
    const char *name = strip_c_drive(kpath);
    int ri = ramfile_find(name);
    if (ri >= 0) {
        out->size = ramfiles[ri].size;
        out->kind = 2;
        return 0;
    }
    __asm__ __volatile__("sti");
    int r = -1;
    if (kernel_fdc_lock()) {
        if (fs_load_dir()) {
            struct fs_header *h = (struct fs_header *)fs_dir;
            struct fs_entry *entries = (struct fs_entry *)(fs_dir + sizeof(*h));
            for (int i = 0; i < h->count; i++) {
                if (fs_name_eq(&entries[i], name)) {
                    out->size = entries[i].size;
                    out->kind = 1;
                    r = 0;
                    break;
                }
            }
        }
        kernel_fdc_unlock();
    }
    __asm__ __volatile__("cli");
    if (r < 0)
        task_set_errno(K_ENOENT);
    return r;
}

static int vfs_c_unlink(int vol_idx, const char *kpath) {
    (void)vol_idx;
    const char *name = strip_c_drive(kpath);
    if (fs_snapshot_busy) {
        task_set_errno(K_EBUSY);
        return -1;
    }
    int ri = ramfile_find(name);
    if (ri < 0) {
        task_set_errno(K_ENOENT);
        return -1;
    }
    ramfile_delete(ri);
    return 0;
}

static int vfs_c_rename(int vol_idx, const char *kold, const char *knew) {
    (void)vol_idx;
    const char *old_name = strip_c_drive(kold);
    const char *raw_new = strip_c_drive(knew);
    if (fs_snapshot_busy) {
        task_set_errno(K_EBUSY);
        return -1;
    }
    if (!old_name[0] || !raw_new[0]) {
        task_set_errno(K_EINVAL);
        return -1;
    }
    char new_name[16];
    int ni = 0;
    for (; ni < 15 && raw_new[ni]; ni++)
        new_name[ni] = raw_new[ni];
    new_name[ni] = 0;
    int src = ramfile_find(old_name);
    if (src < 0) {
        task_set_errno(K_ENOENT);
        return -1;
    }
    if (name16_eq(ramfiles[src].name, new_name))
        return 0;
    int dst = ramfile_find(new_name);
    if (dst >= 0 && dst != src)
        ramfile_delete(dst);
    for (int i = 0; i < 16; i++)
        ramfiles[src].name[i] = new_name[i];
    return 0;
}

static int vfs_c_mkdir(int vol_idx, const char *kpath) {
    (void)vol_idx; (void)kpath;
    task_set_errno(K_EROFS);
    return -1;
}

static int vfs_c_rmdir(int vol_idx, const char *kpath) {
    (void)vol_idx; (void)kpath;
    task_set_errno(K_EROFS);
    return -1;
}

static int vfs_c_readdir(int vol_idx, const char *kpath, unsigned int index, struct user_dirent *out) {
    (void)vol_idx;
    const char *cp = strip_c_drive(kpath);
    if (cp[0] != 0)
        return 0;
    return sys_readdir(index, out);
}

static const struct vfs_ops vfs_c_ops = {
    "ramfs",
    vfs_c_open_ro,
    vfs_c_open_ex,
    vfs_c_read,
    vfs_c_write,
    vfs_c_seek,
    vfs_c_close,
    vfs_c_stat,
    vfs_c_unlink,
    vfs_c_rename,
    vfs_c_mkdir,
    vfs_c_rmdir,
    vfs_c_readdir,
};

/* ---- VFS backend 1..4: D:..G: (FAT32 volumes 0..3) ---- */
static int vfs_fat32_open_common(const char *kpath, unsigned int flags, struct fd_entry *e) {
    struct fat32_file tmp;
    __asm__ __volatile__("sti");
    int locked = kernel_ata_lock();
    int rc = locked ? fat32_open(kpath, flags, &tmp) : -1;
    int fe = 0;
    if (locked && rc != 0)
        fe = fat32_last_errno(); /* still inside the lock */
    if (locked)
        kernel_ata_unlock();
    __asm__ __volatile__("cli");
    if (rc != 0) {
        task_set_errno(locked ? (fe ? fe : K_ENOENT) : K_EBUSY);
        return -1;
    }
    e->kind = 2;
    e->writable = tmp.writable;
    e->append = (flags & O_APPEND) ? 1 : 0;
    e->ram_index = 0;
    e->start_lba = 0;
    e->size = tmp.size;
    e->offset = 0;
    e->fat = tmp;
    copy_cstr(path_basename(kpath), e->name, sizeof(e->name));
    return 0;
}

static int vfs_fat32_open_ro(int vol_idx, const char *kpath, struct fd_entry *e) {
    (void)vol_idx;
    return vfs_fat32_open_common(kpath, 0u, e);
}

static int vfs_fat32_open_ex(int vol_idx, const char *kpath, unsigned int flags, struct fd_entry *e) {
    (void)vol_idx;
    return vfs_fat32_open_common(kpath, flags, e);
}

static int vfs_fat32_read(struct fd_entry *f, unsigned char *buf, unsigned int len) {
    __asm__ __volatile__("sti");
    if (!kernel_ata_lock()) {
        __asm__ __volatile__("cli");
        task_set_errno(K_EBUSY);
        return -1;
    }
    int r = fat32_read(&f->fat, buf, len);
    int fe = (r < 0) ? fat32_last_errno() : 0; /* still inside the lock */
    f->offset = f->fat.offset;
    f->size = f->fat.size;
    kernel_ata_unlock();
    __asm__ __volatile__("cli");
    if (r < 0)
        task_set_errno(fe ? fe : K_EIO);
    return r;
}

static int vfs_fat32_write(struct fd_entry *f, const unsigned char *buf, unsigned int len) {
    __asm__ __volatile__("sti");
    if (!kernel_ata_lock()) {
        __asm__ __volatile__("cli");
        task_set_errno(K_EBUSY);
        return -1;
    }
    int r = fat32_write(&f->fat, buf, len);
    int fe = (r < 0) ? fat32_last_errno() : 0; /* still inside the lock */
    f->offset = f->fat.offset;
    f->size = f->fat.size;
    kernel_ata_unlock();
    __asm__ __volatile__("cli");
    if (r < 0)
        task_set_errno(fe ? fe : K_EIO);
    return r;
}

static int vfs_fat32_seek(struct fd_entry *f, int offset, int whence) {
    int next = fat32_seek(&f->fat, offset, whence);
    if (next >= 0) {
        f->offset = f->fat.offset;
        f->size = f->fat.size;
    }
    return next;
}

static int vfs_fat32_close(struct fd_entry *f) {
    int r = 0;
    int fe = 0;
    if (f->fat.dirty) {
        __asm__ __volatile__("sti");
        if (kernel_ata_lock()) {
            r = fat32_close(&f->fat);
            if (r < 0)
                fe = fat32_last_errno();
            kernel_ata_unlock();
        } else {
            r = -1;
            fe = K_EBUSY;
        }
        __asm__ __volatile__("cli");
    }
    if (r < 0)
        task_set_errno(fe ? fe : K_EIO);
    return r;
}

static int vfs_fat32_stat(int vol_idx, const char *kpath, struct user_stat *out) {
    (void)vol_idx;
    __asm__ __volatile__("sti");
    unsigned int sz = 0, kind = 0;
    int r = -1;
    int fe = 0;
    int got_lock = kernel_ata_lock();
    if (got_lock) {
        r = fat32_stat(kpath, &sz, &kind);
        if (r != 0)
            fe = fat32_last_errno(); /* still inside the lock */
        kernel_ata_unlock();
    }
    __asm__ __volatile__("cli");
    if (r == 0) {
        out->size = sz;
        out->kind = kind;
    } else if (!got_lock) {
        task_set_errno(K_EBUSY);
    } else {
        task_set_errno(fe ? fe : K_ENOENT);
    }
    return r;
}

static int vfs_fat32_unlink(int vol_idx, const char *kpath) {
    (void)vol_idx;
    __asm__ __volatile__("sti");
    int r = -1;
    int fe = 0;
    if (kernel_ata_lock()) {
        r = fat32_unlink(kpath);
        /* Read the filesystem code while the lock still serialises
         * fat32's single global errno, not after unlocking it. */
        if (r < 0)
            fe = fat32_last_errno();
        kernel_ata_unlock();
        if (r < 0)
            task_set_errno(fe ? fe : K_ENOENT);
    } else {
        task_set_errno(K_EBUSY);
    }
    __asm__ __volatile__("cli");
    return r;
}

static int vfs_fat32_rename(int vol_idx, const char *kold, const char *knew) {
    (void)vol_idx;
    __asm__ __volatile__("sti");
    int r = -1;
    int fe = 0;
    if (kernel_ata_lock()) {
        r = fat32_rename(kold, knew);
        /* Read the filesystem code while the lock still serialises
         * fat32's single global errno, not after unlocking it. */
        if (r < 0)
            fe = fat32_last_errno();
        kernel_ata_unlock();
        if (r < 0)
            task_set_errno(fe ? fe : K_EIO);
    } else {
        task_set_errno(K_EBUSY);
    }
    __asm__ __volatile__("cli");
    return r;
}

static int vfs_fat32_mkdir(int vol_idx, const char *kpath) {
    (void)vol_idx;
    __asm__ __volatile__("sti");
    int r = -1;
    int fe = 0;
    if (kernel_ata_lock()) {
        r = fat32_mkdir(kpath);
        /* Read the filesystem code while the lock still serialises
         * fat32's single global errno, not after unlocking it. */
        if (r < 0)
            fe = fat32_last_errno();
        kernel_ata_unlock();
        if (r < 0)
            task_set_errno(fe ? fe : K_EIO);
    } else {
        task_set_errno(K_EBUSY);
    }
    __asm__ __volatile__("cli");
    return r;
}

static int vfs_fat32_rmdir(int vol_idx, const char *kpath) {
    (void)vol_idx;
    __asm__ __volatile__("sti");
    int r = -1;
    int fe = 0;
    if (kernel_ata_lock()) {
        r = fat32_rmdir(kpath);
        /* Read the filesystem code while the lock still serialises
         * fat32's single global errno, not after unlocking it. */
        if (r < 0)
            fe = fat32_last_errno();
        kernel_ata_unlock();
        if (r < 0)
            task_set_errno(fe ? fe : K_EIO);
    } else {
        task_set_errno(K_EBUSY);
    }
    __asm__ __volatile__("cli");
    return r;
}

static int vfs_fat32_readdir(int vol_idx, const char *kpath, unsigned int index, struct user_dirent *out) {
    (void)vol_idx;
    int r = 0;
    __asm__ __volatile__("sti");
    if (kernel_ata_lock()) {
        unsigned int sz = 0, kind = 0;
        if (fat32_readdir(kpath, index, out->name, sizeof(out->name), &sz, &kind)) {
            out->size = sz;
            out->kind = kind;
            r = 1;
        }
        kernel_ata_unlock();
    }
    __asm__ __volatile__("cli");
    return r;
}

static const struct vfs_ops vfs_fat32_ops = {
    "fat32",
    vfs_fat32_open_ro,
    vfs_fat32_open_ex,
    vfs_fat32_read,
    vfs_fat32_write,
    vfs_fat32_seek,
    vfs_fat32_close,
    vfs_fat32_stat,
    vfs_fat32_unlink,
    vfs_fat32_rename,
    vfs_fat32_mkdir,
    vfs_fat32_rmdir,
    vfs_fat32_readdir,
};

static const struct vfs_mount vfs_mounts[VFS_MAX_MOUNTS] = {
    { 'C', -1, &vfs_c_ops },
    { 'D',  0, &vfs_fat32_ops },
    { 'E',  1, &vfs_fat32_ops },
    { 'F',  2, &vfs_fat32_ops },
    { 'G',  3, &vfs_fat32_ops },
};

static int sys_stat(const char *name, struct user_stat *out) {
    char kpath[256];
    copy_cstr(name, kpath, sizeof(kpath));
    int mi = vfs_resolve_mount_index(kpath);
    if (mi < 0) {
        task_set_errno(K_ENODEV);
        return -1;
    }
    const struct vfs_mount *mnt = &vfs_mounts[mi];
    return mnt->ops->stat(mnt->vol_idx, kpath, out);
}

static int fd_unlink(const char *name);

int kernel_unlink_gui(const char *name) {
    return fd_unlink(name);
}

int kernel_readdir_gui(u32 index, char *name, u32 *size, u32 *kind) {
    struct user_dirent d;
    u32 flags;
    __asm__ __volatile__("pushf; pop %0" : "=r"(flags) : : "memory");
    int ok = sys_readdir(index, &d);
    __asm__ __volatile__("push %0; popf" : : "r"(flags) : "memory", "cc");
    if (!ok)
        return 0;
    for (int j = 0; j < 16; j++)
        name[j] = d.name[j];
    *size = d.size;
    *kind = d.kind;
    return 1;
}

static void pc_beep(u32 freq, u32 ms) {
    if (freq < 20)
        return;
    u32 div = 1193180u / freq;
    outb(0x43, 0xB6);
    outb(0x42, (u8)(div & 0xFF));
    outb(0x42, (u8)((div >> 8) & 0xFF));
    outb(0x61, (u8)(inb(0x61) | 3));
    u32 until = ticks + ms / 10 + 1;
    __asm__ __volatile__("sti");
    while ((int)(ticks - until) < 0)
        __asm__ __volatile__("hlt");
    __asm__ __volatile__("cli");
    outb(0x61, (u8)(inb(0x61) & ~3));
}

static inline void brk_invlpg(u32 va) {
    __asm__ __volatile__("invlpg (%0)" : : "r"(va) : "memory");
}

#define HEAP_MAP_BATCH 64u
static u32 map_heap_pages(int slot, u32 va, u32 count) {
    u32 mapped = 0;
    while (mapped < count) {
        u32 req = count - mapped;
        if (req > HEAP_MAP_BATCH)
            req = HEAP_MAP_BATCH;
        u64 base = 0;
        u32 got = 0;
        while (req > 0) {
            base = frame_alloc_any_pages(req);
            if (base) {
                got = req;
                break;
            }
            req >>= 1;
        }
        if (!base)
            return mapped;
        frame_zero64(base, got);
        for (u32 j = 0; j < got; j++) {
            if (!user_map_page(slot, va + (mapped + j) * 0x1000u,
                               base + (u64)j * 0x1000u, 0x007)) {
                for (u32 k = j; k < got; k++)
                    frame_free_pages64(base + (u64)k * 0x1000u, 1);
                return mapped + j;
            }
        }
        mapped += got;
    }
    return mapped;
}

static u32 task_brk(u32 addr) {
    if (current_task < 0 || current_task >= task_cap)
        return 0xFFFFFFFFu;
    u32 old_pages = tasks[current_task].vm->heap_pages;
    u32 cur = HEAP_VIRT_BASE + old_pages * 0x1000u;
    if (addr == 0)
        return cur;
    if (addr < HEAP_VIRT_BASE || addr > HEAP_VIRT_MAX)
        return 0xFFFFFFFFu;
    u32 pages = (addr - HEAP_VIRT_BASE + 0xFFFu) / 0x1000u;

    if (pages < old_pages) {
        for (u32 i = pages; i < old_pages; i++) {
            u32 va = HEAP_VIRT_BASE + i * 0x1000u;
            u64 phys = user_unmap_page(current_task, va);
            if (phys)
                frame_free_pages64(phys, 1);
            user_maybe_free_table(current_task, va);
        }
        tasks[current_task].vm->heap_pages = pages;
        tasks[current_task].vm->heap_phys = 0;
        return HEAP_VIRT_BASE + pages * 0x1000u;
    }

    u32 added = map_heap_pages(current_task,
                               HEAP_VIRT_BASE + old_pages * 0x1000u,
                               pages - old_pages);
    if (added != pages - old_pages) {
        for (u32 j = old_pages; j < old_pages + added; j++) {
            u32 va = HEAP_VIRT_BASE + j * 0x1000u;
            u64 p = user_unmap_page(current_task, va);
            if (p)
                frame_free_pages64(p, 1);
            user_maybe_free_table(current_task, va);
        }
        tasks[current_task].vm->heap_pages = old_pages;
        return 0xFFFFFFFFu;
    }
    tasks[current_task].vm->heap_pages = pages;
    tasks[current_task].vm->heap_phys = 0;
    return HEAP_VIRT_BASE + pages * 0x1000u;
}

static int fd_unlink(const char *name) {
    char kpath[256];
    copy_cstr(name, kpath, sizeof(kpath));
    int mi = vfs_resolve_mount_index(kpath);
    if (mi < 0) {
        task_set_errno(K_ENODEV);
        return -1;
    }
    const struct vfs_mount *mnt = &vfs_mounts[mi];
    return mnt->ops->unlink(mnt->vol_idx, kpath);
}

static int fd_rename(const char *old_name, const char *new_name) {
    if (!old_name || !old_name[0] || !new_name || !new_name[0])
        return -1;
    char kold[256], knew[256];
    copy_cstr(old_name, kold, sizeof(kold));
    copy_cstr(new_name, knew, sizeof(knew));
    int omi = vfs_resolve_mount_index(kold);
    int nmi = vfs_resolve_mount_index(knew);
    /* An unmounted letter is not a mount at all; comparing two of them (or one
     * against a real mount) would otherwise look like a legitimate rename. */
    if (omi < 0 || nmi < 0) {
        task_set_errno(K_ENODEV);
        return -1;
    }
    if (omi != nmi) {
        task_set_errno(K_EXDEV);
        return -1;
    }
    const struct vfs_mount *mnt = &vfs_mounts[omi];
    return mnt->ops->rename(mnt->vol_idx, kold, knew);
}

static int fd_seek(int fd, int offset, int whence) {
    if (fd < 1 || fd > MAX_FDS || current_task < 0 || current_task >= task_cap ||
        !tasks[current_task].fds)
        return -1;
    struct fd_entry *f = &tasks[current_task].fds[fd - 1];
    if (!f->used || f->mount_idx >= VFS_MAX_MOUNTS)
        return -1;
    return vfs_mounts[f->mount_idx].ops->seek(f, offset, whence);
}

static int fd_close(int fd) {
    if (fd < 1 || fd > MAX_FDS || current_task < 0 || current_task >= task_cap ||
        !tasks[current_task].fds)
        return -1;
    struct fd_entry *f = &tasks[current_task].fds[fd - 1];
    if (f->used && f->mount_idx < VFS_MAX_MOUNTS && vfs_mounts[f->mount_idx].ops->close)
        (void)vfs_mounts[f->mount_idx].ops->close(f);
    f->used = 0;
    return 0;
}

#define USER_BASE 0x400000u

static int user_page_present(u32 addr) {
    if (addr < USER_BASE || addr >= USER_END)
        return 0;
    if (!scheduler_active) {
        if (addr >= 0x600000u)
            return 0;
        u32 idx = (addr - USER_BASE) >> 12;
        return (page_table1[idx] & 5ULL) == 5ULL;
    }
    if (current_task < 0 || current_task >= task_cap)
        return 0;
    return (user_pte_get(current_task, addr) & 5) == 5;
}

static int user_page_writable(u32 addr) {
    if (addr < USER_BASE || addr >= USER_END)
        return 0;
    if (!scheduler_active) {
        if (addr >= 0x600000u)
            return 0;
        u32 idx = (addr - USER_BASE) >> 12;
        return (page_table1[idx] & 7ULL) == 7ULL;
    }
    if (current_task < 0 || current_task >= task_cap)
        return 0;
    return (user_pte_get(current_task, addr) & 7) == 7;
}

static int user_ptr_ok(u32 ptr, u32 size) {
    if (ptr < USER_BASE || ptr >= USER_END || size > USER_END - ptr)
        return 0;
    if (size == 0)
        return 1;
    u32 last = ptr + size - 1;
    for (u32 p = ptr & ~0xFFFu; p <= last; p += 0x1000)
        if (!user_page_present(p))
            return 0;
    return 1;
}

static int user_ptr_writable(u32 ptr, u32 size) {
    if (ptr < USER_BASE || ptr >= USER_END || size > USER_END - ptr)
        return 0;
    if (size == 0)
        return 1;
    u32 last = ptr + size - 1;
    for (u32 p = ptr & ~0xFFFu; p <= last; p += 0x1000)
        if (!user_page_writable(p))
            return 0;
    return 1;
}

static int user_str_ok(u32 ptr, u32 max) {
    if (ptr < USER_BASE || ptr >= USER_END || !user_page_present(ptr))
        return 0;
    for (u32 i = 0; i < max && ptr + i < USER_END; i++) {
        u32 a = ptr + i;
        if ((a & 0xFFF) == 0 && !user_page_present(a))
            return 0;
        if (*(const char *)a == 0)
            return 1;
    }
    return 0;
}

static int copy_from_user(void *kdst, u32 usrc, u32 len) {
    if (len == 0u)
        return 1;
    if (!kdst || !user_ptr_ok(usrc, len))
        return 0;
    const u8 *s = (const u8 *)usrc;
    u8 *d = (u8 *)kdst;
    for (u32 i = 0; i < len; i++)
        d[i] = s[i];
    return 1;
}

static int copy_to_user(u32 udst, const void *ksrc, u32 len) {
    if (len == 0u)
        return 1;
    if (!ksrc || !user_ptr_writable(udst, len))
        return 0;
    const u8 *s = (const u8 *)ksrc;
    u8 *d = (u8 *)udst;
    for (u32 i = 0; i < len; i++)
        d[i] = s[i];
    return 1;
}

static int copy_str_from_user(char *kdst, u32 cap, u32 usrc) {
    if (!kdst || cap == 0u || !user_str_ok(usrc, cap))
        return 0;
    copy_cstr((const char *)usrc, kdst, cap);
    return 1;
}

struct user_netinfo {
    u32 present;
    u32 link_up;
    u32 ip;
    u32 gateway;
    u32 netmask;
    u32 tx_pkts;
    u32 rx_pkts;
    u8  mac[6];
    u8  pad[2];
    u32 reserved;
};

struct user_udp_req {
    u32 dst_ip;
    u16 src_port;
    u16 dst_port;
    u32 tx_ptr;
    u32 tx_len;
    u32 rx_ptr;
    u32 rx_cap;
    u32 timeout_ms;
    u32 pad;
};

struct user_dns_req {
    char host[128];
    u32 dns_ip;
    u32 timeout_ms;
    u32 out_ip;
    u16 dns_port;
    u16 pad;
};

struct user_tcp_req {
    u32 dst_ip;
    u16 dst_port;
    u16 handle;
    u32 buf_ptr;
    u32 len;
    u32 timeout_ms;
    u32 pad;
};

static u8 k_net_tx[1408];
static u8 k_net_rx[1408];

typedef void (*syscall_fn_t)(u32 arg, u32 frame);

static void sys_print(u32 arg, u32 frame) {
    (void)frame;
    int cid = current_console_id();
    if (user_str_ok(arg, 4096)) {
        if (scheduler_active && current_task > 0 && current_task < task_cap &&
            tasks[current_task].stdio_out_pipe != 0) {
            const char *s = (const char *)arg;
            u32 len = 0;
            while (len < 4096 && s[len])
                len++;
            int pid_ = (int)tasks[current_task].stdio_out_pipe - 1;
            u32 sent = 0;
            while (sent < len) {
                int w = pipe_block_op(pid_, 1, (u8 *)s + sent, len - sent);
                if (w <= 0)
                    break;
                sent += (u32)w;
            }
        } else {
            gui_sys_print_console(cid, (const char *)arg);
        }
    }
}

static void sys_exit_now(u32 arg, u32 frame) {
    (void)arg; (void)frame;
    if (scheduler_active) {
        gui_sys_print("[task] exit; scheduler.\n");
        task_exit(0);
    }
    gui_sys_print("[ring3] exit syscall; returning to GUI.\n");
    user_exit_to_kernel();
}

static void sys_yield_now(u32 arg, u32 frame) {
    (void)arg;
    if (scheduler_active)
        task_yield(frame);
    else
        gui_sys_print("[ring3] yield ignored.\n");
}

static void sys_write_console(u32 arg, u32 frame) {
    (void)arg;
    u32 ptr = SYS_ARG1(frame);
    u32 len = SYS_ARG2(frame);
    int ok = user_ptr_ok(ptr, len) && len <= BIG_HEAP_SIZE;
    if (ok) {
        if (scheduler_active && current_task > 0 && current_task < task_cap &&
            tasks[current_task].stdio_out_pipe != 0) {
            int pid_ = (int)tasks[current_task].stdio_out_pipe - 1;
            u32 sent = 0;
            while (sent < len) {
                int w = pipe_block_op(pid_, 1, (u8 *)ptr + sent, len - sent);
                if (w <= 0) {
                    ok = 0;
                    break;
                }
                sent += (u32)w;
            }
        } else {
            gui_sys_write_console(current_console_id(), (const char *)ptr, len);
        }
    }
    SYS_RET(frame) = ok ? len : 0xFFFFFFFFu;
}

static void sys_getchar(u32 arg, u32 frame) {
    (void)arg;
    SYS_RET(frame) = (u32)module_getchar();
}

static void sys_ticks_ms(u32 arg, u32 frame) {
    (void)arg;
    SYS_RET(frame) = ticks * 10;
}

static void sys_load_file(u32 arg, u32 frame) {
    (void)arg;
    u32 name = SYS_ARG1(frame);
    u32 dst = SYS_ARG2(frame);
    u32 max = SYS_ARG3(frame);
    u32 size = 0;
    char kpath[256];
    if (copy_str_from_user(kpath, sizeof(kpath), name) &&
        max <= BIG_HEAP_SIZE && user_ptr_writable(dst, max)) {
        __asm__ __volatile__("sti");
        int ok = fs_load_file_to_raw(kpath, (u8 *)dst, max, &size);
        __asm__ __volatile__("cli");
        SYS_RET(frame) = ok ? size : 0;
    } else {
        SYS_RET(frame) = 0;
    }
}

static void sys_spawn_user(u32 arg, u32 frame) {
    (void)arg;
    u32 name = SYS_ARG1(frame);
    int pid = 0;
    if (user_str_ok(name, 256))
        pid = task_spawn_user((const char *)name);
    SYS_RET(frame) = (u32)pid;
}

static void sys_wait(u32 arg, u32 frame) {
    (void)arg;
    int r = task_wait_block(SYS_ARG1(frame), SYS_ARG2(frame) != 0, frame);
    if (r < 0)
        SYS_RET(frame) = 0xFFFFFFFFu;
}

static void sys_sleep(u32 arg, u32 frame) {
    (void)arg;
    task_sleep_block(SYS_ARG1(frame), frame);
}

static void sys_exit_code(u32 arg, u32 frame) {
    (void)arg;
    if (scheduler_active)
        task_exit(SYS_ARG1(frame));
    user_exit_to_kernel();
}

static void sys_fd_open(u32 arg, u32 frame) {
    (void)arg;
    u32 name = SYS_ARG1(frame);
    int fd = -1;
    if (user_str_ok(name, 256))
        fd = fd_open((const char *)name);
    SYS_RET(frame) = (u32)fd;
}

static void sys_fd_read(u32 arg, u32 frame) {
    (void)arg;
    u32 fd = SYS_ARG1(frame);
    u32 buf = SYS_ARG2(frame);
    u32 len = SYS_ARG3(frame);
    int r = -1;
    if (len <= 0x10000 && user_ptr_writable(buf, len))
        r = fd_read((int)fd, (u8 *)buf, len);
    SYS_RET(frame) = (u32)r;
}

static void sys_fd_close(u32 arg, u32 frame) {
    (void)arg;
    SYS_RET(frame) = (u32)fd_close((int)SYS_ARG1(frame));
}

static void sys_fd_seek(u32 arg, u32 frame) {
    (void)arg;
    SYS_RET(frame) = (u32)fd_seek((int)SYS_ARG1(frame),
                                  (int)SYS_ARG2(frame),
                                  (int)SYS_ARG3(frame));
}

static void sys_fd_open_ex(u32 arg, u32 frame) {
    (void)arg;
    u32 name = SYS_ARG1(frame);
    u32 flags = SYS_ARG2(frame);
    int fd = -1;
    if (user_str_ok(name, 256))
        fd = fd_open_ex((const char *)name, flags);
    SYS_RET(frame) = (u32)fd;
}

static void sys_fd_write(u32 arg, u32 frame) {
    (void)arg;
    u32 fd = SYS_ARG1(frame);
    u32 buf = SYS_ARG2(frame);
    u32 len = SYS_ARG3(frame);
    int r = -1;
    if (len <= 0x10000 && user_ptr_ok(buf, len))
        r = fd_write((int)fd, (const u8 *)buf, len);
    SYS_RET(frame) = (u32)r;
}

static void sys_fd_unlink(u32 arg, u32 frame) {
    (void)arg;
    u32 name = SYS_ARG1(frame);
    int r = -1;
    if (user_str_ok(name, 256))
        r = fd_unlink((const char *)name);
    SYS_RET(frame) = (u32)r;
}

static void sys_spawn_args(u32 arg, u32 frame) {
    (void)arg;
    u32 name = SYS_ARG1(frame);
    u32 argv = SYS_ARG2(frame);
    u32 argc = SYS_ARG3(frame);
    int pid = 0;
    if (user_str_ok(name, 256) && argc <= 32 &&
        (argc == 0 || user_ptr_ok(argv, argc * 4)))
        pid = task_spawn_args((const char *)name, argv, argc);
    SYS_RET(frame) = (u32)pid;
}

static void sys_brk_call(u32 arg, u32 frame) {
    (void)arg;
    SYS_RET(frame) = task_brk(SYS_ARG1(frame));
}

static void sys_stat_call(u32 arg, u32 frame) {
    (void)arg;
    u32 name = SYS_ARG1(frame);
    u32 out = SYS_ARG2(frame);
    int r = -1;
    if (user_str_ok(name, 256) &&
        user_ptr_writable(out, sizeof(struct user_stat)))
        r = sys_stat((const char *)name, (struct user_stat *)out);
    SYS_RET(frame) = (u32)r;
}

static void sys_readdir_call(u32 arg, u32 frame) {
    (void)arg;
    u32 index = SYS_ARG1(frame);
    u32 out = SYS_ARG2(frame);
    int r = 0;
    if (user_ptr_writable(out, sizeof(struct user_dirent)))
        r = sys_readdir(index, (struct user_dirent *)out);
    SYS_RET(frame) = (u32)r;
}

static void sys_sync_call(u32 arg, u32 frame) {
    (void)arg;
    __asm__ __volatile__("sti");
    int r = mram_no_floppy() ? 1 : savefs_sync();
    if (fat32_mounted()) {
        if (!kernel_ata_lock()) {
            r = 0;
        } else {
            if (!fat32_flush())
                r = 0;
            kernel_ata_unlock();
        }
    }
    __asm__ __volatile__("cli");
    SYS_RET(frame) = r ? 0 : 0xFFFFFFFFu;
}

static void sys_sysinfo_call(u32 arg, u32 frame) {
    (void)arg;
    u32 out = SYS_ARG1(frame);
    struct user_sysinfo si;
    u32 ntasks = 0;
    for (int i = 0; i < task_cap; i++)
        if (tasks[i].state != TASK_FREE && tasks[i].state != TASK_DONE)
            ntasks++;
    si.ticks = ticks;
    si.uptime_s = ticks / 100;
    si.free_frames = kernel_free_frames();
    si.total_frames = kernel_total_frames();
    si.heap_used = heap_used;
    si.tasks = ntasks;
    si.last_module_ticks = user_module_last_ticks;
    SYS_RET(frame) = copy_to_user(out, &si, sizeof(si)) ? 0u : 0xFFFFFFFFu;
}

struct user_win_create {
    const char *title;
    u32 w, h;
    u32 flags;
    u32 parent;
};

/* v2.1: explicit multi-window control.  The actual drawing/event path still
 * uses the legacy Canvas primitives after the task is bound to a handle. */
static int canvas_cmd_from_user(struct gui_canvas_cmd *cmd, u32 ptr);
static int canvas_event_to_user(u32 out, const struct gui_canvas_event *ev);

static int win_enter(u32 handle, u32 *saved) {
    if (current_task <= 0 || current_task >= task_cap)
        return -1;
    if (handle == 0u || !gui_canvas_handle_ok(handle))
        return -1;
    *saved = tasks[current_task].canvas_handle;
    tasks[current_task].canvas_handle = handle;
    return 0;
}

static void win_leave(u32 saved) {
    if (current_task > 0 && current_task < task_cap)
        tasks[current_task].canvas_handle = saved;
}

static void sys_win_ctl(u32 arg, u32 frame) {
    (void)arg;
    u32 op = SYS_ARG1(frame);
    u32 a1 = SYS_ARG2(frame);
    u32 a2 = SYS_ARG3(frame);
    int r = -1;
    if (op == 0) {
        struct user_win_create req;
        if (copy_from_user(&req, a1, sizeof(req)) &&
            (!req.title || user_str_ok((u32)req.title, 64))) {
            if ((req.flags & 0x400u) && current_task > 0 &&
                current_task < task_cap && tasks[current_task].modal_depth >= 4u) {
                r = 0;
            } else {
                u32 h = gui_win_open((const char *)req.title,
                                     (int)req.w, (int)req.h, req.flags, req.parent);
                if (h && (req.flags & 0x400u) &&
                    current_task > 0 && current_task < task_cap) {
                    kernel_modal_push(current_task, h);
                    gui_win_focus(h);
                }
                r = (int)h;
            }
        } else {
            r = 0;
        }
    } else if (op == 1) {
        if (current_task > 0 && current_task < task_cap &&
            tasks[current_task].canvas_handle == a1)
            tasks[current_task].canvas_handle = 0;
        kernel_modal_remove(a1);
        r = gui_win_destroy(a1);
        if (current_task > 0 && current_task < task_cap &&
            !gui_canvas_handle_ok(tasks[current_task].canvas_handle))
            tasks[current_task].canvas_handle = 0;
        kernel_modal_prune_current();
        if (r == 0) {
            u32 top = kernel_current_modal_handle();
            if (top)
                gui_win_focus(top);
        }
    } else if (op == 2) {
        r = gui_win_focus(a1);
    } else if (op == 3) {
        if (gui_canvas_handle_ok(a1)) {
            if (current_task > 0 && current_task < task_cap)
                tasks[current_task].canvas_handle = a1;
            r = 0;
        }
    } else if (op == 4) {
        struct gui_win_info info;
        if (gui_win_get_info(a1, &info) == 0 &&
            copy_to_user(a2, &info, sizeof(info)))
            r = 0;
        else
            r = -1;
    } else if (op == 5) {
        r = gui_win_close(a1);
    } else if (op == 6) {
        kernel_modal_remove(a1);
        r = gui_win_hide(a1);
        if (r == 0) {
            u32 top = kernel_current_modal_handle();
            if (top)
                gui_win_focus(top);
        }
    } else if (op == 7) {
        r = gui_win_show(a1);
        if (r == 2) {
            if (current_task > 0 && current_task < task_cap)
                kernel_modal_push(current_task, a1);
            gui_win_focus(a1);
            r = 0;
        }
    } else if (op == 8) {
        task_canvas_wait_any_block(a1, frame);
        return;
    } else if (op == 10) {
        struct gui_canvas_cmd cmd;
        u32 saved;
        if (!canvas_cmd_from_user(&cmd, a2)) {
            r = -1;
        } else if (win_enter(a1, &saved) < 0) {
            r = -1;
        } else {
            r = gui_canvas_cmd(&cmd);
            win_leave(saved);
        }
    } else if (op == 11) {
        struct gui_canvas_event ev;
        u32 saved;
        if (!user_ptr_writable(a2, sizeof(struct user_canvas_event))) {
            r = 0;
        } else if (win_enter(a1, &saved) < 0) {
            r = 0;
        } else {
            r = gui_canvas_event(&ev);
            win_leave(saved);
            if (r)
                r = canvas_event_to_user(a2, &ev) ? 1 : 0;
        }
    } else if (op == 12) {
        u32 saved;
        if (win_enter(a1, &saved) < 0)
            r = -1;
        else {
            gui_canvas_present();
            win_leave(saved);
            r = 0;
        }
    } else if (op == 13) {
        u32 saved;
        if (win_enter(a1, &saved) < 0)
            r = -1;
        else {
            gui_canvas_batch((int)a2);
            win_leave(saved);
            r = 0;
        }
    } else if (op == 14) {
        u32 saved;
        if (win_enter(a1, &saved) < 0)
            r = -1;
        else {
            gui_canvas_capture((int)a2);
            win_leave(saved);
            r = 0;
        }
    } else if (op == 15) {
        struct gui_canvas_cfg cfg;
        u32 saved;
        if (!copy_from_user(&cfg, a2, sizeof(cfg)))
            r = -1;
        else if (win_enter(a1, &saved) < 0)
            r = -1;
        else {
            r = gui_canvas_config(&cfg);
            win_leave(saved);
        }
    } else if (op == 16) {
        char title[32];
        u32 saved;
        if (!copy_str_from_user(title, sizeof(title), a2))
            r = -1;
        else if (win_enter(a1, &saved) < 0)
            r = -1;
        else {
            r = gui_canvas_set_title(title);
            win_leave(saved);
        }
    } else if (op == 17) {
        u32 saved;
        int wh[2];
        if (win_enter(a1, &saved) < 0)
            r = -1;
        else {
            wh[0] = gui_canvas_w();
            wh[1] = gui_canvas_h();
            win_leave(saved);
            r = copy_to_user(a2, wh, sizeof(wh)) ? 0 : -1;
        }
    } else if (op == 18) {
        u32 saved;
        if (a1 == 0xFFFFFFFFu) {
            task_canvas_wait_any_block(a2, frame);
            return;
        }
        if (win_enter(a1, &saved) < 0) {
            SYS_RET(frame) = 0;
            return;
        }
        task_canvas_wait_block(a2, frame);
        win_leave(saved);
        return;
    }
    SYS_RET(frame) = (u32)r;
}

static void sys_canvas(u32 arg, u32 frame) {
    (void)arg;
    u32 op = SYS_ARG1(frame);
    u32 title = SYS_ARG2(frame);
    if (op == 0) {
        gui_canvas_close();
        SYS_RET(frame) = 0;
    } else if (op == 1) {
        u32 r = user_str_ok(title, 64)
            ? (u32)gui_canvas_open((const char *)title) : 0xFFFFFFFFu;
        if (r == 0u && current_task > 0 && current_task < task_cap)
            tasks[current_task].canvas_handle = 0;
        SYS_RET(frame) = r;
    } else if (op == 2) {
        SYS_RET(frame) = ((u32)gui_canvas_w() << 16) | (u32)gui_canvas_h();
    } else if (op == 3) {
        SYS_RET(frame) = ((u32)scr_w << 16) | (u32)scr_h;
    } else if (op == 4) {
        SYS_RET(frame) = vbe_phys_base;
    } else if (op == 5) {
        SYS_RET(frame) = (user_module_cold_ticks << 16) |
                         (user_module_warm_ticks & 0xFFFFu);
    } else if (op == 6) {
        gui_canvas_batch((int)title);
        SYS_RET(frame) = 0;
    } else if (op == 7) {
        gui_canvas_present();
        SYS_RET(frame) = 0;
    } else if (op == 8) {
        gui_canvas_capture((int)title);
        SYS_RET(frame) = 0;
    } else if (op == 9) {
        struct gui_canvas_cfg cfg;
        SYS_RET(frame) = copy_from_user(&cfg, title, sizeof(cfg))
            ? (u32)gui_canvas_config(&cfg) : 0xFFFFFFFFu;
    } else if (op == 10) {
        SYS_RET(frame) = user_str_ok(title, 64)
            ? (u32)gui_canvas_set_title((const char *)title) : 0xFFFFFFFFu;
    } else if (op == 11) {
        struct clip_req { const char *buf; u32 len; } req;
        if (copy_from_user(&req, title, sizeof(req)) &&
            req.len <= 4096u && (!req.len || user_ptr_ok((u32)req.buf, req.len)))
            SYS_RET(frame) = (u32)gui_clip_set(req.buf, req.len);
        else
            SYS_RET(frame) = 0xFFFFFFFFu;
    } else if (op == 12) {
        struct clip_get_req { char *buf; u32 max; } req;
        if (copy_from_user(&req, title, sizeof(req)) &&
            req.max <= 4096u && (!req.max || user_ptr_writable((u32)req.buf, req.max)))
            SYS_RET(frame) = (u32)gui_clip_get(req.buf, req.max);
        else
            SYS_RET(frame) = 0xFFFFFFFFu;
    } else if (op == 13) {
        task_canvas_wait_block(title, frame);
    } else if (op == 14) {
        SYS_RET(frame) = (u32)gui_canvas_capture_state();
    } else {
        SYS_RET(frame) = 0xFFFFFFFFu;
    }
}

static int canvas_cmd_from_user(struct gui_canvas_cmd *cmd, u32 ptr) {
    if (!copy_from_user(cmd, ptr, sizeof(*cmd)))
        return 0;
    u32 need = 0;
    if (cmd->op == 4) {
        if (!cmd->text || cmd->len > 256u)
            return 0;
        need = cmd->len;
    } else if (cmd->op == 7) {
        if (!cmd->text || cmd->w == 0u || cmd->h == 0u ||
            cmd->w > 1024u || cmd->h > 768u ||
            (cmd->h && cmd->w > 0xFFFFFFFFu / cmd->h))
            return 0;
        need = cmd->w * cmd->h;
        if (cmd->len < need)
            return 0;
    } else if (cmd->op == 9) {
        if (!cmd->text || cmd->len > 10240u || (cmd->len % 20u) != 0u)
            return 0;
        need = cmd->len;
    } else if (cmd->op == 10) {
        if (!cmd->text || cmd->w == 0u || cmd->h == 0u ||
            cmd->w > 1024u || cmd->h > 768u ||
            (cmd->h && cmd->w > 0x3FFFFFFFu / cmd->h))
            return 0;
        need = cmd->w * cmd->h * 4u;
        if (cmd->len < need)
            return 0;
    } else if (cmd->text) {
        need = cmd->len;
    }
    if (need && !user_ptr_ok((u32)cmd->text, need))
        return 0;
    return 1;
}

static int canvas_event_to_user(u32 out, const struct gui_canvas_event *ev) {
    struct user_canvas_event ue;
    ue.type = ev->type;
    ue.x = ev->x;
    ue.y = ev->y;
    ue.buttons = ev->buttons;
    ue.key = ev->key;
    ue.closed = ev->closed;
    ue.width = ev->width;
    ue.height = ev->height;
    return copy_to_user(out, &ue, sizeof(ue));
}

static void sys_canvas_cmd(u32 arg, u32 frame) {
    (void)arg;
    struct gui_canvas_cmd cmd;
    if (canvas_cmd_from_user(&cmd, SYS_ARG1(frame)))
        SYS_RET(frame) = (u32)gui_canvas_cmd(&cmd);
    else
        SYS_RET(frame) = 0xFFFFFFFFu;
}

static void sys_canvas_event(u32 arg, u32 frame) {
    (void)arg;
    u32 out = SYS_ARG1(frame);
    int r = 0;
    if (user_ptr_writable(out, sizeof(struct user_canvas_event))) {
        struct gui_canvas_event ev;
        if (gui_canvas_event(&ev))
            r = canvas_event_to_user(out, &ev) ? 1 : 0;
    }
    SYS_RET(frame) = (u32)r;
}

static void sys_hw_io(u32 arg, u32 frame) {
    (void)arg;
    u32 op = SYS_ARG1(frame);
    u32 a = SYS_ARG2(frame);
    u32 b = SYS_ARG3(frame);
    if (op == 0) {
        if (a < 20000 && b < 5000)
            pc_beep(a, b);
        SYS_RET(frame) = 0;
    } else if (op == 1) {
        if (b <= 65536 && user_ptr_ok(a, b)) {
            for (u32 i = 0; i < b; i++)
                serial_putc_raw((char)((const u8 *)a)[i]);
            SYS_RET(frame) = b;
        } else {
            SYS_RET(frame) = 0;
        }
    } else if (op == 2) {
        if (b <= 65536 && user_ptr_writable(a, b)) {
            u32 n = 0;
            while (n < b && (inb(COM1 + 5) & 1))
                ((u8 *)a)[n++] = inb(COM1);
            SYS_RET(frame) = n;
        } else {
            SYS_RET(frame) = 0;
        }
    } else if (op == 3) {
        struct audio_info ai;
        sb16_get_info(&ai);
        if (copy_to_user(a, &ai, sizeof(ai))) {
            SYS_RET(frame) = 0;
        } else {
            task_set_errno(K_EFAULT);
            SYS_RET(frame) = 0xFFFFFFFFu;
        }
    } else if (op == 4) {
        struct audio_info ai;
        sb16_get_info(&ai);
        u32 bits = b & 0xFFu;
        u32 ch   = (b >> 8) & 0xFFu;
        int r = sb16_config(a, bits, ch);
        if (r < 0)
            task_set_errno(ai.present ? K_EINVAL : K_ENODEV);
        else
            sb16_set_owner(tasks[current_task].pid);
        SYS_RET(frame) = (u32)r;
    } else if (op == 5) {
        if (b > 32768u) {
            task_set_errno(K_EINVAL);
            SYS_RET(frame) = 0xFFFFFFFFu;
        } else if (b > 0u && !user_ptr_ok(a, b)) {
            task_set_errno(K_EFAULT);
            SYS_RET(frame) = 0xFFFFFFFFu;
        } else {
            int r = sb16_write((const u8 *)a, b);
            if (r < 0)
                task_set_errno(K_ENODEV);
            else
                sb16_set_owner(tasks[current_task].pid);
            SYS_RET(frame) = (u32)r;
        }
    } else if (op == 6) {
        struct audio_info ai;
        sb16_get_info(&ai);
        int r = sb16_ctl(a, b);
        if (r < 0)
            task_set_errno(ai.present ? K_EINVAL : K_ENODEV);
        SYS_RET(frame) = (u32)r;
    } else {
        SYS_RET(frame) = 0;
    }
}

static void sys_poll_ctrl_c(u32 arg, u32 frame) {
    (void)arg;
    int found = 0;
    if (current_task > 0 && current_task < task_cap &&
        (tasks[current_task].sig_pending & SIGINT)) {
        tasks[current_task].sig_pending &= (u8)~SIGINT;
        found = 1;
    }
    if (scheduler_active && current_task > 0 && current_task < task_cap &&
        (tasks[current_task].stdio_in_pipe != 0 || tasks[current_task].bg)) {
        SYS_RET(frame) = (u32)found;
        return;
    }
    int cid = current_console_id();
    if (cid < 0 || cid >= kbd_console_count)
        cid = 0;
    u16 t = kbd_tail[cid];
    while (t != kbd_head[cid]) {
        u16 kev = kbd_buf[cid][t];
        if (!KBD_EV_IS_UP(kev) && KBD_EV_KEY(kev) == 3) {
            kbd_tail[cid] = (u16)((t + 1u) & KBD_BUF_MASK);
            found = 1;
            break;
        }
        t = (u16)((t + 1u) & KBD_BUF_MASK);
    }
    SYS_RET(frame) = (u32)found;
}

static void sys_req_py(u32 arg, u32 frame) {
    (void)arg;
    u32 name = SYS_ARG1(frame);
    if (user_str_ok(name, 64)) {
        gui_request_py((const char *)name);
        SYS_RET(frame) = 0;
    } else {
        SYS_RET(frame) = 0xFFFFFFFFu;
    }
}

static void sys_poll_key(u32 arg, u32 frame) {
    (void)arg;
    if (scheduler_active && current_task > 0 && current_task < task_cap &&
        tasks[current_task].stdio_in_pipe != 0) {
        u8 b = 0;
        int r = pipe_read((int)tasks[current_task].stdio_in_pipe - 1, &b, 1);
        SYS_RET(frame) = (r == 1) ? (u32)b : 0xFFFFFFFFu;
    } else if (scheduler_active && current_task > 0 && current_task < task_cap &&
               tasks[current_task].bg) {
        SYS_RET(frame) = 0xFFFFFFFFu;
    } else {
        int cid = current_console_id();
        if (cid < 0 || cid >= kbd_console_count)
            cid = 0;
        u16 t = kbd_tail[cid];
        while (t != kbd_head[cid]) {
            u16 kev = kbd_buf[cid][t];
            t = (u16)((t + 1u) & KBD_BUF_MASK);
            kbd_tail[cid] = t;
            if (KBD_EV_IS_UP(kev))
                continue;
            SYS_RET(frame) = KBD_EV_KEY(kev);
            return;
        }
        SYS_RET(frame) = 0xFFFFFFFFu;
    }
}

static void sys_task_list(u32 arg, u32 frame) {
    (void)arg;
    u32 out = SYS_ARG1(frame);
    u32 max = SYS_ARG2(frame);
    if (max > 16)
        max = 16;
    if (user_ptr_writable(out, max * sizeof(struct user_taskinfo))) {
        int n = 0;
        for (u32 i = 0; i < max; i++) {
            u32 pid, state, pages;
            int con;
            char name[16];
            if (!kernel_task_snapshot((int)i, &pid, &con, &state, &pages, name))
                break;
            struct user_taskinfo ti;
            ti.pid = pid;
            ti.state = state;
            ti.pages = pages;
            ti.console = (u32)con;
            for (int j = 0; j < 16; j++)
                ti.name[j] = name[j];
            if (!copy_to_user(out + i * sizeof(ti), &ti, sizeof(ti)))
                break; /* do not report a count the caller cannot read back */
            n++;
        }
        SYS_RET(frame) = (u32)n;
    } else {
        SYS_RET(frame) = 0;
    }
}

static void sys_pipe_call(u32 arg, u32 frame) {
    (void)arg;
    u32 a1 = SYS_ARG1(frame);
    u32 a2 = SYS_ARG2(frame);
    u32 a3 = SYS_ARG3(frame);
    int id = (int)(a1 >> 8);
    int op = (int)(a1 & 0xFF);
    int r = -1;
    /* A single bounds check for every op.  op 0 used to rely on
     * pipe_may_use() for this, so once that test was narrowed to ops 1..8 the
     * `pipes[id].used` below became a Ring-0 read at an offset the caller
     * chooses (`id` is a1 >> 8). */
    if (id < 0 || id >= NPIPES) {
        task_set_errno(K_EBADF);
        SYS_RET(frame) = 0xFFFFFFFFu;
        return;
    }
    if (op >= 1 && op <= 8 && !pipe_may_use(id)) {
        task_set_errno(K_EBADF);
        SYS_RET(frame) = 0xFFFFFFFFu;
        return;
    }
    if (op == 0) {
        /* Destroying is the creator's call.  pipe_may_use() also admits a
         * child that was merely handed the pipe, and such a child freeing the
         * page out from under its sibling is exactly what op 0 used to allow
         * for everyone. */
        if (current_task > 0 && current_task < task_cap && pipes[id].used &&
            pipes[id].owner_pid != tasks[current_task].pid) {
            task_set_errno(K_EBADF);
            SYS_RET(frame) = 0xFFFFFFFFu;
            return;
        }
        r = pipe_reset(id);
    } else if (op == 1) {
        if (a3 <= 4096 && user_ptr_ok(a2, a3)) {
            if (current_task > 0 && current_task < task_cap) {
                if (!pipe_claim(id, 1)) {
                    task_set_errno(K_EBADF);
                    SYS_RET(frame) = 0xFFFFFFFFu;
                    return;
                }
            }
            r = pipe_block_op(id, 1, (u8 *)a2, a3);
        }
    } else if (op == 2) {
        if (a3 <= 4096 && user_ptr_writable(a2, a3)) {
            if (current_task > 0 && current_task < task_cap) {
                if (!pipe_claim(id, 0)) {
                    task_set_errno(K_EBADF);
                    SYS_RET(frame) = 0xFFFFFFFFu;
                    return;
                }
            }
            r = pipe_block_op(id, 0, (u8 *)a2, a3);
        }
    } else if (op == 3) {
        r = pipe_close_self(id, 1);
        if (r < 0)
            task_set_errno(K_EBADF);
    } else if (op == 4) {
        r = pipe_close_self(id, 0);
        if (r < 0)
            task_set_errno(K_EBADF);
    } else if (op == 5) {
        /* Non-blocking write for the shell's redirection pump: 0 when the
         * pipe is full, -1 when the reader is gone.  Without this the pump
         * treated the unsupported op as a broken pipe and closed the write
         * end before writing anything. */
        if (a3 <= 4096 && (!a3 || user_ptr_ok(a2, a3))) {
            if (current_task > 0 && current_task < task_cap) {
                if (!pipe_claim(id, 1)) {
                    task_set_errno(K_EBADF);
                    SYS_RET(frame) = 0xFFFFFFFFu;
                    return;
                }
            }
            r = pipe_write(id, (const u8 *)a2, a3);
        }
    } else if (op == 6) {
        /* Non-blocking read: 0 when empty, -1 at end of file. */
        if (a3 <= 4096 && (!a3 || user_ptr_writable(a2, a3))) {
            if (current_task > 0 && current_task < task_cap) {
                if (!pipe_claim(id, 0)) {
                    task_set_errno(K_EBADF);
                    SYS_RET(frame) = 0xFFFFFFFFu;
                    return;
                }
            }
            r = pipe_read(id, (u8 *)a2, a3);
        }
    } else if (op == 7) {
        /* DUP_READ: one more read reference held by this task. */
        r = pipe_dup(id, 0);
        if (r < 0)
            task_set_errno(K_EBADF);
    } else if (op == 8) {
        /* DUP_WRITE: one more write reference held by this task. */
        r = pipe_dup(id, 1);
        if (r < 0)
            task_set_errno(K_EBADF);
    }
    SYS_RET(frame) = (u32)r;
}

static void sys_sig_call(u32 arg, u32 frame) {
    (void)arg;
    u32 op = SYS_ARG1(frame);
    u32 mask = SYS_ARG2(frame);
    if (current_task > 0 && current_task < task_cap) {
        if (op == 0) {
            tasks[current_task].sig_ignored |= mask;
            SYS_RET(frame) = 0;
        } else if (op == 1) {
            u32 p = tasks[current_task].sig_pending &
                    ~tasks[current_task].sig_ignored;
            tasks[current_task].sig_pending &= (u8)~p;
            SYS_RET(frame) = p;
        } else {
            SYS_RET(frame) = 0;
        }
    } else {
        SYS_RET(frame) = 0;
    }
}

static void sys_fdc_wait_call(u32 arg, u32 frame) {
    (void)arg;
    int ms = (int)SYS_ARG1(frame);
    if (ms < 0) ms = 0;
    if (ms > 5000) ms = 5000;
    __asm__ __volatile__("sti");
    int r = kernel_fdc_wait(ms);
    __asm__ __volatile__("cli");
    SYS_RET(frame) = (u32)r;
}

static void sys_fdc_lock_wait_call(u32 arg, u32 frame) {
    (void)arg;
    int ms = (int)SYS_ARG1(frame);
    if (ms < 0) ms = 0;
    if (ms > 5000) ms = 5000;
    __asm__ __volatile__("sti");
    int locked = kernel_fdc_lock();
    int waited = 0;
    if (locked) {
        waited = kernel_fdc_wait(ms);
        kernel_fdc_unlock();
    }
    __asm__ __volatile__("cli");
    SYS_RET(frame) = (u32)(locked ? waited : 0);
}

/* --------------------------------------------------------------------- */
/* SYS_THREAD (47): shared-address-space user threads, stage B           */
/* --------------------------------------------------------------------- */

/* Wire layout of struct minios_thread_req (sdk/include/minios.h). */
struct kernel_thread_req {
    u32 entry;
    u32 arg;
    u32 stack_top;
    u32 trampoline;
    u32 flags;
};

/* SYS_THREAD op 0.  Creates a new task slot that shares the caller's vmspace
 * (the same page directory/code/heap).  The new task gets its own guarded
 * kernel stack, its own (empty) fd page, its own FPU state and its own exit
 * status.  The caller provides its user stack.  On entry the runtime assembly
 * trampoline has EDX=entry, ECX=arg and ESP=stack_top (16-byte aligned). */
static int thread_create_syscall(u32 ureq) {
    struct kernel_thread_req req;
    int me = current_task;
    if (me <= 0 || me >= task_cap || !tasks[me].vm) {
        task_set_errno(K_EINVAL);
        return -1;
    }
    if (!copy_from_user(&req, ureq, sizeof(req))) {
        task_set_errno(K_EFAULT);
        return -1;
    }
    if (req.flags != 0u || req.entry == 0u || req.trampoline == 0u ||
        !user_ptr_ok(req.entry, 1u) || !user_ptr_ok(req.trampoline, 1u) ||
        (req.stack_top & 15u) != 0u ||
        req.stack_top < USER_BASE + 32u ||
        !user_ptr_writable(req.stack_top - 32u, 32u)) {
        task_set_errno(K_EINVAL);
        return -1;
    }
    struct vmspace *vm = tasks[me].vm;
    if (vm->refs >= 0xFFFFu) {
        task_set_errno(K_ENOMEM);
        return -1;
    }
    int slot = task_alloc_slot();
    if (slot < 0) {
        task_set_errno(K_ENOMEM);
        return -1;
    }
    /* From here on failure must abort the slot (task_abort_slot drops the
     * vm reference and the partially allocated kstack/fd page). */
    struct task *nt = &tasks[slot];
    nt->vm = vm;
    vm->refs++;
    nt->state = TASK_DONE;      /* not runnable until fully constructed */
    nt->reap_pending = 0;
    nt->frames_freed = 0;
    nt->freeing = 0;
    nt->joinable = 1;
    nt->join_taken = 0;
    nt->join_tid = 0;
    nt->stop_prev_state = 0;
    nt->pid = next_pid++;
    nt->parent_pid = 0;
    nt->waiting_pid = WAIT_NONE;
    nt->wait_status = 0;
    nt->sleep_until = 0;
    nt->wait_futex_addr = 0;
    nt->futex_wake_reason = 0;
    nt->exit_code = 0;
    nt->cpu_ticks = 0;
    nt->wait_pipe = 0;
    nt->wait_pipe_write = 0;
    nt->pipe_w_id = 0;
    nt->pipe_r_id = 0;
    nt->stdio_in_pipe = 0;
    nt->stdio_out_pipe = 0;
    for (int di = 0; di < NPIPES; di++) {
        nt->pipe_dup_r[di] = 0;
        nt->pipe_dup_w[di] = 0;
    }
    nt->bg = 0;
    nt->is_shell = 0;
    nt->esc_pos = 0;
    nt->esc_len = 0;
    nt->console_id = tasks[me].console_id;
    nt->kill_pending = 0;
    nt->sig_pending = 0;
    nt->sig_ignored = 0;
    nt->wait_kbd = 0;
    nt->wait_fdc = 0;
    nt->wait_canvas = 0;
    nt->wait_mutex = 0;
    nt->last_errno = 0;
    nt->canvas_handle = 0;
    nt->modal_depth = 0;
    fpu_task_default(nt->fpu);
    task_set_name(slot, tasks[me].name);
    if (!task_alloc_thread_res(slot, 2)) {
        task_abort_slot(slot);
        task_set_errno(K_ENOMEM);
        return -1;
    }
    /* The new thread starts in the runtime trampoline; task_first_entry does
     * popa then iretd: frame[0..7] are EDI,ESI,EBP,ESP,EBX,EDX,ECX,EAX. */
    u32 top = (u32)(nt->kstack + nt->kstack_pages * 4096u);
    u32 *frame = (u32 *)(top - 52u);
    for (int i = 0; i < 13; i++)
        frame[i] = 0;
    frame[5] = req.entry;       /* EDX after popa */
    frame[6] = req.arg;         /* ECX after popa */
    frame[8] = req.trampoline;  /* EIP */
    frame[9] = 0x1B;            /* CS: Ring 3 */
    frame[10] = 0x202;          /* EFLAGS: IF set, bit 1 fixed */
    frame[11] = req.stack_top;  /* user ESP, 16-byte aligned */
    frame[12] = 0x23;           /* SS: user data */
    task_init_kernel_context(slot, frame);
    nt->kstack_top = top;
    nt->state = TASK_READY;
    return (int)nt->pid;
}

/* SYS_THREAD op 2.  Returns 0 and stores the target's exit status, or -1 on
 * error.  join_taken is claimed before any sleeping cleanup; afterwards the
 * reaper may retire the target slot concurrently, so state is re-read. */
static int thread_join_syscall(u32 tid, u32 ustatus) {
    int me = current_task;
    if (me <= 0 || me >= task_cap || !tasks[me].vm || tid == 0u) {
        task_set_errno(K_EINVAL);
        return -1;
    }
    if (ustatus != 0u && !user_ptr_writable(ustatus, 4u)) {
        task_set_errno(K_EFAULT);
        return -1;
    }
    for (;;) {
        int t = find_pid(tid);
        if (t <= 0 || t == me || !tasks[t].joinable || tasks[t].join_taken ||
            tasks[t].vm != tasks[me].vm) {
            task_set_errno(K_EINVAL);
            return -1;
        }
        if (tasks[t].state == TASK_DONE) {
            /* Re-check the output pointer in the same non-preemptible section
             * as the claim: a sibling thread may have shrunk the heap while we
             * were blocked in sched_yield(). */
            if (ustatus != 0u && !user_ptr_writable(ustatus, 4u)) {
                task_set_errno(K_EFAULT);
                return -1;
            }
            tasks[t].join_taken = 1;
            u32 status = tasks[t].exit_code;
            if (ustatus != 0u)
                *(volatile u32 *)ustatus = status;
            /* Frames are now freed only by the task0 reaper (which is not
             * killable).  A joiner sleeping inside task_free_frames could be
             * killed by a leader exit and leave freeing=1 forever, so simply
             * yield until the reaper has freed/retired the target. */
            for (;;) {
                u32 flags = irq_save_flags();
                if (tasks[t].state != TASK_DONE || tasks[t].pid != tid) {
                    /* The reaper already retired the slot (a new task could
                     * own it now): never touch it again. */
                    irq_restore_flags(flags);
                    break;
                }
                if (!tasks[t].freeing && tasks[t].frames_freed &&
                    task_can_retire(t)) {
                    task_retire_slot(t);
                    irq_restore_flags(flags);
                    break;
                }
                irq_restore_flags(flags);
                thread_wait_yield();
            }
            return 0;
        }
        tasks[me].join_tid = tid;
        tasks[me].state = TASK_BLOCKED;
        sched_yield();
        tasks[me].join_tid = 0;
    }
}

static void sys_thread_call(u32 arg, u32 frame) {
    (void)arg;
    u32 op = SYS_ARG1(frame);
    u32 a2 = SYS_ARG2(frame);
    u32 a3 = SYS_ARG3(frame);
    int r = -1;
    if (op == 0u) {
        r = thread_create_syscall(a2);
    } else if (op == 1u) {
        /* EXIT(status): a worker ends only itself; a leader's task_exit
         * abandons the whole group (stage C). */
        task_exit(a2);
    } else if (op == 2u) {
        r = thread_join_syscall(a2, a3);
    } else if (op == 3u) {
        r = (current_task > 0 && current_task < task_cap)
                ? (int)tasks[current_task].pid : -1;
    } else {
        task_set_errno(K_EINVAL);
    }
    SYS_RET(frame) = (u32)r;
}

/* --------------------------------------------------------------------- */
/* SYS_FUTEX_WAIT (48) / SYS_FUTEX_WAKE (49)                             */
/* --------------------------------------------------------------------- */

static int futex_addr_ok(u32 uaddr) {
    return (uaddr & 3u) == 0u && uaddr >= USER_BASE && uaddr <= USER_END - 4u;
}

static int futex_wait_impl(u32 uaddr, u32 expected, u32 timeout_ms) {
    int me = current_task;
    if (me <= 0 || me >= task_cap || !tasks[me].vm) {
        task_set_errno(K_EINVAL);
        return -1;
    }
    if (!futex_addr_ok(uaddr)) {
        task_set_errno(K_EINVAL);
        return -1;
    }
    if (!user_ptr_ok(uaddr, 4u)) {
        task_set_errno(K_EFAULT);
        return -1;
    }
    u32 flags = irq_save_flags();
    if (*(volatile u32 *)uaddr != expected) {
        irq_restore_flags(flags);
        return 1;           /* MINIOS_FUTEX_AGAIN: did not sleep */
    }
    tasks[me].wait_futex_addr = uaddr;
    tasks[me].futex_wake_reason = 0;
    if (timeout_ms != 0u) {
        /* 32-bit arithmetic only: the kernel is freestanding and has no
         * libgcc/compiler-rt 64-bit division helpers. */
        u32 q = timeout_ms / 10u + (timeout_ms % 10u != 0u ? 1u : 0u);
        u32 deadline = ticks + q;
        if (deadline == 0u)
            deadline = 1u;   /* avoid the sleep_until==0 "no deadline" sentinel */
        tasks[me].sleep_until = deadline;
    } else {
        tasks[me].sleep_until = 0;
    }
    tasks[me].state = TASK_BLOCKED;
    /* int 0x80 is an interrupt gate, so the saved IF is 0 and this restore
     * cannot open a preemption window before sched_yield(). */
    irq_restore_flags(flags);
    sched_yield();
    /* task_tables_grow may have moved/released the old tasks array while we
     * slept: re-index, never keep a struct task pointer across the yield. */
    flags = irq_save_flags();
    me = current_task;
    int reason = (int)tasks[me].futex_wake_reason;
    tasks[me].futex_wake_reason = 0;
    tasks[me].wait_futex_addr = 0;
    tasks[me].sleep_until = 0;
    irq_restore_flags(flags);
    if (reason == 1)
        return 2;           /* timeout */
    if (reason == 2)
        return 3;           /* SIGINT interrupt */
    return 0;               /* woken (or a spurious non-SIGINT wakeup) */
}

static int futex_wake_impl(u32 uaddr, u32 count) {
    int me = current_task;
    if (me <= 0 || me >= task_cap || !tasks[me].vm) {
        task_set_errno(K_EINVAL);
        return -1;
    }
    if (!futex_addr_ok(uaddr)) {
        task_set_errno(K_EINVAL);
        return -1;
    }
    if (count == 0u)
        return 0;
    int n = 0;
    u32 flags = irq_save_flags();
    for (int t = 1; t < task_cap; t++) {
        if (tasks[t].state == TASK_BLOCKED &&
            tasks[t].vm == tasks[me].vm &&
            tasks[t].wait_futex_addr == uaddr) {
            tasks[t].wait_futex_addr = 0;
            tasks[t].futex_wake_reason = 0;
            tasks[t].sleep_until = 0;
            tasks[t].state = TASK_READY;
            n++;
            if (count != 0xFFFFFFFFu && (u32)n >= count)
                break;
        }
    }
    irq_restore_flags(flags);
    return n;
}

static void sys_futex_wait_call(u32 arg, u32 frame) {
    (void)arg;
    SYS_RET(frame) = (u32)futex_wait_impl(SYS_ARG1(frame), SYS_ARG2(frame),
                                          SYS_ARG3(frame));
}

static void sys_futex_wake_call(u32 arg, u32 frame) {
    (void)arg;
    SYS_RET(frame) = (u32)futex_wake_impl(SYS_ARG1(frame), SYS_ARG2(frame));
}

static void sys_proc_ctl(u32 arg, u32 frame) {
    (void)arg;
    u32 op = SYS_ARG1(frame);
    u32 a1 = SYS_ARG2(frame);
    int r = 0;
    if (op == 0) {
        r = task_kill_pid(a1) ? 1 : 0;
    } else if (op == 1) {
        r = task_stop_pid(a1) ? 1 : 0;
    } else if (op == 2) {
        r = task_bg_pid(a1);
    } else if (op == 3) {
        if (current_task > 0 && current_task < task_cap)
            r = tasks[current_task].vm
                    ? (int)tasks[current_task].vm->pid
                    : (int)tasks[current_task].pid;
    } else if (op == 4) {
        r = (current_task > 0 && current_task < task_cap)
                ? (int)tasks[current_task].console_id : 0;
    }
    SYS_RET(frame) = (u32)r;
}

static void fill_disk_info(int vol_idx, struct user_diskinfo *di);

static void sys_sys_ctl(u32 arg, u32 frame) {
    (void)arg;
    u32 op = SYS_ARG1(frame);
    u32 a1 = SYS_ARG2(frame);
    int r = 0;
    if (op == 0) {
        r = (int)MINIOS_ABI_VERSION;
    } else if (op == 1) {
        __asm__ __volatile__("sti");
        machine_reboot();
    } else if (op == 2) {
        __asm__ __volatile__("sti");
        machine_halt();
    } else if (op == 8) {
        machine_shutdown();
    } else if (op == 9) {
        extern int gui_get_desktop_theme(void);
        r = gui_get_desktop_theme();
    } else if (op == 10) {
        struct kernel_rtc rtc;
        memset(&rtc, 0, sizeof(rtc));
        kernel_rtc_read(&rtc);
        r = copy_to_user(a1, &rtc, sizeof(rtc)) ? 0 : -1;
    } else if (op == 11) {
        u32 cap = SYS_ARG3(frame);
        if (cap > KLOG_SIZE)
            cap = KLOG_SIZE;
        if (!user_ptr_writable(a1, cap)) {
            task_set_errno(K_EFAULT);
            r = -1;
        } else {
            u32 flags = irq_save_flags();
            u32 total = klog_head;
            u32 live = (total > KLOG_SIZE) ? KLOG_SIZE : total;
            u32 n = (live < cap) ? live : cap;
            u32 start = total - n;
            u8 *dst = (u8 *)a1;
            for (u32 i = 0; i < n; i++)
                dst[i] = (u8)klog_buf[(start + i) & KLOG_MASK];
            irq_restore_flags(flags);
            r = (int)n;
        }
    } else if (op == 12) {
        u64 us = kernel_uptime_us();
        if (copy_to_user(a1, &us, sizeof(us))) {
            r = 0;
        } else {
            task_set_errno(K_EFAULT);
            r = -1;
        }
    } else if (op == 13) {
        r = (int)clock_tsc_khz;
    } else if (op == 14) {
        u32 out = SYS_ARG3(frame);
        if (a1 >= (u32)FAT32_MAX_VOLS) {
            task_set_errno(K_EINVAL);
            r = -1;
        } else {
            struct user_diskinfo di;
            fill_disk_info((int)a1, &di);
            if (copy_to_user(out, &di, sizeof(di))) {
                r = 0;
            } else {
                task_set_errno(K_EFAULT);
                r = -1;
            }
        }
    } else if (op == 15) {
        r = task_get_errno();
    } else if (op == 3) {
        gui_theme((int)a1);
        r = 0;
    } else if (op == 4) {
        gui_open_syswin((int)a1);
        r = 0;
    } else if (op == 5) {
        r = gui_console_new();
    } else if (op == 6) {
        r = gui_console_size(current_console_id());
    } else if (op == 7) {
        char kcmd[256];
        if (copy_str_from_user(kcmd, sizeof(kcmd), a1)) {
            int cid = current_console_id();
            __asm__ __volatile__("sti");
            r = gui_kdiag(cid, kcmd);
            __asm__ __volatile__("cli");
        } else {
            r = -1;
        }
    } else {
        r = -1;
    }
    SYS_RET(frame) = (u32)r;
}

static void sys_spawn_ex(u32 arg, u32 frame) {
    (void)arg;
    u32 reqp = SYS_ARG1(frame);
    int pid = 0;
    struct minios_spawn_req req;
    if (copy_from_user(&req, reqp, sizeof(req))) {
        /* Every check on req.name's *contents* has to come after user_str_ok():
         * name_is_py() reads the string, so testing it first let a Ring-3
         * caller pass an unmapped name pointer straight into a kernel
         * dereference - a Ring-0 page fault. */
        int valid = req.name && (req.flags & ~1u) == 0 && req.argc <= 32 &&
                    user_str_ok((u32)req.name, 256) &&
                    (!name_is_py((const char *)req.name) || req.argc <= 30) &&
                    (req.argc == 0 ||
                     user_ptr_ok((u32)req.argv, req.argc * 4));
        for (u32 i = 0; valid && i < req.argc; i++) {
            if (!user_str_ok(((const u32 *)req.argv)[i], 256))
                valid = 0;
        }
        if (valid) {
            int child = -1;
            if (name_is_py((const char *)req.name)) {
                {
                    int big;
                    u32 sb = BIG_USER_STACK;
                    u32 st = BIG_USER_STACK + BIG_STACK_SIZE;
                    child = stage_and_create("MPY.BIN", &big, &sb, &st);
                    if (child >= 0) {
                        const char *av[34];
                        av[0] = "py";
                        av[1] = (const char *)req.name;
                        for (u32 i = 0; i < req.argc; i++)
                            av[2 + i] = (const char *)((const u32 *)req.argv)[i];
                        if (!build_args_on_stack(child, 2 + req.argc, av, sb, st)) {
                            task_abort_slot(child);
                            child = -1;
                        } else {
                            pid = (int)tasks[child].pid;
                        }
                    }
                }
            } else {
                pid = task_spawn_args((const char *)req.name,
                                      (u32)req.argv, req.argc);
                child = last_created_slot;
            }
            if (pid > 0 && child > 0 && child < task_cap) {
                int cur = (current_task > 0 && current_task < task_cap)
                              ? current_task : 0;
                tasks[child].parent_pid = tasks[cur].pid;
                tasks[child].bg = (req.flags & 1u) ? 1 : 0;
                if (req.console_id >= 0 &&
                    req.console_id < kbd_console_count)
                    tasks[child].console_id = (u8)req.console_id;
                else
                    tasks[child].console_id =
                        (tasks[cur].console_id < kbd_console_count)
                            ? tasks[cur].console_id : 0u;
                /* Give the child its own reference on the handed-over ends.
                 * A claim fails only when that end is already closed; in
                 * that case the redirection field is left unset instead of
                 * handing the child a reference that does not exist. */
                if (req.pipe_in >= 0 && req.pipe_in < NPIPES &&
                    pipes[req.pipe_in].used && pipe_may_use(req.pipe_in) &&
                    pipe_grant(child, req.pipe_in, 0))
                    tasks[child].stdio_in_pipe = (u8)(req.pipe_in + 1);
                if (req.pipe_out >= 0 && req.pipe_out < NPIPES &&
                    pipes[req.pipe_out].used && pipe_may_use(req.pipe_out) &&
                    pipe_grant(child, req.pipe_out, 1))
                    tasks[child].stdio_out_pipe = (u8)(req.pipe_out + 1);
            }
        }
    }
    SYS_RET(frame) = (u32)pid;
}

static void sys_rename_call(u32 arg, u32 frame) {
    (void)arg;
    u32 oldp = SYS_ARG1(frame);
    u32 newp = SYS_ARG2(frame);
    int r = -1;
    if (user_str_ok(oldp, 256) && user_str_ok(newp, 256))
        r = fd_rename((const char *)oldp, (const char *)newp);
    SYS_RET(frame) = (u32)r;
}

static void sys_mkdir_call(u32 arg, u32 frame) {
    (void)arg;
    char kpath[256];
    int r = -1;
    if (!copy_str_from_user(kpath, sizeof(kpath), SYS_ARG1(frame))) {
        task_set_errno(K_EFAULT);
    } else {
        int mi = vfs_resolve_mount_index(kpath);
        if (mi < 0) {
            task_set_errno(K_ENODEV);
            r = -1;
        } else {
            const struct vfs_mount *mnt = &vfs_mounts[mi];
            r = mnt->ops->mkdir(mnt->vol_idx, kpath);
        }
    }
    SYS_RET(frame) = (u32)r;
}

static void sys_rmdir_call(u32 arg, u32 frame) {
    (void)arg;
    char kpath[256];
    int r = -1;
    if (!copy_str_from_user(kpath, sizeof(kpath), SYS_ARG1(frame))) {
        task_set_errno(K_EFAULT);
    } else {
        int mi = vfs_resolve_mount_index(kpath);
        if (mi < 0) {
            task_set_errno(K_ENODEV);
            r = -1;
        } else {
            const struct vfs_mount *mnt = &vfs_mounts[mi];
            r = mnt->ops->rmdir(mnt->vol_idx, kpath);
        }
    }
    SYS_RET(frame) = (u32)r;
}

static void sys_readdir_path(u32 arg, u32 frame) {
    (void)arg;
    u32 p = SYS_ARG1(frame);
    u32 index = SYS_ARG2(frame);
    u32 out = SYS_ARG3(frame);
    int r = 0;
    if ((p == 0 || user_str_ok(p, 256)) &&
        user_ptr_writable(out, sizeof(struct user_dirent))) {
        char kpath[256];
        if (p == 0)
            kpath[0] = 0;
        else
            copy_cstr((const char *)p, kpath, sizeof(kpath));
        struct user_dirent de;
        memset(&de, 0, sizeof(de));
        int mi = vfs_resolve_mount_index(kpath);
        if (mi < 0) {
            task_set_errno(K_ENODEV);
            r = -1;
        } else {
            const struct vfs_mount *mnt = &vfs_mounts[mi];
            r = mnt->ops->readdir(mnt->vol_idx, kpath, index, &de);
            if (r > 0 && !copy_to_user(out, &de, sizeof(de)))
                r = 0;
        }
    }
    SYS_RET(frame) = (u32)r;
}

static void fill_disk_info(int vol_idx, struct user_diskinfo *di) {
    memset(di, 0, sizeof(*di));
    if (vol_idx < 0 || vol_idx >= FAT32_MAX_VOLS)
        return;
    int bi_idx = fat32_vol_blk_index(vol_idx);
    if (bi_idx < 0 && vol_idx == 0 && blk_device_count() > 0)
        bi_idx = 0;
    if (bi_idx >= 0) {
        struct blk_info bi;
        blk_dev_get_info(bi_idx, &bi);
        di->present = bi.present;
        di->total_sectors = bi.sectors;
        copy_cstr(bi.model, di->model, sizeof(di->model));
    }
    if (fat32_vol_mounted(vol_idx)) {
        di->mounted = 1u;
        struct fat32_statfs fs;
        __asm__ __volatile__("sti");
        int locked = kernel_ata_lock();
        if (locked && fat32_statfs_vol(vol_idx, &fs) == 0) {
            di->total_kb = fs.total_kb;
            di->free_kb = fs.free_kb;
            di->cluster_bytes = fs.cluster_bytes;
            copy_cstr(fs.label, di->label, sizeof(di->label));
        }
        if (locked)
            kernel_ata_unlock();
        __asm__ __volatile__("cli");
    }
}

static void sys_disk_info(u32 arg, u32 frame) {
    (void)arg;
    u32 out = SYS_ARG1(frame);
    struct user_diskinfo di;
    fill_disk_info(0, &di);
    SYS_RET(frame) = copy_to_user(out, &di, sizeof(di)) ? 0u : 0xFFFFFFFFu;
}

static void sys_net(u32 arg, u32 frame) {
    (void)arg;
    u32 op = SYS_ARG1(frame);
    if (op == 0) {
        u32 out = SYS_ARG2(frame);
        struct net_info ni;
        struct user_netinfo ui;
        net_get_info(&ni);
        ui.present = ni.present;
        ui.link_up = ni.link_up;
        ui.ip = ni.ip;
        ui.gateway = ni.gateway;
        ui.netmask = ni.netmask;
        ui.tx_pkts = ni.tx_pkts;
        ui.rx_pkts = ni.rx_pkts;
        for (u32 i = 0; i < 6; i++)
            ui.mac[i] = ni.mac[i];
        ui.pad[0] = 0;
        ui.pad[1] = 0;
        ui.reserved = 0u;
        SYS_RET(frame) = copy_to_user(out, &ui, sizeof(ui)) ? 0u : 0xFFFFFFFFu;
    } else if (op == 1) {
        u32 dst_ip = SYS_ARG2(frame);
        u32 timeout_ms = SYS_ARG3(frame);
        unsigned int rtt = 0;
        int ok;
        if (timeout_ms == 0u)
            timeout_ms = 2000u;
        if (timeout_ms > 10000u)
            timeout_ms = 10000u;
        if (!kernel_net_lock()) {
            SYS_RET(frame) = 0xFFFFFFFFu;
        } else {
            __asm__ __volatile__("sti");
            ok = net_ping(dst_ip, timeout_ms, &rtt);
            __asm__ __volatile__("cli");
            kernel_net_unlock();
            SYS_RET(frame) = ok ? rtt : 0xFFFFFFFFu;
        }
    } else if (op == 2) {
        u32 cfg[3];
        if (!copy_from_user(cfg, SYS_ARG2(frame), sizeof(cfg))) {
            task_set_errno(K_EFAULT);
            SYS_RET(frame) = 0xFFFFFFFFu;
        } else if (!kernel_net_lock()) {
            task_set_errno(K_EBUSY);
            SYS_RET(frame) = 0xFFFFFFFFu;
        } else {
            int r = net_set_cfg(cfg[0], cfg[1], cfg[2]);
            kernel_net_unlock();
            SYS_RET(frame) = (r == 0) ? 0u : 0xFFFFFFFFu;
        }
    } else if (op == 3) {
        struct user_udp_req req;
        if (copy_from_user(&req, SYS_ARG2(frame), sizeof(req)) &&
            req.tx_len <= 1400u &&
            (!req.tx_len || user_ptr_ok(req.tx_ptr, req.tx_len)) &&
            (!req.rx_cap || user_ptr_writable(req.rx_ptr, req.rx_cap))) {
            u32 tmo = req.timeout_ms;
            if (tmo == 0u)
                tmo = 2000u;
            if (tmo > 10000u)
                tmo = 10000u;
            if (!kernel_net_lock()) {
                task_set_errno(K_EBUSY);
                SYS_RET(frame) = 0xFFFFFFFFu;
            } else if (req.tx_len && !copy_from_user(k_net_tx, req.tx_ptr, req.tx_len)) {
                /* A failed copy must not fall through: net_udp_exchange would
                 * transmit whatever the previous caller left in k_net_tx. */
                kernel_net_unlock();
                task_set_errno(K_EFAULT);
                SYS_RET(frame) = 0xFFFFFFFFu;
            } else {
                __asm__ __volatile__("sti");
                int n = net_udp_exchange(req.dst_ip, req.src_port, req.dst_port,
                                         k_net_tx, req.tx_len,
                                         k_net_rx, sizeof(k_net_rx),
                                         tmo);
                __asm__ __volatile__("cli");
                if (n < 0) {
                    SYS_RET(frame) = 0xFFFFFFFFu;
                } else {
                    u32 m = (u32)n;
                    if (m > req.rx_cap)
                        m = req.rx_cap;
                    SYS_RET(frame) = copy_to_user(req.rx_ptr, k_net_rx, m)
                                         ? m : 0xFFFFFFFFu;
                }
                kernel_net_unlock();
            }
        } else {
            SYS_RET(frame) = 0xFFFFFFFFu;
        }
    } else if (op == 4) {
        struct user_dns_req req;
        u32 uptr = SYS_ARG2(frame);
        if (copy_from_user(&req, uptr, sizeof(req)) &&
            user_ptr_writable(uptr, sizeof(req))) {
            req.host[sizeof(req.host) - 1] = 0;
            u32 tmo = req.timeout_ms ? req.timeout_ms : 3000u;
            if (tmo > 10000u) tmo = 10000u;
            if (!kernel_net_lock()) {
                task_set_errno(K_EBUSY);
                SYS_RET(frame) = 0xFFFFFFFFu;
            } else {
                unsigned int resolved = 0u;
                __asm__ __volatile__("sti");
                int r = net_dns_resolve(req.host, req.dns_ip, req.dns_port, tmo, &resolved);
                __asm__ __volatile__("cli");
                kernel_net_unlock();
                if (r == 0) {
                    req.out_ip = resolved;
                    SYS_RET(frame) = copy_to_user(uptr, &req, sizeof(req)) ? 0u : 0xFFFFFFFFu;
                } else {
                    SYS_RET(frame) = 0xFFFFFFFFu;
                }
            }
        } else {
            task_set_errno(K_EFAULT);
            SYS_RET(frame) = 0xFFFFFFFFu;
        }
    } else if (op == 5) {
        struct user_tcp_req req;
        if (copy_from_user(&req, SYS_ARG2(frame), sizeof(req))) {
            u32 tmo = req.timeout_ms ? req.timeout_ms : 4000u;
            if (tmo > 15000u) tmo = 15000u;
            if (!kernel_net_lock()) {
                task_set_errno(K_EBUSY);
                SYS_RET(frame) = 0xFFFFFFFFu;
            } else {
                __asm__ __volatile__("sti");
                int h = net_tcp_connect(req.dst_ip, req.dst_port, tmo);
                __asm__ __volatile__("cli");
                if (h >= 0 && current_task >= 0 && current_task < task_cap)
                    net_tcp_set_owner(h, tasks[current_task].pid);
                kernel_net_unlock();
                SYS_RET(frame) = (h >= 0) ? (u32)h : 0xFFFFFFFFu;
            }
        } else {
            task_set_errno(K_EFAULT);
            SYS_RET(frame) = 0xFFFFFFFFu;
        }
    } else if (op == 6) {
        struct user_tcp_req req;
        int copied = copy_from_user(&req, SYS_ARG2(frame), sizeof(req));
        int acode = !copied ? K_EFAULT
                            : (req.len > 1400u ? K_EINVAL : K_EFAULT);
        if (copied &&
            req.len <= 1400u &&
            (!req.len || user_ptr_ok(req.buf_ptr, req.len))) {
            u32 tmo = req.timeout_ms ? req.timeout_ms : 4000u;
            if (tmo > 15000u) tmo = 15000u;
            if (!kernel_net_lock()) {
                task_set_errno(K_EBUSY);
                SYS_RET(frame) = 0xFFFFFFFFu;
            } else {
                u32 pid = (current_task >= 0 && current_task < task_cap) ? tasks[current_task].pid : 0u;
                if (!net_tcp_is_owner((int)req.handle, pid)) {
                    kernel_net_unlock();
                    task_set_errno(K_EBADF);
                    SYS_RET(frame) = 0xFFFFFFFFu;
                } else {
                    if (req.len)
                        (void)copy_from_user(k_net_tx, req.buf_ptr, req.len);
                    __asm__ __volatile__("sti");
                    int n = net_tcp_send((int)req.handle, k_net_tx, req.len, tmo);
                    __asm__ __volatile__("cli");
                    kernel_net_unlock();
                    SYS_RET(frame) = (n >= 0) ? (u32)n : 0xFFFFFFFFu;
                }
            }
        } else {
            task_set_errno(acode);
            SYS_RET(frame) = 0xFFFFFFFFu;
        }
    } else if (op == 7) {
        struct user_tcp_req req;
        int copied = copy_from_user(&req, SYS_ARG2(frame), sizeof(req));
        int acode = !copied ? K_EFAULT
                            : ((req.len == 0u || req.len > 1400u) ? K_EINVAL : K_EFAULT);
        if (copied &&
            req.len > 0u && req.len <= 1400u &&
            user_ptr_writable(req.buf_ptr, req.len)) {
            u32 tmo = req.timeout_ms ? req.timeout_ms : 4000u;
            if (tmo > 15000u) tmo = 15000u;
            if (!kernel_net_lock()) {
                task_set_errno(K_EBUSY);
                SYS_RET(frame) = 0xFFFFFFFFu;
            } else {
                u32 pid = (current_task >= 0 && current_task < task_cap) ? tasks[current_task].pid : 0u;
                if (!net_tcp_is_owner((int)req.handle, pid)) {
                    kernel_net_unlock();
                    task_set_errno(K_EBADF);
                    SYS_RET(frame) = 0xFFFFFFFFu;
                } else {
                    __asm__ __volatile__("sti");
                    int n = net_tcp_recv((int)req.handle, k_net_rx, req.len, tmo);
                    __asm__ __volatile__("cli");
                    if (n < 0) {
                        SYS_RET(frame) = 0xFFFFFFFFu;
                    } else if (n == 0) {
                        SYS_RET(frame) = 0u;
                    } else {
                        SYS_RET(frame) = copy_to_user(req.buf_ptr, k_net_rx, (u32)n)
                                             ? (u32)n : 0xFFFFFFFFu;
                    }
                    kernel_net_unlock();
                }
            }
        } else {
            task_set_errno(acode);
            SYS_RET(frame) = 0xFFFFFFFFu;
        }
    } else if (op == 8) {
        u32 handle = SYS_ARG2(frame);
        if (!kernel_net_lock()) {
            SYS_RET(frame) = 0xFFFFFFFFu;
        } else {
            u32 pid = (current_task >= 0 && current_task < task_cap) ? tasks[current_task].pid : 0u;
            if (!net_tcp_is_owner((int)handle, pid)) {
                kernel_net_unlock();
                task_set_errno(K_EBADF);
                SYS_RET(frame) = 0xFFFFFFFFu;
            } else {
                __asm__ __volatile__("sti");
                int r = net_tcp_close((int)handle);
                __asm__ __volatile__("cli");
                kernel_net_unlock();
                SYS_RET(frame) = (r == 0) ? 0u : 0xFFFFFFFFu;
            }
        }
    } else {
        SYS_RET(frame) = 0xFFFFFFFFu;
    }
}

static const syscall_fn_t k_syscalls[50] = {
    0,                      /*  0: unused */
    sys_print,              /*  1: print C string */
    sys_exit_now,           /*  2: exit(0) */
    sys_yield_now,          /*  3: yield */
    sys_write_console,      /*  4: write buffer */
    sys_getchar,            /*  5: blocking getchar */
    sys_ticks_ms,           /*  6: uptime ms */
    sys_load_file,          /*  7: load file raw */
    sys_spawn_user,         /*  8: spawn */
    sys_wait,               /*  9: wait */
    sys_sleep,              /* 10: sleep ms */
    sys_exit_code,          /* 11: exit(code) */
    sys_fd_open,            /* 12: open RO */
    sys_fd_read,            /* 13: read */
    sys_fd_close,           /* 14: close */
    sys_fd_seek,            /* 15: seek */
    sys_fd_open_ex,         /* 16: open flags */
    sys_fd_write,           /* 17: write */
    sys_fd_unlink,          /* 18: unlink */
    sys_spawn_args,         /* 19: spawn args */
    sys_brk_call,           /* 20: brk */
    sys_stat_call,          /* 21: stat */
    sys_readdir_call,       /* 22: readdir */
    sys_sync_call,          /* 23: sync */
    sys_sysinfo_call,       /* 24: sysinfo */
    sys_canvas,             /* 25: canvas ctl */
    sys_canvas_cmd,         /* 26: canvas draw */
    sys_canvas_event,       /* 27: canvas event */
    sys_hw_io,              /* 28: beep / serial */
    sys_poll_ctrl_c,        /* 29: poll ctrl-c */
    sys_req_py,             /* 30: request py */
    sys_poll_key,           /* 31: non-blocking key */
    sys_task_list,          /* 32: task snapshot */
    sys_pipe_call,          /* 33: pipe ctl */
    sys_sig_call,           /* 34: signal ctl */
    sys_fdc_wait_call,      /* 35: fdc wait */
    sys_fdc_lock_wait_call, /* 36: fdc lock+wait */
    sys_proc_ctl,           /* 37: proc ctl */
    sys_sys_ctl,            /* 38: sys ctl */
    sys_spawn_ex,           /* 39: spawn ex */
    sys_rename_call,        /* 40: rename */
    sys_mkdir_call,         /* 41: mkdir */
    sys_rmdir_call,         /* 42: rmdir */
    sys_readdir_path,       /* 43: readdir path */
    sys_disk_info,          /* 44: disk info */
    sys_net,                /* 45: net ctl */
    sys_win_ctl,            /* 46: v2.1 multi-window ctl */
    sys_thread_call,        /* 47: shared-address-space user threads */
    sys_futex_wait_call,    /* 48: futex wait */
    sys_futex_wake_call     /* 49: futex wake */
};

void syscall_handler(u32 number, u32 arg, u32 cs, u32 frame) {
    static u8 cpl_reported;
    if (!cpl_reported) {
        cpl_reported = 1;
        if ((cs & 3) == 3)
            serial_puts("[kernel] syscall from CPL=3 (CS=0x1B)\r\n");
        else
            gui_sys_print("[kernel] syscall from non-user CS!\n");
    }
    if (!(number == 38u && arg == 15u))
        task_set_errno(0);
    if (number < 50u && k_syscalls[number]) {
        k_syscalls[number](arg, frame);
    } else {
        task_set_errno(K_ENOSYS);
        SYS_RET(frame) = 0xFFFFFFFFu;
        gui_sys_print("[ring3] unknown syscall.\n");
    }
    {
        extern int gui_lock_depth_now(void);
        extern u32 gui_contract_error_count(void);
        extern u32 gui_contract_last_code(void);
        static u8 contract_reported;
        if (!contract_reported &&
            (gui_lock_depth_now() != 0 || gui_contract_error_count() != 0u)) {
            contract_reported = 1;
            u32 code = gui_contract_last_code();
            if (code == 1)
                serial_puts("[gui] contract: active canvas mismatch\r\n");
            else if (code == 3)
                serial_puts("[gui] contract: canvas refs\r\n");
            else if (code == 4)
                serial_puts("[gui] contract: reap outside task0\r\n");
            else if (code == 6)
                serial_puts("[gui] contract: canvas table cursor\r\n");
            else if (code == 8 || code == 9)
                serial_puts("[gui] contract: gui_lock depth\r\n");
            else
                serial_puts("[gui] contract violation (lock depth/leak)\r\n");
        }
    }
}

void disk_test(void) {
    u8 sector[512];
    if (!fdc_read_sector(0, sector)) {
        gui_sys_print("[fdc] read failed.\n");
        return;
    }
    if (sector[510] == 0x55 && sector[511] == 0xAA)
        gui_sys_print("[fdc] boot sector OK.\n");
    else
        gui_sys_print("[fdc] bad boot signature.\n");
}

void enter_ring3_demo(void) {
    __asm__ __volatile__("cli");
    gdt_install();
    idt_set_flags(0x80, (u32)syscall_stub, 0xEE);   /* DPL3 interrupt gate */
    paging_install();
    runtime_busy = 1;
    run_user(0x400000, 0x402000);
    runtime_busy = 0;
}

/* -----------------------------------------------------------------------------
 * CPU
 * ----------------------------------------------------------------------------- */
static void cpu_vendor(void) {
    u32 a, b, c, d;
    __asm__ __volatile__("cpuid"
                         : "=a"(a), "=b"(b), "=c"(c), "=d"(d)
                         : "a"(0));
    (void)a;
    u32 regs[3] = { b, d, c };
    for (int i = 0; i < 3; i++) {
        cpu[i * 4 + 0] = (char)(regs[i] & 0xFF);
        cpu[i * 4 + 1] = (char)((regs[i] >> 8) & 0xFF);
        cpu[i * 4 + 2] = (char)((regs[i] >> 16) & 0xFF);
        cpu[i * 4 + 3] = (char)((regs[i] >> 24) & 0xFF);
    }
    cpu[12] = 0;
}

/* -----------------------------------------------------------------------------
 * Entry
 * ----------------------------------------------------------------------------- */
void bsod_entry(void);

static void kernel_protections_on(void) {
    boot_pt0[0][0] = 0;
    sched_safe_pt[0][0] = 0;
    task_kernel_pt[0][0] = 0;
    set_cr3((u32)sched_safe_pdpt);
    u32 cr0;
    __asm__ __volatile__("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x00010000u;
    __asm__ __volatile__("mov %0, %%cr0" : : "r"(cr0) : "memory");
}

static void df_tss_init(void) {
    u8 *p = (u8 *)&df_tss;
    for (unsigned i = 0; i < sizeof(df_tss); i++)
        p[i] = 0;
    df_tss.cr3 = (u32)sched_safe_pdpt;
    df_tss.eip = (u32)bsod_entry;
    df_tss.eflags = 0x2;
    df_tss.esp = (u32)df_stack + sizeof(df_stack);
    df_tss.esp0 = df_tss.esp;
    df_tss.ss0 = 0x10;
    df_tss.cs = 0x08;
    df_tss.ss = 0x10;
    df_tss.ds = 0x10;
    df_tss.es = 0x10;
    df_tss.fs = 0x10;
    df_tss.gs = 0x10;
    df_tss.iomap_base = (u16)sizeof(df_tss);
}

void kmain(void) {
    gdt_install();
    cpu_vendor();
    serial_init();
    task_system_init();
    kernel_kbd_resize(4);
    vbe_init();
    gui_alloc_fb();
    gui_init();
    df_tss_init();
    interrupts_setup();
    clock_init();
    idt_set_flags(0x80, (u32)syscall_stub, 0xEE);
    mouse_init();

    interrupts_on();
    sched_init_task0();
    kernel_protections_on();
    savefs_restore();
    (void)xhci_init();
    if (e1000_init())
        net_init();
    if (sb16_init()) {
        struct audio_info ai;
        sb16_get_info(&ai);
        serial_puts("[sb16] DSP v");
        serial_u32(ai.dsp_major);
        serial_putc('.');
        serial_u32(ai.dsp_minor);
        serial_puts(" irq=5 dma=5/1\r\n");
    }
    if (blk_init()) {
        int nblk = blk_device_count();
        int vol = 0;
        for (int bi = 0; bi < nblk && vol < FAT32_MAX_VOLS; bi++) {
            if (fat32_mount_at(vol, bi)) {
                struct blk_info binfo;
                blk_dev_get_info(bi, &binfo);
                serial_puts("[blk] mounted ");
                serial_putc((char)('D' + vol));
                serial_puts(": (");
                serial_puts(binfo.backend);
                serial_puts(")\r\n");
                vol++;
            }
        }
        if (nblk > 0)
            (void)blk_select(0);
    }
    gui_shell_boot(ctrl_seen || ctrl_down);
    int autoexec_app_done = 0;
    if (!(ctrl_seen || ctrl_down)) {
        char app_path[96];
        if (ramfile_read_line("AUTOEXEC.APP", app_path, sizeof(app_path))) {
            autoexec_app_done = kernel_spawn_bg_app(app_path) > 0;
            serial_puts(autoexec_app_done ? "[boot] AUTOEXEC.APP started\r\n"
                                          : "[boot] AUTOEXEC.APP failed\r\n");
        }
    }
    int autoexec_pending = !autoexec_app_done &&
                           ramfile_find("AUTOEXEC.PY") >= 0;
    u32 autoexec_at = ticks + 300;
    gui_redraw();

    u32 last_blink = ticks / 50;

    for (;;) {
        int event = 0;
        task_reap_done();
        gui_reap_canvases();
        flush_console_prompts();
        gui_shell_poll();
        kernel_keyboard_led_poll();
        if (kernel_net_trylock()) {
            net_poll_once(16u);
            kernel_net_unlock();
        }
        if (autoexec_pending && (int)(ticks - autoexec_at) >= 0) {
            autoexec_pending = 0;
            if (ctrl_seen || ctrl_down)
                gui_sys_print("[boot] AUTOEXEC.PY skipped (Safe Mode)\n");
            else
                gui_request_py("AUTOEXEC.PY");
        }
        gui_run_pending_py();

        u8 special;
        while (gui_special_pop(&special)) {
            gui_special(special);
            event = 1;
        }

        for (;;) {
            u32 kf = irq_save_flags();
            if (kill_fg_tail == kill_fg_head) {
                irq_restore_flags(kf);
                break;
            }
            u8 kcid = kill_fg_q[kill_fg_tail];
            kill_fg_tail = (u8)((kill_fg_tail + 1u) & 7u);
            irq_restore_flags(kf);
            if (console_kill_fg_child((int)kcid))
                event = 1;
        }

        int cid = gui_focused_console();
        if (cid < 0 || cid >= kbd_console_count)
            cid = 0;
        if (gui_runtime_keyboard_wanted() || !console_has_live_task(cid)) {
            while (kbd_tail[cid] != kbd_head[cid]) {
                u16 kev = kbd_buf[cid][kbd_tail[cid]];
                kbd_tail[cid] = (u16)((kbd_tail[cid] + 1u) & KBD_BUF_MASK);
                gui_key_ex2(KBD_EV_KEY(kev), KBD_EV_MODS(kev),
                            !KBD_EV_IS_UP(kev));
                event = 1;
            }
        }

        int mx, my, mdx, mdy, mb;
        while (mouse_q_pop(&mx, &my, &mdx, &mdy, &mb)) {
            gui_mouse_event_ex(mx, my, mdx, mdy, mb);
            event = 1;
        }
        int mdz = mouse_wheel_pop();
        if (mdz) {
            gui_mouse_wheel(mdz);
            event = 1;
        }

        u32 blink = ticks / 50;
        int periodic = blink != last_blink;
        if (periodic)
            last_blink = blink;
        if (event || periodic || gui_dirty_pending())
            gui_redraw();
        if (next_ready() >= 0)
            sched_yield();

        if ((mouse_qtail == mouse_qhead) && (mouse_wheel_accum == 0) &&
            (gui_special_tail == gui_special_head) &&
            (kill_fg_tail == kill_fg_head) &&
            !gui_dirty_pending() && next_ready() < 0)
            __asm__ __volatile__("hlt");
    }
}



























