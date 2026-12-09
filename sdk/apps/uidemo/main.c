/* UiApp demo: main + tool + app-modal window. */
#include <minios.h>
#include <ui_app.h>
#include <string.h>

static UiApp g_app;
static UiWindow *g_main;
static UiWindow *g_tool;
static UiWindow *g_modal;
static UiWindow *g_modal2;
static int g_frames;
static int g_modal_done;

static void draw_main(UiWindow *w)
{
    minios_canvas_clear(MINIOS_COL_BLUE);
    minios_canvas_text(8, 8, "UiApp main", MINIOS_COL_WHITE);
    minios_canvas_rect(8, 28, 120, 10, MINIOS_COL_WHITE);
    if (ui_btn(&w->ui, 1, 8, 48, 90, 22, "Tool", 0))
        ui_app_focus(g_tool);
}

static void draw_tool(UiWindow *w)
{
    (void)w;
    minios_canvas_clear(MINIOS_COL_GREEN);
    minios_canvas_text(8, 8, "Tool window", MINIOS_COL_BLACK);
    minios_canvas_rect(8, 28, 80, 8, MINIOS_COL_BLACK);
}

static void draw_modal(UiWindow *w)
{
    minios_canvas_clear(MINIOS_COL_DARKGRAY);
    minios_canvas_text(8, 8, "Modal dialog", MINIOS_COL_WHITE);
    minios_canvas_text(8, 24, "Owner input blocked", MINIOS_COL_LIGHTGRAY);
    if (ui_btn(&w->ui, 2, 8, 44, 100, 22, "Close", 1))
        g_modal_done = 1;
}

static int on_main_close(UiWindow *w)
{
    (void)w;
    return 1;
}

static int on_modal_close(UiWindow *w)
{
    (void)w;
    g_modal_done = 1;
    return 0; /* app closes it explicitly */
}

static int on_main_event(UiWindow *w, const struct minios_canvas_event *ev)
{
    (void)w;
    (void)ev;
    return 0;
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    ui_app_init(&g_app);
    g_main = ui_app_create(&g_app, "UiApp Main", 300, 190, 0, 0,
                           NULL, on_main_event, draw_main, on_main_close);
    if (!g_main)
        goto fail;
    g_tool = ui_app_create(&g_app, "UiApp Tool", 220, 150,
                           MINIOS_WIN_TOOL, g_main, NULL, NULL, draw_tool, NULL);
    if (!g_tool)
        goto fail;

    for (g_frames = 0; g_frames < 100; g_frames++) {
        if (g_frames == 20 && !g_modal) {
            g_modal = ui_app_create(&g_app, "UiApp Modal", 260, 160,
                                    MINIOS_WIN_MODAL | MINIOS_WIN_DIALOG,
                                    g_main, NULL, NULL, draw_modal, on_modal_close);
        }
        if (g_frames == 30 && g_modal && !g_modal2) {
            g_modal2 = ui_app_create(&g_app, "UiApp Modal 2", 240, 140,
                                     MINIOS_WIN_MODAL | MINIOS_WIN_DIALOG,
                                     g_modal, NULL, NULL, draw_modal, on_modal_close);
        }
        if (g_frames == 40 && g_modal2) {
            ui_app_destroy(&g_app, g_modal2);
            g_modal2 = NULL;
        }
        if (g_frames == 55 && g_modal) {
            ui_app_destroy(&g_app, g_modal);
            g_modal = NULL;
        }
        if (g_modal_done && g_modal) {
            ui_app_destroy(&g_app, g_modal);
            g_modal = NULL;
        }
        ui_app_pump(&g_app, 16);
    }

    if (g_modal2)
        ui_app_destroy(&g_app, g_modal2);
    if (g_modal)
        ui_app_destroy(&g_app, g_modal);
    if (g_tool)
        ui_app_destroy(&g_app, g_tool);
    if (g_main)
        ui_app_destroy(&g_app, g_main);
    {
        const char *ok = "[uidemo] PASS\n";
        minios_serial_write(ok, (uint32_t)strlen(ok));
    }
    return 0;

fail:
    {
        const char *bad = "[uidemo] FAIL create\n";
        minios_serial_write(bad, (uint32_t)strlen(bad));
    }
    return 1;
}
