# MiniOS UI Runtime v2 设计稿评审报告

> **评审对象**：[docs/ui-runtime-v2-design.zh-CN.md](ui-runtime-v2-design.zh-CN.md)
> **评审方式**：两个独立 subagent 并行审查 —— 一个做代码落地性核对（逐条对照 `c/gui.c` / `c/kernel.c` / `c/interrupts.asm` / SDK），一个做架构与完整性审查（需求覆盖、API、锁模型、分阶段）。
> **结论**：**方向正确，但不能按当前稿直接进入 Phase 2/3。** 代码审查者给“有条件可落地”；架构审查者给 **6/10**，认为它仍是“架构 RFC + 愿望清单”，不是可实施规范。
> **本次未修改设计稿正文**；下面的 P0 是修订 v2.1 前必须解决的问题。

---

## 1. 两个审查者的共识

### 1.1 做得好的地方

1. **现状诊断准确**：`canvas_state`（`c/gui.c:149`）、`canvas_active` 宏（230–242）、`canvas_slot_for_owner`（1048）、`gui_canvas_open`（4370）、`gui_canvas_release_owner`（4566）、`win_add`（1308）、`canvas_push_event`（4137）等行号均对得上；“单进程单画布 + 全局 active”的根因判断正确。
2. **v1 不做共享地址空间线程的判断正确**：多窗口用单线程事件循环即可；把中文“显示”和 IME“输入”分开，也符合 1.44 MB 软盘 OS 的现实。
3. **窗口对象方向正确**：16-bit slot + 16-bit generation 句柄、每窗口事件队列、`refs` + ZOMBIE 延迟释放、back buffer 延迟分配、`WAIT_ANY` 轮转，都是这个规模下合理的做法。
4. **第 4 个 syscall 参数的分析正确**：`pusha` 帧为 EDI/ESI/EBP/ESP/EBX/EDX/ECX/EAX，`SYS_ARG4 = [1] = ESI` 成立；`syscall_stub` 无需修改；MiniCC 的 `'S'` 约束映射到 ESI（`c/minicc/src/asm_x86.c:4006`），`"S"(a4)` 可用。
5. **外部 `MFT2` 字体包 + 内核只认格式**、结构体带 `size` 前缀、旧 ABI 保留，都是有节制的设计。
6. **许可意识好**：明确把 GPL/OFL 字体列为最大阻塞项，没有直接塞字体。

### 1.2 总体判断

- **窗口模型/句柄/事件队列**：方向对，但 ABI 和生命周期没有闭合。
- **UI 工具链**：布局/字体/复合控件的需求判断对，但 API 大量只有结构体，没有可调用函数；最关键的是“控件到底画到哪个窗口”没有定义。
- **锁模型**：GUI 锁方向对，但 compositor 的 UAF/tearing 规则缺失，而且被排到 Phase 5，晚于多窗口上线。
- **分阶段**：Phase 1 实际是“重写 gui.c 的窗口层”，不是小改；Phase 3 的中文字体验收没有合规资产就无法完成。

---

## 2. P0：实现前必须解决

### P0-1 多窗口的“绘制目标”完全没有定义（最致命）

设计稿 §2.1 说“内核 API 显式传 handle，不再有全局当前画布”，但 SDK 完全不是这样：

- `ui_ctx_init()` 调 `minios_canvas_size()`（`sdk/include/ui_kit.h:180-186`）；
- `ui_ctx_begin_frame()` 调 `minios_canvas_clear()`，`ui_ctx_end_frame()` 调 `minios_canvas_present()`（`ui_kit.h:261-280`）；
- `ui_card.h` / `ui_kit.h` 里有 **152 处**直接调用 `minios_canvas_*`（`ui_card.h` 37 处、`ui_kit.h` 115 处）；
- 所有 widget（按钮、文本、进度条）都直接走 `minios_canvas_rect/text`。

因此 §10.2 的：

```c
minios_win_batch(w->win, 1);
ui_ctx_begin_frame(&w->ui);
draw_window(w);
ui_ctx_end_frame(&w->ui);
```

**实际仍会清空/绘制/呈现 default window**，Properties/Find 会画进主窗口；中文文本也仍走 8×8 `op 4`，到不了 `SYS_WIN_TEXT`。

**必须二选一，并写进设计稿正文：**

- **方案 A（干净但贵）**：所有绘制原语显式接收 `UiDraw *`/window handle，`ui_kit.h`/`ui_card.h` 全部改 `_r` + target 参数；工作量约 152 处调用点。
- **方案 B（推荐 MVP）**：新增每 task 的 `cur_win`，由 `win_begin_draw(handle)` / `win_present(handle)` 绑定；旧 `minios_canvas_*` 在 `cur_win != 0` 时路由到 `cur_win`，否则路由 `default_win`。旧 app 从不设置 `cur_win`，天然兼容。这是“唯一允许的进程内隐式状态”，必须在文档里明确写成例外。

同时 `ui_ctx_event()` 的形参要从旧 `minios_canvas_event` 改成新 `minios_win_event`，或加 `ui_ctx_event_win()` 适配层。

### P0-2 新旧 Canvas flags 值直接冲突，旧应用会变行为

旧值（`c/gui.h:73-76`、`sdk/include/minios.h:31-34`）：

```text
FIXED_SIZE=1  CLOSE_CONFIRM=2  DESKTOP=4  FULLSCREEN=8
```

新值（设计稿 §3.5）：

```text
RESIZABLE=1  FIXED_SIZE=2  CLOSE_CONFIRM=4  DESKTOP=8  FULLSCREEN=16
```

具体后果：

- Notepad 传旧 `CLOSE_CONFIRM=2`（`sdk/apps/notepad/main.c:1491`）→ 新解释为 `FIXED_SIZE`，**未保存确认消失**；
- Files 传旧 `DESKTOP=4`（`sdk/apps/files/main.c:1605`）→ 新解释为 `CLOSE_CONFIRM`，**桌面窗口不再是桌面**；
- `minios_canvas_config()` 原样透传 flags（`c/minicc/rt/rt_minios.c:243-252`），设计稿 §4.8 没有值翻译。

**改法**：保留旧值域，在 `gui_canvas_config` 中显式翻译；或新 flags 整体挪到高位（例如从 `0x100` 起）；或把旧窗口和新窗口的 `flags` 域分离。绝不能复用同一低位数值。

### P0-3 compositor 与 close/resize 的 UAF 是确定存在的

- `draw_canvas()`（`c/gui.c:3357-3407`）直接读 `cs->buf`；`gui_redraw()` 在 task 0 主循环执行（`c/kernel.c:10026/10096`），可被 IRQ0 抢占切到用户任务（`c/kernel.c:1477` → `sched_timer_tick`）。
- 用户任务在 `SYS_CANVAS_CTL op 0` 里 `gui_canvas_close()`：`gui.c:4611-4615` 立即 `kernel_free_pages_ptr(canvas_buf/back)` 并清零；resize 路径 `canvas_ensure_buf()` 在 `gui.c:3999-4000` 释放旧 buf。task 0 恢复后沿 `src` 读已释放页：轻则把别的进程数据拷进显存，重则 #PF/BSOD。
- `redraw_busy`（`gui.c:5337-5346`）只防 task 0 重入，不防跨 task；`damage_lock` 也不覆盖 `draw_canvas`。

**改法（必须 Phase 1/2，不能等 Phase 5）**：

1. compositor 在 `gui_lock` 下解析 `win + surface` 并 `refs++`；
2. 解锁后再拷贝/合成；
3. 拷贝完 `refs--`；
4. `win_destroy`/resize 只置 `ZOMBIE` 并换指针，`refs==0` 才释放；
5. **解锁后禁止再用 `canvas_slot_for_window(id)` 二次解析**（槽位可能已复用）；
6. resize 采用“新 buffer 就绪后原子发布，旧 buffer 延迟释放”，不要沿用 `canvas_ensure_buf` 的就地换指针 + 立即 free。

### P0-4 `task_exit` 会从 IRQ0 进入，与“gui_lock 只在 task 上下文”冲突

- `irq0_handler()`（`c/kernel.c:1477`）→ `sched_timer_tick()`（4465）在 `kill_pending`/`sig_pending` 分支直接调用 `task_exit(0xFFFF)`（4485-4493）。
- `task_exit()`（4542）先 `set_cr3(sched_safe_pdpt)`，再 `gui_canvas_release_owner(pid)`（4554-4557）。**GUI 释放路径今天就在中断上下文、且已切走用户地址空间里执行。**
- 设计稿 §6.1 禁止 IRQ handler 拿 `gui_lock`，§3.10 却要求 `task_exit` 走 `gui_lock` 并释放 surface。照稿实现只能死锁/破坏规则，或在 IRQ 里 `kernel_free_pages_ptr`（违反“锁内不释放”）。
- `task_kill_pid()` 先 `task_free_frames(target)`（5078）再 `gui_canvas_release_owner`（5089）；若 `win_group` 从 task 帧池分配，会被先释放。

**改法**：退出清理拆两段：

- **IRQ 安全段**：摘链、置 ZOMBIE、清 capture、`ev_seq++`、唤醒等待者；不分配、不释放、不 `copy_to_user`。
- **task 0 延迟段**：释放 surface / `win_group` / sync 对象。
- `task_kill_pid` 必须先 release GUI 再 `task_free_frames`；`win_group` 独立页分配或延迟释放。
- 禁止向正在退出的进程投递 `CAPTURE_LOST`。

### P0-5 free list / slot 复用与现有稠密 ID 表冲突

当前 `win_add()` 单调增长 `win_live`（`gui.c:1308-1319`），控制台窗口固定占 `WIN_C0..7`，`wins[id].title` 指向 `canvases[].title`。全文件有：

- **81 处 `win_live`**；
- **155 处 `wins[]/zorder[]` 直接下标**；
- **11 个 `for (i < win_live)` 的 zorder 循环**；
- 11 个 hit-test 范围 `HIT_*_BASE + win_live`（任务栏/最小化/最大化/关闭/列表）。

若引入 free list 并把已释放 id 回收，`id >= 0 && id < win_live` 的合法性判断（`list_show()`、`focus_fallback()`、`canvas_visible_bounds()` 等）会把 FREE/已复用的槽当成有效窗口；`HIT_TB_WINDOW_BASE + id` 也会错位。

**改法（MVP）**：v1 **保留稠密固定数组**（32 项一次分配），`win_live` 不缩短，用 `state == WIN_OPEN` 做唯一有效性判断；控制台/desktop 槽永久 pinned；generation 只出现在用户句柄里；slot 复用推迟到 Phase 2，且先替换全部 `id < win_live` 判断和 hit 范围。这样不需要 81 处立刻重写。

### P0-6 工具窗/对话框创建 API 缺 parent，示例自相矛盾

§3.5 规定 `WIN_F_TOOL`/`WIN_F_MODAL` 必须有 parent（设计稿 L311），但运行时封装 `minios_win_create(title,w,h,flags)` 没有 parent 参数（§4.10）；只能先创建 top-level 再 `set_parent`，而 `set_parent` 发生在窗口已进入 z-order/任务栏之后，副作用未定义。

附录 D 示例先 `minios_win_create(..., MINIOS_WIN_TOOL)` 再 `set_parent`（§14.D），**正好违反自己的规则**。

**改法**：新增

```c
minios_win_t minios_win_create_ex(const struct minios_win_create *req);
```

parent/flags 一次传入；`set_parent` 禁止改变 top-level ↔ tool/dialog 类型，只允许同类型换 owner；加 parent 环检测和最大深度。

### P0-7 `UiApp`/`UiWindow` 不可实现：没有回调、没有 user、`draw_window()` 未定义

- `UiWindow` 只有 `win/ui/frame/flags/dirty/need_layout/owner/next`，**没有 `void *user`，没有 `on_event/on_draw/on_close`**。
- §10.2 让 `ui_app_pump()` 调 `draw_window(w)`，但 `draw_window` 既不是 API 也没有注册点；同一段说“交给 app 的 on_close”，结构体里没有这个字段。
- `ui_app_pump()` 每次只 `minios_win_wait(ANY,&ev,timeout)` 一次，没有 drain 循环；事件突发时每处理 1 个事件就重绘所有 dirty 窗口；`ui_app_run()` 的退出条件未定义。

**改法**：补

```c
typedef struct UiWindow {
    ...
    void *user;
    int (*on_event)(UiWindow *, const struct minios_win_event *);
    void (*on_draw)(UiWindow *);
    void (*on_close)(UiWindow *);
} UiWindow;
```

并定义 `ui_app_drain()` / `ui_app_pump()` 的 drain → tick → 统一重绘顺序，以及 `ui_app_run()` 的退出条件。

### P0-8 新事件 ABI 不闭合，`ui_ctx_event()` 无法迁移

- 旧事件只有 `MINIOS_EV_MOUSE_DOWN..FOCUS` 1–10；设计稿使用 `WIN_EV_CLOSE/OVERFLOW/MODAL_BLOCK`、`FOCUS(1/0)`、`CAPTURE_LOST`，但没有给新编号，也没有说明焦点状态放在哪个字段。
- 旧 `struct minios_canvas_event` 有 `closed`；新 `struct minios_win_event` 没有。`ui_ctx_event()` 第一件事就是判断 `ev->closed`。
- 内核 `struct win_event`（`type,seq,win,...`）和 ABI `struct minios_win_event`（`size,type,win,seq,...`）字段顺序不同，又没有说明由 syscall 逐字段转换；直接 `copy_to_user` 会错位。
- 鼠标事件没有屏幕坐标，跨窗口拖放（Paint 调色板 → 画布）无法实现；也没有 `MOVE/MINIMIZE/RESTORE` 事件。

**改法**：把事件 ABI 作为正文写死：新 `MINIOS_EV_*` 常量段、`FOCUS` 的 gained 字段、`closed/reason`、屏幕坐标 `gx/gy`、内容区 `width/height`；内核与 SDK 只保留一个 canonical 结构 + `static_assert(sizeof(...) == N)`；syscall 层逐字段或同布局拷贝。

### P0-9 布局 API 缺交叉轴尺寸，除 `STRETCH` 外不可用

`ui_layout_row(frame, items, n, gap, pad, align, justify, out)` 只有一个 `UiSize items[]`，`UiSize` 只有 `kind/value/min/max`，**没有每个 item 的交叉轴尺寸**；算法第 7 步却说“按 item 的 h（col 则 w）放置”——这个 h 从哪来？示例只因为用了 `UI_ALIGN_STRETCH` 才不暴露。

同时：

- `UI_SIZE_CONTENT` 要求调用者先测量，但 `ui_text_width()/ui_text_height()` 没有声明/实现；
- `UIScroll` 的 clip 需要内核 `push_clip`，但 `ui_scroll_begin()` 没有窗口参数，又回到 P0-1；
- 没有基线对齐（`UI_ALIGN_BASELINE`），不同字号的 Row 无法对齐；
- 溢出时“从最后一项开始截断”会静默吃掉控件，与验收“rect 精确匹配”冲突。

**改法**：改成 `UiItem { UiSize main, cross; }`，或给 `ui_layout_row` 增加 `const UiSize *cross`；补 `UI_ALIGN_BASELINE`、`frame-local` 坐标说明、溢出标志（clamp + `overflow` 返回，不静默截断）、舍入规则；补 `ui_text_measure()` / `ui_text_layout()` 签名。

### P0-10 超时语义自相矛盾，等待字段/定时器路径未覆盖

- §6.3 写 `timeout_ms == 0` 表示无限等待；
- §6.4 写 0 = 立即返回、`0xFFFFFFFF` = 无限；
- §4.2 `SYS_WIN_EVENT` 又是 0 = 非阻塞、`0xFFFFFFFF` 无限。

同一个 ABI 三套语义，实现必然错一个。

另外：

- `struct task` 只有 `wait_kbd/wait_fdc/wait_canvas/wait_pipe/wait_mutex`；定时器唤醒只清 `wait_fdc/wait_canvas`（`c/kernel.c:4472-4478`），**不清 `wait_obj`/新等待字段**。若 `kwaitq_sleep(timeout)` 超时醒来但队列项还在，之后会被 `wake_one` 二次唤醒，或把已复用 slot 弹出。
- §6.3 的 `struct kwaitq` 没有 `seq` 字段，但第 3 步要求记 `wait_seq = q->seq`。

**改法**：统一为 `0 = 非阻塞，0xFFFFFFFF = 无限，其余毫秒并 clamp 60000`（与 `task_canvas_wait_block` 一致）；`struct task` 加 `wait_win/wait_obj/wait_seq`；定时器超时和唤醒路径都在关中断下同时清字段、出队；`kwaitq` 补 `seq` 或删掉该描述。

### P0-11 `SYS_SYNC` / `SYS_FLOCK` 在 v1 不可测，且误导优先级

- v1 没有线程，单线程应用锁自己的 mutex 不是 no-op 就是自锁；`cond_wait` 没有第二个线程发 signal；`ROBUST` 的 owner death 需要“同进程另一线程”才可达，进程退出时对象本来就被销毁。
- 句柄仅本进程有效，`SYNC_NAMED` 明确不做；跨进程协作没有消费者。
- Phase 5 的“owner death / cond broadcast / 两个进程共享”验收无法构造，只能造假线程测试，ABI 语义会被未验证实现固化。
- 更糟的是它会让评审误以为“锁已经解决”，而真正的 GUI/compositor 竞争（P0-3）反而被排到 Phase 5。

**建议**：v1 **只保留 syscall 号 + 一页 ADR + `ENOSYS`**，不实现 `sync_obj`/`kwaitq`/robust/cond；`SYS_FLOCK` 同理延后。Phase 5 改成 `gui_lock` + surface refcount + compositor 快照 + kill/capture/窗口压力测试。

---

## 3. P1：建议实现前调整

1. **Phase 顺序**：`gui_lock` + surface refcount 必须在 Phase 1/2，而不是 Phase 5；Phase 1 验收“kernel.bin/image 尺寸不变”不可能，应改为“不超上限”。
2. **`gui_lock` 不能跨整帧拷贝**：3 MiB front 在 IRQ-off 下 memcpy 到 LFB 是几十毫秒级，会丢键鼠、拖慢 FDC/ATA/网络。必须 refcount + 解锁后拷贝。
3. **用户指针校验**：`user_ptr_ok/user_ptr_writable` 是 `kernel.c` 的 static 函数，`gui.c` 调不到；v2 绘制/文字 syscall 必须在 kernel.c 先验 `text+len`、blit `w*h*bpp` 溢出/上限，再进 gui.c。
4. **懒分配 back**：`gui_canvas_batch(1)` 现在会把 front 拷到 back（`gui.c:4629-4639`）；v2 第一次 batch 分配 back 后必须立即做同样拷贝，否则首帧是未初始化内存；`trim_back` 不能在 batch/draw_owner 非 0 时回收。
5. **帧池不是“8 MiB”**：`FRAME_POOL_START=0x00800000` 只是起点，池大小由 E820 决定；真正约束是 `kernel_alloc_pages_zero` 要连续页，`canvas_ensure_buf` 还要求 `free_frames >= pages*2+32`。surface 预算应写“连续页 + 总量”双阈值。
6. **字体预算不一致**：§8.2 算 150–160 KB，§11.2/§11.3 写“~110 KB”。MiniFS 空闲 632 扇区（323,584 B）；150–160 KB 后只剩 ~160 KB，再放 MULTIWIN/FileDialog 演示后接近 128 扇区（64 KB）保留线。建议 Phase 3 先上 12×12 子集（约 120 KB），16×16 后置。
7. **旧 `canvas_open` 第二次调用行为**：现状会重新 `canvas_ensure_buf`、重置 x/y/w/h/flags、清 batch/capture、`focus_window`、`mark_taskbar`；设计稿 §4.8 改成“只更新 title 并返回 0”，可能改变游戏/Edit 的重置/聚焦行为。建议保持旧行为，或在 default_win 上完整复用现有初始化逻辑。
8. **焦点/捕获语义变化**：现状失焦只 `canvas_release_keys()` + 清 mouse lock，不清 `key_capture`；`gui_canvas_capture()` 也允许非焦点画布设置键盘捕获。设计稿要求失焦清 `kbd_capture`，可能打断旧游戏。建议 v1 保持现状，或用新 flag 显式启用。
9. **zorder 只存 top-level 是重构**：现状 zorder 含控制台/画布/desktop；任务栏/Alt-Tab 用 `list_show/list_step`。拆成“top-level 列表 + owner 子层”要同步改 11 个 zorder 循环和 hit-test；建议 Phase 2 用派生视图兼容，不要直接改 zorder 语义。
10. **事件/绘制 ABI 的 `static_assert`**：内核与 SDK 各定义一次结构，必须加 `_Static_assert(sizeof(struct minios_win_event)==48, ...)` 等；否则两边改字段就会错位。
11. **`minios_sync()` 命名冲突**：`sdk/include/minios.h:251` 已有文件系统 `minios_sync()`（SYS 23）；新同步对象应叫 `minios_syncobj_*`。
12. **`_Atomic` 与 C++**：`<stdatomic.h>`/`_Atomic int` 放进 C/C++ 共用头有 C++ 兼容风险；应 `#if !defined(__cplusplus)` 隔离，或改用 `__c11_atomic_*` 并验证 C++ 探针。

---

## 4. 与代码不符的事实错误（应修正设计稿）

| # | 位置 | 错误 | 事实 |
| --- | --- | --- | --- |
| 1 | §4.5 | 旧 `gui_canvas_cmd` 是 28 B | 是 **32 B**（8×u32，`c/gui.h:47-53`） |
| 2 | §4.4 | 旧 `minios_canvas_event` 是 28 B | 是 **32 B**（8×u32，`sdk/include/minios.h:178-185`） |
| 3 | §1.3 | `gui_irq_save/restore` 只用于窗口表扩容 | 还用于 `term_attrs`（`c/gui.c:2119`）和 console 表（`c/gui.c:2145`） |
| 4 | §1.1 | 隐藏窗口“参与任务栏/Alt-Tab 扫描” | `list_show()` 会过滤已关闭画布（`c/gui.c:176-183`）；它们只留在 `zorder/win_live` 里空转 |
| 5 | §3.9 | “8 MiB 页帧池” | `FRAME_POOL_START=0x00800000` 只是起点；池大小由 E820 决定；真正限制是连续页 |
| 6 | §8.2 vs §11.2/§11.3 | 字体 150–160 KB vs ~110 KB | 两处不一致；按 12×12 24 B/字 + cmap 估算约 150–160 KB |
| 7 | §4.1 | “frame 偏移”表 | 实际是 32-bit word 下标；漏 `[5]=EDX`；`pusha` 在 `c/interrupts.asm:98`（97 是标签） |
| 8 | §3.2 | slot 0..65534 + gen 1..65535 | `WIN_HANDLE(65534,65535)=0xFFFFFFFF` 与 ANY/NONE 冲突；应限制 gen ≠ 0xFFFF 或规定 0xFFFFFFFF 只作 ANY |
| 9 | §12 Phase 1 | “kernel.bin/image 尺寸不变” | 新增代码必变；应改为“仍 ≤262,144 B / 精确 1,474,560 B” |
| 10 | §3.3/§11.2 | `struct win` ~1.6 KB，32 个 ~64 KB | 若按页分配，每窗口 4 KB，32 个 = **128 KB**；建议一次分配 32 项数组 |
| 11 | §13/§14 | “`c/minicc/rt/include/ui_*.h` 与 `sdk/include` 逐字节同步是 AGENTS 要求” | AGENTS 没有这条；这是仓库现状/惯例，应写成“保持同步（现状逐字节相同）” |
| 12 | §4.1 | `pusha` 帧表“偏移” | 同上，word 下标；`[0]=EDI,[1]=ESI,[2]=EBP,[4]=EBX,[5]=EDX,[6]=ECX,[7]=EAX` |

---

## 5. 需求覆盖度（Gemini 四点）

| 缺口 | 覆盖 | 还差什么 |
| --- | --- | --- |
| 1. Row/Column/Flex | 部分 | 缺交叉轴尺寸；除 STRETCH 外不可用；缺 measure/text layout/基线/溢出策略 |
| 2. 多行文本 + 字体层级/中文 | 部分 | 合规 CJK 字体资产是硬阻塞；`ui_text_layout()` 无签名；TextArea 光标/选择/换行映射未定义；widget 仍走 8×8；FAT32 非 ASCII 文件名目前直接变 `?`（`c/fat32.c:966-974`） |
| 3. FileDialog/TreeView/菜单/Progress/Toast | 部分 | FileDialog 已有雏形但无 `run`/`UiApp` 集成；TreeView/Toast/Dialog 只有结构体；菜单确实支持 `---`、`! `、`[x] `；Toast 画窗口内还是 popup 未定 |
| 4. 单进程多窗口 | 概念最好，API 未闭合 | 绘制目标、flags 冲突、create parent、UiApp 回调、事件 ABI、嵌套 modal、任务栏分组 |

### 额外发现的“中文”缺口

字体渲染只是第一步：FAT32 LFN 是 UTF-16，当前 `fat32.c` 把非 ASCII 直接替换成 `'?'`（`c/fat32.c:966-974`），写回也只写 `(u16)(u8)comp[ci]`（`c/fat32.c:1178-1185`）。**不做 UTF-16↔UTF-8 转换，文件对话框里的中文文件名、路径、`ls` 都会是 `?`。** 这应作为 Phase 3/4 的显式工作项，而不是“字体包加载完就支持中文”。

---

## 6. 两个审查者的分歧与取舍

| 议题 | 代码审查者 | 架构审查者 | 建议 |
| --- | --- | --- | --- |
| 绘制目标 | 方案 B（每 task `cur_win`）推荐 | 方案 A 干净、方案 B 务实，需明确唯一例外 | **MVP 用 B**；长期可迁 A |
| free list | 先保留稠密数组，slot 复用推迟 | 认为 free list 是窗口对象核心 | **同意代码审查者**：Phase 1 不做复用 |
| `SYS_SYNC` | v1 不可测 | 建议只留 ABI 号/ENOSYS | **砍掉 v1 实现** |
| `kmutex v2` | 现有够用，确有竞争再做 | 若砍 SYS_SYNC，v2 可延后 | **延后** |
| zorder 子层 | 直接改风险大，先派生视图 | 需要清晰的全序规则 | **先派生视图，后重构** |
| 字体 | 预算紧，先 12×12 子集 | 合规资产是阻塞 | **先字体管线 + 小子集，16×16 后置** |

---

## 7. 建议的最小可行切片（MVP）

**先做“多窗口最小闭环”，不要先做布局/字体/TreeView/Toast。**

1. **窗口对象地基（不改 ABI）**
   - `c/gui.c` 内部保留 `canvas_active`，把 `canvas_state` 扩成固定 32 槽的 `struct win` 雏形（state/gen/surface/事件队列）；
   - 加 `gui_lock`（可复用 `damage_lock` 的 `pushf; popl; cli` 原语）；
   - surface `refs`；`draw_canvas`/`gui_canvas_close`/`canvas_ensure_buf` 改成“锁内取引用 + 锁外拷贝 + refs 归零释放”；
   - 先修 compositor UAF，不改 syscall。

2. **default_win + `cur_win`**
   - `struct task` 加 `win_group`；
   - 旧 `SYS_CANVAS_*` 在 `cur_win==0` 时路由 default；
   - 新 `SYS_WIN_CTL` 先做 create/destroy/config/focus/batch/present；
   - 双窗口 demo 验证刷新/关闭。

3. **`SYS_WIN_EVENT` + `WAIT_ANY`**
   - `struct task` 加 `wait_win`；
   - 统一超时语义；
   - 事件只投递给 owning 窗口；destroy/kill 唤醒等待者；
   - 事件 ABI 加 `static_assert`。

4. **UI 工具链接窗口**
   - `ui_bind_win(handle)` / `ui_ctx_init_win`；
   - `ui_ctx_begin_frame/end_frame` 先 bind 再 clear/present；
   - `ui_ctx_event_win()` 适配 48B 事件；
   - UIKIT demo 跑 main+tool 两窗口。

5. **最后做字体/文本**
   - `SYS_FONT` + MFT2，先 ASCII + 12×12 小子集；
   - `SYS_WIN_TEXT` + clip 栈；
   - `FONT.MFT` 进 MiniFS，构建脚本检查 reserve；
   - `SYS_SYNC`/`SYS_FLOCK`/TreeView/Toast 全部后置。

**MVP 验收**：Notepad 主窗 + Properties tool + Find modal；Find 打开时主窗不接收输入，关闭后焦点准确回 owner；嵌套一次“未保存”确认后焦点仍正确；50 次开关后 `free_frames` 回基线；kill 持有 capture/modal 的进程后 capture 释放、焦点恢复；旧 Notepad/Files/Paint 的 `CLOSE_CONFIRM`/`DESKTOP` 行为不变；image/kernel/BSS 上限全过。

---

## 8. 结论

- **不要直接按当前稿进入 Phase 2/3。**
- 先补 5 个 ADR：**绘制目标、flags 值域、compositor refcount/生命周期、IRQ 退出清理、事件 ABI**。
- 把 `gui_lock`/surface refcount 前移到 Phase 1/2。
- 砍掉 v1 的 `SYS_SYNC`/`SYS_FLOCK` 实现，只留编号和 ADR。
- 先做“多窗口最小闭环”，布局/字体/复合控件作为可并行的第二阶段。
- 修完 P0 后，这份设计的窗口模型和 UI 分层是可行的；当前最大价值是它把“单 Canvas 根因”和“需要哪些层”讲清楚了，但还不能当施工图。
