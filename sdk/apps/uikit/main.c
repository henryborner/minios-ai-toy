/* MiniOS 2.0 UI Toolkit Gallery (sdk/apps/uikit/main.c)
 *
 * Complete interactive showcase & regression test for <ui_kit.h>:
 *   - Top Menu Bar (File | Theme | Dialogs) with separators & shortcut hints
 *   - Toolbar (Light / Dark / Classic quick theme buttons)
 *   - Tab Bar (Controls | Table & Split)
 *   - Groupboxes, Textbox, Dropdown, SpinBox, Checkboxes, Toggle, Radios,
 *     Slider, Progress bar, Push buttons, Multi-column Table, Draggable
 *     Splitter, Vertical + Horizontal Scrollbars, Modal Confirm & Modal Prompt.
 *
 * 100% original MIT code. Integer-only, MiniCC --slim -O1 --gui safe.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <minios.h>
#include <ui_kit.h>

static const char *const k_menus[3] = { "File", "Theme", "Dialogs" };
static const char *const k_menu_file[4] = {
    "New\tCtrl+N", "Save As...\tCtrl+S", "---", "Exit\tEsc"
};
static const char *const k_menu_theme[4] = {
    "Slate", "Midnight Dark", "Modern Light", "Classic 1995"
};
static const char *const k_menu_dlg[2] = {
    "Confirm Dialog...", "Rename Prompt..."
};

static const char *const k_tabs[2] = { "Controls", "Table & Split" };
static const char *const k_modes[4] = {
    "Balanced", "Performance", "Power Saver", "Retro 1995"
};
static const char *const k_tcols[3] = { "Name", "Size", "Type" };

static const char *const k_rows[14][3] = {
    { "KERNEL.BIN",   "107 KB", "Kernel" },
    { "SHELL.MEX",    "19 KB",  "CLI App" },
    { "FILES.MEX",    "11 KB",  "GUI App" },
    { "SETTINGS.MEX", "11 KB",  "GUI App" },
    { "UIKIT.MEX",    "16 KB",  "GUI App" },
    { "TOP.MEX",      "11 KB",  "GUI App" },
    { "PAINT.MEX",    "12 KB",  "GUI App" },
    { "EDIT.MEX",     "8 KB",   "CLI App" },
    { "GAMES.MEX",    "8 KB",   "GUI App" },
    { "MPY.BIN",      "196 KB", "Python" },
    { "CC.BIN",       "490 KB", "Compiler" },
    { "README.TXT",   "2 KB",   "Text" },
    { "NOTES.TXT",    "3 KB",   "Text" },
    { "HELLO.C",      "1 KB",   "Source" }
};

int main(void) {
    if (minios_canvas_open("UI Toolkit") < 0)
        return 1;
    minios_canvas_batch(1);
    minios_canvas_capture(1);

    UiCtx ui;
    ui_ctx_init(&ui);
    int last_theme = minios_get_theme();

    int active_tab = 0;
    char name_buf[48] = "MiniOS 2.0";
    char prompt_buf[32] = "NOTES.TXT";
    int mode_idx = 0;
    int spin_sz = 12;
    int chk_snap = 1;
    int chk_sound = 0;
    int tog_auto = 1;
    int radio_align = 1;
    int slider_val = 64;
    int tbl_sel = 2;
    int tbl_scroll_y = 0;
    int tbl_scroll_x = 0;
    int split_x = 136;
    int modal_kind = 0; /* 0=none, 1=confirm, 2=prompt */
    char status[64] = "Ready - test MenuBar, SpinBox, Table & Splitter";

    while (!ui.closed) {
        struct minios_canvas_event ev;
        while (minios_canvas_event(&ev) > 0)
            ui_ctx_event(&ui, &ev);

        int tnow = minios_get_theme();
        if (tnow != last_theme) { last_theme = tnow; ui.dirty = 1; }
        if (!ui.dirty) {
            minios_canvas_wait(100);
            continue;
        }

        ui_ctx_begin_frame(&ui);
        int w = ui.w;
        int h = ui.h;
        int cur_theme = ui_theme_sync();

        /* 1. Top Menu Bar */
        int menu_xs[3] = { 4, 52, 108 };
        int open_menu = ui_menubar(&ui, 500, 0, 0, w, 22, k_menus, 3, menu_xs);

        /* 2. Quick Toolbar */
        ui_toolbar(0, 22, w, 28);
        if (ui_tool_btn(&ui, 10, 6, 25, 56, 22, "Light", cur_theme == 2)) {
            minios_kdiag("theme amber");
            strcpy(status, "Theme: Modern Light");
            ui.dirty = 1;
        }
        if (ui_tool_btn(&ui, 11, 66, 25, 52, 22, "Dark", cur_theme == 1)) {
            minios_kdiag("theme midnight");
            strcpy(status, "Theme: Midnight Dark");
            ui.dirty = 1;
        }
        if (ui_tool_btn(&ui, 12, 122, 25, 70, 22, "Classic", cur_theme == 3)) {
            minios_kdiag("theme retro");
            strcpy(status, "Theme: Classic 1995");
            ui.dirty = 1;
        }
        if (ui_tool_btn(&ui, 13, w - 156, 25, 72, 22, "Prompt", modal_kind == 2)) {
            modal_kind = 2;
            ui.dirty = 1;
        }
        if (ui_tool_btn(&ui, 14, w - 80, 25, 72, 22, "Dialog", modal_kind == 1)) {
            modal_kind = 1;
            ui.dirty = 1;
        }

        /* 3. Tab Bar */
        if (ui_tabs(&ui, 20, 0, 50, w, 24, k_tabs, 2, &active_tab, 124)) {
            strcpy(status, active_tab == 0 ? "Tab: Controls" : "Tab: Table & Split");
            ui.dirty = 1;
        }

        int body_y = 80;
        int body_h = h - body_y - 26;
        int dd_x = 0, dd_y = 0, dd_w = 0;

        if (active_tab == 0) {
            int col_w = (w - 30) / 2;
            int left_x = 10;
            int right_x = left_x + col_w + 10;

            ui_groupbox(left_x, body_y, col_w, body_h, "Inputs & Toggles");
            int ix = left_x + 12;
            int iw = col_w - 24;
            int iy = body_y + 22;

            ui_label_sec(ix, iy, "Project Name", iw);
            int tb = ui_textbox(&ui, 30, ix, iy + 11, iw, 22,
                                name_buf, sizeof(name_buf), "Type a name...");
            if (tb == 1) {
                strcpy(status, "Submitted: ");
                strncat(status, name_buf, 48);
            } else if (tb == 2) {
                strcpy(status, "Editing text input...");
            }

            iy += 40;
            ui_label_sec(ix, iy, "Profile Mode", iw);
            dd_x = ix; dd_y = iy + 11; dd_w = iw;
            ui_dropdown(&ui, 31, dd_x, dd_y, dd_w, 22, k_modes, 4, &mode_idx);

            iy += 40;
            ui_label_sec(ix, iy + 5, "Font px", 64);
            if (ui_spinbox(&ui, 35, ix + 68, iy, iw - 68, 22, 8, 32, 2, &spin_sz)) {
                char nb[12];
                ui_fmt_i32(nb, spin_sz);
                strcpy(status, "Font size: ");
                strcat(status, nb);
                strcat(status, " px");
            }

            iy += 30;
            if (ui_checkbox(&ui, 32, ix, iy, "Snap to grid", &chk_snap))
                strcpy(status, chk_snap ? "Snap to grid: ON" : "Snap to grid: OFF");
            iy += 20;
            if (ui_checkbox(&ui, 33, ix, iy, "UI sound cues", &chk_sound))
                strcpy(status, chk_sound ? "Sound cues: ON" : "Sound cues: OFF");
            iy += 22;
            if (ui_toggle(&ui, 34, ix, iy, "Auto-save", &tog_auto))
                strcpy(status, tog_auto ? "Auto-save: ENABLED" : "Auto-save: DISABLED");

            ui_groupbox(right_x, body_y, col_w, body_h, "Choices & Range");
            int rx = right_x + 12;
            int rw = col_w - 24;
            int ry = body_y + 22;

            ui_label_sec(rx, ry, "Alignment", rw);
            ry += 13;
            if (ui_radio(&ui, 40, rx, ry, "Compact", &radio_align, 0))
                strcpy(status, "Alignment: Compact");
            ry += 20;
            if (ui_radio(&ui, 41, rx, ry, "Standard", &radio_align, 1))
                strcpy(status, "Alignment: Standard");
            ry += 20;
            if (ui_radio(&ui, 42, rx, ry, "Spacious", &radio_align, 2))
                strcpy(status, "Alignment: Spacious");

            ry += 24;
            char vbuf[24], nbuf[12];
            strcpy(vbuf, "Intensity: ");
            ui_fmt_i32(nbuf, slider_val);
            strcat(vbuf, nbuf);
            strcat(vbuf, "%");
            ui_label_sec(rx, ry, vbuf, rw);
            ry += 13;
            if (ui_slider(&ui, 43, rx, ry, rw, 0, 100, &slider_val)) {
                strcpy(status, "Slider set to ");
                ui_fmt_i32(nbuf, slider_val);
                strcat(status, nbuf);
                strcat(status, "%");
            }
            ry += 22;
            ui_progress_bar(rx, ry, rw, 14, (uint32_t)slider_val, 100u, ui_accent());

            int by = body_y + body_h - 32;
            if (ui_btn(&ui, 44, rx, by, 84, 24, "Apply", 1))
                strcpy(status, "Applied settings!");
            if (ui_btn(&ui, 45, rx + 92, by, 84, 24, "Rename", 0)) {
                modal_kind = 2;
                ui.dirty = 1;
            }
        } else {
            /* Tab 2: Draggable Split Pane + Multi-Column Table + V/H Scrollbars */
            int px = 10, py = body_y, ph = body_h;
            int min_x = 96;
            int max_x = w - 180;
            if (max_x < min_x) {
                min_x = w / 3;
                max_x = (w * 2) / 3;
                if (max_x < min_x)
                    max_x = min_x;
            }
            if (split_x < min_x) split_x = min_x;
            if (split_x > max_x) split_x = max_x;
            if (ui_splitter_v(&ui, 70, py, ph, min_x, max_x, &split_x))
                strcpy(status, "Resized split pane");

            /* Left pane: inspector card */
            int lw = split_x - px - 5;
            ui_panel(px, py, lw, ph);
            ui_panel_header(px, py, lw, "Inspector");
            ui_label(px + 10, py + 30, k_rows[tbl_sel][0], lw - 20);
            ui_label_sec(px + 10, py + 48, "Size:", lw - 20);
            ui_label(px + 54, py + 48, k_rows[tbl_sel][1], lw - 62);
            ui_label_sec(px + 10, py + 64, "Kind:", lw - 20);
            ui_label(px + 54, py + 64, k_rows[tbl_sel][2], lw - 62);
            if (ui_btn(&ui, 71, px + 10, py + ph - 34, lw - 20, 24, "Rename..", 0)) {
                strncpy(prompt_buf, k_rows[tbl_sel][0], sizeof(prompt_buf) - 1);
                prompt_buf[sizeof(prompt_buf) - 1] = '\0';
                modal_kind = 2;
                ui.dirty = 1;
            }

            /* Right pane: multi-column table + V & H scrollbars */
            int tx = split_x + 5;
            int tw = w - tx - 10;
            ui_well(tx, py, tw, ph);

            int sb = 16;
            int hdr_h = 20;
            int row_h = 20;
            int inner_w = tw - sb - 4;
            int inner_h = ph - hdr_h - sb - 4;
            int visible = inner_h / row_h;
            if (visible < 1) visible = 1;

            int col_w[3] = { 116, 68, 84 };
            ui_table_header(tx + 2, py + 2, inner_w, hdr_h, k_tcols, col_w, 3);

            if (ui_scrollbar_v(&ui, 72, tx + tw - sb - 2, py + 2, ph - sb - 4,
                               14, visible, &tbl_scroll_y))
                strcpy(status, "Scrolled table vertically");
            if (ui_scrollbar_h(&ui, 73, tx + 2, py + ph - sb - 2, tw - sb - 4,
                               300, inner_w, &tbl_scroll_x))
                strcpy(status, "Scrolled table horizontally");

            for (int i = 0; i < visible; i++) {
                int idx = tbl_scroll_y + i;
                if (idx >= 14) break;
                int act = ui_table_row(&ui, 100 + idx, tx + 2,
                                       py + 2 + hdr_h + i * row_h,
                                       inner_w, row_h, k_rows[idx], col_w, 3,
                                       idx == tbl_sel);
                if (act == 1) {
                    tbl_sel = idx;
                    strcpy(status, "Selected: ");
                    strcat(status, k_rows[idx][0]);
                } else if (act == 2) {
                    tbl_sel = idx;
                    strncpy(prompt_buf, k_rows[idx][0], sizeof(prompt_buf) - 1);
                    prompt_buf[sizeof(prompt_buf) - 1] = '\0';
                    modal_kind = 2;
                    ui.dirty = 1;
                }
            }
        }

        /* 4. Bottom Status Bar */
        ui_statusbar(0, h - 22, w, 22, status);

        /* 5. Overlays (Dropdown, Menu Bar Popups, Modals) */
        if (active_tab == 0 && dd_w > 0) {
            if (ui_dropdown_popup(&ui, 31, dd_x, dd_y + 22, dd_w, 20,
                                  k_modes, 4, &mode_idx)) {
                strcpy(status, "Mode: ");
                strcat(status, k_modes[mode_idx]);
            }
        }

        if (open_menu == 0) {
            int mi = ui_menu_popup(&ui, 500, menu_xs[0], 22, 168, k_menu_file, 4);
            if (mi == 0) strcpy(status, "Menu: New document");
            else if (mi == 1) { modal_kind = 2; ui.dirty = 1; }
            else if (mi == 3) ui.closed = 1;
        } else if (open_menu == 1) {
            int mi = ui_menu_popup(&ui, 501, menu_xs[1], 22, 148, k_menu_theme, 4);
            if (mi == 0) { minios_kdiag("theme classic"); strcpy(status, "Theme: Slate"); ui.dirty = 1; }
            else if (mi == 1) { minios_kdiag("theme midnight"); strcpy(status, "Theme: Midnight Dark"); ui.dirty = 1; }
            else if (mi == 2) { minios_kdiag("theme amber"); strcpy(status, "Theme: Modern Light"); ui.dirty = 1; }
            else if (mi == 3) { minios_kdiag("theme retro"); strcpy(status, "Theme: Classic 1995"); ui.dirty = 1; }
        } else if (open_menu == 2) {
            int mi = ui_menu_popup(&ui, 502, menu_xs[2], 22, 158, k_menu_dlg, 2);
            if (mi == 0) { modal_kind = 1; ui.dirty = 1; }
            else if (mi == 1) { modal_kind = 2; ui.dirty = 1; }
        }

        ui.modal_active = 0;
        if (modal_kind == 1) {
            int mres = ui_modal_confirm(&ui, 200, "Confirm Action",
                                        "Apply new UI Toolkit settings?",
                                        "All widgets adapt to the active theme.",
                                        "Apply", "Cancel");
            if (mres == 1) {
                modal_kind = 0;
                strcpy(status, "Modal: Confirmed (Apply)");
                ui.dirty = 1;
            } else if (mres == -1) {
                modal_kind = 0;
                strcpy(status, "Modal: Cancelled");
                ui.dirty = 1;
            }
        } else if (modal_kind == 2) {
            int mres = ui_modal_prompt(&ui, 220, "Rename File",
                                       "Enter new filename (<= 15 chars):",
                                       prompt_buf, sizeof(prompt_buf),
                                       "Save", "Cancel");
            if (mres == 1) {
                modal_kind = 0;
                strcpy(status, "Renamed to: ");
                strncat(status, prompt_buf, 40);
                ui.dirty = 1;
            } else if (mres == -1) {
                modal_kind = 0;
                strcpy(status, "Rename cancelled");
                ui.dirty = 1;
            }
        }

        ui_ctx_end_frame(&ui);
    }

    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    return 0;
}
