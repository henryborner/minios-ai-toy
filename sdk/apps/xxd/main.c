/* MiniOS 2.0 Native Hex Dump Viewer (XXD.MEX)
 * 100% original MIT code. Built with MiniOS SDK v1 (--slim -O1 --mex).
 *
 * Replaces c/pylib/xxd.py with an instant-launch native Ring-3 viewer.
 * Usage:
 *   xxd FILE [OFFSET [LEN]]
 *   xxd - [OFFSET [LEN]]      (reads piped stdin)
 *   cmd | xxd                 (reads piped stdin when no file given)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <minios.h>

static void dump_row(uint32_t offset, const uint8_t *buf, int n, int width) {
    printf("%04x: ", (unsigned)offset);
    for (int i = 0; i < width; i++) {
        if (i < n)
            printf("%02x ", (unsigned)buf[i]);
        else
            printf("   ");
    }
    putchar('|');
    for (int i = 0; i < n; i++) {
        uint8_t b = buf[i];
        putchar((b >= 32 && b < 127) ? (int)b : '.');
    }
    putchar('\n');
}

int main(int argc, char **argv) {
    int cols = 76, rows = 24;
    (void)minios_console_size(&cols, &rows);
    int width = (cols >= 68) ? 16 : 8;

    const char *path = NULL;
    uint32_t off = 0;
    int has_len = 0;
    uint32_t max_len = 0;

    if (argc >= 2)
        path = argv[1];
    if (argc >= 3)
        off = (uint32_t)strtoul(argv[2], NULL, 0);
    if (argc >= 4) {
        has_len = 1;
        max_len = (uint32_t)strtoul(argv[3], NULL, 0);
    }

    int use_stdin = (!path || strcmp(path, "-") == 0);
    if (off > 0x7FFFFFFFu) {
        printf("xxd: offset out of range\n");
        return 1;
    }
    FILE *fp = NULL;
    if (!use_stdin) {
        fp = fopen(path, "rb");
        if (!fp) {
            printf("xxd: cannot open %s\n", path);
            return 1;
        }
        if (off > 0 && fseek(fp, (long)off, SEEK_SET) != 0) {
            printf("xxd: seek failed\n");
            fclose(fp);
            return 1;
        }
    } else {
        /* Discard `off` bytes from stdin if requested. */
        uint32_t skipped = 0;
        while (skipped < off) {
            if (getchar() < 0)
                return 0;
            skipped++;
        }
    }

    uint8_t rowbuf[16];
    uint32_t pos = off;
    uint32_t done = 0;
    for (;;) {
        if (has_len && done >= max_len)
            break;
        int want = width;
        if (has_len && (uint32_t)want > max_len - done)
            want = (int)(max_len - done);
        int got = 0;
        if (use_stdin) {
            while (got < want) {
                int c = getchar();
                if (c < 0)
                    break;
                rowbuf[got++] = (uint8_t)c;
            }
        } else {
            got = (int)fread(rowbuf, 1, (size_t)want, fp);
        }
        if (got <= 0)
            break;
        dump_row(pos, rowbuf, got, width);
        pos += (uint32_t)got;
        done += (uint32_t)got;
    }

    if (fp)
        fclose(fp);
    fflush(stdout);
    return 0;
}
