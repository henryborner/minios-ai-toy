/* =============================================================================
 *  MiniOS 2.0 — Standalone MIT 64-bit UEFI Bootloader (BOOTX64.EFI)
 *
 *  Loads \MINIOS\KERNEL.BIN, \MINIOS\PACK.BIN, and \MINIOS\MINIFS.BIN from the
 *  boot ESP, configures UEFI GOP (1024x768x32 preferred; centered 1024x768
 *  sub-viewport on native-only 1080p/2K/4K panels), converts GetMemoryMap() to
 *  normalized E820 ("MEMA" at 0x1800, up to 64 entries at 0x5000), writes
 *  "VBE2" (0x0500) and "MRAM" (0x1820), exits Boot Services, and drops from
 *  64-bit Long Mode into the unmodified 32-bit MiniOS kernel at 0x00300000.
 * ============================================================================= */
#include "efi.h"
#include "trampoline_inc.h"

#define FS_LBA              584u
#define MRAM_FLAG_NO_FLOPPY 1u
#define KERNEL_LOAD_ADDR    0x00300000u
#define MAX_E820_ENTRIES    64u

struct vbe2_handoff {
    u8  magic[4];   /* "VBE2" */
    u16 width;
    u16 height;
    u16 pitch;
    u8  bpp;
    u8  flags;
    u32 phys_lo;
    u32 phys_hi;
    u32 reserved;
} __attribute__((packed));

struct mema_handoff {
    u32 magic;      /* "MEMA" = 0x414D454D */
    u16 version;    /* 1 */
    u16 status;     /* 1 = OK, 2 = TRUNC */
    u16 count;
    u16 stride;     /* 24 */
    u32 buf_end;
} __attribute__((packed));

struct e820_entry {
    u64 base;
    u64 length;
    u32 type;
    u32 ext;
} __attribute__((packed));

struct mram_handoff {
    u8  magic[4];   /* "MRAM" */
    u32 phys_base;
    u32 byte_len;
    u32 base_lba;
    u32 flags;
} __attribute__((packed));

struct uefi_tramp_args {
    u32 kernel_src;
    u32 kernel_len;
    u32 pack_src;
    u32 pack_len;
    u32 minifs_src;
    u32 minifs_dst;
    u32 minifs_len;
    u32 entry_addr;
} __attribute__((packed));

static void byte_copy(void *dst, const void *src, u64 len) {
    volatile u8 *d = (volatile u8 *)dst;
    const volatile u8 *s = (const volatile u8 *)src;
    for (u64 i = 0; i < len; i++)
        d[i] = s[i];
}

static void byte_zero(void *dst, u64 len) {
    volatile u8 *d = (volatile u8 *)dst;
    for (u64 i = 0; i < len; i++)
        d[i] = 0;
}

void *memcpy(void *dst, const void *src, u64 len) {
    byte_copy(dst, src, len);
    return dst;
}

void *memset(void *dst, int val, u64 len) {
    volatile u8 *d = (volatile u8 *)dst;
    for (u64 i = 0; i < len; i++)
        d[i] = (u8)val;
    return dst;
}

static inline void outb(u16 port, u8 val) {
    __asm__ __volatile__("outb %0, %1" : : "a"(val), "Nd"(port));
}

static void con_puts(EFI_SYSTEM_TABLE *st, const char *s) {
    u16 buf[128];
    u32 n = 0;
    while (*s) {
        if (*s == '\n') {
            if (n >= 125) {
                buf[n] = 0;
                st->ConOut->OutputString(st->ConOut, buf);
                n = 0;
            }
            buf[n++] = '\r';
        }
        buf[n++] = (u16)(u8)*s++;
        if (n >= 126) {
            buf[n] = 0;
            st->ConOut->OutputString(st->ConOut, buf);
            n = 0;
        }
    }
    if (n) {
        buf[n] = 0;
        st->ConOut->OutputString(st->ConOut, buf);
    }
}

static int load_file_below_1g(EFI_BOOT_SERVICES *bs, EFI_FILE_PROTOCOL *root,
                              const u16 *path, u64 max_bytes,
                              u32 *out_phys, u32 *out_len) {
    EFI_FILE_PROTOCOL *f = NULL;
    if (root->Open(root, &f, path, EFI_FILE_MODE_READ, 0) != EFI_SUCCESS || !f)
        return 0;

    u64 size = 0;
    if (f->SetPosition(f, 0xFFFFFFFFFFFFFFFFULL) != EFI_SUCCESS ||
        f->GetPosition(f, &size) != EFI_SUCCESS ||
        f->SetPosition(f, 0ULL) != EFI_SUCCESS) {
        f->Close(f);
        return 0;
    }
    if (size == 0 || size > max_bytes) {
        f->Close(f);
        return 0;
    }

    u64 pages = (size + 4095ULL) / 4096ULL;
    EFI_PHYSICAL_ADDRESS addr = 0x3FFFFFFFULL;
    if (bs->AllocatePages(AllocateMaxAddress, EfiLoaderData, pages, &addr) != EFI_SUCCESS) {
        f->Close(f);
        return 0;
    }

    u64 done = 0;
    while (done < size) {
        u64 chunk = size - done;
        if (f->Read(f, &chunk, (u8 *)(u64)addr + done) != EFI_SUCCESS || chunk == 0) {
            f->Close(f);
            bs->FreePages(addr, pages);
            return 0;
        }
        done += chunk;
    }
    f->Close(f);
    *out_phys = (u32)addr;
    *out_len = (u32)size;
    return 1;
}

static int gop_is_xrgb32(const EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info) {
    if (info->PixelFormat == PixelBlueGreenRedReserved8BitPerColor)
        return 1;
    if (info->PixelFormat == PixelBitMask &&
        info->PixelInformation.RedMask == 0x00FF0000u &&
        info->PixelInformation.GreenMask == 0x0000FF00u &&
        info->PixelInformation.BlueMask == 0x000000FFu)
        return 1;
    return 0;
}

static int setup_gop(EFI_BOOT_SERVICES *bs, struct vbe2_handoff *v2) {
    EFI_GUID gop_guid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = NULL;
    if (bs->LocateProtocol(&gop_guid, NULL, (void **)&gop) != EFI_SUCCESS || !gop || !gop->Mode)
        return 0;

    u32 best_mode = 0xFFFFFFFFu;
    int best_rank = -1;
    u64 best_area = 0xFFFFFFFFFFFFFFFFULL;

    for (u32 m = 0; m < gop->Mode->MaxMode; m++) {
        u64 isz = 0;
        EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info = NULL;
        if (gop->QueryMode(gop, m, &isz, &info) != EFI_SUCCESS || !info)
            continue;
        if (!gop_is_xrgb32(info))
            continue;
        u32 w = info->HorizontalResolution;
        u32 h = info->VerticalResolution;
        u32 pitch = info->PixelsPerScanLine * 4u;
        if (pitch == 0 || pitch > 65535u)
            continue;

        int rank = -1;
        if (w == 1024u && h == 768u)
            rank = 10;
        else if (w == 1280u && h == 1024u)
            rank = 8;
        else if (w == 800u && h == 600u)
            rank = 7;
        else if (w == 640u && h == 480u)
            rank = 6;
        else if (w >= 1024u && h >= 768u && pitch * 768u <= 14u * 1024u * 1024u)
            rank = 4;  /* native-only 1080p/2K/4K panel -> centered 1024x768 viewport */

        if (rank < 0)
            continue;
        u64 area = (u64)w * (u64)h;
        if (rank > best_rank || (rank == best_rank && area < best_area)) {
            best_rank = rank;
            best_area = area;
            best_mode = m;
        }
    }

    if (best_mode != 0xFFFFFFFFu && best_mode != gop->Mode->Mode)
        (void)gop->SetMode(gop, best_mode);

    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *cur = gop->Mode->Info;
    if (!cur || !gop_is_xrgb32(cur) || gop->Mode->FrameBufferBase < 0x00100000ULL)
        return 0;

    u32 w = cur->HorizontalResolution;
    u32 h = cur->VerticalResolution;
    u32 pitch = cur->PixelsPerScanLine * 4u;
    u64 fb = (u64)gop->Mode->FrameBufferBase;
    if (pitch == 0 || pitch > 65535u)
        return 0;

    /* On native-only high-DPI panels (> 1280x1024), clear border black and
     * center a crisp 1024x768 1:1 sub-viewport so gui.c works unmodified. */
    if (w > 1280u || h > 1024u) {
        if (w < 1024u || h < 768u)
            return 0;
        volatile u32 *px = (volatile u32 *)(u64)fb;
        u64 total_px = (u64)cur->PixelsPerScanLine * (u64)h;
        for (u64 i = 0; i < total_px; i++)
            px[i] = 0u;
        u32 x0 = (w - 1024u) / 2u;
        u32 y0 = (h - 768u) / 2u;
        fb += (u64)y0 * (u64)pitch + (u64)x0 * 4ULL;
        w = 1024u;
        h = 768u;
    }

    v2->magic[0] = 'V';
    v2->magic[1] = 'B';
    v2->magic[2] = 'E';
    v2->magic[3] = '2';
    v2->width = (u16)w;
    v2->height = (u16)h;
    v2->pitch = (u16)pitch;
    v2->bpp = 32u;
    v2->flags = 0u;
    v2->phys_lo = (u32)(fb & 0xFFFFFFFFULL);
    v2->phys_hi = (u32)(fb >> 32);
    v2->reserved = 0u;
    return 1;
}

static u32 uefi_type_to_e820(u32 t) {
    if (t == EfiConventionalMemory ||
        t == EfiBootServicesCode ||
        t == EfiBootServicesData ||
        t == EfiLoaderCode ||
        t == EfiLoaderData)
        return 1u;  /* Usable RAM after ExitBootServices */
    if (t == EfiACPIReclaimMemory)
        return 3u;
    if (t == EfiACPIMemoryNVS)
        return 4u;
    return 2u;      /* Reserved (RuntimeServices, MMIO, etc.) */
}

static u32 build_e820_from_uefi(const u8 *mmap_buf, u64 mmap_size, u64 desc_size,
                                struct e820_entry *out, u32 max_entries,
                                int *out_truncated) {
    u32 count = 0;
    if (out_truncated)
        *out_truncated = 0;
    if (desc_size < sizeof(EFI_MEMORY_DESCRIPTOR))
        return 0;
    for (u64 off = 0; off + desc_size <= mmap_size; off += desc_size) {
        const EFI_MEMORY_DESCRIPTOR *d = (const EFI_MEMORY_DESCRIPTOR *)(mmap_buf + off);
        if (d->NumberOfPages == 0)
            continue;
        u64 base = (u64)d->PhysicalStart;
        u64 len = d->NumberOfPages * 4096ULL;
        u32 type = uefi_type_to_e820(d->Type);

        if (count > 0 && out[count - 1].type == type &&
            out[count - 1].base + out[count - 1].length == base) {
            out[count - 1].length += len;
            continue;
        }
        if (count < max_entries) {
            out[count].base = base;
            out[count].length = len;
            out[count].type = type;
            out[count].ext = 0u;
            count++;
        } else if (out_truncated) {
            *out_truncated = 1;
        }
        /* If the table is full the entry is dropped.  Overwriting a
         * non-usable entry to keep the RAM (which this used to do) is worse:
         * the kernel then has no record of a Reserved/ACPI/MMIO range and may
         * hand those pages to the frame allocator.  Losing some usable RAM
         * only costs memory. */
    }
    return count;
}

/* Ranges the copy destination must never overlap: the kernel and package
 * buffers, the MINIFS source itself (when it is not used in place) and the
 * trampoline page.  Firmware usually reports them as loader/boot-services
 * memory, which uefi_type_to_e820() does not call usable - but a firmware that
 * does call them usable would otherwise let the copy land on its own source. */
struct avoid_range {
    u32 base;
    u32 len;
};

static u32 choose_mram_dst(const struct e820_entry *e820, u32 count,
                           u32 minifs_src, u32 minifs_len,
                           const struct avoid_range *av, int nav) {
    /* Fast path: if UEFI already placed MINIFS.BIN in safe RAM >= 16 MiB & < 1 GiB,
     * use it in-place with zero copy. Exclude minifs_src itself (the last avoid
     * entry when present) so the in-place check can actually succeed. */
    int inplace_ok = 1;
    for (int k = 0; k < nav; k++) {
        if (av[k].base == minifs_src && av[k].len == minifs_len)
            continue;
        u64 a = av[k].base;
        u64 b = a + av[k].len;
        if (av[k].len && (u64)minifs_src < b && a < (u64)minifs_src + (u64)minifs_len) {
            inplace_ok = 0;
            break;
        }
    }
    if (inplace_ok && minifs_src >= 0x01000000u &&
        (u64)minifs_src + (u64)minifs_len <= 0x40000000ULL &&
        (minifs_src & 0xFFFu) == 0u)
        return minifs_src;

    u32 need = (minifs_len + 4095u) & ~4095u;
    for (int pass = 0; pass < 2; pass++) {
        u64 min_base = (pass == 0) ? 0x01000000ULL : 0x00B00000ULL;
        for (u32 i = 0; i < count; i++) {
            if (e820[i].type != 1u || e820[i].base >= 0x40000000ULL)
                continue;
            u64 start = e820[i].base;
            u64 end = start + e820[i].length;
            if (end > 0x40000000ULL)
                end = 0x40000000ULL;
            if (start < min_base)
                start = min_base;
            start = (start + 4095ULL) & ~4095ULL;
            /* Advance past any overlapping avoid range rather than abandoning
             * the entire coalesced E820 RAM region. */
            while (start < end && end - start >= (u64)need) {
                u64 next_start = start;
                for (int k = 0; k < nav; k++) {
                    u64 a = av[k].base;
                    u64 b = a + av[k].len;
                    if (av[k].len && start < b && a < start + (u64)need) {
                        u64 cand = (b + 4095ULL) & ~4095ULL;
                        if (cand > next_start)
                            next_start = cand;
                    }
                }
                if (next_start == start)
                    return (u32)start;
                start = next_start;
            }
        }
    }
    return minifs_src;
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    EFI_BOOT_SERVICES *bs = SystemTable->BootServices;

    /* Disable UEFI 5-minute watchdog timer. */
    (void)bs->SetWatchdogTimer(0, 0, 0, NULL);
    con_puts(SystemTable, "MiniOS 2.0 UEFI Loader (BOOTX64.EFI)...\n");

    /* 1. Open boot volume via LoadedImage -> SimpleFileSystem. */
    EFI_GUID li_guid = EFI_LOADED_IMAGE_PROTOCOL_GUID;
    EFI_LOADED_IMAGE_PROTOCOL *li = NULL;
    if (bs->HandleProtocol(ImageHandle, &li_guid, (void **)&li) != EFI_SUCCESS || !li) {
        con_puts(SystemTable, "ERR: LoadedImage protocol failed\n");
        for (;;) __asm__ __volatile__("hlt");
    }

    EFI_GUID sfs_guid = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *sfs = NULL;
    if (bs->HandleProtocol(li->DeviceHandle, &sfs_guid, (void **)&sfs) != EFI_SUCCESS || !sfs) {
        con_puts(SystemTable, "ERR: SimpleFileSystem protocol failed\n");
        for (;;) __asm__ __volatile__("hlt");
    }

    EFI_FILE_PROTOCOL *root = NULL;
    if (sfs->OpenVolume(sfs, &root) != EFI_SUCCESS || !root) {
        con_puts(SystemTable, "ERR: OpenVolume failed\n");
        for (;;) __asm__ __volatile__("hlt");
    }

    /* 2. Load KERNEL.BIN, PACK.BIN, MINIFS.BIN below 1 GiB. */
    static const u16 path_kernel[] = u"\\MINIOS\\KERNEL.BIN";
    static const u16 path_pack[]   = u"\\MINIOS\\PACK.BIN";
    static const u16 path_minifs[] = u"\\MINIOS\\MINIFS.BIN";

    u32 kernel_src = 0, kernel_len = 0;
    u32 pack_src = 0, pack_len = 0;
    u32 minifs_src = 0, minifs_len = 0;

    if (!load_file_below_1g(bs, root, path_kernel, 262144ULL, &kernel_src, &kernel_len)) {
        con_puts(SystemTable, "ERR: cannot read \\MINIOS\\KERNEL.BIN\n");
        for (;;) __asm__ __volatile__("hlt");
    }
    if (!load_file_below_1g(bs, root, path_pack, 65536ULL, &pack_src, &pack_len)) {
        con_puts(SystemTable, "ERR: cannot read \\MINIOS\\PACK.BIN\n");
        for (;;) __asm__ __volatile__("hlt");
    }
    if (!load_file_below_1g(bs, root, path_minifs, 16ULL * 1024ULL * 1024ULL,
                            &minifs_src, &minifs_len)) {
        con_puts(SystemTable, "ERR: cannot read \\MINIOS\\MINIFS.BIN\n");
        for (;;) __asm__ __volatile__("hlt");
    }
    root->Close(root);

    /* 3. Configure GOP framebuffer ("VBE2"). */
    struct vbe2_handoff v2;
    byte_zero(&v2, sizeof(v2));
    if (!setup_gop(bs, &v2)) {
        con_puts(SystemTable, "ERR: no usable 32bpp GOP mode\n");
        for (;;) __asm__ __volatile__("hlt");
    }

    /* 4. Allocate an executable (< 0x70000, >= 0x8000, NX=0) trampoline page
     *    and 64 KiB GetMemoryMap buffer BEFORE the ExitBootServices loop. */
    EFI_PHYSICAL_ADDRESS tramp_addr = 0x0006E000ULL;
    if (bs->AllocatePages(AllocateMaxAddress, EfiLoaderCode, 1, &tramp_addr) != EFI_SUCCESS ||
        tramp_addr < 0x00008000ULL) {
        tramp_addr = 0x002FE000ULL;
        if (bs->AllocatePages(AllocateMaxAddress, EfiLoaderCode, 1, &tramp_addr) != EFI_SUCCESS ||
            tramp_addr < 0x00008000ULL ||
            (tramp_addr >= 0x00070000ULL && tramp_addr < 0x00090000ULL)) {
            con_puts(SystemTable, "ERR: cannot allocate safe low trampoline page\n");
            for (;;) __asm__ __volatile__("hlt");
        }
    }

    u64 mmap_buf_pages = 16; /* 64 KiB */
    EFI_PHYSICAL_ADDRESS mmap_addr = 0x3FFFFFFFULL;
    if (bs->AllocatePages(AllocateMaxAddress, EfiLoaderData, mmap_buf_pages, &mmap_addr) != EFI_SUCCESS) {
        con_puts(SystemTable, "ERR: cannot allocate memory map buffer\n");
        for (;;) __asm__ __volatile__("hlt");
    }

    /* Copy flat 64->32 trampoline into executable low page. */
    byte_copy((void *)(u64)tramp_addr, uefi_trampoline_bin, sizeof(uefi_trampoline_bin));

    /* 5. Fetch final UEFI MemoryMap and ExitBootServices (retry once if key stale). */
    u64 mmap_size = 0, map_key = 0, desc_size = 0;
    u32 desc_ver = 0;
    int exited = 0;
    for (int attempt = 0; attempt < 5; attempt++) {
        mmap_size = mmap_buf_pages * 4096ULL;
        EFI_STATUS st = bs->GetMemoryMap(&mmap_size, (EFI_MEMORY_DESCRIPTOR *)(u64)mmap_addr,
                                         &map_key, &desc_size, &desc_ver);
        if (st != EFI_SUCCESS)
            continue;
        if (bs->ExitBootServices(ImageHandle, map_key) == EFI_SUCCESS) {
            exited = 1;
            break;
        }
    }
    if (!exited) {
        con_puts(SystemTable, "ERR: ExitBootServices failed\n");
        for (;;) __asm__ __volatile__("hlt");
    }

    /* --- Boot Services are now GONE: no UEFI calls below this line! --- */
    __asm__ __volatile__("cli");

    /* Mask legacy 8259 PICs cleanly until kernel kmain() reprograms them. */
    outb(0x21, 0xFF);
    outb(0xA1, 0xFF);

    /* 6. Build normalized E820 table at 0x5000 and "MEMA" header at 0x1800. */
    struct e820_entry *e820_dst = (struct e820_entry *)0x00005000ULL;
    int e820_trunc = 0;
    u32 e820_n = build_e820_from_uefi((const u8 *)(u64)mmap_addr, mmap_size, desc_size,
                                      e820_dst, MAX_E820_ENTRIES, &e820_trunc);

    volatile struct mema_handoff *mema = (volatile struct mema_handoff *)0x00001800ULL;
    mema->magic   = 0x414D454Du; /* "MEMA" */
    mema->version = 1u;
    mema->status  = (e820_n == 0) ? 3u : (e820_trunc ? 2u : 1u);
    mema->count   = (u16)e820_n;
    mema->stride  = 24u;
    mema->buf_end = 0x5000u + e820_n * 24u;

    /* 7. Write "VBE2" handoff at 0x0500 and "MRAM" handoff at 0x1820. */
    byte_copy((void *)0x00000500ULL, &v2, sizeof(v2));

    struct avoid_range avoid[4];
    int nav = 0;
    avoid[nav].base = kernel_src; avoid[nav].len = kernel_len; nav++;
    avoid[nav].base = pack_src;   avoid[nav].len = pack_len;   nav++;
    avoid[nav].base = minifs_src; avoid[nav].len = minifs_len; nav++;
    avoid[nav].base = (u32)tramp_addr; avoid[nav].len = 0x1000u; nav++;
    u32 minifs_dst = choose_mram_dst(e820_dst, e820_n, minifs_src, minifs_len,
                                     avoid, nav);
    volatile struct mram_handoff *mram = (volatile struct mram_handoff *)0x00001820ULL;
    mram->magic[0]  = 'M';
    mram->magic[1]  = 'R';
    mram->magic[2]  = 'A';
    mram->magic[3]  = 'M';
    mram->phys_base = minifs_dst;
    mram->byte_len  = minifs_len;
    mram->base_lba  = FS_LBA;
    mram->flags     = MRAM_FLAG_NO_FLOPPY;

    /* 8. Place trampoline arguments at tramp_addr + 0x200 and jump! */
    struct uefi_tramp_args *args = (struct uefi_tramp_args *)(u64)(tramp_addr + 0x200ULL);
    args->kernel_src = kernel_src;
    args->kernel_len = kernel_len;
    args->pack_src   = pack_src;
    args->pack_len   = pack_len;
    args->minifs_src = minifs_src;
    args->minifs_dst = minifs_dst;
    args->minifs_len = minifs_len;
    args->entry_addr = KERNEL_LOAD_ADDR;

    void (EFIAPI *tramp_fn)(u64 args_phys) = (void (EFIAPI *)(u64))(u64)tramp_addr;
    tramp_fn((u64)args);

    for (;;)
        __asm__ __volatile__("cli; hlt");
    return EFI_SUCCESS;
}
