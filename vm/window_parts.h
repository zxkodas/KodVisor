// What the three parts of the window need from each other. window.c has the guest's screen,
// window_input.c the keys and the mouse, and window_frame.c the bars.
#ifndef WINDOW_PARTS_H
#define WINDOW_PARTS_H

#include "window.h"

#define FRAME_STYLE (WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX)) // can't be resized
#define MESSAGE_END WM_APP // our own message, from window_destroy

void window_update(Window *window); // asks for a new picture. The frame's timer calls it

void input_clip(Window *window); // keeps the cursor inside the guest's screen
void input_free_mouse(Window *window);
void input_use_mouse(Window *window, UINT message, WPARAM wparam, LPARAM lparam);
void input_use_key(Window *window, WPARAM key, LPARAM details);
void input_release_keys(Window *window);
void input_press_ctrl_alt_del(Window *window);

LRESULT CALLBACK frame_handle_message(HWND handle, UINT message, WPARAM wparam, LPARAM lparam);
SIZE frame_size(const Window *window); // how big its inside must be for the guest's screen
void frame_place(Window *window); // puts everything in its place
void frame_redraw(Window *window); // after something in the bars changed
void frame_close_question(Window *window); // also works if there is none

#endif
