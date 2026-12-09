# MiniCC assignment refactor v3 - Phase C

## Landed

- New `cg_gen_pointer_ref()` in `c/minicc/src/codegen_x86.c`:
  - handles `OP_ADD_ASSIGN` / `OP_SUB_ASSIGN` on `TY_PTR` lvalues only;
  - calls `cg_direct_rmw(g, n, 1)` first so the -O1 direct-local + folded/pure
    RHS instruction shapes are preserved;
  - evaluates the lvalue address exactly once (`cg_lv_ref_init`), loads the old
    pointer value with `cg_lv_load_int`, converts the RHS to the pointer-width
    integer and lets `cg_emit_binop(..., ptr_lhs=1)` apply the stride;
  - stride = `lt->base->size` when the pointee is complete, otherwise 1
    (`void *`, function, incomplete pointee never multiply by 0);
  - VLA pointee takes the stride from `lt->base->vla_size_off` (not
    `n->scale_off`, which is 0 on `ND_ASSIGN`);
  - wide `_BitInt` RHS uses `cg_bi_to_scalar`, `long long` RHS uses
    `cg_i64_eval_any` (low 32 bits), everything else `cg_gen_expr` +
    `cg_convert_to` against the RHS type (`n->cast_ty` is the pointer type and
    would be the wrong conversion target).
- `cg_gen_assign_unified` routes `TY_PTR` `+=`/`-=` to the new core before the
  scalar route.  Pointer `=` keeps the generic single-store path (v3 decision).
- Removed the pointer-only residual handling from `cg_gen_assign`
  (`ptr_lhs`/`scale`/`scale_off`), so that block is now scalar residual +
  aggregate/simple-store only.

## Tests

- `c/tests/T_ASSIGN.C` gained pointer canaries:
  - `int *` `+=`/`-=` stride 4 and value checks;
  - RHS side effect (`p += (calls++, 2)`) runs exactly once;
  - `char *` stride 1 against `(void *)` arithmetic;
  - pointer-to-VLA `p += 1` / `p -= 2` stride comes from the runtime VLA size
    slot (`n * sizeof(int)` bytes).
- QEMU matrix, 88,818 operations, `-O0` and `-O1`, all match Clang `-std=c23`:
  `matrix_diff_test.py --only 1,2` and `--only 3,4,5`.
  NOTE (superseded, see below): at the time of this commit the full matrix no
  longer fit one MiniFS injection -- 5 batch binaries (408,064 B) plus the
  image's 44 base files (688,128 B) exceed the 1,011,712-byte region, hence the
  two chunks above.
- `minicc_test.py --host-only`: PASS (T_ASSIGN included).
- `bootstrap_stage2_test.py`: PASS (all 10 in-guest C23 compilations).
- `--test-frontend`: PASS, zero warnings.
- `build_c.py`: image 1,474,560 B.
- `smoke_test.py`: PASS.

CC.BIN: **518,596 B** (limit 520,192; 1,596 B headroom).
Before Phase C it was 518,388 B: the new core costs 384 B, deleting the old
pointer residual block gives back 176 B.

## Next

Phase D is deliberately not done (64-bit bit-field shifts stay as they are).
Phase E remains: mark `cg_gen_assign` as the direct-local/aggregate/scalar-residual
dispatcher (comment already updated) and keep `docs/CODE_MAP.md` regenerated.

## Update: MiniFS capacity work (after Phase C)

- `minicc_test.py`'s `inject()` now takes `keep=...`; the matrix passes
  `keep={"SHELL.MEX"}` (the only hard boot dependency -- `exec` is a shell
  builtin, and `MPY.BIN`/`CC.MEX` are spawn-time warm-cache entries, not boot
  preloads).
- With that, the matrix runs full in one injection again: base 27,648 B +
  need 408,064 B = 435,712 B, slack 576,000 B.  `--only` is kept as a fallback.
- 88,818 operations pass at `-O0` and `-O1` in a single run; see
  `docs/minifs-test-capacity-design.zh-CN.md`.
