# MiniCC known xfails (assignment + bootstrap)

These are **known wrong or unsupported behaviors in the current compiler**,
deliberately excluded from the positive corpora (`T_ASSIGN.C`, the QEMU matrix,
`symm_matrix.golden`) until the phase that fixes them.  They are not "expected
failures" in the `expected_fail_test.py` sense (that gate only contains
combinations that already fail to compile).

Rule: an xfail entry must have an ID, a minimal reproducer, the current
behavior, how to detect it, and what closes it.  An XPASS (the case starts
behaving correctly) must be removed or moved to "Closed" in the same commit;
do not silently leave a stale xfail.

Last audit: 2026-12-14 (stage-3 moved to the retail image + FAT32 data disk;
assignment xfails re-checked 2026-12-09 with compile/objdump/QEMU probes).

## Active

**None.** Every known xfail is closed. A new entry must come with a minimal
reproducer, its detection method, and what closes it.

## Closed (verified, do not re-add)

| ID | Pattern | Closed by / evidence |
|---|---|---|
| XF-BOOTSTRAP-002 | `bootstrap_stage3_test.py` needed a 1.28 MB private floppy (1,279,488 B > the 1,011,712-byte MiniFS) | stage-3 now boots the **unmodified retail `MiniOS-C.img`** plus a 40 MB FAT32 data disk (`D:` auto-mounted at boot) and runs `exec D:/CC2.BIN -DMINICC_GUEST -O1 … -o D:/CC3.BIN`. Verified 2026-12-14: `BOOTSTRAP STAGE-3 FIXED-POINT PASS`, CC2 == guest CC3 == host read-back, SHA-256 `7211cee0…733c06`, 1,023,904 B |
| XF-ASSIGN-001 | Any bit-field whose **declared type** is `_BitInt(N>64)` | used to compile as a whole-object copy, ignoring `bit_offset`/`bit_width`.  The parser now rejects it with `bit-field of _BitInt wider than 64 bits is not supported`; supporting it properly would mean rewriting the bit-field read/store contract | `expected_fail_test.py` case `wide_bitfield` |
| XF-ASSIGN-002 | `_Atomic _Complex z; z = w;`, `_Atomic _BitInt(65) w; w = x;` | codegen rejects with `unsupported atomic complex/wide assignment`; `expected_fail_test.py` CASES covers it (`atomic_complex`, `atomic_wide`), gate PASS (13 cases) |
| XF-ASSIGN-003 | `_Atomic float/double a; a += x;` (and complex/wide compound) | rejected with `unsupported atomic floating-point compound assignment`; `expected_fail_test.py` case `atomic_fp_add` |
| XF-ASSIGN-004 | `volatile int v; v += 0;` / `v ^= 0;` at `-O1` | already emitted the memory RMW; `test_frontend.c` now asserts the instruction shape: `test_xf004_volatile_rmw()` scans the -O1 text for `83 45 ** 00` / `83 75 ** 00` (`add/xor DWORD PTR [ebp+off], 0`) |
| XF-ASSIGN-005 | 32-bit bit-field `/=` or `%=` with `long long`/`_BitInt(33..64)` RHS | now routes through `__divdi3`/`__moddi3` (verified by disassembly); `symm_matrix.py` generates the `:32` shapes; `T_ASSIGN.C` id 91 (narrow signed) and new ids 110/111 (real `unsigned int :32` with `long long` RHS) cover the values |
| XF-ASSIGN-006 | `w = setjmp(env)` with wide `_BitInt` LHS, `z = setjmp(env)` with `_Complex` LHS | the destination used to be pushed across the `setjmp` call; the saved ESP sits one slot above it, `longjmp`'s argument pushes overwrote it, and the resumed store wrote through a garbage pointer (QEMU hung after the normal-return check).  Fixed by keeping the destination in `n->assign_off` (frame slot) in `bi_gen_assign` / `cg_cx_gen_assign` and the `cg_bi_eval_to_ptr` / `cg_cx_eval_to_ptr` `dst_off` mode.  Regression: `c/tests/T_XF006.C`, registered in `minicc_test.py` |
| XF-ASSIGN-007 | packed bit-field unit 3/5/6/7 with FP/complex RHS | unit 5/6/7 mask+store contracts verified by disassembly; unit 3 has a runtime baseline in `T_ASSIGN.C:143-157`.  **Coverage gap:** neither matrix generator emits `packed`/`__attribute__((packed))` bit-fields, so the xfail's "matrix packed cases" detection does not exist yet |
| XF-ASSIGN-008 | `_Atomic` width >8 / aggregate | `_Atomic(_BitInt(128))` and `_Atomic struct` assignments are rejected; `expected_fail_test.py` now covers the 128-bit case (`atomic_bitint128`).  **Coverage gap:** no aggregate case yet, and the aggregate diagnostic is still the generic `incompatible types in assignment` |

## Notes

- `T_ASSIGN.C` must not contain any active XF-ASSIGN case; it is the positive
  baseline.
- Generators must not emit `_BitInt(>64)` bit-fields: the parser rejects them
  (XF-ASSIGN-001).
- XF-ASSIGN-004 has an instruction-level gate (`test_xf004_volatile_rmw`) and
  XF-ASSIGN-006 has a runtime regression (`T_XF006.C`); neither needs a manual
  probe.
- `bootstrap_stage3_test.py` is a local long test (~2.5 min, host CC2 build +
  QEMU); it is not wired into CI, so keep running it after changes that touch
  the data-disk builder, the header map or the guest flow.
