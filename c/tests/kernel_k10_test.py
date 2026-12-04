#!/usr/bin/env python3
"""Phase K10 unified VFS, MicroPython minios.diskinfo(vol)/df, and headless FILES.MEX multi-drive test.

Verifies on MiniOS-C.img in headless QEMU with two simultaneous block devices
(IDE ATA -> D: with spc=8, and NVMe -> E: with spc=4):
  1. Boot log mounts both D: (ATA) and E: (NVME).
  2. MicroPython K10PY.PY verifies:
     - minios.diskinfo(0) (D: 4096B cluster) and minios.diskinfo(1) (E: 2048B cluster)
     - minios.diskinfo(2) unmounted and minios.diskinfo(4) / minios.diskinfo(-1) -> None
     - Unified VFS file write/read/stat/remove across C: (RAMFS), D: (FAT32), and E: (FAT32)
  3. SHELL.MEX `df > D:/K10DF.TXT` outputs C:, D:, and E: volume lines.
  4. Headless FILES.MEX multi-drive UI & live interaction:
     - Launches on C: and on E:/, asserts per-button toolbar ROI deltas:
       C: button highlight changes, D: button stays inactive, E: button highlights,
       and FAT32-only Mkdir toolbar region changes.
     - Clicks the D: toolbar button with the PS/2 mouse while on E:/, asserting
       D: highlights, E: unhighlights, C: stays inactive, and the file list updates.
     - Closes cleanly via Ctrl+Q and leaks 0 physical frames across both sessions.

Run:
    python3 c/tests/kernel_k10_test.py
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from PIL import Image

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


def wait_token(log: Path, offset: int, ok_tok: bytes, fail_tok: bytes, timeout: float) -> bytes:
    deadline = time.time() + timeout
    data = b""
    while time.time() < deadline:
        data = log.read_bytes()[offset:]
        if ok_tok in data or fail_tok in data:
            return data
        time.sleep(0.2)
    raise AssertionError(f"timed out waiting for {ok_tok!r}; got: {data[-400:]!r}")


def screendump(h: Hmp, dst: Path) -> Image.Image:
    if dst.exists():
        dst.unlink()
    h.cmd(f"screendump {dst}")
    deadline = time.time() + 10.0
    while time.time() < deadline:
        if dst.exists() and dst.stat().st_size > 64:
            time.sleep(0.1)
            return Image.open(dst).convert("RGB")
        time.sleep(0.1)
    raise AssertionError(f"screendump did not produce {dst}")


def roi_diff_count(a: Image.Image, b: Image.Image, rect: tuple[int, int, int, int] | None = None) -> int:
    assert a.size == b.size, f"size mismatch: {a.size} vs {b.size}"
    if rect is not None:
        x, y, w, h = rect
        a = a.crop((x, y, x + w, y + h))
        b = b.crop((x, y, x + w, y + h))
    ba = a.tobytes()
    bb = b.tobytes()
    diff = 0
    for i in range(0, len(ba), 3):
        if ba[i] != bb[i] or ba[i + 1] != bb[i + 1] or ba[i + 2] != bb[i + 2]:
            diff += 1
    return diff


def mouse_move_to(h: Hmp, x: int, y: int, chunk: int = 60) -> None:
    """Reset PS/2 cursor to (0, 0) then push to absolute screen coordinate (x, y)."""
    for _ in range(40):
        h.cmd(f"mouse_move {-chunk} {-chunk}")
    cx, cy = 0, 0
    while cx < x or cy < y:
        dx = min(chunk, x - cx)
        dy = min(chunk, y - cy)
        h.cmd(f"mouse_move {dx} {dy}")
        cx += dx
        cy += dy
    time.sleep(0.05)


def mouse_click(h: Hmp, x: int, y: int, settle: float = 0.6) -> None:
    mouse_move_to(h, x, y)
    h.cmd("mouse_button 1")
    time.sleep(0.06)
    h.cmd("mouse_button 0")
    time.sleep(settle)


def files_client_origin(scr_w: int, img_term: Image.Image, img_files: Image.Image) -> tuple[int, int]:
    """Derive FILES.MEX client-area (cx, cy) from gui.c canvas slot placement."""
    ui_hi = scr_w >= 800
    title_h = 32 if ui_hi else 16
    best_slot = 0
    best_diff = -1
    for slot in range(4):
        wx = (180 + slot * 28) if ui_hi else ((120 + slot * 24) if scr_w >= 640 else (50 + slot * 8))
        wy = (72 + slot * 26) if ui_hi else ((34 + slot * 22) if scr_w >= 640 else (30 + slot * 6))
        d = roi_diff_count(img_term, img_files, (wx + 2, wy + title_h, 580, 380))
        if d > best_diff:
            best_diff = d
            best_slot = slot
    wx = (180 + best_slot * 28) if ui_hi else ((120 + best_slot * 24) if scr_w >= 640 else (50 + best_slot * 8))
    wy = (72 + best_slot * 26) if ui_hi else ((34 + best_slot * 22) if scr_w >= 640 else (30 + best_slot * 6))
    return (wx + 2, wy + title_h)


K10_PY_SRC = """import os
import minios

def fail(msg):
    minios.serial_write(("K10PY_FAIL: " + msg + "\\r\\n").encode())

errs = 0

d0 = minios.diskinfo(0)
if not d0 or d0[0] != 1 or d0[1] != 1 or d0[3] <= 0 or d0[5] != 4096:
    fail("diskinfo0=" + repr(d0))
    errs += 1

d1 = minios.diskinfo(1)
if not d1 or d1[0] != 1 or d1[1] != 1 or d1[3] <= 0 or d1[5] != 2048:
    fail("diskinfo1=" + repr(d1))
    errs += 1

d2 = minios.diskinfo(2)
if not d2 or d2[1] != 0:
    fail("diskinfo2=" + repr(d2))
    errs += 1

if minios.diskinfo(4) is not None or minios.diskinfo(-1) is not None:
    fail("diskinfo_oob")
    errs += 1

# Unified VFS write/read/stat/remove across C: (RAMFS), D: (FAT32), E: (FAT32)
for path, payload in (
    ("C:K10RAM.TXT", b"VFS_C_RAMFS_OK"),
    ("D:/K10D.TXT", b"VFS_D_ATA_OK"),
    ("E:/K10E.TXT", b"VFS_E_NVME_OK"),
):
    f = open(path, "wb")
    f.write(payload)
    f.close()
    f = open(path, "rb")
    got = f.read()
    f.close()
    st = os.stat(path)
    if got != payload or st[6] != len(payload):
        fail("vfs_rw_" + path)
        errs += 1
    os.remove(path)

if errs == 0:
    minios.serial_write(b"K10PY_ALL_PASS\\r\\n")
"""


def main() -> int:
    if not IMAGE.exists() or IMAGE.stat().st_size != 1_474_560:
        raise SystemExit(f"bad MiniOS-C.img: {IMAGE}")

    with tempfile.TemporaryDirectory() as td:
        td_path = Path(td)
        py_src = td_path / "K10PY.PY"
        py_src.write_text(K10_PY_SRC, encoding="utf-8", newline="\n")

        disk_d = td_path / "disk_d_ata.img"
        disk_e = td_path / "disk_e_nvme.img"
        create_seeded_fat32_disk(disk_d, spc=8)
        create_seeded_fat32_disk(disk_e, spc=4)

        priv_img = td_path / "MiniOS-K10.img"
        inject_floppy(IMAGE, {"K10PY.PY": py_src}, priv_img)

        log = td_path / "k10.log"
        port = free_port()
        proc = subprocess.Popen([
            QEMU, "-name", "minios-k10",
            "-drive", f"file={priv_img},if=floppy,format=raw,readonly=on",
            "-drive", f"file={disk_d},if=ide,format=raw",
            "-drive", f"file={disk_e},if=none,id=nvme0,format=raw",
            "-device", "nvme,serial=K10NVME1,drive=nvme0",
            "-boot", "a", "-m", "128", "-vga", "std",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
            "-serial", f"file:{log}",
            "-rtc", "base=localtime",
        ], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        try:
            boot_log = wait_for(log, b"syscall from CPL=3", 0, 35.0)
            assert b"[blk] mounted D: (ATA)" in boot_log, f"missing D: mount: {boot_log[:800]!r}"
            assert b"[blk] mounted E: (NVME)" in boot_log, f"missing E: mount: {boot_log[:800]!r}"
            print("[PASS] 1. Kernel mounted D: (ATA) and E: (NVME) simultaneously", flush=True)

            time.sleep(3.5)
            h = Hmp(port)

            # 2. MicroPython minios.diskinfo(vol) + unified VFS C:/D:/E: check
            off = log.stat().st_size
            h.type("py K10PY.PY\n")
            data = wait_token(log, off, b"K10PY_ALL_PASS", b"K10PY_FAIL", 30.0)
            assert b"K10PY_FAIL" not in data, f"K10PY failed: {data[-500:]!r}"
            print("[PASS] 2. MicroPython minios.diskinfo(vol) & unified VFS C:/D:/E: OK", flush=True)

            # 3. Multi-volume `df` output check via redirection to D:/K10DF.TXT
            h.type("df > D:/K10DF.TXT\n")
            time.sleep(3.0)
            h.type("sync\n")
            time.sleep(1.0)
            d_bytes = disk_d.read_bytes()
            assert b"C: RAMFS/frame pool:" in d_bytes, "df output missing C: line on D:/K10DF.TXT"
            assert b"D: FAT32 " in d_bytes, "df output missing D: FAT32 line on D:/K10DF.TXT"
            assert b"E: FAT32 " in d_bytes, "df output missing E: FAT32 line on D:/K10DF.TXT"
            assert b"4096B cluster" in d_bytes, "df output missing D: 4096B cluster"
            assert b"2048B cluster" in d_bytes, "df output missing E: 2048B cluster"
            print("[PASS] 3. Multi-volume `df` lists C:, D: (4096B), and E: (2048B)", flush=True)

            # 4. Headless FILES.MEX multi-drive toolbar ROI + mouse-click drive switch + 0-frame-leak
            f1, tot = get_metrics(h, log)
            # Park cursor away from FILES.MEX toolbar so hover/cursor pixels never pollute ROIs
            mouse_move_to(h, 4, 4)
            img_term = screendump(h, td_path / "term.ppm")

            h.type("files\n")
            time.sleep(2.5)
            img_files_c = screendump(h, td_path / "files_c.ppm")
            diff_c = roi_diff_count(img_term, img_files_c)
            assert diff_c > 5000, f"FILES.MEX (C:) did not visually render (diff={diff_c})"

            cx, cy = files_client_origin(img_files_c.width, img_term, img_files_c)
            # Toolbar button ROIs from sdk/apps/files/main.c (MENU_H=22, ty=25, h=22, bx=6 step 33)
            roi_btn_c = (cx + 6, cy + 25, 30, 22)
            roi_btn_d = (cx + 39, cy + 25, 30, 22)
            roi_btn_e = (cx + 72, cy + 25, 30, 22)
            roi_mkdir_bar = (cx + 193, cy + 25, 168, 22)
            roi_file_list = (cx + 10, cy + 95, 280, 240)

            h.key("ctrl-q")
            time.sleep(1.5)

            h.type("files E:/\n")
            time.sleep(2.5)
            files_e_ppm = td_path / "files_e.ppm"
            img_files_e = screendump(h, files_e_ppm)

            dc = roi_diff_count(img_files_c, img_files_e, roi_btn_c)
            dd = roi_diff_count(img_files_c, img_files_e, roi_btn_d)
            de = roi_diff_count(img_files_c, img_files_e, roi_btn_e)
            dm = roi_diff_count(img_files_c, img_files_e, roi_mkdir_bar)
            assert dc > 50, f"C: button highlight did not change C:->E: (diff={dc})"
            assert dd == 0, f"D: button unexpectedly changed between C: and E: (diff={dd})"
            assert de > 50, f"E: button did not highlight on files E:/ (diff={de})"
            assert dm > 200, f"FAT32-only Mkdir toolbar region did not change C:->E: (diff={dm})"

            shots_dir = ROOT / "screenshots"
            shots_dir.mkdir(exist_ok=True)
            shutil.copy2(files_e_ppm, shots_dir / "k10_files_multidrive.ppm")

            # Live mouse click on D: toolbar button (center of roi_btn_d) -> park cursor -> verify switch
            mouse_click(h, roi_btn_d[0] + 15, roi_btn_d[1] + 11, settle=1.0)
            mouse_move_to(h, 4, 4)
            time.sleep(0.3)
            img_files_d = screendump(h, td_path / "files_d.ppm")

            d_btn_c = roi_diff_count(img_files_e, img_files_d, roi_btn_c)
            d_btn_d = roi_diff_count(img_files_e, img_files_d, roi_btn_d)
            d_btn_e = roi_diff_count(img_files_e, img_files_d, roi_btn_e)
            d_list = roi_diff_count(img_files_e, img_files_d, roi_file_list)
            assert d_btn_c == 0, f"C: button unexpectedly changed on E:->D: click (diff={d_btn_c})"
            assert d_btn_d > 50, f"D: button did not highlight after click (diff={d_btn_d})"
            assert d_btn_e > 50, f"E: button did not unhighlight after click to D: (diff={d_btn_e})"
            assert d_list > 100, f"File list did not reload after clicking D: (diff={d_list})"

            h.key("ctrl-q")
            time.sleep(1.5)

            f2, tot2 = get_metrics(h, log)
            assert f1 == f2, f"frame leak across FILES.MEX C:/E:/D: sessions: before={f1} after={f2}"
            print(
                f"[PASS] 4. Headless FILES.MEX toolbar ROIs (C={dc},D={dd},E={de},Mkdir={dm}) "
                f"& live mouse click E:->D: (D={d_btn_d},E={d_btn_e},list={d_list}) "
                f"& Ctrl+Q 0-leak ({f2}/{tot2}) OK",
                flush=True,
            )

            h.cmd("quit")
        finally:
            try:
                proc.terminate()
                proc.wait(timeout=5)
            except Exception:
                try:
                    proc.kill()
                except Exception:
                    pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
