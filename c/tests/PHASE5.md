# MiniCC assignment refactor - Phase 5 (in progress)

Commit: `e9e627a` (atomic assignment type validation).

## Landed

- `cg_gen_atomic_assign` now rejects, with a diagnostic instead of wrong code:
  - non-scalar `_Atomic` objects (aggregate/struct)
  - `_Atomic` complex (`_Complex`) and wide `_BitInt(>64)` simple `=`
  - `_Atomic float/double` compound assignments (`+=`, `-=`, ...)
- Supported atomic forms stay unchanged: 1/2/4/8-byte integer/pointer
  `= += -= &= |= ^=`, and `_Atomic float/double` simple `=`.
- `expected_fail_test.py` grew from 8 to 11 cases with
  `atomic_complex`, `atomic_wide`, `atomic_fp_add`.

## Gates

- 971-case matrix host `-O0/-O1` + GCC16 oracle: PASS
- 971-case matrix QEMU: PASS
- `expected_fail_test.py`: 11/11 PASS
- `T_ASSIGN` QEMU `-O0/-O1`: PASS
- `minicc_test.py --host-only`: PASS
- `--test-frontend`: PASS

CC.BIN: **518,400 B** (limit 520,192; 1,792 B headroom).

## Remaining Phase 5

- Wide `_BitInt` LHS (`bi_gen_assign`) through `CgLvRef` / shared wide core.
- Complex LHS (`cg_cx_gen_assign`) CgLvRef cleanup.
- Aggregate assignment finalization (`cg_struct_assign` path).
- Then Phase 6: delete `cg_gen_assign` and residual legacy branches.
