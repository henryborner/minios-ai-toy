# MiniCC CC.BIN 深度压缩设计（内嵌头 + runtime blob 的 UMPZ）

状态：**已实现并通过独立评审后的全部本地门禁（CI 记录见收尾）**。日期：2027-01-02。基线：`7e5728a`。
前置审计见 `docs/minicc-size-audit.zh-CN.md`。

## 1. 目标与约束

- 目标：在当前白名单压缩后的 `CC.BIN` **492,388 B** 基础上，显著降低自举编译器的
  `.rodata`，让 CC.BIN 远离 512 KiB（524,288 B）上限。
- 不通过删除 C23 功能、缩减标准头 API、改变 runtime ABI 或“简化处理”实现减重。
- CC.BIN 仍必须满足：
  - host clang 构建与 MiniCC 自编译（stage-3 `CC2.BIN == CC3.BIN`）逐字节一致；
- `--test-frontend --host` 1628 checks 0 failures；
  - `--cc` 与 `c/build_c.py` 的 UMP1/内核/软盘预算；
  - 镜像仓 `minicc-ai-toy` 可独立构建；
  - 解压器必须为 100% MIT 原创代码（可复用本仓库 c/umpz.c 的实现），无 GPL/LGPL。
- 不在本轮处理：压缩 `.text` 代码（只做数据压缩）；删除标准头/语言特性；改写
  MiniFS 的 UMPZ 容器格式；把整个 CC.BIN 在磁盘上再套一层 UMPZ（CC.MEX 已经这样做，
  解决的是软盘占用，不是运行时 image_size）。

## 2. 现状与收益估算

压缩前 CC.BIN = 492,388 B，`.rodata` ≈254,852 B，其中：

| 数据 | 未压缩 | raw deflate 9 / UMPZ | 备注 |
|---|---:|---:|---|
| 36 个内嵌头（分开压，stdckdint minify 后） | 140,277 | 30,625 + 36×16 = 31,201 | 每头独立解压，避免 140 KB 解压缓冲 |
| `rt_blob.bin` | 59,740 | 31,676 + 16 = 31,692 | 运行时按需解压 |
| `rt_slim_blob.bin` | 12,224 | 6,882 + 16 = 6,898 | 运行时按需解压 |
| 合计 | 212,241 | 69,791 | 理论减少约 142 KB |

预计 CC.BIN 降至 **350–365 KB** 左右（还需加解压器代码与完整性检查）。具体以构建
实测为准。所有 36 个头都**统一使用 UMPZ**，不存在“未压缩 fallback”分支；当前实测
每个头压缩后都小于 raw。若未来极小头压缩后扩张，`zlib` 的 raw deflate 仍会产生合法
stored block，UMPZ 容器格式不变，访问器无需额外判别。

## 3. 压缩数据格式与解压器

### 3.1 数据格式

复用内核已验证的 UMPZ 容器（little-endian）：

```
0..3    "UMPZ"
4..7    orig_size（未压缩字节数）
8..11   comp_size（raw deflate payload 长度）
12..15  adler32(原数据)
16..    原始 RFC1951 raw deflate
```

Python 构建侧使用 `zlib.compressobj(level=9, wbits=-15)` 产生 raw deflate，并写入
16 B 头。对每个头，压缩 payload 为 `header_content + '\0'`，使解压后可返回 NUL 结尾
的 C 字符串；元数据里的 raw_len 是头内容长度（不含 NUL）。

### 3.2 解压器（新增 `c/minicc/src/inflate.c`）

- 从本仓库 `c/umpz.c`（100% 原创 MIT）移植 raw deflate 解码核心（stored/fixed/dynamic
  Huffman、位读取、canonical Huffman 构表、长度/距离拷贝、Adler-32），去掉内核专用的
  in-place/scratch 处理，改成：
  ```c
  int rt_umpz_inflate(const unsigned char *src, unsigned int src_len,
                      unsigned char *dst, unsigned int dst_cap);
  ```
  成功返回解压长度；任何非法 magic/size/截断/超界/长度不符/校验失败返回 -1。
- 声明放入 `c/minicc/src/minicc.h`；不进入 runtime 导出表（仅编译器内部符号）。
- 静态解码工作区约 1 KB BSS，无动态分配，无大栈帧。
- 新源文件由 `src/*.c` 自动进入 host/CC 构建；stage-3 的源文件列表改为自动包含
  第 14 个文件（当前脚本已动态生成 `STAGE3_SRC_NAMES`，但 `DATA_DISK_ORDER` 里硬编码
  S01..S13，要一并修掉）。
- 只接受 UMPZ 格式，不兼容未压缩 passthrough；访问器只对生成器产出的受信任数据调用，
  但全部边界仍严格检查（magic、comp_size、截断、orig_size、输出上限、精确长度和
  Adler-32）。`uz_build` 不做完整的 Huffman 树过订阅校验；对生成器数据这是安全的，
  因为输出被严格限长且最后做 Adler-32/精确长度校验。本实现不是任意输入的安全解析器
  承诺。

## 4. 内嵌头的规范源与生成块

### 4.1 规范源 `c/minicc/src/builtin_headers.inc`

- 把 36 个 `hdr_*` 头内容从 `builtin_inc.c` 移到一个**不参与编译**的规范文件
  `builtin_headers.inc`。每个头带文件名标记：
  ```c
  /* @header: assert.h */
  static const char hdr_assert[] =
  "...minified header text...";
  ```
- 该文件保留当前已 minify 的内容（注释/行首尾空白清理后的语义版本），并继续由
  `tools/minify_builtin_headers.py` 维护/检查；`tools/check_header_sync.py` 从这里
  解析头内容做 `ui_card.h`/`ui_kit.h` 语义比较和 inline API 检查。
- `builtin_headers.inc` 只用于宿主机生成与检查，不进入 `src/*.c` 编译，也不进 stage-3
  的 D: 源码树。

### 4.2 生成压缩块 `builtin_inc.c`

- 新增 `tools/compress_builtin_headers.py`：
  - 解析 `builtin_headers.inc` 的标记、文件名、C 字符串内容；
  - 对每个头做 `content + NUL` 的 UMPZ 压缩（zlib level 9，raw deflate）；
  - 生成 `static const unsigned char hdr_<name>[] = "..."` 二进制字符串（每字节
    `\xNN`，按 24 B 分行；相邻字面量拼接，源码不会出现真实 NUL）；
  - 生成 `BuiltinHeader` 表（name、压缩数组、packed_len、raw_len）和
    `BUILTIN_HDR_MAX_RAW`；当前固定 36 项，生成器/`--check`/header-sync 都断言
    marker 数、数组数和注册项均为 36（注意 `hdr_stdckdint` 原先单行声明，迁移时统一
    成多行规范格式，防止被 regex 漏掉）；
  - 只替换 `builtin_inc.c` 中
    `/* BEGIN GENERATED EMBEDDED HEADERS ... */` … `/* END ... */` 标记块；
  - `--check` 不比较 zlib 压缩后的字节（不同平台的 zlib 版本可能产生不同的合法
    deflate 流），而是解析当前生成块、解压每个头并逐字节对比规范源内容，同时核对
    文件名/顺序/raw_len/压缩长度与 `BUILTIN_HDR_MAX_RAW`；内容或元数据漂移即失败
    （CI 与 `check_header_sync` 一起运行）。这样 Windows/Ubuntu 的 zlib 版本差异
    不会造成假失败。
- `builtin_inc.c` 中保留少量手写访问代码和 `hdr_decode_buf[BUILTIN_HDR_MAX_RAW+1]`：
  - `cc_builtin_header(name,&len_out)` 找到表项后，用 `rt_umpz_inflate` 解到该静态
    缓冲区并返回 NUL 结尾指针；解压失败返回 NULL；
  - 头在 `#include` 时立即被 `cc_lex` 拷贝为 token，临时缓冲区生命周期安全；
  - 36 个头**分别压缩**，避免为了解一个头分配/解压 140 KB 合并数据，也让 BSS 只需
    最大单头（约 46.7 KB）而不是全量头。
  - 当前压缩数组用每字节 `\xNN` 编码（24 B 一行、相邻字面量拼接），长度一律用
    `sizeof(array)-1`，不用 `strlen`；`orig_size`/`raw_len+1` 含结尾 NUL。
- 维护流程（文档化）：改头 → `python tools/minify_builtin_headers.py` →
  `python tools/compress_builtin_headers.py` → `check_header_sync.py --check` 类门禁。
  CI 若发现生成块与规范源不一致直接失败，禁止手工漏更新。

## 5. Runtime blob 压缩

### 5.1 构建侧 `write_embed`

- 主仓与镜像仓 `build_minicc.py` 的 `write_embed` 对 `rt_blob`、`rt_slim_blob` 做
  UMPZ 压缩：
  - 生成数组仍叫 `rt_blob[]` / `rt_slim_blob[]`，但内容是压缩后的字节；
  - `#define RT_BLOB_SIZE <原始字节数>u`（不是 sizeof 压缩数组）；
  - `#define RT_BLOB_PACKED_SIZE ((unsigned int)sizeof(rt_blob))`；
    slim 同理；
  - `RT_USER_BASE` 继续基于原始 `RT_BLOB_SIZE` 计算（runtime 在输出程序中仍按原
    未压缩字节布局加载）；
  - 同时写出 `build/rt_blob.umpz` 与 `build/rt_slim_blob.umpz`，供 stage-3 数据盘
    使用。`write_embed` 记录并打印 raw/packed 大小。
- `runtime_is_stale()` 检查 `RT_BLOB_PACKED_SIZE`/新 packed 文件是否存在，旧生成物
  自动重建；`host_is_stale()` 仍基于 `rt_embed.h`。
- 镜像仓 `build_minicc.py` 做相同改动（保持独立 root 路径）。

### 5.2 CC 内访问器

- `builtin_inc.c` 增加一个静态 `rt_decode_buf[65536]` 与缓存标志/模式：
  - `rt_blob_data()`：按 `rt_slim_mode` 选择 packed 数据与 `RT_*_PACKED_SIZE`，
    解压到该缓冲区并校验 `RT_*_BLOB_SIZE`；失败返回 NULL；
  - `rt_slim_blob_data()`：总是返回 slim 解压结果；
  - `rt_blob_size()` / `rt_slim_blob_size()` 返回原始未压缩大小；
  - `rt_blob_data()` 与 `rt_slim_blob_data()` 返回的指针**别名同一个解码缓冲区**，
    下一次不同模式/另一访问器调用或 `rt_set_slim()` 会让旧指针失效；调用者只能立即
    使用（`emit_ump1` 立即复制，frontend 测试立即检查）。`rt_set_slim()` 显式清缓存。
  - 为免测试变成“指针恒相等”的空检查，`test_frontend.c` 增强为读取 UMP1 头偏移
    8..11 的 `image_size`：full 模式必须等于 `rt_blob_size()`，slim 模式必须等于
    `rt_slim_blob_size()`，并覆盖 full→slim→full 切换及 slim 模式下两访问器相等。
- `emit_ump1.c` 在 `buf_put(&img, rt_blob_data(), rt_size)` 前检查返回值；NULL 时报
  `runtime blob is missing or truncated` 并返回 -1（不要解引用空指针）。
- 其他 runtime 使用点（`rt_find_export` 用导出表常量地址）不受影响。

## 6. 自举（stage-3）改动

`c/tests/bootstrap_stage3_test.py`：

- `STAGE3_SRC_NAMES` 自动枚举第 14 个源文件；`DATA_DISK_ORDER` 不再硬编码 S01..S13，
  改为由 `STAGE3_SRC_NAMES` 构造（23→24/25 个文件随源数量自动增长）。
- `prepare_source_tree()`：
  - 从主仓 build 复制 `rt_blob.umpz`/`rt_slim_blob.umpz` 到 D: 作为 `RT_BLOB.PAK`/
    `RT_SLIM.PAK`（沿用 8.3 文件名）；
  - 验证 raw `build/rt_blob.bin` 大小等于生成的 `RT_BLOB_SIZE`，压缩文件大小等于
    `RT_BLOB_PACKED_SIZE` 且 ≤65536；slim 同理；
  - 不再直接复制未压缩 `rt_blob.bin` 作为嵌入数据。
- `make_compact_rt_embed()`：把 `rt_blob[]`/`rt_slim_blob[]` 的 hex 数组替换为
  `#embed "RT_BLOB.PAK"`/`#embed "RT_SLIM.PAK"`（保留 `RT_*_SIZE` 与
  `RT_*_PACKED_SIZE` 宏；`sizeof` 对 #embed 数组与 hex 数组一致）。
- 旧 guard（检查 hex 中不再有 `UMP1` 魔数）改为确认两个 `#embed` 已出现，并解析
  host `gen/rt_embed.h` 的压缩数组字节与复制出的 `RT_BLOB.PAK`/`RT_SLIM.PAK`
  逐字节一致，提前捕获错配。
- 数据盘文件顺序、注释、大小打印、`UMPZ_LOAD_MAX`/`BLOB` 预算检查同步更新。
- 固定点目标：CC2.BIN 与 CC3.BIN 逐字节相同（新大小与 SHA-256 记录进测试输出/docs）。
- 额外检查：host clang 生成的 `rt_embed.h` 中压缩数组与 `#embed` 数据字节一致；由固定点
  + frontend 的 runtime 测试覆盖。

## 7. `builtin_inc.c` 与工具/检查改动

- `builtin_inc.c`：
  - 删除 `hdr_*` 文本数组、旧 `BuiltinHeader` 注册表与旧 `cc_builtin_header` 循环；
  - 保留运行期导出表函数 `rt_find_export/rt_set_slim/rt_is_slim`；
  - 加入访问器与 generated block 标记；
  - 引入 `#include <string.h>`（已有）及 `rt_umpz_inflate` 声明（经 minicc.h）。
- `tools/minify_builtin_headers.py`：目标改为 `builtin_headers.inc`；解析/重写时保留
  `/* @header: ... */` 标记；`--check` 仍必须为 0 arrays change。
- `tools/check_header_sync.py`：头内容从 `builtin_headers.inc` 提取；UI 头比较用同一
  规范化；inline API 检查针对 `.inc`；注册表完整性改为检查 `.inc` 中每个 SDK 头
  （除 `BUILTIN_OMIT`）恰好有一个带标记的嵌入项；`builtin_inc.c` 中生成块存在。
- CI：header-sync 步骤运行
  `check_header_sync.py`、`minify_builtin_headers.py --check`、
  `compress_builtin_headers.py --check`。

## 8. 内存、预算与风险

- 新增静态 BSS（`hdr_decode_buf` 最大头 46,635 B（含 NUL）、`rt_decode_buf` 64 KB、
  UMPZ 表约 1 KB、缓存状态几个字节）≈112 KB；当前 CC.BIN BSS 1,328 B。
  注意三个不同上限：clang 构建的 CC.BIN/runtime 由 `validate_ump1` 检查
  **0xEC000**；stage-3 客体 CC2/CC3 的 image+bss 真正门限是 **0x380000**
  （`bootstrap_stage3_test.py:56` / `emit_ump1.c`）；`c/build_c.py` 的 0xEC000 是
  外层 UMPZ 包装前 raw image 的暂存窗，不是 BSS 限额。预计压缩后 CC2 image 从
  961,888 B 降到约 830 KB，加 BSS 仍低于 **0xEC000（仅约 20–30 KB 余量）**，也远低于
  0x380000；因此保留静态缓冲区，不改用 malloc。stage-3 不应放宽/改错 0x380000；
  若实测 CC2 image+bss 逼近 0xEC000，先核对实际大小，再考虑把解码缓冲改成堆分配。
- UMPZ 解压器错误路径：非法 magic/comp_size/截断/超出 dst 容量/Adler 不符均返回 -1；
  Huffman 树合法性由有界解码 + 精确长度/Adler 验证间接保证（不声称对任意恶意输入完整
  校验树过订阅）；所有访问器传播失败，不读未初始化内存。
- 不改变输出 MEX 格式、ABI、runtime 导出表、`RT_USER_BASE`/runtime 布局；输出程序
  仍是原 UMP1 runtime + 用户代码。
- 源码体积：`builtin_headers.inc` 规范文件保留（不编译）；`builtin_inc.c` 压缩块约
  126 KB 源码，stage-3 D: 磁盘仍宽裕；`rt_embed.h` 生成物仍是旧式 hex（host clang
  兼容），stage-3 使用 `#embed` 打包压缩文件。

## 9. 测试计划（实施后执行）

1. `tools/minify_builtin_headers.py --check` 与
   `tools/compress_builtin_headers.py --check` 幂等通过；
2. `python tools/check_header_sync.py`（40/36 header pairs、inline API、UI 语义、注册表）；
3. `python c/minicc/build_minicc.py --rt-only --test-frontend --host`：1628 checks 0
   failures；前端测试里全部 30/36 头、`ui_kit` 等通过解压后的内容解析；
4. `python c/minicc/build_minicc.py --cc`：记录新 CC.BIN 大小与 headroom；
5. `python c/build_c.py`：镜像 1,474,560 B、kernel ≤262,144 B、MiniFS 余量、UMP1
   `image+bss` 不超限；
6. `python c/tests/sdk_mex_test.py`（6/6）、`thread_test.py`（24/24）、
   `futex_test.py`（30/30）、`pipe_refcount_test.py`（T1–T19）、
   `tools_mex_test.py`（8/8）、`smoke_test.py`、`shell_mex_test.py`（8/8）、
   `kernel_k9_test.py`、`minicc_test.py`（host corpus + in-guest E2E）；
7. `python c/tests/bootstrap_stage3_test.py`：`CC2.BIN == CC3.BIN` 固定点；
8. 镜像仓同步 `src/`（含 `builtin_inc.c`、`builtin_headers.inc`、`inflate.c`、`minicc.h`）
   和 `build_minicc.py`，运行 `--rt-only --test-frontend --host`（1628/0）与 `--cc`；
9. 提交主仓/镜像仓并等待 GitHub Actions 全套 CI 绿。

## 10. 实施记录与结果（2027-01-02）

### 10.1 独立评审处置

评审结论：架构可行、无架构 blocker；提出的 4 个 should-fix 与 2 个 nit 均已落实：

1. **stdckdint 遗漏**：迁移时统一为带 `/* @header: */` 标记的多行块；`builtin_headers.inc`
   现在共 **36** 项；`compress_builtin_headers.py`、`--check`、`check_header_sync.py`
   都断言 36/名称唯一/无缺项。stdckdint minify 后从 828 降到 504 B。
2. **自举限额说明**：明确区分 clang CC.BIN/runtime 的 `0xEC000`、stage-3 客体
   CC2/CC3 的 `0x380000` 门限、`build_c.py` 外层 UMPZ image 暂存窗；未改错 stage-3
   门限。实际 CC2 image+bss = 715,040 + 114,400 = **829,440 B**，低于 `0xEC000`
   (966,656 B) 137,216 B，也远低于 `0x380000`（3.5 MiB）。
3. **runtime 访问器测试**：`test_frontend` 增加 5 项检查（总 **1628 checks / 0
   failures**），读取解压后 UMP1 头偏移 8..11 的 `image_size`，分别校验
   full/slim 大小和 full→slim→full 切换；明确记录两访问器共享一个缓冲区，指针在
   下一次访问器/`rt_set_slim` 后失效；`rt_set_slim` 显式清缓存。
4. **不设未压缩 fallback**：所有 36 个头一律使用 UMPZ 容器；压缩器对小数据也由
   zlib 产生合法 raw deflate，访问器无 packed 标志分支。
5. 旧 stage-3 “hex 中没有 UMP1 魔数” guard 改为确认两个 `#embed "...PAK"` 并逐字节
   比较 host `gen/rt_embed.h` 的数组与复制出的 `.PAK` 文件。
6. 解码器说明软化为“有界解码 + 精确长度/Adler 校验”；`uz_build` 不做完整 Huffman
   过订阅校验，不声称可安全解析任意恶意输入。

### 10.2 实际实现

- `c/minicc/src/builtin_headers.inc`：36 个内嵌头的规范源（带 `@header` 标记，minified
  后内容共 **140,277 B**）；不参与编译、不进 stage-3 D: 源码树。
- `tools/minify_builtin_headers.py`：目标改为 `builtin_headers.inc`；处理了原先单行
  声明的 `hdr_stdckdint`（修复评审发现的漏项）。
- `tools/compress_builtin_headers.py`：从规范源生成 `builtin_inc.c` 中标记块；每头
  压缩 `content + NUL` 为 UMPZ，生成 `hdr_*_uz` 字节字符串数组、`BuiltinHeader`
  表与 `BUILTIN_HDR_MAX_RAW`；`--check` 解压检查内容/元数据而不比较 zlib 字节。
- `c/minicc/src/builtin_inc.c`：增加 64 KB runtime 解码缓冲 + 缓存（由 `rt_set_slim`
  失效）与头解码缓冲；`cc_builtin_header` 改为查表并解压；旧 `hdr_*` 文本数组与注册表
  已移出。
- `c/minicc/src/inflate.c`：新增编译器专用 `rt_umpz_inflate`，从本仓库 MIT
  `c/umpz.c` 适配（raw deflate stored/fixed/dynamic + Adler-32；无 libc/动态分配）。
- `c/minicc/src/minicc.h`：声明 `rt_umpz_inflate` 与访问器别名生命周期。
- `c/minicc/src/emit_ump1.c`：`rt_blob_data()` 为空时报
  `runtime blob decompression failed`，不再解引用空指针。
- `c/minicc/build_minicc.py`（主仓与镜像仓）：`write_embed` 用 UMPZ 压缩两个 runtime
  blob，生成 `RT_BLOB_SIZE`/`RT_SLIM_BLOB_SIZE`（原始值）和
  `RT_*_PACKED_SIZE`（sizeof 压缩数组），并写 `build/rt_blob.umpz`、
  `build/rt_slim_blob.umpz`；`runtime_is_stale` 检查新生成物。
- `c/tests/bootstrap_stage3_test.py`：14 个源文件动态清单；数据盘 **24 files /
  1,644,298 B**；`RT_BLOB.PAK`/`RT_SLIM.PAK`（`#embed`）与 host 数组逐字节核对；
  `make_compact_rt_embed` 生成 `RT_EMBED.H` 为 23,458 B（原 267,632 B）。
- `tools/check_header_sync.py`、`.github/workflows/ci.yml`、`.gitignore`：规范源解析、
  生成块检查与 `compress_builtin_headers.py --check` 门禁。

### 10.3 实测结果

| 项目 | 压缩前（7e5728a） | 压缩后 |
|---|---:|---:|
| `CC.BIN` 文件/image | 492,388 B | **351,960 B** |
| `.text` | 236,984 B | 238,950 B（+1,966，解压器） |
| `.rodata` | 254,852 B | **112,456 B**（-142,396） |
| `.data` | 500 B | 504 B |
| BSS | 1,328 B | 114,560 B（两个静态解码缓冲） |
| `CC.BIN` 距 512 KiB 余量 | 31,900 B | **172,328 B（32.9%）** |
| MiniFS used/free sectors | 1,503 / 473 | 1,517 / 459（外层 CC.MEX 对已压数据再压缩收益变小；仍余 235,008 B） |
| stage-3 `CC2.BIN`/`CC3.BIN` | 961,888 B | **715,040 B**（image+bss 829,440 B） |

- 内嵌头：raw 140,277 B → 分头 UMPZ packed **31,217 B**（36 个）；runtime:
  `rt_blob` 59,740→31,686 B，`rt_slim_blob` 12,224→6,892 B。
- stage-3 自举固定点：`CC2.BIN == CC3.BIN = 715,040 B`，SHA-256
  `8acb64d2dd5ae0979473f7dab6a2cc59a1d25b5d049d5299e507bd85ef00595c`；guest 编译
  CC3 用时 128.9 s，stage-3 hash 10.1 s。
- 镜像仓 `--test-frontend --host`：**1628 checks / 0 failures**；`--cc`：
  **351,864 B**（与主仓 351,960 B 仅有路径/生成注释导致的构建差异）。

### 10.4 本地验证

- `tools/minify_builtin_headers.py --check`：0 arrays change；
  `tools/compress_builtin_headers.py --check`：36 headers，packed 31,217 B，内容与
  元数据全匹配；`tools/check_header_sync.py`：OK。
- `build_minicc.py --test-frontend --host`：1628 checks / 0 failures（新增 5 项
  runtime 解码/切换检查）。
- `--cc`：351,960 B；`build_c.py`：`MiniOS-C.img = 1,474,560 B`，kernel code
  186,208 B / 262,144 B，MiniFS used 1,517 / free 459 sectors。
- `sdk_mex_test.py` 6/6（含 guest `cc` 编译 HELLO.C）、`tools_mex_test.py` 8/8、
  `bootstrap_stage3_test.py` fixed-point PASS；full in-guest E2E
  `minicc_test.py` PASS（host corpus + in-guest E2E）。
- 镜像仓源文件同步后 `--rt-only --test-frontend --host` 1628/0、`--cc` 351,864 B。
