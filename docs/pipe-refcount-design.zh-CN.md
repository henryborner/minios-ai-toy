# 管道端引用计数 / dup / 多读者写者 设计（v1 草案）

状态：**设计草案 v1**（待评审后冻结）。日期：2026-12-15。

---

## 1. 现状（源码依据）

- `struct kpipe`（`c/kernel.c:2885-2892`）：
  `u32 phys; u32 owner_pid; u16 head, tail, count; u8 open_w, open_r; u8 used;`
  全局 4 槽 `pipes[NPIPES]`，每槽一个按需分配的 4 KiB 环形缓冲页。
- 每任务只有四个 1-based 字段（`struct task`，`c/kernel.c:2396-2400`）：
  `pipe_w_id` / `pipe_r_id`（写/读端）、`stdio_in_pipe` / `stdio_out_pipe`
  （是否重定向 stdio）。另有 `wait_pipe`、`wait_pipe_write` 用于阻塞唤醒。
- 内核函数：`pipe_free` `:6335`、`pipe_close_write` `:6349`、`pipe_close_read`
  `:6359`、`pipe_reset` `:6369`、`pipe_may_use` `:6385`、`kernel_pipe_alloc`
  `:6402`、`pipe_write` `:6409`、`pipe_read` `:6431`、`pipe_wait_ready` `:6453`、
  `pipe_release_task` `:6461`、`pipe_block_op` `:6526`、`kernel_pipe_abort`
  `:6555`、`kernel_pipe_bind_console` `:6563`、`wake_pipe_tasks` `:6323`。
- 用户接口 `SYS_PIPE=33`（`sys_pipe_call` `:9509-9594`）：
  `a1=(id<<8)|op`：
  `0 reset`、`1 阻塞写`、`2 阻塞读`、`3 close_write`、`4 close_read`、
  `5 非阻塞写`、`6 非阻塞读`。
- 任务的引用来源是直接写字段：
  - spawn 时 `req.pipe_in/out` 写 `child.pipe_r_id/stdio_in_pipe`、
    `child.pipe_w_id/stdio_out_pipe`（`:9821-9830`）；
  - `kernel_pipe_bind_console` 写对应控制台任务的字段（`:6571-6574`）；
  - sys_pipe op 1/2/5/6 在调用时把 `tasks[current].pipe_w_id/r_id` 设为 `id+1`
    （`:9547, 9554, 9581, 9589`）。
- 调用方：Shell（`sdk/apps/shell/main.c`，`shell_alloc_pipe` `:2109`，
  `shell_close_pipe_both` `:2122`，单命令 `:2150-2270`，N 级管道 `:2573-2660`）、
  GUI 演示 `launch_pipe_pair`（`c/gui.c:2667-2720`）、
  Python `minios.pipe_*`（`c/mpy_port/modminios.c:310-343`）、
  C SDK `minios_pipe`（`c/minicc/rt/include/minios.h` 常量 + `rt_minios.c:495`）。

## 2. 现在坏在哪

1. **`open_r` / `open_w` 是 0/1 布尔量**：任一方第一次 `close_write` 就把
   `open_w=0`，其它写者的引用瞬间失效——两个写者时，先退出的那个会让读者
   提前 EOF／另一个写者提前拿到 -1。读者同理。
2. **没有 `dup`**：同一任务无法多持有一个端引用，"复制一份描述符"做不到；
   每任务每方向只有一个字段。
3. **归属靠扫描任务字段近似**：`pipe_release_task`（`:6461-6524`）退出时扫所有
   任务，看有没有别的任务的 `pipe_*` / `stdio_*` 指向同一 pipe，再决定是否
   close；`pipe_may_use`（`:6385`）也用字段判定。同一任务的 `pipe_w_id` 与
   `stdio_out_pipe` 同时指向一个 pipe 时，语义上只是一个持有者，扫描无法区分
   "一个任务持有多份引用"。
4. **close 不验证持有者**：op3/op4 只要 `pipe_may_use` 通过就无条件
   `open_w/open_r=0`；非持有者也能关掉别人的端。
5. `reset` 后两个端是"开着的"但不属于任何任务，谁先来谁算持有者——退出时的
   回收全靠扫描兜底，一旦引入计数必须明确它的归属规则。

## 3. 目标 / 非目标

**目标**

- G1 每个 pipe 端按**引用数**管理（`u16 readers` / `u16 writers`）。
- G2 多读者：多个读引用竞争同一缓冲；只有 `writers==0` 且缓冲空时才 EOF。
- G3 多写者：多个写引用都能写；只有 `readers==0` 时写才失败（-1），
  读者关闭时阻塞中的写者被唤醒并得到 -1。
- G4 新增 `dup`：把调用者持有的某个端引用再复制一份；两份引用可分别关闭，
  真正关闭要等引用数归零。
- G5 任务退出 / 被 kill 时释放它名下的全部引用（主引用 + dup 引用）。
- G6 现有 op 0–6 的调用协议、Shell/SDK/Python 用法保持不变（单写者单读者
  的行为逐项不回归）；补齐"非持有者 close → -1 EBADF"。

**非目标（这一轮不做）**

- 不把 pipe 端变成按 fd 编号的系统调用（不引入 pipe fd / dup2 / fcntl）；
  `dup` 是"复制端引用"，返回 0/-1，不返回新编号。
- 不实现 SIGPIPE、select/poll、非阻塞 reopen、命名管道。
- 不改 `NPIPES=4`、缓冲页大小 4096、`owner_pid` 权限模型。

## 4. 设计

### 4.1 数据结构

```c
/* c/kernel.c：struct kpipe 去掉 open_w/open_r 两个 u8，改成计数 */
struct kpipe {
    u32 phys;
    u32 owner_pid;
    u16 head, tail;
    u16 count;
    u16 readers;     /* 当前读端引用数 */
    u16 writers;     /* 当前写端引用数 */
    u8 used;
    u8 pad0;
};

/* struct task 增加（每任务 NPIPES 个字节，共 8 字节） */
u8 pipe_dup_r[NPIPES];   /* 该任务额外持有的读端引用数（dup 得到的） */
u8 pipe_dup_w[NPIPES];   /* 该任务额外持有的写端引用数 */
```

- 原有字段保留原义：`pipe_r_id == id+1` 是任务对 pipe id 的**主读引用**，
  `pipe_w_id == id+1` 是**主写引用**；`stdio_in_pipe` / `stdio_out_pipe` 只是
  "这个端同时是我的 stdin/stdout"的属性（与主引用同一份引用，不单独计数）。
- 定义辅助谓词：任务持有读端引用 ⇔ `pipe_r_id==id+1 || pipe_dup_r[id]>0`，
  写端同理。
- 因此一个任务对某 end 可持有的引用数 = 主引用 0/1 + dup 计数 0..255。

### 4.2 引用规则

- **R1 reset**（op 0，仅 owner 可调，保持现状）：`pipe_free` 后
  `used=1, readers=1, writers=1, owner_pid=当前任务 pid（内核上下文为 0）`。
  这两个初始引用是"浮动的"，还没有归属到某个任务（与今天 `open_r=open_w=1`
  的语义一致）。
- **R2 claim（把一个端交给任务）**：`pipe_claim(t, id, dir)`：
  - 若 t 已经持有该端 → 不变；
  - 若该端计数为 0 → 失败（写端则后续写返回 -1）；
  - 若**当前没有任何任务持有该端** → t 接管那个已有的初始引用，计数不变；
  - 否则（已有任务的持有者）→ 计数 +1（新引用）。
  调用点（必须全部走 claim，覆盖现在所有直接写字段的地方）：
  - spawn 的 `req.pipe_in` → `pipe_claim(child, id, READ)`；
    `req.pipe_out` → `pipe_claim(child, id, WRITE)`（同时设 `stdio_*`）；
  - `kernel_pipe_bind_console` 选中的控制台任务 → claim；
  - sys_pipe op 1/2/5/6 调用者 → 若未持有则 claim（保留原来顺手设
    `pipe_w_id/pipe_r_id` 的副作用）。
  "第一持有者接管初始引用"是保持现有 Shell 协议不变的关键：Shell `reset`
  后并不显式关自己那份，孩子退出/关闭时才该 EOF。
- **R3 dup（新 op 7 / 8）**：`PIPE_DUP_READ=7`、`PIPE_DUP_WRITE=8`，
  `a1=(id<<8)|op`。要求调用者**持有该端**或 `owner_pid` 为它：
  - `tasks[current].pipe_dup_r[id]++`（或 w）且全局 `readers++`（w 同理）；
  - 成功返回 0，失败返回 -1（EBADF）。
  - 单任务单端 dup 上限 255；再 dup 返回 -1 且不改变任何计数。
- **R4 close（op 3 = close_write，op 4 = close_read）**：
  - 调用者必须是该端持有者或 owner，否则返回 -1（EBADF），全局计数不变。
  - 优先释放 dup：若 `pipe_dup_w[id] > 0` → 减 1 并 `writers--`；
  - 否则若 `pipe_w_id == id+1` → `pipe_w_id=0`（`stdio_out_pipe` 保留原值，
    与今天 op3 只清 `pipe_w_id` 一致）并 `writers--`；
  - 若调用者是 owner 但不持有（失败路径上的 `shell_close_pipe_both`）→
    允许直接 `writers--`/`readers--`；
  - 每次变化后：`writers==0` 唤醒阻塞读者（读完缓冲后 EOF）；
    `readers==0` 唤醒阻塞写者（写返回 -1）；若 `readers==0 && writers==0`
    则 `pipe_free`。
- **R5 任务退出 `pipe_release_task(slot)`**（重写）：对该任务每个 pipe：
  `r = (pipe_r_id==id+1) + pipe_dup_r[id]`，`w = (pipe_w_id==id+1) + pipe_dup_w[id]`；
  `readers -= r; writers -= w`；清字段与 dup 计数。计数归零按 R4 唤醒/释放。
  不再用"扫其它任务的字段"做判断。owner 退出且 pipe 仍有人持有时把
  `owner_pid=0`，没人持有则 `pipe_free`。
- **R6 就绪与阻塞**：
  - `pipe_wait_ready(id, write)`：写就绪 ⇔ `readers>0 && count<4096`；
    读就绪 ⇔ `count>0 || writers==0`。
  - `pipe_write`：`!used || writers==0 || readers==0` → -1；照旧 4096 循环写；
  - `pipe_read`：`readers==0`（不可能被人调用）→ -1；`count==0 && writers==0`
    → -1（沿用今天 EOF 的 -1 约定）；
  - 任何引用数变化（dup 除外）都调用 `wake_pipe_tasks(id)`，让阻塞者重新评估。
- **R7 生命周期 / 安全**：
  - `pipe_free(id)` 时**清掉所有任务**对该 id 的主字段（`pipe_w_id/pipe_r_id/
    stdio_*`）和 `pipe_dup_r/w[id]`，防止 stale 引用误伤同槽后来新建的 pipe；
  - `kernel_pipe_abort`（GUI 失败路径）等价于强制把两端计数归零再 free；
  - `pipe_may_use(id)` 改为：owner、持有者（主字段或 dup 计数）、或 free 槽
    的创建者，其它一律拒；`id` 越界仍在 `sys_pipe_call` 最前面挡掉。

### 4.3 系统调用与头文件

| op | 名字 | 参数 | 返回 |
|---|---|---|---|
| 0 | RESET | a1=(id<<8)|0 | 0 / -1 |
| 1 | WRITE 阻塞 | a2=用户指针, a3=len | 写入字节数 / -1 |
| 2 | READ 阻塞 | a2, a3 | 读得字节数 / -1(EOF/错误) |
| 3 | CLOSE_WRITE | — | 0 / -1 |
| 4 | CLOSE_READ | — | 0 / -1 |
| 5 | WRITE NB | 同 1 | 0 满 / -1 读端没了 / n |
| 6 | READ NB | 同 2 | 0 空 / -1 EOF / n |
| **7** | **DUP_READ** | a1=(id<<8)|7 | 0 / -1(EBADF) |
| **8** | **DUP_WRITE** | a1=(id<<8)|8 | 0 / -1(EBADF) |

- `c/minicc/rt/include/minios.h` 加 `MINIOS_PIPE_DUP_READ 7` /
  `MINIOS_PIPE_DUP_WRITE 8`（顺带补上现在 Shell 私有的 NB 常量 5/6 可选），
  重新生成 `c/minicc/src/builtin_inc.c` 中的副本，
  跑 `python tools/check_header_sync.py`。
- Python 暴露（可选但建议）：`modminios.c` 加 `minios.pipe_dup_read(id)` /
  `pipe_dup_write(id)`，各自返回 int。
- C SDK 侧只加常量，不改函数签名。

### 4.4 兼容性核对（逐条对照现有调用方）

- **Shell 单命令**（`sdk/apps/shell/main.c:2150-2270`）：reset 后 spawn 把读端
  交给孩子（第一持有者接管 R2），父进程用 op1/5 写 → 自己 claim 写端（第一
  持有者算初始那份）→ 写完 close_write → writers 0 → 孩子读端 EOF。行为不变。
- **N 级管道**（`:2573-2660`）：每个中间 pipe 的写端由 stage i claim、读端由
  stage i+1 claim，Shell 自己不持有 → 无任何字段计数需要改 Shell；写者孩子
  退出 → writers 0 → 读者 EOF。行为不变。
- **stdout/文件重定向**：`stdio_out_pipe` 只作属性，不重复计数；断言 spawn
  写 `stdio_*` 时同步设 `pipe_*`（现在就是成对写的，`:9823-9829`）。
- **GUI `launch_pipe_pair`**：`kernel_pipe_alloc`(reset) → 启动两个 Python 任务
  → `kernel_pipe_bind_console` claim 两端；行为不变。
- **Python `minios.pipe_*`**：`pipe_reset` 后自己 `pipe_write`（claim）→ 写方
  持有；`pipe_close` 释放；不变。
- **失败路径**：Shell 在 spawn 失败时对刚 reset 的 pipe 调
  `shell_close_pipe_both`（自己是 owner、未持有）→ R4 允许 owner 强制减到 0。

### 4.5 明确的行为变化（预期）

- 两个写者中一个 close_write 不再导致另一个写者失效；EOF 只在最后一个
  写引用消失后出现。
- 两个读者同时读时各拿一部分字节；一个读者 close 不再让写者提前 -1。
- 非持有者（且非 owner）调 op3/op4 从"无条件关端"变为返回 -1 EBADF。
- `pipe_free` 会清掉所有任务对该槽的残留字段（以前不会）。

## 5. 测试计划

全部跑在 QEMU 客机里。新增一个 C SDK fixture（例如
`c/tests/sdk_fixtures/pipe_ref_test.c`，走 `minios_pipe()`）和一个 Python 驱动
（模型照 `c/tests/sdk_mex_test.py` 的 fixture 上传/运行方式；也可先加进
`sdk_mex_test.py`）。

| 用例 | 内容 | 期望 |
|---|---|---|
| T1 多写者 | reset；两个子任务各持写端，各写一段后退出；父读 | 读到两段之和；两个都退出后才 EOF(-1) |
| T2 多读者 | 一个写者写 N 字节后关；两个读端子任务 | 合计读完 N 字节；两边最终 EOF |
| T3 dup 写 | 任务 reset→claim 写→dup_write→close_write(一次)→仍能写；再 close→读端 EOF | 第一次 close 后写成功；最后才 EOF |
| T4 dup 读 + 退出 | 读端 dup 后原主引用关闭；进程退出时 dup 也被回收 | 写者只在最后一次读数归零后 -1 |
| T5 dup 上限 | 连续 dup 255 次后继续 dup | -1，计数不变（无溢出/泄漏） |
| T6 非持有者 close | B 调 op3/op4 对 A 的 pipe | -1 EBADF，A 的端仍可用 |
| T7 非 owner reset | 非 owner 调 op0；id=99 / 0xFF | -1 EBADF（沿用现有 kernel_k9_test 断言） |
| T8 reset 后旧引用 | 有持有者时 owner 再 reset；旧任务再读写 | -1，不访问已释放页；新 pipe 正常 |
| T9 写者 EPIPE | 所有读者 close 后写（阻塞/非阻塞）| -1，阻塞写者被唤醒 |
| T10 泄漏 | 循环 1000 次 reset/dup/close | 空闲页数不降（sysinfo / 内核计数） |
| T11 回归 | `sdk_mex_test.py`（abi_suite/pipe_prod）、`kernel_k9_test.py`、`shell_mex_test.py` 的管道用例 | 全过 |

**门禁**：`python c/build_c.py`（`MiniOS-C.img` 1,474,560 B；
`kernel.bin ≤ 262,144`；`__bss_end < 0x400000`）、`python tools/smoke_test.py`、
上述测试、`python tools/check_header_sync.py`，最后跑一次 CI。

## 6. 实施顺序

1. **数据模型**：`kpipe` 计数化；加 `pipe_dup_r/w`；`pipe_free/close/reset/
   write/read/wait_ready/may_use` 改计数版；先不加新 op，老行为保持。
2. **claim 统一**：spawn、`kernel_pipe_bind_console`、sys_pipe op1/2/5/6 全部走
   `pipe_claim`；重写 `pipe_release_task` 为按任务持有量扣减；删掉旧的
   "扫其它任务字段"逻辑。
3. **dup**：op7/op8、`minios.h` 常量、`builtin_inc.c`、`modminios.c`。
4. **测试**：新 fixture + 驱动，T1–T10；跑 T11 回归与全部门禁。
5. 更新设计文档状态 + `xfail.md` 如需要；提交、推 origin、同步镜像仓
   （涉及 `c/minicc/rt/include/minios.h` 与 `builtin_inc.c` 时按 AGENTS.md
   走 `minicc-ai-toy` 同步与 `--rt-only --test-frontend --host --cc` 验证）。

预计 diff：`c/kernel.c` 约 150–250 行改动；`modminios.c`/`minios.h` 小改；
测试约 1 个 fixture + 1 个驱动。

## 7. 风险与待评审点

- **"首个持有者接管初始引用"** 是这个设计的关键不变量：它让现有 Shell 不改
  就能保持 EOF 时机；如果评审认为不如干脆改成 POSIX 式（reset 的引用是
  owner 的，spawn 时复制并让 Shell 关闭自己那份），就要连带改
  `sdk/apps/shell/main.c`，范围变大。**请重点评这一点。**
- `u16 readers/writers` 上限：每任务最多 255 dup × 任务数，够用；dup 计数用
  u8 要在 +1 前判 255。
- owner 是否允许"不持有也能 close 一端"：Shell 失败路径需要它；设计里允许。
- `pipe_free` 清理所有任务的字段后，原调用方是否有人还依赖这些字段（例如
  `stdio_out_pipe` 重定向）——需要逐条 grep 确认（现已知 `sys_write`
  `:8792`、`sys_poll_key` `:9450` 读它）。
- 唤醒：`wake_pipe_tasks` 会把该 pipe 上阻塞的所有任务都置 READY，计数变化后
  它们会重新检查；不会误给 EOF/-1。
