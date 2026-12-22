// How big the VM's window is, and where things are in it: the guest's screen, and in full screen
// also the bars, which are over it and mostly hidden.
#include "../ui/theme.h"
#include "window_parts.h"

#define MAX_SIZE 10000 // more than any picture
// In pixels of a normal screen.
#define SMALLEST_WIDTH 440 // room for the question
#define SMALLEST_HEIGHT 150 // of the guest's screen

static int scale(const Window *window, int size)
{
    return draw_scale(&window->bars, size);
}

static int bars_height(const Window *window)
{
    return scale(window, TOOLBAR_HEIGHT) + scale(window, STATUS_HEIGHT);
}

// How big the window's inside must be to show the guest's screen pixel by pixel.
static SIZE natural_size(const Window *window)
{
    return (SIZE){max(window->picture.width, scale(window, SMALLEST_WIDTH)),
                  max(window->picture.height, scale(window, SMALLEST_HEIGHT)) + bars_height(window)};
}

// Adds the border and the title.
static SIZE with_border(SIZE inside)
{
    RECT size = {0, 0, inside.cx, inside.cy};
    AdjustWindowRect(&size, FRAME_STYLE, FALSE);
    return (SIZE){size.right - size.left, size.bottom - size.top};
}

RECT size_picture_place(SIZE area, int width, int height)
{
    if (width <= 0 || height <= 0) return (RECT){0};
    // The side that has less room decides. "long long" because the products are big.
    int shown_width = area.cx, shown_height = (int)((long long)area.cx * height / width);
    if (shown_height > area.cy) {
        shown_height = area.cy;
        shown_width = (int)((long long)area.cy * width / height);
    }
    int left = (area.cx - shown_width) / 2, top = (area.cy - shown_height) / 2;
    return (RECT){left, top, left + shown_width, top + shown_height};
}

bool size_shows_toolbar(const Window *window)
{
    return !window->is_full || window->shows_bars || window->asks;
}

bool size_shows_status(const Window *window)
{
    return size_shows_toolbar(window) || *window->notice || window->is_paused; // it says so
}

// In full screen, the bars are over the guest's screen. So we cut a piece out of that one, and
// the frame below it gets the painting and the mouse there.
static void cut_out_bars(Window *window, const RECT *place, int height)
{
    int top = size_shows_toolbar(window) ? scale(window, TOOLBAR_HEIGHT) : 0;
    int bottom = height - (size_shows_status(window) ? scale(window, STATUS_HEIGHT) : 0);
    bool is_whole = !window->is_full || (top <= place->top && bottom >= place->bottom);
    // Windows owns the region afterwards. NULL means that nothing is cut.
    HRGN region = is_whole ? NULL : CreateRectRgn(0, max(0, top - place->top), place->right - place->left,
                                                  min(bottom, place->bottom) - place->top);
    SetWindowRgn(window->handle, region, TRUE);
}

void size_place(Window *window)
{
    RECT inside;
    GetClientRect(window->frame, &inside);
    int toolbar = scale(window, TOOLBAR_HEIGHT), status = scale(window, STATUS_HEIGHT);
    if (!inside.right || !draw_resize(&window->bars, inside.right, toolbar + status)) return;
    SIZE area = {inside.right, inside.bottom};
    int top = 0;
    if (!window->is_full) {
        area.cy = max(0, area.cy - toolbar - status);
        top = toolbar;
    }
    RECT place = size_picture_place(area, window->picture.width, window->picture.height);
    // A picture smaller than the smallest window stays small there, instead of growing a bit.
    SIZE natural = natural_size(window);
    if (!window->is_full && inside.right == natural.cx && inside.bottom == natural.cy) {
        place.left = (area.cx - window->picture.width) / 2;
        place.top = (area.cy - window->picture.height) / 2;
        place.right = place.left + window->picture.width;
        place.bottom = place.top + window->picture.height;
    }
    OffsetRect(&place, 0, top);
    MoveWindow(window->handle, place.left, place.top, place.right - place.left, place.bottom - place.top, TRUE);
    cut_out_bars(window, &place, inside.bottom);
    frame_redraw(window);
    if (window->holds_cursor) input_clip(window);
}

// Makes the window as big as the guest's screen, plus our bars, its border and its title.
static void fit(Window *window)
{
    SIZE size = with_border(natural_size(window));
    // It stays where it is. But if it would now end outside the screen, or behind the taskbar,
    // it moves. "free" is the part of the screen without the taskbar.
    RECT place;
    GetWindowRect(window->frame, &place);
    MONITORINFO screen = {.cbSize = sizeof(screen)};
    GetMonitorInfoW(MonitorFromWindow(window->frame, MONITOR_DEFAULTTONEAREST), &screen);
    RECT free = screen.rcWork;
    int left = min(place.left, free.right - size.cx), top = min(place.top, free.bottom - size.cy);
    SetWindowPos(window->frame, NULL, max(left, free.left), max(top, free.top), size.cx, size.cy,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    size_place(window);
}

void size_picture_changed(Window *window)
{
    // A window that the user made bigger or smaller keeps its size.
    if (window->has_own_size || window->is_full || IsZoomed(window->frame)) size_place(window);
    else fit(window);
}

void size_changed(Window *window, WPARAM how)
{
    if (how == SIZE_MINIMIZED) return;
    if (how == SIZE_RESTORED && !window->is_full) {
        if (window->was_large) {
            // It gets its old size back. But the guest's screen may have another one by now.
            window->was_large = false;
            if (!window->has_own_size) {
                fit(window);
                return;
            }
        }
        RECT inside;
        GetClientRect(window->frame, &inside);
        SIZE natural = natural_size(window);
        window->has_own_size = inside.right != natural.cx || inside.bottom != natural.cy;
    } else {
        window->was_large = true; // the whole screen, with or without the bars
    }
    size_place(window);
}

void size_limit(const Window *window, MINMAXINFO *limits)
{
    // Normally Windows allows nothing bigger than the screen, and then a big picture would be cut.
    // Now a part of it is outside the screen, and the user can move the window to see it.
    limits->ptMaxTrackSize = (POINT){MAX_SIZE, MAX_SIZE};
    SIZE smallest = with_border((SIZE){scale(window, SMALLEST_WIDTH),
                                       scale(window, SMALLEST_HEIGHT) + bars_height(window)});
    limits->ptMinTrackSize = (POINT){smallest.cx, smallest.cy};
}

void size_toggle_full(Window *window)
{
    HWND frame = window->frame;
    window->shows_bars = false;
    if (window->is_full) {
        window->is_full = false;
        SetWindowLongPtrW(frame, GWL_STYLE, GetWindowLongPtrW(frame, GWL_STYLE) | FRAME_STYLE);
        SetWindowPlacement(frame, &window->old_place);
        SetWindowPos(frame, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        return; // size_changed did the rest
    }
    window->old_place.length = sizeof(window->old_place);
    GetWindowPlacement(frame, &window->old_place);
    MONITORINFO screen = {.cbSize = sizeof(screen)};
    if (!GetMonitorInfoW(MonitorFromWindow(frame, MONITOR_DEFAULTTONEAREST), &screen)) return;
    // Without its border and title, and as big as the screen. Windows then hides the taskbar.
    window->is_full = true;
    tools_notice(window, L"Ctrl+Alt+F leaves full screen");
    SetWindowLongPtrW(frame, GWL_STYLE, GetWindowLongPtrW(frame, GWL_STYLE) & ~(LONG_PTR)FRAME_STYLE);
    RECT all = screen.rcMonitor;
    SetWindowPos(frame, HWND_TOP, all.left, all.top, all.right - all.left, all.bottom - all.top, SWP_FRAMECHANGED);
    size_place(window); // in case the window was already that big
}

void size_show_bars(Window *window, bool shown)
{
    if (!window->is_full || window->shows_bars == shown) return;
    window->shows_bars = shown;
    size_place(window);
}
