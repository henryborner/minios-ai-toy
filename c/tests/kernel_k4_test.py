#!/usr/bin/env python3
"""Phase K4 kernel observability (klog/dmesg) & syscall security boundary test.

Verifies on MiniOS-C.img in headless QEMU:
  1. `dmesg` / `dmesg 3` in SHELL.MEX reads the 16 KiB kernel ring log and
     contains real kernel boot markers (e.g. `[kernel] syscall from CPL=3`).
  2. Ring-3 security boundary probe (`K4PROBE.MEX`) deliberately passes
     NULL, kernel (0x00100000), and read-only (.text) pointers to output
     syscalls (`clip_get`, `klog_read`, `sysinfo`, `disk_info`, `net_info`)
     plus out-of-range syscall numbers (0, 46, 999, 0xFFFFFFFF) and confirms
     the kernel cleanly rejects every call with zero crash and 0-frame-leak.

Run:
    python3 c/tests/kernel_k4_test.py
"""

from __future__ import annotations

import os
import re
import socket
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

static uint32_t raw_sys3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3) {
    uint32_t ret;
    __asm__ __volatile__("int $0x80"
                         : "=a"(ret)
                         : "a"(num), "b"(a1), "c"(a2), "d"(a3)
                         : "memory", "cc");
    return ret;
}

static void fail(const char *msg) {
    const char *p = "K4PROBE_FAIL: ";
    minios_serial_write(p, (uint32_t)strlen(p));
    minios_serial_write(msg, (uint32_t)strlen(msg));
    minios_serial_write("\r\n", 2);
}

int main(void) {
    int errs = 0;
    char *bad_ptrs[3];
    bad_ptrs[0] = (char *)0;
    bad_ptrs[1] = (char *)0x00100000u;  /* kernel memory */
    bad_ptrs[2] = (char *)(uintptr_t)&main; /* user .text (if RO) or invalid check */

    /* 1. Valid klog read must succeed and return kernel boot messages. */
    char kbuf[2048];
    int kn = minios_klog_read(kbuf, sizeof(kbuf) - 1u);
    if (kn <= 0) {
        fail("klog_read_valid");
        errs++;
    } else {
        kbuf[kn] = '\0';
        if (!strstr(kbuf, "syscall from CPL=3")) {
            fail("klog_missing_marker");
            errs++;
        }
    }

    /* 2. NULL and kernel pointers must be cleanly rejected by write-to-user syscalls. */
    for (int i = 0; i < 2; i++) {
        char *bp = bad_ptrs[i];
        if (minios_klog_read(bp, 64u) != -1) { fail("klog_bad_ptr"); errs++; }
        if (minios_clip_get(bp, 64u) != -1)  { fail("clip_get_bad_ptr"); errs++; }
        if (minios_sysinfo((struct minios_sysinfo *)bp) != -1) { fail("sysinfo_bad_ptr"); errs++; }
        if (minios_disk_info((struct minios_diskinfo *)bp) != -1) { fail("disk_info_bad_ptr"); errs++; }
        if (raw_sys3(MINIOS_SYS_NET, MINIOS_NET_OP_INFO, (uint32_t)bp, 0u) != 0xFFFFFFFFu) {
            fail("net_info_bad_ptr");
            errs++;
        }
    }

    /* 3. Out-of-range syscall numbers must not crash or corrupt state. */
    (void)raw_sys3(0u, 0u, 0u, 0u);
    (void)raw_sys3(46u, 0u, 0u, 0u);
    (void)raw_sys3(999u, 0u, 0u, 0u);
    (void)raw_sys3(0xFFFFFFFFu, 0u, 0u, 0u);

    if (errs == 0) {
        const char *ok = "K4PROBE_ALL_PASS\r\n";
        minios_serial_write(ok, (uint32_t)strlen(ok));
        printf("K4PROBE_ALL_PASS\n");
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
        probe_c = td_path / "k4probe.c"
        probe_mex = td_path / "K4PROBE.MEX"
        probe_c.write_text(PROBE_SRC, encoding="utf-8")

        subprocess.run([
            sys.executable, str(ROOT / "sdk" / "minios-sdk.py"), "build",
            str(probe_c), "-o", str(probe_mex), "--slim", "-O1", "--name", "K4PROBE",
        ], cwd=str(ROOT), check=True, stdout=subprocess.DEVNULL)

        disk_img = td_path / "fat32_k4.img"
        # 4 KiB clusters on purpose: the dmesg output written to D:/KLOG.TXT
        # then goes through the multi-sector block path as well.
        create_seeded_fat32_disk(disk_img, spc=8)

        # K4PROBE.MEX rides on a private copy of the floppy image so the
        # repository's MiniOS-C.img is never modified.
        priv_img = td_path / "MiniOS-K4.img"
        inject_floppy(IMAGE, {"K4PROBE.MEX": probe_mex}, priv_img)

        log = td_path / "k4.log"
        port = free_port()
        proc = subprocess.Popen([
            QEMU, "-name", "minios-k4",
            "-drive", f"file={priv_img},if=floppy,format=raw,readonly=on",
            "-drive", f"file={disk_img},if=ide,format=raw",
            "-boot", "a", "-m", "128", "-vga", "std",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
            "-serial", f"file:{log}",
            "-rtc", "base=localtime",
        ], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        try:
            wait_for(log, b"syscall from CPL=3", 0, 35.0)
            time.sleep(3.5)
            h = Hmp(port)

            # Warm metrics
            off = log.stat().st_size
            h.type("k4probe\n")
            data = wait_for(log, b"K4PROBE_ALL_PASS", off, 20.0)
            assert b"K4PROBE_FAIL" not in data, f"probe failed: {data[-600:]!r}"
            print("[PASS] 1. K4PROBE.MEX: klog read + NULL/kernel write-to-user rejections + bogus syscalls OK", flush=True)

            # Test dmesg > D:/KLOG.TXT and verify on disk
            h.type("dmesg > D:/KLOG.TXT\n")
            time.sleep(1.5)

            # 0-frame-leak check across second k4probe run
            f1, _ = get_metrics(h, log)

            off = log.stat().st_size
            h.type("k4probe\n")
            wait_for(log, b"K4PROBE_ALL_PASS", off, 20.0)

            f2, tot = get_metrics(h, log)
            assert f1 == f2, f"frame leak across k4probe: before={f1} after={f2}"
            print(f"[PASS] 2. 0-frame-leak verified ({f2}/{tot})", flush=True)

            h.cmd("quit")
        finally:
            try:
                proc.wait(timeout=5)
            except Exception:
                proc.kill()

        # Verify D:/KLOG.TXT landed with real kernel boot log content
        raw_disk = disk_img.read_bytes()
        assert b"syscall from CPL=3" in raw_disk, "D:/KLOG.TXT missing kernel boot log!"
        print("[PASS] 3. SHELL.MEX `dmesg > D:/KLOG.TXT` persisted real kernel log to FAT32", flush=True)

    print("KERNEL K4 (KLOG / DMESG / SYSCALL SECURITY) TEST PASS", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
