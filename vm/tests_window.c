// Checks which keys and mouse moves our window gives. Then it starts a real BIOS with a screen,
// opens its menu with a key, and reads its text from the window.
//
// Windows can have several desktops, and only one is visible. This test makes another one, so
// no window appears while you work.
#include "tests.h"
#include "tests_screen.h"
#include "window.h"

#define GRAY 0xAAAAAA

void test_toolbar(void); // in tests_toolbar.c
void test_sizes(void);   // in tests_size.c

// --- Our window, without a VM ---

static uint32_t keys[64]; // what the window gave us. The highest bit means "it came up"
static volatile LONG key_count;
static HANDLE all_sent; // the window waits for this at its first key

static bool draw(void *context, VgaPicture *picture)
{
    (void)context;
    if (picture->width) return false;
    picture->width = SCREEN_WIDTH;
    picture->height = SCREEN_HEIGHT;
    return true;
}

static bool press(void *context, uint16_t key, bool is_down)
{
    (void)context;
    WaitForSingleObject(all_sent, PATIENCE);
    if (key_count < ARRAYSIZE(keys)) keys[key_count++] = key | (is_down ? 0 : 0x80000000);
    return true;
}

static void do_nothing(void *context)
{
    (void)context;
}

static void move_nowhere(void *context, int x, int y, int wheel, uint8_t buttons)
{
    (void)context, (void)x, (void)y, (void)wheel, (void)buttons;
}

static bool press_nothing(void *context, uint16_t key, bool is_down)
{
    (void)context, (void)key, (void)is_down;
    return true;
}

typedef struct {
    int x, y, wheel, buttons;
} Move;

static Move moves[16]; // what the window told the guest's mouse
static volatile LONG move_count;

static void move_mouse(void *context, int x, int y, int wheel, uint8_t buttons)
{
    (void)context;
    if (move_count < ARRAYSIZE(moves)) moves[move_count++] = (Move){x, y, wheel, buttons};
}

static void look_at_nothing(void *context, Light *disk, Light *cd)
{
    (void)context, (void)disk, (void)cd;
}

static void pause_nothing(void *context, bool paused)
{
    (void)context, (void)paused;
}

static const char *change_nothing(void *context, const char *path)
{
    (void)context, (void)path;
    return NULL;
}

static WindowActions actions_with(bool (*press_key)(void *context, uint16_t key, bool is_down),
                                  void (*move)(void *context, int x, int y, int wheel, uint8_t buttons))
{
    return (WindowActions){.draw = draw, .press = press_key, .move_mouse = move, .look = look_at_nothing,
                           .restart = do_nothing, .pause = pause_nothing, .change_cd = change_nothing, .close = do_nothing};
}

#define UP 0x80000000

static void test_keys(void)
{
    static Window window;
    all_sent = CreateEventW(NULL, TRUE, FALSE, NULL); // TRUE: stays on once it's set
    WindowActions actions = actions_with(press, move_nowhere);
    bool opened = window_create(&window, NULL, &actions);
    CHECK(opened, true);
    if (!opened) return;
    HWND handle = window.handle;
    fake_key(handle, 'A', 0x1E, false, true);
    fake_key(handle, 'A', 0x1E, false, true); // it repeats
    fake_key(handle, 'A', 0x1E, false, false);
    fake_key(handle, VK_UP, 0x48, true, true);
    fake_key(handle, VK_UP, 0x48, true, false);
    fake_key(handle, VK_PAUSE, 0x45, false, true);
    fake_key(handle, VK_PAUSE, 0x45, false, false);
    fake_key(handle, VK_NUMLOCK, 0x45, true, true);
    fake_key(handle, VK_NUMLOCK, 0x45, true, false);
    fake_key(handle, VK_SNAPSHOT, 0x37, true, false); // Print Screen
    fake_key(handle, VK_TAB, 0x0F, false, false); // it went down in another window
    // AltGr. Windows sends a Ctrl with it, at the same time.
    fake_key(handle, VK_CONTROL, 0x1D, false, true);
    fake_key(handle, VK_MENU, 0x38, true, true);
    fake_key(handle, VK_CONTROL, 0x1D, false, false);
    fake_key(handle, VK_MENU, 0x38, true, false);
    fake_key(handle, VK_CONTROL, 0x1D, false, true); // a real Ctrl
    fake_key(handle, 'C', 0x2E, false, true);
    PostMessageW(handle, WM_KILLFOCUS, 0, 0); // the user goes to another window
    SetEvent(all_sent);
    const uint32_t expected[] = {
        0x1E, 0x1E, 0x1E | UP, 0xE048, 0xE048 | UP, KEY_PAUSE, 0x45, 0x45 | UP,
        0xE037, 0xE037 | UP, 0xE038, 0xE038 | UP,
        0x1D, 0x2E, 0x1D | UP, 0x2E | UP
    };
    ULONGLONG start = GetTickCount64();
    while (key_count < ARRAYSIZE(expected) && GetTickCount64() - start < PATIENCE) Sleep(10);
    Sleep(50); // in case there are too many
    CHECK(key_count, ARRAYSIZE(expected));
    if (key_count > ARRAYSIZE(expected)) printf("The first key too many is %X\n", keys[ARRAYSIZE(expected)]);
    for (int i = 0; i < ARRAYSIZE(expected); i++) CHECK(keys[i], expected[i]);

    window_destroy(&window);
    CloseHandle(all_sent);
}

// A guest's picture can be bigger than the user's screen. The window must not be cut then.
static void test_big_window(void)
{
    static Window window;
    WindowActions actions = actions_with(press_nothing, move_nowhere);
    bool opened = window_create(&window, NULL, &actions);
    CHECK(opened, true);
    if (!opened) return;
    SetWindowPos(window.frame, NULL, 0, 0, 9000, 9000, SWP_NOZORDER | SWP_NOACTIVATE);
    RECT size;
    GetWindowRect(window.frame, &size);
    CHECK(size.right - size.left, 9000);
    CHECK(size.bottom - size.top, 9000);
    window_destroy(&window);
}

static void wait_for_moves(int count)
{
    ULONGLONG start = GetTickCount64();
    while (move_count < count && GetTickCount64() - start < PATIENCE) Sleep(10);
    Sleep(50); // in case there are too many
    CHECK(move_count, count);
}

// The guest only gets the mouse after a click, and it gets the steps between two places.
static void test_clicks(void)
{
    static Window window = {.name = "My PC"};
    WindowActions actions = actions_with(press_nothing, move_mouse);
    bool opened = window_create(&window, NULL, &actions);
    CHECK(opened, true);
    if (!opened) return;
    HWND handle = window.handle;
    fake_mouse(handle, WM_MOUSEMOVE, 100, 100, 0);
    fake_mouse(handle, WM_LBUTTONDOWN, 100, 100, MK_LBUTTON); // this click isn't for the guest
    fake_mouse(handle, WM_LBUTTONUP, 100, 100, 0);
    fake_mouse(handle, WM_MOUSEMOVE, 110, 95, 0);
    wait_for_moves(1);
    wchar_t title[64];
    GetWindowTextW(window.frame, title, ARRAYSIZE(title));
    CHECK(wcscmp(title, L"My PC - KodVisor"), 0);
    CHECK(window.has_mouse, true);

    fake_mouse(handle, WM_RBUTTONDOWN, 110, 95, MK_RBUTTON);
    fake_mouse(handle, WM_MOUSEMOVE, 100, 100, MK_RBUTTON);
    // Half a step of the wheel, two times. Its "x" and "y" are a place on the screen.
    PostMessageW(handle, WM_MOUSEWHEEL, MAKEWPARAM(MK_RBUTTON, WHEEL_DELTA / 2), MAKELPARAM(5, 5));
    PostMessageW(handle, WM_MOUSEWHEEL, MAKEWPARAM(MK_RBUTTON, WHEEL_DELTA / 2), MAKELPARAM(5, 5));
    // Ctrl+Alt gives the mouse back to Windows. The guest is told that the button came up.
    fake_key(handle, VK_CONTROL, 0x1D, false, true);
    fake_key(handle, VK_MENU, 0x38, false, true);
    fake_key(handle, VK_MENU, 0x38, false, false);
    fake_key(handle, VK_CONTROL, 0x1D, false, false);
    fake_mouse(handle, WM_MOUSEMOVE, 0, 0, 0);
    const Move expected[] = {
        {10, -5, 0, 0}, {0, 0, 0, MOUSE_RIGHT}, {-10, 5, 0, MOUSE_RIGHT}, {0, 0, 1, MOUSE_RIGHT},
        {0, 0, 0, 0}
    };
    wait_for_moves(ARRAYSIZE(expected));
    for (int i = 0; i < ARRAYSIZE(expected) && i < move_count; i++) {
        CHECK(moves[i].x, expected[i].x);
        CHECK(moves[i].y, expected[i].y);
        CHECK(moves[i].wheel, expected[i].wheel);
        CHECK(moves[i].buttons, expected[i].buttons);
    }
    CHECK(window.has_mouse, false);
    window_destroy(&window);
}

// --- The BIOS ---

static void test_screen(HWND window, HANDLE vm)
{
    RECT size;
    GetClientRect(window, &size);
    CHECK(size.right, SCREEN_WIDTH);
    CHECK(size.bottom, SCREEN_HEIGHT);

    screen_expect(window, "SeaBIOS (version rel-1.17.0");
    screen_expect(window, "Press ESC for boot menu.");
    fake_key(window, VK_ESCAPE, 0x01, false, true);
    fake_key(window, VK_ESCAPE, 0x01, false, false);
    screen_expect(window, "Select boot device:");
    // The same key leaves the menu, but only after 1.5 seconds. Impatient people press it many
    // times.
    Sleep(2000);
    fake_key(window, VK_ESCAPE, 0x01, false, true);
    fake_key(window, VK_ESCAPE, 0x01, false, false);
    screen_expect(window, "No bootable device.");
    int wrong = 0;
    for (int i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT; i++) {
        uint32_t color = screen_pixels[i] & 0xFFFFFF;
        wrong += color != 0 && color != GRAY;
    }
    CHECK(wrong, 0);

    // The BIOS waits forever now, so the VM should use almost no CPU, even with its window.
    ULONGLONG before = screen_time_used(vm);
    Sleep(2000);
    ULONGLONG used = screen_time_used(vm) - before;
    if (used > 200) printf("It used %llu ms of CPU in 2 seconds\n", used);
    CHECK(used <= 200, true);

    // Restart is the first button of the toolbar.
    HWND frame = GetAncestor(window, GA_ROOT);
    int x = 30 * (int)GetDpiForSystem() / 96;
    fake_mouse(frame, WM_LBUTTONDOWN, x, x, MK_LBUTTON);
    fake_mouse(frame, WM_LBUTTONUP, x, x, 0);
    screen_expect(window, "Press ESC for boot menu.");
    screen_expect(window, "No bootable device.");
}

static void click_tool(HWND frame, int number)
{
    // In the narrowest window, no button has a word, so we know where each one is.
    int x = (12 + number * (44 + 6) + 22) * (int)GetDpiForSystem() / 96;
    int y = 30 * (int)GetDpiForSystem() / 96;
    fake_mouse(frame, WM_LBUTTONDOWN, x, y, MK_LBUTTON);
    fake_mouse(frame, WM_LBUTTONUP, x, y, 0);
}

// The user puts a disc in the empty drive, with the button and Windows' own window for files.
static bool put_in_cd(HWND frame, const char *path)
{
    click_tool(frame, TOOL_CD);
    HWND dialog = NULL, name = NULL;
    for (int i = 0; i < PATIENCE / 50 && !(name && IsWindowVisible(dialog)); i++, Sleep(50)) {
        dialog = FindWindowW(L"#32770", NULL); // what Windows calls such a window
        name = dialog ? GetDlgItem(dialog, 0x47C) : NULL; // the field for the name
    }
    CHECK(name != NULL, true);
    if (!name) return false;
    SendMessageA(name, WM_SETTEXT, 0, (LPARAM)path);
    PostMessageW(dialog, WM_COMMAND, IDOK, 0);
    for (int i = 0; i < PATIENCE / 50 && IsWindow(dialog); i++) Sleep(50);
    CHECK(IsWindow(dialog) != 0, false);
    return true;
}

// Starts without a disc, puts one in, and restarts. The program on that CD turns the PC off.
static void test_new_cd(HWND window, HANDLE vm, const char *cd)
{
    HWND frame = GetAncestor(window, GA_ROOT);
    screen_expect(window, "No bootable device.");
    SetWindowPos(frame, NULL, 0, 0, 1, 1, SWP_NOZORDER | SWP_NOMOVE | SWP_NOACTIVATE);
    if (!put_in_cd(frame, cd)) return;
    click_tool(frame, TOOL_RESTART);
    screen_expect_off(vm);
}

int main(int argc, char **argv)
{
    if (argc != 5) return 2;
    if (!screen_prepare(argv[3])) return 1;

    test_keys();
    test_clicks();
    test_big_window();
    test_toolbar();
    test_sizes();
    char options[1024];
    snprintf(options, sizeof(options), "--screen \"%s\" --bios \"%s\"", argv[3], argv[2]);
    PROCESS_INFORMATION process;
    if (screen_start_vm(argv[1], options, &process)) {
        HWND window = screen_wait_for_window();
        CHECK(window != NULL, true);
        if (window) test_screen(window, process.hProcess);
        screen_end_vm(window, &process);
    }
    snprintf(options, sizeof(options), "--cd none --screen \"%s\" --bios \"%s\"", argv[3], argv[2]);
    if (screen_start_vm(argv[1], options, &process)) {
        HWND window = screen_wait_for_window();
        CHECK(window != NULL, true);
        if (window) test_new_cd(window, process.hProcess, argv[4]);
        screen_end_vm(window, &process);
    }
    if (failures) return 1;
    printf("ok      SeaBIOS in a window with a toolbar: %d checks\n", checks);
    return 0;
}
