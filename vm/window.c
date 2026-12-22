#include "window_parts.h"

#include <dwmapi.h>
#include <stdio.h>
#pragma comment(lib, "user32.lib")   // tells the linker where the functions for windows are
#pragma comment(lib, "gdi32.lib")    // and the ones that draw
#pragma comment(lib, "dwmapi.lib")   // and the one for the title bar

#define TIMER 1
#define TIME_BETWEEN_PICTURES 33 // milliseconds. That's 30 pictures per second
#define TITLE L"KodVisor"
#define TITLE_ROOM 200 // characters

// The name of the machine comes first, because the taskbar only shows the start.
static void make_title(const Window *window, wchar_t *title)
{
    wchar_t name[TITLE_ROOM / 2] = L"";
    // The name comes from the command line, in the code page of this program. See program.manifest.
    if (window->name && !MultiByteToWideChar(CP_ACP, 0, window->name, -1, name, TITLE_ROOM / 2)) name[0] = 0;
    swprintf(title, TITLE_ROOM, L"%ls%ls" TITLE, name, *name ? L" - " : L"");
}

// Makes the window as big as the picture, plus our bars, its border and its title.
static void fit(Window *window)
{
    SIZE inside = frame_size(window);
    RECT size = {0, 0, inside.cx, inside.cy};
    AdjustWindowRect(&size, FRAME_STYLE, FALSE);
    int width = size.right - size.left, height = size.bottom - size.top;

    // It stays where it is. But if it would now end outside the screen, or behind the taskbar,
    // it moves. "free" is the part of the screen without the taskbar.
    RECT place;
    GetWindowRect(window->frame, &place);
    MONITORINFO screen = {.cbSize = sizeof(screen)};
    GetMonitorInfoW(MonitorFromWindow(window->frame, MONITOR_DEFAULTTONEAREST), &screen);
    RECT free = screen.rcWork;
    int left = min(place.left, free.right - width), top = min(place.top, free.bottom - height);
    SetWindowPos(window->frame, NULL, max(left, free.left), max(top, free.top), width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    frame_place(window);
    if (window->holds_cursor) input_clip(window);
}

// If the picture is different, Windows will ask us to paint it.
void window_update(Window *window)
{
    if (IsIconic(window->frame)) return; // minimized: nobody sees it
    int width = window->picture.width, height = window->picture.height;
    if (!window->actions.draw(window->context, &window->picture)) return;
    if (width != window->picture.width || height != window->picture.height) fit(window);
    InvalidateRect(window->handle, NULL, FALSE);
}

static void paint(Window *window)
{
    PAINTSTRUCT paint;
    HDC screen = BeginPaint(window->handle, &paint);
    const VgaPicture *picture = &window->picture;
    BITMAPINFO format = {.bmiHeader = {
        .biSize = sizeof(BITMAPINFOHEADER), .biPlanes = 1, .biBitCount = 32,
        .biWidth = picture->width,
        .biHeight = -picture->height // negative: the first row is at the top
    }};
    SetDIBitsToDevice(screen, 0, 0, picture->width, picture->height, 0, 0, 0, picture->height,
                      picture->pixels, &format, DIB_RGB_COLORS);
    EndPaint(window->handle, &paint);
}

// Windows calls this for everything that happens to the guest's screen.
static LRESULT CALLBACK handle_message(HWND handle, UINT message, WPARAM wparam, LPARAM lparam)
{
    // The window remembers a pointer for us. It's empty while the window is being created.
    Window *window = (Window *)GetWindowLongPtrW(handle, GWLP_USERDATA);
    if (!window) return DefWindowProcW(handle, message, wparam, lparam);
    switch (message) {
    case WM_PAINT:
        paint(window);
        return 0;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: // "SYS" is for keys together with Alt
    case WM_KEYUP: case WM_SYSKEYUP:
        // All of them are for the guest. Even Alt+F4, which would normally close the window.
        input_use_key(window, wparam, lparam);
        return 0;
    case WM_MOUSEMOVE: case WM_MOUSEWHEEL:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP:
        input_use_mouse(window, message, wparam, lparam);
        return 0;
    case WM_SETCURSOR: // the cursor is over the window, and Windows asks which one to show
        if (window->holds_cursor && LOWORD(lparam) == HTCLIENT) {
            SetCursor(NULL); // none: the guest draws its own
            return TRUE;
        }
        return DefWindowProcW(handle, message, wparam, lparam);
    case WM_KILLFOCUS:
        input_release_keys(window);
        input_free_mouse(window);
        return 0;
    default:
        return DefWindowProcW(handle, message, wparam, lparam); // Windows does the normal thing
    }
}

// Two windows, one inside the other. So the guest's screen has its own size, keys and mouse, and
// the bars can't get in its way.
static bool make_windows(Window *window)
{
    HINSTANCE program = GetModuleHandleW(NULL);
    HICON icon = LoadIconA(program, MAKEINTRESOURCEA(1)); // see vm.rc
    if (!icon) icon = LoadIconA(NULL, IDI_APPLICATION);   // the tests don't have it
    const WNDCLASSW frame = {
        .lpfnWndProc = frame_handle_message, .hInstance = program, .lpszClassName = FRAME_CLASS,
        .hCursor = LoadCursorA(NULL, IDC_ARROW), .hIcon = icon
    };
    const WNDCLASSW screen = {
        .lpfnWndProc = handle_message, .hInstance = program, .lpszClassName = WINDOW_CLASS,
        .hCursor = LoadCursorA(NULL, IDC_ARROW)
    };
    RegisterClassW(&frame);
    RegisterClassW(&screen);
    wchar_t title[TITLE_ROOM];
    make_title(window, title);
    window->frame = CreateWindowExW(0, FRAME_CLASS, title, FRAME_STYLE | WS_CLIPCHILDREN, CW_USEDEFAULT,
                                    CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, NULL, NULL, program, NULL);
    if (!window->frame) return false;
    window->handle = CreateWindowExW(0, WINDOW_CLASS, NULL, WS_CHILD | WS_VISIBLE, 0, 0, 0, 0,
                                     window->frame, NULL, program, NULL);
    return window->handle && SetTimer(window->frame, TIMER, TIME_BETWEEN_PICTURES, NULL);
}

static bool open_window(Window *window)
{
    // Without this, Windows makes the picture bigger on some screens, and it gets blurry.
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
    window->hot = window->down = window->focus = TOOL_NONE;
    if (!draw_create(&window->bars, GetDpiForSystem()) || !make_windows(window)) {
        if (window->frame) DestroyWindow(window->frame);
        return false;
    }
    SetWindowLongPtrW(window->frame, GWLP_USERDATA, (LONG_PTR)window);
    SetWindowLongPtrW(window->handle, GWLP_USERDATA, (LONG_PTR)window);
    BOOL dark = TRUE; // a title bar that fits our colors. An older Windows ignores it
    DwmSetWindowAttribute(window->frame, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    window_update(window); // so it has the right size before it appears
    ShowWindow(window->frame, SW_SHOWNORMAL);
    return true;
}

static DWORD WINAPI run_thread(void *parameter)
{
    Window *window = parameter;
    bool opened = open_window(window); // here, because a window belongs to the thread that creates it
    if (!opened) window->frame = window->handle = NULL;
    SetEvent(window->ready);
    MSG message;
    while (opened && GetMessageW(&message, NULL, 0, 0) > 0) DispatchMessageW(&message);
    draw_destroy(&window->bars);
    return 0;
}

bool window_create(Window *window, void *context, const WindowActions *actions)
{
    window->context = context;
    window->actions = *actions;
    window->ready = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!window->ready) return false;
    window->thread = CreateThread(NULL, 0, run_thread, window, 0, NULL);
    if (!window->thread) return false;
    WaitForSingleObject(window->ready, INFINITE);
    return window->handle != NULL;
}

void window_destroy(Window *window)
{
    if (window->thread) {
        if (window->frame) PostMessageW(window->frame, MESSAGE_END, 0, 0);
        WaitForSingleObject(window->thread, INFINITE);
        CloseHandle(window->thread);
    }
    if (window->ready) CloseHandle(window->ready);
    window->thread = NULL;
    window->ready = NULL;
    window->frame = window->handle = NULL;
}
