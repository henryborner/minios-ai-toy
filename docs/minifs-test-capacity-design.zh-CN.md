# MiniFS 容量与测试镜像治理设计（v1）

状态：**已实现，待第二轮评审通过后冻结**。

> **2027-01-01 后续**：生产 MiniFS 已移除全部测试专用载荷/UI 测试应用；SDK、线程、
> futex、pipe 等 fixture 测试改由独立 FAT32 测试盘（`D:`）承载，不再向系统软盘注入。
> 本文的 `inject()` 裁剪/预算机制仍用于编译器差分测试的临时副本；总体隔离规则见
> `docs/test-disk-harness.zh-CN.md`。

---

## 1. 结论先行

1. **MiniFS 的磁盘格式没有设计问题**：MFS1 头 + 64 项目录 + 平坦文件名 + 只读区，
   对 1.44 MB 单软盘目标是自洽的，不改。
2. **真正的债务在三处工具侧**：
   - **P1 测试注入没有容量预算**：`inject()` 直接往出厂镜像里加文件，超了才在
     最后一行断言失败；
   - **P2 出厂镜像没有容量红线**：`build_c.py` 只打印 free，不守不变量；
   - **P3 测试与出厂文件集强耦合**：镜像里任何演示程序变大，都可能狙掉一个和它
     毫无关系的测试。
3. 治理方式：**测试侧按需裁剪 + 构建期容量红线（卫生兜底）+ 失败自解释**。
   不动布局、不动出厂文件集、不做压缩、不做自动分段。

---

## 2. 事实与数据（实测）

| 量 | 值 |
|---|---|
| MiniFS 区 | LBA 584..2559，`1,011,712 B`（1,976 sectors） |
| 出厂镜像 | 44 个文件，原始数据 `673,328 B`，落盘 `688,128 B`（1,344 sectors） |
| 出厂空闲 | `323,584 B`（632 sectors） |
| 矩阵 5 个批二进制 | `408,064 B` |
| 全量注入合计 | `1,096,192 B` |
| **缺口** | **`84,480 B`（165 sectors）** |

出场大头：`CC.MEX 225,946`、`MPY.BIN 119,649`、`FILES.MEX 41,479`、
`NOTEPAD.MEX 34,456`、`WEB.MEX 28,436`、`PAINT.MEX 28,302`、`SHELL.MEX 26,690`、
`CALC.MEX 23,427`……

裁剪后（只保留 `SHELL.MEX`）：base `27,648 B`，矩阵合计 `435,712 B`，
**余量 `576,000 B`**。

---

## 3. MiniFS 是不是有设计问题

### 3.1 不是问题（明确保留）

- **64 项目录上限**：全量注入 49 项、裁剪后 6 项，都远低于上限。
- **15 字符大写平坦名**：平台约束，产品面已按此建立。
- **只读、无删除**：写路径由 SaveFS/RAMFS 负责，职责清晰。
- **固定区域**：布局常量由 `c/minios_layout.py` 单一来源提供，
  `tools/check_header_sync.py` 校验 C 侧 `FS_LBA` 同步。

### 3.2 是问题（本设计要治的）

- **P1 注入无预算**：`inject()` 读全量出厂文件再追加，失败信息只有两个总数。
- **P2 构建无红线**：`build_c.py` 算出 `fs_sectors_free` 只打印，镜像已用 68%
  也不拦。
- **P3 测试复用出厂文件集**：测试需要的东西（内核 + 5 个用例）和镜像里的东西
  （UI 全家桶）没有区分。

**关于 P2 的定位要说清楚**：本次事故时空闲还有 323,584 B，远大于 64 KB 红线，
所以**红线拦不住这次事故**。红线是"防止镜像悄悄填满"的卫生不变量，不是本次
bug 的修复。本次的直接修复是 P1/P3（裁剪）。

### 3.3 隐藏耦合：唯一硬依赖是 `SHELL.MEX`

- 内核在 boot 时经 `gui` 路径调用 `kernel_spawn_shell()`，需要 `SHELL.MEX`；
- `exec` 是 shell 内建命令（`sdk/apps/shell/main.c`），矩阵只 `exec` 宿主编译好
  的 `.BIN`，**不需要 `CC.MEX`、也不需要 `MPY.BIN`**；
- `warm_cache_eligible()` 列出的条目是 `MPY.BIN`、`CC.BIN`、`CC.MEX`、`SHELL.MEX`
  四项（`CC.BIN` 只在 in-guest 编译时产生，不在出厂镜像里）；镜内实际存在的是
  `MPY.BIN`/`CC.MEX`/`SHELL.MEX` 三件。它们是 **spawn 期惰性缓存**（首次 spawn
  且 cache miss 时 `warm_store()`），**不是 boot 预热**，缺了只会让首次 spawn
  变慢，不会导致启动失败。

裁剪必须保留 `SHELL.MEX`；`MPY.BIN`/`CC.MEX` 保留与否不影响矩阵（本设计不保留，
用余量说话：保留它们只是把余量从 576 KB 降到 230 KB）。

---

## 4. 方案对比

| 方案 | 做法 | 成本 | 风险 | 判断 |
|---|---|---|---|---|
| **A 测试侧裁剪** | `inject(..., keep=...)`，矩阵只保留 `SHELL.MEX` | 低（~40 行） | 低 | **采纳** |
| B 自动分段 | 按容量把用例打包成多张镜像 | 中 | 中（每多一张镜像多一次 boot） | 不做 |
| C 扩 MiniFS 区 | 挪 SaveFS / 改布局 | 高（内核 + SaveFS + 工具） | 高 | 不做 |
| D 删出厂文件 | 为测试砍 UI 程序 | 低 | 中（改变产品面） | 不做 |

关于 B：仓库已有两处分段先例——`minicc_test.py` 的 `projected()` 分块注入，
`torture_diff_test.py` 的 `budget = FS_MAX_BYTES - base_fs - 16384` 分组。
本设计**没有复用**它们的理由：矩阵的批文件是一次性注入的（不是逐文件累加），
裁剪后单张镜像余量 576 KB，自动分段只会多一次 QEMU boot（约 +60 s），换不来
任何覆盖。等裁剪后仍然放不下时再引入，`keep` 参数为它留好了接口。

---

## 5. 实现

### 5.1 `inject()` 增加文件集选择（P1/P3）

`c/tests/minicc_test.py`：

```python
def inject(image, additions, outdir, keep=None):
    files = read_minifs(image)
    if keep is not None:
        if not keep: raise AssertionError("inject: keep set must not be empty")
        missing = sorted(keep - set(files))
        if missing: raise AssertionError(f"inject: keep names not in image: {missing}")
        files = {name: data for name, data in files.items() if name in keep}
```

- `keep=None` 保持全部文件（`minicc_test.py` 等现有调用零改动）。
- 未知名字**直接报错**（防止 typo 静默变空镜像 → 每个 batch 卡 180 s 超时）。
- 矩阵传 `keep=WARM_KEEP = {"SHELL.MEX"}`，常量集中在 `matrix_diff_test.py`，
  注释说明硬依赖来源。
- `--only` 保留：调试单批仍然有用。

### 5.2 预算可观测（P1）

超限时四数闭合（实测）：

```
MiniFS too large: base=688,128 need=400,384 total=1,088,512 limit=1,011,712 shortfall=76,800
```

成功路径（实测）：

```
[inject] base=27,648 need=408,064 total=435,712 limit=1,011,712 slack=576,000
```

实现上由 `MiniFSOverflow` 异常携带真实 `len(fs)`，`inject()` 统一换算
`need = total - base`，保证 `base + need == total`、`total - limit == shortfall`，
不再出现"原始大小 vs 扇区对齐"两套口径。

### 5.3 构建期容量红线（P2，卫生兜底）

`c/build_c.py`：`FS_RESERVE_SECTORS = 128`（64 KB），检查放在
`fs = build_minifs([...])` 之后、**任何文件写盘之前**——失败的构建不会留下
超预算的 `MiniOS-C.img`。正常构建输出：

```
[minifs] used 1344 sectors, free 632 sectors (323,584 bytes, reserve >= 65,536) before SAVEFS_LBA 2560
```

---

## 6. 迁移顺序（已完成）

| 步 | 内容 | 门禁 | 状态 |
|---|---|---|---|
| A1 | `inject()` 加 `keep`，默认 None | `minicc_test.py --host-only` PASS | 完成 |
| A2 | 矩阵 `keep={"SHELL.MEX"}`，单次跑全量 | 矩阵 `-O0`/`-O1` 各 88,818 PASS | 完成 |
| A3 | 四数闭合的诊断信息 | 构造超限/拼错/空 keep 各一次 | 完成 |
| A4 | `build_c.py` 红线前移到写盘前 | 临时阈值 700 验证失败且镜像不变 | 完成 |
| A5 | 文档同步（本文件、`PHASE_C.md`） | grep 无"必须分两段"残留 | 完成 |

## 7. 门禁清单

- 矩阵：`-O0` / `-O1` 单次全量，`MATRIX DIFF PASS: 88818`。
- `--only 3` 单批回归（兜底路径仍可用）。
- `minicc_test.py --host-only`：`keep=None` 行为不变。
- `build_c.py`：正常通过；临时红线 700 会失败且 `MiniOS-C.img` 哈希不变。
- `bootstrap_stage2_test.py`、`smoke_test.py`、`--test-frontend` 全绿。
- `tools/check_header_sync.py` 36/36。

## 8. 风险

- **裁剪误删硬依赖** → 唯一硬依赖 `SHELL.MEX` 已由 boot 路径证明；矩阵全量回归
  是最终证据。
- **`keep` 名字拼错** → 直接报错，不再静默。
- **红线误伤** → 当前 free 632 sectors，阈值 128；A4 用 700 反向验证。
- **四数口径** → 统一走 `len(fs)`，`base + need == total` 恒成立。

## 9. 冻结决策

1. 不改 MiniFS 格式与区域布局。
2. 不为测试删除出厂文件。
3. 不做自动分段（B），保留 `--only`；`keep` 为将来的 B 留接口。
4. 红线 128 sectors（64 KB），构建期硬失败。
5. 矩阵不进 CI（CI 已约 45 分钟），只做本地/服务器门禁。
6. 矩阵的 `keep` 只保留 `SHELL.MEX`。
