; =============================================================================
;  MiniOS 2.0 — Hybrid Stage 1.5 Bootloader (2048 bytes, CD-ROM + USB-HDD)
;
;  Dual entry points:
;    +0x0000: El Torito No-Emulation CD-ROM entry (loaded by BIOS to 0x7C00,
;             1 CD block = 4 virtual 512B sectors). Relocates self to 0x6000
;             and reads ISO payloads with 2048B LBA blocks.
;    +0x0004: MBR USB-HDD / HDD entry (loaded by boot_mbr.bin to 0x6000).
;             Reads ISO payloads with 512B LBA sectors (iso_lba * 4).
;
;  Loads kernel.bin -> 0x10000, pack.bin -> 0x70000, stage2.bin -> 0x7E00,
;  streams minifs.bin -> extended RAM (chosen from E820, >= 16 MiB preferred),
;  writes "MRAM" handoff at 0x1820, and transfers control to stage2 (0x7E00).
; =============================================================================
        BITS 16
        ORG 0x6000

STAGE15_BASE    equ 0x6000
STAGE15_SIZE    equ 2048
STAGE2_OFFSET   equ 0x7E00
KERNEL_SEG      equ 0x1000       ; 0x10000 (256 KiB)
PACK_SEG        equ 0x7000       ; 0x70000 (32 KiB)
BOUNCE_SEG      equ 0x5000       ; 0x50000 (8 KiB DMA-safe bounce buffer)
BOUNCE_PHYS     equ 0x00050000
CHUNK_BLOCKS    equ 4            ; 4 * 2048 B = 8 KiB per INT 13h AH=42h call

MEM_MAGIC       equ 0x414D454D   ; "MEMA"
MEM_STATUS_OK   equ 1
MEM_STATUS_TRUNC equ 2
MEM_STATUS_ERR  equ 3

MRAM_ADDR       equ 0x1820
MRAM_MAGIC      equ 0x4D41524D   ; "MRAM"
MRAM_FLAG_NO_FLOPPY equ 1

; --- Entry +0x0000: El Torito (currently executing at physical 0x7C00) -------
entry_cd:
        jmp     short eltorito_entry
        nop
        nop
; --- Entry +0x0004: MBR (already loaded at physical 0x6000) ------------------
entry_mbr:
        jmp     short mbr_entry

eltorito_entry:
        ; Position-independent relocation from 0x07C0:0x0000 -> 0x0000:0x6000.
        ; Preserves DL (BIOS CD-ROM boot drive).
        cli
        xor     ax, ax
        mov     es, ax
        mov     ss, ax
        mov     sp, STAGE15_BASE
        mov     ax, 0x07C0
        mov     ds, ax
        xor     si, si
        mov     di, STAGE15_BASE
        mov     cx, STAGE15_SIZE / 2
        cld
        rep     movsw
        xor     ax, ax
        mov     ds, ax
        mov     al, 1            ; media = CD-ROM (2048B sectors)
        jmp     0x0000:stage15_main

mbr_entry:
        cli
        xor     ax, ax
        mov     ds, ax
        mov     es, ax
        mov     ss, ax
        mov     sp, STAGE15_BASE
        mov     al, 0            ; media = USB-HDD / HDD (512B sectors)
        jmp     0x0000:stage15_main

; -----------------------------------------------------------------------------
stage15_main:
        sti
        mov     [boot_drive], dl
        mov     [is_cdrom], al

        mov     ax, 0x0003       ; 80x25 text mode
        int     0x10
        mov     si, msg_loading
        call    print

        ; Validate MHB1 payload table patched by tools/mkiso.py.
        cmp     dword [mhb1_magic], 0x3142484D  ; "MHB1"
        jne     fail_tbl

        ; Enable A20 (BIOS INT 15h AX=2401h + Fast A20 port 0x92 fallback).
        mov     ax, 0x2401
        int     0x15
        in      al, 0x92
        test    al, 0x02
        jnz     .a20_ok
        or      al, 0x02
        and     al, 0xFE
        out     0x92, al
.a20_ok:

        ; Build E820 / E801 memory map at 0x1800 ("MEMA") + 0x5000 (24B stride).
        call    detect_memory
        call    choose_mram_base
        test    eax, eax
        jz      fail_mem
        mov     [mram_phys_base], eax

        ; 1) Load KERNEL.BIN -> 0x10000 (up to 256 KiB).
        mov     eax, [mhb1_kernel_lba]
        mov     ecx, [mhb1_kernel_bytes]
        add     ecx, 2047
        shr     ecx, 11
        mov     bx, KERNEL_SEG
        call    load_iso_to_seg

        ; 2) Load PACK.BIN -> 0x70000 (32 KiB).
        mov     eax, [mhb1_pack_lba]
        mov     ecx, [mhb1_pack_bytes]
        add     ecx, 2047
        shr     ecx, 11
        mov     bx, PACK_SEG
        call    load_iso_to_seg

        ; 3) Load STAGE2.BIN -> bounce 0x50000 (1 CD block), copy 512 B -> 0x7E00.
        mov     eax, [mhb1_stage2_lba]
        mov     ecx, 1
        mov     bx, BOUNCE_SEG
        call    load_iso_to_seg
        push    ds
        mov     ax, BOUNCE_SEG
        mov     ds, ax
        xor     si, si
        xor     ax, ax
        mov     es, ax
        mov     di, STAGE2_OFFSET
        mov     cx, 256
        cld
        rep     movsw
        pop     ds
        cmp     word [STAGE2_OFFSET + 510], 0xAA55
        jne     fail_s2

        ; 4) Stream MINIFS.BIN -> [mram_phys_base] in 8 KiB chunks.
        mov     eax, [mhb1_minifs_lba]
        mov     [cur_lba], eax
        mov     eax, [mhb1_minifs_bytes]
        add     eax, 2047
        shr     eax, 11
        mov     [rem_blocks], eax
        mov     eax, [mram_phys_base]
        mov     [cur_dst_phys], eax
.fs_loop:
        mov     eax, [rem_blocks]
        test    eax, eax
        jz      .fs_done
        cmp     eax, CHUNK_BLOCKS
        jbe     .fs_cnt_ok
        mov     eax, CHUNK_BLOCKS
.fs_cnt_ok:
        mov     [chunk_cnt], eax
        mov     ecx, eax
        mov     eax, [cur_lba]
        mov     bx, BOUNCE_SEG
        call    read_iso_chunk

        ; Copy chunk_cnt * 2048 B from BOUNCE_PHYS -> [cur_dst_phys].
        mov     ecx, [chunk_cnt]
        shl     ecx, 9           ; * 512 dwords = * 2048 bytes
        mov     esi, BOUNCE_PHYS
        mov     edi, [cur_dst_phys]
        call    copy_to_ext

        mov     eax, [chunk_cnt]
        add     [cur_lba], eax
        sub     [rem_blocks], eax
        shl     eax, 11          ; * 2048 bytes
        add     [cur_dst_phys], eax
        jmp     short .fs_loop
.fs_done:

        ; 5) Populate 20-byte "MRAM" descriptor at 0x00001820.
        xor     ax, ax
        mov     es, ax
        mov     dword [MRAM_ADDR + 0],  MRAM_MAGIC
        mov     eax, [mram_phys_base]
        mov     [MRAM_ADDR + 4], eax
        mov     eax, [mhb1_minifs_bytes]
        mov     [MRAM_ADDR + 8], eax
        mov     eax, [mhb1_minifs_base_lba]
        mov     [MRAM_ADDR + 12], eax
        mov     dword [MRAM_ADDR + 16], MRAM_FLAG_NO_FLOPPY

        ; Transfer control to standard stage2.bin (VBE 2.0 + 32-bit PM).
        jmp     0x0000:STAGE2_OFFSET

        ; Many real 1997-2002 BIOSes verify 0xAA55 at offset 510 even on
        ; El Torito No-Emulation CD boot images.
        times 510 - ($ - $$) db 0
        dw 0xAA55

; -----------------------------------------------------------------------------
; load_iso_to_seg:
;   In: EAX = starting 2048B ISO block, ECX = block count, BX = dest segment
load_iso_to_seg:
        mov     [cur_lba], eax
        mov     [rem_blocks], ecx
        mov     [cur_seg], bx
.loop:
        mov     eax, [rem_blocks]
        test    eax, eax
        jz      .done
        cmp     eax, CHUNK_BLOCKS
        jbe     .ok
        mov     eax, CHUNK_BLOCKS
.ok:
        mov     [chunk_cnt], eax
        mov     ecx, eax
        mov     eax, [cur_lba]
        mov     bx, [cur_seg]
        call    read_iso_chunk
        mov     eax, [chunk_cnt]
        add     [cur_lba], eax
        sub     [rem_blocks], eax
        shl     ax, 7            ; * 128 paragraphs (2048 B / 16)
        add     [cur_seg], ax
        jmp     short .loop
.done:
        ret

; -----------------------------------------------------------------------------
; read_iso_chunk:
;   In: EAX = 2048B ISO block, ECX = blocks (1..CHUNK_BLOCKS), BX = dest seg
;   Reads into BX:0x0000 via INT 13h AH=42h (2048B on CD, 512B*4 on HDD/USB).
read_iso_chunk:
        push    eax
        push    ebx
        push    ecx
        push    edx
        push    si

        mov     [req_lba], eax
        mov     [req_cnt], cx
        mov     [req_seg], bx

        mov     di, 3
.try:
        mov     si, dap
        mov     byte [si + 0], 16
        mov     byte [si + 1], 0
        mov     ax, [req_cnt]
        mov     edx, [req_lba]
        xor     ecx, ecx
        cmp     byte [is_cdrom], 0
        jne     .cd_lba
        shl     ax, 2            ; 4 * 512B sectors per 2048B block
        mov     ecx, edx
        shr     ecx, 30
        shl     edx, 2
.cd_lba:
        mov     [si + 2], ax
        mov     word [si + 4], 0
        mov     ax, [req_seg]
        mov     [si + 6], ax
        mov     [si + 8], edx
        mov     [si + 12], ecx

        mov     ah, 0x42
        mov     dl, [boot_drive]
        int     0x13
        jnc     .ok

        cmp     byte [is_cdrom], 0
        jne     .no_reset
        xor     ah, ah
        mov     dl, [boot_drive]
        int     0x13
.no_reset:
        dec     di
        jnz     .try
        jmp     fail_io
.ok:
        pop     si
        pop     edx
        pop     ecx
        pop     ebx
        pop     eax
        ret

; -----------------------------------------------------------------------------
; copy_to_ext:
;   In: ESI = 32-bit physical src, EDI = 32-bit physical dst, ECX = dword count
;   Briefly enters 16-bit PM with 4 GiB flat DS/ES to copy into extended RAM,
;   restores 64 KiB 16-bit descriptors, and returns cleanly to Real Mode.
copy_to_ext:
        push    eax
        push    ds
        push    es
        pushfd
        cli
        lgdt    [pm_gdt_ptr]
        mov     eax, cr0
        or      eax, 1
        mov     cr0, eax
        jmp     short .pm_on
.pm_on:
        mov     ax, 0x10         ; 4 GiB flat 32-bit data
        mov     ds, ax
        mov     es, ax
        cld
        a32 rep movsd
        mov     ax, 0x18         ; 64 KiB 16-bit real-mode-compatible data
        mov     ds, ax
        mov     es, ax
        mov     eax, cr0
        and     eax, ~1
        mov     cr0, eax
        jmp     short .pm_off
.pm_off:
        xor     ax, ax
        mov     ds, ax
        mov     es, ax
        popfd
        pop     es
        pop     ds
        pop     eax
        ret

; -----------------------------------------------------------------------------
; choose_mram_base:
;   Scans normalized E820 table (0x5000, stride 24, count [0x1808]) for a
;   4K-aligned usable RAM region < 1 GiB able to hold MINIFS.BIN.
;   Pass 1 prefers >= 0x01000000 (16 MiB); Pass 2 falls back to >= 0x00B00000.
;   Out: EAX = chosen physical base (or 0 on failure).
choose_mram_base:
        mov     eax, [mhb1_minifs_bytes]
        add     eax, 4095
        and     eax, ~4095
        mov     [need_bytes], eax

        mov     eax, 0x01000000
        call    .scan_min
        test    eax, eax
        jnz     .ret
        mov     eax, 0x00B00000
        call    .scan_min
.ret:
        ret

; In: EAX = minimum preferred physical base; Out: EAX = base or 0
.scan_min:
        mov     [min_base], eax
        mov     cx, [0x1808]
        test    cx, cx
        jz      .none
        mov     si, 0x5000
.e_loop:
        cmp     dword [si + 16], 1      ; E820 usable RAM (type 1)
        jne     .e_next
        cmp     dword [si + 4], 0       ; base_hi must be 0 (< 4 GiB)
        jne     .e_next
        mov     eax, [si + 0]           ; base_lo
        cmp     eax, 0x40000000         ; must start < 1 GiB
        jae     .e_next

        ; Compute clamped seg_end = min(base + len, 0x40000000).
        mov     edx, 0x40000000
        cmp     dword [si + 12], 0      ; len_hi != 0 -> reaches >= 4 GiB
        jne     .end_ok
        mov     ebx, [si + 8]           ; len_lo
        add     ebx, eax
        jc      .end_ok                 ; wrapped 32-bit -> clamp to 1 GiB
        cmp     ebx, edx
        jae     .end_ok
        mov     edx, ebx
.end_ok:
        ; cand = align4k(max(base_lo, min_base))
        cmp     eax, [min_base]
        jae     .base_ok
        mov     eax, [min_base]
.base_ok:
        add     eax, 4095
        and     eax, ~4095
        cmp     eax, edx
        jae     .e_next
        sub     edx, eax
        cmp     edx, [need_bytes]
        jae     .found
.e_next:
        add     si, 24
        dec     cx
        jnz     .e_loop
.none:
        xor     eax, eax
.found:
        ret

; -----------------------------------------------------------------------------
; Linux-style 20B bounce-buffer E820 + E801 memory detection -> 0x1800 / 0x5000.
detect_memory:
        xor     ax, ax
        mov     es, ax
        cld
        mov     di, 0x1800
        mov     eax, MEM_MAGIC
        stosd
        mov     ax, 1
        stosw
        xor     ax, ax
        stosw
        stosw
        mov     ax, 24
        stosw
        mov     eax, 0x5300
        stosd
        mov     di, 0x4FE0
        xor     eax, eax
        mov     cx, 5
        rep     stosd
        mov     bp, 0x5000
        xor     ebx, ebx
.loop:
        mov     di, 0x4FE0
        mov     eax, 0xE820
        mov     edx, 0x534D4150
        mov     ecx, 20
        push    es
        push    bp
        int     0x15
        pop     bp
        pop     es
        jc      .cf
        cmp     eax, 0x534D4150
        jne     .try_e801
        cmp     ecx, 20
        jb      .try_e801
        mov     si, 0x4FE0
        mov     di, bp
        mov     cx, 5
        rep     movsd
        xor     eax, eax
        stosd
        mov     bp, di
        inc     word [0x1808]
        cmp     word [0x1808], 32
        jae     .truncated
        test    ebx, ebx
        jnz     .loop
        jmp     short .ok_ret
.cf:
        cmp     word [0x1808], 0
        jnz     .ok_ret
        jmp     short .try_e801
.truncated:
        mov     word [0x1806], MEM_STATUS_TRUNC
        ret
.try_e801:
        xor     cx, cx
        xor     dx, dx
        mov     ax, 0xE801
        int     0x15
        jc      .error
        mov     si, cx
        or      si, dx
        jnz     .e801_have
        xchg    ax, cx
        mov     dx, bx
.e801_have:
        mov     si, cx
        or      si, dx
        jz      .error
        mov     di, 0x5000
        push    di
        push    cx
        xor     ax, ax
        mov     cx, 24
        rep     stosw
        pop     cx
        pop     di
        mov     dword [di], 0x00100000
        movzx   eax, cx
        shl     eax, 10
        mov     [di + 8], eax
        mov     byte [di + 16], 1
        mov     ax, 1
        test    dx, dx
        jz      .e801_done
        mov     dword [di + 24], 0x01000000
        movzx   eax, dx
        shl     eax, 16
        mov     [di + 32], eax
        mov     byte [di + 40], 1
        mov     ax, 2
.e801_done:
        mov     [0x1808], ax
.ok_ret:
        mov     word [0x1806], MEM_STATUS_OK
        ret
.error:
        mov     dword [0x1806], MEM_STATUS_ERR
        ret

; -----------------------------------------------------------------------------
print:
        push    ax
        push    bx
.next:
        lodsb
        test    al, al
        jz      .done
        mov     ah, 0x0E
        mov     bx, 0x0007
        int     0x10
        jmp     short .next
.done:
        pop     bx
        pop     ax
        ret

fail_tbl:
        mov     si, msg_tbl
        jmp     short fail_halt
fail_mem:
        mov     si, msg_mem
        jmp     short fail_halt
fail_s2:
        mov     si, msg_s2
        jmp     short fail_halt
fail_io:
        mov     si, msg_io
fail_halt:
        call    print
        cli
        hlt
        jmp     short $

; -----------------------------------------------------------------------------
        align 8
pm_gdt:
        dq      0
        dq      0x00009A000000FFFF      ; 0x08: 16-bit code
        dq      0x00CF92000000FFFF      ; 0x10: 32-bit flat 4 GiB data
        dq      0x000092000000FFFF      ; 0x18: 16-bit 64 KiB data
pm_gdt_end:
pm_gdt_ptr:
        dw      pm_gdt_end - pm_gdt - 1
        dd      pm_gdt

boot_drive      db 0
is_cdrom        db 0
cur_seg         dw 0
req_cnt         dw 0
req_seg         dw 0
req_lba         dd 0
cur_lba         dd 0
rem_blocks      dd 0
chunk_cnt       dd 0
cur_dst_phys    dd 0
mram_phys_base  dd 0
need_bytes      dd 0
min_base        dd 0

        align 4
dap:
        times 16 db 0

msg_loading     db 'Loading MiniOS 2.0 (Hybrid)...', 13, 10, 0
msg_tbl         db 'Hybrid table error.', 13, 10, 0
msg_mem         db 'Hybrid RAM error.', 13, 10, 0
msg_s2          db 'Stage2 signature error.', 13, 10, 0
msg_io          db 'Hybrid disk read error.', 13, 10, 0

; -----------------------------------------------------------------------------
; Fixed-offset MHB1 payload table at offset 0x0780 (patched by tools/mkiso.py).
        times 0x0780 - ($ - $$) db 0
mhb1_magic:             db 'MHB1'
mhb1_kernel_lba:        dd 0
mhb1_kernel_bytes:      dd 0
mhb1_pack_lba:          dd 0
mhb1_pack_bytes:        dd 0
mhb1_stage2_lba:        dd 0
mhb1_stage2_bytes:      dd 0
mhb1_minifs_lba:        dd 0
mhb1_minifs_bytes:      dd 0
mhb1_minifs_base_lba:   dd 584

        times STAGE15_SIZE - ($ - $$) db 0
