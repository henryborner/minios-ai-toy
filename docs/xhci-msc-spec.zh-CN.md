# Milestone C：USB xHCI Mass Storage（BOT + SCSI）驱动架构与 OpenCode Go 任务书

> **目标**：复用现有 `c/xhci.c` 的 PCI 扫描、Event/Command Ring 与 Root Hub 枚举框架，增加 **USB Mass Storage Bulk-Only Transport（BOT, Class `08/06/50`）+ SCSI 块读写** 并接入 `c/blk.c`，使真实电脑或 QEMU `q35` + OVMF UEFI 插上 USB U 盘即可直接挂载为 `D:` FAT32 读写。
> **适用执行体**：OpenCode Go `surgical`（`opencode-go/deepseek-v4.1-flash`，按 **C1 → C2 → C3** 三个短会话分步执行）。

---

## 0. 硬性约束与编译红线

1. **100% 原创 MIT 代码**，零 GPL/LGPL。
2. **MiniCC 内核自举兼容**（必须同时通过 Clang `-Wall -Wextra -Oz` 与 MiniCC `-O0` 编译）：
   - 严禁空内联汇编模板（必须用 `XHCI_BARRIER()` = `"nop"`）；
   - 严禁 VLA、复合字面量、函数内带初值 `static const`、64 位除法/取模、packed bitfield 结构体；
   - 保持 `c/build/kernel.bin <= 262,144` B、`__bss_end < 0x400000`。
3. **保护现有 HID 键鼠 100% 无回归**：不能破坏 `c/tests/xhci_test.py`（`usb-kbd` + `usb-mouse`）。
4. **单步快速编译验证命令**（Clang 语法检查，耗时 < 2 秒）：
   ```bash
   C:/msys64/ucrt64/bin/clang.exe --target=i386-unknown-none-elf -m32 -march=i586 -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin -mno-sse -mno-mmx -mno-80387 -msoft-float -Oz -Wall -Wextra -c c/xhci.c -o c/build/xhci.o
   ```

---

## 1. 核心架构设计

### 1.1 DMA 复用（零额外物理页分配）
`c/xhci.c` 的 6 页 Core DMA 池中，Page 5（`+0x5000..+0x5FFF`，4 KiB）原本就已预留给后续扩展，正好给 BOT 使用：
- `CORE_OFF_MSC_CBW  = 0x5000u`（31 B CBW，64 B 对齐）
- `CORE_OFF_MSC_CSW  = 0x5040u`（13 B CSW，64 B 对齐）
- `CORE_OFF_MSC_DATA = 0x5200u`（512 B 扇区/SCSI 数据缓冲，512 B 对齐，不跨 4 KiB 页边界）

每个 USB 设备的 2 页池（`DEV_OFF_INTR0 = 0x1400u`, `DEV_OFF_INTR1 = 0x1800u`）对 Mass Storage 设备直接复用为：
- `DEV_OFF_INTR0` → **Bulk OUT Transfer Ring**（64 TRB）
- `DEV_OFF_INTR1` → **Bulk IN Transfer Ring**（64 TRB）

### 1.2 IRQ0 轮询与同步 Bulk 等待的并发安全
`xhci_poll()` 在 100 Hz `irq0_handler()`（`IF=0`）里消费共享 Event Ring；而 `xhci_msc_read_sector()` / `xhci_msc_write_sector()` 在任务上下文（`IF=1`）里同步等待 Bulk Transfer Event。
- 新增 `static volatile u8 xhci_busy;`：
  - `xhci_poll()` 入口改为：`if (!xhci_ready || xhci_busy) return;`
  - 抽出辅助函数 `static void xhci_dispatch_hid_event(u32 d2, u32 d3)`，供 `xhci_poll()` 与同步等待循环 `xhci_wait_xfer()` 共用！
  - `xhci_msc_bot()` 执行前设置 `xhci_busy = 1u`，结束前清零 `xhci_busy = 0u`；等待 Bulk 事件期间若收到 HID 事件，直接调 `xhci_dispatch_hid_event()` 消费并重装，既不丢键鼠事件，也绝不被 IRQ0 抢走 Bulk 完成事件！

### 1.3 导出接口（`c/xhci.h`）与接入点（`c/blk.c`, `c/kernel.c`）
```c
struct xhci_msc_info {
    unsigned int present;
    unsigned int sectors;
    char         model[44];
};
int  xhci_msc_present(void);
void xhci_msc_get_info(struct xhci_msc_info *out);
int  xhci_msc_read_sector(unsigned int lba, unsigned char *dst);
int  xhci_msc_write_sector(unsigned int lba, const unsigned char *src);
int  xhci_msc_flush(void);
```
- `c/kernel.c` 的 `kmain()` 中将 `(void)xhci_init();` 调到 `if (blk_init()) (void)fat32_mount();` **之前**。
- `c/blk.c` 的探测顺序：`ATA -> NVMe -> AHCI -> USB MSC (xhci_msc_present())`（`BLK_USB = 4`，backend 名 `"USB"`）。

---

## 2. 微任务拆解（按 C1 → C2 → C3 执行）

### 微任务 C1：`c/xhci.h` + `c/xhci.c` 并发保护、BOT 传输层与 SCSI 读写 API
- **修改文件**：`c/xhci.h`、`c/xhci.c`
- **具体改动**：
  1. `c/xhci.h`：声明 `struct xhci_msc_info` 及 5 个 `xhci_msc_*` 函数。
  2. `c/xhci.c` 顶部：
     - 增加 `CORE_OFF_MSC_CBW 0x5000u`、`CORE_OFF_MSC_CSW 0x5040u`、`CORE_OFF_MSC_DATA 0x5200u`。
     - 增加 `struct xhci_msc_dev`（`present`, `slot_id`, `dci_out`, `dci_in`, `bulk_out`, `bulk_in`, `tag`, `sectors`, `model[44]`）与 `static struct xhci_msc_dev xhci_msc;`、`static volatile u8 xhci_busy;`。
  3. 抽出 `static void xhci_dispatch_hid_event(u32 d2, u32 d3)`，在 `xhci_poll()` 中使用（入口检查 `if (!xhci_ready || xhci_busy) return;`），在 `xhci_wait_xfer()` 中收到非目标 `(slot, ep)` 的 Transfer Event 时也调用它。
  4. 新增同步 Bulk 传输辅助函数：
     - `static int xhci_bulk_xfer(u8 slot_id, struct xhci_ring *ring, u8 dci, u32 buf_phys, u32 len)`：推入 1 个 `TRB_NORMAL`（`IOC=1 | ISP=1`），敲门铃 `xhci_ring_db(slot_id, dci)`，调 `xhci_wait_xfer(slot_id, dci)`。
     - `static int xhci_msc_bot(const u8 *cdb, u8 cdb_len, u32 data_len, int is_in)`：
       - 设置 `xhci_busy = 1u;`
       - 在 `CORE_OFF_MSC_CBW` 组装 31 字节 CBW（`0x43425355u`, `tag`, `data_len`, `is_in ? 0x80 : 0x00`, `lun=0`, `cdb_len`, `cdb[0..15]`）；
       - Bulk OUT 发 31 B CBW；若 `data_len > 0` 在 `CORE_OFF_MSC_DATA` 执行 Bulk IN 或 Bulk OUT；再 Bulk IN 收 13 B CSW 到 `CORE_OFF_MSC_CSW`；
       - 校验 `csw[0..3] == 0x53425355u`、`tag` 一致且 `csw[12] == 0u`；
       - 退出前始终清零 `xhci_busy = 0u;`。
  5. 新增 `xhci_msc_probe_scsi(void)`（供 C2 枚举完成 Configure Endpoint 后调用）：
     - 发 `TEST UNIT READY (0x00)`（最多重试 3 次，失败则发 `REQUEST SENSE (0x03, 18B)` 清 Unit Attention 并等待 2 ticks）；
     - 发 `INQUIRY (0x12, 36B)` 解析 bytes `8..31` 填 `xhci_msc.model`（去掉尾部空格）；
     - 发 `READ CAPACITY(10) (0x25, 8B)` 解析大端 `last_lba` 和 `blk_len`（要求 `blk_len == 512u`），计算 `sectors = last_lba + 1u`；
     - 过滤掉混合 ISO 启动盘：读 LBA 64（offset `32768`），若字节 `1..5 == "CD001"` 且 `sectors < 32768`（例如小于 16 MiB 的引导 ISO），打印提示并跳过（避免挂载引导 U 盘 ISO 而不是数据盘，除非后续找不到其他盘——简化起见若检测到 `"CD001"` 直接返回 `0` 跳过）；
     - 成功时设 `xhci_msc.present = 1u` 并打印 `[xhci] msc sectors=<N> model=<M>\r\n`。
  6. 实现导出函数：`xhci_msc_present`、`xhci_msc_get_info`、`xhci_msc_read_sector`（`READ(10)` `0x28`）、`xhci_msc_write_sector`（`WRITE(10)` `0x2A`）、`xhci_msc_flush`（`SYNCHRONIZE CACHE(10)` `0x35`，忽略可选命令失败仍返回 `1`）。
- **验证**：单步 Clang 编译 `c/xhci.c` 无 warning 无 error。

### 微任务 C2：`c/xhci.c` 端口枚举接入 MSC + `c/blk.c` + `c/kernel.c` 接线
- **修改文件**：`c/xhci.c`、`c/blk.c`、`c/kernel.c`
- **具体改动**：
  1. `c/xhci.c` 的 `xhci_enumerate_port()`：
     - 在解析 Config Descriptor 时，除 `found[]`（HID）外，同时识别 Mass Storage BOT 接口（`cls == 8u && sub == 6u && prt == 0x50u`），抓取其 Bulk IN（`ep_addr & 0x80` 且 `(bm_attr & 3) == 2`）与 Bulk OUT（`!(ep_addr & 0x80)` 且 `(bm_attr & 3) == 2`）端点号及 `mps`；
     - 若 `found_n == 0` 且找到完整 Bulk IN + Bulk OUT 且 `!xhci_msc.present`：
       - 发送 `Set Configuration`（`cfg_val`）；
       - `Configure Endpoint`：设置 Slot Context `Context Entries = max(dci_in, dci_out)`，`add_flags = (1u<<0) | (1u<<dci_out) | (1u<<dci_in)`；
         - Bulk OUT EP Context：`epc[0] = 0`，`epc[1] = (3u<<1) | (2u<<3) | ((u32)mps_out<<16)`（EP Type = `2` Bulk OUT），`epc[2] = ring_out_phys | 1u`，`epc[4] = 512u`；
         - Bulk IN EP Context：`epc[0] = 0`，`epc[1] = (3u<<1) | (6u<<3) | ((u32)mps_in<<16)`（EP Type = `6` Bulk IN），`epc[2] = ring_in_phys | 1u`，`epc[4] = 512u`；
       - 填入 `xhci_msc` 的 `slot_id/dci_out/dci_in/bulk_out/bulk_in`，调用 `xhci_msc_probe_scsi()`；失败则 `Disable Slot` 并清空 `xhci_msc`。
     - `xhci_probe_controller()` 末尾：若 `xhci_hid_count > 0u` 置 `xhci_ready = 1u`；只要 `xhci_hid_count > 0u || xhci_msc.present` 即返回 `1`。
  2. `c/blk.c`：`#include "xhci.h"`，新增 `BLK_USB 4`，探测顺序 `ata_init() -> nvme_init() -> ahci_init() -> xhci_msc_present()`，并转发 `present/get_info("USB")/read/write/flush`。
  3. `c/kernel.c` 的 `kmain()`（约第 `8218` 行）：把 `(void)xhci_init();` 移到 `if (blk_init()) (void)fat32_mount();` 之前。
- **验证**：单步 Clang 编译 `xhci.c` + `blk.c` + `kernel.c` 无 warning 无 error。

### 微任务 C3：新增 `c/tests/xhci_msc_test.py` 并接入 `.github/workflows/ci.yml`
- **新建文件**：`c/tests/xhci_msc_test.py`（参照 `c/tests/nvme_test.py` 结构，但去掉 NVMe，改为 `-device qemu-xhci,id=xhci0 -device usb-kbd,bus=xhci0.0 -device usb-mouse,bus=xhci0.0 -drive id=usb0,file=<fat32.img>,format=raw,if=none -device usb-storage,bus=xhci0.0,drive=usb0`！同时测试 **USB 键盘 + USB 鼠标 + USB U 盘 FAT32 `D:` 共存在同一个 xHCI 控制器上**！）。
- **验证项**：
  1. `[xhci] hid kbd` + `[xhci] hid mouse` + `[xhci] msc sectors=81920` 共存识别；
  2. 用 USB 键盘向 `SHELL.MEX` 输入命令，挂载 `D:` 读取 host 预置 VFAT LFN 文件；
  3. 写入并校验 140 KiB 多簇 LFN 文件（证明 IRQ0 HID 轮询与 Bulk 传输零竞态！）；
  4. `CC.MEX` 在 `D:/USB Project/hello usb.c` 编译运行 + `selftest` + 0-frame-leak；
  5. Host 审计 `FAT1 == FAT2` + 冷重启持久化。
- 将 `python3 c/tests/xhci_msc_test.py` 加入 `.github/workflows/ci.yml`。
