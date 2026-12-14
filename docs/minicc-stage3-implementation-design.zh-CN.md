# stage-3 FAT32 数据盘实现设计（v4）

状态：**已实现（2026-12-14）**。I1–I6 全部落地：
- I1 `c/tests/fat32_image.py`（构造器 + `read_file` + 自检：23 项回读、FAT1==FAT2、
  2 簇根目录、32+1 边界、无 0x08 卷标）；
- I2 `GuestSession(extra_drives=...)`（默认 None 行为不变，数据盘挂载实测）；
- I3 头文件改名 `CGX86.H`/`CGINT.H`、`build_data_disk()`、`FATBIG.BIN`，三条冒烟通过；
- I4 完整 13 TU 定点：CC2 == guest CC3 == 宿主读回，SHA-256 `7211cee0…733c06`，
  1,023,904 B；
- I5 删除 `assemble_floppy`/UMPZ/旧命令路径，重跑定点 + frontend + smoke；
- I6 `xfail.md` 关闭 XF-BOOTSTRAP-002，capacity doc 与本文件状态更新。

上游：[docs/minicc-stage3-capacity-design.zh-CN.md](minicc-stage3-capacity-design.zh-CN.md)（v2，Phase 0 已通过）。

---

## 0. 版本修正记录

### v1 → v2（第一轮评审）

删启动器（shell 实为 `LINE_MAX 384`）、不重构 `fat32_test.py`、头文件改名、
根目录跨簇、`FILE=` 正则、补 `-DMINICC_GUEST`、`sync` 只告警、4 MiB 上限
（v4 已更正：编译器自身仍是 3.5 MiB，见 §3.4）。

### v2 → v3（第二轮评审，全部为"按 v2 字面实现会失败"或门禁缺口）

1. **`prepare_source_tree` 的头文件循环也硬编码了旧名**（`bootstrap_stage3_test.py:465-467`），
   只改 `HEADER_MAP` 会产生"旧名头文件 + 新名 include"，`build_stage2` 立即失败。
   v3 规定：该循环改为单一来源（v4 进一步拆成 `SRC_HEADER_MAP` 与 `HEADER_MAP`
两张表：写入 3 个、include 重写 4 个，见 §5.3）。
2. **I3 的 `S01.C` 触发不了 `#embed`**：`S01`=`asm_x86.c` 只 include 三个头；
   `#embed "RT_BLOB.BIN"` 在 **`S02`=`builtin_inc.c`**。v3 的 I3 改跑**两条**
   `-c`：`S01.C`（三个头）和 `S02.C`（`RT_EMBED.H` + `#embed`）。
3. **I3 的 fallback 写错**：`main.c` 是 `S11`，不是 `S01`；`-c` 本来就不需要 main。
   同时删除"guest 可能不支持 `-c`"的错误风险（`main.c:256/418` 明确支持）。
4. **数据盘文件顺序必须固定**：否则 I3 可能只读根目录第 1 簇。v3 按 §5.6 的固定
   顺序构建，并断言 23 个唯一键（`td/src` 里**已含** `CC2.BIN`，不能再加一次）。
5. **根目录规则写死**：2 簇、第一簇 16 项写满且**不得有 0x00**、终止符只在最后一簇
   末尾、FAT1==FAT2、FSInfo 写入真实 free/next；I1 增加对应断言（含 32 项容量边界）。
6. **`[bootstrap]` 等待方式**：`wait_serial()` 是字节匹配，不能传正则。先等
   `b"[bootstrap] FILE="`，再对整行做 `(?:D:/)?CC3\.BIN` 正则。
7. **`sync` 收尾统一**：`sync` → 再发 `metrics` → 等 `[metrics]` → quit；不再写
   "等提示"和"固定 1s"两种说法。flush 另有 `fclose` + QEMU 正常 quit 兜底。
8. **spawn 失败仍会等满 600s**：shell 的 `Exec failed` 只走 console，不镜像串口。
   v3 明确接受这一点（I3 提前暴露路径问题），不再声称"没有 600s 问题"。
9. **I3 增加 1 MB 写/读回程序 `FATBIG.BIN`**，把"大文件写 + flush"风险从 I4 提前。
10. **旧文档/docstring 清理**：`bootstrap_stage3_test.py:6-22` 整段 docstring 在 I6
    更新；`docs/minicc-stage3-capacity-design.zh-CN.md:95` 的头名**已更新**，I6 只复核。

### v3 → v4（第三方 Gemini 评审，必须项）

11. **`HEADER_MAP` 不能整表塞进 `SRC_DIR` 循环**：第 4 项 `rt_embed.h` 在
    `c/minicc/gen/`，由 `make_compact_rt_embed()` 生成；按 v3 字面实现会在 I3
    直接 `FileNotFoundError`。v4 拆成 `SRC_HEADER_MAP`（3 个 `SRC_DIR` 头）+
    `HEADER_MAP = {**SRC_HEADER_MAP, "rt_embed.h": "RT_EMBED.H"}`，循环只走
    `SRC_HEADER_MAP`，`RT_EMBED.H` 仍由 `make_compact_rt_embed()` 写到
    `src / HEADER_MAP["rt_embed.h"]`。
12. **I3 的 `-c` 必须显式 `-o D:/Sxx.O`**：不传 `-o` 时 `make_default_output()`
    会把 `D:/S01.C` 变成裸名 `S01.o` 写进 RAMFS，串口标记也是 `[minicc] OK S01.o`
    （`main.c:70-109,372-377`），等待 `D:/S01.O` 必超时。v4 写死完整命令与等待串。
13. **多 token 等待**：`mt.wait_serial()` 只接受单个 `bytes`，不能"OK 或 FAIL"。
    v4 在 `bootstrap_stage3_test.py` 里扩展 `guest_cmd(..., fail_tokens=())` 做
    轮询快速失败，不动 `minicc_test.py`。
14. **I2 门禁没有覆盖 `GuestSession`**：`minicc_test.py --host-only` 走的是
    `run_qemu()`，根本不实例化 `GuestSession`。v4 的 I2 改为直接实例化两次
    （默认 `None` + `extra_drives=[data_img]`），并等 `[blk] mounted D:`。
15. **32 项满根目录没有 `0x00` 终止符**：`dir_find` 靠簇尾 EOC 结束。v4 规定
    终止符断言只在 `len(files) < 32` 时做；`==32` 时断言 32 槽全非零且末簇 FAT 为
    EOC；并明确**不写 `0x08` 卷标项**（否则只剩 31 槽）。
16. **`--opt` 插值与启动就绪**：guest 命令从 `OPT_FLAGS` 动态拼装（不能写死 `-O1`）；
    `main()` 前置检查改为 `mt.IMAGE`/`rt_slim_blob.bin`/`FATBIG.C`；进 `GuestSession`
    后先等 `[blk] mounted D:`，挂载失败 20s 内快速失败。
17. **常量与观测口径更正**：`MODULE_LOAD_MAX` 不存在，内核是
    `BIG_CODE_STAGE_MAX = 0x400000`（只限 image）；编译器 `cg_emit_ump1` 默认仍要求
    `image+bss <= UMP1_MAX_TOTAL (0x380000)`，所以 `build_stage2` 保持 3.5 MiB 检查。
    `sync` 的"告警"在 COM1 不可见，改为断言串口不出现 `[fat32] flush:` 错误。

---

## 1. 范围

把 `bootstrap_stage3_test.py` 从"1.28 MB 自定义软盘"迁移到"零售
`MiniOS-C.img` + 40 MB FAT32 数据盘"，关闭 XF-BOOTSTRAP-002。

**不改**：kernel、`build_c.py`、布局常量、零售镜像、`fat32_test.py`、
`minicc_test.py` 的注入路径（后续独立项）。

---

## 2. 现状（要替换的部分）

| 函数 | 作用 | 新方案 |
|---|---|---|
| `prepare_source_tree` (L440) | 拍平 13 源 + 3 头 + blobs → `td/src/` | 保留；头文件循环只走 `SRC_HEADER_MAP`（3 个） |
| `build_stage2` (L506) | 宿主编 `CC2.BIN` | 保留；检查维持 3.5 MiB（`UMP1_MAX_TOTAL`，与编译器一致） |
| `compress_umpz` 段 (L696-709) | CC2 压 UMPZ 塞软盘 | 删除 |
| `assemble_floppy` (L540) | 1.28 MB 塞 MiniFS | 删除 → `build_data_disk()` |
| `run_bootstrap` (L620) | 自定义软盘 + `cc …` | 改写：零售盘 + 数据盘 + `exec D:/CC2.BIN …` |
| `stage3_cmd` / `SHELL_CMD_LIMIT` | 拼命令 + 127 限制 | 删除；新命令断言 < 380 |

---

## 3. 关键约束（实测/代码核对）

1. 零售 `CC.BIN`（clang，522,820 B）≠ `CC2.BIN`（MiniCC 自编译，1,023,904 B）；
   数据盘必须带 CC2，`exec D:/CC2.BIN …` 启动（Phase 0 实测）。
2. shell 命令行上限 **384**（`LINE_MAX`），目标命令 **165 字节**：
   `exec `(5) + `D:/CC2.BIN`(10) + ` -DMINICC_GUEST`(15) + ` -O1`(4)
   + 13×` D:/S01.C`(117) + ` -o D:/CC3.BIN`(14)。
3. `minios_spawn_req` 无 cwd；所有路径写全 `D:/`。
4. **两个不同的上限**：内核装载窗口 `BIG_CODE_STAGE_MAX = 0x400000`（4 MiB，
   `kernel.c:2327`）只限制磁盘 image；编译器自身的 `cg_emit_ump1` 默认仍要求
   `image+bss <= UMP1_MAX_TOTAL = 0x380000`（3.5 MiB）。CC2 `image+bss ≈
   1,025,072 B`，两者都满足；`build_stage2` 的检查保持 **3.5 MiB**（与编译器一致），
   不要改成 4 MiB。
5. FAT32 8.3：base ≤ 8、ext ≤ 3；`CODEGEN_X86.H`/`CG_INTERNAL.H` 超标 → 改名。
6. 根目录一簇 16 项（spc=1）；数据盘 23 个文件 → 2 簇（32 项），
   guest 在 I3 写 S01.O / S02.O / BIG.BIN 三项 → 26。I3 与 I4 是**两次独立运行**：
I4 从 23 项起写 CC3/H3/SHA256/BIG 四项 → **27 ≤ 32**。
7. 内核 boot 自动挂载 IDE 数据盘为 `D:`（Phase 0：`[blk] mounted D: (ATA)`）。
8. `#embed "RT_BLOB.BIN"` 按当前文件目录解析（`D:/RT_EMBED.H` → `D:/RT_BLOB.BIN`）。
9. `-c` 在 guest 可用（`main.c:256` 设 `obj_mode`，`:418` 走 ELF 输出）。
10. MiniCC 的串口标记在 `#ifdef MINICC_GUEST` 内（`main.c:475-493`），
    所以 guest 编译命令必须带 `-DMINICC_GUEST`。

---

## 4. 新流程

```
host:
  prepare_source_tree(td)      # 13 个 S??.C + MINICC.H/CGX86.H/CGINT.H + RT blobs
  build_stage2(td, names)      # minicc_host <OPT_FLAGS> -DMINICC_GUEST → td/src/CC2.BIN
  build_fatbig(td)             # minicc_host 编 td/src/FATBIG.BIN（1MB 写/读回）
  build_data_disk(td)          # 40 MB FAT32，固定顺序 23 个文件

guest（零售 MiniOS-C.img + 数据盘）:
  exec D:/CC2.BIN -DMINICC_GUEST <OPT_FLAGS> D:/S01.C … D:/S13.C -o D:/CC3.BIN
  exec D:/CC3.BIN D:/HELLO.C  -o D:/H3.BIN
  exec D:/H3.BIN                                   # [minicc-hello] PASS
  exec D:/CC3.BIN D:/SHA256.C -o D:/SHA256.BIN
  exec D:/SHA256.BIN D:/CC3.BIN                    # FILE=D:/CC3.BIN SIZE=… SHA256=…
  exec D:/FATBIG.BIN                               # 1MB 写/读回 → FATBIG:OK
  sync
  metrics                                          # 确认 shell 处理完前两条
host:
  FAT32 读回 D:/CC3.BIN → SHA-256（权威）
  与 guest 打印值、CC2 的 SHA-256 三方比对
```

---

## 5. 组件设计

### 5.1 `c/tests/fat32_image.py`（新，stage-3 专用）

```python
SECTOR = 512

class Fat32Image:
    def __init__(self, path, *, part_lba=2048, rsvd=32, nfats=2,
                 fat_sz=620, spc=1, part_secs=79872, root_clusters=2)
    def add_file(self, name: str, data: bytes) -> int   # 8.3 校验；返回首簇
    def finish(self) -> dict[str, int]

def build_image(path, files: dict[str, bytes]) -> dict[str, int]
def read_file(path, name: str) -> bytes | None
```

**根目录规则（写死，I1 断言）**：

- 根目录占簇 2→3（FAT 链），数据从簇 4 开始；
- 第一簇写满 16 项，**不允许出现 `0x00` 项**；`0x00` 终止符紧跟在最后一项之后
  （`dir_find` 见 0x00 即停，见 `c/fat32.c:939`）；
- **终止符断言分两种**：`len(files) < 32` 时最后一簇末尾必须有 `0x00`；
  `len(files) == 32` 时 32 槽全部非零，靠末簇 FAT 的 EOC 结束（不能断言 0x00）；
- 根目录**不写 `0x08` 卷标项**（卷标已在 VBR，见 `c/fat32.c:671`），否则只剩 31 槽；
- 容量 32 项；第 33 项 `add_file()` 直接抛错（不写坏盘）；
- FAT1 与 FAT2 内容逐字节一致；
- FSInfo 写入 `free_clus = 总簇数 - 已分配`、`next_free = 下一个空簇`，
  lead/struct/trail 签名齐全；
- `add_file()` 拒绝非 8.3 名与重名；0 字节文件 `first_clus = 0` 且不分配簇；
- `read_file()` 遍历根目录簇链找短项，再跟文件簇链读 `size` 字节。

**不复用 `fat32_test.py`**：它需要 LFN、`DESKTOP` 子目录、`spc=8` 几何
（CI 跑 `fat32_test.py 8`），扩成完整写入器不划算；`fat32_test.py` 一行不改。

### 5.2 `GuestSession` 附加磁盘

```python
def __init__(self, image, log, readonly=True, boot_wait=5.0,
             extra_drives: list[Path] | None = None):
    ...
    for drv in extra_drives or []:
        cmd += ["-drive", f"file={drv},if=ide,format=raw"]
```

默认 `None`；数据盘可写，软盘保持 `readonly`。

### 5.3 头文件改名（单一来源）

```python
SRC_HEADER_MAP = {
    "minicc.h": "MINICC.H",
    "codegen_x86.h": "CGX86.H",
    "codegen_internal.h": "CGINT.H",
}
HEADER_MAP = {**SRC_HEADER_MAP, "rt_embed.h": "RT_EMBED.H"}
```

- `flat_include_rewrite()` 用 `HEADER_MAP`（4 项）重写 `#include`；
- `prepare_source_tree()` 的写入循环**只迭代 `SRC_HEADER_MAP`**（3 个头都在
  `c/minicc/src/`）；`rt_embed.h` 在 `c/minicc/gen/`，由 `make_compact_rt_embed()`
  生成，写到 `src / HEADER_MAP["rt_embed.h"]`（即 `src/RT_EMBED.H`）；
- `bootstrap_stage3_test.py:6-22` 的整段 docstring 在 I6 同步；
- `docs/minicc-stage3-capacity-design.zh-CN.md` 里的旧名已更新，I6 只复核。

### 5.4 `bootstrap_stage3_test.py` 改造

| 新/改 | 说明 |
|---|---|
| `build_data_disk(td) -> Path` | 固定顺序取 `td/src/` 文件（含 `CC2.BIN`），断言 23 个唯一名，再 `build_image()` |
| `build_fatbig(td)` | 宿主编 `td/src/FATBIG.BIN`（5.7；必须落在 `td/src`，否则 23 项断言失败） |
| `guest_cmd(s, cmd, ok_token, fail_tokens=(), timeout=...)` | 新增多 token 轮询：`fail_tokens` 里的 token **不带换行**，轮询内部按"命中且后面有 `\n`"判断，命中立即抛错；`minicc_test.py` 不动 |
| `run_bootstrap(td, data_img, scale)` | 断言 `mt.IMAGE` 1,474,560 B 且只读；`GuestSession(..., extra_drives=[data_img])`；**先等 `b"[blk] mounted D:"`（20s）再发命令** |
| `read_back_fat32(img, "CC3.BIN")` | `read_file()` 读回 |
| `main()` | 删 UMPZ/assemble_floppy；前置检查改为 `mt.IMAGE`（存在且 1,474,560 B）、`rt_blob.bin`、`rt_slim_blob.bin`、`c/tests/FATBIG.C`；`--keep` 保留数据盘 + 日志；保留 `--opt/--timeout-scale`，guest 命令从 `OPT_FLAGS` **动态拼装**（不能写死 `-O1`，否则 `--opt -O0` 时与宿主 CC2 不一致） |
| `stage3_cmd`/`SHELL_CMD_LIMIT` | 删除；新 `build_guest_compile_cmd()` 断言 `len < 380` |

等待标记（保留 `--timeout-scale`；`fail_tokens` 见上）：

| 命令 | 等待 |
|---|---|
| 13 TU 编译 | OK `b"[minicc] OK D:/CC3.BIN"`；FAIL `b"[minicc] FAIL"`（base 600s） |
| H3 编译 / 运行 | `[minicc] OK D:/H3.BIN` / `[minicc-hello] PASS` |
| SHA256 编译 / 运行 | `[minicc] OK D:/SHA256.BIN` / 先等 `b"[bootstrap] FILE="`，再正则解析整行 |
| FATBIG | `FATBIG:OK`；FAIL `FATBIG:FAIL` |
| 收尾 | `sync` → `metrics` → 等 `[metrics]` → quit |

固定断言：

- `mt.IMAGE` 1,474,560 B，全程只读、不注入；
- 每条 guest 命令 < 380 字节；
- 数据盘 23 个文件且顺序固定（§5.6）；
- 串口不出现 `b"[fat32] flush:"`（这是真正的刷盘错误；`sync` 的 SaveFS 失败只在
  console，不必理会）；
- spawn 失败（`Exec failed` 只在 console）会表现为 600s 超时——接受，由 I3 提前暴露。

### 5.5 校验

1. 宿主 `read_file(data_img, "CC3.BIN")` → SHA-256（权威）；
2. guest 打印行正则 `\[bootstrap\] FILE=(?:D:/)?CC3\.BIN SIZE=(\d+) SHA256=([0-9a-f]{64})`；
3. 两者一致且等于 CC2 的 SHA-256，否则报固定点破坏，附三元组。

### 5.6 数据盘文件（23，固定顺序）

```
CC2.BIN
S01.C … S13.C          (13)
MINICC.H  CGX86.H  CGINT.H
RT_BLOB.BIN  RT_SLIM.BIN  RT_EMBED.H
HELLO.C  SHA256.C
FATBIG.BIN
```

- `td/src` 里 `CC2.BIN` 已由 `build_stage2()` 生成，`build_data_disk` 直接用它，
  **不要**在列表里再加一次；
- 前 16 项落在根目录簇 2，其余落在簇 3；I3 的 `S01.C`（#2）读 `CGINT.H`（#17），
  `S02.C` 读 `RT_EMBED.H`（第 20 项）并触发 `#embed "RT_BLOB.BIN"`（第 18 项），
  两者都在簇 3 → 覆盖第二簇。

### 5.7 `c/tests/FATBIG.C`（新，宿主编译）

```c
#include <stdio.h>
#include <minios.h>

static char buf[4096];

int main(void)
{
    unsigned int i, j;
    FILE *f = fopen("D:/BIG.BIN", "wb");
    if (!f) { minios_serial_write("FATBIG:FAIL\n", 12); return 1; }
    for (i = 0; i < 4096; i++) buf[i] = (char)(i * 31u + 7u);
    for (j = 0; j < 256; j++)               /* 256 × 4 KiB = 1 MiB */
        if (fwrite(buf, 1, sizeof(buf), f) != sizeof(buf)) {
            fclose(f);
            minios_serial_write("FATBIG:FAIL\n", 12);
            return 1;
        }
    fclose(f);
    f = fopen("D:/BIG.BIN", "rb");
    if (!f) { minios_serial_write("FATBIG:FAIL\n", 12); return 1; }
    for (j = 0; j < 256; j++) {
        if (fread(buf, 1, sizeof(buf), f) != sizeof(buf)) goto fail;
        for (i = 0; i < 4096; i++)
            if ((unsigned char)buf[i] != (unsigned char)(i * 31u + 7u))
                goto fail;
    }
    fclose(f);
    minios_serial_write("FATBIG:OK\n", 10);
    return 0;
fail:
    fclose(f);
    minios_serial_write("FATBIG:FAIL\n", 12);
    return 1;
}
```

宿主用 `minicc_host` 编成 `td/src/FATBIG.BIN`（与 CC2.BIN 同目录，供 `build_data_disk`
统一取件）；I3 里运行一次，提前验证
1 MB 写/flush/回读。

---

## 6. 迁移顺序与门禁

| 步 | 内容 | 门禁 |
|---|---|---|
| I1 | `fat32_image.py` 构造 + `read_file` | 自检脚本：23 个文件逐字节回读；MBR 0x55AA；FAT1==FAT2；根目录簇 2→3、簇 2 无 0x00；`len<32` 时断言末尾 0x00，`==32` 时断言 32 槽非零 + EOC；FSInfo 数值；根目录无 `0x08` 卷标；**显式 32 个成功 + 第 33 个抛错** |
| I2 | `GuestSession.extra_drives` | 不做 `--host-only`（它不经过 `GuestSession`）；I2 里**先用 I1 的构造器造最小盘** `data_img = build_image(td/"i2.img", {"SEED.TXT": b"x"})`，再实例化两次：`extra_drives=None` 能启动、`extra_drives=[data_img]` 的串口出现 `[blk] mounted D:` |
| I3 | 头名改名 + `build_data_disk` + `FATBIG.BIN`；冒烟三条：`exec D:/CC2.BIN -DMINICC_GUEST <OPT_FLAGS> -c D:/S01.C -o D:/S01.O`、`… S02.C -o D:/S02.O`、`exec D:/FATBIG.BIN` | 等 `[minicc] OK D:/S01.O`、`[minicc] OK D:/S02.O`、`FATBIG:OK`；证明根目录两簇、三头、`#embed`、1 MB 写读 |
| I4 | 完整 13 TU + HELLO + SHA256 + 宿主读回 | `BOOTSTRAP STAGE-3 FIXED-POINT PASS` |
| I5 | 删 `assemble_floppy`/UMPZ/旧命令；`--keep` 改数据盘 | 重跑 I4；`--test-frontend`、smoke |
| I6 | 关 XF-BOOTSTRAP-002；更新 `xfail.md`、复核 capacity doc 头名（已改）、改 docstring | grep 无活跃旧名；本地长测通过 |

---

## 7. 风险

- **`add_file()` 的 32 项容量**：数据盘 23 项；I3 后 26 项、I4 后 27 项（CC3/H3/
  SHA256/BIG），余 5 项；第 33 项直接报错，不写坏盘。
- **FAT32 大文件**：`FATBIG.BIN` 在 I3 覆盖 1 MB 写/读；驱动用 u32 size/offset，
  无硬上限。
- **spawn 失败**：接受 600s 超时（`Exec failed` 不镜像串口）；I3 的 `-c` 冒烟能
  提前暴露路径问题。
- **sync**：`sync` 在只读软盘上会走 SaveFS 并失败，但 FAT32 仍会 flush；该失败只在
  console，COM1 看不到。判据改为**串口不出现 `b"[fat32] flush:"`**；数据落地另有
  `fclose` + QEMU 正常 quit 双保险。
- **超时**：13 TU base 600s（原 420s 有余量）；I4 记录真实耗时后再调。
- **CI 不覆盖 stage3**：关闭 xfail 后靠本地长测，`xfail.md` 注明。
- **头文件改名**：只影响 staged tree；I6 grep 清理旧名。

## 8. 决策

1. 直接敲 165 字节命令，无启动器；`SHELL_CMD_LIMIT=127` 删除。
2. 新写 stage-3 专用 FAT32 构造器，不动 `fat32_test.py`（`spc=8` 门禁保持）。
3. 头文件在 staged tree 改名 `CGX86.H`/`CGINT.H`；`SRC_HEADER_MAP`（3 个）负责
   写入循环，`HEADER_MAP`（4 个）负责 include 重写单一来源。
4. 根目录 2 簇、FAT1==FAT2、FSInfo 真实值、无 `0x08` 卷标；`0x00` 断言只在
   `len<32` 时做，32 项满则靠 EOC。
5. 数据盘 23 个文件固定顺序；`CC2.BIN` 与 `FATBIG.BIN` 都取自 `td/src`，不重复追加。
6. 权威校验 = 宿主读回；guest 打印值交叉。
7. `-DMINICC_GUEST` 必须在 guest 编译命令里；`--opt` 必须插值进 guest 命令。
8. I3 覆盖：三头（S01）、`#embed`（S02）、1 MB 写读（FATBIG），全部显式 `-o D:/…`。
9. 零售镜像零改动；stage3 不进 CI，本地长测守护。
10. 多 token 等待（`fail_tokens`）在 `bootstrap_stage3_test.py` 内实现，不动
    `minicc_test.py`；I2 门禁必须真正实例化 `GuestSession`。
