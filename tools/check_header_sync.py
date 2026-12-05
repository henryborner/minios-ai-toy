#!/usr/bin/env python3
"""Keep the duplicated SDK headers in sync.

The SDK ships the same public headers twice - once for applications under
sdk/include/ and once for the MiniCC runtime under c/minicc/rt/include/ - and
a third copy of the MiniOS API lives inside c/minicc/src/builtin_inc.c as C
string literals for programs compiled in-guest.

Nothing enforced that, and the drift showed up for real: errno wiring landed in
one runtime and not the other, and a set of UI helpers reached ui_kit.h before
it reached builtin_inc.c. This script fails when the copies disagree, so a
change that only updates one of them is caught before it ships.

Run: python tools/check_header_sync.py
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

# Headers that exist in both include trees and must stay byte-identical
# (modulo line endings, which differ between checkouts on Windows).
PAIRS = [
    "minios.h",
    "ui_kit.h",
    "ui_card.h",
]

BUILTIN = ROOT / "c" / "minicc" / "src" / "builtin_inc.c"


def norm(p: Path) -> str:
    return p.read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")


def check_pairs() -> list[str]:
    problems: list[str] = []
    for name in PAIRS:
        a = ROOT / "sdk" / "include" / name
        b = ROOT / "c" / "minicc" / "rt" / "include" / name
        if not a.exists() or not b.exists():
            problems.append(f"missing copy of {name}: {a.exists()=} {b.exists()=}")
            continue
        ta, tb = norm(a), norm(b)
        if ta == tb:
            continue
        la, lb = ta.splitlines(), tb.splitlines()
        first = next((i for i, (x, y) in enumerate(zip(la, lb)) if x != y), min(len(la), len(lb)))
        if first < len(la) and first < len(lb):
            detail = f"{la[first].strip()!r} vs {lb[first].strip()!r}"
        else:
            # One copy simply ends earlier: naming a line that only one side
            # has would otherwise index past the shorter list.
            only_a = len(la) - first
            only_b = len(lb) - first
            detail = f"one copy has {only_a} extra trailing line(s), the other {only_b}"
        problems.append(
            f"{name}: sdk/include has {len(la)} lines, rt/include has {len(lb)}; "
            f"first difference at line {first + 1}: {detail}"
        )
    return problems


def check_builtin() -> list[str]:
    """Every inline API in minios.h should also be embedded for in-guest cc."""
    if not BUILTIN.exists():
        return [f"missing {BUILTIN}"]
    src = norm(ROOT / "sdk" / "include" / "minios.h")
    builtin = norm(BUILTIN)
    names = re.findall(r"static\s+inline\s+[A-Za-z_][\w\s\*]*?\b(\w+)\s*\(", src)
    missing = [n for n in dict.fromkeys(names) if n not in builtin]
    if not missing:
        return []
    return [
        "minios.h declares inline functions that builtin_inc.c does not embed: "
        + ", ".join(sorted(missing)[:12])
        + (" ..." if len(missing) > 12 else "")
    ]


def main() -> int:
    problems = check_pairs() + check_builtin()
    if problems:
        print("header sync check FAILED:")
        for p in problems:
            print("  -", p)
        return 1
    print(f"header sync OK ({len(PAIRS)} pairs identical, builtin_inc.c embeds every inline API)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
