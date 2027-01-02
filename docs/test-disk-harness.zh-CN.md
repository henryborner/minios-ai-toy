# MiniOS 独立测试盘（D:）与测试资产隔离

状态：**已实现**。日期：2027-01-01。基线：`a81d9dc`（futex 同步原语完成之后）。

## 1. 背景与目标

- 出厂 `MiniOS-C.img` 是 1.44 MB 系统软盘。此前有两类测试资产进入过它：
  1. fixture 测试（SDK、线程、futex、pipe）在测试时把 `*.MEX` 注入系统镜像副本的
     MiniFS 后再启动。注入虽然不改生产镜像，但测试夹具与系统盘容量/目录耦合，测试越
     来越多时会受 `FS_MAX_BYTES` 与 SaveFS 预算牵制。
  2. 旧内核/UI 测试载荷（`BIG512.BIN`、`UMTEST.BIN`、`CLOSETEST.MEX`、`MODALTEST.MEX`、
     `TEST.TXT` 等 24 个文件）本来就被打进生产 MiniFS，共 22,968 B 文件内容（含目录/对齐
     后释放 61 个扇区）。这些不是产品功能，却占着系统盘。
- 目标：**生产系统软盘只放产品应用、示例与运行库；测试夹具/测试数据放独立 FAT32 磁盘
  （内核自动挂载为 `D:`）**。测试时系统软盘始终以 `readonly=on` 挂载，不创建系统盘副本、
  不改 MiniFS。

## 2. 设计与实现

### 2.1 `c/tests/test_disk.py`

- `build(out, files)`：调用 `c/tests/fat32_image.py` 生成 40 MB MBR/FAT32 镜像；
  `files` 的值可以是 `bytes`、`str`、`Path`；文件名统一转大写并放到根目录（该 builder
  当前只支持 8.3 短名，测试夹具都用短名）。
- `wait_mount(log, letter="D", timeout=20)`：轮询内核的
  `[blk] mounted D:` 串口标记，确认测试盘已经挂载后再输入命令。
- 生成、挂载、关闭、删除都在各测试的临时目录完成；CI 不产生持久镜像。

### 2.2 启动与执行路径

- `c/tests/sdk_mex_test.GuestSession(image, log, extra_drives=None)` 增加可选的 IDE
  数据盘：`-drive file=<testdisk>,if=ide,format=raw`；系统软盘仍是
  `if=floppy,readonly=on`，并保留 `-boot a`。
- 测试直接运行 `D:/FUTEX.MEX`、`D:/THREAD.MEX`、`D:/PIREF.MEX`、`D:/ABI.MEX` 等；
  fixture 内的子进程也使用完整 `D:/...` 路径（`minios_spawn_args` / `minios_spawn_ex`
  经 VFS 的 FAT32 路径加载）。
- `c/tests/sdk_mex_test.py`、`thread_test.py`、`futex_test.py`、`pipe_refcount_test.py`
  已删除 `inject()` 私有软盘路径，改为只读生产镜像 + D: 测试盘。
- `c/tests/tools_mex_test.py` 把 `TEST.TXT` 放到测试盘，`xxd D:/TEST.TXT ...`；
  它补上了 `-boot a`，避免加入 IDE 测试盘后 BIOS 选错启动设备；系统软盘改为
  `readonly=on` 并在测试前后校验 SHA-256。`clock_term_test.py` 与
  `tools/keyboard_test.py` 的只读启动也已一并修正。
- `tools/smoke_test.boot(..., extra_drives=None)` 支持额外数据盘；`ui_close_test.py` /
  `ui_modal_test.py` 从测试盘运行 `CLOSET.MEX` / `MODALT.MEX`（测试盘侧 8.3 别名，
  MEX 内 `app_name` 仍为 `CLOSETEST` / `MODALTEST`）。
- `c/gui.c` 的旧调试/测试命令 `modtest`、`big512`、`utest`、`uargs` 改为从
  `D:/...` 加载；没有测试盘时它们与原行为一样报加载失败，不再依赖生产 MiniFS。
- `c/tests/test_disk.py` 的 40 MB 容量对现有夹具非常宽裕（当前最大夹具约 30 KB 未压缩，
  BSS 在进程虚拟内存中，不占磁盘）。

### 2.3 生产 MiniFS 只保留产品/示例

`c/build_c.py` 从 `shipped_files` 删除以下 24 个测试专用文件：

- 旧内核/模块测试载荷：`DISK.BIN`、`MODTEST.BIN`、`UMTEST.BIN`、`PARENT.BIN`、
  `PARENT2.BIN`、`FD.BIN`、`CHILD5.BIN`、`STATUS.BIN`、`RAMFS.BIN`、`ARG.BIN`、
  `ARGS.BIN`、`HEAP.BIN`、`TERM.BIN`、`BIGARG.BIN`、`BIGWRITE.BIN`、`DIR.BIN`、
  `SPIN.BIN`、`BIG512.BIN`、`BRK.BIN`、`CRASH.BIN`、`DIV0.BIN`、`TEST.TXT`
- UI 测试应用：`CLOSETEST.MEX`、`MODALTEST.MEX`

同时新增 `TEST_ONLY_MINIFS` 禁止集合，构建时如果这些名字（或 fixture 名字
`CLIINFO.MEX`/`ABI.MEX`/`PPROD.MEX`/`SPINNY.MEX`/`BADABI.MEX`/`UTEST.MEX`/
`THREAD.MEX`/`FUTEX.MEX`/`PIREF.MEX`，以及测试盘 8.3 别名 `CLOSET.MEX`/`MODALT.MEX`）
出现在 `shipped_files` 中会立即失败，防止以后把它们重新塞回系统盘。旧测试二进制仍可由
`build_c.py` 生成到 `c/build/`，但不会被打包。

结果（2027-01-01 本地构建）：

- 生产 MiniFS：**27 个文件 / 767,287 B**（之前 51 个文件 / 790,255 B；文件内容减少
  22,968 B，目录/对齐后扇区占用从 1,574 降到 **1,513**，空闲从 402 升到
  **463 sectors = 237,056 B**）。随后内嵌头空白压缩与 UMPZ 深度压缩使 CC.BIN 再降，
  CC.MEX 外层压缩对已压缩数据的收益变小，当前为 **1,517 sectors / 空闲
  459 sectors（235,008 B）**。
- 内核代码仍为 186,208 B / 262,144 B，CC.BIN 深度压缩后 351,960 B / 524,288 B，
  `MiniOS-C.img` 仍精确为 1,474,560 B。
- 保留的产品/示例文件包括 `CC.MEX`、`MPY.BIN`、全部系统应用/demo（`SHELL.MEX`、
  `THREADS.MEX` 等）、以及 `HELLO.C`/`DRAW.C`/`HELLO.BIN` 示例。

## 3. 验证

以下均在本次迁移后实际运行通过：

- `python c/build_c.py`（构建、MiniFS 预算与 `TEST_ONLY_MINIFS` 检查）
- `python c/tests/sdk_mex_test.py`：6/6（test disk 6 files，`D:/CLIINFO.MEX`、
  `D:/DEMO.MEX`、`D:/ABI.MEX`、`D:/BADABI.MEX`；uploadb/guest compile 仍走 RAMFS）
- `python c/tests/thread_test.py`：24/24，`D:/THREAD.MEX`
- `python c/tests/futex_test.py`：30/30，`D:/FUTEX.MEX`（含 Ctrl-C 三次注入）
- `python c/tests/pipe_refcount_test.py`：T1–T19 ALL PASS，`D:/PIREF.MEX`
- `python c/tests/tools_mex_test.py`：8/8，`xxd D:/TEST.TXT` 与其余产品工具
- `python tools/smoke_test.py`：PASS
- `python tools/ui_close_test.py`、`tools/ui_modal_test.py`：PASS（从 D: 运行）
- `python c/tests/clock_term_test.py`（5/5）、`tools/keyboard_test.py`：PASS
  （均以只读生产软盘运行）
- `python c/tests/shell_mex_test.py`：8/8；`kernel_k4_test.py`、`kernel_k5_test.py`、
  `kernel_k6_test.py`、`kernel_k9_test.py`、`kernel_k10_test.py`：全部 PASS
- `python c/tests/minicc_test.py`：PASS（host corpus + in-guest E2E）
- `python tools/check_header_sync.py`：OK；MiniCC `--rt-only --test-frontend --host`
  （1623 checks，0 failures）与 `--cc` 在镜像同步时运行通过。

## 4. 使用方式（给后续测试）

```python
sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_disk
import sdk_mex_test as base

disk = test_disk.build(td / "TESTDISK.IMG", {"NEWTEST.MEX": out_path})
with base.GuestSession(base.IMAGE, log, extra_drives=[disk]) as s:
    base.wait_serial(log, b"[mouse]", 0, 45, "kernel boot marker")
    assert test_disk.wait_mount(log, "D", 20.0)
    base.guest_cmd(s, "D:/NEWTEST.MEX", b"[newtest] ALL", 300)
```

规则：

1. 新测试夹具/数据不得加入 `c/build_c.py` 的 `shipped_files`；`TEST_ONLY_MINIFS`
   会拒绝已知名字。若确需产品功能文件，先在评审中说明理由。
2. 测试盘根目录用 8.3 大写文件名；需要更长显示名时在 MEX 内使用 `app_name`。
3. 需要子进程时，在 fixture 中写完整的 `D:/NAME.MEX` 路径。
4. 系统软盘始终只读挂载；不得重新引入向 `MiniOS-C.img` 写 MiniFS/SaveFS 的测试路径。

旧调试命令（`modtest`、`big512`、`utest`、`uargs`）现在从 `D:/...` 加载。需要复现旧
手工测试时，可用辅助函数把 `c/build/` 中仍会构建的旧载荷放到测试盘：

```python
files = test_disk.legacy_payloads(ROOT / "c" / "build")
test_disk.build(td / "LEGACY.IMG", files)
```

该映射包含 `DISK/MODTEST/UMTEST/PARENT.../FD/CHILD5/STATUS/RAMFS/ARG*/HEAP/TERM/
BIGARG/BIGWRITE/DIR/SPIN/BIG512/BRK/CRASH/DIV0` 以及 `c/test.txt`（磁盘名 `TEST.TXT`）。
这些文件不会进入出厂镜像，构建目录里存在即可被该辅助函数收集。

## 5. 边界与后续

- 旧内核/硬件探针测试 `kernel_k4_test.py`、`kernel_k5_test.py`、`kernel_k6_test.py`、
  `kernel_k9_test.py`、`kernel_k10_test.py`、`audio_sb16_test.py` 仍通过
  `sdk_mex_test.inject()` 把探针放进**临时软盘副本**；它们不会修改生产镜像。后续可
  改为把探针放进各自已附着的 FAT32 数据盘。
- `c/tests/minicc_test.py` 以及 `asm_diff_test.py`、`fuzz_diff_test.py`、
  `c23_fuzz_diff_test.py`、`c_testsuite_diff_test.py`、`torture_diff_test.py`、
  `matrix_diff_test.py`、`bootstrap_stage2_test.py`、`symm_matrix.py` 仍使用
  `minicc_test.inject()` 生成**临时系统盘副本**注入编译器差分测试载荷；它们不会修改
  生产镜像，也不占出厂 MiniFS。后续若编译器差分载荷继续增大，可复用 `test_disk.py`
  把它们的输入文件也迁到 D:。
- `docs/86box-testing.zh-CN.md` 的 SaveFS `AUTOEXEC.PY` 注入是外部 86Box 硬件测试工具
  的流程（临时副本），不在此次 QEMU/CI 迁移范围。
- `fat32_image.py` 仅支持单卷、根目录、8.3 名称；对当前测试夹具足够。需要 LFN/子目录
  时可扩展 builder，而不需要改内核测试接口。
