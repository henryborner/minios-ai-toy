# MiniOS 共享地址空间用户线程设计（v3，两轮独立评审后定稿）

状态：**设计 v3；阶段 A–D 已完成（CI 绿）；额外 ThreadLab demo 已加入**。日期：2026-12-30。基于 `v2-protected-c`
（代码基线 `2c70f6f`）。

> v1 经独立评审，发现 6 个 blocker（vm 引用计数与 join 冲突、强杀路径提前 FREE、同步清组会阻塞、
> worker 杀 leader 无安全路径、join 领取非原子 等）和一批 should-fix。v2 全部处理（§13）；
> v2 复审确认 6 个 blocker 全解，另提 9 条 should-fix/nit，v3 已吸收（§14）。本轮仍只做设计。

---

## 0. 一页摘要

- 在现有 Ring-3 task 模型上增加**线程**：多个可调度的 task 共享**同一份地址空间**（页表/code/data/heap），
  每个线程有自己的用户栈、内核栈、寄存器/FPU 上下文。
- 新对象 `struct vmspace` 接管现在 `struct task` 里所有内存字段，带引用计数；`task->vm` 指向它。
  现有不建线程的进程 = "只有一个线程的线程组"。
- 进程由 **leader 线程**代表：`minios_getpid()` 对所有线程返回 leader 的 tid；`minios_thread_self()`
  返回调用者自己的 tid。
- 新 syscall `SYS_THREAD = 47`（`EBX`=op，`ECX`/`EDX` 是参数；**syscall 表扩到 48**）：
  `CREATE / EXIT / JOIN / SELF`。
- 生命周期（v1 刻意简单）：
  - **leader 退出**（返回 main / `exit()` / 被 kill / 异常）＝ **整个线程组结束**：组内其它线程被
    标成 DONE（**异步**回收，不在退出路径里同步去 free）；
  - **工作线程退出只结束自己**：状态留给 `join`。
- **v1 只共享地址空间**。fd 表、pipe/stdio、console、GUI 窗口、信号、errno、FPU 仍是线程私有的
  （没有 CLONE_FILES）。用户线程栈由调用者提供（`malloc` 或静态数组），内核不映射新栈。
- **运行时库（MiniCC 的 libc/stdio/malloc/errno/atexit）不是线程安全的**——v1 明确不承诺。
  线程测试只用 `minios_*`、C11 原子、`minios_serial_write`；不要并发 `printf/malloc/errno`。
- v1 不提供 kernel mutex/futex；用户态用 C11 原子 + `minios_yield()` 自旋（futex 类原语列为后续）。
- 分四步：**A. 引入 vmspace（纯重构，不许改行为）→ B. create/exit/join → C. 组生命周期
  （leader 退出、kill、wait、回收）→ D. 测试与门禁**。

---

## 1. 现状（代码基线 `2c70f6f`）

### 1.1 每个 task 自带一整套地址空间

`struct task`（`c/kernel.c`）直接包含（节选）：

```c
u32 cr3;  u64 *pd;  u32 pd_phys;          /* PAE 页表根，每 task 一份 */
u16 code_pages, code_ro_pages;
u32 code_phys, heap_phys;
u32 stack_va;  u32 heap_pages;
u8  shared_ro;                            /* shared_ro_slots 的下标 + 1 */
```

内存 helper 全以 **slot** 为参数、读写 `tasks[slot].pd`：
`user_pte_ptr / user_pte_get / user_ensure_table / user_map_page / user_unmap_page /
user_maybe_free_table / free_user_range / user_free_tables / task_fill_pd`。
用户指针校验 `user_page_present / user_page_writable / user_ptr_ok / user_ptr_writable / user_str_ok`
与 `task_brk` 默认"**当前 task 的 pd**"（`current_task`）。
`task_create`（≤4 KiB 小映像）与 `task_create_big_ex`（MEX/UMP1，20 MB 窗口）各自分配 code、stack、
heap、`pd`。

调度器 `sched_switch` 切换时：

```c
tss.esp0 = tasks[next].kstack_top;   set_cr3(tasks[next].cr3);
fsave / frstor  tasks[slot].fpu;      /* FPU 已经在 task 里，天然每线程一份 */
swtch(&tasks[prev].kesp, tasks[next].kesp);
```

`swtch` / `task_first_entry`（`c/sched.asm`）：新 task 首帧在其内核栈顶端，`task_first_entry` 执行
`popa; iretd`，**通用寄存器 + EIP/CS/EFLAGS/ESP/SS 的初始值都能由内核直接布置**
（`task_init_kernel_context` + 13 dword frame），见 §5.3 的逐项定义。

### 1.2 生命周期（现状，关键点）

- `task_alloc_slot` / `task_tables_grow`（初始 `TASK_INIT_CAP=16`，满则翻倍）；状态
  `TASK_FREE/READY/RUNNING/DONE/BLOCKED/STOPPED`；`TIME_SLICE_TICKS=1`（10 ms tick），抢占式。
- `task_exit(status)`（`sys_exit_now` / `sys_exit_code` / 定时片 kill_pending / 异常处理都会调）：
  `adopt_children` → `pipe_release_task` → `task_release_io_owners` → 写 exit_code、state=DONE、
  `wake_parent` → `set_cr3(sched_safe_pdpt)` → `gui_canvas_release_owner(pid)` → 死循环等切走。
- 主循环 `task_reap_done`：`TASK_DONE && reap_pending && !freeing` → `task_free_frames`；随后
  `parent_pid==0 && frames_freed` 的 DONE 槽直接标 `TASK_FREE`。
- `task_free_frames` **包办所有事**：kmutex 释放、FAT32 fd flush（`kernel_ata_lock()`，**可能睡眠**）、
  pipe 释放、`shared_ro` 计数、code 页、stack、heap、整张用户页表、pd、kstack、fds 页。
- `task_wait_block`（`minios_wait`）：按 `parent_pid == 当前 tid` 找子 task；`wake_parent` 按 parent
  pid 找等待者；`adopt_children` 清 parent_pid。
- `task_kill_pid`：非当前目标**同步** `task_free_frames(target)` + DONE + `wake_parent`；
  target==current 设 `kill_pending`，timer 里 `task_exit(0xFFFF)`。
- `sys_proc_ctl`：op0 kill、op3 getpid（`tasks[current].pid`）、op4 get_console。
- `syscall_handler` 只派发 `number < 47`；`k_syscalls[47]` 下标 0..46 —— **47 目前不存在**。

### 1.3 同步原语 / 运行库现状

- **没有用户可见 mutex/cond/sem/futex 系统调用**。`kmutex_t` 只在核内；`minios.h` 没有相关 API。
  （`ui-runtime-v2-design` 中的 `SYS_SYNC` 是设想，未实现；23 号 syscall 实际是文件系统 sync。）
- MiniCC 有 C11 原子/CAS，可写 `atomic_flag` 自旋锁 + `minios_yield()`。
- 没有 `mmap`：用户内存 = 映像 + 固定主栈（`BIG_USER_STACK` 64 页 = 256 KB）+ `brk` 堆
  （`HEAP_VIRT_BASE=0x1A00000`，`HEAP_VIRT_MAX` 128 MB）。
- **MiniCC 运行库不是线程安全的**：`rt_malloc.c` 的分配器（全局 freelist/brk）、`rt_libc.c` 的
  C `errno` 全局、`rt_stdio.c` 的 `stdout` 与缓冲、`atexit` 列表都是全局。内核的 `task.last_errno`
  （`minios_last_errno()` 读的那个）才是每线程的。

---

## 2. 目标 / 非目标

**目标**

- G1 线程共享调用者的**全部**用户内存（code/data/heap/页表）：同一张 `pd`。
- G2 每线程独立用户栈 + 内核栈 + 寄存器/FPU 上下文，沿用现有抢占式调度。
- G3 线程退出有状态；`join` 只成功一次；未 join 的僵尸不丢失、不泄漏；线程退出不影响其它线程。
- G4 线程组生命周期正确：leader 退出 / 组被 kill → 整组结束；`minios_wait` 的进程级语义不变；
  无页/页表/槽/引用泄漏。
- G5 现有测试（smoke/sdk/shell/k9/pipe_refcount…）与系统行为不变——阶段 A 验证。
- G6 `sdk/include/minios.h`、`c/minicc/rt/include/minios.h`（逐字节一致）、`c/minicc/rt/rt_syscall.h`、
  `c/minicc/src/builtin_inc.c` 同步（`tools/check_header_sync.py`）。

**非目标（v1 不做）**

- ❌ 共享 fd 表 / pipe / stdio / console / 信号 / errno / GUI 窗口（仍每线程私有）。
- ❌ 完整 POSIX clone/fork、pthread、TLS（`__thread`）。
- ❌ futex / kernel mutex / cond / 线程优先级 / detach / 取消。
- ❌ SMP（MiniOS 单核）。
- ❌ 自动分配线程栈、guard page。
- ❌ 让运行库（malloc/printf/errno/atexit）变线程安全。
- ❌ 组级 STOP/CONT（v1 的 stop/cont 仍是单 tid 操作，见 §8）。

---

## 3. 术语和可见语义

| 概念 | 含义 |
|---|---|
| **进程 / 线程组** | 一次 spawn/exec 产生的执行实体；由 leader 线程的 tid 标识。 |
| **leader 线程** | 创建该组时的初始 task：`joinable == 0`、`pid == vm->pid`。 |
| **工作线程** | `SYS_THREAD CREATE` 新建的 task：`joinable == 1`、`parent_pid == 0`。 |
| **tid** | 线程 id = 现有 `task.pid`（`next_pid++`，唯一不复用）。 |
| **进程号** | leader 的 tid；`minios_getpid()` 返回它（同组各线程相同）；`minios_thread_self()` 返回 tid。 |

**v1 关键语义**

1. **`exit()` / `sys_exit_now` / `sys_exit_code`**：
   - 调用于 **leader**（`joinable==0`）：结束整个组（先 abandon 其它线程，再按现有 `task_exit`
     收尾，`exit_code=status`，`wake_parent` 照旧）。
   - 调用于 **工作线程**（`joinable==1`）：**只结束该线程**（等同 `SYS_THREAD EXIT`）。这是对 POSIX
     的已声明偏差；运行库的 `exit()` 还会先跑全局 atexit/flush（非线程安全），所以**线程请直接返回或
     调 `minios_thread_exit`**，不要调 libc `exit()`。
   - 例外：工作线程自己 `kill` 自己（`target==current`）→ `kill_pending`；timer 看到后调
     `task_exit(0xFFFF)` → 只自己退出（join 得 0xFFFF）。
2. **`minios_kill(tid)`**（v1 规则，明确）：以 leader/self/worker 三分
   - tid 是外部进程的 leader（`joinable==0`）→ **整组被杀**（所有成员标 DONE，leader 的
     `exit_code=0xFFFF` 并 `wake_parent`）。单线程进程同样是这条路径（等价于现有 kill，只是改为异步回收）。
   - tid 是外部进程的 worker（`joinable==1`）→ **只杀该线程**；join 者得 0xFFFF。
   - 调用者是同组 worker 且目标是自己的 leader → **拒绝，返回 0**（v1：避免"worker 杀 leader"
     在返回用户态与标自己 DONE 之间的危机，见 §7.4）。
   - 调用者同组 worker 杀另一个 worker / leader 杀 worker → 允许（单个）。
   - `target == current` → 保持现在的 `kill_pending=1`、返回 2。
3. **`minios_wait(pid)` 不改**：父进程按 `parent_pid` 找子进程（= 子进程的 leader task）；
   `parent_pid` 仍记**调用 spawn 的线程 tid**。leader 退出前已经 abandon 其它线程，所以 wait 看到
   leader DONE 时组已终止。（线程自己 spawn 的子进程归该线程的 tid；线程退出时
   `adopt_children` 使其成孤儿，主线程不会自动接管——沿用现有语义。）
4. **join**：只能 join 同 `vm`、`joinable==1`、尚未被 join 的线程；不能 join leader 或自己，不能重复。
5. **入口函数返回值 = 线程退出状态**：`int entry(void *arg)`；返回即 `thread_exit(retval)`；
   需要中途退出调 `minios_thread_exit(status)`（noreturn）。
6. 新线程 `console_id` 继承创建者；其余 stdio/pipe 字段 0（不继承 leader 的管道重定向）。
7. `minios_getpid()` 同组一致；普通进程不变。`minios_get_console()` 仍是该线程的 console_id。

---

## 4. 数据模型

### 4.1 `struct vmspace`（引用计数；到 0 才释放）

```c
struct vmspace {
    u16 refs;                  /* 仍指向它的 task 槽数（live + blocked + DONE 僵尸） */
    u8  shared_ro;             /* shared_ro_slots 下标+1（原 task.shared_ro 搬来） */
    u64 *pd;                   /* PAE PD（2 个低内存页：PD + PDPT） */
    u32 pd_phys;
    u32 cr3;                   /* 调度器 sched_switch 用 */
    u32 code_phys;             /* 小映像单一 code 页 */
    u16 code_pages;            /* 大映像页数 */
    u16 code_ro_pages;
    u32 stack_va;              /* leader 的主栈（0x401000 或 BIG_USER_STACK） */
    u16 stack_pages;
    u16 pad;
    u32 heap_pages;            /* brk 堆页数 */
    u32 pid;                   /* 组号 = leader tid */
};
```

`vmspace` 不是固定池：`vm_alloc()` 用 `kernel_alloc_pages_zero(1)` 从内核页分配器动态取 **1 页**
（零初始化）当对象，`vm_put_slot()` 在最后一个引用归零、释放完内部资源后再用
`kernel_free_pages_ptr(vm, 1)` 还掉这一页。**地址空间数量只受可用内存限制**，没有 64 个的固定上限。
（初版设计曾用 `#define VM_MAX 64` 的静态 `vm_pool`，评审后我认为可以接受；用户指出"应该按内存而定"
后已改成动态分配。每活一个地址空间多 1 页内核簿记开销。）

**从 `struct task` 搬走**（不再留在 task）：
`cr3, pd, pd_phys, code_phys, stack_phys, stack_va, heap_phys, code_pages, code_ro_pages,
stack_pages, heap_pages, shared_ro`。
`struct task` 增加：

```c
struct vmspace *vm;      /* 从创建到"槽退休"一直有效；退休时清 0 */
u8 joinable;             /* 工作线程=1；leader(普通进程)=0 */
u8 join_taken;           /* 退出状态已被 join 领走 */
u32 join_tid;            /* 作为 joiner 时正在等的目标 tid（0=没有） */
```

**引用不变式**：`vm->refs == #{ t : tasks[t].state != TASK_FREE && tasks[t].vm == vm }`。
- 新 task 绑定 vm（lead 创建 / 工作线程创建）时 `refs++`。
- **唯一**的 `vm_put` 点是 `task_retire_slot(t)`：把槽真正变 `TASK_FREE` 的地方（见 4.2）。
- **`task_free_frames` 不 vm_put、不清 `task.vm`，也不释放任何地址空间对象**（它只处理线程自己的东西：
  kstack、fds 页、kmutex/pipe/IO 释放等）。`vm` 要一直有效到槽被退休，因为：
  - 已退出但未 join 的 DONE 僵尸仍属于该 vm（join 要验证 `tasks[tid].vm == caller.vm`）；
  - leader 退出后其它线程/僵尸可能还挂着（`vm_abandon_others` 要能找到它们）；
  - 这也统一了"僵尸的退出状态还活着时 vm 不能先没"的生命周期。
- `vm_put(vm)`（在 `task_retire_slot` 内、IF=0 下）：`refs--`；到 0 → `vm_free(vm)`。

`vm_free(vm)` 做现在 `task_free_frames` 里**所有与地址空间有关**的事：
- 释放 code 页 / `shared_ro_slots[...].refs--`（全部引用一次做，不再按线程）；
- 释放 leader 主栈、heap；
- 遍历用户页表释放 PTE 页/物理页（`user_free_tables` 等价逻辑）、释放 `pd` 的两页；
- 释放 vmspace 对象自己占的那 1 页（`kernel_free_pages_ptr(vm,1)`；task0 的静态 `vm0` 不释放）。
> **worker 的栈是用户提供的**（静态数组/heap 内存），不是单独的内核映射，vm_free 不单独释放它。

`task0`（内核假任务）不是用户线程：给它一个静态 `static struct vmspace vm0`（`pd = sched_safe_pd0`、
`cr3 = sched_safe_pdpt`、`refs` 固定、永不 vm_put），`sched_init_task0` 里 `tasks[0].vm=&vm0`；
`user_page_present` 等在 `current_task==0` 时走 vm0，不能因 NULL 崩。

### 4.2 槽退休 `task_retire_slot(t)`（**唯一**把 state 置 FREE 的入口，IF=0 下）

```c
/* 前置：state==TASK_DONE && frames_freed && !freeing && parent_pid==0 &&
         !(joinable && !join_taken) */
static void task_retire_slot(int t) {
    struct vmspace *vm = tasks[t].vm;
    tasks[t].state = TASK_FREE;
    tasks[t].reap_pending = 0; tasks[t].frames_freed = 0;
    tasks[t].joinable = 0; tasks[t].join_taken = 0; tasks[t].join_tid = 0;
    tasks[t].vm = 0;
    vm_put(vm);              /* refs--; 到 0 vm_free(vm)（只做位图/页释放，不睡眠） */
}
```

- 把全文件所有 `state = TASK_FREE`（当前约 27 处）区分两类：
  - 对"已经完整创建、正常 DONE"的槽 → `task_retire_slot`；
  - 对 **spawn/kernel_spawn 失败路径**上的"新生任务"（非 DONE、`frames_freed==0`、可能只初始化了
    一半）→ 新增 `task_abort_newborn(t)`：`task_free_frames(t)`（现函数逐项判空）→ `vm_put`/清 `vm`
    → `state=TASK_FREE`。不要拿 `task_retire_slot` 的前置条件去套它们（谓词不成立、会漏）。
  - 只要绑定了 vm 就必须 vm_put 恰好一次（创建失败且 vm 还没绑定的槽只清状态）。
- `task_alloc_slot` **只复用 `TASK_FREE` 槽**；删除现在的第二条"DONE + frames_freed + !reap_pending
  也复用"的捷径（它会绕过 retire/vm_put，或让未 join 僵尸的槽被抢走）。要复用 DONE 槽必须先在
  reaper/retire 路径把它正式退休。
- `task_reap_done`：对 `DONE && reap_pending && !freeing`：
  若 `!frames_freed` 先 `task_free_frames(t)`（不 vm_put）；然后 **清 `reap_pending=0`**（否则
  `task0_wanted` 每秒都会被唤醒）；若满足下面的 `task_can_retire(t)` 就 `task_retire_slot(t)`，
  否则留在 DONE（可 join 的僵尸，或等父 wait 的 leader 僵尸）。
- **未被 wait 的 leader 僵尸不得长期占住地址空间**（阶段 A 行为不变的要求）：reaper 对
  `task_free_frames` 已完成、`task_can_retire==0` **且 `joinable==0`** 的 task 调用
  `task_drop_vm(t)`：在 IF=0 下 `vm=tasks[t].vm; tasks[t].vm=0; vm_put(vm)`。它只留下 DONE 槽 +
  `exit_code` 给父进程 wait（wait 不需要 vm）。`task_retire_slot` 对 `vm==0` 安全（跳过 vm_put）。
  **worker 僵尸不能 drop**（join 要验证 `tasks[tid].vm == caller.vm`、abandon 要找到它）。
  `task_drop_vm` 让"父没 wait 的子进程"照旧在 frame 回收时释放 20 MB 映像/heap。
- **`task_can_retire(t)` 谓词集中式**（reaper、kill、wait、wake_parent、join 共用）：

```c
static int task_can_retire(int t) {
    return tasks[t].state == TASK_DONE && tasks[t].frames_freed &&
           !tasks[t].freeing && tasks[t].parent_pid == 0 &&
           !(tasks[t].joinable && !tasks[t].join_taken);
}
```

  `wake_parent`（送完状态后对 `frames_freed` 的子槽）、`task_wait_block`（收割后）等现有直接
  `state=FREE` 的地方都改 `task_retire_slot`；**joinable 且未 join_taken 的工作线程一律不得自动
  FREE**（即使 `task_kill_pid` 杀了它也一样——见 §7.4）。
- **`task_wait_block` 的 DONE 收割分支必须先把 `tasks[child].parent_pid=0`**（现有代码没清零，
  以前直接置 FREE 所以没暴露）：否则 `task_can_retire` 因 `parent_pid!=0` 永远为假 →
  槽和 vm 泄漏、同一个 wait 反复返回同一状态。`wake_parent` 送状态时本就会把 child.parent_pid
  清 0，这条只补 wait 自己收割的路径。
- 任何 `vm_put` / vm 枚举都在 IF=0 里做完整的"指针清空 + refs 变更"；`vm_free` 不在被抢占点中等锁。
- **task_create / task_create_big_ex / 线程创建失败路径**：vm 在分配完就绑给 task（refs=1），这样后面
  任意失败走 `task_retire_slot`→vm_put 即可释放，不会因为"末尾才绑定"而漏掉 vm/shared_ro。

### 4.3 仍属于 task（线程私有）的字段

`esp, kesp, tf, kstack, kstack_pages, kstack_top, state, name, pid, parent_pid, waiting_pid,
wait_*(sleep/pipe/canvas/fdc/kbd/mutex), wait_status, exit_code, cpu_ticks, canvas_handle,
modal_stack/modal_depth, console_id, reap_pending, stop_prev_state, kill_pending, sig_pending,
sig_ignored, frames_freed, freeing, stdio_*/pipe_*/pipe_dup_*, bg, is_shell, esc_*, last_errno,
fpu[108]`，加上面的 `vm/joinable/join_taken/join_tid`。所以：
- 每线程自己的 FPU（x87 `fsave/frstor`；**XMM/MXCSR 不保存**——现有调度器就这样，v1 沿用，注明）、
  errno（内核 `last_errno`；C errno 是全局的，不在承诺内）、信号标志、fd 表（独立 4 KB 页，零初始化）、
  pipe 引用（刚做的引用计数完全不动）、canvas/窗口（GUI 仍按 `task.pid` 认 owner）。
- 工作线程创建时按 `task_create_big_ex` 尾部**逐字段**初始化：state=READY、`pid=next_pid++`、
  parent_pid=0、`joinable=1`、join_taken=0、join_tid=0、freeing=0、`console_id = tasks[current].console_id`
  （**不是** `gui_focused_console()`）、pipe/dup/stdio 全 0、`fpu_task_default`、name=leader 名字截断；
  **不要设置全局 `last_created_slot`**（现有 spawn 路径会读它，线程创建绝不能污染）。
- 线程的 `name` 可以和 leader 相同（task_list 显示为多行）；`sys_sysinfo.tasks` 会把线程算作多个任务
  （记录在文档，v1 不改计数语义）。

### 4.4 内存 helper 改参数（阶段 A 的机械清单）

改为按 vm：`user_pte_ptr / user_pte_get / user_ensure_table / user_map_page / user_unmap_page /
user_maybe_free_table / free_user_range / user_free_tables / task_fill_pd`；
`task_brk()` → `vm_brk(current_task.vm, addr)`；`user_ptr_ok/user_ptr_writable/user_page_present`
仍按 `tasks[current_task].vm`。
`sched_switch` 读 `tasks[next].vm->cr3`。`user_map_page/user_unmap_page/user_maybe_free_table` 里现在
"`slot == current_task` 才 invlpg" 的判断改成"**这个 vm 就是当前加载的 vm**"
（`vm == tasks[current_task].vm`，task0 用 vm0）——因为线程共享一张表。
必须一起改的**直接字段使用者**（全文件 grep；c/kernel.c 之外没有直接访问这些字段的代码）：
- `task_ps` / `kernel_task_snapshot`（pages 字段）——线程不能把共享页重复算；leader 行显示
  `vm->code_pages+stack_pages+heap_pages`，worker 行显示 0（或同值但只算一次），并仍显示各自 tid/name；
- `task_create_staged`（读 stack_va/stack_pages）、`sched_init_task0`（vm0）、
  `task_clear_all` / `switch_task` 等现存未用函数（编译必须先修或删）；
- `task_create` / `task_create_big_ex` / `task_free_frames` 的字段搬迁；
- `user_page_present/user_page_writable` 的 current vm 取值。
预期 110 处左右的机械改动；阶段 A 必须全量旧测试通过后才可进入 B。

---

## 5. 新系统调用与用户 API

### 5.1 `SYS_THREAD = 47`（EAX=47；EBX=`a1`=op，ECX=`a2`，EDX=`a3`）

**必须同时**：`k_syscalls[47]` → `k_syscalls[48]` 并把新项放在下标 47；`syscall_handler` 的
`number < 47u` → `< 48u`；`rt_syscall.h` 的 `SYS_THREAD 47`。

| op | 名 | 参数 | 返回 |
|---:|---|---|---|
| 0 | CREATE | `a2 = ptr to struct minios_thread_req` | tid>0；失败 -1（EINVAL/EFAULT/ENOMEM） |
| 1 | EXIT | `a2=status` | 不返回 |
| 2 | JOIN | `a2=tid; a3=(u32 *)status_out 或 0` | 0 成功；-1（EINVAL/EFAULT） |
| 3 | SELF | — | 调用者 tid（>0） |

`v1` 不定义 ECHILD/EAGAIN 等新 errno；无效 tid/重复 join 用 `K_EINVAL`，坏指针 `K_EFAULT`，
内存/槽不足 `K_ENOMEM`。注意 `syscall_handler` 每次调用先清 `task.last_errno`；C `errno` 是另一套
（运行库全局，非线程安全），线程 API 的错误码以**返回值**为准。

`struct minios_thread_req`（`minios.h` 两处 + `builtin_inc.c` 同步）：

```c
struct minios_thread_req {
    uint32_t entry;        /* int entry(void *arg)；返回 → 线程退出状态=返回值 */
    uint32_t arg;
    uint32_t stack_top;    /* 调用者给的栈顶（16 字节对齐）；内核不改写它，见 5.3 */
    uint32_t trampoline;   /* 运行库 __rt_thread_start 的地址，见 5.3 */
    uint32_t flags;        /* v1 必须 0 */
};
```

**CREATE 校验**（对用户内存用 `user_ptr_ok/user_ptr_writable`）：
- `req` 指针在可读用户区；`flags==0`；
- `entry` 非 0、在 `[USER_BASE, USER_END)` 且所在页 present；
- `trampoline` 同样 present；
- `stack_top` 16 字节对齐且 `stack_top >= USER_BASE + 32`、**`[stack_top-32, stack_top)` 可写**
  （trampoline 实际用 `sub esp,12; push ecx; call` = 20 字节，留 32 字节余量；更大栈由调用者保证）；
- 调用者必须是用户 task 且 `tasks[current].vm != 0`；
- **不设固定的每进程线程上限**：线程数只受可用内存和 task 表限制（`task_alloc_slot` 满时
  `task_tables_grow` 扩容）；只对 u16 的 `vm->refs` 加防回绕检查（接近 0xFFFF 时返回 ENOMEM）。
- 创建成功后新线程 `vm->refs++`；任何失败路径不得留下 refs/槽。

### 5.2 用户库 API（`minios.h` + `rt_minios.c`）

```c
int  minios_thread_create(int (*entry)(void *), void *arg, void *stack_top);
int  minios_thread_join(int tid, int *status);   /* 0 成功；*status 可为 NULL */
void minios_thread_exit(int status);            /* noreturn */
int  minios_thread_self(void);
```

- `minios_thread_create` 组装 req，`trampoline=(uint32_t)&__rt_thread_start`，返回 `SYS_THREAD CREATE` 值。
- 例：

```c
static char wstack[16384] __attribute__((aligned(16)));
int tid = minios_thread_create(worker, &ctx, wstack + sizeof wstack);
...
int st; minios_thread_join(tid, &st);
```

- 线程栈大小/生命周期由调用者负责；内核不自动 malloc/映射、不设 guard page。
- `minios_thread_exit` 直接发 `SYS_THREAD EXIT`，不返回。
- C 运行库线程不安全（§8）——测试和 v1 的线程函数只用 `minios_*` + 原子 + `minios_serial_write`。

### 5.3 初始上下文与 `__rt_thread_start`（解决栈对齐）

`task_first_entry` 先 `popa` 再 `iretd`。`popa` 的弹出顺序是
`EDI, ESI, EBP, ESP(忽略), EBX, EDX, ECX, EAX`，所以 13-dword frame 中：

| frame 下标 | 值 |
|---|---|
| 0..2 | EDI=ESI=EBP=0 |
| 3 | ESP(popa 忽略)=0 |
| 4 | EBX=0 |
| 5 | **EDX = entry** |
| 6 | **ECX = arg** |
| 7 | EAX=0 |
| 8 | **EIP = trampoline** |
| 9 | CS = 0x1B |
| 10 | EFLAGS = 0x202 |
| 11 | **ESP = stack_top（16 字节对齐）** |
| 12 | SS = 0x23 |

`__rt_thread_start` 是运行库的 asm 片段（加进 **full 与 slim 都链接**的 runtime 汇编，
如 `rt_start.asm` 或新 `.asm`；C 侧 `extern void __rt_thread_start(void);`）：

```asm
__rt_thread_start:        ; EDX=entry, ECX=arg, ESP=stack_top (16-aligned)
    and esp, -16
    sub esp, 12
    push ecx              ; arg
    call edx              ; entry(arg) 的返回值在 EAX
    mov ecx, eax          ; status -> a2
    mov ebx, 1            ; op EXIT
    mov eax, 47           ; SYS_THREAD
    int 0x80
.hang: jmp .hang          ; CPL3 不能执行 hlt（#GP）；EXIT 正常不返回
```

- `call edx` 之前 ESP 16 字节对齐 → `entry` 入口符合 i386 SysV 的 16 字节调用约定（`ESP ≡ 12 mod 16`），
  对 Clang `-m32` 生成的 `movaps` 也安全；MiniCC 代码当然也没问题。
- 入口返回后 EAX 即 `entry` 的 int 返回值，被送到 `SYS_THREAD EXIT`。`minios_thread_exit(status)`
  走同一个 syscall（直接；不经过 trampoline）。
- 内核**不写**用户栈（校验 `[stack_top-32, stack_top)` 可写只为了保证 trampoline 的
  `push`/`call` 有地方可用）。（v1 不再"内核压 [top-8]/[top-4]"；由 trampoline 负责布置调用帧。）
- `SYS_THREAD EXIT` 只读 `a2`（ECX）；trampoline 到 EXIT 时 `EDX` 仍是 entry（a3≠0），处理程序
  必须忽略 a3，不能要求它为零。
- 初始 `kstack`：复用现有 2 页方案（`task_init_kernel_context`），`kstack_top`、`tss.esp0` 同普通 task。
- 首个调度：`sched_switch` 设 `tss.esp0=kstack_top`、`set_cr3(tasks[next].vm->cr3)`。

---

## 6. 创建流程（内核伪代码）

```c
int sys_thread_create_from_user(struct minios_thread_req *ureq) {
    if (current_task <= 0 || !tasks[current_task].vm) return -1;
    copy req; validate entry / trampoline / stack_top / flags;   /* §5.1 */
    vm = tasks[current_task].vm;
    if (vm->refs >= 0xFFFFu) return -1;   /* u16 guard; no fixed thread cap */
    slot = task_alloc_slot();  if (slot < 0) return -1;
    if (!task_alloc_thread_kstack(slot)) { free; return -1; }   /* 仅 kstack + 本线程 fds 页 */
    init per-thread fields (§4.3), state=READY, joinable=1, pid=next_pid++,
         parent_pid=0, console_id=creator.console_id, fpu_task_default(...);
    tasks[slot].vm = vm; vm->refs++;          /* 先绑定；失败由 retire/vm_put 释放 */
    build 13-dword frame(§5.3) at kstack top; task_init_kernel_context(slot, frame);
    tasks[slot].kstack_top = top;
    return tasks[slot].pid;                   /* 不修改 last_created_slot */
}
```

- 新线程**不调用** `task_fill_pd` / `user_map_page` / `task_brk`；没有自己的页表。
- `task_alloc_runtime` 拆成 `task_alloc_kstack` + `fds` 页两部分；线程只分配自己那一份 4 KB fds 页
  （每线程 fd 表独立）和 kstack。
- `task_alloc_slot`/`task_tables_grow` 可能重新分配 `tasks` 数组；**不要跨 `sched_yield` 缓存
  `struct task *`/`struct vmspace *`？** vm 是独立对象不会动；tasks 的指针要每次重新 `tasks[slot]`
  访问（或局部 slot 索引）。

---

## 7. 退出、join 与线程组生命周期

### 7.1 工作线程退出（`SYS_THREAD EXIT` / 工作线程返回 / 工作线程 `exit()`）

复用现有 `task_exit` 的收尾（分支处理）。步骤：

1. `adopt_children(me)`；`pipe_release_task(me)`；`task_release_io_owners(pid)`；
   `gui_canvas_release_owner(pid)`；写 `exit_code=status`、`state=DONE`、`reap_pending=1`、`frames_freed=0`。
2. `wake_parent`（parent_pid=0，本是 no-op）；**`thread_wake_joiners(me)`**：
   扫所有 task，`state==TASK_BLOCKED && join_tid==我的 tid` → `state=READY`。
3. `set_cr3(sched_safe_pdpt)` 后进入现有死循环等切走。
4. 主循环 reaper：`task_free_frames(me)`（只放 kstack/fds/kmutex/pipe 等；**不 vm_put**），
   清 `reap_pending`；若 `task_can_retire(me)`（`joinable && !join_taken` 为假）→ `task_retire_slot`；
   否则保留 DONE 僵尸（`exit_code` 还在）等 join。
5. `join_taken` 之前该槽**不能**被 `task_alloc_slot` 复用（§4.2 已删除 DONE 复用捷径、谓词也堵住）。

### 7.2 join

`sys_thread_join(tid, status_out)`：

1. **入口先快速验证**：若 `status_out!=0` 必须 `user_ptr_writable(status_out,4)`，否则 -1 EFAULT。
2. 循环（每轮在 IF=0 下取快照）：
   - `t = find_pid(tid)`；要求存在、`tasks[t].joinable`、`!join_taken`、`tasks[t].vm == caller.vm`、
     `t != current_task`；否则返回 -1 EINVAL。（caller 没有 vm / 无效也 -1。）
   - 若 `tasks[t].state == TASK_DONE`：**在同一次 IF=0 临界区**里依次做：(a) 再验一遍
     `status_out` 可写（兄弟线程可能在 join 阻塞期间用 `brk` 缩了堆，入口那次的验证已过期）；
     失败就返回 -1 EFAULT 且**不**设 `join_taken`；(b) 设 `join_taken=1`、快照
     `status=exit_code`；(c) 若 `status_out!=0` **立即**写 `*status_out=status`（此后才可能睡眠）。
     这样保证：两个 joiner 只有一个成功；校验→领取→写出之间不会被另一个线程改页表；写失败不会
     吃掉退出状态。
   - 否则：`tasks[current].join_tid = tid; state=TASK_BLOCKED; sched_yield();` 醒来后清 join_tid，
     回到循环顶（重查：目标可能已被杀/被 leader 退出 abandon → 返回 -1）。
3. 收集者拿到 `join_taken` 之后：若目标还 `!frames_freed`/`freeing` → 等 `freeing` 并
   `task_free_frames(t)`（可睡眠，已有 join_taken 保护）。**醒来后必须重新读 `tasks[t].state`**：
   - 若已是 `TASK_FREE`：task0 的 reaper 已趁 `join_taken==1` 把槽退休了 → **不要再 retire**
     （否则 double vm_put / double free）；直接返回 0（状态早已写出）。
   - 若仍是 `TASK_DONE` 且 `task_can_retire(t)` 为真：在 IF=0 里 `task_retire_slot(t)`；
   - 其余（`freeing` 中等）留给 reaper。返回 0。
4. 第二个等待者醒来看到 `join_taken` 或目标 FREE → -1 EINVAL。
5. 目标被杀（`task_mark_dead`，exit_code=0xFFFF）也可以 join → status=0xFFFF。

### 7.3 leader 退出 = 整组结束（**异步**：只标 DONE，不同步 free）

**新原则**：任何"让另一个 task 立刻死"的操作都**不能**在 syscall/timer/异常上下文里同步调用
`task_free_frames`——它会 `kernel_ata_lock`（`kmutex_lock` → `sched_block_current` → 切走），
也可能因为目标 `freeing==1` 而静默返回。统一改为 **标 DONE（deferred）+ 主循环 reaper 回收**。

`task_mark_dead(int t, u32 status)`（调用者必须 IF=0，且 t != current_task）：

- `state==FREE` → return；`state==DONE` → 若 `joinable && !join_taken` 则置 `joinable=0`
  **并把 `reap_pending=1`**（reaper 只处理 `DONE && reap_pending`；不设就会永远漏掉这个已
  `reap_pending=0` 的僵尸）；return（保留已有 exit_code；组退出时调用方也会清零 joinable）。
- 否则：`state=TASK_DONE; exit_code=status; reap_pending=1; frames_freed=0; kill_pending=0;`
  `thread_wake_joiners(t)`（若 joinable）；若 t 是 leader（`joinable==0`）→ `wake_parent(t)`。
  **不调用 `task_free_frames`，不切走，不睡眠**。
- 该线程的其它 exit 收尾（`adopt_children`、`task_release_io_owners`、`gui_canvas_release_owner`、
  `pipe_release_task`（与 free_frames 重复幂等）、console prompt）放进 `task_finish_dead(t)`：
  - `task_exit` 原本同步做的这些，继续在它自己的路径调用（对 current 已做过）；
  - 对 `task_mark_dead` 的线程，由 reaper 在下一次 `task_reap_done` 里调用 `task_finish_dead(t)`
    （**幂等**；在做 `task_free_frames` 之前），然后再 `task_free_frames`。为此加一个 `u8
    deferred_exit` 标志（或直接依赖幂等）来区分"还没跑过收尾"的情况。
  - reaper 所在的 kernel 主循环（task 0，IF=1）可以睡眠等锁，是安全上下文。

`vm_abandon_others(struct vmspace *vm, int except_slot)`（IF=0）：

- 对每个 `t != except_slot && tasks[t].vm == vm`：
  - `state==FREE` → 跳过；
  - `state==DONE`（僵尸）：置 `joinable=0`（被放弃）**并置 `reap_pending=1`**（否则若它先前已被
    reap 过（`reap_pending=0`），reaper 再也不会看它 → 槽/引用泄漏）；由 reaper 下次回收（不改 state）。
    若此时已经 `frames_freed && task_can_retire(t)`，也可以当场 `task_retire_slot`（IF=0）。
  - 否则 `task_mark_dead(t, 0xFFFF)` 并（若 joinable）置 `joinable=0`——被放弃的 worker 状态不再可 join。
- 让它们都不会再被调度（DONE），**但不释放任何帧**；`vm->refs` 仍然是所有任务槽的数量，
  各线程的帧/槽稍后由 reaper/retire 释放，所以 vm 不会被提前释放。

触发：

| 触发 | 动作 |
|---|---|
| leader 自己 `exit()` / 返回 main / kill_pending(leader) / 异常 | `vm_abandon_others(vm, me)` → 继续现有 `task_exit` 流程（写 exit_code、wake_parent、切走） |
| 外部进程 `minios_kill(leader_pid)` | **`vm_kill_all(vm)`**：对所有同 vm 的成员 `task_mark_dead(t,0xFFFF)`（含 leader；对 DONE 僵尸清 joinable）→ `wake_parent(leader)`（mark_dead 里做）；返回 1 |
| 外部 `minios_kill(worker_tid)` | 只 `task_mark_dead(worker,0xFFFF)`（worker 的 join 者被唤醒） |
| `target==current` | 现有 `kill_pending=1; return 2;` → timer 里 `task_exit(0xFFFF)`（leader→组退出；worker→自己退出） |
| 工作线程 `minios_kill(自己的 leader)` | **拒绝：返回 0**（不同步标自己；见 §7.4） |

**leader 的 `task_exit` 完成后**：leader 自己 DONE + `wake_parent`；其它成员早已 DONE（有的帧已回收，
有的在 reaper 队列）。`minios_wait` 看到的 leader 状态不变（`exit_code` 正常、parent 正常收到）。
剩下的 DONE 槽由 reaper 依次 `task_finish_dead`→`task_free_frames`→`task_retire_slot`→vm_put；
直到最后 `vm_put` 才 `vm_free`。**不要求 leader 的 retire 是最后一个**：`refs` 把僵尸/其它线程都算着，
vm 活到最后一个槽退休，所以不会 UAF。

**`minios_wait`/`wake_parent` 的现有查询不改**（仍按 parent_pid 找子 leader）；需要改的只是它们
里顺手`state=FREE` 的位置 → 用 `task_retire_slot`/`task_can_retire`。

### 7.4 为什么 worker 杀自己的 leader 被拒绝

- `task_kill_pid` 的"非当前"分支如果对 leader 做同步清理，同时又把调用者自己（同组 worker）标
  DONE，就会返回用户态（DONE 的 task 被 timer tick 又设 READY）；反过来只设 leader 的
  `kill_pending` 也救不了：leader 如果 BLOCKED 就不会被调度去检查 kill_pending。
- 任何"杀 leader 后返回给调用者"的做法都需要先完成自己退出再返回，做不到；在 v1 里直接
  `return 0`（不生效）。外部进程 kill(leader) 与 worker 调 `minios_thread_exit`/`exit`（自己退出）
  是支持路径。此行为写进测试 T20。

### 7.5 异常、timer 信号

- `exception_handler` 对用户异常调 `task_exit(0xDEAD)`（现有）：若异常的是 leader → 按上表做组退出
  （abandon others）；若是 worker → 只结束自己（DONE，join 得 0xDEAD）。`task_exit` 的组退出分支
  **不能睡眠**：`vm_abandon_others` 只 `task_mark_dead`（无锁/无 sleep），符合。
- timer `kill_pending` / `sig_pending & SIG_TERM_MASK` 同样 `task_exit(0xFFFF)`：leader→组退出；worker→自己。
- **`kill_pending`/`sig_pending` 目前是每 task；v1 不做信号组语义**。

---

## 8. 与其它子系统的交互（v1 明确）

| 子系统 | 归属 | 线程行为 |
|---|---|---|
| 代码/data/heap/页表 | vm | 共享；任一线程 brk 增长立刻互见 |
| leader 主栈 `stack_va/stack_pages` | vm | 仅 leader；worker 栈用户提供、不被内核追踪 |
| fd 表 `fds` 页 | task | 每线程独立（open 互不可见）；后续可迁共享 |
| pipe/stdio 重定向 | task | 每线程独立；不继承 leader 的 pipe 尾；console_id 继承创建者 |
| GUI canvas/窗口、modal | task | 按 task.pid 认 owner；worker 自己的窗口自己退出时释放 |
| FPU（x87 only）、errno（内核 last_errno）、sig_* | task | 每线程；C errno / malloc / stdio / atexit **全局、非线程安全** |
| 调度 | 全局 | 线程与进程同权 round-robin（tick 10ms） |
| kmutex（核内） | task owner | 退出时 `kmutex_release_task_all` 按线程释放 |
| `task_release_io_owners`（TCP 等） | tid | 每线程自己的 |
| `shared_ro_slots` | vm | `refs--` 只在 `vm_free` 做一次 |
| `minios_getpid` / `get_console` | vm / task | getpid=vm->pid；get_console=该线程 console_id |

**必须审计的 pid 启发式**（现在按 task 看，线程加入后会选错）：

- `console_fg_slot`（按最大 pid 选前台）、`task_signal_console`（给同 console 所有 task 设信号）、
  `console_kill_fg_child` / `kernel_kill_console_task`：**v1 一律以 leader 为单位**：
  `console_fg_slot` 只考虑 `tasks[t].joinable==0`（leader）；控制台信号/杀前台 → 目标 leader
  （杀 leader → 组退出）；不给 worker 单独投控制台信号。
- `task_stop_pid/task_bg_pid`（Ctrl-Z 等）仍是单 tid；**v1 文档声明：不做组级 STOP/CONT**；
  对带 worker 的进程仅停/续 leader 不会停 worker，不承诺语义。
- `kernel_task_snapshot`/`task_ps`：每个 task 仍是列表一项（tid=pid），pages 不重复计（§4.4）。
- `sys_sysinfo.tasks` 会把线程算进去：不改其统计字段，文档注明。
- 其它按 `tasks[t].pid` 判断归属的（`task_release_io_owners`、`gui_canvas_release_owner` 等）本就
  按 tid 工作，保持。

**运行库线程安全（重要，写死）**：v1 **不**改 `rt_malloc/rt_libc(rt_errno_value)/rt_stdio/atexit`；
它们都是全局状态。线程函数和测试不得并发调用 malloc/free/printf/errno/atexit；要输出用
`minios_serial_write`，要共享数据用静态内存 + C11 原子。`minios_last_errno()` 是内核 per-thread
的值，可以用。把运行库线程安全列为后续独立任务。

---

## 9. 安全与并发

- **中断/抢占**：syscall 走中断门（IF=0），但**已有路径会显式 `sti` + 睡眠等核内锁**
  （如 `kernel_ata_lock`）；因此**不能**依赖"整个 syscall 原子"来同步跨线程清理。v3 的规则：
  - 对其它 task 的强制死亡只做 `task_mark_dead`（修改状态、不睡眠、不 free frames）；
  - 所有可睡眠的清理/回收都在主循环 reaper（task 0、IF=1）里做；
  - vm 引用/退休的指针变更、`vm_put/vm_free` 都在 IF=0 临界区内（只做位图/页释放，不等锁）。
- **用户指针**：`req`、`entry`、`trampoline`、`stack_top`（边界、对齐、可写）、`*status_out`
  全部校检；`stack_top-32` 前先检查不借位/不越 USER_BASE；NULL 指针 EFAULT。
  **阻塞系统调用的 TOCTOU**：从校验用户缓冲到真正写/读之间若 `sched_yield()` 过，兄弟线程可以
  `brk` 缩堆把页撤掉。v1 规则：阻塞类 syscall 在"最后一次校验 + 使用"放在同一个 IF=0 临界区里
  （join 的 `*status_out` 就是这样先在临界区里写、再去睡眠清理）；其它已有 syscall（如
  `pipe_block_op` 的读写缓冲）也有同样的固有窗口，v1 不逐一修，文档注明用户不得在阻塞期间
  让兄弟线程 unmap 正在被该 syscall 使用的内存。
- **共享页表并发**：单核。每次 syscall 在 IF=0 的映射操作里改共享 `pd`；`user_map_page` 等对
  "该 vm 正在运行" 的线程 invlpg；线程切换 `set_cr3(同 CR3)` 也会重载。`brk` 的 `heap_pages` 只一份（vm）。
- **槽/引用**：vm refs 在所有指向它的槽退休前不会到 0（含 DONE 僵尸/阻塞线程）；`task_retire_slot`
  是唯一 put 点；`task_alloc_slot` 只取 FREE 槽；`task_reap_done` 清 `reap_pending` 防止 task0 空转。
- **last_created_slot**：线程创建不写这个全局（只 `task_create*` 的 leader 路径写）。
- **异常**：用户异常沿用现有处理；v1 只定义"leader 异常→组退出；worker 异常→只自己"，
  不做异常隔离/重启。
- **强杀持有核内锁的线程**：现有风险（`task_free_frames` 的 `kmutex_release_task_all` 可能把线程在
  `sti` 期间持有的 `k_ata_mtx` 提前释放，使 FAT32 操作半途被另一个线程进入）v3 不解决，
  仅改为异步 reaper 降低在 syscall 中段释放的机会；记为 v1 已知风险，后续需要"安全点"机制。
- **`vm_free` 的关中断窗口**：`vm_free`（PTE 遍历/释放 + 页位图）在 `task_retire_slot` 的 IF=0
  临界区里完成。20 MB 映像 / 大 heap 的遍历可能带来毫秒级定时抖动；v1 接受（回收发生在 reaper
  的 retire 里，不是每次 syscall 的常规路径）。后续可把"实际释放"拆到可抢占上下文，只把
  指针/refs 翻转留在 IF=0。
- **栈溢出**：用户栈无 guard page，可能覆盖同 vm 的其它映射；调用者负责大小。
- **TLS**：x86-32 flat 段无基址；v1 不提供 `__thread`。需要线程本地存储用指针参数/共享表实现。

---

## 10. 测试计划（QEMU 实机 fixture + 驱动）

新增 `c/tests/sdk_fixtures/thread_test.c`（`THREAD.MEX`）与 `c/tests/thread_test.py`
（照 `pipe_refcount_test.py`：`sdk_mex_test.py` 的 GuestSession/guest_cmd，经
`c/tests/test_disk.py` 生成独立 FAT32 测试盘 `D:`，系统镜像只读挂载、不注入）。
线程测试**只用** `minios_*`、C11 原子、`minios_serial_write`
（避免运行库全局非线程安全；需要 malloc 只在无并发时）。

| # | 场景 | 期望 |
|---|---|---|
| T1 | 创建 1 线程（静态栈），写共享全局，return 0 | join 成功、status 0、改动可见 |
| T2 | 参数传递：arg 结构指针 | 线程看到正确 arg |
| T3 | 4 线程 × C11 `atomic_fetch_add` 各 10000 | 总 40000 |
| T4 | join 阻塞：线程 sleep 100ms 后 return 42（或 thread_exit） | join 阻塞 ≥ ~80ms，status 42 |
| T5 | 原子自旋锁 + `minios_yield()`：两线程交替写缓冲 | 结果正确、无死锁 |
| T6 | 栈隔离：各线程局部数组/变量互不串改 | 正确 |
| T7 | 无效 CREATE：entry=0、trampoline=0、stack 未对齐/不可写、flags≠0、req 野指针 | -1；无泄漏 |
| T8 | 非法 JOIN：自己、leader、未知 tid、重复 join | -1 |
| T9 | 200 次 create/join；`minios_sysinfo.free_frames` 前后差 | ≤16（允许噪声） |
| T10 | 共享内存可见：leader 先 malloc 一块（单线程时），线程读写；静态全局亦然 | 互见正确 |
| T11 | 每线程 fd：线程 A open 某文件；线程 B 同 fd 号读 | B 失败（v1 每线程 fd） |
| T12 | leader 退出：子进程 leader 建一个睡 60s 的 worker 后返回 main；父 wait | 很快返回；worker 被杀；free_frames 不降 |
| T13 | `minios_kill(leader_pid)`：带 worker 的进程 | 组全灭；wait=0xFFFF；无泄漏 |
| T14 | `minios_kill(worker_tid)`：只杀 worker | leader 存活；join 得 0xFFFF |
| T15 | worker 里 `minios_serial_write`（仅它一个在写） | 串口出现标记，随后 `[thread] ALL PASS` |
| T16 | 线程数**不设固定上限**：按内存/task 表决定；测试用 20 个线程触发 `task_tables_grow` | 全部成功，无泄漏（T25） |
| T17 | `minios_task_list` 能看到线程（逐 tid） | 数量/名字对了即可 |
| T18 | 两个线程同时 join 同一目标 | 仅一个成功（0），另一个 -1 |
| T19 | `join` 前目标被 kill(worker) | join 得 0xFFFF |
| T20 | worker 调 `minios_kill(minios_getpid())`（= leader） | 返回 0；leader/worker 都还活着 |
| T21 | join 的 `status_out` 是不可写指针 | -1 EFAULT，目标未被消费（之后合法 join 仍可成功） |
| T22 | 僵尸保留：worker 先退出，leader sleep 后才 join | join 成功、状态正确（槽未被复用） |
| T23 | worker 空指针访问异常（可选/风险项） | 仅 worker 死，leader 活着，join 得 0xDEAD；**需确认现有异常路径** |
| T24 | leader 退出时另一个线程正阻塞在 join | 全组结束、无泄漏、父 wait 正常 |
| T25 | 创建 ~31 个 worker 触发 `task_tables_grow`（task_cap 16→32） | 全部 join 成功、无泄漏 |
| T26 | worker 用 `minios_syscall1(SYS_EXIT_STATUS, 7)` 退出（绕过 libc exit） | 只自己退出；join 得 7 |
| T27 | worker 先 DONE 未 join，leader 不 join 它但 sleep 后 leader 退出（或外部 kill leader） | 被放弃的僵尸也被回收、无槽/页泄漏（`reap_pending` 必须重新置 1） |
| T28 | 阶段 A 行为回归：子进程 exit 后父**不 wait**，等 reaper 跑过 | 其 20 MB 地址空间及时释放（leader 僵尸 `task_drop_vm`），free_frames 回原值，槽可复用 |

**门禁**：`python c/build_c.py`（`MiniOS-C.img == 1,474,560 B`、`kernel.bin ≤ 262,144`、
`__bss_end < 0x400000`）、`tools/check_header_sync.py`、`tools/smoke_test.py`、
`sdk_mex_test.py`、`shell_mex_test.py`、`kernel_k9_test.py`、`pipe_refcount_test.py`、
新 `thread_test.py`，最后 CI。
**阶段 A 验收**：只引入 vmspace（单线程行为不变）→ 以上旧测试 + smoke 与改前一致；此前不提交线程 syscall。

---

## 11. 实施顺序

| 阶段 | 内容 | 验收 |
|---|---|---|
| **A** | `vmspace` + 字段搬迁 + helper 按 vm + `task_retire_slot`（唯一 FREE 入口）/`task_can_retire` 谓词 + vm_put/vm_free 拆分 + task0 vm0 + task_ps/snapshot/staged/TLB 逐处修；**仍无新 syscall** | 所有旧测试 + smoke + CI 全过；行为逐项不变；grep 无残留 `tasks[].pd/cr3/...` 误用 |
| **B** | SYS_THREAD=47（表扩 48）、CREATE/EXIT/JOIN/SELF；req 结构、runtime trampoline、头文件四处同步；`task_alloc_thread_kstack`；join 原子领取 + can_retire 规则 | T1–T11、T16、T18、T21、T22、T25、T26 PASS；旧测试不回归 |
| **C** | `task_mark_dead`/`task_finish_dead`/`vm_abandon_others`/`vm_kill_all`/`thread_wake_joiners`；`task_kill_pid` 改异步；leader 退出、kill、异常、console 信号按 leader；T20 的拒绝路径 | T12–T15、T19、T20、T23（可行则）、T24 PASS；kill 相关旧测试不回归 |
| **D** | 新 driver + CI 步骤 + 文档 status；如改 `c/minicc/rt` 则按 AGENTS.md 同步镜像并用 `--rt-only --test-frontend --host --cc` 验证 | 全部绿，镜像同步 |
| **E（后续）** | futex/等待队列、共享 fd 表、TLS、detach、guard page、组级 STOP/CONT、运行库线程安全 | 另立设计 |

改动面：`c/kernel.c` 为主（A 约 ~150 处机械改；B/C 约 +300 行）；`minios.h` ×2、`rt_syscall.h`、
`builtin_inc.c`、`rt_minios.c`、`rt_start.asm`（trampoline）小改；2 个新测试文件。
`kernel.bin` 当前 183,516 / 262,144（余 ~78 KB），预计增加数 KB，每阶段实测。

---

## 12. 评审重点 / 遗留开放问题（v3）

1. **共享边界**：v1 只共享地址空间，fd/pipe/stdio/console 每线程（不做 CLONE_FILES）——
   接受吗？共享 fd 表会牵涉 offset 并发、pipe 引用计数跨线程等，建议后续。
2. **exit 语义**：工作线程的 syscall exit 只结束自己（偏离 POSIX `exit_group`）；运行库 exit 的
   atexit/stdio 仍全局。是否接受为 v1 的明确偏差？
3. **worker 杀自己的 leader 被拒绝**（返回 0）——是否可接受？还是希望直接把自己也死（更难）。
4. **`SYS_THREAD=47` + op 在 EBX + req 结构体指针** 的 ABI 形式；op 4 预留。
5. **join 不能 join leader**（leader 用 wait）；leader 退出会放弃所有未 join 的 worker 状态。
6. **运行库线程安全不在 v1**——线程函数只用 `minios_*`/原子/自定义同步。
7. 线程数不设固定上限，只受可用内存 / task 表限制（按用户反馈，地址空间也没有 64 的固定池）。
8. 是否要增加 `SYS_THREAD_EXIT_GROUP` 显式 op（当前"leader 退出=组退出"就够了）。
9. 现有 ui-runtime-v2 文档设想的 `SYS_SYNC` 仍未实现：是否在 E 阶段加入 futex 式等待。
10. STOP/CONT/信号组语义、强杀持锁线程的安全点：v1 已知限制，后续再设计。

---

## 13. v1 → v2 修订表（独立评审处置）

| 评审 # | 发现 | v2 处置 |
|---|---|---|
| B1 | vm 引用计数与 join 冲突（task_free_frames 清 vm 后僵尸 join 失败 / 组清理找不到） | §4.1–4.2：**vm 指针与引用保持到槽退休**；唯一 `vm_put` 在 `task_retire_slot`；`task_free_frames` 不再 vm_put 不释放地址空间；vm_free 只在 refs==0 |
| B2 | kill 路径对 parent_pid==0 直接 FREE、不唤醒 joiner | `task_can_retire` 集中谓词（joinable&&!join_taken 不得自动退休），所有 FREE 点改 retire；`task_mark_dead` 调 `thread_wake_joiners`；`task_alloc_slot` 只取 FREE 槽 |
| B3 | 在 task_exit 里同步 `task_free_frames`（kernel_ata_lock 可睡眠/可被抢占/被 freeing 跳过） | **异步回收**：`task_mark_dead` 只改状态+唤醒，不 free frames；reaper 在主循环做 `task_finish_dead`→`task_free_frames`→`task_retire`；`task_exit` 只 abandon others（同样只 mark_dead） |
| B4 | worker 杀 leader 无安全路径 | 同组 worker → 自己的 leader 的 `kill` **拒绝返回 0**（§7.4）；外部 kill(leader) 走 `vm_kill_all` 异步标 DONE |
| B5 | join 领取非原子 / status_out 校验顺序 | join 先校验 status_out；在 IF=0 临界区先 `join_taken=1`+快照 status，再做可睡眠的清理；只有收集者成功；§7.2 |
| B6 | `task_alloc_slot` 的 DONE 复用捷径会抢走僵尸 | 只复用 TASK_FREE；删除 DONE 复用捷径；退休统一走 `task_retire_slot` |
| S7 | SYS_THREAD=47 未进入派发表 | §5.1：`k_syscalls[48]` + `number < 48u` + rt 头 |
| S8 | 初始栈对齐（ESP=top-8 不满足 i386 SysV 16B） | §5.3：改为 runtime **`__rt_thread_start` asm trampoline**（EDX=entry、ECX=arg、ESP=top 16 对齐；`and esp,-16; sub esp,12; push ecx; call edx`），返回后 EAX 送 EXIT；`req.exit_stub` → `req.trampoline`；内核不写用户栈 |
| S9 | 运行库 malloc/errno/stdio/atexit 非线程安全 | §8 明确 v1 不承诺；测试 T10/T15 改用静态内存/原子/`minios_serial_write`；线程回调返回值/退出用 syscall |
| S10 | worker `exit()` 仍跑全局 atexit/flush | §3.1 文档：线程请返回或 `minios_thread_exit`，不要调 libc exit；内核 syscall EXIT 语义仍是只自己 |
| S11 | 强杀持有 k_ata_mtx 的线程可能破坏内核状态 | §9 已知风险 + 异步 reaper 降低窗口；后续安全点；v1 不做保证 |
| S12 | 前台/信号按 pid 会选中 worker | §8 审计：console_fg_slot 只考虑 leader、console 信号/杀前台→leader→组退出；STOP/CONT 不做组级（文档） |
| S13 | 异常/timer kill 语义未定义 | §7.5：异常/timer kill 走 task_exit（leader→组退，worker→自己）；`vm_abandon_others` 不睡眠 |
| S14 | 额外内存字段消费者（task_ps/snapshot/staged/task0/未用函数/TLB 判断/sysinfo） | §4.4 逐项列；阶段 A 的 grep 清单 |
| S15 | 创建失败时 vm 绑定太晚会漏 | §4.2：vm 尽早绑到 task，失败走 retire→vm_put |
| S16 | vm_put 顺序/抢占窗口 | §4.2/§9：指针清空+refs 变更+vm_free 在 IF=0 内；used 最后清 |
| S17 | live_threads/leader 字段未定义 | §4.1：只用 `refs`（含僵尸）；leader = joinable==0 且 pid==vm->pid；上限 `VM_MAX_THREADS` 按 refs |
| S18 | last_created_slot 被线程创建污染 | §4.3/§6：线程创建不写它 |
| S19 | K_ECHILD/EAGAIN 不存在 | §5.1：只用 K_EINVAL/K_EFAULT/K_ENOMEM；说明 kernel last_errno 与 C errno 不同 |
| S20 | 测试缺项 | §10 扩为 T1–T26（双 joiner、kill 后 join、worker 杀 leader、无效 status_out、僵尸保留、扩容、异常、组退出时的 joiner 等） |
| N21 | FPU 仅 x87 | §4.3 注明 XMM/MXCSR 未保存 |
| N22 | 线程初始字段清单 | §4.3 逐项（含 console 继承、freeing==0、join 字段、不写 last_created_slot、fpu default） |
| N23 | 文档基线 | 更新为本文件所据提交与日期 |

---

## 14. v2 → v3 修订表（第二轮复审）

第二轮复审结论：**v1 的 6 个 blocker 已全部解决；没有新 blocker；阶段 A 可以开始**。以下小问题
已在本 v3 文本中吸收：

| 复审 # | 发现 | v3 处置 |
|---|---|---|
| F1 | 已 `reap_pending=0` 但未 join 的 worker 僵尸，被 leader 退出/`vm_kill_all` 放弃时只清 joinable，reaper 永远看不到 → 槽/vm 泄漏 | §7.3 `task_mark_dead`/`vm_abandon_others` 的 DONE 分支**同时置 `reap_pending=1`**；加 T27 |
| F2 | `task_wait_block` 的 DONE 收割路径没清 `child.parent_pid`（老代码直接 FREE 所以没暴露）；换 `task_can_retire` 后会因 parent_pid!=0 永不退休 | §4.2 增加：wait 收割时**先 `parent_pid=0`** 再 retire；`wake_parent` 原来的清零保留 |
| F3 | join 收集者与 reaper 竞态：设 join_taken 后 reaper 可能已退休槽，收集者再 `task_retire_slot` 就 double vm_put | §7.2 第 3 步：睡眠醒来**重读 state**；已 FREE 就什么都不做；只对仍 DONE && can_retire 的槽 retire |
| F4 | `status_out` 在 join 阻塞期间可能被兄弟线程 brk 缩堆撤页（TOCTOU） | §7.2：在"领取 `join_taken` + 快照"的同一个 IF=0 临界区里**重验可写并立即写 `*status_out`**，之后才可能睡眠；§9 增加阻塞 syscall 用户缓冲的总体说明 |
| F5 | 栈校验只查 `[top-16,top)`，但 trampoline 用 20 字节 | §5.1/§5.3：校验 **`[stack_top-32, stack_top)`**、`stack_top>=USER_BASE+32` |
| F6 | 用户态 `hlt` 会 #GP；EXIT 时 EDX 仍是 entry（a3≠0） | trampoline 的 `.hang:` 只 `jmp .hang`；明确 `SYS_THREAD EXIT` 只读 a2、**忽略 a3** |
| F7 | `task_can_retire` 要 `parent_pid==0` → 没被 wait 的 leader 僵尸会把 20 MB 地址空间一直 pin 到 wait（阶段 A 行为变化、占 VM_MAX 槽） | §4.2 新增 `task_drop_vm(t)`：reaper 对已 free frames 且 `joinable==0` 的非可退休 task 提前 `vm_put` 并清 `task.vm`（只留 DONE 槽给 wait）；worker 僵尸不 drop（join 要验同组）；加 T28 |
| F8 | spawn/kernel_spawn 失败路径把"新生任务"（非 DONE/frames_freed==0）直接置 FREE，套不上 retire 前置条件 | §4.2：定义 `task_abort_newborn(t)`（`task_free_frames`→清 vm/vm_put→FREE）；与正常 DONE 的 retire 分开 |
| F9 | `vm_free` 在 IF=0 里遍历整张页表可能造成毫秒级关中断抖动 | §9 记为 v1 已知风险（持续短、发生在 reaper 回收）；后续把实际释放拆到可抢占上下文，只把指针/refs 翻转留在 IF=0 |

其余复审确认无问题：trampoline 对齐/ABI 正确（`popa` 后 EDX=entry、ECX=arg；`and esp,-16;
sub esp,12; push ecx; call edx` 后入口 `ESP≡12 mod 16`；出口 EBX=1、ECX=status、EAX=47）；
除 current 自身外没有其它路径把 DONE task 重新置 READY；`minios_wait` 仍只找 leader；worker 杀
leader 被拒的安全路径成立。

---

## 15. 阶段 A 实现记录（已提交）

阶段 A 只做 `struct task` → `struct vmspace` 的机械拆分，**没有加任何新 syscall、没有改 ABI**。

- `struct vmspace` 接管了 `cr3 / pd / pd_phys / code_phys / stack_phys / stack_va / heap_phys /
  code_pages / code_ro_pages / stack_pages / heap_pages / shared_ro`；`struct task` 增加
  `struct vmspace *vm`、`u8 joinable/join_taken`、`u32 join_tid`（本阶段全 0）。
  task0 用静态 `vm0`（`sched_init_task0` 里设好 `pd/cr3`）。`vmspace` 对象由
  `vm_alloc` 用 `kernel_alloc_pages_zero(1)` 动态取 1 页（初版曾用 `VM_MAX=64` 静态
  `vm_pool`，已按用户反馈移除）：**地址空间数量只受可用内存限制**，每个活地址空间多 1 页
  内核簿记开销，`vm_put_slot` 释放完地址空间资源后用 `kernel_free_pages_ptr(vm,1)` 还掉。
- 约 107 处 `tasks[...].<内存字段>` 改为经 `tasks[...].vm->` 访问。页表 helper **仍以 slot 为
  参数**（内部通过 `tasks[slot].vm` 取 vm）：阶段 A 每个 vm 只有一个 task，语义不变；阶段 B
  传入的 slot 若属于线程也解析到同一个 vm。
- `vm_alloc(slot)` 在 `task_create` / `task_create_big_ex` 校验通过后立刻绑定（refs=1），
  所有后续失败走 `task_abort_slot(slot)`（`task_free_frames` + 清槽 + `vm_put_slot`）。
- `task_free_frames` 拆开：只释放每线程的 kstack/fds、kmutex、FAT32 fd flush、pipe/io 释放；
  `code/stack/heap 页、shared_ro 引用、用户页表、PD` 全部搬进 `vm_put_slot`（`refs--` 到 0
  时 `vm_free`，包括 `task_free_heap(slot)`）。`task.vm` 要一直有效到槽退休（DONE 僵尸仍挂在
  vm 上）。
- 统一退休入口：`task_can_retire(t)`、`task_retire_slot(t)`；`task_alloc_slot` 只复用
  `TASK_FREE`（删掉原来"DONE+frames_freed 的槽也复用"的捷径）。`task_reap_done` 在
  `task_free_frames` 后清 `reap_pending`，能退休就 `task_retire_slot`，否则对
  `joinable==0` 的 leader 僵尸调 `task_drop_vm`（把地址空间引用提前还掉，保持未 wait 的子进程
  照旧及时释放内存）。`wake_parent` / `task_wait_block` / `task_kill_pid` 的旧 `state=TASK_FREE`
  都改走退休路径；wait 收割前补了 `parent_pid=0`。任务创建/spawn 失败路径统一
  `task_abort_slot`（约 20 处）。
- 额外守门：`user_pte_ptr/user_ensure_table/user_maybe_free_table/user_free_tables` 增加了
  `tasks[slot].vm` 为空的判断（旧 FREE 槽/未绑定槽不再解引用 NULL）。
- 旧测试（改后最终版本）全过：构建不变量（kernel 183,524 B ≤ 262,144、BSS end 0x35e034 < 0x400000、
  image 1,474,560 B）；`smoke_test.py` PASS；`sdk_mex_test.py` 6/6；`shell_mex_test.py` 8/8；
  `kernel_k9_test.py` PASS；`pipe_refcount_test.py` T1–T19 ALL PASS。CI 全套在 push 后跑。
- 留给阶段 B/C：`user_map_page/user_unmap_page/user_maybe_free_table` 的
  `slot == current_task` invlpg 判断要换成"该 vm 是当前加载的 vm"；`task_ps`/`kernel_task_snapshot`
  的 pages 字段、`console_fg_slot` 等按 tid 的启发式要按 §8 的 leader 规则改；`task_clear_all`/
  `switch_task` 仍是无用函数（本次只做了字段替换，未调用）。
- **阶段 A 代码复审修复**（随后的提交）：`task_abort_slot` 先把槽置成不可调度的
  `TASK_DONE + reap_pending=0 + parent_pid=0` 再调用可睡眠的 `task_free_frames`，最后才置
  `TASK_FREE`（否则 spawn 后 argv 失败的 READY 子任务可能在 `kernel_ata_lock` 睡眠窗口被调度）；
  `adopt_children` 在把 DONE 子进程 `parent_pid` 清 0 后若 `task_can_retire` 立即
  `task_retire_slot`（修复"父进程没 wait 就退出 → 已被 reap 的 DONE 子槽泄漏"；旧代码靠
  `reap_pending` 还留着才被发现，新 reaper 会清它）；reaper 的 retire/drop_vm 段包在
  `irq_save_flags/irq_restore_flags` 里；`vm_put_slot` 加 `refs==0` 双释放防回绕；删除无用且
  现在会空解引用的 `task_clear_all()`（`switch_task` 仍未用、保留）。

---

## 16. 阶段 B 实现记录（已提交）

- 内核：`k_syscalls[47]` → `[48]`，下标 47 = `sys_thread_call`，`syscall_handler` 边界改为
  `< 48`。`SYS_THREAD` 四个 op：0 CREATE（EBX=0，ECX 是 `kernel_thread_req` 指针）、
  1 EXIT（ECX=status，不返回）、2 JOIN（ECX=tid，EDX=status_out 指针或 0）、3 SELF。
- `struct kernel_thread_req { entry, arg, stack_top, trampoline, flags }` 与 SDK 的
  `struct minios_thread_req` 同布局。CREATE 校验：req 可读、flags==0、entry/trampoline 落在
  已映射用户页、stack_top 16 字节对齐且 `[stack_top-32, stack_top)` 可写、
  `stack_top >= USER_BASE+32`；immediate JMP 的初始 frame：`EDX=entry`, `ECX=arg`,
  `EIP=trampoline`, `ESP=stack_top`, CS/SS/EFLAGS 同普通任务（`task_init_kernel_context`）。
- `task_alloc_runtime` 拆出 `task_alloc_thread_res(slot, kpages)`：线程只分配自己的 guarded
  kstack（`kpages=2` → 3 页含 guard）和 4 KB fd 页，**不** `task_fill_pd`、不建新页表，
  `tasks[slot].vm = 调用者 vm; vm->refs++`；失败走 `task_abort_slot`。
- 线程私有字段初始化：joinable=1, join_taken=0, join_tid=0, parent_pid=0, joinable worker 的
  console 继承创建者、pipe/dup/stdio 清零、fpu_task_default、name 继承创建者、last_errno=0；
  不写 `last_created_slot`，不设固定线程数上限（只检查 u16 refs 回绕）。
- `task_exit` 在置 DONE 之后若 `joinable` 调 `thread_wake_joiners`（扫描 `BLOCKED &&
  join_tid==tid` → READY）；worker 的退出状态留在 `exit_code`，reaper 释放 kstack/fds 但
  `task_can_retire` 因 `joinable && !join_taken` 保留槽和 vm 引用给 join。
- `thread_join_syscall`：入口验 status_out；DONE 时在 IF=0 段内重验可写、置 join_taken、快照
  status 并立即写回；随后 yield 等 task0 reaper 释放帧/退休（见 §17），醒来重读 state，
  仅仍 DONE 且可退休时才 `task_retire_slot`；未完成则 join_tid=tid、BLOCKED、
  `sched_yield` 循环重查。join 自己/leader/非 joinable/不同 vm/已领取/未知 tid → -1。
- `minios_getpid()` 改为返回 `vm->pid`（同组一致），`minios_thread_self()` 返回 tid；
  `minios_thread_self`/`minios_thread_exit`/`minios_thread_join`/`minios_thread_create`
  实现在 `rt_minios.c`，原型与 `struct minios_thread_req` 进 `sdk/include/minios.h`、
  `c/minicc/rt/include/minios.h`（逐字节一致）和 `builtin_inc.c` 的 `hdr_minios`。
- runtime：`rt_syscall.h` 加 `SYS_THREAD 47` + `sys_thread_*` 内联；`rt_start.asm` 新增全局
  `__rt_thread_start`（`cld; fninit; fldcw [rt_fpu_cw]; and esp,-16; sub esp,12; push ecx;
  call edx; mov ecx,eax; mov ebx,1; mov eax,47; int 0x80; jmp $`）。`build_minicc.py` 的两个
  公共符号表（full + slim）加入四个 `minios_thread_*`；重新生成 runtime blob/host/CC。
- 新 fixture `c/tests/sdk_fixtures/thread_test.c`（THREAD.MEX）+ `c/tests/thread_test.py`，
  CI 在 pipe 测试后新增步骤。阶段 B 当前本地实跑 17 项全 PASS（T1、T2、T3 atomic 40000、
  T4 join 阻塞、T5 自旋锁、T6 栈隔离、T7 无效 CREATE、T8 无效 JOIN、T9 100 次循环无泄漏、
  T10 共享内存、T11 每线程 fd、T15 worker 串口、T17 pid/tid、T18 thread_exit(55)、
  T21 坏 status_out 不消费目标、T22 僵尸保留、T25 20 线程触发 task 表扩容）。

---

## 17. 阶段 C 实现记录（已提交）

- 新增 `task_mark_dead(t, status)`（调用者 IF=0，t≠current）：把 task 置 `TASK_DONE`、写
  `exit_code`、`reap_pending=1`、`frames_freed=0`、清 kill_pending；调用
  `thread_wake_joiners(t)` 和 `wake_parent(t)`。**不调用 `task_free_frames`、不睡眠**。
  DONE 分支把未领取 join 的僵尸 `joinable=0, reap_pending=1`（允许退休）；已领取的只是
  `reap_pending=1` 让 reaper 收尾。
- `vm_abandon_others(vm, except_slot)`：leader 的 `task_exit` 一开始（仅 `joinable==0`）调用；
  遍历同 vm 的所有其它 task：DONE → `joinable=0, reap_pending=1`；其他 → `task_mark_dead(
  0xFFFF)` 后 `joinable=0, reap_pending=1`。只改状态/唤醒，帧由 reaper 异步释放。
- `vm_kill_all(vm)`：外部 `minios_kill(leader_pid)` 走这里，同上把 leader 和所有成员标死
  （`task_mark_dead` 里 `wake_parent(leader)` 送 0xFFFF 给等待的父进程）。
- `task_kill_pid` 重写：查找仅限非 FREE/DONE（保留旧返回语义）；`target==current` →
  `kill_pending=1; return 2`；**同组 worker 杀自己的 leader → 返回 0（拒绝）**；
  target 是 leader（`joinable==0`）→ `vm_kill_all(target->vm)` 整个组；target 是 worker →
  仅 `task_mark_dead(target, 0xFFFF)`（join 者得 0xFFFF）。不再同步调用 `task_free_frames`。
- `task_finish_dead(slot)`：幂等的延后收尾（`adopt_children`、`task_release_io_owners`、
  `gui_canvas_release_owner`、清 canvas/modal、无人用 console 时 `request_console_prompt`）。
  只在 `task_reap_done`（task0 主循环）里、`task_free_frames` 之前调用。
- **复审修复（重要）**：原先把 `task_free_frames` 也从 `thread_join`/`task_wait_block` 调用；
  `task_free_frames` 会睡眠等 `kernel_ata_lock`，若等待者（joiner/父进程）此时被 leader 退出或
  外部 kill 标死，目标 slot 就永远卡在 `freeing=1`、`frames_freed=0`，reaper 不再接手 →
  帧/vm 泄漏。现在 **只有 task0 reaper 调用 `task_free_frames`（以及 `task_abort_slot` 对
  从未运行的新生槽的失败清理）**；`thread_join_syscall` / `task_wait_block` 领取状态后清
  `parent_pid`（wait）并 `sched_yield()` 循环，等 reaper 释放完；若 slot 已退休/被复用
  （state≠DONE 或 pid≠期望 tid）就立即停止触碰；若帧已释放且满足 `task_can_retire` 则当场
  `task_retire_slot`。等待期间 task0 会被 `task0_wanted()`（有 DONE+reap_pending）选中运行。
- 防活锁：上述等待循环用 `thread_wait_yield()`：先 `sched_yield()`；若 `sched_switch_seq`
  没变（没有任何任务可切）则执行一次 `sti; hlt; cli`，让 timer IRQ 有机会唤醒 task0，
  避免"task0 自身 BLOCKED、当前是唯一 READY 任务"时 IF=0 忙等。
- `console_fg_slot` 与 `task_signal_console` 跳过 `joinable` 的工作线程（只以 leader 为单位）；
  `task_signal_pid(leader)` 仍经 timer 的 `kill_pending`/信号路径触发 `task_exit` → 组退出。
- 扩充 fixture（T12/T13/T14/T20/T24/T26/T27）：leader 退出杀 worker 并由父 wait 及时返回、
  外部 `minios_kill(leader)` 组全灭 + wait=0xFFFF + 无帧泄漏、只杀 worker + join=0xFFFF、
  worker 杀自己的 leader 被拒(0) 且都活着、leader 退出时阻塞在 join 的 worker 一起清掉
  无泄漏、worker 调旧 `SYS_EXIT_STATUS(7)` 只结束自己 + join=7、leader 退出时已 reap 但未
  join 的 DONE worker 僵尸被放弃并回收无泄漏。当前 fixture 共 **24 项全 PASS**；
  smoke、SDK 6/6、Shell 8/8、k9、pipe T1–T19 本地回归全过。build：kernel 185,432 B ≤
  262,144、BSS end 0x35e034 < 0x400000、image 1,474,560 B。
- **CI 的 CC.BIN 512 KiB 限额**：加入线程 runtime 后 CI 构建报告
  `CC.BIN = 525,172 B > 524,288 B`（基线本来只有 108 B 余量；本地 clang 较小所以本地没暴露）。
  修复：只对 `builtin_inc.c` 里**嵌入的内置头副本** `hdr_minios`（去注释/空行，省 1,365 B）与
  `hdr_stdbit`（省 4,200 B）做无损去注释；`sdk/include`、`rt/include` 的正式头文件逐字未改，
  `check_header_sync.py` 通过；用 host MiniCC 不带 `-I sdk/include` 直接编译 `<minios.h>`/`<stdbit.h>`
  验证内嵌头可用。本地 `CC.BIN` 降到 **518,388 B**（`c/build/cc.bin` 同步）。

---

## 18. 额外 Demo：ThreadLab（THREADS.MEX）

- 新增 `sdk/apps/threads/main.c`（`--gui --slim -O1`），`c/build_c.py` 的 app 列表与
  MiniFS 打包表加入 `THREADS.MEX`（约 8.8 KB；MiniFS 剩余 405 sectors / 207,360 B）。
- 320×200 固定 Canvas 窗口 "ThreadLab"：静态 `uint32_t g_pix[320*200]` 共享像素缓冲，
  `_Atomic int g_next_row` 作动态行队列；4 个 worker 用 `atomic_fetch_add` 取行号，在共享
  地址空间里按 float Mandelbrot（最多 48 迭代）写各自的行；主线程每帧 `minios_thread_create`
  建 4 个 worker（各自 8 KB 静态栈）、`join` 全部、再 `minios_canvas_blit32` 整帧上屏并画
  HUD。交互：方向键平移、`+/-` 缩放、`r` 重置、`q`/Esc 退出；`threads --selftest` 只算一帧
  并打印 `[threadlab] selftest <ms> ms`。
- QEMU 实机验证：窗口显示 320×200 的彩色 Mandelbrot 分形、HUD 为
  `ThreadLab x4 zoom=100% render=3590ms`；`threadlab --selftest` 输出 `selftest 3790 ms`。
  它同时演示了共享地址空间、每线程独立栈、原子工作队列和 join 归并。

![ThreadLab 在 QEMU 中的窗口](threadlab-demo.png)

---

## 19. 后续：futex 等待队列与用户态 mutex / cond

线程的阻塞式同步原语已按 `docs/futex-sync-design.zh-CN.md` 实现：

- 内核新增 `SYS_FUTEX_WAIT=48` / `SYS_FUTEX_WAKE=49`，等待记录放在 task 自身
  （`wait_futex_addr` / `futex_wake_reason`），支持无限等待、毫秒超时、SIGINT 打断、
  STOP/CONT 绝对截止时间、kill/leader 退出清理和按 vm 隔离。
- runtime 新增 `rt_sync.c`：`minios_futex_wait/wake`、`minios_mutex_*`、`minios_cond_*`；
  `minios_mutex_lock` 可被 Ctrl-C 打断并返回 -1（未持锁），`minios_cond_wait` 返回前总是重新
  持有 mutex。full 与 `--slim` runtime 都导出这 12 个符号。
- `FUTEX.MEX` 夹具覆盖 30 项检查（F1–F25、F17b/F17c 及实现评审补充的 F26–F28），
  运行记录、ABI 与限制见 futex 设计文档 §11。
