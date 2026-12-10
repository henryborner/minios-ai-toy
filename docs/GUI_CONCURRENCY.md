# MiniOS 2.0 GUI 并发设计（UP / v2.1）

> 状态：设计基线，描述当前代码成立的约束，不是目标架构宣传。
> 基线：`v2-protected-c` @ `88ad7da`，后续 `canvas_active` 断言与 config 事件修复已合入。
> 适用：32 位 x86、单核 UP、抢占式调度、`int 0x80` 系统调用、task0 合成器。

## 1. 硬前提

以下三条任一被破坏，本文结论失效：

1. 单核，同一时刻只有一个 CPU 执行。
2. `int 0x80` 是 0xEE 中断门，syscall 入口到返回（除显式阻塞/切换）**IF=0**。
3. `sched_timer_tick()` 对 `current_task == 0` 在时间片逻辑前返回；task0 不被定时器抢占，但仍可被 IRQ0 打断。

**明确不做**：SMP、命令环/异步合成线程、可抢占合成器、每画布独立锁、睡眠版 `gui_lock`、RCU/epoch。

## 1.5 多窗口句柄在哪里

`minios_win_t` 是 **32 位 handle**，不是指针、不是 `HWND`：

```c
typedef uint32_t minios_win_t;   /* sdk/include/minios.h */
minios_win_t a = minios_win_create("A", 300, 190, 0, 0);
minios_win_t b = minios_win_create("B", 220, 150, MINIOS_WIN_TOOL, a);
```

- 句柄编码：`handle = (gen << 16) | (slot + 1)`；`gen` 防复用。
- 用户 API：`minios_win_create_ex()` / `minios_win_create()`；
- syscall：`SYS_WIN_CTL` 46，op0 create、op1 destroy、op2 focus、op3 bind、op5 close、op6 hide、op7 show；
- 内核入口：`sys_win_ctl()` → `gui_win_open()` → `canvas_alloc_slot()`；
- `UiWindow*` 是 SDK 的包装对象，内部 `UiWindow.win` 才是 `minios_win_t`。

参考：

- `sdk/include/minios.h`：`typedef uint32_t minios_win_t`、`minios_win_create_ex()`；
- `c/kernel.c`：`k_syscalls[46] = sys_win_ctl`；
- `c/gui.c`：`gui_win_open()` 返回 handle；
- `sdk/apps/multiwin/main.c`：同进程创建 `a`、`b` 两个 handle；
- `sdk/apps/uidemo/main.c`：main + tool + modal + modal2 四个 `UiWindow`。

legacy `gui_canvas_open()` 仍按 `owner_pid` 单槽复用；它是旧 ABI，不是新的多窗口 API。

## 2. 上下文模型

| 上下文 | IF | 允许触碰 GUI | 禁止 |
|---|---|---|---|
| task0 | 通常开 | 合成、窗口表、reap、console prompt | 在 `gui_lock` 内 alloc/free/blit/阻塞 |
| 用户 syscall | 入口即 0 | 解析本人 slot/handle 后改自己的画布/元数据/事件 | 改他人 slot；持锁拷贝用户内存；持锁整帧 blit |
| IRQ0 | 硬件清 0 | 有界事件入队、owner 标记、唤醒置 READY | alloc/free、`canvas_ensure_buf`、整帧绘制、调度 |
| runtime_busy | 调用点决定 | 受限的 `gui_poll_runtime`/`gui_redraw` 例外 | 视为第二套并发模型；不得扩展 |

`runtime_busy` 的 IRQ 重绘是历史例外，不是通用合成路径。

## 3. 锁规则

`gui_lock` 是唯一 GUI 元数据锁：递归、IRQ-off、leaf。

- 只做有界元数据读写；不分配/释放页、不 `canvas_ensure_buf`、不整帧 blit、不拷贝用户内存、不调度、不长串口打印。
- 临界段长度按“元数据条数”计，不按像素/字节计。
- 唤醒在 `gui_unlock()` 之后；`kernel_wake_canvas_owner()` 只置 READY，不切换。
- `gui_irq_save/restore` 不是锁，只用于 `refs++/--` 和表指针交换，必须极短。
- syscall 的 IF=0 本身就是长临界段；`present`/`cmd` 的逐 span/整块像素工作要按最坏像素数评估 IRQ0 延迟。

## 4. 所有权

| 对象 | 写者 | 保护/释放 |
|---|---|---|
| `wins[]`、`zorder[]`、`focus_win` | syscall/task0/有界 IRQ | `gui_lock`；表扩容先分配后交换 |
| `canvases[]` 槽表 | 同上 | `gui_lock`；旧表锁外释放 |
| `open/closed/deferred_close/reaping` | syscall/task0 | `gui_lock` |
| `refs` | 合成器 borrow | `gui_irq_save` 下单字增减 |
| `buf/back/target` | `canvas_ensure_buf`/task0 reap | `refs` + `open` |
| 事件队列 `queue[32]/qhead/qtail` | IRQ0/task0/close | `gui_lock`；满时丢最旧 |
| `task.canvas_handle/modal_depth` | 本任务/task_exit | 任务自身 |

`canvas_active` 是全局绘制游标，不是 per-task 状态。它只是“最近解析出的绘制目标”；任何 focus/close/IRQ 路径都可能改写它。新增代码必须显式持有 `slot/cs`，不能跨可能改写游标的调用依赖宏。

## 5. 生命周期

```text
FREE
  -> ALLOC   只复用 !open && owner_pid==0 && refs==0 && !reaping && !buf && !back
  -> OPEN    ensure_buf 后锁内发布 handle/gen/owner
  -> CLOSED  open=0, closed=1, owner_pid=0, 队列清空, buf/back 保留
  -> DEAD    refs==0 且仍有 buffer
  -> FREE    task0 reaping: 锁内置 reaping，锁外 free，再清 reaping
```

- `deferred_close`：owner 已退出，hide/focus/wake/reap 由 task0 完成；IRQ/syscall 只置位。
- `reaping`：task0 正在锁外释放 buffer；期间必须 `!open && refs==0`，alloc 不得复用。
- `refs`：只保护 buffer 生存期，不保护内容一致性。
- `gen`：每次 open 自增，旧 handle 因 gen 不匹配失效；legacy 默认画布 `handle=0`。
- `close_pending`：CLOSE 是请求，不是终态；应用可 destroy/hide。

## 6. 合成器 borrow / publish

borrow（`draw_canvas`/`draw_fullscreen_canvas_rect`）：

1. 取 slot，检查 `open && !reaping`；
2. `refs++`；
3. 读 `cs->buf/w/h/buf_w` 做 blit；
4. 所有 return 路径 `canvas_put(slot)`。

publish：

- 非 batch：`gui_canvas_cmd()` 画完把 `unpublished` damage 转屏幕 damage。
- batch：`gui_canvas_present()` 把 back 的变化 span 就地拷到 front，再 mark screen。
- 当前不交换 front/back 指针；正确性依赖“syscall IF=0 + UP + task0 不被时间片抢占”。若未来允许抢占/SMP，必须改成版本号/交换+ref，而不是只加锁。

## 7. 进程退出

IRQ/syscall 侧只做：

- `task.canvas_handle=0`、`modal_depth=0`；
- `gui_canvas_release_owner(pid)` 在 `gui_lock` 下置 `deferred_close=1`、清 `owner_pid`；
- 控制台提示置 `console_prompt_pending[]`。

task0 主循环：

```c
task_reap_done();
gui_reap_canvases();
flush_console_prompts();
```

`gui_reap_canvases()` 非 task0 直接返回；先 close 延迟槽（hide/focus/queue），再对 `!open && refs==0` 的槽 `reaping` 后锁外 free。

## 8. 断言/调试

已有：

- `gui_contract_errors`：锁深度、unlock 下溢、refs 下溢、free 时 refs!=0、非 task0 reap；
- syscall 出口检查 `gui_lock_depth==0` 与 contract error，首次违反打印 `[gui] contract violation (lock depth/leak)`；
- `canvas_active_matches(slot)` 用于 `gui_canvas_batch/present/cmd/config` 入口，检测解析后被改写。

建议：

- `draw_canvas/fullscreen` 的 `!open || reaping` 检查已加；
- 新增 GUI 代码入口断言 `canvas_active == &canvases[slot]`；
- `canvas_close_slot` 保存/恢复 `canvas_active`，不要把全局游标留在 closed 槽；
- handle 发布/绘制前重新校验 `open && gen && handle && owner_pid`；
- 事件队列满时计数，不静默丢弃。

## 9. 已知缺口

- `canvas_active` 仍被绘制原语使用；事件/捕获/标题/宽高路径已改为显式 slot。
- `present`/`cmd` 的 IF=0 长临界段没有分片/预算。
- `canvas_free_bufs()` 现在在 `refs>0` 时直接返回（防御），但调用方仍应保证 refs==0。
- 表扩容旧数组在锁外释放；task0 不可抢占是当前前提。
- `runtime_busy` 与 task0 的互补关系仍主要靠约定；新增 IRQ 路径必须改为 task0 收尾。

## 10. 新增 GUI 代码检查表

1. 运行在哪个上下文？IF 是否为 0？是否有长循环？
2. 是否拿 `gui_lock`？锁内是否 alloc/free/blit/拷用户/调度/打印？
3. 是否使用 `canvas_active`/宏？中间是否调用了会改写游标的函数？
4. 读 `cs->buf/back` 前是否 `refs++`，所有 return 是否 `put`？
5. 是否处理 `refs>0`、`reaping`、`!open`、`deferred_close`？
6. 修改 `open/owner/gen/handle` 是否在锁内？旧 handle 是否失效？
7. 是否发布 damage？batch/非 batch 路径分别是什么？
8. IRQ 路径是否只做标记/入队/置 READY？唤醒是否在解锁后？
9. 是否影响 console prompt？是否应改为 `console_prompt_pending`？
10. 是否新增 contract 断言/计数，能从 syscall 出口定位？

## 11. 下一步最小改动

1. 在 `canvas_close_slot` 保存/恢复 `canvas_active`，并加断言；
2. 给 `gui_canvas_cmd/present/batch/config` 出口补 active 断言；
3. 把剩余 `canvas_push_event(canvas_active, ...)` 收敛为显式 `cs`；
4. 给 `canvas_tables_grow` 加“游标在新表内”断言；
5. 事件队列满计数，接入 contract 计数。

## 附录：不要做

- 不为每个 canvas 加独立锁；
- 不引入 RCU/epoch/hazard pointer；
- 不把 `gui_lock` 改成睡眠锁；
- 不在 IRQ 里做通用合成；
- 不做 front/back 交换“优化” present，除非同时引入 seq/ref；
- 不做命令环/异步合成线程/可抢占合成器/SMP。
