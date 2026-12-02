; =============================================================================
;  MiniOS 2.0 — Hybrid ISO MBR Bootstrap (LBA 0, 512 bytes)
;  Used when MiniOS-C.iso is written raw (dd / Rufus DD) to a USB stick or HDD
;  and booted under Legacy BIOS / CSM.
;  Loads Stage 1.5 (boot_hybrid15.bin, 4 sectors = 2048 B at LBA 1..4) to
;  0x0000:0x6000 via INT 13h AH=42h and jumps to the MBR entry at 0x0000:0x6004.
; =============================================================================
        BITS 16
        ORG 0x7C00

STAGE15_ADDR    equ 0x6000
STAGE15_SECTORS equ 4            ; 4 * 512 B = 2048 B

        jmp     0x0000:mbr_start

mbr_start:
        cli
        xor     ax, ax
        mov     ds, ax
        mov     es, ax
        mov     ss, ax
        mov     sp, 0x7C00
        sti
        mov     [boot_drive], dl

        mov     cx, 3
.retry:
        push    cx
        mov     si, dap
        mov     byte [si + 0], 16
        mov     byte [si + 1], 0
        mov     word [si + 2], STAGE15_SECTORS
        mov     word [si + 4], STAGE15_ADDR
        mov     word [si + 6], 0
        mov     dword [si + 8], 1
        mov     dword [si + 12], 0
        mov     ah, 0x42
        mov     dl, [boot_drive]
        int     0x13
        pop     cx
        jnc     .loaded
        push    cx
        xor     ah, ah
        mov     dl, [boot_drive]
        int     0x13
        pop     cx
        loop    .retry
        jmp     short fail

.loaded:
        mov     dl, [boot_drive]
        jmp     0x0000:(STAGE15_ADDR + 4)

fail:
        mov     si, msg_err
.p:
        lodsb
        test    al, al
        jz      .halt
        mov     ah, 0x0E
        mov     bx, 0x0007
        int     0x10
        jmp     short .p
.halt:
        cli
        hlt
        jmp     short .halt

boot_drive      db 0
msg_err         db 'MiniOS MBR read error.', 13, 10, 0

        align 4
dap:
        times 16 db 0

        ; Bytes 440..509 are populated by tools/mkiso.py (disk sig + MBR table).
        times 440 - ($ - $$) db 0
        times 70 db 0
        dw 0xAA55
