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

Last audit: 2026-12-09 (host compiler `c/minicc/build/minicc_host.exe`,
compile checks + `objdump`, plus a QEMU probe for XF-ASSIGN-006).

## Active

| ID | Pattern | Current behavior | Detection / reproducer | Closes when |
|---|---|---|---|---|
| XF-ASSIGN-001 | Any bit-field whose **declared type** is `_BitInt(N>64)` | parser accepts it; read/write paths treat the unit as a whole wide object and ignore `bit_offset`/`bit_width`.  `sizeof(_BitInt(65))` is 12 bytes (the old "16-byte" note was wrong), but the whole 12-byte object is copied in/out | `struct S { _BitInt(65) b : 8; };` + a real `wr(&s,3); rd(&s);` — compile succeeds and `objdump` shows whole-object copies, no shift/mask | parser rejects wide _BitInt bit-fields (`parser.c` struct-member parsing) + `expected_fail_test.py` case; supporting them properly means rewriting the bf read/store contract instead |
| XF-ASSIGN-004 | `volatile int v; v += 0;` / `v ^= 0;` at `-O1` | **current code already emits the RMW** (`add DWORD PTR [ebp-4],0x0` / `xor ...`), but there is no instruction-level gate; `T_ASSIGN.C` id 97 only compares the value, which passes even if the access is folded away | `minicc_host -O1 -c`, then `objdump -d` must contain the `add/xor [ebp+off],0` form | an asm-shape assertion in `test_frontend.c` (M18-style) locks it; then close |
| XF-BOOTSTRAP-002 | `bootstrap_stage3_test.py` fixed point | stage-3 prepares 13 stripped sources + headers + `RT_BLOB` + `CC2.UMPZ` ≈ **1,279,488 B**, over the 1,011,712-byte MiniFS by **267,776 B**.  `build_c.py`'s `build_minifs` raises first, so the test reports `SystemExit: MiniFS too large` before its own assert | `python c/tests/bootstrap_stage3_test.py` | an independent MiniFS/minification project (compress the ~850 KB of stripped sources, move `RT_BLOB`/`RT_EMBED` out of the test FS, or extend the layout) — **not** part of the assignment refactor |

## Closed (verified, do not re-add)

| ID | Pattern | Closed by / evidence |
|---|---|---|
| XF-ASSIGN-002 | `_Atomic _Complex z; z = w;`, `_Atomic _BitInt(65) w; w = x;` | codegen rejects with `unsupported atomic complex/wide assignment`; `expected_fail_test.py` CASES covers it (`atomic_complex`, `atomic_wide`), gate PASS (11 cases) |
| XF-ASSIGN-003 | `_Atomic float/double a; a += x;` (and complex/wide compound) | rejected with `unsupported atomic floating-point compound assignment`; `expected_fail_test.py` case `atomic_fp_add` |
| XF-ASSIGN-005 | 32-bit bit-field `/=` or `%=` with `long long`/`_BitInt(33..64)` RHS | now routes through `__divdi3`/`__moddi3` (verified by disassembly); `symm_matrix.py` generates the `:32` shapes; `T_ASSIGN.C` id 91 (narrow signed) and new ids 110/111 (real `unsigned int :32` with `long long` RHS) cover the values |
| XF-ASSIGN-006 | `w = setjmp(env)` with wide `_BitInt` LHS, `z = setjmp(env)` with `_Complex` LHS | the destination used to be pushed across the `setjmp` call; the saved ESP sits one slot above it, `longjmp`'s argument pushes overwrote it, and the resumed store wrote through a garbage pointer (QEMU hung after the normal-return check).  Fixed by keeping the destination in `n->assign_off` (frame slot) in `bi_gen_assign` / `cg_cx_gen_assign` and the `cg_bi_eval_to_ptr` / `cg_cx_eval_to_ptr` `dst_off` mode.  Regression: `c/tests/T_XF006.C`, registered in `minicc_test.py` |
| XF-ASSIGN-007 | packed bit-field unit 3/5/6/7 with FP/complex RHS | unit 5/6/7 mask+store contracts verified by disassembly; unit 3 has a runtime baseline in `T_ASSIGN.C:143-157`.  **Coverage gap:** neither matrix generator emits `packed`/`__attribute__((packed))` bit-fields, so the xfail's "matrix packed cases" detection does not exist yet |
| XF-ASSIGN-008 | `_Atomic` width >8 / aggregate | `_Atomic(_BitInt(128))` and `_Atomic struct` assignments are rejected.  **Coverage gap:** `expected_fail_test.py` only covers 65-bit wide; no 128-bit / aggregate case, and the aggregate diagnostic is the generic `incompatible types in assignment` |

## Notes

- `T_ASSIGN.C` must not contain any active XF-ASSIGN case; it is the positive
  baseline.
- `symm_matrix.py` must not generate XF-ASSIGN-001 unless marked xfail.
- XF-ASSIGN-004 is not detectable by value comparison alone: use the
  instruction check described above.  XF-ASSIGN-006 now has a runtime
  regression (`T_XF006.C`) and no longer needs a manual probe.
