# MiniCC 云端 fuzzer 检查（2026-12-29）：复数 runtime 与 complex×real

## 服务器状态

- `minicc-fuzzer.service` active；镜像仓在 `9b51ecc`（本轮修复前的镜像 main）。
- `bugs/` 里累积了 274 个 `.log`：`checksum-mismatch` 264、`rt-mismatch` 7、
  `compile-error` 2、`libfuzzer-oom` 1；最新摘要的当前周期报 `checksum-mismatch` 2 个签名
  （c23 O0/O1），另有 6 个 minimized 文件。日志数多是因为 daemon 只在 commit 变化时才归档清空
  `bugs/`，不是当前周期 264 个独立 bug。
- 所有新 mismatch 都来自 c23 compositional 引擎生成的程序，含 `_Complex` 运算，
  且 MiniCC 与 gcc 都 exit 0、只 checksum 不同。

## 找到并修复的 MiniCC 问题

### 1. 复数乘/除 runtime 不符合 C23 Annex G，且 float 用了 double 中间精度

`c/minicc/rt/rt_complex.c` 旧实现：

- `__rt_cmul_f` / `__rt_cdiv_f` 都用 double 的 `cx_mul` / `cx_div` 计算再 cast 回 float，
  对普通有限值就会和 GCC SSE 的 float 精度结果差 1 ULP（例：`float _Complex` 经
  `(-3+1.75i)` 等乘法后虚部 `D122C24F` vs GCC `D122C250`）。
- `cx_mul` 只是 `a*c-b*d` 和 `a*d+b*c`，没有在结果为 NaN+iNaN 时按 Annex G 做无限/NaN
  恢复；例：`(-inf - 0i) * (-58.125 + 0i)` 的虚部在 GCC 是 0，MiniCC 曾产生 NaN。
- `__rt_cdiv_f` 旧 `cx_div` 用 Smith 缩放，而 i386 GCC `__divsc3` 在硬件 double 可用时用
  double 简单公式；`__divdc3` 用 2021 后的比例缩放算法（RBIG/RMIN/RMIN2/RMINSCAL/RMAX2）。

已按 GCC/libgcc 的语义重写：

- `cx_mul`（double）和新的 `cx_mulf`（float）都实现 Annex G 的 NaN/infinity recovery。
- `cx_div`（double）实现 libgcc 的缩放比例复数除法（含 subnormal ratio 分支与 Annex G recovery）。
- `__rt_cmul_f` / `__rt_cdiv_f` 使用 float 精度乘法；float 除法按 GCC i386 libgcc 的
  double 精度简单公式计算后一次舍入到 float，再用原始 float 操作数做 recovery。

验证（服务器 32-bit gcc-16 oracle）：旧 probe 的输出变为与 gcc 完全一致；8 个近期失败的
c23 seed 中 seed 790650535 直接由该修复转 MATCH（其余仍受下面第 2 个问题影响）。

### 2. MiniCC 的 complex × real 代码生成把实数操作数转成 complex 再走完整复数乘法

C 标准里 `float _Complex * double` 的结果类型是 `double _Complex`，但 GCC 对"一个操作数是
实数类型"的乘法按分量缩放处理：`(a+bi) * s = (a*s) + (bi*s)`，不会引入 `a*0` 的 NaN。
MiniCC 的 `cx_gen_bin` 一律把实数 RHS cast 成虚部为 +0 的 complex 再调 `__rt_cmul_*`，
当复数的实部是 infinity 时，`inf * +0` 产生 NaN，和 GCC 不一致。

例：`(-inf - 0i) * (-58.125)` 的 `float _Complex` 结果：

| | real | imag |
|---|---|---|
| GCC `-O0 -msse2 -mfpmath=sse` | `7F800000` (+inf) | `00000000` (+0) |
| MiniCC（修复前） | `7F800000` | `FFC00000` (NaN) |

修复（`c/minicc/src/codegen_fp.c`）：

- `cx_gen_bin` 在 `OP_MUL` 且恰有一个操作数是 real（非 complex）类型时，不再调
  `__rt_cmul`；把 complex 操作数按结果类型转换后，在 x87 上按分量乘以实数标量
  （`cx_mul_real_offsets`，使用 float/double 对应的 `fmul` 宽度）。
- 复数复合赋值 `z *= real_expr` 走同样的分量缩放；`z +=/ -= complex` 与
  complex×complex 仍走原 `cx_binop_offsets`（此时用 Annex G 的 runtime helper）。
- 显式 `complex` 类型、虚部为 0 的操作数仍走完整复数乘法（与 GCC 对显式 complex 的
  NaN 结果一致，GCC 也是 `7F800000, FFC00000`）。

验证：上述小 probe 修复后 mini 与 gcc 八项全同。重跑原来仍有差异的 5 个 c23 seed
（1860107261、1059335685、182573825、1013194799、790650535），在"新 host compiler
编译的对象 + 新 rt_complex.o"下 checksum 全部与 gcc SSE 相同。

### 3. 已确认的 false positive / 未归因样本

- `minimized_checksum-mismatch_c23-O0_seed989146750.c` 里有
  `struct Guard_St_8 gw_89; h = mc_bytes(h, gw_89.post, sizeof(gw_89.post));` ——
  读未初始化局部 struct 成员，输出取决于编译器栈布局；是 UB（cvise 最小化可能引入或原生成器
  的 guard 未初值），不能当作 MiniCC 错编译证据。
- `minimized_checksum-mismatch_c23-O0_seed1507406977.c` 的差异已定位到
  `v6 *= (CMPLXF(...))` 后 NaN/Inf 的 Annex G 语义，修复后与 gcc 匹配。
- 旧周期里还有 `rt-mismatch` 7 个、`compile-error` 2 个；本轮未重新归因（`bugs/` 已被
  daemon 在新 commit 上清空）。后续 fuzzer 周期继续观察。

## 影响文件（主仓）

- `c/minicc/rt/rt_complex.c`：Annex G 乘除算法。
- `c/minicc/src/codegen_fp.c`：complex×real 分量缩放 codegen。
- `c/minicc/src/builtin_inc.c`：仅把内置头 `hdr_minios` / `hdr_stdbit` / `hdr_tgmath`
  去注释/空行（同时为了让加入线程 runtime 后的 CC.BIN 回到 512 KiB 限额内；正式 headers 不改）。

镜像仓需同步上述 `rt_complex.c`、`codegen_fp.c`、`builtin_inc.c`；
`build_minicc.py --rt-only --test-frontend --host --cc` 前端 1623 checks 0 failures。

---

## 2027-01-01 追加复查（75a5b00 存档 / 70f075c 新周期）

`archive/75a5b00_20270101T134806Z` 目录包含同一 commit 多个周期的累积日志，而不是最后一次
60 分钟周期的新失败；其 `summary.md` 最后一次周期报告 **No differential failure**。
对存档逐条复查（本地用 e3c655e 的 MiniCC host 与当前 i386 runtime 复现，并用 GCC 15.2 与
GCC `-mfpmath=387` 对照）结果如下：

- **真实 MiniCC bug #1（高优先级，未在 futex 轮修复）**：
  `csmithc23` seed **1266680697**（O0/O1）：GCC checksum `01CD827A`，MiniCC `2584B1CF`。
  已收敛到合法 C：`bool v1 = (bool)((double)g_13 == (double)g_13);`
  （`g_13` 是需舍入的 `unsigned long long 0x5BE7A9CEE2E5416CULL`）。MiniCC 对
  `(double)v == (double)v` 返回 false，而 GCC（含 `-mfpmath=387`）返回 true；转换位型本身
  正确。同一表达式只有 RHS 为需舍入的 cast 时出错（`d == (double)v` 也错，
  `(double)v == d` 正确），指向浮点比较路径中 LHS 保存/寄存器分配被 RHS 转换覆盖。
  建议以最小 probe 做 codegen 回归并检查 compare 的 RHS cast spill 路径。
- **真实数值缺陷 #2（中优先级，未在 futex 轮修复）**：
  `c23` seed **1134333526**（O0/O1）：GCC `91F5B386`，MiniCC `A5491BFA`。差异仅在
  `mf_002`，首处分歧是 `(double _Complex)((unsigned _BitInt(74))0x269AF447FA0CDD0004Fuwb)`
  的实部：宽 `_BitInt(74)` 转 double 比 SSE/GCC 少 1 ULP（`...066F` vs `...066E`），
  经 complex 转换只是暴露路径，不是复数乘除问题。疑似 `bi_ecx_to_fp` 在 x87 extended
  precision 中累加后再存 double 的双重舍入。ISO C 对整数到浮点允许相邻值（实现定义），
  但若以 SSE bit identity 为门禁应修。
- **false positive / 环境限制**：
  - `c23` seed 1491312002、1743981117：差异均为普通 double 运算的 x87 扩展精度舍入，
    MiniCC 与 GCC `-mfpmath=387` 一致；GCC SSE oracle 比 ISO C 允许的 excess precision 更严。
    不是 complex 乘加 regression。
  - `compile-error` seed 192697445：原始源第 150 行把 `float *` 与 `int32_t *` 比较，
    GCC 在不加 `-w` 时会告警 `-Wcompare-distinct-pointer-types`；MiniCC 报错合法。存档中的
    两个 minimized 文件在 cvise 后已变成非法 empty struct 多初始化，不再复现原错误。
  - `rt-mismatch` seed 1673176759/758446739/1993883884/1125864687：MiniCC 的
    `fsin/fcos` 结果与本地 x87 硬件指令逐位一致；误差来自 x87 的 66-bit π 约简，在接近
    零点处 ULP 数被放大（绝对误差 ~1e-18，相对误差 2e-10..5e-10），属已知运行时精度限制，
    不是编译器 codegen；当前 rt fuzzer 的门限对该区间仍会触发。
  - `libfuzzer-oom` seed 1672528962：0 个执行单元、`-fork=1` 启动时 RSS 600MB 超 512MB
    限制；为 ASan/fork 启动内存统计假阳性，非编译器问题。
- 新部署：futex/mutex/cond 的镜像 commit **70f075c** 于 2027-01-01 21:49:55 被 daemon 拉取
  并重建成功（服务器 clang：`rt_blob.bin` 60,972 B，`rt_slim_blob.bin` 12,240 B），
  启动新的 60 分钟周期。该周期于 2027-01-01 22:50:05 完成：**0 条 reproducer / 0 个签名**，
  summary 报 `No differential failure or sanitizer crash was observed in this run.`
  （csmith 249 例、csmith-c23 515 例、c23 859 例、内联汇编 1,435 例、libFuzzer 168 execs、
  runtime diff 14,803 批全部通过；`Minimized reproducers 0`）。该周期未引入 futex 相关回归。
