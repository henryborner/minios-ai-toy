/* MiniCC M14c - LZ77 compressor + decompressor round trip.
 *
 * 100% original MIT code.  A 4 KiB sliding window, greedy match search and a
 * byte-oriented token stream.  The 8 KiB input is deterministic structured
 * text so both compilers see exactly the same bytes.
 */
#include "rw_common.h"

#define LZ_N        8192
#define LZ_WINDOW   4096
#define LZ_MIN      3
#define LZ_MAX      255
#define LZ_CHAIN    96

static unsigned char g_src[LZ_N];
static unsigned char g_comp[LZ_N * 2 + 64];
static unsigned char g_dec[LZ_N + 64];

static void make_input(void)
{
    static const char *words[] = {
        "alpha", "bravo", "charlie", "delta", "echo", "foxtrot",
        "golf", "hotel", "india", "juliet", "kilo", "lima",
        "mike", "november", "oscar", "papa", "quebec", "romeo",
        "sierra", "tango", "uniform", "victor", "whiskey", "xray",
        "yankee", "zulu", "minios", "umpz", "deflate", "kernel"
    };
    unsigned int seed = 0x13579BDFu;
    int pos = 0;
    int nw = (int)(sizeof(words) / sizeof(words[0]));

    while (pos < LZ_N) {
        int w;
        int k;
        seed = seed * 1103515245u + 12345u;
        w = (int)((seed >> 16) % (unsigned int)nw);
        for (k = 0; words[w][k] && pos < LZ_N; k++)
            g_src[pos++] = (unsigned char)words[w][k];
        if ((seed & 4u) != 0 && pos < LZ_N) {
            g_src[pos++] = (unsigned char)('0' + (int)((seed >> 8) % 10u));
        }
        if ((seed & 8u) != 0 && pos < LZ_N) {
            g_src[pos++] = (unsigned char)((seed >> 12) & 0x7Fu);
            if (g_src[pos - 1] < 0x20)
                g_src[pos - 1] = (unsigned char)'.';
        }
        if (pos < LZ_N)
            g_src[pos++] = (unsigned char)(((seed >> 4) & 3u) == 0 ? '\n' : ' ');
    }
}

static int lz_compress(int *out_literals, int *out_matches)
{
    int n = LZ_N;
    int i = 0;
    int o = 0;
    int literals = 0;
    int matches = 0;

    while (i < n) {
        int best_len = 0;
        int best_dist = 0;
        int checked = 0;
        int max_len = n - i;
        int d;

        if (max_len > LZ_MAX)
            max_len = LZ_MAX;
        for (d = 1; d <= i && d <= LZ_WINDOW && checked < LZ_CHAIN; d++) {
            int len = 0;
            checked++;
            while (len < max_len && g_src[i - d + len] == g_src[i + len])
                len++;
            if (len > best_len) {
                best_len = len;
                best_dist = d;
                if (len == max_len)
                    break;
            }
        }
        if (best_len >= LZ_MIN) {
            g_comp[o++] = 1;
            g_comp[o++] = (unsigned char)(best_dist & 0xFF);
            g_comp[o++] = (unsigned char)((best_dist >> 8) & 0xFF);
            g_comp[o++] = (unsigned char)(best_len - LZ_MIN);
            i += best_len;
            matches++;
        } else {
            g_comp[o++] = 0;
            g_comp[o++] = g_src[i++];
            literals++;
        }
    }
    *out_literals = literals;
    *out_matches = matches;
    return o;
}

static int lz_decompress(const unsigned char *comp, int clen, int expected)
{
    int ip = 0;
    int op = 0;

    while (ip < clen) {
        int tag = comp[ip++];
        if (tag == 0) {
            if (ip >= clen || op >= expected)
                return -1;
            g_dec[op++] = comp[ip++];
        } else if (tag == 1) {
            int dist;
            int len;
            int k;
            if (ip + 2 >= clen)
                return -1;
            dist = comp[ip] | (comp[ip + 1] << 8);
            ip += 2;
            len = comp[ip++] + LZ_MIN;
            if (dist <= 0 || dist > op || op + len > expected)
                return -1;
            for (k = 0; k < len; k++)
                g_dec[op + k] = g_dec[op - dist + k];
            op += len;
        } else {
            return -1;
        }
    }
    return op;
}

int main(void)
{
    int clen;
    int literals = 0;
    int matches = 0;
    int dlen;
    int i;
    int equal = 1;

    rw_out("__MINICC_BEGIN__\n");
    make_input();
    clen = lz_compress(&literals, &matches);
    dlen = lz_decompress(g_comp, clen, LZ_N);
    if (dlen != LZ_N)
        equal = 0;
    else {
        for (i = 0; i < LZ_N; i++) {
            if (g_dec[i] != g_src[i]) {
                equal = 0;
                break;
            }
        }
    }
    rw_out("LZ77|src=%d|comp=%d|literals=%d|matches=%d|decomp=%d|"
           "src_fnv=%08x|dec_fnv=%08x|equal=%d\n",
           LZ_N, clen, literals, matches, dlen,
           (unsigned int)rw_fnv1a32(g_src, LZ_N),
           (unsigned int)rw_fnv1a32(g_dec, (size_t)(dlen > 0 ? dlen : 0)),
           equal);
    /* Second pass over a binary-ish pattern with long overlaps. */
    for (i = 0; i < LZ_N; i++)
        g_src[i] = (unsigned char)(i < 64 ? (i * 7 + 3) & 0xFF
                                          : g_src[i - 7]);
    clen = lz_compress(&literals, &matches);
    dlen = lz_decompress(g_comp, clen, LZ_N);
    equal = (dlen == LZ_N);
    if (equal) {
        for (i = 0; i < LZ_N; i++) {
            if (g_dec[i] != g_src[i]) {
                equal = 0;
                break;
            }
        }
    }
    rw_out("LZ77B|comp=%d|literals=%d|matches=%d|decomp=%d|"
           "fnv=%08x|equal=%d\n", clen, literals, matches, dlen,
           (unsigned int)rw_fnv1a32(g_src, LZ_N), equal);
    rw_out("__MINICC_END__\n");
    return 0;
}
