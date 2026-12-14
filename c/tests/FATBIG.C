/* Stage-3 I3 probe: write a 1 MiB file to the FAT32 data disk (D:), read it
 * back and compare.  Built on the host with minicc_host and shipped on the
 * data disk; run inside the guest as `exec D:/FATBIG.BIN`.
 *
 * 100% original MIT code.  Keep it UB-free.
 */
#include <stdio.h>
#include <minios.h>

static char buf[4096];

int main(void)
{
    unsigned int i, j;
    FILE *f = fopen("D:/BIG.BIN", "wb");

    if (!f) {
        minios_serial_write("FATBIG:FAIL\n", 12);
        return 1;
    }
    for (i = 0; i < sizeof(buf); i++)
        buf[i] = (char)(i * 31u + 7u);
    for (j = 0; j < 256; j++) {              /* 256 x 4 KiB = 1 MiB */
        if (fwrite(buf, 1, sizeof(buf), f) != sizeof(buf)) {
            fclose(f);
            minios_serial_write("FATBIG:FAIL\n", 12);
            return 1;
        }
    }
    fclose(f);

    f = fopen("D:/BIG.BIN", "rb");
    if (!f) {
        minios_serial_write("FATBIG:FAIL\n", 12);
        return 1;
    }
    for (j = 0; j < 256; j++) {
        if (fread(buf, 1, sizeof(buf), f) != sizeof(buf))
            goto fail;
        for (i = 0; i < sizeof(buf); i++)
            if ((unsigned char)buf[i] != (unsigned char)(i * 31u + 7u))
                goto fail;
    }
    fclose(f);
    minios_serial_write("FATBIG:OK\n", 10);
    return 0;

fail:
    fclose(f);
    minios_serial_write("FATBIG:FAIL\n", 12);
    return 1;
}
