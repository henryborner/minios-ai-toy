/* Phase 2B fixture: native `.MEX` pipe producer.
 *
 * `PPROD.MEX <pipe_id>` writes a fixed message into the kernel pipe and exits
 * with status 7 so the parent can validate both the payload and the exit
 * status after minios_wait().
 *
 * 100% original MIT code.
 */
#include <stdlib.h>
#include <string.h>
#include <minios.h>

int main(int argc, char **argv)
{
    static const char message[] = "PIPE-OK-42";
    int pipe_id = 2;
    int n;

    if (argc > 1)
        pipe_id = atoi(argv[1]);
    n = minios_pipe(MINIOS_PIPE_WRITE, pipe_id, (void *)message,
                    (unsigned int)(sizeof(message) - 1));
    minios_pipe(MINIOS_PIPE_CLOSE_WRITE, pipe_id, NULL, 0);
    return n == (int)(sizeof(message) - 1) ? 7 : 9;
}
