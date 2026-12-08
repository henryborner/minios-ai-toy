/* MiniOS 2.0 FAT32 read/write filesystem driver over ATA/IDE PIO.
 * 100% original MIT code. Supports MBR/superfloppy volumes and 8.3 directories.
 */
#include "fat32.h"
#include "blk.h"
#include "gui.h"

extern void *kernel_alloc_pages_zero(unsigned int pages);

#define CACHE_SLOTS 32u

struct fat32_state {
    int blk_idx;
    u8 mounted;
    u8 nfats;
    u8 fsinfo_dirty;
    u32 spc;
    u32 clus_bytes;
    u32 disk_secs;
    u32 part_lba;
    u32 fat_lba;
    u32 data_lba;
    u32 fat_sz;
    u32 root_clus;
    u32 total_clus;
    u32 fsinfo_lba;
    u32 free_clus;
    u32 next_free;
    char label[16];
    u8 *cache;
    u32 cache_lba[CACHE_SLOTS];
    u32 cache_age[CACHE_SLOTS];
    u8 cache_valid[CACHE_SLOTS];
    u8 cache_dirty[CACHE_SLOTS];
    u32 cache_tick;
};

static struct fat32_state f32_vols[FAT32_MAX_VOLS];
static struct fat32_state *cur_vol = &f32_vols[0];
#define f32 (*cur_vol)

#define F32_ENOENT  2
#define F32_EIO     5
#define F32_EACCES  13
#define F32_EEXIST  17
#define F32_EXDEV   18
#define F32_ENODEV  19
#define F32_EISDIR  21
#define F32_EINVAL  22
#define F32_ENOSPC  28

#define FAT_ERR 0xFFFFFFFFu

static int f32_errno;

/* Sparse cluster-chain index for backward/random reads.  Quake's PAK loader
 * jumps all over a 44 MB file; without checkpoints every backward seek walked
 * the FAT chain from cluster 0.  The cache is global because only one large
 * file is hot at a time; keyed by volume + first cluster + size. */
#define FAT32_CKPT_N 32u
struct fat32_ckpt_cache {
    u32 first_clus;
    u32 size;
    u32 idx[FAT32_CKPT_N];
    u32 clus[FAT32_CKPT_N];
    u8 n;
    u8 vol;
    u8 valid;
};
static struct fat32_ckpt_cache f32_ckpt;

int fat32_last_errno(void) {
    return f32_errno;
}

/* Scratch buffers are file-scope so the small kernel stack stays safe. */
static char s_lfn[261];
static char s_comp[256];
static char s_prev[256];
static char s_dst_comp[256];
static char s_old_name[260];
static char s_canon[256];
static char s_ubase[256];
static char s_uext[256];

static const u8 k_lfn_off[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };

static u16 rd16(const u8 *p) {
    return (u16)p[0] | ((u16)p[1] << 8);
}

static u32 rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void wr16(u8 *p, u16 v) {
    p[0] = (u8)(v & 0xFFu);
    p[1] = (u8)(v >> 8);
}

static void wr32(u8 *p, u32 v) {
    p[0] = (u8)(v & 0xFFu);
    p[1] = (u8)((v >> 8) & 0xFFu);
    p[2] = (u8)((v >> 16) & 0xFFu);
    p[3] = (u8)((v >> 24) & 0xFFu);
}

static void zero_bytes(void *dst, u32 n) {
    u8 *d = (u8 *)dst;
    for (u32 i = 0; i < n; i++)
        d[i] = 0;
}

static void copy_bytes(void *dst, const void *src, u32 n) {
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    for (u32 i = 0; i < n; i++)
        d[i] = s[i];
}

static int eq_bytes(const void *a, const void *b, u32 n) {
    const u8 *x = (const u8 *)a;
    const u8 *y = (const u8 *)b;
    for (u32 i = 0; i < n; i++) {
        if (x[i] != y[i])
            return 0;
    }
    return 1;
}

static u32 sec_pick_slot(u32 lba, int *out_hit) {
    u32 victim = 0u;
    u32 best_age = 0xFFFFFFFFu;
    for (u32 i = 0; i < CACHE_SLOTS; i++) {
        if (f32.cache_valid[i] && f32.cache_lba[i] == lba) {
            if (out_hit)
                *out_hit = 1;
            return i;
        }
        if (!f32.cache_valid[i]) {
            victim = i;
            best_age = 0u;
        } else if (f32.cache_age[i] < best_age) {
            victim = i;
            best_age = f32.cache_age[i];
        }
    }
    if (out_hit)
        *out_hit = 0;
    return victim;
}

static int sec_flush_slot(u32 idx) {
    if (idx < CACHE_SLOTS && f32.cache_valid[idx] && f32.cache_dirty[idx]) {
        if (!blk_dev_write_sector(f32.blk_idx, f32.cache_lba[idx], f32.cache + idx * 512u))
            return 0;
        f32.cache_dirty[idx] = 0u;
    }
    return 1;
}

static int sec_flush_all(void) {
    for (u32 i = 0; i < CACHE_SLOTS; i++) {
        if (!sec_flush_slot(i))
            return 0;
    }
    return 1;
}

static int sec_sync_range(u32 lba, u32 count, int invalidate) {
    u32 end = lba + count;
    for (u32 i = 0; i < CACHE_SLOTS; i++) {
        if (f32.cache_valid[i] && f32.cache_lba[i] >= lba && f32.cache_lba[i] < end) {
            if (!invalidate) {
                if (!sec_flush_slot(i))
                    return 0;
            } else {
                f32.cache_dirty[i] = 0u;
                f32.cache_valid[i] = 0u;
            }
        }
    }
    return 1;
}

static u8 *sec_read(u32 lba) {
    if (!f32.cache || lba >= f32.disk_secs)
        return 0;
    int hit = 0;
    u32 s = sec_pick_slot(lba, &hit);
    if (hit) {
        f32.cache_age[s] = ++f32.cache_tick;
        return f32.cache + s * 512u;
    }
    if (!sec_flush_slot(s))
        return 0;
    f32.cache_valid[s] = 0u;
    u8 *buf = f32.cache + s * 512u;
    if (!blk_dev_read_sector(f32.blk_idx, lba, buf))
        return 0;
    f32.cache_valid[s] = 1u;
    f32.cache_dirty[s] = 0u;
    f32.cache_lba[s] = lba;
    f32.cache_age[s] = ++f32.cache_tick;
    return buf;
}

static u8 *sec_prep_zero(u32 lba) {
    if (!f32.cache || lba >= f32.disk_secs)
        return 0;
    int hit = 0;
    u32 s = sec_pick_slot(lba, &hit);
    if (!hit && !sec_flush_slot(s))
        return 0;
    f32.cache_valid[s] = 1u;
    f32.cache_dirty[s] = 0u;
    f32.cache_lba[s] = lba;
    f32.cache_age[s] = ++f32.cache_tick;
    u8 *buf = f32.cache + s * 512u;
    zero_bytes(buf, 512u);
    return buf;
}

static int sec_commit(const u8 *slot_ptr) {
    if (!f32.cache || !slot_ptr)
        return 0;
    u32 idx = (u32)(slot_ptr - f32.cache) / 512u;
    if (idx >= CACHE_SLOTS || !f32.cache_valid[idx])
        return 0;
    f32.cache_age[idx] = ++f32.cache_tick;
    f32.cache_dirty[idx] = 1u;
    return 1;
}

static int sec_write_zero(u32 lba) {
    u8 *buf = sec_prep_zero(lba);
    if (!buf)
        return 0;
    return sec_commit(buf);
}

static int fat_valid_clus(u32 c) {
    return c >= 2u && c < f32.total_clus + 2u;
}

static u32 clus_to_lba(u32 c) {
    return f32.data_lba + (c - 2u) * f32.spc;
}

static u32 fat_get(u32 clus) {
    if (!fat_valid_clus(clus))
        return 0x0FFFFFFFu;
    u32 sec_idx = clus >> 7;
    u32 in_sec = (clus & 127u) << 2;
    const u8 *s = sec_read(f32.fat_lba + sec_idx);
    if (!s) {
        f32_errno = F32_EIO;
        return FAT_ERR;
    }
    return rd32(s + in_sec) & 0x0FFFFFFFu;
}

static int fat_set(u32 clus, u32 val) {
    if (!fat_valid_clus(clus))
        return 0;
    u32 sec_idx = clus >> 7;
    u32 in_sec = (clus & 127u) << 2;
    for (u32 f = 0; f < f32.nfats; f++) {
        u8 *s = sec_read(f32.fat_lba + f * f32.fat_sz + sec_idx);
        if (!s)
            return 0;
        u32 old = rd32(s + in_sec);
        wr32(s + in_sec, (old & 0xF0000000u) | (val & 0x0FFFFFFFu));
        if (!sec_commit(s))
            return 0;
    }
    return 1;
}

static u32 fat_alloc(u32 prev_clus) {
    f32_ckpt.valid = 0;
    u32 hint = fat_valid_clus(f32.next_free) ? f32.next_free : 2u;
    for (u32 i = 0; i < f32.total_clus; i++) {
        u32 c = 2u + ((hint - 2u + i) % f32.total_clus);
        u32 fe = fat_get(c);
        if (fe == FAT_ERR)
            return 0u;
        if (fe == 0u) {
            if (!fat_set(c, 0x0FFFFFFFu))
                return 0u;
            if (fat_valid_clus(prev_clus)) {
                if (!fat_set(prev_clus, c)) {
                    (void)fat_set(c, 0u);
                    return 0u;
                }
            }
            f32.next_free = (c + 1u < f32.total_clus + 2u) ? (c + 1u) : 2u;
            if (f32.free_clus != 0xFFFFFFFFu && f32.free_clus > 0u)
                f32.free_clus--;
            f32.fsinfo_dirty = 1u;
            return c;
        }
    }
    if (f32.free_clus == 0u)
        f32_errno = F32_ENOSPC;
    return 0u;
}

static int fat_free_chain(u32 start) {
    f32_ckpt.valid = 0;
    u32 c = start;
    u32 steps = 0u;
    while (fat_valid_clus(c) && steps < f32.total_clus) {
        u32 nxt = fat_get(c);
        if (nxt == FAT_ERR)
            return 0;
        if (nxt == 0u)
            break;
        if (!fat_set(c, 0u))
            return 0;
        if (f32.free_clus != 0xFFFFFFFFu && f32.free_clus < f32.total_clus)
            f32.free_clus++;
        if (c < f32.next_free || !fat_valid_clus(f32.next_free))
            f32.next_free = c;
        f32.fsinfo_dirty = 1u;
        steps++;
        if (nxt >= 0x0FFFFFF8u)
            break;
        c = nxt;
    }
    return 1;
}

static void dos_datetime(u16 *out_date, u16 *out_time) {
    struct kernel_rtc rtc;
    kernel_rtc_read(&rtc);
    u32 y = rtc.year;
    if (y < 1980u)
        y = 1980u;
    if (y > 2107u)
        y = 2107u;
    *out_date = (u16)(((y - 1980u) << 9) |
                      ((u32)(rtc.month & 15u) << 5) |
                      (u32)(rtc.day & 31u));
    *out_time = (u16)(((u32)(rtc.hour & 31u) << 11) |
                      ((u32)(rtc.minute & 63u) << 5) |
                      ((u32)(rtc.second & 63u) >> 1));
}

static u8 lfn_checksum(const u8 name11[11]) {
    u8 sum = 0u;
    for (int i = 0; i < 11; i++)
        sum = (u8)(((sum & 1u) ? 0x80u : 0u) + (sum >> 1) + name11[i]);
    return sum;
}

static int valid_83_char(u8 c) {
    if (c < 0x21u || c > 0x7Eu)
        return 0;
    static const char bad[] = "\"*/:<>?\\|+,;=[]";
    for (int i = 0; bad[i]; i++) {
        if ((char)c == bad[i])
            return 0;
    }
    return 1;
}

static char up_ascii(char c) {
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    return c;
}

static u32 str_len_u32(const char *s) {
    u32 n = 0u;
    while (s && s[n])
        n++;
    return n;
}

static void copy_str_cap(char *dst, u32 cap, const char *src) {
    if (!dst || cap == 0u)
        return;
    u32 i = 0u;
    while (i + 1u < cap && src && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static int valid_lfn_name(const char *comp) {
    if (!comp)
        return 0;
    u32 n = str_len_u32(comp);
    if (n == 0u || n > FAT32_NAME_MAX)
        return 0;
    if (n == 1u && comp[0] == '.')
        return 0;
    if (n == 2u && comp[0] == '.' && comp[1] == '.')
        return 0;
    if (comp[n - 1u] == '.' || comp[n - 1u] == ' ')
        return 0;

    static const char bad[] = "\\/:*?\"<>|";
    int only_dots_spaces = 1;
    for (u32 i = 0u; i < n; i++) {
        u8 c = (u8)comp[i];
        if (c < 0x20u || c == 0x7Fu || c >= 0x80u)
            return 0;
        for (int j = 0; bad[j]; j++) {
            if ((char)c == bad[j])
                return 0;
        }
        if (c != '.' && c != ' ')
            only_dots_spaces = 0;
    }
    if (only_dots_spaces)
        return 0;
    return 1;
}

static int lfn_name_eq(const char *a, const char *b) {
    if (!a || !b)
        return 0;
    u32 i = 0u;
    while (a[i] && b[i]) {
        if (up_ascii(a[i]) != up_ascii(b[i]))
            return 0;
        i++;
    }
    return a[i] == 0 && b[i] == 0;
}

static int str_eq_exact(const char *a, const char *b) {
    if (!a || !b)
        return 0;
    u32 i = 0u;
    while (a[i] && b[i]) {
        if (a[i] != b[i])
            return 0;
        i++;
    }
    return a[i] == 0 && b[i] == 0;
}

static int name_is_pure_83(const char *comp, u8 out11[11]) {
    if (!comp || !comp[0])
        return 0;
    u32 n = str_len_u32(comp);
    if (n > 12u)
        return 0;

    u32 b = 0u, e = 0u;
    int seen_dot = 0;
    for (u32 i = 0u; i < n; i++) {
        char ch = comp[i];
        if (ch >= 'a' && ch <= 'z')
            return 0;
        if (ch == ' ')
            return 0;
        if (ch == '.') {
            if (seen_dot || b == 0u)
                return 0;
            seen_dot = 1;
            continue;
        }
        if (!valid_83_char((u8)ch))
            return 0;
        if (!seen_dot) {
            if (b >= 8u)
                return 0;
            out11[b++] = (u8)ch;
        } else {
            if (e >= 3u)
                return 0;
            out11[8u + e++] = (u8)ch;
        }
    }
    if (b == 0u)
        return 0;
    if (seen_dot && e == 0u)
        return 0;
    if (n > 0u && comp[n - 1u] == '.')
        return 0;
    for (u32 i = b; i < 8u; i++)
        out11[i] = ' ';
    for (u32 i = e; i < 3u; i++)
        out11[8u + i] = ' ';
    return 1;
}

static int dir_short83_exists(u32 dir_clus, const u8 name11[11]) {
    u32 c = dir_clus;
    u32 steps = 0u;
    while (fat_valid_clus(c) && steps < f32.total_clus) {
        u32 base = clus_to_lba(c);
        for (u32 s = 0; s < f32.spc; s++) {
            const u8 *sec = sec_read(base + s);
            if (!sec)
                return 0;
            for (u32 off = 0u; off < 512u; off += 32u) {
                const u8 *de = sec + off;
                if (de[0] == 0u)
                    return 0;
                if (de[0] == 0xE5u)
                    continue;
                if (de[11] == 0x0Fu || (de[11] & 0x08u))
                    continue;
                if (eq_bytes(de, name11, 11u))
                    return 1;
            }
        }
        c = fat_get(c);
        if (c == FAT_ERR) {
            f32_errno = F32_EIO;
            return 0;
        }
        steps++;
    }
    return 0;
}

static int make_unique_short83(u32 dir_clus, const char *comp, u8 out11[11]) {
    u32 n = str_len_u32(comp);
    u32 dot = 0xFFFFFFFFu;
    for (u32 i = 1u; i + 1u < n; i++) {
        if (comp[i] == '.')
            dot = i;
    }

    u32 bl = 0u, el = 0u;
    u32 limit = (dot != 0xFFFFFFFFu) ? dot : n;
    for (u32 i = 0u; i < limit; i++) {
        char ch = comp[i];
        if (ch == ' ' || ch == '.')
            continue;
        char upc = up_ascii(ch);
        if (!valid_83_char((u8)upc))
            upc = '_';
        if (bl < 255u)
            s_ubase[bl++] = upc;
    }
    if (bl == 0u) {
        s_ubase[0] = 'F';
        s_ubase[1] = 'I';
        s_ubase[2] = 'L';
        s_ubase[3] = 'E';
        bl = 4u;
    }
    if (dot != 0xFFFFFFFFu) {
        for (u32 i = dot + 1u; i < n && el < 3u; i++) {
            char ch = comp[i];
            if (ch == ' ' || ch == '.')
                continue;
            char upc = up_ascii(ch);
            if (!valid_83_char((u8)upc))
                upc = '_';
            s_uext[el++] = upc;
        }
    }

    for (u32 nn = 1u; nn <= 999999u; nn++) {
        char rev[8];
        char tail[8];
        u32 v = nn;
        int rl = 0;
        while (v > 0u && rl < 7) {
            rev[rl++] = (char)('0' + (v % 10u));
            v /= 10u;
        }
        tail[0] = '~';
        int tl = 1;
        for (int i = rl - 1; i >= 0; i--)
            tail[tl++] = rev[i];
        if ((u32)tl >= 8u)
            continue;
        u32 keep = 8u - (u32)tl;
        if (keep > bl)
            keep = bl;
        for (u32 i = 0u; i < 11u; i++)
            out11[i] = ' ';
        for (u32 i = 0u; i < keep; i++)
            out11[i] = (u8)s_ubase[i];
        for (int i = 0; i < tl; i++)
            out11[keep + (u32)i] = (u8)tail[i];
        for (u32 i = 0u; i < el; i++)
            out11[8u + i] = (u8)s_uext[i];
        if (!dir_short83_exists(dir_clus, out11))
            return 1;
    }
    return 0;
}

static void name_from_83(const u8 in11[11], char out16[16]) {
    int bl = 8;
    while (bl > 0 && in11[bl - 1] == ' ')
        bl--;
    int el = 3;
    while (el > 0 && in11[8 + el - 1] == ' ')
        el--;
    int p = 0;
    for (int i = 0; i < bl; i++)
        out16[p++] = (char)in11[i];
    if (el > 0) {
        out16[p++] = '.';
        for (int i = 0; i < el; i++)
            out16[p++] = (char)in11[8 + i];
    }
    out16[p] = 0;
}

static void extract_label11(const u8 *src11, char dst[16]) {
    int n = 11;
    while (n > 0 && (src11[n - 1] == ' ' || src11[n - 1] == 0))
        n--;
    for (int i = 0; i < n; i++)
        dst[i] = (char)src11[i];
    dst[n] = 0;
}

static int try_mount_vbr(u32 lba) {
    const u8 *b = sec_read(lba);
    if (!b || b[510] != 0x55u || b[511] != 0xAAu)
        return 0;
    u16 bps = rd16(b + 11);
    u8 spc = b[13];
    u16 rsvd = rd16(b + 14);
    u8 nfats = b[16];
    u16 root_cnt = rd16(b + 17);
    u16 tot16 = rd16(b + 19);
    u16 fat16 = rd16(b + 22);
    u32 tot32 = rd32(b + 32);
    u32 fat32 = rd32(b + 36);
    u32 root_clus = rd32(b + 44);
    u16 fsinfo_sec = rd16(b + 48);

    if (bps != 512u || spc == 0u || spc > 128u || (spc & (spc - 1u)) != 0u)
        return 0;
    if (rsvd == 0u || (nfats != 1u && nfats != 2u))
        return 0;
    if (root_cnt != 0u || tot16 != 0u || fat16 != 0u || fat32 == 0u)
        return 0;
    if (fat32 > 0x01FFFFFFu)
        return 0;
    u32 data_off = (u32)rsvd + (u32)nfats * fat32;
    if (tot32 <= data_off || tot32 > f32.disk_secs || lba > f32.disk_secs - tot32)
        return 0;
    u32 total_clus = (tot32 - data_off) / (u32)spc;
    if (total_clus < 16u || total_clus > 0x0FFFFFF5u ||
        fat32 * 128u < total_clus + 2u)
        return 0;
    if (root_clus < 2u || root_clus >= total_clus + 2u)
        return 0;

    f32.mounted = 1u;
    f32.nfats = nfats;
    f32.spc = spc;
    f32.clus_bytes = (u32)spc * 512u;
    f32.part_lba = lba;
    f32.fat_lba = lba + (u32)rsvd;
    f32.data_lba = lba + data_off;
    f32.fat_sz = fat32;
    f32.root_clus = root_clus;
    f32.total_clus = total_clus;
    f32.fsinfo_lba = 0u;
    f32.free_clus = 0xFFFFFFFFu;
    f32.next_free = 2u;
    f32.fsinfo_dirty = 0u;

    extract_label11(b + 71, f32.label);
    if (eq_bytes(f32.label, "NO NAME", 7) && f32.label[7] == 0)
        f32.label[0] = 0;

    if (fsinfo_sec > 0u && fsinfo_sec < rsvd) {
        const u8 *fi = sec_read(lba + (u32)fsinfo_sec);
        if (fi && rd32(fi) == 0x41615252u &&
            rd32(fi + 484) == 0x61417272u &&
            rd32(fi + 508) == 0xAA550000u) {
            f32.fsinfo_lba = lba + (u32)fsinfo_sec;
            f32.free_clus = rd32(fi + 488);
            f32.next_free = rd32(fi + 492);
        }
    }

    if (f32.free_clus == 0xFFFFFFFFu || f32.free_clus > f32.total_clus ||
        !fat_valid_clus(f32.next_free)) {
        u32 fc = 0u;
        u32 nf = 0u;
        for (u32 c = 2u; c < f32.total_clus + 2u; c++) {
            u32 nxt = fat_get(c);
            if (nxt == FAT_ERR) {
                f32_errno = F32_EIO;
                f32.mounted = 0u;
                return 0;
            }
            if (nxt == 0u) {
                fc++;
                if (!nf)
                    nf = c;
            }
        }
        f32.free_clus = fc;
        f32.next_free = nf ? nf : 2u;
    }

    if (!f32.label[0]) {
        const u8 *rs = sec_read(clus_to_lba(f32.root_clus));
        if (rs) {
            for (u32 off = 0u; off < 512u; off += 32u) {
                const u8 *de = rs + off;
                if (de[0] == 0u)
                    break;
                if (de[0] == 0xE5u || de[11] == 0x0Fu)
                    continue;
                if (de[11] & 0x08u) {
                    extract_label11(de, f32.label);
                    break;
                }
            }
        }
    }
    return 1;
}

int fat32_mount_at(int vol_idx, int blk_idx) {
    if (vol_idx < 0 || vol_idx >= FAT32_MAX_VOLS)
        return 0;
    f32_ckpt.valid = 0;
    cur_vol = &f32_vols[vol_idx];
    struct blk_info bi;
    blk_dev_get_info(blk_idx, &bi);
    f32.blk_idx = blk_idx;
    f32.mounted = 0u;
    if (!bi.present)
        return 0;

    if (!f32.cache) {
        f32.cache = (u8 *)kernel_alloc_pages_zero(4u);
        if (!f32.cache)
            return 0;
    }
    for (u32 i = 0; i < CACHE_SLOTS; i++) {
        f32.cache_valid[i] = 0u;
        f32.cache_dirty[i] = 0u;
        f32.cache_age[i] = 0u;
    }
    f32.cache_tick = 0u;
    f32.disk_secs = bi.sectors;

    if (try_mount_vbr(0u))
        return 1;

    const u8 *mbr = sec_read(0u);
    if (!mbr || mbr[510] != 0x55u || mbr[511] != 0xAAu)
        return 0;

    u8 ptype[4];
    u32 plba[4];
    for (int i = 0; i < 4; i++) {
        const u8 *pe = mbr + 446 + i * 16;
        ptype[i] = pe[4];
        plba[i] = rd32(pe + 8);
    }
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < 4; i++) {
            if (!ptype[i] || plba[i] == 0u)
                continue;
            int is_fat32_type = (ptype[i] == 0x0Bu || ptype[i] == 0x0Cu);
            if ((pass == 0 && is_fat32_type) || (pass == 1 && !is_fat32_type)) {
                if (try_mount_vbr(plba[i]))
                    return 1;
            }
        }
    }
    return 0;
}

int fat32_mount(void) {
    int bi = blk_current();
    if (bi < 0)
        bi = 0;
    return fat32_mount_at(0, bi);
}

int fat32_vol_mounted(int vol_idx) {
    if (vol_idx < 0 || vol_idx >= FAT32_MAX_VOLS)
        return 0;
    return f32_vols[vol_idx].mounted ? 1 : 0;
}

int fat32_vol_blk_index(int vol_idx) {
    if (vol_idx < 0 || vol_idx >= FAT32_MAX_VOLS || !f32_vols[vol_idx].mounted)
        return -1;
    return f32_vols[vol_idx].blk_idx;
}

int fat32_mounted(void) {
    for (int i = 0; i < FAT32_MAX_VOLS; i++) {
        if (f32_vols[i].mounted)
            return 1;
    }
    return 0;
}

static int flush_cur_vol(void) {
    if (!f32.mounted)
        return 1;
    if (f32.fsinfo_dirty && f32.fsinfo_lba) {
        u8 *fi = sec_read(f32.fsinfo_lba);
        if (!fi) {
            { extern void serial_puts(const char *s); serial_puts("[fat32] flush: fsinfo read failed\r\n"); }
            return 0;
        }
        wr32(fi + 488, f32.free_clus);
        wr32(fi + 492, f32.next_free);
        if (!sec_commit(fi)) {
            { extern void serial_puts(const char *s); serial_puts("[fat32] flush: fsinfo write failed\r\n"); }
            return 0;
        }
        f32.fsinfo_dirty = 0u;
    }
    if (!sec_flush_all()) {
        { extern void serial_puts(const char *s); serial_puts("[fat32] flush: cached sector write failed\r\n"); }
        return 0;
    }
    if (!blk_dev_flush(f32.blk_idx)) {
        /* Naming the volume matters: a flush that fails on one disk used to
         * poison operations on another. */
        extern void serial_puts(const char *s);
        const char *p = "[fat32] flush: device flush failed on volume ";
        char msg[56];
        int n = 0;
        while (*p && n < 50)
            msg[n++] = *p++;
        msg[n++] = (char)('D' + (int)(cur_vol - &f32_vols[0]));
        msg[n++] = '\r';
        msg[n++] = '\n';
        msg[n] = 0;
        serial_puts(msg);
        return 0;
    }
    return 1;
}

int fat32_flush(void) {
    /* Flush every mounted volume.  cur_vol is process-global, so put it back
     * where it was: callers that keep using the filesystem after a flush
     * would otherwise be silently retargeted at the last mounted volume. */
    struct fat32_state *saved = cur_vol;
    int any = 0;
    int ok = 1;
    for (int i = 0; i < FAT32_MAX_VOLS; i++) {
        if (!f32_vols[i].mounted)
            continue;
        any = 1;
        cur_vol = &f32_vols[i];
        if (!flush_cur_vol())
            ok = 0;
    }
    cur_vol = saved;
    return (any && ok) ? 1 : 0;
}

static u32 fat32_clus_to_kb(u32 clus, u32 spc) {
    if (spc >= 2u) {
        u32 kb_per_clus = spc >> 1u;
        if (clus > 0xFFFFFFFFu / kb_per_clus)
            return 0xFFFFFFFFu;
        return clus * kb_per_clus;
    }
    return clus >> 1u;
}

int fat32_statfs_vol(int vol_idx, struct fat32_statfs *out) {
    if (vol_idx < 0 || vol_idx >= FAT32_MAX_VOLS || !out)
        return -1;
    cur_vol = &f32_vols[vol_idx];
    if (!f32.mounted)
        return -1;
    out->total_kb = fat32_clus_to_kb(f32.total_clus, f32.spc);
    out->free_kb = (f32.free_clus != 0xFFFFFFFFu)
                       ? fat32_clus_to_kb(f32.free_clus, f32.spc)
                       : 0u;
    out->cluster_bytes = f32.clus_bytes;
    copy_bytes(out->label, f32.label, 16u);
    return 0;
}

int fat32_statfs(struct fat32_statfs *out) {
    return fat32_statfs_vol(0, out);
}

struct dir_loc {
    u8 is_root;
    u8 is_dir;
    u8 attr;
    u32 parent_clus;
    u32 first_clus;
    u32 size;
    u32 dir_lba;
    u16 dir_off;
};

static u32 de_first_clus(const u8 de[32]) {
    return ((u32)rd16(de + 20) << 16) | (u32)rd16(de + 26);
}

static void de_set_clus(u8 de[32], u32 clus) {
    wr16(de + 20, (u16)(clus >> 16));
    wr16(de + 26, (u16)(clus & 0xFFFFu));
}

static void de_set_mtime(u8 de[32], u16 date, u16 time) {
    wr16(de + 18, date); /* last access date */
    wr16(de + 22, time);
    wr16(de + 24, date);
}

static int dir_find(u32 dir_clus, const char *want_name, u8 out_de[32],
                    u32 *out_lba, u16 *out_off, char *out_name, u32 out_cap) {
    u32 c = dir_clus;
    u32 steps = 0u;
    int lfn_valid = 0;
    u8 lfn_expect = 0u;
    u8 lfn_sum = 0u;

    if (!want_name)
        return 0;

    while (fat_valid_clus(c) && steps < f32.total_clus) {
        u32 base = clus_to_lba(c);
        for (u32 s = 0; s < f32.spc; s++) {
            const u8 *sec = sec_read(base + s);
            if (!sec)
                return 0;
            for (u32 off = 0u; off < 512u; off += 32u) {
                const u8 *de = sec + off;
                if (de[0] == 0x00u)
                    return 0;
                if (de[0] == 0xE5u) {
                    lfn_valid = 0;
                    continue;
                }
                if (de[11] == 0x0Fu) {
                    if (de[12] != 0u || rd16(de + 26) != 0u) {
                        lfn_valid = 0;
                        continue;
                    }
                    u8 ord = (u8)(de[0] & 0x1Fu);
                    if (ord < 1u || ord > 20u) {
                        lfn_valid = 0;
                        continue;
                    }
                    if (de[0] & 0x40u) {
                        lfn_valid = 1;
                        lfn_expect = ord;
                        lfn_sum = de[13];
                        zero_bytes(s_lfn, sizeof(s_lfn));
                    } else if (!lfn_valid || ord != lfn_expect ||
                               de[13] != lfn_sum) {
                        lfn_valid = 0;
                        continue;
                    }
                    for (u32 j = 0u; j < 13u; j++) {
                        u16 ch = rd16(de + k_lfn_off[j]);
                        char cc;
                        if (ch == 0x0000u || ch == 0xFFFFu)
                            cc = 0;
                        else if (ch < 0x80u)
                            cc = (char)ch;
                        else
                            cc = '?';
                        s_lfn[(u32)(ord - 1u) * 13u + j] = cc;
                    }
                    lfn_expect--;
                    continue;
                }
                if (de[11] & 0x08u) {
                    lfn_valid = 0;
                    continue;
                }

                int has_lfn = (lfn_valid && lfn_expect == 0u &&
                               lfn_sum == lfn_checksum(de) && s_lfn[0] != 0);
                lfn_valid = 0;

                char short_name[16];
                name_from_83(de, short_name);
                if ((has_lfn && lfn_name_eq(s_lfn, want_name)) ||
                    lfn_name_eq(short_name, want_name)) {
                    if (out_de)
                        copy_bytes(out_de, de, 32u);
                    if (out_lba)
                        *out_lba = base + s;
                    if (out_off)
                        *out_off = (u16)off;
                    if (out_name && out_cap)
                        copy_str_cap(out_name, out_cap,
                                     has_lfn ? s_lfn : short_name);
                    return 1;
                }
            }
        }
        c = fat_get(c);
        if (c == FAT_ERR) {
            f32_errno = F32_EIO;
            return 0;
        }
        steps++;
    }
    return 0;
}

static int dir_delete_slot(u32 dir_clus, u32 target_lba, u16 target_off,
                           const u8 name11[11]) {
    u32 hist_lba[20];
    u16 hist_off[20];
    u8 hist_lfn[20];
    u8 hist_sum[20];
    u8 hist_ord[20];
    u32 hcnt = 0u;
    u8 want_sum = lfn_checksum(name11);

    u32 c = dir_clus;
    u32 steps = 0u;
    int found = 0;
    while (!found && fat_valid_clus(c) && steps < f32.total_clus) {
        u32 base = clus_to_lba(c);
        for (u32 s = 0; !found && s < f32.spc; s++) {
            u32 lba = base + s;
            const u8 *sec = sec_read(lba);
            if (!sec)
                return 0;
            for (u32 off = 0u; off < 512u; off += 32u) {
                const u8 *de = sec + off;
                if (lba == target_lba && off == target_off) {
                    found = 1;
                    break;
                }
                if (de[0] == 0u)
                    return 0;
                u32 slot = hcnt % 20u;
                hist_lba[slot] = lba;
                hist_off[slot] = (u16)off;
                hist_lfn[slot] = (de[0] != 0xE5u && de[11] == 0x0Fu &&
                                  de[12] == 0u && rd16(de + 26) == 0u)
                                     ? 1u
                                     : 0u;
                hist_sum[slot] = de[13];
                hist_ord[slot] = de[0];
                hcnt++;
            }
        }
        c = fat_get(c);
        if (c == FAT_ERR) {
            f32_errno = F32_EIO;
            return 0;
        }
        steps++;
    }
    if (!found)
        return 0;

    u8 *tsec = sec_read(target_lba);
    if (!tsec)
        return 0;
    tsec[target_off] = 0xE5u;
    if (!sec_commit(tsec))
        return 0;

    u32 back = (hcnt < 20u) ? hcnt : 20u;
    for (u32 i = 0; i < back; i++) {
        u32 slot = (hcnt - 1u - i) % 20u;
        if (!hist_lfn[slot] || hist_sum[slot] != want_sum ||
            (u8)(hist_ord[slot] & 0x1Fu) != (u8)(i + 1u))
            break;
        u8 *lsec = sec_read(hist_lba[slot]);
        if (!lsec)
            return 0;
        lsec[hist_off[slot]] = 0xE5u;
        if (!sec_commit(lsec))
            return 0;
        if (hist_ord[slot] & 0x40u)
            break;
    }
    return 1;
}

static int dir_alloc_slots(u32 dir_clus, u32 count, u32 out_lba[21],
                           u16 out_off[21]) {
    if (count == 0u || count > 21u)
        return 0;
    u32 c = dir_clus;
    u32 last = dir_clus;
    u32 steps = 0u;
    u32 run = 0u;

    while (fat_valid_clus(c) && steps < f32.total_clus) {
        u32 base = clus_to_lba(c);
        for (u32 s = 0; s < f32.spc; s++) {
            const u8 *sec = sec_read(base + s);
            if (!sec)
                return 0;
            for (u32 off = 0u; off < 512u; off += 32u) {
                u8 mark = sec[off];
                if (mark == 0u || mark == 0xE5u) {
                    out_lba[run] = base + s;
                    out_off[run] = (u16)off;
                    run++;
                    if (run == count)
                        return 1;
                } else {
                    run = 0u;
                }
            }
        }
        last = c;
        u32 nxt = fat_get(c);
        if (nxt == FAT_ERR) {
            f32_errno = F32_EIO;
            return 0;
        }
        steps++;
        if (!fat_valid_clus(nxt)) {
            if (steps * f32.clus_bytes >= 65536u * 32u)
                return 0;
            u32 nc = fat_alloc(last);
            if (!nc)
                return 0;
            u32 nb = clus_to_lba(nc);
            for (u32 s = 0; s < f32.spc; s++) {
                if (!sec_write_zero(nb + s)) {
                    (void)fat_set(last, 0x0FFFFFFFu);
                    (void)fat_free_chain(nc);
                    return 0;
                }
            }
            c = nc;
        } else {
            c = nxt;
        }
    }
    return 0;
}

static int dir_write_entry(u32 dir_clus, const char *comp, const u8 de_meta[32],
                           u32 *out_83_lba, u16 *out_83_off) {
    if (!comp || !de_meta || !valid_lfn_name(comp))
        return 0;

    u8 short11[11];
    u32 nlen = str_len_u32(comp);
    int needs_lfn = !name_is_pure_83(comp, short11);
    if (needs_lfn) {
        if (!make_unique_short83(dir_clus, comp, short11))
            return 0;
    }

    u32 lfn_cnt = needs_lfn ? (nlen + 12u) / 13u : 0u;
    u32 slots = lfn_cnt + 1u;
    u32 lba[21];
    u16 off[21];
    if (!dir_alloc_slots(dir_clus, slots, lba, off))
        return 0;

    for (u32 idx = 0u; idx < lfn_cnt; idx++) {
        u32 ord = lfn_cnt - idx;
        u8 lde[32];
        zero_bytes(lde, 32u);
        lde[0] = (u8)(ord | (idx == 0u ? 0x40u : 0u));
        lde[11] = 0x0Fu;
        lde[12] = 0u;
        lde[13] = lfn_checksum(short11);
        wr16(lde + 26, 0u);
        for (u32 j = 0u; j < 13u; j++) {
            u32 ci = (ord - 1u) * 13u + j;
            u16 ch;
            if (ci < nlen)
                ch = (u16)(u8)comp[ci];
            else if (ci == nlen)
                ch = 0x0000u;
            else
                ch = 0xFFFFu;
            wr16(lde + k_lfn_off[j], ch);
        }
        u8 *sec = sec_read(lba[idx]);
        if (!sec)
            return 0;
        copy_bytes(sec + off[idx], lde, 32u);
        if (!sec_commit(sec))
            return 0;
    }

    u8 de[32];
    copy_bytes(de, de_meta, 32u);
    copy_bytes(de, short11, 11u);
    u8 *sec = sec_read(lba[lfn_cnt]);
    if (!sec)
        return 0;
    copy_bytes(sec + off[lfn_cnt], de, 32u);
    if (!sec_commit(sec))
        return 0;

    if (out_83_lba)
        *out_83_lba = lba[lfn_cnt];
    if (out_83_off)
        *out_83_off = off[lfn_cnt];
    return 1;
}

static int dir_is_empty(u32 dir_clus) {
    u32 c = dir_clus;
    u32 steps = 0u;
    while (fat_valid_clus(c) && steps < f32.total_clus) {
        u32 base = clus_to_lba(c);
        for (u32 s = 0; s < f32.spc; s++) {
            const u8 *sec = sec_read(base + s);
            if (!sec)
                return 0;
            for (u32 off = 0u; off < 512u; off += 32u) {
                const u8 *de = sec + off;
                if (de[0] == 0u)
                    return 1;
                if (de[0] == 0xE5u || de[11] == 0x0Fu || (de[11] & 0x08u))
                    continue;
                if (de[0] == '.' && de[1] == ' ' && de[2] == ' ')
                    continue;
                if (de[0] == '.' && de[1] == '.' && de[2] == ' ')
                    continue;
                return 0;
            }
        }
        c = fat_get(c);
        if (c == FAT_ERR) {
            f32_errno = F32_EIO;
            return 0;
        }
        steps++;
    }
    return 1;
}

static int vol_from_path(const char *p) {
    if (!p || !p[0] || p[1] != ':')
        return -1;
    char c = p[0];
    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    if (c >= 'D' && c <= (char)('D' + FAT32_MAX_VOLS - 1))
        return (int)(c - 'D');
    return -1;
}

static int select_vol_for_path(const char *path) {
    int v = vol_from_path(path);
    if (v < 0)
        v = 0;
    if (v >= FAT32_MAX_VOLS) {
        f32_errno = F32_ENODEV;
        return -1;
    }
    cur_vol = &f32_vols[v];
    if (!f32.mounted) {
        f32_errno = F32_ENODEV;
        return -1;
    }
    return v;
}

static const char *strip_hd_prefix(const char *p) {
    if (!p)
        return 0;
    if (vol_from_path(p) >= 0)
        p += 2;
    while (*p == '/' || *p == '\\')
        p++;
    return p;
}

static int next_comp(const char **pp, char out[256]) {
    const char *p = *pp;
    while (*p == '/' || *p == '\\')
        p++;
    if (!*p) {
        *pp = p;
        return 0;
    }
    int n = 0;
    while (*p && *p != '/' && *p != '\\') {
        if (n >= 255)
            return -1;
        out[n++] = *p++;
    }
    out[n] = 0;
    *pp = p;
    return 1;
}

static int resolve_path_ex(const char *path, struct dir_loc *out,
                           char *out_name, u32 out_cap) {
    if (!f32.mounted || !path || !out)
        return 0;
    const char *p = strip_hd_prefix(path);
    u32 stack[32];
    int depth = 0;
    stack[0] = f32.root_clus;

    zero_bytes(out, sizeof(*out));
    out->is_root = 1u;
    out->is_dir = 1u;
    out->first_clus = f32.root_clus;
    if (out_name && out_cap)
        out_name[0] = 0;

    int have_name = 0;
    s_canon[0] = 0;
    int got;
    while ((got = next_comp(&p, s_comp)) > 0) {
        if (s_comp[0] == '.' && s_comp[1] == 0) {
            if (!out->is_dir)
                return 0;
            have_name = 0;
            continue;
        }
        if (s_comp[0] == '.' && s_comp[1] == '.' && s_comp[2] == 0) {
            have_name = 0;
            if (!out->is_dir)
                return 0;
            if (depth > 0)
                depth--;
            zero_bytes(out, sizeof(*out));
            out->is_root = (depth == 0) ? 1u : 0u;
            out->is_dir = 1u;
            out->first_clus = stack[depth];
            continue;
        }
        if (!out->is_dir)
            return 0;
        if (!valid_lfn_name(s_comp))
            return 0;

        u8 de[32];
        u32 dlba = 0u;
        u16 doff = 0u;
        if (!dir_find(stack[depth], s_comp, de, &dlba, &doff, s_canon,
                      sizeof(s_canon)))
            return 0;
        have_name = 1;

        u32 fc = de_first_clus(de);
        u8 is_dir = (de[11] & 0x10u) ? 1u : 0u;
        if (is_dir && fc < 2u)
            fc = f32.root_clus;

        out->parent_clus = stack[depth];
        out->is_root = 0u;
        out->is_dir = is_dir;
        out->attr = de[11];
        out->first_clus = fc;
        out->size = rd32(de + 28);
        out->dir_lba = dlba;
        out->dir_off = doff;

        if (is_dir) {
            if (depth + 1 >= 32)
                return 0;
            stack[++depth] = fc;
        }
    }
    if (got < 0)
        return 0;
    if (out_name && out_cap) {
        if (have_name)
            copy_str_cap(out_name, out_cap, s_canon);
        else
            out_name[0] = 0;
    }
    return 1;
}

static int resolve_path(const char *path, struct dir_loc *out) {
    return resolve_path_ex(path, out, 0, 0u);
}

static int resolve_parent(const char *path, u32 *out_parent, char out_comp[256],
                          u32 depth_stack[32], int *out_depth) {
    if (!f32.mounted || !path)
        return 0;
    const char *p = strip_hd_prefix(path);
    u32 stack[32];
    int depth = 0;
    stack[0] = f32.root_clus;
    int is_dir = 1;

    int has_prev = 0;
    int got;
    while ((got = next_comp(&p, s_comp)) > 0) {
        if (has_prev) {
            if (s_prev[0] == '.' && s_prev[1] == 0) {
                /* stay */
            } else if (s_prev[0] == '.' && s_prev[1] == '.' && s_prev[2] == 0) {
                if (!is_dir)
                    return 0;
                if (depth > 0)
                    depth--;
            } else {
                if (!is_dir)
                    return 0;
                if (!valid_lfn_name(s_prev))
                    return 0;
                u8 de[32];
                if (!dir_find(stack[depth], s_prev, de, 0, 0, 0, 0))
                    return 0;
                if (!(de[11] & 0x10u))
                    return 0;
                u32 fc = de_first_clus(de);
                if (fc < 2u)
                    fc = f32.root_clus;
                if (depth + 1 >= 32)
                    return 0;
                stack[++depth] = fc;
                is_dir = 1;
            }
        }
        copy_str_cap(s_prev, sizeof(s_prev), s_comp);
        has_prev = 1;
    }
    if (got < 0 || !has_prev || !is_dir)
        return 0;
    if (s_prev[0] == '.' && s_prev[1] == 0)
        return 0;
    if (s_prev[0] == '.' && s_prev[1] == '.' && s_prev[2] == 0)
        return 0;
    if (!valid_lfn_name(s_prev))
        return 0;
    copy_str_cap(out_comp, 256u, s_prev);
    *out_parent = stack[depth];
    if (depth_stack && out_depth) {
        for (int i = 0; i <= depth; i++)
            depth_stack[i] = stack[i];
        *out_depth = depth;
    }
    return 1;
}

static int sync_dirent(const struct fat32_file *f) {
    u8 *sec = sec_read(f->dir_lba);
    if (!sec)
        return 0;
    u8 *de = sec + f->dir_off;
    u16 dt, tm;
    dos_datetime(&dt, &tm);
    de_set_clus(de, f->first_clus);
    wr32(de + 28, f->size);
    de_set_mtime(de, dt, tm);
    return sec_commit(sec);
}

static int ckpt_match(const struct fat32_file *f) {
    return f32_ckpt.valid && f32_ckpt.first_clus == f->first_clus &&
           f32_ckpt.size == f->size && f32_ckpt.vol == f->vol;
}

/* Record (index, cluster) every stride clusters.  Built lazily on the first
 * backward seek and then reused; one full chain walk replaces thousands of
 * per-seek walks.  Corrupt/short chains simply leave fewer checkpoints. */
static int ckpt_build(struct fat32_file *f, u32 total) {
    u32 stride = (total + FAT32_CKPT_N - 1u) / FAT32_CKPT_N;
    if (stride == 0u)
        stride = 1u;
    u32 c = f->first_clus;
    u32 n = 0u;
    for (u32 i = 0u; i < total; i++) {
        if ((i % stride) == 0u && n < FAT32_CKPT_N) {
            f32_ckpt.idx[n] = i;
            f32_ckpt.clus[n] = c;
            n++;
        }
        if (i + 1u >= total)
            break;
        u32 nxt = fat_get(c);
        if (nxt == FAT_ERR) {
            f32_errno = F32_EIO;
            return 0;
        }
        if (!fat_valid_clus(nxt))
            break;
        c = nxt;
    }
    f32_ckpt.first_clus = f->first_clus;
    f32_ckpt.size = f->size;
    f32_ckpt.vol = f->vol;
    f32_ckpt.n = (u8)n;
    f32_ckpt.valid = n > 0u ? 1u : 0u;
    return f32_ckpt.valid;
}

static u32 file_clus_at(struct fat32_file *f, u32 target_idx, int alloc_missing) {
    if (alloc_missing)
        f32_ckpt.valid = 0;
    if (f->first_clus < 2u) {
        if (!alloc_missing)
            return 0u;
        u32 nc = fat_alloc(0u);
        if (!nc)
            return 0u;
        f->first_clus = nc;
        f->cur_clus = nc;
        f->cur_clus_idx = 0u;
    }
    u32 c = f->first_clus;
    u32 idx = 0u;
    if (f->cur_clus >= 2u && target_idx >= f->cur_clus_idx) {
        c = f->cur_clus;
        idx = f->cur_clus_idx;
    } else if (target_idx < f->cur_clus_idx && f->size != 0u) {
        u32 total = (f->size + f32.clus_bytes - 1u) / f32.clus_bytes;
        if (total > FAT32_CKPT_N) {
            if (!ckpt_match(f))
                (void)ckpt_build(f, total);
            if (ckpt_match(f) && f32_ckpt.n > 0u) {
                u32 best = 0u;
                while (best + 1u < f32_ckpt.n &&
                       f32_ckpt.idx[best + 1u] <= target_idx)
                    best++;
                c = f32_ckpt.clus[best];
                idx = f32_ckpt.idx[best];
            }
        }
    }
    u32 steps = 0u;
    while (idx < target_idx && steps < f32.total_clus) {
        u32 nxt = fat_get(c);
        if (nxt == FAT_ERR) {
            f32_errno = F32_EIO;
            return 0u;
        }
        if (!fat_valid_clus(nxt)) {
            if (!alloc_missing)
                return 0u;
            nxt = fat_alloc(c);
            if (!nxt)
                return 0u;
        }
        c = nxt;
        idx++;
        steps++;
    }
    if (idx < target_idx) {
        f32_errno = F32_EIO;
        return 0u;
    }
    f->cur_clus = c;
    f->cur_clus_idx = idx;
    return c;
}

int fat32_stat(const char *path, unsigned int *out_size, unsigned int *out_kind) {
    f32_errno = 0;
    if (select_vol_for_path(path) < 0)
        return -1;
    struct dir_loc loc;
    if (!resolve_path(path, &loc)) {
        f32_errno = F32_ENOENT;
        return -1;
    }
    if (out_size)
        *out_size = loc.is_dir ? 0u : loc.size;
    if (out_kind)
        *out_kind = loc.is_dir ? FAT32_KIND_DIR : FAT32_KIND_FILE;
    return 0;
}

int fat32_open(const char *path, unsigned int flags, struct fat32_file *out) {
    f32_errno = 0;
    int vol = select_vol_for_path(path);
    if (vol < 0 || !f32.mounted || !path || !out) {
        if (!f32_errno) f32_errno = F32_EINVAL;
        return -1;
    }
    zero_bytes(out, sizeof(*out));
    out->vol = (u8)vol;

    struct dir_loc loc;
    if (resolve_path(path, &loc)) {
        if (loc.is_dir) {
            f32_errno = F32_EISDIR;
            return -1;
        }
        out->first_clus = loc.first_clus;
        out->cur_clus = loc.first_clus;
        out->cur_clus_idx = 0u;
        out->size = loc.size;
        out->offset = 0u;
        out->dir_lba = loc.dir_lba;
        out->dir_off = loc.dir_off;
        out->writable = (flags & FAT32_O_WRITE) ? 1u : 0u;
        out->append = (flags & FAT32_O_APPEND) ? 1u : 0u;

        if ((flags & FAT32_O_TRUNC) && out->writable) {
            u32 old_clus = out->first_clus;
            out->first_clus = 0u;
            out->cur_clus = 0u;
            out->cur_clus_idx = 0u;
            out->size = 0u;
            out->dirty = 1u;
            if (!sync_dirent(out)) {
                out->first_clus = old_clus;
                return -1;
            }
            if (old_clus >= 2u)
                (void)fat_free_chain(old_clus);
        }
        return 0;
    }

    if (!(flags & FAT32_O_CREAT)) {
        f32_errno = F32_ENOENT;
        return -1;
    }

    u32 parent = 0u;
    if (!resolve_parent(path, &parent, s_dst_comp, 0, 0))
        return -1;

    u16 dt, tm;
    dos_datetime(&dt, &tm);
    u8 de_meta[32];
    zero_bytes(de_meta, 32u);
    de_meta[11] = 0x20u;
    wr16(de_meta + 14, tm);
    wr16(de_meta + 16, dt);
    de_set_mtime(de_meta, dt, tm);

    u32 dlba = 0u;
    u16 doff = 0u;
    if (!dir_write_entry(parent, s_dst_comp, de_meta, &dlba, &doff))
        return -1;

    out->dir_lba = dlba;
    out->dir_off = doff;
    out->writable = 1u;
    out->append = (flags & FAT32_O_APPEND) ? 1u : 0u;
    out->dirty = 1u;
    return 0;
}

int fat32_read(struct fat32_file *f, unsigned char *buf, unsigned int len) {
    f32_errno = 0;
    if (!f || f->vol >= FAT32_MAX_VOLS) {
        f32_errno = F32_EINVAL;
        return -1;
    }
    cur_vol = &f32_vols[f->vol];
    if (!f32.mounted || !buf) {
        if (!f32_errno) f32_errno = f32.mounted ? F32_EINVAL : F32_ENODEV;
        return -1;
    }
    if (f->offset >= f->size || len == 0u)
        return 0;
    u32 rem = f->size - f->offset;
    if (rem > len)
        rem = len;

    u32 done = 0u;
    while (done < rem) {
        u32 clus_idx = f->offset / f32.clus_bytes;
        u32 clus = file_clus_at(f, clus_idx, 0);
        if (!fat_valid_clus(clus)) {
            if (f32_errno == F32_EIO)
                return done ? (int)done : -1;
            break;
        }
        u32 in_clus = f->offset % f32.clus_bytes;
        u32 sec_in_clus = in_clus >> 9;
        u32 in_sec = in_clus & 511u;
        u32 left_in_clus = f32.spc - sec_in_clus;
        u32 rem_secs = (rem - done) >> 9;
        if (in_sec == 0u && left_in_clus >= 2u && rem_secs >= 2u) {
            u32 nsec = (rem_secs < left_in_clus) ? rem_secs : left_in_clus;
            if (nsec > 8u)
                nsec = 8u;
            u32 lba = clus_to_lba(clus) + sec_in_clus;
            if (!sec_sync_range(lba, nsec, 0) ||
                !blk_dev_read_sectors(f32.blk_idx, lba, nsec, buf + done))
                return done ? (int)done : (f32_errno = F32_EIO, -1);
            u32 bytes = nsec << 9;
            f->offset += bytes;
            done += bytes;
            continue;
        }
        const u8 *sec = sec_read(clus_to_lba(clus) + sec_in_clus);
        if (!sec)
            return done ? (int)done : (f32_errno = F32_EIO, -1);

        u32 chunk = 512u - in_sec;
        if (chunk > rem - done)
            chunk = rem - done;
        copy_bytes(buf + done, sec + in_sec, chunk);
        f->offset += chunk;
        done += chunk;
    }
    return (int)done;
}

int fat32_write(struct fat32_file *f, const unsigned char *buf, unsigned int len) {
    f32_errno = 0;
    if (!f || f->vol >= FAT32_MAX_VOLS || !f->writable) {
        f32_errno = F32_EINVAL;
        return -1;
    }
    cur_vol = &f32_vols[f->vol];
    if (!f32.mounted || !buf) {
        if (!f32_errno) f32_errno = f32.mounted ? F32_EINVAL : F32_ENODEV;
        return -1;
    }
    if (f->append)
        f->offset = f->size;
    if (len == 0u)
        return 0;
    if (len > 0xFFFFFFFFu - f->offset)
        len = 0xFFFFFFFFu - f->offset;
    if (len == 0u)
        return 0;

    u32 prev_first = f->first_clus;
    u32 prev_size = f->size;
    u32 done = 0u;
    while (done < len) {
        u32 clus_idx = f->offset / f32.clus_bytes;
        u32 clus = file_clus_at(f, clus_idx, 1);
        if (!fat_valid_clus(clus))
            break;
        u32 in_clus = f->offset % f32.clus_bytes;
        u32 sec_in_clus = in_clus >> 9;
        u32 lba = clus_to_lba(clus) + sec_in_clus;
        u32 in_sec = in_clus & 511u;
        u32 left_in_clus = f32.spc - sec_in_clus;
        u32 rem_secs = (len - done) >> 9;
        if (in_sec == 0u && left_in_clus >= 2u && rem_secs >= 2u) {
            u32 nsec = (rem_secs < left_in_clus) ? rem_secs : left_in_clus;
            if (nsec > 8u)
                nsec = 8u;
            if (!sec_sync_range(lba, nsec, 0))
                break;
            if (!blk_dev_write_sectors(f32.blk_idx, lba, nsec, buf + done))
                break;
            (void)sec_sync_range(lba, nsec, 1);
            u32 bytes = nsec << 9;
            f->offset += bytes;
            done += bytes;
            if (f->offset > f->size)
                f->size = f->offset;
            continue;
        }
        u32 chunk = 512u - in_sec;
        if (chunk > len - done)
            chunk = len - done;

        u8 *sec = (in_sec == 0u && (chunk == 512u || f->offset >= f->size))
                      ? sec_prep_zero(lba)
                      : sec_read(lba);
        if (!sec)
            break;
        copy_bytes(sec + in_sec, buf + done, chunk);
        if (!sec_commit(sec))
            break;

        f->offset += chunk;
        done += chunk;
        if (f->offset > f->size)
            f->size = f->offset;
    }

    if (done > 0u) {
        f->dirty = 1u;
        if (f->size != prev_size || f->first_clus != prev_first) {
            if (!sync_dirent(f))
                return -1;
        }
        return (int)done;
    }
    if (done == 0u && prev_first == 0u && f->first_clus != 0u) {
        (void)fat_free_chain(f->first_clus);
        f->first_clus = 0u;
        f->cur_clus = 0u;
        f->cur_clus_idx = 0u;
    }
    return -1;
}

int fat32_seek(struct fat32_file *f, int offset, int whence) {
    if (!f)
        return -1;
    if (f->vol >= FAT32_MAX_VOLS)
        return -1;
    int base = 0;
    if (whence == 0)
        base = 0;
    else if (whence == 1)
        base = (int)f->offset;
    else if (whence == 2)
        base = (int)f->size;
    else
        return -1;
    int next = base + offset;
    if (next < 0 || (u32)next > f->size)
        return -1;
    f->offset = (u32)next;
    return next;
}

int fat32_close(struct fat32_file *f) {
    if (!f)
        return -1;
    if (f->vol >= FAT32_MAX_VOLS)
        return 0;
    cur_vol = &f32_vols[f->vol];
    if (f->dirty && f32.mounted) {
        if (!sync_dirent(f))
            return -1;
        f->dirty = 0u;
        /* Only this handle's volume: another volume failing to flush must not
         * turn a successful close into an error. */
        if (!flush_cur_vol())
            return -1;
    }
    return 0;
}

int fat32_unlink(const char *path) {
    /* Reset first so a failure leaves this call's code here and not one left
     * behind by a previous filesystem call. */
    f32_errno = 0;
    if (select_vol_for_path(path) < 0)
        return -1;
    struct dir_loc loc;
    if (!resolve_path(path, &loc) || loc.is_root || loc.dir_lba == 0u) {
        if (!f32_errno)
            f32_errno = F32_ENOENT;
        return -1;
    }
    if (loc.is_dir) {
        f32_errno = F32_EISDIR;
        return -1;
    }

    const u8 *sec = sec_read(loc.dir_lba);
    if (!sec)
        return -1;
    u8 name11[11];
    copy_bytes(name11, sec + loc.dir_off, 11u);

    if (!dir_delete_slot(loc.parent_clus, loc.dir_lba, loc.dir_off, name11))
        return -1;
    if (loc.first_clus >= 2u) {
        if (!fat_free_chain(loc.first_clus))
            return -1;
    }
    return flush_cur_vol() ? 0 : -1;
}

int fat32_mkdir(const char *path) {
    f32_errno = 0;
    if (select_vol_for_path(path) < 0)
        return -1;
    struct dir_loc loc;
    if (resolve_path(path, &loc)) {
        f32_errno = F32_EEXIST;
        return -1; /* already exists */
    }

    u32 parent = 0u;
    if (!resolve_parent(path, &parent, s_dst_comp, 0, 0))
        return -1;

    u32 nc = fat_alloc(0u);
    if (!nc)
        return -1;
    u32 nbase = clus_to_lba(nc);
    for (u32 s = 0; s < f32.spc; s++) {
        if (!sec_write_zero(nbase + s)) {
            (void)fat_free_chain(nc);
            return -1;
        }
    }

    u16 dt, tm;
    dos_datetime(&dt, &tm);

    u8 *dotsec = sec_read(nbase);
    if (!dotsec) {
        (void)fat_free_chain(nc);
        return -1;
    }
    for (int i = 0; i < 11; i++) {
        dotsec[i] = ' ';
        dotsec[32 + i] = ' ';
    }
    dotsec[0] = '.';
    dotsec[11] = 0x10u;
    wr16(dotsec + 14, tm);
    wr16(dotsec + 16, dt);
    de_set_clus(dotsec, nc);
    de_set_mtime(dotsec, dt, tm);

    dotsec[32] = '.';
    dotsec[33] = '.';
    dotsec[32 + 11] = 0x10u;
    wr16(dotsec + 32 + 14, tm);
    wr16(dotsec + 32 + 16, dt);
    de_set_clus(dotsec + 32, (parent == f32.root_clus) ? 0u : parent);
    de_set_mtime(dotsec + 32, dt, tm);
    if (!sec_commit(dotsec)) {
        (void)fat_free_chain(nc);
        return -1;
    }

    u8 de_meta[32];
    zero_bytes(de_meta, 32u);
    de_meta[11] = 0x10u;
    wr16(de_meta + 14, tm);
    wr16(de_meta + 16, dt);
    de_set_clus(de_meta, nc);
    de_set_mtime(de_meta, dt, tm);

    u32 dlba = 0u;
    u16 doff = 0u;
    if (!dir_write_entry(parent, s_dst_comp, de_meta, &dlba, &doff)) {
        (void)fat_free_chain(nc);
        return -1;
    }

    return flush_cur_vol() ? 0 : -1;
}

int fat32_rmdir(const char *path) {
    /* Reset first: sys_rmdir_call() reads fat32_last_errno() on failure, and
     * without this a stale code from an earlier call would be reported. */
    f32_errno = 0;
    if (select_vol_for_path(path) < 0)
        return -1;
    struct dir_loc loc;
    if (!resolve_path(path, &loc) || loc.is_root || !loc.is_dir ||
        loc.dir_lba == 0u) {
        if (!f32_errno)
            f32_errno = F32_ENOENT;
        return -1;
    }
    if (!dir_is_empty(loc.first_clus))
        return -1;

    const u8 *sec = sec_read(loc.dir_lba);
    if (!sec)
        return -1;
    u8 name11[11];
    copy_bytes(name11, sec + loc.dir_off, 11u);

    if (!dir_delete_slot(loc.parent_clus, loc.dir_lba, loc.dir_off, name11))
        return -1;
    if (loc.first_clus >= 2u) {
        if (!fat_free_chain(loc.first_clus))
            return -1;
    }
    return flush_cur_vol() ? 0 : -1;
}

int fat32_rename(const char *old_path, const char *new_path) {
    f32_errno = 0;
    int vo = vol_from_path(old_path);
    int vn = vol_from_path(new_path);
    if (vo < 0) vo = 0;
    if (vn < 0) vn = 0;
    if (vo != vn) {
        f32_errno = F32_EXDEV;
        return -1;
    }
    if (select_vol_for_path(old_path) < 0)
        return -1;
    struct dir_loc old_loc;
    if (!resolve_path_ex(old_path, &old_loc, s_old_name, sizeof(s_old_name)) ||
        old_loc.is_root || old_loc.dir_lba == 0u)
        return -1;

    u32 dst_parent = 0u;
    u32 dst_stack[32];
    int dst_depth = 0;
    if (!resolve_parent(new_path, &dst_parent, s_dst_comp, dst_stack, &dst_depth))
        return -1;

    if (old_loc.is_dir) {
        for (int i = 0; i <= dst_depth; i++) {
            if (dst_stack[i] == old_loc.first_clus)
                return -1;
        }
    }

    const u8 *osec = sec_read(old_loc.dir_lba);
    if (!osec)
        return -1;
    u8 old_de[32];
    copy_bytes(old_de, osec + old_loc.dir_off, 32u);
    u8 old_name11[11];
    copy_bytes(old_name11, old_de, 11u);

    if (old_loc.parent_clus == dst_parent &&
        str_eq_exact(s_old_name, s_dst_comp))
        return 0;

    u8 exist_de[32];
    u32 exist_lba = 0u;
    u16 exist_off = 0u;
    int has_other_exist = 0;
    if (dir_find(dst_parent, s_dst_comp, exist_de, &exist_lba, &exist_off, 0, 0)) {
        if (exist_lba != old_loc.dir_lba || exist_off != old_loc.dir_off) {
            if ((exist_de[11] & 0x10u) || old_loc.is_dir)
                return -1;
            has_other_exist = 1;
        }
    }

    /* Write new directory entry FIRST so disk-full / write error never loses source. */
    u32 nlba = 0u;
    u16 noff = 0u;
    if (!dir_write_entry(dst_parent, s_dst_comp, old_de, &nlba, &noff))
        return -1;

    if (!dir_delete_slot(old_loc.parent_clus, old_loc.dir_lba, old_loc.dir_off,
                         old_name11)) {
        const u8 *nsec = sec_read(nlba);
        if (nsec) {
            u8 new_name11[11];
            copy_bytes(new_name11, nsec + noff, 11u);
            (void)dir_delete_slot(dst_parent, nlba, noff, new_name11);
        }
        return -1;
    }

    if (has_other_exist) {
        u32 eclus = de_first_clus(exist_de);
        if (!dir_delete_slot(dst_parent, exist_lba, exist_off, exist_de))
            return -1;
        if (eclus >= 2u && !fat_free_chain(eclus))
            return -1;
    }

    int cross = (old_loc.parent_clus != dst_parent);
    if (cross && old_loc.is_dir && fat_valid_clus(old_loc.first_clus)) {
        u8 *sub = sec_read(clus_to_lba(old_loc.first_clus));
        if (sub && sub[32] == '.' && sub[33] == '.' && sub[34] == ' ') {
            de_set_clus(sub + 32, (dst_parent == f32.root_clus) ? 0u : dst_parent);
            if (!sec_commit(sub))
                return -1;
        }
    }
    return flush_cur_vol() ? 0 : -1;
}

int fat32_readdir(const char *dir_path, unsigned int index,
                  char *out_name, unsigned int out_cap,
                  unsigned int *out_size, unsigned int *out_kind) {
    if (select_vol_for_path(dir_path) < 0)
        return 0;
    struct dir_loc loc;
    if (!resolve_path(dir_path, &loc) || !loc.is_dir)
        return 0;

    u32 pos = 0u;
    u32 c = loc.first_clus;
    u32 steps = 0u;
    int lfn_valid = 0;
    u8 lfn_expect = 0u;
    u8 lfn_sum = 0u;

    while (fat_valid_clus(c) && steps < f32.total_clus) {
        u32 base = clus_to_lba(c);
        for (u32 s = 0; s < f32.spc; s++) {
            const u8 *sec = sec_read(base + s);
            if (!sec)
                return 0;
            for (u32 off = 0u; off < 512u; off += 32u) {
                const u8 *de = sec + off;
                if (de[0] == 0u)
                    return 0;
                if (de[0] == 0xE5u) {
                    lfn_valid = 0;
                    continue;
                }
                if (de[11] == 0x0Fu) {
                    if (de[12] != 0u || rd16(de + 26) != 0u) {
                        lfn_valid = 0;
                        continue;
                    }
                    u8 ord = (u8)(de[0] & 0x1Fu);
                    if (ord < 1u || ord > 20u) {
                        lfn_valid = 0;
                        continue;
                    }
                    if (de[0] & 0x40u) {
                        lfn_valid = 1;
                        lfn_expect = ord;
                        lfn_sum = de[13];
                        zero_bytes(s_lfn, sizeof(s_lfn));
                    } else if (!lfn_valid || ord != lfn_expect ||
                               de[13] != lfn_sum) {
                        lfn_valid = 0;
                        continue;
                    }
                    for (u32 j = 0u; j < 13u; j++) {
                        u16 ch = rd16(de + k_lfn_off[j]);
                        char cc;
                        if (ch == 0x0000u || ch == 0xFFFFu)
                            cc = 0;
                        else if (ch < 0x80u)
                            cc = (char)ch;
                        else
                            cc = '?';
                        s_lfn[(u32)(ord - 1u) * 13u + j] = cc;
                    }
                    lfn_expect--;
                    continue;
                }
                if (de[11] & 0x08u) {
                    lfn_valid = 0;
                    continue;
                }
                int has_lfn = (lfn_valid && lfn_expect == 0u &&
                               lfn_sum == lfn_checksum(de) && s_lfn[0] != 0);
                lfn_valid = 0;
                if (de[0] == '.' && de[1] == ' ' && de[2] == ' ')
                    continue;
                if (de[0] == '.' && de[1] == '.' && de[2] == ' ')
                    continue;
                if (pos == index) {
                    if (out_name && out_cap > 0u) {
                        if (has_lfn) {
                            copy_str_cap(out_name, out_cap, s_lfn);
                        } else {
                            char short_name[16];
                            name_from_83(de, short_name);
                            copy_str_cap(out_name, out_cap, short_name);
                        }
                    }
                    if (out_size)
                        *out_size = (de[11] & 0x10u) ? 0u : rd32(de + 28);
                    if (out_kind)
                        *out_kind = (de[11] & 0x10u) ? FAT32_KIND_DIR : FAT32_KIND_FILE;
                    return 1;
                }
                pos++;
            }
        }
        c = fat_get(c);
        if (c == FAT_ERR) {
            f32_errno = F32_EIO;
            return 0;
        }
        steps++;
    }
    return 0;
}

int fat32_load_file_to(const char *path, unsigned char *dst,
                       unsigned int max, unsigned int *out_size) {
    if (select_vol_for_path(path) < 0)
        return 0;
    struct fat32_file f;
    if (!dst || !out_size)
        return 0;
    if (fat32_open(path, 0u, &f) != 0)
        return 0;
    if (f.size > max)
        return 0;
    u32 done = 0u;
    while (done < f.size) {
        int r = fat32_read(&f, dst + done, f.size - done);
        if (r <= 0)
            return 0;
        done += (u32)r;
    }
    *out_size = f.size;
    return 1;
}
