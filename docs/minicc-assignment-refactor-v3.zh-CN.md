# MiniCC assignment refactor v3 - residual closure design

> 状态：设计稿，未改代码。
> v2.3 / Phase 0-6 已完成：非 atomic `ND_ASSIGN` 已统一入口，FP/divmod/位域
> FP/complex 的重复实现已删除。v3 只处理剩余的类型专用路径，不再大改。

## 1. 背景与判断

v2.3 完成后，`cg_gen_assign_unified` 是唯一顶层入口；剩下的不是“重复语义”，
而是几类**按类型/宽度保留的核心**：

| 残留 | 位置 | 现状 |
|---|---|---|
| `char`/`short`/`_Bool` 非 direct-local 标量 | `cg_gen_assign` | 旧 1/2 字节 load/store 形状 |
| pointer `+=`/`-=`、VLA stride | `cg_gen_assign` | `scale`/`scale_off` 逻辑 |
| wide `_BitInt` LHS | `bi_gen_assign` | 已用 `assign_off`，单一 core |
| complex LHS | `cg_cx_gen_assign` | 已用 `assign_off`，单一 core |
| 64 位位域移位 | `i64_gen_bf_assign` | 旧 `i64_binop_stack` 路径 |
| aggregate | `cg_struct_assign` | 地址只求值一次，字节拷贝 |

v3 的原则：

1. **只删除重复语义，不为了“统一”重写单一 core。**
2. **不为 CgLvRef 而 CgLvRef**；wide/complex 的 `assign_off` 已经满足单次求值。
3. **尺寸优先**：CC.BIN 只剩约 1.9 KB 余量，任何新增都要有对应删除。
4. **测试形状与语义分开**：M18 的 opcode 形状检查不应阻止语义正确的迁移。

## 2. 工作项

### 2.1 标量宽度核心（P1）

现状：

- `CgLvRef` 已支持 1/2/4/8 字节 `cg_lv_load_int` / `cg_lv_store_int`。
- 新标量 core 只接 `lt->size == 4`；`char/short/_Bool` 非 direct-local 仍走
  `cg_gen_assign`。
- `cg_gen_i32_binop_lv` 本身与宽度无关；B 步实质是把 `lt->size == 4` 的
  guard 放宽，**必须保留现有的 rt/cast_ty 排除**（wide RHS 仍走
  `cg_bi_to_scalar`，否则 `char c; _BitInt(65) w; c = w;` 会把地址当值）。

只有一条 M18 形状会变：

- `p_byte_load_ecx = {0F BE 01}`，来自 `addc(char *p)` 的非 direct-local
  byte load；`cg_lv_load_int` 经 `cg_lv_addr` 用 EAX 基址（`0F BE 00`）。
- `88 45` / `66 89 45` 来自 `st1()` 的 **direct-local** 局部，B 步保留
  `cg_direct_xfer` 快路径，这两条形状不会变，**必须保留对应断言**。

测试策略：

- `test_frontend.c` 是**编译期文本断言**，不能放执行型 canary。
- `buf_has` 是整段 `.text` 子串搜索；`ld()` 已经产生 `0F BE 00`，所以
  **不能**把 `p_byte_load_ecx` 直接换成全局 `p_byte_load`（会恒真）。
  必须二选一：
  - 单独 `make_cc + 只含 addc 的源 + cg_generate`，断言有 `0F BE 00`、
    无 `0F BE 01`；或
  - 用 `cc_find_global("addc")` + `cg_find_sym()` 取函数 off/size，
    在区间内断言。
- 1/2 字节 store 宽度断言（`p_byte_store`/`p_word_store`）保留；它们来自
  `st1()` 的 direct-local，B 步保留快路径，不会变。
- load 宽度只能靠形状断言（canary 测不到“读宽了但低字节碰巧对”）；
  signed/unsigned/16 位分别用 `0F BE/0F B6/0F BF/0F B7` 断言。
- 执行侧 canary（相邻 char/short 对象、写后读、volatile 单次访问）放到
  `symm_matrix.py` 的 case 行内（不能新增输出行，否则 `check_output`
  行数校验会红）；`T_ASSIGN` 只覆盖 -O0，不能单独当 -O1 门禁。
- `asm_diff_test.py --no-guest` 是汇编语料编码差分，不编译 C 赋值语句，
  **不能**替代 C codegen 形状/语义门禁。

**A/B 提交耦合**：A 阶段只能“先加新断言并保留旧 ECX 断言”，等 B 切换后
再删旧断言；或者 A+B 同一个 commit。不能出现“A 只改期望、代码还没改”
的中间红状态。

验收：

- `int8/uint8/int16/uint16/_Bool` 的 `= += -= *= /= %= &= |= ^= <<= >>=`。
- global、array、pointer deref 左值。
- -O1 直接局部形状仍绿；仅非 direct-local byte-load 基址形状放宽。


### 2.2 pointer / VLA（P1）

现状：`cg_gen_assign` 里 `scale`/`scale_off` 与普通算术混在一起。

设计：新增 `cg_gen_pointer_ref`：

```
if (cg_direct_rmw(g, n, 1)) return;   /* 保留直接局部 + 纯 RHS 的 -O1 折叠 */
Type *base = lt->base;
int scale = (base && base->size > 0) ? base->size : 1;  /* void* / incomplete */
int scale_off = (base && base->is_vla) ? base->vla_size_off : 0;
/* RHS: do not use n->cast_ty (parser sets it to the pointer type) */
if rhs type is wide _BitInt: cg_bi_to_scalar(rhs, lt)   /* low bits in EAX */
else if rhs type is i64:     cg_i64_eval_any(rhs)       /* low 32 in EAX */
else:                        cg_gen_expr(rhs) + cg_convert_to(ptrdiff_t, rhs type)
stride = scale_off ? load [ebp+scale_off] : scale
addr = cg_lv_load_int(ref, lt)   /* 指针值，不是 cg_lv_addr 的对象地址 */
addr += rhs * stride（-= 取负；scale_off 优先）
store pointer
```

- 只处理 `OP_ADD_ASSIGN` / `OP_SUB_ASSIGN`；`*= /=` 仍在 parser 拒绝。
- `scale_off` 来自 **`lt->base->vla_size_off`**，不是 `n->scale_off`；
  `n->scale_off` 是指针表达式节点的字段，ND_ASSIGN 上恒为 0。
- `base->size == 0`（`void*`、函数指针、不完整数组）必须退化为 stride 1，
  不能乘 0；这是现有 pointer 分支的行为，新 core 必须保留。
- 结果按 pointer 留在 EAX。
- `nullptr`/`void*` 的算术仍按现有 parser 规则；不完整类型建议 parser 诊断（P2）。

### 2.3 wide / complex LHS：保留类型 core（P2）

- `bi_gen_assign` 和 `cg_cx_gen_assign` 的复合赋值已把地址放进 `assign_off`；
  但 `=` 分支仍是 `cg_gen_addr -> push -> eval -> pop`（`bi_gen_assign`
  和 `cg_cx_gen_assign` 都是），所以 **wide/complex 简单 `=` 的 setjmp
  xfail 仍在**，v3 不修。
- `cg_cx_gen_assign` 的 real/integer 目标块是 **活代码**：unified 把非位域的
  complex RHS 直接路由给它，`double d; d += z;`、`long long x; x *= z;`、
  `int i; i /= z;` 都依赖它。**不要删这段分支。**
- `bi_gen_assign` 的 wide-LHS divmod 也是活的；unified 只把“窄左值 + wide
  公共类型”接走，wide LHS 仍走它。
- v3 只做：
  - 确认 `ND_ASSIGN` 不会绕过 `cg_gen_assign_unified`；
  - 在 `CODE_MAP` 标注它们是“类型 core”，不是第二入口；
  - **不做**“删除已被统一入口覆盖的死分支”这种危险清理。

### 2.4 64 位位域移位（P3，保持不变）

- 现状实测正确：40 位位域 `<<=`/`>>=` 的符号扩展、`__ashldi3`/`__ashrdi3`、
  40 位掩码、回读都正常。
- `i64_binop_stack` 的约定是“左值对在栈上、计数只在 EAX”；若为了尺寸把它
  并进 `cg_gen_bf_i64_binop_ref`，必须原样保留这个约定，否则栈错位 4 字节。
- **v3 不做这项**：纯尺寸优化，风险/收益不划算；保留 `i64_gen_bf_assign`
  作为类型 core。

### 2.5 aggregate（P3）

- `cg_struct_assign` 已有 `assign_off` 单次求值，不需要 `CgLvRef`。
- v3 只补：
  - `a = b = c`、`(a = b).x`、volatile struct、union、含位域/wide 的 struct。
  - 负向：`struct +=`、数组赋值。

### 2.6 stage3 自举容量（独立项目）

`XF-BOOTSTRAP-002` 不是赋值问题：stage3 需要约 1.27 MB 的 source/header/RT/CC2，
超过 1,011,712 B MiniFS。v3 只记录，不混入赋值重构。可选方向：

1. 源文件更强的 token-preserving minify；
2. 分两次启动，第一次编译一半、第二次链接；
3. 把只读源放到第二张 floppy/ISO；
4. 缩小 `RT_EMBED.H` 或按需生成。

## 3. 测试与门禁

### 新增矩阵维度

- 标量宽度：1/2/4/8 字节 + `_Bool` + enum 32/64。
- 左值种类：global、array、`*p`、`*p++`、`a[i++]`。
- **char/short 必须放非 direct-local 左值**（global / `*p` / `a[i]`）；
  direct-local 仍走旧快路径，碰不到新 core。
- pointer：`p += n`、`p -= n`、`p += 1LL`、`p += (_BitInt(65))w`、
  VLA `p += n`、`p = q`；RHS 必须是变量（`long long q=1; _BitInt(65) w=3;`），
  常量测不到 `cg_bi_to_scalar`/`cg_i64_eval_any` 的 load 路径。
- pointer 打印 `(long)(p - base)`，不打印原始指针；数组至少 8 元素，
  避免 UBSan 的越界指针算术。
- pointer op 只允许 `=`/`+=`/`-=`，RHS 只允许整数；需要新的
  `valid(lid, op, rid)` 谓词，不能只过滤 `%=`。
- 新 LHSS/RHS 追加到列表末尾，保持 `c%04d` ID 和 971 基线不变；
  新增 ID 从 `c0972` 起，golden 必须用 GCC16 oracle 重新生成。
- wide/complex：所有 op、嵌套赋值、赋值表达式的值。
- 位域：宽度 1..64、unit 1..8、packed 3/5/6/7、64 位移位。
- aggregate：链式赋值、成员访问、union、volatile。

### 门禁

- 971 例矩阵保持 0 diff；新增组从 `c0972` 起，不能重排旧 ID。
- host `-O0/-O1` + GCC16 oracle 在 **Linux/服务器/WSL** 跑：
  `symm_matrix.py --minicc ... --oracle gcc-16 --opt -O0 --opt -O1`；
  脚本没有 `--host` 参数，Windows 本机也没有 32 位 gcc 链接链。
- QEMU 自校验矩阵只按 **-O0** 编 UMP1，不能当 -O1 门禁；-O1 由 host oracle
  覆盖。
- 每次新增/修改矩阵都要 `--update-golden` 并 review；`check_output` 要求
  行数、首尾 ID、`MATRIX-COUNT` 精确匹配，canary 必须并入 case 行，
  不能新增输出行。
- QEMU 自校验矩阵、`T_ASSIGN`、30 个 host 用例。
- stage2、kernel_minicc、build_c、smoke。
- CC.BIN 每个 commit ≤ 520,192；超过就删旧分支或拆 slice。

### M18 策略

只调整 **`p_byte_load_ecx` 这一条**：

- 它是非 direct-local `addc(char *p)` 的 byte load 基址形状（ECX → EAX 是
  寄存器分配细节）；
- 在 `test_frontend.c` 里替换为一条**隔离到 `addc` 的 EAX 基址 byte-load
  形状断言**（独立 TU 或函数区间；不要用全局 `buf_has`，会与 `ld()` 的
  `0F BE 00` 混淆而恒真）；
- 执行型 canary（相邻对象、写后读、volatile）放到 `symm_matrix.py` 的
  case 行内；`T_ASSIGN` 只能覆盖 -O0；
- A 先加新断言并保留旧 ECX 断言，B 切换后再删旧断言，或 A+B 同一 commit；
- 保留 `p_store`/`p_rmw`/`p_inc`/`p_byte_store`/`p_word_store` 等
  direct-local 形状检查；
- 不用 `asm_diff_test.py --no-guest` 替代 C codegen 检查：它只比较汇编语料
  的编码，不编译赋值语句。

## 4. 迁移顺序

| 阶段 | 内容 | 删除 |
|---|---|---|
| A | 更新 M18 ECX-base 一条 + 加宽度/pointer 矩阵 | 无 |
| B | `cg_gen_scalar_ref` 放宽到 1/2 字节；direct-local 仍走快速路径 | 无独立 1/2 分支可删；只去掉宽度 guard |
| C | `cg_gen_pointer_ref` + VLA stride；core 内先调 `cg_direct_rmw` 保留 -O1 折叠 | 提取后删 `cg_gen_assign` 的 pointer-only 块 |
| D | 64 位位域移位：**保持现状**，不做 | 无 |
| E | 把 `cg_gen_assign` 明确标为“direct-local 快路径 + aggregate + 标量残余”的 dispatcher；更新 CODE_MAP | 不删除该函数；只删确认无调用者的旧分支 |

补充：

- **A/B 必须同 commit 或 A 先加新断言、保留旧 ECX 断言**；不能先改期望再改代码。
- B 只改 `codegen_x86.c` 的 `lt->size == 4` guard（放宽到 1/2/4），
  `rt`/`cast_ty` 排除和 direct-local guard 原样保留；`cg_load_base`/
  `cg_store_ecx`/`cg_convert_to` 已覆盖 1/2 字节。
- C 只处理 `OP_ADD_ASSIGN`/`OP_SUB_ASSIGN`；`OP_ASSIGN` 指针简单赋值不走
  该 core。旧指针值要跨 RHS 求值保存，使用 `cg_emit_binop(..., ptr_lhs=1)`
  处理 `-=`/scale_off；`cg_direct_rmw` 返回 0 前不发射字节，先调安全。

每步 A（加新路径）→ B（切换）→ C（删旧代码），矩阵/QEMU/stage2 绿后才删。

进度：A+B 已落地（`44d8274`，见 `c/tests/PHASE_AB.md`）；C 已落地（见
`c/tests/PHASE_C.md`，指针 `+=`/`-=` 独立 core，旧 pointer 残余已删）；
D 按设计跳过；E 仅剩注释/CODE_MAP 维护。

## 5. 决策（不再问用户）

1. wide/complex LHS **保留类型 core**，不强行 `CgLvRef`；`=` 的 setjmp
   xfail 本版不修。
2. `char/short/_Bool` 迁移，但 direct-local 快速路径保留；M18 只放宽
   `p_byte_load_ecx` 一条，保留 store 宽度断言并加 canary。
3. pointer/VLA 单独 core，RHS 显式按 `ptrdiff_t`；VLA 用
   `lt->base->vla_size_off`；`base->size == 0` 时 stride 退化为 1；
   core 内先调 `cg_direct_rmw` 保留 direct-local + 纯 RHS 的 -O1 折叠；
   旧值用 `cg_lv_load_int(ref, lt)` 读指针值，不是 `cg_lv_addr`。
4. 64 位位域移位**保持现状**，不做纯尺寸重写。
5. stage3 容量问题独立处理，不阻塞赋值重构。
6. 每步 CC.BIN ≤520,192；超限先删确认无用的旧分支。
7. `cg_gen_assign` 保留为 direct-local 快路径 + aggregate + 标量残余
   dispatcher，不承诺删除；CODE_MAP 标注它。

## 6. 风险

- **M18 形状测试**：只放宽非 direct-local byte-load 的基址寄存器；保留
  store 宽度检查，并补相邻对象 canary。`asm_diff_test.py` 是汇编语料
  编码差分，不能替代 C codegen 形状/语义门禁。
- **pointer/VLA**：VLA stride 槽在 `lt->base->vla_size_off`，不是
  `n->scale_off`；`base->size == 0` 时 stride 必须退化为 1，不能乘 0；
  core 内先调 `cg_direct_rmw`，否则 direct-local + 纯 RHS 的 -O1 折叠会丢；
  旧值用 `cg_lv_load_int(ref, lt)` 读指针值，不是 `cg_lv_addr`。
- **尺寸**：1/2 字节 core 和 pointer core 都会增代码；必须按阶段只删
  确认无调用者的旧分支。
- **wide/complex**：保留 type core 是有意决定，不是遗漏；在 CODE_MAP
  标注。`cg_cx_gen_assign` 的 real/integer 目标块是活代码，不能删。

---

v3 只做“残余收尾”，不再改变已稳定的统一入口和 divmod/FP core。
