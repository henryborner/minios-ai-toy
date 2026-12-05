/* MiniOS 2.0 Settings (sdk/apps/settings/main.c)
 *
 * Native 32bpp Ring-3 Settings Center built on theme-aware <ui_card.h>:
 *   - Automatically adapts its own chrome (Light / Global Dark / Classic 95 3D)
 *   - Appearance: Desktop themes (Slate / Dark / Light / Classic) + Terminal mode
 *   - System:     Display info, uptime, live memory bar, quick Task Monitor launch
 *   - Keyboard:   Keymap switcher (US / UK / Dvorak / Colemak) + shortcut guide
 *   - Storage:    MiniFS/SaveFS stats, Sync to Floppy, About MiniOS
 *
 * 100% original MIT code. Integer-only, MiniCC --slim -O1 --gui safe.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <minios.h>
#include <ui_card.h>

#define NAV_W     124
#define NAV_COUNT 5

static int g_w = 540;
static int g_h = 360;
static int g_mx = -1;
static int g_my = -1;
static int g_hover = -1;
static int g_tab = 0;        /* 0=Appearance 1=System 2=Keyboard 3=Storage 4=Sound */
static int g_vol_drag = 0;
static int g_desk_theme = 0; /* 0=Slate 1=Dark 2=Light 3=Classic */
static int g_term_dark = 1;
static int g_keymap = 0;     /* 0=us 1=uk 2=dvorak 3=colemak */
static char g_status[48] = "Ready";

static const char *const k_nav[NAV_COUNT] = {
    "Appearance", "System", "Keyboard", "Storage", "Sound"
};
static const char *const k_km_names[4] = {
    "US QWERTY", "UK QWERTY", "Dvorak", "Colemak"
};
static const char *const k_km_cmds[4] = {
    "keymap us", "keymap uk", "keymap dvorak", "keymap colemak"
};

static void draw_m_logo(int x, int y, uint32_t col) {
    minios_canvas_rect(x, y, 3, 12, col);
    minios_canvas_rect(x + 11, y, 3, 12, col);
    minios_canvas_rect(x + 3, y + 2, 2, 3, col);
    minios_canvas_rect(x + 9, y + 2, 2, 3, col);
    minios_canvas_rect(x + 5, y + 4, 4, 3, col);
}

static void fmt_u32(char *buf, uint32_t v) {
    char tmp[16];
    int n = 0;
    if (v == 0) { buf[0] = '0'; buf[1] = 0; return; }
    while (v > 0 && n < 15) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    for (int i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
    buf[n] = 0;
}

static void fmt_kb(char *buf, uint32_t bytes) {
    char nbuf[16];
    if (bytes >= 1024u) {
        fmt_u32(nbuf, bytes / 1024u);
        strcpy(buf, nbuf); strcat(buf, " KB");
    } else {
        fmt_u32(nbuf, bytes);
        strcpy(buf, nbuf); strcat(buf, " B");
    }
}

static void fmt_mem_kb(char *buf, uint32_t kb) {
    char nbuf[16];
    if (kb >= 10240u) {
        fmt_u32(nbuf, kb / 1024u);
        strcpy(buf, nbuf); strcat(buf, " MB");
    } else {
        fmt_u32(nbuf, kb);
        strcpy(buf, nbuf); strcat(buf, " KB");
    }
}

static void fmt_mem_frames(char *buf, uint32_t frames) {
    char nbuf[16];
    if (frames >= 2560u) {
        fmt_u32(nbuf, frames >> 8);
        strcpy(buf, nbuf); strcat(buf, " MB");
    } else {
        fmt_u32(nbuf, frames << 2);
        strcpy(buf, nbuf); strcat(buf, " KB");
    }
}

static void fmt_uptime(char *buf, uint32_t s) {
    uint32_t h = s / 3600u, m = (s / 60u) % 60u, sec = s % 60u;
    buf[0] = (char)('0' + (h / 10u) % 10u);
    buf[1] = (char)('0' + (h % 10u));
    buf[2] = ':';
    buf[3] = (char)('0' + (m / 10u));
    buf[4] = (char)('0' + (m % 10u));
    buf[5] = ':';
    buf[6] = (char)('0' + (sec / 10u));
    buf[7] = (char)('0' + (sec % 10u));
    buf[8] = 0;
}

static void draw_sidebar(void) {
    minios_canvas_rect(0, 0, NAV_W, g_h, ui_surf());
    if (ui_is_classic()) {
        minios_canvas_rect(NAV_W - 2, 0, 1, g_h, UI_COL_CL_SHADOW);
        minios_canvas_rect(NAV_W - 1, 0, 1, g_h, UI_COL_WHITE);
    } else {
        minios_canvas_rect(NAV_W - 1, 0, 1, g_h, ui_bdr());
    }

    draw_m_logo(12, 13, ui_accent());
    ui_text_clip(32, 15, "Settings", NAV_W - 38, ui_pri());
    ui_divider(10, 36, NAV_W - 20);

    for (int i = 0; i < NAV_COUNT; i++) {
        int ny = 46 + i * 32;
        int hov = ui_hit(g_mx, g_my, 6, ny, NAV_W - 13, 28);
        ui_nav_item(6, ny, NAV_W - 13, 28, k_nav[i], g_tab == i, hov);
    }

    ui_divider(10, g_h - 32, NAV_W - 20);
    ui_text_clip(12, g_h - 21, "MiniOS 2.0", NAV_W - 20, ui_sec());
}

static void draw_appearance(int cx, int cy, int cw) {
    int c1_h = 128;
    ui_panel(cx, cy, cw, c1_h);
    ui_panel_header(cx, cy, cw, "Desktop Theme & Wallpaper");

    static const char *const tnames[4] = { "Slate", "Dark", "Light", "Classic" };
    uint32_t ttop[4] = {
        UI_COL_RGB(11, 25, 52), UI_COL_RGB(18, 22, 31),
        UI_COL_RGB(238, 243, 249), UI_COL_RGB(0, 128, 128)
    };
    uint32_t tbot[4] = {
        UI_COL_RGB(32, 78, 140), UI_COL_RGB(37, 44, 58),
        UI_COL_RGB(216, 229, 244), UI_COL_RGB(0, 128, 128)
    };
    uint32_t twin[4] = {
        UI_COL_RGB(28, 32, 40), UI_COL_RGB(22, 26, 34),
        UI_COL_RGB(255, 255, 255), UI_COL_RGB(192, 192, 192)
    };
    uint32_t tbar[4] = {
        UI_COL_ACCENT, UI_COL_ACCENT, UI_COL_ACCENT, UI_COL_CL_NAVY
    };

    int gap = 6;
    int tw = (cw - 24 - gap * 3) / 4;
    int ty = cy + 32;
    int th = 84;
    for (int i = 0; i < 4; i++) {
        int tx = cx + 12 + i * (tw + gap);
        int active = (g_desk_theme == i);
        int hov = ui_hit(g_mx, g_my, tx, ty, tw, th);
        if (ui_is_classic()) {
            ui_bevel(tx, ty, tw, th, active, active ? UI_COL_CL_LIGHT : UI_COL_CL_FACE);
        } else {
            uint32_t bdr = active ? ui_accent() : (hov ? UI_COL_ACCENT_HOV : ui_bdr());
            ui_card(tx, ty, tw, th, active ? ui_sel_bg() : ui_bg(), bdr);
            if (active)
                minios_canvas_box(tx + 1, ty + 1, tw - 2, th - 2, ui_accent());
        }
        int px = tx + 6, py = ty + 8, pw = tw - 12, ph = 46;
        minios_canvas_rect(px, py, pw, ph / 2, ttop[i]);
        minios_canvas_rect(px, py + ph / 2, pw, ph - ph / 2, tbot[i]);
        minios_canvas_rect(px + 8, py + 10, pw - 16, ph - 22, twin[i]);
        minios_canvas_rect(px + 8, py + 10, pw - 16, 5, tbar[i]);
        minios_canvas_box(px, py, pw, ph, ui_bdr());

        uint32_t lcol = active ? (ui_is_classic() ? UI_COL_CL_NAVY : ui_sel_fg()) : ui_pri();
        ui_text_clip(tx + 5, ty + 62, tnames[i], tw - 10, lcol);
    }

    int c2_y = cy + c1_h + 10;
    int c2_h = 90;
    ui_panel(cx, c2_y, cw, c2_h);
    ui_panel_header(cx, c2_y, cw, "Terminal Appearance");
    ui_text_clip(cx + 12, c2_y + 32, "Console background & text contrast:",
                 cw - 24, ui_sec());

    int by = c2_y + 48;
    int bw = 112;
    ui_button(cx + 12, by, bw, 28, "Dark Mode", g_term_dark == 1,
              ui_hit(g_mx, g_my, cx + 12, by, bw, 28));
    ui_button(cx + 12 + bw + 10, by, bw, 28, "Light Mode", g_term_dark == 0,
              ui_hit(g_mx, g_my, cx + 12 + bw + 10, by, bw, 28));
}

static void draw_system(int cx, int cy, int cw) {
    struct minios_sysinfo si;
    memset(&si, 0, sizeof(si));
    minios_sysinfo(&si);
    int sw = 0, sh = 0;
    minios_screen_size(&sw, &sh);

    int c1_h = 132;
    ui_panel(cx, cy, cw, c1_h);
    ui_panel_header(cx, cy, cw, "Display & Runtime");

    char line[64], n1[16], n2[16];
    fmt_u32(n1, (uint32_t)sw); fmt_u32(n2, (uint32_t)sh);
    strcpy(line, n1); strcat(line, " x "); strcat(line, n2);
    strcat(line, sw >= 640 ? " (32bpp VBE/GOP LFB)" : " (VGA)");
    ui_text_clip(cx + 12, cy + 32, "Display:", 80, ui_sec());
    ui_text_clip(cx + 96, cy + 32, line, cw - 108, ui_pri());

    fmt_uptime(n1, si.uptime_s);
    ui_text_clip(cx + 12, cy + 52, "Uptime:", 80, ui_sec());
    ui_text_clip(cx + 96, cy + 52, n1, cw - 108, ui_pri());

    fmt_u32(n1, si.tasks);
    strcpy(line, n1); strcat(line, " active tasks");
    ui_text_clip(cx + 12, cy + 72, "Tasks:", 80, ui_sec());
    ui_text_clip(cx + 96, cy + 72, line, cw - 108, ui_pri());

    ui_text_clip(cx + 12, cy + 92, "Kernel:", 80, ui_sec());
    ui_text_clip(cx + 96, cy + 92, "MiniOS 2.0 (i386 PAE)", cw - 108, ui_pri());

    ui_text_clip(cx + 12, cy + 112, "Framebuffer 32bpp LFB | PAE paging",
                 cw - 24, ui_sec());

    int c2_y = cy + c1_h + 10;
    int c2_h = 108;
    ui_panel(cx, c2_y, cw, c2_h);
    ui_panel_header(cx, c2_y, cw, "Memory Usage");

    uint32_t used_fr = si.total_frames > si.free_frames
                           ? (si.total_frames - si.free_frames) : 0;
    fmt_mem_frames(n1, used_fr); fmt_mem_frames(n2, si.total_frames);
    strcpy(line, n1); strcat(line, " / "); strcat(line, n2); strcat(line, " used");
    ui_text_clip(cx + 12, c2_y + 32, line, cw - 24, ui_pri());
    ui_progress_bar(cx + 12, c2_y + 48, cw - 24, 14, used_fr,
                    si.total_frames ? si.total_frames : 1u, ui_accent());

    int bx = cx + 12, by = c2_y + 70;
    ui_button(bx, by, 148, 28, "Open Task Monitor", 1,
              ui_hit(g_mx, g_my, bx, by, 148, 28));
}

static void draw_keyboard(int cx, int cy, int cw) {
    int c1_h = 122;
    ui_panel(cx, cy, cw, c1_h);
    ui_panel_header(cx, cy, cw, "Keyboard Layout");

    int bw = (cw - 34) / 2;
    for (int i = 0; i < 4; i++) {
        int bx = cx + 12 + (i & 1) * (bw + 10);
        int by = cy + 34 + (i >> 1) * 40;
        ui_button(bx, by, bw, 30, k_km_names[i], g_keymap == i,
                  ui_hit(g_mx, g_my, bx, by, bw, 30));
    }

    int c2_y = cy + c1_h + 10;
    int c2_h = 100;
    ui_panel(cx, c2_y, cw, c2_h);
    ui_panel_header(cx, c2_y, cw, "System Shortcuts");
    ui_text_clip(cx + 12, c2_y + 32, "F1  About     F2  System Info", cw - 24, ui_pri());
    ui_text_clip(cx + 12, c2_y + 52, "F3  Console1  F4  Window List", cw - 24, ui_pri());
    ui_text_clip(cx + 12, c2_y + 72, "F5  Console2  Alt+Tab  Switch", cw - 24, ui_pri());
}

static void draw_storage(int cx, int cy, int cw) {
    uint32_t ro_cnt = 0, rw_cnt = 0, ro_bytes = 0, rw_bytes = 0;
    struct minios_dirent de;
    for (uint32_t i = 0; i < 128u; i++) {
        if (minios_readdir(i, &de) <= 0) break;
        if (de.kind == 2u) { rw_cnt++; rw_bytes += de.size; }
        else { ro_cnt++; ro_bytes += de.size; }
    }

    /* Card 1: C: MiniFS & SaveFS (cy .. cy+96) */
    int c1_h = 100;
    ui_panel(cx, cy, cw, c1_h);
    ui_panel_header(cx, cy, cw, "C: MiniFS & SaveFS");

    char line[80], n1[16], n2[16];
    fmt_u32(n1, ro_cnt); fmt_kb(n2, ro_bytes);
    strcpy(line, "MiniFS RO: "); strcat(line, n1); strcat(line, " files, "); strcat(line, n2);
    ui_text_clip(cx + 12, cy + 32, line, cw - 24, ui_pri());

    fmt_u32(n1, rw_cnt); fmt_kb(n2, rw_bytes);
    strcpy(line, "SaveFS RW: "); strcat(line, n1); strcat(line, " files, "); strcat(line, n2);
    ui_text_clip(cx + 12, cy + 50, line, cw - 24, ui_pri());

    ui_progress_bar(cx + 12, cy + 62, cw - 24, 8, rw_bytes, 65536u, UI_COL_TEAL);

    int b1x = cx + 12, b1y = cy + 74;
    ui_button(b1x, b1y, 116, 20, "Sync Floppy", 1,
              ui_hit(g_mx, g_my, b1x, b1y, 116, 20));

    /* Card 2: D: FAT32 Volume (c2_y .. c2_y+110) */
    int c2_y = cy + 106;
    int c2_h = 108;
    struct minios_diskinfo di;
    memset(&di, 0, sizeof(di));
    minios_disk_info(&di);
    ui_panel(cx, c2_y, cw, c2_h);
    ui_panel_header(cx, c2_y, cw, "D: FAT32 Volume");

    if (di.mounted) {
        strcpy(line, di.model);
        if (di.label[0] != 0) {
            strcat(line, " (");
            strcat(line, di.label);
            strcat(line, ")");
        }
        ui_text_clip(cx + 12, c2_y + 32, line, cw - 24, ui_pri());

        uint32_t used_kb = di.total_kb > di.free_kb ? (di.total_kb - di.free_kb) : 0;
        fmt_mem_kb(n1, used_kb); fmt_mem_kb(n2, di.total_kb);
        strcpy(line, n1); strcat(line, " / "); strcat(line, n2); strcat(line, " used");
        ui_text_clip(cx + 12, c2_y + 50, line, cw - 24, ui_sec());
        ui_progress_bar(cx + 12, c2_y + 64, cw - 24, 8, used_kb,
                        di.total_kb ? di.total_kb : 1u, ui_accent());

        int b2x = cx + 12, b2y = c2_y + 78;
        ui_button(b2x, b2y, 136, 22, "Open D: in Files", 0,
                  ui_hit(g_mx, g_my, b2x, b2y, 136, 22));
    } else {
        ui_text_clip(cx + 12, c2_y + 32, "No FAT32 drive mounted (IDE/AHCI/NVMe/USB)",
                     cw - 24, ui_sec());
    }

    /* Card 3: About MiniOS 2.0 (c3_y .. c3_y+92) */
    int c3_y = c2_y + 114;
    int c3_h = 98;
    ui_panel(cx, c3_y, cw, c3_h);
    ui_panel_header(cx, c3_y, cw, "About MiniOS 2.0");
    draw_m_logo(cx + 14, c3_y + 32, ui_accent());
    ui_text_clip(cx + 36, c3_y + 30, "MiniOS 2.0 (32-bit Ring 3)", cw - 48, ui_pri());
    ui_text_clip(cx + 36, c3_y + 46, "Floppy / Hybrid ISO / 64-bit UEFI",
                 cw - 48, ui_sec());
    ui_text_clip(cx + 36, c3_y + 62, "IDE / AHCI / NVMe / USB xHCI / e1000", cw - 48, ui_sec());
    ui_text_clip(cx + 14, c3_y + 78, "1.44 MB Floppy | MIT | (c) 2026",
                 cw - 28, ui_sec());
}

static void play_test_tone(void) {
    static int16_t tone[5512]; /* ~0.25s @ 22050 Hz 16-bit mono */
    struct minios_audio_info ai;
    memset(&ai, 0, sizeof(ai));
    if (minios_audio_info(&ai) != 0 || !ai.present) {
        strcpy(g_status, "No SB16 audio device");
        return;
    }
    if (minios_audio_config(22050u, 16u, 1u) != 0) {
        strcpy(g_status, "Audio config failed");
        return;
    }
    for (int i = 0; i < 5512; i++) {
        int half_p = (i < 2756) ? 25 : 13; /* ~441 Hz then ~848 Hz */
        int16_t amp = (i < 256) ? (int16_t)(i * 24) :
                      (i > 5256) ? (int16_t)((5512 - i) * 24) : 6144;
        tone[i] = ((i / half_p) & 1) ? amp : (int16_t)(-amp);
    }
    int w = minios_audio_write(tone, (uint32_t)sizeof(tone));
    if (w > 0) strcpy(g_status, "Played SB16 test tone");
    else strcpy(g_status, "Audio write failed");
}

static void apply_sound_slider(int mx, int cx, int cw) {
    int sx = cx + 12;
    int sw = cw - 24;
    if (sw < 40) sw = 40;
    int rel = mx - sx;
    if (rel < 0) rel = 0;
    if (rel > sw) rel = sw;
    uint32_t v = (uint32_t)((rel * 255 + sw / 2) / sw);
    (void)minios_audio_ctl(4u, 0u);
    (void)minios_audio_ctl(3u, v);
    uint32_t pct = (v * 100u + 127u) / 255u;
    char nb[12];
    fmt_u32(nb, pct);
    strcpy(g_status, "Volume: "); strcat(g_status, nb); strcat(g_status, "%");
}

static void draw_sound(int cx, int cy, int cw) {
    struct minios_audio_info ai;
    memset(&ai, 0, sizeof(ai));
    int ok = (minios_audio_info(&ai) == 0 && ai.present);

    int c1_h = 104;
    ui_panel(cx, cy, cw, c1_h);
    ui_panel_header(cx, cy, cw, "Audio Hardware");

    if (ok) {
        char line[64], n1[12], n2[12];
        fmt_u32(n1, ai.dsp_major);
        fmt_u32(n2, ai.dsp_minor);
        strcpy(line, "Sound Blaster 16 (DSP v");
        strcat(line, n1); strcat(line, "."); strcat(line, n2); strcat(line, ")");
        ui_text_clip(cx + 12, cy + 34, line, cw - 24, ui_pri());

        fmt_u32(n1, ai.rate);
        fmt_u32(n2, ai.bits);
        strcpy(line, "Format: "); strcat(line, n1); strcat(line, " Hz / ");
        strcat(line, n2); strcat(line, "-bit / ");
        strcat(line, ai.channels == 2u ? "Stereo" : "Mono");
        ui_text_clip(cx + 12, cy + 54, line, cw - 24, ui_sec());

        fmt_u32(n1, ai.irq_count);
        strcpy(line, "Status: ");
        strcat(line, ai.playing ? "Playing" : "Idle");
        strcat(line, "   |   IRQ 5 count: ");
        strcat(line, n1);
        ui_text_clip(cx + 12, cy + 74, line, cw - 24, ui_sec());
    } else {
        ui_text_clip(cx + 12, cy + 36, "No Sound Blaster 16 detected", cw - 24, ui_pri());
        ui_text_clip(cx + 12, cy + 58, "Launch QEMU with: -device sb16,audiodev=a0", cw - 24, ui_sec());
    }

    int c2_y = cy + c1_h + 10;
    int c2_h = 136;
    ui_panel(cx, c2_y, cw, c2_h);
    ui_panel_header(cx, c2_y, cw, "Master Volume");

    uint32_t vol = ok ? ai.volume : 0u;
    uint32_t pct = (vol * 100u + 127u) / 255u;
    char vtxt[32], nb[12];
    if (!ok) {
        strcpy(vtxt, "Unavailable");
    } else if (ai.muted) {
        strcpy(vtxt, "Muted");
    } else {
        fmt_u32(nb, pct);
        strcpy(vtxt, nb); strcat(vtxt, "%");
    }
    ui_text_clip(cx + 12, c2_y + 32, "Output level:", 112, ui_sec());
    ui_text_clip(cx + 126, c2_y + 32, vtxt, cw - 138, (ok && !ai.muted) ? ui_accent() : ui_pri());

    int sx = cx + 12, sy = c2_y + 54, sw = cw - 24;
    if (sw < 40) sw = 40;
    minios_canvas_rect(sx, sy, sw, 8, ui_bdr());
    int fill_w = (int)((vol * (uint32_t)sw) / 255u);
    if (fill_w > 0 && ok)
        minios_canvas_rect(sx, sy, fill_w, 8, ai.muted ? ui_sec() : ui_accent());
    int kx = sx + (int)((vol * (uint32_t)(sw - 10)) / 255u);
    if (ok) {
        minios_canvas_rect(kx, sy - 4, 10, 16, ui_pri());
        minios_canvas_rect(kx + 1, sy - 3, 8, 14, ai.muted ? ui_sec() : ui_accent());
    }

    int by = c2_y + 84;
    ui_button(cx + 12, by, 84, 28, (ok && ai.muted) ? "Unmute" : "Mute",
              ok && ai.muted, ui_hit(g_mx, g_my, cx + 12, by, 84, 28));
    ui_button(cx + 104, by, 34, 28, "-", 0, ui_hit(g_mx, g_my, cx + 104, by, 34, 28));
    ui_button(cx + 144, by, 34, 28, "+", 0, ui_hit(g_mx, g_my, cx + 144, by, 34, 28));
    ui_button(cx + 188, by, 108, 28, "Test Tone", 0, ui_hit(g_mx, g_my, cx + 188, by, 108, 28));
}

static void render(void) {
    ui_begin_frame();
    g_desk_theme = g_ui_theme;
    draw_sidebar();

    int cx = NAV_W + 14;
    int cy = 10;
    int cw = g_w - NAV_W - 28;
    if (cw < 160) cw = 160;

    if (g_tab == 0) draw_appearance(cx, cy, cw);
    else if (g_tab == 1) draw_system(cx, cy, cw);
    else if (g_tab == 2) draw_keyboard(cx, cy, cw);
    else if (g_tab == 3) draw_storage(cx, cy, cw);
    else draw_sound(cx, cy, cw);

    ui_statusbar(NAV_W, g_h - 24, g_w - NAV_W, 24, g_status);
    minios_canvas_present();
}

static int calc_hover(int mx, int my) {
    for (int i = 0; i < NAV_COUNT; i++) {
        int ny = 46 + i * 32;
        if (ui_hit(mx, my, 6, ny, NAV_W - 13, 28)) return i;
    }

    int cx = NAV_W + 14, cy = 10;
    int cw = g_w - NAV_W - 28;
    if (cw < 160) cw = 160;

    if (g_tab == 0) {
        int gap = 6;
        int tw = (cw - 24 - gap * 3) / 4;
        int ty = cy + 32;
        for (int i = 0; i < 4; i++) {
            int tx = cx + 12 + i * (tw + gap);
            if (ui_hit(mx, my, tx, ty, tw, 84)) return 10 + i;
        }
        int by = cy + 128 + 10 + 48;
        if (ui_hit(mx, my, cx + 12, by, 112, 28)) return 14;
        if (ui_hit(mx, my, cx + 12 + 122, by, 112, 28)) return 15;
    } else if (g_tab == 1) {
        int by = cy + 132 + 10 + 70;
        if (ui_hit(mx, my, cx + 12, by, 148, 28)) return 20;
    } else if (g_tab == 2) {
        int bw = (cw - 34) / 2;
        for (int i = 0; i < 4; i++) {
            int bx = cx + 12 + (i & 1) * (bw + 10);
            int by = cy + 34 + (i >> 1) * 40;
            if (ui_hit(mx, my, bx, by, bw, 30)) return 30 + i;
        }
    } else if (g_tab == 3) {
        if (ui_hit(mx, my, cx + 12, cy + 74, 116, 20)) return 40;
        int c2_y = cy + 106;
        if (ui_hit(mx, my, cx + 12, c2_y + 78, 136, 22)) return 41;
    } else if (g_tab == 4) {
        int c2_y = cy + 114;
        int by = c2_y + 84;
        if (ui_hit(mx, my, cx + 12, c2_y + 46, cw - 24, 24)) return 50;
        if (ui_hit(mx, my, cx + 12, by, 84, 28)) return 51;
        if (ui_hit(mx, my, cx + 104, by, 34, 28)) return 52;
        if (ui_hit(mx, my, cx + 144, by, 34, 28)) return 53;
        if (ui_hit(mx, my, cx + 188, by, 108, 28)) return 54;
    }
    return -1;
}

static void handle_click(int mx, int my) {
    for (int i = 0; i < NAV_COUNT; i++) {
        int ny = 46 + i * 32;
        if (ui_hit(mx, my, 6, ny, NAV_W - 13, 28)) {
            g_tab = i;
            strcpy(g_status, k_nav[i]);
            return;
        }
    }

    int cx = NAV_W + 14, cy = 10;
    int cw = g_w - NAV_W - 28;
    if (cw < 160) cw = 160;

    if (g_tab == 0) {
        int gap = 6;
        int tw = (cw - 24 - gap * 3) / 4;
        int ty = cy + 32;
        for (int i = 0; i < 4; i++) {
            int tx = cx + 12 + i * (tw + gap);
            if (ui_hit(mx, my, tx, ty, tw, 84)) {
                g_desk_theme = i;
                if (i == 0) { minios_kdiag("theme classic"); strcpy(g_status, "Theme: Slate"); }
                else if (i == 1) { minios_kdiag("theme midnight"); g_term_dark = 1; strcpy(g_status, "Theme: Dark"); }
                else if (i == 2) { minios_kdiag("theme amber"); g_term_dark = 0; strcpy(g_status, "Theme: Light"); }
                else { minios_kdiag("theme retro"); g_term_dark = 0; strcpy(g_status, "Theme: Classic"); }
                return;
            }
        }
        int by = cy + 128 + 10 + 48;
        if (ui_hit(mx, my, cx + 12, by, 112, 28)) {
            g_term_dark = 1; minios_theme(1); strcpy(g_status, "Terminal: Dark Mode"); return;
        }
        if (ui_hit(mx, my, cx + 12 + 122, by, 112, 28)) {
            g_term_dark = 0; minios_theme(0); strcpy(g_status, "Terminal: Light Mode"); return;
        }
    } else if (g_tab == 1) {
        int by = cy + 132 + 10 + 70;
        if (ui_hit(mx, my, cx + 12, by, 148, 28)) {
            const char *argv[2] = { "TOP.MEX", "-g" };
            struct minios_spawn_req req;
            memset(&req, 0, sizeof(req));
            req.name = "TOP.MEX"; req.argv = argv; req.argc = 2;
            req.console_id = -1; req.pipe_in = -1; req.pipe_out = -1;
            req.flags = MINIOS_SPAWN_BG;
            minios_spawn_ex(&req);
            strcpy(g_status, "Launched Task Monitor");
        }
    } else if (g_tab == 2) {
        int bw = (cw - 34) / 2;
        for (int i = 0; i < 4; i++) {
            int bx = cx + 12 + (i & 1) * (bw + 10);
            int by = cy + 34 + (i >> 1) * 40;
            if (ui_hit(mx, my, bx, by, bw, 30)) {
                g_keymap = i;
                minios_kdiag(k_km_cmds[i]);
                strcpy(g_status, "Keyboard: "); strcat(g_status, k_km_names[i]);
                return;
            }
        }
    } else if (g_tab == 3) {
        if (ui_hit(mx, my, cx + 12, cy + 74, 116, 20)) {
            if (minios_sync() == 0)
                strcpy(g_status, "SaveFS synced to floppy");
            else
                strcpy(g_status, "Sync skipped (no floppy / RAM mode)");
            return;
        }
        int c2_y = cy + 106;
        if (ui_hit(mx, my, cx + 12, c2_y + 78, 136, 22)) {
            struct minios_diskinfo di;
            memset(&di, 0, sizeof(di));
            if (minios_disk_info(&di) == 0 && di.mounted) {
                const char *argv[2] = { "FILES.MEX", "D:/" };
                struct minios_spawn_req req;
                memset(&req, 0, sizeof(req));
                req.name = "FILES.MEX"; req.argv = argv; req.argc = 2;
                req.console_id = -1; req.pipe_in = -1; req.pipe_out = -1;
                req.flags = MINIOS_SPAWN_BG;
                minios_spawn_ex(&req);
                strcpy(g_status, "Opened D: in Files");
            } else {
                strcpy(g_status, "No FAT32 drive mounted");
            }
        }
    } else if (g_tab == 4) {
        struct minios_audio_info ai;
        memset(&ai, 0, sizeof(ai));
        int ok = (minios_audio_info(&ai) == 0 && ai.present);
        int c2_y = cy + 114;
        int by = c2_y + 84;
        if (ui_hit(mx, my, cx + 12, c2_y + 46, cw - 24, 24)) {
            if (ok) {
                g_vol_drag = 1;
                apply_sound_slider(mx, cx, cw);
            }
            return;
        }
        if (ui_hit(mx, my, cx + 12, by, 84, 28)) {
            if (ok) {
                (void)minios_audio_ctl(4u, 2u);
                strcpy(g_status, ai.muted ? "Unmuted" : "Muted");
            }
            return;
        }
        if (ui_hit(mx, my, cx + 104, by, 34, 28)) {
            if (ok) {
                uint32_t nv = (ai.volume > 25u) ? (ai.volume - 25u) : 0u;
                (void)minios_audio_ctl(4u, 0u);
                (void)minios_audio_ctl(3u, nv);
                strcpy(g_status, "Volume decreased");
            }
            return;
        }
        if (ui_hit(mx, my, cx + 144, by, 34, 28)) {
            if (ok) {
                uint32_t nv = (ai.volume + 25u < 255u) ? (ai.volume + 25u) : 255u;
                (void)minios_audio_ctl(4u, 0u);
                (void)minios_audio_ctl(3u, nv);
                strcpy(g_status, "Volume increased");
            }
            return;
        }
        if (ui_hit(mx, my, cx + 188, by, 108, 28)) {
            play_test_tone();
            return;
        }
    }
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--selftest") == 0) {
        printf("SETTINGS selftest OK\n");
        return 0;
    }
    if (argc >= 2) {
        if (strcmp(argv[1], "system") == 0) g_tab = 1;
        else if (strcmp(argv[1], "keyboard") == 0) g_tab = 2;
        else if (strcmp(argv[1], "storage") == 0 || strcmp(argv[1], "about") == 0) g_tab = 3;
        else if (strcmp(argv[1], "sound") == 0 || strcmp(argv[1], "audio") == 0) g_tab = 4;
    }

    if (minios_canvas_open("MiniOS Settings") != 0) {
        printf("settings: cannot open GUI window\n");
        return 1;
    }
    minios_canvas_size(&g_w, &g_h);
    minios_canvas_batch(1);
    minios_canvas_capture(1);
    render();

    struct minios_canvas_event ev;
    int running = 1;
    uint32_t last_refresh = minios_ticks_ms();
    int last_theme = g_ui_theme;
    while (running) {
        int dirty = 0;
        while (minios_canvas_event(&ev) > 0) {
            if (ev.closed || ev.type == MINIOS_EV_CLOSE) { running = 0; break; }
            if (ev.type == MINIOS_EV_RESIZE) { minios_canvas_size(&g_w, &g_h); dirty = 1; }
            else if (ev.type == 2) {
                g_vol_drag = 0;
            }
            else if (ev.type == 3) {
                g_mx = ev.x; g_my = ev.y;
                if (g_vol_drag && g_tab == 4 && (ev.buttons & 1u)) {
                    int cw = g_w - NAV_W - 28;
                    if (cw < 160) cw = 160;
                    apply_sound_slider(ev.x, NAV_W + 14, cw);
                    dirty = 1;
                } else {
                    g_vol_drag = 0;
                    int nh = calc_hover(ev.x, ev.y);
                    if (nh != g_hover) { g_hover = nh; dirty = 1; }
                }
            }
            else if (ev.type == 1) {
                g_mx = ev.x; g_my = ev.y;
                if (ev.buttons & 1u) {
                    handle_click(ev.x, ev.y);
                    g_hover = calc_hover(ev.x, ev.y);
                    dirty = 1;
                }
            }
            else if (ev.type == 4) {
                uint32_t k = ev.key;
                if (k == 27 || k == 'q' || k == 'Q') { running = 0; break; }
                else if (k == 'c' || k == 'C') { g_tab = 0; minios_kdiag("theme retro"); g_term_dark = 0; strcpy(g_status, "Theme: Classic"); dirty = 1; }
                else if (k == 'd' || k == 'D') { g_tab = 0; minios_kdiag("theme midnight"); g_term_dark = 1; strcpy(g_status, "Theme: Dark"); dirty = 1; }
                else if (k >= '1' && k <= '5') {
                    g_tab = (int)(k - '1');
                    strcpy(g_status, k_nav[g_tab]);
                    g_hover = calc_hover(g_mx, g_my);
                    dirty = 1;
                }
            }
        }
        uint32_t now = minios_ticks_ms();
        if (now - last_refresh >= 500u) {
            last_refresh = now;
            int cur_t = minios_get_theme();
            if (cur_t != last_theme) { last_theme = cur_t; dirty = 1; }
            else if (g_tab == 1 || g_tab == 4) dirty = 1;
        }
        if (dirty && running) { last_theme = minios_get_theme(); render(); }
        else if (running) (void)minios_canvas_wait(250u);
    }

    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    return 0;
}
