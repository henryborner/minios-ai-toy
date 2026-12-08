# MiniCC assignment refactor - Phase 5 complete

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

- Wide `_BitInt` LHS (`bi_gen_assign`) and complex LHS (`cg_cx_gen_assign`):
  both already store the destination address in `assign_off` and evaluate it
  once; they are single type-specific cores.  They are intentionally left
  as-is because wrapping them in `CgLvRef` would add code without deleting a
  duplicate path.
- Aggregate assignment (`cg_struct_assign`) already evaluates its destination
  once and copies bytes; no duplicate.
- Phase 6 then removed the dead complex/wide/bit-field branches from
  `cg_gen_assign`.

