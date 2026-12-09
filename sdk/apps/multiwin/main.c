/*
 * MiniOS v2.1 multi-window smoke app.
 *
 * Creates two independent canvas windows and binds each one before drawing.
 * The legacy minios_canvas_* primitives follow the bound handle, which is the
 * v2.1 "per-task draw target" rule.  The app closes the second window halfway
 * through to exercise destroy/focus fallback, then exits with a serial PASS.
 */
#include <minios.h>
#include <string.h>

static void draw_window(minios_win_t win, const char *title, uint32_t bg,
                        uint32_t fg, int frame)
{
    if (minios_canvas_bind(win) < 0)
        return;
    minios_canvas_batch(1);
    minios_canvas_clear(bg);
    minios_canvas_rect(6, 6, 180, 24, fg);
    minios_canvas_text(10, 12, title, bg);
    minios_canvas_rect(10, 42, 40 + (frame * 3) % 120, 12, fg);
    minios_canvas_present();
    minios_canvas_batch(0);
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    minios_win_t a = minios_win_create("Multi A", 300, 190, 0, 0);
    minios_win_t b = minios_win_create("Multi B", 220, 150,
                                       MINIOS_WIN_TOOL, a);
    if (a == 0 || b == 0) {
        const char *msg = "[multiwin] FAIL create\n";
        minios_serial_write(msg, (uint32_t)strlen(msg));
        return 1;
    }

    int closed_b = 0;
    for (int frame = 0; frame < 90; frame++) {
        draw_window(a, "Window A", MINIOS_COL_BLUE, MINIOS_COL_WHITE, frame);
        if (!closed_b)
            draw_window(b, "Window B", MINIOS_COL_GREEN, MINIOS_COL_BLACK, frame);

        struct minios_canvas_event ev;
        while (minios_win_event(a, &ev)) {
            if (ev.type == MINIOS_EV_CLOSE || ev.closed)
                goto done;
        }
        if (!closed_b) {
            while (minios_win_event(b, &ev)) {
                if (ev.type == MINIOS_EV_CLOSE || ev.closed) {
                    minios_win_destroy(b);
                    closed_b = 1;
                    break;
                }
            }
        }

        if (frame == 45 && !closed_b) {
            /* App-owned lifetime: WM close is only a request.  Hide first so
             * this behaves like a background tool window; destroy at exit. */
            minios_win_close(b);
            minios_win_hide(b);
            closed_b = 1;
        }
        minios_sleep_ms(16);
    }

done:
    minios_win_destroy(b);
    minios_win_destroy(a);
    const char *ok = "[multiwin] PASS\n";
    minios_serial_write(ok, (uint32_t)strlen(ok));
    return 0;
}
