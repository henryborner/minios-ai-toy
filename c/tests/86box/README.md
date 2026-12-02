# 86Box hardware-compatibility runs

`75354e3` ("Hardware compat (86Box): Linux-style 20B E820/E801 boot, 8237A
DMA ch2 FDC, ATA CHS fallback") was developed against a *modern* 86Box
platform - a 2001 Socket 370 board with an AGP video card - and not against
the QEMU VBE box the rest of the suite uses. Those changes are committed and
pushed, but the throwaway script and screenshots that produced them were
never added to the repository and no longer exist on this machine.

This directory exists so that hardware profile is not lost a second time.

## Why this is not an automated test

86Box 5.3 has no headless mode:

* serial ports can only be routed to a host serial device or a named pipe,
  there is no "write to file" option;
* `screendump` style output does not exist on the command line;
* `-M/--missing` and `-S/--settings` open GUI windows and hang a
  non-interactive run.

So unlike `c/tests/desktop_gui_test.py` (QEMU + HMP, fully headless), a 86Box
run is: launch the VM, let a human or a computer-use agent look at the window,
close it. `run_86box.py` automates the "launch" half.

## Usage

```sh
python c/tests/86box/run_86box.py                 # 2001 VIA Pro133A profile
python c/tests/86box/run_86box.py --dry-run       # just print the config
python c/tests/86box/run_86box.py --profile s370-pro133
python c/tests/86box/run_86box.py --disk          # attach the 619 MB LBA28 D:
```

`MINIOS_86BOX` overrides the 86Box installation directory (default
`E:\windows_old\86box`). The generated `86box.cfg` and log are kept for
inspection.

## Profiles

| profile | machine | chipset | cpu | video |
|---|---|---|---|---|
| `modern-2001` | `cairo5` | VIA Apollo Pro 133A + VT82C686B (MSI MS-6309), Socket 370 | `celeron_mendocino` 500 MHz, 768 MB | `trio3d2x` S3 Trio3D/2X AGP |
| `socket370-via` | `cuv4xls` | VIA Apollo Pro 133A, Socket 370 | `pentium3` 866 MHz, 512 MB | `voodoo3` |
| `s370-pro133` | `s370slm` | VIA Pro 133, Socket 370 | `celeron_mendocino` 433 MHz, 256 MB | `trio3d2x` |

All machine / CPU / video IDs were confirmed present in the installed
86Box 5.3 (build 8200) binary.

## Status

**Verified** (interactive run, 2026-12-02):

* the generated config is accepted - POST reports
  `CPU = Intel(R) Celeron(TM) processor 500 MHz`;
* BIOS setup reports `전체 메모리 767 MB`, i.e. `mem_size = 786432` really
  does give 768 MB, which is what exercises the PAE high-memory path;
* the Samsung/Phoenix BIOS is `08BV.100BS16.2176`, and `trio3d2x` is accepted
  as the video card.

**Not verified - blocked**: the image is not presented as a bootable floppy.
POST reports `Floppy configuration error - device disabled`, pressing F1
gives `Operating System not found`, and the BIOS falls through to ROM BASIC.
This happens on `cairo5` *and* on `vpc2007`, so it is a config problem in
this launcher, not a machine-specific MiniOS bug.

Things already ruled out:

* `fdd_01_image_path` - accepted, still not bootable;
* `fdd_01_fn` (the `hdd_01_fn` style key, currently used) - accepted, still
  not bootable;
* `-I 0:<path>` on the command line - 86Box writes this to `fdd_04_fn`,
  a drive index that does not exist;
* hand-writing `[Storage controllers]` (`fdc = fdc_at`, `hdc_1 = ide_pci`) -
  this is what produces the "device disabled" POST message, so the section
  is now omitted and the chipset defaults are used.

Next step: mount the image once through the guest's own `介质 (Media) ->
软盘` menu, reboot with Ctrl+Alt+Del, let MiniOS boot, then exit 86Box
*cleanly* (not `Stop-Process`) and diff the `86box.cfg` it writes - that
gives the exact key 86Box itself uses for an inserted floppy.

Note: killing 86Box with `Stop-Process -Force` means it never writes the
`.nvr` (CMOS) file, so every run starts from a default CMOS with a checksum
error. Exit through the window once to persist it.
