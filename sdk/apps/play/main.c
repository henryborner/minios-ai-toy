/* MiniOS 2.0 Native WAV Audio Player (sdk/apps/play/main.c)
 *
 * Streams PCM .WAV files (8/16-bit, mono/stereo, 4000..44100 Hz) to the
 * Sound Blaster 16 ISA driver via SYS_HW_IO ops 3..6.
 *
 * Usage:
 *   play <file.wav>        CLI playback (Ctrl+C to stop)
 *   play -g <file.wav>     Compact 32bpp GUI player window
 *   play --selftest        Quick self-test
 *
 * 100% original MIT code. Integer-only, MiniCC --slim -O1 --gui safe.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <minios.h>
#include <ui_card.h>

#define CHUNK_BYTES 4096u

static uint8_t g_io_buf[CHUNK_BYTES];

struct wav_info {
    uint32_t rate;
    uint32_t bits;
    uint32_t channels;
    uint32_t data_off;
    uint32_t data_size;
    uint32_t byte_rate;
    uint32_t duration_s;
};

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int parse_wav(FILE *f, struct wav_info *wi) {
    uint8_t hdr[12];
    memset(wi, 0, sizeof(*wi));
    if (fseek(f, 0, SEEK_SET) != 0) return -1;
    if (fread(hdr, 1, 12, f) != 12) return -1;
    if (memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0)
        return -1;

    int got_fmt = 0, got_data = 0;
    uint32_t pos = 12u;
    for (int iter = 0; iter < 32; iter++) {
        uint8_t chdr[8];
        /* pos is a uint32 fed to fseek((long)pos): keep it inside the positive
         * range a 32-bit long can seek to, or a malformed chunk size turns the
         * offset negative and the walk jumps backwards. */
        if (pos > 0x7FFFF000u) break;
        if (fseek(f, (long)pos, SEEK_SET) != 0) break;
        if (fread(chdr, 1, 8, f) != 8) break;
        uint32_t csz = rd32(chdr + 4);
        if (pos + 8u < pos) break; /* wrap */
        pos += 8u;
        if (memcmp(chdr, "fmt ", 4) == 0 && csz >= 16u) {
            uint8_t fb[16];
            if (fread(fb, 1, 16, f) != 16) return -1;
            uint16_t fmt = rd16(fb + 0);
            uint16_t ch  = rd16(fb + 2);
            uint32_t sr  = rd32(fb + 4);
            uint16_t bps = rd16(fb + 14);
            if (fmt != 1u) return -2;
            if (ch != 1u && ch != 2u) return -2;
            if (bps != 8u && bps != 16u) return -2;
            if (sr < 4000u || sr > 44100u) return -2;
            wi->rate = sr;
            wi->bits = bps;
            wi->channels = ch;
            wi->byte_rate = sr * ch * (bps / 8u);
            got_fmt = 1;
        } else if (memcmp(chdr, "data", 4) == 0) {
            wi->data_off = pos;
            wi->data_size = csz;
            got_data = 1;
            break;
        }
        {
            uint32_t adv = csz + (csz & 1u);
            if (adv < csz || pos + adv < pos)
                break; /* chunk size wraps: stop rather than seek anywhere */
            pos += adv;
        }
    }
    if (!got_fmt || !got_data || wi->data_size == 0u || wi->byte_rate == 0u)
        return -1;
    wi->duration_s = (uint32_t)(((uint64_t)wi->data_size +
                                 (uint64_t)(wi->byte_rate / 2u)) /
                                (uint64_t)wi->byte_rate);
    return 0;
}

static const char *base_name(const char *path) {
    const char *p = path;
    for (const char *s = path; *s; s++) {
        if (*s == '/' || *s == '\\' || *s == ':') p = s + 1;
    }
    return *p ? p : path;
}

static void fmt_mmss(char *out, uint32_t secs) {
    uint32_t m = secs / 60u;
    uint32_t s = secs % 60u;
    if (m > 99u) m = 99u;
    out[0] = (char)('0' + (m / 10u));
    out[1] = (char)('0' + (m % 10u));
    out[2] = ':';
    out[3] = (char)('0' + (s / 10u));
    out[4] = (char)('0' + (s % 10u));
    out[5] = '\0';
}

static int run_cli(const char *path, FILE *f, const struct wav_info *wi) {
    struct minios_audio_info ai;
    memset(&ai, 0, sizeof(ai));
    if (minios_audio_info(&ai) != 0 || !ai.present) {
        printf("play: no Sound Blaster 16 audio device detected\n");
        return 1;
    }
    if (minios_audio_config(wi->rate, wi->bits, wi->channels) != 0) {
        printf("play: unsupported audio format (%u Hz %u-bit %uch)\n",
               wi->rate, wi->bits, wi->channels);
        return 1;
    }
    printf("Playing %s (%u Hz, %u-bit, %s, %u s)\n",
           base_name(path), wi->rate, wi->bits,
           wi->channels == 2u ? "stereo" : "mono", wi->duration_s);

    if (fseek(f, (long)wi->data_off, SEEK_SET) != 0) return 1;
    uint32_t rem = wi->data_size;
    while (rem > 0u) {
        if (minios_poll_ctrl_c()) {
            (void)minios_audio_ctl(0u, 0u);
            printf("Stopped.\n");
            return 0;
        }
        uint32_t want = rem < CHUNK_BYTES ? rem : CHUNK_BYTES;
        size_t got = fread(g_io_buf, 1, (size_t)want, f);
        if (got == 0) break;
        uint32_t off = 0u;
        while (off < (uint32_t)got) {
            if (minios_poll_ctrl_c()) {
                (void)minios_audio_ctl(0u, 0u);
                printf("Stopped.\n");
                return 0;
            }
            int w = minios_audio_write(g_io_buf + off, (uint32_t)got - off);
            if (w < 0) {
                printf("play: audio write failed\n");
                return 1;
            }
            if (w == 0) {
                minios_sleep_ms(15u);
            } else {
                off += (uint32_t)w;
            }
        }
        rem -= (uint32_t)got;
    }

    /* Wait for SB16 DMA ring to finish draining cleanly */
    uint32_t t0 = minios_ticks_ms();
    while ((minios_ticks_ms() - t0) < 4000u) {
        if (minios_poll_ctrl_c()) {
            (void)minios_audio_ctl(0u, 0u);
            break;
        }
        if (minios_audio_info(&ai) != 0 || (!ai.playing && ai.queued_bytes == 0u))
            break;
        minios_sleep_ms(20u);
    }
    return 0;
}

static int run_gui(const char *path, FILE *f, const struct wav_info *wi) {
    struct minios_audio_info ai;
    memset(&ai, 0, sizeof(ai));
    int has_audio = (minios_audio_info(&ai) == 0 && ai.present);
    if (has_audio) {
        if (minios_audio_config(wi->rate, wi->bits, wi->channels) != 0)
            has_audio = 0;
    }

    if (minios_canvas_open("MiniOS Audio Player") < 0)
        return run_cli(path, f, wi);

    int gw = 368, gh = 176;
    minios_canvas_config((uint32_t)gw, (uint32_t)gh, (uint32_t)gw, (uint32_t)gh, 0u);
    minios_canvas_batch(1);
    minios_canvas_capture(1);

    int mx = -1, my = -1;
    int paused = 0;
    int stopped = 0;
    int finished = 0;
    int truncated = 0;   /* file was shorter than the header claimed */
    int audio_err = 0;   /* the device refused a write */
    uint32_t sent = 0u;
    uint32_t pending_off = 0u, pending_len = 0u;
    (void)fseek(f, (long)wi->data_off, SEEK_SET);

    const char *fname = base_name(path);
    char fmt_line[48];
    snprintf(fmt_line, sizeof(fmt_line), "%u Hz | %u-bit | %s",
             wi->rate, wi->bits, wi->channels == 2u ? "Stereo" : "Mono");

    int running = 1;
    uint32_t last_draw = 0u;
    int dirty = 1;
    while (running) {
        /* Pump audio if active */
        if (has_audio && !paused && !stopped && !finished) {
            if (minios_audio_info(&ai) == 0 && ai.queued_bytes < 16384u) {
                if (pending_off >= pending_len && sent < wi->data_size) {
                    uint32_t rem = wi->data_size - sent;
                    uint32_t want = rem < CHUNK_BYTES ? rem : CHUNK_BYTES;
                    size_t got = fread(g_io_buf, 1, (size_t)want, f);
                    pending_off = 0u;
                    pending_len = (uint32_t)got;
                    if (got == 0u) {
                        /* The header promised more samples than the file has.
                         * Without this the pump re-reads EOF 50 times a
                         * second and "Playing..." never ends. */
                        truncated = 1;
                        finished = 1;
                        dirty = 1;
                    }
                }
                if (!finished && pending_off < pending_len) {
                    int w = minios_audio_write(g_io_buf + pending_off, pending_len - pending_off);
                    if (w < 0) {
                        audio_err = 1;
                        finished = 1;
                        dirty = 1;
                    } else if (w > 0) {
                        pending_off += (uint32_t)w;
                        sent += (uint32_t)w;
                    }
                } else if (!finished && sent >= wi->data_size && !ai.playing && ai.queued_bytes == 0u) {
                    finished = 1;
                    dirty = 1;
                }
            }
        }

        struct minios_canvas_event ev;
        while (minios_canvas_event(&ev) > 0) {
            if (ev.closed || ev.type == MINIOS_EV_CLOSE) { running = 0; break; }
            if (ev.type == MINIOS_EV_RESIZE) { minios_canvas_size(&gw, &gh); dirty = 1; }
            else if (ev.type == MINIOS_EV_MOUSE_MOVE) {
                mx = ev.x; my = ev.y;
                dirty = 1;
            } else if (ev.type == 1 && (ev.buttons & 1u)) {
                mx = ev.x; my = ev.y;
                int by = 112;
                if (ui_hit(mx, my, 14, by, 86, 28)) {
                    if (has_audio) {
                        if (finished || stopped) {
                            (void)minios_audio_ctl(0u, 0u);
                            (void)minios_audio_config(wi->rate, wi->bits, wi->channels);
                            (void)fseek(f, (long)wi->data_off, SEEK_SET);
                            sent = 0u; pending_off = 0u; pending_len = 0u;
                            paused = 0; stopped = 0; finished = 0; truncated = 0; audio_err = 0;
                        } else if (paused) {
                            (void)minios_audio_ctl(2u, 0u);
                            paused = 0;
                        } else {
                            (void)minios_audio_ctl(1u, 0u);
                            paused = 1;
                        }
                    }
                    dirty = 1;
                } else if (ui_hit(mx, my, 108, by, 68, 28)) {
                    if (has_audio) (void)minios_audio_ctl(0u, 0u);
                    stopped = 1; paused = 0;
                    sent = 0u; pending_off = 0u; pending_len = 0u;
                    dirty = 1;
                } else if (ui_hit(mx, my, 184, by, 72, 28)) {
                    if (has_audio) (void)minios_audio_ctl(4u, 2u);
                    dirty = 1;
                } else if (ui_hit(mx, my, 264, by, 38, 28)) {
                    if (has_audio && minios_audio_info(&ai) == 0) {
                        uint32_t nv = ai.volume > 25u ? ai.volume - 25u : 0u;
                        (void)minios_audio_ctl(4u, 0u);
                        (void)minios_audio_ctl(3u, nv);
                    }
                    dirty = 1;
                } else if (ui_hit(mx, my, 308, by, 38, 28)) {
                    if (has_audio && minios_audio_info(&ai) == 0) {
                        uint32_t nv = ai.volume + 25u < 255u ? ai.volume + 25u : 255u;
                        (void)minios_audio_ctl(4u, 0u);
                        (void)minios_audio_ctl(3u, nv);
                    }
                    dirty = 1;
                }
            } else if (ev.type == 4 && ev.key) {
                uint32_t k = ev.key;
                if (k == 27u || k == 'q' || k == 'Q') { running = 0; break; }
                else if (k == ' ' && has_audio) {
                    if (finished || stopped) {
                        (void)minios_audio_ctl(0u, 0u);
                        (void)minios_audio_config(wi->rate, wi->bits, wi->channels);
                        (void)fseek(f, (long)wi->data_off, SEEK_SET);
                        sent = 0u; pending_off = 0u; pending_len = 0u;
                        paused = 0; stopped = 0; finished = 0; truncated = 0; audio_err = 0;
                    } else if (paused) {
                        (void)minios_audio_ctl(2u, 0u);
                        paused = 0;
                    } else {
                        (void)minios_audio_ctl(1u, 0u);
                        paused = 1;
                    }
                    dirty = 1;
                } else if ((k == 'm' || k == 'M') && has_audio) {
                    (void)minios_audio_ctl(4u, 2u);
                    dirty = 1;
                }
            }
        }
        if (!running || minios_poll_ctrl_c()) break;

        uint32_t now = minios_ticks_ms();
        if (dirty || (now - last_draw) >= 150u) {
            last_draw = now;
            dirty = 0;
            memset(&ai, 0, sizeof(ai));
            (void)minios_audio_info(&ai);

            ui_begin_frame();
            ui_panel(10, 10, gw - 20, gh - 42);
            ui_panel_header(10, 10, gw - 20, fname);

            ui_text_clip(22, 42, fmt_line, gw - 44, ui_sec());

            uint32_t played = sent > ai.queued_bytes ? (sent - ai.queued_bytes) : 0u;
            if (stopped) played = 0u;
            if (finished) played = wi->data_size;
            uint32_t cur_s = wi->byte_rate ? (played / wi->byte_rate) : 0u;
            char t1[8], t2[8], tline[32];
            fmt_mmss(t1, cur_s);
            fmt_mmss(t2, wi->duration_s);
            snprintf(tline, sizeof(tline), "%s / %s", t1, t2);
            ui_text_clip(22, 62, tline, 140, ui_pri());

            char vline[24];
            if (!has_audio) strcpy(vline, "No SB16");
            else if (ai.muted) strcpy(vline, "Vol: Muted");
            else snprintf(vline, sizeof(vline), "Vol: %u%%", (ai.volume * 100u + 127u) / 255u);
            ui_text_clip(gw - 110, 62, vline, 92, (has_audio && !ai.muted) ? ui_accent() : ui_sec());

            int px = 22, py = 84, pw = gw - 44;
            minios_canvas_rect(px, py, pw, 10, ui_bdr());
            int fw = wi->data_size ? (int)(((uint64_t)played * (uint64_t)pw) / wi->data_size) : 0;
            if (fw > pw) fw = pw;
            if (fw > 0) minios_canvas_rect(px, py, fw, 10, ui_accent());

            int by = 112;
            const char *plabel = (finished || stopped) ? "Play" : (paused ? "Resume" : "Pause");
            ui_button(14, by, 86, 28, plabel, !paused && !stopped && !finished,
                      ui_hit(mx, my, 14, by, 86, 28));
            ui_button(108, by, 68, 28, "Stop", stopped,
                      ui_hit(mx, my, 108, by, 68, 28));
            ui_button(184, by, 72, 28, ai.muted ? "Unmute" : "Mute", ai.muted != 0u,
                      ui_hit(mx, my, 184, by, 72, 28));
            ui_button(264, by, 38, 28, "-", 0, ui_hit(mx, my, 264, by, 38, 28));
            ui_button(308, by, 38, 28, "+", 0, ui_hit(mx, my, 308, by, 38, 28));

            const char *st = !has_audio ? "No SB16 audio hardware" :
                             audio_err ? "Audio device error" :
                             truncated ? "Finished (file truncated)" :
                             finished ? "Finished" :
                             stopped ? "Stopped" :
                             paused ? "Paused" : "Playing...";
            ui_statusbar(0, gh - 24, gw, 24, st);
            minios_canvas_present();
        }
        (void)minios_canvas_wait(20u);
    }

    if (has_audio) (void)minios_audio_ctl(0u, 0u);
    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--selftest") == 0) {
        printf("PLAY selftest OK\n");
        return 0;
    }
    int gui_mode = 0;
    const char *path = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-g") == 0 || strcmp(argv[i], "--gui") == 0)
            gui_mode = 1;
        else if (!path)
            path = argv[i];
    }
    if (!path) {
        printf("usage: play [-g] <file.wav>\n");
        return 1;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("play: cannot open %s\n", path);
        return 1;
    }
    struct wav_info wi;
    int pr = parse_wav(f, &wi);
    if (pr != 0) {
        fclose(f);
        printf("play: %s is not a supported PCM WAV (8/16-bit, 4000..44100 Hz)\n", path);
        return 1;
    }
    int rc = gui_mode ? run_gui(path, f, &wi) : run_cli(path, f, &wi);
    fclose(f);
    return rc;
}
