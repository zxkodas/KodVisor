// What the parts of the window need from each other. window.c has the guest's screen, window_input.c
// the keys and the mouse, window_frame.c the bars, window_tools.c what their buttons do, and
// window_size.c the sizes.
#ifndef WINDOW_PARTS_H
#define WINDOW_PARTS_H

#include "window.h"

#define FRAME_STYLE WS_OVERLAPPEDWINDOW // a title, and a border to resize it
#define MESSAGE_END WM_APP // our own message, from window_destroy

void window_update(Window *window); // asks for a new picture. The frame's timer calls it

void input_clip(Window *window); // keeps the cursor inside the guest's screen
void input_free_mouse(Window *window);
void input_use_mouse(Window *window, UINT message, WPARAM wparam, LPARAM lparam);
void input_use_key(Window *window, WPARAM key, LPARAM details);
void input_release_keys(Window *window);
void input_press_ctrl_alt_del(Window *window);

LRESULT CALLBACK frame_handle_message(HWND handle, UINT message, WPARAM wparam, LPARAM lparam);
void frame_redraw(Window *window); // after something in the bars changed

void tools_prepare(Window *window); // before the window opens
void tools_lost_cd(Window *window); // the guest took the disc out itself
void tools_use(Window *window, int tool);
bool tools_is_shown(const Window *window, int tool); // is there such a button now?
void tools_notice(Window *window, const wchar_t *text); // shows it in the status bar for a while
void tools_close_question(Window *window); // also works if there is none

// Where a picture goes in this area: as big as possible, in the middle, and with its shape.
RECT size_picture_place(SIZE area, int width, int height);
void size_place(Window *window); // puts everything in its place
void size_picture_changed(Window *window); // the guest's screen has a new size
void size_changed(Window *window, WPARAM how); // the window has one. "how" comes with WM_SIZE
void size_limit(const Window *window, MINMAXINFO *limits);
void size_toggle_full(Window *window); // into full screen, or out of it
void size_show_bars(Window *window, bool shown); // only does something in full screen
bool size_shows_toolbar(const Window *window);
bool size_shows_status(const Window *window);

#endif
