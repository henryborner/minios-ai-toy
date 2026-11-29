/* MiniCC M14c real-world differential helpers.
 *
 * 100% original MIT code.  The same sources are compiled by host Clang
 * (-std=c23 -O0) and by MiniCC into a Ring-3 UMP1 binary that runs inside
 * MiniOS.  All output goes through rw_out(), which writes to stdout on the
 * host and to COM1 (minios_serial_write) inside the guest, so the two
 * transcripts can be compared byte for byte.
 */
#ifndef RW_COMMON_H
#define RW_COMMON_H

#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>

#ifdef MINICC_GUEST
#include <minios.h>
#endif

static void rw_out(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    if (n >= (int)sizeof(buf))
        n = (int)sizeof(buf) - 1;
#ifdef MINICC_GUEST
    (void)minios_serial_write(buf, (unsigned int)n);
#else
    if (fwrite(buf, 1, (size_t)n, stdout) != (size_t)n)
        return;
#endif
}

static uint32_t rw_fnv1a32(const void *data, size_t n)
{
    const unsigned char *p = (const unsigned char *)data;
    uint32_t h = 2166136261u;
    size_t i;

    for (i = 0; i < n; i++) {
        h ^= (uint32_t)p[i];
        h *= 16777619u;
    }
    return h;
}

static uint64_t rw_fnv1a64(const void *data, size_t n)
{
    const unsigned char *p = (const unsigned char *)data;
    uint64_t h = 1469598103934665603ULL;
    size_t i;

    for (i = 0; i < n; i++) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

/* ------------------------------------------------------------------ */
/* Self-contained SHA-256 (FIPS 180-4), used for exact byte identity.  */
/* ------------------------------------------------------------------ */
typedef struct {
    uint32_t h[8];
    uint64_t bits;
    unsigned char buf[64];
    unsigned int used;
} rw_sha256;

static uint32_t rw_ror32(uint32_t x, int n)
{
    return (x >> n) | (x << (32 - n));
}

static void rw_sha256_block(rw_sha256 *s, const unsigned char *p)
{
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
        0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
        0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    uint32_t w[64];
    uint32_t a, b, c, d, e, f, g, h;
    int i;

    for (i = 0; i < 16; i++) {
        w[i] = ((uint32_t)p[i * 4] << 24) |
               ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) |
               (uint32_t)p[i * 4 + 3];
    }
    for (i = 16; i < 64; i++) {
        uint32_t s0 = rw_ror32(w[i - 15], 7) ^ rw_ror32(w[i - 15], 18) ^
                      (w[i - 15] >> 3);
        uint32_t s1 = rw_ror32(w[i - 2], 17) ^ rw_ror32(w[i - 2], 19) ^
                      (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3];
    e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (i = 0; i < 64; i++) {
        uint32_t s1 = rw_ror32(e, 6) ^ rw_ror32(e, 11) ^ rw_ror32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + s1 + ch + k[i] + w[i];
        uint32_t s0 = rw_ror32(a, 2) ^ rw_ror32(a, 13) ^ rw_ror32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void rw_sha256_init(rw_sha256 *s)
{
    s->h[0] = 0x6a09e667u; s->h[1] = 0xbb67ae85u;
    s->h[2] = 0x3c6ef372u; s->h[3] = 0xa54ff53au;
    s->h[4] = 0x510e527fu; s->h[5] = 0x9b05688cu;
    s->h[6] = 0x1f83d9abu; s->h[7] = 0x5be0cd19u;
    s->bits = 0;
    s->used = 0;
}

static void rw_sha256_update(rw_sha256 *s, const void *data, size_t n)
{
    const unsigned char *p = (const unsigned char *)data;
    size_t i;

    s->bits += (uint64_t)n * 8u;
    for (i = 0; i < n; i++) {
        s->buf[s->used++] = p[i];
        if (s->used == 64) {
            rw_sha256_block(s, s->buf);
            s->used = 0;
        }
    }
}

static void rw_sha256_final(rw_sha256 *s, unsigned char out[32])
{
    uint64_t bits = s->bits;
    int i;

    s->buf[s->used++] = 0x80;
    if (s->used > 56) {
        while (s->used < 64)
            s->buf[s->used++] = 0;
        rw_sha256_block(s, s->buf);
        s->used = 0;
    }
    while (s->used < 56)
        s->buf[s->used++] = 0;
    for (i = 7; i >= 0; i--)
        s->buf[s->used++] = (unsigned char)(bits >> (i * 8));
    rw_sha256_block(s, s->buf);
    for (i = 0; i < 8; i++) {
        out[i * 4] = (unsigned char)(s->h[i] >> 24);
        out[i * 4 + 1] = (unsigned char)(s->h[i] >> 16);
        out[i * 4 + 2] = (unsigned char)(s->h[i] >> 8);
        out[i * 4 + 3] = (unsigned char)s->h[i];
    }
}

static void rw_sha256_hash(const void *data, size_t n, unsigned char out[32])
{
    rw_sha256 s;

    rw_sha256_init(&s);
    rw_sha256_update(&s, data, n);
    rw_sha256_final(&s, out);
}

static void rw_print_sha256(const unsigned char h[32])
{
    int i;
    for (i = 0; i < 32; i++)
        rw_out("%02x", (unsigned int)h[i]);
}

#endif /* RW_COMMON_H */
