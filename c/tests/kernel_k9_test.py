#!/usr/bin/env python3
"""Phase K9 structured kernel errno propagation (SYS_SYS_CTL op 15 + C errno) test.

Verifies on MiniOS-C.img in headless QEMU:
  1. `fopen("D:/NO_SUCH_FILE.TXT", "rb")` sets `errno == ENOENT` (2).
  2. `fopen("F:/NO_DRIVE.TXT", "rb")` sets `errno == ENODEV` (19).
  3. Duplicate `minios_mkdir("D:/K9DIR")` sets `minios_last_errno() == EEXIST` (17).
  4. `fopen("D:/K9DIR", "rb")` sets `errno == EISDIR` (21).
  5. `minios_mkdir("C:/NOPE")` sets `minios_last_errno() == EROFS` (30).
  6. Cross-volume `SYS_RENAME("D:/K9F.TXT", "C:/X.TXT")` sets `EXDEV` (18).
  7. Bad user pointer to `minios_klog_read` / `minios_uptime_us` sets `EFAULT` (14).
  8. Out-of-range syscall (999) sets `ENOSYS` (38).
  9. `read(99, buf, 4)` sets `errno == EBADF` (9).
 10. 0-frame-leak across repeated probe runs.

Run:
    python3 c/tests/kernel_k9_test.py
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
    deadline = time.time() + timeout
    data = b""
    while time.time() < deadline:
        data = log.read_bytes()[offset:]
        if b"K9PROBE_ALL_PASS" in data or b"K9PROBE_FAIL" in data:
            return data
        time.sleep(0.2)
    raise AssertionError(f"probe produced no verdict in {timeout:.0f}s; got: {data[-400:]!r}")


PROBE_SRC = r"""
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <minios.h>

static void log_str(const char *s) {
    minios_serial_write(s, (uint32_t)strlen(s));
}

static void fail(const char *msg, int got, int want) {
    char buf[96];
    snprintf(buf, sizeof(buf), "K9PROBE_FAIL: %s got=%d want=%d\r\n", msg, got, want);
    log_str(buf);
}

int main(void) {
    int errs = 0;

    /* 1. Missing file on mounted FAT32 -> ENOENT */
    errno = 0;
    FILE *f = fopen("D:/NO_SUCH_FILE.TXT", "rb");
    if (f != NULL || errno != ENOENT) {
        if (f) fclose(f);
        fail("enoent", errno, ENOENT);
        errs++;
    }

    /* 2. Unmounted FAT32 volume F: -> ENODEV */
    errno = 0;
    f = fopen("F:/NO_DRIVE.TXT", "rb");
    if (f != NULL || errno != ENODEV) {
        if (f) fclose(f);
        fail("enodev", errno, ENODEV);
        errs++;
    }

    /* 3. Duplicate mkdir -> EEXIST */
    (void)minios_mkdir("D:/K9DIR");
    if (minios_mkdir("D:/K9DIR") == 0 || minios_last_errno() != EEXIST) {
        fail("eexist", minios_last_errno(), EEXIST);
        errs++;
    }

    /* 4. Opening a directory as a file -> EISDIR */
    errno = 0;
    f = fopen("D:/K9DIR", "rb");
    if (f != NULL || errno != EISDIR) {
        if (f) fclose(f);
        fail("eisdir", errno, EISDIR);
        errs++;
    }

    /* 5. mkdir on read-only/flat C: -> EROFS */
    if (minios_mkdir("C:/NOPE") == 0 || minios_last_errno() != EROFS) {
        fail("erofs", minios_last_errno(), EROFS);
        errs++;
    }
    /* A drive letter that is not mounted must be ENODEV, not a silent trip
     * through the C: RAMFS mount (which used to report EROFS here). */
    if (minios_mkdir("H:/NOPE") == 0 || minios_last_errno() != ENODEV) {
        fail("enodev_mount", minios_last_errno(), ENODEV);
        errs++;
    }

    /* 6. Cross-volume SYS_RENAME -> EXDEV */
    uint32_t rret;
    __asm__ __volatile__("int $0x80"
                         : "=a"(rret)
                         : "a"(40u), "b"((uint32_t)"D:/K9F.TXT"), "c"((uint32_t)"C:/X.TXT")
                         : "memory", "cc");
    if (rret == 0u || minios_last_errno() != EXDEV) {
        fail("exdev", minios_last_errno(), EXDEV);
        errs++;
    }

    /* 7. Kernel pointer passed to write-to-user syscall -> EFAULT */
    if (minios_klog_read((char *)0x00100000u, 16u) != -1 || minios_last_errno() != EFAULT) {
        fail("efault_klog", minios_last_errno(), EFAULT);
        errs++;
    }
    if (minios_uptime_us((uint64_t *)0x00100000u) != -1 || minios_last_errno() != EFAULT) {
        fail("efault_uptime", minios_last_errno(), EFAULT);
        errs++;
    }

    /* 8. Unknown syscall number -> ENOSYS */
    __asm__ __volatile__("int $0x80"
                         : "=a"(rret)
                         : "a"(999u), "b"(0u)
                         : "memory", "cc");
    if (minios_last_errno() != ENOSYS) {
        fail("enosys", minios_last_errno(), ENOSYS);
        errs++;
    }

    /* 9. Bad file descriptor read -> EBADF */
    char tmp[8];
    errno = 0;
    if (read(99, tmp, sizeof(tmp)) != -1 || errno != EBADF) {
        fail("ebadf", errno, EBADF);
        errs++;
    }

    /* 9b. An out-of-range pipe id must be refused, not indexed: op 0 used to
     * read pipes[id] from Ring 3 with an id the caller chose. */
    /* minios_pipe is an inline in minios.h: it does not run through the libc
     * wrapper that copies the kernel errno into errno, so ask the kernel. */
    if (minios_pipe(MINIOS_PIPE_RESET, 99, NULL, 0) != -1 ||
        minios_last_errno() != EBADF) {
        fail("pipe_id_range", minios_last_errno(), EBADF);
        errs++;
    }

    /* 9c. spawn() must reject an unmapped name pointer without touching it.
     * The kernel used to test the string's contents (name_is_py) before
     * user_str_ok(), so a bad pointer became a Ring-0 page fault. */
    {
        struct minios_spawn_req sreq;
        sreq.name = (const char *)0xDEADB000u;
        sreq.argv = (const char **)0;
        sreq.argc = 0;
        sreq.console_id = -1;
        sreq.pipe_in = -1;
        sreq.pipe_out = -1;
        sreq.flags = 0;
        if (minios_spawn_ex(&sreq) != 0) {
            fail("spawn_bad_name_ptr", 1, 0);
            errs++;
        }
    }

    if (errs == 0) {
        log_str("K9PROBE_ALL_PASS\r\n");
        printf("K9PROBE_ALL_PASS\n");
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
        probe_c = td_path / "k9probe.c"
        probe_mex = td_path / "K9PROBE.MEX"
        probe_c.write_text(PROBE_SRC, encoding="utf-8")

        subprocess.run([
            sys.executable, str(ROOT / "sdk" / "minios-sdk.py"), "build",
            str(probe_c), "-o", str(probe_mex), "--slim", "-O1", "--name", "K9PROBE",
        ], cwd=str(ROOT), check=True, stdout=subprocess.DEVNULL)

        disk_img = td_path / "fat32_k9.img"
        create_seeded_fat32_disk(disk_img, spc=8)

        priv_img = td_path / "MiniOS-K9.img"
        inject_floppy(IMAGE, {"K9PROBE.MEX": probe_mex}, priv_img)

        log = td_path / "k9.log"
        port = free_port()
        proc = subprocess.Popen([
            QEMU, "-name", "minios-k9",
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

            off = log.stat().st_size
            h.type("k9probe\n")
            data = wait_probe(log, off, 30.0)
            assert b"K9PROBE_FAIL" not in data, f"probe failed: {data[-600:]!r}"
            print("[PASS] 1. K9PROBE.MEX: ENOENT/ENODEV/EEXIST/EISDIR/EROFS/EXDEV/EFAULT/ENOSYS/EBADF OK", flush=True)

            f1, _ = get_metrics(h, log)
            off = log.stat().st_size
            h.type("k9probe\n")
            data = wait_probe(log, off, 30.0)
            assert b"K9PROBE_FAIL" not in data, f"probe2 failed: {data[-600:]!r}"
            f2, tot = get_metrics(h, log)
            assert f1 == f2, f"frame leak across k9probe: before={f1} after={f2}"
            print(f"[PASS] 2. 0-frame-leak verified ({f2}/{tot})", flush=True)

            h.cmd("quit")
        finally:
            try:
                proc.wait(timeout=5)
            except Exception:
                proc.kill()

    print("KERNEL K9 (STRUCTURED ERRNO PROPAGATION) TEST PASS", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
