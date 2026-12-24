// Checks the size of our window: it follows the guest's screen until the user resizes it, the
// picture keeps its shape, and full screen comes and goes. It runs in vm-tests-window.exe, without
// a VM.
#include "../ui/theme.h"
#include "tests.h"
#include "tests_screen.h"
#include "window_parts.h"

static volatile int width = 640, height = 480; // of the guest's screen
static int key_count;
static bool got_f;

// A picture of vertical stripes, so mixed colors would be easy to see.
static bool draw(void *context, VgaPicture *picture)
{
    (void)context;
    if (picture->width == width && picture->height == height) return false;
    picture->width = width;
    picture->height = height;
    for (int i = 0; i < width * height; i++) picture->pixels[i] = i % width % 2 ? 0xFF8000 : 0x0080FF;
    return true;
}

static bool press(void *context, uint16_t key, bool is_down)
{
    (void)context, (void)is_down;
    key_count++;
    if (key == 0x21) got_f = true;
    return false; // as a guest that hangs and has no more room. Our own keys must still work
}

static void move_mouse(void *context, int x, int y, int wheel, uint8_t buttons)
{
    (void)context, (void)x, (void)y, (void)wheel, (void)buttons;
}

static void look(void *context, Light *disk, Light *cd)
{
    (void)context, (void)disk, (void)cd;
}

static void do_nothing(void *context)
{
    (void)context;
}

static void pause_nothing(void *context, bool paused)
{
    (void)context, (void)paused;
}

static void test_place(void)
{
    const struct {
        SIZE area;
        int width, height;
        RECT expected;
    } cases[] = {
        {{640, 480}, 640, 480, {0, 0, 640, 480}},
        {{1920, 1080}, 640, 480, {240, 0, 1680, 1080}},   // black on the left and the right
        {{1000, 1000}, 720, 400, {0, 222, 1000, 777}},    // and above and below
        {{640, 512}, 1280, 1024, {0, 0, 640, 512}},       // smaller than the picture
        {{100, 100}, 0, 0, {0, 0, 0, 0}},                 // no picture yet
    };
    for (int i = 0; i < ARRAYSIZE(cases); i++) {
        RECT place = size_picture_place(cases[i].area, cases[i].width, cases[i].height);
        CHECK(EqualRect(&place, &cases[i].expected), true);
    }
}

// The guest changes its mode, and the window notices.
static void use_mode(Window *window, int new_width, int new_height)
{
    width = new_width;
    height = new_height;
    for (int i = 0; i < 100 && window->picture.width != new_width; i++) Sleep(20);
    CHECK(window->picture.width, new_width);
    SendMessageW(window->frame, WM_NULL, 0, 0); // waits until the window is done
}

static SIZE size_of(HWND handle)
{
    RECT inside;
    GetClientRect(handle, &inside);
    return (SIZE){inside.right, inside.bottom};
}

static void check_fits(Window *window)
{
    int bars = draw_scale(&window->bars, TOOLBAR_HEIGHT) + draw_scale(&window->bars, STATUS_HEIGHT);
    CHECK(size_of(window->handle).cx, width);
    CHECK(size_of(window->handle).cy, height);
    CHECK(size_of(window->frame).cx, width);
    CHECK(size_of(window->frame).cy, height + bars);
}

// As when the user pulls the border, until the inside has this size.
static void resize(Window *window, int new_width, int new_height)
{
    RECT size = {0, 0, new_width, new_height};
    AdjustWindowRect(&size, FRAME_STYLE, FALSE);
    SetWindowPos(window->frame, NULL, 0, 0, size.right - size.left, size.bottom - size.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

static void test_resize(Window *window)
{
    check_fits(window);
    use_mode(window, 800, 600);
    check_fits(window);
    use_mode(window, 640, 480);
    check_fits(window);

    // Two times as big, with 100 more pixels on each side. It must be inside the screen, because
    // we read what the window shows there.
    int bars = size_of(window->frame).cy - 480;
    use_mode(window, 480, 300);
    resize(window, 960 + 200, 600 + bars);
    CHECK(window->has_own_size, true);
    CHECK(size_of(window->handle).cx, 960);
    CHECK(size_of(window->handle).cy, 600);
    RECT place;
    GetWindowRect(window->handle, &place);
    MapWindowPoints(NULL, window->frame, (POINT *)&place, 2);
    CHECK(place.left, 100);
    CHECK(place.top, draw_scale(&window->bars, TOOLBAR_HEIGHT));
    CHECK(screen_use_size(960, 600), true);
    int wrong = 1;
    for (int try = 0; wrong && try < 100; try++, Sleep(20)) { // until Windows shows it
        screen_read(window->handle);
        wrong = 0;
        for (int i = 0; i < 960 * 600; i++) {
            wrong += (screen_pixels[i] & 0xFFFFFF) != (uint32_t)(i % 960 / 2 % 2 ? 0xFF8000 : 0x0080FF);
        }
    }
    CHECK(wrong, 0); // sharp squares

    use_mode(window, 1024, 768); // the window doesn't change, but the picture fits in it
    CHECK(size_of(window->frame).cx, 960 + 200);
    CHECK(size_of(window->handle).cx, 800);
    CHECK(size_of(window->handle).cy, 600);

    resize(window, 10, 10); // there is a smallest size
    CHECK(size_of(window->frame).cx >= draw_scale(&window->bars, 520), true);
    CHECK(size_of(window->handle).cy > 0, true);

    use_mode(window, 640, 480);
    resize(window, 640, 480 + bars); // exactly right again, so it follows the guest again
    CHECK(window->has_own_size, false);
    use_mode(window, 800, 600);
    check_fits(window);
}

static void press_full(Window *window)
{
    const struct {
        WPARAM key;
        uint32_t number;
    } keys[] = {{VK_CONTROL, 0x1D}, {VK_MENU, 0x38}, {'F', 0x21}};
    bool was_full = window->is_full;
    for (int i = 0; i < 3; i++) fake_key(window->handle, keys[i].key, keys[i].number, false, true);
    for (int i = 2; i >= 0; i--) fake_key(window->handle, keys[i].key, keys[i].number, false, false);
    // Windows gives posted messages after sent ones, so a sent one doesn't wait for them.
    for (int i = 0; i < 100 && (window->is_full == was_full || window->has_control); i++) Sleep(20);
    SendMessageW(window->frame, WM_NULL, 0, 0);
    CHECK(window->is_full, !was_full);
}

// Looks at the pixels until the toolbar is there, or gone. Windows paints a bit later.
static bool wait_for_toolbar(Window *window, bool is_there)
{
    SIZE size = size_of(window->frame);
    CHECK(screen_use_size(size.cx, size.cy), true);
    for (int i = 0; i < 100; i++, Sleep(20)) {
        screen_read(window->frame);
        if (((screen_pixels[2 * size.cx + size.cx / 2] & 0xFFFFFF) == THEME_PANEL) == is_there) return true;
    }
    return false;
}

static void move(HWND handle, int x, int y)
{
    SendMessageW(handle, WM_MOUSEMOVE, 0, MAKELPARAM(x, y));
}

static void test_full(Window *window)
{
    RECT before, now;
    GetWindowRect(window->frame, &before);
    MONITORINFO screen = {.cbSize = sizeof(screen)};
    GetMonitorInfoW(MonitorFromWindow(window->frame, MONITOR_DEFAULTTONEAREST), &screen);
    int toolbar = draw_scale(&window->bars, TOOLBAR_HEIGHT);

    press_full(window);
    CHECK(got_f, false); // that key wasn't for the guest
    CHECK(key_count > 0, true);
    GetWindowRect(window->frame, &now);
    CHECK(EqualRect(&now, &screen.rcMonitor), true);
    SIZE all = size_of(window->frame);
    RECT expected = size_picture_place(all, 800, 600);
    CHECK(size_of(window->handle).cx, expected.right - expected.left);
    CHECK(size_of(window->handle).cy, expected.bottom - expected.top);
    // The status bar says how to leave, and then it goes too.
    CHECK(size_shows_status(window), true);
    CHECK(IsRectEmpty(&window->tools[TOOL_FULL].box), true);
    CHECK(wait_for_toolbar(window, false), true);
    window->notice_end = 0;
    for (int i = 0; i < 100 && size_shows_status(window); i++) Sleep(20);
    CHECK(size_shows_status(window), false);

    // The free mouse touches the top of the guest's screen, and the toolbar is over it.
    move(window->handle, 10, 50);
    CHECK(size_shows_toolbar(window), false);
    move(window->handle, 10, 0);
    CHECK(size_shows_toolbar(window), true);
    CHECK(wait_for_toolbar(window, true), true);
    move(window->frame, all.cx / 2, toolbar + 5);
    CHECK(size_shows_toolbar(window), false);
    CHECK(wait_for_toolbar(window, false), true);

    // With the guest's mouse, the toolbar doesn't come.
    SendMessageW(window->handle, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(50, 50));
    CHECK(window->has_mouse, true);
    move(window->handle, 10, 0);
    CHECK(size_shows_toolbar(window), false);
    SendMessageW(window->handle, WM_KILLFOCUS, 0, 0);

    press_full(window);
    GetWindowRect(window->frame, &now);
    CHECK(EqualRect(&now, &before), true);
    CHECK(size_shows_toolbar(window), true);
    check_fits(window);

    // The guest changes its mode in full screen, and the user leaves with the button.
    press_full(window);
    use_mode(window, 640, 480);
    move(window->handle, 10, 0);
    RECT box = window->tools[TOOL_FULL].box;
    CHECK(IsRectEmpty(&box), false);
    LPARAM place = MAKELPARAM(box.left + 5, box.top + 5);
    SendMessageW(window->frame, WM_LBUTTONDOWN, MK_LBUTTON, place);
    SendMessageW(window->frame, WM_LBUTTONUP, 0, place);
    CHECK(window->is_full, false);
    check_fits(window);
}

static void test_large(Window *window)
{
    ShowWindow(window->frame, SW_MAXIMIZE);
    CHECK(IsZoomed(window->frame) != 0, true);
    use_mode(window, 800, 600);
    CHECK(IsZoomed(window->frame) != 0, true);
    press_full(window);
    press_full(window);
    CHECK(IsZoomed(window->frame) != 0, true);
    ShowWindow(window->frame, SW_RESTORE);
    check_fits(window);
}

// The mouse of these tests isn't the real one, but Windows also tells the window about the real one:
// where it rests, or that it isn't there. In full screen, that hid the toolbar, sometimes just before
// a test clicked on it. The tests send their messages, and Windows posts its own, so we can tell.
static LRESULT CALLBACK ignore_real_mouse(HWND handle, UINT message, WPARAM wparam, LPARAM lparam)
{
    if ((message == WM_MOUSEMOVE || message == WM_MOUSELEAVE) && !InSendMessage()) return 0;
    return frame_handle_message(handle, message, wparam, lparam);
}

void test_sizes(void)
{
    static Window window;
    static const WindowActions actions = {
        .draw = draw, .press = press, .move_mouse = move_mouse, .look = look, .restart = do_nothing,
        .pause = pause_nothing, .close = do_nothing
    };
    test_place();
    bool opened = window_create(&window, NULL, &actions);
    CHECK(opened, true);
    if (!opened) return;
    SetWindowLongPtrW(window.frame, GWLP_WNDPROC, (LONG_PTR)ignore_real_mouse);
    test_resize(&window);
    test_full(&window);
    test_large(&window);
    window_destroy(&window);
    screen_use_size(SCREEN_WIDTH, SCREEN_HEIGHT);
}
