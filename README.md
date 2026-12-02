# MiniOS 2.0 — 1.44 MB x86 Hobby OS (Floppy + CD/USB + 64-bit UEFI)

> [!WARNING]
> **This is a 100% AI-generated hobby/entertainment project.**
>
> It is **not** a production operating system, **not** security-audited, and
> **not** suitable for real work, private data, untrusted files, or mission-critical
> hardware. Prefer running it in QEMU, 86Box, or on disposable test machines.
>
> 这是一个纯 AI 生成的娱乐/实验项目，**不要用于生产环境或存放重要数据**。
> 建议在 QEMU、86Box 或无重要数据的测试机上体验。

**MiniOS 2.0** is a 32-bit x86 protected-mode + PAE operating system written from
scratch in C and NASM assembly (100% MIT / permissive). It still fits inside a
single **1.44 MB floppy image** (`MiniOS-C.img`, exact `1,474,560` bytes) while
also building a **3-way bootable hybrid ISO** (`MiniOS-C.iso`, ~3.75 MiB) that
boots on Legacy BIOS CD-ROM, Legacy/CSM USB-HDD, and pure **64-bit UEFI**
machines — with native Ring-3 desktop/shell apps, **FAT32 + VFAT LFN** storage
over **IDE / SATA AHCI / NVMe**, **USB xHCI HID** keyboard & mouse, **MicroPython
v1.24.1**, and a **self-hosted C compiler (`MiniCC`)** that can compile user
programs and even rebuild the MiniOS kernel itself.

---

## Feature & Hardware Matrix

| Subsystem | Status | Highlights |
| --- | :---: | --- |
| **1.44 MB Floppy Boot** | ✅ | Exact `1,474,560` B image (`MiniOS-C.img`), 8237A DMA FDC, A/B atomic SaveFS (`MSV3`), tested on QEMU & 86Box (1998 VS440FX / PIII / Voodoo3) |
| **Hybrid CD-ROM / USB-HDD** | ✅ | Pure-Python Isohybrid `MiniOS-C.iso` (El Torito + MBR) + `"MRAM"` RAM-backed MiniFS (zero floppy required) |
| **Pure 64-bit UEFI** | ✅ | Original 7.5 KiB `BOOTX64.EFI` + 64→32-bit trampoline, GOP `"VBE2"` 64-bit LFB (Above-4G safe), embedded MIT 8×8 font (zero VGA ROM dependency) |
| **Memory & Paging** | ✅ | 32-bit PAE paging (up to 64 GiB physical RAM), 2 MiB shared PAE MMIO window (`0xE2000000`), Linux-style 20 B E820/E801 map, per-task address spaces, 0-frame-leak verified |
| **Graphics & Desktop** | ✅ | 1024×768×32 truecolor VBE/GOP compositor with dirty-rect damage tracking + 320×200 VGA fallback; Ring-3 desktop shell (`FILES.MEX --desktop`) with icon grid, drag-drop, context menus, Properties, themes |
| **Storage (`D:` FAT32)** | ✅ | Unified `blk` layer auto-probing **Legacy ATA IDE** → **NVMe 1.0+** (512 B & 4Kn 4096 B RMW) → **SATA AHCI 1.0+** (LBA48 DMA); full VFAT Long File Names, 256 B paths, 32-slot write-back cache, mirrored `FAT1 == FAT2` |
| **Input** | ✅ | PS/2 keyboard (US/UK/Dvorak/Colemak) & wheel mouse + **USB xHCI 1.0+ HID Boot Protocol** keyboard & mouse (BIOS `USBLEGSUP` handoff, 100 Hz polling, no MSI/IOAPIC required) |
| **Userland & Shell** | ✅ | Ring-3 `SHELL.MEX` (pipes, redirection, quoted LFN Tab completion, job control, `C:`/`D:` drives), native `.MEX` (`UMPZ`-compressed) GUI & CLI apps: Files, Notepad, Paint, Calc, Clock, Settings, UIKit, Top, Games, Bench |
| **Languages & Self-Hosting** | ✅ | Ring-3 **MicroPython v1.24.1** (`MPY.BIN`, shared read-only pages) + original C compiler **MiniCC** (`CC.MEX`) compiling C to `.MEX` on `C:`/`D:` and capable of compiling the unmodified MiniOS kernel (`kernel_minicc_test.py`) |

---

## Quick Start

### 1. Classic 1.44 MB Floppy (QEMU i386)

```bash
qemu-system-i386 \
  -drive "file=MiniOS-C.img,if=floppy,format=raw,readonly=on" \
  -boot a -m 128 -vga std -rtc base=localtime
```

*(Omit `readonly=on` on a disposable copy if you want `sync` to persist RAMFS snapshots to SaveFS.)*

### 2. Legacy BIOS CD-ROM or USB-HDD (No Floppy)

```bash
# CD-ROM (El Torito)
qemu-system-x86_64 -cdrom MiniOS-C.iso -m 256 -vga std -rtc base=localtime

# USB-HDD (Isohybrid MBR)
qemu-system-x86_64 \
  -drive "file=MiniOS-C.iso,if=ide,format=raw,snapshot=on" \
  -m 256 -vga std -rtc base=localtime
```

### 3. Modern 64-bit UEFI (`q35` + OVMF + NVMe / SATA AHCI + USB xHCI)

```bash
# Pure 64-bit UEFI with USB xHCI keyboard & mouse + optional NVMe FAT32 data disk
qemu-system-x86_64 \
  -machine q35 -m 512 \
  -drive "if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd" \
  -drive "id=cd0,file=MiniOS-C.iso,media=cdrom,readonly=on,if=none" \
  -device ide-cd,drive=cd0,bus=ide.0 \
  -device qemu-xhci,id=xhci0 \
  -device usb-kbd,bus=xhci0.0 \
  -device usb-mouse,bus=xhci0.0 \
  -vga std -rtc base=localtime
```

*(Attach `-drive id=nvme0,file=disk.img,format=raw,if=none -device nvme,drive=nvme0,serial=MINIOS` for an NVMe `D:` FAT32 drive, or `-device ide-hd,drive=sata0,bus=ide.1` for ICH9 SATA AHCI.)*

### 4. Real USB Stick / Optical Media

- **Raw USB write / CD burn**: Write `MiniOS-C.iso` directly (`dd` / Rufus DD mode / optical burner) — boots on Legacy CD, Legacy/CSM USB, and 64-bit UEFI.
- **Plain FAT32 UEFI USB**: Copy the contents of `c/build/esp/` (`EFI/BOOT/BOOTX64.EFI` and `MINIOS/*`) to the root of any FAT16/FAT32 USB drive (disable Secure Boot).
- **86Box real-hardware BIOS emulation**: See [docs/86box-testing.zh-CN.md](docs/86box-testing.zh-CN.md) (`python -u c/tests/run_86box.py --profile legacy|modern --media floppy|hdd`).

---

## Disk & Image Layout

### `MiniOS-C.img` (Exact `1,474,560` bytes — 2,880 × 512 B)

| Region | LBA Range | Size / Limit | Notes |
| --- | --- | --- | --- |
| Boot sector | `0` | `512` B | Loads kernel, pack, and stage2 |
| Kernel (`kernel.bin`) | `1..512` | ≤ `262,144` B | Loaded to staging buffer, copied to `0x00300000` |
| Program pack | `513..576` | `32,768` B | Boot-loaded at `0x70000` |
| Stage 2 | `577` | `512` B | E820/E801 map, VBE 1024×768×32 / VGA fallback, PM entry |
| MiniFS | `584..2559` | ~`1.01` MB | Read-only system files (`SHELL.MEX`, `MPY.BIN`, `CC.MEX`, GUI apps) |
| SaveFS A/B (`MSV3`) | `2560..2819` | `133,120` B | Atomic dual-slot RAMFS snapshots with CRC |
| Tail reserved | `2820..2879` | `30,720` B | Reserved |

### `MiniOS-C.iso` (`3,932,160` bytes — 3-Way Hybrid ISO)

Generated by [tools/mkesp.py](tools/mkesp.py) and [tools/mkiso.py](tools/mkiso.py) with zero external ISO/UEFI dependencies:
- **MBR + Stage 1.5 (`boot_mbr.asm` + `boot_hybrid15.asm`)**: Legacy BIOS CD-ROM (El Torito No-Emulation) and Legacy/CSM USB-HDD boot; loads MiniFS into extended RAM (`"MRAM"` at `0x1820`).
- **3.0 MiB FAT16 ESP (`efiboot.img`)**: Embedded both as El Torito Platform `0xEF` boot entry and MBR Partition `0xEF`, containing `EFI/BOOT/BOOTX64.EFI` + `MINIOS/{KERNEL,PACK,MINIFS}.BIN`.

---

## Build

The checked-in `MiniOS-C.img` is bootable as-is. Rebuilding everything (`MiniOS-C.img`, `MiniOS-C.iso`, `BOOTX64.EFI`, `MPY.BIN`, `CC.MEX`, and all `.MEX` apps) requires:

- Python 3 (with `mpy-cross==1.24.1.post3` and `pillow` for tests)
- LLVM/Clang (32-bit `i386-unknown-none-elf` + 64-bit `x86_64-unknown-windows`), `ld.lld` / `lld-link`, `objcopy`, `objdump`
- NASM 2.16 (`tools/nasm-2.16.03/nasm.exe` on Windows or `nasm` on PATH)
- MicroPython v1.24.1 source at `tools/micropython/` (see [NOTICE](NOTICE))

```bash
python c/build_c.py
```

Current measured sizes (checked in CI):

```text
MiniOS-C.img:   1,474,560 B (exact 1.44 MB floppy invariant)
MiniOS-C.iso:   3,932,160 B (3-way Legacy CD + USB-HDD + 64-bit UEFI)
kernel.bin:       133,932 / 262,144 B (128 KiB code headroom)
__bss_end:      0x33e05d / 0x400000
BOOTX64.EFI:        7,680 B (trampoline 218 B)
```

---

## Verification & CI

Every push to `v2-protected-c` runs **12 automated headless QEMU test suites** on GitHub Actions ([.github/workflows/ci.yml](.github/workflows/ci.yml)):

| Suite | Coverage |
| --- | --- |
| `tools/smoke_test.py` | 1024×768 VBE + forced 320×200 VGA fallback, `selftest`, warmed 0-frame-leak |
| `c/tests/gui_damage_test.py` | Compositor dirty-rect damage checks (46 VBE + 46 VGA) |
| `c/tests/shell_mex_test.py` | Ring-3 `SHELL.MEX` pipes, redirects, jobs, builtins |
| `c/tests/tools_mex_test.py` | Native `.MEX` CLI/GUI application suite |
| `c/tests/clock_term_test.py` | RTC clock, scrollback, clipboard |
| `c/tests/fat32_test.py` | Legacy ATA IDE + FAT32 VFAT LFN + 140 KiB I/O + MiniCC on `D:` + cold reboot `FAT1 == FAT2` |
| `c/tests/desktop_gui_test.py` | Ring-3 Desktop layout, drag-drop, context menus, Properties, Paint save to `D:` |
| `c/tests/iso_boot_test.py` | Hybrid ISO Legacy CD-ROM, USB-HDD, and 16 MiB low-RAM fallback (no floppy) |
| `c/tests/uefi_boot_test.py` | 64-bit OVMF UEFI: CD-ROM, USB-HDD, raw ESP, and `q35` 4.5 GiB PAE |
| `c/tests/ahci_test.py` | `q35` + OVMF UEFI + ICH9 SATA AHCI DMA + FAT32 LFN + MiniCC + cold reboot |
| `c/tests/nvme_test.py` | `q35` + OVMF UEFI + NVMe SSD (native 512 B + 4Kn 4096 B RMW) + cold reboot |
| `c/tests/xhci_test.py` | `q35` + OVMF UEFI + `qemu-xhci` USB HID Boot keyboard & mouse driving Shell & GUI |

Additional local suites:
- `python c/tests/kernel_minicc_test.py` — compiles the entire unmodified MiniOS C kernel (including `pci`, `ahci`, `nvme`, `xhci`, `blk`, `fat32`, `gui`, `kernel`) using **MiniCC** and boots it in QEMU (VBE + VGA).
- `python c/tests/run_86box.py` — automated real-hardware BIOS verification in 86Box.

---

## Known Limitations

- No networking or audio drivers yet.
- No USB Mass Storage (BOT) driver yet — USB sticks boot into RAMFS/MRAM, while `D:` mounts internal IDE/AHCI/NVMe FAT32 volumes.
- Timer/IRQ still relies on legacy 8259 PIC / 8254 PIT IRQ0 (modern PIC-less ACPI MADT/LAPIC fallback is deferred to optional Stage 10D).
- Cooperative signal model (see [docs/BACKLOG.md](docs/BACKLOG.md)); single-core execution.
- Hobby project — not hardened for untrusted code or production data.

---

## Documentation

- [Modern Boot & Hardware Roadmap (ZH)](docs/modern-boot-plan.zh-CN.md) — Stage 9A–10C architecture (CD/USB/UEFI/AHCI/NVMe/xHCI)
- [86Box Hardware Testing Guide (ZH)](docs/86box-testing.zh-CN.md) — real-hardware BIOS profiles & `run_86box.py`
- [MiniCC Execution Plan (ZH)](docs/minicc-execution-plan.zh-CN.md) — self-hosted C compiler design & milestones
- [Code Map](docs/CODE_MAP.md) — generated symbol & file index (`python tools/codemap.py`)
- [C Kernel Notes](c/README.md) & [MicroPython User ABI](docs/micropython-user-abi.md)
- [Backlog](docs/BACKLOG.md)

## License

100% MIT / permissive for all MiniOS code. See [LICENSE](LICENSE) and [NOTICE](NOTICE) for third-party attribution (MicroPython, MIT).
