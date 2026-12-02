# `FILES.MEX`（`sdk/apps/files/main.c`）改进架构与 OpenCode Go 任务书

> **适用执行体**：OpenCode Go `surgical`（`opencode-go/deepseek-v4.1-flash`，单会话 14 steps 预算 + 2-strike 熔断）。
> **使用方式**：按下方 **F1 → F2 → F3 → F4** 顺序，**每次只开一个短会话执行一个微任务**，每步独立编译验证通过后再进入下一步。

---

## 0. 硬性约束与红线（所有微任务必须遵守）

1. **作用域锁定**：仅修改 `sdk/apps/files/main.c`（不得改动 `c/kernel.c`、`c/gui.c`、`sdk/include/ui_kit.h`、`c/fat32.c` 等其他文件）。
2. **绝对禁止触碰桌面模式**：`sdk/apps/files/main.c` 第 `624–1555` 行（`DESK_*` 与 `run_desktop()`）为 Ring-3 桌面壳（受 `c/tests/desktop_gui_test.py` 严格回归保护），**一行都不要改**。
3. **MiniCC 兼容规则**（`FILES.MEX` 使用自研 `minicc_host.exe` 编译）：
   - 禁止 VLA（变长数组）、禁止 C99 复合字面量 `(struct foo){...}`、禁止函数内带初值的 `static const` 数组（所有 `static const` 表放文件作用域）、禁止 64-bit 除法/取模。
   - 避免大栈数组（>1 KiB 缓冲区用 `malloc`/`free` 或文件级 `static`）。
   - 编译产物体积红线：`c/build/files.mex` 压缩后保持 `<= 42,000` B（当前 `31,954` B）。
4. **单步快速编译验证命令**（每次微任务结束必跑，耗时 < 2 秒）：
   ```bash
   python sdk/minios-sdk.py build sdk/apps/files/main.c -o c/build/files.mex --slim -O1 --name "MiniOS Files" --cc c/minicc/build/minicc_host.exe --gui
   ```
5. **关键已有 API（已在 `minios.h` / `stdio.h` 中可用，勿重复声明）**：
   - `int rename(const char *oldpath, const char *newpath);`（`<stdio.h>`，同盘 `D:` 内原子移动文件或目录）
   - `int remove(const char *path);`（`<stdio.h>`，删除普通文件）
   - `int minios_stat(const char *name, struct minios_stat *st);`（存在返回 `0`，不存在返回 `<0`）
   - `int minios_mkdir(const char *path);` / `int minios_rmdir(const char *path);`
   - `void minios_canvas_blit32(int x, int y, int w, int h, const uint32_t *pixels);`（像素格式为 `XRGB8888`：`((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b`）
   - `struct file_item` 中 `kind` 值：`1u`=MiniFS RO、`2u`=RAMFS RW、`3u`=FAT32 File、`4u`=FAT32 Dir。

---

## 1. 整体架构概览（4 个解耦子模块）

所有新增状态均集中在文件顶部（第 `35–97` 行附近），函数紧跟现有文件操作区（第 `550–623` 行）与过滤/预览区（第 `240–313` 行），UI 绘制仅在 `main()`（第 `1556–2085` 行）内做局部接入：

```text
sdk/apps/files/main.c
├── [Globals 35..97]
│   ├── 剪贴板状态 (F1): g_clip_mode, g_clip_path[256], g_clip_name[128], g_clip_kind
│   ├── 排序/搜索状态 (F2): g_sort_col, g_sort_asc, g_search_buf[64], MODAL_SEARCH
│   └── 预览扩展状态 (F3): g_prev_mode (TEXT/HEX/PPM/DIR/NONE), PPM 缩略图缓冲 (160x120)
├── [Preview 240..290]  -> load_preview() 增加 PPM P6 下采样 & 二进制前 128B Hex 摘要 (F3)
├── [Filter  291..303]  -> rebuild_filter() 增加子串搜索 + 目录置顶插入排序 (F2)
├── [FileOps 548..623]  -> 抽出 copy_file_stream()，新增 clip_copy/cut/paste() (F1)
├── [Desktop 624..1555] -> ⛔ 禁止修改
└── [Main UI 1556..2085]
    ├── 快捷键 / 菜单 / 右键菜单接入 Copy/Cut/Paste/Search/Sort (F1, F2)
    ├── 表头点击排序 + 升降序箭头 (F2)
    ├── 右侧预览区渲染 PPM blit32 缩略图 / Hex 摘要 (F3)
    └── 状态栏剪贴板/搜索提示 + LFN 弹窗文案修正 + 无软盘 Sync 提示优化 (F2, F4)
```

---

## 2. 微任务拆解（逐个交给 OpenCode Go 执行）

### 微任务 F1：图形化 Copy / Cut / Paste（支持 `C: <-> D:` 跨盘与防覆盖）

- **精准阅读范围**：`sdk/apps/files/main.c` 第 `35–98`、`155–190`、`548–623`、`1620–1682`、`1750–1785`、`1925–1984` 行。
- **数据结构**（放在第 `65` 行后）：
  ```c
  #define CLIP_NONE 0
  #define CLIP_COPY 1
  #define CLIP_CUT  2
  static int      g_clip_mode = CLIP_NONE;
  static char     g_clip_path[256] = "";
  static char     g_clip_name[128] = "";
  static uint32_t g_clip_kind = 0;
  ```
- **核心函数设计**（放在第 `559` 行后，重构 `copy_selected_to_desktop` 复用）：
  1. `static int copy_file_stream(const char *src, const char *dst)`：
     - 使用 `malloc(4096)` 堆缓冲按 4 KiB 分块流式 `fopen(src,"rb")` → `fopen(dst,"wb")` 复制，检查每次 `fwrite` 返回值与 `fclose(out) == 0`，释放缓冲后返回 `1` 成功 / `0` 失败。
     - 让原有的 `copy_selected_to_desktop()` 改调 `copy_file_stream(src, dst)`，减少重复代码。
  2. `static void make_copy_dest_name(char *out, int cap, const char *base_name, int dst_drive)`：
     - 当目标路径与源路径相同（或目标已存在）时，自动生成不冲突的新文件名：
       - 若 `dst_drive == 1`（`D:` LFN）：按 `COPY_<base>` / `COPY2_<base>` … `COPY9_<base>` 尝试（每次用 `make_full_path` + `minios_stat` 探测是否不存在，截断至 `cap - 1`）。
       - 若 `dst_drive == 0`（`C:` RAMFS，`<= 15` 字符大写）：用 `normalize_name_ex(..., 0)` 规范化，若重名则按 `CP1_<stem>.<ext>` … `CP9_<stem>.<ext>` 截断保证总长 `<= 15`。
  3. `static void trigger_copy(int is_cut)`：
     - 校验 `it = selected_item()` 存在；
     - 若 `is_cut` 且 `!is_rw_kind(it->kind)`：状态栏提示 `"Read-only file cannot be cut"` 并返回（允许 Copy MiniFS 只读文件！）；
     - 若 `!is_cut && it->kind == 4u`：暂不支持递归复制整个目录，提示 `"Folder copy not supported (use Cut/Move)"` 并返回；
     - 记录 `g_clip_mode = is_cut ? CLIP_CUT : CLIP_COPY`，`make_full_path(g_clip_path, 256, it->name)`，`g_clip_name = it->name`，`g_clip_kind = it->kind`；
     - 更新 `g_status`（如 `"Copied: <name> (press V to paste)"` / `"Cut: <name> (press V to paste)"`）。
  4. `static void paste_clipboard(void)`：
     - 若 `g_clip_mode == CLIP_NONE`：提示 `"Clipboard is empty"` 并返回；
     - 判断源驱动器 `src_drv = (g_clip_path[0] == 'D' && g_clip_path[1] == ':') ? 1 : 0`，目标驱动器 `dst_drv = g_drive`；
     - 若 `g_clip_kind == 4u`（目录 Cut）：仅允许 `src_drv == 1 && dst_drv == 1`（同盘 `D:`），构造 `dst_full`，禁止移动到自身或其子目录（检查 `strncmp(g_cwd, g_clip_path, strlen(g_clip_path)) == 0`），直接调用 `rename(g_clip_path, dst_full)`；成功则清空剪贴板并 `reload_files(dst_name)`。
     - 普通文件：
       - 构造目标名 `dst_name`：若 `dst_drv == 0` 先 `normalize_name_ex(dst_name, 16, g_clip_name, 0)`，否则复制 `g_clip_name`；
       - 构造 `dst_full = make_full_path(...)`；
       - 若 `g_clip_mode == CLIP_CUT && src_drv == dst_drv`：若 `strcmp(g_clip_path, dst_full) == 0` 则提示 `"Same location"` 并清空剪贴板；否则若目标已存在则报错 `"Target already exists"`（不静默覆盖），否则直接 `rename(g_clip_path, dst_full)` 原子移动！
       - 否则（Copy 或跨盘 Cut）：若 `strcmp(g_clip_path, dst_full) == 0` 或 `minios_stat(dst_full, &st) == 0`：
         - Copy 模式自动调用 `make_copy_dest_name(...)` 生成不冲突副本名；
         - Cut 跨盘模式若目标已存在则报错 `"Target already exists"`；
       - 调用 `copy_file_stream(g_clip_path, dst_full)`；若成功且为 `CLIP_CUT`，再调用 `remove(g_clip_path)` 并清空 `g_clip_mode = CLIP_NONE`；
       - `reload_files(dst_name)` 并更新 `g_status`（`"Pasted: ..."` / `"Moved: ..."`）。
- **UI 入口接入**（注意：严格保持菜单数组长度与 `ui_menu_popup` 传入的 `count`、以及 `mi`/`ci` 索引一致！）：
  - `k_menu_file`（扩为 17 项）：在 `"Copy to Desktop"` 后加入 `"Copy\tC"`、`"Cut\tM"`、`"Paste\tV"`（更新第 1927 行 `count` 及下面 `mi` 分支编号！）。
  - `k_ctx_file`（扩为 11 项）：加入 `"Copy\tC"`、`"Cut\tM"`、`"Paste\tV"`（更新第 1974 行 `count` 及 `ci` 分支编号！）。
  - 键盘快捷键（第 `1750–1783` 行）：`'c'`/`'C'` → `trigger_copy(0)`；`'m'`/`'M'` → `trigger_copy(1)`；`'v'`/`'V'` → `paste_clipboard()`。
  - 工具栏（仅空间足够 `bx + ... < w` 时显示，避免挤爆 360px 最小窗口宽度）：可保持简洁，或在 `Reload` 前加小按钮 `"Paste"`（仅 `g_clip_mode != CLIP_NONE` 时显示，零常态空间占用！）。
- **验收**：单步 MiniCC 编译通过，`files.mex <= 42,000 B`。

---

### 微任务 F2：表头点击排序 + `/` 子串搜索过滤 + LFN 弹窗文案修正

- **精准阅读范围**：`sdk/apps/files/main.c` 第 `35–97`、`110–130`、`290–315`、`1750–1815`、`1945–2040` 行。
- **数据结构**：
  ```c
  #define MODAL_SEARCH 6
  static int  g_sort_col = 0;   /* 0=Name, 1=Size, 2=Kind */
  static int  g_sort_asc = 1;   /* 1=Asc, 0=Desc */
  static char g_search_buf[64] = "";
  ```
- **核心逻辑**：
  1. `static int ci_contains(const char *hay, const char *needle)`：大小写不敏感子串匹配（`needle[0] == '\0'` 返回 `1`），8–12 行纯 C 实现。
  2. `static int cmp_file_idx(int ia, int ib)`：
     - 先比较是否为目录：`int da = (a->kind == 4u), db = (b->kind == 4u);` 若 `da != db`，返回 `da ? -1 : 1`（**目录永远置顶，不受升降序翻转影响**）。
     - 按 `g_sort_col` 比较：
       - `0`（Name）：大小写不敏感字典序比较 `a->name` vs `b->name`。
       - `1`（Size）：比较 `a->size` vs `b->size`（相等时回退按 Name 比较，保证稳定）。
       - `2`（Kind）：比较 `file_type_label(...)`（相等时回退按 Name）。
     - 若 `!g_sort_asc` 取反返回。
  3. 升级 `rebuild_filter()`（第 `291` 行）：
     - 同时满足 `file_matches_cat(&g_all[i], g_cat)` 且 `ci_contains(g_all[i].name, g_search_buf)` 才加入 `g_vis[]`。
     - 收集完 `g_vis[0..g_vis_n-1]` 后，用**简单插入排序**（`for i=1..g_vis_n-1`）按 `cmp_file_idx` 排序（无需 `qsort` 回调，MiniCC 零风险）。
     - 记住当前选中文件名并在重排后尽量维持选中同一文件（找不到再归零）。
  4. 表头点击交互与指示符（第 `1785–1790` 行）：
     - 构造 3 个表头文字：对 `g_sort_col` 所在列拼接 `" ^"`（升序）或 `" v"`（降序），例如 `"Name ^"` / `"Size v"`。
     - 检测 `g_modal == MODAL_NONE && ui.open_popup_id == 0 && ui.mouse_pressed && ui_hit(ui.mx, ui.my, lx + 2, body_y + 2, inner_w, HDR_H)`：
       - 按 `col_w[0]`, `col_w[1]`, `col_w[2]` 区间判断点中哪一列 `clicked_col`；
       - 若 `clicked_col == g_sort_col` 则 `g_sort_asc = !g_sort_asc`，否则 `g_sort_col = clicked_col; g_sort_asc = 1;`；
       - 调用 `rebuild_filter()`、`load_preview(0)`、更新 `g_status`、`ui.dirty = 1`。
  5. 搜索交互：
     - 按 `/` 键打开 `MODAL_SEARCH`（`ui_modal_prompt(&ui, 240, "Filter by Name", "Substring (empty clears):", g_prompt_buf, sizeof(g_prompt_buf), "Apply", "Cancel")`，打开前把 `g_search_buf` 拷进 `g_prompt_buf`）。
     - 确认后拷贝到 `g_search_buf`，`g_sel = 0; g_scroll = 0; rebuild_filter(); load_preview(0);`。
     - 在 `Filter` 下拉菜单（第 `1948` 行，由 5 项扩为 7 项）末尾加 `"---"`、`"Search Name...\t/"`、`"Clear Search"`。
     - 当 `g_search_buf[0]` 非空时，在 `update_win_title()` 里追加 ` [? <search>]` 提示用户当前处于过滤态。
  6. 修正 3 处过时的 8.3/15 字符弹窗提示文案（第 `1989`、`2005`、`2021` 行）：
     - `MODAL_NEW`：`g_drive == 1 ? "Enter filename (FAT32 LFN, spaces OK):" : "Enter filename (<= 15 chars, ASCII):"`
     - `MODAL_RENAME`：`g_drive == 1 ? "Enter new name (FAT32 LFN):" : "Enter new filename (<= 15 chars):"`
     - `MODAL_MKDIR`：`"Enter folder name (FAT32 LFN):"`
- **验收**：单步 MiniCC 编译通过，`files.mex <= 42,000 B`。

---

### 微任务 F3：右侧预览窗格增强（`.PPM` 缩略图实时渲染 + 二进制 Hex 摘要）

- **精准阅读范围**：`sdk/apps/files/main.c` 第 `30–72`、`240–290`、`1826–1890` 行。
- **数据结构**（放在第 `67–71` 行预览区）：
  ```c
  #define PREV_NONE 0
  #define PREV_TEXT 1
  #define PREV_HEX  2
  #define PREV_PPM  3
  #define PPM_MAX_W 160
  #define PPM_MAX_H 120

  static int       g_prev_mode = PREV_NONE;
  static int       g_ppm_w = 0, g_ppm_h = 0;        /* 缩略图尺寸 */
  static int       g_ppm_src_w = 0, g_ppm_src_h = 0;/* 原图尺寸 */
  static uint32_t *g_ppm_pix = NULL;                /* 动态按需分配，退出或切换时释放/复用 */
  ```
- **核心逻辑**（升级 `load_preview(int force)`）：
  1. 新增 `static int load_ppm_thumb(const char *full_path)`：
     - 打开文件 `fopen(full_path, "rb")`，解析标准 P6 PPM 头：`"P6"` + 跳过空白与 `#` 注释行 + 读取 `src_w`, `src_h`, `maxval`（要求 `1 <= src_w <= 2048`, `1 <= src_h <= 2048`, `maxval == 255`，后面跳过单个空白字节即为 RGB 像素起始位置）。
     - 计算等比缩放目标尺寸 `(tw, th)` 适配 `PPM_MAX_W x PPM_MAX_H`（保持宽高比，整数运算，无浮点）。
     - 分配/复用 `g_ppm_pix`（`PPM_MAX_W * PPM_MAX_H * 4` = 76.8 KiB，仅在首次预览 PPM 时 `malloc` 一次，进程结束前 `free`），按目标行 `ty = 0..th-1` 计算源行 `sy = (ty * src_h) / th`，用 `fseek` 跳到 `pix_off + sy * src_w * 3`，读出一整行（行缓冲 `malloc(src_w * 3)`，读完释放），对每个 `tx = 0..tw-1` 取 `sx = (tx * src_w) / tw` 的 `(r, g, b)` 写入 `g_ppm_pix[ty * tw + tx] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b`。
     - 这样即使面对 756 KiB 的 `600x420` Paint 画作，**内存峰值仅 ~79 KiB**，且跳行只读 `th` 行（极快！）。
  2. 新增 `static void load_hex_preview(const char *full_path)`：
     - 读取文件前 `128` 字节，每行格式化 8 字节（最多 16 行，写入 `g_prev_lines[0..15]`）：
       `0000: 4D 45 58 31 00 10 00 00 |MEX1....|`
     - 设置 `g_prev_mode = PREV_HEX`、`g_prev_nlines = rows`。
  3. `load_preview(int force)` 派发顺序：
     - 目录（`it->kind == 4u`）→ `g_prev_mode = PREV_NONE`；
     - 文本文件（`is_text_file(it->name)`）→ 保持现有文本预览，`g_prev_mode = PREV_TEXT`；
     - `.PPM` 文件（`ends_ci(it->name, ".PPM")`）→ 调 `load_ppm_thumb(full)`，成功则 `g_prev_mode = PREV_PPM`，失败降级调 `load_hex_preview(full)`；
     - 其他二进制文件 → 调 `load_hex_preview(full)`。
  4. 右侧 Preview 渲染（第 `1853–1875` 行）：
     - `PREV_TEXT` / `PREV_HEX`：共用逐行 `ui_text_clip` 渲染（`PREV_HEX` 可在顶部/首行清晰显示十六进制摘要）。
     - `PREV_PPM`：计算当前 `prev_h` 与 `pw` 内可用区域，若缩略图比面板宽/高则居中裁剪或仅当 `g_ppm_w <= pw - 8 && g_ppm_h <= prev_h - 22` 时用 `minios_canvas_blit32(px + (pw - g_ppm_w)/2, py + 6, g_ppm_w, g_ppm_h, g_ppm_pix)` 绘制（若窗口拉窄导致 `pw - 8 < g_ppm_w` 或 `prev_h - 22 < g_ppm_h`，则只显示尺寸文字 `"PPM WxH (widen pane)"`，绝不越界覆盖边框！），缩略图下方显示 `"PPM <src_w>x<src_h>"`。
  5. `main()` 退出前（第 `2080` 行）`if (g_ppm_pix) { free(g_ppm_pix); g_ppm_pix = NULL; }`。
- **验收**：单步 MiniCC 编译通过，`files.mex <= 42,000 B`。

---

### 微任务 F4：无软盘/状态栏收口与全链路回归验证

- **精准阅读范围**：`sdk/apps/files/main.c` 第 `1892–1924`、`1665–1675`、`1773–1778`、`1940–1946` 行。
- **收口打磨**：
  1. 状态栏右侧信息增强（第 `1895–1923` 行）：
     - 若 `g_clip_mode != CLIP_NONE`，在状态栏或 `rinfo` 前优雅提示 `[COPY]` / `[CUT]` 状态；
     - 若在 `D:` 模式下 `g_hd_mounted`，显示 `D: <free>/<total> KB` 与当前排序简标（如 `| Name^`）。
  2. 统一 `Sync` 失败文案：在无软盘环境（光盘/USB/UEFI 启动，`minios_sync() != 0`）提示 `"Sync skipped (no floppy / RAM mode)"`，避免误导用户以为出错。
  3. 运行完整镜像构建与关键回归：
     - `python c/build_c.py`（检查 `MiniOS-C.img == 1,474,560 B`、`kernel.bin <= 262,144 B`、`FILES.MEX` 体积与 MiniFS 剩余空间）；
     - `python -u c/tests/desktop_gui_test.py`（**必须 100% PASS**，验证未破坏 `FILES.MEX --desktop`）；
     - `python -u c/tests/tools_mex_test.py`（验证 `.MEX` 套件无回归）。
     - 若需人工目视验证，可按 `docs/CODE_MAP.md` 或 QEMU 跑一次打开 `FILES.MEX` 测试 `C:`/`D:` Copy/Cut/Paste、表头排序、`/` 搜索及 `.PPM` 预览。

---

## 3. 给 OpenCode Go（`surgical` / `ds flash`）的现成派单 Prompt

每次只发一条（做完一条、确认编译通过后再发下一条）：

- **第 1 次会话（F1）**：
  > 请严格按 `docs/files-upgrade-spec.zh-CN.md` 的「0. 硬性约束」和「微任务 F1」修改 `sdk/apps/files/main.c`，实现文件 Copy/Cut/Paste（含 `copy_file_stream` 抽取、跨盘 `C:<->D:` 与同盘 `rename`、防覆盖副本命名及菜单/右键/快捷键接入）。禁止触碰第 624–1555 行桌面代码。完成后只运行 spec 里的单步 MiniCC 编译命令验证并简要回报。

- **第 2 次会话（F2）**：
  > 请严格按 `docs/files-upgrade-spec.zh-CN.md` 的「0. 硬性约束」和「微任务 F2」修改 `sdk/apps/files/main.c`，实现表头点击排序（目录置顶）、`/` 键与 Filter 菜单子串搜索过滤、以及 3 处 LFN 弹窗文案修正。禁止触碰桌面代码。完成后只运行单步 MiniCC 编译命令验证并简要回报。

- **第 3 次会话（F3）**：
  > 请严格按 `docs/files-upgrade-spec.zh-CN.md` 的「0. 硬性约束」和「微任务 F3」修改 `sdk/apps/files/main.c`，实现右侧预览区 `.PPM` P6 图像等比缩略图（`minios_canvas_blit32`，严禁越界绘制）与二进制文件前 128B Hex/ASCII 预览。禁止触碰桌面代码。完成后只运行单步 MiniCC 编译命令验证并简要回报。

- **第 4 次会话（F4）**：
  > 请严格按 `docs/files-upgrade-spec.zh-CN.md` 的「0. 硬性约束」和「微任务 F4」完成 `sdk/apps/files/main.c` 状态栏与 Sync 提示收口，然后运行 `python c/build_c.py`、`python -u c/tests/desktop_gui_test.py` 和 `python -u c/tests/tools_mex_test.py` 做最终验收并回报结果。
