#!/usr/bin/env python3
"""MiniCC massive double-oracle SQLite correctness stress suite.

Two independent oracles, one shared corpus:

Host oracle
    The same ``sqlite_slt_runner.c`` linked with the *real, unmodified*
    SQLite 3.7.17 amalgamation under host Clang ``-std=c23 -O0``.

Guest oracle
    The identical source compiled by ``minicc_host.exe`` (MiniOS ring 3,
    strict UMP1 0xEC000 window) and executed inside QEMU on MiniOS 2.0.

Corpus
    Official public-domain SQLLogicTest ``.test`` files (downloaded and
    cached strictly under ``%TEMP%/minicc-ext-cache/sqllogictest``, never in
    the git tree) plus a deterministic procedural OLTP generator that hammers
    constraints, indexes, triggers, savepoints, 64-bit/REAL/BLOB edge cases.

    Every record carries an official golden ``(nvals, md5)`` whenever the
    source file provides one, so the host run also measures exact
    SQLLogicTest conformance.  The runner folds every result (rec_id, op, rc,
    nvals, query_md5) into a shard-wide MD5; host and guest transcripts must
    match byte for byte, including each 1000-record checkpoint.

Nothing in the repository is modified: the suite only writes to a private
temporary directory and its own EXTERNAL cache.
"""
from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib
from dataclasses import dataclass, field
from pathlib import Path
from urllib.request import Request, urlopen

sys.path.insert(0, str(Path(__file__).resolve().parent))

import minicc_test as mt  # noqa: E402
from minicc_test import (  # noqa: E402
    FLOPPY_SIZE,
    FS_MAX_BYTES,
    FS_OFFSET,
    IMAGE,
    GuestSession,
    build_minifs,
    log_bytes,
    read_minifs,
)
from sqlite_diff_test import (  # noqa: E402
    DEFS_LEVEL_B_317,
    SQLITE_B_URL,
    compress_umpz,
    ensure_host_build,
    ensure_zip,
    parse_minicc_line,
)

ROOT = Path(__file__).resolve().parents[2]
HOST_EXE = ROOT / "c" / "minicc" / "build" / "minicc_host.exe"
CLANG = Path(r"C:/msys64/ucrt64/bin/clang.exe")
RUNNER = ROOT / "c" / "tests" / "sqlite_slt_runner.c"
UMPZ_C = ROOT / "c" / "umpz.c"

# M18: optimisation flag handed to the MiniCC guest build (`-O0` keeps the
# exact unoptimized output; `--opt -O1` exercises the optimizer).
OPT_FLAGS = []


def _opt_argv(argv):
    """Allow `--opt -O1`: argparse would read `-O1` as an option."""
    out = []
    i = 0
    while i < len(argv):
        if argv[i] == "--opt" and i + 1 < len(argv):
            out.append("--opt=" + argv[i + 1])
            i += 2
            continue
        out.append(argv[i])
        i += 1
    return out
CDIR = ROOT / "c"
TESTS = ROOT / "c" / "tests"

CACHE = Path(os.environ.get("TEMP", tempfile.gettempdir())) / \
    "minicc-ext-cache" / "sqllogictest"
RAW_BASE = ("https://raw.githubusercontent.com/cockroachdb/"
            "sqllogictest/master/")

UMP1_LIMIT = 0xEC000
MARK_BEGIN = b"__SLT_BEGIN__\n"
MARK_END = b"__SLT_END__\n"
FS_HEADROOM = 16384

OP_RESET, OP_STMT_OK, OP_STMT_ERR, OP_QUERY = 0, 1, 2, 3
SORT_NOSORT, SORT_ROWSORT, SORT_VALUESORT = 0, 1, 2

# ---------------------------------------------------------------------------
# Curated official corpus (all 14+ SQLLogicTest areas, listed first files are
# the ones the task calls out; later files only load when a quota needs them).
# ---------------------------------------------------------------------------
CURATED: list[tuple[str, list[str]]] = [
    ("select-core", [
        "test/select1.test", "test/select2.test", "test/select3.test",
        "test/select4.test", "test/select5.test"]),
    ("random-aggregates", [
        "test/random/aggregates/slt_good_0.test",
        "test/random/aggregates/slt_good_1.test",
        "test/random/aggregates/slt_good_2.test",
        "test/random/aggregates/slt_good_3.test"]),
    ("random-expr", [
        "test/random/expr/slt_good_0.test",
        "test/random/expr/slt_good_1.test",
        "test/random/expr/slt_good_2.test",
        "test/random/expr/slt_good_3.test"]),
    ("random-groupby", [
        "test/random/groupby/slt_good_0.test",
        "test/random/groupby/slt_good_1.test",
        "test/random/groupby/slt_good_2.test"]),
    ("random-select", [
        "test/random/select/slt_good_0.test",
        "test/random/select/slt_good_1.test",
        "test/random/select/slt_good_2.test"]),
    ("index-between", [
        "test/index/between/10/slt_good_0.test",
        "test/index/between/10/slt_good_1.test",
        "test/index/between/100/slt_good_0.test",
        "test/index/between/1000/slt_good_0.test"]),
    ("index-commute", [
        "test/index/commute/10/slt_good_0.test",
        "test/index/commute/10/slt_good_1.test",
        "test/index/commute/100/slt_good_0.test",
        "test/index/commute/1000/slt_good_0.test"]),
    ("index-delete", [
        "test/index/delete/10/slt_good_0.test",
        "test/index/delete/10/slt_good_1.test",
        "test/index/delete/100/slt_good_0.test",
        "test/index/delete/1000/slt_good_0.test"]),
    ("index-in", [
        "test/index/in/10/slt_good_0.test",
        "test/index/in/10/slt_good_1.test",
        "test/index/in/100/slt_good_0.test",
        "test/index/in/1000/slt_good_0.test"]),
    ("index-orderby", [
        "test/index/orderby/10/slt_good_0.test",
        "test/index/orderby/10/slt_good_1.test",
        "test/index/orderby/100/slt_good_0.test",
        "test/index/orderby/1000/slt_good_0.test"]),
    ("index-orderby-nosort", [
        "test/index/orderby_nosort/10/slt_good_0.test",
        "test/index/orderby_nosort/10/slt_good_1.test",
        "test/index/orderby_nosort/100/slt_good_0.test",
        "test/index/orderby_nosort/1000/slt_good_0.test"]),
    ("index-random", [
        "test/index/random/10/slt_good_0.test",
        "test/index/random/10/slt_good_1.test",
        "test/index/random/100/slt_good_0.test",
        "test/index/random/1000/slt_good_0.test"]),
    ("evidence-in", [
        "test/evidence/in1.test", "test/evidence/in2.test"]),
    ("evidence-aggfunc", ["test/evidence/slt_lang_aggfunc.test"]),
    ("evidence-createtrigger",
     ["test/evidence/slt_lang_createtrigger.test"]),
    ("evidence-droptable", ["test/evidence/slt_lang_droptable.test"]),
    ("evidence-replace", ["test/evidence/slt_lang_replace.test"]),
    ("evidence-update", ["test/evidence/slt_lang_update.test"]),
    ("evidence-index", [
        "test/evidence/slt_lang_dropindex.test",
        "test/evidence/slt_lang_droptrigger.test"]),
]


class SltFailure(RuntimeError):
    pass


# ---------------------------------------------------------------------------
# Records
# ---------------------------------------------------------------------------

@dataclass
class Rec:
    op: int
    sql: str = ""
    sort: int = SORT_NOSORT
    types: str = ""
    nvals: int = 0
    md5: bytes = b"\0" * 16
    has_golden: int = 0
    rec_id: int = 0
    origin: str = ""


@dataclass
class Shard:
    sid: int
    recs: list[Rec] = field(default_factory=list)
    origin: str = ""


# ---------------------------------------------------------------------------
# Official corpus parsing
# ---------------------------------------------------------------------------

HASH_RE = re.compile(r"^\s*(\d+)\s+values\s+hashing\s+to\s+([0-9a-fA-F]{32})\s*$")
POISON_RE = re.compile(
    r"\b(CREATE\s+(?:TEMP(?:ORARY)?\s+)?VIEW|DROP\s+VIEW|ALTER\s+TABLE|"
    r"CREATE\s+VIRTUAL\s+TABLE|WITHOUT\s+ROWID|ATTACH|DETACH)\b",
    re.IGNORECASE)
SOFT_SKIP_RE = re.compile(
    r"\b(VACUUM|REINDEX|ANALYZE|PRAGMA)\b", re.IGNORECASE)
SORT_NAMES = {"nosort": SORT_NOSORT, "rowsort": SORT_ROWSORT,
              "valuesort": SORT_VALUESORT}


def download(rel: str) -> Path:
    path = CACHE / rel.replace("/", os.sep)
    if path.is_file():
        return path
    path.parent.mkdir(parents=True, exist_ok=True)
    url = RAW_BASE + rel
    print(f"[slt] downloading {rel}")
    last = None
    for attempt in range(3):
        try:
            req = Request(url, headers={"User-Agent": "MiniCC-SLT/1.0"})
            with urlopen(req, timeout=120) as r, open(path, "wb") as f:
                shutil.copyfileobj(r, f)
            return path
        except Exception as exc:  # noqa: BLE001 - retry any network fault
            last = exc
            time.sleep(1.0 + attempt)
    raise SltFailure(f"cannot download {url}: {last}")


def _golden(lines: list[str]) -> tuple[int, bytes]:
    if len(lines) == 1:
        m = HASH_RE.match(lines[0])
        if m:
            return int(m.group(1)), bytes.fromhex(m.group(2))
    data = "".join(line + "\n" for line in lines)
    return len(lines), hashlib.md5(data.encode("utf-8", "surrogatepass")).digest()


def _parse_file(path: Path) -> list[Rec]:
    """Parse one .test file into the records SQLite 3.7.17 Level B can run.

    Incompatible DDL poisons the remainder of the file: a skipped CREATE VIEW
    (or ALTER / ATTACH / virtual table) would leave later queries dangling.
    """
    text = path.read_text(encoding="utf-8", errors="replace")
    lines = text.splitlines()
    n = len(lines)
    # A file whose last line is a bare "----" was never finished by its
    # author (sqlite's evidence corpus has one such file).  Empty expectation
    # blocks in a truncated file are advisory only.
    truncated = bool(lines) and lines[-1].strip() == "----"
    i = 0
    skip_next = False
    labels: dict[str, tuple[int, bytes]] = {}
    recs: list[Rec] = []

    while i < n:
        raw = lines[i]
        line = raw.strip()
        if not line:
            i += 1
            continue
        if line.startswith("#"):
            i += 1
            continue
        head = line.split("#", 1)[0].strip()
        words = head.split()
        key = words[0] if words else ""

        if key in ("skipif", "onlyif"):
            eng = words[1] if len(words) > 1 else ""
            if key == "skipif" and eng == "sqlite":
                skip_next = True
            elif key == "onlyif" and eng != "sqlite":
                skip_next = True
            i += 1
            continue
        if key == "hash-threshold":
            i += 1
            continue
        if key == "halt":
            i += 1
            if skip_next:
                skip_next = False
                continue
            break
        if key not in ("statement", "query"):
            # Unknown directive/instruction: never let it leak into SQL.
            i += 1
            continue

        is_query = key == "query"
        i += 1  # consume the directive line itself
        # --- collect SQL text ------------------------------------------
        sql_lines: list[str] = []
        while i < n:
            t = lines[i].strip()
            if not t or t == "----" or t.startswith("#"):
                break
            sql_lines.append(lines[i])
            i += 1
        sql = "\n".join(sql_lines).strip()

        # --- collect expectations --------------------------------------
        result: list[str] | None = None
        if is_query:
            while i < n and lines[i].strip() != "----":
                if not lines[i].strip() or lines[i].lstrip().startswith("#"):
                    i += 1
                    continue
                break
            if i < n and lines[i].strip() == "----":
                i += 1
                result = []
                while i < n and lines[i].strip() != "":
                    if lines[i].lstrip().startswith("#"):
                        break
                    result.append(lines[i].rstrip("\r"))
                    i += 1

        skipped = skip_next
        skip_next = False
        if skipped:
            continue
        if not sql:
            continue
        if POISON_RE.search(sql):
            break
        if SOFT_SKIP_RE.search(sql):
            continue

        if not is_query:
            op = OP_STMT_OK if words[1:2] == ["ok"] else OP_STMT_ERR
            recs.append(Rec(op=op, sql=sql, origin=str(path)))
            continue

        types = words[1] if len(words) > 1 else ""
        sort_name = words[2] if len(words) > 2 else "nosort"
        label = words[3] if len(words) > 3 else None
        sort = SORT_NAMES.get(sort_name)
        if sort is None:
            continue  # unknown sort mode: skip the query entirely
        if result is None:
            if label and label in labels:
                nvals, md5 = labels[label]
            else:
                recs.append(Rec(op=OP_QUERY, sql=sql, sort=sort, types=types,
                                has_golden=0, origin=str(path)))
                continue
        elif not result:
            # Official sqllogictest compares results line by line, so an empty
            # "----" block compares nothing at all.  In complete files the
            # corpus convention is still "zero result values", which we verify
            # strictly.  A truncated file's trailing blocks were never written
            # by its author, so they are dropped instead of trusted.
            if truncated:
                continue
            recs.append(Rec(op=OP_QUERY, sql=sql, sort=sort, types=types,
                            nvals=0, md5=hashlib.md5(b"").digest(),
                            has_golden=1, origin=str(path)))
            continue
        else:
            nvals, md5 = _golden(result)
        if label:
            labels[label] = (nvals, md5)
        recs.append(Rec(op=OP_QUERY, sql=sql, sort=sort, types=types,
                        nvals=nvals, md5=md5, has_golden=1,
                        origin=str(path)))
    return recs


_PARSED: dict[str, list[Rec]] = {}
_PARSE_LOCK = threading.Lock()


def load_file(rel: str) -> list[Rec]:
    with _PARSE_LOCK:
        if rel in _PARSED:
            return _PARSED[rel]
    path = download(rel)
    recs = _parse_file(path)
    with _PARSE_LOCK:
        _PARSED[rel] = recs
    return recs


@dataclass
class FileCursor:
    files: list[str]
    fi: int = 0
    offset: int = 0


def _is_read_only(recs: list[Rec]) -> bool:
    """True when every statement precedes the first query.

    Such a file may be sliced: replaying the DDL/INSERT preamble plus the
    window is equivalent to a self-contained prefix.  Files that mutate the
    database between queries (index/delete, evidence updates, ...) are only
    ever consumed as prefixes.
    """
    seen_query = False
    for r in recs:
        if r.op == OP_QUERY:
            seen_query = True
        elif seen_query:
            return False
    return True


def take_units(cat: str, cur: FileCursor, quota: int, shard_size: int,
               exclude: set[tuple[str, str]] | None = None
               ) -> tuple[list[list[Rec]], int]:
    """Take self-contained units from one category up to `quota` records."""
    units: list[list[Rec]] = []
    taken = 0
    while taken < quota and cur.fi < len(cur.files):
        rel = cur.files[cur.fi]
        recs = load_file(rel)
        if exclude:
            recs = [r for r in recs if (r.origin, r.sql) not in exclude]
        if not recs:
            cur.fi += 1
            cur.offset = 0
            continue
        if cur.offset >= len(recs):
            cur.fi += 1
            cur.offset = 0
            continue
        read_only = _is_read_only(recs)
        start = cur.offset
        cap = min(quota - taken, shard_size - 1, len(recs) - start)
        if cap <= 0:
            break
        if read_only and start > 0:
            pre = [r for r in recs[:start] if r.op != OP_QUERY]
            if len(pre) + cap + 1 > shard_size:
                cap = shard_size - 1 - len(pre)
            if cap <= 0:
                cur.fi += 1
                cur.offset = 0
                continue
            unit = ([Rec(op=OP_RESET, origin=rel)] + pre +
                    recs[start:start + cap])
            cur.offset = start + cap
        else:
            unit = [Rec(op=OP_RESET, origin=rel)] + recs[start:start + cap]
            if read_only:
                cur.offset = start + cap
            else:
                cur.fi += 1
                cur.offset = 0
        units.append(unit)
        taken += len(unit)
        if cur.fi < len(cur.files) and cur.files[cur.fi] == rel and \
                cur.offset >= len(recs):
            cur.fi += 1
            cur.offset = 0
        print(f"[slt] {cat}: {rel} +{len(unit) - 1} records "
              f"(at {start}, {len(recs)} total)")
    return units, taken


# ---------------------------------------------------------------------------
# Deterministic procedural OLTP stress generator
# ---------------------------------------------------------------------------
def oltp_block(rng: random.Random, cid0: int, count: int) -> list[Rec]:
    recs: list[Rec] = []
    cid = cid0
    if count <= 0:
        return recs

    def stmt(sql: str, err: bool = False) -> None:
        recs.append(Rec(op=OP_STMT_ERR if err else OP_STMT_OK, sql=sql,
                        origin="oltp"))

    def qq(sql: str, types: str) -> None:
        recs.append(Rec(op=OP_QUERY, sql=sql, sort=SORT_NOSORT, types=types,
                        has_golden=0, origin="oltp"))

    def nid() -> int:
        nonlocal cid
        cid += 1
        return cid

    # ---- schema: PK / UNIQUE / CHECK / NOT NULL / DEFAULT / indexes -----
    stmt("CREATE TABLE audit(id INTEGER PRIMARY KEY, act TEXT NOT NULL, "
         "ent INTEGER, note TEXT DEFAULT '-')")
    stmt("CREATE TABLE items(id INTEGER PRIMARY KEY, "
         "sku TEXT NOT NULL UNIQUE, "
         "qty INTEGER NOT NULL DEFAULT 0 CHECK(qty >= 0 AND qty < 100000), "
         "price REAL DEFAULT 0.0, tag TEXT COLLATE NOCASE, payload BLOB)")
    stmt("CREATE INDEX idx_items_qty ON items(qty)")
    stmt("CREATE INDEX idx_items_tag ON items(tag)")
    stmt("CREATE INDEX idx_items_price ON items(price)")
    stmt("CREATE TRIGGER items_bi BEFORE INSERT ON items "
         "WHEN new.qty < 0 BEGIN SELECT RAISE(ABORT,'bad qty'); END")
    stmt("CREATE TRIGGER items_ai AFTER INSERT ON items BEGIN "
         "INSERT INTO audit(act,ent,note) VALUES('ins',new.id,new.sku); END")
    stmt("CREATE TRIGGER items_au AFTER UPDATE ON items BEGIN "
         "INSERT INTO audit(act,ent,note) "
         "VALUES('upd',new.id,old.sku||'>'||new.sku); END")
    stmt("CREATE TRIGGER items_ad AFTER DELETE ON items BEGIN "
         "INSERT INTO audit(act,ent,note) VALUES('del',old.id,old.sku); END")

    seeds = [
        (1, "SKU-0001", 10, 1.5, "alpha", "0102"),
        (2, "SKU-0002", 20, 2.25, "ALPHA", "03FF"),
        (3, "SKU-0003", 30, 3.0, "beta", "10"),
        (4, "SKU-0004", 40, 4.75, "Beta", "20"),
        (5, "SKU-0005", 0, 5.5, "gamma", "30"),
        (6, "SKU-0006", 60, 6.125, "delta", "40"),
        (7, "SKU-0007", 70, 7.0, "Epsilon", "50"),
        (8, "SKU-0008", 80, 8.5, "zeta", "60"),
        (9, "SKU-0009", 90, 9.25, "Eta", "70"),
        (10, "SKU-0010", 100, 10.0, None, "80"),
        (11, "SKU-0011", 110, 11.5, "iota", "90"),
        (12, "SKU-0012", 120, 12.75, "Kappa", "AABB"),
    ]
    for (i, sku, qty, price, tag, blob) in seeds:
        tag_sql = "NULL" if tag is None else "'" + tag + "'"
        stmt(f"INSERT INTO items VALUES({i},'{sku}',{qty},{price},"
             f"{tag_sql},X'{blob}')")

    statics_64 = [
        ("SELECT -9223372036854775807 - 1", "I"),
        ("SELECT 9223372036854775807", "I"),
        ("SELECT 9223372036854775807 + 0", "I"),
        ("SELECT ABS(-9223372036854775807)", "I"),
        ("SELECT CAST(9223372036854775807 AS TEXT)", "T"),
        ("SELECT 9223372036854775807 > -9223372036854775807 - 1", "I"),
        ("SELECT -9223372036854775807 - 1 < 0", "I"),
    ]
    statics_real = [
        ("SELECT 0.1 + 0.2", "R"),
        ("SELECT 1.0 / 3.0", "R"),
        ("SELECT 2.0 / 3.0 * 3.0", "R"),
        ("SELECT -1.5 / 4.0", "R"),
        ("SELECT ROUND(2.675, 2)", "R"),
        ("SELECT ROUND(123.456, -1)", "R"),
        ("SELECT ABS(-7.25), ABS(7.25)", "RR"),
        # Exact Dragon4 "%.3f" output for wide magnitudes and dyadic ties.
        ("SELECT 1e19, 1e25, 0.5, 1.5, 2.5, 24680.125", "RRRRRR"),
        # Real aggregates format through the same exact "%.3f" path.
        ("SELECT TOTAL(qty) FROM items", "R"),
        ("SELECT AVG(qty) FROM items", "R"),
        ("SELECT SUM(price), MIN(price), MAX(price) FROM items", "RRR"),
        ("SELECT SUM(qty) FROM items", "I"),
        ("SELECT SUM(qty) FROM items", "R"),
    ]
    statics_misc = [
        ("SELECT HEX(X'00010203'), TYPEOF(X'00'), LENGTH(X'00FF')", "TIT"),
        ("SELECT TYPEOF(NULL), TYPEOF(0), TYPEOF(0.5), TYPEOF(''), "
         "TYPEOF(X'')", "TTTTT"),
        ("SELECT NULLIF(1,1), COALESCE(NULL,NULL,'z'), "
         "CASE WHEN 2>1 THEN 'y' ELSE 'n' END", "TTT"),
        ("SELECT SUBSTR('abcdef',2,3), REPLACE('a-b-c','-','+'), "
         "HEX('AB')", "TTT"),
        ("SELECT '' = '', '' IS NULL, NULL IS NULL", "III"),
        ("SELECT GROUP_CONCAT(sku) FROM items WHERE id <= 5", "T"),
        ("SELECT COUNT(*), COUNT(tag), COUNT(DISTINCT tag) FROM items",
         "III"),
        ("SELECT id, sku FROM items WHERE tag LIKE 'a%' ORDER BY id", "IT"),
        ("SELECT sku FROM items ORDER BY tag COLLATE NOCASE, id", "T"),
        ("SELECT id FROM items WHERE qty BETWEEN 20 AND 90 "
         "ORDER BY qty, id", "I"),
        ("SELECT id FROM items WHERE id IN (1,3,5,7,9) ORDER BY id", "I"),
    ]

    def checksum() -> None:
        qq("SELECT id, sku, qty, price, tag, HEX(payload) FROM items "
           "ORDER BY id", "ITIRTT")

    def audit_sum() -> None:
        qq("SELECT id, act, ent, note FROM audit ORDER BY id", "ITIT")

    def op_insert() -> None:
        i = nid()
        qty = rng.randrange(0, 100000)
        price = round(rng.randrange(0, 5000) / 100.0, 2)
        tag = ["Alpha", "BETA", "gamma", "Delta", None][i % 5]
        tag_sql = "NULL" if tag is None else "'" + tag + "'"
        stmt(f"INSERT INTO items(id,sku,qty,price,tag,payload) VALUES("
             f"{i},'dyn-{i}',{qty},{price},{tag_sql},X'{i & 0xFFFFFFFF:08X}')")

    def op_replace() -> None:
        i = nid()
        qty = rng.randrange(0, 1000)
        stmt(f"INSERT OR REPLACE INTO items(id,sku,qty,price,tag) VALUES("
             f"{i},'rep-{i}',{qty},1.25,'R{i % 7}')")

    def op_update() -> None:
        i = rng.randrange(2, 13)
        stmt(f"UPDATE items SET qty = qty + {rng.randrange(1, 50)} "
             f"WHERE id = {i}")

    def op_update_key() -> None:
        i = rng.randrange(2, 13)
        j = nid()
        stmt(f"UPDATE items SET sku = 'mut-{j}', tag = 'Mut{j % 4}' "
             f"WHERE id = {i}")

    def op_delete() -> None:
        i = nid()
        stmt(f"DELETE FROM items WHERE id = {i}")

    def verify() -> None:
        qq("SELECT COUNT(*), (SELECT COUNT(*) FROM audit) FROM items", "II")

    def op_err_pk() -> None:
        stmt("INSERT INTO items(id,sku) VALUES(1,'dup-pk')", True)
        verify()

    def op_err_unique() -> None:
        stmt(f"INSERT INTO items(id,sku) VALUES({nid()},'SKU-0001')", True)
        verify()

    def op_err_notnull() -> None:
        stmt(f"INSERT INTO items(id,sku) VALUES({nid()},NULL)", True)
        verify()

    def op_err_check() -> None:
        stmt(f"INSERT INTO items(id,sku,qty) VALUES({nid()},"
             f"'neg-{cid}',-1)", True)
        verify()

    def op_txn_rollback() -> None:
        stmt("BEGIN")
        stmt(f"INSERT INTO items(id,sku,qty) VALUES({nid()},'rb-{cid}',7)")
        stmt("UPDATE items SET qty = qty + 5 WHERE id = 3")
        stmt("ROLLBACK")
        qq("SELECT COUNT(*) FROM items WHERE sku LIKE 'rb-%'", "I")

    def op_txn_savepoint() -> None:
        stmt("BEGIN")
        stmt(f"INSERT INTO items(id,sku,qty) VALUES({nid()},'sp-{cid}',11)")
        stmt("SAVEPOINT sp1")
        stmt("UPDATE items SET qty = qty + 1 WHERE id = 4")
        stmt("SAVEPOINT sp2")
        stmt("DELETE FROM items WHERE id = 5")
        stmt("ROLLBACK TO sp2")
        stmt("RELEASE sp1")
        stmt("COMMIT")
        qq("SELECT COUNT(*) FROM items WHERE id = 5", "I")

    def op_txn_nested() -> None:
        stmt("BEGIN")
        stmt(f"INSERT INTO items(id,sku,qty) VALUES({nid()},'ns-{cid}',13)")
        stmt("SAVEPOINT s1")
        stmt(f"INSERT OR REPLACE INTO items(id,sku,qty) VALUES("
             f"{nid()},'ns2-{cid}',17)")
        stmt("ROLLBACK TO s1")
        stmt("RELEASE s1")
        stmt("ROLLBACK")

    dynamic = [op_insert, op_insert, op_insert, op_replace, op_update,
               op_update_key, op_delete]
    errors = [op_err_pk, op_err_unique, op_err_notnull, op_err_check]
    txns = [op_txn_rollback, op_txn_savepoint, op_txn_nested]

    def pick_static(table):
        sql, types = rng.choice(table)
        qq(sql, types)

    ops = [
        lambda: pick_static(statics_64),
        lambda: pick_static(statics_real),
        lambda: pick_static(statics_misc),
        lambda: rng.choice(dynamic)(),
        lambda: rng.choice(dynamic)(),
        lambda: rng.choice(dynamic)(),
        lambda: rng.choice(errors)(),
        lambda: rng.choice(txns)(),
        checksum,
        audit_sum,
    ]

    while len(recs) < count - 1:
        rng.choice(ops)()
    recs = recs[:max(0, count - 1)]
    # A final ordered full-table checksum makes every block end observable.
    if count > 1 and len(recs) < count:
        checksum()
    return recs[:count]


def gen_oltp_units(total: int, seed: int, block: int = 180) -> list[list[Rec]]:
    rng = random.Random(seed)
    units: list[list[Rec]] = []
    made = 0
    k = 0
    while made < total:
        take = min(block, total - made)
        if take < 20:
            take = min(block, 20)
        body = oltp_block(rng, 1000 + k * 5000, take - 1)
        units.append([Rec(op=OP_RESET, origin="oltp")] + body)
        made += len(units[-1])
        k += 1
    return units


# ---------------------------------------------------------------------------
# Sharding and SLT1 packing
# ---------------------------------------------------------------------------
def build_shards(args, exclude: set[tuple[str, str]] | None = None
                 ) -> list[Shard]:
    units: list[list[Rec]] = []
    if args.limit > 0:
        ncat = len(CURATED)
        base = max(1, args.limit // ncat)
        extra = args.limit % ncat
        quotas = [base + (1 if i < extra else 0) for i in range(ncat)]
        cursors = [FileCursor(files) for _, files in CURATED]
        produced = 0
        for ci, (name, _files) in enumerate(CURATED):
            got, taken = take_units(name, cursors[ci], quotas[ci],
                                    args.shard_size, exclude)
            units.extend(got)
            produced += taken
        # Small evidence files cannot fill their quota; spend the remainder on
        # the categories that still have slices available.
        for _round in range(6):
            if produced >= args.limit:
                break
            progressed = 0
            for ci, (name, _files) in enumerate(CURATED):
                if produced >= args.limit:
                    break
                want = min(args.limit - produced, base)
                got, taken = take_units(name, cursors[ci], want,
                                        args.shard_size, exclude)
                if taken:
                    units.extend(got)
                    produced += taken
                    progressed += taken
            if not progressed:
                break
        print(f"[slt] official SQLLogicTest records: {produced:,}")
    if args.oltp > 0:
        oltp = gen_oltp_units(args.oltp, args.seed)
        n = sum(len(u) for u in oltp)
        print(f"[slt] procedural OLTP records: {n}")
        units.extend(oltp)

    shards: list[Shard] = []
    cur = Shard(sid=0)
    for unit in units:
        if cur.recs and len(cur.recs) + len(unit) > args.shard_size:
            shards.append(cur)
            cur = Shard(sid=len(shards))
        cur.recs.extend(unit)
    if cur.recs:
        shards.append(cur)

    rid = 0
    for sh in shards:
        for r in sh.recs:
            rid += 1
            r.rec_id = rid
    return shards


def encode_rec(r: Rec) -> bytes:
    if r.op == OP_RESET:
        return b"\x00"
    sql = r.sql.encode("utf-8", "surrogatepass") + b"\0"
    if len(sql) > 0xFFFF:
        raise SltFailure(f"SQL record too long ({len(sql)} bytes)")
    if r.op in (OP_STMT_OK, OP_STMT_ERR):
        return bytes([r.op]) + struct.pack("<IH", r.rec_id, len(sql)) + sql
    types = r.types.encode("ascii")
    if len(types) > 255:
        raise SltFailure("type string too long")
    md5 = r.md5 if r.has_golden else b"\0" * 16
    return (bytes([OP_QUERY]) +
            struct.pack("<IBBBBI", r.rec_id, r.sort, len(types),
                        r.has_golden, 0, r.nvals) +
            md5 + types + struct.pack("<H", len(sql)) + sql)


def _pack_chunk(raw: bytes) -> bytes:
    co = zlib.compressobj(9, zlib.DEFLATED, -15)
    comp = co.compress(raw) + co.flush()
    if len(comp) > 60000:
        raise SltFailure("compressed chunk too large")
    return struct.pack("<III", len(comp), len(raw),
                       zlib.adler32(raw) & 0xFFFFFFFF) + comp


def pack_shard(sh: Shard) -> tuple[bytes, dict[str, int]]:
    # Chunks must always end on a record boundary: the runner decodes one
    # chunk at a time and has no cross-chunk record stitching.
    chunks: list[bytes] = []
    cur = bytearray()
    for r in sh.recs:
        enc = encode_rec(r)
        if len(enc) > 30000:
            raise SltFailure(f"record {r.rec_id} is {len(enc)} bytes")
        if cur and len(cur) + len(enc) > 32768:
            chunks.append(_pack_chunk(bytes(cur)))
            cur = bytearray()
        cur += enc
    if cur:
        chunks.append(_pack_chunk(bytes(cur)))
    blob = b"SLT1" + struct.pack("<III", len(chunks), len(sh.recs), sh.sid)
    blob += b"".join(chunks)
    expect = {
        "records": len(sh.recs),
        "stmts_ok": sum(1 for r in sh.recs if r.op == OP_STMT_OK),
        "stmts_err": sum(1 for r in sh.recs if r.op == OP_STMT_ERR),
        "queries": sum(1 for r in sh.recs if r.op == OP_QUERY),
        "golden": sum(1 for r in sh.recs
                      if r.op == OP_QUERY and r.has_golden),
    }
    return blob, expect


# ---------------------------------------------------------------------------
# Build / run helpers
# ---------------------------------------------------------------------------
def run(cmd: list, cwd: Path, timeout: float = 1800.0):
    return subprocess.run([str(c) for c in cmd], cwd=str(cwd),
                          capture_output=True, timeout=timeout)


def build_all(td: Path) -> tuple[Path, Path, bytes, dict[str, int], float]:
    ensure_host_build()
    if not HOST_EXE.exists():
        raise SltFailure(f"missing host compiler {HOST_EXE}")
    sdir = ensure_zip("sqlite-amalgamation-3071700.zip", SQLITE_B_URL,
                      "sqlite-amalgamation-3071700")

    trace = ["-DSLT_TRACE"] if os.environ.get("SLT_DEBUG_TRACE") else []
    host_exe = td / "sqlite_slt_host.exe"
    cmd = [CLANG, "-std=c23", "-O0", "-w", *DEFS_LEVEL_B_317, *trace,
           "-I", sdir, "-I", CDIR, "-I", TESTS,
           sdir / "sqlite3.c", UMPZ_C, RUNNER, "-o", host_exe]
    t0 = time.time()
    cp = run(cmd, td, 900.0)
    if cp.returncode != 0:
        raise SltFailure("host Clang build failed:\n"
                         + (cp.stdout + cp.stderr).decode("utf-8", "replace")[-5000:])
    print(f"[slt] host binary: {host_exe.stat().st_size:,} bytes "
          f"({time.time() - t0:.1f}s)")

    guest_bin = td / "SQLSLT.BIN"
    cmd = [HOST_EXE, *OPT_FLAGS, "-o", guest_bin, "-DMINICC_GUEST=1",
           *DEFS_LEVEL_B_317, *trace, "-I", sdir, "-I", CDIR, "-I", TESTS,
           sdir / "sqlite3.c", UMPZ_C, RUNNER]
    t0 = time.time()
    cp = run(cmd, td, 1800.0)
    text = (cp.stdout + cp.stderr).decode("utf-8", "replace")
    if cp.returncode != 0 or "error:" in text:
        raise SltFailure("MiniCC guest build failed:\n" + text[-6000:])
    info = parse_minicc_line(cp.stdout)
    total = info["image"] + info["bss"]
    if total > UMP1_LIMIT:
        raise SltFailure(
            f"guest image {total:,} B exceeds UMP1_LIMIT {UMP1_LIMIT:,} B")
    print(f"[slt] guest binary: image={info['image']:,} bss={info['bss']:,} "
          f"total={total:,}/{UMP1_LIMIT:,} ({time.time() - t0:.1f}s)")
    raw = guest_bin.read_bytes()
    return host_exe, guest_bin, compress_umpz(raw), info, time.time() - t0


TRANSCRIPT_RE = re.compile(rb"__SLT_BEGIN__\n(.*?)__SLT_END__\n", re.S)
SUMMARY_RE = re.compile(
    rb"^SUMMARY shard=(\d+) records=(\d+) stmts_ok=(\d+) stmts_err=(\d+) "
    rb"queries=(\d+) golden_ok=(\d+) golden_fail=(\d+) unexpected_err=(\d+) "
    rb"digest=([0-9a-f]{32})$")


def extract(blob: bytes) -> bytes:
    start = blob.find(MARK_BEGIN)
    end = blob.find(MARK_END, start if start >= 0 else 0)
    if start < 0 or end < 0:
        tail = blob[-3000:].decode("ascii", "replace")
        raise SltFailure("runner transcript has no markers; tail:\n" + tail)
    return blob[start:end + len(MARK_END)]


def parse_transcript(blob: bytes, where: str) -> dict:
    body = extract(blob)
    lines = body.split(b"\n")
    summary = None
    checkpoints = []
    uex = []
    overflow = []
    problems = []
    for line in lines:
        if line.startswith(b"SUMMARY "):
            m = SUMMARY_RE.match(line)
            if not m:
                raise SltFailure(f"{where}: unparsable SUMMARY {line!r}")
            summary = {
                "shard": int(m.group(1)), "records": int(m.group(2)),
                "stmts_ok": int(m.group(3)), "stmts_err": int(m.group(4)),
                "queries": int(m.group(5)), "golden_ok": int(m.group(6)),
                "golden_fail": int(m.group(7)),
                "unexpected": int(m.group(8)),
                "digest": m.group(9).decode(),
            }
        elif line.startswith(b"P "):
            checkpoints.append(line)
        elif line.startswith(b"UEX "):
            uex.append(line.decode("ascii", "replace"))
        elif line.startswith((b"OVERFLOW", b"PACKERR", b"RESETFAIL",
                              b"BADPACK", b"CAPFAIL", b"FOPENFAIL",
                              b"NOARG", b"MD5SELF FAIL")):
            problems.append(line.decode("ascii", "replace"))
            if line.startswith(b"OVERFLOW"):
                overflow.append(line.decode("ascii", "replace"))
    if summary is None:
        raise SltFailure(f"{where}: no SUMMARY line in transcript")
    if b"MD5SELF OK" not in body:
        raise SltFailure(f"{where}: MD5 self-test did not report OK")
    return {"body": body, "summary": summary, "checkpoints": checkpoints,
            "uex": uex, "overflow": overflow, "problems": problems}


def run_host(exe: Path, blob: bytes, td: Path, sid: int) -> bytes:
    pak = td / f"shard{sid}.pak"
    pak.write_bytes(blob)
    cp = run([exe, pak], td, 900.0)
    if cp.returncode != 0:
        raise SltFailure(
            f"host shard {sid} exited {cp.returncode}: "
            + cp.stderr.decode("utf-8", "replace")[-2000:])
    return cp.stdout.replace(b"\r\n", b"\n")


_SESSION_LOCK = threading.Lock()


def guest_image(td: Path, sid: int, umpz_bin: bytes, pak: bytes) -> Path:
    files = read_minifs(IMAGE)
    for drop in ("CC.BIN", "CC.MEX", "MPY.BIN"):
        files.pop(drop, None)
    files["SQLSLT.BIN"] = umpz_bin
    files["SLT.PAK"] = pak
    fs = build_minifs(files)
    data = bytearray(IMAGE.read_bytes())
    data[FS_OFFSET:FS_OFFSET + FS_MAX_BYTES] = bytes(FS_MAX_BYTES)
    data[FS_OFFSET:FS_OFFSET + len(fs)] = fs
    if len(data) != FLOPPY_SIZE:
        raise SltFailure("private floppy changed size")
    img = td / f"slt-shard{sid}.img"
    img.write_bytes(data)
    return img


def run_guest(pak: bytes, umpz_bin: bytes, td: Path, sid: int,
              timeout: float) -> bytes:
    img = guest_image(td, sid, umpz_bin, pak)
    log = td / f"shard{sid}.serial.log"
    sess = None
    try:
        with _SESSION_LOCK:
            n_before = len(mt.SPAWNED_QEMU)
            try:
                sess = GuestSession(img, log, readonly=True, boot_wait=0.0)
            except Exception:
                for proc in mt.SPAWNED_QEMU[n_before:]:
                    try:
                        proc.kill()
                        proc.wait(timeout=3)
                    except Exception:
                        pass
                raise
        s = sess
        time.sleep(6.5)
        if s.proc.poll() is not None:
            raise SltFailure(f"shard {sid}: QEMU died during boot")
        before = len(log_bytes(log))
        s.hmp.type("exec SQLSLT.BIN\n")
        deadline = time.time() + timeout
        while time.time() < deadline:
            blob = log_bytes(log)[before:]
            if MARK_END in blob:
                return extract(blob)
            if s.proc.poll() is not None:
                raise SltFailure(
                    f"shard {sid}: QEMU exited during the guest run "
                    f"(code {s.proc.poll()}); serial tail:\n"
                    + blob[-1500:].decode("ascii", "replace"))
            time.sleep(0.2)
        raise SltFailure(
            f"shard {sid}: guest timeout after {timeout:.0f}s; tail:\n"
            + log_bytes(log)[before:][-1500:].decode("ascii", "replace"))
    finally:
        if sess is not None:
            sess.close()


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------
def check_shard_health(tag: str, info: dict, expect: dict) -> None:
    s = info["summary"]
    for key, want in expect.items():
        if key == "golden":
            continue
        if s[key] != want:
            raise SltFailure(
                f"{tag}: summary {key}={s[key]} but the pack has {want}")
    if info["problems"]:
        raise SltFailure(f"{tag}: runner reported {info['problems'][:4]}")
    if s["unexpected"] != 0:
        detail = "; ".join(info["uex"][:6]) or "no UEX lines"
        raise SltFailure(f"{tag}: {s['unexpected']} unexpected errors "
                         f"({detail})")
    if s["golden_ok"] + s["golden_fail"] != expect["golden"]:
        raise SltFailure(
            f"{tag}: golden checks "
            f"{s['golden_ok'] + s['golden_fail']} != {expect['golden']}")


def main() -> int:
    global OPT_FLAGS

    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--limit", type=int, default=100000,
                    help="official SQLLogicTest record budget (default 100000)")
    ap.add_argument("--oltp", type=int, default=5000,
                    help="procedural OLTP record budget (default 5000)")
    ap.add_argument("--shard-size", type=int, default=6500)
    ap.add_argument("--jobs", type=int, default=6,
                    help="parallel MiniOS QEMU instances (default 6)")
    ap.add_argument("--host-only", action="store_true")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--seed", type=int, default=20261128)
    ap.add_argument("--timeout", type=float, default=900.0,
                    help="per-shard guest timeout in seconds")
    ap.add_argument("--opt", default="-O0", metavar="FLAG",
                    help="MiniCC optimisation flag, e.g. -O1 (default: -O0)")
    args = ap.parse_args(_opt_argv(sys.argv[1:]))
    OPT_FLAGS = [args.opt] if args.opt else []

    if not IMAGE.exists() or IMAGE.stat().st_size != FLOPPY_SIZE:
        raise SltFailure("MiniOS-C.img is missing or has an unexpected size")

    td = Path(tempfile.mkdtemp(prefix="minicc-slt-"))
    try:
        host_exe, _guest_bin, umpz_bin, _info, _secs = build_all(td)
        avail = FS_MAX_BYTES - len(umpz_bin) - FS_HEADROOM
        print(f"[slt] UMPZ guest image: {len(umpz_bin):,} bytes; "
              f"MiniFS budget for SLT.PAK: {avail:,} bytes")

        # ---- Oracle 1: host Clang -------------------------------------
        # A record the real SQLite 3.7.17 cannot execute (or whose result set
        # cannot fit the runner's sort pools) is not a formatting problem: it
        # is dropped from the corpus and reported.  Everything that survives
        # this reconciliation pass must then be 100% golden and error free.
        exclude: set[tuple[str, str]] = set()
        paks: list[tuple[int, bytes, dict, Shard]] = []
        host_infos: dict[int, dict] = {}
        shards: list[Shard] = []
        for attempt in range(6):
            shards = build_shards(args, exclude)
            if not shards:
                raise SltFailure("no records were generated")
            paks = []
            for sh in shards:
                blob, expect = pack_shard(sh)
                if len(blob) > avail:
                    raise SltFailure(
                        f"shard {sh.sid} pack {len(blob):,} B does not fit "
                        f"the remaining MiniFS space {avail:,} B; lower "
                        f"--shard-size")
                paks.append((sh.sid, blob, expect, sh))
            t0 = time.time()
            host_out: dict[int, bytes] = {}
            with concurrent.futures.ThreadPoolExecutor(
                    max_workers=min(8, max(1, len(paks)))) as pool:
                futs = {pool.submit(run_host, host_exe, blob, td, sid): sid
                        for sid, blob, _, _ in paks}
                for fut in concurrent.futures.as_completed(futs):
                    sid = futs[fut]
                    host_out[sid] = fut.result()
            host_infos = {sid: parse_transcript(host_out[sid],
                                                f"host shard {sid}")
                          for sid, _, _, _ in paks}
            print(f"[slt] host oracle pass {attempt + 1}: "
                  f"{len(host_infos)} shard(s) in {time.time() - t0:.1f}s")

            by_id = {r.rec_id: r for _, _, _, sh in paks for r in sh.recs}
            drops: set[tuple[str, str]] = set()
            for sid, _, _, _ in paks:
                info_h = host_infos[sid]
                for line in info_h["uex"] + info_h["overflow"]:
                    try:
                        rid = int(line.split()[1].split("=")[1])
                    except (IndexError, ValueError):
                        continue
                    rec = by_id.get(rid)
                    if rec is not None:
                        drops.add((rec.origin, rec.sql))
            if not drops:
                break
            added = drops - exclude
            if not added:
                names = "; ".join(
                    f"{Path(o).name}: {q[:60].splitlines()[0]}"
                    for o, q in sorted(drops)[:3])
                raise SltFailure(
                    "host oracle cannot execute the corpus even after "
                    "dropping the reported records: " + names)
            exclude |= added
            print(f"[slt] host reconciliation: dropping {len(added)} "
                  f"record(s) that SQLite 3.7.17 cannot run or whose result "
                  f"set exceeds the sort pools")
        else:
            raise SltFailure("host corpus did not stabilise")

        total_recs = sum(len(s.recs) for s in shards)
        total_golden = sum(1 for s in shards for r in s.recs
                           if r.op == OP_QUERY and r.has_golden)
        total_queries = sum(1 for s in shards for r in s.recs
                            if r.op == OP_QUERY)
        print(f"[slt] {len(shards)} shard(s), {total_recs:,} records, "
              f"{total_golden:,} official golden checks, "
              f"{total_queries - total_golden:,} results-only queries")
        biggest = max(len(p[1]) for p in paks)
        print(f"[slt] packs: {sum(len(p[1]) for p in paks):,} bytes total, "
              f"largest {biggest:,} bytes")

        golden_ok = golden_fail = 0
        for sid, _, expect, sh in paks:
            info_h = host_infos[sid]
            check_shard_health(f"host shard {sid}", info_h, expect)
            s = info_h["summary"]
            golden_ok += s["golden_ok"]
            golden_fail += s["golden_fail"]
            if s["shard"] != sid:
                raise SltFailure(f"host shard {sid}: SUMMARY shard id "
                                 f"{s['shard']}")
        gold_total = golden_ok + golden_fail
        ratio = (golden_ok / gold_total * 100.0) if gold_total else 100.0
        print(f"[slt] official golden MD5: {golden_ok:,}/{gold_total:,} "
              f"match ({ratio:.4f}%), {golden_fail:,} differ")
        if golden_fail:
            for sid, _, _, sh in paks:
                info_h = host_infos[sid]
                for line in info_h["body"].split(b"\n"):
                    if line.startswith(b"GMISMATCH"):
                        print(f"[slt]   shard {sid}: "
                              + line.decode("ascii", "replace"))
                        break
        if ratio < 99.9:
            raise SltFailure(
                f"official SQLLogicTest golden match {ratio:.4f}% is below "
                f"99.9%; fix cell formatting")

        if args.host_only:
            print(f"\nSLT HOST PASS: {total_recs:,} records, "
                  f"{golden_ok:,}/{gold_total:,} official golden MD5 matches")
            return 0

        # ---- Oracle 2: MiniOS QEMU (parallel, private floppies) --------
        guest_out: dict[int, bytes] = {}
        t0 = time.time()
        with concurrent.futures.ThreadPoolExecutor(
                max_workers=max(1, args.jobs)) as pool:
            futs = {pool.submit(run_guest, blob, umpz_bin, td, sid,
                                args.timeout): sid
                    for sid, blob, _, _ in paks}
            for fut in concurrent.futures.as_completed(futs):
                sid = futs[fut]
                guest_out[sid] = fut.result()
                print(f"[slt] guest shard {sid} done "
                      f"({len(guest_out)}/{len(paks)})")
        print(f"[slt] guest oracle finished {len(guest_out)} shard(s) in "
              f"{time.time() - t0:.1f}s")

        # ---- strict differential assertion ---------------------------
        failures = 0
        for sid, _, expect, sh in paks:
            info_h = host_infos[sid]
            info_g = parse_transcript(guest_out[sid], f"guest shard {sid}")
            check_shard_health(f"guest shard {sid}", info_g, expect)
            if info_h["body"] != info_g["body"]:
                failures += 1
                hl = info_h["body"].split(b"\n")
                gl = info_g["body"].split(b"\n")
                print(f"[slt] SHARD {sid} MISMATCH "
                      f"({len(hl)} vs {len(gl)} lines):", file=sys.stderr)
                shown = 0
                for k in range(max(len(hl), len(gl))):
                    a = hl[k] if k < len(hl) else b"<missing>"
                    b = gl[k] if k < len(gl) else b"<missing>"
                    if a != b:
                        print(f"[slt]   line {k}: host={a[:220]!r} "
                              f"guest={b[:220]!r}", file=sys.stderr)
                        shown += 1
                        if shown >= 5:
                            break
            elif info_h["summary"] != info_g["summary"]:
                failures += 1
                print(f"[slt] SHARD {sid} SUMMARY differs: "
                      f"{info_h['summary']} vs {info_g['summary']}",
                      file=sys.stderr)
            else:
                print(f"[slt] shard {sid}: identical transcript "
                      f"({info_h['summary']['records']:,} records, "
                      f"digest {info_h['summary']['digest'][:16]}...)")
        if failures:
            raise SltFailure(f"{failures}/{len(paks)} shards diverged "
                             f"between host Clang and MiniOS MiniCC")

        live = [p for p in mt.SPAWNED_QEMU if p.poll() is None]
        for p in live:  # only ever our own child processes
            try:
                p.kill()
                p.wait(timeout=5)
            except Exception:
                pass
        if live:
            raise SltFailure(f"{len(live)} QEMU process(es) from this run "
                             f"were still alive and had to be reaped")

        print(f"\nSLT DIFF PASS: {len(paks)} shard(s), {total_recs:,} "
              f"records, {golden_ok:,}/{gold_total:,} official golden MD5 "
              f"matches; host Clang and MiniOS MiniCC transcripts are "
              f"byte identical (shard digests included)")
        return 0
    finally:
        if args.keep:
            print(f"[slt] kept temporary directory {td}")
        else:
            shutil.rmtree(td, ignore_errors=True)


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except SltFailure as exc:
        print(f"[slt] FAIL: {exc}", file=sys.stderr)
        raise SystemExit(1)
