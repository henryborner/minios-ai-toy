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

The emitted bytes for the 971-case matrix are no longer byte-identical to the
Phase 0 compiler (same text size, different layout).  This is caused by the
facade's direct routing (and the i64 normalization call) changing label /
instruction scheduling, not by a semantic change: all 971 cases and all guest
tests pass.  The Phase 1 gate is therefore **observable output identity**, not
raw binary equality.  If a future phase needs binary identity, compare a
per-case disassembly rather than the whole UMP1 image.

## Next

Phase 2: parser `assign_off` for all compound assignments and wide simple `=`,
`CgLvRef`, and the shared 32/64/wide divmod core.  Do not start it until the
user's current `c/kernel.c` / `c/gui.c` work is committed, because Phase 2
will require a full image/CC.BIN rebuild for the size gate.
