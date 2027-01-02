#!/usr/bin/env python3
"""Compile MiniCC's canonical embedded headers into compressed C data.

``c/minicc/src/builtin_headers.inc`` is the readable, minified source of truth.
This tool compresses every marked header (content + NUL) into the repository's
UMPZ container (raw RFC1951 deflate + Adler-32) and writes a generated block
of byte arrays + a descriptor table into ``c/minicc/src/builtin_inc.c``.

The generated block is delimited by BEGIN/END markers.  ``--check`` parses the
checked-in block, inflates each compressed array with Python's zlib, and
compares the uncompressed bytes/metadata to the canonical file.  It
intentionally does NOT require identical compressed bytes: zlib versions on
different hosts can emit different valid deflate streams for the same input.

Run: python tools/compress_builtin_headers.py [--check]
"""
from __future__ import annotations

import re
import struct
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import minify_builtin_headers as mh  # noqa: E402

ROOT = HERE.parent
SRC = ROOT / "c" / "minicc" / "src"
INCLUDE = SRC / "builtin_headers.inc"
BUILTIN = SRC / "builtin_inc.c"
BEGIN = "/* BEGIN GENERATED EMBEDDED HEADERS: tools/compress_builtin_headers.py */"
END = "/* END GENERATED EMBEDDED HEADERS */"
EXPECTED_HEADERS = 36
UMPZ_HEADER = 16


def umpz_pack(data: bytes) -> bytes:
    co = zlib.compressobj(9, zlib.DEFLATED, -15)
    payload = co.compress(data) + co.flush()
    return (b"UMPZ" + struct.pack("<III", len(data), len(payload),
                                  zlib.adler32(data) & 0xFFFFFFFF) + payload)


def parse_canonical() -> list[tuple[str, str, bytes]]:
    text = INCLUDE.read_text(encoding="utf-8")
    entries = mh.parse_header_source(text)
    if len(entries) != EXPECTED_HEADERS:
        raise SystemExit(
            f"[hdr-compress] expected {EXPECTED_HEADERS} canonical headers, "
            f"parsed {len(entries)} from {INCLUDE}")
    names = [name for name, _sym, _content in entries]
    syms = [sym for _name, sym, _content in entries]
    if len(set(names)) != len(names) or len(set(syms)) != len(syms):
        raise SystemExit("[hdr-compress] duplicate header name/symbol in "
                         "builtin_headers.inc")
    return [(name, sym, content.encode("utf-8"))
            for name, sym, content in entries]


def render_byte_array(symbol: str, data: bytes) -> list[str]:
    out = [f"static const unsigned char {symbol}[] ="]
    for off in range(0, len(data), 24):
        chunk = data[off:off + 24]
        out.append('\t"' + "".join(f"\\x{b:02x}" for b in chunk) + '"')
    out.append(";")
    return out


def generate_block(entries: list[tuple[str, str, bytes]]) -> str:
    raw_max = max(len(data) + 1 for _name, _sym, data in entries)
    lines = [
        BEGIN,
        "/* Generated from builtin_headers.inc; do not edit by hand. */",
        "typedef struct BuiltinHeader {",
        "    const char *name;",
        "    const unsigned char *packed;",
        "    unsigned int packed_len;",
        "    unsigned int raw_len;",
        "} BuiltinHeader;",
        "",
        f"#define BUILTIN_HDR_MAX_RAW {raw_max}u",
        "",
    ]
    for _name, sym, data in entries:
        packed = umpz_pack(data + b"\0")
        lines.extend(render_byte_array(f"{sym}_uz", packed))
        lines.append("")
    lines.append("static const BuiltinHeader builtin_headers[] = {")
    for name, sym, data in entries:
        lines.append(
            f'    {{ "{name}", {sym}_uz, '
            f'(unsigned int)sizeof({sym}_uz) - 1, {len(data)}u }},')
    lines.append("};")
    lines.append("#define BUILTIN_HEADER_COUNT "
                 "((unsigned int)(sizeof(builtin_headers) / "
                 "sizeof(builtin_headers[0])))")
    lines.append(END)
    return "\n".join(lines)


def decode_byte_array_body(body: str) -> bytes:
    vals = re.findall(r"\\x([0-9a-fA-F]{2})", body)
    residue = re.sub(r"\\x[0-9a-fA-F]{2}", "", body)
    residue = re.sub(r'[\s"]+', "", residue)
    if residue:
        raise SystemExit(f"[hdr-compress] unexpected bytes in packed array: "
                         f"{residue[:40]!r}")
    return bytes(int(v, 16) for v in vals)


def locate_block(text: str) -> tuple[int, int, str]:
    a = text.find(BEGIN)
    if a < 0:
        raise SystemExit("[hdr-compress] BEGIN marker missing in builtin_inc.c")
    b = text.find(END, a)
    if b < 0:
        raise SystemExit("[hdr-compress] END marker missing in builtin_inc.c")
    return a, b + len(END), text[a:b + len(END)]


def check_block(entries: list[tuple[str, str, bytes]]) -> int:
    text = BUILTIN.read_text(encoding="utf-8")
    _a, _b, block = locate_block(text)
    if len(entries) != EXPECTED_HEADERS:
        raise SystemExit("[hdr-compress] canonical count mismatch")
    m = re.search(r"#define\s+BUILTIN_HDR_MAX_RAW\s+(\d+)u", block)
    raw_max = max(len(data) + 1 for _n, _s, data in entries)
    if not m or int(m.group(1)) != raw_max:
        raise SystemExit("[hdr-compress] BUILTIN_HDR_MAX_RAW mismatch")
    if "BUILTIN_HEADER_COUNT" not in block:
        raise SystemExit("[hdr-compress] BUILTIN_HEADER_COUNT missing")
    arrays: dict[str, bytes] = {}
    for am in re.finditer(
            r"static const unsigned char (hdr_\w+_uz)\[\] =\n(.*?);\n",
            block, re.S):
        arrays[am.group(1)] = decode_byte_array_body(am.group(2))
    tbl_m = re.search(
        r"static const BuiltinHeader builtin_headers\[\] = \{(.*?)\n\};",
        block, re.S)
    if not tbl_m:
        raise SystemExit("[hdr-compress] generated table missing")
    rows = re.findall(
        r'\{\s*"([^"]+)",\s*(hdr_\w+_uz),\s*'
        r'\(unsigned int\)sizeof\((\w+)\)\s*-\s*1,\s*(\d+)u\s*\}',
        tbl_m.group(1))
    if len(rows) != len(entries):
        raise SystemExit(
            f"[hdr-compress] table has {len(rows)} rows, expected {len(entries)}")
    for (name, sym, data), row in zip(entries, rows):
        rname, rsym, rsym2, rlen = row
        if rname != name or rsym != f"{sym}_uz" or rsym2 != rsym:
            raise SystemExit(f"[hdr-compress] table row mismatch at {name}")
        if int(rlen) != len(data):
            raise SystemExit(f"[hdr-compress] raw_len mismatch at {name}")
        packed = arrays.get(rsym)
        if packed is None:
            raise SystemExit(f"[hdr-compress] packed array missing at {name}")
        if len(packed) < UMPZ_HEADER or packed[:4] != b"UMPZ":
            raise SystemExit(f"[hdr-compress] bad UMPZ magic at {name}")
        orig, comp, want = struct.unpack_from("<III", packed, 4)
        payload = packed[UMPZ_HEADER:]
        if orig != len(data) + 1 or comp != len(payload) or comp == 0:
            raise SystemExit(f"[hdr-compress] bad UMPZ sizes at {name}")
        if zlib.adler32(data + b"\0") & 0xFFFFFFFF != want:
            raise SystemExit(f"[hdr-compress] bad Adler-32 header at {name}")
        dobj = zlib.decompressobj(-15)
        try:
            out = dobj.decompress(payload) + dobj.flush()
        except zlib.error as exc:
            raise SystemExit(
                f"[hdr-compress] inflate failed at {name}: {exc}") from exc
        if not dobj.eof or dobj.unused_data:
            raise SystemExit(f"[hdr-compress] trailing/broken deflate at {name}")
        if out != data + b"\0":
            raise SystemExit(f"[hdr-compress] decompressed content mismatch "
                             f"at {name}")
    return sum(len(arrays[f"{sym}_uz"]) for _n, sym, _d in entries)


def main() -> int:
    check_only = "--check" in sys.argv[1:]
    entries = parse_canonical()
    if check_only:
        packed = check_block(entries)
        print(f"[hdr-compress] check OK: {len(entries)} headers, "
              f"packed {packed:,} bytes (content + metadata match)")
        return 0
    raw = BUILTIN.read_text(encoding="utf-8")
    a, b, _old = locate_block(raw)
    nl = "\r\n" if "\r\n" in raw else "\n"
    block = generate_block(entries).replace("\n", nl)
    new = raw[:a] + block + raw[b:]
    if new != raw:
        BUILTIN.write_text(new, encoding="utf-8", newline="")
    raw_total = sum(len(d) for _n, _s, d in entries)
    packed_total = sum(
        len(umpz_pack(d + b"\0")) for _n, _s, d in entries)
    print(f"[hdr-compress] generated {len(entries)} headers: "
          f"raw {raw_total:,} -> packed {packed_total:,} bytes")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
