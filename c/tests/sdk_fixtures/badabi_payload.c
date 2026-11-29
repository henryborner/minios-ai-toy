/* Phase 2B fixture: a normal, well-formed `.MEX` payload.
 *
 * The test rewrites its `MEX1.abi_ver` field to 99 to prove that MiniOS rejects
 * future ABI images cleanly.  If it ever runs, it writes a loud marker to COM1
 * and keeps a task alive, which makes an accidental acceptance obvious.
 *
 * 100% original MIT code.
 */
#include <string.h>
#include <minios.h>

int main(void)
{
    const char *marker = "[badabi] EXECUTED\n";

    minios_serial_write(marker, (unsigned int)strlen(marker));
    for (;;)
        minios_sleep_ms(100);
    return 0;
}
