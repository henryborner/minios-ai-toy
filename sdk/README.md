# MiniOS SDK v1 — build native `.MEX` apps

A single-file host toolkit (`sdk/minios-sdk.py`, Python 3 standard library
only, Windows + Linux) plus the complete MiniCC freestanding headers and two
polished templates. It compiles C with MiniCC, packs the result into the
`MEX1` / `UMPZ` executable format, inspects and verifies images, pushes files
into a running guest over QEMU's TCP serial port, and boots apps from a
private floppy copy.

Everything is 100% original MIT code.

```
sdk/
  minios-sdk.py          build | inspect | push | run | sync-headers
  include/               mirror of c/minicc/rt/include (C23 + <minios.h> + <ui_card.h>)
  templates/cli_sysinfo/ CLI app: argv, sysinfo, task list, stat, readdir
  templates/gui_bounce/  GUI Canvas app: blit sprite, mouse/keyboard events
```

The production `MiniOS-C.img` is never written by the SDK; `run` always works
on a throwaway copy in the system temp directory.

## 5-minute quickstart

Requirements: Python 3.8+, QEMU (`C:/msys64/ucrt64/bin/qemu-system-i386.exe`
on Windows or `qemu-system-i386` on `PATH`), and the MiniCC host compiler.
The SDK builds `c/minicc/build/minicc_host(.exe)` automatically on first use
(`python c/minicc/build_minicc.py --host` does the same explicitly).

```bash
# 1. Build the CLI template into a compressed MEX (default: --slim -O1).
python sdk/minios-sdk.py build sdk/templates/cli_sysinfo/main.c \
    -o CLIINFO.MEX --name CLIINFO

# 2. Verify the container, header, checksums and size limits.
python sdk/minios-sdk.py inspect CLIINFO.MEX

# 3. Boot a GUI template from a private floppy copy.
python sdk/minios-sdk.py run sdk/templates/gui_bounce/main.c \
    --gui --timeout 30

# 4. Headless run with arguments; COM1 output is streamed to stdout.
python sdk/minios-sdk.py run CLIINFO.MEX --args "--selftest" --headless

# 5. Push a file into a running guest (start QEMU with a TCP COM1 first),
#    then type `uploadb REMOTE.MEX <size>` in the MiniOS shell:
python sdk/minios-sdk.py push CLIINFO.MEX --name REMOTE.MEX \
    --host 127.0.0.1 --port 5555 --wait-ready

# Refresh sdk/include from the compiler runtime headers.
python sdk/minios-sdk.py sync-headers
```

`build` flags: `--slim` (default) / `--full`, `--gui`, `--name TITLE`,
`-O0` / `-O1` (default), `-I DIR`, `-D MACRO`, `--no-compress`, `--cc PATH`.
`--slim` links the 8.6 KB integer/string runtime; `--full` links the 59.6 KB
ISO C23 runtime (floating point, wide characters, `scanf`, `<time.h>`, ...).

`run` flags: `--args "..."`, `--slim` / `--full`, `--gui`, `--headless`,
`--timeout SECONDS` (default 30). QEMU is always started on a dynamically
allocated monitor port and stopped through its own HMP `quit`.

### QEMU serial for `push`

```bash
qemu-system-i386 -drive file=MiniOS-C.img,if=floppy,format=raw \
    -boot a -m 128 -vga std \
    -serial tcp:127.0.0.1:5555,server,nowait
```

In the guest shell type `uploadb REMOTE.MEX 6204`, then run `push`. The
transfer is **byte-counted and binary safe**: no `0x1A` terminator, so NUL,
`0x1A` and `0xFF` are ordinary data. MiniOS replies with
`[serial] uploadb OK NAME SIZE ADLER32`; `push` compares the Adler-32 and the
byte count and fails loudly on any mismatch.

## `MEX1` executable format (64-byte header)

All fields are little-endian. The header is followed by `image_size` payload
bytes (a complete `UMP1` runtime image). MiniOS loads the payload at
`0x00400000`.

| Offset | Size | Field | Meaning |
|---:|---:|---|---|
| `0x00` | 4 | `magic` | `"MEX1"` |
| `0x04` | 2 | `abi_ver` | minimum MiniOS ABI (currently `1`) |
| `0x06` | 2 | `header_size` | `64` |
| `0x08` | 4 | `flags` | bit 0 `CLI`, bit 1 `GUI`, bit 2 `SLIM` |
| `0x0C` | 4 | `entry_offset` | entry point from `0x00400000` |
| `0x10` | 4 | `image_size` | loadable payload bytes after the header |
| `0x14` | 4 | `bss_size` | zero-filled bytes after the image |
| `0x18` | 4 | `heap_size` | initial heap hint (`0x00100000`) |
| `0x1C` | 4 | `ro_size` | shared read-only prefix (`0` = private pages) |
| `0x20` | 16 | `app_name` | NUL-terminated task name (`<= 15` bytes) |
| `0x30` | 4 | `payload_crc32` | Adler-32 of the payload (`0` = unchecked) |
| `0x34` | 12 | `reserved` | must be zero |

Kernel behaviour:

- `abi_ver > 1` is rejected with `[mex] unsupported ABI version` and the
  process is not created. `inspect` warns about future versions too.
- A payload shorter than `header_size + image_size`, a bad entry offset or an
  oversized image is rejected with `[mex] bad header`.
- The app name becomes the task name (`ps`, `jobs`, the task manager).

### `UMPZ` container

`build` wraps the raw `MEX1` image in the same container used by
`MPY.BIN`/`CC.BIN`. The 16-byte header is
`"UMPZ" + u32 original_size + u32 compressed_size + u32 Adler-32`, followed
by a **raw RFC 1951 DEFLATE** stream (`zlib.compressobj(level=9, wbits=-15)`).
MiniOS inflates it transparently on load. `inspect` verifies the wrapper, the
inflated length and the Adler-32 before parsing the `MEX1` header, then
verifies the header's own payload checksum.

`--no-compress` keeps a raw `MEX1` file; this is useful for images that must
contain literal byte patterns (the SDK test uploads such a file to prove the
serial protocol is binary safe).

## 256-colour palette helpers

MiniOS graphics are 8-bit paletted. The SDK provides two inline helpers in
`<minios.h>` that pick stable indices from the VGA-compatible palette:

```c
uint8_t minios_rgb(uint8_t r, uint8_t g, uint8_t b); // 6x6x6 colour cube, 16..231
uint8_t minios_gray(uint8_t level);                 // 24-step gray ramp, 232..255
```

Index `0` is special for `minios_canvas_blit()`: it is transparent, which is
how the `gui_bounce` template draws a round sprite without a mask. See the
template for an integer-only, dithered 16x16 ball with a top-left highlight.

## `<minios.h>` API overview

`minios.h` is freestanding and has no libc dependency. Everything goes
through `int 0x80`.

**Identity / process control** — `minios_abi_version()`, `minios_getpid()`,
`minios_get_console()`, `minios_kill(pid)`, `minios_stop(pid)`,
`minios_cont(pid)`, `minios_reboot()`, `minios_halt()`, `minios_theme(dark)`,
`minios_open_win(which)`, `minios_new_console()`.

**Time / scheduling** — `minios_ticks_ms()`, `minios_sleep_ms(ms)`,
`minios_yield()`.

**Process spawning** — `minios_spawn(name)`,
`minios_spawn_args(name, argv, argc)`, `minios_wait(pid, nohang)`, and
`minios_spawn_ex(&req)` with `struct minios_spawn_req` (`name`, `argv`,
`argc`, `console_id`, `pipe_in`, `pipe_out`, `flags`). Spawned `.MEX`,
`.UMP1` and `.BIN` files all work. Set `console_id = -1` to launch a GUI app
with no console window; the desktop icon launcher already does this. At boot a
RAMFS/SaveFS text file `AUTOEXEC.APP` containing one program path (for example
`D:/QUAKE.MEX`) is started the same way, before `AUTOEXEC.PY`. Hold Ctrl during
boot for Safe Mode.

**Filesystem** — `minios_stat(name, &st)` (`size`, `kind`: 1 = MiniFS,
2 = RAMFS) and `minios_readdir(index, &de)` (returns `1` per entry, then `0`).
The normal `<stdio.h>`/`<unistd.h>` stream API also works (`fopen`, `read`,
`write`, `open`, `close`, `unlink`, ...).

**System information** — `minios_sysinfo(&si)` (`ticks`, `uptime_s`,
`free_frames`, `total_frames`, `heap_used`, `tasks`, `last_module_ticks`) and
`minios_task_list(out, max)` returning the number of live tasks
(`pid`, `state`, `pages`, `console`, `name`).

**Pipes (IPC)** — `minios_pipe(op, id, buf, len)` with `id` in `0..3` and
`op` = `MINIOS_PIPE_RESET`, `MINIOS_PIPE_WRITE`, `MINIOS_PIPE_READ`,
`MINIOS_PIPE_CLOSE_WRITE`, `MINIOS_PIPE_CLOSE_READ`. Combine with
`minios_spawn_ex()` (`pipe_out = id`) for producer/consumer pipelines.

**Serial / hardware** — `minios_serial_write(buf, len)`,
`minios_serial_read(buf, max)`, `minios_beep(freq, ms)`, `minios_sync()`,
`minios_getchar_nb()`, `minios_poll_ctrl_c()`.

**Canvas** — `minios_canvas_open(title)`, `minios_canvas_close()`,
`minios_canvas_size(&w, &h)`, `minios_screen_size(&w, &h)`,
`minios_canvas_clear(color)`, `minios_canvas_pixel()`,
`minios_canvas_rect()`, `minios_canvas_line()`, `minios_canvas_box()`,
`minios_canvas_circle(x, y, r, color, fill)`, `minios_canvas_text()`,
`minios_canvas_blit(x, y, w, h, pixels)`, `minios_canvas_batch(on)`,
`minios_canvas_present()`, `minios_canvas_event(&ev)`,
`minios_canvas_capture(flags)`, `minios_canvas_capture_state()`.

`minios_canvas_capture()` takes `MINIOS_CAPTURE_KEYBOARD` (1, route keys to
this canvas) and `MINIOS_CAPTURE_MOUSE` (2, relative-mouse grab). Pass `3` for a
3D game. While the mouse is grabbed the system cursor is hidden, absolute
pointer motion stops, and `MINIOS_EV_MOUSE_MOVE` reports **unclamped screen
deltas** in `x`/`y` (positive `y` is downward) with `MINIOS_MOUSE_RELATIVE` set
in `buttons`; button events carry `0,0`. After an Esc/focus-loss unlock the same
event reports absolute canvas coordinates and **without** that bit, so an app
must key relative mode off `buttons & MINIOS_MOUSE_RELATIVE`, not from its own
assumption. Esc and losing focus release the grab automatically and enqueue a
`MINIOS_EV_CAPTURE_LOST`; focus changes also enqueue `MINIOS_EV_FOCUS`
(`key = 1` gained, `0` lost). `minios_canvas_capture_state()` returns the
current `MINIOS_CAPTURE_*` mask. Grab state is per focused canvas, so only one
window can hold it.

`minios_canvas_config(buf_w, buf_h, min_w, min_h, MINIOS_CANVAS_FULLSCREEN)`
switches the canvas to integer-scaled fullscreen: the kernel picks the largest
integer scale that fits, centers the image, fills the letterbox/pillarbox with
black, and skips the desktop, taskbar and window frame. The app only allocates
and uploads the `buf_w x buf_h` buffer. Mouse events are inverse-mapped to the
logical buffer while the pointer is unlocked; the cursor is still drawn on top.
Losing focus, minimizing or closing the canvas restores the previous window
layout and the normal desktop. A focused fullscreen canvas can be exited by
focusing a console with Alt+Tab or by disabling the flag with another
`minios_canvas_config()` call.

`struct minios_canvas_event` reports `type` (`MINIOS_EV_MOUSE_DOWN`,
`MINIOS_EV_MOUSE_UP`, `MINIOS_EV_MOUSE_MOVE`, `MINIOS_EV_KEY`,
`MINIOS_EV_KEY_UP`, `MINIOS_EV_CAPTURE_LOST`, `MINIOS_EV_FOCUS`,
`MINIOS_EV_CLOSE`, `MINIOS_EV_RESIZE`, `MINIOS_EV_WHEEL`), canvas-relative
`x`/`y`, `buttons`, `key`, `closed`, `width`, `height`. Key events use
`MINIOS_EV_KEY` for press/repeat and `MINIOS_EV_KEY_UP` for release; `buttons`
carries the modifier mask on both. When a canvas loses focus or disables
keyboard capture, the kernel synthesizes `MINIOS_EV_KEY_UP` for every key still
held, so games cannot leave a character running. Modifier keys themselves are
reported as `MINIOS_KEY_SHIFT`, `MINIOS_KEY_CTRL` and `MINIOS_KEY_ALT`, so a
game can implement run/fire/strafe without guessing. Other special keys use
`MINIOS_KEY_*` (`ESC`, arrows, `HOME`, `END`, `DEL`, `PGUP`, `PGDN`).

## Storage and naming constraints

| Resource | Limit |
|---|---|
| Floppy image | exactly `1,474,560` bytes |
| MiniFS (read-only, LBA 328..2559) | `1,142,784` bytes total; ~776 KB free in the stock image |
| SaveFS snapshot (LBA 2560..2819) | 16 files, 129 data sectors = `66,048` bytes |
| RAMFS single file / `uploadb` | `944 KiB` code window (`0x000EC000`) |
| MEX load window | image + BSS `<= 20 MB` (`0x400000..0x1800000`); user stack 256 KiB at `0x1900000`; heap `0x1A00000`..`0x9A00000` (128 MB) |
| Filenames | flat, exactly one extension, `<= 15` uppercase ASCII characters, no directories |
| Shell command line | 127 bytes |

`run` injects the app into a private copy and appends it to the MiniFS
directory, so a test or a demo can never corrupt `MiniOS-C.img`. `DEMO.MEX`
(the `gui_bounce` template) is also packed into the official image; it costs
6,860 bytes and runs from the shell with `demo` or `demo --selftest`.

## Templates

- `templates/cli_sysinfo/main.c` — `argc`/`argv`, ABI and PID, `sysinfo`,
  `task_list`, `stat`, `readdir`, formatted console output, and a
  `[cli_sysinfo] PASS` COM1 marker with `--selftest`.
- `templates/gui_bounce/main.c` — 256-colour interactive "Bounce Demo":
  dithered transparent-edge sprite via `minios_canvas_blit`, double buffering
  via `batch`/`present`, mouse click to move the ball and spawn a ripple,
  `SPACE` to pause, `b` for a beep, `q`/`ESC`/close to exit, and a five-frame
  `[demo-mex] PASS` self-test.

## Verification

`c/tests/sdk_mex_test.py` covers all of the above live in QEMU: build +
inspect, bare-command execution with arguments, the full ABI v1 suite
(sysinfo, task list, stat, readdir, native MEX pipe IPC, `minios_kill`,
canvas blit/capture), binary-safe `uploadb` with `0x1A` bytes, in-guest
`cc --mex` compilation, and clean rejection of an `abi_ver = 99` image with
zero frame leak.
