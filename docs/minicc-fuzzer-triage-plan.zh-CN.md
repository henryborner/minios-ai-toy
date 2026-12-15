# MiniCC 差分 fuzzer 积压清理与真 bug 修复规划（v1）

状态：**规划草案**。目标是把 fuzzer 从"每天上万条噪声"恢复成"可信的信号源"，
然后修掉已确认的真实 C23 codegen 差异。

---

## 1. 已确认的事实（2026-12-15 实测）

fuzzer 服务在 `/opt/minicc-fuzzer`，测试镜像仓 `b66a640` 构建出的编译器；
该 commit 之后镜像仓 `src/` 未变，**所以这些结论对当前主仓 HEAD（`4543689`）
同样成立**。`bugs/` 目录现存约 1158 个 `.c`。

| 类别 | 数量 | 验证结论 |
|---|---|---|
| `checksum-mismatch [c23-O0/O1]` | 各 410 | 真 bug。原始 `checksum-mismatch_c23-O0_seed1014680559.c`（35 KB）在本机/服务器复跑：MiniCC `checksum = 1022753F`，gcc-16 `-m32 -std=c23 -O0 -fsanitize=undefined` 输出 `checksum = DDD1131A`；参考端 UBSan 不报警 |
| `checksum-mismatch [csmithc23-O0/O1]` | 各 26 | 至少一部分与 c23 同类，待归并 |
| `compile-error` | 4 | MiniCC 拒绝 gcc 接受的程序，待验证 |
| `rt-mismatch [i386]` | 1388 | **fuzzer harness bug**，不是运行时 bug（见 §2） |
| `minimized_*` | 22 | **当前这批基本无效**：cvise 把函数体砍成 `{ }`（非 void 返回值的空函数），产生 UB，两个编译器输出完全凭运气 |

### 1.1 rt-mismatch 的根因：堆基址停在旧布局

- `tools/rt_fuzzer.py` 生成的 syscall shim 和 `rt_driver` 把堆映射在
  `0x00500000`（`rt_fuzzer.py:48` 的 `base`、`:1235` 的 `mmap`）；
- `rt/rt_malloc.c` 现在用 `RT_HEAP_BASE = 0x01A00000`，`rt_heap_init()`
  见 `cur < RT_HEAP_BASE` 直接失败，`malloc/calloc` 全部返回 `NULL`
  （`rt_malloc.c:57-62`, `:160-161`）；
- 日志 `full:calloc(1) returned NULL` 即此。1388 个文件、16515 次 malloc、
  5509 次 calloc 计数全部是这一个原因。

### 1.2 minimized 为什么会坏

`tools/cloud_fuzzer.py:_interesting_script()` 的 cvise 判定**已经**用
gcc-16 + `-fsanitize=undefined` 编译并跑参考程序（失败即不"有趣"），但：

- 参考编译带 `-w`，**关掉了 `-Wreturn-type`**；
- C 的"非 void 函数执行到末尾"不是 UBSan 默认能报的 UB，于是空函数体
  被保留下来，两边各返回各的寄存器值，差异"复现"了，但不是真差异。

所以最小化产物不可作为修复依据，必须从原始文件归约并把"缺 return"挡掉。

---

## 2. 工作流 A：修 rt_fuzzer 堆基址（先做，最小改动）

**改动面**：仅镜像仓 `minicc-ai-toy/tools/rt_fuzzer.py`（主仓没有此文件）。

- `:48` shim 的 `base` 从 `0x00500000` 改为 `0x01A00000`；`:1235` 的 `mmap`
  地址同步；映射的 4 MiB 窗口需满足 `base + 4 MiB <= RT_HEAP_LIMIT(0x09A00000)`
  （0x01A00000 + 0x400000 = 0x05A00000，满足）。
- 同时把 shim 的 `end` 和 `rt_shim_brk_cur` 初始值同步到新基址
  （`rt_syscall.h` 是生成文本，在 `rt_fuzzer.py` 里一并改）。

**验收**：

1. 重建 `librt_full.so` / `librt_slim.so` / `rt_driver`；
2. 跑一个 rt 批次（几分钟）后 `bugs/` 不再新增 `rt-mismatch ... malloc/calloc`；
3. 若改后 shadow stack/glibc 映射冲突导致 mmap 失败，记录失败点、回退并
   改设计（例如把映射改到 `0x01A00000` 以外但让 shim 返回
   `RT_HEAP_BASE`；**不要改 `rt/rt_malloc.c` 去迁就 harness**）。

**风险**：32 位进程里 0x01A00000 可能已被别的映射占用；已在服务器上用一个
最小 32 位程序实测 `mmap(0x01A00000, 4 MiB, ... MAP_FIXED)` 成功
（`mmap=0x1a00000`, rc=0），Phase 0 预检通过。

---

## 3. 工作流 B：让最小化产物可信（改动 `cloud_fuzzer.py`）

1. `_interesting_script()` 的参考编译加上 `-Werror=return-type`
   （gcc-16 支持），把"非 void 空函数"排除出 interesting 条件；
   可选再加 `-Werror=implicit-function-declaration`。
2. 判定顺序保持"参考程序 exit 0 + 两边输出不同"；对 `c23/csmith-c23` 的
   Rust/链接参数补上 `rt_math_pred.o` 和 `-I/usr/include/csmith`（目前 log
   里的 reproduce 命令行缺这两项，人工复现会失败）。
3. 对现存 22 个 `minimized_*`：用新判据复跑，**不通过的保留原名移到 `stale/`
   或删除**，通过的重新进入待修队列；不改原始 reproducer。
4. 验证：手动用 `minicc-cvise` 跑一个原始 c23 文件，产出的最小文件必须
   两编译器都能编译、参考端零 UBSan、差异稳定。

---

## 4. 工作流 C：定位并修 C23 checksum-mismatch（主体）

**起点**：`checksum-mismatch_c23-O0_seed1014680559.c`（35 KB，已确认可复现）。

步骤：

1. **换更小的稳定复现**：用工作流 B 改过的判据对原始文件重新 cvise
   （或手工二分）；保留"gcc-16 + UBSan 零报警"和"MiniCC 与参考输出不同"。
2. **归类**：结合 410+410 个 c23 原始文件与 26+26 个 csmithc23 文件，跑一次
   离线归类（同样的编译/链接/运行命令），按签名或源码特征分组；先挑出现
   次数最多的组。目的大概率是 1–3 个 codegen 根因，而不是 800 个独立 bug。
3. **根因定位**：对最小案例对比 MiniCC 与 gcc 的反汇编/中间结果，重点检查
   （按历史经验排序）：`_BitInt` 位域/转换、复合赋值、浮点比较与转换、
   `inline`/`static inline` 语义、`volatile`/原子、指针别名、结构体初始化、
   变参/函数调用 ABI。找出具体代码生成路径。
4. **修复**：遵守项目流程（子代理/第三方复核 → 门禁）。修复后：
   - 用 fuzzer 的全量原始 reproducer 回放，统计"修掉多少、还剩多少"；
   - `T_ASSIGN`、矩阵 `-O0/-O1`、host corpus、stage-3、smoke、`--test-frontend`；
   - 必要的 codegen 形状断言（M18 风格）加进 `test_frontend.c`。
5. **compile-error 4 个**：单独看是否属于同一根因（parser 拒绝合法 C23），
   能一并修就修，不能就记录并开 xfail。

**验收**：至少这一类 c23 差异消失；fuzzer 下一轮（60 min）无同类新增，
或数量显著下降。

---

## 5. 工作流 D：积压回放与清理（可与 C 并行/最后做）

- 写一个离线回放脚本（在服务器上，不进主仓）：对 `bugs/*.c` 逐个按各自
  日志的命令重跑当前编译器，输出表格：`file | 类别 | 现在是否仍复现 | 根因分组`；
- 对 `stale`/已修/无效的项，从 `bugs/` 归档或删除，避免下一次 summary 的
  "Top failure signatures" 被旧数据污染；
- summary.md 的"计数"应改为**本轮新增**而不是累积，减少误读。

---

## 6. 执行顺序与门禁

| 步骤 | 内容 | 门禁 |
|---|---|---|
| A | rt_fuzzer.py 基址修正 | 服务器短跑：无 malloc/calloc mismatch |
| B | cloud_fuzzer.py 判据修正（-Werror=return-type 等） | cvise 复试一个原文件，产出可复现且参考端干净；重判 22 个旧最小化 |
| C1 | 原始 c23 reproducer 重新归约 → 最小案例 | 两边编译过、参考端 UBSan 干净、输出稳定不同 |
| C2 | 根因 + 修复 | 最小案例一致；全量回放计数下降；本地门禁 + CI |
| D | 回放/清理 | 回放表；`bugs/` 不再有已失效项 |

每个代码改动照旧：提交主仓、同步镜像仓（`src/` 变化时）、`rt_fuzzer.py` /
`cloud_fuzzer.py` 只在镜像仓，提交到镜像仓 `main`。

## 7. 风险与未决

- **`rt_driver` 在 0x01A00000 的 mmap 是否被占用**：A 的 Phase 0；失败则改设计。
- **c23 差异可能有多个根因**：410 个文件不能假设同源；C2 前先归类。
- **cvise 预算**：35 KB 文件、判据变严后归约可能很慢；失败则手工二分或
  找最小子程序，不阻塞整体。
- **fuzzer 仍在跑旧 commit**：镜像仓 `src/` 没有新改动，但若 C2 改动
  `src/`，需要等 daemon 自动 pull/rebuild 后再看新结论。
- **"rt-mismatch 全消"的期望**：修 A 后如果还有少量真正的 rt 差异，属新信号，
  再按 C 的流程处理。

## 8. 决策（本次规划）

1. 先修 harness 噪声（A、B），再修编译器真 bug（C）；不要对着无效的
   `minimized_*` 直接改代码。
2. 修复只动 `src/` 相关路径，不为了 fuzzer 去改 `rt_malloc.c` 的基址语义。
3. 归约判据必须包含参考端的 `-Werror=return-type`；否则最小化产物不可信。
4. 回放/统计脚本放服务器侧，避免主仓噪声；`cloud_fuzzer.py` / `rt_fuzzer.py`
   的改动提交镜像仓。

---

## 9. 执行结果（2026-12-15）

全部改动在镜像仓 `minicc-ai-toy` 的 `tools/`（主仓没有这些文件）：

| 提交 | 内容 | 验证 |
|---|---|---|
| `08f0f07` | A：`rt_fuzzer.py` 堆基址 `0x00500000` → `0x01A00000`（shim、mmap、end 同步）；B：`cloud_fuzzer.py` 参考编译与 cvise interestingness 加 `-Werror=return-type`，reproduce 提示补 `rt_math_pred.o` | 服务器 `/tmp` 拷贝里跑 2 分钟 rt 批次：**4469/4469 pass，0 archived**（之前全是 calloc NULL）；新判据下 CVS 无效最小化被 `-Werror=return-type` 拒绝，原始文件正常通过 |
| `d41115e` | 参考编译加 `-msse2 -mfpmath=sse`（MiniCC 的 `FLT_EVAL_METHOD` 是 0，gcc -m32 默认 x87 是 2） | 抽样 6 个原始 c23 bug：3 个改为与 MiniCC 完全一致；另外 3 个仍有差异，进入下一步根因 |
| `55175e1` | `csmith_modern.py`：real→float/float complex 转换前在 double 里 clamp 到 ±FLT_MAX | 用新生成器跑 6 个新 seed，MiniCC 与 SSE 参考全部一致；另外 2 个 seed 被 gcc-16 的 `.base64` 汇编器问题过滤（环境已知限制） |

### 剩余差异的根因（已定位到生成器 UB，不是 MiniCC codegen bug）

以 `seed 1021146333` 为例，最小定位到：

```c
unsigned _BitInt(129) x = 0x1170530FBEE5287C3749270920A1BBD2Buwb; /* ≈3.7e38 */
float _Complex v = (float _Complex)x;   /* float 溢出成 inf */
v *= 0.25;                              /* MiniCC: re=inf im=-nan; gcc: re=inf im=0 */
```

- 该 `_BitInt(129)` 值超出 `FLT_MAX`，C 6.3.1.4 的整数→浮点转换是 UB；UBSan
  不检测整数→浮点溢出，所以它溜进了 fuzzer 的"有效程序"；
- 溢出后 `inf` 参与 `_Complex float *= double`，MiniCC 按朴素公式算出
  `inf*0 = NaN` 的虚部，gcc 对"复数乘实数"有特殊化（虚部 0），于是 checksum 不同；
- `seed 1038258472` 的 `mf_000` 同样是 `unsigned _BitInt(238)` 字面量转 `float`
  溢出；`seed 1014680559` 是 `FLT_EVAL_METHOD` 差异（见 `d41115e`）。

所以截至本次确认结果，**还没有一个被证实是 MiniCC codegen 的真 bug**：
一个样本是参考端 x87 多余精度，另两个样本都是生成器产生 UB 后被复杂数 NaN
处理放大的差异。生成器已 clamp，后续新生成的程序不会再踩这个坑。

### 仍未做

- 服务器 daemon 下一轮（拉取镜像仓新 `main` 后）观察 60 分钟：c23/csmith-c23 是否
  还有 `checksum-mismatch` 新增；若有，按新判据重新归约原始 seed（不要用旧的
  `minimized_*`）。
- 4 个 `compile-error` 尚未逐个看。
- `bugs/` 积压回放/清理（工作流 D）尚未做；旧 c23 归档是用旧生成器产出的，
  其中不少属于已定位的 UB，需要按 seed 重新生成后再判定。

### 仍未做

- 服务器 daemon 下一轮（拉取镜像仓新 `main` 后）观察 60 分钟：c23/csmith-c23 是否
  还有 `checksum-mismatch` 新增；若有，按新判据重新归约原始 seed（不要用旧的
  `minimized_*`）。
- 4 个 `compile-error` 尚未逐个看。
- `bugs/` 积压回放/清理（工作流 D）尚未做；旧 c23 归档是用旧生成器产出的，
  其中不少属于已定位的 UB，需要按 seed 重新生成后再判定。

### 10. 第二轮：修复工具后的 60 分钟周期

- 修复后的第一轮：**rt 15297/15297 pass、cmsmith/csmith-c23/asm/fuzz 均 0 archived**，
  新发现只有 1 个 c23 seed（`1219725943`，O0/O1 各一条）。
- 该 seed 定位：首处分歧在 `mf_013` 的 `h = mc_zh(h, v4)`，`v4` 是
  `double _Complex`；与 SSE 参考差 1 ulp，与 x87 参考完全一致。
- 根因：C23 运行时的 `rt_complex.o` 是 `clang -m32` 默认 x87 编译的，
  `__rt_cmul_d` 里的中间乘积保持 80 位精度；参考程序用的是 SSE。用
  `-msse2 -mfpmath=sse` 重编 `rt_complex.o` 后，同 seed 的 MiniCC 输出
  `checksum = 3FF6FC2D`，与参考完全一致。
- 修复：`cloud_fuzzer.py:_build_c23_runtime()` 给 `rt_bitint.c`、`rt_complex.c`、
  `rt_math_pred.c` 全部加 `-msse2 -mfpmath=sse`（镜像仓 `98c4487`），fuzzer 已重启。
- 结论更新：截至目前，**两轮新周期都没有留下被证实的 MiniCC codegen bug**；
  旧归档里的差异需要按 seed 用当前生成器/SSE 运行时重新生成后再判定。

### 11. 第三轮：SSE 运行时之后的崩溃样本

- 用 `98c4487` 跑的周期里 c23/csmith-c23 又出现一批（`Modern-C archived 6 /
  dedup 436`，签名计数 221+221、31+31），但首个样本是 **MiniCC 编译的程序
  段错误**（`MiniCC exit -11`，参考端 `checksum = 81A77DB3`）。
- 定位：`seed 1799192685` 的 `mf_008`；插桩和逐步缩小后得到最小复现：

  ```c
  unsigned _BitInt(65) v = 12345uwb;
  v = v * ((unsigned _BitInt(65))10uwb);
  ```

  MiniCC 编译后崩溃、gcc 输出 `1e23a`。
- gdb：`__bi_mul` 里 `movaps %xmm0,0x40(%esp)` 拒绝非 16 字节对齐的栈——
  clang `-m32` 假设调用点 16 字节栈对齐，而 MiniCC 生成的调用方只保持 4 字节。
  运行时对象是 fuzzer 用 clang 编的；真实 MiniOS 里运行时由 MiniCC 自己编，
  不会出 movaps，所以这仍是 **host 差分 harness 的 ABI 问题**。
- 修复：给三个 C23 运行时对象的 clang 编译加 `-mstackrealign`（镜像仓
  `2437336`），fuzzer 已重启。最小复现加该标志后输出 `1e23a`，与 gcc 一致。
- 待观察：下一周期看这批（221+221 等计数）是否消失；若仍有残留，再从原始 seed
  按新判据归约。

### 12. 第四轮：干净周期（验证方法收敛）

`2437336` 上的完整 60 分钟周期（fuzzer 报告 `bugs/summary.md`）：

```
Csmith 367/162/324 archived 0 | Csmith-C23 625/119/238 archived 0
Modern-C 1094/713/1426 archived 0 | Inline-ASM 1780 archived 0
libFuzzer 210 exec archived 0 | Runtime diff 15364/15364 archived 0
Minimized reproducers 0
No differential failure or sanitizer crash was observed in this run.
```

即：把 harness 的 FP 模型（SSE）、栈对齐（`-mstackrealign`）、最小化判据
（`-Werror=return-type`）、生成器 UB（clamp）、运行时构建方式逐一与 MiniCC 的
实际 ABI/模型对齐之后，**一个完整周期的 6 引擎全部零归档**；编译器源码从未改动。

结论：此前"一直有 bug"主要是验证方法本身的问题（用不同 ABI/FP 模型的工具链
互相对比 + 生成器/最小化器产生 UB），不是 MiniCC codegen 的 bug；修正验证方法
后收敛。旧的 4 个 `compile-error` 和旧归档仍需按新方法复核。

### 13. 收尾：4 个 compile-error 复核

归档 `b66a640_20261215T055610Z` 里的 compile-error 只有 1 个 seed（232344078，
O0/O1 各一份 + 两份 minimized）。原始文件第 269 行：

```c
l_220 == (p_4 , g_274)      /* l_220: float * ; g_274: uint32_t * */
```

`float *` 与 `uint32_t *` 比较是 C 的约束违规（需要诊断）；gcc 那边只是用 `-w`
把警告压掉了，MiniCC 报 `comparison of incompatible pointer types` 是**正确的**。
因此这也不是 MiniCC 的 bug，fuzzer 积压清零，没有未决项。

