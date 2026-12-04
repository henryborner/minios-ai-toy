#!/usr/bin/env python3
"""Phase K6 simultaneous multi-disk FAT32 mount (D: + E:) & cross-volume safety test.

Verifies on MiniOS-C.img in headless QEMU with two simultaneous block devices
(IDE ATA -> D: with spc=8, and NVMe -> E: with spc=4):
  1. Boot log mounts both D: (ATA) and E: (NVME).
  2. K6PROBE.MEX keeps files open on D: and E: simultaneously, writes/reads
     interleaved payloads, verifies cache/device isolation, rejects cross-volume
     rename (`D:/...` -> `E:/...`) and unmounted drive access (`F:/...`), and
     verifies intra-volume rename on E:.
  3. SHELL.MEX `cat D:/K6_D.TXT > E:/FROM_D.TXT` copies across volumes cleanly.
  4. 0-frame-leak across repeated probe runs, and both disk images contain the
     persisted payloads without cross-contamination.

Run:
    python3 c/tests/kernel_k6_test.py
"""

from __future__ import annotations

import os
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


def wait_probe(log: Path, offset: int, timeout: float) -> bytes:
    """Wait for either probe verdict.

    Waiting only for the PASS marker means a failing probe costs a full
    timeout before the assertion fires, which is exactly what happened on CI:
    the guest had already printed K6PROBE_FAIL and the runner sat there for
    20 more seconds.
    """
    deadline = time.time() + timeout
    data = b""
    while time.time() < deadline:
        data = log.read_bytes()[offset:]
        if b"K6PROBE_ALL_PASS" in data or b"K6PROBE_FAIL" in data:
            return data
        time.sleep(0.2)
    raise AssertionError(f"probe produced no verdict in {timeout:.0f}s; got: {data[-400:]!r}")

PROBE_SRC = r"""
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <minios.h>

static void log_str(const char *s) {
    minios_serial_write(s, (uint32_t)strlen(s));
}

static void fail(const char *msg) {
    log_str("K6PROBE_FAIL: ");
    log_str(msg);
    log_str("\r\n");
}

int main(void) {
    int errs = 0;

    /* 1. Open/create files on D: and E: simultaneously (interleaved FDs). */
    FILE *fd = fopen("D:/K6_D.TXT", "wb");
    FILE *fe = fopen("E:/K6_E.TXT", "wb");
    if (!fd || !fe) {
        fail("open_both_write");
        if (fd) fclose(fd);
        if (fe) fclose(fe);
        return 1;
    }
    const char *msg_d = "ALPHA_ON_DRIVE_D_VOLUME_0\n";
    const char *msg_e = "OMEGA_ON_DRIVE_E_VOLUME_1\n";
    fwrite(msg_d, 1, strlen(msg_d), fd);
    fwrite(msg_e, 1, strlen(msg_e), fe);
    fclose(fd);
    fclose(fe);

    /* 2. Read back both simultaneously and verify no cache/device mixup. */
    fd = fopen("D:/K6_D.TXT", "rb");
    fe = fopen("E:/K6_E.TXT", "rb");
    if (!fd || !fe) {
        fail("open_both_read");
        if (fd) fclose(fd);
        if (fe) fclose(fe);
        return 1;
    }
    char bd[64], be[64];
    size_t nd = fread(bd, 1, sizeof(bd) - 1, fd);
    size_t ne = fread(be, 1, sizeof(be) - 1, fe);
    bd[nd] = '\0';
    be[ne] = '\0';
    fclose(fd);
    fclose(fe);
    if (strcmp(bd, msg_d) != 0) { fail("read_d_mismatch"); errs++; }
    if (strcmp(be, msg_e) != 0) { fail("read_e_mismatch"); errs++; }

    /* 3. Kernel SYS_RENAME (40) must reject cross-volume rename; intra-volume E: rename succeeds. */
    uint32_t rret;
    __asm__ __volatile__("int $0x80"
                         : "=a"(rret)
                         : "a"(40u), "b"((uint32_t)"D:/K6_D.TXT"), "c"((uint32_t)"E:/CROSS.TXT")
                         : "memory", "cc");
    if (rret == 0u) {
        fail("cross_vol_rename_allowed");
        errs++;
    }
    if (rename("E:/K6_E.TXT", "E:/K6_E2.TXT") != 0) {
        /* Diagnostics, all through the serial log so CI shows them: is the
         * source still there, does an ordinary D: rename work, and does
         * repeating the raw syscall succeed (transient vs permanent)? */
        struct minios_stat st_old, st_new;
        int have_old = minios_stat("E:/K6_E.TXT", &st_old);
        int have_new = minios_stat("E:/K6_E2.TXT", &st_new);
        uint32_t raw_retry, raw_d;
        __asm__ __volatile__("int $0x80"
                             : "=a"(raw_retry)
                             : "a"(40u), "b"((uint32_t)"E:/K6_E.TXT"),
                               "c"((uint32_t)"E:/K6_E2.TXT")
                             : "memory", "cc");
        __asm__ __volatile__("int $0x80"
                             : "=a"(raw_d)
                             : "a"(40u), "b"((uint32_t)"D:/K6_D.TXT"),
                               "c"((uint32_t)"D:/K6_D2.TXT")
                             : "memory", "cc");
        char dbg[96];
        int dp = 0;
        const char *p = "K6DIAG stat_old=";
        while (*p) dbg[dp++] = *p++;
        dbg[dp++] = (char)('0' + (have_old < 0 ? 9 : have_old));
        p = " stat_new=";
        while (*p) dbg[dp++] = *p++;
        dbg[dp++] = (char)('0' + (have_new < 0 ? 9 : have_new));
        p = " retry=";
        while (*p) dbg[dp++] = *p++;
        for (int sh = 28; sh >= 0; sh -= 4) {
            unsigned int nib = (raw_retry >> sh) & 15u;
            dbg[dp++] = (char)(nib < 10u ? ('0' + nib) : ('a' + nib - 10u));
        }
        p = " d_rename=";
        while (*p) dbg[dp++] = *p++;
        for (int sh = 28; sh >= 0; sh -= 4) {
            unsigned int nib = (raw_d >> sh) & 15u;
            dbg[dp++] = (char)(nib < 10u ? ('0' + nib) : ('a' + nib - 10u));
        }
        dbg[dp++] = '\r';
        dbg[dp++] = '\n';
        dbg[dp] = '\0';
        log_str(dbg);
        fail("intra_vol_e_rename");
        errs++;
    }

    /* 4. Unmounted drive F: must fail cleanly. */
    FILE *ff = fopen("F:/NOPE.TXT", "rb");
    if (ff != NULL) {
        fclose(ff);
        fail("unmounted_f_opened");
        errs++;
    }

    /* 5. Per-volume disk_info_vol (SYS_SYS_CTL op 14) + boundary checks. */
    struct minios_diskinfo di0, di1, di2;
    if (minios_disk_info_vol(0u, &di0) != 0 || !di0.present || !di0.mounted ||
        di0.cluster_bytes != 4096u) {
        fail("disk_info_vol0");
        errs++;
    }
    if (minios_disk_info_vol(1u, &di1) != 0 || !di1.present || !di1.mounted ||
        di1.cluster_bytes != 2048u) {
        fail("disk_info_vol1");
        errs++;
    }
    if (minios_disk_info_vol(2u, &di2) != 0 || di2.mounted != 0u) {
        fail("disk_info_vol2_unmounted");
        errs++;
    }
    if (minios_disk_info_vol(4u, &di2) != -1) {
        fail("disk_info_vol_oob");
        errs++;
    }
    if (minios_disk_info_vol(0u, (struct minios_diskinfo *)0) != -1 ||
        minios_disk_info_vol(0u, (struct minios_diskinfo *)0x00100000u) != -1) {
        fail("disk_info_vol_bad_ptr");
        errs++;
    }

    if (errs == 0) {
        log_str("K6PROBE_ALL_PASS\r\n");
        printf("K6PROBE_ALL_PASS\n");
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
        probe_c = td_path / "k6probe.c"
        probe_mex = td_path / "K6PROBE.MEX"
        probe_c.write_text(PROBE_SRC, encoding="utf-8")

        subprocess.run([
            sys.executable, str(ROOT / "sdk" / "minios-sdk.py"), "build",
            str(probe_c), "-o", str(probe_mex), "--slim", "-O1", "--name", "K6PROBE",
        ], cwd=str(ROOT), check=True, stdout=subprocess.DEVNULL)

        disk_d = td_path / "disk_d_ata.img"
        disk_e = td_path / "disk_e_nvme.img"
        create_seeded_fat32_disk(disk_d, spc=8)
        create_seeded_fat32_disk(disk_e, spc=4)

        priv_img = td_path / "MiniOS-K6.img"
        inject_floppy(IMAGE, {"K6PROBE.MEX": probe_mex}, priv_img)

        log = td_path / "k6.log"
        port = free_port()
        proc = subprocess.Popen([
            QEMU, "-name", "minios-k6",
            "-drive", f"file={priv_img},if=floppy,format=raw,readonly=on",
            "-drive", f"file={disk_d},if=ide,format=raw",
            "-drive", f"file={disk_e},if=none,id=nvme0,format=raw",
            "-device", "nvme,serial=K6NVME01,drive=nvme0",
            "-boot", "a", "-m", "128", "-vga", "std",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
            "-serial", f"file:{log}",
            "-rtc", "base=localtime",
        ], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        try:
            boot_log = wait_for(log, b"syscall from CPL=3", 0, 35.0)
            assert b"[blk] mounted D: (ATA)" in boot_log, f"missing D: ATA mount in log: {boot_log[:800]!r}"
            assert b"[blk] mounted E: (NVME)" in boot_log, f"missing E: NVME mount in log: {boot_log[:800]!r}"
            print("[PASS] 1. Kernel mounted D: (ATA) and E: (NVME) simultaneously", flush=True)

            time.sleep(3.5)
            h = Hmp(port)

            off = log.stat().st_size
            h.type("k6probe\n")
            data = wait_probe(log, off, 60.0)
            assert b"K6PROBE_FAIL" not in data, f"probe failed: {data[-600:]!r}"
            print("[PASS] 2. K6PROBE.MEX: interleaved D:/E: R/W, cross-vol rename reject, F: reject OK", flush=True)

            # Shell cross-volume copy, E: drive switch + mkdir/cd, and multi-vol hdinfo
            h.type("cat D:/K6_D.TXT > E:/FROM_D.TXT\n")
            time.sleep(1.0)
            h.type("E:\n")
            time.sleep(0.5)
            h.type("mkdir SUB\n")
            time.sleep(0.8)
            h.type("cd SUB\n")
            time.sleep(0.5)
            h.type("echo K7_SUB_OK > F.TXT\n")
            time.sleep(0.8)
            h.type("C:\n")
            time.sleep(0.5)
            h.type("hdinfo > D:/HDINFO.TXT\n")
            time.sleep(1.0)
            h.type("sync\n")
            time.sleep(1.5)

            # 0-frame-leak across second k6probe run
            f1, _ = get_metrics(h, log)
            off = log.stat().st_size
            h.type("k6probe\n")
            wait_probe(log, off, 60.0)
            f2, tot = get_metrics(h, log)
            assert f1 == f2, f"frame leak across k6probe: before={f1} after={f2}"
            print(f"[PASS] 3. 0-frame-leak verified ({f2}/{tot})", flush=True)

            h.cmd("quit")
        finally:
            try:
                proc.wait(timeout=5)
            except Exception:
                proc.kill()

        raw_d = disk_d.read_bytes()
        raw_e = disk_e.read_bytes()
        assert b"ALPHA_ON_DRIVE_D_VOLUME_0" in raw_d, "D: missing ALPHA_ON_DRIVE_D_VOLUME_0!"
        assert b"OMEGA_ON_DRIVE_E_VOLUME_1" in raw_e, "E: missing OMEGA_ON_DRIVE_E_VOLUME_1!"
        assert b"ALPHA_ON_DRIVE_D_VOLUME_0" in raw_e, "E: missing cross-volume copy FROM_D.TXT!"
        assert b"OMEGA_ON_DRIVE_E_VOLUME_1" not in raw_d, "D: contaminated by E: data!"
        assert b"K7_SUB_OK" in raw_e, "E:/SUB/F.TXT missing after E: + mkdir + cd!"
        assert b"FAT32 D: mounted" in raw_d and b"cluster=4096 B" in raw_d, "D:/HDINFO.TXT missing D: info!"
        assert b"FAT32 E: mounted" in raw_d and b"cluster=2048 B" in raw_d, "D:/HDINFO.TXT missing E: info!"
        print("[PASS] 4. Independent ATA (D:) & NVMe (E:) persistence + E: shell + multi-vol hdinfo verified", flush=True)

    print("KERNEL K6 (MULTI-DISK SIMULTANEOUS MOUNT) TEST PASS", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
