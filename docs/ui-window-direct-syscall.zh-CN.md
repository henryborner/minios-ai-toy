# MiniOS v2 窗口直接 syscall 设计（去掉 bind+旧 syscall 双调用）

> 状态：op10–18 已实现并通过 build/smoke/UI demo；文档保留设计与错误语义。
> 基线：`v2-protected-c` @ `3527408`，实现提交见文末。
> 目标：让 `minios_win_draw/event/present/...` **每次只走一次 `int 0x80`**，内核显式解析 handle；旧 `minios_canvas_*` ABI 与 `ui_kit` 保持不动。

## 1. 问题

当前 SDK 的 v2 包装是：

```c
minios_win_draw(win, cmd)
  -> minios_canvas_bind(win)    /* int 0x80: 写 task.canvas_handle */
  -> syscall 26 (canvas cmd)    /* int 0x80: 再读 handle */
```

**收益校准**：`ui_app.h` + `ui_kit` 的现有应用通常每帧 `minios_canvas_bind()` 一次后批量跑旧 `minios_canvas_*`，并不是“每条绘制两次 syscall”。本设计真正的价值是：

- 去掉 `minios_win_*` 偷偷改写 `task.canvas_handle` 的副作用；
- `ui_app_drain_window()` 的 `minios_win_event()`、以及直接手写 `minios_win_draw()` 的程序 syscall 减半；
- 为后续把 `win_enter` 换成显式 `cs*`、彻底移除 `canvas_active` 铺好用户态 ABI。

每个绘制/事件/present 都是两次 syscall。副作用：

- 每次操作多一次用户/内核切换；
- `task.canvas_handle` 被用户态可见地改写，事件循环里容易残留“上一个窗口”的绑定；
- 内核 `canvas_active` 全局游标仍被旧绘制原语依赖，没法彻底移除；
- `MINIOS_WIN_ANY` 的 wait 也是“先 bind 某个窗口再等”，无法表达“任意窗口”。

## 2. 设计选择

采用 **SYS_WIN_CTL 扩展 op（handle 参数）**，不新增 syscall 号。

理由：

- 不破坏 `SYS_CANVAS_CTL` 旧 ABI；
- 不需要一次性把所有 `ui_kit` 调用点改成显式 `cs`；
- 内核可以在一次 syscall 内完成“校验 handle → 临时绑定 → 调旧原语 → 恢复”，
  用户态不再需要 `minios_canvas_bind()`；
- 旧应用/旧 `ui_kit` 继续走 legacy，不受影响。

**不采用**：

- 新开 `SYS_WIN_DRAW/EVENT/...` 一组 syscall 号：ABI 面更大，和现有 46 的 op 空间重复；
- 一次性把 `canvas_active` 全量参数化：改动面太大，和本设计解耦；
- 命令环/异步合成：UP + 单核，收益不足。

## 3. 新增 op 表（SYS_WIN_CTL = 46）

寄存器映射：`EBX=op`、`ECX=handle`、`EDX=arg`（与现有 syscall 46 一致）。

| op | 名称 | ECX | EDX | 返回 |
|---|---|---|---|---|
| 10 | draw | handle | `struct gui_canvas_cmd *` | 0 / -1 |
| 11 | event | handle | `struct gui_canvas_event *` | 1 有事件 / 0 无 |
| 12 | present | handle | 0 | 0 / -1 |
| 13 | batch | handle | on | 0 / -1 |
| 14 | capture | handle | flags | 0 / -1 |
| 15 | config | handle | `struct gui_canvas_cfg *` | 0 / -1 |
| 16 | title | handle | `const char *` | 0 / -1 |
| 17 | size | handle | `int wh[2]` | 0 / -1 |
| 18 | wait | handle 或 `MINIOS_WIN_ANY` | timeout_ms | 1 / 0 |

约束：

- `handle == 0`（`MINIOS_WIN_NONE`）在新 op 中**一律非法**；legacy op3 bind/旧 canvas 路径仍保留 0 的语义。
- `MINIOS_WIN_ANY`（0xFFFFFFFF）只在 op18 合法，且必须在 `win_enter` **之前**分支到 op8；不能进入 slot 查找。
- op9 未使用，保留。

保留：

- op0 create、op1 destroy、op2 focus、op3 bind、op4 info、op5 close、op6 hide、op7 show、op8 wait_any。

`MINIOS_WIN_ANY` 在 op18 中可选：若 `handle==0xFFFFFFFF`，直接转 op8 wait_any。

## 4. 内核流程

### 4.1 临时绑定 helper

```c
static int win_enter(u32 handle, u32 *saved) {
    if (current_task <= 0 || current_task >= task_cap)
        return -1;
    if (handle == 0u || !gui_canvas_handle_ok(handle))
        return -1;
    *saved = tasks[current_task].canvas_handle;
    tasks[current_task].canvas_handle = handle;
    return 0;
}

static void win_leave(u32 saved) {
    if (current_task > 0 && current_task < task_cap)
        tasks[current_task].canvas_handle = saved;
}
```

`win_enter` 在 syscall 的 IF=0 区间内运行；`win_leave` 必须在返回用户态前执行。

若 `saved` 指向的旧窗口在 wait 阻塞期间被销毁，`win_leave(saved)` 会写回一个过期 handle；之后任何依赖它的 syscall 都会被 `handle_ok` 拒绝。调用方若需要继续绘制，应显式重新 bind。这是“恢复旧值”相对“永久覆盖”的代价，必须在文档/SDK 注释中写明。

### 4.2 draw

```c
struct gui_canvas_cmd cmd;
if (!canvas_cmd_from_user(&cmd, a2)) { r=-1; }
else if (win_enter(a1, &saved) < 0) { r=-1; }
else { r = gui_canvas_cmd(&cmd); win_leave(saved); }
```

`canvas_cmd_from_user()` 必须从旧 `sys_canvas_cmd` 抽出，但不要照搬 `!cmd.text && cmd.op != 4` 这种魔数；按“是否需要 payload”显式分流：

- `op == 4`（text）：`text && len <= 256 && user_ptr_ok(text, len)`；
- `op == 7`（8bpp blit）：`text && w/h 合法 && len >= w*h && user_ptr_ok(text, w*h)`；
- `op == 9`（circle batch）：`text && len <= 10240 && len % 20 == 0 && user_ptr_ok(text, len)`；
- `op == 10`（32bpp blit）：`text && w/h 合法 && len >= w*h*4 && user_ptr_ok(text, w*h*4)`；
- 其他 op：不要求 text，但 `text != NULL` 时也要校验 `len`（防止未来 op 误用）。

注意 `user_ptr_ok(ptr, 0)` 的边界：`ptr != NULL && len == 0` 必须显式拒绝 payload op，不能把内核指针当合法地址放过。**只 `copy_from_user` 结构体是不够的**：`gui_canvas_cmd()` 会直接解引用 `cmd->text`。

### 4.3 event

```c
struct gui_canvas_event ev;
if (!user_ptr_writable(a2, sizeof(struct user_canvas_event))) { r=0; }
else if (win_enter(a1, &saved) < 0) { r=0; }
else {
    r = gui_canvas_event(&ev);   /* 已 qtail++ */
    win_leave(saved);
    if (r && !canvas_event_to_user(a2, &ev)) r=0;
}
```

- 不能直接 `copy_to_user(a2, &ev, sizeof(ev))`：现网 `sys_canvas_event()` 是逐字段转成 `struct user_canvas_event` 再拷贝；内核内部结构以后加字段/改对齐时，直接整块拷贝会静默破坏 ABI 或泄露内核栈。
- 抽 `canvas_event_to_user(u32 out, const struct gui_canvas_event *ev)`，旧 `sys_canvas_event` 与 op11 共用。
- 必须先 `user_ptr_writable` 再弹事件；否则事件已被消费、拷贝失败后应用永远收不到。
- 静态断言同时覆盖 `sizeof(struct user_canvas_event)` 与 `sizeof(struct gui_canvas_event)`。

### 4.4 wait

```c
if (a1 == MINIOS_WIN_ANY) { task_canvas_wait_any_block(a2, frame); return; }
if (win_enter(a1, &saved) < 0) { SYS_RET(frame)=0; return; }
task_canvas_wait_block(a2, frame);
win_leave(saved);
return;
```

wait 会阻塞并切换任务；`task.canvas_handle` 在阻塞期间保持临时值，醒来后恢复。安全依据：

- 同一 task 阻塞期间不会执行另一个 syscall（单线程、IF=0）；
- 其他任务只能通过 handle 访问，且 handle 有 owner 校验，不能 destroy 本进程窗口；
- task_exit/kill/task_free 会清 `canvas_handle` 并 release owner，因此 kill/SIGSTOP 不会留下临时绑定；
- `canvas_handle` 是 task 私有字段，其他任务看不到。

注意既有“伪唤醒”：`kernel_wake_canvas_owner(pid)` 只按 pid 唤醒，同进程另一个窗口来事件也会唤当前 wait；醒来后 `task_canvas_wait_block()` 重查目标 handle，无事件会返回 0，看起来像提前超时。本设计不改变该语义；若要严格 per-window wait，应改为“无事件继续阻塞”，但那会改变旧 op13 行为，不在本批范围。

### 4.5 present / batch / capture / config / title / size

- present：`win_enter` → `gui_canvas_present()` → `win_leave`。
- batch：`win_enter` → `gui_canvas_batch(on)` → `win_leave`。
- capture：`win_enter` → `gui_canvas_capture(flags)` → `win_leave`。
- config：`copy_from_user(cfg)` → `win_enter` → `gui_canvas_config(&cfg)` → `win_leave`。
- title：`copy_str_from_user(k_title, 32, a2)` → `win_enter` → `gui_canvas_set_title(k_title)` → `win_leave`。`cs->title` 只有 32 字节（31 字符 + NUL），不能按 64 拷；`a2 == NULL` 返回 -1，不当作“清空标题”。
- size：`win_enter` → 取 `int wh[2] = {gui_canvas_w(), gui_canvas_h()}` → `win_leave` → `copy_to_user(a2, wh, 8)`。SDK 侧必须用局部 `int wh[2]` 接收，再分别写 `*w/*h`，不能把调用者的两个独立指针直接传给内核。
- op17 与 op4：op4 返回完整 `gui_win_info`（含 title/flags/visible），op17 只是轻量 size 快捷路径；保留 op17 是为了 `minios_win_size()` 不引入完整结构拷贝，但两者语义必须一致。

## 5. SDK 改动

- `minios_win_draw()`：去掉 `minios_canvas_bind`，改为 op10。
- `minios_win_event()`：去掉 bind，op11。
- `minios_win_present/batch/capture/config/title/size`：op12–17。
- `minios_win_wait()`：op18；`MINIOS_WIN_ANY` 仍转 op8。多窗口事件循环应统一用 `minios_win_wait(MINIOS_WIN_ANY, ...)`；单窗口 `minios_win_wait(win, long_timeout)` 在同进程其他窗口有事件时会被伪唤醒并返回 0，SDK 注释必须写清。
- `minios_win_draw` 的 `struct minios_canvas_cmd` 指针直接传内核，内核 `copy_from_user`。
- legacy `minios_canvas_*` 不变；`minios_canvas_bind` 保留给旧代码/特殊场景。

## 6. 错误语义

| 情况 | 返回 |
|---|---|
| 无效 handle / 非本进程 | draw/config/title/size/batch/capture/present 返回 -1；event 返回 0；wait 返回 0 |
| `handle==0` | 一律 -1 / 0；不得回退到 legacy canvas |
| 用户指针不可读/写 | -1（event 返回 0） |
| 已收到 close 请求、尚未 destroy | **允许**绘制/事件；`close_pending=1` 不是终态 |
| 已 destroy / 已 close_slot | 拒绝；`handle_ok` 的 `open` 校验已覆盖 |
| wait 超时 | 0 |
| wait 有事件 | 1 |

`gui_canvas_handle_ok()` 已校验 handle/owner/open；新 op 额外拒绝 `handle==0`。注意 `gui_win_close()` 只置 `close_pending`，不会把 `open` 清零；只有 destroy/close_slot 才 `open=0`。因此关闭确认窗打开期间，主窗仍可绘制。

## 7. 兼容性

- `SYS_WIN_CTL` 旧 op 0–8 行为不变；
- `minios_canvas_bind` 仍写 `task.canvas_handle`，旧 `ui_kit`/旧 app 继续工作；
- 新 API 不再依赖用户态 bind，但不阻止用户显式 bind 后调用旧 API；
- **行为变化**：旧 `minios_win_*` 会把 `task.canvas_handle` 永久改成目标窗口；新协议恢复旧值。依赖该副作用的外部代码需要自己 `minios_canvas_bind()`；树内 `ui_app`/Notepad/Files/Paint 已显式 bind，需逐个 demo 回归。
- 不改变 `canvas_state.handle/gen/owner_pid` 语义；
- 不改变窗口生命周期/close 请求语义；
- 在 `gui.h`/`rt_syscall.h`/`mpy_port/syscall.h` 加静态断言：`sizeof(struct gui_canvas_cmd)==28`、`sizeof(struct gui_canvas_event)==32`。

## 8. 测试计划

1. `python c/build_c.py` + `tools/smoke_test.py`；
2. `MULTIWIN`、`UIDEMO`、`FDEMO`、`WDEMO`、Notepad（main+properties+find+confirm）；
3. 连续 `uidemo` 3 次，验证 handle 复用/焦点；
4. 无效 handle、`handle==0`、跨进程 handle、已 destroy handle：draw/event/wait 返回错误且不崩溃；
5. `cmd.text` 指向内核地址 / 不可读地址：draw 返回 -1，不画内核内存；坏 event 指针：事件不被消费；
6. `win_enter/win_leave` 后 `task.canvas_handle` 必须等于进入前值（调试断言）；
7. syscall 计数：给 `SYS_WIN_CTL` op10/op11 加计数器，确认 draw/event 从 2 次降为 1 次、bind 调用为 0；
8. `MINIOS_WIN_ANY`/直接 wait 1 秒的唤醒次数，不能拿 `ui_app_run(16ms)` 当基准；
9. 关闭确认窗打开时 owner 阻塞仍成立；close 请求后主窗仍可绘制；
10. wait 阻塞中 kill 该进程，随后重新启动 `uidemo` 三次，验证槽复用无残留。

## 9. 迁移步骤

1. 加 op10–18 内核实现 + `gui_canvas_handle_ok`/open 校验；旧 SDK 不动；
2. 改 `minios_win_draw/event/present/batch/capture/config/title/size/wait` 内联/rt；
3. 跑全量 demo + smoke；
4. 用 syscall 计数确认双调用消失；
5. 保留 `minios_canvas_bind` 作为 legacy，不删除。

## 10. 风险与边界

- `win_enter/leave` 期间 `task.canvas_handle` 被临时改；syscall IF=0，无并发；wait 阻塞期间仅本 task 可见，安全。
- `canvas_active` 仍可能被旧路径改写；新 op 每次重新 `canvas_current_slot`，入口 `canvas_active_matches` 断言仍有效；`cmd/present/config/batch` 都重新解析 slot，`event/title/size/capture` 只走 `canvas_current_slot_only()`，所以不需要额外恢复 `canvas_active`。
- 不解决“绘制原语内部仍用全局游标”的长期问题；这是下一步独立重构。
- 不改变 UP-only 前提；SMP 仍需重新设计。
- 不做异步 present/命令环；present 仍在 syscall 内完成。

## 11. 不做

- 不新增 syscall 号；
- 不做 handle → `cs*` 的全量参数化；
- 不做可抢占合成器；
- 不删除 legacy `minios_canvas_*`；
- 不改 `SYS_CANVAS_CTL` 旧 op 语义。

## 12. 实现状态

已实现：

- `win_enter/win_leave`（拒绝 0、current_task 边界、恢复旧绑定）；
- `canvas_cmd_from_user()`：op4/7/9/10 payload 显式校验；
- `canvas_event_to_user()`：旧 `sys_canvas_event` 与 op11 共用；
- op10 draw、op11 event、op12 present、op13 batch、op14 capture、op15 config、op16 title、op17 size、op18 wait；
- SDK `minios_win_draw/event/wait/batch/present/capture/config/title/size` 改为单次 syscall；
- `MINIOS_WIN_ANY` 走 op18→op8 分支。

验证：`build_c.py`、`smoke_test.py`、`ui_close_test`、`ui_modal_test`、`MULTIWIN/UIDEMO/FDEMO/WDEMO`、Notepad（Ctrl+F）全部通过。

已知未做：op17 与 op4 信息字段重复但保留；单窗口 wait 的伪唤醒仍存在，多窗口请用 `MINIOS_WIN_ANY`；`canvas_active` 全局游标仍未完全移除。
