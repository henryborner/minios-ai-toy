#!/usr/bin/env python3
"""Pure-Python zero-dependency FAT16 EFI System Partition (ESP) builder.

Generates a valid 3.0 MiB FAT16 ESP image (6,144 x 512 B sectors, 1 sector per
cluster -> 6,063 data clusters, strictly within FAT16 [4085..65524]) containing:
  /EFI/BOOT/BOOTX64.EFI
  /MINIOS/KERNEL.BIN
  /MINIOS/PACK.BIN
  /MINIOS/MINIFS.BIN

Also optionally writes the plain directory tree to --tree-dir so users can copy
the files directly onto any existing FAT32 USB flash drive.
"""
from __future__ import annotations

import argparse
import shutil
import struct
from pathlib import Path

SECTOR = 512
TOTAL_SECTORS = 6144        # 3,145,728 bytes (3.0 MiB; multiple of 2048 B ISO block)
RSVD_SECTORS = 1
NUM_FATS = 2
ROOT_ENTRIES = 512          # 32 sectors
ROOT_SECTORS = (ROOT_ENTRIES * 32) // SECTOR
FAT_SECTORS = 24            # 24 * 512 / 2 = 6,144 FAT16 entries
DATA_START = RSVD_SECTORS + NUM_FATS * FAT_SECTORS + ROOT_SECTORS  # 81
TOTAL_CLUSTERS = TOTAL_SECTORS - DATA_START                        # 6,063


def format_83(name: str) -> bytes:
    name = name.upper()
    if "." in name:
        stem, ext = name.split(".", 1)
    else:
        stem, ext = name, ""
    if len(stem) > 8 or len(ext) > 3:
        raise SystemExit(f"[mkesp] non-8.3 ESP name: {name}")
    return stem.ljust(8, " ").encode("ascii") + ext.ljust(3, " ").encode("ascii")


def make_dirent(name83: bytes, attr: int, cluster: int, size: int) -> bytes:
    # 2026-01-01 00:00:00 in FAT date/time encoding
    fat_date = ((2026 - 1980) << 9) | (1 << 5) | 1
    fat_time = 0
    return struct.pack(
        "<11sBBBHHHHHHHI",
        name83,
        attr,
        0,          # NTRes
        0,          # CrtTimeTenth
        fat_time,
        fat_date,
        fat_date,
        0,          # FstClusHI (0 for FAT16)
        fat_time,
        fat_date,
        cluster & 0xFFFF,
        size,
    )


def build_esp_image(
    bootx64: Path,
    kernel: Path,
    pack: Path,
    minifs: Path,
    out_img: Path,
    tree_dir: Path | None = None,
) -> dict[str, int]:
    files = {
        "BOOTX64.EFI": bootx64.read_bytes(),
        "KERNEL.BIN": kernel.read_bytes(),
        "PACK.BIN": pack.read_bytes(),
        "MINIFS.BIN": minifs.read_bytes(),
    }

    img = bytearray(TOTAL_SECTORS * SECTOR)
    fat = [0] * (FAT_SECTORS * SECTOR // 2)
    fat[0] = 0xFFF8
    fat[1] = 0xFFFF
    next_clus = 2

    def clus_off(clus: int) -> int:
        return (DATA_START + (clus - 2)) * SECTOR

    def alloc_chain(data: bytes) -> int:
        nonlocal next_clus
        n = max(1, (len(data) + SECTOR - 1) // SECTOR)
        if next_clus + n - 2 > TOTAL_CLUSTERS:
            raise SystemExit(
                f"[mkesp] ESP out of space: need {n} sectors at cluster {next_clus}")
        first = next_clus
        for i in range(n):
            c = first + i
            fat[c] = (c + 1) if (i + 1 < n) else 0xFFFF
            chunk = data[i * SECTOR:(i + 1) * SECTOR]
            off = clus_off(c)
            img[off:off + len(chunk)] = chunk
        next_clus += n
        return first

    # Allocate directory clusters first (1 sector = 16 entries each, plenty).
    efi_clus = alloc_chain(bytes(SECTOR))
    boot_clus = alloc_chain(bytes(SECTOR))
    minios_clus = alloc_chain(bytes(SECTOR))

    # Allocate payload files.
    bootx64_clus = alloc_chain(files["BOOTX64.EFI"])
    kernel_clus = alloc_chain(files["KERNEL.BIN"])
    pack_clus = alloc_chain(files["PACK.BIN"])
    minifs_clus = alloc_chain(files["MINIFS.BIN"])

    # Populate /EFI directory (., .., BOOT)
    efi_dir = (
        make_dirent(b".          ", 0x10, efi_clus, 0)
        + make_dirent(b"..         ", 0x10, 0, 0)
        + make_dirent(format_83("BOOT"), 0x10, boot_clus, 0)
    )
    img[clus_off(efi_clus):clus_off(efi_clus) + len(efi_dir)] = efi_dir

    # Populate /EFI/BOOT directory (., .., BOOTX64.EFI)
    boot_dir = (
        make_dirent(b".          ", 0x10, boot_clus, 0)
        + make_dirent(b"..         ", 0x10, efi_clus, 0)
        + make_dirent(format_83("BOOTX64.EFI"), 0x20, bootx64_clus, len(files["BOOTX64.EFI"]))
    )
    img[clus_off(boot_clus):clus_off(boot_clus) + len(boot_dir)] = boot_dir

    # Populate /MINIOS directory (., .., KERNEL.BIN, PACK.BIN, MINIFS.BIN)
    minios_dir = (
        make_dirent(b".          ", 0x10, minios_clus, 0)
        + make_dirent(b"..         ", 0x10, 0, 0)
        + make_dirent(format_83("KERNEL.BIN"), 0x20, kernel_clus, len(files["KERNEL.BIN"]))
        + make_dirent(format_83("PACK.BIN"), 0x20, pack_clus, len(files["PACK.BIN"]))
        + make_dirent(format_83("MINIFS.BIN"), 0x20, minifs_clus, len(files["MINIFS.BIN"]))
    )
    img[clus_off(minios_clus):clus_off(minios_clus) + len(minios_dir)] = minios_dir

    # Populate Root Directory (Volume Label, EFI, MINIOS)
    root_off = (RSVD_SECTORS + NUM_FATS * FAT_SECTORS) * SECTOR
    root_dir = (
        make_dirent(b"MINIOS_ESP ", 0x08, 0, 0)
        + make_dirent(format_83("EFI"), 0x10, efi_clus, 0)
        + make_dirent(format_83("MINIOS"), 0x10, minios_clus, 0)
    )
    img[root_off:root_off + len(root_dir)] = root_dir

    # Write FAT1 and FAT2 identically.
    fat_bytes = struct.pack(f"<{len(fat)}H", *fat)
    assert len(fat_bytes) == FAT_SECTORS * SECTOR
    img[RSVD_SECTORS * SECTOR:(RSVD_SECTORS + FAT_SECTORS) * SECTOR] = fat_bytes
    img[(RSVD_SECTORS + FAT_SECTORS) * SECTOR:(RSVD_SECTORS + 2 * FAT_SECTORS) * SECTOR] = fat_bytes

    # Write FAT16 BPB boot sector at LBA 0.
    bpb = bytearray(SECTOR)
    bpb[0:3] = b"\xEB\x3C\x90"
    bpb[3:11] = b"MINIOS20"
    struct.pack_into(
        "<HBHBHHBHHHII",
        bpb,
        11,
        SECTOR,         # BPB_BytsPerSec
        1,              # BPB_SecPerClus
        RSVD_SECTORS,   # BPB_RsvdSecCnt
        NUM_FATS,       # BPB_NumFATs
        ROOT_ENTRIES,   # BPB_RootEntCnt
        TOTAL_SECTORS,  # BPB_TotSec16
        0xF8,           # BPB_Media
        FAT_SECTORS,    # BPB_FATSz16
        32,             # BPB_SecPerTrk
        64,             # BPB_NumHeads
        0,              # BPB_HiddSec
        0,              # BPB_TotSec32
    )
    bpb[36] = 0x80      # BS_DrvNum
    bpb[37] = 0x00
    bpb[38] = 0x29      # BS_BootSig
    struct.pack_into("<I", bpb, 39, 0x4D494E49)
    bpb[43:54] = b"MINIOS_ESP "
    bpb[54:62] = b"FAT16   "
    bpb[510:512] = b"\x55\xAA"
    img[0:SECTOR] = bpb

    out_img.write_bytes(img)

    if tree_dir is not None:
        (tree_dir / "EFI" / "BOOT").mkdir(parents=True, exist_ok=True)
        (tree_dir / "MINIOS").mkdir(parents=True, exist_ok=True)
        shutil.copy2(bootx64, tree_dir / "EFI" / "BOOT" / "BOOTX64.EFI")
        shutil.copy2(kernel, tree_dir / "MINIOS" / "KERNEL.BIN")
        shutil.copy2(pack, tree_dir / "MINIOS" / "PACK.BIN")
        shutil.copy2(minifs, tree_dir / "MINIOS" / "MINIFS.BIN")

    return {
        "esp_bytes": len(img),
        "used_clusters": next_clus - 2,
        "total_clusters": TOTAL_CLUSTERS,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description="Build MiniOS 2.0 FAT16 UEFI ESP image")
    ap.add_argument("--bootx64", required=True, type=Path)
    ap.add_argument("--kernel", required=True, type=Path)
    ap.add_argument("--pack", required=True, type=Path)
    ap.add_argument("--minifs", required=True, type=Path)
    ap.add_argument("--tree-dir", type=Path, default=None)
    ap.add_argument("-o", "--output", required=True, type=Path)
    args = ap.parse_args()

    info = build_esp_image(
        bootx64=args.bootx64,
        kernel=args.kernel,
        pack=args.pack,
        minifs=args.minifs,
        out_img=args.output,
        tree_dir=args.tree_dir,
    )
    print(
        f"[esp]    {args.output.name}: {info['esp_bytes']:,} bytes "
        f"(FAT16, {info['used_clusters']}/{info['total_clusters']} clusters used)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
