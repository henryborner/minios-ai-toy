/* WM [x] regression fixture: wait for a real close request from task 0. */
#include <minios.h>
#include <string.h>

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    minios_win_t w = minios_win_create("CloseTest", 300, 190, 0, 0);
    if (!w)
        goto fail;
    minios_canvas_bind(w);
    minios_canvas_batch(1);
    minios_canvas_clear(MINIOS_COL_BLUE);
    minios_canvas_text(8, 8, "Click the title-bar [x]", MINIOS_COL_WHITE);
    minios_canvas_present();
    minios_canvas_batch(0);

    for (int i = 0; i < 400; i++) {
        struct minios_canvas_event ev;
        while (minios_win_event(w, &ev)) {
            if (ev.type == MINIOS_EV_CLOSE || ev.closed) {
                minios_win_destroy(w);
                const char *ok = "[closetest] PASS\n";
                minios_serial_write(ok, (uint32_t)strlen(ok));
                return 0;
            }
        }
        minios_sleep_ms(10);
    }
    minios_win_destroy(w);
fail:
    {
        const char *bad = "[closetest] FAIL\n";
        minios_serial_write(bad, (uint32_t)strlen(bad));
    }
    return 1;
}
