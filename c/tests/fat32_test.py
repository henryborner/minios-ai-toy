#!/usr/bin/env python3
"""End-to-end verification for ATA/IDE PIO + FAT32 read/write + Directory VFS (D:/).

100% original MIT code. Exercises a booted MiniOS-C.img with an attached
MBR-partitioned FAT32 IDE disk image across TWO cold-boot QEMU sessions:

1. Host builds a 40 MB MBR-partitioned FAT32 image seeded with `SEED.TXT`
   and `DESKTOP/WELCOME.TXT`.
2. Session 1:
   - `metrics` baseline + `hdinfo` (ATA + FAT32 D: mounted)
   - Reads host-created `D:/SEED.TXT` and `D:/DESKTOP/WELCOME.TXT`
   - Directory & file ops: `D:`, `pwd`, `mkdir TESTDIR`, `cd TESTDIR`,
     `mkdir SUB`, redirection `>`, `mv`, `mv` into dir, cross-drive `cp`
     (`C:` <-> `D:`), non-empty `rmdir` refusal, empty `rmdir` success
   - Writes/seeks/verifies a >128 KB (`143,360` B) multi-cluster binary file
     `D:/BIG140K.BIN` via compiled C program (`cc`)
   - Copies `C:CLOCK.MEX` -> `D:/BIN/CLK.MEX` and executes `D:/BIN/CLK.MEX --selftest`
   - MicroPython on `D:`: `open('D:/PYOUT.TXT','w')`, `os.mkdir('D:/PYDIR')`, `os.listdir('D:/')`
   - `sync` + `metrics` after == before (0 frame leak)
3. Host-side raw FAT32 disk audit:
   - Verifies `FAT1 == FAT2`, valid non-looping cluster chains, exact
     `143,360` B bytes of `BIG140K.BIN`, non-zero >= 2026 DOS RTC date stamp,
     and clean removal of deleted entries.
4. Session 2 (cold reboot with same FAT32 disk image):
   - Verifies all persisted files, directories, checksums, and `.MEX` on `D:`!
"""
from __future__ import annotations

import os
import re
import socket
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
IMAGE = ROOT / "MiniOS-C.img"
QEMU = os.environ.get(
    "MINIOS_QEMU",
    r"C:\msys64\ucrt64\bin\qemu-system-i386.exe" if os.name == "nt"
    else "qemu-system-i386",
)

KEYMAP = {
    " ": "spc", "\n": "ret", "\t": "tab", "-": "minus", ".": "dot",
    "/": "slash", "=": "equal", "*": "shift-8", "(": "shift-9",
    ")": "shift-0", "+": "shift-equal", ":": "shift-semicolon",
    "_": "shift-minus", ",": "comma", ";": "semicolon",
    "'": "apostrophe", "\\": "backslash", "[": "bracket_left",
    "]": "bracket_right", "<": "shift-comma", ">": "shift-dot",
    '"': "shift-apostrophe", "{": "shift-bracket_left",
    "}": "shift-bracket_right", "!": "shift-1", "@": "shift-2",
    "#": "shift-3", "$": "shift-4", "%": "shift-5", "^": "shift-6",
    "&": "shift-7", "|": "shift-backslash", "?": "shift-slash",
    "~": "shift-grave_accent",
}


def free_port() -> int:
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


class Hmp:
    def __init__(self, port: int):
        for _ in range(50):
            try:
                self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
                break
            except OSError:
                time.sleep(0.15)
        self.s.settimeout(0.02)
        time.sleep(0.15)
        self._drain()

    def _drain(self) -> None:
        try:
            while self.s.recv(4096):
                pass
        except Exception:
            pass

    def cmd(self, line: str) -> None:
        self.s.sendall((line + "\n").encode())
        time.sleep(0.015)
        self._drain()

    def key(self, k: str) -> None:
        self.cmd("sendkey " + k)

    def type(self, text: str) -> None:
        for c in text:
            if c == "\n":
                self.key("ret")
            elif c == "\t":
                self.key("tab")
            elif "A" <= c <= "Z":
                self.key("shift-" + c.lower())
            else:
                self.key(KEYMAP.get(c, c))
            time.sleep(0.012)


def log_bytes(p: Path) -> bytes:
    return p.read_bytes() if p.exists() else b""


def log_size(p: Path) -> int:
    return p.stat().st_size if p.exists() else 0


def wait_for(p: Path, token: bytes, offset: int, timeout: float = 20.0) -> bytes:
    deadline = time.time() + timeout
    while time.time() < deadline:
        data = log_bytes(p)[offset:]
        idx = data.find(token)
        if idx >= 0 and b"\n" in data[idx:]:
            return data
        time.sleep(0.1)
    tail = log_bytes(p)[offset:][-1200:]
    raise AssertionError(f"timed out waiting for {token!r}; got: {tail!r}")


def get_metrics(h: Hmp, log: Path) -> tuple[int, int]:
    off = log_size(log)
    h.type("metrics\n")
    data = wait_for(log, b"[metrics] free=", off, 10.0)
    m = re.findall(rb"\[metrics\] free=(\d+) total=(\d+)", data)
    if not m:
        raise AssertionError(f"metrics parse failed: {data!r}")
    return int(m[-1][0]), int(m[-1][1])


def kill_proc(p: subprocess.Popen[bytes]) -> None:
    if p.poll() is not None:
        return
    p.terminate()
    try:
        p.wait(timeout=3)
    except subprocess.TimeoutExpired:
        p.kill()
        p.wait(timeout=3)


def dos_stamp(year: int = 2026, month: int = 12, day: int = 1,
              hour: int = 12, minute: int = 0, sec: int = 0) -> tuple[int, int]:
    date = ((year - 1980) << 9) | (month << 5) | day
    tm = (hour << 11) | (minute << 5) | (sec // 2)
    return date, tm


def make_dirent(name11: bytes, attr: int, clus: int, size: int) -> bytes:
    assert len(name11) == 11
    date, tm = dos_stamp()
    de = struct.pack(
        "<11sBBBHHHHHHHI",
        name11, attr, 0, 0, tm, date, date,
        (clus >> 16) & 0xFFFF, tm, date, clus & 0xFFFF, size,
    )
    assert len(de) == 32
    return de


def _lfn_checksum(name11: bytes) -> int:
    """Exact 8-bit VFAT short-name checksum used by LFN entries."""
    assert len(name11) == 11
    s = 0
    for b in name11:
        s = (((s & 1) << 7) + (s >> 1) + b) & 0xFF
    return s


def make_lfn_entries(long_name: str, short11: bytes) -> bytes:
    """Encode long_name into descending VFAT LFN entries for short11."""
    units = [ord(ch) for ch in long_name] + [0x0000]
    while len(units) % 13:
        units.append(0xFFFF)
    chunks = [units[i:i + 13] for i in range(0, len(units), 13)]
    total = len(chunks)
    chk = _lfn_checksum(short11)
    slots = (1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30)
    out = bytearray()
    for idx, chunk in enumerate(reversed(chunks)):
        ordv = total - idx  # physical order: highest ordinal first
        de = bytearray(32)
        de[0] = ordv | (0x40 if idx == 0 else 0)
        de[11] = 0x0F
        de[12] = 0
        de[13] = chk
        struct.pack_into("<H", de, 26, 0)
        for slot, unit in zip(slots, chunk):
            struct.pack_into("<H", de, slot, unit)
        out.extend(de)
    assert len(out) == total * 32
    return bytes(out)


def create_seeded_fat32_disk(img_path: Path, spc: int = 1) -> dict[str, int]:
    """Create an MBR-partitioned FAT32 image with host seed files.

    ``spc`` is the cluster size in sectors.  FAT32 requires >= 65525 clusters,
    so a bigger cluster needs a bigger volume: spc=1 keeps the historical
    40 MB baseline, spc=8 grows to ~270 MB.  Multi-sector cluster sizes are
    what exercise the bulk block I/O path in fat32_read/fat32_write.
    """
    part_lba = 2048
    rsvd = 32
    nfats = 2
    fat_sz = 620
    part_secs = max(79872, 65525 * spc + rsvd + nfats * fat_sz + 32)
    part_secs = (part_secs + 2047) // 2048 * 2048
    total_sectors = part_secs + part_lba
    data_secs = part_secs - rsvd - nfats * fat_sz
    assert data_secs // spc >= 65525

    buf = bytearray(total_sectors * 512)

    # MBR partition 0 (type 0x0C FAT32 LBA)
    pe = struct.pack("<BBBBBBBBII", 0x00, 0x20, 0x21, 0x00, 0x0C,
                     0xFE, 0xFF, 0xFF, part_lba, part_secs)
    buf[446:462] = pe
    buf[510:512] = b"\x55\xAA"

    # VBR
    vbr = bytearray(512)
    vbr[0:3] = b"\xEB\x58\x90"
    vbr[3:11] = b"MINIOS2 "
    struct.pack_into("<HBHBHHBHHHII", vbr, 11,
                     512, spc, rsvd, nfats, 0, 0, 0xF8, 0, 63, 255, part_lba, part_secs)
    struct.pack_into("<IHHIHH12xBBB4s11s8s", vbr, 36,
                     fat_sz, 0, 0, 2, 1, 6,
                     0x80, 0, 0x29, b"M2HD", b"MINIOS_HD  ", b"FAT32   ")
    vbr[510:512] = b"\x55\xAA"
    voff = part_lba * 512
    buf[voff:voff + 512] = vbr
    buf[voff + 6 * 512:voff + 7 * 512] = vbr

    lfn_script = "\n".join([
        "import os",
        "try:",
        "    def rd(p):",
        '        f=open(p,"rb"); d=f.read(); f.close(); return d',
        "    def wr(p,d):",
        '        f=open(p,"wb"); f.write(d); f.close()',
        '    print("B1")',
        '    assert b"Host-seeded VFAT" in rd("D:/Host Long Report v1.2.txt")',
        '    assert "Host Long Report v1.2.txt" in os.listdir("D:/")',
        '    wr("D:/My Notes v2.tar.gz",b"lfn-notes-ok")',
        '    assert rd("D:/My Notes v2.tar.gz")==b"lfn-notes-ok"',
        '    wr("D:/LongCollision Alpha.txt",b"alpha")',
        '    wr("D:/LongCollision Beta.txt",b"beta")',
        '    assert rd("D:/LongCollision Alpha.txt")==b"alpha"',
        '    assert rd("D:/LongCollision Beta.txt")==b"beta"',
        '    print("B2")',
        '    os.mkdir("D:/DEVNAMES")',
        '    for n in ("CON","NUL","PRN","AUX","COM1","LPT1"):',
        '        wr("D:/DEVNAMES/"+n,b"dev-"+n.encode())',
        '    for n in ("CON","NUL","PRN","AUX","COM1","LPT1"):',
        '        assert rd("D:/DEVNAMES/"+n)==b"dev-"+n.encode()',
        '    print("B3")',
        '    for p in ("D:/bad:name.txt","D:/bad*name.txt","D:/bad?name.txt","D:/bad<name.txt","D:/bad|name.txt"):',
        "        try:",
        '            open(p,"w")',
        "        except OSError:",
        "            pass",
        "        else:",
        '            raise AssertionError("noerr "+p)',
        "    try:",
        '        os.mkdir("D:/bad>dir")',
        "    except OSError:",
        "        pass",
        "    else:",
        '        raise AssertionError("mkdir noerr")',
        '    print("B4")',
        '    wr("D:/Temp Delete Very Long Filename.txt",b"tmp")',
        '    os.unlink("D:/Temp Delete Very Long Filename.txt")',
        '    assert "Temp Delete Very Long Filename.txt" not in os.listdir("D:/")',
        '    os.mkdir("D:/LFN Folder")',
        '    wr("D:/Rename Source Long Name.txt",b"rename-lfn-ok")',
        '    os.rename("D:/Rename Source Long Name.txt","D:/LFN Folder/Renamed Target Mixed.v2.txt")',
        '    assert rd("D:/LFN Folder/Renamed Target Mixed.v2.txt")==b"rename-lfn-ok"',
        '    wr("D:/LFN Folder/CaseTest.txt",b"case-ok")',
        '    os.rename("D:/LFN Folder/CaseTest.txt","D:/LFN Folder/CaseTest.TXT")',
        '    assert "CaseTest.TXT" in os.listdir("D:/LFN Folder")',
        '    print("B5")',
        '    p="D:"',
        "    for i in range(1,13):",
        '        p=p+"/Level%02d_Dir"%i',
        "        os.mkdir(p)",
        '    f=p+"/Deep Document Final.txt"',
        "    assert len(f)>150",
        '    wr(f,b"deep-12-levels-ok")',
        '    assert rd(f)==b"deep-12-levels-ok"',
        '    os.mkdir("D:/My Project")',
        "    wr('D:/My Project/my header.h', b'#define LFN_GREET \"LFN-CC-EXEC-OK\"\\n')",
        "    wr('D:/My Project/Hello World.c', b'#include <stdio.h>\\n#include \"my header.h\"\\nint main(void){printf(\"%s\\\\n\",LFN_GREET);return 0;}\\n')",
        '    print("LFN_ALL_PASS")',
        "except Exception as e:",
        '    print("LFN_ERR", repr(e))',
    ]).encode("ascii") + b"\n"
    t5b_nclus = (len(lfn_script) + spc * 512 - 1) // (spc * 512)
    t5b_start = 7

    # FSInfo
    fsi = bytearray(512)
    struct.pack_into("<I", fsi, 0, 0x41615252)
    # FSInfo stores the free cluster count in *clusters*; it only looked like
    # sectors because every volume used to be spc=1.  Getting this wrong makes
    # the guest trust a bogus free count and misbehave on spc>1 volumes.
    struct.pack_into("<IIII", fsi, 484, 0x61417272,
                     data_secs // spc - (5 + t5b_nclus),
                     t5b_start + t5b_nclus, 0xAA550000)
    # Set final signature word at offset 508 properly (0xAA550000 == bytes 00 00 55 AA)
    struct.pack_into("<I", fsi, 508, 0xAA550000)
    buf[voff + 512:voff + 1024] = fsi

    def put_clus(clus: int, data: bytes) -> None:
        lba = part_lba + rsvd + nfats * fat_sz + (clus - 2) * spc
        off = lba * 512
        buf[off:off + len(data)] = data

    def set_fat(clus: int, val: int) -> None:
        for f in range(nfats):
            foff = (part_lba + rsvd + f * fat_sz) * 512 + clus * 4
            struct.pack_into("<I", buf, foff, val)

    set_fat(0, 0x0FFFFFF8)
    set_fat(1, 0x0FFFFFFF)
    for c in (2, 3, 4, 5):
        set_fat(c, 0x0FFFFFFF)
    set_fat(6, 0x0FFFFFFF)
    for i in range(t5b_nclus):
        c = t5b_start + i
        set_fat(c, (c + 1) if i + 1 < t5b_nclus else 0x0FFFFFFF)
        chunk = lfn_script[i * spc * 512:(i + 1) * spc * 512]
        put_clus(c, chunk)

    seed_data = b"Host-created FAT32 seed payload!\n"
    welcome_data = b"Welcome to MiniOS D:/DESKTOP!\n"
    lfn_seed_data = b"Host-seeded VFAT LFN payload!\n"
    put_clus(4, seed_data)
    put_clus(5, welcome_data)
    put_clus(6, lfn_seed_data)

    root_dir = (
        make_dirent(b"MINIOS_HD  ", 0x08, 0, 0)
        + make_dirent(b"SEED    TXT", 0x20, 4, len(seed_data))
        + make_dirent(b"DESKTOP    ", 0x10, 3, 0)
        + make_lfn_entries("Host Long Report v1.2.txt", b"HOSTLO~1TXT")
        + make_dirent(b"HOSTLO~1TXT", 0x20, 6, len(lfn_seed_data))
        + make_dirent(b"T5B     PY ", 0x20, t5b_start, len(lfn_script))
    )
    put_clus(2, root_dir)

    desk_dir = (
        make_dirent(b".          ", 0x10, 3, 0)
        + make_dirent(b"..         ", 0x10, 0, 0)
        + make_dirent(b"WELCOME TXT", 0x20, 5, len(welcome_data))
    )
    put_clus(3, desk_dir)

    img_path.write_bytes(buf)
    return {
        "part_lba": part_lba,
        "rsvd": rsvd,
        "nfats": nfats,
        "fat_sz": fat_sz,
        "spc": spc,
        "root_clus": 2,
    }


def _name_from_83(raw: bytes) -> str:
    base = raw[0:8].decode("ascii", errors="replace").rstrip(" ")
    ext = raw[8:11].decode("ascii", errors="replace").rstrip(" ")
    return f"{base}.{ext}" if ext else base


def audit_fat32_disk(img_path: Path, info: dict[str, int]) -> None:
    """Audit FAT1==FAT2, cluster chains, 140 KB payload, timestamps, and deletes."""
    data = img_path.read_bytes()
    part_lba = info["part_lba"]
    rsvd = info["rsvd"]
    nfats = info["nfats"]
    fat_sz = info["fat_sz"]
    spc = info["spc"]
    data_lba = part_lba + rsvd + nfats * fat_sz

    fat1_off = (part_lba + rsvd) * 512
    fat2_off = (part_lba + rsvd + fat_sz) * 512
    fat_bytes = fat_sz * 512
    fat1 = data[fat1_off:fat1_off + fat_bytes]
    fat2 = data[fat2_off:fat2_off + fat_bytes]
    assert fat1 == fat2, "FAT1 and FAT2 diverged!"

    def next_clus(c: int) -> int:
        return struct.unpack_from("<I", fat1, c * 4)[0] & 0x0FFFFFFF

    def read_chain(start: int, size: int | None = None) -> bytes:
        if start < 2:
            return b""
        seen: set[int] = set()
        out = bytearray()
        c = start
        while 2 <= c < 0x0FFFFFF8:
            assert c not in seen, f"cluster loop at {c}"
            seen.add(c)
            off = (data_lba + (c - 2) * spc) * 512
            out.extend(data[off:off + spc * 512])
            c = next_clus(c)
        return bytes(out[:size]) if size is not None else bytes(out)

    def audit_and_read_dir(
        start: int, path_label: str
    ) -> dict[str, tuple[int, int, int, int, str]]:
        """Strict VFAT walk: validate every LFN run and forbid orphan LFNs."""
        raw = read_chain(start)
        entries: dict[str, tuple[int, int, int, int, str]] = {}
        lfn_active = False
        lfn_sum = 0
        expected_ord = 0
        chunks: dict[int, str] = {}

        def lfn_reset() -> None:
            nonlocal lfn_active, lfn_sum, expected_ord, chunks
            lfn_active = False
            lfn_sum = 0
            expected_ord = 0
            chunks = {}

        slots = (1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30)
        for off in range(0, len(raw), 32):
            de = raw[off:off + 32]
            if de[0] == 0x00:
                if lfn_active:
                    raise AssertionError(f"orphan LFN in {path_label}")
                break
            if de[0] == 0xE5:
                if lfn_active:
                    raise AssertionError(f"orphan LFN in {path_label}")
                continue
            attr = de[11]
            if attr == 0x0F:
                assert de[12] == 0, f"bad LFN type in {path_label}"
                assert struct.unpack_from("<H", de, 26)[0] == 0, (
                    f"LFN first_clus != 0 in {path_label}"
                )
                ordv = de[0] & 0x1F
                assert 1 <= ordv <= 20, f"bad LFN ordinal in {path_label}"
                if not lfn_active:
                    assert de[0] & 0x40, f"LFN missing 0x40 start in {path_label}"
                    lfn_active = True
                    lfn_sum = de[13]
                    expected_ord = ordv
                    chunks = {}
                else:
                    assert not (de[0] & 0x40), f"extra 0x40 LFN in {path_label}"
                assert de[13] == lfn_sum, f"LFN checksum mismatch in {path_label}"
                assert ordv == expected_ord, (
                    f"LFN ordinal {ordv} != {expected_ord} in {path_label}"
                )
                expected_ord -= 1
                units = [struct.unpack_from("<H", de, p)[0] for p in slots]
                seen_nul = False
                piece = bytearray()
                for u in units:
                    if seen_nul:
                        assert u == 0xFFFF, f"bad LFN pad in {path_label}"
                    elif u == 0x0000:
                        seen_nul = True
                    else:
                        piece.extend(struct.pack("<H", u))
                chunks[ordv] = bytes(piece).decode("utf-16-le")
                continue
            if attr & 0x08:
                if lfn_active:
                    raise AssertionError(f"orphan LFN in {path_label}")
                continue
            s83 = _name_from_83(de[:11])
            if lfn_active:
                assert expected_ord == 0, (
                    f"broken/orphan LFN before {s83} in {path_label}"
                )
                assert lfn_sum == _lfn_checksum(de[:11]), (
                    f"broken/orphan LFN before {s83} in {path_label}"
                )
                name = "".join(chunks[k] for k in sorted(chunks))
            else:
                name = s83
            chi, wdate, clo, sz = struct.unpack_from("<H2xHHI", de, 20)
            clus = (chi << 16) | clo
            entries[name] = (attr, clus, sz, wdate, s83)
            lfn_reset()
        if lfn_active:
            raise AssertionError(f"orphan LFN in {path_label}")
        return entries

    walked: dict[int, dict[str, tuple[int, int, int, int, str]]] = {}

    def walk(
        start: int, path_label: str
    ) -> dict[str, tuple[int, int, int, int, str]]:
        assert start not in walked, f"directory loop at {path_label}"
        ents = audit_and_read_dir(start, path_label)
        walked[start] = ents
        for nm, rec in ents.items():
            if (rec[0] & 0x10) and nm not in (".", "..") and rec[1] >= 2:
                walk(rec[1], f"{path_label}/{nm}")
        return ents

    def _lookup(
        ents: dict[str, tuple[int, int, int, int, str]], want: str, where: str
    ) -> tuple[str, tuple[int, int, int, int, str]]:
        if want in ents:
            return want, ents[want]
        wn = "".join(c for c in want.upper() if c.isalnum())
        for nm, rec in ents.items():
            if "".join(c for c in nm.upper() if c.isalnum()) == wn:
                return nm, rec
        head = "".join(
            c for c in want.split(".")[0].split()[0].upper() if c.isalnum()
        )[:6]
        for nm, rec in ents.items():
            s83 = rec[4].upper()
            if "~" in s83 and s83.startswith(head):
                return nm, rec
        raise AssertionError(f"missing {want} in {where}: {list(ents.keys())}")

    root = walk(info["root_clus"], "D:")
    for req in ("SEED.TXT", "DESKTOP", "TESTDIR", "BIG140K.BIN", "BIN", "PYOUT.TXT", "PYDIR"):
        assert req in root, f"missing root entry {req}: got {list(root.keys())}"
    assert "EMPTYD" not in root and "DELETEME.TXT" not in root, (
        f"deleted entries still visible in root: {list(root.keys())}"
    )

    pyout = read_chain(root["PYOUT.TXT"][1], root["PYOUT.TXT"][2])
    assert pyout == b"mpy-fat32-ok", f"unexpected PYOUT.TXT: {pyout!r}"

    attr, big_clus, big_sz, big_date, _big_s83 = root["BIG140K.BIN"]
    assert big_sz == 143360, f"expected 143360 B, got {big_sz}"
    year = ((big_date >> 9) & 0x7F) + 1980
    assert year >= 2026, f"unexpected DOS year {year} (raw 0x{big_date:04x})"
    big_bytes = read_chain(big_clus, big_sz)
    expected = bytes(((i * 73 + 19) & 0xFF) for i in range(143360))
    assert big_bytes == expected, "BIG140K.BIN payload mismatch on host disk image!"

    testdir = walked[root["TESTDIR"][1]]
    assert "A.TXT" not in testdir and "B.TXT" not in testdir, (
        f"renamed files still in TESTDIR: {list(testdir.keys())}"
    )
    assert "SUB" in testdir and "H.C" in testdir and "CKT" not in testdir, (
        f"TESTDIR bad: {list(testdir.keys())}"
    )
    subdir = walked[testdir["SUB"][1]]
    assert "B.TXT" in subdir, f"TESTDIR/SUB missing B.TXT: {list(subdir.keys())}"
    btxt = read_chain(subdir["B.TXT"][1], subdir["B.TXT"][2])
    assert b"FAT32_HELLO" in btxt, f"unexpected SUB/B.TXT bytes: {btxt!r}"

    bindir = walked[root["BIN"][1]]
    assert "CLK.MEX" in bindir and bindir["CLK.MEX"][2] > 4096

    # ---- VFAT LFN, deep path, device names and zero-orphan coverage ----
    assert "Host Long Report v1.2.txt" in root, f"missing host LFN: {list(root.keys())}"
    hl = root["Host Long Report v1.2.txt"]
    assert read_chain(hl[1], hl[2]) == b"Host-seeded VFAT LFN payload!\n"

    assert "My Notes v2.tar.gz" in root, f"missing mixed-case LFN: {list(root.keys())}"
    notes = root["My Notes v2.tar.gz"]
    assert read_chain(notes[1], notes[2]) == b"lfn-notes-ok"

    assert "LongCollision Alpha.txt" in root and "LongCollision Beta.txt" in root, (
        f"missing collision LFNs: {list(root.keys())}"
    )
    ca = root["LongCollision Alpha.txt"]
    cb = root["LongCollision Beta.txt"]
    assert ca[4].upper().endswith(".TXT") and cb[4].upper().endswith(".TXT")
    assert "~" in ca[4] and "~" in cb[4] and ca[4] != cb[4], (
        f"bad collision short aliases: {ca[4]!r} vs {cb[4]!r}"
    )
    assert read_chain(ca[1], ca[2]) == b"alpha"
    assert read_chain(cb[1], cb[2]) == b"beta"

    assert "DEVNAMES" in root, f"missing DEVNAMES: {list(root.keys())}"
    devd = walked[root["DEVNAMES"][1]]
    for dn in ("CON", "NUL", "PRN", "AUX", "COM1", "LPT1"):
        assert dn in devd, f"missing device-named file {dn}: {list(devd.keys())}"
        rec = devd[dn]
        assert read_chain(rec[1], rec[2]) == b"dev-" + dn.encode()

    assert "LFN Folder" in root, f"missing LFN Folder: {list(root.keys())}"
    lfnd = walked[root["LFN Folder"][1]]
    assert "Renamed Target Mixed.v2.txt" in lfnd, f"missing renamed LFN: {list(lfnd.keys())}"
    rt = lfnd["Renamed Target Mixed.v2.txt"]
    assert read_chain(rt[1], rt[2]) == b"rename-lfn-ok"
    assert "CaseTest.TXT" in lfnd, f"case-only rename did not update LFN: {list(lfnd.keys())}"
    ct = lfnd["CaseTest.TXT"]
    assert ct[4].upper().endswith(".TXT"), f"bad case-only alias {ct[4]}"
    assert read_chain(ct[1], ct[2]) == b"case-ok"

    all_names = {nm for ents in walked.values() for nm in ents}
    assert "Temp Delete Very Long Filename.txt" not in all_names
    assert "Rename Source Long Name.txt" not in all_names

    cur = root
    for lvl in range(1, 13):
        want_dir = "Level%02d_Dir" % lvl
        assert want_dir in cur, f"missing deep dir {want_dir}: {list(cur.keys())}"
        cur = walked[cur[want_dir][1]]
    assert "Deep Document Final.txt" in cur, f"missing 12-level deep file: {list(cur.keys())}"
    drec = cur["Deep Document Final.txt"]
    assert read_chain(drec[1], drec[2]) == b"deep-12-levels-ok"

    assert "My Project" in root, f"missing D:/My Project: {list(root.keys())}"
    proj = walked[root["My Project"][1]]
    assert "my header.h" in proj, f"missing my header.h: {list(proj.keys())}"
    assert "Hello World.c" in proj, f"missing Hello World.c: {list(proj.keys())}"
    assert "Hello World.mex" in proj and proj["Hello World.mex"][2] > 4096, (
        f"Hello World.mex missing/too small: {proj.get('Hello World.mex')}"
    )

    print("[PASS] 6. Host FAT32 audit: FAT1==FAT2, 140 KB chain exact, 2026 RTC date, "
          "LFN zero-orphan all dirs, deep path, device names")


def boot_qemu(td_path: Path, disk_img: Path, log: Path, name: str) -> tuple[subprocess.Popen[bytes], Hmp]:
    port = free_port()
    p = subprocess.Popen([
        QEMU, "-name", name,
        "-drive", f"file={IMAGE},if=floppy,format=raw,readonly=on",
        "-drive", f"file={disk_img},if=ide,format=raw",
        "-boot", "a", "-m", "128", "-vga", "std",
        "-display", "none",
        "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
        "-serial", f"file:{log}", "-rtc", "base=localtime",
    ], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    # Do not type into a guest that has not finished booting: QEMU's PS/2
    # queue is lossy and CI runners are slower than a local machine.
    try:
        wait_for(log, b"[mouse]", 0, 20.0)
    except Exception:
        kill_proc(p)
        raise
    time.sleep(1.5)
    return p, Hmp(port)


def main(spc: int = 1) -> int:
    if not IMAGE.exists() or IMAGE.stat().st_size != 1_474_560:
        raise SystemExit(f"bad MiniOS-C.img: {IMAGE}")

    with tempfile.TemporaryDirectory() as td:
        td_path = Path(td)
        disk_img = td_path / "fat32_hd.img"
        info = create_seeded_fat32_disk(disk_img, spc)
        print(f"[fat32_test] cluster size = {spc} sector(s), "
              f"{disk_img.stat().st_size // (1024 * 1024)} MB volume", flush=True)

        # ---- Session 1 ----
        log1 = td_path / "session1.log"
        p, h = boot_qemu(td_path, disk_img, log1, "MiniOS-fat32-s1")
        try:
            free0, tot0 = get_metrics(h, log1)
            print(f"[metrics] baseline free={free0}/{tot0}")

            # 1. hdinfo + read host-created files
            off = log_size(log1)
            h.type("hdinfo > C:O1.TXT ; cat D:/SEED.TXT >> C:O1.TXT ; cat D:/DESKTOP/WELCOME.TXT >> C:O1.TXT ; download O1.TXT\n")
            d1 = wait_for(log1, b"<<<END>>>", off, 12.0)
            assert b"FAT32 D: mounted" in d1 and b"MINIOS_HD" in d1, f"hdinfo bad: {d1!r}"
            assert b"Host-created FAT32 seed payload!" in d1, f"SEED.TXT read failed: {d1!r}"
            assert b"Welcome to MiniOS D:/DESKTOP!" in d1, f"WELCOME.TXT read failed: {d1!r}"
            print("[PASS] 1. ATA/IDE probe, FAT32 mount, and host->guest file read")

            # 2. Shell navigation, mkdir/rmdir, mv, cross-drive cp
            off = log_size(log1)
            h.type("D:\n")
            time.sleep(0.15)
            h.type("pwd > C:O2.TXT ; mkdir TESTDIR ; cd TESTDIR ; pwd >> C:O2.TXT\n")
            time.sleep(0.15)
            h.type("mkdir SUB ; mkdir CKT ; echo FAT32_HELLO > A.TXT\n")
            time.sleep(0.15)
            h.type("mv A.TXT B.TXT ; mv B.TXT SUB ; cat SUB/B.TXT >> C:O2.TXT\n")
            time.sleep(0.15)
            h.type("cp C:HELLO.C D:/TESTDIR/H.C\n")
            time.sleep(0.15)
            h.type("cp D:/TESTDIR/SUB/B.TXT C:FROMHD.TXT ; cat C:FROMHD.TXT >> C:O2.TXT\n")
            time.sleep(0.15)
            h.type("rmdir CKT ; cd .. ; mkdir EMPTYD\n")
            time.sleep(0.15)
            h.type("echo X > DELETEME.TXT ; rm DELETEME.TXT ; rmdir EMPTYD\n")
            time.sleep(0.15)
            h.type("cd TESTDIR ; ls > C:O2LS.TXT ; cd ..\n")
            time.sleep(0.15)
            h.type("download O2.TXT\n")
            d2 = wait_for(log1, b"<<<END>>>", off, 20.0)
            assert b"D:/\n" in d2 and b"D:/TESTDIR\n" in d2, f"pwd failed: {d2!r}"
            assert d2.count(b"FAT32_HELLO") >= 2, f"mv/cp roundtrip failed: {d2!r}"

            # Check non-empty rmdir fails while TESTDIR has files
            off = log_size(log1)
            h.type("rmdir TESTDIR\n")
            time.sleep(0.25)
            h.type("echo RMDIR_RC=$? > C:O2R.TXT ; download O2R.TXT\n")
            d2r = wait_for(log1, b"<<<END>>>", off, 10.0)
            assert b"RMDIR_RC=1" in d2r, f"non-empty rmdir should fail: {d2r!r}"
            print("[PASS] 2. Shell D:/ cd/pwd/mkdir/rmdir/mv/cp and cross-drive C:<->D: copy")

            # 3. Compile & run >128 KB multi-cluster write + seek + verify in C
            c_lines = [
                "#include <stdio.h>",
                "extern int minios_serial_write(const void *buf, unsigned int len);",
                "int main(void){",
                "  static unsigned char b[512];",
                "  minios_serial_write(\"BIG0\\n\", 5);",
                '  FILE *f=fopen("D:/BIG140K.BIN","wb"); if(!f) return 1;',
                "  minios_serial_write(\"BIG1\\n\", 5);",
                "  int off=0;",
                "  for(int c=0;c<280;c++){",
                "    for(int i=0;i<512;i++){b[i]=(unsigned char)((off*73+19)&255);off++;}",
                "    if(fwrite(b,1,512,f)!=512) return 2;",
                "  }",
                "  minios_serial_write(\"BIG2\\n\", 5);",
                "  fclose(f);",
                '  f=fopen("D:/BIG140K.BIN","rb"); if(!f) return 3;',
                "  if(fseek(f,0,SEEK_END)!=0 || ftell(f)!=143360) return 4;",
                "  if(fseek(f,100000,SEEK_SET)!=0) return 5;",
                "  if(fread(b,1,512,f)!=512) return 6;",
                "  for(int i=0;i<512;i++){",
                "    if(b[i]!=(unsigned char)(((100000+i)*73+19)&255)) return 7;",
                "  }",
                "  minios_serial_write(\"BIG3\\n\", 5);",
                "  fclose(f);",
                '  printf("BIG140K PASS\\n");',
                "  return 0;",
                "}",
            ]
            for idx, ln in enumerate(c_lines):
                op = ">" if idx == 0 else ">>"
                h.type(f"echo '{ln}' {op} C:BIGTEST.C\n")

            off = log_size(log1)
            h.type("cc -O1 --slim --mex C:BIGTEST.C -o C:BIGTEST.MEX\n")
            wait_for(log1, b"BIGTEST.MEX", off, 180.0)
            time.sleep(0.3)

            off = log_size(log1)
            h.type("C:BIGTEST.MEX > C:O3.TXT ; download O3.TXT\n")
            d3 = wait_for(log1, b"<<<END>>>", off, 120.0)
            assert b"BIG140K PASS" in d3, f"BIG140K C test failed: {d3!r}"
            print("[PASS] 3. >128 KB (143,360 B) FAT32 write, seek, and checksum verify")

            # 4. Execute .MEX directly off FAT32 D:/BIN/CLK.MEX
            off = log_size(log1)
            h.type("mkdir D:/BIN ; cp C:CLOCK.MEX D:/BIN/CLK.MEX\n")
            h.type("D:/BIN/CLK.MEX --selftest > C:O4.TXT ; download O4.TXT\n")
            d4 = wait_for(log1, b"<<<END>>>", off, 15.0)
            assert b"[clock-mex] PASS" in d4, f"exec from D: failed: {d4!r}"
            print("[PASS] 4. Direct .MEX execution from D:/BIN/CLK.MEX")

            # 5. MicroPython on D:.  Keep every typed line short: SHELL.MEX's
            # LINE_MAX is 256 and QEMU's PS/2 queue can drop keys when a long
            # line is pumped in fast, so write a script and run it instead of
            # passing a 250-byte `py -c` one-liner.
            off = log_size(log1)
            py_lines = [
                "import os",
                "try:",
                '    f=open("D:/PYOUT.TXT","w")',
                '    f.write("mpy-fat32-ok")',
                "    f.close()",
                '    print("M1")',
                '    os.mkdir("D:/PYDIR")',
                '    print("M2")',
                '    print("PYLIST", sorted(os.listdir("D:/")))',
                '    print("M3")',
                "except Exception as e:",
                '    print("ERR", repr(e))',
            ]
            for idx, ln in enumerate(py_lines):
                op = ">" if idx == 0 else ">>"
                h.type(f"echo '{ln}' {op} C:T5.PY\n")
                time.sleep(0.05)
            h.type("py C:T5.PY > C:O5.TXT ; download O5.TXT\n")
            d5 = wait_for(log1, b"<<<END>>>", off, 30.0)
            assert b"M3" in d5 and b"PYLIST" in d5 and b"PYOUT.TXT" in d5 and b"PYDIR" in d5, (
                f"MicroPython D: failed: {d5!r}"
            )
            print("[PASS] 5. MicroPython open()/os.mkdir()/os.listdir() on D:")

            # 5b. VFAT LFN, deep paths, illegal chars, device names (script seeded on D:/T5B.PY).
            off = log_size(log1)
            h.type("py D:/T5B.PY > C:O5B.TXT ; rm D:/T5B.PY ; download O5B.TXT\n")
            d5b = wait_for(log1, b"<<<END>>>", off, 60.0)
            assert b"LFN_ALL_PASS" in d5b and b"B5" in d5b, (
                f"VFAT LFN/deep-path test failed: {d5b!r}"
            )
            print("[PASS] 5b. VFAT LFN, 12-level deep path, illegal chars, device names")

            # 5c. CC.MEX self-hosted compile with #include on a D: path that
            # contains spaces, then execute the resulting .MEX from D:.
            off = log_size(log1)
            h.type('cc -O1 --slim --mex "D:/My Project/Hello World.c" -o "D:/My Project/Hello World.mex"\n')
            wait_for(log1, b"[minicc] OK D:/My Project/Hello World.mex", off, 180.0)
            time.sleep(0.3)

            off = log_size(log1)
            h.type('"D:/My Project/Hello World.mex" > C:O5C.TXT ; download O5C.TXT\n')
            d5c = wait_for(log1, b"<<<END>>>", off, 20.0)
            assert b"LFN-CC-EXEC-OK" in d5c, f"CC.MEX self-hosted LFN exec failed: {d5c!r}"
            print("[PASS] 5c. CC.MEX self-hosted compile + #include + exec on D: LFN/space path")

            # Clean temp C: files, then verify warmed 0-frame-leak across a full
            # FAT32 + MPY + MEX cycle.  Download a sentinel file so the sample
            # is only taken after the shell finished `rm` and `sync`.
            h.type("C: ; rm O1.TXT O2.TXT O2LS.TXT O2R.TXT O3.TXT O4.TXT O5.TXT O5B.TXT O5C.TXT FROMHD.TXT BIGTEST.C BIGTEST.MEX T5.PY\n")
            h.type("sync\n")
            off = log_size(log1)
            h.type("echo S1 > C:OS1.TXT ; download OS1.TXT ; rm OS1.TXT\n")
            wait_for(log1, b"<<<END>>>", off, 15.0)
            time.sleep(0.2)
            free1, tot1 = get_metrics(h, log1)
            warm_delta = free0 - free1
            assert 0 <= warm_delta <= 192, (
                f"unexpected permanent cache delta {warm_delta} ({free0} -> {free1})"
            )

            off = log_size(log1)
            h.type("mkdir D:/LEAKD ; echo lk > D:/LEAKD/F.TXT ; rm D:/LEAKD/F.TXT ; rmdir D:/LEAKD\n")
            h.type("D:/BIN/CLK.MEX --selftest\n")
            h.type('py -c "open(\'D:/LK.TXT\',\'w\').write(\'z\')" ; rm D:/LK.TXT\n')
            h.type("sync\n")
            wait_for(log1, b"[clock-mex] PASS", off, 25.0)
            off = log_size(log1)
            h.type("echo S2 > C:OS2.TXT ; download OS2.TXT ; rm OS2.TXT\n")
            wait_for(log1, b"<<<END>>>", off, 15.0)
            time.sleep(0.3)
            free2, tot2 = get_metrics(h, log1)
            assert (free1, tot1) == (free2, tot2), (
                f"frame leak detected! before=({free1},{tot1}) after=({free2},{tot2})"
            )
            print(f"[PASS] 7. 0-frame-leak verified: {free1} == {free2} (warmed delta={warm_delta}, total={tot2})")
        finally:
            kill_proc(p)

        # Host-side raw FAT32 filesystem audit
        audit_fat32_disk(disk_img, info)

        # ---- Session 2: cold reboot persistence check ----
        log2 = td_path / "session2.log"
        p2, h2 = boot_qemu(td_path, disk_img, log2, "MiniOS-fat32-s2")
        try:
            off = log_size(log2)
            h2.type("cat D:/PYOUT.TXT > C:P.TXT ; cat \"D:/My Notes v2.tar.gz\" >> C:P.TXT ; ls D:/DESKTOP >> C:P.TXT ; ls D:/ >> C:P.TXT ; D:/BIN/CLK.MEX --selftest >> C:P.TXT ; \"D:/My Project/Hello World.mex\" >> C:P.TXT ; download P.TXT\n")
            s2 = wait_for(log2, b"<<<END>>>", off, 20.0)
            assert b"mpy-fat32-ok" in s2, f"Session 2 PYOUT.TXT lost: {s2!r}"
            assert b"lfn-notes-ok" in s2, f"Session 2 LFN file lost: {s2!r}"
            assert b"LFN-CC-EXEC-OK" in s2, f"Session 2 LFN .MEX exec failed: {s2!r}"
            assert b"WELCOME.TXT" in s2, f"Session 2 D:/DESKTOP bad: {s2!r}"
            assert b"BIG140K.BIN" in s2, f"Session 2 BIG140K.BIN missing: {s2!r}"
            assert b"[clock-mex] PASS" in s2, f"Session 2 CLK.MEX failed: {s2!r}"
            print("[PASS] 8. Cold reboot persistence verified across QEMU sessions")
        finally:
            kill_proc(p2)

    print("FAT32 END-TO-END TEST PASS")
    return 0


if __name__ == "__main__":
    import sys
    _spc = int(sys.argv[1]) if len(sys.argv) > 1 else 1
    raise SystemExit(main(_spc))
