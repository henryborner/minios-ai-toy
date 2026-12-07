; =============================================================================
;  MiniOS 2.0 — UEFI 64-bit Long Mode -> 32-bit Non-Paged Protected Mode Stub
;
;  Assembled as a flat position-independent binary (-f bin) and copied at
;  runtime into an executable EfiLoaderCode page below 0x00070000 (guaranteed
;  identity-mapped, NX=0, and disjoint from PACK 0x70000, stack 0x90000, and
;  KERNEL 0x300000).
;
;  Entry (MS x64 ABI, after ExitBootServices + cli):
;    RCX = 32-bit physical address of struct uefi_tramp_args:
;      +0x00: u32 kernel_src
;      +0x04: u32 kernel_len
;      +0x08: u32 pack_src
;      +0x0C: u32 pack_len
;      +0x10: u32 minifs_src
;      +0x14: u32 minifs_dst
;      +0x18: u32 minifs_len
;      +0x1C: u32 entry_addr (0x00300000)
; =============================================================================
        BITS 64
        ORG 0

tramp_start:
        cli
        mov     rbx, rcx                ; RBX = &uefi_tramp_args (< 640 KiB)

        ; Patch GDT base pointer using RIP-relative addressing and load GDT.
        lea     rax, [rel gdt_start]
        mov     [rel gdt_ptr + 2], rax
        lgdt    [rel gdt_ptr]

        ; Clear CR4.PCIDE (17) before clearing CR0.PG (avoids #GP), and clear
        ; CR4.SMEP (20) / CR4.SMAP (21) since Ring-0 directly accesses user VA.
        ; Intel SDM §4.10.1: clearing CR4.PCIDE while CR3[11:0] != 0 raises #GP,
        ; so switch to PCID 0 first whenever firmware left PCIDE enabled.
        mov     rax, cr4
        test    eax, (1 << 17)
        jz      .no_pcid
        mov     rdx, cr3
        and     rdx, ~0xFFF
        btr     rdx, 63
        mov     cr3, rdx
.no_pcid:
        and     eax, ~((1 << 17) | (1 << 20) | (1 << 21))
        mov     cr4, rax

        ; Far return to 32-bit Compatibility Mode (CS = 0x08: L=0, D=1).
        lea     rax, [rel compat32]
        push    qword 0x08
        push    rax
        o64 retf

        BITS 32
compat32:
        mov     ax, 0x10
        mov     ds, ax
        mov     es, ax
        mov     fs, ax
        mov     gs, ax
        mov     ss, ax
        mov     esp, 0x00090000

        ; Disable 4-level paging (CR0.PG = 0, keep CR0.PE = 1).
        mov     eax, cr0
        and     eax, 0x7FFFFFFF
        or      eax, 0x00000001
        mov     cr0, eax

        ; Disable IA-32e Long Mode (clear IA32_EFER.LME bit 8).
        mov     ecx, 0xC0000080
        rdmsr
        and     eax, ~(1 << 8)
        wrmsr

        ; Clear CR4.PAE (bit 5) and CR4.LA57 (bit 12), flush CR3.
        mov     eax, cr4
        and     eax, ~((1 << 5) | (1 << 12))
        mov     cr4, eax
        xor     eax, eax
        mov     cr3, eax

        ; 1) Copy PACK.BIN -> 0x00070000
        mov     esi, [ebx + 0x08]
        mov     edi, 0x00070000
        mov     ecx, [ebx + 0x0C]
        call    memmove32

        ; 2) Copy KERNEL.BIN -> 0x00300000
        mov     esi, [ebx + 0x00]
        mov     edi, 0x00300000
        mov     ecx, [ebx + 0x04]
        call    memmove32

        ; 3) Copy MINIFS.BIN -> minifs_dst (no-op when src == dst)
        mov     esi, [ebx + 0x10]
        mov     edi, [ebx + 0x14]
        mov     ecx, [ebx + 0x18]
        call    memmove32

        ; Jump directly to MiniOS 32-bit kernel entry (0x00300000).
        mov     eax, [ebx + 0x1C]
        jmp     eax

; Safe overlap-aware 32-bit memmove (ESI=src, EDI=dst, ECX=len)
memmove32:
        test    ecx, ecx
        jz      .done
        cmp     esi, edi
        je      .done
        jb      .backward
        cld
        rep     movsb
        ret
.backward:
        std
        lea     esi, [esi + ecx - 1]
        lea     edi, [edi + ecx - 1]
        rep     movsb
        cld
.done:
        ret

        align 8
gdt_start:
        dq      0
        dq      0x00CF9A000000FFFF      ; 0x08: flat 32-bit Ring 0 code (L=0, D=1)
        dq      0x00CF92000000FFFF      ; 0x10: flat 32-bit Ring 0 data
gdt_end:
gdt_ptr:
        dw      gdt_end - gdt_start - 1
        dq      0                       ; patched at runtime
