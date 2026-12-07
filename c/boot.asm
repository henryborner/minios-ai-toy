; =============================================================================
;  MiniOS C-kernel boot sector (LBA 0)
;  Loads:
;    - 512 sectors (256 KB) kernel from LBA 1..512  -> 0x1000:0x0000 (0x10000)
;    -  64 sectors (32 KB) MPK1   from LBA 513..576 -> 0x7000:0x0000 (0x70000)
;    -   1 sector  (512 B) stage2 from LBA 577      -> 0x0000:0x7E00 (0x07E00)
;  Then transfers control to stage2 for VBE 640x480x8 LFB setup + 32-bit PM.
; =============================================================================
        BITS 16
        ORG 0x7C00

KERNEL_SEG      equ 0x1000       ; ES for 0x10000
KERNEL_SECTORS  equ 512
PACK_SEG        equ 0x7000       ; ES for 0x70000
PACK_SECTORS    equ 64
STAGE2_OFFSET   equ 0x7E00       ; 0x0000:0x7E00 (outside 0x8000 FDC DMA buf)

start:
        cli
        xor     ax, ax
        mov     ds, ax
        mov     es, ax
        mov     ss, ax
        mov     sp, 0x7C00
        sti
        mov     [boot_drive], dl

        mov     ax, 0x0003       ; 80x25 text mode
        int     0x10
        mov     si, msg_loading
        call    print

        mov     dl, [boot_drive]
        xor     ah, ah
        int     0x13
        jc      fail

        ; Kernel: LBA 1..512 (CHS 0/0/2), loaded to 0x10000.
        mov     ax, KERNEL_SEG
        xor     bx, bx
        mov     cx, (0 << 8) | 2
        mov     si, KERNEL_SECTORS
        call    load_sectors

        ; Program pack: LBA 513..576 (CHS 14/0/10), loaded to 0x70000.
        mov     ax, PACK_SEG
        xor     bx, bx
        mov     cx, (14 << 8) | 10
        mov     si, PACK_SECTORS
        call    load_sectors

        ; Stage 2 VBE/PM trampoline: LBA 577 (CHS 16/0/2), loaded to 0x0000:0x7E00.
        xor     ax, ax
        mov     bx, STAGE2_OFFSET
        mov     cx, (16 << 8) | 2
        mov     si, 1
        call    load_sectors

        cmp     word [STAGE2_OFFSET + 510], 0xAA55
        jne     fail
        call    detect_memory
        jmp     0x0000:STAGE2_OFFSET

; -----------------------------------------------------------------------------
; E820 memory map -> 0x5000 (24B normalized stride), header at 0x1800 ("MEMA").
; Follows Linux arch/x86/boot/memory.c: always pass one static 20B bounce
; buffer (0x4FE0) with ECX=20 so BIOSes that assume a constant ES:DI (updating
; only changed fields) or copy ECX raw bytes + step EBX+=ECX (1998 Intel AMI)
; all work cleanly; copy fixed 20B + zero 4B pad per entry. Falls back to E801.
MEM_MAGIC       equ 0x414D454D
MEM_STATUS_OK   equ 1
MEM_STATUS_TRUNC equ 2
MEM_STATUS_ERR  equ 3

detect_memory:
        xor     ax, ax
        mov     es, ax
        cld
        mov     di, 0x1800
        mov     eax, MEM_MAGIC
        stosd                              ; 0x1800 magic ("MEMA")
        mov     ax, 1
        stosw                              ; 0x1804 handoff version
        xor     ax, ax
        stosw                              ; 0x1806 status
        stosw                              ; 0x1808 record count
        mov     ax, 24
        stosw                              ; 0x180A normalized stride
        mov     eax, 0x5300
        stosd                              ; 0x180C buffer end
        mov     di, 0x4FE0                 ; static 20B E820 bounce buffer
        xor     eax, eax
        mov     cx, 5
        rep     stosd
        mov     bp, 0x5000                 ; output table cursor (24B/entry)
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
        mov     si, 0x4FE0                 ; copy fixed 20B + zero 4B pad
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
        jmp     .ok_ret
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
        mov     dword [di], 0x00100000     ; Entry 0: 1 MiB .. 1 MiB + cx KiB
        movzx   eax, cx
        shl     eax, 10
        mov     [di + 8], eax
        mov     byte [di + 16], 1
        mov     ax, 1
        test    dx, dx
        jz      .e801_done
        mov     dword [di + 24], 0x01000000 ; Entry 1: 16 MiB .. 16 MiB + dx*64K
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
        mov     dword [0x1806], MEM_STATUS_ERR ; status=3, count=0
        ret

; -----------------------------------------------------------------------------
; In: AX:BX = destination, CH=cyl, CL=sect, SI = sector count (head starts 0).
load_sectors:
        mov     es, ax
        xor     dh, dh
.loop:
        mov     di, 3
.try:
        push    cx
        push    dx
        mov     dl, [boot_drive]
        mov     ax, 0x0201
        int     0x13
        pop     dx
        pop     cx
        jnc     .ok
        xor     ah, ah
        mov     dl, [boot_drive]
        int     0x13
        dec     di
        jnz     .try
        jmp     fail
.ok:
        add     bx, 512
        jnc     .no_wrap
        mov     ax, es
        add     ax, 0x1000
        mov     es, ax
.no_wrap:
        inc     cl
        cmp     cl, 19
        jb      .next
        mov     cl, 1
        xor     dh, 1
        jnz     .next
        inc     ch
.next:
        dec     si
        jnz     .loop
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
        jmp     .next
.done:
        pop     bx
        pop     ax
        ret

fail:
        mov     si, msg_fail
        call    print
        cli
        hlt
        jmp     $

; -----------------------------------------------------------------------------
boot_drive      db 0
msg_loading     db 'Loading MiniOS 2.0...', 13, 10, 0
msg_fail        db 'Floppy read error.', 13, 10, 0

        times 510 - ($ - $$) db 0
        dw 0xAA55


