/* MiniCC SQLLogicTest + procedural OLTP binary pack runner.
 *
 * 100% original MIT code.  The very same source is built twice:
 *   - host Clang  -std=c23 (diagnostics on stdout), and
 *   - MiniCC for MiniOS ring 3 (diagnostics on COM1).
 * Both transcripts must be byte identical.
 *
 * The database is always ":memory:"; the VFS below only exists because
 * sqlite3_initialize() insists on a default VFS.  The DEFLATE chunks are
 * decoded by the repository's own MIT RFC 1951 inflater (c/umpz.c).
 *
 * All scratch pools are heap allocated once at startup so the UMP1 image
 * stays inside the 944 KiB ring-3 window (UMP1_LIMIT = 0xEC000).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "sqlite3.h"
#include "umpz.h"

#ifdef MINICC_GUEST
#include <minios.h>
#endif

#define COMP_CAP (64u * 1024u + 16u)
#define RAW_CAP  (64u * 1024u + 16u)
#define POOL_CAP (192u * 1024u)
#define PTR_MAX  12288u

/* ------------------------------------------------------------------ */
/* Output                                                              */
/* ------------------------------------------------------------------ */
static void out(const char *fmt, ...)
{
    char buf[768];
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
    (void)fwrite(buf, 1, (size_t)n, stdout);
#endif
}

/* ------------------------------------------------------------------ */
/* Parser stubs removed by the Level-B SQLITE_OMIT_* switches.         */
/* ------------------------------------------------------------------ */
#ifdef SQLITE_MINIOS_STUBS
void sqlite3AlterBeginAddColumn(void) {}
void sqlite3AlterFinishAddColumn(void) {}
void sqlite3AlterRenameTable(void) {}
void sqlite3Analyze(void) {}
void sqlite3Attach(void) {}
void sqlite3CreateView(void) {}
void sqlite3Detach(void) {}
void sqlite3Pragma(void) {}
void sqlite3Reindex(void) {}
void sqlite3Vacuum(void) {}
void sqlite3VtabArgExtend(void) {}
void sqlite3VtabArgInit(void) {}
void sqlite3VtabBeginParse(void) {}
void sqlite3VtabFinishParse(void) {}
#endif

/* ------------------------------------------------------------------ */
/* Minimal in-memory-only VFS                                          */
/* ------------------------------------------------------------------ */
static int vfs_open(sqlite3_vfs *v, const char *name, sqlite3_file *f,
                    int flags, int *out_flags)
{
    (void)v; (void)name; (void)f; (void)flags;
    if (out_flags)
        *out_flags = 0;
    return SQLITE_CANTOPEN;
}

static int vfs_delete(sqlite3_vfs *v, const char *name, int sync_dir)
{
    (void)v; (void)name; (void)sync_dir;
    return SQLITE_IOERR_DELETE;
}

static int vfs_access(sqlite3_vfs *v, const char *name, int flags, int *res)
{
    (void)v; (void)name; (void)flags;
    if (res)
        *res = 0;
    return SQLITE_OK;
}

static int vfs_fullpath(sqlite3_vfs *v, const char *name, int n, char *o)
{
    int i = 0;
    (void)v;
    if (!o || n <= 0)
        return SQLITE_OK;
    while (name && name[i] && i < n - 1) {
        o[i] = name[i];
        i++;
    }
    o[i] = '\0';
    return SQLITE_OK;
}

static int vfs_random(sqlite3_vfs *v, int n, char *o)
{
    unsigned int s = 0x2545F491u;
    int i;
    (void)v;
    for (i = 0; i < n; i++) {
        s = s * 1103515245u + 12345u;
        o[i] = (char)(s >> 16);
    }
    return n;
}

static int vfs_sleep(sqlite3_vfs *v, int us)
{
    (void)v; (void)us;
    return 0;
}

static int vfs_time(sqlite3_vfs *v, double *o)
{
    (void)v;
    if (o)
        *o = 2440587.5;
    return SQLITE_OK;
}

static int vfs_err(sqlite3_vfs *v, int n, char *msg)
{
    (void)v;
    if (msg && n > 0)
        msg[0] = '\0';
    return 0;
}

static sqlite3_vfs g_vfs = {
    1, sizeof(sqlite3_file), 512, 0, "minios-slt-mem", 0,
    vfs_open, vfs_delete, vfs_access, vfs_fullpath, 0, 0, 0, 0,
    vfs_random, vfs_sleep, vfs_time, vfs_err, 0
};

int sqlite3_os_init(void)
{
    return sqlite3_vfs_register(&g_vfs, 1);
}

int sqlite3_os_end(void)
{
    return SQLITE_OK;
}

/* ------------------------------------------------------------------ */
/* Clean-room MIT RFC 1321 MD5                                         */
/* ------------------------------------------------------------------ */
typedef struct {
    unsigned int s[4];
    unsigned long long n;
    unsigned char b[64];
} MD5;

static const unsigned int md5_k[64] = {
    0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu,
    0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
    0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu,
    0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
    0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau,
    0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
    0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu,
    0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
    0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu,
    0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
    0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u,
    0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
    0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u,
    0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
    0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u,
    0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u
};

static const unsigned char md5_r[64] = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21
};

static unsigned int md5_rol(unsigned int x, int c)
{
    return (x << c) | (x >> (32 - c));
}

static void md5_block(MD5 *m, const unsigned char *p)
{
    unsigned int w[16];
    unsigned int a = m->s[0], b = m->s[1], c = m->s[2], d = m->s[3];
    int i;

    for (i = 0; i < 16; i++)
        w[i] = (unsigned int)p[4 * i] | ((unsigned int)p[4 * i + 1] << 8) |
               ((unsigned int)p[4 * i + 2] << 16) |
               ((unsigned int)p[4 * i + 3] << 24);
    for (i = 0; i < 64; i++) {
        unsigned int f, g, t;
        if (i < 16) {
            f = (b & c) | (~b & d);
            g = (unsigned int)i;
        } else if (i < 32) {
            f = (d & b) | (~d & c);
            g = (unsigned int)((5 * i + 1) & 15);
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (unsigned int)((3 * i + 5) & 15);
        } else {
            f = c ^ (b | ~d);
            g = (unsigned int)((7 * i) & 15);
        }
        t = d;
        d = c;
        c = b;
        b = b + md5_rol(a + f + md5_k[i] + w[g], md5_r[i]);
        a = t;
    }
    m->s[0] += a;
    m->s[1] += b;
    m->s[2] += c;
    m->s[3] += d;
}

static void md5_init(MD5 *m)
{
    m->s[0] = 0x67452301u;
    m->s[1] = 0xefcdab89u;
    m->s[2] = 0x98badcfeu;
    m->s[3] = 0x10325476u;
    m->n = 0;
}

static void md5_update(MD5 *m, const void *data, unsigned int len)
{
    const unsigned char *p = (const unsigned char *)data;
    unsigned int idx = (unsigned int)(m->n & 63u);

    m->n += len;
    if (idx) {
        unsigned int need = 64u - idx;
        if (len < need) {
            memcpy(m->b + idx, p, len);
            return;
        }
        memcpy(m->b + idx, p, need);
        md5_block(m, m->b);
        p += need;
        len -= need;
    }
    while (len >= 64u) {
        md5_block(m, p);
        p += 64;
        len -= 64;
    }
    if (len)
        memcpy(m->b, p, len);
}

static void md5_final(MD5 *m, unsigned char o[16])
{
    unsigned char pad[72];
    unsigned char lenb[8];
    unsigned long long bits = m->n * 8u;
    unsigned int idx = (unsigned int)(m->n & 63u);
    unsigned int padlen = (idx < 56u) ? (56u - idx) : (120u - idx);
    int i;

    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    md5_update(m, pad, padlen);
    for (i = 0; i < 8; i++)
        lenb[i] = (unsigned char)(bits >> (8 * i));
    md5_update(m, lenb, 8);
    for (i = 0; i < 4; i++) {
        o[4 * i] = (unsigned char)(m->s[i]);
        o[4 * i + 1] = (unsigned char)(m->s[i] >> 8);
        o[4 * i + 2] = (unsigned char)(m->s[i] >> 16);
        o[4 * i + 3] = (unsigned char)(m->s[i] >> 24);
    }
}

static void md5_hex(char *dst, const unsigned char *d)
{
    static const char hx[] = "0123456789abcdef";
    int i;

    for (i = 0; i < 16; i++) {
        dst[2 * i] = hx[d[i] >> 4];
        dst[2 * i + 1] = hx[d[i] & 15];
    }
    dst[32] = '\0';
}

static int md5_selftest(void)
{
    MD5 m;
    unsigned char d[16];
    char hex[33];

    md5_init(&m);
    md5_final(&m, d);
    md5_hex(hex, d);
    if (strcmp(hex, "d41d8cd98f00b204e9800998ecf8427e") != 0)
        return 0;
    md5_init(&m);
    md5_update(&m, "abc", 3);
    md5_final(&m, d);
    md5_hex(hex, d);
    return strcmp(hex, "900150983cd24fb0d6963f7d28e17f72") == 0;
}

/* ------------------------------------------------------------------ */
/* Runner state                                                        */
/* ------------------------------------------------------------------ */
static unsigned char *g_comp;
static unsigned char *g_raw;
static char *g_pool;
static char **g_ptrs;
static sqlite3 *g_db;
static MD5 g_shard_md5;
static unsigned int g_records, g_stmts_ok, g_stmts_err, g_queries;
static unsigned int g_golden_ok, g_golden_fail, g_unexpected;
static unsigned int g_shard_id, g_pool_used;
static int g_ncols;

static const unsigned char g_zero16[16] = { 0 };
static int g_bad;

static void note_uex(unsigned int id, unsigned char op, int rc)
{
    g_unexpected++;
    if (g_unexpected <= 50)
        out("UEX id=%u op=%u rc=%d\n", id, (unsigned int)op, rc);
}

static unsigned int rd32(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static unsigned int rd16(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

static void wr32(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static void hput(MD5 *m, const char *s)
{
    md5_update(m, s, (unsigned int)strlen(s));
}

/* ------------------------------------------------------------------ */
/* Cell formatting (canonical SQLLogicTest text form)                  */
/* ------------------------------------------------------------------ */
static void take_text(MD5 *m, const unsigned char *s)
{
    unsigned int i;

    if (!s || s[0] == '\0') {
        hput(m, "(empty)");
        return;
    }
    for (i = 0; s[i]; i++) {
        unsigned char ch = s[i];
        if (ch < 0x20 || ch >= 0x7f)
            ch = '@';
        md5_update(m, &ch, 1);
    }
}

static void feed_cell(MD5 *m, sqlite3_stmt *st, int c, char type)
{
    char buf[64];

    if (sqlite3_column_type(st, c) == SQLITE_NULL) {
        hput(m, "NULL");
        return;
    }
    if (type == 'I') {
        snprintf(buf, sizeof(buf), "%lld",
                 (long long)sqlite3_column_int64(st, c));
        hput(m, buf);
    } else if (type == 'R') {
        double v = sqlite3_column_double(st, c);
        snprintf(buf, sizeof(buf), "%.3f", v);
        hput(m, buf);
    } else {
        take_text(m, sqlite3_column_text(st, c));
    }
}

static int store_str(const char *s, char **slot)
{
    unsigned int n = (unsigned int)strlen(s);

    if (g_pool_used + n + 1u > POOL_CAP)
        return 0;
    memcpy(g_pool + g_pool_used, s, n + 1u);
    *slot = g_pool + g_pool_used;
    g_pool_used += n + 1u;
    return 1;
}

static int store_cell(sqlite3_stmt *st, int c, char type, char **slot)
{
    char buf[64];
    const unsigned char *s;
    unsigned int n, i;

    if (sqlite3_column_type(st, c) == SQLITE_NULL)
        return store_str("NULL", slot);
    if (type == 'I') {
        snprintf(buf, sizeof(buf), "%lld",
                 (long long)sqlite3_column_int64(st, c));
        return store_str(buf, slot);
    }
    if (type == 'R') {
        double v = sqlite3_column_double(st, c);
        snprintf(buf, sizeof(buf), "%.3f", v);
        return store_str(buf, slot);
    }
    s = sqlite3_column_text(st, c);
    if (!s || s[0] == '\0')
        return store_str("(empty)", slot);
    n = (unsigned int)strlen((const char *)s);
    if (g_pool_used + n + 1u > POOL_CAP)
        return 0;
    for (i = 0; i < n; i++) {
        unsigned char ch = s[i];
        if (ch < 0x20 || ch >= 0x7f)
            ch = '@';
        g_pool[g_pool_used + i] = (char)ch;
    }
    g_pool[g_pool_used + n] = '\0';
    *slot = g_pool + g_pool_used;
    g_pool_used += n + 1u;
    return 1;
}

static int cmp_str(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int cmp_row(const void *a, const void *b)
{
    int r1 = *(const int *)a;
    int r2 = *(const int *)b;
    int c;

    for (c = 0; c < g_ncols; c++) {
        int d = strcmp(g_ptrs[r1 * g_ncols + c],
                       g_ptrs[r2 * g_ncols + c]);
        if (d)
            return d;
    }
    return 0;
}

/* Returns SQLITE_OK, an SQLite error, or -99 on a sort pool overflow. */
static int run_query(const unsigned char *sql, int sort_mode, int ncols,
                     const unsigned char *types, unsigned int *out_nvals,
                     unsigned char out_md5[16])
{
    sqlite3_stmt *st = 0;
    MD5 m;
    unsigned int nvals = 0;
    int rc;

    *out_nvals = 0;
    memset(out_md5, 0, 16);
    md5_init(&m);
    rc = sqlite3_prepare_v2(g_db, (const char *)sql, -1, &st, 0);
    if (rc == SQLITE_OK) {
        if (sort_mode == 0) {
            while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
                int c;
                for (c = 0; c < ncols; c++) {
                    feed_cell(&m, st, c, types[c]);
                    md5_update(&m, "\n", 1);
                }
                nvals += (unsigned int)ncols;
            }
            if (rc == SQLITE_DONE)
                rc = SQLITE_OK;
        } else {
            int overflow = 0;
            int c;
            g_pool_used = 0;
            g_ncols = ncols;
            while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
                if (nvals + (unsigned int)ncols > PTR_MAX) {
                    overflow = 1;
                    break;
                }
                for (c = 0; c < ncols; c++) {
                    if (!store_cell(st, c, types[c],
                                    &g_ptrs[nvals + (unsigned int)c])) {
                        overflow = 1;
                        break;
                    }
                }
                if (overflow)
                    break;
                nvals += (unsigned int)ncols;
            }
            if (overflow) {
                rc = -99;
            } else if (rc == SQLITE_DONE) {
                rc = SQLITE_OK;
                if (sort_mode == 2) {
                    unsigned int i;
                    qsort(g_ptrs, nvals, sizeof(char *), cmp_str);
                    for (i = 0; i < nvals; i++) {
                        hput(&m, g_ptrs[i]);
                        md5_update(&m, "\n", 1);
                    }
                } else {
                    /* Row indices reuse the pointer slots above the cells. */
                    unsigned int nrows = ncols > 0 ?
                        nvals / (unsigned int)ncols : 0;
                    int *rows = (int *)(void *)(g_ptrs + nvals);
                    unsigned int i;
                    if (nvals + nrows > PTR_MAX) {
                        rc = -99;
                    } else {
                        for (i = 0; i < nrows; i++)
                            rows[i] = (int)i;
                        qsort(rows, nrows, sizeof(int), cmp_row);
                        for (i = 0; i < nrows; i++) {
                            int r = rows[i];
                            int c2;
                            for (c2 = 0; c2 < ncols; c2++) {
                                hput(&m, g_ptrs[(unsigned int)r *
                                                (unsigned int)ncols +
                                                (unsigned int)c2]);
                                md5_update(&m, "\n", 1);
                            }
                        }
                    }
                }
            }
            if (rc == -99)
                nvals = 0;
        }
    }
    md5_final(&m, out_md5);
    if (st)
        sqlite3_finalize(st);
    *out_nvals = nvals;
    return rc;
}

/* ------------------------------------------------------------------ */
/* Record accounting                                                   */
/* ------------------------------------------------------------------ */
static void count_record(unsigned int id, unsigned char op, int rc,
                         unsigned int nvals, const unsigned char *md5)
{
    unsigned char hdr[9];
    unsigned char nv[4];

    wr32(hdr, id);
    hdr[4] = op;
    wr32(hdr + 5, (unsigned int)rc);
    md5_update(&g_shard_md5, hdr, 9);
    wr32(nv, nvals);
    md5_update(&g_shard_md5, nv, 4);
    md5_update(&g_shard_md5, md5, 16);

    g_records++;
    if (g_records % 1000u == 0)
        out("P %u %u %u %u %u %u %u\n", g_records, g_stmts_ok,
            g_stmts_err, g_queries, g_golden_ok, g_golden_fail,
            g_unexpected);
}

static int do_reset(void)
{
    int rc;

    if (g_db) {
        sqlite3_close(g_db);
        g_db = 0;
    }
    rc = sqlite3_open(":memory:", &g_db);
    if (rc != SQLITE_OK) {
        out("RESETFAIL rc=%d\n", rc);
        if (g_db) {
            sqlite3_close(g_db);
            g_db = 0;
        }
    }
    return rc;
}

static int packerr(const char *where)
{
    out("PACKERR %s\n", where);
    g_bad = 1;
    return 0;
}

static int run_chunk(const unsigned char *b, unsigned int n)
{
    const unsigned char *p = b;
    const unsigned char *e = b + n;

    while (p < e) {
        unsigned char op = *p++;
        unsigned int avail = (unsigned int)(e - p);

        if (op == 0) {
            int rc = do_reset();
            if (rc != SQLITE_OK)
                note_uex(0, op, rc);
            count_record(0, 0, rc, 0, g_zero16);
        } else if (op == 1 || op == 2) {
            unsigned int id, sl;
            char *sql;
            char *err = 0;
            int rc;

            if (avail < 6)
                return packerr("stmt");
            id = rd32(p);
            sl = rd16(p + 4);
            p += 6;
            if (sl < 1 || (unsigned int)(e - p) < sl || p[sl - 1] != 0)
                return packerr("sql");
            sql = (char *)p;
            p += sl;
            if (!g_db)
                rc = SQLITE_MISUSE;
            else
                rc = sqlite3_exec(g_db, sql, 0, 0, &err);
#ifdef SLT_TRACE
            if (rc != SQLITE_OK)
                out("EM %u %d %s\n", id, rc, err ? err : "?");
#endif
            if (err)
                sqlite3_free(err);
            if (op == 1) {
                g_stmts_ok++;
                if (rc != SQLITE_OK)
                    note_uex(id, op, rc);
            } else {
                g_stmts_err++;
                if (rc == SQLITE_OK)
                    note_uex(id, op, rc);
            }
            count_record(id, op, rc, 0, g_zero16);
        } else if (op == 3) {
            unsigned int id, exp_n, sl;
            int sort_mode, ncols, has_golden;
            const unsigned char *exp_md5, *types;
            unsigned char qmd5[16];
            unsigned int nvals;
            char *sql;
            int rc;

            if (avail < 30)
                return packerr("query");
            ncols = p[5];
            if (avail < 30u + (unsigned int)ncols)
                return packerr("qcols");
            id = rd32(p);
            sort_mode = p[4];
            has_golden = p[6];
            (void)p[7];
            exp_n = rd32(p + 8);
            exp_md5 = p + 12;
            types = p + 28;
            sl = rd16(p + 28 + (unsigned int)ncols);
            if ((unsigned int)(e - p) < 30u + (unsigned int)ncols + sl)
                return packerr("qsql");
            sql = (char *)(p + 30 + (unsigned int)ncols);
            if (sl < 1 || sql[sl - 1] != 0)
                return packerr("qnul");
            p += 30u + (unsigned int)ncols + sl;

            g_queries++;
            rc = run_query((const unsigned char *)sql, sort_mode, ncols,
                           types, &nvals, qmd5);
            if (rc != SQLITE_OK && rc != -99)
                note_uex(id, 3, rc);
            if (rc == -99)
                out("OVERFLOW id=%u\n", id);
            if (has_golden) {
                if (rc == SQLITE_OK && nvals == exp_n &&
                    memcmp(qmd5, exp_md5, 16) == 0) {
                    g_golden_ok++;
                } else {
                    char eh[33], gh[33];
                    g_golden_fail++;
                    if (g_golden_fail <= 10) {
                        md5_hex(eh, exp_md5);
                        md5_hex(gh, qmd5);
                        out("GMISMATCH id=%u exp=%u:%s got=%u:%s rc=%d\n",
                            id, exp_n, eh, nvals, gh, rc);
                    }
                }
            }
#ifdef SLT_TRACE
            if (!has_golden) {
                char th[33];
                md5_hex(th, qmd5);
                out("T %u %d %u %s\n", id, rc, nvals, th);
            }
#endif
            count_record(id, 3, rc, nvals, qmd5);
        } else {
            return packerr("op");
        }
    }
    return 1;
}

static int run_pack(const char *path)
{
    FILE *f;
    unsigned char hdr[16];
    unsigned int nchunk, i;

    f = fopen(path, "rb");
    if (!f) {
        out("FOPENFAIL\n");
        return 0;
    }
    if (fread(hdr, 1, 16, f) != 16 || memcmp(hdr, "SLT1", 4) != 0) {
        fclose(f);
        return packerr("hdr");
    }
    nchunk = rd32(hdr + 4);
    g_shard_id = rd32(hdr + 12);
    for (i = 0; i < nchunk; i++) {
        unsigned char ch[12];
        unsigned int cl, rl, ad, io;

        if (fread(ch, 1, 12, f) != 12) {
            packerr("chunk");
            break;
        }
        cl = rd32(ch);
        rl = rd32(ch + 4);
        ad = rd32(ch + 8);
        if (cl == 0 || rl == 0 || cl > COMP_CAP - 16 || rl > RAW_CAP - 16) {
            packerr("size");
            break;
        }
        if (fread(g_comp, 1, cl, f) != cl) {
            packerr("data");
            break;
        }
        memcpy(g_raw, "UMPZ", 4);
        wr32(g_raw + 4, rl);
        wr32(g_raw + 8, cl);
        wr32(g_raw + 12, ad);
        memcpy(g_raw + 16, g_comp, cl);
        io = cl + 16;
        /* c/umpz.c verifies the RFC 1950 Adler-32 of the inflated bytes
         * against the value the packer stored in the chunk header. */
        if (!umpz_maybe_inflate_scratch(g_raw, RAW_CAP, g_comp, COMP_CAP, &io)
            || io != rl) {
            packerr("inflate");
            break;
        }
        if (!run_chunk(g_raw, rl))
            break;
    }
    fclose(f);
    return 1;
}

int main(int argc, char **argv)
{
    const char *path;
    char hex[33];

    (void)argc;
    (void)argv;
    out("__SLT_BEGIN__\n");
    if (!md5_selftest()) {
        out("MD5SELF FAIL\n__SLT_END__\n");
        return 1;
    }
    out("MD5SELF OK\n");

    g_comp = (unsigned char *)malloc(COMP_CAP);
    g_raw = (unsigned char *)malloc(RAW_CAP);
    g_pool = (char *)malloc(POOL_CAP);
    g_ptrs = (char **)malloc(PTR_MAX * sizeof(char *));
    if (!g_comp || !g_raw || !g_pool || !g_ptrs) {
        out("CAPFAIL\n__SLT_END__\n");
        return 1;
    }

    (void)sqlite3_soft_heap_limit64(768 * 1024);
    md5_init(&g_shard_md5);

#ifdef MINICC_GUEST
    path = "SLT.PAK";
#else
    path = (argc > 1) ? argv[1] : (char *)0;
#endif
    if (!path) {
        out("NOARG\n__SLT_END__\n");
        return 1;
    }

    run_pack(path);
    if (g_db)
        sqlite3_close(g_db);

    {
        unsigned char d[16];
        md5_final(&g_shard_md5, d);
        md5_hex(hex, d);
    }
    out("SUMMARY shard=%u records=%u stmts_ok=%u stmts_err=%u "
        "queries=%u golden_ok=%u golden_fail=%u unexpected_err=%u "
        "digest=%s\n", g_shard_id, g_records, g_stmts_ok, g_stmts_err,
        g_queries, g_golden_ok, g_golden_fail, g_unexpected, hex);
    if (g_bad)
        out("BADPACK\n");
    out("__SLT_END__\n");
    return 0;
}
