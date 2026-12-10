#ifndef MINIOS_GUI_H
#define MINIOS_GUI_H

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;

void gui_init(void);
void gui_alloc_fb(void);
void gui_redraw(void);
void gui_key(char ch);
void gui_key_ex(u8 ch, u8 mods);
void gui_key_ex2(u8 ch, u8 mods, int down);
void gui_special(int key);
void gui_mouse_event(int x, int y, int buttons);
void gui_mouse_event_ex(int x, int y, int dx, int dy, int buttons);
void gui_mouse_wheel(int dz);
void gui_theme(int dark);
void gui_sys_print(const char *s);
void gui_sys_write(const char *s, u32 len);
void gui_sys_print_console(int console, const char *s);
void gui_sys_write_console(int console, const char *s, u32 len);
int gui_focused_console(void);
int gui_console_new(void);
int gui_console_size(int cid);
int gui_kdiag(int cid, const char *line);
void gui_shell_boot(int safe_mode);
void gui_shell_poll(void);
void gui_open_syswin(int which);
int gui_runtime_keyboard_wanted(void);
int gui_canvas_keyboard(void);
int gui_canvas_is_open(void);
int gui_canvas_mouse_locked(void);
int gui_canvas_capture_state(void);
void gui_canvas_capture(int flags);
int kernel_pipe_reset(int id);
int kernel_pipe_ls(int id);
void gui_request_py(const char *name);
void gui_run_pending_py(void);
int gui_dirty_pending(void);
void gui_mark_dirty(void);
void gui_mark_cursor_dirty(void);
void gui_mark_clock_dirty(void);
void gui_mark_focus_console_dirty(void);
void gui_flush(void);

struct gui_canvas_cmd {
    u32 op;
    u32 x, y, w, h;
    u32 color;
    const char *text;
    u32 len;
};

#define GUI_EV_MOUSE_DOWN 1
#define GUI_EV_MOUSE_UP   2
#define GUI_EV_MOUSE_MOVE 3
#define GUI_EV_KEY        4
#define GUI_EV_CLOSE      5
#define GUI_EV_RESIZE     6
#define GUI_EV_WHEEL      7
#define GUI_EV_KEY_UP     8
#define GUI_EV_CAPTURE_LOST 9
#define GUI_EV_FOCUS      10

/* gui_canvas_capture(flags) bits. */
#define GUI_CAPTURE_KEYBOARD  1
#define GUI_CAPTURE_MOUSE     2

/* GUI_EV_MOUSE_MOVE buttons bit: x/y are relative deltas, not canvas coords. */
#define GUI_MOUSE_RELATIVE 0x80000000u

#define GUI_CANVAS_FIXED_SIZE    1u
#define GUI_CANVAS_CLOSE_CONFIRM 2u
#define GUI_CANVAS_DESKTOP       4u
#define GUI_CANVAS_FULLSCREEN    8u

/* v2.1 window-kind bits (match sdk/include/minios.h MINIOS_WIN_*). */
#define GUI_WIN_RESIZABLE  0x00000100u
#define GUI_WIN_TOOL       0x00000200u
#define GUI_WIN_MODAL      0x00000400u
#define GUI_WIN_POPUP      0x00000800u
#define GUI_WIN_NO_TASKBAR 0x00001000u
#define GUI_WIN_DIALOG     0x00008000u
#define GUI_WIN_NO_FOCUS   0x00002000u

struct gui_canvas_cfg {
    u32 w, h, min_w, min_h, flags;
};

struct gui_canvas_event {
    u32 type;
    int x, y;
    u32 buttons;
    u32 key;
    u32 closed;
    u32 width, height;
};

struct gui_win_info {
    u32 w, h, flags, visible;
    char title[32];
};

int gui_canvas_open(const char *title);
u32 gui_win_open(const char *title, int w, int h, u32 flags, u32 parent);
int gui_win_close(u32 handle);
int gui_win_close_owner(u32 handle, u32 owner_pid);
int gui_win_hide(u32 handle);
int gui_win_show(u32 handle);
int gui_win_destroy(u32 handle);
int gui_win_focus(u32 handle);
int gui_win_get_info(u32 handle, struct gui_win_info *out);
int gui_canvas_handle_ok(u32 handle);
void gui_reap_canvases(void);
int gui_canvas_config(const struct gui_canvas_cfg *cfg);
int gui_canvas_set_title(const char *title);
int gui_clip_set(const char *buf, u32 len);
int gui_clip_get(char *buf, u32 max);
void gui_canvas_close(void);
void gui_canvas_batch(int on);
void gui_canvas_present(void);
int gui_canvas_w(void);
int gui_canvas_h(void);
int gui_canvas_cmd(const struct gui_canvas_cmd *cmd);
int gui_canvas_event(struct gui_canvas_event *out);
int gui_canvas_has_event(void);
int gui_canvas_has_event_any(u32 pid);

extern int scr_w;
extern int scr_h;
extern u8 vbe_active;
extern u8 vbe_bpp;
extern volatile u8 *vbe_lfb;
extern u32 vbe_pitch;
extern u32 vbe_phys_base;
extern volatile u32 ticks;
extern char cpu[13];
extern u32 heap_used;
extern volatile int mouse_x;
extern volatile int mouse_y;
extern volatile int mouse_buttons;

void machine_reboot(void);
void machine_halt(void);

struct kernel_rtc {
    u16 year;   /* full year, e.g. 2026 */
    u8 month;   /* 1..12 */
    u8 day;     /* 1..31 */
    u8 hour;    /* 0..23 */
    u8 minute;  /* 0..59 */
    u8 second;  /* 0..59 */
    u8 wday;    /* 0=Sun..6=Sat */
    u8 _pad;
};

void kernel_rtc_read(struct kernel_rtc *out);
void gui_console_on_input(int cid);

#endif
