// KodVisor.exe: shows the user's machines and starts them. Each machine runs in its own vm.exe,
// so they go on when this window closes.
#include "view.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h> // GET_X_LPARAM
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "dwmapi.lib") // the title bar
#pragma comment(lib, "shell32.lib") // opens folders

#define WINDOW_CLASS L"KodVisor launcher"
#define TIMER 1
#define TIME_BETWEEN_LOOKS 300 // milliseconds. That's how soon we notice that a VM ended
#define NORMAL_WIDTH 1196 // in pixels of a normal screen
#define NORMAL_HEIGHT 707
#define SMALLEST_WIDTH 480
#define SMALLEST_HEIGHT 540

static Launcher launcher; // "static" because they're big. They start with zeros
static Canvas canvas;

static void redraw(HWND window)
{
    InvalidateRect(window, NULL, FALSE); // Windows will ask us to paint
}

// Shows it until the user closes it. "text" is copied if it isn't there already.
static void show_message(HWND window, const wchar_t *title, const wchar_t *text)
{
    if (text != launcher.message) wcsncpy_s(launcher.message, END_ROOM, text, _TRUNCATE);
    if (!launcher.title) launcher.old_focus = launcher.focus;
    launcher.title = title;
    launcher.focus = ITEM_OK;
    launcher.hot = launcher.down = NO_ITEM;
    redraw(window);
}

static void close_message(void)
{
    launcher.title = NULL;
    launcher.focus = launcher.old_focus;
    launcher.hot = launcher.down = NO_ITEM;
}

// Reads the machines again, because the user may have changed them in another program. The VMs
// that we started stay with their machines, and the same machine stays chosen.
static void load_machines(void)
{
    static SavedMachine found[MACHINES_MAX];
    static Entry old[MACHINES_MAX];
    int old_count = launcher.count, old_chosen = launcher.chosen;
    memcpy(old, launcher.entries, sizeof(old));
    launcher.count = machines_list(launcher.home, found, MACHINES_MAX);
    launcher.chosen = max(0, min(old_chosen, launcher.count - 1)); // if the old one is gone
    SYSTEMTIME today;
    GetLocalTime(&today);
    for (int i = 0; i < launcher.count; i++) {
        Entry *entry = &launcher.entries[i];
        *entry = (Entry){.machine = found[i], .is_running = start_is_running(&found[i])};
        machine_used_text(found[i].last_used, &today, entry->used);
        for (int j = 0; j < old_count; j++) {
            if (_wcsicmp(old[j].machine.folder, found[i].folder) != 0) continue;
            if (j == old_chosen) launcher.chosen = i;
            if (!old[j].process) continue;
            entry->process = old[j].process;
            entry->is_running = true; // look_at_machines notices if it ended
            old[j].process = NULL;
        }
    }
    for (int i = 0; i < old_count; i++) {
        if (old[i].process) CloseHandle(old[i].process); // its folder is gone
    }
    if (!launcher.count && launcher.focus != ITEM_OK) launcher.focus = ITEM_FOLDER;
}

// Looks which VMs are still running, and explains those that failed.
static void look_at_machines(HWND window)
{
    bool has_changed = false;
    for (int i = 0; i < launcher.count; i++) {
        Entry *entry = &launcher.entries[i];
        bool is_running;
        if (entry->process) {
            is_running = WaitForSingleObject(entry->process, 0) == WAIT_TIMEOUT;
            if (!is_running) {
                if (launcher.title) continue; // one message at a time. This one comes later
                DWORD code = 1;
                GetExitCodeProcess(entry->process, &code);
                CloseHandle(entry->process);
                entry->process = NULL;
                if (code != 0) {
                    start_explain_end(&entry->machine, code, launcher.message);
                    show_message(window, L"The machine stopped", launcher.message);
                }
            }
        } else {
            is_running = start_is_running(&entry->machine);
        }
        has_changed = has_changed || is_running != entry->is_running;
        entry->is_running = is_running;
    }
    if (!has_changed) return;
    load_machines(); // the date and the order changed too
    redraw(window);
}

// Starts the chosen machine, or shows its window if it's running.
static void use_machine(HWND window)
{
    if (!view_can_focus(&launcher, ITEM_START)) return;
    Entry *entry = &launcher.entries[launcher.chosen];
    if (entry->is_running) {
        if (!start_show_window(&entry->machine)) {
            show_message(window, L"There is no window yet", L"The machine is still starting. Try again in a moment.");
        }
        return;
    }
    Programs programs;
    const wchar_t *problem = start_find_programs(&programs);
    if (!problem) problem = start_machine(&entry->machine, &programs, &entry->process);
    if (problem) show_message(window, L"The machine can't start", problem);
    else entry->is_running = true;
}

static void open_folder(HWND window)
{
    SHCreateDirectoryExW(window, launcher.home, NULL); // does nothing if it exists
    // More than 32 means that it worked. The reason is from the time of 16-bit Windows.
    if ((INT_PTR)ShellExecuteW(window, L"open", launcher.home, NULL, NULL, SW_SHOWNORMAL) <= 32) {
        show_message(window, L"The folder doesn't open", launcher.home);
    }
}

static void press_item(HWND window, int item)
{
    if (!view_can_focus(&launcher, item)) return;
    switch (item) {
    case ITEM_OK: close_message(); break;
    case ITEM_FOLDER: open_folder(window); break;
    default: use_machine(window); break; // Enter in the list does the same as Start
    }
    redraw(window);
}

static void move_focus(int step)
{
    for (int i = 0; i < ITEM_COUNT; i++) { // at most once around
        launcher.focus = (launcher.focus + step + ITEM_COUNT) % ITEM_COUNT;
        if (view_can_focus(&launcher, launcher.focus)) return;
    }
}

static void choose(int number)
{
    if (launcher.title || !launcher.count) return;
    launcher.chosen = max(0, min(number, launcher.count - 1));
    launcher.focus = ITEM_LIST;
    view_show_chosen(&launcher, &canvas);
}

static void use_key(HWND window, WPARAM key, bool is_repeated)
{
    switch (key) {
    case VK_TAB: move_focus(GetKeyState(VK_SHIFT) < 0 ? -1 : 1); break;
    case VK_DOWN: case VK_RIGHT: choose(launcher.chosen + 1); break;
    case VK_UP: case VK_LEFT: choose(launcher.chosen - 1); break;
    case VK_HOME: choose(0); break;
    case VK_END: choose(launcher.count - 1); break;
    case VK_RETURN: case VK_SPACE:
        // A key that stays down must not close a message that it just opened.
        if (!is_repeated) press_item(window, launcher.focus);
        return;
    case VK_ESCAPE:
        if (launcher.title) press_item(window, ITEM_OK);
        return;
    default:
        return;
    }
    launcher.shows_focus = true;
    redraw(window);
}

static void use_mouse(HWND window, UINT message, int x, int y)
{
    int hot = view_item_at(&launcher, &canvas, x, y);
    if (hot != launcher.hot) redraw(window);
    launcher.hot = hot;
    // The second click of a double click comes as a message of its own. On a button, it's a
    // click like any other.
    if (message == WM_LBUTTONDBLCLK && hot >= FIRST_ROW) {
        press_item(window, ITEM_START); // the first click chose the machine
    } else if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
        launcher.down = hot;
        launcher.shows_focus = false;
        if (hot >= FIRST_ROW) choose(hot - FIRST_ROW);
        else if (hot != NO_ITEM) launcher.focus = hot;
        SetCapture(window); // so we also hear when the button comes up outside the window
        redraw(window);
    } else if (message == WM_LBUTTONUP) {
        int down = launcher.down;
        launcher.down = NO_ITEM;
        ReleaseCapture();
        redraw(window);
        // As everywhere in Windows, the user can still change their mind by moving away.
        if (down != NO_ITEM && down < FIRST_ROW && down == hot) press_item(window, down);
    } else {
        TRACKMOUSEEVENT leave = {.cbSize = sizeof(leave), .dwFlags = TME_LEAVE, .hwndTrack = window};
        TrackMouseEvent(&leave); // asks for WM_MOUSELEAVE
    }
}

static void paint(HWND window)
{
    PAINTSTRUCT paint;
    HDC screen = BeginPaint(window, &paint);
    RECT size;
    GetClientRect(window, &size);
    if (size.right > 0 && size.bottom > 0 && draw_resize(&canvas, size.right, size.bottom)) {
        view_draw(&launcher, &canvas);
        BitBlt(screen, 0, 0, size.right, size.bottom, canvas.dc, 0, 0, SRCCOPY);
    }
    EndPaint(window, &paint);
}

// Windows calls this for everything that happens to the window.
static LRESULT CALLBACK handle_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_PAINT:
        paint(window);
        return 0;
    case WM_ERASEBKGND: // we paint everything, so an empty background would only flicker
        return 1;
    case WM_SIZE:
        redraw(window);
        return 0;
    case WM_TIMER:
        look_at_machines(window);
        return 0;
    case WM_ACTIVATE: // the user comes back, maybe from the folder
        if (LOWORD(wparam) != WA_INACTIVE) {
            load_machines();
            redraw(window);
        }
        return DefWindowProcW(window, message, wparam, lparam); // gives us the keys
    case WM_KEYDOWN:
        use_key(window, wparam, (lparam & 1 << 30) != 0); // bit 30: it was down before
        return 0;
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
        use_mouse(window, message, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
        return 0;
    case WM_MOUSELEAVE:
        launcher.hot = NO_ITEM;
        redraw(window);
        return 0;
    case WM_CAPTURECHANGED: // another window took the mouse
        launcher.down = NO_ITEM;
        return 0;
    case WM_MOUSEWHEEL:
        if (launcher.title) return 0;
        launcher.scroll -= MulDiv(GET_WHEEL_DELTA_WPARAM(wparam), draw_scale(&canvas, 80), WHEEL_DELTA);
        view_place(&launcher, &canvas); // also corrects it at both ends
        redraw(window);
        return 0;
    case WM_GETMINMAXINFO: // how small the window may get
        if (canvas.dpi) {
            ((MINMAXINFO *)lparam)->ptMinTrackSize = (POINT){draw_scale(&canvas, SMALLEST_WIDTH),
                                                             draw_scale(&canvas, SMALLEST_HEIGHT)};
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0); // ends the loop in wWinMain
        return 0;
    default:
        return DefWindowProcW(window, message, wparam, lparam); // Windows does the normal thing
    }
}

static HWND open_window(HINSTANCE program)
{
    const WNDCLASSW kind = {
        .style = CS_DBLCLKS, // Windows only reports double clicks if we ask
        .lpfnWndProc = handle_message, .hInstance = program, .lpszClassName = WINDOW_CLASS,
        .hCursor = LoadCursorA(NULL, IDC_ARROW), .hIcon = LoadIconA(program, MAKEINTRESOURCEA(1))
    };
    RegisterClassW(&kind);
    RECT free; // the part of the screen without the taskbar. On a small one, we take all of it
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &free, 0);
    int width = min(draw_scale(&canvas, NORMAL_WIDTH), free.right - free.left);
    int height = min(draw_scale(&canvas, NORMAL_HEIGHT), free.bottom - free.top);
    HWND window = CreateWindowExW(0, WINDOW_CLASS, L"KodVisor", WS_OVERLAPPEDWINDOW,
                                  (free.left + free.right - width) / 2, (free.top + free.bottom - height) / 2,
                                  width, height, NULL, NULL, program, NULL);
    if (!window) return NULL;
    BOOL dark = TRUE; // a title bar that fits our colors. An older Windows ignores it
    DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    return window;
}

static int fail(const wchar_t *text)
{
    MessageBoxW(NULL, text, L"KodVisor", MB_ICONERROR);
    return 1;
}

// Programs with windows start here instead of in "main", and get no console.
int WINAPI wWinMain(_In_ HINSTANCE program, _In_opt_ HINSTANCE unused, _In_ PWSTR command, _In_ int show)
{
    (void)unused, (void)command;
    // Two launchers would only confuse, so a second one shows the first.
    HWND open = FindWindowW(WINDOW_CLASS, NULL);
    if (open) {
        if (IsIconic(open)) ShowWindow(open, SW_RESTORE);
        SetForegroundWindow(open);
        return 0;
    }
    // Without the first line, Windows makes our picture bigger on some screens, and it gets
    // blurry. vm.exe inherits the second one: if a part of Windows is missing there, it ends with
    // an error code that we explain, instead of a message from Windows.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
    SetErrorMode(SEM_FAILCRITICALERRORS);
    if (!machines_find_home(launcher.home)) return fail(L"Can't find your folder for the machines.");
    if (!draw_create(&canvas, GetDpiForSystem())) return fail(L"Can't draw the window.");
    launcher.hot = launcher.down = NO_ITEM;
    load_machines();
    launcher.focus = launcher.count ? ITEM_LIST : ITEM_FOLDER;

    HWND window = open_window(program);
    if (!window || !SetTimer(window, TIMER, TIME_BETWEEN_LOOKS, NULL)) return fail(L"Can't open the window.");
    ShowWindow(window, show);
    MSG message;
    while (GetMessageW(&message, NULL, 0, 0) > 0) DispatchMessageW(&message);
    draw_destroy(&canvas);
    return 0;
}
