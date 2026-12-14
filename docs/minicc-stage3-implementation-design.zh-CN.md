# stage-3 FAT32 数据盘实现设计（v2）

状态：**设计草案 v2（已吸收独立评审的阻断项），待冻结**。

上游：[docs/minicc-stage3-capacity-design.zh-CN.md](minicc-stage3-capacity-design.zh-CN.md)（v2，Phase 0 已通过）。

---

## 0. 相对 v1 的修正（评审结论）

v1 有 8 条阻断性错误，v2 全部改掉：

1. **删除 `STAGE3.BIN` 启动器**。v1 依据的"命令行上限 127 字节"是过期常量：
   ring-3 shell 现在是 `LINE_MAX 384`（`sdk/apps/shell/main.c:23`），而目标命令
   实测 **165 字节**，可以直接敲。`bootstrap_stage3_test.py:68` 的
   `SHELL_CMD_LIMIT=127` 连同它的注释（`gui.c: char cmd_buf[128]`）都要删掉。
   没有启动器，也就没有 argc 数错、`pid < 0`、失败要等满 600s 这一串问题。
2. **不再重构 `fat32_test.py`**。v1 想抽公共 `Fat32Image`，但 `fat32_test.py` 需要
   LFN 目录项、`DESKTOP` 子目录、`spc=8` 几何（CI 会跑
   `python3 c/tests/fat32_test.py 8`）；把 8.3-only 构造器扩成完整 FAT32 写入器
   风险远大于收益。改为**新写一个 stage-3 专用构造器**，`fat32_test.py` 一行不动。
3. **两个头文件名超 8.3**：`CODEGEN_X86.H`、`CG_INTERNAL.H` 都是 13 字符，
   FAT32 的 8.3 目录项写不进去。在 staged tree 里改名为 `CGX86.H`、`CGINT.H`
   （`HEADER_MAP` + `flat_include_rewrite` 同步），两个构建（宿主 CC2、guest CC3）
   用的是同一棵树，定点不受影响。
4. **根目录需要跨簇**：数据盘 22 个文件 × 32 B = 704 B > 512 B（一簇 16 项），
   构造器必须预分配 2 个根目录簇并串 FAT，`read_file()` 必须遍历根目录簇链。
5. **`[bootstrap] FILE=` 会带 `D:/` 前缀**：`SHA256.C` 原样打印 `argv[1]`，所以
   宿主正则要从 `FILE=CC3\.BIN` 改成 `FILE=(?:D:/)?CC3\.BIN`。
6. **CC3 编译必须带 `-DMINICC_GUEST`**：CC2 是用它编的，CC3 必须同样定义才能字节
   一致；而且 `[minicc] OK …` 的串口标记整段在 `#ifdef MINICC_GUEST` 里
   （`c/minicc/src/main.c:475-493`），少了它连等待标记都没有。
7. **`sync` 不能当门禁**：只读启动盘上 `sync` 会先尝试 SaveFS 快照并打印失败，
   但 FAT32 flush 在同一函数里照常执行。等 shell 回到提示即可，最多固定等 1 秒。
8. **旧的 3.5 MiB UMPZ 检查换成 4 MiB 模块窗口**：`build_stage2()` 里
   `image + bss > UMPZ_LOAD_MAX(0x380000)` 改成 `> BIG_CODE_STAGE_MAX(0x400000)`，
   `compress_umpz` 相关的三段检查整体删除。

另外：stage-3 **不在 CI 里**（CI 只跑到 `minicc_test.py`），关闭 XF-BOOTSTRAP-002
后由本地长测守护；`fat32_test.py` 的 `spc=8` 门禁保持不变（我们不碰它）。

---

## 1. 范围

把 `bootstrap_stage3_test.py` 从"造一张 1.28 MB 的自定义软盘"迁移到
"零售 `MiniOS-C.img` + 40 MB FAT32 数据盘"，关闭 XF-BOOTSTRAP-002。

**不改**：kernel、`build_c.py`、布局常量、零售镜像、`fat32_test.py`、
`minicc_test.py` 的注入路径（后续独立项）。

---

## 2. 现状流程（要替换的部分）

| 函数 | 作用 | 新方案 |
|---|---|---|
| `prepare_source_tree(td)` (L440) | 拍平/去注释 13 源 + 3 头 + blobs → `td/src/` | **保留**，另把头文件改名 |
| `build_stage2(td, names)` (L506) | 宿主编出 `CC2.BIN` | **保留**，换 4 MiB 上限检查 |
| `compress_umpz` + UMPZ 段 (L696-709) | CC2 压成 UMPZ 塞软盘 | **删除** |
| `assemble_floppy` (L540) | 把 1.28 MB 塞进 MiniFS | **删除** → `build_data_disk()` |
| `run_bootstrap` (L620) | 自定义软盘 + `cc …` | **改写**：零售盘 + 数据盘 + `exec D:/CC2.BIN …` |
| `stage3_cmd()` (L83) / `SHELL_CMD_LIMIT` | 拼命令并限制 127 | **删除**，改为直接拼 165 字节命令并断言 < 384 |

---

## 3. 关键约束（实测/代码核对）

1. 零售 `CC.BIN`（clang 构建，522,820 B）≠ `CC2.BIN`（MiniCC 自编译，1,023,904 B）；
   数据盘必须带 CC2，用 `exec D:/CC2.BIN …` 启动（Phase 0 实测）。
2. **shell 命令行 384 字节**（`LINE_MAX`），目标命令 165 字节，可直接敲；
   不需要启动器。命令构成：
   `exec ` (5) + `D:/CC2.BIN` (10) + ` -DMINICC_GUEST` (15) + ` -O1` (4)
   + 13×` D:/S01.C` (117) + ` -o D:/CC3.BIN` (14) = **165**。
3. `minios_spawn_req` 没有 cwd，子进程不继承 `cd`；所有路径必须写全 `D:/`。
4. 模块装载窗口 `BIG_CODE_STAGE_MAX = 4 MiB`（`kernel.c:2327`），CC2
   `image+bss ≈ 1,025,072 B`。
5. FAT32 8.3：base ≤ 8、ext ≤ 3；`CODEGEN_X86.H`/`CG_INTERNAL.H` 超标，需改名。
6. 根目录一簇 16 项（spc=1），22 个文件需要 2 簇。
7. 内核在 boot 时自动把 IDD 数据盘挂成 `D:`（Phase 0：`[blk] mounted D: (ATA)`）；
   FAT32 文件名比较走 `up_ascii`，`D:/S01.C` 能命中大写项。
8. `#embed "RT_BLOB.BIN"` 按当前文件目录解析，`D:/RT_EMBED.H` → `D:/RT_BLOB.BIN`。

---

## 4. 新流程

```
host:
  prepare_source_tree(td)     # 13 个 S??.C + MINICC.H/CGX86.H/CGINT.H + RT blobs
  build_stage2(td, names)     # 宿主 minicc_host -O1 -DMINICC_GUEST → CC2.BIN
  build_data_disk(td)         # 40 MB FAT32：CC2.BIN + td/src 全部文件（22 个）

guest（零售 MiniOS-C.img + 数据盘）:
  exec D:/CC2.BIN -DMINICC_GUEST -O1 D:/S01.C … D:/S13.C -o D:/CC3.BIN   # 165B
  exec D:/CC3.BIN D:/HELLO.C  -o D:/H3.BIN
  exec D:/H3.BIN                              # 期望 [minicc-hello] PASS
  exec D:/CC3.BIN D:/SHA256.C -o D:/SHA256.BIN
  exec D:/SHA256.BIN D:/CC3.BIN               # 打印 FILE=D:/CC3.BIN SIZE=… SHA256=…
  sync                                        # 只告警，不当门禁

host:
  FAT32 读回 D:/CC3.BIN → SHA-256（权威）
  与 guest 打印值（交叉）、与 CC2 的 SHA-256（fixed point）三方比对
```

---

## 5. 组件设计

### 5.1 `c/tests/fat32_image.py`（新，stage-3 专用）

只做 stage-3 需要的事：单分区 40 MB、spc=1、8.3 平坦目录、根目录可跨簇。

```python
SECTOR = 512

class Fat32Image:
    def __init__(self, path: Path, *, part_lba=2048, rsvd=32, nfats=2,
                 fat_sz=620, spc=1, part_secs=None, root_clusters=2) -> None
    def add_file(self, name: str, data: bytes) -> int    # 8.3 校验；返回首簇
    def finish(self) -> dict[str, int]                   # 写 MBR/VBR/FSInfo/FAT/根目录

def build_image(path: Path, files: dict[str, bytes]) -> dict[str, int]
def read_file(path: Path, name: str) -> bytes | None      # 根目录簇链 + 文件簇链
```

- 几何默认 `part_secs = 79872`（40 MB）；若 `spc != 1` 按
  `max(79872, 65525*spc + rsvd + nfats*fat_sz + 32)` 计算（本模块目前只用 spc=1，
  公式保留以保证不会写出不合法卷）。
- 目录布局：根目录簇 2 → 3（两条 FAT 链），数据从簇 4 开始；根目录写满 `0x00`
  终止符，`add_file()` 超出两簇即报错（22 项用 704 B，余量 320 B）。
- `add_file()` 拒绝非 8.3 名（`S01.C`、`MINICC.H`、`CGX86.H`、`CGINT.H`、
  `RT_BLOB.BIN`、`SHA256.C` 等全部通过），避免静默写出非法项。
- `read_file()`：遍历根目录簇链找短项 → 跟 FAT 链读 `size` 字节；8.3 名匹配。
- **不复用 `fat32_test.py` 的实现**：见 §0.2 的理由；两者互不影响。

### 5.2 `GuestSession` 增加附加磁盘

`minicc_test.py:1506`：

```python
def __init__(self, image, log, readonly=True, boot_wait=5.0,
             extra_drives: list[Path] | None = None):
    ...
    for drv in extra_drives or []:
        cmd += ["-drive", f"file={drv},if=ide,format=raw"]
```

默认 `None`，现有调用零变化；数据盘可写，软盘仍按 `readonly` 处理。

### 5.3 头文件改名

`c/tests/bootstrap_stage3_test.py`：

```python
HEADER_MAP = {
    "minicc.h": "MINICC.H",
    "codegen_x86.h": "CGX86.H",
    "codegen_internal.h": "CGINT.H",
    "rt_embed.h": "RT_EMBED.H",
}
```

`flat_include_rewrite()` 按同一张表重写 `#include` 行，宿主 CC2 与 guest CC3 看到
的树完全一致；模块里的 `#include "codegen_x86.h"` 会被改写成 `"CGX86.H"`。
文档字符串里的旧名字同步更新。

### 5.4 `bootstrap_stage3_test.py` 改造

| 新/改 | 说明 |
|---|---|
| `build_data_disk(td) -> Path` | `build_image()` 写 `td/stage3_data.img`；文件 = `CC2.BIN` + `td/src/` 全部；打印文件数/字节数/字节校验 |
| `run_bootstrap(td, data_img, scale)` | 断言 `mt.IMAGE` 为 1,474,560 B 且只读；`GuestSession(..., extra_drives=[data_img])`；发 §4 的命令；等 `[minicc] OK …` / `[minicc] FAIL …` 双标记 |
| `read_back_fat32(data_img, "CC3.BIN")` | 用 5.1 的 `read_file()` 读回 |
| `main()` | 删 UMPZ/assemble_floppy；`--keep` 保留数据盘 + bootstrap.log；保留 `--opt/--timeout-scale` |
| `stage3_cmd()` / `SHELL_CMD_LIMIT` | 删除；改为 `build_stage3_cmd()` 并断言 `len(cmd) < 380` |

标记与超时（保留 `--timeout-scale`）：

- 13 TU 编译 → 等 `[minicc] OK D:/CC3.BIN` 或 `[minicc] FAIL`（base 600s）；
- `D:/H3.BIN` 编译 → 等 `[minicc] OK D:/H3.BIN`（300s）；
- `exec D:/H3.BIN` → 等 `[minicc-hello] PASS`（120s）；
- `SHA256.BIN` 编译与运行 → 等 `[minicc] OK D:/SHA256.BIN` 和
  `[bootstrap] FILE=(D:/)?CC3.BIN …`（各 300s / 180s）；
- `sync` → 不解析结果，固定等 1s 后 quit；宿主随后从镜像读回校验。

固定断言：

- `mt.IMAGE` 1,474,560 B，全程只读；
- 每条 guest 命令 < 380 字节；
- 数据盘恰好 22 个文件（名单见 5.6）。

### 5.5 校验

1. **宿主读回（权威）**：`read_file(data_img, "CC3.BIN")` → SHA-256；
2. **guest 交叉**：解析 `[bootstrap] FILE=(?:D:/)?CC3\.BIN SIZE=(\d+) SHA256=([0-9a-f]{64})`；
3. 两者一致且等于 `CC2.BIN` 的 SHA-256，否则报 fixed point broken，附三元组。

### 5.6 数据盘文件清单（22）

`CC2.BIN`、`S01.C`…`S13.C`（13）、`MINICC.H`、`CGX86.H`、`CGINT.H`、
`RT_BLOB.BIN`、`RT_SLIM.BIN`、`RT_EMBED.H`、`HELLO.C`、`SHA256.C`。

---

## 6. 迁移顺序与门禁

| 步 | 内容 | 门禁 |
|---|---|---|
| I1 | 新增 `c/tests/fat32_image.py`（构造 + 读回） | 单元自检：造盘 → `read_file` 读回逐字节比对；再用宿主 `7z`/Python 校验 MBR 签名与根目录簇链（脚本内断言） |
| I2 | `GuestSession.extra_drives` | `minicc_test.py --host-only` PASS（默认行为不变） |
| I3 | 头文件改名 + `build_data_disk()` + 冒烟：`exec D:/CC2.BIN -DMINICC_GUEST -O1 -c D:/S01.C -o D:/S01.O`（触发 3 个头 + `#embed`） | 冒烟 PASS，`[minicc] OK D:/S01.O` |
| I4 | 完整 13 TU + HELLO + SHA256 + 宿主读回 | `BOOTSTRAP STAGE-3 FIXED-POINT PASS` |
| I5 | 删 `assemble_floppy`/UMPZ/旧命令路径；`--keep` 改数据盘 | 重跑 I4；`--test-frontend`、smoke |
| I6 | 关 XF-BOOTSTRAP-002、更新 `xfail.md` 与上游设计状态 | grep 无残留；本地长测通过 |

I3 用 `-c` 单 TU 而不是 HELLO.C：HELLO.C 不 include 编译器头、不触发 `#embed`，
挡不住 8.3/根目录/宏这三类问题。

---

## 7. 风险

- **`-c` 在 guest 里是否可用**：宿主 `minicc_host -c` 已验证；若 guest 驱动不支持
  `-c`，I3 改为编译 `S01.C`+`S02.C` 的完整链接（`S01` 提供 `main` 的话）并在设计
  里记录。这是 I3 要探明的第一件事。
- **22 项根目录**：构造器只用 2 簇，超限直接报错而不是写坏盘；`read_file` 有跨簇
  单测。
- **FAT32 写 1 MB 文件**：驱动用 u32 size/offset，无硬上限；现有 143 KB 写测试
  覆盖多簇。风险在 flush，靠 `sync` + QEMU 正常退出双保险。
- **`sync` 在只读盘上打印 FAILED**：只告警，不作为失败条件（§0.7）。
- **超时**：base 600s 沿用现有 420s 的余量；I4 记录真实耗时后可再调。
- **CI 不覆盖 stage3**：关闭 xfail 后靠本地长测；在 `xfail.md` 里注明"不进 CI"。
- **头文件改名**：只发生在 staged tree；若 `grep` 发现别处引用旧名，I3 一并修。

## 8. 决策

1. 直接敲 165 字节命令，**不做启动器**；`SHELL_CMD_LIMIT=127` 删除。
2. 新写 stage-3 专用 FAT32 构造器，**不重构 `fat32_test.py`**（其 spc=8 门禁保持不变）。
3. 头文件在 staged tree 里改名为 `CGX86.H` / `CGINT.H`。
4. 根目录 2 簇、`read_file` 走簇链；构造器对超限/非 8.3 名直接报错。
5. 权威校验 = 宿主读回；guest 打印值交叉。
6. `-DMINICC_GUEST` 必须出现在 guest 编译命令里。
7. 零售镜像零改动；stage3 不进 CI，本地长测守护。
