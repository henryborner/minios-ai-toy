# Milestone D：PCI Intel `e1000` 网卡 + ARP/IPv4/ICMP/UDP + `NET.MEX` 任务书

> **目标**：复用现有 `c/pci.c` + PAE 共享 MMIO 窗口 + 低端连续 DMA，为 MiniOS 2.0 补齐首个原生态网络栈，在 QEMU `-netdev user,id=n0 -device e1000,netdev=n0` 下跑通 `net info`、`net ping 10.0.2.2` 与真实 UDP 宿主机回环通信，并接入自动化 CI。
> **适用执行体**：OpenCode Go `surgical`（`opencode-go/deepseek-v4.1-flash`，按 **D1 → D2 → D3 → D4** 四个短会话执行）。

---

## 0. 硬性约束与编译红线

1. **100% 原创 MIT 代码**，零 GPL/LGPL。
2. **MiniCC 内核自举兼容**（必须同时通过 Clang `-Wall -Wextra -Oz` 与 MiniCC `-O0` 编译）：
   - 严禁空内联汇编模板（用 `#define E1000_BARRIER() __asm__ __volatile__("nop" : : : "memory")`）；
   - 严禁 VLA、复合字面量、函数内带初值 `static const`、64 位除法/取模、packed bitfield 结构体（描述符一律用 `volatile u32 *` 或定长 `u32`/`u16`/`u8` 数组偏移访问）；
   - 保持 `c/build/kernel.bin <= 262,144` B、`__bss_end < 0x400000`、`MiniOS-C.img == 1,474,560` B。
3. **零网卡零开销**：未检测到 Intel `e1000` 网卡时（如默认 `-net none` 软盘/ISO 机），不分配任何 DMA 页、不阻塞启动。

---

## 1. 整体架构

```text
c/e1000.h, c/e1000.c   -> PCI 02/00 (Vendor 0x8086) 轮询驱动 (8 RX + 8 TX 描述符, 9 页低端 DMA)
c/net.h,   c/net.c     -> 轻量轮询网络栈: Ethernet + ARP (8槽缓存+自动应答) + IPv4 + ICMP Ping + UDP
c/kernel.c             -> kmain() 调用 e1000_init()+net_init(); 新增 syscall 45 (SYS_NET)
sdk/apps/net/main.c    -> Ring-3 CLI 工具 NET.MEX: `net info` / `net ping <ip>` / `net udp <ip> <port> <msg>` / `net ip <ip> <gw>`
c/tests/net_test.py    -> QEMU q35 + OVMF + -netdev user + -device e1000 端到端测试 (ping 10.0.2.2 + host UDP echo)
```

### `SYS_NET = 45` ABI 契约（`EAX=45, EBX=op, ECX=arg1, EDX=arg2`）
- `NET_OP_INFO = 0`：`ECX = struct user_netinfo *`（40 字节）：
  ```c
  struct user_netinfo {
      u32 present;
      u32 link_up;
      u32 ip;       /* host byte order: (a<<24)|(b<<16)|(c<<8)|d */
      u32 gateway;
      u32 netmask;
      u32 tx_pkts;
      u32 rx_pkts;
      u8  mac[6];
      u8  pad[2];
  };
  ```
- `NET_OP_PING = 1`：`ECX = dst_ip`（主机序），`EDX = timeout_ms`（如 2000）→ 返回 `rtt_ms >= 0`（成功）或 `0xFFFFFFFFu`（失败/超时）。
- `NET_OP_SET_CFG = 2`：`ECX = const u32 cfg[3]`（`{ip, gateway, netmask}`）→ 返回 `0` 或 `0xFFFFFFFFu`。
- `NET_OP_UDP = 3`：`ECX = struct user_udp_req *`（32 字节）：
  ```c
  struct user_udp_req {
      u32 dst_ip;
      u16 src_port;
      u16 dst_port;
      u32 tx_ptr;
      u32 tx_len;
      u32 rx_ptr;
      u32 rx_cap;
      u32 timeout_ms;
  };
  ```
  → 返回收到的 UDP 负载字节数（`>= 0`）或 `0xFFFFFFFFu`（超时/错误）。
- **关键中断规则**：`SYS_NET` 中 `NET_OP_PING` 与 `NET_OP_UDP` 需要等待 `kernel_ticks()` 推进，因此在 `c/kernel.c` 的 syscall 分支中必须用 `__asm__ __volatile__("sti"); ... __asm__ __volatile__("cli");` 包裹（与 `SYS_DISK_INFO` 一致），且先校验所有用户指针可读/可写（`user_ptr_readable` / `user_ptr_writable`），并用内核栈/静态缓冲中转，绝不把未校验指针传进驱动。

---

## 2. 微任务拆解（按 D1 → D2 → D3 → D4 执行）

### 微任务 D1：PCI Intel `e1000` 轮询网卡驱动（`c/e1000.h`, `c/e1000.c`）
- **新建文件**：`c/e1000.h`、`c/e1000.c`
- **接口（`c/e1000.h`）**：
  ```c
  int  e1000_init(void);
  int  e1000_present(void);
  int  e1000_link_up(void);
  void e1000_get_mac(unsigned char out[6]);
  int  e1000_send(const unsigned char *frame, unsigned int len);
  int  e1000_recv(unsigned char *out, unsigned int max_len);
  void e1000_get_stats(unsigned int *tx_pkts, unsigned int *rx_pkts);
  ```
- **实现要点（`c/e1000.c`）**：
  1. 扫描 `pci_find_class_nth(0x02u, 0x00u, -1, idx, &dev)`（`idx = 0..7`），匹配 `dev.vendor_id == 0x8086u`（兼容 QEMU `e1000` `0x100E` 与 `e1000e` `0x10D3`）。
  2. `pci_enable_bus_master_mmio(&dev)`，读 32/64-bit BAR0 并调用 `kernel_mmio_map(bar0, 0x20000u)`（128 KiB）。
  3. 关键寄存器偏移：`CTRL 0x0000`, `STATUS 0x0008`, `EERD 0x0014`, `ICR 0x00C0`, `IMC 0x00D8`, `RCTL 0x0100`, `TCTL 0x0400`, `TIPG 0x0410`, `RDBAL 0x2800`, `RDBAH 0x2804`, `RDLEN 0x2808`, `RDH 0x2810`, `RDT 0x2818`, `TDBAL 0x3800`, `TDBAH 0x3804`, `TDLEN 0x3808`, `TDH 0x3810`, `TDT 0x3818`, `MTA 0x5200`, `RAL0 0x5400`, `RAH0 0x5404`。
  4. 初始化序列：
     - 屏蔽全部中断 `IMC = 0xFFFFFFFFu`；先从 `RAL0/RAH0` 读出已有 MAC（若非全零则保存）。
     - 软复位 `CTRL |= (1u << 26)`，轮询最多 20 ticks 等 bit 26 清零；再写 `IMC = 0xFFFFFFFFu` 并读 `ICR`。
     - 若保存的 MAC 全零，读 EEPROM（`EERD = (word<<8)|1u`，等 bit 4 `DONE` 或 bit 1，取 `>> 16`）读取字 `0, 1, 2` 得到 6 字节 MAC；再写回 `RAL0` 与 `RAH0 | (1u << 31)`。
     - 置 `CTRL = (CTRL | (1u << 6)) & ~((1u << 3) | (1u << 30) | (1u << 31))`（SLU=1）；清零 `MTA[0..127]`。
     - 申请 9 页低端连续 DMA：`kernel_dma_alloc_low(9u, &dma_phys)`：
       - `+0x0000` RX 环（8 × 16 B = 128 B），`+0x0800` TX 环（8 × 16 B = 128 B）；
       - `+0x1000 + i*2048` 8 个 RX 缓冲，`+0x5000 + i*2048` 8 个 TX 缓冲。
     - 配置 RX（`RDLEN=128`, `RDH=0`, `RDT=7`, `RCTL = (1u<<1)|(1u<<15)|(1u<<26)`）与 TX（`TDLEN=128`, `TDH=0`, `TDT=0`, `TCTL = (1u<<1)|(1u<<3)|(0x10u<<4)|(0x40u<<12)`, `TIPG = 0x0060200Au`）。
     - 串口输出 `[e1000] mac=XX:XX:XX:XX:XX:XX link=1\r\n`（用十六进制字节打印）。
  5. `e1000_send(frame, len)`：限制 `14 <= len <= 1514`，拷入 `tx_cur` 缓冲，写 TX 描述符（`dw2 = len | (0x0Bu << 24)`：`EOP(1)|IFCS(2)|RS(8)`，`dw3 = 0`），barrier，推进 `tx_cur = (tx_cur+1)&7`，写 `TDT = tx_cur`，轮询最多 50 ticks 等 `dw3 & 1u`（DD），递增 `tx_pkts`。
  6. `e1000_recv(out, max_len)`：检查 RX 描述符 `rx_cur` 的 `dw3 & 1u`（DD）；若无返回 `0`；读 `len = dw2 & 0xFFFFu`，拷贝 `min(len, max_len)` 字节，清零 `dw3 = 0`，写 `RDT = rx_cur`，推进 `rx_cur = (rx_cur+1)&7`，递增 `rx_pkts`，返回拷贝字节数。
- **单步验证**：Clang `-Wall -Wextra -Oz` 编译 `c/e1000.c` 零警告零错误。

### 微任务 D2：轻量轮询 IPv4 / ARP / ICMP / UDP 协议栈（`c/net.h`, `c/net.c`）
- **新建文件**：`c/net.h`、`c/net.c`
- **接口（`c/net.h`）**：
  ```c
  struct net_info {
      unsigned int present, link_up, ip, gateway, netmask, tx_pkts, rx_pkts;
      unsigned char mac[6], pad[2];
  };
  void net_init(void);
  void net_get_info(struct net_info *out);
  int  net_set_cfg(unsigned int ip, unsigned int gateway, unsigned int netmask);
  void net_poll_once(void);
  int  net_ping(unsigned int dst_ip, unsigned int timeout_ms, unsigned int *out_rtt_ms);
  int  net_udp_exchange(unsigned int dst_ip, unsigned short src_port, unsigned short dst_port,
                        const unsigned char *tx, unsigned int tx_len,
                        unsigned char *rx, unsigned int rx_cap, unsigned int timeout_ms);
  ```
- **实现要点（`c/net.c`）**：
  1. 默认静态配置：`ip = 0x0A00020Fu`（`10.0.2.15`）、`gateway = 0x0A000202u`（`10.0.2.2`）、`netmask = 0xFFFFFF00u`（`255.255.255.0`）。
  2. 复用两个文件级静态帧缓冲 `static u8 net_tx_buf[1600]; static u8 net_rx_buf[1600];`（避免大栈数组）。
  3. 标准 RFC 1071 16-bit ones-complement checksum `net_cksum(const u8 *p, u32 len)`。
  4. **ARP 缓存（8 槽）**：`net_arp_lookup` / `net_arp_store` / `net_arp_send_req` / `net_arp_handle`（收到发往本机 IP 的 ARP Request 立即发 ARP Reply；收到 ARP Reply 写入缓存）。路由规则：若 `(dst_ip & netmask) == (local_ip & netmask)` 则 ARP 解析 `dst_ip`，否则 ARP 解析 `gateway`。
  5. **ICMP**：`net_icmp_handle`（收到发往本机 IP 的 Echo Request Type 8 自动回 Echo Reply Type 0）；`net_ping(dst_ip, timeout_ms, out_rtt_ms)`：
     - 先用 ARP 解析下一跳 MAC（超时最多 1000 ms）；
     - 构造 Ethernet(14) + IPv4(20, proto=1, TTL=64) + ICMP Echo Request(8 + 16B payload = 24B)，记录 `t0 = kernel_ticks()` 发送；
     - 在 `timeout_ms` 内循环收帧：分发 ARP 与其他 ICMP，若匹配 `type==0 && id==my_id && seq==my_seq && src_ip==dst_ip`，计算 `*out_rtt_ms = (kernel_ticks() - t0) * 10u` 并返回 `1`。
  6. **UDP**：`net_udp_exchange(dst_ip, src_port, dst_port, tx, tx_len, rx, rx_cap, timeout_ms)`：
     - 限制 `tx_len <= 1400u`；ARP 解析下一跳 MAC；
     - 构造 Ethernet(14) + IPv4(20, proto=17, TTL=64) + UDP(8, checksum=0 合法 IPv4 UDP) + payload 发送；
     - 在 `timeout_ms` 内循环收帧：分发 ARP/ICMP，若收到 `proto==17` 且 `udp_dst_port == src_port`，拷贝负载（`min(udp_data_len, rx_cap)`）到 `rx` 并返回长度；超时返回 `-1`。
- **单步验证**：Clang `-Wall -Wextra -Oz` 编译 `c/net.c` 零警告零错误。

### 微任务 D3：接入内核 + 构建脚本 + 新建 `sdk/apps/net/main.c`（`NET.MEX`）
- **修改文件**：`c/kernel.c`、`c/build_c.py`、`c/tests/gui_damage_test.py`、`c/tests/kernel_minicc_test.py`、`sdk/apps/net/main.c`（新建）
- **具体改动**：
  1. `c/kernel.c`（仅读 `#include` 处 15-25 行、`syscall_handler` 8090-8130 行、`kmain` 8210-8235 行）：
     - `#include "e1000.h"`、`#include "net.h"`；
     - `kmain()` 中在 `(void)xhci_init();` 后调用 `if (e1000_init()) net_init();`；
     - `syscall_handler` 中在 `number == 44` 后增加 `else if (number == 45)`（`SYS_NET`）：实现 `op == 0`（INFO）、`op == 1`（PING，`sti/cli` 包裹）、`op == 2`（SET_CFG）、`op == 3`（UDP，校验用户指针后拷入内核静态 1408B 缓冲，`sti/cli` 调 `net_udp_exchange`，再拷回 `rx_ptr`）。
  2. `c/build_c.py`、`c/tests/gui_damage_test.py`、`c/tests/kernel_minicc_test.py`：
     - 编译并链接 `e1000.c` 和 `net.c`；
     - 在 `c/build_c.py` 中编译 `sdk/apps/net/main.c` → `c/build/net.mex`（CLI 模式，不加 `--gui`）并打包进 MiniFS 为 `"NET.MEX"`。
  3. 新建 `sdk/apps/net/main.c`（纯 CLI，约 160 行，MiniCC 兼容）：
     - 内联 `int $0x80` syscall 45 包装；
     - 支持子命令：
       - `net` / `net info`：打印 `NIC: Intel e1000`, `MAC: xx:xx:xx:xx:xx:xx`, `Link: UP/DOWN`, `IP / Mask / GW`, `TX / RX pkts`；
       - `net ping <a.b.c.d> [count]`：默认发 3 次（每次 2000ms 超时），输出 `Reply from <ip>: time=<ms>ms` 与汇总，全部失败返回非 0；
       - `net udp <a.b.c.d> <port> <text>`：发 UDP 并打印 `UDP reply (<n> B): <text>`；
       - `net ip <ip> <gw> [mask]`：修改静态 IP 配置。
- **单步验证**：Clang 编译 `c/kernel.c` + MiniCC 编译 `sdk/apps/net/main.c`。

### 微任务 D4：新建 `c/tests/net_test.py` 并接入 `.github/workflows/ci.yml`
- **新建文件**：`c/tests/net_test.py`
- **测试设计**（QEMU `q35` + OVMF UEFI + `MiniOS-C.iso` + `-netdev user,id=n0 -device e1000,netdev=n0`）：
  1. 在宿主机启动一个本地 Python `socket.SOCK_DGRAM` UDP 回声线程监听 `127.0.0.1:<udp_port>`（收到 `b"HELLO_MINIOS"` 回复 `b"ECHO:HELLO_MINIOS"`，在 QEMU SLIRP 中客户机访问 `10.0.2.2:<udp_port>` 会自动直达宿主机 `127.0.0.1:<udp_port>`！）；
  2. 验证启动串口出现 `[e1000] mac=... link=1`；
  3. 客户机执行 `NET info > N1.TXT ; download N1.TXT` → 校验 `MAC:`、`10.0.2.15`、`10.0.2.2`、`Link: UP`；
  4. 客户机执行 `NET ping 10.0.2.2 2 > N2.TXT ; download N2.TXT` → 校验收到 `Reply from 10.0.2.2`（真实 ARP + ICMP Echo 往返！）；
  5. 客户机执行 `NET udp 10.0.2.2 <udp_port> HELLO_MINIOS > N3.TXT ; download N3.TXT` → 校验收到 `ECHO:HELLO_MINIOS`（真实宿主机 UDP 往返！）；
  6. 客户机执行 `selftest` + warmed 0-frame-leak 检查。
- 将 `python3 c/tests/net_test.py` 加入 `.github/workflows/ci.yml`。
