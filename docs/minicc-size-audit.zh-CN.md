# MiniCC CC.BIN 体积审计与内嵌头压缩记录（2027-01-02）

状态：**两轮压缩完成：内嵌头空白/注释压缩（-26,928 B）与 UMPZ 深度压缩已实现并验证**。基线提交 `716b3bd`；
本轮改动在 `c/minicc/`，按规则同步镜像仓。

## 1. 结论

- 压缩前 `CC.BIN` = **519,316 B**，距 512 KiB（524,288 B）上限仅 **4,972 B**。
  它不是由单个明显 bug 撑大的，而是三块构成：
  - `.text` 236,984 B：完整 C23 编译器（parser/asm/codegen/preproc/lexer/consteval 等）
    + 自带 runtime；没有发现可整块删除的重复实现，已由 `-Oz -ffunction-sections
    -Wl,--gc-sections --icf=all` 做过一轮回收/合并。
  - `.rodata` 281,792 B：其中内嵌标准头数组 **167,579 B（链接后）**，两个 runtime
    blob `rt_blob` 59,740 B、`rt_slim_blob` 12,224 B，导出表 5,232 B，其余约 37 KB
    为字符串与常量表。
  - `.data` 500 B + 32 B UMP1 头 + padding；`.bss` 1,328 B 不占文件。
- 本轮先做了**语义不变的内嵌头压缩**：去掉所有 36 个内嵌头数组中的 C 注释与行首尾
  水平空白，保留所有行尾/空行、字符串/字符字面量和预处理续行，因此诊断行号与
  `__LINE__` 不变。
  - `builtin_inc.c` 内嵌头总内容 **166,715 → 139,773 B**（-26,942 B）。
  - 链接后 `CC.BIN` **519,316 → 492,388 B**（-26,928 B），距上限余量从
    4,972 B 增至 **31,900 B（约 6.1%）**。
  - 36 个 `hdr_*` 数组全部参与；其中 `hdr_ui_kit` 链接后 63,282 → 46,635 B，
    `hdr_ui_card` 13,417 → 10,569 B，`hdr_minios` 16,268 → 15,344 B，
    `hdr_stdbit` 15,176 → 14,358 B。
  - `CC.BIN` 变化只发生在 `.rodata`（281,792 → 254,852 B），`.text` 保持 236,984 B。
  - `MiniFS` 随 `CC.MEX` 压缩后进一步从 1,513 sectors 降到 **1,503 sectors**，
    空闲 **473 sectors = 242,176 B**。

## 2. 实现

- 新增 `tools/minify_builtin_headers.py`：
  - C 词法级扫描（区分代码、字符串、字符字面量、块注释、行注释），块/行注释不误伤
    字符串里的 `//` 或 `/*`；
  - 删除注释时保留其中换行，并在原位置留一个空格避免 token 粘连；
  - 每行只去行首/行尾空格与制表符，保留中间空白、所有空行和续行反斜杠；
  - 重写 `c/minicc/src/builtin_inc.c` 中每个 `static const char hdr_*[]` 数组；
  - `--check` 可验证幂等（当前 0 arrays change）。
- `tools/check_header_sync.py`：
  - `ui_card.h`/`ui_kit.h` 原先要求逐字节 verbatim；现在按同一套“去注释与行首尾空白、
    保留行号”的规范化比较，仍然会抓住任何真实内容/顺序/声明漂移；
  - 40/36 header pairs、inline API 名称、内置头注册表检查保持原样；本轮
    `check_header_sync` 通过。
- `.github/workflows/ci.yml` 的 header-sync 步骤现在同时运行
  `tools/minify_builtin_headers.py --check`，防止以后把未压缩的头文件空白/注释悄悄带回
  CC.BIN。
- 镜像仓同步 `src/builtin_inc.c` 后，独立 1623 checks/0 failures 和 `--cc`
  （492,388 B）均通过；`c/minicc` 无其他源码改动。

## 3. 验证记录

- `python tools/minify_builtin_headers.py`：32 arrays change，
  166,715 → 139,773 B（saved 26,942 B）；
  `--check` 再次运行 0 arrays change。
- `python tools/check_header_sync.py`：OK（40/36 header pairs identical、builtin_inc
  verified、FS_LBA in sync）。
- `python c/minicc/build_minicc.py --test-frontend --host`：**1623 checks, 0 failures**；
  freestanding 零告警门禁通过。
- `python c/minicc/build_minicc.py --cc`：**CC.BIN 492,388 B**，ICF/GC 后镜像大小与
  `--cc` 一致；`python c/build_c.py`：`MiniOS-C.img = 1,474,560 B`，内核
  186,208 B / 262,144 B，MiniFS 使用 1,503 sectors、余 473 sectors。
- 客体/端到端：
  - `python c/tests/sdk_mex_test.py`：6/6；
  - `python c/tests/pipe_refcount_test.py`：T1–T19 ALL PASS；
  - `python c/tests/thread_test.py`：24/24；
  - `python c/tests/futex_test.py`：30/30；
  - `python c/tests/minicc_test.py`：PASS（含 host corpus 与 in-guest E2E）。
- `python c/tests/bootstrap_stage3_test.py`：**固定点 PASS**，客体
  `CC2.BIN == CC3.BIN`，均为 961,888 B，SHA-256
  `a50716c0db9b4372bca82e1b7438b343c1a507f0f1b7a42b3cba25fa85da43b3`。
- 镜像仓：`python build_minicc.py --rt-only --test-frontend --host`（1623 checks，
  0 failures）与 `--cc`（492,388 B）通过。

## 4. 后续可选的大规模压缩（尚未做，需单独立项）

仅做头文件空白/注释清理后，`CC.BIN` 对 deflate 仍有很大冗余。用 zlib level 9 做静态
估算（非已实现方案）：

| 数据块 | 原始 | deflate9 | 潜在节省 |
|---|---:|---:|---:|
| 36 个内嵌头内容合计 | 166,715 | 31,920 | 134,795 |
| `rt_blob.bin` | 59,740 | 31,676 | 28,064 |
| `rt_slim_blob.bin` | 12,224 | 6,882 | 5,342 |
| 合计 | 238,679 | 70,478 | 168,201 |

若把这三类数据在 CC.BIN 内压缩存储、运行时按需解压，理论上可把 CC.BIN 再降到约
320–340 KB（还要加解压器代码与对齐/索引开销）。代价与约束：

1. `builtin_inc.c` 需要携带解压器（MIT 自写 inflate 或更小的 LZ 方案）和压缩数据，
   或者在构建期生成 `rt_embed.h` 配套的压缩头文件；后者的源文件/自举打包清单要同步
   更新。
2. 自托管 stage-3 固定点要求宿主生成、客体自编译和 `--cc` 三者一致；生成器、镜像仓
   `build_minicc.py` 与 `bootstrap_stage3_test.py` 的文件清单需要一起改。
3. 运行期 `rt_blob`/`rt_slim_blob` 仍要解出供导出表与生成 MEX 使用；头文件可按需解压
   并缓存（需考虑 167 KB 解压后内存/堆预算）。
4. 若选择更小的自定义压缩（如 LZ4 风格），压缩率低于 deflate，需重新测算净收益。

在未完成上述设计与自举验证前，本轮采用可证明语义不变、无额外运行期依赖的第一步：
**保留行号的内嵌头空白/注释清理**。代码侧的 parser（61.3 KB）、asm_x86（35.1 KB）、
codegen_x86（33.4 KB）是最大单体，但都是完整 C23/asm 功能所需；进一步文本压缩必须
以完整测试和自举固定点为准，不通过删功能来“减重”。

---

## 5. 深度压缩实现（2027-01-02，接续 §4）

§4 的“仅头文件空白/注释清理”之后，完成了 UMPZ 深度压缩，详细设计/实施见
`docs/minicc-cc-compression-design.zh-CN.md`：

- 36 个内嵌头从 `builtin_inc.c` 的原始字符串数组迁移到规范源
  `c/minicc/src/builtin_headers.inc`（140,277 B，含原漏掉的 stdckdint），按头压缩为
  独立 UMPZ 数据块（合计 **31,217 B**），由 `tools/compress_builtin_headers.py`
  生成到 `builtin_inc.c` 的受保护标记块；运行时按需用新增的 MIT 解压器
  `c/minicc/src/inflate.c` 解到缓冲。
- 两个 runtime blob 在 `build_minicc.py` 构建时压缩：`rt_blob` 59,740→**31,686 B**，
  `rt_slim_blob` 12,224→**6,892 B**；`rt_blob_data()`/`rt_slim_blob_data()` 按需
  解压到同一个 64 KB 缓冲区，`rt_set_slim()` 清缓存。
- `CC.BIN` 最终从 492,388 B 降到 **351,960 B**（`.text` 238,950 B、`.rodata`
  112,456 B、`.data` 504 B、BSS 114,560 B），距 512 KiB 上限余量 **172,328 B**。
- `c/tests/bootstrap_stage3_test.py` 同步更新为 14 个源文件、24 文件数据盘与压缩
  PAK，自举固定点 `CC2 == CC3 = 715,040 B`（SHA-256
  `8acb64d2dd5ae0979473f7dab6a2cc59a1d25b5d049d5299e507bd85ef00595c`）。
- 前端/主机检查增至 **1628 checks / 0 failures**；`minify_builtin_headers.py --check`
  与 `compress_builtin_headers.py --check` 已接入 CI。
- 外部软盘：由于 CC.MEX 外层 UMPZ 对内部已压缩数据收益变小，MiniFS 当前使用
  **1,517 sectors**、空闲 **459 sectors（235,008 B）**；CC.BIN 内存文件体积和自举
  体积的大幅下降不受影响。
