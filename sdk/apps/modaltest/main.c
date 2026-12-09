/* Modal blocking regression: an external click on the owner must not reach it. */
#include <minios.h>
#include <string.h>

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    minios_win_t main_w = minios_win_create("ModalTest", 300, 190, 0, 0);
    minios_win_t modal = minios_win_create("Blocking", 260, 160,
                                           MINIOS_WIN_MODAL | MINIOS_WIN_DIALOG,
                                           main_w);
    if (!main_w || !modal)
        goto fail;

    int owner_clicked = 0;
    for (int i = 0; i < 220; i++) {
        struct minios_canvas_event ev;
        while (minios_win_event(main_w, &ev)) {
            if (ev.type == MINIOS_EV_MOUSE_DOWN || ev.type == MINIOS_EV_MOUSE_UP)
                owner_clicked = 1;
        }
        while (minios_win_event(modal, &ev)) {
            /* keep the modal queue drained */
        }
        minios_sleep_ms(10);
    }

    minios_win_destroy(modal);
    minios_win_destroy(main_w);
    if (!owner_clicked) {
        const char *ok = "[modaltest] PASS\n";
        minios_serial_write(ok, (uint32_t)strlen(ok));
        return 0;
    }
fail:
    {
        const char *bad = "[modaltest] FAIL\n";
        minios_serial_write(bad, (uint32_t)strlen(bad));
    }
    return 1;
}
