#!/usr/bin/env python3
"""Pure-Python zero-dependency Isohybrid ISO 9660 + El Torito + MBR builder.

Builds MiniOS-C.iso so a single image boots:
  1. Legacy BIOS / CSM ATAPI CD-ROM (El Torito No-Emulation, 2048B blocks)
  2. Legacy BIOS / CSM USB-HDD / HDD (MBR LBA 0 + Stage 1.5 at LBA 1..4)
  3. (Stage 9B) UEFI 64-bit CD-ROM + USB-HDD when --esp <fat_esp.img> is given
"""
from __future__ import annotations

import argparse
import datetime
import struct
from pathlib import Path

ISO_BLOCK = 2048
MHB1_OFFSET = 0x0780
MHB1_MAGIC = b"MHB1"


def both16(v: int) -> bytes:
    return struct.pack("<HH", v, ((v & 0xFF) << 8) | ((v >> 8) & 0xFF))


def both32(v: int) -> bytes:
    return struct.pack("<I", v) + struct.pack(">I", v)


def iso_dec_datetime(dt: datetime.datetime) -> bytes:
    s = dt.strftime("%Y%m%d%H%M%S00").encode("ascii")
    return s + b"\x00"  # GMT offset 0


def iso_dir_datetime(dt: datetime.datetime) -> bytes:
    return bytes([
        max(0, dt.year - 1900),
        dt.month,
        dt.day,
        dt.hour,
        dt.minute,
        dt.second,
        0,
    ])


def pad_blocks(data: bytes) -> bytes:
    rem = len(data) % ISO_BLOCK
    return data if rem == 0 else data + bytes(ISO_BLOCK - rem)


def make_dir_record(name_bytes: bytes, lba: int, size: int, is_dir: bool,
                    dt: datetime.datetime) -> bytes:
    name_len = len(name_bytes)
    rec_len = 33 + name_len + (1 if (name_len % 2) == 0 else 0)
    flags = 0x02 if is_dir else 0x00
    rec = bytearray()
    rec.append(rec_len)
    rec.append(0)                           # extended attr length
    rec += both32(lba)                      # extent LBA
    rec += both32(size)                     # data length
    rec += iso_dir_datetime(dt)             # 7 bytes recording date/time
    rec.append(flags)                       # file flags
    rec.append(0)                           # file unit size
    rec.append(0)                           # interleave gap
    rec += both16(1)                        # volume sequence number
    rec.append(name_len)
    rec += name_bytes
    if len(rec) < rec_len:
        rec.append(0)
    assert len(rec) == rec_len
    return bytes(rec)


def build_directory_block(entries: list[tuple[bytes, int, int, bool]],
                          dt: datetime.datetime) -> bytes:
    buf = bytearray()
    for name_bytes, lba, size, is_dir in entries:
        rec = make_dir_record(name_bytes, lba, size, is_dir, dt)
        # ISO 9660 forbids a directory record crossing a 2048B block boundary.
        rem = ISO_BLOCK - (len(buf) % ISO_BLOCK)
        if len(rec) > rem:
            buf += bytes(rem)
        buf += rec
    return pad_blocks(bytes(buf))


def build_path_table(dirs: list[tuple[bytes, int, int]], big_endian: bool) -> bytes:
    endian = ">" if big_endian else "<"
    buf = bytearray()
    for name_bytes, lba, parent_idx in dirs:
        buf.append(len(name_bytes))
        buf.append(0)
        buf += struct.pack(endian + "I", lba)
        buf += struct.pack(endian + "H", parent_idx)
        buf += name_bytes
        if len(name_bytes) % 2:
            buf.append(0)
    return bytes(buf)


def build_el_torito_catalog(boot_lba: int, boot_vsectors: int,
                            esp_lba: int | None = None,
                            esp_vsectors: int = 0) -> bytes:
    # Entry 0: Validation Entry (32 bytes)
    ident = b"MiniOS 2.0".ljust(24, b"\x00")
    val = bytearray(struct.pack("<BBH24sHBB", 0x01, 0x00, 0, ident, 0, 0x55, 0xAA))
    words = struct.unpack("<16H", val)
    csum = (-sum(words)) & 0xFFFF
    struct.pack_into("<H", val, 28, csum)
    assert (sum(struct.unpack("<16H", val)) & 0xFFFF) == 0

    # Entry 1: Default BIOS No-Emulation Entry (32 bytes)
    # 0x88 = bootable, 0x00 = no emulation, load_seg=0 (0x07C0), vsectors=4 (2048B)
    default_ent = struct.pack("<BBHBBHI", 0x88, 0x00, 0x0000, 0x00, 0x00,
                              boot_vsectors, boot_lba).ljust(32, b"\x00")

    cat = bytearray(val) + bytearray(default_ent)

    if esp_lba is not None and esp_vsectors > 0:
        # Section Header Entry: final section (0x91), platform 0xEF (UEFI), 1 entry
        sec_hdr = struct.pack("<BBH28s", 0x91, 0xEF, 1,
                              b"MiniOS UEFI".ljust(28, b"\x00"))
        # UEFI Section Entry: bootable 0x88, no emulation 0x00, count (0 = use FAT size
        # if > 65535 else exact 512B sectors), start LBA
        cnt = esp_vsectors if esp_vsectors <= 0xFFFF else 0
        efi_ent = struct.pack("<BBHBBHI", 0x88, 0x00, 0x0000, 0x00, 0x00,
                              cnt, esp_lba).ljust(32, b"\x00")
        cat += sec_hdr + efi_ent

    return pad_blocks(bytes(cat))


def lba_to_chs(lba: int) -> tuple[int, int, int]:
    # Standard synthetic 64 heads x 32 sectors/track geometry (1 MiB/cyl)
    hpc = 64
    spt = 32
    cyl = lba // (hpc * spt)
    if cyl > 1023:
        return (254, 0xFF, 0xFF)
    rem = lba % (hpc * spt)
    head = rem // spt
    sect = (rem % spt) + 1
    return (head & 0xFF, ((cyl >> 2) & 0xC0) | (sect & 0x3F), cyl & 0xFF)


def make_mbr_part(bootable: bool, ptype: int, start_lba: int,
                  count_lba: int) -> bytes:
    if count_lba <= 0:
        return bytes(16)
    sh, ss, sc = lba_to_chs(start_lba)
    eh, es, ec = lba_to_chs(start_lba + count_lba - 1)
    return struct.pack(
        "<BBBBBBBBII",
        0x80 if bootable else 0x00,
        sh, ss, sc,
        ptype,
        eh, es, ec,
        start_lba,
        count_lba,
    )


def build_hybrid_iso(
    boot_mbr_path: Path,
    boot_hybrid15_path: Path,
    kernel_path: Path,
    pack_path: Path,
    stage2_path: Path,
    minifs_path: Path,
    out_iso: Path,
    minifs_base_lba: int = 584,
    esp_path: Path | None = None,
) -> dict[str, int]:
    mbr = bytearray(boot_mbr_path.read_bytes())
    if len(mbr) != 512 or mbr[510:512] != b"\x55\xAA":
        raise SystemExit(f"[mkiso] invalid MBR binary: {boot_mbr_path} ({len(mbr)} B)")

    stage15 = bytearray(boot_hybrid15_path.read_bytes())
    if len(stage15) != ISO_BLOCK:
        raise SystemExit(
            f"[mkiso] boot_hybrid15.bin must be {ISO_BLOCK} B, got {len(stage15)} B")
    if stage15[MHB1_OFFSET:MHB1_OFFSET + 4] != MHB1_MAGIC:
        raise SystemExit("[mkiso] MHB1 table marker not found in boot_hybrid15.bin")

    kernel_data = kernel_path.read_bytes()
    pack_data = pack_path.read_bytes()
    stage2_data = stage2_path.read_bytes()
    minifs_data = minifs_path.read_bytes()
    esp_data = esp_path.read_bytes() if esp_path is not None else None

    if len(stage2_data) != 512:
        raise SystemExit(f"[mkiso] stage2.bin must be 512 B, got {len(stage2_data)} B")
    if len(minifs_data) % 512 != 0 or minifs_data[:4] != b"MFS1":
        raise SystemExit("[mkiso] invalid minifs.bin")

    readme_data = (
        "MiniOS 2.0 Hybrid Boot Image (CD-ROM + USB-HDD)\r\n"
        "Boot directly from CD-ROM or write raw to a USB drive.\r\n"
    ).encode("ascii")

    # Fixed ISO block assignments:
    #   0..15 : ISO 9660 System Area (MBR at 0..511, Stage1.5 at 512..2559)
    #   16    : Primary Volume Descriptor (PVD)
    #   17    : El Torito Boot Record Volume Descriptor
    #   18    : Volume Descriptor Set Terminator
    #   19    : El Torito Boot Catalog
    #   20    : L-Path Table
    #   21    : M-Path Table
    #   22    : Root Directory
    #   23    : /MINIOS Directory
    #   24    : /MINIOS/BOOTCD.BIN (El Torito No-Emulation Stage 1.5, 1 block)
    #   25..  : Payloads (KERNEL.BIN, PACK.BIN, STAGE2.BIN, MINIFS.BIN, README.TXT, optional ESP)
    PVD_LBA = 16
    BRVD_LBA = 17
    TERM_LBA = 18
    CAT_LBA = 19
    LPATH_LBA = 20
    MPATH_LBA = 21
    ROOT_LBA = 22
    MINIOS_DIR_LBA = 23
    BOOTCD_LBA = 24

    cur_lba = BOOTCD_LBA + 1

    def alloc_file(data: bytes) -> tuple[int, int, bytes]:
        nonlocal cur_lba
        padded = pad_blocks(data)
        lba = cur_lba
        cur_lba += len(padded) // ISO_BLOCK
        return lba, len(data), padded

    kernel_lba, kernel_len, kernel_pad = alloc_file(kernel_data)
    pack_lba, pack_len, pack_pad = alloc_file(pack_data)
    stage2_lba, stage2_len, stage2_pad = alloc_file(stage2_data)
    minifs_lba, minifs_len, minifs_pad = alloc_file(minifs_data)
    readme_lba, readme_len, readme_pad = alloc_file(readme_data)

    esp_lba = None
    esp_len = 0
    esp_pad = b""
    if esp_data is not None:
        esp_lba, esp_len, esp_pad = alloc_file(esp_data)

    # Align total ISO size to 32 KiB (16 ISO blocks = 64 HDD sectors).
    pad_tail_blocks = (16 - (cur_lba % 16)) % 16
    total_blocks = cur_lba + pad_tail_blocks
    total_512_sectors = total_blocks * 4

    # Patch MHB1 table in boot_hybrid15.bin (used in both System Area and BOOTCD.BIN).
    struct.pack_into(
        "<4sIIIIIIIII",
        stage15,
        MHB1_OFFSET,
        MHB1_MAGIC,
        kernel_lba, kernel_len,
        pack_lba, pack_len,
        stage2_lba, stage2_len,
        minifs_lba, minifs_len,
        minifs_base_lba,
    )

    dt = datetime.datetime(2026, 1, 1, 0, 0, 0)

    # Directories (entries sorted by ASCII identifier per ECMA-119).
    minios_files: list[tuple[bytes, int, int, bool]] = [
        (b"\x00", MINIOS_DIR_LBA, ISO_BLOCK, True),
        (b"\x01", ROOT_LBA, ISO_BLOCK, True),
        (b"BOOTCD.BIN;1", BOOTCD_LBA, ISO_BLOCK, False),
        (b"KERNEL.BIN;1", kernel_lba, kernel_len, False),
        (b"MINIFS.BIN;1", minifs_lba, minifs_len, False),
        (b"PACK.BIN;1", pack_lba, pack_len, False),
        (b"STAGE2.BIN;1", stage2_lba, stage2_len, False),
    ]
    if esp_lba is not None:
        minios_files.append((b"EFIBOOT.IMG;1", esp_lba, esp_len, False))
        # Re-sort non-dot entries alphabetically
        minios_files = minios_files[:2] + sorted(minios_files[2:], key=lambda x: x[0])

    minios_dir_blk = build_directory_block(minios_files, dt)
    assert len(minios_dir_blk) == ISO_BLOCK

    root_files = [
        (b"\x00", ROOT_LBA, ISO_BLOCK, True),
        (b"\x01", ROOT_LBA, ISO_BLOCK, True),
        (b"MINIOS", MINIOS_DIR_LBA, len(minios_dir_blk), True),
        (b"README.TXT;1", readme_lba, readme_len, False),
    ]
    root_dir_blk = build_directory_block(root_files, dt)
    assert len(root_dir_blk) == ISO_BLOCK

    path_dirs = [
        (b"\x00", ROOT_LBA, 1),
        (b"MINIOS", MINIOS_DIR_LBA, 1),
    ]
    lpath_raw = build_path_table(path_dirs, big_endian=False)
    mpath_raw = build_path_table(path_dirs, big_endian=True)
    assert len(lpath_raw) == len(mpath_raw) <= ISO_BLOCK

    # Primary Volume Descriptor (Block 16)
    pvd = bytearray(ISO_BLOCK)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[6] = 1
    pvd[8:40] = b"MINIOS".ljust(32, b" ")
    pvd[40:72] = b"MINIOS_2_0".ljust(32, b" ")
    pvd[80:88] = both32(total_blocks)
    pvd[120:124] = both16(1)                  # Volume Set Size
    pvd[124:128] = both16(1)                  # Volume Sequence Number
    pvd[128:132] = both16(ISO_BLOCK)          # Logical Block Size
    pvd[132:140] = both32(len(lpath_raw))     # Path Table Size
    struct.pack_into("<I", pvd, 140, LPATH_LBA)
    struct.pack_into(">I", pvd, 148, MPATH_LBA)
    root_rec = make_dir_record(b"\x00", ROOT_LBA, len(root_dir_blk), True, dt)
    assert len(root_rec) == 34
    pvd[156:190] = root_rec
    pvd[190:318] = b" ".ljust(128, b" ")
    pvd[318:446] = b"MINIOS 2.0".ljust(128, b" ")
    pvd[446:574] = b"MINIOS MKISO".ljust(128, b" ")
    pvd[574:702] = b"MINIOS 2.0".ljust(128, b" ")
    pvd[702:813] = b" ".ljust(111, b" ")
    ts = iso_dec_datetime(dt)
    pvd[813:830] = ts
    pvd[830:847] = ts
    pvd[847:864] = b"0" * 16 + b"\x00"
    pvd[864:881] = ts
    pvd[881] = 1                              # File Structure Version

    # El Torito Boot Record Volume Descriptor (Block 17)
    brvd = bytearray(ISO_BLOCK)
    brvd[0] = 0
    brvd[1:6] = b"CD001"
    brvd[6] = 1
    brvd[7:39] = b"EL TORITO SPECIFICATION".ljust(32, b"\x00")
    struct.pack_into("<I", brvd, 71, CAT_LBA)

    # Volume Descriptor Set Terminator (Block 18)
    term = bytearray(ISO_BLOCK)
    term[0] = 255
    term[1:6] = b"CD001"
    term[6] = 1

    # El Torito Boot Catalog (Block 19)
    esp_vsectors = (esp_len + 511) // 512 if esp_lba is not None else 0
    catalog_blk = build_el_torito_catalog(
        boot_lba=BOOTCD_LBA,
        boot_vsectors=ISO_BLOCK // 512,
        esp_lba=esp_lba,
        esp_vsectors=esp_vsectors,
    )

    # Patch MBR disk signature + non-overlapping partition table.
    struct.pack_into("<IH", mbr, 440, 0x4D494E49, 0x0000)
    if esp_lba is not None:
        esp_start_512 = esp_lba * 4
        esp_count_512 = len(esp_pad) // 512
        part1 = make_mbr_part(True, 0x17, 1, esp_start_512 - 1)
        part2 = make_mbr_part(False, 0xEF, esp_start_512, esp_count_512)
    else:
        part1 = make_mbr_part(True, 0x17, 1, total_512_sectors - 1)
        part2 = bytes(16)
    mbr[446:462] = part1
    mbr[462:478] = part2
    mbr[478:510] = bytes(32)
    mbr[510:512] = b"\x55\xAA"

    # Assemble System Area (Blocks 0..15 = 32,768 bytes)
    sys_area = bytearray(16 * ISO_BLOCK)
    sys_area[0:512] = mbr
    sys_area[512:512 + ISO_BLOCK] = stage15

    iso = bytearray()
    iso += sys_area
    iso += pvd
    iso += brvd
    iso += term
    iso += catalog_blk
    iso += pad_blocks(lpath_raw)
    iso += pad_blocks(mpath_raw)
    iso += root_dir_blk
    iso += minios_dir_blk
    iso += stage15
    iso += kernel_pad
    iso += pack_pad
    iso += stage2_pad
    iso += minifs_pad
    iso += readme_pad
    iso += esp_pad
    iso += bytes(pad_tail_blocks * ISO_BLOCK)

    assert len(iso) == total_blocks * ISO_BLOCK
    out_iso.write_bytes(iso)

    return {
        "iso_bytes": len(iso),
        "total_blocks": total_blocks,
        "bootcd_lba": BOOTCD_LBA,
        "kernel_lba": kernel_lba,
        "pack_lba": pack_lba,
        "stage2_lba": stage2_lba,
        "minifs_lba": minifs_lba,
        "esp_lba": esp_lba or 0,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description="Build MiniOS 2.0 Isohybrid ISO")
    ap.add_argument("--mbr", required=True, type=Path)
    ap.add_argument("--stage15", required=True, type=Path)
    ap.add_argument("--kernel", required=True, type=Path)
    ap.add_argument("--pack", required=True, type=Path)
    ap.add_argument("--stage2", required=True, type=Path)
    ap.add_argument("--minifs", required=True, type=Path)
    ap.add_argument("--esp", type=Path, default=None)
    ap.add_argument("--base-lba", type=int, default=584)
    ap.add_argument("-o", "--output", required=True, type=Path)
    args = ap.parse_args()

    info = build_hybrid_iso(
        boot_mbr_path=args.mbr,
        boot_hybrid15_path=args.stage15,
        kernel_path=args.kernel,
        pack_path=args.pack,
        stage2_path=args.stage2,
        minifs_path=args.minifs,
        out_iso=args.output,
        minifs_base_lba=args.base_lba,
        esp_path=args.esp,
    )
    print(
        f"[iso]    {args.output.name}: {info['iso_bytes']:,} bytes "
        f"({info['total_blocks']} blocks; kernel@{info['kernel_lba']}, "
        f"pack@{info['pack_lba']}, stage2@{info['stage2_lba']}, "
        f"minifs@{info['minifs_lba']})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
