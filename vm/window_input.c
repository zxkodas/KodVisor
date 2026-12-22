// The keys and the mouse of the VM's window: which of them the guest gets.
#include "window_parts.h"

#include <stdlib.h>
#include <windowsx.h> // GET_X_LPARAM

// About a key, in the "lparam" of its message.
#define EXTENDED (1u << 24)
#define REPEATED (1u << 30) // it was down before
#define RELEASED (1u << 31)
#define CONTROL_KEY 0x1D // scan codes, on the left and on the right
#define ALT_KEY 0x38
#define DELETE_KEY 0x53 // extended, because the first PCs only had the one with the numbers

// Keeps the cursor inside the window's picture.
void input_clip(Window *window)
{
    RECT inside;
    GetClientRect(window->handle, &inside);
    MapWindowPoints(window->handle, NULL, (POINT *)&inside, 2); // to a place on the screen
    ClipCursor(&inside);
}

// Our guests know nothing about Windows' cursor. They only hear "the mouse went 5 steps to the
// left", and draw their own cursor. So the guest gets the mouse, as in VirtualBox: Windows' cursor
// disappears and stays in the window, until the user presses Ctrl+Alt.
static void take_mouse(Window *window, int x, int y)
{
    window->has_mouse = true;
    window->last_x = x;
    window->last_y = y;
    window->wheel = 0;
    window->buttons = 0;
    size_show_bars(window, false);
    tools_close_question(window); // the user goes back to the guest
    frame_redraw(window);
    // Only the active window may do this. The windows of the tests never are, because nobody
    // sees them, and they must not take the user's cursor.
    if (GetForegroundWindow() == window->frame) {
        window->holds_cursor = true;
        input_clip(window);
    }
}

void input_free_mouse(Window *window)
{
    if (!window->has_mouse) return;
    // A button that is down now would stay down in the guest.
    if (window->buttons) window->actions.move_mouse(window->context, 0, 0, 0, 0);
    window->buttons = 0;
    window->has_mouse = false;
    if (window->holds_cursor) ClipCursor(NULL);
    window->holds_cursor = false;
    frame_redraw(window);
}

// The hidden cursor can't leave the window. So when it comes near the border, it jumps back to
// the middle, and the user can go on in the same direction.
static void go_to_middle(Window *window, int x, int y)
{
    RECT inside;
    GetClientRect(window->handle, &inside);
    POINT middle = {inside.right / 2, inside.bottom / 2};
    if (abs(x - middle.x) < inside.right / 4 && abs(y - middle.y) < inside.bottom / 4) return;
    window->last_x = middle.x;
    window->last_y = middle.y;
    ClientToScreen(window->handle, &middle);
    // Windows tells us about the jump like about any other move. That one is 0 steps away.
    SetCursorPos(middle.x, middle.y);
}

void input_use_mouse(Window *window, UINT message, WPARAM wparam, LPARAM lparam)
{
    int x = GET_X_LPARAM(lparam), y = GET_Y_LPARAM(lparam); // where the cursor is, in the window
    if (!window->has_mouse) {
        if (message == WM_LBUTTONDOWN && !window->is_paused) take_mouse(window, x, y); // the guest doesn't see this click
        POINT place = {x, y};
        MapWindowPoints(window->handle, window->frame, &place, 1);
        if (message == WM_MOUSEMOVE && place.y <= 0) size_show_bars(window, true); // the top of the screen
        return;
    }
    int steps = 0;
    if (message == WM_MOUSEWHEEL) {
        x = window->last_x; // here, "lparam" is a place on the screen, and the cursor didn't move
        y = window->last_y;
        // Some mice have a wheel without steps. Windows then gives a part of a step each time.
        window->wheel += GET_WHEEL_DELTA_WPARAM(wparam);
        steps = window->wheel / WHEEL_DELTA;
        window->wheel -= steps * WHEEL_DELTA;
    }
    // Every message about the mouse says which buttons are down now.
    uint8_t buttons = (wparam & MK_LBUTTON ? MOUSE_LEFT : 0)
                    | (wparam & MK_RBUTTON ? MOUSE_RIGHT : 0)
                    | (wparam & MK_MBUTTON ? MOUSE_MIDDLE : 0);
    int moved_x = x - window->last_x, moved_y = y - window->last_y;
    window->last_x = x;
    window->last_y = y;
    if (moved_x || moved_y || steps || buttons != window->buttons) {
        window->actions.move_mouse(window->context, moved_x, moved_y, steps, buttons);
        window->buttons = buttons;
    }
    if (window->holds_cursor) go_to_middle(window, x, y);
}

// AltGr is the right Alt key of many languages. Windows reports a Ctrl key before it, which
// nobody pressed. The guest must not see that one, or it would think that both are down.
static bool is_from_alt_gr(Window *window, WPARAM key, LPARAM details)
{
    MSG next;
    return key == VK_CONTROL && !(details & EXTENDED)
        && PeekMessageW(&next, window->handle, WM_KEYFIRST, WM_KEYLAST, PM_NOREMOVE)
        && (next.message == WM_KEYDOWN || next.message == WM_SYSKEYDOWN)
        && next.wParam == VK_MENU && (next.lParam & EXTENDED)
        && next.time == (DWORD)GetMessageTime();
}

static void press(Window *window, bool is_extended, int number, bool is_down)
{
    uint16_t key = (uint16_t)(number | (is_extended ? KEY_EXTENDED : 0));
    if (window->actions.press(window->context, key, is_down)) window->held[is_extended][number] = is_down;
}

// A key went down or came up. While the user holds a key, Windows says that it goes down again
// and again. Real keyboards do that too, so the guest gets them all.
void input_use_key(Window *window, WPARAM key, LPARAM details)
{
    // "key" is what the key means in Windows. The guest needs to know where it is, so it gets
    // the scan code, which is in "details".
    int number = details >> 16 & 0x7F;
    bool is_extended = (details & EXTENDED) != 0;
    bool is_down = !(details & RELEASED);
    if (key == VK_PAUSE) { // it never comes up, so it can't be held
        if (is_down) window->actions.press(window->context, KEY_PAUSE, true);
        return;
    }
    if (key == VK_NUMLOCK || key == VK_SHIFT) is_extended = false; // Windows sometimes says yes
    if (number == 0) return; // not from a keyboard
    if (is_down) {
        if (is_from_alt_gr(window, key, details)) return;
        if (number == CONTROL_KEY) window->has_control = true;
        if (number == ALT_KEY) window->has_alt = true;
        bool is_ours = window->has_control && window->has_alt;
        if (is_ours && key == 'F') { // the guest doesn't see this one
            if (!(details & REPEATED)) size_toggle_full(window);
            return;
        }
        // The guest gets Ctrl+Alt too. Few guests do anything with only those two keys.
        press(window, is_extended, number, true);
        if (is_ours) input_free_mouse(window);
        return;
    }
    if (number == CONTROL_KEY) window->has_control = false;
    if (number == ALT_KEY) window->has_alt = false;
    // Windows only tells us when Print Screen comes up.
    if (key == VK_SNAPSHOT && !window->held[is_extended][number]) {
        press(window, is_extended, number, true);
    }
    // A key that went down in another window isn't for the guest.
    if (window->held[is_extended][number]) press(window, is_extended, number, false);
}

// The user goes to another window, for example with Alt+Tab. We won't see the keys come up, so
// without this, the guest would think that Alt is still down.
void input_release_keys(Window *window)
{
    window->has_control = window->has_alt = false;
    for (int i = 0; i < 2 * 128; i++) {
        if (window->held[i / 128][i % 128]) press(window, i / 128, i % 128, false);
    }
}

// Windows keeps this combination for itself, so the guest never sees it when the user presses it.
void input_press_ctrl_alt_del(Window *window)
{
    press(window, false, CONTROL_KEY, true);
    press(window, false, ALT_KEY, true);
    press(window, true, DELETE_KEY, true);
    press(window, true, DELETE_KEY, false);
    press(window, false, ALT_KEY, false);
    press(window, false, CONTROL_KEY, false);
}
