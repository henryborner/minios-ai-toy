#!/usr/bin/env python3
"""Keep all duplicated SDK/runtime headers, builtin_inc.c, and FS_LBA in sync.

Run: python tools/check_header_sync.py
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

from minify_builtin_headers import minify_embedded, parse_header_source

ROOT = Path(__file__).resolve().parents[1]
SDK_INC = ROOT / "sdk" / "include"
RT_INC = ROOT / "c" / "minicc" / "rt" / "include"
BUILTIN = ROOT / "c" / "minicc" / "src" / "builtin_inc.c"
HEADER_INC = ROOT / "c" / "minicc" / "src" / "builtin_headers.inc"

# Headers embedded into c/minicc/src/builtin_inc.c up to C comments and
# leading/trailing horizontal whitespace (newlines are preserved so diagnostic
# line numbers match).
VERBATIM_BUILTIN = {
    "ui_card.h": "hdr_ui_card",
    "ui_kit.h": "hdr_ui_kit",
}

# High-level UI headers are resolved from sdk/include at compile time.  Embedding
# them would push CC.BIN over its 512 KiB limit; they remain disk headers.
BUILTIN_OMIT = {
    "ui_app.h",
    "ui_file_dialog.h",
    "ui_layout.h",
    "ui_widgets_extra.h",
}


def norm(p: Path) -> str:
    return p.read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")


def unescape_c_str(s: str) -> str:
    out: list[str] = []
    i = 0
    while i < len(s):
        if s[i] == "\\" and i + 1 < len(s):
            c = s[i + 1]
            out.append({"n": "\n", "t": "\t", "r": "\r", '"': '"', "\\": "\\"}.get(c, c))
            i += 2
        else:
            out.append(s[i])
            i += 1
    return "".join(out)


def check_all_pairs() -> tuple[list[str], list[str]]:
    problems: list[str] = []
    sdk_files = sorted(p.relative_to(SDK_INC).as_posix() for p in SDK_INC.rglob("*.h"))
    rt_files = sorted(p.relative_to(RT_INC).as_posix() for p in RT_INC.rglob("*.h"))

    only_sdk = sorted(set(sdk_files) - set(rt_files))
    only_rt = sorted(set(rt_files) - set(sdk_files))
    if only_sdk:
        problems.append(f"headers only in sdk/include: {', '.join(only_sdk)}")
    if only_rt:
        problems.append(f"headers only in c/minicc/rt/include: {', '.join(only_rt)}")

    common = sorted(set(sdk_files) & set(rt_files))
    for rel in common:
        ta, tb = norm(SDK_INC / rel), norm(RT_INC / rel)
        if ta == tb:
            continue
        la, lb = ta.splitlines(), tb.splitlines()
        first = next((i for i, (x, y) in enumerate(zip(la, lb)) if x != y), min(len(la), len(lb)))
        if first < len(la) and first < len(lb):
            detail = f"{la[first].strip()!r} vs {lb[first].strip()!r}"
        else:
            detail = f"trailing line count mismatch ({len(la)} vs {len(lb)})"
        problems.append(
            f"{rel}: sdk/include ({len(la)} lines) != rt/include ({len(lb)} lines) "
            f"at line {first + 1}: {detail}"
        )
    return problems, common


def check_builtin(all_headers: list[str]) -> list[str]:
    problems: list[str] = []
    if not BUILTIN.exists():
        return [f"missing {BUILTIN}"]
    bi = norm(BUILTIN)
    if not HEADER_INC.exists():
        return [f"missing {HEADER_INC}"]
    header_inc = norm(HEADER_INC)
    entries = parse_header_source(header_inc)
    if not entries:
        return ["builtin_headers.inc has no marked header blocks"]
    reg: dict[str, str] = {}
    by_sym: dict[str, str] = {}
    for name, sym, content in entries:
        if name in reg:
            problems.append(f"builtin_headers.inc duplicate header {name}")
        reg[name] = sym
        by_sym[sym] = content

    # 1. Every header in sdk/include must have a marked embedded block
    missing_hdrs = [h for h in all_headers if h not in reg and h not in BUILTIN_OMIT]
    if missing_hdrs:
        problems.append(
            "builtin_headers.inc missing embedded headers: "
            + ", ".join(missing_hdrs))
    extra_hdrs = sorted(set(reg) - set(all_headers))
    if extra_hdrs:
        problems.append(
            "builtin_headers.inc has unknown headers: " + ", ".join(extra_hdrs))
    if "BEGIN GENERATED EMBEDDED HEADERS" not in bi or \
            "END GENERATED EMBEDDED HEADERS" not in bi:
        problems.append("builtin_inc.c has no generated embedded-header block")

    # 2. Every static inline API in minios.h, ui_card.h, ui_kit.h must be present
    header_text = "\n".join(content for _n, _s, content in entries)
    for hname in ("minios.h", "ui_card.h", "ui_kit.h"):
        src = norm(SDK_INC / hname)
        names = re.findall(r"static\s+inline\s+[A-Za-z_][\w\s\*]*?\b(\w+)\s*\(", src)
        missing = [n for n in dict.fromkeys(names) if n not in header_text]
        if missing:
            problems.append(
                f"{hname} declares inline APIs missing from builtin_inc.c: "
                + ", ".join(sorted(missing)[:12])
                + (" ..." if len(missing) > 12 else "")
            )

    # 3. Embedded UI headers must match sdk/include up to comments/indent.
    for hname, sym in VERBATIM_BUILTIN.items():
        expected = minify_embedded(norm(SDK_INC / hname))
        actual = by_sym.get(sym)
        actual_norm = minify_embedded(actual) if actual is not None else None
        if actual_norm != expected:
            problems.append(
                f"{hname} in builtin_headers.inc ({sym}) drifted from "
                f"sdk/include/{hname} after comment/indent normalization"
            )
    return problems


def check_layout_sync() -> list[str]:
    problems: list[str] = []
    sys.path.insert(0, str(ROOT / "c"))
    try:
        from minios_layout import FS_LBA
    except ImportError as exc:
        return [f"cannot import c/minios_layout.py: {exc}"]

    for rel in ("c/kernel.c", "c/uefi/bootx64.c"):
        text = norm(ROOT / rel)
        m = re.search(r"^\s*#define\s+FS_LBA\s+(\d+)u?\b", text, re.M)
        if not m:
            problems.append(f"{rel}: missing #define FS_LBA")
        elif int(m.group(1)) != FS_LBA:
            problems.append(f"{rel}: FS_LBA={m.group(1)} != c/minios_layout.py FS_LBA={FS_LBA}")
    return problems


def main() -> int:
    pair_problems, common = check_all_pairs()
    problems = pair_problems + check_builtin(common) + check_layout_sync()
    if problems:
        print("header & layout sync check FAILED:")
        for p in problems:
            print("  -", p)
        return 1
    print(
        f"header & layout sync OK ({len(common)}/36 header pairs identical, "
        f"builtin_inc.c verified, FS_LBA in sync)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
