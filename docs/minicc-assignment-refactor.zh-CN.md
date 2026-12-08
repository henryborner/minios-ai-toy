# MiniCC 赋值/复合赋值重构设计 v2.3

> 状态：设计定稿，未改代码。
> v2.1 吸收二轮评审；v2.2 吸收第三轮 NO-GO；v2.3 吸收第四轮 red-team 的 FP 公共类型/整数左值问题，并补齐 Phase 0 执行细节。
>
> **v2.3 追加修正**：
> - FP 公共类型 + 整数/位域/wide 左值（`i += 1.5`）：算术后 `cg_fp_convert` 再 `cg_lv_store_int`，禁止 `cg_lv_store_fp`。
> - wide 结果 → 窄 LHS：先 `cg_bi_to_scalar` 再 `cg_lv_store_int`。
> - Phase 0 明确 `T_ASSIGN_HOST` shim、xfail `(case_id, opt)`、新增 `M13.C`、volatile 用 asm 断言。
>
> **v2.2 关键修正**：
> - 所有“声明类型是 wide `_BitInt`”的位域（不只 `bit_width>64`）都按不支持处理：parser 在 Phase 0/2 拒绝；`_BitInt(65) x:32` 也不能声称“读路径可用”。
> - `_Atomic` 的 complex/wide/aggregate **简单 `=` 也不支持**；只允许 1/2/4/8 字节整数/指针，以及 `float`/`double` 的简单 `=`。
> - Phase 1 的 RHS-complex 判断必须排在 bitfield/i64/FP 之前，逐字对齐 `codegen_x86.c:3190-3201`。
> - `i64_gen_assign`、`i64_gen_bf_assign`、`bi_gen_assign` 必须去 static 并加原型，否则 Phase 1 跨文件调用编译失败。
> - Phase 0 的 expected-fail 只放“今天就会失败”的 case；wide 位域/atomic FP 复合先进 xfail，Phase 2/5 再转 expected-fail；O 与 xfail 不重叠，XPASS 必须报错。
> - `setjmp` 野写 case 必须隔离（compile-only 或单 case QEMU），不能进批量执行。
> - `T_ASSIGN` 先用 host GCC UBSan 跑一遍；Phase 0 新 mismatch 必须 fix 或 issue+xfail；golden 只能显式 `--update-golden`。
> - **FP 公共类型 + 整数/位域/wide 左值**（如 `int x; x += 1.5`）：算术后必须 `cg_fp_convert(lhs 存储类型, common_ty)` 再 `cg_lv_store_int`；禁止 `cg_lv_store_fp`。这是 v2.2 漏掉、red-team 抓到的回归点。

## 0. 评审结论

- **v1**：方向对，但 7×5 handler 表过度设计；DIVMOD 分类、facade 双求值、wide 递归三个当场翻车点。
- **v2**：三个 P0 已修，轴改成“值表示 core × 目标 load/store”；仍有三类问题：
  1. Phase 1 路由漏 64 位标量和 complex RHS；
  2. atomic 校验过宽、wide 位域诊断条件错、narrow→wide load 契约缺失；
  3. CC.BIN 门禁阈值自相矛盾（+2% 超过硬限）。
- **三轮 verdict**：design-critic / feasibility “改一两处再做”；test “加一两项才放心”。本版按这些修正。

## 1. 目标与非目标

### 目标

1. 非 atomic 的 `ND_ASSIGN` 只有一个顶层入口。
2. `/=`、`%=` 的公共类型语义只有一处实现（按 `common_ty` 选 32/64/wide/FP/complex）。
3. 位域存回的扩宽 + `_Bool` 归一只有一处（`cg_lv_store_int`）。
4. 左值地址只求值一次；wide/complex/aggregate 也使用已保存地址。
5. 不支持的组合编译期明确诊断。
6. 不改 ABI、UMP1、运行时导出表。

### 非目标

- 不引入 IR/SSA/寄存器分配。
- 不统一值表示：EAX / EDX:EAX / ST0 / 地址。
- 不实现 `_Atomic` FP/complex/wide 复合赋值，也不实现 `*= /= %= <<= >>=`。
- 不重写 parser 类型系统。

## 2. 现状事实（以代码为准）

### 2.1 ND_ASSIGN 入口

| 位置 | 处理 |
|---|---|
| `codegen_x86.c:3147` atomic | 保留在 unified 之前 |
| `codegen_x86.c:3163` wide | unified 插在它之前 |
| `codegen_x86.c:3186` complex | unified 插在它之前 |
| `codegen_x86.c:3190-3201` complex RHS 早分派 | 统一后删除 |
| `codegen_x86.c:3323` `case ND_ASSIGN` | 改 unified |
| `codegen_i64.c:879` | 转发 unified |
| `codegen_fp.c:889` | 转发 unified |
| `codegen_fp.c:1881` | 转发 unified |
| `codegen_bitint.c:1119` | 转发 unified |
| `codegen_i64.c:780` atomic | 保留 |
| `codegen_x86.c:1530/1592` direct_rmw | 作为 unified 内部优化；`cg_gen_discard` 旁路 Phase 3 删除 |
| `asm_x86.c:4313/4321` | 通过子后端转发即可 |

验收不能写“全仓只有 `cg_gen_expr` 出现 ND_ASSIGN”；atomic、direct_rmw、parser 创建点都存在。

### 2.2 `assign_off` 现状

- complex 赋值：所有 op 有槽（`parser.c:4143-4146`）。
- 非 wide 简单 `=`：有槽（`parser.c:4160-4162`），包括直接局部。
- **普通复合赋值：没有槽**。
- **wide 简单 `=`：没有槽**。
- `alloc_temp` 永远返回负偏移；0 不是合法槽。

Phase 2 补：所有复合赋值 + wide 简单 `=`。`addr_off == 0` 是内部错误，不设栈回退。

### 2.3 值约定

| 类别 | 结果位置 | 注意 |
|---|---|---|
| 32-bit scalar | EAX | 存 `_Bool`/窄 `_BitInt` 前归一 |
| 64-bit / 8-byte enum / `_BitInt(33..64)` | EDX:EAX | 出口可能还要 `cg_bitint_norm` |
| FP | ST0 | store 必须保 ST0：`fp_store_keep_ecx` |
| wide | EAX = 地址 | 标量结果不是地址 |
| complex | EAX = 地址 | real 目标分支返回标量 |
| aggregate | EAX = 地址 | `cg_struct_assign` 只求值一次地址并存 `assign_off`，**不会二次求值** |
| 位域读 | unit 5..8 总是 EDX:EAX；unit 1..4 则看声明类型是否 `cg_i64_type` | `cg_bf_read_unit:2441-2472/2501-2508` |
| 位域写 | ECX=地址，EAX 或 EDX:EAX；unit 5..8 用 EDX:EAX | `cg_bf_store_unit:2511-2514` |

### 2.4 现有但本次不修的问题（Phase 0 建 xfail）

- `volatile` 的 `x += 0`/`x ^= 0` 被 `cg_direct_rmw` 的 noop 删除访问。
- `_Atomic float/double` 的 `+=` 走整数加；`_Atomic float/double` 的简单 `=` 可用，但 `_Atomic _Complex`/`_Atomic _BitInt(65)` 的 `=` 会把实部当整数写，必须拒绝。
- 32 位位域 `/=`/`%=` 遇到 `long long`/`_BitInt(33..64)` RHS 只做 32 位除法。
- 所有“声明类型是 wide `_BitInt`”的位域都被 parser 接受、后端误编译：`_BitInt(65) x:65` 和 `_BitInt(65) x:32` 的读路径都会在 `codegen_x86.c:3163` 被 `cc_bitint_wide(n->type)` 劫到 `cg_bi_gen_expr`，忽略 bit_offset/bit_width；写路径按整个 wide 对象落盘。**没有“<=64 读路径可用”这回事**，Phase 0 全部进 xfail，Phase 2 parser 拒绝。
- packed 位域 unit 3/5/6/7 的扩宽/归一在部分路径缺失。
- `w = setjmp(env)`/`z = setjmp(env)` 仍压栈；complex 槽在 `=` 分支实际未用。

这些写成 `c/tests/xfail/` 清单（issue ID、到期 phase、不得进 golden），Phase 0 的“绿”= 通过或预期 xfail。

## 3. 新架构

```
cg_gen_expr
  └─ ND_ASSIGN
       ├─ atomic -> cg_gen_atomic_assign          (特例，无 CgLvRef)
       └─ cg_gen_assign_unified
            ├─ cg_assign_plan()
            ├─ aggregate -> cg_gen_assign_legacy (只 =)
            ├─ complex   -> lower_complex
            ├─ wide      -> bi_gen_assign (legacy) / lower_wide
            └─ real/int  -> cg_assign_real
                 ├─ cg_lv_ref_init()
                 ├─ RHS complex -> cg_assign_complex_rhs
                 ├─ common_ty FP -> cg_assign_fp_core
                 ├─ common_ty wide -> cg_assign_wide_core
                 ├─ common_ty 64 -> cg_assign_i64_core
                 └─ common_ty 32 -> cg_assign_i32_core
```

轴是 **值表示 × 目标 load/store**，不是 `(LV, OP)` 表。三处唯一语义点：

1. `cg_emit_divmod_by_common_ty`：32/64/wide 除法；
2. `cg_lv_store_int`：位域扩宽 + `_Bool` 归一；
3. `cg_lv_ref_init`：地址只求值一次。

## 4. Plan

```c
typedef enum {
    CG_LV_SCALAR,
    CG_LV_BITFIELD,
    CG_LV_FP,
    CG_LV_WIDE,
    CG_LV_COMPLEX,
    CG_LV_AGGREGATE
} CgLvKind;

typedef enum {
    CG_OP_SIMPLE,
    CG_OP_TRUNC,
    CG_OP_DIVMOD,
    CG_OP_FP_ARITH,
    CG_OP_COMPLEX_ARITH
} CgOpClass;

typedef struct {
    CgLvKind lv;
    CgOpClass op;
    Type *common_ty;
    int is_pointer;
    int is_i64;        /* llong / 8-byte enum / _BitInt(33..64) */
    int scale_off;     /* VLA pointer stride */
    int bitfield_width;
    int is_wide_bitfield; /* 声明类型是 wide _BitInt；一律 parser 拒绝，不看宽度 */
} CgAssignPlan;
```

`CgRhsKind` 删除；RHS 种类在 plan 函数内局部判断，不进公开结构。

分类顺序：

```c
/* atomic 在 unified 之前单独校验，不进入 plan */
if (cg_bf_lvalue(n->lhs)) {
    lv = CG_LV_BITFIELD;
    is_wide_bitfield = cc_bitint_wide(m->type); /* 声明类型 wide，一律拒绝 */
} else if (cc_bitint_wide(lhs->type)) {
    lv = CG_LV_WIDE;
} else if (cg_cx_type(lhs->type)) {
    lv = CG_LV_COMPLEX;
} else if (type_is_aggregate(lhs->type)) {
    lv = CG_LV_AGGREGATE;
} else if (cg_fp_type(lhs->type)) {
    lv = CG_LV_FP;
} else {
    lv = CG_LV_SCALAR;
}

is_i64 = cg_i64_type(lhs->type) || (common_ty && cg_i64_type(common_ty));
scale_off = (is_pointer && lt->base && lt->base->kind == TY_ARRAY)
                ? lt->base->vla_size_off : 0;

if (n->op == OP_ASSIGN) {
    op = CG_OP_SIMPLE; common_ty = lhs->type;   /* cast_ty == NULL，例外 */
} else if (is_pointer && (n->op == OP_ADD_ASSIGN || n->op == OP_SUB_ASSIGN)) {
    op = CG_OP_TRUNC; common_ty = lt;           /* pointer 相加语义见 §6.1 */
} else if (n->op == OP_SHL_ASSIGN || n->op == OP_SHR_ASSIGN) {
    op = CG_OP_TRUNC; common_ty = n->cast_ty;   /* 提升后的 LHS，不是 usual_arith */
} else {
    common_ty = n->cast_ty;
    if (n->op == OP_DIV_ASSIGN || n->op == OP_MOD_ASSIGN) {
        if (cc_is_integer(common_ty)) op = CG_OP_DIVMOD;
        else if (cg_cx_type(common_ty)) op = CG_OP_COMPLEX_ARITH;
        else op = CG_OP_FP_ARITH;
    } else if (cg_cx_type(common_ty)) {
        op = CG_OP_COMPLEX_ARITH;
    } else if (cg_fp_type(common_ty)) {
        op = CG_OP_FP_ARITH;
    } else {
        op = CG_OP_TRUNC;
    }
}
```

**v1 错误**：先判 DIVMOD 再判 FP/complex，会拒绝 `double /=`/`complex /=`。v2.1 先算 `common_ty`。

### 4.1 校验

- atomic（unified 之外）：
  - 允许 `= += -= &= |= ^=`；值类型 1/2/4/8 字节整数/指针；
  - `float`/`double` 只允许简单 `=`（`_Atomic float f; f=1.0f;` 现状可用）；
  - **complex/wide/aggregate 任何 op 都报错**（`_Atomic _Complex`/`_Atomic _BitInt(65)` 的 `=` 目前会把实部当整数写，必须拒绝）；
  - FP/complex/wide 复合、`*= /= %= <<= >>=` 报错；`_Atomic _Complex`/`_Atomic _BitInt(65)` 对象目前可编译但错码，Phase 0 先 xfail，Phase 5 转 expected-fail；`_Atomic double dz; dz = z;` 是正向（取实部）。
- aggregate：只 `=`，兼容 aggregate/union；`cg_struct_assign` 已只求值一次，直接复用。
- bitfield：
  - **声明类型是 wide `_BitInt`：一律 parser 诊断**（不看 `bit_width`；`_BitInt(65) x:32` 也不行，因为读路径会忽略 bit_offset/bit_width）；
  - 声明类型是普通整数：支持，unit 1..8（含 packed 3/5/6/7）。
- DIVMOD：`common_ty` 必须整数。
- 移位：RHS 是计数，不是 common_ty；32/64/wide 三套机制。

## 5. CgLvRef

```c
typedef struct {
    Node *expr;
    Type *type;
    Member *member;
} CgLValue;

typedef struct {
    CgLValue lv;
    int addr_off;   /* 必须非 0 */
} CgLvRef;
```

- Phase 2 parser 分配：所有复合赋值 + wide 简单 `=`。
- `addr_off == 0` → `cg_err`，不设栈回退。
- `cg_lv_ref_init`：`cg_gen_addr` 一次，`mov [ebp+addr_off], eax`。
- aggregate 直接 `cg_gen_assign` 的 `assign_off` 路径；不需要新 `cg_struct_assign_addr`。
- atomic 不进 CgLvRef。

### 5.1 接口与契约

```c
void cg_lv_load_int(CgGen *g, const CgLvRef *ref, Type *as);
void cg_lv_store_int(CgGen *g, const CgLvRef *ref, Type *from);
void cg_lv_load_fp(CgGen *g, const CgLvRef *ref, Type *as);
void cg_lv_store_fp(CgGen *g, const CgLvRef *ref, Type *from);
```

- 标量 load：`cg_load`，再转 `as`；64 位需 EDX:EAX。
- 位域 load：`cg_bf_read_unit`（unit 5..8 总是 EDX:EAX），再转 `as`。
- **narrow LHS + wide common_ty**：不是“load wide 对象”，而是把标量/位域值用 `__bi_from_i64` 转成 wide 临时量；需要新 helper，不能误用 `cg_bi_load_addr_to_scalar`（那会按 wide 对象读 16 字节）。
- wide LHS：地址在 EAX，`cg_bi_load_addr_to_scalar` / `cg_bi_load_addr_to_fp`；store 用 `cg_bi_store_int_to_ptr` / `cg_bi_store_fp_to_ptr`。
- FP：
  - **标量**：`cg_fp_load_eax`，不能用整数 load 再转；
  - **位域**：先整数 load，再 `cg_fp_convert`；
  - **LHS 是 FP**：store 保 ST0，`fp_store_keep_ecx` 或新导出 `cg_fp_store_keep`；
  - **LHS 是整数/位域**：先 `cg_fp_convert(lhs 存储类型, as)` 截断/舍入，再 `cg_lv_store_int`；**不能** `cg_lv_store_fp`。
- `cg_lv_store_int(from)`：`from` 是已转好的目标存储类型（标量 LHS 类型 / 位域成员类型）；store 层负责 8 字节位域扩宽、`_Bool`、窄 `_BitInt` 归一。
- **wide 结果 → 窄 LHS**（`int i; i /= (unsigned _BitInt(65))y;`）：`__bi_divmod` 结果在 wide 临时量，必须先用 `cg_bi_to_scalar(result, lhs 类型)` 转回标量，再 `cg_lv_store_int`；不能把 wide `from` 直接交给 `store_int`。
- complex/aggregate 不走 load_int/store_int；用 `cg_lv_addr` + 对象 helper。

## 6. 各 core

### 6.1 `cg_assign_i32_core`

- common_ty 是 32 位整数/指针。
- pointer `+=`/`-=`：RHS 转 ptrdiff_t/int，乘 scale（VLA 用 `scale_off`），再与 old 相加；不能把 `common_ty` 当指针直接做算术。
- `cg_emit_binop` 只服务 32 位。

### 6.2 `cg_assign_i64_core`

- common_ty 是 llong/8-byte enum/`_BitInt(33..64)`。
- old/RHS 用 `cg_i64_eval_to` / `i64_binop_stack`；不能走 `cg_emit_binop`。
- 出口 `cg_bitint_norm` 只做一次。

### 6.3 `cg_assign_wide_core`

- common_ty 是 wide。
- old/RHS 转 wide；`__bi_*` 或 `__bi_divmod`。
- **narrow LHS**：先取标量值，再 `__bi_from_i64` 到临时量；不要按 wide 对象 load。
- `lower_wide` 的 `/=`/`%=` 也必须复用 `cg_emit_divmod_by_common_ty`，不能另写一份 `__bi_divmod`。

### 6.4 `cg_assign_fp_core`

- old/RHS 转 common_ty（float/double）；
- `+= -= *= /=`；
- 写回分两种：
  - **LHS 是 FP**：按 LHS 类型 round，`cg_lv_store_fp`（保 ST0 的接口）。
  - **LHS 是整数/位域/wide**（`x += 1.5`、`i /= 2.0`、`b += 1.5`、`_BitInt(65) w += 1.5`）：算术后先 `cg_fp_convert(lhs_storage_type, common_ty)`（wide 目标用 `__bi_from_f64`），再 `cg_lv_store_int` / `cg_bi_store_fp_to_ptr`。**禁止**把 FP 结果直接 `cg_lv_store_fp` 到整数对象——`fp_store_keep_ecx` 会对任何非 `TY_FLOAT` 目标发 `fst qword [ecx]`，写 8 字节或写 IEEE 位型。

### 6.5 `cg_assign_complex_rhs`

- RHS complex，LHS real/int/bitfield/wide/FP。
- `+= -= *=` 取实部；`/=` 必须完整复数除法 `lhs*re/(re²+im²)`。
- 只准用 `cg_lv_*` 写回，不自建地址。

### 6.6 `lower_wide` / `lower_complex`

- wide LHS：old/RHS 转 wide/complex/FP，归一化后地址 store。
- complex LHS：old/RHS 转公共 complex，`cx_binop_offsets`/`__rt_cdiv_*`。
- `/=`/`%=` 复用 §6.3 的 divmod core。

### 6.7 移位

32 位 `shl/sar`、64 位 `__ashldi3/__ashrdi3`、wide `__bi_shl/__bi_shr` 三套。RHS 是计数，不是 common_ty。

### 6.8 direct-local / direct-rmw

- 只能作为 core 内部优化；
- 加 `volatile` 守卫（noop 不能删 volatile 访问）；
- 只允许 RHS 标量且 common_ty 不是 wide/fp/complex；
- `cg_gen_discard` 旁路 Phase 3 删除或改成 `cg_gen_expr`。

## 7. 迁移

每个 Phase 拆 A（加新路径）→ B（切 dispatch）→ C（单独删旧代码）；B/C 输出逐字节相同。

### Phase 0：测试资产（不动编译器）

- `c/tests/symm_matrix.py`：fail-closed（pipefail、diff -u、exit 1）、行数/首尾 ID/超时/UBSan、`-O0/-O1` 双跑、稳定 ID、golden；从当前 `rt/` 重编 obj，不依赖 `/tmp`。
- `c/tests/T_ASSIGN.C`：赋值表达式的值、嵌套、`*p++`/`a[i++]`、volatile、`_Bool`/enum/pointer、VLA/setjmp、位域 1..64/unit 1..8（packed 3/5/6/7）、wide 2..256、FP/complex 特殊值；失败打印 `FAIL:<id>`。
- `c/tests/expected_fail/`：**只放今天就会失败的 case**：atomic `*= /= %= <<= >>=`、aggregate `+=`、pointer `*=`、FP `%=`。
- `c/tests/xfail/`：§2.4 已知问题（wide 声明类型位域、atomic FP/complex/wide 复合、`_Atomic _Complex/_BitInt(65)` 简单 `=`、volatile noop、32 位位域 + long long RHS divmod、wide/complex setjmp）。xfail 与 expected-fail 不重叠；同一 case 只能归一类；XPASS 必须报错。Phase 2/5 修好后把对应项转为 expected-fail 或删除。
- xfail 条目按 `(case_id, opt)` 记录：`volatile noop` 只在 -O1 出现且值语义看不出来，必须用 host 侧 asm 断言 RMW 指令存在；若无法自动观测就标 compile-only/manual，不能放进普通 XPASS 门禁。
- `setjmp` 野写 case 必须**隔离执行**：compile-only，或每个 case 单独一次 QEMU（带超时），不能进批量 guest 进程。
- `T_ASSIGN` 先用 host GCC `-fsanitize=undefined -fno-sanitize-recover=all` 跑一遍，确认基线值不是 UB 产物；signed `_BitInt` 运算加范围 guard。guest 版沿用 `minios.h`，host 版用同一 case 表的 `T_ASSIGN_HOST` shim（`printf`/`exit`），不能只跑其一。
- QEMU 自校验：UMP1 + inject + `MATRIX:ASSIGN:PASS`；**新增** `M13.C`（仓库当前没有，guest E2E 源只到 M11.C/C23.C），由 CC.BIN 编译执行；QEMU `-O1` 子集至少含 direct-rmw/volatile/副作用用例。
- Phase 0 完成条件：0 个非预期 diff；新发现的 mismatch 必须 fix，或 issue+xfail（注明到期 phase）；golden 只能 `--update-golden` 显式更新并 review。
- 尺寸基线：CC.BIN 517,104 / 524,288；rt_blob 55,952 / 65,536；kernel 168,304 / 262,144；image 1,474,560。

### Phase 1：Facade（不引入 CgLvRef）

按以下顺序调旧函数，**必须与当前 `cg_gen_expr` 的劫持顺序一致**：

```
if wide LHS:            bi_gen_assign
elif complex LHS:       cg_cx_gen_assign
elif RHS complex:       bitfield ? cg_cx_gen_bf_assign
                                  : cg_cx_gen_assign
elif bitfield:          cg_i64_type(lhs->type) ? i64_gen_bf_assign
                                                : cg_gen_bf_assign32
elif cg_i64_type(lhs->type): i64_gen_assign
elif cg_fp_type(lhs->type):  cg_fp_gen_assign
else:                   cg_gen_assign
```

关键点：**RHS complex 必须排在 bitfield/i64/FP 之前**，否则 `double d; d = z`、`int b:8; b = z` 会走没有 complex 分支的旧函数，把地址当值。wide LHS 仍排在 RHS complex 之前，因为当前代码在 `cg_gen_expr:3163` 就是这么劫持的；wide 的 complex RHS 由 `bi_gen_assign` 内部处理。

- `i64_gen_assign`、`i64_gen_bf_assign`、`bi_gen_assign` 去 static，并在 `codegen_internal.h` 加原型；否则 unified 在 `codegen_x86.c` 里跨文件调用会编译失败。
- `cg_gen_assign:1960` 改为 `bi_gen_assign` 或删除 wide 分支，防递归。
- 不调用 `cg_lv_ref_init`。
- 行为不变：矩阵/QEMU/CC.BIN 与 Phase 0 相同；CC.BIN ≤ 520,192。

### Phase 2：槽 + CgLvRef + `/=`、`%=`

- parser 补所有复合 + wide 简单 `=` 的槽；`addr_off==0` 报错。
- `cg_lv_*`、`cg_bi_load_addr_to_scalar`、`cg_bi_store_int_to_ptr`、narrow→wide helper。
- `cg_emit_divmod_by_common_ty`：32 `idiv`、64 `__divdi3/__udivdi3`、wide `__bi_divmod`。
- 位域：32 + `long long`/`_BitInt(33..64)` RHS、64 + wide RHS、packed 3/5/6/7、8 字节 EDX:EAX。
- parser 对所有“声明类型是 wide `_BitInt`”的位域报错（不看宽度）。
- 删除 x86/i64/bitfield 的 divmod 特判。

### Phase 3：scalar/bitfield 其它 op

- simple/trunc；`_Bool`/enum/pointer/VLA/volatile；`cg_direct_rmw` 加守卫；删除 `cg_gen_discard` 旁路。

### Phase 4：FP

- `cg_assign_fp_core`、complex RHS 的 FP 目标；导出保 ST0 store；NaN/Inf/-0/subnormal/FLT_EVAL_METHOD。
- **整数/位域/wide LHS + FP RHS**：`int i=1; i+=1.5`（2）、`long long x=1; x+=1.5`（2）、`int b:8=1; b+=1.5`（2）、`_BitInt(65) w=1; w+=1.5`（2）、`i/=2.0`（0）；断言走 `cg_fp_convert` + `cg_lv_store_int`，不是 `cg_lv_store_fp`。

### Phase 5：wide / complex / atomic / aggregate

- wide/complex core、atomic 校验、aggregate 复用 `cg_struct_assign`。
- 删除旧 helper。

### Phase 6：清理

- 删除顶层 `cg_gen_assign`/`i64_gen_assign` 与子后端 `case ND_ASSIGN`。
- 静态检查：“除 atomic 与 -O1 direct-local/direct-rmw 外，ND_ASSIGN 只经 unified”。
- 更新 `docs/CODE_MAP.md`。

## 8. 门禁

### G-fast

- `python c/build_c.py`
- `build_minicc.py --test-frontend`
- `minicc_test.py --host-only`
- `symm_matrix.py --host --golden --opt -O0 --opt -O1`
- `expected_fail_test.py`
- 尺寸：所有 commit `CC.BIN <= min(524,288, 520,192)`；A/B 共存阶段也按 520,192，超了就把 slice 再拆小，不允许用 +2% 突破硬限。

### G-full

G-fast + `minicc_test.py` 全量（guest E2E）+ `symm_matrix.py --qemu` + `bootstrap_stage2/3` + `kernel_minicc_test` + `smoke_test.py` + `asm_diff_test.py --no-guest` + QEMU `-O1` 子集。

`bootstrap_stage2` 已随 3.5 MiB UMP1 窗口（`0x400000..0x780000`）通过。`bootstrap_stage3` 仍是 **XF-BOOTSTRAP-002**：13 份 stripped source + headers + `RT_BLOB` + `CC2.UMPZ` 约 1.27 MB，超过 1,011,712 B 的 MiniFS；这是存储/压缩问题，不是赋值重构引入的。Phase 0/1 继续运行 stage3 并期望该已知失败，**不阻塞**赋值重构；单独的 MiniFS/minification 任务修好后再转为硬门禁。

### G-server

mirror push 后，服务器 `symm_matrix.py --host --oracle gcc16 --opt -O0 --opt -O1` + UBSan；日志记录 `repo HEAD`/`src+rt` hash；失败写 `bugs/symm_<sha>.log` 并暂停 promote。

### 测试维度

- 赋值表达式的值、嵌套、返回值位置；`*p++`/`a[i++]` 只求值一次。
- volatile、`_Bool`、enum（含 64 位底层）、pointer、VLA、setjmp/longjmp。
- 位域 1..64、基类型、unit 1..8、packed 3/5/6/7、相邻 canary、全部 ops。
- wide 2..256、signed/unsigned、全部 ops。
- FP/complex 特殊值；real/complex 目标。
- atomic 正向 + 负向；aggregates。
- `-O0`/`-O1`；UBSan；`FLT_EVAL_METHOD=0` oracle（GCC `-mfpmath=sse -msse2` 或 `volatile` 落盘）。

### 验收

- 矩阵恰好 N 行、首尾 ID、exit 0、无 stderr/UBSan、与 golden 一致。
- allowlist 只允许 `FLT_EVAL_METHOD`/NaN payload/实现定义项，逐 case 记录。
- QEMU `MATRIX:ASSIGN:PASS` + 现有 PASS token + guest M13。
- `image == 1,474,560`、`kernel ≤ 262,144`、`CC.BIN ≤ 524,288`；所有 commit ≤ 520,192。
- 静态：`op_ty = cg_i64_type(cast_ty)?...` 0 处；atomic/direct-rmw 外无 ND_ASSIGN 旁路；没有空 handler。
- mirror `src/rt/test_frontend.c` 一致；standalone build 全绿；server SHA 与矩阵日志一致。

## 9. 风险

1. **CC.BIN 余量**：517,104 / 524,288，只剩 7,184 B；A/B 共存阶段最危险。
2. **帧增长**：每个复合赋值 +4B；64KB 用户栈。
3. **packed 位域 3/5/6/7**。
4. **32 位位域 + `long long` RHS**。
5. **`_Atomic float +=`**：只加诊断，不实现。
6. **volatile + direct_rmw noop**。
7. **wide/complex 简单 `=` 的 setjmp**。
8. **-O1**：QEMU 之前不跑，必须补。
9. **回归面**：13 个旧 assign 函数、9 个分发点。

## 10. 已决定

1. `assign_off`：所有 `=` + 所有复合都分配；不做 parser 按类型裁剪。
2. `_Atomic`：整数/指针允许 `= += -= &= |= ^=`；`float`/`double` 只允许简单 `=`；complex/wide/aggregate 任何 op 都报错；不实现 CAS。
3. 矩阵：`c/tests/`，fail-closed，golden + server GCC16 + QEMU 自校验；普通 CI 用 golden（装 gcc-multilib），无 GCC16 差分。
4. 旧函数 Phase 6 直接删，无 wrapper。
5. 抽象：值 core × 目标 load/store，不铺 handler 表。
6. Phase 1 不引入 `CgLvRef`；按 §7 的 64 位/complex 路由调旧函数。
7. CC.BIN 所有 commit 硬门禁 520,192，永不超过 524,288。
8. 矩阵部署：ostest `c/tests`；服务器 `minicc-ai-toy` 需显式部署 `symm_matrix.py` + golden，并校验 src/rt SHA。
9. FP 公共类型 + 整数/位域/wide 左值：算术后 `cg_fp_convert(lhs 存储类型, common_ty)` 再 `cg_lv_store_int`；禁止 `cg_lv_store_fp`。

## 11. 评审循环结果

第四轮（v2.3）四路全部 GO：

- design-critic：**GO**——Phase 1 路由与现状逐支对齐；只剩 volatile xfail 观测方式（已写成 asm 断言）和 atomic 台账（已改）两条 P1/P2。
- feasibility：**GO**——三 P0 与 narrow→wide、struct assign、CC.BIN 事实均成立；只剩 `M13.C` 需新增（已写明）和 atomic 台账（已改）两条 P2。
- test：**GO**——Phase 0 资产闭合；剩 `T_ASSIGN_HOST` shim、volatile xfail 可观测性两条 P0 执行细节（已写进 §7）。
- red-team：**GO**——原三条 P0 全修；新发现的 FP 公共类型 + 整数左值已修；无新的非 §2.4 错误场景。

**退出条件满足**：四路 GO，剩余均为 P1/P2 执行细节，不阻塞 Phase 0。评审循环关闭。

下一步：只做 Phase 0（`symm_matrix.py`、`T_ASSIGN`、expected-fail/xfail、QEMU 自校验、尺寸基线），不碰编译器代码。Phase 0 完成并冻结 golden 后，再进 Phase 1。
