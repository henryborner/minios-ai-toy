; =============================================================================
;  MiniOS 2.0 — Stage 2 VBE 2.0 (1024x768 / 800x600 / 640x480 x 32bpp/8bpp LFB)
;  Loaded by boot.asm from LBA 321 to 0x0000:0x7E00 (outside the
;  0x8000..0xA3FF FDC DMA buffer). Writes a 16-byte video handoff block at
;  0x00000500 ("VBE1" or "VGA1" fallback), enables A20, and enters 32-bit PM.
; =============================================================================
        BITS 16
        ORG 0x7E00

VBE_INFO_ADDR   equ 0x0500       ; 512B VbeInfoBlock (0x0500..0x06FF)
MODE_INFO_ADDR  equ 0x0700       ; 256B ModeInfoBlock (0x0700..0x07FF)
BEST_BUF        equ 0x0800       ; 16B: mode(2), w(2), h(2), pitch(2), phys(4), rank(1), bpp(1)

stage2_start:
        cli
        xor     ax, ax
        mov     ds, ax
        mov     es, ax
        mov     ss, ax
        mov     sp, 0x7C00
        sti

        ; Holding Left/Right Shift at boot forces 320x200 VGA fallback.
        test    byte [0x0417], 0x03
        jnz     vga_fallback
        cmp     byte [force_vga], 0
        jne     vga_fallback

        ; Zero 0x0500..0x081F and request VBE 2.0 controller info.
        cld
        mov     di, VBE_INFO_ADDR
        mov     cx, (512 + 256 + 32) / 2
        rep     stosw

        mov     di, VBE_INFO_ADDR
        mov     dword [di], 0x32454256              ; "VBE2"
        mov     ax, 0x4F00
        int     0x10
        cmp     ax, 0x004F
        jne     vga_fallback
        cmp     dword [di], 0x41534556              ; "VESA"
        jne     vga_fallback

        mov     si, [di + 0x0E]                     ; VideoModePtr offset
        mov     ax, [di + 0x10]                     ; VideoModePtr segment
        mov     dx, si
        or      dx, ax
        jz      vga_fallback
        mov     fs, ax
        mov     bp, MODE_INFO_ADDR

.mode_loop:
        mov     cx, [fs:si]
        cmp     cx, 0xFFFF
        je      .activate_best
        add     si, 2

        push    fs
        push    si
        push    cx
        xor     ax, ax
        mov     di, bp
        mov     cx, 128
        rep     stosw
        pop     cx
        push    cx

        mov     ax, 0x4F01
        mov     di, bp
        int     0x10
        pop     cx
        pop     si
        pop     fs
        cmp     ax, 0x004F
        jne     .mode_loop

        ; Require: mode supported (bit 0) + graphics (bit 4) + LFB (bit 7).
        mov     ax, [bp + 0x00]
        and     ax, 0x0091
        cmp     ax, 0x0091
        jne     .mode_loop

        ; Accept 32bpp (bh=4) or 8bpp (bh=0).
        mov     dl, [bp + 0x19]                     ; BitsPerPixel
        xor     bh, bh
        cmp     dl, 32
        je      .is32
        cmp     dl, 8
        jne     .mode_loop
        jmp     short .chk_phys
.is32:
        cmp     byte [bp + 0x1B], 6                 ; Direct Color
        jne     .mode_loop
        cmp     byte [bp + 0x20], 16                ; XRGB8888 (Red at bit 16)
        jne     .mode_loop
        mov     bh, 4
.chk_phys:
        cmp     word [bp + 0x2A], 0x0010            ; PhysBasePtr >= 1 MiB
        jb      .mode_loop

        ; Rank: 3=1024x768, 2=800x600, 1=640x480 (+4 if 32bpp).
        mov     ax, [bp + 0x12]                     ; width
        mov     dx, [bp + 0x14]                     ; height
        mov     bl, 3
        cmp     ax, 1024
        jne     .chk800
        cmp     dx, 768
        je      .got_rank
        jmp     .mode_loop
.chk800:
        dec     bl
        cmp     ax, 800
        jne     .chk640
        cmp     dx, 600
        je      .got_rank
        jmp     .mode_loop
.chk640:
        dec     bl
        cmp     ax, 640
        jne     .mode_loop
        cmp     dx, 480
        jne     .mode_loop
.got_rank:
        add     bl, bh
        mov     di, BEST_BUF
        cmp     bl, [di + 12]
        jbe     .mode_loop
        mov     [di + 0], cx                        ; mode number
        mov     [di + 2], ax                        ; width
        mov     [di + 4], dx                        ; height
        mov     dx, [bp + 0x10]                     ; BytesPerScanLine
        test    dx, dx
        jnz     .have_pitch
        mov     dx, ax
        test    bh, bh
        jz      .have_pitch
        shl     dx, 2
.have_pitch:
        mov     [di + 6], dx                        ; pitch
        mov     eax, [bp + 0x28]
        mov     [di + 8], eax                       ; PhysBasePtr
        mov     [di + 12], bl                       ; rank
        mov     al, [bp + 0x19]
        mov     [di + 13], al                       ; bpp
        cmp     bl, 7
        jne     .mode_loop

.activate_best:
        mov     di, BEST_BUF
        cmp     byte [di + 12], 0
        je      vga_fallback

        ; Activate best VBE mode with Linear Framebuffer (bit 14 = 0x4000).
        mov     bx, [di + 0]
        or      bx, 0x4000
        mov     ax, 0x4F02
        int     0x10
        cmp     ax, 0x004F
        jne     vga_fallback

        ; Populate 16-byte handoff struct at 0x0500 for the 32-bit kernel.
        mov     si, VBE_INFO_ADDR
        mov     dword [si + 0], 0x31454256          ; "VBE1"
        mov     ax, [di + 2]
        mov     [si + 4], ax                        ; width
        mov     ax, [di + 4]
        mov     [si + 6], ax                        ; height
        mov     ax, [di + 6]
        mov     [si + 8], ax                        ; pitch
        mov     al, [di + 13]
        mov     [si + 10], al                       ; bpp (32 or 8)
        mov     byte [si + 11], 1                   ; vbe_active = 1
        mov     eax, [di + 8]
        mov     [si + 12], eax                      ; PhysBasePtr
        jmp     short enter_pm

vga_fallback:
        mov     ax, 0x0013                          ; Standard VGA 320x200x256
        int     0x10
        mov     si, VBE_INFO_ADDR
        mov     dword [si + 0], 0x31414756          ; "VGA1"
        mov     word  [si + 4], 320
        mov     word  [si + 6], 200
        mov     word  [si + 8], 320
        mov     byte  [si + 10], 8
        mov     byte  [si + 11], 0
        mov     dword [si + 12], 0x000A0000

enter_pm:
        cli
        in      al, 0x92
        or      al, 0x02
        and     al, 0xFE
        out     0x92, al

        lgdt    [gdt_ptr]
        mov     eax, cr0
        or      eax, 1
        mov     cr0, eax
        jmp     0x08:pm_entry

        BITS 32
pm_entry:
        mov     ax, 0x10
        mov     ds, ax
        mov     es, ax
        mov     fs, ax
        mov     gs, ax
        mov     ss, ax
        mov     esp, 0x90000
        jmp     0x10000

        BITS 16
        align 8
gdt_start:
        dq      0
        dq      0x00CF9A000000FFFF     ; flat 32-bit Ring 0 code (0x08)
        dq      0x00CF92000000FFFF     ; flat 32-bit Ring 0 data (0x10)
gdt_end:
gdt_ptr:
        dw      gdt_end - gdt_start - 1
        dd      gdt_start

        times 509 - ($ - $$) db 0
force_vga:
        db      0                      ; patch to 1 to force VGA 320x200 fallback
        dw      0xAA55
