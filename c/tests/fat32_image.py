#!/usr/bin/env python3
"""Minimal FAT32 image builder/reader for the stage-3 bootstrap test.

100% original MIT code.

Only what stage-3 needs: one MBR partition, one FAT32 volume, spc=1, 8.3 names,
a root directory that may span two clusters, plus a byte-exact reader used to
pull CC3.BIN back out of the data disk.

It deliberately does NOT share code with ``fat32_test.py``: that test needs
LFN entries, a DESKTOP subdirectory and spc=8 geometry, and growing this
builder into a full FAT32 writer would put a critical test at risk.

Run ``python c/tests/fat32_image.py`` for the built-in self-test.
"""
from __future__ import annotations

import struct
import sys
import tempfile
from pathlib import Path

SECTOR = 512
DIR_ENTRY = 32
ENTRIES_PER_CLUSTER = SECTOR // DIR_ENTRY          # 16 at spc=1
EOC = 0x0FFFFFFF

# Geometry shared with the phase-0 spike and fat32_test.py's 40 MB baseline.
PART_LBA = 2048
RSVD_SECTORS = 32
NFATS = 2
FAT_SECTORS = 620
SPC = 1
PART_SECTORS = 79872                               # 40,903,424 B partition
ROOT_CLUSTERS = 2
FIRST_DATA_CLUSTER = 2 + ROOT_CLUSTERS             # root occupies 2..3

_NAME_CHARS = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_~!#$%&'()-@^`{}")


def _short_name(name: str) -> bytes:
    """Validate and encode an 8.3 name (11 bytes, space padded)."""
    up = name.upper()
    if up.count(".") > 1 or not up:
        raise ValueError(f"not an 8.3 name: {name!r}")
    if "." in up:
        base, ext = up.rsplit(".", 1)
    else:
        base, ext = up, ""
    if not base or len(base) > 8 or len(ext) > 3:
        raise ValueError(f"not an 8.3 name: {name!r}")
    for ch in base + ext:
        if ch not in _NAME_CHARS:
            raise ValueError(f"unsupported character {ch!r} in {name!r}")
    return base.ljust(8).encode("ascii") + ext.ljust(3).encode("ascii")


class Fat32Image:
    """Build one 40 MB MBR/FAT32 image with a flat 8.3 root directory."""

    def __init__(self, path: Path, *, part_lba: int = PART_LBA,
                 rsvd: int = RSVD_SECTORS, nfats: int = NFATS,
                 fat_sz: int = FAT_SECTORS, spc: int = SPC,
                 part_secs: int | None = None,
                 root_clusters: int = ROOT_CLUSTERS) -> None:
        if part_secs is None:
            part_secs = max(79872, 65525 * spc + rsvd + nfats * fat_sz + 32)
            part_secs = (part_secs + 2047) // 2048 * 2048
        self.path = Path(path)
        self.part_lba = part_lba
        self.rsvd = rsvd
        self.nfats = nfats
        self.fat_sz = fat_sz
        self.spc = spc
        self.part_secs = part_secs
        self.root_clusters = root_clusters
        self.data_rel = rsvd + nfats * fat_sz
        self.cluster_count = (part_secs - self.data_rel) // spc
        if self.cluster_count < 65525:
            raise ValueError("FAT32 requires at least 65525 clusters")
        self.root_slots = root_clusters * ENTRIES_PER_CLUSTER
        self.fat: dict[int, int] = {}
        for i in range(root_clusters):
            clus = 2 + i
            self.fat[clus] = (clus + 1) if i + 1 < root_clusters else EOC
        self.next_free = FIRST_DATA_CLUSTER
        self.entries: list[tuple[bytes, int, int]] = []   # short name, clus, size
        self.names: set[bytes] = set()
        self.payload: list[tuple[int, bytes]] = []        # first cluster, data

    # -- building ---------------------------------------------------------
    def add_file(self, name: str, data: bytes) -> int:
        short = _short_name(name)
        if short in self.names:
            raise ValueError(f"duplicate file name: {name!r}")
        if len(self.entries) >= self.root_slots:
            raise ValueError("root directory is full (32 entries)")
        data = bytes(data)
        clusters = (len(data) + self.spc * SECTOR - 1) // (self.spc * SECTOR)
        if clusters:
            last_cluster = self.next_free + clusters - 1
            if last_cluster > self.cluster_count + 1:
                raise ValueError("image has no free clusters left")
            first = self.next_free
            for i in range(clusters):
                self.fat[first + i] = (first + i + 1) if i + 1 < clusters else EOC
            self.payload.append((first, data))
            self.next_free += clusters
        else:
            first = 0
        self.names.add(short)
        self.entries.append((short, first, len(data)))
        return first

    def _dir_bytes(self) -> bytes:
        raw = bytearray(self.root_clusters * ENTRIES_PER_CLUSTER * DIR_ENTRY)
        for index, (short, first, size) in enumerate(self.entries):
            off = index * DIR_ENTRY
            raw[off:off + 11] = short
            raw[off + 11] = 0x20                      # archive
            struct.pack_into("<H", raw, off + 20, (first >> 16) & 0xFFFF)
            struct.pack_into("<H", raw, off + 26, first & 0xFFFF)
            struct.pack_into("<I", raw, off + 28, size)
        # Everything past the last entry stays 0x00.  When all 32 slots are
        # used there is no terminator at all and dir_find() ends on the FAT EOC.
        return bytes(raw)

    def _fat_bytes(self) -> bytes:
        raw = bytearray(self.fat_sz * SECTOR)
        struct.pack_into("<I", raw, 0, 0x0FFFFFF8)
        struct.pack_into("<I", raw, 4, EOC)
        for clus, nxt in self.fat.items():
            struct.pack_into("<I", raw, clus * 4, nxt & EOC)
        return bytes(raw)

    def finish(self) -> dict[str, int]:
        total = self.part_lba + self.part_secs
        buf = bytearray(total * SECTOR)

        # MBR: one partition, FAT32 LBA.
        pe = struct.pack("<BBBBBBBBII", 0x00, 0x20, 0x21, 0x00, 0x0C,
                         0xFE, 0xFF, 0xFF, self.part_lba, self.part_secs)
        buf[446:462] = pe
        buf[510:512] = b"\x55\xAA"

        voff = self.part_lba * SECTOR
        vbr = bytearray(SECTOR)
        vbr[0:3] = b"\xEB\x58\x90"
        vbr[3:11] = b"MINIOS2 "
        struct.pack_into("<HBHBHHBHHHII", vbr, 11, SECTOR, self.spc, self.rsvd,
                         self.nfats, 0, 0, 0xF8, 0, 63, 255,
                         self.part_lba, self.part_secs)
        struct.pack_into("<IHHIHH12xBBB4s11s8s", vbr, 36, self.fat_sz, 0, 0,
                         2, 1, 6, 0x80, 0, 0x29, b"M2HD", b"MINIOS_HD  ",
                         b"FAT32   ")
        vbr[510:512] = b"\x55\xAA"
        buf[voff:voff + SECTOR] = vbr
        buf[voff + 6 * SECTOR:voff + 7 * SECTOR] = vbr      # backup boot sector

        allocated = self.next_free - 2
        fsi = bytearray(SECTOR)
        struct.pack_into("<I", fsi, 0, 0x41615252)
        struct.pack_into("<I", fsi, 484, 0x61417272)
        struct.pack_into("<I", fsi, 488, self.cluster_count - allocated)
        struct.pack_into("<I", fsi, 492, self.next_free)
        fsi[508:512] = b"\x00\x00\x55\xAA"
        buf[voff + SECTOR:voff + 2 * SECTOR] = fsi

        fat = self._fat_bytes()
        for i in range(self.nfats):
            off = (self.part_lba + self.rsvd + i * self.fat_sz) * SECTOR
            buf[off:off + len(fat)] = fat

        data_lba = self.part_lba + self.data_rel

        def cluster_off(clus: int) -> int:
            return (data_lba + (clus - 2) * self.spc) * SECTOR

        buf[cluster_off(2):cluster_off(2) + len(self._dir_bytes())] = self._dir_bytes()
        for first, data in self.payload:
            for i in range(0, len(data), self.spc * SECTOR):
                clus = first + i // (self.spc * SECTOR)
                chunk = data[i:i + self.spc * SECTOR]
                off = cluster_off(clus)
                buf[off:off + len(chunk)] = chunk

        self.path.write_bytes(buf)
        return {"part_lba": self.part_lba, "part_secs": self.part_secs,
                "fat_sz": self.fat_sz, "spc": self.spc,
                "clusters": self.cluster_count, "entries": len(self.entries)}


# -- reading --------------------------------------------------------------
class _Geometry:
    def __init__(self, data: bytes) -> None:
        if data[510:512] != b"\x55\xAA":
            raise ValueError("no MBR signature")
        part_lba, = struct.unpack_from("<I", data, 446 + 8)
        vbr = part_lba * SECTOR
        if data[vbr + 510:vbr + 512] != b"\x55\xAA":
            raise ValueError("no VBR signature")
        bytes_per_sector, = struct.unpack_from("<H", data, vbr + 11)
        spc = data[vbr + 13]
        rsvd, = struct.unpack_from("<H", data, vbr + 14)
        nfats = data[vbr + 16]
        fat_sz, = struct.unpack_from("<I", data, vbr + 36)
        root_clus, = struct.unpack_from("<I", data, vbr + 44)
        if bytes_per_sector != SECTOR:
            raise ValueError("unsupported sector size")
        self.part_lba = part_lba
        self.spc = spc
        self.data_lba = part_lba + rsvd + nfats * fat_sz
        self.fat_sz = fat_sz
        self.fat_lba = part_lba + rsvd
        self.root_clus = root_clus
        self.total_bytes = len(data)

    def fat_entry(self, data: bytes, clus: int) -> int:
        off = self.fat_lba * SECTOR + clus * 4
        return struct.unpack_from("<I", data, off)[0] & EOC

    def cluster_off(self, clus: int) -> int:
        return (self.data_lba + (clus - 2) * self.spc) * SECTOR


def read_file(path: Path, name: str) -> bytes | None:
    """Read an 8.3 file from the root directory (cluster chain aware)."""
    data = Path(path).read_bytes()
    geo = _Geometry(data)
    want = _short_name(name)
    clus = geo.root_clus
    seen = 0
    while 2 <= clus <= geo.total_bytes // SECTOR and seen < 4096:
        seen += 1
        base = geo.cluster_off(clus)
        for i in range(ENTRIES_PER_CLUSTER):
            ent = data[base + i * DIR_ENTRY:base + (i + 1) * DIR_ENTRY]
            if not ent or ent[0] == 0x00:
                return None
            if ent[0] == 0xE5:
                continue
            attr = ent[11]
            if attr & 0x08:                      # volume label
                continue
            if attr == 0x0F:                     # LFN slot (not used here)
                continue
            if ent[0:11] != want:
                continue
            first, = struct.unpack_from("<H", ent, 26)
            hi, = struct.unpack_from("<H", ent, 20)
            first |= hi << 16
            size, = struct.unpack_from("<I", ent, 28)
            out = bytearray()
            cur = first
            guard = 0
            while size > 0 and cur >= 2 and guard < 65536:
                guard += 1
                off = geo.cluster_off(cur)
                out += data[off:off + geo.spc * SECTOR]
                nxt = geo.fat_entry(data, cur)
                if nxt >= EOC - 8:
                    break
                cur = nxt
            return bytes(out[:size])
        nxt = geo.fat_entry(data, clus)
        if nxt >= EOC - 8:
            return None
        clus = nxt
    return None


def build_image(path: Path, files: dict[str, bytes]) -> dict[str, int]:
    """Build an image holding `files` in insertion order."""
    img = Fat32Image(path)
    for name, payload in files.items():
        img.add_file(name, payload)
    return img.finish()


# -- self-test ------------------------------------------------------------
def _selftest() -> int:
    stage3 = ["CC2.BIN"] + [f"S{i:02d}.C" for i in range(1, 14)] + [
        "MINICC.H", "CGX86.H", "CGINT.H", "RT_BLOB.BIN", "RT_SLIM.BIN",
        "RT_EMBED.H", "HELLO.C", "SHA256.C", "FATBIG.BIN"]

    with tempfile.TemporaryDirectory(prefix="fat32img-") as td_raw:
        td = Path(td_raw)
        payloads = {name: (name.encode() * (37 + i)).ljust(700 + i * 13, b"\xA5")
                    for i, name in enumerate(stage3)}

        img = td / "data.img"
        info = build_image(img, payloads)
        assert info["entries"] == len(stage3) == 23, info
        for name, want in payloads.items():
            got = read_file(img, name)
            assert got == want, f"round-trip mismatch for {name}"
        assert read_file(img, "NOPE.BIN") is None

        data = img.read_bytes()
        assert data[510:512] == b"\x55\xAA"
        geo = _Geometry(data)
        assert geo.root_clus == 2
        assert geo.fat_entry(data, 2) == 3, "root cluster 2 must chain to 3"
        assert geo.fat_entry(data, 3) >= EOC - 8, "root cluster 3 must be EOC"
        base2 = geo.cluster_off(2)
        base3 = geo.cluster_off(3)
        for i in range(16):
            assert data[base2 + i * DIR_ENTRY], "cluster 2 must have 16 entries"
        for i in range(7):
            assert data[base3 + i * DIR_ENTRY], "cluster 3 must hold entries 17-23"
        assert data[base3 + 7 * DIR_ENTRY] == 0x00, "terminator after entry 23"
        for i in range(16):
            attr = data[base2 + i * DIR_ENTRY + 11]
            assert not (attr & 0x08), "no volume-label entry in the root"

        # FAT1 == FAT2
        fat1 = (geo.fat_lba) * SECTOR
        fat2 = fat1 + geo.fat_sz * SECTOR
        assert data[fat1:fat1 + geo.fat_sz * SECTOR] == data[fat2:fat2 + geo.fat_sz * SECTOR]

        # FSInfo reflects the allocation.
        fsi = (geo.part_lba + 1) * SECTOR
        free, = struct.unpack_from("<I", data, fsi + 488)
        nxt, = struct.unpack_from("<I", data, fsi + 492)
        assert free == info["clusters"] - (nxt - 2), (free, nxt)

        # 32 entries fill two clusters with no 0x00 terminator at all.
        full = td / "full.img"
        big = {f"D{i:02d}.BIN": bytes([i]) * 16 for i in range(32)}
        build_image(full, big)
        fdata = full.read_bytes()
        fgeo = _Geometry(fdata)
        for clus in (2, 3):
            base = fgeo.cluster_off(clus)
            for i in range(16):
                assert fdata[base + i * DIR_ENTRY], "full root has no 0x00"
        assert fgeo.fat_entry(fdata, 3) >= EOC - 8
        for i in range(32):
            assert read_file(full, f"D{i:02d}.BIN") == bytes([i]) * 16

        # 33rd entry is rejected by the builder.
        over = Fat32Image(td / "over.img")
        for i in range(32):
            over.add_file(f"E{i:02d}.BIN", b"x")
        try:
            over.add_file("E32.BIN", b"x")
        except ValueError:
            pass
        else:
            raise AssertionError("33rd root entry must be rejected")

        # Empty file, duplicate name and non-8.3 names.
        empty = Fat32Image(td / "empty.img")
        empty.add_file("ZERO.BIN", b"")
        empty.finish()
        assert read_file(td / "empty.img", "ZERO.BIN") == b""
        dup = Fat32Image(td / "dup.img")
        dup.add_file("A.BIN", b"1")
        try:
            dup.add_file("a.bin", b"2")
        except ValueError:
            pass
        else:
            raise AssertionError("duplicate name must be rejected")
        for bad in ("TOOLONGNAME.TXT", "X.MORE"):
            try:
                Fat32Image(td / "bad.img").add_file(bad, b"x")
            except ValueError:
                pass
            else:
                raise AssertionError(f"non-8.3 name accepted: {bad}")

    print("FAT32-IMAGE SELFTEST PASS")
    return 0


if __name__ == "__main__":
    sys.exit(_selftest())
