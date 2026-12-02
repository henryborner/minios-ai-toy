#!/usr/bin/env python3
"""Boot MiniOS-C.img in 86Box on the "modern platform" profile.

Why this is not part of the automated suite
-------------------------------------------
86Box 5.3 has no headless mode: its serial ports only talk to a host serial
device or a named pipe, and it cannot write screenshots to a file from the
command line.  So unlike ``desktop_gui_test.py`` (QEMU + HMP) this can only
launch the VM and put it on the host desktop for a human - or a computer-use
agent - to look at: the boot banner, the memory line, the detected video
mode and the desktop itself.

This script exists so the hardware combination that ``75354e3`` was validated
against is reproducible instead of living only in a scratch directory that
got wiped.

Profile (all IDs verified present in the 86Box 5.3 build in E:\\windows_old):

    machine   cairo5                 MSI MS-6309, VIA Apollo Pro 133A
                                     + VT82C686B south bridge, Socket 370
    cpu       celeron_mendocino      Intel Celeron (Mendocino) 500 MHz
    memory    768 MB (> 512 MiB, so the PAE high-memory path is exercised)
    video     trio3d2x               S3 Trio3D/2X, 8 MB, AGP - 32bpp linear
                                     framebuffer expected at 0xF4000000
    storage   ide_pci + 619 MB       LBA28 IDE disk as D:
              fdc_at                 VIA Super I/O floppy controller

Run:
    python c/tests/86box/run_86box.py
    python c/tests/86box/run_86box.py --machine cuv4xls --cpu pentium3 \\
        --video voodoo3 --mem 512

Close the 86Box window when done; 86Box quits without a confirmation prompt
thanks to --noconfirm.
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
IMAGE = ROOT / "MiniOS-C.img"
BOX = Path(os.environ.get("MINIOS_86BOX", r"E:\windows_old\86box"))
EXE = BOX / "86Box.exe"

# 63 sectors x 16 heads x 1257 cylinders = 1,267,056 sectors = 619 MB,
# comfortably below the 2^28-sector LBA28 limit.
HDD_CYLINDERS = 1257
HDD_BYTES = 63 * 16 * HDD_CYLINDERS * 512

PROFILES = {
    "modern-2001": dict(machine="cairo5", cpu="celeron_mendocino",
                        speed=500_000_000, multi="5.0", mem=786_432,
                        video="trio3d2x"),
    "socket370-via": dict(machine="cuv4xls", cpu="pentium3",
                          speed=866_000_000, multi="6.5", mem=524_288,
                          video="voodoo3"),
    "s370-pro133": dict(machine="s370slm", cpu="celeron_mendocino",
                        speed=433_000_000, multi="6.5", mem=262_144,
                        video="trio3d2x"),
}


def config_text(profile: dict, work: Path, disk: Path, with_disk: bool) -> str:
    hdd = ""
    if with_disk:
        hdd = (
            "[Hard disks]\n"
            f"hdd_01_fn = {disk.as_posix()}\n"
            "hdd_01_ide_channel = 0:0\n"
            f"hdd_01_parameters = 63, 16, {HDD_CYLINDERS}, 0, ide\n"
            "hdd_01_speed = ramdisk\n\n"
        )
    return (
        "[General]\n"
        "emu_build_num = 8200\n"
        "vid_renderer = qt_software\n"
        "\n"
        "[Machine]\n"
        f"machine = {profile['machine']}\n"
        f"cpu_family = {profile['cpu']}\n"
        f"cpu_multi = {profile['multi']}\n"
        f"cpu_speed = {profile['speed']}\n"
        "cpu_use_dynarec = 1\n"
        "fpu_type = internal\n"
        f"mem_size = {profile['mem']}\n"
        "time_sync = utc\n"
        "\n"
        "[Video]\n"
        f"gfxcard = {profile['video']}\n"
        "\n"
        "[Input devices]\n"
        "keyboard_type = keyboard_at\n"
        "mouse_type = ps2\n"
        "\n"
        # deliberately no [Storage controllers] section: the chipset's own
        # FDC/IDE defaults are what the BIOS expects.  Hand-writing
        # "fdc = fdc_at" / "hdc_1 = ide_pci" makes POST report
        # "Floppy configuration error - device disabled" and the machine
        # never boots from A:.
        f"{hdd}"
        "[Floppy and CD-ROM drives]\n"
        "fdd_01_type = 35_2hd\n"
        # `fdd_01_fn` is the *inserted image*, the same key pattern as
        # `hdd_01_fn`.  `fdd_01_image_path` alone is not enough, and the
        # `-I 0:<path>` command line option lands on `fdd_04_fn`, i.e. a
        # drive that does not exist.
        f"fdd_01_fn = {IMAGE.as_posix()}\n"
    )


def ensure_disk(path: Path) -> Path:
    if not path.exists():
        with open(path, "wb") as fp:
            fp.truncate(HDD_BYTES)      # sparse on NTFS, no zeroing cost
    return path


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--profile", choices=sorted(PROFILES), default="modern-2001")
    ap.add_argument("--machine")
    ap.add_argument("--cpu")
    ap.add_argument("--video")
    ap.add_argument("--mem", type=int, help="KiB, e.g. 786432 = 768 MB")
    ap.add_argument("--disk", action="store_true",
                    help="attach the 619 MB LBA28 IDE disk as D:")
    ap.add_argument("--workdir", help="keep generated files here")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    if not EXE.exists():
        return print(f"86Box not found at {EXE}; set MINIOS_86BOX") or 1
    if not IMAGE.exists():
        return print(f"missing {IMAGE}; run python c/build_c.py") or 1
    if IMAGE.stat().st_size != 1474560:
        return print(f"bad image size {IMAGE.stat().st_size}") or 1

    profile = dict(PROFILES[args.profile])
    for key, val in (("machine", args.machine), ("cpu", args.cpu),
                     ("video", args.video), ("mem", args.mem)):
        if val is not None:
            profile[key] = val

    work = Path(args.workdir) if args.workdir else Path(
        tempfile.mkdtemp(prefix="minios-86box-"))
    work.mkdir(parents=True, exist_ok=True)
    disk = ensure_disk(work / "minios-lba28.img") if args.disk else work / "unused.img"
    cfg = work / "86box.cfg"
    cfg.write_text(config_text(profile, work, disk, args.disk), encoding="ascii")
    log = work / "86box.log"

    print(f"profile : {args.profile}")
    print(f"machine : {profile['machine']}  cpu: {profile['cpu']} "
          f"@ {profile['speed'] // 1_000_000} MHz  mem: {profile['mem'] // 1024} MB")
    print(f"video   : {profile['video']}")
    print(f"disk    : {'D: ' + str(disk) if args.disk else 'not attached'}")
    print(f"config  : {cfg}")
    print(f"log     : {log}")

    cmd = [str(EXE), "--config", str(cfg), "--noconfirm",
           "--logfile", str(log)]
    if args.dry_run:
        print("would run:", " ".join(cmd))
        return 0

    print("\nBooting. Watch the 86Box window: expect the MiniOS banner, a\n"
          "'high memory' / page-count line and the ring-3 desktop.\n")
    return subprocess.call(cmd, cwd=str(BOX))


if __name__ == "__main__":
    sys.exit(main())
