#!/usr/bin/env python3
"""Unattended real-hardware-grade MiniOS 2.0 test harness for 86Box (Windows).

100% original MIT code. See docs/86box-testing.zh-CN.md for design notes and
troubleshooting details.

Usage:
    python -u c/tests/run_86box.py --profile modern
    python -u c/tests/run_86box.py --profile legacy
"""
from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
import importlib.util
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib
from pathlib import Path

try:
    from PIL import Image
except ImportError:
    Image = None

REPO = Path(__file__).resolve().parents[2]
IMAGE = REPO / "MiniOS-C.img"
ISO = REPO / "MiniOS-C.iso"

PROFILES = {
    "legacy": {
        "machine": "vs440fx",
        "cpu_family": "pentiumpro",
        "cpu_multi": "3",
        "cpu_speed": 200000000,
        "mem_kb": 131072,          # 128 MB
        "gfxcard": "voodoo3_3k_pci",
        "hdd_cyls": 82,            # ~40 MB (< 528 MB -> pure CHS IDE)
        "desc": "1998 Intel VS440FX + Pentium Pro 200 + 128MB + Voodoo3 PCI (8bpp) + 40MB CHS IDE",
    },
    "modern": {
        "machine": "cairo5",
        "cpu_family": "celeron_mendocino",
        "cpu_multi": "8",
        "cpu_speed": 533333333,
        "mem_kb": 1572864,         # 1.5 GB -> exercises PAE HIGHMEM
        "gfxcard": "trio3d2x_agp",
        "hdd_cyls": 1200,          # ~619 MB (> 528 MB -> LBA28 IDE)
        "desc": "2001 MSI MS-6309 (VIA Pro133A) + Celeron 533 + 1.5GB PAE + S3 Trio3D AGP (32bpp) + 619MB LBA28 IDE",
    },
}

DEFAULT_AUTOEXEC = b"""import os, minios
def log(s):
    print(s)
    minios.serial_write(s + "\\n")

try:
    si = minios.sysinfo()
    vi = minios.video()
    log("[86box-test] sysinfo=" + repr(si))
    log("[86box-test] video=" + repr(vi))
    droot = sorted(os.listdir("D:/"))
    log("[86box-test] D:/=" + repr(droot))
    assert "Host Long Report v1.2.txt" in droot
    f = open("D:/Host Long Report v1.2.txt", "rb")
    hl = f.read()
    f.close()
    assert b"Host-seeded VFAT" in hl

    blk = bytes(((i * 53 + 17) & 255) for i in range(4096))
    f = open("D:/86Box MultiCluster LFN Test.bin", "wb")
    for _ in range(35):
        f.write(blk)
    f.close()
    f = open("D:/86Box MultiCluster LFN Test.bin", "rb")
    tot = 0
    while True:
        c = f.read(4096)
        if not c:
            break
        assert c == blk, "mismatch at " + str(tot)
        tot += len(c)
    f.close()
    assert tot == 35 * 4096
    log("[86box-test] 140KB write+verify OK: " + str(tot) + " B")

    try:
        os.mkdir("D:/86Box Test Project")
    except OSError:
        pass
    f = open("D:/86Box Test Project/Temp Old Name.txt", "wb")
    f.write(b"86Box real-hardware VFAT LFN + PAE verified!\\n")
    f.close()
    os.rename("D:/86Box Test Project/Temp Old Name.txt",
              "D:/86Box Test Project/Final Report v1.0.txt")
    f = open("D:/86Box Test Project/Final Report v1.0.txt", "rb")
    rd = f.read()
    f.close()
    assert b"VFAT LFN + PAE verified" in rd
    log("[86box-test] LFN rename + readback OK")

    big = bytearray(512 * 1024)
    for k in range(0, len(big), 4096):
        big[k] = (k >> 12) & 255
    assert big[512 * 1024 - 4096] == 127
    s = 0.0
    for k in range(1, 501):
        s += 1.0 / (k * k)
    log("[86box-test] PAE heap+FPU OK: sum=" + ("%.6f" % s))

    ft = minios.fdc_test(50)
    log("[86box-test] fdc_test=" + repr(ft))
    assert ft == 1

    pid = minios.spawn("BENCH.MEX")
    assert pid > 0
    rc = minios.wait(pid, 0)
    log("[86box-test] BENCH.MEX rc=" + str(rc))
    assert rc == 0
    log("[86box-test] 86BOX_ALL_PASS")
except Exception as e:
    log("[86box-test] FAIL " + repr(e))
"""


def find_86box(explicit: str | None) -> Path:
    candidates = []
    if explicit:
        candidates.append(Path(explicit))
    if os.environ.get("MINIOS_86BOX"):
        candidates.append(Path(os.environ["MINIOS_86BOX"]))
    which = shutil.which("86Box") or shutil.which("86Box.exe")
    if which:
        candidates.append(Path(which))
    candidates.extend([
        Path(r"E:\windows_old\86box\86Box.exe"),
        Path(r"C:\Program Files\86Box\86Box.exe"),
        Path(r"C:\Program Files (x86)\86Box\86Box.exe"),
    ])
    for c in candidates:
        if c.is_file():
            return c
    raise SystemExit("86Box.exe not found; pass --86box <path> or set MINIOS_86BOX")


def load_fat32_seeder():
    spec = importlib.util.spec_from_file_location("fat32_test", REPO / "c" / "tests" / "fat32_test.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod.create_seeded_fat32_disk


def inject_savefs_autoexec(floppy: Path, script_bytes: bytes) -> None:
    """Write a valid SaveFS MSV3 snapshot containing AUTOEXEC.PY into a floppy copy."""
    img = bytearray(floppy.read_bytes())
    assert len(img) == 1_474_560, f"unexpected floppy size {len(img)}"
    data_lba = 2561
    data_off = data_lba * 512
    nsecs = (len(script_bytes) + 511) // 512
    if nsecs > 129:
        raise ValueError("AUTOEXEC.PY exceeds SaveFS MSV3 129-sector limit")
    img[data_off:data_off + nsecs * 512] = script_bytes.ljust(nsecs * 512, b"\x00")
    data_crc = zlib.crc32(script_bytes) & 0xFFFFFFFF

    name16 = b"AUTOEXEC.PY".ljust(16, b"\x00")
    entry0 = struct.pack("<16sIII", name16, len(script_bytes), data_lba, data_crc)
    entries = entry0 + b"\x00" * (15 * 28)
    hdr_zero = struct.pack("<4sIII", b"MSV3", 1, 1, 0) + entries
    hdr_crc = zlib.crc32(hdr_zero) & 0xFFFFFFFF
    hdr = struct.pack("<4sIII", b"MSV3", 1, 1, hdr_crc) + entries
    assert len(hdr) == 464
    hdr_off = 2560 * 512
    img[hdr_off:hdr_off + 512] = hdr.ljust(512, b"\x00")
    floppy.write_bytes(img)


def prepare_vm(vm_dir: Path, prof: dict, pipe_name: str, script_bytes: bytes,
               media: str = "floppy") -> tuple[Path | None, Path | None]:
    vm_dir.mkdir(parents=True, exist_ok=True)
    floppy: Path | None = None
    hdd: Path | None = None

    if media == "floppy":
        floppy = vm_dir / "MiniOS-C.img"
        shutil.copy2(IMAGE, floppy)
        inject_savefs_autoexec(floppy, script_bytes)

        hdd = vm_dir / "fat32_hd.img"
        if hdd.exists():
            hdd.unlink()
        seed_fn = load_fat32_seeder()
        seed_fn(hdd)
        target_sz = 63 * 16 * prof["hdd_cyls"] * 512
        with hdd.open("r+b") as f:
            f.truncate(target_sz)

        storage_cfg = f"""[Storage controllers]
fdc = internal
hdc_1 = internal

[Floppy and CD-ROM drives]
fdd_01_type = 35_2hd
fdd_01_fn = {floppy.as_posix()}
fdd_01_turbo = 1
fdd_01_check_bpb = 0
fdd_02_type = none

[Hard disks]
hdd_01_fn = {hdd.as_posix()}
hdd_01_ide_channel = 0:0
hdd_01_parameters = 63, 16, {prof['hdd_cyls']}, 0, ide
hdd_01_speed = ramdisk
"""
    elif media == "hdd":
        iso_hdd = vm_dir / "MiniOS-C-hdd.img"
        raw = ISO.read_bytes()
        # Pad raw hybrid ISO up to cylinder boundary (63*16*512 = 516,096 B/cyl)
        cyl_bytes = 63 * 16 * 512
        cyls = max(2, (len(raw) + cyl_bytes - 1) // cyl_bytes)
        iso_hdd.write_bytes(raw + bytes(cyls * cyl_bytes - len(raw)))
        storage_cfg = f"""[Storage controllers]
fdc = internal
hdc_1 = internal

[Floppy and CD-ROM drives]
fdd_01_type = 35_2hd
fdd_02_type = none

[Hard disks]
hdd_01_fn = {iso_hdd.as_posix()}
hdd_01_ide_channel = 0:0
hdd_01_parameters = 63, 16, {cyls}, 0, ide
hdd_01_speed = ramdisk
"""
    else:
        iso_copy = vm_dir / "MiniOS-C.iso"
        shutil.copy2(ISO, iso_copy)
        storage_cfg = f"""[Storage controllers]
fdc = internal
hdc_1 = internal

[Floppy and CD-ROM drives]
fdd_01_type = 35_2hd
fdd_02_type = none
cdrom_01_speed = 24
cdrom_01_parameters = 1, atapi
cdrom_01_ide_channel = 1:0
cdrom_01_image_path = {iso_copy.as_posix()}
cdrom_01_type = 86BOX_CD-ROM_1.00
"""

    cfg = f"""[General]
emu_build_num = 8200
vid_renderer = qt_software
force_43 = 0

[Machine]
machine = {prof['machine']}
cpu_family = {prof['cpu_family']}
cpu_multi = {prof['cpu_multi']}
cpu_speed = {prof['cpu_speed']}
cpu_use_dynarec = 1
fpu_type = internal
mem_size = {prof['mem_kb']}
time_sync = local

[Video]
gfxcard = {prof['gfxcard']}

[Input devices]
keyboard_type = keyboard_ps2
mouse_type = ps2

[Ports (COM & LPT)]
serial1_enabled = 1
serial1_passthrough_enabled = 1
serial2_enabled = 0

[Serial Passthrough Device #1]
mode = 0
named_pipe = {pipe_name}
baudrate = 115200
data_bits = 8
stop_bits = 1

{storage_cfg}"""
    (vm_dir / "86box.cfg").write_text(cfg, encoding="utf-8")
    return floppy, hdd


if os.name == "nt":
    try:
        ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    except Exception:
        try:
            ctypes.windll.user32.SetProcessDPIAware()
        except Exception:
            pass
    user32 = ctypes.windll.user32
    gdi32 = ctypes.windll.gdi32

    class BITMAPINFOHEADER(ctypes.Structure):
        _fields_ = [
            ("biSize", wintypes.DWORD), ("biWidth", wintypes.LONG),
            ("biHeight", wintypes.LONG), ("biPlanes", wintypes.WORD),
            ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
            ("biSizeImage", wintypes.DWORD), ("biXPelsPerMeter", wintypes.LONG),
            ("biYPelsPerMeter", wintypes.LONG), ("biClrUsed", wintypes.DWORD),
            ("biClrImportant", wintypes.DWORD),
        ]

    def find_hwnd_for_pid(pid: int) -> int:
        found = []
        EnumProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

        def cb(hwnd, _lp):
            if not user32.IsWindowVisible(hwnd):
                return True
            wpid = wintypes.DWORD()
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(wpid))
            if wpid.value == pid:
                rect = wintypes.RECT()
                user32.GetWindowRect(hwnd, ctypes.byref(rect))
                w, h = rect.right - rect.left, rect.bottom - rect.top
                if w > 200 and h > 150:
                    found.append((w * h, hwnd))
            return True

        user32.EnumWindows(EnumProc(cb), 0)
        if not found:
            return 0
        found.sort(reverse=True)
        return found[0][1]

    def capture_window(hwnd: int, out_png: Path) -> tuple[int, int] | None:
        if Image is None:
            return None
        rect = wintypes.RECT()
        if not user32.GetWindowRect(hwnd, ctypes.byref(rect)):
            return None
        w, h = rect.right - rect.left, rect.bottom - rect.top
        if w <= 0 or h <= 0:
            return None
        hdc_win = user32.GetWindowDC(hwnd)
        hdc_mem = gdi32.CreateCompatibleDC(hdc_win)
        hbmp = gdi32.CreateCompatibleBitmap(hdc_win, w, h)
        old = gdi32.SelectObject(hdc_mem, hbmp)
        if not user32.PrintWindow(hwnd, hdc_mem, 2):
            user32.PrintWindow(hwnd, hdc_mem, 0)
        bmi = BITMAPINFOHEADER()
        bmi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
        bmi.biWidth, bmi.biHeight = w, -h
        bmi.biPlanes, bmi.biBitCount, bmi.biCompression = 1, 32, 0
        buf = ctypes.create_string_buffer(w * h * 4)
        gdi32.GetDIBits(hdc_mem, hbmp, 0, h, buf, ctypes.byref(bmi), 0)
        gdi32.SelectObject(hdc_mem, old)
        gdi32.DeleteObject(hbmp)
        gdi32.DeleteDC(hdc_mem)
        user32.ReleaseDC(hwnd, hdc_win)
        Image.frombuffer("RGBA", (w, h), buf, "raw", "BGRA", 0, 1).convert("RGB").save(out_png)
        return (w, h)


def pipe_reader(pipe_name: str, stop_evt: threading.Event, out_log: Path, shared: dict) -> None:
    chunks = bytearray()
    f = None
    deadline = time.time() + 20.0
    while not stop_evt.is_set() and time.time() < deadline:
        try:
            f = open(pipe_name, "rb", buffering=0)
            shared["connected"] = True
            break
        except OSError:
            time.sleep(0.15)
    if f is None:
        return
    try:
        while not stop_evt.is_set():
            data = f.read(256)
            if not data:
                time.sleep(0.05)
                continue
            chunks.extend(data)
            shared["bytes"] = len(chunks)
            out_log.write_bytes(bytes(chunks))
            sys.stdout.write(data.decode("latin1"))
            sys.stdout.flush()
    except Exception:
        pass
    finally:
        try:
            f.close()
        except Exception:
            pass


def run_boot(exe: Path, vm_dir: Path, pipe_name: str, label: str,
             timeout_s: float, shot_out: Path | None,
             done_tokens: tuple[bytes, ...] = (b"86BOX_ALL_PASS", b"[86box-test] FAIL"),
             post_wait: float = 1.5) -> bytes:
    serial_log = vm_dir / f"serial_{label}.log"
    if serial_log.exists():
        serial_log.unlink()
    emu_log = vm_dir / f"86box_{label}.log"
    stop_evt = threading.Event()
    shared = {"connected": False, "bytes": 0}
    t = threading.Thread(target=pipe_reader, args=(pipe_name, stop_evt, serial_log, shared), daemon=True)
    t.start()

    cmd = [
        str(exe),
        "--vmpath", str(vm_dir),
        "--vmname", f"MiniOS2-{label}",
        "--noconfirm",
        "--logfile", str(emu_log),
    ]
    print(f"[86box] boot '{label}' (timeout={timeout_s:.0f}s)...", flush=True)
    proc = subprocess.Popen(cmd, cwd=str(exe.parent))
    t0 = time.time()
    hwnd = 0
    try:
        while time.time() - t0 < timeout_s:
            if proc.poll() is not None:
                print(f"[86box] exited early rc={proc.returncode}", flush=True)
                break
            if os.name == "nt" and not hwnd:
                hwnd = find_hwnd_for_pid(proc.pid)
            if shared["bytes"] > 0:
                txt = serial_log.read_bytes() if serial_log.exists() else b""
                if any(tok in txt for tok in done_tokens):
                    time.sleep(post_wait)
                    break
            time.sleep(0.3)
        if os.name == "nt" and hwnd and shot_out is not None:
            sz = capture_window(hwnd, shot_out)
            if sz:
                print(f"\n[86box] screenshot saved: {shot_out} ({sz[0]}x{sz[1]})", flush=True)
    finally:
        stop_evt.set()
        if proc.poll() is None:
            if os.name == "nt" and hwnd:
                # Graceful WM_CLOSE ensures 86Box flushes CMOS/Flash NVRAM!
                user32.PostMessageW(hwnd, 0x0010, 0, 0)
                try:
                    proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    pass
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    proc.kill()
    return serial_log.read_bytes() if serial_log.exists() else b""


def audit_fat_mirror(hdd: Path) -> bool:
    raw = hdd.read_bytes()
    fat1 = raw[2080 * 512:(2080 + 620) * 512]
    fat2 = raw[(2080 + 620) * 512:(2080 + 1240) * 512]
    return fat1 == fat2


def main() -> int:
    if os.name != "nt":
        raise SystemExit("c/tests/run_86box.py currently targets Windows 86Box named pipes/Win32 capture")
    ap = argparse.ArgumentParser(description="Run unattended MiniOS 2.0 real-hardware test in 86Box")
    ap.add_argument("--profile", choices=sorted(PROFILES), default="modern")
    ap.add_argument("--media", choices=["floppy", "cdrom", "hdd"], default="floppy",
                    help="Boot media: floppy (MiniOS-C.img), cdrom (MiniOS-C.iso ATAPI), or hdd (MiniOS-C.iso raw MBR)")
    ap.add_argument("--86box", dest="exe", default=None, help="Path to 86Box.exe")
    ap.add_argument("--vm-dir", default=None, help="Persistent VM directory (reuses NVRAM across runs)")
    ap.add_argument("--script", default=None, help="Custom AUTOEXEC.PY file to inject into SaveFS")
    ap.add_argument("--timeout", type=float, default=45.0, help="Seconds per boot attempt")
    ap.add_argument("--shot", default=None, help="Output PNG screenshot path")
    args = ap.parse_args()

    if args.media == "floppy":
        if not IMAGE.is_file() or IMAGE.stat().st_size != 1_474_560:
            raise SystemExit(f"Invalid or missing {IMAGE}; run `python c/build_c.py` first.")
    else:
        if not ISO.is_file() or ISO.stat().st_size < 65536:
            raise SystemExit(f"Invalid or missing {ISO}; run `python c/build_c.py` first.")

    exe = find_86box(args.exe)
    prof = PROFILES[args.profile]
    suffix = args.profile if args.media == "floppy" else f"{args.profile}-{args.media}"
    vm_dir = Path(args.vm_dir) if args.vm_dir else (Path(tempfile.gettempdir()) / f"minios-86box-{suffix}")
    script_bytes = Path(args.script).read_bytes() if args.script else DEFAULT_AUTOEXEC
    pipe_name = rf"\\.\pipe\minios86_{suffix}_{os.getpid()}"
    shot_path = Path(args.shot) if args.shot else (vm_dir / f"final_{suffix}.png")

    print(f"[86box] profile={args.profile} media={args.media}: {prof['desc']}", flush=True)
    print(f"[86box] exe={exe} vm_dir={vm_dir}", flush=True)
    _, hdd = prepare_vm(vm_dir, prof, pipe_name, script_bytes, media=args.media)

    is_hybrid = args.media in ("cdrom", "hdd")
    if is_hybrid:
        done_toks = (b"[mouse]",)
        post_wait = 6.0
    else:
        done_toks = (b"86BOX_ALL_PASS", b"[86box-test] FAIL")
        post_wait = 1.5

    out = run_boot(exe, vm_dir, pipe_name, f"{suffix}_b1", min(args.timeout, 35.0),
                   shot_path, done_tokens=done_toks, post_wait=post_wait)
    if (not is_hybrid and b"86BOX_ALL_PASS" not in out and b"[mouse]" not in out) or \
       (is_hybrid and b"[mram]" not in out):
        # First boot on a fresh VM initializes & flushes CMOS/Flash NVRAM via WM_CLOSE.
        print("[86box] NVRAM initialized on boot 1; running clean boot 2...", flush=True)
        out = run_boot(exe, vm_dir, pipe_name, f"{suffix}_b2", args.timeout,
                       shot_path, done_tokens=done_toks, post_wait=post_wait)

    if is_hybrid:
        if b"[mram] phys=" not in out or b"[mouse]" not in out:
            print(f"\n[86box] FAIL ({args.media}): missing [mram]/[mouse] (serial_bytes={len(out)}, shot={shot_path})")
            return 1
        print(f"\n[86box] PASS ({args.profile} {args.media}): Hybrid ISO + MRAM desktop verified (shot={shot_path})")
        return 0

    if b"86BOX_ALL_PASS" not in out:
        print(f"\n[86box] FAIL: missing 86BOX_ALL_PASS (serial_bytes={len(out)}, shot={shot_path})")
        return 1

    if hdd is not None and not audit_fat_mirror(hdd):
        print("\n[86box] FAIL: FAT1 != FAT2 on IDE disk image!")
        return 1

    print(f"\n[86box] PASS ({args.profile}): guest checks + FAT1==FAT2 verified (shot={shot_path})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
