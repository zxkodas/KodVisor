#include "window.h"

#include <windows.h>
#pragma comment(lib, "user32.lib") // tells the linker where the functions for windows are
#pragma comment(lib, "gdi32.lib")  // and the ones that draw

#define STYLE (WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX)) // can't be resized
#define TIMER 1
#define TIME_BETWEEN_PICTURES 33 // milliseconds. That's 30 pictures per second
#define MESSAGE_END WM_APP       // our own message, from window_destroy

// Makes the window as big as the picture, plus its border and title.
static void fit(Window *window)
{
    RECT size = {0, 0, window->picture.width, window->picture.height};
    AdjustWindowRect(&size, STYLE, FALSE);
    SetWindowPos(window->handle, NULL, 0, 0, size.right - size.left, size.bottom - size.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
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
    const WNDCLASSW kind = {
        .lpfnWndProc = handle_message, .hInstance = program, .lpszClassName = WINDOW_CLASS,
        .hCursor = LoadCursorA(NULL, IDC_ARROW), .hIcon = LoadIconA(NULL, IDI_APPLICATION)
    };
    RegisterClassW(&kind);
    HWND handle = CreateWindowExW(0, WINDOW_CLASS, L"VM", STYLE, CW_USEDEFAULT, CW_USEDEFAULT,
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
                   void (*close)(void *context))
{
    window->context = context;
    window->draw = draw;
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
