# stage-3 自举容量设计（v2）

状态：**已实现（2026-12-14）**：stage-3 改跑零售镜像 + 40 MB FAT32 数据盘，
XF-BOOTSTRAP-002 已关闭（见实现设计与 `c/tests/xfail.md`）。

---

## 0. 相对 v1 的变化

v1 只比较了"压缩 / 换编译器 / 借 SAVEFS 区"，默认测试载荷必须塞进 MiniFS。
v2 引入**零售盘原则**，把"第二块 FAT32 数据盘"列为首选方案，压缩降为 fallback。

---

## 1. 结论先行

1. **出货软盘是零售产品**：`MiniOS-C.img` 必须保持 1,474,560 B 且内容就是产品
   本身，任何测试专用文件都不进 MiniFS。
2. stage-3 改为**软盘 + 第二块 FAT32 数据盘**：源码、头文件、运行时 blob 全部放在
   40 MB 数据盘上，内核启动时自动挂成 `D:`，`cc` 直接读 `D:/S01.C`。
3. 出货镜像**逐字节不变**，不需要压缩、不需要 guest 侧解压工具、不碰 RAMFS。
4. 若 Phase 0 发现 `cc` 读不了 `D:` 路径，再回退到 v1 的压缩方案。

---

## 2. 零售盘原则

**约束**：`MiniOS-C.img` 是交付物。测试可以读它、可以拿它当启动盘，但不得往它的
MiniFS 里塞测试文件。

**理由**：

- 出货验证与测试解耦：改测试不再改产品镜像，产品镜像的大小/内容不再被测试需求
  反向绑架；
- MiniFS 预算只服务产品：`build_c.py` 的 128-sector 红线就是产品自己的余量；
- 出问题时边界清晰：镜像里出现的东西，一定是产品。

**现状偏差（登记，不在本设计范围内）**：`minicc_test.py` 仍会把 `T_*.BIN` 注入
MiniFS 再启动。它可以工作（有 `keep`/`projected()` 保护），但同样违反零售盘原则；
后续可以迁到数据盘，作为独立工作项。

---

## 3. 现状与数据（v1 实测，保留）

stage-3 的 floppy 文件集（`bootstrap_stage3_test.py:assemble_floppy`）：

| 项 | 字节 |
|---|---|
| S01–S13 拍平源码 | **851,638** |
| 3 个头文件 | 18,158 |
| RT_BLOB.BIN | 55,996 |
| RT_SLIM.BIN | 11,552 |
| RT_EMBED.H | 21,256 |
| CC2.UMPZ（stage-2 编译器） | 299,699 |
| SHELL.MEX | 26,690 |
| HELLO.C + SHA256.C | 7,205 |
| 目录 + 对齐 | ≈5,452 |
| **合计** | **1,279,488**（超 1,011,712 区域 267,776） |

压缩口径（v1 实测，fallback 用）：13 个源码 raw deflate 后 **171,077 B（4.91×）**。

---

## 4. 方案对比（v2）

| 方案 | 做法 | 需要新写 | 风险 | 判断 |
|---|---|---|---|---|
| **F FAT32 数据盘** | 40 MB FAT32 镜像装源码等；`-drive if=ide`；内核 boot 自动挂 `D:`；`cc D:/S01.C ...` | 测试 harness：复用现成 FAT32 镜像构造器 + `GuestSession` 加一个 `drives` 参数 | 低：FAT32 读写已有 `fat32_test.py` 覆盖；待验证 `cc` 的盘符路径 | **首选** |
| A 源码压缩 + RAMFS 解压 | UMPZ 存源码，guest 解压到 RAMFS | guest inflate 工具（复用 `c/umpz.c`）+ RAMFS 写入 | 中：端口、16 文件上限 | fallback |
| B 换自带编译器 | 用镜像 CC.MEX 替 CC2.UMPZ | 无 | 低，但省 73,753 不够 | 仅补充 |
| C 借 SAVEFS 区 | 测试镜像越界用 2560..2819 | 无 | 与 SaveFS 语义冲突，省 133,120 不够 | 不做 |
| D 裁源集 | 少编 TU | — | 改变测试语义 | 不做 |
| E 拆两次启动 | 分阶段编译 | — | MiniCC 无分离编译 | 不可行 |

F 的关键事实（已核对代码）：

- `fat32_test.py` 有纯 Python 的 `create_seeded_fat32_disk()`，40 MB、MBR 分区、
  可预置文件；FAT32 要求 ≥65525 簇，spc=1 时 40 MB 即可；
- `fat32_test.py` 的 QEMU 参数是 `-drive file=...,if=ide,format=raw`，可直接照抄；
- 内核在 boot 时 `blk_init()` 枚举块设备并逐个 `fat32_mount_at()`，挂成 `D:`、
  `E:`…（`c/kernel.c:9995-10009`），不需要测试触发；
- `rt_stdio.c` 的路径规范化保留 `D:/...` 大写盘符，`fopen("D:/S01.C")` 走内核 VFS；
- 执行路径也支持盘符（`stage_module_for_spawn` 的 `is_hd_path` 分支），必要时可以
  `exec D:/CC2.BIN`。

---

## 5. 方案 F 细节

### 5.1 宿主侧

- 用 `create_seeded_fat32_disk()`（抽到共享模块或直接 import）造 40 MB、spc=1 的
  数据盘，预置：
  - `S01.C`…`S13.C`（当前拍平/去注释后的字节，保持不变）；
  - `MINICC.H` / `CGX86.H` / `CGINT.H`（stage-3 的 staged tree 里 `CODEGEN_X86.H`
    和 `CG_INTERNAL.H` 因超出 FAT32 8.3 名长而改名，见实现设计 §5.3）；
  - `RT_BLOB.BIN` / `RT_SLIM.BIN` / `RT_EMBED.H`；
  - `HELLO.C` / `SHA256.C`；
  - 视 Phase 0 结果决定是否放 `CC2.BIN`（若零售 `CC.BIN` 与 CC2 同哈希则不放）。
- 软盘侧：直接使用 `MiniOS-C.img`（`build_c.py` 的产物），**不注入任何文件**。

### 5.2 QEMU

`GuestSession` 增加可选参数，追加：

```
-drive file=<stage3_data.img>,if=ide,format=raw
```

与 `fat32_test.py:635-636` 完全一致。

### 5.3 guest 侧

- 启动后 `D:` 已挂载；编译器是数据盘上的 `CC2.BIN`（不是零售盘里 clang 构建的
  `CC.BIN`），用 shell 的 `exec` 直接带参数运行：

```
exec D:/CC2.BIN D:/S01.C D:/S02.C ... D:/S13.C -o D:/CC3.BIN
```

- 引用式 include 全部在 `D:/` 同目录，保持原有解析语义；
- 编译产物写回 `D:/CC3.BIN`（FAT32 写入路径已被 `fat32_test` 覆盖，Phase 0 实测也
  已验证写回的可执行文件能直接运行）。

### 5.4 校验

- 首选：冷关机后宿主用纯 Python FAT32 读取器从数据盘镜像里取出 `D:/CC3.BIN`，
  算 SHA-256 与宿主侧记录的 CC2 哈希比对（不依赖 guest 侧哈希工具）；
- 备选：guest 里编译 `SHA256.C` 为 `D:/HASH.BIN`，对 `D:/CC3.BIN` 求哈希并打印到
  串口，宿主比对。

### 5.5 保真

测试验证的是"零售盘 + 数据盘"这个组合，而不是"为了测试改造过的盘"——这正好符合
零售盘原则。

---

## 6. Phase 0 spike（2026-12-13 实测结果）

四条全部验证通过，结论按实测调整如下：

1. **编译器等价性：不等。** 零售 `CC.BIN`（clang 交叉编译，522,820 B）与
   stage-2 `CC2.BIN`（MiniCC 自编译，1,023,904 B）哈希不同——两条构建路径本来就
   不同。**结论：数据盘必须携带 `CC2.BIN`（原始 UMP1，约 1 MB，40 MB 盘上可忽略）。**
2. **盘符路径：通过。** `exec D:/CC2.BIN D:/SPIKE.C -o D:/SPIKE.BIN` 正常编译，
   输出 `[minicc] OK D:/SPIKE.BIN`；编译器从 `D:/` 读源码、向 `D:/` 写产物都成立。
3. **自动挂载：通过。** 零售镜像 + 数据盘启动后串口打印
   `[blk] mounted D: (ATA)`，无需测试触发。
4. **写回可执行：通过。** 紧接着 `exec D:/SPIKE.BIN` 打印 `SPIKE:OK`。

实测用的数据盘：41,943,040 B（40 MB、MBR、FAT32、spc=1、`fat_sz=620`），
由一次性脚本构造；正式实现应把这段构造逻辑抽成测试公共模块。

**结论**：方案 F 冻结为"零售软盘（零改动）+ 40 MB FAT32 数据盘（携带 CC2.BIN、
13 个源码、头文件、RT blob）"，压缩方案 A 只保留为记录。


---

## 7. 验收标准

- `python c/tests/bootstrap_stage3_test.py` PASS；
- 启动用的软盘与 `build_c.py` 产出的 `MiniOS-C.img` **逐字节相同**；
- 镜像仍是 1,474,560 B，MiniFS 用量不变（688,128 B）；
- 不新增 guest 工具、不改 kernel、不改布局常量；
- `--test-frontend`、host corpus、smoke 不受影响。

## 8. 风险

- **`cc` 的路径处理**：编译器自己的文件名处理可能只认 `C:/` 或裸名；spike 第 2 条
  专门验证，失败则改用 `exec D:/CC2.BIN` + 相对路径（cwd 切到 `D:/`）。
- **FAT32 驱动依赖**：数据盘走 ATA/IDE，SSD 场景不涉及；`fat32_test`/`ahci_test`
  已覆盖读写。
- **40 MB 镜像构建时间**：纯 Python 写 40 MB 稀疏文件很快，可接受；若嫌大，可用
  spc=8 的更大簇，但镜像需 ~270 MB（不划算），保持 40 MB。
- **零售盘里没有测试钩子**：这正是目标，不是风险。

## 9. 决策（依据 Phase 0 结果）

1. 采用**方案 F（零售软盘 + FAT32 数据盘）**；压缩方案 A 不再作为实现路线。
2. 数据盘携带 `CC2.BIN`（原始 UMP1，不压缩）、13 个源码、3 个头文件、
   `RT_BLOB.BIN`/`RT_SLIM.BIN`/`RT_EMBED.H`、`HELLO.C`/`SHA256.C`。
3. 出货镜像零改动；测试不得向 MiniFS 注入任何文件。
4. 数据盘构造逻辑从 `fat32_test.py` 抽出为测试公共模块（如 `c/tests/fat32_image.py`），
   两边共用，避免第二份 FAT32 写出实现。
5. `GuestSession` 增加可选的附加 `-drive if=ide` 参数。
6. `minicc_test` 的 `T_*.BIN` 注入迁到数据盘，登记为后续独立工作项，不阻塞本设计。
