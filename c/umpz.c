/* =============================================================================
 *  MiniOS 2.0 - UMPZ transparent raw-deflate inflater (M12a)
 *
 *  100% original MIT-licensed RFC 1951 decoder.  Freestanding, no libc, no
 *  dynamic memory and no large stack frames.  Decode workspace lives in a
 *  small .bss structure so the kernel BSS stays far below 0x400000.
 *
 *  Supports all three DEFLATE block types:
 *      BTYPE=0  stored
 *      BTYPE=1  fixed Huffman
 *      BTYPE=2  dynamic Huffman
 * ============================================================================= */
#include "umpz.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define UMPZ_MAGIC0 'U'
#define UMPZ_MAGIC1 'M'
#define UMPZ_MAGIC2 'P'
#define UMPZ_MAGIC3 'Z'
#define UMPZ_HEADER 16u

/* Canonical Huffman decode tables and the shared code-length scratch area.
 * Kept small and static: 32 + 576 + 32 + 64 + 318 = 1022 bytes of .bss. */
static u16 lt_count[16];
static u16 lt_sym[288];
static u16 dt_count[16];
static u16 dt_sym[32];
static u8 cl_lens[318];

struct umpz_bits {
    const u8 *in;
    u32 in_len;
    u32 in_pos;
    u32 buf;
    int left;
};

static struct umpz_bits bs;
static u8 *out_ptr;
static u32 out_len;
static u32 out_cap;

/* ------------------------------------------------------------------------- */
/* LSB-first RFC 1951 bit reader.                                            */
/* ------------------------------------------------------------------------- */

static int uz_bit(void)
{
    int b;

    if (bs.left == 0) {
        if (bs.in_pos >= bs.in_len)
            return -1;
        bs.buf = bs.in[bs.in_pos++];
        bs.left = 8;
    }
    b = (int)(bs.buf & 1u);
    bs.buf >>= 1;
    bs.left--;
    return b;
}

static int uz_bits(int n)
{
    int v = 0;

    for (int i = 0; i < n; i++) {
        int b = uz_bit();
        if (b < 0)
            return -1;
        v |= b << i;
    }
    return v;
}

/* ------------------------------------------------------------------------- */
/* Canonical Huffman tables.                                                 */
/* ------------------------------------------------------------------------- */

static int uz_build(u16 *count, u16 *sym, const u8 *lens, int n)
{
    u16 offs[16];
    u16 sum = 0;
    int i;

    for (i = 0; i < 16; i++)
        count[i] = 0;
    for (i = 0; i < n; i++) {
        int len = lens[i];
        if (len > 15)
            return 0;
        count[len]++;
    }
    /* An all-zero set is legal for an unused distance tree; a decode request
     * on it simply fails later in uz_decode(). */
    for (int len = 1; len < 16; len++) {
        offs[len] = sum;
        sum = (u16)(sum + count[len]);
    }
    for (i = 0; i < n; i++) {
        int len = lens[i];
        if (len)
            sym[offs[len]++] = (u16)i;
    }
    return 1;
}

static int uz_decode(const u16 *count, const u16 *sym)
{
    u32 code = 0;
    u32 first = 0;
    u32 index = 0;

    for (int len = 1; len <= 15; len++) {
        int b = uz_bit();
        if (b < 0)
            return -1;
        code = (code << 1) | (u32)b;
        if (code - first < (u32)count[len])
            return sym[index + (code - first)];
        index += count[len];
        first = (first + count[len]) << 1;
    }
    return -1;
}

/* ------------------------------------------------------------------------- */
/* Block decoders.                                                           */
/* ------------------------------------------------------------------------- */

static int uz_stored(void)
{
    u32 len;
    u32 nlen;

    bs.left = 0; /* discard bits up to the next byte boundary */
    if (bs.in_len - bs.in_pos < 4)
        return 0;
    len = (u32)bs.in[bs.in_pos] | ((u32)bs.in[bs.in_pos + 1] << 8);
    nlen = (u32)bs.in[bs.in_pos + 2] | ((u32)bs.in[bs.in_pos + 3] << 8);
    bs.in_pos += 4;
    if (len != (~nlen & 0xFFFFu))
        return 0;
    if (bs.in_len - bs.in_pos < len)
        return 0;
    if (len > out_cap - out_len)
        return 0;
    for (u32 i = 0; i < len; i++)
        out_ptr[out_len++] = bs.in[bs.in_pos++];
    return 1;
}

static const u16 uz_len_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43,
    51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};

static const u8 uz_len_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
    4, 4, 4, 4, 5, 5, 5, 5, 0
};

static const u16 uz_dist_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257,
    385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289,
    16385, 24577
};

static const u8 uz_dist_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8,
    9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

static int uz_codes(void)
{
    for (;;) {
        int s = uz_decode(lt_count, lt_sym);
        if (s < 0)
            return 0;
        if (s < 256) {
            if (out_len >= out_cap)
                return 0;
            out_ptr[out_len++] = (u8)s;
        } else if (s == 256) {
            return 1;
        } else {
            int li = s - 257;
            int ds;
            int e;
            u32 len;
            u32 dist;
            u32 from;

            if (li >= 29)
                return 0;
            len = uz_len_base[li];
            e = uz_len_extra[li];
            if (e) {
                int x = uz_bits(e);
                if (x < 0)
                    return 0;
                len += (u32)x;
            }
            ds = uz_decode(dt_count, dt_sym);
            if (ds < 0 || ds > 29)
                return 0;
            dist = uz_dist_base[ds];
            e = uz_dist_extra[ds];
            if (e) {
                int x = uz_bits(e);
                if (x < 0)
                    return 0;
                dist += (u32)x;
            }
            if (dist > out_len)
                return 0;
            if (len > out_cap - out_len)
                return 0;
            from = out_len - dist;
            /* Byte-by-byte, so overlapping copies expand correctly. */
            for (u32 i = 0; i < len; i++)
                out_ptr[out_len++] = out_ptr[from + i];
        }
    }
}

static int uz_fixed(void)
{
    int i;

    for (i = 0; i < 144; i++)
        cl_lens[i] = 8;
    for (; i < 256; i++)
        cl_lens[i] = 9;
    for (; i < 280; i++)
        cl_lens[i] = 7;
    for (; i < 288; i++)
        cl_lens[i] = 8;
    if (!uz_build(lt_count, lt_sym, cl_lens, 288))
        return 0;
    for (i = 0; i < 32; i++)
        cl_lens[i] = 5;
    if (!uz_build(dt_count, dt_sym, cl_lens, 32))
        return 0;
    return uz_codes();
}

static int uz_dynamic(void)
{
    static const u8 ord[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    u8 cl[19];
    int hlit;
    int hdist;
    int hclen;
    int total;
    int i;

    hlit = uz_bits(5);
    hdist = uz_bits(5);
    hclen = uz_bits(4);
    if (hlit < 0 || hdist < 0 || hclen < 0)
        return 0;
    hlit += 257;
    hdist += 1;
    hclen += 4;
    if (hlit > 286 || hdist > 32)
        return 0;

    for (i = 0; i < 19; i++)
        cl[i] = 0;
    for (i = 0; i < hclen; i++) {
        int v = uz_bits(3);
        if (v < 0)
            return 0;
        cl[ord[i]] = (u8)v;
    }
    /* Reuse the distance table for the code-length alphabet; it is rebuilt
     * below once cl_lens[] is complete. */
    if (!uz_build(dt_count, dt_sym, cl, 19))
        return 0;

    total = hlit + hdist;
    i = 0;
    while (i < total) {
        int s = uz_decode(dt_count, dt_sym);
        if (s < 0)
            return 0;
        if (s < 16) {
            cl_lens[i++] = (u8)s;
        } else {
            int rep;
            int v = 0;

            if (s == 16) {
                if (i == 0)
                    return 0;
                v = cl_lens[i - 1];
                rep = uz_bits(2);
                if (rep < 0)
                    return 0;
                rep += 3;
            } else if (s == 17) {
                rep = uz_bits(3);
                if (rep < 0)
                    return 0;
                rep += 3;
            } else {
                rep = uz_bits(7);
                if (rep < 0)
                    return 0;
                rep += 11;
            }
            if (rep > total - i)
                return 0;
            while (rep--)
                cl_lens[i++] = (u8)v;
        }
    }
    if (!uz_build(lt_count, lt_sym, cl_lens, hlit))
        return 0;
    if (!uz_build(dt_count, dt_sym, cl_lens + hlit, hdist))
        return 0;
    return uz_codes();
}

/* ------------------------------------------------------------------------- */
/* Header helpers and checksum.                                              */
/* ------------------------------------------------------------------------- */

static u32 uz_u32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) |
           ((u32)p[3] << 24);
}

static u32 uz_adler(const u8 *p, u32 n)
{
    u32 a = 1;
    u32 b = 0;

    while (n) {
        u32 k = n < 5552u ? n : 5552u;
        n -= k;
        while (k--) {
            a += *p++;
            b += a;
        }
        a %= 65521u;
        b %= 65521u;
    }
    return (b << 16) | a;
}

int umpz_maybe_inflate_scratch(unsigned char *dst, unsigned int max,
                               unsigned char *scratch, unsigned int scratch_max,
                               unsigned int *io_size)
{
    u32 size;
    u32 orig;
    u32 comp;
    u32 want;
    const u8 *payload;
    int last;

    if (!dst || !io_size)
        return 0;
    size = *io_size;
    if (size > max)
        return 0;
    if (size < UMPZ_HEADER)
        return 1;
    if (dst[0] != UMPZ_MAGIC0 || dst[1] != UMPZ_MAGIC1 ||
        dst[2] != UMPZ_MAGIC2 || dst[3] != UMPZ_MAGIC3)
        return 1;

    orig = uz_u32(dst + 4);
    comp = uz_u32(dst + 8);
    want = uz_u32(dst + 12);
    if (orig == 0 || orig > max)
        return 0;
    if (comp == 0 || comp > size - UMPZ_HEADER)
        return 0;

    if (comp <= max && orig <= max - comp) {
        /* Move the payload to the high tail of the buffer so decompression
         * can grow from the front without any extra RAM.  The reverse loop is
         * safe for overlapping source and destination. */
        u8 *tail = dst + (max - comp);
        for (u32 i = comp; i > 0; i--)
            tail[i - 1] = dst[UMPZ_HEADER + i - 1];
        payload = tail;
    } else if (scratch != (unsigned char *)0 && comp <= scratch_max) {
        /* The compressed stream cannot share `dst` with the inflated image,
         * so stage it in the caller's scratch buffer instead. */
        for (u32 i = 0; i < comp; i++)
            scratch[i] = dst[UMPZ_HEADER + i];
        payload = scratch;
    } else {
        return 0;
    }

    bs.in = payload;
    bs.in_len = comp;
    bs.in_pos = 0;
    bs.buf = 0;
    bs.left = 0;
    out_ptr = dst;
    out_len = 0;
    out_cap = orig;

    do {
        int type;

        last = uz_bit();
        if (last < 0)
            return 0;
        type = uz_bits(2);
        if (type < 0)
            return 0;
        if (type == 0) {
            if (!uz_stored())
                return 0;
        } else if (type == 1) {
            if (!uz_fixed())
                return 0;
        } else if (type == 2) {
            if (!uz_dynamic())
                return 0;
        } else {
            return 0;
        }
    } while (!last);

    if (out_len != orig)
        return 0;
    if (uz_adler(dst, orig) != want)
        return 0;
    *io_size = orig;
    return 1;
}

int umpz_maybe_inflate(unsigned char *dst, unsigned int max,
                       unsigned int *io_size)
{
    return umpz_maybe_inflate_scratch(dst, max, (unsigned char *)0, 0,
                                      io_size);
}
