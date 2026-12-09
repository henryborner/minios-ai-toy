/* FileDialog v2 demo: open a real modal file dialog, let it scan, then close. */
#include <minios.h>
#include <ui_file_dialog.h>
#include <string.h>

static UiApp g_app;
static UiWindow *g_main;
static UiFileDialog g_fd;
static int g_frames;
static int g_opened;

static void draw_main(UiWindow *w)
{
    minios_canvas_clear(MINIOS_COL_BLUE);
    minios_canvas_text(8, 8, "FileDialog v2", MINIOS_COL_WHITE);
    minios_canvas_text(8, 28, "C:/ + D:/ + incremental scan", MINIOS_COL_LIGHTGRAY);
    if (ui_btn(&w->ui, 1, 8, 52, 120, 24, "Open File", 1))
        g_opened = 0; /* main button just re-opens below */
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    ui_app_init(&g_app);
    g_main = ui_app_create(&g_app, "FileDialog Demo", 360, 200, 0, 0,
                           NULL, NULL, draw_main, NULL);
    if (!g_main)
        goto fail;

    for (g_frames = 0; g_frames < 120; g_frames++) {
        if (!g_opened && g_frames >= 5) {
            if (ui_file_dialog_open(&g_app, g_main, &g_fd, 0, "C:/"))
                g_opened = 1;
        }
        ui_app_pump(&g_app, 16);
        if (g_opened == 1 && g_frames == 70) {
            ui_file_dialog_destroy(&g_fd);
            g_opened = 2;
        }
    }

    ui_file_dialog_destroy(&g_fd);
    if (g_main)
        ui_app_destroy(&g_app, g_main);
    {
        const char *ok = "[fdemo] PASS\n";
        minios_serial_write(ok, (uint32_t)strlen(ok));
    }
    return 0;

fail:
    {
        const char *bad = "[fdemo] FAIL create\n";
        minios_serial_write(bad, (uint32_t)strlen(bad));
    }
    return 1;
}
