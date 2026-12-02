# MiniOS 2.0 86Box 真机级硬件测试指南

本文档总结了在 Windows 上用 **86Box（实机精度 PC 模拟器）** 全自动启动、调试与回归测试 MiniOS 2.0 的完整方法与踩坑清单，供后续开发与 Agent（含 DS / OpenCode）直接复用，避免在启动配置、BIOS 卡死和无焦点输入上浪费时间与额度。

---

## 1. 一键运行（优先使用现成脚本）

仓库已提供可直接运行的全自动测试脚本 [c/tests/run_86box.py](file:///e:/VibeCoding/ostest/c/tests/run_86box.py)，支持两套已验证硬件预设：

```bash
# 现代高配基线（2001 VIA Apollo Pro 133A + Celeron 533 + 1.5GB PAE + S3 Trio3D AGP 32bpp + 619MB LBA28 IDE）
python -u c/tests/run_86box.py --profile modern

# 复古经典基线（1998 Intel VS440FX + Pentium Pro 200 + 128MB + 3dfx Voodoo3 PCI 8bpp + 40MB 纯 CHS IDE）
python -u c/tests/run_86box.py --profile legacy
```

可选参数：
- `--86box <path>` 或环境变量 `MINIOS_86BOX`：指定 `86Box.exe` 路径（默认自动探测本机安装位置）。
- `--vm-dir <dir>`：指定独立 VM 工作目录（默认在系统临时目录 `minios-86box-<profile>` 下复用，便于保留已刷盘的 NVRAM，**绝不会修改用户的 `C:\Users\...\86Box VMs\` 或仓库内 `MiniOS-C.img`**）。
- `--script <file.py>`：用自定义 Python 脚本替换内置 `AUTOEXEC.PY`（经由临时软盘副本的 SaveFS MSV3 自动执行，输出通过 `minios.serial_write()` 实时回传）。
- `--timeout <sec>`：单轮超时秒数（默认 `45`）。
- `--shot <out.png>`：将最终 DPI 感知真机截图另存到指定路径。

---

## 2. 为什么之前直接调 86Box 容易失败？（10 条关键避坑经验）

1. **禁止在 Windows 上执行 `86Box.exe --help`**
   `86Box.exe` 是 Windows GUI 子系统程序，传 `--help` 会弹出模态 Qt 对话框并永久挂起子进程。所有合法 CLI 参数和 `86box.cfg` 键名直接以本文档和 `c/tests/run_86box.py` 为准。
2. **必须传 `--vmpath <dir> --noconfirm --vmname <name>`，且 `cwd` 指向 `86Box.exe` 目录**
   86Box 5.x 无参数直接启动会进入内置 VM 管理器，不会自动开机；不把工作目录设到 `86Box.exe` 所在目录可能找不到 `roms/`。
3. **不要挂载仓库里的 `MiniOS-C.img` 原文件，且必须设置 `fdd_01_check_bpb = 0`**
   - SaveFS / 测试注入会写软盘，务必先复制 `MiniOS-C.img` 到临时目录再挂载。
   - MiniOS 软盘引导扇区不含 DOS FAT12 BPB，若不加 `fdd_01_check_bpb = 0`，86Box 可能误判几何参数；建议同时开启 `fdd_01_turbo = 1` 加速软盘引导。
4. **BIOS 首次启动 NVRAM 校验和陷阱（最常见卡死原因！）**
   - 新建空 VM 目录首次开机时，Award BIOS（如 `p3bf`）会停在 `CMOS checksum error - Press F1 to continue`；Windows 安全策略会阻止后台进程用 `SetForegroundWindow` 抢前台焦点，导致 `SendInput` 无法把 `F1` 送进 86Box。
   - **正确解法**：选用 **AMIBIOS** 主板（如 `cairo5`、`vs440fx`、`s370slm`、`vpc2007`）。它们首轮启动会自动重建合法 CMOS + Flash NVRAM，但**必须向主窗口发送 `WM_CLOSE (0x0010)` 优雅退出**，86Box 才会把 `nvr/<machine>.nvr` 与 `nvr/<machine>.bin` 刷写到磁盘（用 `proc.terminate()`/`kill()` 强杀会丢失 NVRAM，导致每次开机永远卡在 NVRAM 校验错！）。从第 2 次启动起即可零按键、零焦点全自动从 `A:` 引导 MiniOS。
5. **CPU 必须支持 PAE**
   MiniOS 2.0 使用 3 级 PAE 分页，只能选支持 PAE 的 P6 核心（如 `pentiumpro`、`pentium2_deschutes`、`pentium2_xeon`、`celeron_mendocino`）。不要选 Pentium P54C 或无 PAE 的 `c3_samuel`（VIA Cyrix III Samuel）。
6. **串口日志采集用 COM1 Named Pipe Server（不要尝试重定向 stdout）**
   86Box 不会把客户机 COM1 输出到进程 stdout。正确配置是在 `86box.cfg` 中开启：
   ```ini
   [Ports (COM & LPT)]
   serial1_enabled = 1
   serial1_passthrough_enabled = 1

   [Serial Passthrough Device #1]
   mode = 0
   named_pipe = \\.\pipe\minios86_com1
   baudrate = 115200
   data_bits = 8
   stop_bits = 1
   ```
   `mode = 0` 表示 86Box 作为 Named Pipe Server；启动 `86Box.exe` 后，Python 后台线程轮询 `open(pipe_name, "rb", buffering=0)` 接入即可实时读取 MiniOS `COM1 115200 8N1` 的全部串口日志（`[mouse] id=0 packet=3`、`minios.serial_write(...)` 等）。并发跑多实例时管道名必须唯一。
7. **无值守执行测试命令：走 SaveFS MSV3 注入 `AUTOEXEC.PY`，不要模拟键鼠**
   后台进程发键在 Windows 上极不稳定。MiniOS 开机 3 秒后若发现 RAMFS 里有 `AUTOEXEC.PY` 会自动拉起 `MPY.BIN` 执行它；只要向**临时软盘副本**的 SaveFS MSV3（LBA `2560` 为 464 B `savefs_header` + IEEE CRC32，LBA `2561+` 为文件数据）写入 `AUTOEXEC.PY`，即可零人工干预完成全套测试，并通过 `minios.serial_write()` 把结构化结果发回宿主机。
   - **常用 MicroPython `minios` 签名备忘**（避免 `TypeError`）：
     - `minios.sysinfo()` -> `(ticks, uptime_s, free_frames, total_frames, heap_used, tasks, ...)`
     - `minios.video()` -> `(w, h, stride_px, usable_h, vbe_active, lfb_phys)`
     - `minios.serial_write(str_or_bytes)`
     - `minios.fdc_test(ms)`（**1 个参数**）
     - `minios.spawn(name)`（**1 个参数**，返回 `pid`）
     - `minios.wait(pid, nohang)`（**2 个参数**，同步等待传 `0`）
8. **Windows 高 DPI 截图必须先开启 DPI 感知**
   主机开启 125%/150% 缩放时，未调 `SetProcessDpiAwarenessContext(-4)` 会让 `GetWindowRect` 返回缩小后的逻辑尺寸，导致截出来的 86Box 窗口被裁掉底部 1/3。配合 `PrintWindow(hwnd, hdc_mem, PW_RENDERFULLCONTENT=2)`，即使窗口被遮挡也能抓到完整画面。
9. **IDE 硬盘几何大小决定 CHS 还是 LBA28**
   - Raw 磁盘镜像字节数必须精确等于 `63 * 16 * cyls * 512`。
   - `< 528 MB`（如 `cyls = 82` / 40.3 MB）：86Box 严格按 90 年代 ATA-1/2 规范隐藏 LBA 位（`IDENTIFY w49 bit 9 = 0`，`w60-61 = 0`），用于验证 `c/ata.c` 的 **纯 CHS 路径**。
   - `> 528 MB`（如 `cyls = 1200` / 619 MB）：86Box 开放 **LBA28**（`w49 bit 9 = 1`，`w60-61 = 1,209,600`），用于验证 `c/ata.c` 的 **LBA28 路径**。
10. **不同显卡 VBE 色深差异（正好分别覆盖 8bpp / 32bpp）**
    - `trio3d2x_agp`（S3 Trio3D/2X 8 MB AGP）：支持原生 `1024×768×32bpp` XRGB8888 LFB（`stage2.asm` 选 32bpp 真彩）。
    - `voodoo3_3k_pci` / `voodoo3_3k_agp`（3dfx Voodoo3 3000）：真实 Voodoo3 硬件仅支持 8/16/24 bpp（无 32 bpp VBE 模式），`stage2.asm` 会自动选择 `1024×768×8bpp` 调色板 LFB——这不是颜色错位，而是真机 8bpp 回退实测。

---

## 3. 已验证硬件配置矩阵与基准数据

| 预设 | `legacy`（1998 复古 Intel） | `modern`（2001 高配 VIA Socket 370） |
| --- | --- | --- |
| 主板 / 芯片组 | `vs440fx`（Intel 440FX + PIIX3 + NS PC87306） | `cairo5`（MSI MS-6309，VIA Apollo Pro 133A + VT82C686B） |
| BIOS | AMIBIOS `1.00.18.CS1` | AMIBIOS `08BV.BIN` |
| CPU | `pentiumpro` 200 MHz | `celeron_mendocino` 533 MHz |
| 内存（实测可用） | 128 MB（`30,718` 页 / ~120 MiB） | **1.5 GB**（`391,128` 页 / `1,540,544 KB` 可用，实测 PAE `HIGHMEM`） |
| 显卡（实测模式） | `voodoo3_3k_pci`（1024×768×8bpp，LFB `0xF8000000`） | `trio3d2x_agp`（1024×768×32bpp，LFB `0xF4000000`） |
| IDE 硬盘模式 | 40 MB（`63/16/82`，纯 CHS） | 619 MB（`63/16/1200`，LBA28） |
| 实测结果 | 桌面 + SaveFS + PIIX3 CHS FAT32 LFN + `FAT1==FAT2` 全绿 | 桌面 + 1.5GB PAE 堆/FPU + 140KB LBA28 校验 + LFN 重命名 + `fdc_test=1` + `BENCH.MEX PASS`（ALU `44,444 Kops/s`、Memcpy `114 MB/s`、Syscall `2,000 Kcalls/s`）+ `FAT1==FAT2` 全绿 |

---

## 4. 86Box 曾暴露并已修复的 3 个真机硬件问题（防回归备忘）

提交 `75354e3` 修复了以下 3 个仅在 86Box/真机暴露、QEMU 会宽容放过的底层缺陷：
1. **AMIBIOS `INT 15h/E820` `ECX=24` 越界错位**（[c/boot.asm](file:///e:/VibeCoding/ostest/c/boot.asm)、[c/kernel.c](file:///e:/VibeCoding/ostest/c/kernel.c)）：改为 Linux `arch/x86/boot/memory.c` 的固定单一 20 B 中转缓冲（`0x4FE0`）+ `ECX=20` + 拷贝固定 20 B 并显式清零尾部 4 B 到 `0x5000 + i*24`，并附带 `INT 15h/E801` 回退。
2. **8237A ISA DMA 通道掩码写错与 FDC 初始化**（[c/fdc.c](file:///e:/VibeCoding/ostest/c/fdc.c)）：`dma_prepare()` 端口 `0x0A` 修正为 Channel 2（`0x06`/`0x02` 而非 Channel 0 的 `0x04`/`0x00`），补齐 `CCR (0x3F7) = 0x00`、`fdc_sense()` 处理 `0x80`、单扇区回退改 `0x46` 且 `EOT = sector`。
3. **ATA-1/2 纯 CHS 硬盘与 `FLUSH CACHE (0xE7)` ABRT 容错**（[c/ata.c](file:///e:/VibeCoding/ostest/c/ata.c)）：LBA28 不可用时自动按 `w1/w3/w6` 回退 CHS 寻址，并放行旧盘对 `0xE7` 返回的 `ABRT`（bit 2）。
