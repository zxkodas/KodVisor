#include "window.h"

#include <windows.h>
#pragma comment(lib, "user32.lib") // tells the linker where the functions for windows are
#pragma comment(lib, "gdi32.lib")  // and the ones that draw

#define STYLE (WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX)) // can't be resized
#define TIMER 1
#define TIME_BETWEEN_PICTURES 33 // milliseconds. That's 30 pictures per second
#define MESSAGE_END WM_APP       // our own message, from window_destroy

// About a key, in the "lparam" of its message.
#define EXTENDED (1u << 24)
#define RELEASED (1u << 31)

// Makes the window as big as the picture, plus its border and title.
static void fit(Window *window)
{
    RECT size = {0, 0, window->picture.width, window->picture.height};
    AdjustWindowRect(&size, STYLE, FALSE);
    int width = size.right - size.left, height = size.bottom - size.top;

    // It stays where it is. But if it would now end outside the screen, or behind the taskbar,
    // it moves. "free" is the part of the screen without the taskbar.
    RECT place;
    GetWindowRect(window->handle, &place);
    MONITORINFO screen = {.cbSize = sizeof(screen)};
    GetMonitorInfoW(MonitorFromWindow(window->handle, MONITOR_DEFAULTTONEAREST), &screen);
    RECT free = screen.rcWork;
    int left = min(place.left, free.right - width), top = min(place.top, free.bottom - height);
    SetWindowPos(window->handle, NULL, max(left, free.left), max(top, free.top), width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

// Asks for a new picture. If it's different, Windows will ask us to paint it.
static void update(Window *window)
{
    if (IsIconic(window->handle)) return; // minimized: nobody sees it
    int width = window->picture.width, height = window->picture.height;
    if (!window->draw(window->context, &window->picture)) return;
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
    if (window->press(window->context, key, is_down)) window->held[is_extended][number] = is_down;
}

// A key went down or came up. While the user holds a key, Windows says that it goes down again
// and again. Real keyboards do that too, so the guest gets them all.
static void use_key(Window *window, WPARAM key, LPARAM details)
{
    // "key" is what the key means in Windows. The guest needs to know where it is, so it gets
    // the scan code, which is in "details".
    int number = details >> 16 & 0x7F;
    bool is_extended = (details & EXTENDED) != 0;
    bool is_down = !(details & RELEASED);
    if (key == VK_PAUSE) { // it never comes up, so it can't be held
        if (is_down) window->press(window->context, KEY_PAUSE, true);
        return;
    }
    if (key == VK_NUMLOCK || key == VK_SHIFT) is_extended = false; // Windows sometimes says yes
    if (number == 0) return; // not from a keyboard
    if (is_down) {
        if (!is_from_alt_gr(window, key, details)) press(window, is_extended, number, true);
        return;
    }
    // Windows only tells us when Print Screen comes up.
    if (key == VK_SNAPSHOT && !window->held[is_extended][number]) {
        press(window, is_extended, number, true);
    }
    // A key that went down in another window isn't for the guest.
    if (window->held[is_extended][number]) press(window, is_extended, number, false);
}

// The user goes to another window, for example with Alt+Tab. We won't see the keys come up, so
// without this, the guest would think that Alt is still down.
static void release_keys(Window *window)
{
    for (int i = 0; i < 2 * 128; i++) {
        if (window->held[i / 128][i % 128]) press(window, i / 128, i % 128, false);
    }
}

// Windows calls this for everything that happens to the window.
static LRESULT CALLBACK handle_message(HWND handle, UINT message, WPARAM wparam, LPARAM lparam)
{
    // The window remembers a pointer for us. It's empty while the window is being created.
    Window *window = (Window *)GetWindowLongPtrW(handle, GWLP_USERDATA);
    if (!window) return DefWindowProcW(handle, message, wparam, lparam);
    switch (message) {
    case WM_TIMER:
        update(window);
        return 0;
    case WM_PAINT:
        paint(window);
        return 0;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: // "SYS" is for keys together with Alt
    case WM_KEYUP: case WM_SYSKEYUP:
        // All of them are for the guest. Even Alt+F4, which would normally close the window.
        use_key(window, wparam, lparam);
        return 0;
    case WM_KILLFOCUS:
        release_keys(window);
        return 0;
    case WM_CLOSE: // the user wants to close it. The VM ends first, and then calls us
        window->close(window->context);
        return 0;
    case MESSAGE_END:
        DestroyWindow(handle);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0); // ends the loop in run_thread
        return 0;
    default:
        return DefWindowProcW(handle, message, wparam, lparam); // Windows does the normal thing
    }
}

static void open_window(Window *window)
{
    // Without this, Windows makes the picture bigger on some screens, and it gets blurry.
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
    HINSTANCE program = GetModuleHandleW(NULL);
    HICON icon = LoadIconA(program, MAKEINTRESOURCEA(1)); // see vm.rc
    if (!icon) icon = LoadIconA(NULL, IDI_APPLICATION);   // the tests don't have it
    const WNDCLASSW kind = {
        .lpfnWndProc = handle_message, .hInstance = program, .lpszClassName = WINDOW_CLASS,
        .hCursor = LoadCursorA(NULL, IDC_ARROW), .hIcon = icon
    };
    RegisterClassW(&kind);
    HWND handle = CreateWindowExW(0, WINDOW_CLASS, L"KodVisor", STYLE, CW_USEDEFAULT, CW_USEDEFAULT,
                                  CW_USEDEFAULT, CW_USEDEFAULT, NULL, NULL, program, NULL);
    if (!handle) return;
    if (!SetTimer(handle, TIMER, TIME_BETWEEN_PICTURES, NULL)) {
        DestroyWindow(handle);
        return;
    }
    window->handle = handle;
    SetWindowLongPtrW(handle, GWLP_USERDATA, (LONG_PTR)window);
    update(window); // so it has the right size before it appears
    ShowWindow(handle, SW_SHOWNORMAL);
}

static DWORD WINAPI run_thread(void *parameter)
{
    Window *window = parameter;
    open_window(window); // here, because a window belongs to the thread that creates it
    bool opened = window->handle != NULL;
    SetEvent(window->ready);
    if (!opened) return 0;
    MSG message;
    while (GetMessageW(&message, NULL, 0, 0) > 0) DispatchMessageW(&message);
    return 0;
}

bool window_create(Window *window, void *context, bool (*draw)(void *context, VgaPicture *picture),
                   bool (*press)(void *context, uint16_t key, bool is_down),
                   void (*close)(void *context))
{
    window->context = context;
    window->draw = draw;
    window->press = press;
    window->close = close;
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
        if (window->handle) PostMessageW(window->handle, MESSAGE_END, 0, 0);
        WaitForSingleObject(window->thread, INFINITE);
        CloseHandle(window->thread);
    }
    if (window->ready) CloseHandle(window->ready);
    window->thread = NULL;
    window->ready = NULL;
    window->handle = NULL;
}
