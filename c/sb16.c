/* MiniOS 2.0 Sound Blaster 16 (ISA 0x220, IRQ 5, DMA 5/1) PCM driver (MIT). */
#include "sb16.h"

extern void kernel_udelay(unsigned int us);

#define SB_BASE      0x220u
#define SB_MIXER_REG (SB_BASE + 0x04u)
#define SB_MIXER_VAL (SB_BASE + 0x05u)
#define SB_RESET     (SB_BASE + 0x06u)
#define SB_READ      (SB_BASE + 0x0Au)
#define SB_WRITE     (SB_BASE + 0x0Cu)
#define SB_STATUS    (SB_BASE + 0x0Eu)
#define SB_ACK16     (SB_BASE + 0x0Fu)

#define SB_DMA_SIZE  8192u
#define SB_HALF_SIZE 4096u
#define SB_RING_CAP  32768u

/* 8 KiB DMA buffer aligned to 8 KiB -> guaranteed never to cross a 64 KiB boundary. */
static unsigned char sb16_dma_buf[SB_DMA_SIZE] __attribute__((aligned(8192)));
static unsigned char sb16_ring[SB_RING_CAP];

static unsigned int sb16_present = 0u;
static unsigned int sb16_dsp_maj = 0u;
static unsigned int sb16_dsp_min = 0u;
static unsigned int sb16_playing = 0u;
static unsigned int sb16_paused  = 0u;
static unsigned int sb16_rate    = 22050u;
static unsigned int sb16_bits    = 16u;
static unsigned int sb16_ch      = 1u;
static unsigned int sb16_vol     = 220u;
static unsigned int sb16_muted   = 0u;
static unsigned int sb16_ring_r  = 0u;
static unsigned int sb16_ring_w  = 0u;
static unsigned int sb16_ring_n  = 0u;
static unsigned int sb16_half    = 0u;
static unsigned int sb16_silent  = 0u;
static volatile unsigned int sb16_irqs = 0u;
static unsigned int sb16_owner_pid = 0u;

static inline void outb_io(unsigned short port, unsigned char val) {
    __asm__ __volatile__("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline unsigned char inb_io(unsigned short port) {
    unsigned char v;
    __asm__ __volatile__("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline unsigned int irq_save(void) {
    unsigned int fl;
    __asm__ __volatile__("pushfl; popl %0; cli" : "=r"(fl) : : "memory");
    return fl;
}

static inline void irq_restore(unsigned int fl) {
    __asm__ __volatile__("pushl %0; popfl" : : "r"(fl) : "memory");
}

static int sb_write_dsp(unsigned char v) {
    for (unsigned int i = 0u; i < 100000u; i++) {
        if ((inb_io(SB_WRITE) & 0x80u) == 0u) {
            outb_io(SB_WRITE, v);
            return 1;
        }
    }
    return 0;
}

static int sb_read_dsp(unsigned char *out) {
    for (unsigned int i = 0u; i < 100000u; i++) {
        if (inb_io(SB_STATUS) & 0x80u) {
            *out = inb_io(SB_READ);
            return 1;
        }
    }
    return 0;
}

static void sb_mixer_write(unsigned char reg, unsigned char val) {
    outb_io(SB_MIXER_REG, reg);
    outb_io(SB_MIXER_VAL, val);
}

#define SB_MIXER_ADDR SB_MIXER_REG
#define SB_MIXER_DATA SB_MIXER_VAL

static unsigned char sb_mixer_read(unsigned char reg) {
    outb_io(SB_MIXER_ADDR, reg);
    return inb_io(SB_MIXER_DATA);
}

static void sb_apply_volume(unsigned int vol) {
    unsigned char v4 = (unsigned char)((vol >> 4) & 0x0Fu);
    unsigned char lr = (unsigned char)((v4 << 4) | v4);
    sb_mixer_write(0x22u, lr); /* Master volume */
    sb_mixer_write(0x04u, lr); /* Voice / PCM volume */
}

static unsigned int sb_fill_half(unsigned int half_idx) {
    unsigned char *dst = sb16_dma_buf + (half_idx ? SB_HALF_SIZE : 0u);
    unsigned char sil = (sb16_bits == 16u) ? 0x00u : 0x80u;
    unsigned int copied = 0u;
    unsigned int frame = (sb16_bits / 8u) * sb16_ch;
    if (frame == 0u) frame = 1u;
    unsigned int max_copy = (sb16_ring_n / frame) * frame;
    unsigned int half_aligned = (SB_HALF_SIZE / frame) * frame;
    if (max_copy > half_aligned) max_copy = half_aligned;

    while (copied < max_copy) {
        dst[copied++] = sb16_ring[sb16_ring_r];
        sb16_ring_r = (sb16_ring_r + 1u) % SB_RING_CAP;
        sb16_ring_n--;
    }
    for (unsigned int i = copied; i < SB_HALF_SIZE; i++) {
        dst[i] = sil;
    }
    return copied;
}

static int sb_program_dma_and_start(void) {
    unsigned int phys = (unsigned int)(unsigned long)sb16_dma_buf;

    if (sb16_bits == 16u) {
        /* ISA DMA channel 5 (16-bit, Auto-Init, memory->device) */
        unsigned int word_addr = (phys >> 1) & 0xFFFFu;
        unsigned int word_cnt  = (SB_DMA_SIZE / 2u) - 1u;
        outb_io(0xD4u, 0x05u); /* mask ch5 */
        outb_io(0xD8u, 0x00u); /* clear flip-flop */
        outb_io(0xD6u, 0x59u); /* auto-init, single, read, ch5 (1) */
        outb_io(0x8Bu, (unsigned char)((phys >> 16) & 0xFEu));
        outb_io(0xC4u, (unsigned char)(word_addr & 0xFFu));
        outb_io(0xC4u, (unsigned char)((word_addr >> 8) & 0xFFu));
        outb_io(0xC6u, (unsigned char)(word_cnt & 0xFFu));
        outb_io(0xC6u, (unsigned char)((word_cnt >> 8) & 0xFFu));
        outb_io(0xD4u, 0x01u); /* unmask ch5 */

        if (!sb_write_dsp(0x41u) ||
            !sb_write_dsp((unsigned char)((sb16_rate >> 8) & 0xFFu)) ||
            !sb_write_dsp((unsigned char)(sb16_rate & 0xFFu))) {
            outb_io(0xD4u, 0x05u);
            outb_io(0x0Au, 0x05u);
            sb16_playing = 0u;
            return 0;
        }

        /* SB16 DSP 0xB6 length is the number of 16-bit DMA transfers per IRQ
         * minus 1 (individual channel samples, NOT stereo frames).  For a 4 KiB
         * half-buffer that is always SB_HALF_SIZE/2 - 1 (2047) in both mono and
         * stereo so IRQ 5 fires strictly once per 4 KiB half. */
        unsigned int half_samples = (SB_HALF_SIZE / 2u) - 1u;
        unsigned char mode = (sb16_ch == 2u) ? 0x30u : 0x10u; /* signed stereo/mono */
        if (!sb_write_dsp(0xB6u) || /* 16-bit Auto-Init FIFO output */
            !sb_write_dsp(mode) ||
            !sb_write_dsp((unsigned char)(half_samples & 0xFFu)) ||
            !sb_write_dsp((unsigned char)((half_samples >> 8) & 0xFFu))) {
            outb_io(0xD4u, 0x05u);
            outb_io(0x0Au, 0x05u);
            sb16_playing = 0u;
            return 0;
        }
    } else {
        /* ISA DMA channel 1 (8-bit, Auto-Init, memory->device) */
        unsigned int byte_cnt = SB_DMA_SIZE - 1u;
        outb_io(0x0Au, 0x05u); /* mask ch1 */
        outb_io(0x0Cu, 0x00u); /* clear flip-flop */
        outb_io(0x0Bu, 0x59u); /* auto-init, single, read, ch1 (1) */
        outb_io(0x83u, (unsigned char)((phys >> 16) & 0xFFu));
        outb_io(0x02u, (unsigned char)(phys & 0xFFu));
        outb_io(0x02u, (unsigned char)((phys >> 8) & 0xFFu));
        outb_io(0x03u, (unsigned char)(byte_cnt & 0xFFu));
        outb_io(0x03u, (unsigned char)((byte_cnt >> 8) & 0xFFu));
        outb_io(0x0Au, 0x01u); /* unmask ch1 */

        if (!sb_write_dsp(0x41u) ||
            !sb_write_dsp((unsigned char)((sb16_rate >> 8) & 0xFFu)) ||
            !sb_write_dsp((unsigned char)(sb16_rate & 0xFFu))) {
            outb_io(0xD4u, 0x05u);
            outb_io(0x0Au, 0x05u);
            sb16_playing = 0u;
            return 0;
        }

        /* SB16 DSP 0xC6 length is 8-bit DMA byte transfers per IRQ minus 1
         * (individual channel samples, NOT stereo frames) -> SB_HALF_SIZE - 1
         * in both mono and stereo. */
        unsigned int half_samples = SB_HALF_SIZE - 1u;
        unsigned char mode = (sb16_ch == 2u) ? 0x20u : 0x00u; /* unsigned stereo/mono */
        if (!sb_write_dsp(0xC6u) || /* 8-bit Auto-Init FIFO output */
            !sb_write_dsp(mode) ||
            !sb_write_dsp((unsigned char)(half_samples & 0xFFu)) ||
            !sb_write_dsp((unsigned char)((half_samples >> 8) & 0xFFu))) {
            outb_io(0xD4u, 0x05u);
            outb_io(0x0Au, 0x05u);
            sb16_playing = 0u;
            return 0;
        }
    }
    sb16_playing = 1u;
    sb16_paused  = 0u;
    sb16_half    = 0u;
    sb16_silent  = 0u;
    return 1;
}

static void sb_stop_dma(void) {
    if (sb16_playing) {
        (void)sb_write_dsp((sb16_bits == 16u) ? 0xD5u : 0xD0u);
    }
    outb_io(0xD4u, 0x05u);
    outb_io(0x0Au, 0x05u);
    (void)inb_io(SB_STATUS);
    (void)inb_io(SB_ACK16);
    sb16_playing = 0u;
    sb16_paused  = 0u;
    sb16_silent  = 0u;
}

int sb16_init(void) {
    unsigned int phys = (unsigned int)(unsigned long)sb16_dma_buf;
    if ((phys & 0xFF000000u) != 0u || ((phys & 0xFFFFu) + SB_DMA_SIZE) > 0x10000u)
        return 0;

    outb_io(SB_RESET, 1u);
    kernel_udelay(10u);
    outb_io(SB_RESET, 0u);

    unsigned char ready = 0u;
    int saw_aa = 0;
    for (unsigned int i = 0u; i < 16u; i++) {
        if (!sb_read_dsp(&ready))
            break;
        if (ready == 0xAAu) {
            saw_aa = 1;
            break;
        }
    }
    if (!saw_aa)
        return 0;

    unsigned char maj = 0u, min = 0u;
    if (!sb_write_dsp(0xE1u) || !sb_read_dsp(&maj) || !sb_read_dsp(&min))
        return 0;
    if (maj < 4u)
        return 0;

    sb16_present = 1u;
    sb16_dsp_maj = maj;
    sb16_dsp_min = min;

    /* Select IRQ 5 (bit 1 = 0x02) and DMA 1 + DMA 5 (0x22) in mixer */
    sb_mixer_write(0x80u, 0x02u);
    sb_mixer_write(0x81u, 0x22u);
    sb_apply_volume(sb16_vol);
    /* Mask DMA ch 5 & ch 1 and drain stale IRQ latches before speaker ON */
    outb_io(0xD4u, 0x05u);
    outb_io(0x0Au, 0x05u);
    (void)inb_io(SB_STATUS);
    (void)inb_io(SB_ACK16);
    (void)sb_write_dsp(0xD1u); /* Speaker ON */
    return 1;
}

void sb16_irq_handler(void) {
    if (!sb16_present)
        return;

    /* Acknowledge SB16 DSP interrupt only if it belongs to us */
    unsigned char ist = sb_mixer_read(0x82u);
    if ((ist & 0x03u) == 0u)
        return; /* spurious / unrelated IRQ 5 */
    if (ist & 1u)
        (void)inb_io(SB_STATUS);
    if (ist & 2u)
        (void)inb_io(SB_ACK16);

    sb16_irqs++;

    if (!sb16_playing || sb16_paused)
        return;

    unsigned int got = sb_fill_half(sb16_half);
    sb16_half ^= 1u;

    if (got == 0u) {
        sb16_silent++;
        if (sb16_silent >= 2u) {
            /* Both halves are silent -> pause cleanly with zero pop */
            (void)sb_write_dsp((sb16_bits == 16u) ? 0xD5u : 0xD0u);
            outb_io(0xD4u, 0x05u);
            outb_io(0x0Au, 0x05u);
            sb16_playing = 0u;
            sb16_silent  = 0u;
        }
    } else {
        sb16_silent = 0u;
    }
}

void sb16_get_info(struct audio_info *out) {
    if (!out) return;
    unsigned int fl = irq_save();
    out->present      = sb16_present;
    out->dsp_major    = sb16_dsp_maj;
    out->dsp_minor    = sb16_dsp_min;
    out->playing      = sb16_playing;
    out->rate         = sb16_rate;
    out->bits         = sb16_bits;
    out->channels     = sb16_ch;
    out->volume       = sb16_vol;
    out->queued_bytes = sb16_ring_n;
    out->buf_cap      = SB_RING_CAP;
    out->irq_count    = sb16_irqs;
    out->muted        = sb16_muted;
    irq_restore(fl);
}

int sb16_config(unsigned int rate, unsigned int bits, unsigned int channels) {
    if (!sb16_present) return -1;
    if (rate < 4000u || rate > 44100u) return -1;
    if (bits != 8u && bits != 16u) return -1;
    if (channels != 1u && channels != 2u) return -1;

    unsigned int fl = irq_save();
    sb_stop_dma();
    sb16_rate   = rate;
    sb16_bits   = bits;
    sb16_ch     = channels;
    sb16_ring_r = 0u;
    sb16_ring_w = 0u;
    sb16_ring_n = 0u;
    irq_restore(fl);
    return 0;
}

int sb16_write(const unsigned char *pcm, unsigned int len) {
    if (!sb16_present || !pcm) return -1;
    if (len == 0u) return 0;

    unsigned int fl = irq_save();
    unsigned int written = 0u;
    while (written < len && sb16_ring_n < SB_RING_CAP) {
        sb16_ring[sb16_ring_w] = pcm[written++];
        sb16_ring_w = (sb16_ring_w + 1u) % SB_RING_CAP;
        sb16_ring_n++;
    }
    if (!sb16_playing && !sb16_paused && sb16_ring_n > 0u) {
        (void)sb_fill_half(0u);
        (void)sb_fill_half(1u);
        if (!sb_program_dma_and_start()) {
            irq_restore(fl);
            return -1;
        }
    }
    irq_restore(fl);
    return (int)written;
}

int sb16_ctl(unsigned int cmd, unsigned int val) {
    if (!sb16_present) return -1;
    unsigned int fl = irq_save();
    if (cmd == 0u) {
        /* Stop & flush queue */
        sb_stop_dma();
        sb16_ring_r = 0u;
        sb16_ring_w = 0u;
        sb16_ring_n = 0u;
    } else if (cmd == 1u) {
        /* Pause */
        if (sb16_playing && !sb16_paused) {
            (void)sb_write_dsp((sb16_bits == 16u) ? 0xD5u : 0xD0u);
            sb16_paused = 1u;
        }
    } else if (cmd == 2u) {
        /* Resume */
        if (sb16_playing && sb16_paused) {
            (void)sb_write_dsp((sb16_bits == 16u) ? 0xD6u : 0xD4u);
            sb16_paused = 0u;
        }
    } else if (cmd == 3u) {
        /* Set volume (0..255) */
        if (val > 255u) val = 255u;
        sb16_vol = val;
        sb_apply_volume(sb16_muted ? 0u : sb16_vol);
    } else if (cmd == 4u) {
        /* Mute: 0 = unmute, 1 = mute, 2 = toggle */
        if (val == 0u) sb16_muted = 0u;
        else if (val == 1u) sb16_muted = 1u;
        else if (val == 2u) sb16_muted ^= 1u;
        else { irq_restore(fl); return -1; }
        sb_apply_volume(sb16_muted ? 0u : sb16_vol);
    } else {
        irq_restore(fl);
        return -1;
    }
    irq_restore(fl);
    return 0;
}

void sb16_set_owner(unsigned int pid) {
    unsigned int fl = irq_save();
    sb16_owner_pid = pid;
    irq_restore(fl);
}

void sb16_release_owner(unsigned int pid) {
    if (!sb16_present || pid == 0u) return;
    unsigned int fl = irq_save();
    if (sb16_owner_pid == pid) {
        sb_stop_dma();
        sb16_ring_r = 0u;
        sb16_ring_w = 0u;
        sb16_ring_n = 0u;
        sb16_owner_pid = 0u;
    }
    irq_restore(fl);
}
