// KodVisor.exe: shows the user's machines and starts them. Each machine runs in its own vm.exe,
// so they go on when this window closes.
#include "../ui/theme.h"
#include "cards.h"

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
#define NORMAL_WIDTH 920 // in pixels of a normal screen
#define NORMAL_HEIGHT 620
#define SMALLEST_WIDTH 420
#define SMALLEST_HEIGHT 400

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
    launcher.focus = 0;
    launcher.hot = launcher.down = NO_BUTTON;
    redraw(window);
}

static void close_message(void)
{
    launcher.title = NULL;
    launcher.focus = min(launcher.old_focus, cards_button_count(&launcher) - 1);
    launcher.hot = launcher.down = NO_BUTTON;
}

// Reads the machines again, because the user may have changed them in another program. The VMs
// that we started stay with their machines.
static void load_machines(void)
{
    static SavedMachine found[MACHINES_MAX];
    static Card old[MACHINES_MAX];
    int old_count = launcher.count;
    memcpy(old, launcher.cards, sizeof(old));
    launcher.count = machines_list(launcher.home, found, MACHINES_MAX);
    for (int i = 0; i < launcher.count; i++) {
        Card *card = &launcher.cards[i];
        *card = (Card){.machine = found[i], .is_running = start_is_running(&found[i])};
        for (int j = 0; j < old_count; j++) {
            if (!old[j].process || _wcsicmp(old[j].machine.folder, found[i].folder) != 0) continue;
            card->process = old[j].process;
            card->is_running = true; // look_at_machines notices if it ended
            old[j].process = NULL;
        }
    }
    for (int i = 0; i < old_count; i++) {
        if (old[i].process) CloseHandle(old[i].process); // its folder is gone
    }
    int last = FIRST_CARD + launcher.count - 1;
    if (launcher.title) launcher.old_focus = min(launcher.old_focus, last);
    else launcher.focus = min(launcher.focus, last);
}

// Looks which VMs are still running, and explains those that failed.
static void look_at_machines(HWND window)
{
    for (int i = 0; i < launcher.count; i++) {
        Card *card = &launcher.cards[i];
        bool is_running;
        if (card->process) {
            is_running = WaitForSingleObject(card->process, 0) == WAIT_TIMEOUT;
            if (!is_running) {
                if (launcher.title) continue; // one message at a time. This one comes later
                DWORD code = 1;
                GetExitCodeProcess(card->process, &code);
                CloseHandle(card->process);
                card->process = NULL;
                if (code != 0) {
                    start_explain_end(&card->machine, code, launcher.message);
                    show_message(window, L"The machine stopped", launcher.message);
                }
            }
        } else {
            is_running = start_is_running(&card->machine);
        }
        if (is_running != card->is_running) redraw(window);
        card->is_running = is_running;
    }
}

static void start_card(HWND window, Card *card)
{
    Programs programs;
    const wchar_t *problem = start_find_programs(&programs);
    if (!problem) problem = start_machine(&card->machine, &programs, &card->process);
    if (problem) show_message(window, L"The machine can't start", problem);
    else card->is_running = true;
}

static void open_folder(HWND window)
{
    SHCreateDirectoryExW(window, launcher.home, NULL); // does nothing if it exists
    // More than 32 means that it worked. The reason is from the time of 16-bit Windows.
    if ((INT_PTR)ShellExecuteW(window, L"open", launcher.home, NULL, NULL, SW_SHOWNORMAL) <= 32) {
        show_message(window, L"The folder doesn't open", launcher.home);
    }
}

static void press_button(HWND window, int number)
{
    if (cards_button(&launcher, number)->is_disabled) return;
    if (launcher.title) close_message();
    else if (number == FOLDER_BUTTON) open_folder(window);
    else start_card(window, &launcher.cards[number - FIRST_CARD]);
    redraw(window);
}

static void use_key(HWND window, WPARAM key, bool is_repeated)
{
    int count = cards_button_count(&launcher), focus = launcher.focus;
    bool in_cards = !launcher.title && focus >= FIRST_CARD;
    switch (key) {
    case VK_TAB:
        focus = (focus + (GetKeyState(VK_SHIFT) < 0 ? count - 1 : 1)) % count;
        break;
    case VK_RIGHT: focus++; break;
    case VK_LEFT: focus--; break;
    case VK_DOWN: focus += in_cards ? launcher.columns : 1; break;
    case VK_UP: // from the first row to the button at the top
        focus = in_cards ? max(focus - launcher.columns, FOLDER_BUTTON) : focus;
        break;
    case VK_HOME: focus = 0; break;
    case VK_END: focus = count - 1; break;
    case VK_RETURN: case VK_SPACE:
        // A key that stays down must not close a message that it just opened.
        if (!is_repeated) press_button(window, focus);
        return;
    case VK_ESCAPE:
        if (launcher.title) press_button(window, 0);
        return;
    default:
        return;
    }
    if (focus >= 0 && focus < count) launcher.focus = focus;
    launcher.shows_focus = true;
    cards_show_focus(&launcher, &canvas);
    redraw(window);
}

static void use_mouse(HWND window, UINT message, int x, int y)
{
    int hot = cards_button_at(&launcher, x, y);
    if (hot != launcher.hot) redraw(window);
    launcher.hot = hot;
    if (message == WM_LBUTTONDOWN) {
        launcher.down = hot;
        launcher.shows_focus = false;
        if (hot != NO_BUTTON) launcher.focus = hot;
        SetCapture(window); // so we also hear when the button comes up outside the window
        redraw(window);
    } else if (message == WM_LBUTTONUP) {
        int down = launcher.down;
        launcher.down = NO_BUTTON;
        ReleaseCapture();
        redraw(window);
        // As everywhere in Windows, the user can still change their mind by moving away.
        if (down != NO_BUTTON && down == hot) press_button(window, down);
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
        cards_draw(&launcher, &canvas);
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
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP:
        use_mouse(window, message, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
        return 0;
    case WM_MOUSELEAVE:
        launcher.hot = NO_BUTTON;
        redraw(window);
        return 0;
    case WM_CAPTURECHANGED: // another window took the mouse
        launcher.down = NO_BUTTON;
        return 0;
    case WM_MOUSEWHEEL:
        if (launcher.title) return 0;
        launcher.scroll -= MulDiv(GET_WHEEL_DELTA_WPARAM(wparam), draw_scale(&canvas, 80), WHEEL_DELTA);
        cards_place(&launcher, &canvas); // also corrects it at both ends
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
        .lpfnWndProc = handle_message, .hInstance = program, .lpszClassName = WINDOW_CLASS,
        .hCursor = LoadCursorA(NULL, IDC_ARROW), .hIcon = LoadIconA(program, MAKEINTRESOURCEA(1))
    };
    RegisterClassW(&kind);
    HWND window = CreateWindowExW(0, WINDOW_CLASS, L"KodVisor", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                                  CW_USEDEFAULT, draw_scale(&canvas, NORMAL_WIDTH),
                                  draw_scale(&canvas, NORMAL_HEIGHT), NULL, NULL, program, NULL);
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
    launcher.hot = launcher.down = NO_BUTTON;
    load_machines();
    launcher.focus = launcher.count ? FIRST_CARD : FOLDER_BUTTON;

    HWND window = open_window(program);
    if (!window || !SetTimer(window, TIMER, TIME_BETWEEN_LOOKS, NULL)) return fail(L"Can't open the window.");
    ShowWindow(window, show);
    MSG message;
    while (GetMessageW(&message, NULL, 0, 0) > 0) DispatchMessageW(&message);
    draw_destroy(&canvas);
    return 0;
}
