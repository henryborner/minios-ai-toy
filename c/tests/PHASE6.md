# MiniCC assignment refactor - Phase 6 final audit

Final HEAD at audit: `69bab52` plus the Phase 5/6 cleanup commits.

## Dispatch

- `cg_gen_expr` sends every non-atomic `ND_ASSIGN` to
  `cg_gen_assign_unified` before the wide/complex/FP/i64 type branches.
- `cg_i64_gen_expr`, `cg_fp_gen_expr`, `cg_cx_gen_expr` and
  `cg_bi_gen_expr` forward `ND_ASSIGN` to the same facade.
- Exceptions, by design:
  - `_Atomic` assignments are handled before the facade with explicit
    type/op validation.
  - `-O1` direct-local/direct-rmw remains an optimization inside the scalar
    core, not a second semantic entry.
  - `cg_gen_discard` no longer bypasses the facade.

## Cores

- 32-bit scalar `/=` `%=`: `cg_gen_i32_divmod_lv`
- 64-bit common `/=` `%=`: `cg_gen_i64_divmod_lv`
- wide-common `/=` `%=`: `cg_gen_wide_divmod_ref` + `__bi_divmod`
- scalar/bit-field simple, non-div compound, shifts: `cg_gen_i32_binop_lv`
  and its bit-field wrappers
- FP LHS: `cg_gen_fp_ref`; `cg_fp_gen_assign` is deleted
- bit-field FP/complex: `cg_gen_bf_fp_ref`, `cg_gen_bf_i64_fp_ref`,
  `cg_cx_gen_bf_assign` (all `CgLvRef` based)
- wide LHS: `bi_gen_assign` is already a single `assign_off`-based core
- complex LHS: `cg_cx_gen_assign` is already a single `assign_off`-based core
- scalar/pointer/aggregate residual: `cg_gen_assign`

The remaining named assign functions are **type-specific cores**, not
duplicate scalar/FP/divmod implementations.  Rewriting wide/complex LHS to
`CgLvRef` would add code without removing a duplicate, so it is intentionally
left as the two address-slot cores.

## Static audit

- `cg_fp_gen_assign`, `cg_bi_gen_narrow_assign`,
  `cg_bi_gen_bf_narrow_assign`, `cg_gen_bf_fp_assign32`: gone.
- `op_ty = (n->cast_ty && cg_i64_type(...)) ? ... : n->type` fallback: gone.
- `cg_gen_bf_assign32`/`i64_gen_bf_assign` remain only for shifts, wide RHS,
  inc/dec and the bit-field residual cases not covered by the `CgLvRef` cores.

## Final gates

| Gate | Result |
|---|---|
| 971-case matrix host `-O0/-O1` + GCC16 oracle | PASS |
| 971-case matrix QEMU | PASS |
| `T_ASSIGN` QEMU `-O0` and `-O1` | PASS |
| `expected_fail_test.py` | 11/11 PASS |
| `minicc_test.py --host-only` | PASS |
| `--test-frontend` | PASS |
| stage2 self-hosting | PASS |
| `kernel_minicc_test.py` | PASS |
| `c/build_c.py` | image 1,474,560 B; kernel 173,744 B |
| `tools/smoke_test.py` | PASS |

CC.BIN: **518,272 B** (limit 520,192; hard limit 524,288).

## Residual work (not duplicate paths)

- `char`/`short`/`_Bool` non-direct-local scalar shapes.
- pointer/VLA `+=`/`-=` (legacy `cg_gen_assign`).
- 64-bit bit-field shifts (legacy `i64_gen_bf_assign`).
- optional FLT_EVAL_METHOD SSE oracle comparison.

These are documented type-specific paths, not separate assignment semantics.
