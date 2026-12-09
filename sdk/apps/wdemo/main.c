/* Compound widget demo: TreeView + PropertyGrid + Toast. */
#include <minios.h>
#include <ui_app.h>
#include <ui_widgets_extra.h>
#include <string.h>

static UiApp g_app;
static UiWindow *g_win;
static UiTreeView g_tree;
static UiTreeView g_props_tree;
static UiToasts g_toasts;
static UiProp g_props[3];
static int g_prop_sel;
static int g_frames;

static UiTreeNode g_root = { "Root", 1, 0, UI_TREE_EXPANDED,
                             NULL, NULL, NULL, NULL };
static UiTreeNode g_a = { "Alpha", 2, 1, 0, &g_root, NULL, NULL, NULL };
static UiTreeNode g_b = { "Beta", 3, 1, UI_TREE_EXPANDED, &g_root, NULL, NULL, NULL };
static UiTreeNode g_b1 = { "Beta-1", 4, 2, 0, &g_b, NULL, NULL, NULL };
static UiTreeNode g_c = { "Gamma", 5, 1, 0, &g_root, NULL, NULL, NULL };

static void build_tree(void)
{
    g_root.first = &g_a;
    g_a.next = &g_b;
    g_b.next = &g_c;
    g_b.first = &g_b1;
    g_a.flags |= UI_TREE_HAS_CHILDREN;
    g_b.flags |= UI_TREE_HAS_CHILDREN;
    ui_tree_init(&g_tree, &g_root, 18);
}

static void draw_main(UiWindow *w)
{
    minios_canvas_clear(MINIOS_COL_BLUE);
    minios_canvas_text(8, 6, "Tree / Properties / Toast", MINIOS_COL_WHITE);
    UiRect tr = { 8, 24, 150, 120 };
    ui_tree_draw(&g_tree, &w->ui, tr);
    if (ui_tree_key(&g_tree, w->ui.key))
        w->dirty = 1;
    UiRect pr = { 170, 24, w->ui.w - 178, 120 };
    if (ui_property_grid(&w->ui, 500, pr, g_props, 3, &g_prop_sel))
        w->dirty = 1;
    ui_toast_draw(&w->ui, &g_toasts);
    w->dirty = 1; /* tiny demo: keep toast/clock fresh */
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    build_tree();
    ui_toasts_init(&g_toasts);
    g_props[0].label = "Name"; strcpy(g_props[0].value, "MiniOS"); g_props[0].editable = 1;
    g_props[1].label = "Version"; strcpy(g_props[1].value, "2.0"); g_props[1].editable = 1;
    g_props[2].label = "Status"; strcpy(g_props[2].value, "running"); g_props[2].editable = 0;
    ui_app_init(&g_app);
    g_win = ui_app_create(&g_app, "Widgets", 420, 200, 0, 0,
                          NULL, NULL, draw_main, NULL);
    if (!g_win)
        goto fail;
    ui_toast_push(&g_toasts, "Toast: widgets ready", 1, 1800);
    for (g_frames = 0; g_frames < 100; g_frames++)
        ui_app_pump(&g_app, 16);
    ui_app_destroy(&g_app, g_win);
    {
        const char *ok = "[wdemo] PASS\n";
        minios_serial_write(ok, (uint32_t)strlen(ok));
    }
    return 0;

fail:
    {
        const char *bad = "[wdemo] FAIL\n";
        minios_serial_write(bad, (uint32_t)strlen(bad));
    }
    return 1;
}
