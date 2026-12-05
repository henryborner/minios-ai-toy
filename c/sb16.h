#ifndef MINIOS_SB16_H
#define MINIOS_SB16_H

/* MiniOS 2.0 Sound Blaster 16 (ISA 0x220, IRQ 5, DMA 5/1) PCM audio driver (MIT). */

struct audio_info {
    unsigned int present;
    unsigned int dsp_major;
    unsigned int dsp_minor;
    unsigned int playing;
    unsigned int rate;
    unsigned int bits;
    unsigned int channels;
    unsigned int volume;
    unsigned int queued_bytes;
    unsigned int buf_cap;
    unsigned int irq_count;
    unsigned int muted;
};

int  sb16_init(void);
void sb16_irq_handler(void);
void sb16_get_info(struct audio_info *out);
int  sb16_config(unsigned int rate, unsigned int bits, unsigned int channels);
int  sb16_write(const unsigned char *pcm, unsigned int len);
int  sb16_ctl(unsigned int cmd, unsigned int val);
void sb16_set_owner(unsigned int pid);
void sb16_release_owner(unsigned int pid);

#endif /* MINIOS_SB16_H */
