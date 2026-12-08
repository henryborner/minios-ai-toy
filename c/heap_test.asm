; Grow the heap by 32 KiB from wherever the kernel placed it, write/read it,
; then shrink back to the original brk.
        BITS 32
        ORG 0x400000
start:
        mov     eax, 20
        xor     ebx, ebx
        int     0x80                ; current brk -> eax
        mov     edi, eax            ; keep the original heap base

        lea     ebx, [eax + 0x8000]
        mov     eax, 20
        int     0x80
        cmp     eax, ebx
        jne     fail

        mov     byte [edi + 0x800], 'H'
        mov     byte [edi + 0x801], 'I'
        cmp     byte [edi + 0x800], 'H'
        jne     fail
        cmp     byte [edi + 0x801], 'I'
        jne     fail

        mov     eax, 4
        mov     ebx, ok
        mov     ecx, ok_end - ok
        int     0x80

        mov     eax, 20
        mov     ebx, edi
        int     0x80
        mov     eax, 2
        int     0x80

fail:
        mov     eax, 4
        mov     ebx, bad
        mov     ecx, bad_end - bad
        int     0x80
        mov     eax, 2
        int     0x80

ok:     db 'brk: heap mapped, written and read.', 10
ok_end:
bad:    db 'brk heap test FAILED.', 10
bad_end:
