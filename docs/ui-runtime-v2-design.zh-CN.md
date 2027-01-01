# MiniOS UI Runtime v2 设计稿

> **评审状态（2026-12-09）**：两轮 subagent 评审认为方向正确，但**尚不可直接作为施工图**。P0 问题（绘制目标、新旧 flags 冲突、compositor UAF、IRQ 退出清理、free list 冲突、事件 ABI、布局交叉轴、超时语义、`SYS_SYNC` 过度设计等）见 [docs/ui-runtime-v2-review.zh-CN.md](ui-runtime-v2-review.zh-CN.md)。**实施请改用 [docs/ui-runtime-v2.1-mvp.zh-CN.md](ui-runtime-v2.1-mvp.zh-CN.md)**；本文保留作 RFC/背景。

> **状态**：RFC / 设计稿，尚未修改任何内核或 SDK 代码。
> **范围**：单进程多窗口、窗口/输入/绘制锁模型、布局引擎、字体与多行文本、复合控件、多窗口应用框架。
> **目标读者**：实现 `c/gui.c`、`c/kernel.c`、`sdk/include/ui_*.h`、`c/minicc/rt/` 的开发者。
> **硬约束**：`MiniOS-C.img` 必须精确 `1,474,560` 字节；`c/build/kernel.bin` 必须 `≤ 262,144` 字节且 `__bss_end < 0x400000`；不引入 GPL/LGPL 代码或字体；保留旧 Canvas ABI 与现有应用。

---

## 0. 结论摘要（TL;DR）

当前 MiniOS 的 Canvas 是**“一个进程最多一个画布窗口”**的模型：`gui_canvas_open()` 按 `owner_pid` 查找唯一槽位，所有绘制/事件 API 都隐式作用于全局 `canvas_active`。这导致属性面板、工具浮窗、文件对话框、查找/替换框都只能塞进主窗口，正是 Gemini 指出的第 4 点。

本设计建议分三层解决，而不是一次性重写 GUI：

1. **内核窗口对象层（必须）**
   - 进程拥有一个 `win_group`，可创建多个窗口；窗口用**带 generation 的句柄**标识。
   - 每个窗口有独立的画布、事件队列、焦点/捕获状态、z-order 和生命周期。
   - 新增 `SYS_WIN_*` ABI；旧 `SYS_CANVAS_*` 映射到“默认窗口”，旧应用不改也能跑。
   - 引入 `WAIT_ANY`，单线程应用可以用一个事件循环管理多个窗口。
   - 引入窗口类型：top-level / tool / dialog(modal) / popup / desktop / fullscreen。
   - 所有窗口销毁、进程退出、焦点切换都必须走引用计数和状态机，避免 compositor 读到已释放的画布。

2. **SDK UI 工具层（必须，但可渐进）**
   - `ui_layout.h`：Row / Column / Grid / Flex / padding / gap / align / min-max / scroll / clip。
   - `ui_font.h`：字体句柄、字号层级、UTF-8 解码、CJK 位图字体包、文本测量/换行/裁剪。
   - `ui_kit.h` 扩展：多行文本区、TreeView、通用右键菜单、Toast、进度条（已有基础）、FileDialog v2、Dialog 框架。
   - `ui_app.h`：`UiApp` / `UiWindow` 多窗口事件循环，支持 modal/tool window 和跨窗口刷新。

3. **锁与并发层（必须做 GUI 锁，用户态同步可分阶段）**
   - **GUI 锁**：IRQ-safe、可递归的 `gui_lock`，保护窗口表、z-order、焦点、捕获、事件队列。
   - **窗口锁**：per-window `draw_lock`、`resize_seq`、`close_pending`、`capture` 状态；这些是“窗口级锁”，不是 pthread mutex。
   - **内核锁**：把现有 `kmutex` 升级为带等待队列的 v2；新增 `k_spin`、`kwaitq`；明确“IRQ-off 锁是叶子锁”。
   - **用户态同步**：`SYS_SYNC` 提供 mutex / cond / sem / event，带 timeout、owner-death、robust 语义；为将来的共享地址空间线程做准备。
   - **文件锁**：可选的 advisory `SYS_FLOCK`，解决两个进程同时写 RAMFS/FAT32 的问题。

**明确不做（v1）**：共享地址空间用户线程、C11 `<threads.h>`、完整 POSIX 信号、中文输入法（IME）。多窗口**不需要**线程；单线程事件循环足够。锁 API 会按“将来能直接给线程用”的形状设计。

---

## 1. 现状与代码证据

### 1.1 一个进程只能有一个 Canvas

`c/gui.c` 的关键路径：

- `gui_canvas_open()`（`c/gui.c:4370`）先 `canvas_slot_for_owner(pid)`；找到就直接复用，找不到才 `canvas_alloc_slot()`。所以同一进程第二次 `minios_canvas_open()` 不会创建第二个窗口。
- `canvas_slot_for_owner()`（`c/gui.c:1048`）只返回第一个 `open && owner_pid == pid` 的槽位。
- `canvas_active` 是一个全局“当前画布”指针；`c/gui.c:230-242` 用宏把 `canvas_buf`、`canvas_w`、`canvas_queue`、`canvas_open`、`canvas_title` 等全部绑定到 `canvas_active`。所有绘制/事件函数都隐式操作“当前画布”。
- `gui_canvas_cmd()`、`gui_canvas_event()`、`gui_canvas_capture()`、`gui_canvas_config()` 全部没有 handle 参数。
- `canvas_push_event()`（`c/gui.c:4137`）把事件推进 `canvas_active` 的队列，并用 `canvas_active->owner_pid` 唤醒等待者。给后台窗口推事件时必须先手动切 `canvas_active`，否则会推错/唤醒错进程。
- `gui_canvas_release_owner()`（`c/gui.c:4566`）会遍历并关闭该 PID 的所有画布，但每个画布的 `win_id` 仍留在全局窗口表里；`hide_window()` 只隐藏，不回收窗口对象。
- 全局窗口表 `wins[]` / `zorder[]` 通过 `win_add()`（`c/gui.c:1308`）单调增长 `win_live`；没有 free list，也没有 generation。窗口对象只在新增画布/控制台槽时分配，关闭后只 `hide_window()`、不回收槽位，因此 `win_live` 至少会保持在“历史最大并发窗口数”，隐藏窗口会一直参与 z-order/任务栏/Alt-Tab 扫描。多窗口 + 频繁开关对话框会把这个问题放大。
- `canvas_state`（`c/gui.c:149`）已经有 per-canvas 的 `queue[32]`、`buf/back`、`owner_pid`、`win_id`，说明“多画布”数据结构基础是有的；缺的是**句柄化 API、每窗口事件路由、窗口生命周期回收**。

### 1.2 现有 UI Toolkit 的实际能力

`sdk/include/ui_kit.h`（65 KB，header-only）已经有相当多组件，不能误判为“什么都没有”：

| 已有 | 位置/说明 |
| --- | --- |
| 即时模式 `UiCtx` | `ui_kit.h:149`，含鼠标/键盘/点击/焦点/弹窗/modal 状态 |
| 按钮、复选框、单选、开关、Tab、Slider、Scrollbar、SpinBox | `ui_btn`、`ui_checkbox`、`ui_radio`、`ui_toggle`、`ui_tabs`、`ui_slider`、`ui_scrollbar_v`、`ui_spinbox` |
| 单行 Textbox | `ui_textbox()`，只接受 ASCII `32..126`，不支持 UTF-8/中文 |
| List/Table | `ui_list_row`、`ui_table_header`、`ui_table_row` |
| 菜单栏/弹出菜单 | `ui_menubar`、`ui_menu_popup`（支持分隔符、快捷键提示、禁用、勾选） |
| Confirm/Prompt | `ui_modal_confirm`、`ui_modal_prompt`（画在同一个 Canvas 内，不是独立窗口） |
| File Dialog | `ui_file_dlg`（`ui_kit.h:1462` 起），但 `ui_file_dlg_reload()` 同步循环最多 128 个目录项，会阻塞 UI；且只能作为当前 Canvas 的 overlay |
| Progress | `ui_progress_bar`（`ui_card.h:223`） |

真正的缺口是：

1. **没有布局系统**：所有组件签名都是 `(x, y, w, h)`，父容器 resize 时每个控件都要手算。
2. **只有一套 8×8 ASCII 字体**：`UI_CHAR_W/H = 8`（`ui_card.h:46`），`ui_text_clip()` 用 `strlen()` 按字节截断；内核 `gui_canvas_cmd()` 的 `op == 4` 也只画 8×8 ASCII（`c/gui.c:4729`）。
3. **没有多行文本区**：`ui_textbox` 是单行；Notepad 自己手写文本渲染。
4. **没有 TreeView / Toast / 通用 Dialog 框架**：File Dialog 是特例，右键菜单是静态数组。
5. **没有真正的多窗口**：modal/tool/dialog 只能在同一 Canvas 内画矩形，无法拖出主窗口、无法独立最小化/关闭。

### 1.3 锁与并发现状

- 内核只有 4 个 `kmutex`：FDC、ATA、net、module staging（`c/kernel.c:2545-2559`）。`kmutex` 的 owner 是 **task slot**，可重入，等待者靠扫描 `tasks[]` 找 `wait_mutex`（`c/kernel.c:2561`）。
- 每个 task 只有**一个**通用等待字段组合：`wait_kbd`、`wait_fdc`、`wait_canvas`、`wait_pipe`、`wait_mutex`、`sleep_until`。一个任务同一时刻只能等一种对象。
- 没有用户可见的 mutex/semaphore/condvar；`SYS_PROC_CTL` 只有 kill/stop/bg/getpid/getconsole。
- GUI 没有显式锁。当前主要靠 `int 0x80` 是清 IF 的中断门（`c/interrupts.asm:97`），每个绘制 syscall 不会被打断；但 task 0 的 `gui_redraw()` 可能被 IRQ0 抢占，用户任务随后改画布，compositor 再恢复时可能读到半更新的画布。窗口销毁与 compositor 读取之间也没有引用计数。
- `gui_irq_save()`/`gui_irq_restore()`（`c/gui.c:1263`）只在窗口表扩容交换指针时使用，不是通用 GUI 锁。
- 没有文件锁；RAMFS 的读写在 syscall 内是原子的（IF=0），但两个进程的“读-改-写”序列仍会丢更新。

### 1.4 Gemini 四点对照

| Gemini 指出的问题 | 现状 | 本设计对应章节 |
| --- | --- | --- |
| 1. 没有 Row/Column/Flex，坐标手算 | `UiCtx` + 固定 `x,y,w,h`；无布局容器 | §7 布局引擎 |
| 2. 只有单行文本、单一 8×8 字体、不能显示中文 | `ui_textbox` 仅 ASCII；内核 `op 4` 仅 8×8 | §8 字体与文本、§9.1 TextArea |
| 3. 缺 FileDialog/TreeView/右键菜单/Progress/Toast | FileDialog/Progress/菜单已有雏形；TreeView/Toast/通用 Dialog 缺 | §9 复合控件 |
| 4. 单进程单窗口，无法弹属性面板/工具浮窗 | `gui_canvas_open()` 按 PID 唯一；`canvas_active` 全局 | §3-§6、§10 |

---

## 2. 设计原则与范围

### 2.1 原则

1. **进程拥有窗口，窗口拥有 surface/event queue。**
   不再有“全局当前画布”。内核 API 一律显式传 handle；SDK 可以用 `UiWindow` 封装。
2. **句柄带 generation，所有用户指针都校验。**
   窗口槽位可复用；旧句柄返回 `EINVAL`，绝不 use-after-free。
3. **一个进程一个 UI 线程（v1）。**
   多窗口不要求多线程；单线程事件循环 + `WAIT_ANY` 足够。内核按“每窗口串行”设计，未来线程化时可直接加锁。
4. **小内核，大 SDK。**
   布局、字体排版、控件、FileDialog 的大部分逻辑放 SDK header / 用户态；内核只做窗口对象、输入路由、compositor、字形栅格化。
5. **短锁不睡眠，睡眠不持短锁。**
   IRQ-off 锁是叶子锁；任何可能阻塞/分配/拷贝用户内存的操作都放到锁外。
6. **ABI 兼容。**
   旧 `minios_canvas_*` 不动；新能力走 `minios_win_*` / `minios_ui_*`。
7. **预算优先。**
   新窗口表/事件队列/字体都动态分配；不把大数组塞进 `.bss`；字体包放 MiniFS，不塞内核。

### 2.2 v1 明确不做

- 共享地址空间用户线程、`clone()`、`pthread`、C11 `<threads.h>`。
- 完整 POSIX 信号、异步 SIGINT 注入用户栈。
- 中文输入法（IME）。v1 只解决**显示**中文；输入仍是 ASCII/剪贴板。
- 双向文本（BiDi）、复杂字形整形（Arabic/Devanagari）、彩色 emoji 字体。
- 系统级模态（system-modal）：v1 的 modal 是**应用内模态**，不阻塞其他进程。
- 强制文件锁（mandatory locking）：v1 只做 advisory。

### 2.3 命名约定

| 层 | 前缀 | 例子 |
| --- | --- | --- |
| 内核窗口对象 | `win_` / `win` | `struct win`, `win_create()`, `win_destroy()` |
| 用户 ABI | `minios_win_` / `SYS_WIN_` | `minios_win_create()`, `SYS_WIN_CTL` |
| SDK 布局 | `ui_` | `UiRect`, `ui_layout_row()` |
| SDK 字体 | `ui_font_` / `minios_font_` | `ui_font_body()` |
| SDK 多窗口框架 | `ui_app_` / `UiWindow` | `ui_app_pump()` |
| 同步对象 | `sync_` / `SYS_SYNC` | `minios_mutex_lock()` |

---

## 3. 进程 / 窗口对象模型

### 3.1 层级

```
task/process (当前 1 task = 1 进程)
  └── struct win_group          // 进程的窗口组
        ├── default_win         // 旧 Canvas API 的默认窗口
        ├── modal_top           // 应用内 modal 栈顶
        └── win list ──┬── struct win (top-level)
                       ├── struct win (tool, parent=main)
                       ├── struct win (dialog, modal, parent=main)
                       └── struct win (popup, transient)
```

当前还没有 `struct process`；v1 把 `win_group` 挂在 `struct task` 上。将来线程化时，`win_group` 上移到共享的 `struct process`，线程通过 `task->proc->wgroup` 访问，窗口 API 的“进程归属”不变。

### 3.2 窗口句柄

```c
typedef uint32_t minios_win_t;

#define MINIOS_WIN_NONE  0u
#define MINIOS_WIN_ANY   0xFFFFFFFFu

/* handle = (generation << 16) | (slot + 1) */
#define WIN_HANDLE(slot, gen)  ((((uint32_t)(gen)) << 16) | ((uint32_t)(slot) + 1u))
#define WIN_SLOT(h)            (((h) & 0xFFFFu) - 1u)
#define WIN_GEN(h)             ((h) >> 16)
```

规则：

- `slot` 0..65534；`generation` 从 1 开始，每次槽位回收 `+1`，0 保留。
- `0` 永远无效；`0xFFFFFFFF` 表示 `ANY` 或 `NONE`，按上下文区分。
- 句柄校验四件事：slot 范围、generation 相等、`state == OPEN`、`owner_pid == 当前进程`。
- 旧 API 的“默认窗口”也存成句柄，存在 `win_group.default_win`。

### 3.3 `struct win`（示意，非最终头文件）

```c
#define WIN_MAX          32
#define WIN_PER_PROC_MAX 8
#define WIN_EVQ          32

enum win_state { WIN_FREE = 0, WIN_OPEN, WIN_CLOSING, WIN_ZOMBIE };
enum win_kind  { WIN_KIND_CONSOLE = 1, WIN_KIND_CANVAS, WIN_KIND_DESKTOP };

struct win_event {
    uint32_t type;
    uint32_t seq;        /* 每窗口递增；用于检测丢事件 */
    uint32_t win;        /* 产生事件的窗口句柄 */
    int32_t  x, y;
    uint32_t buttons;
    uint32_t key;
    uint32_t mods;
    uint32_t width, height;
    uint32_t reserved;   /* 对齐；ABI 结构还多一个 size 字段 */
};

struct win_surface {
    uint8_t *front;      /* compositor 读这一份 */
    uint8_t *back;       /* batch 时 app 写这一份；present 后交换 */
    uint32_t front_pages, back_pages;
    int32_t  w, h;       /* 逻辑尺寸 */
    int32_t  buf_w, buf_h; /* 实际分配尺寸 */
    uint8_t  bpp;
    uint8_t  batch;
    uint8_t  has_back;
    uint16_t refs;       /* compositor/绘制引用 */
    uint32_t draw_owner; /* 将来线程化：owner TID；0 = 无 */
    struct damage unpublished;
};

struct win {
    uint32_t handle;
    uint16_t slot, gen;
    uint8_t  state, kind;
    uint8_t  visible, minimized, maximized;
    uint8_t  focused, kbd_capture, mouse_capture;
    uint8_t  close_pending, modal, tool, popup;
    uint16_t refs;
    uint32_t flags;
    uint32_t owner_pid;
    uint32_t parent;          /* 父窗口 handle；0 = 无 */
    char     title[40];       /* UTF-8，拷贝存储，不指向 canvas 数组 */
    int32_t  x, y, w, h;      /* 窗口外框 */
    int32_t  sx, sy, sw, sh;  /* 最大化/全屏前保存 */
    int32_t  min_w, min_h, max_w, max_h;
    uint32_t z;               /* z-order 位置，或链表节点 */
    struct win_surface *surf;
    struct win_event evq[WIN_EVQ];
    uint16_t ev_head, ev_tail, ev_count, ev_drops;
    uint32_t ev_seq;
    struct win *next_owner;   /* 同进程窗口链 */
    struct win *next_free;    /* 全局空闲链 */
};
```

设计要点：

- `title` 内联拷贝，避免当前 `wins[id].title = canvas_title` 指向 canvas 数组、扩容/复用时悬空的问题。
- 事件队列内联在 `win` 里，32 项；`win` 本身从页帧池分配，不涨 `.bss`。
- `refs` 同时给 compositor 和`win_destroy` 用：销毁先把 `state = WIN_ZOMBIE`，等 `refs == 0` 再释放 surface 和槽位。
- `draw_owner` v1 不用（单线程），但字段先留好；线程化时作为 owner TID。
- `parent` 是 handle 而不是指针，避免窗口表扩容后指针失效。

### 3.4 `win_group`

```c
struct win_group {
    uint32_t pid;
    uint32_t default_win;
    uint32_t modal_top;
    uint32_t focus_save;
    uint16_t count;
    uint16_t modal_depth;
    struct win *head;
};
```

- `struct task` 增加 `struct win_group *wgroup;`。
- 进程创建时分配；进程退出时统一释放。
- `count` 用于 `WIN_PER_PROC_MAX`。
- `default_win` 只在旧 API 路径使用；新 API 不依赖它。

### 3.5 窗口类型与 flags

```c
#define WIN_F_RESIZABLE     0x0001u
#define WIN_F_FIXED_SIZE    0x0002u
#define WIN_F_CLOSE_CONFIRM 0x0004u
#define WIN_F_DESKTOP       0x0008u
#define WIN_F_FULLSCREEN    0x0010u
#define WIN_F_TOOL          0x0020u  /* 工具窗：无任务栏，永远在 owner 之上 */
#define WIN_F_MODAL         0x0040u  /* 应用内模态：阻塞 owner 链 */
#define WIN_F_POPUP         0x0080u  /* override-redirect：无边框、抓输入、点外关闭 */
#define WIN_F_NO_TASKBAR    0x0100u
#define WIN_F_BORDERLESS    0x0200u
#define WIN_F_TOPMOST       0x0400u
#define WIN_F_DIALOG        0x0800u  /* 视觉/焦点按对话框处理 */
#define WIN_F_NO_CAPTURE    0x1000u  /* 禁止 kbd/mouse capture（如桌面） */
```

SDK 头文件用同名同值的 `MINIOS_WIN_*` 暴露给用户态（避免把内核 `WIN_F_*` 直接泄漏到 app）：

```c
/* 数值必须与内核 WIN_F_* 一致；这里重复写常量，避免用户态 include 内核头 */
#define MINIOS_WIN_RESIZABLE     0x0001u
#define MINIOS_WIN_FIXED_SIZE    0x0002u
#define MINIOS_WIN_CLOSE_CONFIRM 0x0004u
#define MINIOS_WIN_DESKTOP       0x0008u
#define MINIOS_WIN_FULLSCREEN    0x0010u
#define MINIOS_WIN_TOOL          0x0020u
#define MINIOS_WIN_MODAL         0x0040u
#define MINIOS_WIN_POPUP         0x0080u
#define MINIOS_WIN_NO_TASKBAR    0x0100u
#define MINIOS_WIN_DIALOG        0x0800u
```

语义：

| 类型 | 任务栏 | 焦点 | z-order | 关闭行为 |
| --- | --- | --- | --- | --- |
| top-level | 有 | 可聚焦 | 普通 | 关自己 |
| tool | 无 | 可聚焦 | 始终在 owner 之上 | 随 owner 关闭 |
| dialog | 无 | 模态焦点 | owner 组最上 | 关闭后焦点还给 owner |
| popup | 无 | 临时抓取 | 最上 | 点外/Esc 自动关 |
| desktop | 无 | 不可聚焦 | 最底 | 不关 |

- 一个进程最多 1 个 desktop、1 个 fullscreen（v1 保持当前“焦点画布全屏”的限制）。
- `WIN_F_TOOL` 必须有 `parent`；`WIN_F_MODAL` 也必须有 `parent`（或默认当前 focus）。
- `WIN_F_POPUP` 不进入 Alt-Tab，不占任务栏，不能最小化。

### 3.6 窗口生命周期状态机

```
                 win_create
                     │
                     ▼
                  WIN_OPEN ──────────────┐
                   │  │                  │
     WM close      │  │ app destroy      │ process exit/kill
     (CLOSE_CONFIRM)│  │                  │
                   ▼  ▼                  ▼
               WIN_CLOSING ─────────► WIN_ZOMBIE
                   │                     │ refs==0
                   │ app ack(accept)     ▼
                   └────────────────► WIN_FREE
```

规则：

1. **创建**：校验 flags/title/size/owner；分配 `win` + surface（可延迟到第一次 draw）；插入 owner 链和 z-order；发 `FOCUS`（若成为焦点）。
2. **关闭请求**：
   - 无 `CLOSE_CONFIRM`：WM 可立即 `win_destroy()`；旧 Canvas 兼容路径发 `CLOSE` 后隐藏，但新 API 推荐显式 destroy。
   - 有 `CLOSE_CONFIRM`：只置 `close_pending=1` 并发 `WIN_EV_CLOSE`；窗口保持可见；app 调 `win_close_ack(handle, 1/0)`。
3. **销毁**：`state=WIN_ZOMBIE`；从 z-order/任务栏/owner 链摘除；释放 capture；修复焦点；surface 延迟到 `refs==0` 释放。
4. **进程退出**：`win_release_process(pid)` 强制销毁所有窗口，不等待 app；唤醒所有等待者；发 `CAPTURE_LOST` 给 capture owner（若同进程则无意义，直接清）。
5. **重复 destroy**：返回 `EINVAL`，不 double free。

### 3.7 焦点、z-order、任务栏

- `focus_win` 全局唯一；只有 top-level/tool/dialog/popup 可获得焦点；desktop 永不聚焦。
- `zorder[]` 只存 top-level 窗口；tool/dialog 作为 owner 的“子层”动态画在 owner 之上。这样 Alt-Tab 和任务栏只看到 top-level，符合桌面习惯。
- 点击 tool/dialog：焦点给子窗口，但 owner 组保持在最上；关闭子窗口后焦点回 owner。
- 点击被 modal 阻塞的 owner：不切换焦点，播放 beep/闪烁标题栏（可选），并给 modal 一个 `WIN_EV_MODAL_BLOCK`（可选）。
- 任务栏 v1：每个 top-level 一个按钮；tool/dialog 不显示。将来可加 `WIN_F_GROUP` 按 PID 分组。
- 最小化 owner：递归隐藏 tool/dialog；恢复时按原状态恢复。
- 关闭 owner：先递归关闭所有子窗口，再关自己。
- Alt-Tab：只遍历 top-level；modal 打开时 Alt-Tab 限制在该进程的窗口组内（可选，v1 可先不做）。

### 3.8 每窗口事件队列

```c
struct win_event {
    uint32_t type;    /* GUI_EV_* + WIN_EV_* */
    uint32_t seq;     /* 窗口内递增，从 1 开始 */
    uint32_t win;     /* handle */
    int32_t  x, y;
    uint32_t buttons; /* 鼠标按钮 / 键盘 mods（兼容旧字段） */
    uint32_t key;
    uint32_t mods;    /* 新字段，键盘 mods 明确化 */
    uint32_t width, height;
};
```

- 环形队列 32 项；`ev_seq` 每次 push 递增。
- **溢出策略**：
  - 鼠标移动（`MOUSE_MOVE`）可合并：若队尾也是 MOVE，覆盖坐标，不新增。
  - 队列满时丢弃最旧的非关键事件（MOVE/WHEEL），保留 `CLOSE/FOCUS/CAPTURE_LOST/KEY/KEY_UP/RESIZE`。
  - 每次丢弃 `ev_drops++`；下一次成功读取时先注入一条 `WIN_EV_OVERFLOW`，`buttons = ev_drops`，让 app 知道丢了多少。
- **事件顺序**：`FOCUS(1)` 在窗口第一次获得焦点时；`FOCUS(0)` + 合成 `KEY_UP` 在失焦时；`CAPTURE_LOST` 在鼠标捕获被夺走时；`CLOSE` 在 close 请求时；`RESIZE` 在尺寸变化后。
- **坐标**：鼠标事件是窗口内容区坐标；`MOUSE_MOVE` 在 relative 模式下 `buttons` 带 `GUI_MOUSE_RELATIVE`，`x/y` 是相对位移（保持旧约定）。
- **读取**：`win_event_read(handle, out, max)` 非阻塞；`win_event_wait(handle_or_ANY, out, timeout)` 阻塞到至少一个事件。
- **ANY 公平性**：内核维护 `win_group.last_win` 游标，从上次之后轮转扫描，避免固定顺序饿死后面的窗口。

### 3.9 缓冲区与内存预算

当前 `canvas_ensure_buf()`（`c/gui.c:3965`）总是同时分配 `buf` + `back`，即使从未 `batch()`。多窗口会放大浪费：

- `1024×768×32` 单缓冲 = 3 MiB；双缓冲 = 6 MiB。8 MiB 页帧池只够一个大窗口。
- `1024×768×8` 单缓冲 = 768 KiB；双缓冲 = 1.5 MiB。

设计：

1. **front 必须分配**；`back` 在第一次 `win_batch(1)` 时延迟分配；`batch(0)` 可保留 back 以便下次 batch，但超过预算时优先回收最久未用的 back。
2. **全局画布预算** `WIN_SURFACE_BUDGET`：例如 `min(8 MiB, free_frames/2)`；每个窗口创建/配置时申请配额；失败返回 `ENOMEM`，app 降级尺寸。
3. **每窗口上限**：默认 `1024×768`，但 32bpp 下单窗口就吃掉预算；`win_create` 若 `w*h*4*2 > budget` 直接拒绝，或强制 `bpp=8`。
4. **窗口表**：32 个 `win` × ~2 KB ≈ 64 KB，页帧池分配；不用 `.bss`。
5. **背缓冲回收**：`win_trim_back(handle)` 或系统在内存压力下回收非焦点窗口的 back；compositor 只用 front，不影响显示。
6. **320×200 回退**：`320×200` 下最大窗口内容约 300×160；FileDialog 396×276 必须走 compact 布局（§9.1），不能硬编码。

### 3.10 进程退出清理顺序

`task_exit()`（`c/kernel.c:4542`）和 `task_kill_pid()`（`c/kernel.c:5046`）目前调用 `gui_canvas_release_owner(pid)`。新流程：

1. 在 task 表标记 `exiting`；拒绝该 PID 的新 `SYS_WIN_*` 调用。
2. `gui_lock()`：
   - 遍历 `win_group`，逐个 `state=WIN_ZOMBIE`；
   - 从 z-order/owner 链/任务栏摘除；
   - 清 capture，记录需要 `CAPTURE_LOST` 的窗口；
   - 修复 focus（选同组下一个 top-level，或 fallback 到 console）；
   - 递增 `ev_seq`，唤醒所有等待者。
3. `gui_unlock()`。
4. 释放 surface（`refs==0` 的）；若有 compositor 引用，挂到 zombie 链，等 compositor 释放。
5. 释放 `win_group`。
6. 释放该进程的 sync objects / file locks（§6）。

禁止在 `gui_lock` 内 `kernel_free_pages_ptr()` 或 `kernel_alloc_pages_zero()`；分配/释放放锁外。

---

## 4. 窗口 ABI v2

### 4.1 syscall 参数：第四个寄存器

当前 `int 0x80` ABI 是 `EAX=num, EBX/ECX/EDX=arg1..3`。但 `syscall_stub` 用 `pusha` 保存了全部寄存器（`c/interrupts.asm:97`），frame 中：

| frame 偏移 | 寄存器 |
| --- | --- |
| `[0]` | EDI |
| `[1]` | ESI |
| `[2]` | EBP |
| `[4]` | EBX |
| `[6]` | ECX |
| `[7]` | EAX |
| `[8]` | EIP |

因此可以**不改 stub**，直接定义：

```c
#define SYS_ARG4(f) (((u32 *)(f))[1])  /* ESI */
#define SYS_ARG5(f) (((u32 *)(f))[0])  /* EDI，备用 */
```

用户态新增：

```c
static inline uint32_t minios_syscall4(uint32_t num, uint32_t a1, uint32_t a2,
                                       uint32_t a3, uint32_t a4) {
    uint32_t ret;
    __asm__ __volatile__("int $0x80"
        : "=a"(ret)
        : "a"(num), "b"(a1), "c"(a2), "d"(a3), "S"(a4)
        : "memory", "cc");
    return ret;
}
```

旧 syscall 完全不受影响；新 syscall 用 4 个参数，避免“cond_wait 需要 cond+mutex+timeout 三个 payload”这种尴尬。

### 4.2 新 syscall 编号

> **历史草案（2027-01-01 注）**：本表 46–53 是未落地的 v2 草图，请勿当作实际 ABI。当前实际
> syscall 见 `c/kernel.c` 的 `k_syscalls[]`：46=`SYS_WIN_CTL`，47=`SYS_THREAD`，
> 48=`SYS_FUTEX_WAIT`，49=`SYS_FUTEX_WAKE`。本表的 WIN_DRAW/WIN_EVENT/WIN_TEXT/SYS_SYNC/
> SYS_FLOCK/SYS_WIN_POST 预留已作废，未来新号从 50 起登记。

| EAX | 名称 | 参数 | 说明 |
| ---: | --- | --- | --- |
| 46 | `SYS_WIN_CTL` | op, win, ptr, aux | 创建/销毁/配置/焦点/捕获/父子/关闭确认 |
| 47 | `SYS_WIN_DRAW` | win, cmd_ptr, cmd_size, flags | 绘制命令（v2 struct） |
| 48 | `SYS_WIN_EVENT` | win/ANY, out_ptr, max, timeout_ms | 读事件；timeout=0 非阻塞，`0xFFFFFFFF` 无限 |
| 49 | `SYS_WIN_TEXT` | win, req_ptr, req_size, flags | UTF-8 文本渲染 |
| 50 | `SYS_FONT` | op, ptr, aux1, aux2 | 加载字体包/查询 metrics/测量文本 |
| 51 | `SYS_SYNC` | op, a1, a2, a3 | mutex/cond/sem/event |
| 52 | `SYS_FLOCK` | fd, op, timeout_ms, flags | 可选 advisory 文件锁 |
| 53 | `SYS_WIN_POST` | win, event_ptr, flags, 0 | 将来线程/后台投递事件（v1 可返回 ENOSYS） |

`k_syscalls[]` 扩到 54 项；`syscall_handler()` 的 `number < 54u`。

ABI 版本：

- `SYS_SYS_CTL op 0` 返回 `MINIOS_ABI_VERSION`，v2 设为 `2`。
- 新增 `SYS_SYS_CTL op 16`：`struct minios_features`（窗口上限、per-proc 上限、字体/sync/flock 支持位），旧 app 可探测。

### 4.3 `SYS_WIN_CTL` op 表

| op（EBX） | 名称 | win（ECX） | ptr（EDX） | aux（ESI） | 返回 |
| ---: | --- | --- | --- | --- | --- |
| 0 | create | 0 | `struct minios_win_create *` | 0 | handle / 0 |
| 1 | destroy | handle | 0 | 0 | 0 / -1 |
| 2 | configure | handle | `struct minios_win_cfg *` | 0 | 0 / -1 |
| 3 | set_title | handle | UTF-8 ptr | 0 | 0 / -1 |
| 4 | show_restore | handle | flags | 0 | 0 / -1 |
| 5 | hide_minimize | handle | 0 | 0 | 0 / -1 |
| 6 | focus_raise | handle | 0 | 0 | 实际 focus handle |
| 7 | capture | handle | `MINIOS_CAPTURE_*` | 0 | 旧 flags |
| 8 | set_parent | handle | parent handle | `MINIOS_WIN_*` | 0 / -1 |
| 9 | get_info | handle | `struct minios_win_info *` | 0 | 0 / -1 |
| 10 | begin_batch | handle | 0 | 0 | 0 / -1 |
| 11 | end_batch_present | handle | 0 | 0 | 0 / -1 |
| 12 | close_ack | handle | 1=accept / 0=reject | 0 | 0 / -1 |
| 13 | set_cursor | handle | cursor id | 0 | 0 / -1 |
| 14 | get_workarea | 0 | `struct minios_rect *` | 0 | 0 / -1 |
| 15 | set_default | handle | 0 | 0 | 0 / -1 |
| 16 | trim_back | handle | 0 | 0 | 0 / -1 |
| 17 | set_modal | handle | parent handle | `MINIOS_WIN_*` | 0 / -1 |

`SYS_WIN_CTL` 的 `aux` 放 `ESI`（`SYS_ARG4`）；旧 `minios_syscall3` 调用时 ESI 是调用者遗留值，因此**旧 API 绝不能走这个 syscall**；只有新 runtime 的 `minios_syscall4` 使用。

### 4.4 核心结构

```c
struct minios_win_create {
    uint32_t size;        /* sizeof(struct minios_win_create) */
    const char *title;    /* UTF-8，最长 39 字节 */
    int32_t  x, y;        /* -1 = 自动 cascade */
    int32_t  w, h;        /* 内容区尺寸，不是外框 */
    int32_t  min_w, min_h;
    uint32_t flags;
    uint32_t parent;      /* 0 = 无 */
    uint32_t reserved;
};

struct minios_win_cfg {
    uint32_t size;
    int32_t  w, h;
    int32_t  min_w, min_h;
    uint32_t flags;
    uint32_t reserved;
};

struct minios_win_info {
    uint32_t size;
    uint32_t handle;
    uint32_t flags;
    uint32_t state;       /* visible/minimized/maximized/focused */
    int32_t  x, y, w, h;  /* 外框 */
    int32_t  cw, ch;      /* 内容区 */
    uint32_t owner_pid;
    uint32_t parent;
    uint32_t screen_w, screen_h;
};
```

事件结构：

```c
struct minios_win_event {
    uint32_t size;        /* sizeof */
    uint32_t type;
    uint32_t win;
    uint32_t seq;
    int32_t  x, y;
    uint32_t buttons;
    uint32_t key;
    uint32_t mods;
    uint32_t width, height;
    uint32_t reserved;
};
```

旧 `struct minios_canvas_event` 保持 28 字节不变；新 syscall 只接受新结构。旧 app 继续走 `SYS_CANVAS_EVENT`。

### 4.5 `SYS_WIN_DRAW` v2

旧 `struct gui_canvas_cmd` 是 28 字节，没有 `size` 字段；直接扩大会让内核从旧用户指针多读 4 字节。因此新 syscall 用独立 v2 结构：

```c
struct minios_win_draw {
    uint32_t size;        /* sizeof(struct minios_win_draw) */
    uint32_t op;
    int32_t  x, y, w, h;
    uint32_t color;
    const char *text;
    uint32_t len;
    uint32_t aux0;
    uint32_t aux1;
};
```

- `size` 必须 `>= offsetof(...end)`；内核只拷贝 `min(size, sizeof)`，剩余字段清零，保证向前兼容。
- `op` 复用旧 0..10（clear/pixel/rect/line/text8/box/circle/blit8/circle_batch/blit32），新增：
  - 20 `push_clip(x,y,w,h)`
  - 21 `pop_clip()`
  - 22 `set_alpha`（可选，v1 不做）
- 文本统一走 `SYS_WIN_TEXT`，`op 4` 只作为旧 8×8 ASCII 兼容。
- `SYS_WIN_DRAW` 的 `flags` 保留：bit0 = 不自动 present（batch 模式），bit1 = 严格模式（越界返回错误而不是裁剪）。

### 4.6 `SYS_WIN_TEXT`

```c
struct minios_text_req {
    uint32_t size;
    int32_t  x, y;        /* 布局框左上角 */
    int32_t  w, h;        /* w<0 = 不换行；h<0 = 自动高度 */
    const char *text;     /* UTF-8，不必 NUL 结尾 */
    uint32_t len;
    uint32_t font;        /* 0 = 默认 body */
    uint32_t color;
    uint32_t flags;       /* TEXT_* */
};

#define TEXT_WRAP       0x0001u
#define TEXT_ELLIPSIS   0x0002u
#define TEXT_ALIGN_LEFT 0x0000u
#define TEXT_ALIGN_CENTER 0x0010u
#define TEXT_ALIGN_RIGHT  0x0020u
#define TEXT_CLIP       0x0040u
#define TEXT_MONO       0x0080u
#define TEXT_NO_NEWLINE 0x0100u
```

返回：实际绘制行数（≥0），或负 errno。`h < 0` 表示不限制高度、按内容自然排布；要预先测量尺寸请走 `SYS_FONT op 2`，不要用 `SYS_WIN_TEXT` 兼职 measure。

### 4.7 `SYS_FONT`

```c
struct minios_font_info {
    uint32_t size;
    uint32_t face_id;
    uint32_t pixel_h;
    uint32_t ascent, descent, line_gap;
    uint32_t space_w;
    uint32_t flags;       /* CJK / MONO / BOLD */
    char name[16];
};

struct minios_text_measure {
    uint32_t size;
    const char *text;
    uint32_t len;
    uint32_t font;
    int32_t  max_w;       /* <0 = 不换行 */
    int32_t  out_w, out_h;
    uint32_t out_lines;
};
```

op：

| op | 名称 | 参数 |
| ---: | --- | --- |
| 0 | load_pack | path ptr |
| 1 | info | `minios_font_info *` |
| 2 | measure | `minios_text_measure *` |
| 3 | select_default | font handle |
| 4 | list_faces | index + `minios_font_info *` |

### 4.8 旧 Canvas API 映射

旧 `SYS_CANVAS_CTL`（25）/`SYS_CANVAS_DRAW`（26）/`SYS_CANVAS_EVENT`（27）保持不变，内部映射：

| 旧调用 | 新行为 |
| --- | --- |
| `op 1 open(title)` | 若 `wgroup.default_win` 已开，更新 title 并返回 0（保持旧行为）；否则 `win_create(flags=0)` 并设为 default |
| `op 0 close` | `win_destroy(default)`；清 default |
| `op 6/7 batch/present` | 对 default 窗口 |
| `op 8 capture` | 对 default 窗口 |
| `op 9 config` | 对 default 窗口 |
| `op 10 title` | 对 default 窗口 |
| `op 13 wait` | 对 default 窗口；旧语义返回 1/0 |
| `op 14 capture_state` | 对 default 窗口 |
| `SYS_CANVAS_DRAW` | 对 default 窗口，旧 28B cmd |
| `SYS_CANVAS_EVENT` | 对 default 窗口，旧 28B event |

兼容性决策：

- 旧 app 第二次 `minios_canvas_open()` 仍返回 0，不创建第二个窗口；这样 Notepad/Files 等不会突然多窗口。
- 新 app 用 `minios_win_create()`；若要先拿默认窗口，可 `win_default()`。
- `minios_canvas_close()` 只关 default；其他窗口不受影响。

### 4.9 安全与校验（所有新 syscall 必须遵守）

1. **句柄**：先查 `slot < WIN_MAX`、`gen` 相等、`state == OPEN`、`owner_pid == 当前 PID`；任何一步失败返回 `EINVAL`/`EPERM`，不触碰指针。
2. **用户指针**：一律 `copy_from_user`/`copy_to_user`，长度先做上界检查，禁止 `ptr + len` 回绕；沿用 `user_ptr_ok`/`user_ptr_writable` 的写法（`c/kernel.c` 现有约定）。
3. **结构体版本**：所有带 `size` 的结构先检查 `size >= 最小版本` 且 `size <= sizeof`；只拷贝 `min(size, sizeof)`，剩余清零。
4. **路径**：`SYS_FONT load_pack` 只允许 MiniFS/RAMFS 的只读文件，长度 ≤ 255，加载大小 ≤ 256 KB；不从用户缓冲区直接解析。
5. **窗口归属**：`SYS_WIN_CTL/DRAW/TEXT/EVENT/POST` 只能操作当前 PID 的窗口；子窗口的 parent 也必须是当前 PID 的窗口。
6. **绘制边界**：所有坐标/宽高先做有符号溢出检查；裁剪到 canvas + clip 栈；`w/h` 为负时按 API 语义处理，不能进入 `for` 循环。
7. **事件拷贝**：`max` 限制为 `WIN_EVQ`（32），不信任 `out` 指针；先校验再写。

### 4.10 运行时封装

`c/minicc/rt/include/minios.h` 增加：

```c
typedef uint32_t minios_win_t;

minios_win_t minios_win_create(const char *title, int w, int h, uint32_t flags);
int  minios_win_destroy(minios_win_t win);
int  minios_win_config(minios_win_t win, int w, int h, int min_w, int min_h, uint32_t flags);
int  minios_win_set_title(minios_win_t win, const char *title);
int  minios_win_show(minios_win_t win);
int  minios_win_hide(minios_win_t win);
int  minios_win_focus(minios_win_t win);
int  minios_win_capture(minios_win_t win, uint32_t flags);
int  minios_win_set_parent(minios_win_t win, minios_win_t parent, uint32_t flags);
int  minios_win_info(minios_win_t win, struct minios_win_info *out);
int  minios_win_batch(minios_win_t win, int on);
int  minios_win_present(minios_win_t win);
int  minios_win_close_ack(minios_win_t win, int accept);

int  minios_win_draw(minios_win_t win, const struct minios_win_draw *cmd);
int  minios_win_text(minios_win_t win, const struct minios_text_req *req);
int  minios_win_read(minios_win_t win, struct minios_win_event *ev, uint32_t max);
int  minios_win_wait(minios_win_t win, struct minios_win_event *ev, uint32_t timeout_ms);

int  minios_font_load(const char *path);
int  minios_font_info(uint32_t font, struct minios_font_info *out);
int  minios_text_measure(const char *text, uint32_t len, uint32_t font,
                         int max_w, int *out_w, int *out_h, uint32_t *out_lines);
```

旧 `minios_canvas_*` 内部改成调用 `minios_win_*` 的 default 路径，或继续走旧 syscall（建议继续走旧 syscall，减少回归面）。

---

## 5. 输入、焦点与窗口级锁

这一节是 Gemini 所说“锁定之类的复杂东西”的 GUI 部分。它不是线程锁，而是**窗口管理器的所有权/互斥状态**。

### 5.1 六类窗口级锁

| 锁 | 粒度 | 持有者 | 获取 | 释放 | 失去时 |
| --- | --- | --- | --- | --- | --- |
| **焦点锁** | 全局唯一 | focus window | 点击/`win_focus`/Alt-Tab | 失焦/关闭 | 旧窗口收 `FOCUS(0)` + 合成 KEY_UP |
| **键盘捕获** | 全局唯一 | focused canvas | `WIN_CAPTURE_KEYBOARD` | 显式释放/失焦/关闭 | 收 `CAPTURE_LOST` |
| **鼠标捕获** | 全局唯一 | focused canvas | `WIN_CAPTURE_MOUSE` | 显式释放/失焦/Esc/关闭 | 收 `CAPTURE_LOST`；光标恢复 |
| **模态锁** | 每进程栈 | modal window | `WIN_F_MODAL` + parent | 关闭/`close_ack` | owner 链恢复可交互；焦点回 owner |
| **关闭锁** | 每窗口 | WM + app | `WIN_F_CLOSE_CONFIRM` | app `close_ack` / destroy | `close_pending` 清除或强制销毁 |
| **绘制锁** | 每窗口 | owner 线程 | `begin_draw`/batch | `present`/`end_draw`/退出 | 释放 `draw_owner`；batch 丢弃 |

### 5.2 焦点规则

- 一个窗口只有在 `visible && !minimized && state==OPEN` 时才能成为焦点。
- `win_focus(handle)` 是**请求**，返回实际获得焦点的 handle：被 modal 阻塞、窗口已销毁、desktop 等情况会返回实际焦点，app 应使用返回值。
- 焦点变化顺序：
  1. 旧窗口：发 `FOCUS(0)`；
  2. 旧窗口：对每个仍按下的键合成 `KEY_UP`（复用 `canvas_release_keys()` 思路）；
  3. 旧窗口：清 mouse capture，发 `CAPTURE_LOST`；
  4. 新窗口：`bring_front`（含 owner 组）；
  5. 新窗口：发 `FOCUS(1)`。
- 失焦时**不要**清 `kbd_capture` 标志？必须清：否则后台窗口仍认为可以收键。清后发 `CAPTURE_LOST`。
- `gui_key_ex2()`（`c/gui.c:6388`）目前只对 focus window 分发；多窗口后仍然只对 focus 分发，但事件推进 focus 窗口自己的队列，且 `mods` 用新字段。

### 5.3 鼠标捕获规则

- 只有 focused 窗口可以持有 mouse capture（保持当前 `canvas_mouse_lock_slot()` 的安全语义）。
- 捕获时：
  - 隐藏系统光标；
  - 所有鼠标移动转为相对位移，事件 `x/y` 为 delta，`buttons` 带 `GUI_MOUSE_RELATIVE`；
  - 点击/滚轮仍投递给捕获窗口；
  - Esc 立即释放捕获，但 Esc 本身仍投递。
- 捕获被夺走/失焦/关闭：发 `CAPTURE_LOST`；系统光标恢复；不要发假的 `MOUSE_UP`（app 自己处理）。
- 一个进程可以有多个窗口，但**全局只能有一个 mouse capture**；这是有意的互斥锁。

### 5.4 模态规则

- `WIN_F_MODAL` 必须有 parent；打开时：
  - 把 modal 压入 `win_group.modal_top` 栈；
  - 保存 `focus_save = 当前焦点`；
  - 焦点强制给 modal；
  - owner 链上所有窗口标记 `blocked_by_modal`（不修改窗口自身 flags，用派生状态计算）。
- 输入路由：
  - 键盘只给 modal 及其子窗口；
  - 鼠标点击 owner：不激活 owner；可选 beep/闪烁；
  - 任务栏点击 owner：可以恢复 owner 组，但焦点仍给 modal。
- 关闭 modal：
  - 弹出栈；恢复 `focus_save`（若已销毁则选同组下一个）；
  - 若 modal 是 `CLOSE_CONFIRM`，同样走 close_ack。
- 嵌套 modal：栈式，只有栈顶可交互；关闭栈顶后下层 modal 恢复。
- 跨进程：不阻塞其他进程；每个进程独立 modal 栈。这样文件对话框不会卡住整个桌面。

### 5.5 关闭握手

`WIN_F_CLOSE_CONFIRM` 的流程：

1. 用户点 `[x]` 或 `Alt-F4`。
2. 内核置 `close_pending=1`，发 `WIN_EV_CLOSE`；**不隐藏、不释放**。
3. app 显示“未保存”对话框；用户选择：
   - 保存并关闭：app 保存后 `win_close_ack(win, 1)` → 内核销毁；
   - 取消：`win_close_ack(win, 0)` → 清 `close_pending`，窗口继续；
   - 直接关闭：`win_destroy(win)`。
4. 若 app 长时间不响应：不自动杀；用户可通过任务管理器 kill。避免误杀未保存文档。
5. 非 `CLOSE_CONFIRM`：内核可直接销毁；旧 Canvas 兼容路径可以先发 `CLOSE` 再隐藏，保持旧行为。

### 5.6 绘制锁与 resize

- `win_batch(win, 1)`：获取 per-window draw lock（v1 单线程只需置 `draw_owner`），分配 back，`target=back`。
- `win_present(win)`：在 `gui_lock` 内交换 `front/back` 指针，把 `unpublished` damage 映射到屏幕 damage，释放 draw lock。
- `win_batch(win, 0)`：`target=front`，释放 draw lock；未 present 的 back 内容丢弃（或保留）。
- `win_destroy` 时若 `draw_owner` 非 0：释放锁，`state=ZOMBIE`，surface 等 refs。
- **resize**：
  - WM 改窗口外框 → 发 `WIN_EV_RESIZE`（带新 `width/height`）→ 更新 `win->w/h`；
  - app 收到 RESIZE 后调 `win_config` 申请新 surface；
  - 在 `win_config` 重新分配期间，`draw` 返回 `EAGAIN`（或阻塞到完成）；app 应重试；
  - 使用 `resize_seq` 防止旧尺寸的绘制覆盖新 buffer。
- v1 不允许“窗口尺寸已变但 surface 未变”时 app 直接画；内核拒绝越界并返回 `EINVAL`，避免旧 CANVAS_MAX 裁剪逻辑掩盖问题。

### 5.7 事件顺序保证

对同一窗口，内核保证：

```
FOCUS(1) -> [KEY_DOWN ... KEY_UP] -> RESIZE -> ... -> CLOSE -> (FOCUS(0)?)
```

- `RESIZE` 在几何更新之后、下一次绘制之前投递；app 可以先处理 RESIZE 再 draw。
- `CLOSE` 之后不再投递鼠标/键盘；`CAPTURE_LOST` 可以在 `CLOSE` 前。
- `OVERFLOW` 是合成事件，`seq` 取当前 `ev_seq`，`buttons` 为丢弃计数。
- `FOCUS(0)` 之后到 `FOCUS(1)` 之前，窗口不应收到键事件。

---

## 6. 锁与并发模型

### 6.1 内核锁分类

| 类型 | 睡眠 | IRQ | 用途 | 现有/新增 |
| --- | --- | --- | --- | --- |
| `k_spin_t` | 否 | 关中断 | 极短临界区：task 表、pipe ring、font cache、window 表指针交换 | 新增 |
| `gui_lock` | 否 | 关中断、可递归 | 窗口表、z-order、焦点、捕获、事件队列、窗口 flags | 新增 |
| `kmutex_t` | 是 | 可开中断 | FDC/ATA/net/module/ramfs 长操作 | 升级现有 |
| `kwaitq_t` | 是 | 调用者决定 | 多等待者队列 | 新增 |
| `sync_obj` | 是 | 可开中断 | 用户 mutex/cond/sem/event | 新增 |
| `file_lock` | 是 | 可开中断 | 可选文件锁 | 新增 |

**铁律**：

1. IRQ-off 锁是**叶子锁**：持有它时不能 `kmutex_lock`、不能 `sched_yield`、不能 `kernel_alloc_pages_zero`、不能拷用户内存（可能缺页）。
2. `gui_lock` 是 IRQ-off 且可递归的；只在 task 上下文使用；临界区尽量短。
3. `kmutex` 可以睡眠；持有它时只能短暂拿 `k_spin`，不能拿 `gui_lock`。
4. 任何在 IRQ handler 里运行的代码只能投递输入到环形队列，不能画图、不能拿 `kmutex`、不能唤醒复杂对象。
5. 销毁/分配内存放锁外；锁内只改状态和指针。

### 6.2 GUI 锁实现

```c
static volatile int gui_lock_depth;
static uint32_t gui_lock_flags;

static inline void gui_lock(void) {
    uint32_t flags;
    __asm__ __volatile__("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    if (gui_lock_depth++ == 0)
        gui_lock_flags = flags;
}

static inline void gui_unlock(void) {
    if (--gui_lock_depth == 0)
        __asm__ __volatile__("pushl %0; popfl" : : "r"(gui_lock_flags) : "memory");
}
```

- 可递归，避免 `focus_window()` 内部调 `canvas_notify_focus()` 再进锁导致自死锁。
- 递归只应在同一 task；IRQ handler 不会调用。
- 若将来 SMP：改成关中断 + `xchg` 自旋，并记录 owner CPU；v1 单核不需要。

### 6.3 `kmutex` v2

现有 `kmutex_t`（`c/kmutex.h`）只有 owner/depth/统计，等待者靠扫描 task 表。v2：

```c
struct kmutex {
    int owner;            /* task slot；-1 = free */
    uint16_t depth;
    uint16_t flags;       /* RECURSIVE / ROBUST */
    uint32_t owner_pid;
    kwaitq_t waiters;     /* 多等待者 FIFO */
    uint32_t acquires, contends;
    uint8_t trace;
};

int  kmutex_lock(kmutex_t *m, uint32_t timeout_ms);
int  kmutex_trylock(kmutex_t *m);
void kmutex_unlock(kmutex_t *m);
void kmutex_release_task_all(int slot);
```

- 保留旧 `kernel_fdc_lock()` 等包装，行为不变。
- 等待队列：
  ```c
  #define KWAITQ_MAX 16
  struct kwaitq {
      uint8_t head, tail;
      uint8_t task[KWAITQ_MAX];
  };
  ```
- `kwaitq_sleep(q, timeout)`：
  1. 关中断；
  2. 若 `q` 已满，退化到扫描 task 表或返回 `EAGAIN`（实现选一个；建议满时直接让出并重试）；
  3. 记录 `task->wait_obj = q`、`wait_seq = q->seq`；
  4. `state=BLOCKED`、`sleep_until`；
  5. 开中断、`sched_yield`；
  6. 返回后关中断，从队列移除，恢复。
- 唤醒：`kwaitq_wake_one/all` 只把 task 状态改 READY，不直接 switch。
- **丢失唤醒**：所有等待必须在关中断下“检查条件 + 入队”；唤醒在关中断下“改状态”。这样不会漏。
- `timeout_ms == 0` 表示无限等待；`trylock` 不等待。
- 递归：owner 相同则 `depth++`；`unlock` 深到 0 才释放并唤醒一个。
- 进程退出：`kmutex_release_task_all(slot)` 清理该 task 持有的所有 kernel mutex；用户 sync 对象另走 `sync_release_pid`。

### 6.4 用户同步对象 `SYS_SYNC`

v1 单线程应用用不到，但这是“将来线程化”与“跨进程协作”的基础。设计成**进程内句柄表**；跨进程命名对象作为可选扩展。

```c
#define SYNC_MUTEX  1
#define SYNC_COND   2
#define SYNC_SEM    3
#define SYNC_EVENT  4

#define SYNC_MUTEX_RECURSIVE 0x01u
#define SYNC_MUTEX_ROBUST    0x02u
#define SYNC_EVENT_MANUAL    0x01u

struct sync_obj {
    uint8_t  type, state, flags;
    uint16_t depth;
    uint32_t handle, owner_pid, owner_tid;
    uint32_t count, max_count;
    kwaitq_t waiters;
    struct sync_obj *next_free;
};
```

`SYS_SYNC(op, a1, a2, a3)`：

| op | 名称 | a1 | a2 | a3 | 返回 |
| ---: | --- | --- | --- | --- | --- |
| 0 | create | `type \| flags` | initial | 0 | handle |
| 1 | lock | handle | timeout_ms | flags | 0 / `-ETIMEDOUT` / `-EOWNERDEAD` |
| 2 | trylock | handle | 0 | 0 | 0 / `-EBUSY` |
| 3 | unlock | handle | 0 | 0 | 0 / `-EPERM` |
| 4 | destroy | handle | 0 | 0 | 0 |
| 5 | cond_wait | cond | mutex | timeout_ms | 0 / `-ETIMEDOUT` |
| 6 | cond_signal | cond | n | 0 | 唤醒数 |
| 7 | cond_broadcast | cond | 0 | 0 | 唤醒数 |
| 8 | sem_wait | sem | timeout_ms | 0 | 0 / `-ETIMEDOUT` |
| 9 | sem_post | sem | n | 0 | 0 |
| 10 | event_wait | event | timeout_ms | flags | 0 / `-ETIMEDOUT` |
| 11 | event_set | event | flags | 0 | 0 |
| 12 | event_reset | event | 0 | 0 | 0 |
| 13 | consistent | handle | 0 | 0 | 0（robust mutex 修复后调用） |

语义：

- **mutex**：默认非递归；`RECURSIVE` 时同 owner 可重入。`ROBUST` 时 owner 退出后，下一个 waiter 返回 `-EOWNERDEAD` 并获得锁；调用 `consistent` 后状态恢复。
- **cond**：`cond_wait` 必须在持锁时调用；内核原子地释放 mutex、入 cond 等待队列、睡眠；被唤醒后重新获取 mutex 再返回。允许虚假唤醒，用户循环检查条件。
- **sem**：计数 0..max；`post` 超 max 返回 `-EOVERFLOW`；`wait` 在 0 时睡眠。
- **event**：manual-reset 的 `set` 保持到 `reset`；auto-reset 的 `set` 唤醒一个后自动清。
- **句柄**：`(gen<<16)|slot`，owner PID 校验；进程退出自动释放所有对象并唤醒 waiter（`-EOWNERDEAD`/`-ECANCELED`）。
- **超时**：统一 `timeout_ms`，0 = 立即返回，`0xFFFFFFFF` = 无限；返回 `-ETIMEDOUT`。
- **EINTR**：当前信号模型简单；收到 SIGTERM/SIGKILL 时进程直接退出，不返回。将来接信号时再加。

**跨进程**：

- v1 句柄只在本进程有效；`spawn` 不继承 sync 对象（与 pipe 不同）。
- 可选扩展 `SYNC_NAMED`：全局名字表 `name[16]`，`create/open` 按名字查找，引用计数；用于两个进程协作写同一文件。v1 先不做，文件锁覆盖这个需求。

### 6.5 用户态原子快速路径

对非常短的临界区（统计、引用计数），提供 header-only：

```c
#include <stdatomic.h>

typedef struct { _Atomic int v; } minios_spin_t;

static inline void minios_spin_lock(minios_spin_t *s) {
    while (atomic_exchange_explicit(&s->v, 1, memory_order_acquire)) {
        while (atomic_load_explicit(&s->v, memory_order_relaxed))
            __asm__ __volatile__("pause");
    }
}
static inline void minios_spin_unlock(minios_spin_t *s) {
    atomic_store_explicit(&s->v, 0, memory_order_release);
}
```

MiniCC 已支持 `<stdatomic.h>` / `atomic_exchange`（`c/minicc/src/builtin_inc.c`）；如果某个编译路径不支持，可退化为 `__c11_atomic_exchange` 或内联 `xchg`，但**不要**用编译器私有 `__atomic_*` 作为 SDK 公共接口。

- 单核抢占式调度下，自旋锁**不能**保护“持锁者可能被换出”的长临界区；只用于几条指令。
- 需要阻塞的锁一律用 `SYS_SYNC`。
- 不要用自旋锁保护画布绘制；用 `win_batch/present`。

### 6.6 文件锁（可选）

`SYS_FLOCK(fd, op, timeout_ms, flags)`：

```c
#define MINIOS_LOCK_SH  1u
#define MINIOS_LOCK_EX  2u
#define MINIOS_LOCK_NB  4u
#define MINIOS_LOCK_UN  8u
```

- advisory：只在所有参与者都调用时有效；不阻止普通 `read/write`。
- 锁身份：RAMFS 用 `(ram_index, generation)`；FAT32 用 `(volume, dir_cluster, name_hash)`。不是路径字符串，避免 rename 后锁错。
- 锁 owner 是 PID；`close(fd)` 释放该 fd 上的锁；进程退出释放全部。
- 阻塞等待带 timeout；v1 不做死锁检测；文档要求“不要嵌套两把文件锁”。
- 用途：两个编辑器/进程同时写同一文件时，`Save` 前 `EX` 锁，避免 SaveFS 快照读到半写状态。

### 6.7 锁顺序与禁用模式

```text
k_spin (leaf)
  └── 不可再拿任何会睡眠的锁

gui_lock (irq-off, recursive)
  └── 不可拿 kmutex / 不可分配 / 不可 sleep

kmutex (sleeping)
  └── 可短暂拿 k_spin
  └── 不可拿 gui_lock

sync_obj (sleeping)
  └── 内部可拿 kmutex
  └── 不可拿 gui_lock

file_lock (sleeping)
  └── 内部拿 kmutex / ata
  └── 不可拿 gui_lock
```

禁止：

- 在 IRQ handler 里 `kmutex_lock` / `gui_lock` / 分配页 / 唤醒 cond。
- 在 `gui_lock` 内 `copy_from_user`（可能缺页/睡眠）。
- 在 `gui_lock` 内 `win_destroy` 释放 surface。
- 在持有 `kmutex` 时调 `win_focus`/`win_destroy`（会拿 gui_lock）。
- 在 `win_batch` 未 present 时退出进程：退出清理必须释放 draw lock 并丢弃 back。

### 6.8 线程化后需要改什么（未来）

- `struct task` → `struct thread`；新增共享 `struct process`：
  ```c
  struct process {
      uint32_t pid;
      uint32_t threads;
      uint32_t *pd;          /* 共享页目录 */
      struct fd_entry *fds;  /* 共享 fd 表 */
      struct win_group *wgroup;
      struct sync_table *sync;
      uint32_t exit_code;
  };
  ```
- `SYS_THREAD_CREATE(entry, arg, stack, flags)`：共享 CR3，分配内核栈/TLS/FPU；`SYS_THREAD_JOIN/EXIT`；`exit_group` 退出整个进程。
- `SYS_WIN_POST(win, event)`：允许 worker 线程向 UI 线程投递事件；内核校验 owner 进程，不直接画。
- UI 线程亲和：只有创建窗口的线程（`owner_tid`）可以调 `SYS_WIN_DRAW/TEXT/BATCH`；其他线程只能 `POST`。
- 现有 `win_group` / `sync_obj` / `file_lock` 的 owner 从 PID 扩展为 `(pid, tid)`；robust 清理按线程/进程两级。
- `<threads.h>` / `pthread` 可在 `SYS_SYNC` + `SYS_THREAD_*` 上实现；不在本设计范围。

---

## 7. 布局引擎

### 7.1 目标

- 取代“每个控件手算 `(x,y,w,h)`”。
- 支持 Row / Column / Grid / Flex / padding / gap / align / min-max / scroll / clip。
- 整数运算，MiniCC `--slim -O1` 可编译，C++ 头文件兼容。
- 不要求两遍渲染；用显式 `UiSize[]` 数组做确定性分配，避免即时模式里“还不知道总 flex 权重”的问题。

### 7.2 基础类型

```c
typedef struct UiRect { int x, y, w, h; } UiRect;

enum { UI_ROW = 0, UI_COL = 1 };

enum {
    UI_ALIGN_START = 0,
    UI_ALIGN_CENTER,
    UI_ALIGN_END,
    UI_ALIGN_STRETCH
};

enum {
    UI_JUSTIFY_START = 0,
    UI_JUSTIFY_CENTER,
    UI_JUSTIFY_END,
    UI_JUSTIFY_SPACE_BETWEEN,
    UI_JUSTIFY_SPACE_AROUND
};

enum {
    UI_SIZE_FIXED = 0,
    UI_SIZE_PCT,       /* value = 百分比 * 100，例如 5000 = 50% */
    UI_SIZE_FLEX,      /* value = 权重 */
    UI_SIZE_CONTENT    /* value = 已测量好的内容像素 */
};

typedef struct UiSize {
    uint8_t kind;
    int16_t value;
    int16_t min_px;
    int16_t max_px;
} UiSize;

static inline UiSize ui_fixed(int px) {
    UiSize s = { UI_SIZE_FIXED, (int16_t)px, 0, 0 };
    return s;
}
static inline UiSize ui_pct(int pct100) {
    UiSize s = { UI_SIZE_PCT, (int16_t)pct100, 0, 0 };
    return s;
}
static inline UiSize ui_flex(int weight) {
    UiSize s = { UI_SIZE_FLEX, (int16_t)weight, 0, 0 };
    return s;
}
static inline UiSize ui_content(int px) {
    UiSize s = { UI_SIZE_CONTENT, (int16_t)px, 0, 0 };
    return s;
}
```

`int16_t` 足够：窗口内容最大 1024×768，权重 1..1000。

### 7.3 Row / Column 分配算法

```c
int ui_layout_row(const UiRect *frame, const UiSize *items, int n,
                  int gap, int pad, int align, int justify, UiRect *out);
int ui_layout_col(const UiRect *frame, const UiSize *items, int n,
                  int gap, int pad, int align, int justify, UiRect *out);
```

算法（以 row 为例）：

1. 可用主轴 = `frame->w - 2*pad`；交叉轴 = `frame->h - 2*pad`。
2. 固定/百分比/内容项先算：
   - `FIXED`: `value`
   - `PCT`: `usable * value / 10000`
   - `CONTENT`: `value`（调用者用 `ui_text_width()` 等测量）
   - 应用 `min_px/max_px`。
3. `used = sum(bases) + gap*(n-1)`；`remaining = usable - used`。
4. `total_flex = sum(weights)`；若 `remaining > 0 && total_flex > 0`：
   - 每项 `share = remaining * weight / total_flex`；
   - 最后一项拿余数，保证总宽精确；
   - 应用 min/max；若被 clamp，剩余空间再分一轮（最多 2 轮，避免复杂迭代）。
5. 若 `remaining < 0`：按 `shrink` 规则压缩 flex 项/内容项（默认只压缩 flex；没有 flex 则从最后一项开始截断）。
6. 主轴定位：
   - `JUSTIFY_START/CENTER/END`：整体平移；
   - `SPACE_BETWEEN/AROUND`：重新分配 gap。
7. 交叉轴：
   - `START/CENTER/END`：按 item 的 `h`（col 则 `w`）放置；
   - `STRETCH`：填满交叉轴。
8. 输出 `out[i]` 为屏幕绝对坐标。

Column 对称。

### 7.4 Grid

```c
int ui_layout_grid(const UiRect *frame,
                   const UiSize *cols, int ncols,
                   const UiSize *rows, int nrows,
                   int gap_x, int gap_y, int pad,
                   UiRect *cells);
```

- 先按 row/col 算法分别算列宽/行高（`FLEX` 分配剩余）。
- `cells[r*ncols + c]` 填绝对矩形。
- v1 不支持跨列/跨行；需要时用 `ui_layout_row` 嵌套实现。
- 文件对话框的按钮栏、设置页可用 Grid。

### 7.5 嵌套、滚动、裁剪

```c
typedef struct UiScroll {
    int x, y;          /* 内容偏移，负值 */
    int content_w, content_h;
    int view_w, view_h;
} UiScroll;

void ui_scroll_begin(UiScroll *s, UiRect view);
void ui_scroll_end(void);
int  ui_scroll_v(UiCtx *u, int id, UiRect track, int total, int visible, int *scroll);
```

- `ui_scroll_begin()` 推入一个平移 + clip；`ui_scroll_end()` 弹出。
- 内核 `SYS_WIN_DRAW` 新增 `push_clip/pop_clip`（§4.5），保证子控件不会画到滚动区外。
- 若不想加内核 clip 栈，SDK 也可以在绘制前判断 `ui_rect_intersect()`；但文本/图片跨边界仍需内核裁剪。**建议加 clip 栈**，实现成本低（每窗口 8 层矩形）。
- `ui_scroll_v()` 复用现有 `ui_scrollbar_v()`，只改签名用 `UiRect`。

### 7.6 内容测量

即时模式没有“measure pass”，因此：

- 文本：`ui_text_width(font, s)`、`ui_text_height(font, s, max_w)`。
- 按钮：`ui_btn_measure(font, label) -> w = text_w + 2*pad_x, h = line_h + 2*pad_y`。
- 列表/树：行高固定 `font->line_h + 6`。
- 复杂控件：调用者传 `ui_content(px)`；或提供 `ui_measure_fn` 回调（可选，v2 再加）。
- 布局结果可缓存：`UiWindow` 每帧只在 RESIZE/字体/主题变化时重算；普通帧复用 rect 数组。

### 7.7 主题/字体 metrics

```c
typedef struct UiMetrics {
    int scale;          /* 1 或 2；320×200 用 1，1024×768 用 1/2 可选 */
    int gap;
    int pad;
    int row_h;
    int btn_h;
} UiMetrics;

typedef struct UiTheme {
    uint32_t colors[...];
    UiFont title, body, caption, mono;
    UiMetrics m;
} UiTheme;
```

- 不再用全局 `UI_CHAR_W/H` 算宽度；保留宏作为 ASCII fallback。
- `ui_px(n)` = `n * metrics.scale`；`ui_font_body()` 返回当前主题的正文字体。
- 320×200：`scale=1`，body 用 8×8/8×12，dialog 用 compact 布局（见 §9.1）。

### 7.8 使用示例

```c
UiRect root = { 0, 0, win_w, win_h };
UiSize rows[3] = { ui_fixed(28), ui_flex(1), ui_fixed(32) };
UiRect r[3];
ui_layout_col(&root, rows, 3, 6, 8, UI_ALIGN_STRETCH, UI_JUSTIFY_START, r);

ui_toolbar(r[0]);
ui_well(r[1]);
ui_statusbar(r[2]);
```

嵌套：

```c
UiSize cols[3] = { ui_fixed(180), ui_flex(1), ui_fixed(220) };
UiRect c[3];
ui_layout_row(&r[1], cols, 3, 8, 0, UI_ALIGN_STRETCH, UI_JUSTIFY_START, c);
draw_tree(c[0]);
draw_editor(c[1]);
draw_properties(c[2]);
```

### 7.9 旧控件迁移

- 为每个旧控件加 `_r` 版本，参数从 `(x,y,w,h)` 改成 `UiRect`：
  ```c
  static inline int ui_btn_r(UiCtx *u, int id, UiRect r, const char *label, int primary);
  ```
- 旧函数变成 wrapper：
  ```c
  static inline int ui_btn(UiCtx *u, int id, int x, int y, int w, int h,
                           const char *label, int primary) {
      UiRect r = { x, y, w, h };
      return ui_btn_r(u, id, r, label, primary);
  }
  ```
- 不强制一次性迁移所有 app；新代码用 `_r`，旧代码继续工作。

---

## 8. 字体与文本

### 8.1 字体层级

| Token | 用途 | 建议尺寸 | 字符集 |
| --- | --- | --- | --- |
| `UI_FONT_TITLE` | 窗口标题、页标题 | 16×16 CJK / 8×16 ASCII | ASCII + 常用 CJK |
| `UI_FONT_BODY` | 正文、按钮、列表 | 12×12 CJK / 6×12 ASCII | ASCII + GB2312 一级 |
| `UI_FONT_CAPTION` | 辅助说明、状态栏 | 8×12 ASCII | ASCII |
| `UI_FONT_MONO` | 编辑器、终端 | 8×8 / 8×16 | ASCII |

```c
typedef struct UiFont {
    uint32_t id;        /* 内核字体句柄；0 = 默认 body */
    int pixel_h;
    int ascent, descent, line_h;
    int space_w;
    int flags;
} UiFont;
```

- 字体句柄是 `uint32_t`；0 表示默认 body。
- 粗体：v1 用独立 face 或“双重绘制 offset 1px”；不做可变字重。
- 行高 = `ascent + descent + line_gap`。

### 8.2 字体包格式 `MFT2`

```
Header (32 B):
  magic "MFT2"         4
  version              2   (1)
  header_size          2   (32)
  face_count           2
  flags                2
  total_size           4
  crc32                4
  reserved            12

Face directory (face_count * 36 B):
  name[12]            12   "UI12" / "UI16"
  pixel_w              1   ASCII/CJK 方块宽度，通常 = pixel_h
  pixel_h              1
  ascent               1
  descent              1
  line_gap             1
  flags                1   (CJK/MONO/BOLD)
  glyph_count          2
  cmap_offset          4
  cmap_count           4
  bitmap_offset        4
  bitmap_bytes         4

Cmap entry (8 B, 按 codepoint 升序):
  codepoint           4
  glyph_index         2
  advance_x            1
  flags                1   (0 = 1bpp; 1 = 4bpp)

Bitmap:
  glyph_index * glyph_bytes
  glyph_bytes = ceil(pixel_w/8) * pixel_h   (1bpp)
  pixel_w 默认 = pixel_h（CJK 方块）；ASCII 可窄，用 advance_x 控制前进
```

同一 face 内 ASCII 可以放在 `pixel_w` 单元的左半，`advance_x` 设为较窄值。1bpp 只画 `1` 位，空白像素不会擦除相邻字形；因此不需要为 ASCII 单独建 face。

- `cmap` 必须按 codepoint 排序，内核二分查找；找不到 -> fallback face -> `?`。
- 所有 offset/size 做边界校验；CRC32 校验失败拒绝加载。
- 字体包放 MiniFS（`FONT.MFT`），启动时 `SYS_FONT op 0` 加载到页帧池；不占 `.bss`。
- 预计大小（1bpp，每行按字节对齐）：
  - 12×12：`glyph_bytes = 2 * 12 = 24`；GB2312 一级 3755 字 × 24 ≈ 88 KB；
  - 16×16：`glyph_bytes = 2 * 16 = 32`；常用 1000 字 × 32 ≈ 31 KB；
  - cmap 8 B/项：约 4,850 项 ≈ 38 KB；加 ASCII/头，总计约 150–160 KB。
  - 当前 MiniFS 空闲 632 扇区 = 323,584 B（`c/build/minifs.bin` 1,344 扇区，`FS_LBA=584`，`SAVEFS_LBA=2560`），放完字体还剩约 165 KB，高于 `FS_RESERVE_SECTORS=128`（64 KB）；构建脚本必须继续检查。
  - 如果预算紧张，可先只带 12×12 一级字库（约 88 KB 位图 + 30 KB cmap ≈ 120 KB），16×16 标题字后续再加。

### 8.3 UTF-8 与文本绘制

- 内核 `SYS_WIN_TEXT` 内做 UTF-8 解码：
  - 1/2/3/4 字节序列；非法序列 -> `U+FFFD`；
  - 不支持组合字符/零宽连接/emoji 颜色；缺字 -> `?`。
- 文本布局：
  1. 按 `\n` 分段；
  2. Latin 按空格/连字符断行；单词超宽则按字符断；
  3. CJK 可在任意两个汉字之间断行；避头尾标点（`，。！？；：、）》】` 不出现在行首，`（《【` 不出现在行尾）；
  4. `TEXT_ELLIPSIS` 在最后一行放 `...`；
  5. `TEXT_ALIGN_*` 在布局框内对齐；
  6. 返回实际行数/高度。
- 内核字形栅格化：
  - 1bpp：逐位 `canvas_pixel`；
  - 4bpp（将来）：alpha blend；
  - 裁剪到当前 clip 栈 + 画布边界。
- 性能：
  - 12×12 汉字 100 个/帧 ≈ 14.4k 像素；1024×768 下可接受；
  - 大量文本（编辑器）可加 glyph cache（每个 face 最近 64 个 codepoint 的 bitmap 指针），或由 app 只重绘脏行。
- 测量：`SYS_FONT op 2` 返回宽/高/行数；SDK 缓存 ASCII 宽度，避免每帧 syscall。

### 8.4 多行文本区 `UiTextArea`

```c
typedef struct UiTextArea {
    char *buf;
    int cap, len;
    int cursor, anchor;    /* 字节偏移 */
    int scroll_y, scroll_x;
    int wrap;              /* 1 = 按宽度换行 */
    UiFont font;
    uint32_t blink_ms;
    int undo_depth;
    struct UiUndo *undo;   /* 可选 */
} UiTextArea;
```

功能：

- UTF-8 感知插入/删除；光标按 codepoint 移动，不拆多字节。
- 选择：Shift+方向/鼠标拖选；高亮按字形矩形。
- 快捷键：Ctrl+A/C/V/X/Z/Y、Home/End、Ctrl+Home/End、PageUp/Down、Tab（插入 4 空格或焦点切换，按配置）。
- 垂直/水平滚动；行号可选（Notepad）。
- 绘制：
  1. 用 `ui_text_layout()` 把 buffer 切成行；
  2. 只画可见行；
  3. 画选区、光标、滚动条；
  4. 光标闪烁用 `minios_ticks_ms()`。
- 内存：buffer 由 app 提供；`UiTextArea` 本身很小。大文件仍受 app 堆限制。

### 8.5 字体资产与许可

这是**硬约束**，必须在实现前解决：

- 不能把 GNU Unifont（GPL+font exception）、文泉驿（GPL）、Noto CJK（OFL，有归属/保留名称要求）直接塞进仓库，除非法律上确认符合“100% MIT / permissive”。
- 推荐路径：
  1. 用 `tools/mkfont.py` 从**公共领域/自有**的 12×12/16×16 点阵源生成 `FONT.MFT`；
  2. 或只内置 ASCII + 少量手写 UI 汉字（菜单/对话框常用字），完整 CJK 字体作为用户可选的 `FONT.CJK` 放在 FAT32 盘，不随镜像分发；
  3. 在 `NOTICE`/`docs` 记录字体来源与许可。
- 设计上内核只认 `MFT2` 格式，不关心字体来源；没有字体包时回退 8×8 ASCII，中文显示 `?`，不崩溃。

---

## 9. 复合控件

### 9.1 FileDialog v2

现有 `ui_file_dlg` 的问题：

- `ui_file_dlg_reload()` 同步循环 128 项，FAT32 目录大时会卡住整个 UI；
- 只能画在当前 Canvas 内，不是独立窗口；
- 固定 396×276，320×200 放不下；
- 无目录树、无过滤器、无 overwrite 确认。

v2 设计：

```c
typedef struct UiFileDialog {
    int mode;                  /* OPEN / SAVE */
    int compact;               /* 320×200 自动 */
    char cwd[256];
    char name[128];
    char filter[32];           /* "*.TXT" / "*.*" */
    struct UiFileEntry {
        char name[128];
        uint32_t kind;
        uint32_t size;
    } entries[64];
    int count, sel, scroll;
    int loading;               /* 增量扫描中 */
    uint32_t scan_index;
    int done, result;
    char out_path[256];
    minios_win_t win;          /* 独立 modal 窗口 */
} UiFileDialog;
```

- **独立窗口**：`WIN_F_DIALOG | WIN_F_MODAL | WIN_F_TOOL`，parent=owner；不再用 `ui.modal_active` 在同一 Canvas 内画。
- **增量扫描**：
  - `ui_file_dlg_poll(dlg, budget)` 每次最多读 `budget=8` 个目录项；
  - 扫描期间显示 “Loading…” 和进度；
  - 不阻塞事件循环；用户仍可取消。
- **布局**：
  - 桌面 1024×768：左侧目录树 180px，右侧文件列表，底部文件名 + 按钮；
  - 320×200：`compact=1`，隐藏目录树，只保留路径 + 列表 + 文件名；按钮缩小。
- **目录树**：复用 `UiTreeView`，懒加载子目录；点击节点 `cwd` 变化，重新增量扫描。
- **过滤器**：`*.TXT`、`*.MEX`、`*.*`；保存时自动补扩展名（可选）。
- **Overwrite**：保存模式下，若目标存在，弹 `ui_dialog_confirm`（同一 modal 窗口的子 dialog 或独立小 modal）。
- **结果**：`done=1` 后 owner 读取 `out_path`；`result=1` 确认，`-1` 取消。
- **键盘**：Enter 确认、Esc 取消、Tab 焦点链、方向键列表、Backspace 上级目录、输入过滤。

### 9.2 TreeView

```c
typedef struct UiTreeNode {
    const char *label;         /* UTF-8 */
    uint32_t id;
    uint16_t depth;
    uint8_t  flags;            /* EXPANDED / HAS_CHILDREN / DISABLED */
    struct UiTreeNode *parent, *first, *next;
    void *user;
} UiTreeNode;

typedef struct UiTreeView {
    UiTreeNode *root;
    UiTreeNode **visible;      /* 扁平化可见节点数组 */
    int visible_count, visible_cap;
    int sel, scroll;
    int row_h;
    int indent;
    int lazy;                  /* 展开时才加载 children */
    void (*on_expand)(UiTreeView *, UiTreeNode *);
} UiTreeView;
```

- 展开/折叠时重建 `visible[]`；或增量插入/删除。
- 绘制：缩进、三角、图标、选中/悬停、滚动条。
- 键盘：Up/Down 选择，Left 折叠/父节点，Right 展开/子节点，Enter 激活。
- 文件对话框左侧目录树、设置分类、属性面板分组都可复用。
- 节点内存由 app 提供；`visible[]` 由 app 堆分配（最多 256 项）。

### 9.3 右键上下文菜单 v2

现有 `ui_menu_popup` 是静态 `const char *items[]`，够用但不够通用。v2：

```c
typedef struct UiMenuItem {
    const char *label;
    uint32_t id;
    uint16_t flags;      /* DISABLED / CHECKED / SEPARATOR / SUBMENU */
    uint16_t submenu;    /* 子菜单索引，0 = 无 */
    const char *shortcut;
} UiMenuItem;

typedef struct UiMenu {
    UiMenuItem *items;
    int count;
    int x, y, w;
    int sel;
    int scroll;
} UiMenu;

int ui_context_menu(UiCtx *u, UiMenu *m);  /* 返回选中 id 或 -1 */
```

- 画在窗口内 overlay，不创建 OS 窗口；`open_popup_id` 复用。
- 支持禁用、勾选、分隔线、快捷键、子菜单（v1 可先不做子菜单）、超长滚动。
- 点击外部/Esc 关闭；键盘 Up/Down/Enter。
- 屏幕边缘自动翻转/夹紧。
- 桌面右键菜单、文件列表右键菜单统一用它。

### 9.4 Toast

```c
typedef struct UiToast {
    char text[96];
    uint8_t kind;        /* INFO / OK / WARN / ERROR */
    uint32_t expire_ms;
    uint32_t id;
} UiToast;
```

- `ui_toast_push(app, win, text, kind, ttl_ms)`；
- 每窗口/每 app 一个队列，最多 3 条；右上角堆叠；带阴影/圆角；
- 不接收输入；`ticks` 到期自动消失；
- 同 id 可替换文本（例如“保存中…”→“已保存”）；
- 窗口最小化时暂停计时或隐藏，恢复后继续。

### 9.5 Progress / Indeterminate

- `ui_progress_bar()` 已有；新增：
  - `ui_progress_indeterminate(x,y,w,h,tick)`：滚动条纹/滑块；
  - `ui_progress_label()`：百分比文字；
  - 可选取消按钮。
- 用于文件复制、SaveFS、网络下载、字体加载。

### 9.6 Dialog 框架

```c
typedef struct UiDialog {
    const char *title;
    UiRect frame;
    int modal;
    int result;          /* 0 = open, 1 = OK, -1 = Cancel */
    int default_id, cancel_id;
    minios_win_t win;
} UiDialog;

int ui_dialog_begin(UiDialog *d, UiApp *app, const char *title, int w, int h);
void ui_dialog_end(UiDialog *d);
```

- 统一阴影、标题栏、按钮栏、焦点陷阱、Esc/Enter 默认按钮。
- `ui_modal_confirm` / `ui_modal_prompt` 保留旧 API，内部可改为 Dialog 或继续 overlay；新代码用 Dialog。
- 文件对话框、属性、设置都用 Dialog/工具窗，而不是主窗口内的分割条。

---

## 10. 多窗口应用框架

### 10.1 `UiWindow`

```c
typedef struct UiWindow {
    minios_win_t win;
    UiCtx ui;
    UiRect frame;
    uint32_t flags;
    int dirty;
    int need_layout;
    struct UiWindow *owner;
    struct UiWindow *next;
} UiWindow;
```

- 每个窗口一个 `UiCtx`（鼠标、键盘、焦点、modal、popup 状态独立）。
- `ui_ctx_init_win(&w->ui, w->win)`：用 handle 初始化尺寸/事件。
- `UiWindow` 由 app 静态数组或堆分配；不放进 SDK 全局。

### 10.2 `UiApp`

```c
#define UI_APP_MAX_WIN 8

typedef struct UiApp {
    UiWindow wins[UI_APP_MAX_WIN];
    int nwin;
    UiWindow *focus;
    UiWindow *modal;
    uint32_t last_tick;
    UiToast toasts[3];
    int toast_count;
} UiApp;
```

API：

```c
int  ui_app_init(UiApp *app);
UiWindow *ui_app_create(UiApp *app, const char *title,
                        int w, int h, uint32_t flags, UiWindow *owner);
void ui_app_destroy(UiWindow *w);
void ui_app_invalidate(UiWindow *w);
int  ui_app_pump(UiApp *app, uint32_t timeout_ms);
int  ui_app_run(UiApp *app);
```

`ui_app_pump()`：

1. `minios_win_wait(ANY, &ev, timeout_ms)`；
2. 分发事件到 `ev.win` 对应的 `UiWindow`：
   - CLOSE → `ui_app_destroy` 或交给 app 的 `on_close`；
   - FOCUS/CAPTURE_LOST → 更新 `app->focus` / capture；
   - 其他 → `ui_ctx_event(&w->ui, &ev)`，标 dirty；
3. 处理 app 定时器/动画；
4. 对每个 `dirty` 窗口：
   ```c
   minios_win_batch(w->win, 1);
   ui_ctx_begin_frame(&w->ui);
   draw_window(w);          /* app 的布局 + 控件 */
   ui_ctx_end_frame(&w->ui);/* 内部 present */
   minios_win_batch(w->win, 0);
   ```
   - 若 `draw_window` 很慢，可只重绘脏区域；v1 先整窗。
5. 若没有事件且没有 dirty，返回 0（调用者决定继续跑/退出）。

### 10.3 多窗口场景

以 Notepad 为例：

```
Notepad 主窗口 (top-level, 900×600)
  ├── Find/Replace (dialog, modal, 360×180)
  ├── Properties (tool, 260×300, parent=main)
  └── Floating palette (tool, 120×220, parent=main)
```

- 主窗口关闭 → 递归关闭 tool/dialog；dialog 有未保存内容时 `CLOSE_CONFIRM`。
- Find 打开时，主窗口不接收键盘/鼠标；Find 关闭后焦点回主窗口。
- Properties 可以一直开着，随主窗口选择更新；它不阻塞主窗口。
- 工具窗可拖动到主窗口外，独立 z-order（始终在 owner 之上）。
- 所有窗口共享 Notepad 的文档模型；单线程事件循环，不需要锁。
- 若将来 worker 线程解析大文件：worker 只 `SYS_WIN_POST` 事件，UI 线程更新模型。

### 10.4 迁移策略

- 新 app 用 `ui_app`；旧 app 继续用单 Canvas。
- 逐步迁移：
  1. UIKIT 示例改为多窗口 demo（主窗 + 工具窗 + dialog）；
  2. Notepad 加 Find/Properties 两窗口；
  3. Files 的 Properties 改为 tool window；
  4. Paint 的调色板改为 floating tool window。
- 不强制一次性改所有 app；`UiCtx` 仍可单窗口使用。

---

## 11. 内存与体积预算

### 11.1 内核

当前：`kernel.bin` 175,112 B（上限 262,144 B，余 ~87 KB）；`__bss_end` 需继续低于 `0x400000`。

新增代码估算：

| 模块 | 估计 |
| --- | ---: |
| 窗口对象/句柄/生命周期 | 6–8 KB |
| 事件队列/焦点/捕获/父子/z-order | 4–6 KB |
| `gui_lock`/`kmutex` v2/`kwaitq` | 2–3 KB |
| `SYS_SYNC` | 3–4 KB |
| 字体包解析/UTF-8/文本绘制 | 5–7 KB |
| 新 syscall 包装/结构校验 | 2–3 KB |
| 合计 | ~22–31 KB |

余量足够，但必须每阶段用 `python c/build_c.py` 检查 `kernel.bin` 与 `__bss_end`；大表全部动态分配，不进 `.bss`。

### 11.2 动态内存

| 对象 | 大小 | 上限 |
| --- | ---: | ---: |
| `struct win` + 32 事件 | ~2 KB | 32 → ~64 KB |
| `win_group` | ~64 B | 每进程 |
| 画布 front | `w*h*bpp` | 全局预算 8 MB |
| 画布 back | 同 front | 延迟分配，预算内 |
| `sync_obj` | ~64 B | 64 → 4 KB |
| 字体包 | ~110 KB | MiniFS 文件 |
| FileDialog entries | 64×136 B ≈ 8.7 KB | app 堆 |
| TreeView visible | 256×4 B = 1 KB | app 堆 |
| UiApp/UiWindow | ~1 KB/窗口 | app 堆/静态 |

### 11.3 镜像

- 字体包放 MiniFS：当前 MiniFS 1,344 扇区，空闲 632 扇区（323,584 B），`FS_RESERVE_SECTORS=128`（64 KB）。
- 110 KB 字体 + 其他新 app/资源后，仍需 ≥ 64 KB 余量；构建脚本已有检查（`c/build_c.py:499`）。
- 不把字体放进 `kernel.bin` 或 `PACK`。

### 11.4 320×200 兼容

- 所有新布局必须用运行时 `scr_w/scr_h`，不能硬编码 1024×768。
- FileDialog/Properties 在 `scr_w < 640` 时进入 `compact=1`：隐藏侧栏、缩小按钮、单列布局。
- 字体在 320×200 用 8×8/8×12，避免 12×12 汉字在 200 行高下占满。
- 测试矩阵必须包含 `force_vga=1`。

---

## 12. 实施阶段与验收

### Phase 0：设计冻结与宿主原型（0.5–1 天）

- 本文档评审、确定 ABI 命名/编号。
- 宿主侧原型：
  - `tools/ui_layout_host_test.c`（或 Python）验证 row/col/grid/flex 分配；
  - `tools/mkfont.py` 生成一个最小 `MFT2`（ASCII + 几个汉字）并通过 CRC/边界测试；
  - 不进入内核。
- 验收：布局用例表全过；字体包可用 `xxd` 检查。

### Phase 1：窗口对象核心（不改 ABI）

- `c/gui.c`：
  - 引入 `struct win`/`win_group`/free list/generation；
  - 把 `canvas_state` 并入/挂到 `win`；
  - 所有内部绘制/事件函数改为显式 `struct win *`，删除 `canvas_active` 宏依赖；
  - `gui_canvas_*` 旧 API 映射到 default window。
- `c/kernel.c`：
  - `struct task` 加 `wgroup`；
  - `task_exit`/`task_kill_pid` 调 `win_release_process`。
- 验收：
  - `python c/build_c.py`、`python tools/smoke_test.py` 全过；
  - 旧 Notepad/Files/Paint/Clock 等窗口行为不变；
  - 50 次 open/close 后 `free_frames` 回到基线；无隐藏窗口累积；
  - `kernel.bin`/image 尺寸不变。

### Phase 2：多窗口 ABI 与输入路由

- 新增 `SYS_WIN_CTL/DRAW/EVENT/TEXT`（46–49）与 runtime 封装。
- 每窗口事件队列、`WAIT_ANY`、focus/capture/modal/tool/popup。
- `MULTIWIN.MEX` 测试 app：
  - 创建 main + tool + dialog；
  - 验证焦点、modal 阻塞、capture lost、close_ack、stale handle、进程 kill 清理；
  - 串口打印 `[multiwin] PASS`。
- 验收：
  - 3 窗口同时显示、拖动/缩放/关闭互不干扰；
  - 旧 app 仍走 default window；
  - `free_frames` 无泄漏；
  - 320×200 下窗口不越界。

### Phase 3：布局 + 字体 + 文本

- 新增 `sdk/include/ui_layout.h`、`ui_font.h`；`ui_kit.h` 逐步接 `_r` 接口。
- 内核 `SYS_FONT` + `SYS_WIN_TEXT` + `MFT2` 解析 + UTF-8/CJK 绘制。
- 新增 `FONT.MFT` 到 MiniFS（构建脚本）。
- UIKIT/Notepad 迁移到布局；Notepad 正文用 `UiTextArea`。
- 验收：
  - 1024×768 与 320×200 下 Row/Column/Grid 布局截图正确；
  - 中文标题/正文/按钮显示正常（使用许可合规字体）；
  - 长文本换行、省略号、滚动、选择、复制粘贴正常；
  - 字体缺失时回退 ASCII，不崩溃。

### Phase 4：复合控件与多窗口应用

- FileDialog v2（独立 modal、增量扫描、目录树、过滤器、overwrite）。
- TreeView、ContextMenu v2、Toast、Indeterminate Progress、Dialog 框架。
- Notepad 加 Find/Properties 工具窗；Files 的 Properties 改 tool；Paint 调色板改 floating tool。
- 验收：
  - 文件打开/保存对话框在 1024×768 与 320×200 均可用；
  - 目录树展开/折叠/键盘导航；
  - Toast 自动消失、不抢焦点；
  - 多窗口 demo 截图。

### Phase 5：锁与同步对象

- `gui_lock`、`kmutex` v2、`kwaitq`、`SYS_SYNC`、可选 `SYS_FLOCK`。
- 事件队列/焦点/销毁路径全部在 `gui_lock` 下；compositor refcount。
- 压力测试：
  - 10 进程并发创建/销毁窗口；
  - kill 持有 capture 的进程；
  - sync 对象 owner death/timeout/cond broadcast；
  - 文件锁两个进程写同一 RAMFS 文件。
- 验收：
  - 无死锁、无 UAF、无 frame 泄漏；
  - `free_frames` 回到基线；
  - 旧 smoke 全过。

### Phase 6（可选）：共享地址空间线程

- 独立项目，不阻塞 v1。
- 前置：`struct process`、`SYS_THREAD_*`、TLS/FPU、`SYS_WIN_POST`、robust sync。
- 验收：两个线程共享窗口，一个 UI 线程 + 一个 worker；无锁 UI 访问被内核拒绝。

### 测试矩阵

| 类别 | 用例 | 通过标准 |
| --- | --- | --- |
| 宿主单元 | row/col/grid/flex 分配、min/max、gap、rounding | rect 精确匹配 |
| 宿主单元 | UTF-8 解码、CJK 换行、省略号 | 文本测量/断行符合预期 |
| 宿主单元 | MFT2 解析、CRC、越界 | 坏包拒绝，好包可用 |
| 宿主单元 | 句柄 generation、事件环溢出 | 旧句柄 EINVAL，溢出计数正确 |
| Guest 功能 | 3 窗口创建/拖动/缩放/关闭 | 串口 PASS + 截图 |
| Guest 功能 | modal/tool/popup/focus/capture | 焦点/捕获事件顺序正确 |
| Guest 功能 | 文件对话框增量扫描 | UI 不卡死、可取消 |
| Guest 功能 | TreeView/Toast/Progress | 交互/超时正确 |
| Guest 功能 | 320×200 compact | 不越界、不重叠 |
| 并发 | 10 进程窗口创建/销毁 | 无泄漏/UAF |
| 并发 | kill 持有 capture/draw lock 的进程 | 捕获释放、焦点恢复 |
| 并发 | sync owner death/timeout/cond | 返回码正确 |
| 并发 | 两进程文件锁 | 串行化写、超时正确 |
| 回归 | `tools/smoke_test.py` | 全绿 |
| 预算 | image 1,474,560 B、kernel ≤262,144 B、BSS <0x400000 | 精确 |
| 预算 | MiniFS 剩余 ≥64 KB | 构建检查通过 |

---

## 13. 风险与开放问题

1. **字体许可**：这是最大阻塞项。没有合规 CJK 点阵字体，就只能先做字体管线 + ASCII，中文回退 `?`。不要直接嵌入 GPL/OFL 字体而不确认许可。
2. **线程范围**：本设计 v1 不做线程；如果产品要求“多窗口各自独立线程”，需要先做 `struct process`/TLS/FPU/`SYS_THREAD_*`，成本远大于多窗口本身。
3. **模态范围**：v1 是应用内模态；如果要做系统模态（文件对话框阻塞整个桌面），需要全局 modal 队列和更复杂的焦点规则。
4. **任务栏分组**：v1 每个 top-level 一个按钮；多窗口应用会占多个任务栏格。是否按 PID 分组需要 UI 决策。
5. **文件锁语义**：advisory 锁无法阻止不配合的 app；是否做 mandatory 需要改所有 read/write 路径，成本高。
6. **compositor 性能**：多窗口 + 32bpp + 全屏画布可能接近帧池上限；需要 surface 预算、back 回收、脏矩形优化。
7. **MiniCC/C++ 兼容**：新增 header 必须继续通过 `test_frontend.c` 的 C++ 探针；`c/minicc/rt/include/ui_*.h` 与 `sdk/include/ui_*.h` 必须保持逐字节同步（AGENTS 要求）。
8. **ABI 编号**：46–53 是建议值；实现前确认没有与未来 syscall 冲突。`k_syscalls[]` 扩容时旧 app 不受影响。
9. **旧 app 第二次 `canvas_open`**：保持返回 0 不创建新窗口；如果未来要允许旧 app 多窗口，需要新的 opt-in flag。
10. **事件队列内存**：32 项 × 32 窗口 ≈ 64 KB；如果紧张，可把队列改成动态分配或 16 项。
11. **中文输入**：显示中文 ≠ 输入中文；IME 需要独立设计（候选窗、组合串、键盘映射），不在本设计内。
12. **文件对话框的阻塞 I/O**：增量扫描只能缓解；如果单次 `readdir` 在 FAT32 上很慢，仍可能卡顿；后续可加内核异步 I/O 或 worker 线程。

---

## 14. 附录

### A. 当前代码触点

| 文件 | 位置 | 作用 |
| --- | --- | --- |
| `c/gui.c` | `149` | `struct canvas_state` |
| `c/gui.c` | `230-242` | `canvas_active` 宏 |
| `c/gui.c` | `1041-1053` | slot for window/owner |
| `c/gui.c` | `1119` | mouse lock slot |
| `c/gui.c` | `1159` | current slot |
| `c/gui.c` | `1263` | `gui_irq_save/restore` |
| `c/gui.c` | `1308` | `win_add()` |
| `c/gui.c` | `4137` | `canvas_push_event()` |
| `c/gui.c` | `4370` | `gui_canvas_open()` |
| `c/gui.c` | `4566` | `gui_canvas_release_owner()` |
| `c/gui.c` | `4595` | `gui_canvas_close()` |
| `c/gui.c` | `4729` | ASCII 8×8 text op |
| `c/gui.c` | `6388` | `gui_key_ex2()` |
| `c/gui.h` | `55-89` | event types/flags/structs |
| `c/kernel.c` | `2351` | `struct task` |
| `c/kernel.c` | `4542` | `task_exit()` |
| `c/kernel.c` | `5046` | `task_kill_pid()` |
| `c/kernel.c` | `5519` | `kernel_wake_canvas_owner()` |
| `c/kernel.c` | `5535` | `task_canvas_wait_block()` |
| `c/kernel.c` | `8871` | `sys_canvas()` |
| `c/kernel.c` | `9819` | `k_syscalls[]` |
| `c/interrupts.asm` | `97` | `syscall_stub` / `pusha` frame |
| `sdk/include/ui_kit.h` | `149` | `UiCtx` |
| `sdk/include/ui_kit.h` | `1462` | `ui_file_dlg` |
| `sdk/include/ui_card.h` | `46` | `UI_CHAR_W/H` |
| `sdk/include/ui_card.h` | `121` | `ui_text_clip()` |
| `c/minicc/rt/include/minios.h` | `178` | `minios_canvas_event` |
| `c/minicc/rt/rt_minios.c` | `67` | canvas runtime wrappers |

### B. 新 ABI 结构汇总

```c
/* 句柄 */
typedef uint32_t minios_win_t;
#define MINIOS_WIN_NONE 0u
#define MINIOS_WIN_ANY  0xFFFFFFFFu

/* 创建/配置/信息 */
struct minios_win_create { uint32_t size; const char *title; int32_t x,y,w,h;
                           int32_t min_w,min_h; uint32_t flags,parent,reserved; };
struct minios_win_cfg    { uint32_t size; int32_t w,h,min_w,min_h; uint32_t flags,reserved; };
struct minios_win_info   { uint32_t size,handle,flags,state; int32_t x,y,w,h,cw,ch;
                           uint32_t owner_pid,parent,screen_w,screen_h; };

/* 事件 */
struct minios_win_event  { uint32_t size,type,win,seq; int32_t x,y;
                           uint32_t buttons,key,mods,width,height,reserved; };

/* 绘制 */
struct minios_win_draw   { uint32_t size,op; int32_t x,y,w,h; uint32_t color;
                           const char *text; uint32_t len,aux0,aux1; };

/* 文本 */
struct minios_text_req   { uint32_t size; int32_t x,y,w,h; const char *text;
                           uint32_t len,font,color,flags; };
struct minios_text_measure { uint32_t size; const char *text; uint32_t len,font;
                             int32_t max_w,out_w,out_h; uint32_t out_lines; };
struct minios_font_info  { uint32_t size,face_id,pixel_h,ascent,descent,line_gap,
                           space_w,flags; char name[16]; };
```

### C. 示例：多窗口事件循环

```c
UiApp app;
ui_app_init(&app);

UiWindow *main = ui_app_create(&app, "Editor", 900, 600,
                               MINIOS_WIN_RESIZABLE, NULL);
UiWindow *props = ui_app_create(&app, "Properties", 260, 300,
                                MINIOS_WIN_TOOL | MINIOS_WIN_RESIZABLE, main);
UiWindow *find = ui_app_create(&app, "Find", 360, 180,
                               MINIOS_WIN_DIALOG | MINIOS_WIN_MODAL, main);

for (;;) {
    ui_app_pump(&app, 16);
    if (main->ui.closed)
        break;
}
```

### D. 示例：窗口锁使用

```c
/* 旧 API：默认窗口 */
minios_canvas_open("Legacy");
minios_canvas_batch(1);
minios_canvas_clear(0);
minios_canvas_text(8, 8, "hello", 0xFFFFFF);
minios_canvas_present();
minios_canvas_batch(0);

/* 新 API：多窗口 */
minios_win_t a = minios_win_create("A", 320, 200, MINIOS_WIN_RESIZABLE);
minios_win_t b = minios_win_create("B", 240, 160, MINIOS_WIN_TOOL);
minios_win_set_parent(b, a, MINIOS_WIN_TOOL);

minios_win_batch(a, 1);
struct minios_win_draw cmd = { sizeof(cmd), 0, 0, 0, 0, 0, 0xFFFFFF };
minios_win_draw(a, &cmd);
minios_win_present(a);
minios_win_batch(a, 0);

struct minios_win_event ev;
while (minios_win_wait(MINIOS_WIN_ANY, &ev, 0) > 0) {
    if (ev.type == MINIOS_EV_CLOSE)
        minios_win_destroy(ev.win);
}
```

### E. 建议新增/修改文件

| 路径 | 动作 | 内容 |
| --- | --- | --- |
| `c/gui.c` / `c/gui.h` | 改 | 窗口对象、句柄、事件队列、焦点/捕获/modal、文本/字体 |
| `c/kernel.c` | 改 | `wgroup`、新 syscall、`SYS_SYNC`、清理路径、`gui_lock` 调用点 |
| `c/kmutex.h` | 改 | `kmutex` v2 + `kwaitq` |
| `sdk/include/minios.h` | 改 | `minios_win_*`、`minios_sync_*`、新结构/flags |
| `c/minicc/rt/include/minios.h` | 同步 | 与 `sdk/include/minios.h` 的公共部分保持一致 |
| `c/minicc/rt/rt_minios.c` | 改 | 新 syscall 包装 |
| `sdk/include/ui_layout.h` | 新增 | Row/Column/Grid/Flex/scroll/clip |
| `sdk/include/ui_font.h` | 新增 | `UiFont`、UTF-8、文本测量/换行 |
| `sdk/include/ui_app.h` | 新增 | `UiApp`/`UiWindow` 多窗口循环 |
| `sdk/include/ui_kit.h` | 改 | `_r` 控件、TextArea、TreeView、Toast、Dialog、FileDialog v2 |
| `c/minicc/rt/include/ui_layout.h` 等 | 同步 | 与 `sdk/include/` 逐字节一致（AGENTS 要求） |
| `tools/mkfont.py` | 新增 | 生成/校验 `MFT2` |
| `c/build_c.py` | 改 | 把 `FONT.MFT` 放进 MiniFS，检查预算 |
| `sdk/apps/multiwin/main.c` | 新增 | 多窗口/模态/工具窗测试 app |
| `c/tests/gui_multiwindow_test.c` | 新增 | 宿主/guest 多窗口回归 |
| `tools/smoke_test.py` | 改 | 加入多窗口、字体、锁测试 |

### F. 设计决策记录（ADR 摘要）

| 决策 | 选择 | 理由 |
| --- | --- | --- |
| 多窗口是否要求线程 | 不要求 | 单线程事件循环足够；线程成本高 |
| 窗口句柄 | 16-bit slot + 16-bit gen | 防 stale handle，实现简单 |
| 旧 ABI | 保留并映射 default window | 不破坏 20+ 现有 app |
| 模态范围 | 应用内 | 文件对话框不阻塞整个桌面 |
| 布局算法 | 显式 `UiSize[]` + flex 权重 | 即时模式可确定性计算，无需两遍 |
| 字体 | `MFT2` 外部包 + 内核栅格化 | 不涨 kernel.bin，可替换/可选 |
| 字体资产 | 只用合规来源 | 硬约束，不能用 GPL 字体 |
| 用户同步 | 内核句柄 + 阻塞等待 | 比 futex 简单，owner death 可清理 |
| 文件锁 | advisory、可选 | 不破坏所有 I/O 路径 |
| 线程 | Phase 6 可选 | 不阻塞多窗口交付 |
