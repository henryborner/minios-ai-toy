# MiniOS 2.0 现代硬件与多介质启动规划（CD / USB / UEFI / 现代存储与输入）

本文档规划 MiniOS 2.0 从“经典 1.44 MB 软盘 + Legacy BIOS + IDE”扩展到**光盘（CD-ROM）、U 盘（Legacy/CSM + UEFI）、现代纯 UEFI 主板、SATA AHCI / NVMe 磁盘与 USB xHCI 键鼠**的分阶段实现方案。

---

## 0. 核心原则与硬性不变量

1. **软盘版零退化**：`MiniOS-C.img` 始终保持精确 **`1,474,560` 字节**（2,880 × 512 B），`boot.bin == 512 B`、`stage2.bin == 512 B`（`force_vga` 偏移 `295933`）、`c/fdc.c` 完整保留，原有 8 套 QEMU 回归测试与 86Box 软盘测试 100% 保持通过。
2. **同一份 32-bit 内核通吃全部介质**：不另起 64-bit 内核分支。软盘、光盘、Legacy U 盘、UEFI 64-bit 最终全部汇入同一份 `c/build/kernel.bin`（`<= 262,144 B`，`__bss_end < 0x400000`）。
3. **100% 原创 MIT 代码 + 零外部镜像工具依赖**：
   - 不引入 GPL/LGPL、不依赖 `GRUB` / `Limine` / `xorriso` / `gnu-efi` / `EDK2`。
   - ISO/ESP 打包由纯 Python 完成；`BOOTX64.EFI` 直接由本机已有的 `clang --target=x86_64-unknown-windows` + `lld-link` 编译链接。
4. **每阶段独立提交 + 自动化验收**：每个子阶段配独立测试脚本，全量回归通过后立即 `git commit`。
5. **内核体积预算**（基线 `ba585a6`：`kernel.bin = 121,068 / 262,144 B`，余量 `141,076 B`；`__bss_end = 0x336625 / 0x400000`，余量 `~825 KiB`）：

| 阶段 | 内核预计增量 | 累计体积估算 | 剩余余量 |
| --- | --- | --- | --- |
| 基线 (`ba585a6`) | — | ~121 KiB | ~135 KiB |
| Stage 9A (`MRAM` Ramdisk MiniFS) | +0.8 KiB | ~122 KiB | ~134 KiB |
| Stage 9B (`VBE2` 64-bit LFB + 64 条 E820 + 8042 防护) | +1.2 KiB | ~123 KiB | ~133 KiB |
| Stage 10A (`pci.c` + `mmio_map` + `blk.c` + `ahci.c`) | +6 KiB | ~129 KiB | ~127 KiB |
| Stage 10B (`nvme.c`) | +7 KiB | ~136 KiB | ~120 KiB |
| Stage 10C (`xhci.c` + USB HID Boot 键鼠) | +15 KiB | ~151 KiB | ~105 KiB |

---

## 1. 架构总览：打通所有介质的两个关键抽象

目前 MiniOS 无法脱离软盘与老主板，根因只有三个：
1. **启动后读取 MiniFS 硬编码绑定 ISA FDC（`fdc_read_sector`）**：共仅 4 处调用（`c/kernel.c:1525, 1537, 1654, 6576`），而整个 MiniFS 仅约 **560 KiB**。
2. **仅支持 16-bit Legacy BIOS 引导与 32-bit VBE LFB 地址**：纯 UEFI 主板无 BIOS 中断、无 VBE，且 Above-4G/ReBAR 下 GOP 帧缓冲可能高于 4 GiB、屏幕可能仅提供 `1920×1080` / `2560×1440` 原生模式。
3. **保护模式下的存储/输入驱动停留在 1990s–2000s 外设**：仅支持 Legacy IDE (`0x1F0`) 与 PS/2 (`0x60/0x64`)，缺少 PCI/MMIO 基础设施、SATA AHCI、NVMe 与 USB xHCI。

通过两层统一抽象即可平滑演进：

```
  [1.44M 软盘]  boot.asm ──▶ stage2.bin ──┐
  [CD / Legacy U盘] boot_hybrid.asm ──▶ stage2.bin ──┼──▶ 统一交接区 (0x0500 VBE1/VBE2,
  [UEFI 64-bit] BOOTX64.EFI ──▶ 64→32 跳板 ──────────┘      0x1800 MEMA, 0x1820 MRAM,
                                                            0x5000 E820)
                                                               │
                                                               ▼
                                                    同一份 32-bit kernel.bin
                                             ┌─────────────────┼─────────────────┐
                                             ▼                 ▼                 ▼
                                       MiniFS 路由          块设备抽象         输入抽象
                                    MRAM Ramdisk / FDC    ATA / AHCI / NVMe   PS/2 / xHCI
```

---

## 2. 分阶段路线图

### Stage 0：清理历史残留（轻量预处理）
- **内容**：删除 `1897a23` 遗留的失效目录 `c/tests/86box/`（已被验证通过的 `c/tests/run_86box.py` 与 `docs/86box-testing.zh-CN.md` 取代），避免仓库存在两套同名 86Box 脚本误导后续开发。
- **验收**：`git status` 干净，原有全套回归测试不受影响。

---

### Stage 9A：统一 `"MRAM"` Ramdisk MiniFS + Legacy 光盘/U盘双栖镜像（`MiniOS-C.iso`）
> **目标**：让同一份 `MiniOS-C.iso` 同时支持刻录光盘（El Torito No-Emulation CD-ROM）与写入 U 盘（Legacy/CSM USB-HDD），完全不依赖软驱。

1. **内核 `"MRAM"` 交接协议（`c/kernel.c`）**：
   - 在低端内存 `0x00001820`（紧接 `0x1800` `"MEMA"` 之后，当前完全空闲）定义 20 字节结构体：
     ```c
     struct mram_boot_info {
         u8  magic[4];   /* "MRAM" */
         u32 phys_base;  /* 4K 对齐物理基址，要求 phys_base + byte_len <= 0x40000000 (HIGH_BASE 1 GiB 直映) */
         u32 byte_len;   /* MiniFS 有效字节数（512 B 倍数） */
         u32 base_lba;   /* 对应的 MiniFS 起始逻辑 LBA（默认 584 = FS_LBA） */
         u32 flags;      /* bit0: 无软驱模式（跳过启动期 SaveFS FDC 探测） */
     } __attribute__((packed));
     ```
   - **`frame_init()` 防覆写**：在 `memmap_build()` 之后，若检测到有效 `"MRAM"`，逐页标记 `[phys_base, phys_base + byte_len)` 为已占用（仅当该页在 `frame_bitmap` 原为 `0` 时置 `1` 并 `frame_total--`，避免与固件 reserved 区重复扣减），并串口打印 `[mram] base=... size=...`。
   - **统一 `minifs_read_sector(u32 lba, u8 *dst)`**：替换 `c/kernel.c` 全部 4 处 MiniFS `fdc_read_sector()` 调用（`1525, 1537, 1654, 6576`）。命中 `"MRAM"` 范围时直接从 `(const u8 *)(HIGH_BASE + mram_phys_base + (lba - mram_base_lba) * 512u)` 拷贝；未启用 `"MRAM"` 时 100% 走原 `fdc_read_sector()`。
   - **无软驱快速启动**：当 `mram_flags & 1` 时，`savefs_restore()` 立即返回 0（消除无软驱机器上 3 秒 FDC 超时）；`sync_savefs()` 输出清晰提示 `[savefs] disabled (ramdisk boot)`。
2. **纯 MIT 16-bit 混合引导器（`c/boot_hybrid.asm`）**：
   - 双入口设计，彻底规避部分老 BIOS 对 `INT 13h AH=48h` 返回错误扇区大小的问题：
     - **MBR 入口**（USB-HDD / 硬盘，512 B 扇区）：从 LBA 1 加载阶段 1.5 加载器（固定 4 KiB）到 `0x6000` 并标记 `sector_bytes = 512`。
     - **El Torito No-Emulation 入口**（CD-ROM，2048 B 扇区）：由 BIOS 直接把同一阶段 1.5 加载器读入 `0x7C00`（重定位至 `0x6000`）并标记 `sector_bytes = 2048`。
   - 阶段 1.5 全部运行在 `0x6000`，使用 `INT 13h AH=42h`（LBA 扩展读）顺序加载按 2048 B 对齐打包的载荷：
     1. 运行与 `c/boot.asm` 完全一致的 **Linux 20B bounce buffer E820 + E801**（写 `0x1800` / `0x5000`）。
     2. 从 E820 挑选第一段满足 `base >= 0x01000000`（避开 15–16 MiB ISA memory hole）且 `len >= minifs_size` 的可用 RAM 作为 `mram_phys_base`（若总内存仅 16–24 MiB 则安全回退低区可用段）。
     3. 读 `kernel.bin` -> `0x10000`、`pack.bin` -> `0x70000`、`stage2.bin` -> `0x7E00`。
     4. 以 32 KiB 块循环读取 `minifs.bin` 到低内存临时区（`0x50000`），通过 `INT 15h AH=87h` 拷贝到 `mram_phys_base`，写入 `0x1820` `"MRAM"` 描述符。
     5. 校验 `0x7E00 + 510 == 0xAA55` 后跳入原版 `stage2.bin`（复用 VBE 2.0 探测、A20 与 32-bit 保护模式切换）。
3. **纯 Python Isohybrid 构建脚本（`tools/mkiso.py`，接入 `c/build_c.py`）**：
   - 零外部依赖生成 `MiniOS-C.iso`（约 1.6 MiB）：标准 ISO 9660 文件系统 + El Torito Boot Catalog（No-Emulation）+ Sector 0 MBR 引导与分区表。
4. **验收标准**：
   - 新增 `c/tests/iso_boot_test.py`：
     - QEMU **ATAPI CD-ROM（`-cdrom MiniOS-C.iso`，无软驱）** 启动 -> 检查 `[mram]`、VBE 1024×768×32、运行 `SHELL.MEX`、`MPY.BIN`、`CC.MEX`、`0-frame-leak`。
     - QEMU **USB-HDD/硬盘（`-hda MiniOS-C.iso`，无软驱）** 同样全通。
   - **86Box ATAPI CD-ROM 实测**：在 86Box `modern` 配置挂接 `cdrom_01_image_path = MiniOS-C.iso`（不挂软盘）从光盘启动并截图留档。
   - 原有 8 套 QEMU 回归全绿；软盘 `MiniOS-C.img` 精确 `1,474,560 B`。

---

### Stage 9B：现代 64-bit UEFI 启动器（`BOOTX64.EFI`）+ `"VBE2"` + 三栖合一镜像
> **目标**：让同一份 `MiniOS-C.iso`（以及可直接拷贝进普通 FAT32 U 盘的 `\EFI\BOOT\` 目录）在纯 UEFI 64-bit 现代 PC（无 CSM）上原生启动。

1. **内核小幅适配（`c/kernel.c`）**：
   - **`"VBE2"` 64-bit 帧缓冲交接（`0x0500`，24 B）**：
     ```c
     struct vbe2_boot_info {
         u8  magic[4];   /* "VBE2" */
         u16 width;      /* 640..1280 */
         u16 height;     /* 480..1024 */
         u16 pitch;      /* 支持最高 65535 B/行（兼容 4K 面板 stride=15360） */
         u8  bpp;        /* 32 */
         u8  flags;      /* bit0: 1=RGBX 需交换 R/B（保留扩展） */
         u32 phys_lo;    /* 64-bit LFB 物理地址低 32 位 */
         u32 phys_hi;    /* 64-bit LFB 物理地址高 32 位（支持 Above-4G / ReBAR） */
         u32 reserved;
     } __attribute__((packed));
     ```
     - `vbe_init()` 同时兼容 `"VBE1"`（旧软盘/BIOS）与 `"VBE2"`（UEFI），将映射上限从 `4 × 2 MiB` 放宽到 `8 × 2 MiB`（16 MiB，`VBE_VIRT_BASE = 0xE0000000` 空间充裕），并用 64 位 PAE PDE 直接映射 `>= 4 GiB` 的 LFB。
   - **E820 条目上限从 32 放宽至 64**（`0x5000..0x55FF`，向前兼容 `stride = 24`）。
   - **无 8042 控制器防护**：`mouse_init()` 入口检测 `inb(0x64) == 0xFF`（现代无 PS/2 主板浮空总线），若无 8042 直接跳过探测，防止无效等待。
2. **零外部依赖 `BOOTX64.EFI`（`c/uefi/efi.h`, `c/uefi/bootx64.c`, `c/uefi/trampoline.asm`）**：
   - 使用本机已验证存在的 `clang --target=x86_64-unknown-windows -ffreestanding -fno-stack-protector -mno-red-zone` + `lld-link /subsystem:efi_application /entry:efi_main` 构建。
   - 执行步骤：
     1. 通过 `LoadedImage` -> `SimpleFileSystem` 读取 `\MINIOS\KERNEL.BIN`、`\MINIOS\PACK.BIN`、`\MINIOS\MINIFS.BIN` 到常规 UEFI 内存缓冲（`< 1 GiB`）。
     2. 查询 `EFI_GRAPHICS_OUTPUT_PROTOCOL`（GOP）：
        - 优先匹配 `1024×768` 32bpp（BGRX）；其次 `800×600` / `1280×1024`。
        - 若面板仅提供更高原生分辨率（如 `1920×1080`、`2560×1440`、`3840×2160`）：清黑整屏并自动输出**居中 `1024×768` 子视口**（偏移 `phys_base`，保留真实 `pitch`），无需改动 `gui.c` 任何布局代码即可点对点清晰显示。
     3. 调用 `GetMemoryMap()`，过滤并合并相邻可用段（`ConventionalMemory` + `BootServicesCode` + `BootServicesData` -> E820 Type 1，其余保留段 -> Type 2），规整到 `<= 64` 条；选定 `< 1 GiB` 且不与 `0x00300000..0x00400000` / 源缓冲重叠的 `mram_phys_base`。
     4. 准备 `< 1 MiB` 恒等映射区的 `trampoline`（例如 `0x8000`），按规范循环重试调用 `ExitBootServices(ImageHandle, MapKey)`。
     5. `cli` 后安全搬运 `KERNEL.BIN -> 0x00300000`、`PACK.BIN -> 0x00070000`、`MINIFS.BIN -> mram_phys_base`，写入 `0x0500` (`VBE2`)、`0x1800` (`MEMA`)、`0x1820` (`MRAM`)、`0x5000` (E820)。
     6. 跳转 `< 1 MiB` 跳板：切 32-bit Compatibility Mode (`retfq`) -> 关 `CR0.PG` -> 清 `IA32_EFER.LME` -> 清 `CR4.PAE` -> 装载 32-bit 平坦段与 `esp = 0x90000` -> `jmp 0x00300000`（直接命中 `c/entry.asm` 的 `.high` 入口！）。
3. **单 ISO 三栖合一 + 纯 FAT32 ESP 目录**：
   - `tools/mkiso.py` 自动构造一份微型 FAT16/FAT32 EFI System Partition（含 `\EFI\BOOT\BOOTX64.EFI` 与 `\MINIOS\{KERNEL,PACK,MINIFS}.BIN`），将其同时作为：
     - El Torito Platform `0xEF`（UEFI CD 启动项）；
     - MBR 分区表类型 `0xEF` 分区（UEFI USB-HDD 启动项）。
   - 同时输出 `c/build/esp/`（或 `MiniOS-UEFI-ESP.img`），允许真机用户把文件直接复制到任意 FAT32 U 盘即可开机体验，不破坏 U 盘原有数据。
4. **验收标准**：
   - 新增 `c/tests/uefi_boot_test.py`：使用 `qemu-system-x86_64` + `C:/msys64/ucrt64/share/qemu/edk2-x86_64-code.fd`（OVMF UEFI）：
     - 从 `MiniOS-C.iso`（UEFI CD-ROM）启动通过；
     - 从 `MiniOS-C.iso`（UEFI USB/HDD）启动通过；
     - 验证 GOP 1024×768 画面、`MRAM` MiniFS、PAE 高位内存、Ring-3 `SHELL.MEX` + `MPY.BIN` + `BENCH.MEX` + `0-frame-leak`。
   - 原有 Legacy BIOS / ISO / 8 套回归全部通过。

---

### Stage 10A：PCI / MMIO 基础设施 + 块设备抽象 + SATA AHCI 驱动
> **目标**：让现代纯 SATA 主板（无 Legacy IDE `0x1F0`）正常挂载读写 `D:` FAT32 磁盘。

1. **PCI 配置空间扫描与 MMIO 映射器（`c/pci.h`, `c/pci.c`, `c/kernel.c`）**：
   - `0xCF8`/`0xCFC` PCI 枚举，提供 `pci_find_class(class, sub, progif)`、32/64-bit BAR 解析、开启 Bus Master + Memory Space。
   - 在 `0xE1000000..0xEFFFFFFF` 提供统一 `mmio_map(u64 phys, u32 bytes)`（4 KiB/2 MiB PAE 映射 + PCD/PWT uncacheable），供 AHCI / NVMe / xHCI 共用。
2. **块设备抽象层（`c/blk.h`, `c/blk.c`）**：
   - 统一 `blk_init / blk_present / blk_get_info / blk_read_sector / blk_write_sector / blk_flush`，将 `c/fat32.c` 与 `c/kernel.c` 从硬编码 `ata_*` 解耦。
   - 自动探测顺序：Legacy ATA IDE (`c/ata.c`) -> SATA AHCI (`c/ahci.c`) -> NVMe (`c/nvme.c`)（跳过 ATAPI 光驱与无介质端口）。
3. **极简轮询 SATA AHCI 驱动（`c/ahci.c`，约 300–350 行）**：
   - 查找 PCI Class `01/06/01`，映射 BAR5（ABAR），启用 `GHC.AE`，定位首个 `SSTS.DET == 3` 且 `SIG == 0x00000101` 的 SATA 盘端口。
   - 使用低 16 MiB 物理连续内存建立单槽位（Slot 0）Command List + FIS + Command Table + DMA 扇区缓冲，轮询实现 `IDENTIFY (0xEC)`、`READ DMA EXT (0x25)`、`WRITE DMA EXT (0x35)`、`FLUSH CACHE EXT (0xEA)`（原生 LBA48）。
4. **验收标准**：
   - 新增 `c/tests/ahci_test.py`：QEMU `q35` + OVMF UEFI + `-device ich9-ahci` + FAT32 硬盘，跑通 `D:` LFN 读写、MiniCC 编译与掉电冷重启 `FAT1 == FAT2` 盘面审计。

---

### Stage 10B：NVMe 极简轮询驱动（`c/nvme.c`）
> **目标**：覆盖 2018 年后仅配备 NVMe M.2 SSD 的现代台式机与笔记本。

1. **核心实现（约 450–550 行）**：
   - 扫描 PCI Class `01/08/02`，`mmio_map` BAR0，完成控制器复位（`CC.EN=0 -> CSTS.RDY=0`）、Admin SQ/CQ 建立与 `CC.EN=1 -> CSTS.RDY=1`。
   - 发送 `Identify Controller` 与 `Identify Namespace 1`（校验 LBA sector size，支持 512 B；4096 B 扇区支持 RMW 兼容），创建 1 对 I/O SQ/CQ。
   - 同步轮询 `Read (0x02)` / `Write (0x01)` / `Flush (0x00)` 并接入 `c/blk.c`。
2. **验收标准**：
   - 新增 `c/tests/nvme_test.py`：QEMU `q35` + OVMF UEFI + `-device nvme` + FAT32 盘，跑通 `D:` 读写与重启校验。

---

### Stage 10C：USB xHCI 键鼠驱动（`c/xhci.c`）
> **目标**：解决现代无 PS/2 主板/笔记本在 `ExitBootServices()` 关闭 USB-Legacy 仿真后键鼠失灵的最后一公里问题。

1. **核心实现（约 800–1,100 行，分两小步推进）**：
   - **子步 1（控制器与枚举）**：扫描 PCI Class `0C/03/30`，完成 BIOS/OS Legacy Ownership Handoff（`USBLEGSUP`），初始化 DCBAA、Command Ring、Event Ring，枚举 Root Hub 端口并完成 `Enable Slot` -> `Address Device` -> `Get Descriptor` -> `Set Configuration`。
   - **子步 2（HID Boot Protocol 轮询）**：识别 Interface Class `03 / SubClass 01 / Protocol 01 (Keyboard)` 与 `Protocol 02 (Mouse)`，发送 `Set Protocol(0 = Boot)`，配置 Interrupt IN Endpoint，并在内核定时器/主循环中以低开销轮询 Event Ring，将 USB HID Usage ID 映射进现有 `kbd_buf` 与 `mouse_x/y/buttons`（不强依赖 MSI/IOAPIC）。
2. **验收标准**：
   - 新增 `c/tests/xhci_test.py`：QEMU `q35` + OVMF UEFI + `-device qemu-xhci -device usb-kbd -device usb-mouse`（无 PS/2 键鼠），验证 USB 键鼠控制 Shell 与桌面 GUI。

---

### （可选后续）Stage 10D：纯现代主板中断兜底（ACPI MADT + LAPIC Timer）
- 仅当后续真机实测遇到彻底阉割 8259 PIC / 8254 PIT IRQ0 路由的极少数超现代主板（如部分新型轻薄本）时再立项，避免过早引入复杂度。

---

## 3. 硬件与启动介质覆盖矩阵（完成各阶段后）

| 目标平台 / 启动介质 | 当前 (`ba585a6`) | Stage 9A 后 | Stage 9B 后 | Stage 10A–C 后 |
| --- | :---: | :---: | :---: | :---: |
| 1998–2005 老 PC 1.44 MB 软盘 | ✅ | ✅ | ✅ | ✅ |
| 2000–2019 Legacy/CSM 光盘（CD-ROM） | ❌ | ✅ | ✅ | ✅ |
| 2005–2019 Legacy/CSM U 盘 | ❌ | ✅ | ✅ | ✅ |
| 2015–2026 纯 UEFI 64-bit U 盘 / 光盘（启动进桌面） | ❌ | ❌ | ✅ | ✅ |
| 现代 PC SATA AHCI 硬盘（`D:` FAT32） | ❌ | ❌ | ❌ | ✅ (10A) |
| 现代 PC NVMe SSD（`D:` FAT32） | ❌ | ❌ | ❌ | ✅ (10B) |
| 现代无 PS/2 主板 USB 键盘/鼠标 | ❌ | ❌ | ⚠️ 仅模拟 PS/2 | ✅ (10C) |

---

## 4. 建议执行顺序与提交节奏

1. **Commit 1（Stage 0）**：提交本规划文档 + 清理失效的 `c/tests/86box/`。
2. **Commit 2（Stage 9A）**：内核 `"MRAM"` Ramdisk MiniFS + `c/boot_hybrid.asm` + `tools/mkiso.py` + `c/tests/iso_boot_test.py` + 86Box 光盘启动实测。
3. **Commit 3（Stage 9B）**：内核 `"VBE2"` / 64 条 E820 / 8042 防护 + `c/uefi/BOOTX64.EFI` + 三栖 `MiniOS-C.iso` + `c/tests/uefi_boot_test.py`（OVMF UEFI）。
4. **Commit 4（Stage 10A）**：`pci.c` + `mmio_map` + `blk.c` + `ahci.c` + `c/tests/ahci_test.py`。
5. **Commit 5（Stage 10B）**：`nvme.c` + `c/tests/nvme_test.py`。
6. **Commit 6（Stage 10C）**：`xhci.c`（USB HID Boot 键鼠）+ `c/tests/xhci_test.py`。
