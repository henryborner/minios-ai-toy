# MiniOS UI Runtime v2.1 MVP 施工说明（非字体部分）

> **状态**：v2.1 修订稿 / 可实施规范。与 [v2 设计稿](ui-runtime-v2-design.zh-CN.md) 冲突时，以本文为准。
> **依据**：[评审报告](ui-runtime-v2-review.zh-CN.md) 的 P0/P1。
> **范围**：单进程多窗口、窗口级锁、布局引擎、复合控件、`UiApp` 多窗口框架。
> **明确延后**：字体包/CJK 渲染/TextArea 排版（Phase F）；`SYS_SYNC`/`SYS_FLOCK`/线程（Phase 6）；IME、BiDi、emoji、4bpp 字体。
> **目标**：先交付“主窗口 + 工具窗 + 模态对话框 + 布局 + 复合控件”的闭环，不破坏旧 Canvas app，不突破 1.44 MB / 256 KB 上限。
>
> **实施状态（2026-12-09）**：
> - 已完成最小多窗口闭环：`canvas_state.handle/gen/refs`、绑定窗口、`SYS_WIN_CTL` 46 create/destroy/focus/bind、`minios_win_*`/`minios_canvas_bind`、双窗口 demo `MULTIWIN.MEX`。
> - 已完成布局引擎 `sdk/include/ui_layout.h`（Row/Column/Grid/Flex/对齐/overflow）与宿主测试 `c/tests/ui_layout_test.c`。
> - 已通过 `python c/build_c.py`、`python tools/smoke_test.py`；`MULTIWIN.MEX` 在 1024×768 与强制 320×200 下均串口 PASS。
> - 已补：`gui_lock`（事件队列/关闭路径）、`gui_reap_canvases()` 延迟释放（task_exit 不再在 IRQ 里 free surface）、tool 窗口不占任务栏/随 owner 关闭、modal 焦点重定向（`task.modal_handle`）。
> - 已补：**应用决定释放时机**——`minios_win_close()` 只请求关闭，`minios_win_hide/show` 保留/恢复后台窗口，`minios_win_destroy()` 才实际释放；旧 `minios_canvas_close()` 仍立即关闭。
> - 已补：**`UiApp`/`UiWindow` 多窗口框架**（`sdk/include/ui_app.h`）——每窗口独立 `UiCtx`，回调 `on_event/on_draw/on_close`，`ui_app_drain/pump/run`，`UIDEMO.MEX` 跑通 main + tool + modal。
> - 已补 P1：modal 按 owner 扫描并拦截 owner 鼠标/滚轮/标题拖拽；`handle` 精确校验；tool/modal 不进任务栏；hide 保存/恢复 modal 位；close 幂等。
> - 已补：**FileDialog v2**（`sdk/include/ui_file_dialog.h`）——独立 modal、C:/D: 切换、增量扫描（8 项/帧）、Loading/截断提示、compact、打开/保存；`FDEMO.MEX` 跑通。
> - 已补：`UiApp` owner close 递归销毁子窗口并回退 focus；FileDialog 在扫描期间保持 dirty 直到完成。
> - 已补：**TreeView / Toast / PropertyGrid**（`sdk/include/ui_widgets_extra.h`）；`WDEMO.MEX` 跑通树、属性表、Toast。
> - 已补：**嵌套 modal**（`struct task.modal_stack[4]`，创建 push、destroy/hide pop，焦点始终回栈顶）；owner close 在 `UiApp` 层递归销毁子窗口，并由 `on_close` 决定是否放行。
> - 已补：Notepad 的 `Properties` 工具窗与 **真正的 Find/Replace modal 窗口**；Ctrl+F / Ctrl+H 打开，主编辑区被阻塞，键盘输入进入 Find 文本框。
> - 已补：Notepad 的 **Unsaved Changes 独立 modal**：修改后点 `[x]` 会弹出真正的模态确认窗，Discard / Cancel 都走独立窗口，旧 overlay 仅作为创建失败时的 fallback。
> - 已补：Files 的 `Properties` 工具窗、Paint 的 `Palette` 工具窗（均无任务栏、NO_FOCUS 启动）；旧的应用内属性/调色板仍保留作为 fallback。
> - 尚未实现：`gui_lock` 对全部窗口表写入的覆盖、TreeView 懒加载/滚动条细节、自动化 [x]/modal 点击回归。字体仍按 Phase F 延后。

---

## 0. v2.1 相对 v2 的关键修正

| # | v2 问题 | v2.1 决定 |
| --- | --- | --- |
| 1 | 没有“每窗口绘制目标” | **每 task 一个 `canvas_handle`（绑定窗口）**；`minios_canvas_bind(handle)` 后，旧 `minios_canvas_*` 全部路由到该窗口；新 API 内部先 bind 再调旧原语 |
| 2 | 新旧 flags 数值冲突 | 旧 `GUI_CANVAS_*` 值 **1/2/4/8 原样保留**；新窗口 flags 从 **0x100** 起；旧 API 入口做显式翻译 |
| 3 | compositor UAF | `canvas_state.refs`；compositor 在 `gui_lock` 下取 ref，锁外拷贝，`refs==0` 才释放；close 只置 CLOSED，延迟回收 |
| 4 | `task_exit` 从 IRQ0 进入 | 退出清理拆两段：IRQ 安全“摘链/置 ZOMBIE/唤醒”，task 0 延迟“释放 surface/win_group” |
| 5 | free list 与稠密 ID 冲突 | MVP **固定 32 槽稠密数组**，`win_live` 不缩短，`state == OPEN` 是唯一有效性；slot 复用/回收 Phase 5 再做 |
| 6 | 创建 API 无 parent | `minios_win_create_ex(struct minios_win_create *)`，parent/flags 一次传入；禁止事后改变窗口类型 |
| 7 | `UiApp` 无回调 | 补 `user/on_event/on_draw/on_close`；`ui_app_drain()` + `ui_app_pump()` 明确顺序 |
| 8 | 事件 ABI 不闭合 | 唯一 48 B canonical 结构；`closed/reason/gx/gy`；`static_assert` 两端 |
| 9 | 布局缺交叉轴 | `UiItem { main, cross }`；补 baseline、measure、overflow 返回 |
| 10 | 超时语义三套 | 统一 `0 = 非阻塞，0xFFFFFFFF = 无限，其余 ms（clamp 60000）` |
| 11 | `SYS_SYNC` 过度设计 | v1 只保留编号 + `ENOSYS` + ADR；Phase 6 再做 |

---

## 1. 窗口核心

### 1.1 数据布局

MVP 不做 free list。`wins[]` 固定 32 槽，一次页分配；`win_live` 是历史高水位，不缩短。有效性只认 `state == WIN_OPEN`。

```c
#define WIN_MAX 32
#define WIN_EVQ 32

enum win_state { WIN_FREE = 0, WIN_OPEN, WIN_CLOSING, WIN_ZOMBIE };
enum win_type  { WIN_TOPLEVEL = 1, WIN_TOOL, WIN_DIALOG, WIN_POPUP, WIN_DESKTOP };

struct win {
    uint16_t slot;
    uint16_t gen;
    uint8_t  state;
    uint8_t  type;         /* WIN_TOPLEVEL/TOOL/DIALOG/POPUP/DESKTOP */
    uint8_t  visible, minimized, maximized;
    uint8_t  focused, kbd_capture, mouse_capture;
    uint8_t  close_pending;
    uint16_t refs;
    uint32_t owner_pid;
    uint32_t parent;       /* handle，0 = 无 */
    uint32_t flags;        /* 旧 GUI_CANVAS_* 值保留；新位从 0x100 起 */
    char     title[40];
    int32_t  x, y, w, h;
    int32_t  sx, sy, sw, sh;
    int32_t  min_w, min_h;
    uint32_t win_id;       /* 与 canvas_state 关联的稳定 id */
    struct canvas_state *canvas; /* 指向 canvas slot；CONSOLE 窗口为空 */
    struct win_event evq[WIN_EVQ];
    uint16_t ev_head, ev_tail, ev_count, ev_drops;
    uint32_t ev_seq;
};
```

简化：控制台窗口仍走现有 `struct window`/`struct console` 路径；MVP 的 `struct win` 只包裹 canvas 窗口。等 canvas 多窗口稳定后，再把 console 并入同一 `win`。这样不需要一次改 11 个 zorder 循环。

### 1.2 句柄

```c
typedef uint32_t minios_win_t;
#define MINIOS_WIN_NONE 0u
#define MINIOS_WIN_ANY  0xFFFFFFFFu

/* handle = (gen << 16) | (slot + 1) */
#define WIN_HANDLE(slot, gen) ((((uint32_t)(gen)) << 16) | ((uint32_t)(slot) + 1u))
```

- `gen` 范围 1..0xFFFE；**0xFFFF 禁止**，避免 `WIN_HANDLE(65534,65535) == 0xFFFFFFFF`。
- 校验：slot 范围、gen 相等、`state == WIN_OPEN`、`owner_pid == 当前 PID`。
- MVP 每个 canvas slot 的 `gen` 在复用时 +1；slot 回收本身 Phase 5 再做。

### 1.3 每 task 的绑定窗口（绘制目标）

这是 v2.1 最重要的修正。

- `struct task` 增加 `uint32_t canvas_handle;`（0 = 未绑定）。
- 内核 `SYS_CANVAS_CTL op 15`：`bind(handle)`，校验 owner 后写入当前 task。
- `gui.c` 的 `canvas_current_slot()`：
  ```c
  u32 h = kernel_current_canvas_handle();
  if (h) {
      int s = canvas_slot_for_handle(h, kernel_current_pid());
      if (s >= 0) { canvas_active = &canvases[s]; return s; }
      return -1;
  }
  /* 旧路径：owner 唯一 default */
  int s = canvas_slot_for_owner(kernel_current_pid());
  ...
  ```
- 旧 `minios_canvas_*` 在绑定后自动路由到绑定窗口；未绑定时仍是 default window，旧 app 零改动。
- 新 `minios_win_draw/present/batch/capture/config/title/size/event/wait` 内部先 `minios_canvas_bind(handle)`，再调用旧原语；调用者也可以显式 `minios_canvas_bind` 后直接使用旧 API。
- `ui_bind_win(handle)` 就是 `minios_canvas_bind(handle)`；`UiCtx` 的 `begin_frame/end_frame` 在绑定后自然作用于该窗口。
- 绑定是**每 task** 的，不是全局；task 切换不会串窗。

**旧 API 兼容规则**：

- `minios_canvas_open()` 成功后把 `canvas_handle` 清 0（旧 app 继续 default 路径）。
- `minios_canvas_close()` 只关 default，不影响绑定窗口；新 `minios_win_destroy()` 关指定窗口。
- 第二次 `minios_canvas_open()` 保持现有行为：如果 default 已存在，重新初始化几何/焦点并返回 0，避免改变游戏/Edit 的重置行为。

### 1.4 窗口类型与规则

| 类型 | 任务栏 | 焦点 | z-order | 关闭 |
| --- | --- | --- | --- | --- |
| top-level | 有 | 可 | 普通 | 关自己 |
| tool | 无 | 可 | 始终在 owner 之上 | 随 owner |
| dialog | 无 | 模态焦点 | owner 组最上 | 关闭后焦点回 owner |
| popup | 无 | 临时抓取 | 最上 | 点外/Esc 自动关 |
| desktop | 无 | 不可 | 最底 | 不关 |

- `tool/dialog/popup` 必须有 parent；`desktop` 全系统 1 个。
- owner 关闭：先向 owner 的 `CLOSE_CONFIRM` 询问；用户确认后再统一销毁子窗口。取消则子窗口不动。
- modal 打开时释放 owner 的 mouse capture；关闭后恢复焦点到打开前的窗口。嵌套 modal 用栈，不用单个 `focus_save`。
- Alt-Tab/任务栏只列 top-level；modal 打开时 Alt-Tab 强制落到该组栈顶。

### 1.5 flags 值域

旧值（`c/gui.h` / `sdk/include/minios.h`）**原样保留**：

```c
#define GUI_CANVAS_FIXED_SIZE    1u
#define GUI_CANVAS_CLOSE_CONFIRM 2u
#define GUI_CANVAS_DESKTOP       4u
#define GUI_CANVAS_FULLSCREEN    8u
```

新 v2.1 位从 `0x100` 起：

```c
#define WIN_F_RESIZABLE     0x00000100u
#define WIN_F_TOOL          0x00000200u
#define WIN_F_MODAL         0x00000400u
#define WIN_F_POPUP         0x00000800u
#define WIN_F_NO_TASKBAR    0x00001000u
#define WIN_F_BORDERLESS    0x00002000u
#define WIN_F_TOPMOST       0x00004000u
#define WIN_F_DIALOG        0x00008000u
#define WIN_F_NO_CAPTURE    0x00010000u
```

- 旧 `SYS_CANVAS_CTL op 9 config` 收到旧 flags，直接原样用；不翻译成新位。
- 新 `minios_win_create_ex` 接受旧位 + 新位；内核按位判断，不重新编号。
- 任务栏/焦点/类型判断优先看 `type`，不要只看 flags。

### 1.6 生命周期与 compositor

```c
struct canvas_state {
    ...
    uint16_t refs;     /* compositor/draw 引用 */
    uint8_t  closed;   /* open=0 且等待 refs 归零 */
};
```

- `draw_canvas(id)`：
  1. `gui_lock()` 下取 `slot = canvas_slot_for_window(id)`，`refs++`；
  2. 解锁；
  3. 拷贝 `cs->buf` 到 fb；
  4. `canvas_put(slot)`：`refs--`；若 `closed && refs==0`，释放 buf/back。
- `draw_fullscreen_canvas_rect()` 同理。
- `gui_canvas_close()` / `minios_win_destroy()`：
  1. `gui_lock` 下 `open=0/closed=1`，从 focus/zorder 摘除，发 CLOSE/CAPTURE_LOST；
  2. 解锁；
  3. `canvas_put(slot)`；refs>0 时只挂起，不释放。
- `canvas_alloc_slot()` 只复用 `!open && owner_pid==0 && refs==0` 的槽；复用时先释放旧 buf（若存在），再初始化。
- `canvas_ensure_buf()` 在 `refs>0` 时不得释放旧 buf；MVP 直接返回 0（resize 失败），app 收到 `EAGAIN` 后重试。
- **禁止**在 `gui_lock` 内做 `kernel_free_pages_ptr` 或整帧 memcpy。

### 1.7 进程退出清理

`task_exit()` 可能从 IRQ0 的 `sched_timer_tick()` 进入，因此拆两段：

**A. IRQ 安全段（`task_exit`/`task_kill_pid` 立即执行）**
- 遍历该 PID 的窗口：`state=WIN_ZOMBIE`；
- 从 focus/zorder/任务栏摘除；
- 清 mouse/keyboard capture；
- `ev_seq++`，唤醒等待者；
- 不分配、不释放、不 `copy_to_user`。

**B. task 0 延迟段**
- `gui_reap_zombies()` 在 `kmain` 主循环执行；
- 释放 surface、`win_group`、sync 对象；
- `task_kill_pid()` 先 release GUI，再 `task_free_frames()`；
- `win_group` 独立页分配，不跟 task 帧池一起先释放。

---

## 2. ABI v2.1

### 2.1 syscall 编号（MVP，历史草案；47–49 已重新分配）

> **2027-01-01 编号登记更新**：下表 47–49 的 `SYS_WIN_DRAW / WIN_EVENT / WIN_WAIT` 预留从未实现；
> 实际窗口 API 全部走 `SYS_WIN_CTL=46` 的内部 op。`SYS_THREAD=47` 已实现；随后
> **48 = `SYS_FUTEX_WAIT`，49 = `SYS_FUTEX_WAKE`** 已分配（设计 v2 / 待实现，见
> `docs/futex-sync-design.zh-CN.md`）。因此原 47–51 的旧预留编号（含 `SYS_SYNC/SYS_FLOCK`）
> **全部作废**；将来新 syscall 从 50 起重新登记。`docs/ui-runtime-v2-design.zh-CN.md` §4.2 的
> 47–53 表同样只是未落地草图。实际编号以 `c/kernel.c` 的 `k_syscalls[]` 为准。

| EAX | 名称 | 参数 | 说明 |
| ---: | --- | --- | --- |
| 46 | `SYS_WIN_CTL` | op, handle/ptr, ptr/arg | 创建/销毁/焦点/信息/绑定 |
| 47 | `SYS_WIN_DRAW` | handle, cmd_ptr | 绘制（复用 `gui_canvas_cmd` 32 B） |
| 48 | `SYS_WIN_EVENT` | handle, out_ptr | 非阻塞读事件 |
| 49 | `SYS_WIN_WAIT` | handle, timeout_ms | 阻塞等待 |

- MVP 只用 3 个参数，不启用 ESI 第 4 参；第 4 参 ABI 留到 Phase 5。
- 旧 `SYS_CANVAS_CTL` 增加 `op 15 bind(handle)`；其余旧 op 不变。
- `k_syscalls[]` 扩到 50；`syscall_handler` 的 `number < 50u`。

### 2.2 `SYS_WIN_CTL` op

| op | 名称 | arg1 | arg2 | 返回 |
| ---: | --- | --- | --- | --- |
| 0 | create | `struct user_win_create *` | 0 | handle / 0 |
| 1 | destroy | handle | 0 | 0 / -1 |
| 2 | focus | handle | 0 | 0 / -1 |
| 3 | bind | handle | 0 | 0 / -1 |
| 4 | reserved | handle | 0 | -1 |
| 5 | close_request | handle | 0 | 0 / -1 |
| 6 | hide | handle | 0 | 0 / -1 |
| 7 | show | handle | 0 | 0 / -1 |

**生命周期归应用所有**：`close_request` 只置 `close_pending` 并发 `CLOSE`，不隐藏、不释放；应用可以：
- `minios_win_destroy()` 立即释放；
- `minios_win_hide()` 保留 surface，转入后台/托盘；
- `minios_win_show()` 重新显示。
只有进程退出/kill 才由内核强制回收。旧 `gui_canvas_close()` 仍保持“立即关闭并隐藏”的旧行为。

`struct user_win_create`：

```c
struct user_win_create {
    const char *title;
    uint32_t w, h;
    uint32_t flags;   /* 旧 GUI_CANVAS_* + 新 WIN_F_* */
    uint32_t parent;  /* 0 = top-level */
};
```

`struct user_win_info`：

```c
struct user_win_info {
    uint32_t handle, flags, state;
    int32_t  x, y, w, h;   /* 外框 */
    int32_t  cw, ch;       /* 内容区 */
    uint32_t owner_pid, parent;
};
```

### 2.3 事件 ABI（canonical 48 B）

```c
struct minios_win_event {
    uint32_t size;       /* sizeof == 48 */
    uint32_t type;
    uint32_t win;        /* 产生事件的 handle */
    uint32_t seq;
    int32_t  x, y;       /* 窗口内容坐标 */
    int32_t  gx, gy;     /* 屏幕坐标，跨窗口拖动/弹窗用 */
    uint32_t buttons;
    uint32_t key;
    uint32_t mods;
    uint32_t width, height; /* RESIZE 后的内容区 */
    uint32_t closed;     /* 1 = 关闭，兼容旧结构 */
};
```

- `static_assert(sizeof(struct minios_win_event) == 48, ...)` 在 kernel 和 SDK 各一份。
- 事件类型沿用旧 1..10；新增：
  ```c
  #define MINIOS_EV_OVERFLOW      11
  #define MINIOS_EV_MODAL_BLOCK   12
  #define MINIOS_EV_MOVE          13
  #define MINIOS_EV_MINIMIZE      14
  #define MINIOS_EV_RESTORE       15
  #define MINIOS_EV_THEME         16
  ```
- `FOCUS` 的 `key = 1/0` 表示 gained/lost；`CAPTURE_LOST` 的 `key = 丢失的 capture 位`。
- `SYS_WIN_EVENT` 和 `SYS_WIN_WAIT` 都拷贝这个结构；旧 `SYS_CANVAS_EVENT` 继续用 32 B 旧结构，内部逐字段转换。

### 2.4 旧 API 映射

| 旧调用 | v2.1 行为 |
| --- | --- |
| `canvas_open` | 创建/重置 default window；清 `canvas_handle=0`；返回 0 |
| `canvas_close` | 只关 default；不影响绑定窗口 |
| `canvas_config` | 旧 flags 原样；绑定窗口时作用于绑定窗口 |
| `canvas_draw/present/batch/capture/title/size/event/wait` | 绑定窗口存在则路由绑定窗口，否则 default |
| `canvas_open` 第二次 | 保持现有重置/聚焦行为，不改成“只更新 title” |

---

## 3. 锁与超时

### 3.1 `gui_lock`

复用 `damage_lock()` 的 `pushf; popl; cli` 原语：

```c
static volatile int gui_lock_depth;
static uint32_t gui_lock_flags;
static inline void gui_lock(void) {
    uint32_t f;
    __asm__ __volatile__("pushfl; popl %0; cli" : "=r"(f) : : "memory");
    if (gui_lock_depth++ == 0) gui_lock_flags = f;
}
static inline void gui_unlock(void) {
    if (--gui_lock_depth == 0)
        __asm__ __volatile__("pushl %0; popfl" : : "r"(gui_lock_flags) : "memory");
}
```

保护：窗口表 state/type/flags、z-order、focus/capture、事件队列头尾、`canvas_state.refs/closed`。

禁止：锁内睡眠、分配、释放页、整帧 memcpy、`copy_to_user`。

### 3.2 超时统一

- `0` = 非阻塞；
- `0xFFFFFFFF` = 无限等待；
- 其他值 = 毫秒，clamp 到 60000。

适用于 `SYS_WIN_WAIT`、`minios_win_wait`、未来 sync。`kmutex` 旧入口保持内部兼容，不暴露给用户。

### 3.3 `task` 等待字段

```c
struct task {
    ...
    uint32_t canvas_handle;
    uint32_t wait_win;       /* 0 = any */
    uint32_t wait_seq;       /* 防丢唤醒/超时二次弹出 */
};
```

- 等待前关中断检查队列 + 设置 `wait_win/wait_seq/state=BLOCKED`；
- 唤醒/超时都在关中断下清字段、出队；
- `sched_timer_tick` 的超时路径必须清 `wait_win/wait_seq`，不能只清 `wait_fdc/wait_canvas`。

### 3.4 `SYS_SYNC` / `SYS_FLOCK`

- v1 只保留 syscall 号（50/51）和 ADR；实现返回 `ENOSYS`。
- 不实现 `sync_obj`/`kwaitq`/robust/cond，不进入 Phase 5 验收。
- 等线程/跨进程命名对象有真实需求再启用。

---

## 4. 布局引擎（不依赖字体）

### 4.1 类型

```c
typedef struct UiRect { int x, y, w, h; } UiRect;

typedef struct UiSize {
    uint8_t kind;   /* FIXED/PCT/FLEX/CONTENT */
    int16_t value;  /* px / pct*100 / weight / measured px */
    int16_t min_px, max_px;
} UiSize;

typedef struct UiItem {
    UiSize main;    /* 主轴 */
    UiSize cross;   /* 交叉轴；FLEX 表示 stretch */
} UiItem;
```

### 4.2 API

```c
void ui_layout_row(const UiRect *frame, const UiItem *items, int n,
                   int gap, int pad, int align, int justify,
                   UiRect *out, int *overflow);
void ui_layout_col(...);
void ui_layout_grid(const UiRect *frame, const UiItem *cells, int ncols, int nrows,
                    int gap_x, int gap_y, int pad, UiRect *out, int *overflow);
```

- `align`：START/CENTER/END/STRETCH/BASELINE；`justify`：START/CENTER/END/SPACE_BETWEEN/SPACE_AROUND。
- `overflow` 输出 1 表示有 item 被 min/max/clamp 截断，调用者应显示滚动条或换行，不静默吃掉控件。
- 主轴分配：fixed/pct/content 先算，剩余按 flex 权重分；min/max clamp 后最多再分两轮；舍入余数给最后一项。
- 交叉轴：`FLEX` = stretch；否则按 item 的 cross 尺寸 + align 放置；`BASELINE` 用 `ui_text_baseline()`。
- `frame-local` 坐标：`out` 返回屏幕绝对坐标；嵌套时用父 rect 作为子 frame。

### 4.3 测量

```c
int ui_text_measure(const char *s, int len, int max_w, int *out_w, int *out_h, int *out_lines);
int ui_text_baseline(void);
int ui_btn_measure(const char *label, int *w, int *h);
```

- MVP 用 8×8 ASCII 固定 metrics（`UI_CHAR_W/H`）；字体 Phase F 再替换实现，API 不变。
- `UI_SIZE_CONTENT` 的 `value` 由调用者用 `ui_text_measure()`/`ui_btn_measure()` 填入。
- 不支持自动两遍测量；复杂控件用显式内容尺寸。

### 4.4 滚动/裁剪

- 内核 `SYS_WIN_DRAW` 增加 `push_clip/pop_clip`（或 `SYS_WIN_CTL` op 5/6），每窗口 8 层。
- `ui_scroll_begin(UiRect view, int content_h, int *scroll)` / `ui_scroll_end()`；`ui_scroll_begin` 需要当前绑定窗口，内部调 `minios_canvas_bind`。
- 旧 `ui_kit` 的控件逐步加 `_r` 版本；旧签名保留 wrapper。

---

## 5. 复合控件（不依赖字体）

### 5.1 FileDialog v2

```c
typedef struct UiFileDialog {
    int mode;              /* 0=open 1=save */
    int compact;
    char cwd[256];
    char name[128];
    char filter[32];
    struct UiFileEntry { char name[128]; uint32_t kind, size; } entries[64];
    int count, sel, scroll;
    int loading;
    uint32_t scan_index;
    int done, result;
    char out_path[256];
    minios_win_t win;
} UiFileDialog;

void ui_file_dlg2_open(UiFileDialog *d, int mode, const char *initial_path);
int  ui_file_dlg2_poll(UiFileDialog *d, int budget); /* 每次最多读 budget 个目录项 */
int  ui_file_dlg2_frame(UiFileDialog *d, struct UiCtx *ui); /* 1=confirmed, -1=cancel, 0=open */
```

- 独立 modal 窗口；不要在同一 Canvas 内 overlay。
- `poll` 增量扫描，扫描中显示 Loading，可取消。
- 320×200 自动 `compact=1`，隐藏目录树。
- 保存时目标存在 -> 同窗口内确认。
- 复用现有 `ui_file_dlg` 的视觉代码，只拆同步 `reload`。

### 5.2 TreeView

```c
typedef struct UiTreeNode {
    const char *label;
    uint32_t id;
    uint16_t depth;
    uint8_t flags; /* EXPANDED/HAS_CHILDREN/DISABLED */
    struct UiTreeNode *parent, *first, *next;
    void *user;
} UiTreeNode;

void ui_tree_init(UiTreeView *tv, UiTreeNode *root, int row_h);
void ui_tree_draw(UiTreeView *tv, UiCtx *ui, UiRect r);
int  ui_tree_key(UiTreeView *tv, int key); /* Up/Down/Left/Right/Enter */
void ui_tree_expand(UiTreeView *tv, UiTreeNode *n, int on);
```

### 5.3 Context menu / Toast / Progress / Dialog

- 右键菜单：复用 `ui_menu_popup` 的 item 解析（`---`、`! `、`[x] `）；MVP 仍在窗口内 overlay，屏幕边缘只做翻转，不跨窗口；需要跨窗口时再用 `WIN_F_POPUP`。
- Toast：**compositor 顶层 overlay**，不属于任何窗口；`ui_toast_push(text, kind, ttl)`、`ui_toast_draw()` 由 task 0 在 compositor 最后调用；最多 3 条，不接收输入。
- Progress：`ui_progress_bar` 已有；新增 `ui_progress_indeterminate(x,y,w,h,tick)`。
- Dialog：`ui_dialog_run(UiApp*, UiDialog*)`；统一标题栏/按钮栏/Esc/Enter/焦点陷阱。
- PropertyGrid：新增 `ui_property_grid`（label + editor 行），供 Properties 工具窗复用。

---

## 6. `UiApp` / `UiWindow`

```c
typedef struct UiWindow {
    minios_win_t win;
    UiCtx ui;
    UiRect frame;
    uint32_t flags;
    int dirty, need_layout;
    struct UiWindow *owner, *next;
    void *user;
    int  (*on_event)(struct UiWindow *, const struct minios_win_event *);
    void (*on_draw)(struct UiWindow *);
    void (*on_close)(struct UiWindow *);
} UiWindow;

typedef struct UiApp {
    UiWindow wins[8];
    int nwin;
    UiWindow *focus, *modal;
    UiToast toasts[3];
    int toast_count;
    uint32_t last_tick;
} UiApp;
```

- `ui_app_create` 接收 `owner` 和 `flags`，内部调 `minios_win_create_ex`。
- `ui_app_drain(app)`：循环 `minios_win_event(ANY)` 直到空或达到上限（每窗口 16 个），按 `ev.win` 分发；CLOSE 走 `on_close`，其余走 `on_event`。
- `ui_app_pump(app, timeout_ms)`：`drain` -> 定时器/动画 -> 对 dirty 窗口统一重绘（先 `minios_canvas_bind`，再 `ui_ctx_begin_frame/draw/end_frame`）。
- `ui_app_run` 在 `nwin==0` 或 `app->quit` 时退出。
- modal：`app->modal` 指向栈顶；只有 modal 及其子窗口收事件；owner 窗口不销毁但变灰/不响应。嵌套 modal 用数组栈。
- `ui_app_invalidate` 只标 dirty；未创建/已销毁窗口返回 0。

---

## 7. 分阶段（不含字体）

### Phase 1：窗口地基 + UAF 修复（不改 ABI）

- `c/gui.c`：给 `canvas_state` 加 `handle/gen/refs/closed`；`draw_canvas`/`fullscreen` 取 ref；close 延迟释放；`canvas_alloc_slot` 只复用 `refs==0` 的槽。
- 加 `gui_lock`；窗口表/焦点/事件队列改动入锁。
- `struct task` 加 `canvas_handle`；`kernel_current_canvas_handle()`。
- `task_exit` 拆分 IRQ 安全段/延迟段；`gui_reap_zombies()` 在 task 0 主循环。
- 验收：旧 app 行为不变；50 次开/关无泄漏；compositor 压力测试无 #PF。

### Phase 2：多窗口 ABI + 绑定

- `gui_win_open/close/focus/info`；`SYS_WIN_CTL` 46；`SYS_CANVAS_CTL op 15 bind`。
- `minios_win_create_ex/destroy/focus/info/bind`；`minios_win_draw/batch/present/capture/title/size/event/wait`（内部 bind）。
- `MULTIWIN.MEX`：主窗 + 工具窗 + 模态窗；串口 `[multiwin] PASS`。
- 验收：三窗口同时显示；工具窗无任务栏；modal 阻塞 owner；关闭/焦点正确；旧 flags 行为不变。

### Phase 3：布局 + ASCII 控件迁移

- `sdk/include/ui_layout.h`；`ui_text_measure`/`ui_btn_measure` 用 8×8。
- `ui_kit.h` 控件加 `_r` 版本；UKIT/Notepad 工具栏/状态栏改 Row/Column。
- 验收：1024×768 / 640×480 / 320×200 布局 rect 精确；无控件越界；旧控件仍可用。

### Phase 4：复合控件

- FileDialog v2（增量扫描/独立 modal/compact）。
- TreeView、Toast（compositor overlay）、ContextMenu、Progress indeterminate、Dialog、PropertyGrid。
- Notepad Find/Properties、Files Properties、Paint palette 迁移。
- 验收：文件打开/保存、目录树、Toast 超时、属性面板联动。

### Phase 5：稳定性/锁压测

- 10 进程并发开/关窗口；kill 持有 capture/draw 的进程；modal 嵌套；事件洪水；50 次开关 `free_frames` 回基线。
- `SYS_SYNC`/`SYS_FLOCK` 仍 `ENOSYS`。
- 验收：无 UAF/泄漏/死锁；旧 smoke 全绿。

### Phase F（延后）：字体/CJK/TextArea

- 字体包/UTF-8/CJK/TextArea 排版不在本次范围；`ui_text_measure` 保持 ASCII 实现，API 预留。
- 等合规字体资产确定后再做。

---

## 8. 验收清单

| 项 | 标准 |
| --- | --- |
| 镜像 | `MiniOS-C.img` 精确 1,474,560 B |
| 内核 | `kernel.bin ≤ 262,144 B`；`__bss_end < 0x400000` |
| 旧 app | Notepad/Files/Paint/UIKit 行为不变；`CLOSE_CONFIRM`/`DESKTOP` 语义正确 |
| 多窗口 | 主窗+tool+modal 同屏；tool 无任务栏；modal 阻塞 owner；焦点恢复 |
| 生命周期 | 50 次开/关 `free_frames` 回基线；kill 后 capture 释放、焦点恢复 |
| 布局 | 三种分辨率 rect 精确；无越界；overflow 标志正确 |
| 复合控件 | 文件对话框不卡 UI、可取消；TreeView 展开/键盘；Toast 超时；PropertyGrid 联动 |
| 预算 | MiniFS 剩余 ≥128 扇区；新增 app 不挤爆 |
| 测试 | `python c/build_c.py`、`tools/smoke_test.py` 全绿；`MULTIWIN.MEX` 串口 PASS |

---

## 9. 明确不做

- 字体包/CJK/TextArea 排版（Phase F）。
- `SYS_SYNC`/`SYS_FLOCK` 实现（只留 ENOSYS/ADR）。
- 共享地址空间线程、C11 `<threads.h>`、POSIX 信号。
- IME、BiDi、emoji、4bpp 字体、DPI scale=2。
- slot 复用/free list（Phase 5 后再评估）。
- 系统级 modal；v2.1 仍是应用内 modal。
