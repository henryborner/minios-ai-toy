/* Phase 2B fixture: a child that never returns on its own.
 *
 * `SPINNY.MEX` exists so the ABI suite can prove that minios_kill() really
 * terminates a live Ring-3 task.
 *
 * 100% original MIT code.
 */
#include <minios.h>

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    for (;;)
        minios_sleep_ms(50);
    return 0;
}
