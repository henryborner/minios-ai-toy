# MiniCC 自宿主 C 编译器执行计划（MiniOS 2.0 单软盘版）

> **目标**：在不扩大 `MiniOS-C.img`（严格 `1,474,560` B）、不删除 MicroPython、100% MIT 自研、运行期零外部依赖的前提下，在 MiniOS 2.0 内实现自宿主 C 编译器 **`CC.BIN`（MiniCC）**，支持在机内编写 `.c` 源码、编译生成独立 Ring 3 `UMP1` 可执行文件并运行。

---

## 1. 总体架构与二进制协议

### 1.1 “预编译固定基址 Runtime Blob + 直出 UMP1” 架构

为彻底免除独立的汇编器（`as`）、链接器（`ld`）、`.o`/`.a` 解析与 ELF 重定位复杂度，MiniCC 采用**内置固定地址 Runtime Blob 直拼 `UMP1`** 方案：

```text
用户编译出的独立可执行文件 (FOO.BIN, UMP1 格式, 虚拟基址 0x00400000):
+----------------------------------------------------------------------+
| 0x00400000 .. +23  : UMP1 头 (24B)                                    |
|                      magic="UMP1", entry_offset, image_size,         |
|                      bss_size, heap_size=0x100000, ro_size=0         |
| 0x00400018 .. +27  : u32 user_main_addr  (由 MiniCC 写入 main 虚拟址)  |
| 0x0040001C .. +31  : u32 rt_magic = 0x4D435254 ("MCRT")              |
| 0x00400020 .. RT_END : 预编译 Runtime Blob (crt0 + syscall + malloc   |
|                        + libc + stdio + minios Canvas API, ~8-14 KB) |
|                        所有可变状态放在 .data 中(零额外 runtime BSS)   |
+----------------------------------------------------------------------+
| RT_USER_BASE (16字节对齐) : 用户代码段 .text                           |
|                            用户只读数据 .rodata (字符串字面量等)        |
|                            用户已初始化数据 .data                      |
+----------------------------------------------------------------------+
| (文件末尾起 bss_size 字节, 由内核 task_create_big 自动清零)            |
|                            用户未初始化全局/静态变量 .bss              |
+----------------------------------------------------------------------+
```

**关键机制**：
1. 宿主机运行 `python c/minicc/build_minicc.py` 时，先用 `clang` + `ld.lld` 将 `c/minicc/rt/` 链接到固定虚拟地址 `0x00400000` 生成 `rt_blob.bin` 与 `rt_blob.elf`。
2. 构建脚本从 `rt_blob.elf` 提取所有导出的 C 运行库符号地址，自动生成 `c/minicc/gen/rt_embed.h`：
   - `static const unsigned char rt_blob[] = { ... };`
   - `static const RtExport rt_exports[] = { { "printf", 0x40xxxx }, ... };`
   - `#define RT_USER_BASE (0x00400000u + sizeof(rt_blob))`
3. MiniCC 编译用户 `.c` 源码时，直接从 `RT_USER_BASE` 开始发射 i386 机器码与数据；遇到标准库函数直接发射 `call <rel32>` 指向 `rt_exports` 里的绝对虚拟地址；最后把 `rt_blob` 拷贝到输出文件头部，修补 `image_size`、`bss_size`、`ro_size = 0`、`user_main_addr` 即可得到完整的独立 `UMP1` 可执行文件！
4. **`CC.BIN` 自身也复用同一套 `c/minicc/rt/` 源码**（直接与 `c/minicc/src/*.c` 一起用 `clang` 编译链接成 `CC.BIN`），实现一套 MIT 运行库双端共享。

### 1.2 目录与文件规划

```text
c/minicc/
├── build_minicc.py          # 构建 rt_blob + rt_embed.h + minicc_host.exe + cc.bin
├── rt/                      # 共享 MIT 运行时库 (同时给 CC.BIN 和用户程序使用)
│   ├── rt_start.asm         # UMP1 头 + user_main_addr 槽 + FPU 初始化 + argc/argv + exit
│   ├── rt_syscall.h         # int 0x80 内联封装 (独立 MIT 头)
│   ├── rt_malloc.c          # 基于 SYS_BRK 的 freelist malloc/calloc/realloc/free
│   ├── rt_libc.c            # string/ctype/atoi/strtol/strtoul/qsort/abs/exit/abort/64-bit helper
│   ├── rt_stdio.c           # printf/snprintf/sprintf/puts/putchar/getchar + FILE* + open/read/write/lseek/close/unlink
│   ├── rt_minios.c          # MiniOS 特色 API (ticks_ms/sleep_ms/spawn/wait/canvas_*/serial/pipe/beep/sync)
│   ├── rt_linker.ld         # rt_blob 固定地址 0x400000 链接脚本 (.bss 合并入 .data)
│   └── cc_linker.ld         # CC.BIN 自身链接脚本 (0x400000, ro_size=0 私有页安全运行)
├── src/                     # MiniCC 编译器本体 (纯标准 C11, 宿主+客机双编无警告)
│   ├── minicc.h             # 公共类型/AST/符号/缓冲区/状态结构体
│   ├── builtin_inc.c        # 内置标准头文件文本 + rt_embed.h 符号注册
│   ├── preproc.c            # 预处理器 (#include <...>/"...", #define 对象/带参宏, #undef, #ifdef/#ifndef/#if/#else/#endif)
│   ├── lexer.c              # 词法分析器 (精确 file:line:col 报错)
│   ├── parser.c             # 递归下降解析 + 类型检查 + 栈帧/偏移布局
│   ├── codegen_x86.c        # 直出 i386 机器码生成器 (cdecl, EAX+栈求值, 前向跳转/调用修补)
│   ├── emit_ump1.c          # 拼装 rt_blob + 用户节 + 修补 UMP1 头与入口并写盘
│   └── main.c               # 命令行驱动: cc [-D NAME[=VAL]] [-o OUT.BIN] FILE1.C [FILE2.C ...]
├── examples/
│   ├── HELLO.C              # 控制台演示 (循环/结构体/malloc/printf/文件读写)
│   └── DRAW.C               # Canvas 图形演示 (<minios.h> 绘制图形)
└── gen/                     # 构建期自动生成 (不手改)
    └── rt_embed.h

c/tests/
└── minicc_test.py           # 宿主单元测试 + QEMU 客机编译与运行端到端自动化验收
```

---

## 2. 分阶段里程碑与严格验收标准

> **分工约定**：所有代码由 `opencode-go/deepseek-v4.1-flash` 按里程碑实现；每完成一个里程碑，必须通过对应的编译与自动化测试后再进入下一步。

### M1 · 内核与 Shell 底座改造
**改动文件**：`c/kernel.c`、`c/gui.c`（**严禁破坏或回退 `c/kernel.c` 中已有的内存自检修改**）
1. **RAMFS 优先加载**：
   - 在 `c/kernel.c` 新增 `ramfs_load_file_to(name, dst, max, out_size)` 与 `vfs_load_file_to(name, dst, max, out_size, out_from_ramfs)`（先查 RAMFS，未命中再查 MiniFS）。
   - 修改 `run_user_module_ex(name, argc, argv)`：先查 RAMFS（若命中则跳过 `warm_modules` 缓存，防止重编译后跑旧镜像），再查 `warm_modules` / MiniFS。
   - 修改 `exec_disk(name)`（并新增 `exec_file_args(name, argc, argv)`）：使用 `vfs_load_file_to` 加载；若文件前 4 字节为 `"UMP1"` 则走 `task_create_big`（支持传 `argc/argv`），否则若 `size <= 4096` 走 `task_create`。
   - 修改 `task_spawn_user` 和 `task_spawn_args`：支持从 RAMFS/MiniFS 启动 `"UMP1"` 大任务（保持 `.PY` 特判不变），并正确设置 `parent_pid` 和 `console_id`。
2. **资源上限扩容**：
   - `MAX_FDS`：`8` → `32`（`tasks[slot].fds` 已分配整页 4 KB，`32 * 36 = 1152 B <= 4096 B`，零额外物理页）。
   - `MAX_RAMFILES`：`16` → `32`（`savefs_sync` 已有 `count >= 16` 保护，不破坏 MSV3 磁盘格式）。
   - `RAMFILE_MAX_PAGES`：`16` → `64`（单 RAMFS 文件上限 64 KB → **256 KB**）。
   - `build_args_on_stack` 与 `task_spawn_args` 的 `argc` 上限：`8` → `32`（`syscall_handler` 中 `SYS_SPAWN_ARGS` 同样放宽至 `32`）。
3. **并发锁补齐**：
   - `fd_open` 与 `fd_read` 读取 MiniFS 扇区路径补齐 `kernel_fdc_lock()` / `kernel_fdc_unlock()`（注意在 `sti` 后加锁、解锁后 `cli`）。
4. **Shell 命令扩展（`c/gui.c`）**：
   - 新增通用启动辅助函数 `launch_user_module_cmd(c, mod_name, argv0, rest)`（支持最多 32 参数）。
   - 新增 Shell 命令 `cc` / `cc <args>`：调用 `CC.BIN` 并传递参数。
   - 增强 `exec <NAME> [args...]`：解析文件名与可选参数，调用 `exec_file_args` 运行 RAMFS 或 MiniFS 中的 `UMP1` 或小二进制程序。

**M1 验收**：
- `python c/build_c.py` 通过，内核 ≤ 128 KB，`__bss_end < 0x400000`，`MiniOS-C.img == 1,474,560` B；
- `python tools/smoke_test.py` 输出 `SMOKE PASS`；
- 现有 `c/kernel.c` 内存自检 diff 完好保留。

---

### M2 · 共享 MIT 运行时库（`c/minicc/rt/`）与 Runtime Blob 生成
**改动文件**：新建 `c/minicc/rt/*`、`c/minicc/build_minicc.py`
1. 实现 `rt_start.asm`：24B `UMP1` 头（`ro_size = 0`）+ 4B `user_main_addr` + 4B `rt_magic`；`_start` 完成 `cld`、x87 `fninit/fldcw 0x027F`、`argc/argv` 提取、调用 `rt_init()`、调用 `main`（在 `rt_blob` 模式下间接调用 `[0x00400018]`；在普通链接模式下可通过宏或弱符号直接调用 `main`）、`SYS_EXIT_STATUS` 退出。
2. 实现 `rt_malloc.c`：基于 `SYS_BRK` 的首次适配空闲链表分配器，支持合并相邻空闲块、`malloc`/`calloc`/`realloc`/`free`。
3. 实现 `rt_libc.c`：完整基础字符串/内存/字符分类/数值转换/排序函数（`strlen/strnlen/strcpy/strncpy/strcat/strcmp/strncmp/strchr/strrchr/strstr/memcpy/memmove/memset/memcmp/atoi/strtol/strtoul/abs/qsort/exit/abort` + `isspace/isdigit/isalpha/isalnum/isxdigit/isupper/islower/toupper/tolower` + 64-bit 辅助函数）。
4. 实现 `rt_stdio.c`：
   - 格式化输出：`vsnprintf/snprintf/sprintf/vprintf/printf/vfprintf/fprintf/puts/putchar/getchar`（至少支持 `%d/%i/%u/%x/%X/%p/%s/%c/%%`、宽度、左对齐 `-`、补零 `0`、精度 `.*`/`.N`、`l` 修饰符）；
   - POSIX 低层 I/O：`open/read/write/lseek/close/unlink`（包装 `SYS_OPEN_EX/READ/WRITE/SEEK/CLOSE/UNLINK`，自动将路径标准化为 15 字符大写扁平名，去掉前导 `./` 和 `/`）；
   - `FILE*` 流：`stdin/stdout/stderr`、`fopen/fclose/fread/fwrite/fgetc/fgets/fputc/fputs/fseek/ftell/fflush`。
5. 实现 `rt_minios.c`：导出 `minios_ticks_ms`、`minios_sleep_ms`、`minios_spawn`、`minios_wait`、`minios_serial_write`、`minios_serial_read`、`minios_beep`、`minios_sync`、`minios_getchar_nb`、`minios_canvas_open/close/clear/pixel/rect/line/box/circle/text/batch/present/event/size`。
6. `build_minicc.py --rt-only`：编译生成 `c/minicc/build/rt_blob.bin`（目标 ≤ 16 KB）与 `c/minicc/gen/rt_embed.h`。

**M2 验收**：
- `python c/minicc/build_minicc.py --rt-only` 成功，打印 `rt_blob.bin` 字节数（≤ 16 KB）和导出符号数；
- 编译一个极简原生 C 测试程序（测试 `printf`、`malloc`/`free`、RAMFS 文件读写、`minios_serial_write`）并确认其生成的 `UMP1` 头合法。

---

### M3 · MiniCC 编译器前端（预处理 + 词法 + 解析 + 类型系统）
**改动文件**：`c/minicc/src/minicc.h`、`builtin_inc.c`、`preproc.c`、`lexer.c`、`parser.c`
1. **内置标准头文件（`builtin_inc.c`）**：
   - 内嵌 `<stdio.h>`、`<stdlib.h>`、`<string.h>`、`<stdint.h>`、`<stdbool.h>`、`<stddef.h>`、`<stdarg.h>`、`<ctype.h>`、`<limits.h>`、`<errno.h>`、`<minios.h>` 的函数原型、类型 `typedef`（`size_t`/`int32_t`/`uint32_t`/`FILE`/`NULL`/`bool` 等）与常量宏。
   - 与 `gen/rt_embed.h` 联动注册全部运行库内置外部函数符号。
2. **预处理器（`preproc.c`）**：
   - `#include <...>` 优先查内置头文件表，未命中再查磁盘；`#include "..."` 优先查磁盘（RAMFS/MiniFS，宿主机则查本地目录），再查内置表；支持嵌套包含（限深 16 防死循环）。
   - `#define` 对象宏与带参函数宏、`#undef`、`#ifdef`/`#ifndef`/`#if`（支持整型常量表达式与 `defined(X)`）/`#elif`/`#else`/`#endif`。
   - 预定义宏：`__MINIOS__=1`、`__MINICC__=1`、`__i386__=1`。
3. **词法与递归下降解析（`lexer.c`, `parser.c`）**：
   - **完整 Tier 1 类型系统**：`void`、`char`、`signed/unsigned char/short/int/long`、`bool`（`_Bool`）、多级指针 `*`、一维/多维数组 `[]`、`struct`、`union`、`enum`、`typedef`、`const`/`static`/`extern`。
   - **完整 Tier 1 语句**：复合块 `{}`（支持块内任意位置声明变量，C99 风格）、`if/else`、`while`、`for`（支持 `for (int i = 0; ...)`）、`do-while`、`switch/case/default`、`break`、`continue`、`return`、`goto`/标签。
   - **完整 Tier 1 表达式**：标准 C 优先级全部运算符（`+ - * / % & | ^ ~ << >> ! && || == != < <= > >= ?: = += -= *= /= %= &= |= ^= <<= >>= ++ -- ,`）、强制类型转换 `(T)x`、`sizeof(T)` / `sizeof expr`、取址 `&`、解引用 `*`、数组下标 `a[i]`、结构体成员 `.` 与 `->`、函数调用（含可变参如 `printf`）、字符串字面量相邻拼接、全局/局部标量与简单列表初始化。
   - 精确报错格式：`file:line:col: error: ...`，绝不静默崩溃。

**M3 验收**：
- 宿主机 `clang -Wall -Wextra` 零错误编译前端；
- 针对复杂声明、结构体嵌套、宏展开、语法错误定位的宿主机测试全部通过。

---

### M4 · Direct i386 机器码生成 + UMP1 发射 + 宿主机与 QEMU 回归测试
**改动文件**：`c/minicc/src/codegen_x86.c`、`emit_ump1.c`、`main.c`、`c/minicc/build_minicc.py`、`c/tests/minicc_test.py`
1. **i386 机器码生成（`codegen_x86.c`）**：
   - 标准 cdecl 调用约定：参数从右到左 `push`，返回值在 `EAX`，调用者 `add esp, N` 清理栈；函数序言 `push ebp; mov ebp, esp; sub esp, frame_size`，尾声 `leave; ret`。
   - 正确处理有符号/无符号差异（`imul`/`idiv`/`div`、`cdq`/`xor edx,edx`、`movsx`/`movzx`、`sar`/`shr`、`setl/setle/setg/setge` vs `setb/setbe/seta/setae`）。
   - 指针算术按 `sizeof(*ptr)` 自动缩放（含 `ptr - ptr` 除法缩放、`ptr++`/`--ptr`）。
   - 结构体赋值按字节/双字 `rep movsb` 或循环拷贝；局部变量/全局变量/静态变量按 `.text`、`.rodata`、`.data`、`.bss` 严格分区；完善的补丁表（`rel32` 分支与调用、`abs32` 数据与函数地址引用）。
   - 支持命令行多 `.c` 文件联合编译：`cc A.C B.C -o APP.BIN`。
2. **`UMP1` 拼装（`emit_ump1.c`）**：
   - 将 `rt_blob` 置于偏移 `0`，用户 `.text`/`.rodata`/`.data` 紧随 `RT_USER_BASE`，解析修补所有内部符号与 `rt_exports` 地址，回填 `UMP1` 头（`image_size`、`bss_size`、`ro_size = 0`）与 `user_main_addr`，写出输出文件。
   - 若总镜像 + BSS 超过 `BIG_CODE_MAX`（512 KB），明确报错返回非零状态码。
3. **宿主机测试与 QEMU 真机校验（`c/tests/minicc_test.py`）**：
   - 构建 `c/minicc/build/minicc_host.exe`；
   - 编译并验证覆盖全 Tier 1 语法的测试套件（算术/位运算/有符号无符号比较/短路求值/指针与多维数组/结构体链表与联合体/switch 与嵌套循环/递归斐波那契与快排/`malloc`+`free`/`fopen`+`fwrite`+`fread`/多文件联合编译/`argc`+`argv`/带参宏与 `#ifdef`），全部在 QEMU MiniOS 客机中运行并通过 COM1 校验输出！

**M4 验收**：
- `minicc_host.exe` 编译全部测试用例零失败；
- 全部编译产物在 QEMU MiniOS 中运行输出与预期 100% 一致。

---

### M5 · 交叉编译 `CC.BIN` 入盘 + 机内自宿主端到端闭环
**改动文件**：`c/minicc/build_minicc.py`、`c/build_c.py`、`c/minicc/examples/HELLO.C`、`c/minicc/examples/DRAW.C`、`c/pylib/ed.py`（可选扩展 `.c` 快捷键）、`c/tests/minicc_test.py`
1. 在 `build_minicc.py` 中使用与 `MPY.BIN` 相同的 freestanding `clang --target=i386-unknown-none-elf -m32 -march=i586 -Os -ffunction-sections -fdata-sections` 将 `c/minicc/rt/*.c` + `c/minicc/src/*.c` 交叉编译链接成 `c/minicc/build/cc.bin`（目标 ≤ 90 KB，并 stage 到 `c/build/cc.bin`）。
2. 更新 `c/build_c.py`：调用 `build_minicc(stage_to_c_build=True)`，将 `CC.BIN`、`HELLO.C`、`DRAW.C` 打包进 MiniFS，并打印 `CC.BIN` 大小与 MiniFS 剩余扇区数。
3. 校验硬红线：
   - `MiniOS-C.img == 1,474,560` B；
   - `kernel.bin <= 131,072` B 且 `__bss_end < 0x400000`；
   - 保留 `MPY.BIN` 正常可用。
4. 在 `c/tests/minicc_test.py` 增加 **纯机内端到端测试（零宿主机预编译产物）**：
   - 启动 `MiniOS-C.img`；
   - 在客机 Shell 中执行 `cc HELLO.C -o HELLO.BIN`；
   - 执行 `exec HELLO.BIN` 并通过 COM1 验证输出 `[minicc-e2e] PASS`；
   - 在客机中直接用 `py -c`（或写入 RAMFS）生成新的 `.c` 源码（含指针、结构体、递归、`malloc`），执行 `cc TEST.C -o TEST.BIN` → `exec TEST.BIN` 验证输出；
   - 执行一个故意解引用空指针的机内编译 C 程序，验证内核 `[fault] Ring3 task killed` 安全恢复到 Shell 且无页框泄漏；
   - 执行 `python tools/smoke_test.py` 全绿。

**M5 验收**：
- `python c/build_c.py`、`python tools/smoke_test.py`、`python c/tests/minicc_test.py` 三项全通过！

---

### M6–M12 · 通往完整 ISO C23（`__STDC_VERSION__ == 202311L`）分阶段演进路线

> **策略：先大后小、逐步压缩。**
> 借助 `e2c6545` 已落地的用户态多页表大堆（`brk` 可扩至 16–64 MiB+）与 MiniFS 当前近 **500 KB** 的空闲容量（移除测试填充桩 `BIG512.BIN` 后可达 **786 KB**），先在不压缩的前提下逐阶段补齐完整 C99 → C11/C17 → ISO C23 核心语言与运行库（预计未压缩 `CC.BIN` 约 300–380 KB，仍低于 `BIG_CODE_MAX = 512 KB`）；待功能验收完备后，在 **M12** 引入内核透明解压（`UMPZ`/deflate，仅 ~3 KB 内核代码），将 `CC.BIN` 与 `MPY.BIN` 压缩 ~50%，严格守住 `1,474,560` B 软盘红线并留足余量。
> 对于 ISO/IEC 9899:2024 标准本身明确声明为可选（optional）且超出单核无线程 32 位教学内核边界的特性，按标准定义对应特性测试宏（如 `__STDC_NO_THREADS__=1`、可选十进制浮点 `_Decimal*` 不启用），确保严格符合 C23 规范。

| 里程碑 | 核心目标 | 关键改动与拆分策略 | 预计 `CC.BIN` 体积（未压缩） | 验收标准 |
|---|---|---|---|---|
| **M6 · 64 位整数、x87 硬件浮点与 `va_list`** | `long long` / `unsigned long long`（`EDX:EAX` 寄存器对运算、移位、比较、转换，复用 `rt_libc.c` 已有 64 位 helper）；`float`/`double`/`long double`（直出 x87 FPU 指令 + 浮点常量池 + 浮整互转 + `printf` `%f/%e/%g`）；`<math.h>` + 宽松许可 `libm`；用户态 `va_start`/`va_arg`/`va_end`/`va_copy` | 拆分 `codegen_i64.c`、`codegen_fp.c` 保持单文件简洁；`rt_blob` 上限适度放宽至 32 KB（含基础 `libm`） | ~140 KB | 宿主 + 客机 QEMU 跑通 64 位算术、x87 浮点/三角函数分形、用户自定义 `my_printf(fmt, ...)` 回归 |
| **M7 · 完整 C99 语言特性** | 结构体/联合体**按值传参 & 按值返回**（i386 cdecl 隐式 sret 指针）；**指定初始化器**（`.field = v`, `[i] = v`, 嵌套混合）；**复合字面量** `(struct S){...}`；**位域（bit-fields）**；**VLA 可变长数组**（运行时动态栈分配与 `sizeof(vla)`）；`inline`、`restrict`、柔性数组成员 `T a[]`、十六进制浮点字面量 `0x1.fp+2` | 抽离轻量语义/Lowering 辅助，避免 `parser.c` 过度膨胀 | ~180 KB | C99 专项测试集（含按值返回大结构体、嵌套指定初始化、位域打包解包、VLA）宿主+客机全绿 |
| **M8 · 完整 C11 / C17 语言特性** | 匿名 `struct`/`union`；`_Static_assert`；`_Alignof` / `_Alignas`；**`_Generic` 泛型选择表达式**；`_Noreturn`；`u8""`/`u""`/`U""`/`L""` 宽/UTF 字符串与字符字面量；单核 x86 硬件原语实现的 `_Atomic` + `<stdatomic.h>`（`lock xchg`/`lock cmpxchg`/`lock xadd`）；`_Thread_local` | 新增 `c11` 语义检查与 `<stdatomic.h>`/`<stdalign.h>`/`<stdnoreturn.h>` 内置头 | ~215 KB | C11/C17 专项测试集（`_Generic` 类型分发、`_Alignas(16)` 对齐校验、`_Atomic` CAS/自增）全绿 |
| **M9 · ISO C23 预处理、词法与属性语法** | C23 原生关键字（`bool`/`true`/`false`/`nullptr`/`nullptr_t`/`alignas`/`alignof`/`static_assert`/`thread_local`）；二进制字面量 `0b`/`0B` 与数字分隔符 `1'000'000`；`#elifdef` / `#elifndef` / `#warning` / `__VA_OPT__`；**`#embed`**（从 RAMFS/MiniFS 嵌入二进制文件！）；标准属性 `[[nodiscard]]`/`[[maybe_unused]]`/`[[deprecated]]`/`[[fallthrough]]`/`[[noreturn]]`/`[[unsequenced]]`/`[[reproducible]]`；空初始化器 `{}`；`u8'a'`；声明前与块尾标签；无名函数形参；`__STDC_VERSION__ = 202311L` | 扩展 `preproc.c`、`lexer.c`、`parser.c`，完整保持零警告双端编译 | ~245 KB | C23 语法与预处理套件（含 `#embed` 嵌入 MiniFS/RAMFS 资源、`__VA_OPT__`、`nullptr`、`{}` 零初始化）全绿 |
| **M10 · ISO C23 核心类型系统** | **`typeof` / `typeof_unqual`**；**`auto` 自动类型推导**；**`constexpr` 对象与编译期常量求值器**（含标量/浮点/结构体/数组）；**固定底层类型枚举** `enum E : uint8_t`；**`_BitInt(N)`**（先 1..64 位，再扩展任意宽 N≤256/512 多字辅助）；`unreachable()`、`<stdckdint.h>`（`ckd_add/sub/mul` 利用 x86 `jo`/`jc` 溢出检测）、`<stdbit.h>`（`stdc_leading_zeros`/`stdc_count_ones` 等） | 独立 `consteval.c` 与多字 `rt_bitint.c`，保持模块化 | ~300 KB | C23 核心类型套件（`typeof` + `auto` + `constexpr` 结构体 + `enum : uint8_t` + `_BitInt(128)` + `ckd_mul` 溢出捕获）全绿 |
| **M11 · C23 标准库完备化 + `-run` 直跑** | 补全 `<stdio.h>`（`scanf`/`sscanf`/`fscanf`、C23 `%b`/`%B` 二进制格式）、`<stdlib.h>`（`bsearch`/`strtoll`/`strtoull`/`strtod`/`atexit`/`memalignment`）、`<string.h>`（`strdup`/`strndup`/`memset_explicit`/`memccpy`）、`<setjmp.h>`（20 行 i386 汇编）、`<time.h>`、`<signal.h>`（对接 `SYS_SIGNAL`）、`<float.h>`；支持 `cc -run FILE.C` 堆内零落盘直跑 | 按需拆小运行库对象，避免 `rt_blob` 膨胀过快（未压缩控制在 ≤ 48 KB） | ~340 KB | 完整 C23 标准库测试 + `cc -run` 客机内存直跑验收 |
| **M12 · “先大后小”透明压缩与单软盘瘦身** | 在内核加载路径新增 ~3 KB MIT 轻量解压器（`UMPZ`：LZ4 或 raw-deflate/tinf 风格）；`c/build_c.py` 自动压缩 `CC.BIN`（~340 KB → **~150–170 KB**）与 `MPY.BIN`（209 KB → **~105 KB**）；同时压缩 `CC.BIN` 内嵌的标准头文件与 `rt_blob`；跑完整 C23 综合合规回归 + `smoke_test.py` 0-leak 检查 + 可选机内自举 | 内核增量仅 ~3–4 KB，软盘严格维持 **`1,474,560` B** 且 MiniFS 空闲重回 **550–800 KB** | 软盘占用 ~160 KB（解压后 ~340 KB） | 单软盘 `1,474,560` B、双分辨率 `smoke_test.py` 0-leak PASS、全套 C23 机内编译运行 PASS |



---

### M13–M16 · 实机自举不动点、大规模差分压测、N3220 逐条达标与最终收官（已全部完成）

基于单张 **1,474,560 字节** 1.44 MB 软盘（`MiniOS-C.img`，最终 `SHA-256: ef7f7d2f1837bfabd0f613c71dc2244eed9ca9b10a319673afa10c0ac5b27703`），MiniCC 已完整达成 **ISO/IEC 9899:2024 (C23 / WG14 N3220)** 核心语言、**30 / 31 标准头文件**（`builtin_inc.c` ⇄ `c/minicc/rt/include/` 双向逐字节同步；仅 `<threads.h>` 依 `__STDC_NO_THREADS__ == 1` 合法豁免，`_Complex` + `<complex.h>` 已撤销豁免并完整实现）、**418 个运行时导出**、以及**纯客体 Stage-3 比特级自举不动点**。

#### 关键工程里程碑
- **M13 · Stage-2 / Stage-3 纯客体自举不动点**：在 MiniOS QEMU 客机内用 `CC.BIN` 自己编译自己 12 个 `.c` 源文件生成 `CC3.BIN`，验证 `SHA-256(CC2.BIN) == SHA-256(CC3.BIN) == 64e399ee492fe43f84beeee1e7940283358240853db90c3e7bb7235c6efc4946`（`902,848 B`，纯客体编译 `106.5 s`，自举软盘剩余 `96,768 B`）。
- **M14 · 对抗式差分、随机模糊与真实大型工程**：专项严酷差分、88,818 次边界数值矩阵、第三方 `c-testsuite`（213/213 适用用例）、14,400 个 Mini-Csmith 无 UB 随机函数、未修改内核 `c/umpz.c` 等 5 项真实工程，以及官方 Public Domain **SQLite**（Level A 未改 SQLite 3.54.1 **271,131 行**全量编译；Level B SQLite 3.7.17 客体实跑）。
- **M15 · 对照官方 759 页 WG14 N3220 逐条闭环**：补齐双字符组、`__DATE__`/`__TIME__`、`_Pragma`、复合字面量存储类、64 位自动升宽枚举、单参 `va_start`、`<iso646.h>`/`<locale.h>`/真实 x87 `<fenv.h>`/`<tgmath.h>`/`<wctype.h>`/`<inttypes.h>`/`<complex.h>` 及全套宿主标准库函数，并新增 `umpz_maybe_inflate_scratch`（`MODULE_HEAP` 1 MiB 独立解压暂存）解除 944 KiB 满载 UMPZ 限制。
- **M16 · 十万级 SQLLogicTest、Dragon4 精确浮点、WSL GLIBC 2.43 三方差分与 C23 组合 Fuzzer**：
  - 官方 Public Domain **SQLLogicTest + OLTP 写压力**：**105,012 条 SQL**（20 分片、6 路并行 MiniOS QEMU），**94,416 / 94,416（100.0000%）** 官方 Golden MD5 命中且与 Host Clang 逐字节一致；期间捕获并根治 `rt_stdio.c` `snprintf` 浮点舍入精度差（升级为纯整数精确 IEEE-754 Dragon4，20,000 随机有限 `double` × `%f/%e/%g` 零差异）；
  - **WSL `gcc 15.2.0 -std=c23`（GLIBC 2.43）三方真差分**：解锁全部 C23 标准库路径，捕获并修复 `rt_libc.c` `mbrtoc8()` N3220 §7.30.1.1 缺失 `(size_t)-3` 缓存返回 Bug，达成 **356 / 356** 三方（Windows Clang 22.1.7 == WSL GCC 15.2.0 / GLIBC 2.43 == MiniOS MiniCC）逐字一致；
  - **C23 专项语法组合随机 Fuzzer**（`c/tests/c23_fuzz_diff_test.py`）：随机组合 `_BitInt(3..256)`、`_Complex`、`typeof`/`typeof_unqual`/`auto`、`_Generic`、`constexpr`、`{}`、`nullptr`、`<stdbit.h>`、`<stdckdint.h>`，捕获并修复 `rt_bitint.c`/`codegen_bitint.c` 无符号非 32 整倍宽 `_BitInt` 高位误符号扩展 Bug，最终 **3,500 / 3,500**（2,500 + 1,000 未见种子，UBSan 0 误报）全匹配 WSL GCC 15.2.0。

#### 终版硬不变量与复现验收命令

| 指标 / 测试套件 | 命令 | 终版验收结果 |
|---|---|---|
| **硬不变量** | `python c/build_c.py` | `MiniOS-C.img = 1,474,560 B`，`kernel.bin = 105,196 B ≤ 131,072 B`，`__bss_end = 0x352932 < 0x400000`，`rt_blob.bin = 58,960 B ≤ 65,536 B`，MiniFS 剩余 ~`520 KB` |
| **前端单测 + 双目标零警告** | `python c/minicc/build_minicc.py --test-frontend` | **1,370 / 1,370 PASS** |
| **OS 冒烟 + 零泄漏** | `python tools/smoke_test.py` | **SMOKE PASS**（640×480 + 320×200 + 预热零泄漏） |
| **主机 + 纯客体 E2E + SaveFS** | `python c/tests/minicc_test.py` | **PASS**（主机 29/29 + 纯客体 `CC.BIN` + `cc -run` + 故障隔离 + 0 泄漏 + SaveFS 重启持久化） |
| **三方严酷 C23 差分** | `python c/tests/torture_diff_test.py --oracle both` | **356 / 356**（Clang 22.1.7 == WSL GCC 15.2 / GLIBC 2.43 == MiniOS MiniCC） |
| **边界数值矩阵差分** | `python c/tests/matrix_diff_test.py` | **88,818 / 88,818** 运算匹配 Clang `-std=c23` |
| **第三方 `c-testsuite`** | `python c/tests/c_testsuite_diff_test.py` | **213 / 213** 适用用例匹配 Clang `-std=c23`（7 项非 ISO/POSIX 跳过） |
| **C23 组合随机 Fuzzer** | `python c/tests/c23_fuzz_diff_test.py --ubsan` | **3,500 / 3,500**（2,500 + 1,000 未见种子，UBSan 0 误报）匹配 WSL GCC 15.2 |
| **通用 Mini-Csmith Fuzzer** | `python c/tests/fuzz_diff_test.py` | **14,400 / 14,400** 无 UB 随机函数匹配 Clang `-std=c23` |
| **真实工程代码差分** | `python c/tests/realworld_diff_test.py` | **5 / 5**（含未改内核 `c/umpz.c`）匹配 Clang |
| **SQLite 3.54.1 / 3.7.17** | `python c/tests/sqlite_diff_test.py` | Level A **271,131 行**全量编译 + Level B 客体 64 SQL 逐字节一致 |
| **十万级 SQLLogicTest + OLTP** | `python c/tests/sqllogictest_diff_test.py --limit 100000 --oltp 5000 --jobs 6` | **105,012 条 SQL**，**94,416 / 94,416** 官方 Golden MD5 + 20/20 分片逐字节一致 |
| **Stage-3 纯客体自举不动点** | `python c/tests/bootstrap_stage3_test.py` | `SHA-256(CC2.BIN) == SHA-256(CC3.BIN) == 64e399ee...`（`902,848 B`） |


---

### M17 · MiniCC 编译完整 MiniOS 内核并实机开机（100% 未修改内核 C 源码）

- **M17a（`-c` ELF32-i386 + 真 `packed`/`aligned`）**：为 MiniCC 新增标准 System V `ELF32-i386` 可重定位 `.o` 输出（`cg_emit_elf32`，含 `R_386_32`/`R_386_PC32` 与 `.bss` 4096 字节对齐追踪），移除 `#define __attribute__(...)` 预处理吞宏，实装真正的 `__attribute__((packed))` 与 `__attribute__((aligned(N)))`（`c-testsuite` 213/213、`test_frontend` 1,414/1,414 零警告）。
- **M17b（精简查表式 x86 内联汇编）**：支持 MiniOS 内核全部 45 种内联汇编模板 / ~20 条系统指令（`cli`/`sti`/`hlt`/`pause`/`inb`/`outb`/`lgdt`/`lidt`/`ltr`/`invlpg`/`fsave`/`frstor`/`mov cr0-4`/`pushf`/`popf`/`cpuid`/`rdtsc`/`rdmsr`/`wrmsr`/`cld; rep movsl`/`movw` 段加载与 `ljmp $0x08, $1f` 重定位），保持编译器 12 个 `.c` 文件且 Stage-3 自举不动点仍稳稳通过（`CC2 == CC3 = 949,552 / 966,656 B`）。
- **M17c（全 MiniCC 内核 QEMU 实机开机，[kernel_minicc_test.py](file:///e:/VibeCoding/ostest/c/tests/kernel_minicc_test.py)）**：
  - 不修改一行 `c/kernel.c`、`c/gui.c`、`c/fdc.c`、`c/umpz.c`、`c/entry.asm`、`c/linker.ld` 与正式 `MiniOS-C.img`；
  - 用 `minicc_host.exe -c` 编译全部 4 个内核 C 文件并与 NASM 汇编对象链接为 `kernel_minicc.bin`（`396,436 B`，`__bss_end = 0x3AA2A0 < 0x400000`，全部 7 张页表 4 KiB 严格对齐）；
  - 经 UMPZ 压缩至 `86,760 B` 并拼装同样由 MiniCC 编译的自解压引导桩（合计 `96,654 B ≤ 131,072 B`），在独立临时 1.44 MB 软盘上**一次开机成功**，实机跑通 **640×480 VBE 桌面** + **`[selftest] PASS`** + **Ring-3 `MPY.BIN`** + **在 MiniCC 编译出的 MiniOS 内运行 `CC.BIN` 编译执行 `HELLO.C`** + **预热 0 页框泄漏（`30426 == 30426`）** + **强制 320×200 VGA 回退开机与自检**。
- **M17d（终版正式镜像再验收）**：`MiniOS-C.img` = `1,474,560 B`（`SHA-256: 4fde8f69ada70c7ac8a844b63cccba62588b542c0dd1738148ee87d2f8d4463c`），`kernel.bin` = `105,196 B ≤ 131,072 B`，`rt_blob.bin` = `58,960 B ≤ 65,536 B`，`build_minicc.py --test-frontend` (1,414/1,414)、`smoke_test.py`、`torture_diff_test.py --oracle both` (356/356)、`bootstrap_stage3_test.py` 与 `kernel_minicc_test.py` 全通过。

---

### M18 步 1 · `-O1` 零 IR 优化模式（100% 语义保持；默认 `-O0` 逐字节不变）

- **命令行**：`CgOutput` 新增 `int opt_level`。`-O0` 保持 `opt_level = 0`（与 M17 完全相同的未优化输出，**逐字节不变**）；`-O`、`-O1`、`-O2`、`-Os`、`-Oz`（以及 `-O3`）统一选择唯一的 `opt_level = 1`；`usage()` 同步提示 `[-O0|-O1|-Os]`。仍严格保持 **12 个 `.c` 文件**，host Clang 与 freestanding i386 Clang 均 `-Wall -Wextra -Werror` 零警告。
- **紧凑 x86-32 编码**（全部只在 `opt_level > 0` 生效）：`[ebp+disp]` / `[eax+disp]` / `[esp+disp]` 交给 3 个共享 ModRM 生成器（`disp == 0` 用 mod=00、`-128..127` 用 disp8、其余 disp32）；`add/sub/and/or/xor/cmp eax, imm8`、`add/sub/esp, imm8`、`push imm8`、`imul eax, eax, imm8`（2 的幂 → `shl`、0 → `xor`）、`mov eax, 0` → `xor eax, eax`（仅经显式 `emit_mov_eax_zero`，EFLAGS 必然死亡处）、`sub esp, frame` 的 `83 EC imm8` 序言。
- **直接局部/参数访存（省掉 `lea`+`push`+`pop ecx`）**：`cg_direct_local()` 只接受真正位于 `[ebp+off]` 的 1/2/4 字节整数/枚举/指针标量（排除 `_Atomic`、数组/函数/结构/联合、`float`/`double`/`long long`/宽 `_BitInt`/`_Complex`、VLA、over-aligned 与 `static` 局部）。载入/存储各只产生 **一次** 精确访存指令（`mov eax,[ebp+o]` / `movzx|movsx eax, byte|word [ebp+o]` / `mov [ebp+o], al|ax|eax`），因此 `volatile` 语义忠实保留。
- **直接局部 `++`/`--` 与复合赋值**：4 字节 `int`/`unsigned`/`long`/枚举/指针局部，结果被丢弃时只发射 `add/sub dword [ebp+off], imm8|imm32`；值被使用时按前/后缀语义只多一条 `mov eax, [ebp+off]`。`+= -= &= |= ^=` 共用同一路径（指针按元素大小缩放；立即数直接折叠进指令，非常量右值先求值再 `op [ebp+off], eax`，且仅在右值无内存写入时使用，绝不改变读写顺序）。
- **纯常量折叠 + 立即数/直接局部右值快路径**：`cg_fold_i32()` 只折叠 ND_NUM、整数一元 `+ - ~ !`、整型 cast 与 32 位纯算术/比较（除零、`INT_MIN / -1`、指针缩放、非 32 位类型一律放弃折叠；绝不触碰任何内存，因此不会消除 load/store）。整节点命中后直接 `mov eax, K`；右值为常量时改发 `add/sub/and/or/xor eax, imm`、`shl/shr/sar eax, imm8`（`K & 31`）、`imul eax, eax, imm`、无符号 2 的幂 `* / %` 强度削减、`cmp eax, imm` + `setcc/movzx`（零 `push`/`pop`）；右值为 4 字节直接局部时用 `add/sub/and/or/xor/cmp eax, [ebp+off]`。
- **条件分支融合**：`cg_gen_cond_branch()` 接入 `if`/`while`/`do`/`for`/`?:`/`&&`/`||` —— `!x` 反转跳转方向，`&&`/`||` 直接短路到目标标签（不物化 0/1），32 位比较直接 `cmp`+`jcc`（省掉 `setcc + movzx + test`），常量条件只发必要的 `jmp`；**条件块/语句体依旧原样发射**，所以 `goto` 跳入 `if (0) { L: ... }` 仍然有效（torture 控制流用例全绿）。
- **体积对照（同一台机器、同一命令）**：

  | 产物 | `-O0` | `-O1` | 变化 |
  | --- | --- | --- | --- |
  | `CC2.BIN`（Stage-2 编译器自身） | **962,560 B** | **689,664 B** | **−272,896 B（−28.3%）** |
  | `kernel_minicc.bin`（4 个内核 `.c`） | **396,436 B** | **246,340 B** | **−150,096 B（−37.9%）** |
  | `kernel_minicc.umpz` | 86,760 B | 79,230 B | −7,530 B（−8.7%） |
  | `SQLSLT.BIN`（SQLite 3.7.17 + runner，image+bss） | **944,080 B** | **558,592 B** | **−385,488 B（−40.8%）** |

  其中 `-O0` 的 `CC2.BIN` 仍 **962,560 B ≤ 964,000 B ≤ 966,656 B（`0xEC000`）**，Stage-3 自举不动点与全部 `-O0` 回归不受影响。
- **差分验证**：`torture_diff_test.py --oracle both --opt -O1` → **356/356 三方一致**；`matrix_diff_test.py --opt -O1` → **88,818/88,818**；`c23_fuzz_diff_test.py --batches 4 --funcs-per-batch 250 --ubsan --opt -O1` → **1,000/1,000**（UBSan 0 报错）；`kernel_minicc_test.py --opt -O1` → **MiniCC `-O1` 编译的完整内核 QEMU 实机开机 PASS**（640×480 VBE + selftest + MPY + CC + 预热 0 页框泄漏 + 强制 320×200 VGA）；`bootstrap_stage3_test.py --opt -O1` → **定点 `SHA-256(CC2) == SHA-256(CC3) == e3e19a81…`（689,664 B）**；默认 `-O0` 的 `bootstrap_stage3_test.py` → **定点 `21a852e6…`（962,560 B）**，`torture_diff_test.py --oracle both`（`-O0`）→ **356/356**。
- **可持续回归**：`torture_diff_test.py`、`matrix_diff_test.py`、`c23_fuzz_diff_test.py`、`kernel_minicc_test.py`、`bootstrap_stage3_test.py`、`sqllogictest_diff_test.py` 均新增 `--opt FLAG`（默认 `-O0`，且兼容 `--opt -O1` 写法），从此可永久并行回归 `-O0` 与 `-O1`。`test_frontend.c` 增加 M18 断言（直接 `[ebp+off]` 存储、内存立即数 RMW、丢弃型 `++`、常量折叠、立即数比较融合、`if (0)` 语句体保留、1/2 字节载入/存储的精确编码），1,432/1,432 全绿。

---

### M19 · 双语法（AT&T + Intel）内联/独立汇编器、Linux 主机链路与连续 Fuzzer（M19a / M19b / M19c）

- **M19a · 汇编语言前端与驱动**：源文件后缀精确区分 `.c` / `.s`（原始汇编）/ `.S`（先跑预处理器再汇编，大小写敏感），三者可作为独立翻译单元与 `.c` 混合编译，输出 UMP1 与 `-c` ELF32 两条路径都支持；新增 `-masm=att|-masm=intel` 全局方言（`usage()` 同步），以及块内 `.att_syntax` / `.intel_syntax` 指令的逐块方言切换；GNU 扩展内联汇编新增 `asm goto`（`asm_goto_labels` + `!=` 标签序号约束）与文件域顶层 `asm("...")`（`TopAsm` 链表，按源序发射）；模板解码后保留 `%%`，输出/输入/clobber/`goto` 五段全支持。
- **M19b · 单文件双语法汇编器 `c/minicc/src/asm_x86.c`**：4,392 行（其中非注释代码 4,012 行）的表驱动 i386/i586 + x87 编码器，AT&T 与 Intel 两种语法共用一套操作数模型（`AOp`）与唯一一套 ModRM/SIB/disp8/disp32/重定位发射器；覆盖 ALU 全家族、移位/循环、位操作（`bt/bts/btr/btc/bsf/bsr`）、SIB 寻址与 `lea`、`cmovcc`/`setcc`、`lock` 前缀与原子 RMW、串操作、`in/out` 端口 I/O、`mov crN/drN`、段寄存器、`pushf/popf`、`cpuid/rdtsc/rdmsr/wrmsr`、x87 全栈语义（含隐含 `st(0), st(1)` 操作数）；同一个编码器同时服务内联汇编、顶层 `asm()`、独立 `.s`/`.S` 与 `-c` 目标文件输出。
- **M19c · Clang 差分闭环：[asm_diff_test.py](file:///e:/VibeCoding/ostest/c/tests/asm_diff_test.py)**：Part A 把同一份汇编语料分别交给 `minicc_host -c` 与 `clang --target=i386-unknown-none-elf -m32 -c`，用 `objdump -d -M intel -r` 逐条规范化比较（地址/分支宽度按目标指令序号归一），**1,077 种不同指令形式（AT&T 541 + Intel 536）**、MiniCC 与 Clang 逐条一致、**0 个 `(bad)` 字节**；Part B 在私有临时 1.44 MB 软盘上启动 MiniOS，用新构建的 guest `CC.BIN` 以 `-O0/-O1` × `-masm=att/intel` 编译多翻译单元 C+汇编语料并实机执行，**83 个黄金用例 × 4 组合 = 332 个 QEMU 实机用例**全部匹配，同一语料再由 host Clang `-m32` 执行 **78 × 4 = 312** 个本地用例作为第二 oracle。
- **Clang/GAS 差分捕获并修复的 10 个 Bug**：① 汇编标签/`.L*` 临时标签的符号表语义（`STT_NOTYPE`，`.L*` 不入表）；② ALU 操作码族 `digit*8 + direction + width` 的方向/宽度推导；③ Intel 语法 `push fs` 的 16 位段压栈默认（`0x66`）与 AT&T 的 32 位默认；④ 32 位模式下 `jcxz` 测 `CX` 需 `0x67` 地址尺寸前缀；⑤ 字/双字端口 I/O 应使用 `E7/EF` 而非 `E6/EE` + 仅 `0x66`；⑥ AT&T x87 隐含 `st(0), st(1)` 操作数的交换语义；⑦ GNU as / Clang 对 x87 二元指令（`fsub/fdiv` 方向）的操作数交换；⑧ Intel 语法 `pushf/popf` 的 16 位默认；⑨ 块内显式 `.att_syntax` / `.intel_syntax` 指令必须切换其后整段的方言；⑩ 负 `[ebp+off]` 帧槽位位移必须强制 disp32 编码。
- **Linux / Ubuntu 主机链路**：`build_minicc.py` 统一按 `$NASM` / `$CLANG` / `$LD_LLD` / `$OBJDUMP` / `$OBJCOPY` 环境变量 → `PATH` → `/usr/bin`、`/usr/local/bin`、MSYS2 目录的顺序自动发现工具；主机可执行文件在非 Windows 主机命名为 `build/minicc_host`（Windows 保持 `build/minicc_host.exe`，本地测试脚本零改动）；同时修复 `preproc.c` 在 GNU/Linux 严格 `-std=c11` 下 `localtime_r` 需要 `_POSIX_C_SOURCE` 的移植差异（Windows/MSYS2 默认可见，Linux 隐藏——正是这次 Linux 构建暴露的）。WSL Ubuntu（clang 21.1.8 + LLD 21.1.8 + NASM 3.01 + gcc-multilib）上 `--test-frontend` / `--host` 均零警告一次通过，`minicc_host -O1 -c` 产出的 ELF32 目标文件可直接 `gcc -m32 -no-pie` 链接并本地运行，`.s` / `.S`（AT&T 与 `-masm=intel`）同样落地。
- **连续 Fuzzer**：新增 [tools/MiniCC_Colab_Fuzzer.ipynb](file:///e:/VibeCoding/ostest/tools/MiniCC_Colab_Fuzzer.ipynb)（同步发布到独立仓库 `minicc-ai-toy` 的 `colab/` 目录），一键在 Google Colab 上挂载 Drive、安装 Ubuntu 依赖、构建 `minicc_host`，然后无限循环跑 Csmith 差分（`gcc -m32` + UBSan 过滤 UB/超时，`-O0/-O1` 双模式比对退出码与 `checksum = ...`）与双语法内联汇编编码差分；任一崩溃/编译失败/超时/校验和不一致都把复现源与日志落到 Drive 的 `BUG_DIR`，并支持按需用 `cvise` 自动最小化。

| M19 复验项 | 结果 |
|---|---|
| `python c/minicc/build_minicc.py --test-frontend` | **1,455 / 1,455 PASS**，host 与 freestanding i386 双侧 0 警告 |
| `python c/tests/asm_diff_test.py` | **1,077 种指令形式**（541 AT&T + 536 Intel）、0 `(bad)`、与 Clang 逐条一致；**83 × 4 = 332** 个 MiniOS QEMU 实机用例 + **78 × 4 = 312** 个 host Clang 用例 PASS |
| `python c/tests/bootstrap_stage3_test.py --opt -O1` | 13 文件 `-O1` 自举定点 `CC2 == CC3 = 787,968 B`，`SHA-256: 459f4a67158106be973fbe59c96c931c4361c9ebc26f0a4926a3c5f96d52bcaf` |
| `python c/tests/torture_diff_test.py --oracle both --opt -O1` | **356 / 356** 三方一致（Clang == WSL GCC == MiniCC） |
| `python c/tests/kernel_minicc_test.py --opt -O1` | 100% MiniCC 编译内核（`246,788 B`，stub `84,529 B`）QEMU 实机 VBE + VGA 开机 PASS |
| `python c/build_c.py` + `python tools/smoke_test.py` | `MiniOS-C.img = 1,474,560 B`（`SHA-256: d3302cfc…`），`CC.BIN` raw `434,752 B` → UMPZ `205,005 B`，**SMOKE PASS** |

