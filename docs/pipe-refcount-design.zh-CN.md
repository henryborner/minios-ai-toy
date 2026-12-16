# 管道端引用计数 / dup / 多读者写者 设计（v2，已吸收评审）

状态：**已实现**（设计 v2，v1 经独立评审后修订；2026-12-16 落地）。日期：2026-12-16。

v1 → v2 的修订点（评审意见见 §8）：

1. 初始"浮动引用"改成**显式 `init_r/init_w` 标志**（不再是 count 本身）；
   owner 不持有端时的 close 只消耗仍存在的浮动引用，其它情况 no-op（防下溢）。
2. 每个 pipe 加 **`gen` 代数**：reset/free/abort 递增；`pipe_block_op` 睡眠醒来
   发现代数变了立即返回 -1（防 ABA 醒来写进复用后的新 pipe）。
3. owner 退出：释放自己**仍浮动的初始引用**；有别人持有时 `owner_pid=0`，
   没有任务持有时 `pipe_free`。
4. `pipe_may_use` 保留 `owner_pid==0 → 允许`（GUI `launch_pipe_pair` 的 pipe
   是内核上下文 reset 的、owner=0，Python 任务先写、bind_console 后 claim）。
5. claim 遇到该方向已有的**主字段指向另一个 pipe** 时 → 把旧主引用迁成
   `pipe_dup_*[old]++`，再写新主字段（不丢计数）。
6. 任务对某端的最后一根引用被释放时，清掉匹配的 `stdio_in/out_pipe`。
7. claim 失败（该端计数为 0）时 spawn 不设置重定向字段（明确语义）。
8. 两个任务构造点都要把 `pipe_dup_r/w` 清零；holder 扫描不看 TASK_DONE。
9. `kpipe.readers/writers` 用 **u32**（u16 可能被 256 任务×255 dup 打满）。
10. claim/dup/close/release/free 全部在 `irq_save_flags()` 临界区里。
11. claim/dup/close 的权限按**端**判（owner、owner_pid==0、或该端持有者）。
12. `pipe_wait_ready(write)` 保持旧语义：`readers==0 || count<4096`。
13. `sdk/include/minios.h`、`c/minicc/rt/include/minios.h`（必须逐字节相同）、
    `builtin_inc.c`、`rt_syscall.h` 四处常量都要同步。
14. T10 改为"先写数据再循环"并加入 4 槽耗尽检查；补 §5 的新用例 T12–T19。

---

## 1. 现状（源码依据）

- `struct kpipe`（`c/kernel.c:2885-2892`）：
  `u32 phys; u32 owner_pid; u16 head, tail, count; u8 open_w, open_r; u8 used;`
  全局 4 槽 `pipes[NPIPES]`，每槽一个按需分配的 4 KiB 环形缓冲页。
- 每任务四个 1-based 字段（`struct task`，`c/kernel.c:2396-2400`）：
  `pipe_w_id` / `pipe_r_id`、`stdio_in_pipe` / `stdio_out_pipe`；另有
  `wait_pipe`、`wait_pipe_write` 用于阻塞唤醒。
- 内核函数：`pipe_free` `:6335`、`pipe_close_write` `:6349`、`pipe_close_read`
  `:6359`、`pipe_reset` `:6369`、`pipe_may_use` `:6385`、`kernel_pipe_alloc`
  `:6402`、`pipe_write` `:6409`、`pipe_read` `:6431`、`pipe_wait_ready` `:6453`、
  `pipe_release_task` `:6461`、`pipe_block_op` `:6526`、`kernel_pipe_abort`
  `:6555`、`kernel_pipe_bind_console` `:6563`、`wake_pipe_tasks` `:6323`。
- `SYS_PIPE=33`（`sys_pipe_call` `:9509-9594`），`a1=(id<<8)|op`：
  `0 reset`、`1 阻塞写`、`2 阻塞读`、`3 close_write`、`4 close_read`、
  `5 非阻塞写`、`6 非阻塞读`。
- 引用来源（把字段直接写上的地方）：spawn `:9821-9830`；
  `kernel_pipe_bind_console` `:6571-6574`；sys_pipe op1/2/5/6
  `:9547,9554,9581,9589`；两个任务构造点清字段 `:3895-3898, 4168-4171`。
- 调用方：Shell（`sdk/apps/shell/main.c`：`shell_alloc_pipe` `:2109`，
  `shell_close_pipe_both` `:2122`，单命令 `:2150-2270`，N 级管道 `:2573-2660`）、
  GUI `launch_pipe_pair`（`c/gui.c:2667-2720`）、Python `minios.pipe_*`
  （`c/mpy_port/modminios.c:310-343`）、C SDK（`minios.h` 常量，`rt_minios.c:495`）。

## 2. 现在坏在哪

1. `open_r`/`open_w` 是 0/1：第一次 close 就把整个端关掉 → 多写者提前 EOF、
   多读者提前 EPIPE。
2. 没有 `dup`：每任务每方向只有一个字段。
3. 归属靠扫任务字段近似（`pipe_release_task` `:6461-6524`、`pipe_may_use`
   `:6385`）；同一任务 `pipe_w_id` 与 `stdio_out_pipe` 指向同一 pipe 时其实
   只是一份持有。
4. close 不验证持有者：op3/op4 只要 `pipe_may_use` 过就无条件关端。
5. reset 后的"开着"的端不属于任何任务，靠扫描兜底回收。

## 3. 目标 / 非目标

**目标**：G1 端引用计数；G2 多读者（EOF 只在 writers==0 且缓冲空）；
G3 多写者（readers==0 才写失败；阻塞写者被唤醒得 -1）；G4 新增 dup（复制
端引用，可分别关闭）；G5 任务退出/kill 只释放自己名下的引用；G6 现有
op 0–6 调用协议和 Shell/SDK/Python 用法不变（非持有者 close → -1 EBADF）。

**非目标**：不引入 fd 编号式 pipe（无 dup2/fcntl/open pipe）；无 SIGPIPE、
select/poll、命名管道；不改 `NPIPES=4`、缓冲 4096。

## 4. 设计

### 4.1 数据结构

```c
struct kpipe {
    u32 phys;
    u32 owner_pid;
    u16 head, tail, count;
    u16 pad0;
    u32 readers;     /* 读端引用总数 = init_r + 任务持有的读引用 */
    u32 writers;     /* 写端引用总数 = init_w + 任务持有的写引用 */
    u8 init_r, init_w; /* reset 产生、尚未被第一个持有者接管的浮动引用 */
    u8 used;
    u8 pad1;
    u32 gen;         /* reset/free/abort 递增，防阻塞等待者的 ABA */
};

/* struct task 新增（NPIPES 定义移到 struct task 之前） */
u8 pipe_dup_r[NPIPES];   /* 任务额外 dup 到的读端引用数（0..255） */
u8 pipe_dup_w[NPIPES];
```

- 原字段原义：`pipe_r_id == id+1` 是**主读引用**，`pipe_w_id == id+1` 是
  **主写引用**；`stdio_in/out_pipe` 只是属性（同一份引用，不单独计数）。
- 不变量：`readers == init_r + Σ_t ( (tasks[t].pipe_r_id==id+1) +
  tasks[t].pipe_dup_r[id] )`，writers 对称。所有变化都走下面的 helper。
- 扫描"有没有任务持有该端"只看字段/dup 计数，**不按 TASK_DONE 等状态过滤**
  （TASK_DONE 到 task_free_frames 之间仍持有引用）。

### 4.2 helper 与规则

- **`pipe_any_holder(id, write)`**：扫所有 task 槽（不过滤状态），有
  `pipe_*_id==id+1` 或 `pipe_dup_*[id]>0` 即真。
- **R1 reset**（op0，仅 owner/空槽可调）：`pipe_free` 后
  `used=1, readers=writers=1, init_r=init_w=1, head=tail=count=0,
   owner_pid=当前任务 pid（内核上下文 0）`。
- **R2 claim**：`int pipe_claim(int slot, int id, int write)`，成功 1 失败 0：
  1. 槽/范围/`used` 检查；
  2. 已持有该端（主字段或 dup 计数）→ 返回 1（no-op）；
  3. 权限（按端）：`owner_pid==0`（无主，GUI 情形）或
     `owner_pid==tasks[slot].pid` 或该端已持有 → 允许，否则 0；
  4. 该端计数为 0（端已关闭）→ 0；
  5. 占用存储：该方向主字段为空 → 用主字段；主字段指着**另一个** pipe →
     `pipe_dup_w[old]++`（旧主引用迁成 dup，计数不变；若已达 255 则失败）
     再把主字段设为 `id+1`；
  6. 计数：若该端 `init_*` 为 1 → 清 `init_*`（接管浮动引用，count 不变）；
     否则 `writers++/readers++`。
  - 调用点：spawn（`req.pipe_in` 读端、`req.pipe_out` 写端；**claim 失败则不设
    该方向的重定向字段**）、`kernel_pipe_bind_console`、sys_pipe op1/2/5/6
    （调用者）。
  - 重复调用（同一个任务反复 op1 写）→ 已持有 → no-op。
- **R3 dup**（新 op 7 = DUP_READ，8 = DUP_WRITE）：
  - 调用者必须持有该端**或** owner（`owner_pid==0` 时任何任务可 dup？否：
    需要"持有该端"——无主时先 claim 成持有）；该端计数必须 >0（不能复活
    已关闭的端）；
  - 该任务该端 dup 计数 == 255 → 失败 -1；否则 `pipe_dup_*[id]++` 且
    `readers++/writers++`；
  - 成功 0，失败 -1 + errno EBADF。
- **R4 close**（op3 写 / op4 读），`pipe_close_ref(id, write)`：
  - 调用者持有该端：
    - 若该端 `pipe_dup_*[id] > 0` → 减 1；否则清主字段 `pipe_w_id=0`；
    - `writers--/readers--`（对应端），并检查是否需要清 `stdio_out/in_pipe`
      （该任务该端已无任何引用时）；
  - 否则调用者是 owner 且该端还有**浮动** `init_*` → 清 `init_*` 并减计数
    （这是 Shell 失败路径 `shell_close_pipe_both` 需要的）；
    是 owner 但既无自己的引用也无浮动引用 → **no-op 返回 0**（不 decrement）；
  - 其它 → -1 EBADF，不动计数；
  - 计数变化后：`writers==0` 或 `readers==0` → `wake_pipe_tasks(id)`；
    `readers==0 && writers==0` → `pipe_free(id)`。
  - `pipe_may_use`（op 1..8 的总门）加入 dup 持有者判断，保留
    `owner_pid==0 → 允许` 与空槽 → 允许（回归：GUI 路径）。
- **R5 任务退出 `pipe_release_task(slot)`**（重写）：
  - 对每个 id：`r = (pipe_r_id==id+1) + pipe_dup_r[id]`，
    `w = (pipe_w_id==id+1) + pipe_dup_w[id]`；从 `readers/writers` 减去并清字段
    （包括 `stdio_*`）；计数减到 0 按 R4 唤醒/释放。
  - 然后 owner 扫尾：对 `owner_pid == 该任务 pid` 的 pipe：
    - 若没有任何任务持有任一端 → `pipe_free(id)`；
    - 否则：把仍为 1 的 `init_r/init_w` **释放掉**（=0 并减计数，使孩子能拿到
      EOF/EPIPE），`owner_pid=0`；若减完两个计数都为 0 → `pipe_free`；
      否则 `wake_pipe_tasks`。
  - 不再用"扫描其它任务的字段决定 close 哪一端"的旧逻辑。重复调用保持
    idempotent（字段已清零后 r=w=0）。
- **R6 就绪与阻塞**：
  - `pipe_wait_ready(id, write)`：写就绪 ⇔ `readers==0 || count<0x1000`
    （保持旧语义：读端没了也应唤醒去拿 -1）；读就绪 ⇔ `count>0 || writers==0`；
  - `pipe_write`：`!used || writers==0 || readers==0` → -1；照旧 4096 环形写；
  - `pipe_read`：`readers==0` → -1；`count==0 && writers==0` → -1（EOF 约定）；
  - `pipe_block_op`：进入时记 `gen = pipes[id].gen`；`sched_yield()` 醒来后若
    `pipes[id].gen != gen` → 返回 -1（reset/abort 后旧等待者不得操作新 pipe）；
  - 引用计数变化的唤醒：dup 不需要；close/release/free 都要。
- **R7 生命周期 / 安全 / 并发**：
  - `pipe_free(id)`：释放 phys 页，清计数/init/used/owner_pid，**清所有任务**对
    该 id 的主字段、stdio 字段与 dup 计数；`gen++`；`wake_pipe_tasks(id)`；
  - `kernel_pipe_abort` = 强制 free；
  - `kernel_pipe_bind_console`：索引用 `pipe_claim`，claim 失败返回 0；找不到
    任务时对端只做 "owner-without-holding close"（只消耗浮动 init 引用）；
  - claim/dup/close/release/free 都包在 `irq_save_flags()/irq_restore_flags()`
    临界区（`tasks` 表可能被 task_tables_grow 重新分配，内核上下文 IF=1）；
  - 两个任务构造点（`:3895-3898, 4168-4171`）同时把 `pipe_dup_r/w` 清零。

### 4.3 系统调用与头文件

| op | 名字 | 参数 | 返回 |
|---|---|---|---|
| 0 | RESET | a1=(id<<8)|0 | 0 / -1 |
| 1 | WRITE 阻塞 | a2=用户指针, a3=len | 写入字节数 / -1 |
| 2 | READ 阻塞 | a2, a3 | 读得字节数 / -1(EOF/错误) |
| 3 | CLOSE_WRITE | — | 0 / -1 |
| 4 | CLOSE_READ | — | 0 / -1 |
| 5 | WRITE NB | 同 1 | 0 满 / -1 / n |
| 6 | READ NB | 同 2 | 0 空 / -1 EOF / n |
| **7** | **DUP_READ** | a1=(id<<8)|7 | 0 / -1(EBADF) |
| **8** | **DUP_WRITE** | a1=(id<<8)|8 | 0 / -1(EBADF) |

- `sys_pipe_call` 的 op 范围门 `op>=1 && op<=6` → `<=8`；`pipe_may_use`
  更新（含 dup 持有者）。
- 常量同步四处：`sdk/include/minios.h`（canonical）、
  `c/minicc/rt/include/minios.h`（必须与 sdk 逐字节相同）、
  `c/minicc/src/builtin_inc.c`（内嵌文本）、`c/minicc/rt/rt_syscall.h`
  如也有 pipe 常量则一并加。加 `MINIOS_PIPE_DUP_READ 7` /
  `MINIOS_PIPE_DUP_WRITE 8`（并补上 NB 5/6 常量可选）。
- `python tools/check_header_sync.py` 必须过。
- Python 暴露：`modminios.c` 加 `minios.pipe_dup_read(id)` /
  `pipe_dup_write(id)`（返回 int），注册 qstr。
- C SDK 只加常量，不改签名。

### 4.4 兼容性

- Shell 单命令 `<`/`>`：reset 后孩子 claim 读端（接管 init_r），父进程 op1/5
  写时 claim 写端（接管 init_w）→ 写完 close_write → writers 0 → EOF 不变。
- N 级管道：中间 pipe 的写端由 stage i claim、读端由 stage i+1 claim，
  Shell 自己不持有；写者退出 → writers 0 → 读者 EOF。不变。
- GUI `launch_pipe_pair`：`kernel_pipe_alloc` 在内核上下文 → `owner_pid=0`，
  Python 任务 op1 能 claim（owner_pid==0 → 允许），随后 bind_console 再 claim
  （同任务已持有 → no-op）。必须保留 `owner_pid==0` 放行。
- Python `minios.pipe_*`：reset 后自己 write → claim；与以前一致。
- Shell spawn 失败路径：kill 掉的孩子已经释放过引用（计数可能 0），
  owner 的 `shell_close_pipe_both` 只对仍动的 init 引用生效，否则 no-op，
  不会下溢/泄漏。

### 4.5 明确的行为变化

- 多写者/多读者按引用正确工作；EOF/EPIPE 只等引用归零。
- 非持有者（且非 owner）op3/op4 从"无条件关端"变为 -1 EBADF。
- 任务对某端的最后引用释放后 `stdio_*` 随之清零（以前会残留并继续
  直接 `pipe_block_op` 读写）。
- spawn 时若该端已经没有人持有（count==0），不再设置对应重定向字段
  （以前的字段还会设上、随后每次写都 -1）。
- `pipe_free` 清掉所有任务对该槽的残留字段；reset/abort 让旧阻塞等待者
  直接返回 -1。

## 5. 测试计划

全部跑 QEMU 客机；新增 C SDK fixture（如 `c/tests/sdk_fixtures/pipe_ref_test.c`，
用 `minios_pipe()`）与 Python 驱动（照 `c/tests/sdk_mex_test.py` 的 fixture
上传/运行方式）。

| 用例 | 内容 | 期望 |
|---|---|---|
| T1 多写者 | reset；两个子任务各持写端，各写一段后退出；父读 | 两段和；都退出后才 EOF |
| T2 多读者 | 一写者写 N 字节后关；两个读端子任务 | 合计 N；两边最终 EOF |
| T3 dup 写 | reset→claim 写→dup_write→close_write(一次)→仍能写；再 close→读端 EOF | 第一次 close 后写成功；最后才 EOF |
| T4 dup 读 + 退出 | 读端 dup 后主引用关闭（按 API：close 会先释放 dup），进程退出回收 | 写者只在引用归零后 -1 |
| T5 dup 上限 | 连续 dup 到 255 后继续 | -1，计数不变 |
| T6 非持有者 close | B 对 A 的 pipe 调 op3/op4 | -1 EBADF，A 的端仍可用 |
| T7 非 owner reset / 越界 | 沿用 kernel_k9_test 的断言 + op7/8 越界 | -1 EBADF |
| T8 reset 后旧引用 | 有持有者时 owner 再 reset；旧任务再读写 | 新任务不受影响；旧字段已被清 |
| T9 写者 EPIPE | 所有读者 close 后写（阻塞/非阻塞） | -1，阻塞写者被唤醒 |
| T10 泄漏 | 先写数据，再 1000 次 reset/dup/close；4 槽占满检查 | 空闲页不降；4 槽能占满、第 5 个失败 |
| T11 回归 | sdk_mex_test（abi_suite/pipe_prod）、kernel_k9_test、shell_mex_test 管道 | 全过 |
| T12 阻塞等待者遇 reset | 写者阻塞在满 pipe 上时 reset | 旧等待者 -1；新 pipe 数据不被污染 |
| T13 owner 关闭未持有端 | 复现 spawn 失败路径（或直接 owner close 未持有） | no-op，不下溢；随后 reset 正常 |
| T14 owner 退出 | (a) 只有浮动引用 (b) 孩子持一端 | (a) 槽释放能重用 (b) 浮动端被释放，孩子拿到 EOF/-1，`owner_pid` 清 0 |
| T15 kill 持引用任务 | 杀持有写端的子任务 | 计数归零 → 读者 EOF，字段清理 |
| T16 stdio 后 claim 另一个 pipe | 孩子 stdout=A 写端，再 reset B 并写 B | stdout 仅 A；exit 时 A、B 都释放干净；A 读端 EOF |
| T17 关闭后 stdio | 持有 stdout pipe 的任务 close_write（另一个写者还在）后 print | 写失败/不泄漏；stdio_out_pipe 被清 |
| T18 关闭端 dup | dup 已关闭（count 0）的端 | -1，不会复活 |
| T19 同一任务拿两端 / pipe_in==pipe_out | reset→write→read 自己；spawn 同一 pipe 作 in 与 out | 正常，计数不重复 |

**门禁**：`python c/build_c.py`（`MiniOS-C.img` 1,474,560 B；
`kernel.bin ≤ 262,144`；`__bss_end < 0x400000`）、`python tools/smoke_test.py`、
`sdk_mex_test.py`、`kernel_k9_test.py`、`shell_mex_test.py`、
`python tools/check_header_sync.py`，最后跑 CI。

## 6. 实施顺序

1. 数据结构 + 计数版核心（kpipe 字段、任务 dup 数组、构造点清零、helper
   `pipe_any_holder/pipe_claim/pipe_drop`）；旧 op 行为对齐。
2. claim 统一（spawn / bind_console / op1/2/5/6）；重写 `pipe_release_task`；
   owner 退出规则；free 清字段 + gen。
3. dup（op7/8）、close 权限与 owner-floating 分支、stdio 清理。
4. 头文件/常量四处同步 + `modminios.c` 暴露。
5. 新 fixture + 驱动（T1–T19），回归 + 门禁。
6. 更新文档状态、xfail 如需；提交 + 推 origin；镜像仓按 AGENTS.md 同步
   （`minios.h`、`builtin_inc.c` 等）并 `--rt-only --test-frontend --host --cc`。

预计 diff：`c/kernel.c` 约 200–300 行改动；头文件/绑定小改；测试 1 fixture + 1 驱动。

## 7. 风险 / 待确认

- claim 的"接管浮动引用"与任务退出 owner 扫尾是核心不变量，全部变化必须走
  helper（不允许直接改 `readers/writers`）。
- `u8` 的 dup 计数上限 255，u32 端计数防溢出。
- 中断安全：`irq_save_flags()` 在嵌套调用中可重入（保存/恢复 EFLAGS）。
- 如果实现中发现 Shell 的某个失败路径依赖旧的"无条件 close"语义，以"绝不让
  计数下溢"为准，必要时只修 Shell 的那一处调用点。

## 8. 评审意见处置表（v1 → v2）

| # | 评审发现 | 处置 |
|---|---|---|
| 1 | owner 不持有却直接减计数会下溢/偷别人的引用 | 引入 `init_r/init_w`；owner 只在浮动引用存在时减；否则 no-op |
| 2 | reset/abort 后旧阻塞等待者 ABA 写进新 pipe | `gen` 代数，`pipe_block_op` 醒后校验 |
| 3 | owner 退出按计数判断不对，且不释放浮动引用 | 按任务持有扫描；退出时释放浮动引用；无人持有则 free |
| 4 | `pipe_may_use` 丢了 `owner_pid==0 → 允许` | 保留；claim/dup 按端判权限 |
| 5 | claim 覆盖另一个主字段丢计数 | 旧主引用 migrates 到 `pipe_dup_*[old]` |
| 6 | `stdio_*` 在引用释放后残留仍直接读写 | 最后一根引用释放时清对应 stdio 字段 |
| 7 | spawn claim 失败语义未定义 | 不设重定向字段 |
| 8 | 构造点没清 dup 数组 | 两处清零 |
| 9 | 扫描要包括 TASK_DONE | holder 扫描不过滤状态 |
| 10 | 无 IRQ 保护 / tasks 重分配 | 全部临界区；不跨分配保留扫描结果 |
| 11 | u16 可能溢出 | 改 u32 |
| 12 | owner 可 dup 关闭的端（复活） | dup 要求端计数>0 |
| 13 | wait_ready(write) 丢了"读端没了⇒就绪" | 保持 `readers==0||count<4096` |
| 14 | may_use 按 pipe 不按端 | claim/dup/close 按端判权限 |
| 15 | bind_console/abort 的引用语义 | bind 用 claim（失败返回 0）；no-task 用浮动 close；abort=强制 free |
| 16 | release 细节、T4 措辞、close 返回值变化 | 见 R4/R5 与 §4.5 |
| 18 | 头文件同步遗漏 sdk/include、rt_syscall.h | §4.3 四处同步 |
| 19 | T10 空转（reset 不分配页） | 先写数据 + 4 槽耗尽检查 |
| 20 | 缺用例 | 补 T12–T19 |
| 23 | spawn 在 claim 前就 TASK_READY | 保持顺序（syscall IF=0）；claim 可重入 no-op |
| 24 | claim 返回值约定 | §4.2 R2 写明 |

## 9. 实现记录（2026-12-16）

### 改动文件

| 文件 | 内容 |
|---|---|
| `c/kernel.c` | `kpipe` 计数 / init / gen 字段；`struct task` 的 `pipe_dup_r/w`（两个构造点清零）；`pipe_task_holds / pipe_any_holder / pipe_zero_task_refs / pipe_after_change / pipe_grant / pipe_claim / pipe_close_self / pipe_dup`；重写 `pipe_free / reset / write / read / wait_ready / release_task / block_op`、`kernel_pipe_abort / bind_console / alloc`；`sys_pipe_call` 加 op7/8、claim 与权限；spawn 用 `pipe_grant` |
| `sdk/include/minios.h` | `MINIOS_PIPE_WRITE_NB 5`、`READ_NB 6`、`DUP_READ 7`、`DUP_WRITE 8` |
| `c/minicc/rt/include/minios.h` | 同上（与 sdk 逐字节相同） |
| `c/minicc/rt/rt_syscall.h` | 同上 |
| `c/minicc/src/builtin_inc.c` | 内嵌副本同步 4 个常量 |
| `c/mpy_port/modminios.c` | `minios.pipe_dup_read(id)` / `minios.pipe_dup_write(id)` |
| `c/tests/sdk_fixtures/pipe_ref_test.c` | `PIREF.MEX` fixture：父进程驱动 T1–T19，子进程按 argv 模式复跑自己 |
| `c/tests/pipe_refcount_test.py` | 独立 QEMU 驱动：构建 / 注入 fixture、检查 `[piperef] <name> PASS` 行 |
| `.github/workflows/ci.yml` | 在 SDK/MEX 套件之后加 pipe refcount 步骤 |

### 验证结果

- `python c/build_c.py`：`MiniOS-C.img = 1,474,560 B`，`kernel.bin = 183,516 B`
  （≤ 262,144），`__bss_end = 0x35e034`（< 0x400000）。
- `python tools/check_header_sync.py`：OK。
- `python tools/smoke_test.py`：PASS。
- `python c/tests/kernel_k9_test.py`：PASS（含 pipe EBADF 断言）。
- `python c/tests/sdk_mex_test.py`：6/6 PASS（abi_suite 的 pipe IPC/status）。
- `python c/tests/shell_mex_test.py`：8/8 PASS（重定向 / 管道 / 后台作业）。
- `python c/tests/pipe_refcount_test.py`：20 个标记全 PASS，`[piperef] ALL PASS`：
  t1_multi_writer、t2_multi_reader、t3_dup_write、t4_dup_read_exit、
  t5_dup_limit、t6_non_holder_close、t7_permission、t8_reset_invalidates、
  t9_writer_epipe、t10_no_leak、t12_reset_wakes_waiter、t13_owner_close_unheld、
  t14a_owner_exit_plain、t14b_owner_exit_holder、t15_kill_holder、
  t16_stdio_other_pipe、t17_stdio_close、t18_dup_closed_end、
  t19a_same_task_both、t19b_pipe_in_eq_out。
- `mirror`（minicc-ai-toy）：同步 `src/`、`rt/`、`test_frontend.c` 后
  `python build_minicc.py --rt-only --test-frontend --host --cc` PASS
  （1623 checks，0 failures）。

### 测试过程中的约定 / 发现

- `SYS_PIPE` 单次 op1/op5 写最多 4096 字节（`a3 <= 4096` 门）；超过会被拒，
  测试用两次 4096 填满后阻塞。
- 一个 pipe 只有一个共享缓冲，`pipe_in == pipe_out` 时父进程不能一边写一边读
  （会读回自己刚写的字节）；T19b 用 READ_NB 先占读端、等孩子完成后才读回复。
- 退出 / kill 释放引用走 `pipe_release_task`；T15 覆盖 kill 路径，T10 每轮
  200 次 reset/write/dup/close 后比较 `free_frames`（差值 ≤ 16）。

