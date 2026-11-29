/* Phase 2B fixture: binary-safe serial upload probe.
 *
 * The static table contains Ctrl-Z (0x1A), NUL and 0xFF bytes, so the compiled
 * image is guaranteed to exercise the `uploadb` byte-count protocol instead
 * of the old 0x1A-terminated text upload.  Build it with `--no-compress`.
 *
 * 100% original MIT code.
 */
#include <string.h>
#include <minios.h>

static const unsigned char payload[4] = { 0x1A, 0x00, 0xFF, 0x1A };

int main(void)
{
    const char *pass = "[uploadb-mex] PASS\n";
    const char *fail = "[uploadb-mex] FAIL\n";
    unsigned int sum;
    int ok;

    sum = (unsigned int)payload[0] ^ (unsigned int)payload[1]
        ^ (unsigned int)payload[2] ^ (unsigned int)payload[3];
    ok = (payload[0] == 0x1A && payload[1] == 0x00 &&
          payload[2] == 0xFF && payload[3] == 0x1A &&
          sum == (0x1Au ^ 0x00u ^ 0xFFu ^ 0x1Au));

    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}
