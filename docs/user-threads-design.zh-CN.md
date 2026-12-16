# MiniOS 共享地址空间用户线程设计（v1 草案）

状态：**设计草案 v1，待独立评审**。日期：2026-12-16。基于 `v2-protected-c` HEAD `2c70f6f`。

> 本轮只做设计，不改代码。评审通过后按 §11 分阶段实现。

---

## 0. 一页摘要

- 在现有 Ring-3 task 模型上增加**线程**：多个可被调度执行的 task 共享**同一个地址空间**
  （同一份页表 / 同一份 code、data、heap），每个线程有自己的用户栈、内核栈、寄存器/FPU 上下文。
- 新增一个对象 `struct vmspace`，把现在 `struct task` 里的内存相关字段搬进去，带引用计数。
  `task` 变成了"线程"：`task->vm` 指向共享的地址空间；现有不创建线程的进程退化成"只有一个线程的线程组"。
- 进程由 **组 leader 线程**（创建它的那个 task）代表：`minios_getpid()` 返回 leader 的 tid，所有线程相同；
  线程自己的 tid 用新的 `minios_thread_self()` 取。
- 新增 syscall `SYS_THREAD = 47`（操作码在 `a1`）：`CREATE / EXIT / JOIN / SELF`。
- 生命周期规则（v1 刻意简单）：
  - **leader 退出（`exit()` / 返回 `main` / 被 kill）＝ 整个进程结束**：强制结束组内所有线程；
  - **工作线程退出只结束自己**：状态给 `join`（`minios_thread_join`）。
- **v1 只共享地址空间**。fd 表、pipe/stdio、console、GUI canvas/窗口、信号、errno、FPU 仍是线程私有的
  （即"没有 CLONE_FILES"）；用户线程栈由调用者提供（`malloc` 或静态数组），内核不新映射。
- 不提供 kernel mutex/futex；v1 用户态用 C11 原子操作 + `minios_yield()` 自旋同步（futex 类原语列为后续）。
- 分四步落地：**A. 引入 vmspace（纯重构，不许改行为） → B. 线程 create/exit/join → C. 组生命周期
  （leader 退出 / kill / wait / 回收）→ D. 测试与门禁**。

---

## 1. 现状（源码依据，HEAD 2c70f6f）

### 1.1 每个 task 自带一整套地址空间

`struct task`（`c/kernel.c`）里直接包含（节选）：

```c
u32 cr3;  u64 *pd;  u32 pd_phys;          /* PAE 页表根，每 task 一份 */
u16 code_pages, code_ro_pages;
u32 code_phys, heap_phys;
u32 stack_va;  u32 heap_pages;
u8  shared_ro;                            /* shared_ro_slots 的下标 + 1 */
```

内存相关 helper 全都以 **slot** 为参数、读写 `tasks[slot].pd`：
`user_pte_ptr/user_ensure_table/user_map_page/user_unmap_page/user_maybe_free_table/
free_user_range/user_free_tables`、`task_fill_pd`（`kernel.c`）。用户指针校验
`user_page_present/user_page_writable/user_ptr_ok/user_ptr_writable/user_str_ok` 与 `task_brk` 则默认
"**当前 task 的 pd**"。`task_create`（≤4 KiB 小映像）和 `task_create_big_ex`（MEX/UMP1 20 MB 窗口）
各自分配并填充自己的 `pd`、code、stack、heap。

调度器 `sched_switch`（`kernel.c`）在切换时做：

```c
tss.esp0 = tasks[next].kstack_top;   set_cr3(tasks[next].cr3);
fsave/frstor  tasks[slot].fpu;        /* FPU 上下文已经在 task 里，天然每线程一份 */
swtch(&tasks[prev].kesp, tasks[next].kesp);
```

`swtch` / `task_first_entry`（`c/sched.asm`）：新 task 的"首帧"在它的内核栈顶端，`task_first_entry`
执行 `popa; iretd`，所以**通用寄存器 + EIP/CS/EFLAGS/ESP/SS 的初始值都能由内核直接布置**
（`task_init_kernel_context` + 13 个 dword 的 frame）。这正好是新线程入口需要的。

### 1.2 生命周期（现状）

- `task_alloc_slot` / `task_tables_grow`（初始 `TASK_INIT_CAP=16`，满了翻倍）。
- 状态：`TASK_FREE/READY/RUNNING/DONE/BLOCKED/STOPPED`（`kernel.c:2312`）。
- `task_exit(status)`（由 `sys_exit_now` / `sys_exit_code` / 定时片 kill_pending 调用）：
  `adopt_children` → `pipe_release_task` → `task_release_io_owners` → 写 exit_code、state=DONE、
  `wake_parent` → 切到 `sched_safe_pdpt` → `gui_canvas_release_owner` → 死循环等切走。
- `task_reap_done` 在主循环调用：DONE 且 `reap_pending` 且未 free 的 → `task_free_frames`；
  然后 `parent_pid==0` 的 DONE 槽被直接标 `TASK_FREE`。
- `task_free_frames`（**一个函数包办所有东西**）：kmutex 释放、FAT32 fd 刷新、pipe 引用释放、
  shared_ro 引用计数、code 页、stack、heap、**整张用户页表、pd、kstack、fds 页**。
- `task_wait_block`（`sys_wait` / `minios_wait`）按 `parent_pid == 当前 task 的 pid` 找子 task；
  `wake_parent` 按 parent pid 找到等待者唤醒；`adopt_children` 把 parent_pid == 自己 pid 的清 0。
- `task_kill_pid`：找 pid → 非当前就直接 `state=DONE` + `task_free_frames` + `wake_parent`；
  当前则设 `kill_pending`，定时器看到后 `task_exit(0xFFFF)`。
- `sys_proc_ctl`：op0 kill、op3 getpid（返回 `tasks[current].pid`）、op4 get_console。

### 1.3 同步原语现状

- **没有用户可见的 mutex/cond/sem/futex 系统调用**。`c/kmutex.h` 的 `kmutex_t` 只在核内
  （文件/磁盘/网络锁），`minios.h` 里也没有相关 API。（`ui-runtime-v2-design` 里写的 `SYS_SYNC` 是
  设计设想，当前未实现；23 号 syscall 实际是文件系统 `sync`。）
- MiniCC 支持 C11 原子/CAS/`__atomic` 等（fuzzer 的 c23 引擎里大量使用），可以先写
  `atomic_flag` 自旋锁 + `minios_yield()`。
- 没有 `mmap`：用户内存来自映像 + 固定主栈（`BIG_USER_STACK`，64 页 = 256 KB）+ `brk` 堆
  （`HEAP_VIRT_BASE = 0x1A00000`，`HEAP_VIRT_MAX` 128 MB）。

---

## 2. 目标 / 非目标

**目标**

- G1 创建线程，共享调用者的**全部**用户内存（code/data/堆/页表），内核视角是同一张 `pd`。
- G2 每个线程有独立用户栈 + 内核栈 + 寄存器/FPU 上下文，独立调度（沿用现有抢占式 round-robin）。
- G3 线程退出返回状态；`join` 只收割一次；未 join 的僵尸不泄漏；线程退出不破坏其它线程。
- G4 进程（线程组）生命周期正确：leader 退出 / 进程被 kill → 组内线程全部结束；`minios_wait`
  进程级语义不变；没有页/页表/槽/引用泄漏。
- G5 现有 300+ 项测试、MiniOS 启动、Shell/管道/GUI **行为不变**（阶段 A 验证）。
- G6 ABI 头文件、runtime、builtin 头副本四处同步（`sdk/include/minios.h`、
  `c/minicc/rt/include/minios.h`、`c/minicc/rt/rt_syscall.h`、`c/minicc/src/builtin_inc.c`）。

**非目标（v1 不做）**

- ❌ 共享 fd 表 / pipe / stdio / console / 信号 / errno / GUI 窗口（这些仍是每线程私有）。
- ❌ `clone`/`fork` 的完整 POSIX 语义、`pthread`、`pthread_self`/TLS（`__thread`）。
- ❌ shared-memory futex、kernel mutex/cond、线程优先级、detach、取消。
- ❌ 多核 SMP（MiniOS 单核）。
- ❌ 把线程变成独立进程（每个线程不能有自己的地址空间）；也不做内存共享的进程间 IPC
  （管道/IPC 仍是跨进程的）。
- ❌ 用户栈的自动分配/guard page（调用者给栈；guard page 作为后续可选增强）。

---

## 3. 术语和可见语义

| 概念 | 含义 |
|---|---|
| **进程 / 线程组** | 一次 `spawn`/exec 产生的执行实体；由 leader 线程的 tid 标识（即现在的 `pid`）。 |
| **leader 线程** | 创建该组时由 `task_create*` 建出的初始 task。`vm->leader` 可找到它。 |
| **工作线程** | `SYS_THREAD CREATE` 新建的 task，`parent_pid=0`，不属于任何人的 wait 子进程。 |
| **tid** | 线程 id = 现有 `task.pid`（`next_pid++` 分配，全局唯一、不复用）。 |
| **pid（进程号）** | 组长 tid；`minios_getpid()` 返回它（非线程进程不变）；`minios_thread_self()` 返回调用者 tid。 |

**v1 的关键语义（务必在评审时确认）**

1. **`exit()`/`sys_exit_now`/`sys_exit_code` 的行为**：
   - 在 **leader** 线程调用：结束整个线程组（等价 POSIX `exit_group`）：先强制清理其它线程，再按
     现有 `task_exit` 收尾，`exit_code=status`，`wake_parent` 照旧。
   - 在 **工作线程** 调用：**只结束该线程**（等价调用 `minios_thread_exit(status)`）。
     理由：避免"任意线程调 `exit` 都要改写 leader 的退出状态并同步杀组"的实现复杂度；
     这是对 POSIX 的一处**已声明偏差**。要主动结束整个进程，由 leader 返回 / 调 `exit()`，或外部 `kill(leader)`。
2. **`minios_kill(pid)`**：
   - pid = leader tid → 结束**整个组**（与 leader 自己退出走同一个清理 helper）；返回 1。
   - pid = 工作线程 tid → 只杀该线程（join 者得到被杀状态 0xFFFF）。
   - 现有的 `task_kill_pid` 按 tid 查找；新增的"杀组"逻辑只由 leader 的 pid 触发。
3. **`minios_wait(leader_pid)`**（父进程等子进程）**不改**：还是按 `parent_pid` 找子进程，
   **子进程 = 它的 leader task**。由于 leader 退出会清理整组，等 leader 的 DONE 收到时组已经终止。
4. **`join`**：只能 join 自己所在同一 `vm` 里的、由 `thread_create` 建出的工作线程；不能 join leader
   （leader 用 wait 收割），不能 join 自己，不能重复 join。join 可阻塞；目标已退出则立即取到状态。
5. **线程从入口函数"返回" = `thread_exit(0)`**；要带状态必须显式 `minios_thread_exit(code)`。
6. 线程的初始 `console_id` 继承创建者（输出落到同一控制台），其余 stdio 重定向字段**不继承**（=0）。
7. `minios_getpid()` 同组所有线程返回同一个值（leader tid）；普通进程不变。
8. 工作线程的 `parent_pid = 0`（不进 wait 子进程集合、不发 SIGCHLD）；子进程的 `parent_pid` 仍记
   **调用 spawn 的那个线程的 tid**（现有语义，不改为 process 级）。

---

## 4. 数据模型

### 4.1 新对象 `struct vmspace`（地址空间，引用计数）

```c
struct vmspace {
    u16 refs;           /* 还指向它的 task 数（含 DONE 僵尸、阻塞中线程） */
    u8  used;
    u8  shared_ro;      /* shared_ro_slots 下标+1（原 task.shared_ro 搬来） */
    u64 *pd;            /* PAE PD（2 个低内存页：PD + PDPT），所有线程共用 */
    u32 pd_phys;
    u32 cr3;            /* 调度器 sched_switch 用 */
    u32 code_phys;      /* 小映像（task_create）单一 code 页 */
    u16 code_pages;     /* 大映像页数 */
    u16 code_ro_pages;
    u32 stack_va;       /* leader 的主栈（小映像 0x401000 或 BIG_USER_STACK） */
    u16 stack_pages;
    u16 pad;
    u32 heap_pages;     /* brk 堆页数 */
    u32 pid;            /* 组号 = leader tid */
};
static struct vmspace vm_pool[VM_MAX];   /* VM_MAX 先取 32/64，可调；used 标志分配 */
```

**从 `struct task` 搬走的字段**（原样搬到 vmspace，不再留在 task）：
`cr3, pd, pd_phys, code_phys, stack_phys, stack_va, heap_phys, code_pages, code_ro_pages,
stack_pages, heap_pages, shared_ro`。
`struct task` 增加：

```c
struct vmspace *vm;      /* NULL = 已释放在用槽/内核 task0 */
u8 joinable;             /* 由 thread_create 建出的工作线程 = 1 */
u8 join_taken;           /* 已被 join 领走退出状态 */
u32 join_tid;            /* 作为 joiner 时，正在等的目标 tid（0=没有） */
```

**不变式**：`vm->refs == #{ task t : t 状态 != TASK_FREE 且 tasks[t].vm == vm }`。
每次新 task 绑定 vm（leader 创建、工作线程创建）`refs++`；每个 task 的 `task_free_frames`
在彻底清掉它时 `vm_put(vm)`（`refs--`；到 0 调 `vm_free`），并把 `task.vm=0`。

- `vm_free(vm)` 做现在 `task_free_frames` 里**所有与地址空间有关**的事：
  释放 code 页/共享 RO 引用（`shared_ro_slots[..].refs--`）、leader 主栈、heap、遍历用户页表
  清 PTE（`user_free_tables` + free 物理页）、释放 `pd` 的两页、`vm->used=0`。
  **注意**：worker 的栈是用户给的（在 heap/静态区里），不是单独映射，`vm_free` 也不单独释放它。
- `task_free_frames` 只保留**每线程**的东西：kmutex 释放、fd/pipe/io-owner 释放、
  canvas release（部分在 task_exit 已经做了）、**kstack**、fds 页、槽收尾。
- 每个 task 自己的 `stack_va/stack_pages` 不再存在；leader 的主栈在 vm 里（工作线程无内核跟踪的栈）。
- **VM 池**固定小表即可（当前同时存活 task 数由 task_cap 决定；VM_MAX 取 64 足够，满则 create 失败）。
  也可用 `kernel_alloc_low_pages_zero`；v1 定静态池，零额外页开销且不改变 BSS 红线
  （当前 `__bss_end=0x35e034`，64*~40B ≈ 2.5 KB，余量充足）。

### 4.2 哪些字段仍属于 task（线程私有）

`esp, kesp, tf, kstack, kstack_pages, kstack_top, state, name, pid, parent_pid, waiting_pid,
wait_* (sleep/pipe/canvas/fdc/kbd/mutex), wait_status, exit_code, cpu_ticks, canvas_handle,
modal_stack/modal_depth, console_id, reap_pending, stop_prev_state, kill_pending, sig_pending,
sig_ignored, frames_freed, freeing, stdio_* / pipe_* / pipe_dup_*, bg, is_shell, esc_*, last_errno,
fpu[108]` —— **全部保持原样**，所以：
- 每个线程有自己的 FPU 存根（sched_switch 已 fsave/frstor）、自己的 errno、自己的信号标志；
- 每个线程有自己的 fd 表（`fds` 页，零初始化）→ 线程 A open 的文件线程 B 看不到（v1 已声明）；
- 每个线程有自己的 pipe 引用（刚实现的引用计数模型完全不动）；
- 每个线程有自己的 canvas/窗口归属（GUI 仍按 `task.pid` 判断 owner）。
- 工作线程创建时这些字段都按"新 task"初始化（与 `task_create_big_ex` 尾部一致：清 pipe/dup/stdio、
  `fpu_task_default`、state=READY、`pid=next_pid++`、`parent_pid=0`、console_id=creator 的；
  `name` 用 leader 的名称截断或 `"thr"`；fd 页全新零页）。

### 4.3 哪些函数改参数

把"按 slot 拿页表"的 helper 改为**按 vm**：
`user_pte_ptr(vm,va) / user_ensure_table(vm,va) / user_map_page(vm,va,...) / user_unmap_page /
user_maybe_free_table / free_user_range / user_free_tables / user_page_present(vm,…)`；
`task_brk()` → `vm_brk(current_task.vm, addr)`；`user_ptr_ok` 等仍按 current thread 取 `tasks[current_task].vm`；
`task_create` / `task_create_big_ex` 改为先建 vm、再把映射建到 vm 上，最后把 vm 绑给 leader task。
`sched_switch` 改读 `tasks[next].vm->cr3`。这是机械但面大的重构（grep 约 110 处相关引用），
阶段 A 单独做、**不带任何新行为**。

---

## 5. 新系统调用与用户 API

### 5.1 `SYS_THREAD = 47`（EBX=`a1` 为操作码，ECX=`a2`、EDX=`a3` 为参数）

| op | 名 | a1/a2/a3 | 返回 |
|---:|---|---|---|
| 0 | CREATE | `a1=0; a2=ptr to struct minios_thread_req; a3=0` | tid>0；失败 -1（errno EINVAL/EFAULT/ENOMEM） |
| 1 | EXIT | `a2=status` | 不返回 |
| 2 | JOIN | `a2=tid; a3=(u32 *)status_out 或 0` | 0 成功；-1（EINVAL/ECHILD/EFAULT） |
| 3 | SELF | — | 调用者 tid（>0） |
| 4 | KILL | `a2=tid` | 预留给后续（v1 返回 -1）或不做 |

`struct minios_thread_req`（在 `minios.h`、`rt_syscall.h` / rt 头、builtin_inc 同步）：

```c
struct minios_thread_req {
    uint32_t entry;      /* 用户函数地址：void entry(void *arg)；返回即线程退出(0) */
    uint32_t arg;
    uint32_t stack_top;  /* 调用者提供的栈顶（16 字节对齐）；内核用 [top-16,top) 中的 8 字节 */
    uint32_t exit_stub;  /* 运行库的 __rt_thread_return_stub 地址：fn 返回后执行它（调 SYS_THREAD EXIT 0） */
    uint32_t flags;      /* v1 必须为 0（保留） */
};
```

**内核校验**（CREATE）：
- `entry`、`exit_stub` 属于 `[USER_BASE, USER_END)` 且所在页 present；
  v1 不查 NX（页表无 NX 位）；`stack_top` 16 字节对齐且 `[stack_top-16, stack_top)` 可写；
  flags 必须为 0；整个 req 在用户可读范围内。
- `entry` 不能为空；不检查对齐（x86 无要求）。
- 只有**组长/工作线程自己**的 vm（= 调用者 vm）可作为新线程的 vm；不能给别人建线程。

**新线程首帧**（复用 `task_init_kernel_context` + `task_first_entry` 的 `popa; iretd`）：
- 分配 kstack（复用现有 2 页方案，即 `kstack_pages=2`），`task_init_kernel_context` 布置；
- 在 `user stack_top` 写：`[top-8] = exit_stub`、`[top-4] = arg`（16 字节对齐：top-8 ≡ 8 mod 16）；
  用户 ESP=top-8、EIP=entry；这样入口看到的就是一个普通的 cdecl `entry(arg)` 调用帧，
  entry 的 `ret` 恰好跳到 exit_stub。EFLAGS=0x202、CS=0x1B、SS=0x23（同 `task_create`）。
- 内核栈首帧的通用寄存器（popa 部分）：EDI/ESI/EBP/EBX/EDX/ECX/EAX 全 0（arg 已压栈，
  不需要寄存器传参；`ESP` 槽 popa 会忽略）。
- **不映射任何新用户页**（栈是调用者现成的内存）；`stack_top` 必须在 `heap/已存在映射`里。
  建议运行库的便捷函数 `minios_thread_create()` 由调用者给栈（见 5.2）。

### 5.2 用户库 API（`minios.h` 原型 + `rt_minios.c` 实现）

```c
int  minios_thread_create(void (*entry)(void *), void *arg, void *stack_top);
int  minios_thread_join(int tid, int *status);   /* 0=成功，状态写入 *status（可传 NULL） */
void minios_thread_exit(int status);            /* noreturn */
int  minios_thread_self(void);
```

- `minios_thread_create` 组装 req、填 `exit_stub = (u32)&__rt_thread_exit_stub`（runtime 内部的
  noinline 小函数：调用 `SYS_THREAD EXIT 0` 后死循环/`hlt`）；返回 `SYS_THREAD CREATE` 的结果。
- 典型用法：

```c
static char wstack[16384] __attribute__((aligned(16)));
int tid = minios_thread_create(worker, &ctx, wstack + sizeof wstack);
...
int st; minios_thread_join(tid, &st);
```

- 线程栈大小/对齐/生命周期完全归调用者；内核不自动 `malloc`，也不做 guard page。
  （文档明确：栈溢出会踩到调用者的其它内存，v1 不检测。）

### 5.3 模块与头文件同步

- `sdk/include/minios.h` 与 `c/minicc/rt/include/minios.h` 必须逐字节一致；
  `c/minicc/rt/rt_syscall.h` 的 `sys_thread_*` 内联调用 + op 常量；
  `c/minicc/src/builtin_inc.c` 内嵌副本必须同步（`python tools/check_header_sync.py` 会检查）。
- 如加 Python 绑定（可选，非 v1 范围）再动 `modminios.c`。

---

## 6. 创建流程（内核伪代码）

```c
static int thread_create(int leader_slot?) ...
int sys_thread_create_req(struct minios_thread_req *ureq) {
    if (current_task <= 0 || !tasks[current_task].vm) return -1;
    copy req from user; validate entry/stub/stack/flags;
    vm = tasks[current_task].vm;
    if (vm->live_threads >= VM_MAX_THREADS) return -1;   /* 可设 16/32，含 leader */
    slot = task_alloc_slot();  if (slot < 0) return -1;
    if (!task_alloc_thread_runtime(slot)) { release; return -1; } /* kstack + 独立 4KB fds 页，无 pd */
    memset fields (同 task_create_big_ex 尾部): state=READY, name, pid=next_pid++,
        parent_pid=0, pipe_*/stdio_*/dup=0, fpu_task_default, console_id=creator 的, ...;
    tasks[slot].vm = vm; vm->refs++; vm->live_threads++;
    tasks[slot].cr3 = vm->cr3;  /* 若 cr3 仍在 task；若在 vm 则不用 */
    build user stack frame ([top-8]=stub,[top-4]=arg);
    build iret frame at kstack top (frame[8]=entry,[9]=0x1B,[10]=0x202,[11]=top-8,[12]=0x23);
    task_init_kernel_context(slot, frame);
    tasks[slot].kstack_top = top_of_kstack; tasks[slot].state = READY;
    return tid = tasks[slot].pid;
}
```

要点：
- 新建线程**不调用** `task_fill_pd` / `user_map_page` / `task_brk`，它没有自己的 vm；
- `task_alloc_runtime` 拆成 `task_alloc_kstack` + `fds` 页两件事，线程只拿自己那份；
- 第一个 `sched_switch` 到它时按普通 task 处理：`tss.esp0=kstack_top; set_cr3(vm->cr3)`；
  `fsave/frstor` 恢复默认 FPU 状态（`fpu_task_default`）。
- `task_tables_grow` 会搬 `tasks` 数组（`nt[i]=old[i]`），vm 指针随之复制；不能把 `tasks` 指针
  跨 `sched_yield` 缓存（v1 的 syscall 都在 IF=0 下执行，但 `task_alloc_slot` 本身可能 grow）。

---

## 7. 退出、join 与线程组生命周期

### 7.1 工作线程退出（`thread_exit(status)` / 工作线程的 `exit()`）

复用现有 `task_exit` 的收尾（改名为带标志的内部 helper，或在 `task_exit` 里分支）：

1. `adopt_children(me)`（工作线程若 spawn 过子进程 → 变孤儿，同现有语义）；
2. `pipe_release_task(me)`、`task_release_io_owners(pid)`、canvas release、console prompt 检查；
3. 写 `exit_code=status`、`state=DONE`、`reap_pending=1`、`frames_freed=0`；
4. **不** `wake_parent`（parent_pid=0，`wake_parent` 本身也是 no-op），但 `thread_wake_joiners(me)`
   把 `join_tid == 我的 tid` 的阻塞 joiner 置 READY；
5. 切换 CR3 到 `sched_safe_pdpt`，进入死循环等切走（现有逻辑已如此）。
6. 后续 `task_reap_done` 会 `task_free_frames(me)` 释放 kstack/fds/pipe 等并 `vm_put`。
7. **可 join 的线程在 DONE 时不立即变 FREE**：`joinable && !join_taken` 时要保留 task 槽与
   `exit_code` 直到 join 领走（可在 `task_free_frames` 释放完 frames 后就先保留 DONE 状态）。
   修改 `task_reap_done` 的自动 FREE 条件：`parent_pid==0 && !(joinable && !join_taken)` 才 FREE。
   `join_taken` 的线程（或非 joinable 的单线程进程）照旧回收。

### 7.2 join

`sys_thread_join(tid, status_out)`：
- 查找 `find_pid(tid)`；要求它 `state != FREE`、`joinable`、`!join_taken`、`tasks[tid].vm == caller.vm`、
  且 tid != self。否则返回 -1（EINVAL）。
- 若目标 `state == DONE`：等 `freeing` 结束；`task_free_frames`（若未 free）；读 `exit_code`；
  写 `*status_out`（若用户指针可写，否则 EFAULT）；`join_taken=1`；把槽置 `TASK_FREE`、清字段；
  返回 0。
- 若目标未退出：`tasks[current].join_tid = tid; state=TASK_BLOCKED; sched_yield();`
  醒来后重查目标并走上面的收集路径。**若醒来发现目标不存在 / 不可 join**（例：被外部杀后已回收
  或同组被 leader 退出清理），返回 -1，`join_tid=0` 清掉。
- 一个目标只允许一个 joiner 成功：`join_taken` 在收集时置 1；第二个 join 会看到 `join_taken` → -1。
  （若两个 joiner 同时阻塞在同目标上：wake 时第一个收集成功，第二个醒来看到目标已 FREE/已被取 → -1。）
- `thread_wake_joiners(slot)`：扫所有 task，`state==TASK_BLOCKED && join_tid==tasks[slot].pid` → READY。
  该扫描不依赖目标是否还被别人持有。
- `join` 不改变目标的状态语义；目标被杀（`task_kill_pid`，exit_code=0xFFFF）也可被 join，状态为 0xFFFF。

### 7.3 leader 退出 = 整组退出

新增 helper `vm_terminate_others(vm, except_slot)`（走现有"强制清任务"路径，类似 `task_kill_pid`
里的非当前分支）：

- 对 vm 中所有 `t != except_slot` 且状态 != FREE 的 task：清零 canvas、`adopt_children`、
  `task_release_io_owners`、`pipe_release_task`、`task_free_frames`（→ `vm_put`）、置 `state=DONE/FREE` 按
  现有 kill 语义；对 `joinable && !join_taken` 的僵尸也要处理（不能被 `parent_pid==0` 自动 FREE
  的规则漏掉，否则 vm->refs 永远不归零 → 泄漏）。被清理的 join 等待者如果自己也在组内：
  它本身也属于 others，会被一并清掉；不在组内的 join 不能存在（join 只允许同 vm）。
- **只能在 IF=0（系统调用/内核锁内）执行**，避免 timer 抢占期间改另一个 task 状态。

触发点：
1. **leader 的 `task_exit(status)`**（由 leader 调 `exit`、返回 main、`kill_pending` 被 timer 处理）：
   在现有的清理前先 `vm_terminate_others(vm, current_task)`，再照旧 `task_exit` 流程；
   `wake_parent` 把状态交给父进程的 `minios_wait`。
2. **`task_kill_pid(leader_tid)`**（外部 kill）：先 `vm_terminate_others`，再按现有 kill 分支收尾
   （exit_code=0xFFFF、wake_parent 等）。注意：现有 `task_kill_pid` 在 `target` 是当前 task 时
   只设 `kill_pending`（下一 tick 由 task_exit 处理）；若当前线程杀自己的 leader（同组）需要特判，
   可对同组目标直接走强制清理或设置 leader 的 kill_pending 并等它处理。
3. **leader 正常退出而组里还有 join 僵尸**：`vm_terminate_others` 会连僵尸一起清，vm->refs 才能到 0。

leader 的 `task_free_frames` 最后的 `vm_put` 是最后一个引用 → `vm_free` 释放全部地址空间。

**系统整体**：`minios_wait` 只看 leader 的 `parent_pid`/DONE，不动 `task_wait_block`/`wake_parent` 的
查询逻辑（除了 `parent_pid` 仍按调用线程 tid 的语义照旧）。因此 Shell/Python 等外围不受影响。

### 7.4 与现有 kill / 信号 / STOP 的关系

- timer tick 里的 `kill_pending` → `task_exit(0xFFFF)`：对 leader 走 7.3 的"退出前清组"；
  对工作线程只是自己退出。`sig_pending & SIG_TERM_MASK` 同理（信号标志仍是每线程）。
- `task_stop_pid` / `task_bg_pid` 等操作单个 task（tid），v1 不做"停止整组"。
- `minios_kill(leader)` 的返回码保持 1；被 kill 的组，父进程 wait 得 0xFFFF（同现有）。

---

## 8. 与其它子系统的交互（v1 明确）

| 子系统 | v1 归属 | 线程行为 |
|---|---|---|
| 代码/data/堆/页表 | vm（共享） | 所有线程看到同一份；`brk` 任一增长立即可见 |
| 主线程栈（`stack_va/stack_pages`） | vm（leader） | 只 leader 用；worker 的栈用户自备 |
| fd 表 `fds` | task | 每线程独立（open 互不可见）；v2 可迁移成共享 |
| pipe / stdio 重定向 | task（上一轮引用计数不动） | 每线程独立；不继承 leader 的 pipe 段；继承 console_id |
| console_id | task | 新线程继承创建者；同窗口输出 |
| GUI canvas/窗口、modal stack | task | 每线程自己的 handle；GUI 按 task.pid 认 owner |
| 信号 / errno / FPU | task | 每线程独立 |
| 调度 | 全局 | 线程与进程同等调度（round-robin tick，`TIME_SLICE_TICKS=1`） |
| kmutex（核内） | task slot 记 owner | 退出时 `kmutex_release_task_all` 按线程释放（已有） |
| `task_release_io_owners`（net 等） | tid | 每线程释放自己的 TCP/IO 槽（已有） |
| `shared_ro_slots` | vm | `refs--` 在 `vm_free` 里做一次，不再每个 task 做 |
| `minios_get_console` / `getpid` | task / vm | getpid 返回 vm->pid；get_console 仍是线程的 console_id |

**不继承的 stdio**：创建线程时 `stdio_in_pipe/stdio_out_pipe/pipe_*_id/pipe_dup_*` 全 0。
若 leader 的 stdout 被重定向到 pipe，worker 的 `printf` 仍走 console（同一 console_id），不会写那个 pipe。
（v1 限制，写进文档；如要支持可后续加 "thread inherits pipe refs" 的 op。）

---

## 9. 安全与并发

- **IF=0 的临界区**：所有 sys_thread 操作、`task_exit`/`task_kill_pid` 都在中断门（IF=0）内执行；
  代码里若 `sched_yield`（join/wait 阻塞）之前必须完成状态修改，醒来后重查对象。
  内核上下文调用（如主循环 `task_reap_done`）中修改 task 状态也已有/需 `irq_save_flags` 保护。
- **用户指针校验**：`entry`、`exit_stub`、`stack`、`req`、`*status_out` 全部必须走
  `user_ptr_ok/user_ptr_writable`；`stack_top-16` 不得下溢（先检查 `stack_top >= USER_BASE+16`）。
- **同 vm 并发**：一个线程 `brk` 改共享页表时另一个线程可能正运行——单核 + 每个 syscall 原子
  （IF=0）保证只有一个 CPU 在改；`user_map_page` 的 `invlpg`/CR3 重载保证可见性
  （同 CR3 切线程会重新加载 CR3）。`brk` 的 `heap_pages` 只在 vm 里一份，无竞争。
- **释放与引用**：`vm_put` 只在 `task_free_frames` 里一次；`vm_free` 时无人再能访问该 vm。
  必须防双重 free：`tasks[t].vm=0` 后再 vm_put；`vm_pool` 槽清空。
- **fork/共享页表**不做；磁盘 DMA/内核映射都不受用户页表影响。
- **栈溢出**无 guard page，可能覆盖同 vm 的其它映射——v1 文档提示，调用者负责大小。
- **异常/缺页**：现有用户 fault 处理是否终止整组/单线程需实现时确认；v1 声明"沿用现有行为，
  不承诺把故障隔离到单线程"。

---

## 10. 测试计划（QEMU 实机，fixture + 驱动）

新增 `c/tests/sdk_fixtures/thread_test.c`（`THREAD.MEX`）与 `c/tests/thread_test.py`
（复用 `sdk_mex_test.py` 的 GuestSession/inject/guest_cmd 模式，注入私有软盘镜像；不改生产镜像）。

| # | 场景 | 期望 |
|---|---|---|
| T1 | 创建 1 个线程，线程写共享全局变量并返回 | join 成功、状态 0、改动可见 |
| T2 | 参数传递：arg=结构体指针 | 线程看到正确 arg |
| T3 | 4 线程 × C11 `atomic_fetch_add` 各 10000 次 | 总计 40000，无丢失 |
| T4 | join 阻塞：线程 sleep 100ms 后 `minios_thread_exit(42)` | join 阻塞 ≥ ~80ms，status=42 |
| T5 | 同步：两个线程用原子自旋锁交替写缓冲 + yield | 结果正确、无死锁 |
| T6 | 栈隔离：多线程各自局部变量/栈数组不被串改 | 各自正确 |
| T7 | 无效 CREATE：entry=0、stack 不可写/未对齐、flags≠0、req 野指针 | 返回 -1，无泄漏 |
| T8 | join 非法：自己、leader、未知 tid、重复 join | -1（EINVAL） |
| T9 | 200 次 create/join 循环后 sysinfo 的 free_frames | 差值 ≤ 16（允许噪声） |
| T10 | 线程退出时 malloc 的堆（共享 brk）增长可见 | 主线程/其它线程看到新分配地址 |
| T11 | 线程 A 打开文件，线程 B 用同 fd 号读 | B 失败（v1 每线程 fd）|
| T12 | leader 退出：worker 睡 60s；leader 返回后父 `minios_wait` | 父很快返回，workers 被杀，free_frames 不降 |
| T13 | `minios_kill(leader)`：带 worker 的进程 | 组全灭，wait 0xFFFF，无泄漏 |
| T14 | `kill(worker_tid)`：只杀 worker | leader 存活，join 得 0xFFFF |
| T15 | 线程里 `printf`（未重定向） | 输出到同一 console，不影响 leader → `[thread] ALL PASS` |
| T16 | 线程数达上限后 create | -1，已存在的线程仍正常 |
| T17 | task_list 能看到线程（名字/pid） | 可选项（不阻塞） |

**门禁**：`python c/build_c.py`（`MiniOS-C.img == 1,474,560 B`、`kernel.bin ≤ 262,144`、
`__bss_end < 0x400000`）、`tools/check_header_sync.py`、`tools/smoke_test.py`、
`sdk_mex_test.py`、`shell_mex_test.py`、`kernel_k9_test.py`、`pipe_refcount_test.py`、
新 `thread_test.py`，最后 CI。

**阶段 A 的验收**：只引入 vmspace（单线程行为不变），以上全部旧测试 + smoke 必须和改前一模一样；
在此之前不提交任何线程 syscall。这样把"大重构"和"新功能"的风险分开。

---

## 11. 实施顺序（每阶段单独提交）

| 阶段 | 内容 | 验收 |
|---|---|---|
| **A** | `struct vmspace` + 字段搬迁 + 110 处 helper 改按 vm；`task_free_frames` 拆分 `vm_free`/`vm_put`；单线程进程 `refs=1` | 所有现有测试（smoke/sdk/shell/k9/pipe/构建不变量 + CI）全过，行为不变 |
| **B** | `SYS_THREAD` CREATE/EXIT/JOIN/SELF；header 四处同步 + runtime wrapper + exit stub；`task_create_thread`；join 基础 | T1–T11、T15、T16 PASS；旧测试不回归 |
| **C** | leader 退出/`kill(leader)` 清组；`task_reap_done` joinable 回收规则；vm 引用归零/泄漏检查 | T12–T14、T9 PASS；kill 路径无回归；CI 绿 |
| **D** | 测试驱动 + CI 步骤 + 文档 status 更新；镜像仓 minicc 同步如动到 rt/src | 全部绿 |
| **E（后续）** | futex/等待队列、共享 fd 表、TLS、detach、guard page | 另立设计 |

预计改动面：`c/kernel.c` 为主（A 阶段约 150 处机械修改 + B/C 新增 ~250 行）；
`minios.h` ×2、`rt_syscall.h`、`builtin_inc.c`、`rt_minios.c` 各加几十行；新测试文件两个。
`kernel.bin` 余量约 78 KB（183,516 / 262,144），预计增加数 KB，安全但需每阶段实测。

---

## 12. 评审重点 / 未决问题

1. **fd/stdio/pipe 保持每线程独立**（不做 CLONE_FILES）是否可以接受？还是应该一步到位共享 fd 表？
   我倾向 v1 每线程，因为共享 fd 表会牵涉 fd offset 并发、pipe 引用计数跨线程与现有
   `pipe_release_task` 等，范围会爆炸。
2. **leader 退出语义**：工作线程调用现有 `exit()` 只结束自己（已声明偏离 POSIX）。
   是否需要支持"任何线程 exit_group"？v1 建议不支持（复杂度在 leader 状态改写与同步杀组）。
3. **线程栈由调用者提供**（不 kernel malloc、不 guard page）：是否接受？也考虑过内核按固定区间
   分配栈（需要新 mmap 类机制，v1 不做）。
4. **`SYS_THREAD=47` + op 在 EBX + req 结构体指针** 的 ABI 形式是否 OK；要不要拆成 4 个 syscall 号。
5. `join` 不允许 join leader（用 wait）；leader 退出前会清组（包括未 join 的僵尸）——是否接受
   未被 join 的线程在 leader 退出时"丢失"退出状态。
6. 是否需要 **v1 就带 futex 类等待**？没有它用户只能自旋 + yield（有定时片，可工作）。
7. vm 池 64 上限、每进程线程数上限（建议 16）是否合适；`EAGAIN` 是否新增 errno。
8. 现有 **u32 pid / `find_pid` 按 tid** 的假设下，`minios_get_console`/task_list 等是否要显示 tgid？
9. 页表 helper 改造涉及的文件/调用点（`gui.c`、`gui_damage` 工作树、`c/tests` 等是否也有直接操作 task 内存字段的代码）需要实现前 grep 确认。
