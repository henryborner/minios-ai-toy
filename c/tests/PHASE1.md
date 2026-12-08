# MiniCC assignment refactor - Phase 1 facade

Commit: `ca1ad60` (`minicc: preserve i64 assignment result normalization`),
on top of `9e36e6e` (facade).

## What changed

- `cg_gen_assign_unified` is now the single non-atomic `ND_ASSIGN` entry.
- Routing order matches the old hijack order:
  wide LHS -> complex LHS -> complex RHS -> bitfield -> i64 -> FP -> scalar.
- `cg_gen_expr` routes `ND_ASSIGN` to the facade before the wide/complex/FP/i64
  type branches; the old complex-RHS early block and switch case are gone.
- Sub-backends (`cg_i64_gen_expr`, `cg_fp_gen_expr`, `cg_cx_gen_expr`,
  `cg_bi_gen_expr`) forward `ND_ASSIGN` to the facade, so nested assignments
  (e.g. `(long long)(x = 5)`) cannot bypass it.
- `i64_gen_assign`, `i64_gen_bf_assign`, `bi_gen_assign` are no longer static
  and are declared in `codegen_internal.h`.
- `cg_gen_assign`'s wide branch calls `bi_gen_assign`, not `cg_bi_gen_expr`
  (removes the recursion entry).
- The facade applies `cg_bitint_norm` after i64/64-bit-bitfield assignment,
  preserving the old `cg_i64_gen_expr` public-wrapper behavior for
  `_BitInt(33..64)` assignment-expression results.

## Verification

| Gate | Result |
|---|---|
| `symm_matrix.py --host --oracle gcc16 --opt -O0 --opt -O1` | 971 cases PASS |
| `symm_matrix.py --qemu` | 971 cases PASS |
| `minicc_test.py --host-only` (30 guests, including `T_ASSIGN`) | PASS |
| `expected_fail_test.py` | 8/8 PASS |
| `c/minicc/build_minicc.py --stage` | CC.BIN 517,664 (limit 520,192) |
| `T_ASSIGN` host GCC UBSan (server) | PASS before facade; re-run in Phase 2 gate |

## Note on byte identity

The 971-case matrix itself was measured byte-identical between the Phase 0 and
Phase 1 compilers at `-O0` and `-O1` by the Phase 1 reviewer.  A raw hash
comparison of `T_ASSIGN.BIN` is not meaningful because the test source gained
new cases during the review; compare per-case output, not the whole image.
The Phase 1 gate is **matrix/QEMU/T_ASSIGN output identity**, plus the
`_BitInt(40)` assignment-expression normalization test.  If a future phase
needs binary identity, compare per-case disassembly rather than the whole UMP1
image.

## Post-review follow-up

- `0078c82`: FP LHS + complex RHS **simple** assignment (`d = z`) now uses
  `fp_store_keep_ecx`, so the assignment expression result stays in ST0.
  Added `(d = z) + 1.0` and `(f = z) + 1.0f` to `T_ASSIGN.C`.
- `ca1ad60`: `cg_i64_gen_expr` no longer normalizes `ND_ASSIGN` a second time;
  the facade owns the single `cg_bitint_norm` for i64/64-bit-bitfield
  assignments.
- `beebd1c`: UMP1 window raised to 3.5 MiB (`0x400000..0x780000`), matching the
  new kernel memory map; `bootstrap_stage2_test.py` now passes with `-O1`.
  `bootstrap_stage3_test.py` remains XF-BOOTSTRAP-002 (MiniFS capacity).

## Next

Phase 2: parser `assign_off` for all compound assignments and wide simple `=`,
`CgLvRef`, and the shared 32/64/wide divmod core.  Do not start it until the
user's current `c/kernel.c` / `c/gui.c` / `c/minicc/rt` work is committed,
because Phase 2 will require a full image/CC.BIN rebuild for the size gate.
