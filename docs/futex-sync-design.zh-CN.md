# MiniOS 用户线程同步：futex 等待队列 + mutex/cond 设计（v2，已吸收独立评审）

状态：**设计 v2（已实现；本地全部门禁与 GitHub Actions CI 全绿）**。日期：2027-01-01。代码基线 `bf00a16`（`v2-protected-c`，
阶段 A–D 用户线程 + ThreadLab 已完成）；本文件 v1 为 `0c638f6`，v2 在 v1 评审之后修订。

> v1 的核心（IF=0 下值检查→登记→BLOCKED、futex_wait 超时/cause、state 判定 wake/timeout
> 互斥、mutex/cond 算法）经独立评审确认正确；v2 修复 1 个 blocker（64 位除法）和若干
> should-fix（sleep_until 回绕、STOP/CONT、SIGINT、syscall 编号表冲突、测试判定与覆盖）。
> 评审处置见 §10。

---

## 1. 现状和问题

- 阶段 B：共享地址空间用户线程（`SYS_THREAD=47`；`minios_thread_create/join/exit/self`），
  每线程独立用户栈、内核栈、FPU、errno；共享代码/堆/静态数据/页表。
- 阶段 C：leader 退出回收整组、外部 kill 整组、kill(worker) 单杀、worker 杀自己 leader 被拒；
  `task_mark_dead` 仅置 DONE，task0 reaper 异步清理。
- 现有调度器：`TASK_BLOCKED` 可被多种事件唤醒；`sched_timer_tick` 扫描
  `TASK_BLOCKED && sleep_until != 0 && (int)(ticks - sleep_until) >= 0` 做定时唤醒（10ms tick）。
- 用户态目前只能用原子自旋 + `minios_yield()`。没有可阻塞的 mutex/cond：自旋持有者被抢占时
  烧掉整个时间片，cond 无法实现。需要给用户线程一套能睡眠、能超时、能被终止的同步原语。

## 2. 目标 / 非目标

**目标**

- G1 `SYS_FUTEX_WAIT`：`*uaddr != expected` 立即返回"值不符"（不睡）；否则登记并阻塞；支持
  无限等待/毫秒超时；被 WAKE/信号打断/超时的返回值可明确区分。
- G2 `SYS_FUTEX_WAKE`：唤醒调用者 vm 内等待同一 `uaddr` 的最多 `count` 个 BLOCKED 线程
  （`0xFFFFFFFF` 为全部），返回实际唤醒数。
- G3 等待者被 kill、leader 退出、异常终止、STOP/CONT、SIGINT 等所有路径都不会悬挂/丢失状态；
  没有 dangling 等待节点、泄漏槽或泄漏 vm 引用。
- G4 用户库 `minios_mutex_*` / `minios_cond_*`（基于 futex，可阻塞、多等待者、signal/broadcast，
  且可被 SIGINT 打断并报告）。full 与 slim runtime 都导出；头文件三处同步。
- G5 所有旧回归 + 新 F1–F25 测试（含 F17b/F17c）+ CI 全绿；CC.BIN 在 512 KiB 限额内。

**非目标（v1 明确不做）**

- ❌ 公平性/优先级继承/priority ceiling（futex wake 按 task 槽序；文档声明可能饥饿）。
- ❌ robust mutex（持锁线程被 kill 后的 owner-death 回收）；`minios_mutex_*` 分属用户态约定。
- ❌ recursive / error-checking mutex、带超时的 mutex lock、各类 mutex 属性。
- ❌ Linux `FUTEX_WAKE_OP/REQUEUE/BITSET/PI/PRIVATE` 全族；只做 WAIT/WAKE。
- ❌ 跨地址空间共享内存 futex：等待键含 vm，只在同一 vm 内生效。
- ❌ 哈希等待桶（v1 用 per-task 字段 + 扫描 task 表；正确性理由见 §4；未来可改哈希，ABI 不变）。
- ❌ semaphore/rwlock/barrier/once；可用 mutex+cond 自建或以后再说。

## 3. 内核 ABI

当前实际表 `k_syscalls[48]`（0..47），`syscall_handler` 检查 `number < 48u`。新增两个号：

| 号 | 名 | EBX=a1 | ECX=a2 | EDX=a3 | 返回 |
|---:|---|---|---|---|---|
| 48 | `SYS_FUTEX_WAIT` | `uaddr` | `expected` | `timeout_ms` | 见 §3.1 |
| 49 | `SYS_FUTEX_WAKE` | `uaddr` | `count` | 忽略（0） | 唤醒数 ≥0，或 -1 |

`k_syscalls` 扩为 `[50]`，`syscall_handler` 改 `<50u`。

### 3.0 syscall 编号登记协调（评审 #5）

旧 `docs/ui-runtime-v2.1-mvp.zh-CN.md` §2.1 把 47–51 预留给 `SYS_WIN_DRAW/WIN_EVENT/WIN_WAIT/
SYS_SYNC/SYS_FLOCK`，但**从未实现**；实际窗口 API 全部走 `SYS_WIN_CTL=46` 的内部 op，且
47 已经实际分配给了 `SYS_THREAD`。本次一次性更新该文档的编号表注释：旧 47–51 的预留作废，
当前实际为 **47 SYS_THREAD / 48 SYS_FUTEX_WAIT / 49 SYS_FUTEX_WAKE**，后续新 syscall 从 50
起另立 registry。旧 `docs/ui-runtime-v2-design.zh-CN.md` 里的 48–52 是更早的未落地草图，同样
以实际 `k_syscalls` 为准（并在该文档加一行"编号以实际表为准"）。不会用 50/51 给 futex，
避免和任何尚有生命力的旧规划重叠。

### 3.1 WAIT 参数和返回

- `uaddr` 必须 4 字节对齐，`USER_BASE <= uaddr <= USER_END - 4u`，且 `user_ptr_ok(uaddr,4)`
  （所在页 present）。否则返回 `-1`，`task.last_errno` = `K_EINVAL`（对齐/范围）或
  `K_EFAULT`（未映射）。`current_task<=0` 或 `tasks[current].vm==0` 也 `-1 EINVAL`（防御）。
- `expected` 任意 32-bit。`timeout_ms==0` = 无限等待；`>0` = 毫秒；**换算用 32 位**：
  `q = timeout_ms / 10u + (timeout_ms % 10u != 0u)`（不能用 64-bit 除法：内核是 freestanding，
  没有 libgcc/compiler-rt，`u64 / 64` 会生成无法解析的 `__udivdi3`；用 32 位除/模或移位）。
- 为避开 `sleep_until==0` 的"无截止时间"哨兵：`deadline = ticks + q; if (deadline == 0u)
  deadline = 1u;`。只有 `ticks+q` 恰好为 0 (mod 2^32) 的一个 tick 会晚 1 tick 触发，不会永远
  睡眠。`q>=1`（`timeout_ms=1..9` 取 1 tick）。`ticks` 回绕按现有有符号差比较。
- **返回码（非负）**：
  - `0` `MINIOS_FUTEX_WOKEN` = 被 `FUTEX_WAKE` 唤醒（以及极少伪唤醒，如非 SIGINT 的其它
    READY 源；用户库会重查）；
  - `1` `MINIOS_FUTEX_AGAIN` = 值不符，未阻塞、无登记残留；
  - `2` `MINIOS_FUTEX_TIMEDOUT` = `timeout_ms>0` 到期；
  - `3` `MINIOS_FUTEX_INTR` = 等待中被 SIGINT 打断（见 §4.2）；
  - `-1` = 参数/指针非法，`minios_last_errno()` 给 errno（`syscall_handler` 每次进入先清
    last_errno，所以成功调用后读 `minios_last_errno()` 为 0；`errno` 是 MiniCC 运行库的全局
    变量，不参与此 ABI）。
- WAIT 的进入临界区（syscall 中断门 IF=0）：读 `*(volatile u32*)uaddr` **一次** → 不等立即
  返 1 → 写 `wait_futex_addr=uaddr`、`futex_wake_reason=0`、设置 `sleep_until`（若 timeout）→
  `state=TASK_BLOCKED` → `sched_yield()`。读值、登记、BLOCKED 在同一 IF=0 临界区，无丢失唤醒窗口。
- **恢复后不得缓存 struct task 指针**：`sched_yield` 返回后，别的线程可能已触发
  `task_tables_grow` 重分配/释放旧 `tasks` 数组。必须用 `tasks[current_task]` 重新索引，再
  读 `futex_wake_reason` 并清字段。

### 3.2 WAKE 参数和返回

- `uaddr` 只校验 4 字节对齐与 `USER_BASE <= uaddr <= USER_END - 4u`，**不要求 present、不
  解引用**（这样即使等待者被 futex 页被 brk 缩掉，别人仍可凭地址唤醒它；没有等待者则返回 0）。
  对齐/范围非法 → -1，errno `K_EINVAL`。
- `count==0` → 返回 0（不做任何事）；`count==0xFFFFFFFF` → 不限数量唤醒全部匹配者；
  其它 `count` 为最多唤醒数。`count` 超出实际等待者时返回实际数。
- 匹配：`tasks[t].state == TASK_BLOCKED && tasks[t].vm == 调用者.vm &&
  tasks[t].wait_futex_addr == uaddr`；按 task 槽号升序（1..task_cap-1）。每个唤醒者：
  `wait_futex_addr=0; sleep_until=0; futex_wake_reason=0; state=TASK_READY`。
- 返回实际唤醒数。不读、不写 `*uaddr`；用户层先改 word 再 WAKE。

## 4. 内核数据结构与状态机（无队列节点，无分配）

`struct task` 增加：

```c
u32 wait_futex_addr;   /* 0 = 不在 futex 等待；非 0 ⇒ state==TASK_BLOCKED 且正等待此地址 */
u8  futex_wake_reason; /* 0 none/woken, 1 timeout, 2 SIGINT interrupt */
```

### 4.1 为什么 per-task 字段 + 扫描（正确性理由，不是偷懒）

- 等待登记就是 task 自身字段；WAKE 只扫 task 表（`state==BLOCKED && vm==caller.vm &&
  wait_futex_addr==uaddr`）。不存在链表节点要摘除，**不会 dangling**。
- `task_mark_dead`（kill worker / leader 退出 / 异常）把 state 置 DONE 后，WAKE/定时器/信号
  路径的 `state==TASK_BLOCKED` 条件自动将其排除；它不会再被调度，WAIT 也不会返回。
  我们还在 `task_mark_dead` 清 `wait_futex_addr=0; futex_wake_reason=0`，双保险。
- vm：`vmspace.refs` 计入仍指向它的任务槽，vm 在 task 活着时不会释放；WAKE 先检查 state
  再比较 vm 指针，无 UAF。扫描时只读 `vm`。
- 新 task 的三个构造点（`task_create`、`task_create_big_ex`、`thread_create_syscall`）必须
  清 `wait_futex_addr=0; futex_wake_reason=0`；`task_retire_slot` / `task_abort_slot` /
  `task_mark_dead` 也清（槽复用无残留）。`task_tables_grow` 拷贝 struct 自动带走字段；
  `wait_futex_addr==0` 哨兵安全：合法 uaddr ≥ USER_BASE = 0x400000。
- 复杂度：WAKE O(task_cap)；task_cap 初值 16 按需翻倍，受可用内存限制。未来换哈希桶不
  改 ABI。这是用 O(n) 换掉一整类链表 UAF，正确性优先。

### 4.2 状态转换与所有"把等待者变 READY"的路径

```
WAIT enter:  读值不符→1；否则 wait_futex_addr=uaddr, reason=0,
             sleep_until=timeout ? deadline : 0, state=BLOCKED, yield
WAIT resume: r = tasks[current_task].futex_wake_reason;
             tasks[current_task].futex_wake_reason=0;
             tasks[current_task].wait_futex_addr=0;
             tasks[current_task].sleep_until=0;
             return r==1 ? 2 : r==2 ? 3 : 0;

WAKE(uaddr,count):  state==BLOCKED && vm同 && addr同 的前 count 个:
             wait_futex_addr=0; sleep_until=0; reason=0; state=READY; n++；返 n

timer tick:  原 sleep 到期分支内（state==BLOCKED && sleep_until!=0 && 到期）:
             sleep_until=0; wait_fdc=0; wait_canvas=0;
             if (wait_futex_addr != 0) { wait_futex_addr=0; reason=1; }
             state=READY;

task_signal_pid(SIGINT) 原有清 wait_kbd/fdc/canvas/mutex/waiting_pid/pipe、sleep_until=0 的
    分支中追加：
             if (wait_futex_addr != 0) { wait_futex_addr=0; reason=2; }
             if (state != STOPPED) state=READY;      // STOPPED 时保持 STOPPED
             （SIGINT 先清字段、再在 CONT 后恢复；见下）

task_bg_pid / SIGCONT，prev==TASK_BLOCKED 的 if 链最前加 futex 分支：
     if (wait_futex_addr != 0) {
         if (sleep_until != 0 && (int)(ticks - sleep_until) >= 0) {
             sleep_until=0; wait_futex_addr=0; reason=1; state=READY;   // 已到期→超时
         } else {
             state=TASK_BLOCKED;                                       // 未到期/无限→继续睡
         }
     } else if (waiting_pid != WAIT_NONE) ... 原有链
     // 若 SIGINT 已在 STOPPED 时清了 wait_futex_addr 且 reason=2：不匹配任何等待分支，
     // 最终 else state=READY（或停在原函数末尾）→ WAIT 恢复读到 reason=2 返回 3。
```

**关键不变量**（实现后逐项审计）：`wait_futex_addr != 0` ⇒ 该任务处于 `TASK_BLOCKED`，或处于
`TASK_STOPPED` 且 `stop_prev_state == TASK_BLOCKED`（STOP 时 task_stop_pid 只改 state，保留等待
字段以便 CONT 恢复）。任何转到 READY/DONE 的路径都必须先清 addr。在同一 IF=0 临界区里先写
addr 再写 state，外部看不到中间态。所有把这类任务从 BLOCKED 变为其它可调度状态的地方，
必须清 wait_futex_addr 并设置 reason（0=wake，1=timeout，2=signal）：
- FUTEX_WAKE（reason=0）；
- timer tick 到期（reason=1）；
- `task_signal_pid` SIGINT（reason=2；STOPPED 时 state 保持 STOPPED，但 addr 已清）；
- `task_bg_pid` SIGCONT 的 futex 分支（到期 reason=1 / 继续 BLOCKED）；
- kill/exit 类 DONE（task_mark_dead 已清）；
- `task_retire_slot`/`task_abort_slot`/三个构造点清字段。
其它既有唤醒路径（pipe/kbd/fdc/canvas/kmutex/wait parent/join）都只在各自等待标志非 0 时动作，
futex 等待者这些标志为 0；SIGINT 是唯一额外会误碰的路径，所以我们在 task_signal_pid 明确
处理它，并清理。评审确认除 SIGINT/SIGCONT 外没有别的通用 READY 路径能命中 futex 等待者。

### 4.3 竞争与语义

- **丢失唤醒**：WAIT 的比较、登记、state=BLOCKED 到 `sched_yield` 都在 IF=0 的 syscall 入口
  临界区，单核只能在调度后运行其它线程；WAKE 不可能插在中间。若 WAKE 先发生（用户先改了
  word 再 wake），WAIT 读到的值已经是新值 → 返回 1，不睡眠。
- **唤醒/超时/信号互斥**：三者都在 IF=0 下检查并改 state；谁先把 state 从 BLOCKED 改成
  READY（或 DONE）谁生效，其它两者再检查 state 就不匹配。被唤醒/超时/打断后、尚未被调度
  运行前，state 已是 READY，所以此时 WAKE 不计它、timer 不再改它。WAIT 用 reason 精确
  返回 0/2/3，无双重返回。
- **超时后的唤醒计数**：超时已经把 state 置 READY → 随后的 WAKE 返回计数不含它；不会出现
  "WAKE 返回 1 而 WAIT 也返回 2"（同一时刻只有一个成功改 state）。
- **SIGINT 打断**：user-space `minios_mutex_lock` / `minios_cond_wait` 的定义可返回 -1（被打断，
  **没有拿到互斥**；cond_wait 例外，返回前一定已重新拿到 mutex）。调用者应 poll
  `minios_poll_ctrl_c()` 决定是否退出。这是与现有可阻塞 syscall 一致的协作式 Ctrl+C：
  `task_signal_console` 只给 leader 发 SIGINT（阶段 C 决定），所以只有 leader 的锁等待可被
  控制台 Ctrl+C 打断；worker 需由程序自身通过 kill/退出或 leader 结束来处理。
- **STOP/CONT**：STOP 冻结调度（`task_stop_pid` 保存 prev_state=BLOCKED，置 STOPPED）。
  timer tick 只处理 BLOCKED，所以 STOPPED 期间到期不会立刻处理；SIGCONT 时由
  `task_bg_pid` 的 futex 分支以 `ticks` 当前值比较 `sleep_until`：已过期→reason=1 超时并 READY；
  未过期→回 BLOCKED（sleep_until 保留原绝对截止时间）。因此超时按**绝对 wall ticks**计时
  （STOP 期间不暂停时钟；CONT 后才处理），且不会把已过期误报成正常唤醒。STOP 期间 WAKE
  不匹配 STOPPED（与其它等待类型一致，唤醒信号不会保留；CONT 后仍需新 WAKE/超时）。
- **SIGINT 与 STOPPED**：`task_signal_pid(SIGINT)` 清 wait_futex_addr、置 reason=2，但保持
  STOPPED；SIGCONT 后 `task_bg_pid` 因 addr 已 0 不会进入 futex 分支，走普通恢复 state=READY；
  WAIT 返回 3。这样不违背"停止期间不被 SIGINT 悄悄恢复"的既有规则。
- **伪唤醒**：如果有别的路径 set READY 而 reason=0，WAIT 返回 0（视作 woken/spurious）；
  mutex/cond 实现必须容忍，不能把 0 当作值已变。公开头文件写明。
- **kill / leader 退出**：`task_mark_dead` state=DONE 并清字段；WAIT 永不恢复（系统调用帧随
  task 销毁）；reaper 回收。WAKE 扫描跳过 DONE；`retire` 已清字段，槽复用安全。

## 5. 用户态同步库（新 `c/minicc/rt/rt_sync.c`）

公开类型（`sdk/include/minios.h`、`rt/include/minios.h` 与 `builtin_inc.c` 的 `hdr_minios`）：

```c
/* futex wait 返回值 */
#define MINIOS_FUTEX_WOKEN    0u
#define MINIOS_FUTEX_AGAIN    1u   /* 值不符，没睡 */
#define MINIOS_FUTEX_TIMEDOUT 2u
#define MINIOS_FUTEX_INTR     3u   /* SIGINT 打断 */

typedef struct minios_mutex { uint32_t state; } minios_mutex_t; /* 0=free, 1=locked */
typedef struct minios_cond  { uint32_t seq;   } minios_cond_t;
#define MINIOS_MUTEX_INITIALIZER { 0u }
#define MINIOS_COND_INITIALIZER  { 0u }
```

API（全部 `extern "C"`；结构体只用普通 `uint32_t`，对 C++ 安全；实现使用 GCC/Clang
`__atomic_*` builtins，不要求用户写 `_Atomic`）：

```c
int  minios_futex_wait(uint32_t *addr, uint32_t expected, uint32_t timeout_ms);
int  minios_futex_wake(uint32_t *addr, uint32_t count);
void minios_mutex_init(minios_mutex_t *m);
void minios_mutex_destroy(minios_mutex_t *m);   /* 无资源；必须在无人使用/没人持有时调用 */
int  minios_mutex_lock(minios_mutex_t *m);      /* 0=已持有；-1=SIGINT 打断，没持有 */
int  minios_mutex_trylock(minios_mutex_t *m);   /* 1=拿到；0=被占用（不睡眠） */
void minios_mutex_unlock(minios_mutex_t *m);
void minios_cond_init(minios_cond_t *c);
void minios_cond_destroy(minios_cond_t *c);
int  minios_cond_wait(minios_cond_t *c, minios_mutex_t *m);
                                               /* 0=唤醒/偶发；-1=SIGINT；返回时都重新持有 m */
void minios_cond_signal(minios_cond_t *c);
void minios_cond_broadcast(minios_cond_t *c);
```

公开头文件注释必须写明：非递归、不记录 owner、非持有者 unlock 为未定义行为；持锁线程被
kill/异常退出不会自动释放锁（其余等待者会永久阻塞）；可能饥饿；cond 可能伪唤醒，调用者必须
在 while 谓词循环中调用 `minios_cond_wait`；`minios_cond_wait` 返回 -1 时 mutex 已重新持有；
`seq` 是 32-bit，可能 ABA（约 2^32 次 signal 才会发生，v1 接受并记录）；只支持同进程地址
空间内使用；中断打断只把等待原因报告给调用者，不清除其它待处理信号（用
`minios_poll_ctrl_c()` 等自行处理）；`minios_mutex_lock`/cond_wait 被打断后**没有**持锁
（cond 除外）。

实现：

- **mutex（0/1 两态，exchange 抢锁 + futex 睡眠）**
  ```
  lock(m):
    for (;;) {
      if (__atomic_exchange_n(&m->state, 1u, __ATOMIC_ACQUIRE) == 0) return 0;
      int r = minios_futex_wait(&m->state, 1u, 0u);
      if (r == MINIOS_FUTEX_INTR) return -1;
      if (r < 0) return -1;          /* 参数错误等防御 */
      /* r == WOKEN / AGAIN / (无人用 TIMEOUT) → 重查 */
    }
  unlock(m):
    __atomic_store_n(&m->state, 0u, __ATOMIC_RELEASE);
    (void)minios_futex_wake(&m->state, 1u);
  trylock(m):
    return __atomic_exchange_n(&m->state, 1u, __ATOMIC_ACQUIRE) == 0;  /* 1 or 0 */
  init: store 0; destroy: (void)m;
  ```
  正确性：只有 exchange 从 0 取得的线程拿到锁，state 0→1 是唯一持锁方式；unlock 先 store 0
  再 wake one。若竞争者在 store 0 之前读 1 而睡，其 FUTEX_WAIT 的 expected=1 检查会阻塞到
  下一次 unlock 的 WAKE；若在 store 0 之后进入 WAIT，值已为 0（或又被新持有者改回 1 且其
  将来会 unlock）→ 不丢失。SIGINT 打断时返回 -1 且没有偷到锁（它只在 exchange 失败后的
  wait 被打断）；若正好在 untimed wait 返回值 0/1/伪唤醒，则循环重查。可能饥饿（无公平保证）。
- **condvar（sequence counter + futex）**
  ```
  wait(c,m):
      seq = __atomic_load_n(&c->seq, __ATOMIC_ACQUIRE);
      minios_mutex_unlock(m);
      int r = minios_futex_wait(&c->seq, seq, 0u);
      while (minios_mutex_lock(m) != 0) { }   /* 中断也要先拿回锁 */
      return (r == MINIOS_FUTEX_INTR || r < 0) ? -1 : 0;
  signal(c):
      __atomic_add_fetch(&c->seq, 1u, __ATOMIC_RELEASE);
      (void)minios_futex_wake(&c->seq, 1u);
  broadcast(c):
      __atomic_add_fetch(&c->seq, 1u, __ATOMIC_RELEASE);
      (void)minios_futex_wake(&c->seq, 0xFFFFFFFFu);
  ```
  正确性：signal 先改 seq 再 wake。若发生在 waiter 解锁之后、futex_wait 之前，waiter 的
  expected(旧 seq) /= 当前 seq → 内核立即返回 AGAIN(1)，不睡眠；若已睡，wake 命中地址。
  因此不会丢 signal。一次 signal 被内核唤醒任意一个等待该地址的线程（它们都记录了旧 seq）；
  被唤醒者返回 0，需重查谓词（其它等待者可能抢到锁）。broadcast 用 count=ALL 唤醒该地址
  全部等待者。signal 不要求持锁（但推荐持锁以保护谓词）；等待者可能伪唤醒，必须循环重查谓词。

### 5.1 其他 ABI

- `c/minicc/rt/rt_syscall.h`：`#define SYS_FUTEX_WAIT 48`、`#define SYS_FUTEX_WAKE 49`；
  内联 `sys_futex_wait(addr, expected, timeout_ms)`→`minios_syscall3(48, ...)`；
  `sys_futex_wake(addr,count)`→`minios_syscall2(49,...)`。
- `c/minicc/build_minicc.py` 的 `RT_SRCS` 与 `RT_SLIM_SRCS` 加入 `rt_sync.c`；full/slim 两
  公共符号表加入 12 个：`minios_futex_wait, minios_futex_wake, minios_mutex_init,
  minios_mutex_destroy, minios_mutex_lock, minios_mutex_trylock, minios_mutex_unlock,
  minios_cond_init, minios_cond_destroy, minios_cond_wait, minios_cond_signal,
  minios_cond_broadcast`。重建 runtime blob → host → CC → 镜像仓同步（`--rt-only --test-frontend
  --host --cc`，必须 0 failures），并更新镜像 build_minicc 的两种列表。
- `sdk/include/minios.h` 与 `rt/include/minios.h` 逐字节一致；`builtin_inc.c` 的 `hdr_minios`
  只加必要声明（**不加注释**，省 CC.BIN 文本）；`tools/check_header_sync.py` 必须通过。

## 6. 内核实现清单

`c/kernel.c`：

1. `struct task` 加 `u32 wait_futex_addr; u8 futex_wake_reason;`（放在 wait 字段附近，纯内部）。
2. 三个构造器清两个字段：`task_create`、`task_create_big_ex`、`thread_create_syscall`；
   `task_retire_slot`、`task_abort_slot`、`task_mark_dead` 也清。
3. `sched_timer_tick` 的现有 sleep 到期循环加 futex 分支（清 wait_futex_addr、reason=1）。
4. `task_signal_pid(SIGINT)` 的清 wait 字段分支加 futex：清 addr、reason=2（state 规则照旧）。
5. `task_bg_pid` 的 `prev==TASK_BLOCKED` if 链最前加 futex 分支（处理到期/继续睡/已 SIGINT
   清 addr 的路径），按 §4.2。
6. 新函数（放 syscall section 前部或合适位置，能用 `user_ptr_ok`、`task_set_errno`、
   `irq_save_flags`、`sched_yield`、`USER_BASE/USER_END/ticks`）：
   - `futex_wait_impl(uaddr,expected,timeout_ms)` → int（0/1/2/3/-1），按 §3.1 和 §4.2：
     validate；IF=0 下读值→登记→state=BLOCKED；`sched_yield()`；恢复后**重新取
     `tasks[current_task]`**，读 reason、清 reason/addr/sleep_until，返回。
   - `futex_wake_impl(uaddr,count)` → int；validate 对齐/范围（不解引用）；count==0→0；
     IF=0 扫 task 表，按 §3.2。
   - `sys_futex_wait_call(arg,frame)`、`sys_futex_wake_call(arg,frame)`：调用 impl，
     `SYS_RET(frame)=...`；arg 忽略。
7. `k_syscalls[48]` → `[50]`：下标 48=`sys_futex_wait_call`、49=`sys_futex_wake_call`；
   `syscall_handler` 的 `number < 48u` → `< 50u`。
8. 不要缓存 `struct task *` 跨 `sched_yield`；恢复后用 `tasks[current_task]`。
9. 不改调度/页表/pipe 等其它等待路径；`sleep_until` 属于其它等待者的行为不变（其
   `wait_futex_addr==0`，新增分支不触发）。

预算门禁（评审 #10）：当前 `c/minicc/build/cc.bin` = 521,076 / 524,288（仅 3,212 B 余额），
`rt_blob.bin` 59,404 / 65,536，`rt_slim_blob.bin` 11,888 / 16,384（目标 12,288）。`rt_sync.c`
+ 12 导出 + hdr 声明都会进 CC。实施时先做一个最小占位构建测量；若 CC.BIN 超限，先**无损**
清理 `builtin_inc.c` 中其它非 verbatim 内嵌头的注释（`hdr_fenv/hdr_stdlib/hdr_complex/
hdr_uchar/hdr_float/hdr_inttypes/...`，只用注释/空行缩小，不动声明/语义；正式 headers 与
`check_header_sync` 不变），再压缩 rt_sync.c 的代码尺寸；绝不砍 API 或降低同步语义。

## 7. 测试计划（新 `c/tests/sdk_fixtures/futex_test.c` + `c/tests/futex_test.py`）

驱动：SDK 编译 `FUTEX.MEX`（`--slim -O1`），放入独立 FAT32 测试盘（`c/tests/test_disk.py`，
内核挂载为 `D:`），GuestSession 以只读方式启动生产镜像并运行 `D:/FUTEX.MEX`；逐行
`[futex] <name> PASS|FAIL`，最后 `[futex] ALL PASS`；CI 在 thread_test 后加步骤。
测试夹具使用 `minios_task_list`（state==4 = TASK_BLOCKED）轮询等待者确已阻塞；因为该 API 只
返回前 16 个任务，若等待者没出现在列表里，则以“共享 flag + ≥20ms sleep”兜底。凡是判断
"等待者已经睡下"再唤醒的地方都先做这种确认；不要只 sleep 1 tick。

**内核 / 原始 futex**

| # | 场景 | 期望 |
|---|---|---|
| F1 | 值不符：word=5, WAIT(addr,4,100) | 立即返回 1、不睡眠（耗时 tiny） |
| F2 | 基本阻塞/唤醒：worker WAIT(word,1,0)；确认 state=4；主线程 word=2 + WAKE(1) | WAKE 返 1；worker 返 0 且看到 word=2 |
| F3 | 超时：WAIT(word,word,60) 无 wake | 返回 2，耗时约 ≥50ms 且 <1000ms |
| F4 | 多等待者：4 个 waiter 均 WAIT(word,7,0)；确认都 blocked；WAKE(count=2) | 返回 2；只有 2 个醒来（atomic done 计数）；再 WAKE(ALL) 返回 2；全部 join；再 WAKE 返 0 |
| F5 | 地址隔离：两 waiter 等 A、B 两个不同 word；WAKE(A,ALL) | 仅 A 的 waiter 醒（返 1）；B 仍 blocked；再唤醒 B |
| F6 | 跨 vm 隔离：child 模式在**同一虚拟地址**（同一 FUTEX.MEX 静态 word）WAIT(expected,timeout=120ms)；主线程确认 child 已 blocked（task_list state==4）；主线程 WAKE 自己同样的虚拟地址 | 父 WAKE 返 0（child 的 vm 不同不匹配）；child 以 120ms 超时返回 2、退出码 2；父 wait 得 2 |
| F7 | 参数/errno：WAIT 未对齐、越界→-1 EINVAL；WAIT 未映射→-1 EFAULT；WAKE 未对齐/越界→-1 EINVAL；WAKE 对齐且 in-range 但未映射→0；WAKE(count=0)→0；成功 WAIT→last_errno 0 | 全部；用 `minios_last_errno()` 读取 |
| F8 | 连续两次等待：第一次 timeout 返 2，第二次被 WAKE 返 0 | 验证 reason/fields 无残留 |
| F9 | 极大超时：WAIT(timeout=0xFFFFFFFF) 确认 blocked；WAKE 唤醒返 0 | 不进无限 sleep；超时换算无溢出（不会被立即计时） |
| F10 | 极小超时：timeout=1ms | 返 2，耗时 ≥1ms 且 <200ms（QEMU 下留余量），不会挂死 |
| F11 | 超时/唤醒竞态循环 200 次：waiter timeout=50ms；主线程等其 blocked；延迟 0 / 30 / 80ms 后 WAKE | 每次 waiter 返回 1(值不符,若 wake 早于其进入) 或 0 或 2；若 WAKE 返 1 则 waiter 必为 0；WAKE 返 0 则 waiter 不为 0；无泄漏 |
| F12 | kill 等待者：worker 无限 WAIT；确认 blocked；minios_kill(tid)=1；join=0xFFFF；随后 WAKE(addr,ALL)=0（DONE 不计）；循环 50 次 | 无泄漏（free_frames 差≤16） |
| F13 | leader 退出带 2 个 futex waiter：child 模式建 waiter 后返回；父 wait 快速得 0；子进程内 WAKE 地址不会误计 | 无泄漏，free_frames 恢复 |
| F14 | 槽复用：kill 阻塞 waiter → 新建线程（复用前槽）WAIT 同地址；旧 WAKE 不得唤醒新等待者 | 用 expected/超时/计数确认 |
| F15 | WAIT 阻塞期间别的线程大量创建（触发 task_tables_grow） | 恢复后使用重新索引的 tasks，不崩；WAKE 正常 |
| F16 | STOP/CONT：waiter timeout=80ms；确认 blocked；minios_stop(tid)；sleep 200ms；minios_cont(tid)；join | waiter 返回 2（超时按绝对 ticks，CONT 时已过期，不能误报 0）；无泄漏 |
| F17 | SIGINT 打断：见下（driver 键盘注入） | minios_mutex_lock 返 -1；poll_ctrl_c 读到 SIGINT |
| F18 | 唤醒计数与未恢复者：timeout 已到期并已恢复/或 READY 期间 WAKE | WAKE 不计该任务；返回 0/剩余等待者数 |

**用户库**

| # | 场景 | 期望 |
|---|---|---|
| F19 | mutex 互斥：4 线程 × 20000 次 lock/unlock，`g_plain++` 非原子 | = 80000；无丢失/死锁；trylock 在持锁时返 0、解锁后返 1 |
| F20 | mutex 争用交接：持锁线程被抢占+其他线程 blocked；unlock 成对交接 1000 轮 | 无丢失唤醒（进度推进）；`trylock` 不睡眠 |
| F21 | cond 基本：2 worker `while(!flag) cond_wait`；主设 flag + signal（1）唤醒一个；broadcast 醒来剩下；计数正确 | 全部结束、结果正确 |
| F22 | cond 丢失唤醒压力 300 轮：worker 持锁设 ready 后 wait；主在观察到 ready 后立刻设 flag+signal | 最终 worker 醒（每轮有 deadline 监控；无永久卡死） |
| F23 | mutex+cond 有界队列：生产者/消费者各 1 或 2 线程容量 4，共 10000 项；`while` 谓词 | 全部消费、次数正确、无死锁 |
| F24 | 多等待者 broadcast：64 个 waiter 等同一 cond；broadcast 后全醒（含 task 表扩容） | 全部 join、无泄漏 |
| F25 | 生命周期组合：持锁线程正常 unlock 后退出；waiter 被 kill、leader 退出、SIGINT 后资源无残留 | 旧测试 + free_frames 检查 |

**SIGINT 测试（F17）自动化说明**：fixture 末尾：worker 先 lock 住一个 mutex，设置
`g_held=1`，循环 `minios_sleep_ms(5)` 直到 `g_release`；leader（主线程）看到 g_held 后
`minios_serial_write("[futex] SIGINT READY\n")`，然后调用 `minios_mutex_lock(&locked_mutex)`
阻塞。`futex_test.py` 用 HMP 键盘（`session.hmp.key("ctrl-c")`）在该行出现后发送 Ctrl-C；
内核 `task_signal_console`→`task_signal_pid(leader,SIGINT)` 清 futex 字段、置 reason=2、
READY；WAIT 返 3 → `minios_mutex_lock` 返 -1；主线程 `minios_poll_ctrl_c()` 应为真，
置 g_release=1，join worker（worker unlock 退出），mark PASS。若 Ctrl-C 没到，driver 的
guest timeout 会失败。此测试需 fixture 作为前台 leader 运行；HMP 键盘注入沿用
`shell_mex_test.py` 的 `h.key("ctrl-c")` 机制。

**F17b（cond_wait 打断）**：另一个线程在 `minios_cond_wait` 中被 Ctrl-C 打断，必须返回 -1，
并且返回前已经重新持有 mutex（检查 `locked_mutex.state==1` 且能 unlock）；`minios_cond_wait`
对 `minios_futex_wait` 的 r<0 错误与 INTR 一样返回 -1（同样已重新持锁）。
**F17c（SIGINT 优先于已过期 timeout）**：STOPPED 期间截止时间已过、随后又收到 SIGINT，则
SIGCONT 后 WAIT 返回 3（`task_signal_pid` 在 STOPPED 时已清 sleep_until/addr 并置 reason=2）；
若 STOPPED 期间截止时间已过但没有 SIGINT，则 CONT 后返回 2（F16）。

**门禁（每次改完执行）**：`python c/build_c.py`（image 1,474,560；kernel ≤262,144；BSS end
<0x400000；CC.BIN ≤524,288；RT blobs 预算）；`tools/check_header_sync.py`；`tools/smoke_test.py`；
`sdk_mex_test.py` 6/6；`thread_test.py` 24/24；`futex_test.py` ALL PASS；`shell_mex_test.py` 8/8；
`kernel_k9_test.py`；`pipe_refcount_test.py` T1–T19；`c/minicc/build_minicc.py` 的
`--rt-only --test-frontend --host --cc`；镜像仓同步；最后 GitHub Actions CI 全套绿。

## 8. 实施顺序

1. 先做占位/探针构建，量 CC.BIN/rt blobs 预算；必要时先做无损内嵌头注释清理（单独提交）。
2. 内核：struct 字段 + 三个构造器 / retire / abort / mark_dead 清零；timer tick；task_signal_pid；
   task_bg_pid；futex impl + handlers；k_syscalls[50] + handler bound。
3. rt_syscall.h + rt_sync.c + minios.h(sdk/rt) + builtin hdr_minios + build_minicc lists；
   重建 runtime/host/CC；镜像仓同步并验证。
4. fixture FUTEX.MEX + futex_test.py；先跑 F1–F16、F19–F24，再接入 SIGINT 键盘测试 F17。
5. 全量回归、commit、push、CI。
6. 复查服务器 MiniCC fuzzer 在该期间的新 bug（另一条并行线索；不阻塞本设计与实现）。

## 9. 未决问题（v2）

- 公平性 / robust mutex 已明确列为非目标；若未来要做，另立设计（notify 队列 / owner-death）。
- `cond.seq` u32 回绕已在公开注释中说明；未来如要彻底消除 ABA 可改 u64 或用两个 word。
- futex WAKE 对未映射地址的宽松语义（仅对齐+范围）是有意为之：便于等待者页面被 brk 缩掉后
  仍能凭地址唤醒；没有等待者返回 0。WAIT 才要求 present。
- `minios_mutex_lock`/`cond_wait` 的 -1 中断语义是本 v2 新定；如评审认为应返回 0 并内部重试，
  需改 API 并接受 Ctrl-C 无法打断等锁的语义（不推荐）。
- 注释清理只限 `builtin_inc.c` 的内嵌副本，正式 SDK 头保持完整可读；这是一个编译体积
  优化，不改任何声明/语义。
- 新 fuzzer 周期的 sin/compile-error/checksum 问题单独 triage。

## 10. v1 → v2 评审处置

| 评审 # | 发现 | v2 处置 |
|---|---|---|
| 1 blocker | 64-bit 除法内核无 libgcc | §3.1 用 32-bit `timeout_ms/10 + (timeout_ms%10!=0)`，无 u64 除法 |
| 2 | `ticks+q` 溢出到 0 → sleep_until==0 哨兵，永睡 | §3.1 `deadline=ticks+q; if(deadline==0) deadline=1;`（最多少1 tick）；测试 F9/F10 |
| 3 | STOP/CONT 冻结 futex 超时，CONT 后到期误报 0 | §4.2 `task_bg_pid` 的 prev==BLOCKED if 链最前加 futex 分支：比较 sleep_until→到期 reason=1，否则继续 BLOCKED；绝对 ticks 语义；F16 |
| 4 | SIGINT/SIGCONT 置 READY 不清 futex 字段；mutex/cond 不可被 Ctrl-C 打断 | §4.2 引入 wake reason（0/1/2）；task_signal_pid(SIGINT) 清 addr+reason=2；WAIT 返回 3；runtime `minios_mutex_lock` / `minios_cond_wait` 返回 -1 中断（不持锁/已重新持锁）；F17 HMP 键盘注入 |
| 5 | 48/49 与旧 v2.1 预留表冲突 | §3.0；更新 ui-runtime-v2.1-mvp 编号表（旧 47–51 作废、实际 47 thread/48 futex wait/49 futex wake）；旧 ui-runtime-v2-design 加注实际表为准 |
| 6 | F6 WAKE 未映射期望与规范相反 | F7 修正：WAKE 未映射对齐 in-range →0；只是未对齐/越界→-1 |
| 7 | F7 断言漏 AGAIN；测试只 sleep 可能未睡下 | F11 允许 1/0/2 并检查互斥关系；夹具用 task_list(state==4) 轮询 + ≥20ms 兜底 |
| 8 | F15 黑盒无法确定性命中 unlock→wait 窗口 | 用确定性 "先改值再 WAIT(旧值)→1"（F1）覆盖 expected 检查；代码审查覆盖运行时；不再宣称 F15 黑盒覆盖 |
| 9 | 测试覆盖缺口 | 新增/补强：F5 地址隔离、F6 跨 vm、F7 errno、F8 连续等待、F9/F10 极值超时、F11 竞态、F12 kill、F13 leader 退出、F14 槽复用、F15 扩容、F16 STOP/CONT、F17 SIGINT、F18 未恢复/已超时计数、F19–F25 运行时（含 64 waiter broadcast、有界队列）；F11 述互斥计数 |
| 10 | CC.BIN 仅剩 3,212 B，rt blobs 预算紧 | §6 预算门禁：先占位构建；不足时先无损清更多内嵌头注释（hdr_fenv/stdlib/complex/...）再压 rt_sync 代码，绝不砍 API/语义；门禁列出 CC/rt blob 限额 |
| 11 | 不能缓存 struct task* 跨 sched_yield | §3.1/§6：恢复后用 tasks[current_task] 重新索引；F15 扩容时等待 |
| 12 | 唤醒路径清理字段（SIGINT/SIGCONT 等） | §4.2 不变量 + task_mark_dead/retire/abort 清；task_signal_pid/task_bg_pid 明确分支 |
| 13 | handler 细节（current<=0、SYS_ARG/RET、volatile 只读一次、不解引用 wake） | §3.1/§3.2/§6 明文 |
| 14 | 公开头文件需说明 spurious、非递归/owner、持锁线程死、cond 谓词、seq ABA、中断等 | §5 公开注释清单 |
| 15 | errno 成功为 0（syscall_handler 先清）；runtime 不设 C errno | §3.1/F7 说明；结果用返回值而非 errno |
| 16 | 基线漂移 | 头部更新基线 bf00a16 / v1 commit 0c638f6 |
| 17 | 回归列表缺 checks 与镜像 | §7 门禁补 `check_header_sync`、rt-only/host/cc、镜像同步、全 CI 全套 |

**评审结论**：核心设计可靠，修订后可以实施。

---

## 11. 实现记录（2027-01-01）

### 11.1 代码

- `c/kernel.c`：
  - `struct task` 增加 `wait_futex_addr`（u32）与 `futex_wake_reason`（u8：0=唤醒，
    1=超时，2=SIGINT）；三个任务构造点、`task_mark_dead`、`task_retire_slot`、
    `task_abort_slot` 全部清零这两个字段。
  - `sched_timer_tick` 的到期分支对 futex 等待者清地址并置 reason=1；`task_signal_pid`
    的 SIGINT 分支清地址并置 reason=2（STOPPED 时保持 STOPPED）；`task_bg_pid` 的
    prev==TASK_BLOCKED 分支最前面处理 futex：绝对截止已过 -> reason=1 + READY，
    否则回到 BLOCKED。WAKE 只扫描 `TASK_BLOCKED && vm 相同 && wait_futex_addr 匹配`。
  - `futex_wait_impl` / `futex_wake_impl` 与系统调用入口；WAIT 在 IF=0 下完成值比较、登记、
    设置 32-bit 截止时间（`ceil(ms/10)`，deadline==0 时置 1）和 `state=TASK_BLOCKED`；
    `sched_yield` 返回后用 `current_task` 重新索引 task 表并清理字段。WAKE 不读写用户地址。
  - `k_syscalls` 扩到 50 项并绑定 48/49；`syscall_handler` 边界改为 `number < 50u`。
- `c/minicc/rt/rt_syscall.h`：`SYS_FUTEX_WAIT=48`、`SYS_FUTEX_WAKE=49` 与
  `sys_futex_wait/sys_futex_wake` 内联封装。
- 新增 `c/minicc/rt/rt_sync.c`：`minios_futex_wait/wake` 直接进入系统调用；mutex 使用
  0/1 状态 + `__atomic_exchange_n`/`__atomic_store_n`；cond 使用 `seq` + futex。
  `minios_mutex_lock` 在 SIGINT 或非法返回时返回 -1 且没有取得锁；
  `minios_cond_wait` 返回前（包括 -1）总是重新取得有效 mutex。
- `sdk/include/minios.h` 与 `c/minicc/rt/include/minios.h`：加入返回码宏、两个类型、
  静态初始化宏、12 个函数原型及公开语义/限制注释。
- `c/minicc/src/builtin_inc.c`：在嵌入式 `hdr_minios` 加入紧凑声明；对非 verbatim 的
  `hdr_fenv/stdlib/complex/uchar/float/inttypes` 做只去注释/空行的无损压缩，为 CC.BIN
  留出预算（正式 SDK 头文件内容未因此改变）。
- `c/minicc/build_minicc.py`：`rt_sync.c` 加入 `RT_SRCS` 和 `RT_SLIM_SRCS`，12 个符号加入
  `PUBLIC_FUNCTIONS` 和 `SLIM_PUBLIC_FUNCTIONS`。

### 11.2 构建预算（最终本地构建）

- 内核代码 **186,208 B / 262,144 B**，`__bss_end = 0x35e034`（< 0x400000）。
- `MiniOS-C.img` **1,474,560 B**；测试资产迁出并完成 CC 深度压缩后 MiniFS 使用
  1,517 sectors，余 459 sectors（235,008 B，高于 65,536 B 保留；见
  `docs/test-disk-harness.zh-CN.md`）。
- `CC.BIN` **351,960 B / 524,288 B**（仅内嵌头空白压缩后 492,388 B，原始 519,316 B；
  见 `docs/minicc-cc-compression-design.zh-CN.md`）；`rt_blob.bin`
  **59,740 B / 65,536 B**；
  `rt_slim_blob.bin` **12,224 B**（目标 12,288 B、硬上限 16,384 B）。
- `FUTEX.MEX`（fixture）：打包 **13,801 B**，BSS 524,448 B；测试时经独立 FAT32 测试盘
  以 `D:/FUTEX.MEX` 运行。

### 11.3 测试与门禁

- 新增 `c/tests/sdk_fixtures/futex_test.c` 与 `c/tests/futex_test.py`；CI 在
  `thread_test.py` 后增加运行步骤。夹具实际覆盖 **30 项**：
  F1–F25、F17b、F17c，以及实现评审补充的 F26（CONT 时截止未到仍继续等待）、
  F27（无限等待者 CONT 后再 WAKE）、F28（STOPPED 期间 WAKE 不计数也不记忆）。
- F17/F17b/F17c 通过 HMP 键盘注入 Ctrl-C，分别验证 mutex 等待中断、cond_wait 中断后已
  重新持锁、STOPPED 状态下 SIGINT 优先于已过期超时；F17c 驱动在看到 READY 3 后注入，
  helper 预留 1,500 ms 再 CONT 以消除 CI 调度抖动。
- 本地完整门禁（最终构建）全部通过：
  - `python c/build_c.py`：成功（上述预算）；
  - `python tools/check_header_sync.py`：40/36 header pairs identical、builtin_inc verified；
  - `python tools/smoke_test.py`：PASS；
  - `python c/tests/sdk_mex_test.py`：6/6；
  - `python c/tests/thread_test.py`：24/24；
  - `python c/tests/futex_test.py`：**30/30 ALL PASS**；
  - `python c/tests/shell_mex_test.py`：8/8；
  - `python c/tests/kernel_k9_test.py`：rc=0；
  - `python c/tests/pipe_refcount_test.py`：T1–T19 ALL PASS；
  - `python c/minicc/build_minicc.py --rt-only --test-frontend --host`：1623 checks，0 failures；
  - `--cc`：成功生成 CC.BIN（UMPZ 深度压缩后 351,960 B；内嵌头空白压缩后
    492,388 B；原始 519,316 B）；
  - 镜像仓同步后同一套 `--rt-only --test-frontend --host` 与 `--cc` 通过（后续压缩轮
    前端检查为 1628/0）。

### 11.4 独立实现评审

第二次只读评审（`futex-design-reviewer`，针对实现 diff 对照 v2 设计）结论：**未发现内核或
runtime 的功能正确性漏洞**；WAKE 计数/ALL、非解引用 WAKE、vm 隔离、所有离开
BLOCKED/STOPPED 的路径、`sched_yield` 后重新索引、构造器/retire/abort 清零、runtime
中断语义与头文件/导出/预算均一致。评审提出的低风险收尾均已落实：F17c 注入窗口加宽、
新增 F26–F28 覆盖 CONT 两条分支与 STOPPED 期间 WAKE、公开头文件注明 NULL 参数行为、
IRQ 恢复与 `sched_yield` 的 IF=0 注释；无未解决的 blocker/should-fix。

### 11.5 已知限制（与公开头文件一致）

非递归 mutex、不记录 owner、无公平性；非持有者 unlock 与销毁正在使用的锁为未定义行为；
持锁任务被 kill/异常退出不会自动释放锁（无 robust mutex，其他等待者会一直等待）；
cond 可能有伪唤醒，必须使用 while(predicate) 循环；32-bit `cond.seq` 在 2^32 次 signal
后可能 ABA；只支持同一进程地址空间；SIGINT 中断只通过返回值报告，其他 pending 信号由
调用者用 `minios_poll_ctrl_c()` 清理。此处与 §9 的未决问题一致，不需要新的 ABI 变更。

### 11.6 CI 与镜像

- GitHub Actions 在 `c/tests/thread_test.py` 后新增 `Run futex wait/wake + mutex/condvar suite`
  步骤（`python3 c/tests/futex_test.py`）。
- 镜像仓 `minicc-ai-toy` 已同步 `rt_sync.c`、`rt_syscall.h`、`rt/include/minios.h`、
  `src/builtin_inc.c` 与 `build_minicc.py` 的列表/导出；未覆盖镜像仓独立根路径。
- 实现提交 `e3c655e` 的 GitHub Actions run
  [53147129026](https://github.com/henryborner/minios-ai-toy/actions/runs/53147129026)
  **completed / success**；镜像提交 `70f075c` 已推送 `main`。
- 服务器 fuzzer 部署：daemon 于 2027-01-01 21:49:55 拉取镜像 `70f075c`、重建
  `minicc_host` / `minicc_host_san` / `minicc_fuzz` 成功并启动新 60 分钟周期；服务器 clang
  构建的 `rt_blob.bin` 为 60,972 B、`rt_slim_blob.bin` 为 12,240 B。存档 backlog 的逐条
  归因见 `docs/minicc-fuzzer-complex-20261229.zh-CN.md` 的追加复查节；该 70f075c 新周期于
  22:50:05 完成并报告 **0 reproducer / 0 签名**（csmith、csmith-c23、c23、asm、fuzz、
  rt 全部无失败），没有 futex 相关回归。
