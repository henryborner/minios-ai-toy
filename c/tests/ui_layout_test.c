/* Host-side checks for sdk/include/ui_layout.h (no MiniOS headers needed). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ui_layout.h"

static void test_row(void) {
    UiRect frame = { 0, 0, 100, 20 };
    UiItem items[3];
    UiRect out[3];
    int overflow = 0;
    items[0] = ui_item(ui_fixed(20), ui_flex(1));
    items[1] = ui_item(ui_flex(1), ui_flex(1));
    items[2] = ui_item(ui_fixed(30), ui_flex(1));
    ui_layout_row(&frame, items, 3, 2, 2, UI_ALIGN_STRETCH,
                  UI_JUSTIFY_START, out, &overflow);
    assert(!overflow);
    assert(out[0].x == 2 && out[0].w == 20);
    assert(out[1].x == 24 && out[1].w == 42);
    assert(out[2].x == 68 && out[2].w == 30);
    assert(out[0].y == 2 && out[0].h == 16);
}

static void test_col(void) {
    UiRect frame = { 10, 20, 40, 100 };
    UiItem items[2];
    UiRect out[2];
    int overflow = 0;
    items[0] = ui_item(ui_fixed(20), ui_fixed(10));
    items[1] = ui_item(ui_flex(1), ui_flex(1));
    ui_layout_col(&frame, items, 2, 4, 2, UI_ALIGN_CENTER,
                  UI_JUSTIFY_START, out, &overflow);
    assert(!overflow);
    assert(out[0].y == 22 && out[0].h == 20);
    assert(out[1].y == 46 && out[1].h == 72);
    assert(out[0].x == 10 + 2 + (36 - 10) / 2);
}

static void test_grid(void) {
    UiRect frame = { 0, 0, 100, 60 };
    UiSize cols[2] = { ui_fixed(40), ui_flex(1) };
    UiSize rows[2] = { ui_fixed(20), ui_flex(1) };
    UiRect cells[4];
    int overflow = 0;
    ui_layout_grid(&frame, cols, 2, rows, 2, 2, 2, 2, cells, &overflow);
    assert(!overflow);
    assert(cells[0].x == 2 && cells[0].y == 2);
    assert(cells[0].w == 40 && cells[0].h == 20);
    assert(cells[1].x == 44 && cells[1].w == 54);
    assert(cells[2].y == 24 && cells[2].h == 34);
}

static void test_text(void) {
    int w = 0, h = 0, lines = 0;
    ui_text_measure8("hello", 5, -1, &w, &h, &lines);
    assert(w == 40 && h == 8 && lines == 1);
    ui_text_measure8("abcde", 5, 24, &w, &h, &lines);
    assert(lines == 2 && w == 24 && h == 16);
    assert(ui_text_width8("abc") == 24);
}

int main(void) {
    test_row();
    test_col();
    test_grid();
    test_text();
    puts("ui_layout_test PASS");
    return 0;
}
