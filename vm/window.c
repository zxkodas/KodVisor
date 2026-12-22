#include "window.h"

#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include <windowsx.h> // GET_X_LPARAM
#pragma comment(lib, "user32.lib") // tells the linker where the functions for windows are
#pragma comment(lib, "gdi32.lib")  // and the ones that draw

#define STYLE (WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX)) // can't be resized
#define MAX_SIZE 10000 // more than any picture
#define TIMER 1
#define TIME_BETWEEN_PICTURES 33 // milliseconds. That's 30 pictures per second
#define MESSAGE_END WM_APP       // our own message, from window_destroy
#define TITLE L"KodVisor"
#define TITLE_ROOM 200 // characters

// About a key, in the "lparam" of its message.
#define EXTENDED (1u << 24)
#define RELEASED (1u << 31)
#define CONTROL_KEY 0x1D // scan codes, on the left and on the right
#define ALT_KEY 0x38

// Keeps the cursor inside the window's picture.
static void clip(Window *window)
{
    RECT inside;
    GetClientRect(window->handle, &inside);
    MapWindowPoints(window->handle, NULL, (POINT *)&inside, 2); // to a place on the screen
    ClipCursor(&inside);
}

// The name of the machine comes first, because the taskbar only shows the start.
static void make_title(const Window *window, wchar_t *title)
{
    wchar_t name[TITLE_ROOM / 2] = L"";
    // The name comes from the command line, in the code page of this program. See program.manifest.
    if (window->name && !MultiByteToWideChar(CP_ACP, 0, window->name, -1, name, TITLE_ROOM / 2)) name[0] = 0;
    swprintf(title, TITLE_ROOM, L"%ls%ls" TITLE L"%ls", name, *name ? L" - " : L"",
             window->has_mouse ? L" - Ctrl+Alt frees the mouse" : L"");
}

static void show_title(const Window *window)
{
    wchar_t title[TITLE_ROOM];
    make_title(window, title);
    SetWindowTextW(window->handle, title);
}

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
    if (window->holds_cursor) clip(window);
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
    show_title(window);
    // Only the active window may do this. The windows of the tests never are, because nobody
    // sees them, and they must not take the user's cursor.
    if (GetForegroundWindow() == window->handle) {
        window->holds_cursor = true;
        clip(window);
    }
}

static void free_mouse(Window *window)
{
    if (!window->has_mouse) return;
    // A button that is down now would stay down in the guest.
    if (window->buttons) window->move_mouse(window->context, 0, 0, 0, 0);
    window->buttons = 0;
    window->has_mouse = false;
    if (window->holds_cursor) ClipCursor(NULL);
    window->holds_cursor = false;
    show_title(window);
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

static void use_mouse(Window *window, UINT message, WPARAM wparam, LPARAM lparam)
{
    int x = GET_X_LPARAM(lparam), y = GET_Y_LPARAM(lparam); // where the cursor is, in the window
    if (!window->has_mouse) {
        if (message == WM_LBUTTONDOWN) take_mouse(window, x, y); // the guest doesn't see this click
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
        window->move_mouse(window->context, moved_x, moved_y, steps, buttons);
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
        // The guest gets Ctrl+Alt too. Few guests do anything with only those two keys.
        bool (*held)[128] = window->held;
        bool control = held[0][CONTROL_KEY] || held[1][CONTROL_KEY];
        if (control && (held[0][ALT_KEY] || held[1][ALT_KEY])) {
            free_mouse(window);
        }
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
    case WM_MOUSEMOVE: case WM_MOUSEWHEEL:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP:
        use_mouse(window, message, wparam, lparam);
        return 0;
    case WM_SETCURSOR: // the cursor is over the window, and Windows asks which one to show
        if (window->holds_cursor && LOWORD(lparam) == HTCLIENT) {
            SetCursor(NULL); // none: the guest draws its own
            return TRUE;
        }
        return DefWindowProcW(handle, message, wparam, lparam);
    case WM_GETMINMAXINFO: // Windows asks how big the window may get
        // Normally not bigger than the screen, and then a big picture would be cut. Now a part of
        // it is outside the screen, and the user can move the window to see it.
        ((MINMAXINFO *)lparam)->ptMaxTrackSize = (POINT){MAX_SIZE, MAX_SIZE};
        return 0;
    case WM_KILLFOCUS:
        release_keys(window);
        free_mouse(window);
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
    wchar_t title[TITLE_ROOM];
    make_title(window, title);
    HWND handle = CreateWindowExW(0, WINDOW_CLASS, title, STYLE, CW_USEDEFAULT, CW_USEDEFAULT,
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
                   void (*move_mouse)(void *context, int x, int y, int wheel, uint8_t buttons),
                   void (*close)(void *context))
{
    window->context = context;
    window->draw = draw;
    window->press = press;
    window->move_mouse = move_mouse;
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
