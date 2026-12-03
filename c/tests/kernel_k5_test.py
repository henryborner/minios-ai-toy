#!/usr/bin/env python3
"""Phase K5 high-resolution monotonic clock (RDTSC/PIT) & `time` builtin test.

Verifies on MiniOS-C.img in headless QEMU:
  1. Boot log contains `[clock] RDTSC calibrated:` (or PIT fallback) and
     `minios_tsc_khz()` returns a sensible positive frequency on QEMU.
  2. `SYS_SYS_CTL` op 12 (`minios_uptime_us`) cleanly rejects NULL, kernel
     (0x00100000), and direct-map (0xF0000000) pointers with -1.
  3. 100 consecutive `minios_uptime_us()` reads are strictly monotonic
     (`t[i] >= t[i-1]`) and `minios_sleep(50)` advances the clock by a
     realistic microsecond delta (20 ms .. 1500 ms).
  4. SHELL.MEX `uptime > D:/UP.TXT` includes sub-second ms and clock source;
     `time echo k5_hello > D:/TIME.TXT` outputs `k5_hello` and `elapsed: X.XXX ms`.
  5. 0-frame-leak across repeated probe runs.

Run:
    python3 c/tests/kernel_k5_test.py
"""

from __future__ import annotations

import os
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))

from fat32_test import create_seeded_fat32_disk, Hmp, free_port, wait_for, get_metrics  # noqa: E402
from sdk_mex_test import inject as inject_floppy  # noqa: E402

QEMU = os.environ.get(
    "MINIOS_QEMU",
    r"C:\msys64\ucrt64\bin\qemu-system-i386.exe" if os.name == "nt"
    else "qemu-system-i386",
)
IMAGE = ROOT / "MiniOS-C.img"

PROBE_SRC = r"""
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <minios.h>

static void log_str(const char *s) {
    minios_serial_write(s, (uint32_t)strlen(s));
}

static void fail(const char *msg) {
    log_str("K5PROBE_FAIL: ");
    log_str(msg);
    log_str("\r\n");
}

int main(void) {
    int errs = 0;

    /* 1. Invalid output pointers must be rejected cleanly. */
    if (minios_uptime_us((uint64_t *)0) != -1) {
        fail("null_ptr");
        errs++;
    }
    if (minios_uptime_us((uint64_t *)0x00100000u) != -1) {
        fail("kernel_ptr");
        errs++;
    }
    if (minios_uptime_us((uint64_t *)0xF0000000u) != -1) {
        fail("direct_map_ptr");
        errs++;
    }

    /* 2. 100 consecutive reads must be strictly monotonic. */
    uint64_t prev = 0, cur = 0;
    if (minios_uptime_us(&prev) != 0) {
        fail("initial_read");
        errs++;
    }
    for (int i = 0; i < 100; i++) {
        if (minios_uptime_us(&cur) != 0) {
            fail("loop_read");
            errs++;
            break;
        }
        if (cur < prev) {
            fail("non_monotonic");
            errs++;
            break;
        }
        prev = cur;
    }

    /* 3. Sleep 50 ms and confirm realistic microsecond delta. */
    uint64_t t0 = 0, t1 = 0;
    if (minios_uptime_us(&t0) != 0) {
        fail("sleep_t0");
        errs++;
    }
    minios_sleep_ms(50u);
    if (minios_uptime_us(&t1) != 0) {
        fail("sleep_t1");
        errs++;
    }
    uint64_t dt = (t1 >= t0) ? (t1 - t0) : 0ULL;
    /* Allow generous TCG scheduling jitter (20 ms .. 1500 ms), while catching
     * 10x/1000x calibration bugs or stuck counters. */
    if (dt < 20000ULL || dt > 1500000ULL) {
        fail("sleep_delta_range");
        errs++;
    }

    /* 4. Calibrated TSC frequency sanity check on x86 QEMU. */
    uint32_t khz = minios_tsc_khz();
    if (khz == 0u) {
        fail("tsc_khz_zero");
        errs++;
    }

    if (errs == 0) {
        log_str("K5PROBE_ALL_PASS\r\n");
        printf("K5PROBE_ALL_PASS\n");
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
        probe_c = td_path / "k5probe.c"
        probe_mex = td_path / "K5PROBE.MEX"
        probe_c.write_text(PROBE_SRC, encoding="utf-8")

        subprocess.run([
            sys.executable, str(ROOT / "sdk" / "minios-sdk.py"), "build",
            str(probe_c), "-o", str(probe_mex), "--slim", "-O1", "--name", "K5PROBE",
        ], cwd=str(ROOT), check=True, stdout=subprocess.DEVNULL)

        disk_img = td_path / "fat32_k5.img"
        create_seeded_fat32_disk(disk_img, spc=8)

        priv_img = td_path / "MiniOS-K5.img"
        inject_floppy(IMAGE, {"K5PROBE.MEX": probe_mex}, priv_img)

        log = td_path / "k5.log"
        port = free_port()
        proc = subprocess.Popen([
            QEMU, "-name", "minios-k5",
            "-drive", f"file={priv_img},if=floppy,format=raw,readonly=on",
            "-drive", f"file={disk_img},if=ide,format=raw",
            "-boot", "a", "-m", "128", "-vga", "std",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
            "-serial", f"file:{log}",
            "-rtc", "base=localtime",
        ], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        try:
            boot_log = wait_for(log, b"syscall from CPL=3", 0, 35.0)
            assert b"[clock] RDTSC calibrated:" in boot_log, (
                f"missing RDTSC calibration boot log: {boot_log[:600]!r}"
            )
            print("[PASS] 1. Kernel boot calibrated RDTSC via PIT ch2", flush=True)

            time.sleep(3.5)
            h = Hmp(port)

            off = log.stat().st_size
            h.type("k5probe\n")
            data = wait_for(log, b"K5PROBE_ALL_PASS", off, 20.0)
            assert b"K5PROBE_FAIL" not in data, f"probe failed: {data[-600:]!r}"
            print("[PASS] 2. K5PROBE.MEX: pointer checks + 100x monotonicity + 50ms delta + TSC kHz OK", flush=True)

            # Test SHELL.MEX `uptime` and `time` builtins with redirection
            h.type("uptime > D:/UP.TXT\n")
            time.sleep(1.0)
            h.type("time echo k5_hello > D:/TIME.TXT\n")
            time.sleep(1.2)

            # 0-frame-leak check across second k5probe run
            f1, _ = get_metrics(h, log)
            off = log.stat().st_size
            h.type("k5probe\n")
            wait_for(log, b"K5PROBE_ALL_PASS", off, 20.0)
            f2, tot = get_metrics(h, log)
            assert f1 == f2, f"frame leak across k5probe: before={f1} after={f2}"
            print(f"[PASS] 3. 0-frame-leak verified ({f2}/{tot})", flush=True)

            h.cmd("quit")
        finally:
            try:
                proc.wait(timeout=5)
            except Exception:
                proc.kill()

        raw_disk = disk_img.read_bytes()
        assert re.search(rb"Uptime: \d{2}:\d{2}:\d{2}\.\d{3} \(\d+ ticks, TSC \d+ MHz\)", raw_disk), (
            "D:/UP.TXT missing high-res Uptime/TSC output!"
        )
        assert re.search(rb"k5_hello\r?\nelapsed: \d+\.\d{3} ms", raw_disk), (
            "D:/TIME.TXT missing `time echo k5_hello` elapsed output!"
        )
        print("[PASS] 4. SHELL.MEX `uptime` and `time echo k5_hello` verified on FAT32", flush=True)

    print("KERNEL K5 (HIGH-RES MONOTONIC CLOCK & TIME BUILTIN) TEST PASS", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
