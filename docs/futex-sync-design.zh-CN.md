# MiniOS 用户线程同步：futex 等待队列 + mutex/cond 设计（v1 草案）

状态：**设计草案 v1，待独立评审**。日期：2027-01-01。基线：`v2-protected-c` HEAD `bf00a16`
（阶段 A–D 用户线程与 ThreadLab 已完成）。

> 只做设计；评审通过后再实现。目标不是"最小可用自旋锁"，而是一套**可阻塞、可超时、
> 终止安全**的同步原语。

---

## 1. 现状和问题

- 阶段 B 给 MiniOS 加了共享地址空间的用户线程：`SYS_THREAD=47`，`minios_thread_create / join /
  exit / self`，每线程独立用户栈、内核栈、FPU、errno；共享代码/堆/静态数据/页表。
- 阶段 C 有 `leader 退出 → vm_abandon_others 把整组标 DONE`；外部 kill(leader) 整组；kill(worker)
  单线程；worker 杀自己的 leader 被拒。任务状态 `TASK_BLOCKED` 可被多种事件唤醒，
  `sched_timer_tick` 扫描 `TASK_BLOCKED && sleep_until` 做定时唤醒（10ms tick），
  `task_mark_dead` 直接把 target 置 `TASK_DONE`（不调用 `task_free_frames`，由 task0 reaper 回收）。
- 用户态目前**只有自旋**：`while (atomic_exchange(&lock,1)) minios_yield();`。没有 kernel futex，
  没有用户库 mutex/cond。自旋在线程被抢占或持有者被延迟时会烧掉整个时间片，且无法让出 CPU 等待
  一个变量被另一个线程改变；cond 无法实现。
- 需要新增的就是：**内核按 (地址空间, 用户态 32-bit 地址) 的等待/唤醒** + 用户态
  mutex / cond。必须处理：丢失唤醒、超时、重复唤醒、伪唤醒、线程被 kill / leader 退出时
  等待记录不悬挂、同名地址在不同进程不串唤醒、用户指针非法。

## 2. 目标 / 非目标

**目标**

- G1 `SYS_FUTEX_WAIT`：若 `*uaddr != expected` 立即返回"值不符"（不睡眠）；否则把当前线程登记为
  该 `(vm, uaddr)` 的等待者并阻塞；可无限等待或按 `timeout_ms` 超时；被 `WAKE` 唤醒返回 0。
- G2 `SYS_FUTEX_WAKE`：唤醒调用者 vm 中、等待同一个 `uaddr` 的最多 `count` 个 BLOCKED 线程
  （`count==0xFFFFFFFF` 为全部），返回实际唤醒数。
- G3 等待者被 kill、leader 退出、join 清理、异常终止时，**等待登记自动失效**，不会悬挂、不会
  被后续 WAKE 误计、不会泄漏槽/内存/vm 引用。
- G4 用户库 `minios_mutex_*` / `minios_cond_*`（基于 futex，可阻塞、无自旋、支持多等待者与
  broadcast）；只用 MiniCC 支持的 C11 原子/GCC `__atomic` builtins；在 full 与 `--slim` runtime
  都导出；头文件同步。
- G5 全套旧测试 + 新 futex 测试 + CI 全绿；ABI 版本保持（只是新增 syscall 号与函数）。

**非目标（v1 明确不做）**

- ❌ priority inheritance / priority ceiling / 公平性保证（futex 唤醒按 task 槽顺序，文档声明）。
- ❌ robust mutex（持锁线程被杀后自动把 mutex 归还/标记 robust）；v1 里 pthread 式 "owner died"
  语义不做；用户不应让持锁线程被强杀（可把锁设计成可检测 owner？不做）。
- ❌ recursive/error-checking mutex；timeout 版 mutex lock；各类 mutex 属性。
- ❌ `FUTEX_WAIT_BITSET / REQUEUE / WAKE_OP / PI / PRIVATE` 等 Linux 全族；只做等价于
  `FUTEX_WAIT` 与 `FUTEX_WAKE` 的最小子集（但 WAIT 带毫秒超时）。
- ❌ 跨地址空间（进程间共享内存）futex：等待键含 `vmspace *`，只在同一 vm 内生效。
- ❌ 内核 futex 的公平队列 / 哈希桶；v1 用 per-task 字段 + 扫描（§4 说明其正确性，性能是
  O(task_cap)，task_cap 受内存/任务表大小约束，未来可换哈希而不改 ABI）。
- ❌ semaphore / rwlock / barrier / once（用户可用 mutex+cond 自己搭，或后续加）。

## 3. 内核 ABI

现有 `k_syscalls[48]`（0..47），`syscall_handler` 检查 `number < 48`。新增两个 syscall：

| 号 | 名 | EBX=a1 | ECX=a2 | EDX=a3 | 返回 |
|---:|---|---|---|---|---|
| 48 | `SYS_FUTEX_WAIT` | `uaddr` | `expected` | `timeout_ms` | 见下 |
| 49 | `SYS_FUTEX_WAKE` | `uaddr` | `count` | 忽略（0） | 唤醒数 >=0，或 -1 |

`k_syscalls` 扩为 `[50]`，`syscall_handler` 改 `< 50`。

### 3.1 WAIT 参数和返回

- `uaddr` 必须是 4 字节对齐的用户地址：`(uaddr & 3)==0`，`USER_BASE <= uaddr <= USER_END-4`，
  且 `user_ptr_ok(uaddr,4)`（所在页 present）。否则返回 `-1`，`task.last_errno` =
  `K_EINVAL`（未对齐/不在用户区）或 `K_EFAULT`（未映射）。
- `expected` 任意 32-bit；`timeout_ms == 0` = 无限等待；`>0` = 毫秒超时（向上取整到 10ms tick，
  最小 1 tick；用 64 位计算避免溢出）。
- **返回码（非负）**：
  - `0` = 被 `FUTEX_WAKE` 唤醒（或极少数伪唤醒，用户层会重查）；
  - `1` = 值不符：原子读出的 `*(u32*)uaddr != expected`，**没有阻塞**、无登记残留；
  - `2` = 超时（`timeout_ms > 0` 且到期）；
  - `-1` = 参数/指针非法，`minios_last_errno()` 给 errno。
- 为什么不用 `-1 + errno` 表示"值不符/超时"：那两种情况是**正常同步结果**，不是错误；
  返回值直接区分，用户库可在每种情况下按需重试。`errno` 仍只用于参数错误。
- WAIT 在进入睡眠前、以 IF=0 的临界区顺序执行：读 `*uaddr` → 若不等直接返回 1 → 写
  `wait_futex_addr=uaddr`、`futex_timed_out=0`、设置 `sleep_until`（若 timeout）→ `state=BLOCKED`
  → `sched_yield()`。**检查和登记在同一临界区，不存在丢失唤醒窗口。**

### 3.2 WAKE 参数和返回

- `uaddr` 只校验 4 字节对齐与 `[USER_BASE, USER_END-4]`（**不要求当前映射存在**，见 §5.4）；
  不合法 -> -1，errno `K_EINVAL`。
- `count==0` -> 立即返回 0（不做任何事）；`count==0xFFFFFFFF` -> 不限数量唤醒所有匹配者；
  其它 count 为最多唤醒数。
- 只匹配：`tasks[t].state == TASK_BLOCKED && tasks[t].vm == 调用者的 vm &&
  tasks[t].wait_futex_addr == uaddr`。按 task 槽号升序（1..task_cap-1）唤醒；每个被唤醒者：
  `sleep_until=0; wait_futex_addr=0; state=TASK_READY`（保留 `futex_timed_out=0`）。
- 返回实际唤醒的数量（0..count）。不读取、不修改 `*uaddr` 的值；用户层先用原子操作改变
  word，再调 WAKE（标准 futex 模式；值检查由 WAIT 侧完成）。
- 不需要锁；调用者在 syscall 中断门内（IF=0）执行。

## 4. 内核数据结构与状态机（不分配任何队列节点）

给 `struct task` 增加：

```c
u32 wait_futex_addr;   /* 0 = 不在 futex 等待；否则 = 用户态等待的地址（>=USER_BASE，非 0） */
u8  futex_timed_out;   /* 1 = 该次等待由 timer tick 到期结束（仅 WAIT 恢复时读，随后清 0） */
```

**为什么不需要内核队列/等待对象**：等待登记就是 task 自身的两个字段，WAKE 扫描 task 表。
- 不存在"被 kill 时要从链表摘节点"的悬挂指针问题：`task_mark_dead` 把 state 置 DONE 后，
  WAKE 的 `state == TASK_BLOCKED` 条件自动让它不再匹配；
- 槽复用前 `task_create / task_create_big_ex / thread_create_syscall` 必须把这两个字段设 0
  （与 wait_pipe/wait_kbd/… 一样逐项初始化）；`task_retire_slot` / `task_abort_slot` 也清 0；
- 等待键含 vm：两个进程可以有同一个虚拟地址（MEX 都加载在 0x400000…），但 `tasks[t].vm !=
  caller.vm` 的线程绝不匹配。
- `vmspace` 在还有 task 引用时不会被释放（`refs>0`），所以扫描时比较指针安全；WAIT 线程的
  `vm` 引用本身保证 vm 在它 DONE 前活着。
- 复杂度：WAKE O(task_cap)，task_cap 初始 16 按需翻倍；对当前「单核 + 1.44 MB 软盘 OS」
  的工作负载完全够用。**这不是以正确性换简化**：不给等待分配/回收队列节点就消除了 dangling
  node/UAF 这一类 bug；未来需要更高吞吐时可把字段改成哈希桶，而 ABI/语义不变。

### 4.1 睡眠/超时/唤醒状态转换

```
用户态线程 C 调 WAIT(uaddr, exp, timeout):
  IF=0:
    validate addr;
    if (*(u32*)uaddr != exp) -> return 1               [不睡眠；无登记]
    wait_futex_addr=uaddr; futex_timed_out=0;
    sleep_until = timeout ? ticks + ceil(timeout/10) : 0;
    state = TASK_BLOCKED;
    yield
  (重新被调度后，当前 state 已是 RUNNING)
    int r = futex_timed_out ? 2 : 0;
    futex_timed_out=0; wait_futex_addr=0; sleep_until=0;
    return r;

WAKE(uaddr,count):
  IF=0:
    validate aligned/range; count==0 -> 0
    for t in 1..task_cap-1:
      if state==BLOCKED && vm==caller.vm && wait_futex_addr==uaddr:
         wait_futex_addr=0; sleep_until=0; state=TASK_READY;
         futex_timed_out=0; n++;
         if (count!=ALL && n==count) break;
    return n;

timer tick (10ms):
  原：if state==BLOCKED && sleep_until!=0 && (int)(ticks-sleep_until)>=0:
        sleep_until=0; wait_fdc=0; wait_canvas=0; state=READY;
  新：在上述同一处，若 wait_futex_addr!=0：
        wait_futex_addr=0; futex_timed_out=1; state=READY
        （不再让 WAKE 看到它：state 已 READY；WAIT 恢复时根据 flag 返回 2）
```

- **丢失唤醒**：从读值、写入 `wait_futex_addr`、置 BLOCKED 到 `sched_yield` 都在 IF=0 的 syscall
  临界区；其它线程只有本 CPU 在调度后才能运行，所以其间不可能有 WAKE。若 WAKE 先发生，
  WAIT 读到的值已经被用户层先前的原子写改掉 → 返回 1，不睡眠。
- **唤醒/超时竞争**：两者都在 IF=0 下改 `state`；谁先把 state 从 BLOCKED 改为 READY，谁生效。
  timer 把 `wait_futex_addr` 清 0 且 `futex_timed_out=1` 后，WAKE 不再匹配；WAKE 清字段后，
  timer 只对 state==BLOCKED 的 task 做事，不会再改它。因此不存在"既算 wake 又算 timeout"。
- **伪唤醒**：任何其它路径把 state 改 READY（例如 SIGCONT 的 task_bg_pid、被 kill 之前）时，
  `futex_timed_out` 仍 0；WAIT 返回 0。用户库的 mutex/cond 都允许多次重查，不能把 0 当成
  "值一定已被改"。文档明确。
- **kill / 组退出**：`task_mark_dead` 把 state=DONE。WAIT 不会再恢复执行（其 task 槽由 reaper
  清理）；残留的 wait_futex_addr 不再被 WAKE 匹配（state!=BLOCKED），retire/create 清字段。
  对 `kill(worker)`、leader 退出、异常退出三种路径都成立。
- **非 futex 的睡眠者**：`sleep_until` 也用于 `minios_sleep_ms`、pipe/canvas 等；这些 task
  的 `wait_futex_addr==0`，timer tick 新分支不会置 `futex_timed_out`，行为不变。
- **之前等待字段残留**：`wait_futex_addr` 只在 WAIT 进入时设置、在恢复/唤醒/超时/退休清 0；
  `futex_timed_out` 只在 WAIT 入口清 0、超时置 1、恢复读后清 0。新 task 三处构造均清零。

## 5. 用户态同步库（新 `c/minicc/rt/rt_sync.c`）

公开类型（放在 `sdk/include/minios.h`、`rt/include/minios.h` 与 `builtin_inc.c` 的 `hdr_minios`）：

```c
#define MINIOS_FUTEX_WOKEN    0
#define MINIOS_FUTEX_AGAIN    1
#define MINIOS_FUTEX_TIMEDOUT 2

typedef struct minios_mutex { uint32_t state; } minios_mutex_t; /* 0=free, 1=locked */
typedef struct minios_cond  { uint32_t seq;   } minios_cond_t;
#define MINIOS_MUTEX_INITIALIZER { 0u }
#define MINIOS_COND_INITIALIZER  { 0u }
```

API（全部 `extern "C"` 可链接，C/C++ 头可用；函数实现由 runtime 导出）：

```c
int  minios_futex_wait(uint32_t *addr, uint32_t expected, uint32_t timeout_ms);
int  minios_futex_wake(uint32_t *addr, uint32_t count);
void minios_mutex_init(minios_mutex_t *m);
void minios_mutex_destroy(minios_mutex_t *m);   /* 仅当无人持有/等待时调用；无资源可释放 */
void minios_mutex_lock(minios_mutex_t *m);
int  minios_mutex_trylock(minios_mutex_t *m);   /* 1=拿到，0=已被占用 */
void minios_mutex_unlock(minios_mutex_t *m);
void minios_cond_init(minios_cond_t *c);
void minios_cond_destroy(minios_cond_t *c);
void minios_cond_wait(minios_cond_t *c, minios_mutex_t *m);
void minios_cond_signal(minios_cond_t *c);
void minios_cond_broadcast(minios_cond_t *c);
```

实现（GCC/Clang `__atomic_*` builtins，不依赖 C11 `_Atomic` 类型出现在公共头里，避免 C++ 头问题）：

- **mutex**（0/1 两态，exchange 抢锁 + futex 睡眠）：
  ```
  lock:   for (;;) { if (__atomic_exchange_n(&m->state,1,ACQUIRE)==0) return;
                     (void)minios_futex_wait(&m->state,1u,0u); }
  unlock: __atomic_store_n(&m->state,0u,RELEASE); (void)minios_futex_wake(&m->state,1u);
  trylock:return __atomic_exchange_n(&m->state,1u,ACQUIRE)==0;  /* 1=成功，0=忙 */
  ```
  - 正确性：锁只能从 0 通过 exchange 变为 1，同一时刻唯一持有者；unlock 先把 state
    释放为 0 再 WAKE 一个。竞争者若 CAS 失败读到 1，`futex_wait(state,1)` 的 expected
    检查保证不会在"已变回 0"时睡觉。若 wake 后又被新来者抢到（1），醒来者重查并回到
    WAIT；新持有者最终 unlock 又 WAKE 1。可能有饥饿（无公平保证），但无丢失唤醒、无死锁
    的互斥正确性；文档写明。
  - `destroy` 不检查/不重置（UB 于仍在使用时 destroy，POSIX 类同）；提供空实现使 API 完整。
  - 非递归、无 owner 校验；`trylock` 返回 1/0 不用 errno。
- **condvar（sequence/futex 经典方案）**：
  ```
  wait(c,m):
      seq = __atomic_load_n(&c->seq, ACQUIRE);
      minios_mutex_unlock(m);
      (void)minios_futex_wait(&c->seq, seq, 0u);
      minios_mutex_lock(m);
  signal(c):
      __atomic_add_fetch(&c->seq, 1u, RELEASE);
      (void)minios_futex_wake(&c->seq, 1u);
  broadcast(c):
      __atomic_add_fetch(&c->seq, 1u, RELEASE);
      (void)minios_futex_wake(&c->seq, 0xFFFFFFFFu);
  ```
  - 每个等待者记录进入时的 seq；signal/broadcast 先把 seq 加一再唤醒。若 signal 发生在
    等待者 `minios_mutex_unlock` 之后、真正 futex_wait 之前，waiter 的 expected 已过期 →
    内核在 IF=0 下比较 `*seq != expected` 立即返回 1，不睡眠（不会丢唤醒）；若 signal 先改
    seq 并 wake 时 waiter 已睡眠，WAKE 命中地址。两者之间存在时间顺序必然性。
  - 允许 spurious wake：cond_wait 返回后调用者必须用 `while (!condition)` 重新检查
    （POSIX 语义）。broadcast 依赖 `count=ALL` 唤醒该地址的全部等待者，不依赖 seq 值。
  - 使用约定：调用 cond_wait 时**必须已持有 m**；signal/broadcast 通常持锁（非必须但推荐）；
    wait 返回时重新持有 m。

## 6. 其他实现细节

- 新系统调用包装在 `c/minicc/rt/rt_syscall.h`：
  `sys_futex_wait` → minios_syscall3(48,...)，`sys_futex_wake` → minios_syscall2(49,...)。
- `c/minicc/build_minicc.py` 的 `RT_SRCS`、`RT_SLIM_SRCS` 加入 `rt_sync.c`；full 与 slim 的
  公共符号表加入：`minios_futex_wait, minios_futex_wake, minios_mutex_init,
  minios_mutex_destroy, minios_mutex_lock, minios_mutex_trylock, minios_mutex_unlock,
  minios_cond_init, minios_cond_destroy, minios_cond_wait, minios_cond_signal,
  minios_cond_broadcast`。`--rt-only --host --cc` 重新生成 `rt_embed`、CC.BIN；镜像仓同步。
- 不新增线程取消/信号 kill 的复杂路径：kill 只是把 state=DONE（已有）；futex API 在 WAIT
  恢复后检查标志并返回。`minios_kill` 对 futex 等待者的行为由阶段 C 的 `task_mark_dead` 决定。
- `task_retire_slot/task_abort_slot` 清 `wait_futex_addr/futex_timed_out`；所有 task 构造
  （task_create、task_create_big_ex、thread_create_syscall）清这两个字段（逐项列出）。
- `minios.h` 中声明上述 futex/mutex/cond API 与结果码、结构体；`rt_syscall.h` 加 syscall 号。
- 可选（非 v1 必须）：`modminios.c` 增加 Python 绑定，方便 Python 线程不适用（MPY 无线程）；
  不做。

## 7. 内核修改位置清单（实现时逐项核对）

`c/kernel.c`：

- `struct task` 增加 `u32 wait_futex_addr; u8 futex_timed_out;`（放 `wait_mutex` 附近；不改变
  已有字段偏移约定？struct 是内部私有，无 ABI）。
- `sched_timer_tick` 的 sleep 到期循环加 futex 分支（见 §4.1）。
- 三个 task 初始化点清字段：`task_create`（`tasks[slot].wait_pipe=0; ...` 附近）、
  `task_create_big_ex`、`thread_create_syscall`（`nt->wait_pipe=0` 附近）。
- `task_retire_slot`、`task_abort_slot` 清字段（避免 FREE 槽残留）。
- 新增 `futex_wait_impl / futex_wake_impl / sys_futex_wait_call / sys_futex_wake_call`
  （放在 `sys_thread_call` 附近，能用 `user_ptr_ok`、`irq_save_flags`、`sched_yield`）。
- `k_syscalls[48]` → `[50]`，下标 48/49 加两项；`syscall_handler` 的 `<48u` → `<50u`。
- 不改扩展页表/调度策略/现有 socket 等待路径。

`c/kernel.c` 现有 `sched_yield` 流程：系统调用后恢复时 state 为 RUNNING；新 wait 不采用
额外 blocking helper，因为超时由 timer tick 的 sleep_until 分支管理；`sched_yield` 会按
现有逻辑选 READY 任务。

## 8. 测试计划（新 `c/tests/sdk_fixtures/futex_test.c` + `c/tests/futex_test.py`）

驱动照 `thread_test.py`：SDK 编 `FUTEX.MEX`，注入私有软盘，QEMU GuestSession，`futex`
命令跑 fixture，逐行 `[futex] <name> PASS|FAIL`，最后 `[futex] ALL PASS`；CI 加步骤。

内核/原始 futex：

- F1 WAIT 值不符：`*word=5`，wait(addr,4,100) 立刻返回 1、不睡（耗时很短）。
- F2 WAKE 基本：主线程设 word=1；子线程 wait(addr,1,0) 阻塞；主线程 sleep 20ms 后设 word=2
  + wake(addr,1) 返回 1；子线程被唤醒返回 0 并看到 word==2。
- F3 超时：wait(word,word,60) 返回 2（耗时约 >=50ms 且 <1000ms）；无 wake 时到点返回。
- F4 多等待者：4 个线程均 wait(addr,7,0)；主线程等它们睡下；wake(count=2) 返回 2，
  只醒来 2 个（用各自 atomic done 计数确认）；再 wake(ALL) 返回 2，全部醒来；再 wake 返回 0。
- F5 跨地址空间隔离：父进程在子进程（复用同一 MEX 的 child 模式）等待同一静态地址（虚拟地址
  相同、VM 不同）时调 wake：父自身的 wake 不唤醒子进程（返回 0），子进程最后靠 60ms 超时
  返回 → 子进程退出码 2；父进程 wait 拿到 2。反向：子进程的 wake 不影响父（可选）。
- F6 非法参数：未对齐、地址越界 -> -1；WAIT 未映射地址 -> -1 EFAULT；
  WAKE 未映射/对齐/范围-> -1；WAKE count=0 -> 0（不唤醒）。
- F7 唤醒/超时竞态压力：循环 200 次创建 waiter（timeout 20ms），主线程随机延迟 0/10/20ms
  后 wake；断言：waiter 返回值是 0 或 2，若 0 则主线程 wake 计数=1，若 2 则 wake 计数=0（不能
  两边都算）；无泄漏。
- F8 kill 等待者：worker futex_wait(0 timeout) 睡眠；主线程 sleep 20ms，minios_kill(worker)
  返回 1；join 得 0xFFFF；之后 wake(addr,ALL) 返回 0（DONE 的等待者不应被计）；重复 50 次
  并检查 free_frames 无泄漏。
- F9 leader 退出带 futex 等待者：child 模式创建 2 个 futex 等待者后返回；父进程 wait 很快
  返回 0；sleep 后 free_frames 恢复；随后自己 wake 该地址返回 0。
- F10 行复用：kill 阻塞的 waiter → 再创建新线程（复用槽）并立即 wait 同地址；旧 WAKE
  不会误唤醒新等待者（需设计可观测的 expected / timeout 判别）。
- F11 残留：从 futex 等待醒来的线程随后正常 minios_sleep_ms / join / wait，行为不变
  （确认新字段不干扰 sleep_until 通用循环）。

用户库：

- F12 mutex 互斥：4 线程 × 20000 次 `minios_mutex_lock`；`g_plain++` 非原子；unlock；
  最终 = 80000；无丢失。另有 trylock：锁住后另一线程 trylock 返回 0；解锁后 1。
- F13 mutex 争用/唤醒：1 个线程持锁期间别的线程确实 TASK_BLOCKED（通过唤醒计数/进度时间
  验证非自旋）；unlock 后成对交接；反复 1000 轮。
- F14 cond 基本：主线程持锁；2 个 worker 在 `while(!flag) minios_cond_wait` 睡眠；
  主线程设置 flag、signal（唤醒 1）→ 一个醒来；再 broadcast（唤醒剩下）→ 全醒；
  验证生产者/消费者计数。
- F15 cond 丢失唤醒竞态：循环 300 次：worker 持锁设置 "ready to wait" 后 cond_wait；
  主线程在观察到 ready 后立即设置 flag、signal；最终 worker 必须醒来（加入 timeout 监控）。
  以及 signal 发生在 waiter unlock 之后、futex_wait 之前的窄窗口（用 sleep/yield 尽量触发；
  正确性靠内核 expected 检查）。
- F16 cond 使用 `while` 谓词：多个等待者，signal 每次只应使一个离开等待循环，broadcast 全醒；
  统计每个 waiter 的唤醒返回次数与最终条件。
- F17 mutex+cond 有界队列（生产者/消费者，容量 1/4，合计 10000 次入队出队）：无死锁，总数
  恰好 10000。
- F18 与线程生命周期组合：持 mutex 的线程正常退出先 unlock；等待 futex 的线程被 leader 退出
  一并清理；不残留。
- F19 `minios_futex_*` 返回值常量正确（0/1/2），`minios_mutex_trylock` 返回值正确。
- F20 全旧测试回归：smoke、SDK、shell、k9、pipe、thread、ThreadLab `--selftest`。

**阶段 A→D**：写设计 → 独立评审 → 修订 → 实现内核字段+syscall → 实现 rt_sync 与头文件/
builtin/build 符号 → fixture+driver+CI → 全量测试；每步 commit 并推送（共享地址空间线程）。

## 9. 风险与开放问题

1. **公平性**：0/1 mutex 下大量竞争时某个 waiter 可能饥饿（不断有人偷锁）。是否需要在 v1 就
   实现"唤醒后优先给等待者"的 3-state/handoff 或等待队列 FIFO？实现复杂度与风险高；
   Linux futex mutex 通常也不保证公平。**建议 v1 接受无公平保证（写入文档），正确性优先**。
   如果评审要求公平，则要引入 waiting 队列 + 交接协议。
2. **robust mutex**：持锁线程被 kill 会导致其它线程永远等 mutex；是否 v1 就做 owner tracking /
   robust list？这需要额外 syscall/复杂用户库；建议 v1 明确不支持，使用约定；kill 一个持有
   mutex 的 worker 仍是明确定义的强杀边界但可能造成用户态死锁。
3. **等待者被 kill 的清理方式**：本设计不做显式等待队列节点，而用 task 字段 + state 检查。
   评审确认：state DONE 后 wake 跳过；新 task 初始化清零；是否还需要在 `task_exit/task_finish_dead`
   里清 `wait_futex_addr`（我们计划在 ret/abort 清，构造时清；两者都加更保险）。
4. **timeout 与 wake 竞争**：文档定义谁先改 state 谁生效；WAIT 返回值与 WAKE 计数互斥。
   是否有必要返回值精确反映同一时刻（POSIX 无硬性要求）；测试按该语义写。
5. **WAKE 对未映射地址**：设计为不检查 present、只验证对齐/范围（这样即使 futex 页被 brk
   缩掉也能唤醒旧等待者）。如果评审认为需要 EFAULT，需说明如何避免 unmap 后无法唤醒。
   v1 选择宽松 wake（合法地址范围内对齐地址即允许，没等待者则返回 0）。
6. **syscall 号**：48/49 两个号 vs 一个 SYS_FUTEX+op 复用。选两个号避免 op 编码 ENOSYS 歧义。
7. **用户库实现放 `rt_sync.c` 并 dual-export full/slim**：注意 slim 大小与 CC.BIN 限额；
   当前 CC.BIN 在限内（上一轮处理过），加入本文件后需要重测 `CC.BIN <= 524,288`。若吃紧，
   优化新文件自身而不是去砍同步语义。
8. **cond seq 溢出**：uint32 wrap 后仍可工作（expected 比较相等时可能撞回同值——极端需 2^32 次
   signal 期间 waiter 未醒；可接受；若要严格可改用 u64 seq 或 32-bit 加超时）。v1 用 u32 与
   Linux futex 词宽一致；记录。
9. **头文件同步**：`minios.h` 的新类型/函数加两处 + `hdr_minios`；`rt_syscall.h` 的 syscall 号；
   `build_minicc.py` 两份符号表；镜像仓同步验证（`--rt-only --test-frontend --host --cc`）。
10. **futex 与 `minios_wait`/`waiting_pid` 混淆**：wait 系统调用用于子进程；futex 等待不影响
    waiting_pid；线程 join 也不受影响。
