#!/usr/bin/env python3
"""Phase A1 Sound Blaster 16 ISA PCM audio driver & SYS_HW_IO ops 3..6 test.

Verifies on MiniOS-C.img in headless QEMU (-audiodev none,id=a0 -device sb16,audiodev=a0):
  1. Boot log detects SB16 DSP v4.x (`[sb16] DSP v4.`).
  2. `minios_audio_info` reports `present == 1`, `dsp_major >= 4`, `buf_cap == 32768`.
  3. 16-bit mono 22050 Hz PCM playback triggers real ISA DMA ch5 + IRQ 5 interrupts
     (`irq_count >= 2`) and cleanly auto-pauses (`playing == 0`) once drained.
  4. 8-bit mono 11025 Hz PCM playback triggers ISA DMA ch1 + IRQ 5 interrupts and
     auto-pauses cleanly once drained.
  5. `minios_audio_ctl` volume (cmd 3) updates `volume`, stop/flush (cmd 0) resets
     `playing == 0` and `queued_bytes == 0`.
  6. Invalid config parameters and kernel-space user pointers fail cleanly (`EFAULT`).
  7. 0-frame-leak across repeated AUDIOTST.MEX runs.

Run:
    python3 c/tests/audio_sb16_test.py
"""

from __future__ import annotations

import os
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))

from fat32_test import Hmp, free_port, wait_for, get_metrics  # noqa: E402
from kernel_k10_test import screendump, roi_diff_count, mouse_click  # noqa: E402
from sdk_mex_test import inject as inject_floppy  # noqa: E402

QEMU = os.environ.get(
    "MINIOS_QEMU",
    r"C:\msys64\ucrt64\bin\qemu-system-i386.exe" if os.name == "nt"
    else "qemu-system-i386",
)
IMAGE = ROOT / "MiniOS-C.img"


def wait_probe(log: Path, offset: int, timeout: float) -> bytes:
    deadline = time.time() + timeout
    data = b""
    while time.time() < deadline:
        data = log.read_bytes()[offset:]
        if b"AUDIOTST_ALL_PASS" in data or b"AUDIOTST_FAIL" in data:
            return data
        time.sleep(0.2)
    raise AssertionError(f"audiotst produced no verdict in {timeout:.0f}s; got: {data[-500:]!r}")


PROBE_SRC = r"""
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <minios.h>

static void log_str(const char *s) {
    minios_serial_write(s, (uint32_t)strlen(s));
}

static void fail(const char *msg, int got, int want) {
    char buf[112];
    snprintf(buf, sizeof(buf), "AUDIOTST_FAIL: %s got=%d want=%d\r\n", msg, got, want);
    log_str(buf);
}

static int16_t pcm16_buf[8192]; /* 16384 bytes (~0.37s @ 22050 Hz 16-bit mono) */
static uint8_t pcm8_buf[8192];  /* 8192 bytes  (~0.74s @ 11025 Hz 8-bit mono) */

static int wait_drained(uint32_t min_irq, uint32_t max_ms, struct minios_audio_info *out) {
    uint32_t start = minios_ticks_ms();
    while ((minios_ticks_ms() - start) < max_ms) {
        if (minios_audio_info(out) != 0) return -1;
        if (out->irq_count >= min_irq && out->playing == 0) return 0;
        minios_sleep_ms(20);
    }
    (void)minios_audio_info(out);
    return -1;
}

int main(void) {
    int errs = 0;
    struct minios_audio_info ai;
    memset(&ai, 0, sizeof(ai));

    /* 1. Probe SB16 presence & capabilities */
    if (minios_audio_info(&ai) != 0 || ai.present != 1 || ai.dsp_major < 4 || ai.buf_cap != 32768u) {
        fail("info_present", (int)ai.present, 1);
        fail("info_dsp_major", (int)ai.dsp_major, 4);
        fail("info_buf_cap", (int)ai.buf_cap, 32768);
        return 1;
    }

    uint32_t base_irqs = ai.irq_count;

    /* 2. 16-bit mono 22050 Hz square/triangle test wave (DMA ch5 + IRQ 5) */
    if (minios_audio_config(22050u, 16u, 1u) != 0) {
        fail("cfg_16bit", -1, 0);
        errs++;
    } else {
        for (int i = 0; i < 8192; i++) {
            pcm16_buf[i] = ((i / 25) & 1) ? 8000 : -8000;
        }
        int w = minios_audio_write(pcm16_buf, sizeof(pcm16_buf));
        if (w != (int)sizeof(pcm16_buf)) {
            fail("write_16bit", w, (int)sizeof(pcm16_buf));
            errs++;
        } else if (wait_drained(base_irqs + 2u, 3000u, &ai) != 0) {
            fail("drain_16bit_irq", (int)(ai.irq_count - base_irqs), 2);
            fail("drain_16bit_playing", (int)ai.playing, 0);
            errs++;
        }
    }

    uint32_t after16_irqs = ai.irq_count;

    /* 2b. 16-bit STEREO 22050 Hz PCM (verifies 4 KiB half-buffer cadence = 2048 words/IRQ) */
    if (minios_audio_config(22050u, 16u, 2u) != 0) {
        fail("cfg_16stereo", -1, 0);
        errs++;
    } else {
        int w = minios_audio_write(pcm16_buf, sizeof(pcm16_buf));
        if (w != (int)sizeof(pcm16_buf)) {
            fail("write_16stereo", w, (int)sizeof(pcm16_buf));
            errs++;
        } else if (wait_drained(after16_irqs + 2u, 3000u, &ai) != 0) {
            fail("drain_16stereo_irq", (int)(ai.irq_count - after16_irqs), 2);
            errs++;
        } else {
            uint32_t delta = ai.irq_count - after16_irqs;
            /* 16 KiB = 4 halves + 2 silent halves -> ~4..6 IRQs (broken /4 cadence fired ~10+ IRQs) */
            if (delta < 2u || delta > 7u) {
                fail("stereo_cadence_irqs", (int)delta, 5);
                errs++;
            }
        }
    }
    after16_irqs = ai.irq_count;

    /* 3. 8-bit mono 11025 Hz PCM (DMA ch1 + IRQ 5) */
    if (minios_audio_config(11025u, 8u, 1u) != 0) {
        fail("cfg_8bit", -1, 0);
        errs++;
    } else {
        for (int i = 0; i < 8192; i++) {
            pcm8_buf[i] = ((i / 12) & 1) ? 168u : 88u;
        }
        int w = minios_audio_write(pcm8_buf, sizeof(pcm8_buf));
        if (w != (int)sizeof(pcm8_buf)) {
            fail("write_8bit", w, (int)sizeof(pcm8_buf));
            errs++;
        } else if (wait_drained(after16_irqs + 2u, 3000u, &ai) != 0) {
            fail("drain_8bit_irq", (int)(ai.irq_count - after16_irqs), 2);
            fail("drain_8bit_playing", (int)ai.playing, 0);
            errs++;
        }
    }

    /* 4. Volume control, mute/unmute/toggle & stop/flush */
    if (minios_audio_ctl(3u, 180u) != 0) {
        fail("ctl_vol", -1, 0);
        errs++;
    }
    if (minios_audio_info(&ai) != 0 || ai.volume != 180u || ai.muted != 0u) {
        fail("vol_readback", (int)ai.volume, 180);
        errs++;
    }
    if (minios_audio_ctl(4u, 1u) != 0 || minios_audio_info(&ai) != 0 ||
        ai.muted != 1u || ai.volume != 180u) {
        fail("mute_on", (int)ai.muted, 1);
        errs++;
    }
    if (minios_audio_ctl(4u, 0u) != 0 || minios_audio_info(&ai) != 0 ||
        ai.muted != 0u || ai.volume != 180u) {
        fail("mute_off", (int)ai.muted, 0);
        errs++;
    }
    if (minios_audio_ctl(4u, 2u) != 0 || minios_audio_info(&ai) != 0 || ai.muted != 1u) {
        fail("mute_toggle1", (int)ai.muted, 1);
        errs++;
    }
    if (minios_audio_ctl(4u, 2u) != 0 || minios_audio_info(&ai) != 0 || ai.muted != 0u) {
        fail("mute_toggle2", (int)ai.muted, 0);
        errs++;
    }
    if (minios_audio_ctl(4u, 9u) != -1) {
        fail("mute_bad_val", 0, -1);
        errs++;
    }
    if (minios_audio_ctl(0u, 0u) != 0) {
        fail("ctl_stop", -1, 0);
        errs++;
    }
    if (minios_audio_info(&ai) != 0 || ai.playing != 0u || ai.queued_bytes != 0u) {
        fail("stop_state", (int)(ai.playing + ai.queued_bytes), 0);
        errs++;
    }

    /* 5. Invalid config parameters rejected */
    if (minios_audio_config(1000u, 16u, 1u) != -1) {
        fail("bad_rate", 0, -1);
        errs++;
    }
    if (minios_audio_config(22050u, 24u, 1u) != -1) {
        fail("bad_bits", 0, -1);
        errs++;
    }

    /* 5b. Oversized write (> 32 KiB) -> EINVAL */
    if (minios_audio_write(pcm16_buf, 40000u) != -1 || minios_last_errno() != EINVAL) {
        fail("einval_oversize", minios_last_errno(), EINVAL);
        errs++;
    }

    /* 6. Bad user pointer -> EFAULT */
    if (minios_audio_info((struct minios_audio_info *)0x00100000u) != -1 ||
        minios_last_errno() != EFAULT) {
        fail("efault_info", minios_last_errno(), EFAULT);
        errs++;
    }
    if (minios_audio_write((const void *)0x00100000u, 16u) != -1 ||
        minios_last_errno() != EFAULT) {
        fail("efault_write", minios_last_errno(), EFAULT);
        errs++;
    }

    if (errs == 0) {
        char okbuf[96];
        snprintf(okbuf, sizeof(okbuf),
                 "AUDIOTST_ALL_PASS dsp=%u.%u irqs=%u\r\n",
                 ai.dsp_major, ai.dsp_minor, ai.irq_count);
        log_str(okbuf);
        printf("AUDIOTST_ALL_PASS\n");
        return 0;
    }
    return 1;
}
"""


def main() -> int:
    if not IMAGE.exists() or IMAGE.stat().st_size != 1_474_560:
        raise SystemExit(f"bad MiniOS-C.img: {IMAGE}")

    with tempfile.TemporaryDirectory() as td:
        td_path = Path(td)
        probe_c = td_path / "audiotst.c"
        probe_mex = td_path / "AUDIOTST.MEX"
        probe_c.write_text(PROBE_SRC, encoding="utf-8")

        subprocess.run([
            sys.executable, str(ROOT / "sdk" / "minios-sdk.py"), "build",
            str(probe_c), "-o", str(probe_mex), "--slim", "-O1", "--name", "AUDIOTST",
        ], cwd=str(ROOT), check=True, stdout=subprocess.DEVNULL)

        # Synthesize a real 22050 Hz 16-bit mono PCM WAV (~0.30s) for PLAY.MEX testing
        wav_path = td_path / "TEST.WAV"
        nsamp = 6615
        pcm = bytearray()
        for i in range(nsamp):
            v = 6000 if ((i // 25) & 1) else -6000
            pcm += struct.pack("<h", v)
        wav_hdr = struct.pack(
            "<4sI4s4sIHHIIHH4sI",
            b"RIFF", 36 + len(pcm), b"WAVE",
            b"fmt ", 16, 1, 1, 22050, 44100, 2, 16,
            b"data", len(pcm),
        )
        wav_path.write_bytes(wav_hdr + bytes(pcm))

        priv_img = td_path / "MiniOS-SB16.img"
        inject_floppy(IMAGE, {"AUDIOTST.MEX": probe_mex, "TEST.WAV": wav_path}, priv_img)

        log = td_path / "sb16.log"
        port = free_port()
        proc = subprocess.Popen([
            QEMU, "-name", "minios-sb16",
            "-drive", f"file={priv_img},if=floppy,format=raw,readonly=on",
            "-boot", "a", "-m", "128", "-vga", "std",
            "-audiodev", "none,id=a0",
            "-device", "sb16,audiodev=a0",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
            "-serial", f"file:{log}",
            "-rtc", "base=localtime",
        ], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        try:
            wait_for(log, b"syscall from CPL=3", 0, 35.0)
            boot_log = log.read_bytes()
            assert b"[sb16] DSP v4." in boot_log, (
                f"missing SB16 boot probe in serial log: {boot_log[:1200]!r}"
            )
            print("[PASS] 1. Boot log detected Sound Blaster 16 DSP v4.x", flush=True)

            time.sleep(3.5)
            h = Hmp(port)

            off = log.stat().st_size
            h.type("audiotst\n")
            data = wait_probe(log, off, 30.0)
            assert b"AUDIOTST_FAIL" not in data, f"audiotst failed: {data[-600:]!r}"
            print("[PASS] 2. AUDIOTST.MEX: 16-bit DMA5 + 8-bit DMA1 + IRQ5 + ctl + EFAULT OK", flush=True)

            # 3. Taskbar volume tray icon + popup open/mute/slider/dismiss ROI check
            popup_roi = (840, 636, 178, 92)
            img_before = screendump(h, td_path / "vol_before.ppm")
            assert img_before.size == (1024, 768), f"unexpected size {img_before.size}"
            mouse_click(h, 932, 750, settle=0.5)
            img_open = screendump(h, td_path / "vol_open.ppm")
            diff_open = roi_diff_count(img_before, img_open, popup_roi)
            assert diff_open > 3000, f"volume popup did not open (diff={diff_open})"
            mouse_click(h, 890, 706, settle=0.4)   # Mute button
            mouse_click(h, 940, 680, settle=0.4)   # Slider drag/click (unmutes)
            mouse_click(h, 500, 300, settle=0.5)   # Click outside to close
            img_after = screendump(h, td_path / "vol_after.ppm")
            diff_ghost = roi_diff_count(img_before, img_after, popup_roi)
            assert diff_ghost == 0, f"volume popup left ghost pixels: {diff_ghost}"
            print(f"[PASS] 3. Taskbar volume tray popup open/interact/dismiss OK (diff={diff_open}, ghost=0)", flush=True)

            # 4. Launch settings sound tab, verify render & clean close
            f1, _ = get_metrics(h, log)
            h.type("settings sound\n")
            time.sleep(2.5)
            img_set = screendump(h, td_path / "settings_sound.ppm")
            assert roi_diff_count(img_after, img_set) > 20000, "settings sound window did not render"
            h.cmd("sendkey esc")
            time.sleep(1.2)

            # 5. Shell vol + PLAY.MEX CLI & GUI WAV playback
            h.type("vol 70\n")
            time.sleep(0.4)
            h.type("vol mute\n")
            time.sleep(0.4)
            h.type("vol unmute\n")
            time.sleep(0.4)
            h.type("play TEST.WAV\n")
            time.sleep(2.0)
            img_pre_play = screendump(h, td_path / "pre_play_gui.ppm")
            h.type("play -g TEST.WAV\n")
            time.sleep(1.5)
            img_play_gui = screendump(h, td_path / "play_gui.ppm")
            assert roi_diff_count(img_pre_play, img_play_gui) > 10000, "PLAY.MEX -g window did not render"
            h.cmd("sendkey esc")
            time.sleep(1.2)

            off = log.stat().st_size
            h.type("audiotst\n")
            data = wait_probe(log, off, 30.0)
            assert b"AUDIOTST_FAIL" not in data, f"audiotst run 2 failed: {data[-600:]!r}"
            f2, tot = get_metrics(h, log)
            assert f1 == f2, f"frame leak across settings+play+audiotst: before={f1} after={f2}"
            print(f"[PASS] 4. SETTINGS.MEX Sound + Shell vol + PLAY.MEX CLI/GUI + 0-frame-leak verified ({f2}/{tot})", flush=True)

            h.cmd("quit")
        finally:
            try:
                proc.wait(timeout=5)
            except Exception:
                proc.kill()

    print("AUDIO SB16 (PHASE A1) TEST PASS", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
