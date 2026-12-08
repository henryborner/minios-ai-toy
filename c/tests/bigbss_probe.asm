; 3 MiB-image + 10 MiB-BSS UMP1 probe.  The image is mostly zeroes (and is
; UMPZ-compressed by bigbss_test.py); only image_size is staged.  BSS starts
; at 0x700000 and ends at 0x1100000.  Verifies the BSS is mapped, initially
; zero, writable, reports over COM1, then exits cleanly.
        BITS 32
        ORG 0x400000
        times 24 db 0
start:
        cmp     byte [0x700000], 0
        jne     fail
        cmp     byte [0x10FFFFF], 0
        jne     fail
        mov     byte [0x700000], 0xA5
        mov     byte [0x10FFFFF], 0xA5
        cmp     byte [0x700000], 0xA5
        jne     fail
        cmp     byte [0x10FFFFF], 0xA5
        jne     fail

        mov     eax, 28                 ; SYS_HW_IO
        mov     ebx, 1                  ; serial write
        mov     ecx, okmsg
        mov     edx, oklen
        int     0x80
        mov     eax, 2                  ; SYS_EXIT
        xor     ebx, ebx
        int     0x80

fail:
        mov     eax, 28
        mov     ebx, 1
        mov     ecx, badmsg
        mov     edx, badlen
        int     0x80
        mov     eax, 2
        mov     ebx, 1
        int     0x80

okmsg:  db 'BIGBSS10 PASS', 10
oklen equ $ - okmsg
badmsg: db 'BIGBSS10 FAIL', 10
badlen equ $ - badmsg
        times 0x300000 - ($ - $$) db 0
