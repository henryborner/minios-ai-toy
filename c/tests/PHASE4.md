# MiniCC assignment refactor - Phase 4 complete

Commits: `74b2633` (FP LHS simple/compound through CgLvRef), `3809325`
(FP special-value assignment checks), `f385c18` (FP wide RHS + deletion of
the legacy `cg_fp_gen_assign`).

## Landed

- Restored `cg_lv_load_fp` / `cg_lv_store_fp` on top of `CgLvRef`:
  - load: address slot -> `cg_fp_load_eax` -> convert to the requested type
  - store: convert ST0 to the LHS type -> `cg_fp_store_keep_ecx`, so the
    assignment expression result stays in ST0
- `cg_gen_fp_ref` handles FP LHS `=` and `+= -= *= /=` with a non-wide,
  non-complex RHS:
  - OP_ASSIGN: evaluate RHS -> convert to LHS type -> store-keep
  - compound: load old -> save as dword/qword -> evaluate RHS -> fadd/fsubr/
    fmul/fdivr -> convert to LHS -> store-keep
- Complex RHS continues through `cg_cx_gen_assign`; wide RHS is handled inside
  `cg_gen_fp_ref` via `cg_bi_to_scalar`, so `cg_fp_gen_assign` is deleted.
- `T_ASSIGN` now checks `(d += 2.25) == 3.75`, `(f *= 2.0f) == 3.0f`,
  `isinf(INFINITY + 1.0)`, `isnan(NAN * 2.0)` and `FLT_EVAL_METHOD == 0` at
  `-O0` and `-O1` in QEMU.

## Gates

- 971-case matrix host `-O0/-O1` + GCC16 oracle: PASS
- 971-case matrix QEMU: PASS
- `T_ASSIGN` QEMU `-O0/-O1`: PASS
- 30 guest host-suite cases: PASS
- `--test-frontend`: PASS
- stage2 self-hosting: PASS
- `build_c.py`: image 1,474,560 B; kernel 171,060 B
- `smoke_test.py`: PASS

CC.BIN: **518,224 B** (limit 520,192; 1,968 B headroom).

## Next

Phase 5: wide `_BitInt` and complex LHS, atomic validation, aggregate
finalization.  The legacy `cg_fp_gen_assign` is gone; `cg_gen_assign` now only
serves scalar/aggregate/pointer residual cases.
