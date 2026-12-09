# stage-3 自举容量设计（XF-BOOTSTRAP-002，v1 草案）

状态：**设计草案，未实现**。Phase 0 的可行性 spike 通过后再冻结。

---

## 1. 结论先行

stage-3 fixed point 需要 **1,279,488 B** MiniFS，超出 1,011,712 B 区域
**267,776 B**。逐项拆下来，**唯一足够大的杠杆是把 851,638 B 的拍平源码压缩**
（raw deflate 实测 4.91×，只剩 **171,077 B**），其余方案单独都不够：

- 换用镜像自带的压缩编译器：省 73,753 B；
- 占用 SAVEFS 区域（仅测试镜像）：省 133,120 B；
- 两者相加仍差 60,903 B。

所以目标是**压缩源码 + guest 侧解压到 RAMFS**，预计 FS 降到约 607 KB，余量
约 400 KB。前提是 Phase 0 验证"用户态能写 RAMFS 且 `cc` 能从 RAMFS 读源码"。

---

## 2. 现状（实测，2026-12-09）

stage-3 的 floppy 文件集（`bootstrap_stage3_test.py:assemble_floppy`）：

| 项 | 字节 |
|---|---|
| S01–S13 拍平源码 | **851,638** |
| 3 个头文件（MINICC.H / CODEGEN_X86.H / CG_INTERNAL.H） | 18,158 |
| RT_BLOB.BIN | 55,996 |
| RT_SLIM.BIN | 11,552 |
| RT_EMBED.H | 21,256 |
| CC2.UMPZ（stage-2 编译器） | 299,699 |
| SHELL.MEX | 26,690 |
| HELLO.C + SHA256.C | 7,205 |
| 目录 + 扇区对齐 | ≈5,452 |
| **合计** | **1,279,488** |

数据大头是源码（66%），其中 S02 198,918、S12 167,247、S07 101,008、
S01 94,034、S13 79,177。

## 3. 压缩能省多少（实测）

用 `zlib.compressobj(9, DEFLATED, -15)`（与 UMPZ 的 payload 完全同格式）逐个压缩：

| 组 | 原始 | deflate | 压缩比 |
|---|---|---|---|
| 13 个源码 | 839,188 | **171,077** | 4.91× |
| 3 个头文件 | 39,414 | 9,894 | 3.98× |
| RT_BLOB + RT_SLIM | 67,548 | 36,803 | 1.84× |

只压源码：FS 从 1,279,488 降到约 **598,927 B**，余量约 413 KB。加上 3 个头文件
一起压：约 569 KB，余量约 440 KB。

## 4. 方案对比

| 方案 | 做法 | 省 | 成本/风险 | 判断 |
|---|---|---|---|---|
| **A 源码压缩 + guest 解压** | 盘上存 `S01.C` 等 UMPZ 文件；启动后由一个小工具解压到 RAMFS；`cc` 从 RAMFS 编译 | **680,561**（仅源码） | 中：需要 user-space inflate + RAMFS 写入；新工具约 5–10 KB | **推荐** |
| B 换自带编译器 | 用镜像里已压缩的 CC.MEX（225,946）替代 CC2.UMPZ（299,699） | 73,753 | 低，但削弱"用刚构建的 stage-2 编译"这一测试语义 | 只作补充 |
| C 借 SAVEFS 区 | 仅测试镜像把文件放到 LBA 2560..2819 | 133,120 | 中：依赖内核不校验上界；与 SaveFS 语义冲突 | 只作补充 |
| D 裁剪 fixed point 源集 | 少编几个 TU / 关特性 | 不定 | 高：改变测试含义 | 不做 |
| E 拆两次启动 | 分阶段编译并持久化 | — | 高：MiniCC 没有分离编译，RAMFS 掉电即失 | 不可行 |

A 单独就够，所以 B/C/D/E 都不启用；设计上保留 B 作为"A 落地前的临时降级"。

## 5. 方案 A 的实现轮廓

1. **宿主侧**：`assemble_floppy` 把 13 个 `S*.C` 用 `zlib` raw deflate 包成 UMPZ
   （复用 `c/build_c.py` 的容器格式：magic + orig/comp/adler32），文件名不变。
2. **guest 侧**：新增 `UNPACK.BIN`（用 MiniCC 编译，链接 rt）：
   - 遍历固定名单，`fopen` 读 UMPZ，解压到 `malloc` 缓冲；
   - 以 `O_CREAT|O_WRONLY` 写到 `C:`（RAMFS），文件名不变；
   - inflate 逻辑复用 `c/umpz.c` 的 `umpz_maybe_inflate()`（11.8 KB C，MIT，
     无第三方代码），必要时裁掉 kernel 依赖。
3. **测试流程**：shell 先跑 `UNPACK.BIN`，再执行原来的
   `cc S01.C ... S13.C -o CC3.BIN`；因为 16 个文件（13 源 + 3 头）都在 RAMFS 的
   同一目录，引用式 include 仍然成立。
4. **校验不变**：CC3 的 SHA-256 必须等于宿主侧记录的 CC2 哈希。

预计新 FS：569–607 KB，余量 400 KB 以上；`UNPACK.BIN` 本身 5–10 KB 可忽略。

## 6. Phase 0 spike（冻结前必须先做）

只验证三件事，不写正式代码：

1. 用户态程序能否在 `C:` 上 `O_CREAT` 创建文件并回读（RAMFS 写入路径是否对
   普通程序开放，还是只有 shell 内建）；
2. RAMFS 能否同时容纳 16 个文件、约 860 KB 数据（内核 RAMFS 条目上限是否就是
   SAVEFS 的 16 个）；
3. `cc` 以 `C:/` 为 cwd 时，能否从 RAMFS 读到 `S01.C` 与 `MINICC.H`（include
   搜索路径是否只看 cwd）。

任何一条不成立，就退回到"压缩 + B/C 组合"或单独立项重新设计。

## 7. 验收标准

- `python c/tests/bootstrap_stage3_test.py` PASS，且打印的 MiniFS 用量
  < 1,011,712 B（目标 ≤ 700 KB，留出后续增长）；
- CC3 哈希与宿主 CC2 一致；
- 不改变 kernel/布局常量，不影响普通镜像（`build_c.py` 仍 1,474,560 B）；
- `--test-frontend`、host corpus、smoke 不变。

## 8. 风险

- **RAMFS 写入受限于内核条目表**：16 个文件正好卡在 SaveFS 上限，若 RAMFS 更小
  则要改设计（例如只解压源码、头文件用绝对路径）。
- **解压缓冲**：最大源 199 KB，`malloc` 足够，但要确认 rt 堆在 guest 里可用。
- **工具体积**：inflate 移入用户态可能因为 rt 依赖增多而变大；5–10 KB 量级可接受。
- **测试语义**：压缩只改变"文件如何上盘"，编译输入字节不变，fixed point 语义不动。

## 9. 决策（待冻结）

1. 采用方案 A（源码 UMPZ + guest 解压到 RAMFS）。
2. B/C/D/E 不启用，B 仅作为 A 落地前的临时降级选项。
3. Phase 0 spike 通过后才进入实现；spike 失败则回到本文件改设计。
