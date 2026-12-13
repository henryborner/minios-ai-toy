# stage-3 FAT32 数据盘实现设计（v1 草案）

状态：**设计草案，未实现**。冻结后按第 6 节的顺序落地。

上游：[docs/minicc-stage3-capacity-design.zh-CN.md](minicc-stage3-capacity-design.zh-CN.md)（v2，Phase 0 已通过）。

---

## 1. 范围

把 `bootstrap_stage3_test.py` 从"造一张 1.28 MB 的自定义软盘"迁移到
"零售 `MiniOS-C.img` + 40 MB FAT32 数据盘"，让 stage-3 在没有测试专用文件的
零售盘上跑通，并关闭 XF-BOOTSTRAP-002。

**不改**：kernel、`build_c.py`、布局常量、零售镜像内容、`minicc_test` 的注入路径
（后者是独立后续项）。

---

## 2. 现状流程（要替换的部分）

`bootstrap_stage3_test.py`：

| 函数 | 作用 | 新方案 |
|---|---|---|
| `prepare_source_tree(td)` (L440) | 拍平/去注释 13 个源 + 3 头 + blobs，写 `td/src/` | **保留**（宿主编译 CC2 仍需要） |
| `build_stage2(td, names)` (L506) | 宿主 `minicc_host -O1 -DMINICC_GUEST` 编出 `CC2.BIN` | **保留** |
| `compress_umpz(...)` + UMPZ 检查 (L696-709) | 把 CC2 压成 UMPZ 塞软盘 | **删除**（数据盘直接放 raw `CC2.BIN`） |
| `assemble_floppy(td, names)` (L540) | 把源码/编译器/blob 塞进 1.01 MB MiniFS | **删除**，换成 `build_data_disk()` |
| `run_bootstrap(td, img, scale)` (L620) | 用自定义软盘启动，`cc …` 编译，guest 自己算哈希 | **改写**：零售盘 + 数据盘，`exec D:/STAGE3.BIN` 启动器 |
| `stage3_cmd()` (L83) | 拼 `cc -O1 S01.C … -o CC3.BIN` | **删除**（改由启动器构造 argv） |

---

## 3. 关键约束（实测 + 代码）

1. **与零售编译器无关**：Phase 0 证明零售 `CC.BIN`（clang 构建，522,820 B）≠
   `CC2.BIN`（MiniCC 自编译，1,023,904 B）。数据盘必须带 `CC2.BIN`，用
   `exec D:/CC2.BIN …` 启动。
2. **shell 命令行上限 127 字节**（`gui.c` 的 `char cmd_buf[128]`，
   `bootstrap_stage3_test.py:SHELL_CMD_LIMIT=127`）。13 个绝对路径直接敲是

   ```
   exec D:/CC2.BIN -O1 D:/S01.C … D:/S13.C -o D:/CC3.BIN
   = 5 + 10 + 4 + 13×9 + 14 = 150 字节  > 127
   ```

   **敲不下**。而 `minios_spawn_req` 没有 cwd 字段，子进程也不继承 shell 的
   `cd`，所以不能靠 `cd D:/` + 相对路径缩里程。
3. **绕法：数据盘上带一个启动器 `STAGE3.BIN`**（本次设计新增）。命令行只需要
   `exec D:/STAGE3.BIN`（19 字节，`cd D:/` 后是 `exec STAGE3.BIN`，17 字节），
   由它用 `minios_spawn_ex()` 把 16 个 argv 直接交给 `CC2.BIN`。这是**测试专用**
   程序，只存在于数据盘，不进零售镜像，符合零售盘原则。
4. **模块装载窗口**：`BIG_CODE_STAGE_MAX = 4 MiB`（`kernel.c:2327`），CC2 的
   `image+bss ≈ 1,025,072 B`，余量充足；不再需要 UMPZ 的 3.5 MiB 检查。
5. **FAT32 挂载顺序**：启动时 `blk_init()` 按块设备顺序挂载，唯一的 IDE 数据盘
   就是 `D:`（Phase 0 实测 `[blk] mounted D: (ATA)`）。

---

## 4. 新流程

```
host:
  prepare_source_tree(td)        # 13 源 + 3 头 + RT blobs → td/src/
  build_stage2(td, names)        # 宿主编出 CC2.BIN
  build_stage3_launcher(...)     # 宿主用 minicc_host 编 STAGE3.BIN（新）
  build_data_disk(td)            # 40 MB FAT32：CC2.BIN + STAGE3.BIN + src/ 全部文件

guest（零售 MiniOS-C.img + 数据盘）:
  exec D:/STAGE3.BIN             # → spawn D:/CC2.BIN -O1 D:/S01.C … -o D:/CC3.BIN
  exec D:/CC3.BIN D:/HELLO.C  -o D:/H3.BIN      # 冒烟
  exec D:/H3.BIN                                # 期望 [minicc-hello] PASS
  exec D:/CC3.BIN D:/SHA256.C -o D:/SHA256.BIN  # 交叉校验工具
  exec D:/SHA256.BIN D:/CC3.BIN                 # 打印 SIZE/SHA256
  sync                                          # 刷盘，确保 CC3.BIN 落进镜像

host:
  FAT32 读回 D:/CC3.BIN → SHA-256            # 权威
  与 guest 打印的 SHA-256 比对（不一致即失败）
  与 CC2 的 SHA-256 比对（fixed point）
```

---

## 5. 组件设计

### 5.1 `c/tests/fat32_image.py`（新模块，共享）

把 `fat32_test.py` 里手写的 MBR/VBR/FSInfo/FAT 构造抽出来，两边共用：

```python
SECTOR = 512

class Fat32Image:
    def __init__(self, path: Path, *, part_lba=2048, rsvd=32, nfats=2,
                 fat_sz=620, spc=1, part_secs=79872) -> None
    def add_file(self, name: str, data: bytes) -> int   # 8.3 名，返回首簇
    def add_raw_dirent(self, entry: bytes) -> None      # 32 B，给 LFN 种子用
    def finish(self) -> dict[str, int]                  # 写盘，返回几何参数

def build_image(path: Path, files: dict[str, bytes]) -> dict[str, int]
def read_file(path: Path, name: str) -> bytes | None     # 8.3 名，读回文件（校验用）
```

- 几何常量（`part_lba=2048, rsvd=32, nfats=2, fat_sz=620, spc=1, part_secs=79872`）
  与 `fat32_test.py` 现有实现逐字节一致；`part_secs` 保留 40 MB 基线。
- `fat32_test.py` 迁移到该模块：MBR/VBR/FSInfo/FAT 由模块写，**LFN 目录项仍由
  `fat32_test.py` 自己构造**，经 `add_raw_dirent()` 塞进去。迁移后 `fat32_test.py`
  的磁盘镜像语义不变，用该测试自身作为门禁。
- `read_file()` 按名查根目录、跟簇链读数据，给 5.5 的宿主读回用；只支持 8.3 名。
- 8.3 名限制：stage3 的文件名（`S01.C`、`CC2.BIN`、`MINICC.H` 等）全部满足。

### 5.2 `GuestSession` 增加附加磁盘

`minicc_test.py:1506`：

```python
def __init__(self, image, log, readonly=True, boot_wait=5.0,
             extra_drives: list[Path] | None = None):
    ...
    for drv in extra_drives or []:
        cmd += ["-drive", f"file={drv},if=ide,format=raw"]
```

- 默认 `None`，所有现有调用零变化；
- 数据盘**必须可写**（不是 `readonly`），只影响附加的 `-drive`，不影响软盘的
  `readonly` 语义。

### 5.3 `c/tests/STAGE3.C`（新，启动器）

```c
#include <minios.h>

static const char *const kArgs[] = {
    "D:/CC2.BIN", "-O1",
    "D:/S01.C", "D:/S02.C", ... "D:/S13.C",
    "-o", "D:/CC3.BIN", 0
};

int main(void)
{
    struct minios_spawn_req req;
    int pid, rc;

    req.name = "D:/CC2.BIN";
    req.argv = kArgs;
    req.argc = 16;              /* name + -O1 + 13 sources + -o + output */
    req.console_id = -1;
    req.pipe_in = -1;
    req.pipe_out = -1;
    req.flags = 0;

    pid = minios_spawn_ex(&req);
    if (pid < 0) { minios_serial_write("STAGE3:SPAWN-FAIL\n", 18); return 1; }
    rc = minios_wait(pid, 0);
    if (rc != 0) { minios_serial_write("STAGE3:FAIL\n", 12); return 1; }
    minios_serial_write("STAGE3:DONE\n", 12);
    return 0;
}
```

- 由宿主在 `build_stage3_launcher(names, opt_flags)` 里用 `minicc_host` 编译（与
  HELLO.C 同一路径），产物进数据盘；
- `STAGE3.C` **不手写**：宿主按 `prepare_source_tree()` 返回的 13 个名字和
  `--opt` 的值生成源码文本（`kArgs` 里的 `-O1` 跟着 `OPT_FLAGS` 走），避免文件名
  和编译选项出现第二份硬编码。

### 5.4 `bootstrap_stage3_test.py` 改造

| 新/改 | 说明 |
|---|---|
| `build_data_disk(td) -> Path` | 用 5.1 建 `td/stage3_data.img`；写入 `CC2.BIN`、`STAGE3.BIN`、`td/src/` 全部文件；打印文件数/字节数 |
| `run_bootstrap(td, data_img, scale)` | 用**未被修改的** `mt.IMAGE` 启动（断言 1,474,560 B），`GuestSession(..., extra_drives=[data_img])`；依次发第 4 节的命令；结束前发 `sync`；等待标记 |
| `read_back_fat32(data_img, "CC3.BIN")` | 用 5.1 模块里的读取器（新增 `read_file()`）取回 CC3，返回 bytes |
| `main()` | 删掉 UMPZ/assemble_floppy 段；`--keep` 改为保留数据盘 + bootstrap.log；保留 CC2 尺寸/`image+bss <= 4 MiB` 检查 |
| `stage3_cmd()`, `SHELL_CMD_LIMIT` 检查 | 删除（不再需要拼长命令） |

标记与超时：

- `exec D:/STAGE3.BIN` → 等 `STAGE3:DONE`（base 600s，编译 13 个 TU）；
- `exec D:/CC3.BIN D:/HELLO.C -o D:/H3.BIN` → 等 `[minicc] OK D:/H3.BIN`（300s）；
- `exec D:/H3.BIN` → 等 `[minicc-hello] PASS`（120s）；
- `exec D:/CC3.BIN D:/SHA256.C -o D:/SHA256.BIN` → 等 `[minicc] OK D:/SHA256.BIN`；
- `exec D:/SHA256.BIN D:/CC3.BIN` → 等 `[bootstrap] FILE=CC3.BIN …`；
- `sync` → 等 shell 回到提示（或固定 sleep 1s，再 quit）。

固定断言：

- `mt.IMAGE` 必须是 1,474,560 B，且测试全程只以只读方式挂载它（不注入）；
- 每条发往 guest 的命令长度 < 96 字节（`SHELL_CMD_LIMIT` 是 127，留余量）；
- 数据盘里必须恰好有：`CC2.BIN`、`STAGE3.BIN`、13 个 `S??.C`、3 个头文件、
  `RT_BLOB.BIN`、`RT_SLIM.BIN`、`RT_EMBED.H`、`HELLO.C`、`SHA256.C`。

### 5.5 校验

1. **宿主读回**（权威）：从 FAT32 镜像里读 `CC3.BIN`，算 SHA-256；
2. **guest 交叉**：解析 `[bootstrap] FILE=CC3.BIN SIZE=… SHA256=…`；
3. 两者必须一致，且等于 `CC2.BIN` 的 SHA-256；否则报 fixed point broken，附
   SIZE/SHA 三元组。

为什么保留 guest 交叉：它验证"CC3 能正确编译并运行 SHA256.C"，是链路的一部分；
但权威值取宿主读回，避免"用被测编译器验证它自己"的循环依赖。

---

## 6. 迁移顺序与门禁

| 步 | 内容 | 门禁 |
|---|---|---|
| I1 | 新增 `c/tests/fat32_image.py`，`fat32_test.py` 迁到它 | `python c/tests/fat32_test.py` PASS（两个 session） |
| I2 | `GuestSession` 加 `extra_drives` | `minicc_test.py --host-only` PASS（默认 None 行为不变） |
| I3 | 新增 `STAGE3.C` + 宿主编译 + `build_data_disk()`；先只验证"数据盘上 13 个源 + CC2 可被 guest 读取"（用 `exec D:/CC2.BIN D:/HELLO.C -o D:/H3.BIN` 冒烟，不跑 13 TU） | 冒烟 PASS |
| I4 | 跑完整 stage-3（13 TU + 哈希校验 + 宿主读回） | `BOOTSTRAP STAGE-3 FIXED-POINT PASS` |
| I5 | 删除 `assemble_floppy`/UMPZ 段/旧命令路径；`--keep` 改数据盘 | 重跑 I4；`--test-frontend`、smoke |
| I6 | 更新 `c/tests/xfail.md`（关闭 XF-BOOTSTRAP-002）、设计文档状态、镜像仓同步（若 `src/` 无变化则不需要） | 文档 grep 无残留 |

I3 单独设一步的原因：13 TU 的 guest 编译可能几分钟，先用小冒烟把"盘/路径/spawn"
问题挡在前面，避免每次迭代都等满编译。

---

## 7. 风险

- **FAT32 写出实现被迁移坏**：`fat32_test.py` 是现成门禁，I1 单独提交可回退。
- **`minios_spawn_ex` 的 argv 生命周期**：启动器进程在 `minios_wait()` 期间保持
  存活，`kArgs` 是静态数组，安全。
- **guest 编译时间**：13 TU 在 FAT32 上读 851 KB，比 MiniFS 慢；超时给到 600s，
  `--timeout-scale` 保留。
- **数据盘盘符不是 D:**：GUI/Shell 会先挂载内置 RAMFS 为 C:，ATA 卷从 D: 起；
  若未来镜像自带第二块盘，`STAGE3.C` 里的 `D:/` 需参数化——本次先按约定写死，
  并在启动器里打印实际 cwd/盘符以便诊断。
- **`SHELL_CMD_LIMIT`**：新流程最长命令 50 字节左右，天然满足；I3 里加一条断言
  （所有 guest 命令 < 96）防止以后又长回去。
- **`--keep` 语义变化**：以前保留"测试软盘"，现在保留"数据盘 + 日志"；文档里写清。

## 8. 决策（本次设计）

1. 用 **`STAGE3.BIN` 启动器**绕过 127 字节命令行限制；不改 shell/kernel 缓冲区。
2. FAT32 构造抽成 `c/tests/fat32_image.py`，`fat32_test.py` 与 stage3 共用；
   LFN 目录项留在 `fat32_test.py` 侧（`add_raw_dirent`）。
3. 权威校验 = 宿主从 FAT32 镜像读回 CC3.BIN 算 SHA-256；guest 打印值作交叉。
4. 数据盘 40 MB（`part_secs=79872`、`spc=1`、`fat_sz=620`），与 Phase 0 实测一致。
5. 零售镜像零改动；所有测试文件只在数据盘。
6. 保留 `--timeout-scale`、`--keep`、`--opt` 选项语义（`--keep` 内容变化见 5.4）。
