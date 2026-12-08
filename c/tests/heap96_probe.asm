; Legacy raw probe: grow the user heap by 96 MiB through SYS_BRK, touch the
; last byte, report over COM1, then exit so the kernel frees every page.
        BITS 32
        ORG 0x400000
start:
        mov     eax, 20             ; SYS_BRK(0) -> current heap base
        xor     ebx, ebx
        int     0x80
        mov     edi, eax

        lea     ebx, [edi + 0x06000000] ; +96 MiB
        mov     eax, 20
        int     0x80
        cmp     eax, ebx
        jne     fail

        mov     byte [edi + 0x05FFFFFF], 0x5A
        cmp     byte [edi + 0x05FFFFFF], 0x5A
        jne     fail

        mov     eax, 28             ; SYS_HW_IO, serial write
        mov     ebx, 1
        mov     ecx, okmsg
        mov     edx, oklen
        int     0x80
        mov     eax, 2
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

okmsg:  db 'HEAP96 PASS', 10
oklen equ $ - okmsg
badmsg: db 'HEAP96 FAIL', 10
badlen equ $ - badmsg
