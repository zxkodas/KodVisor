// Presses the buttons of our window's toolbar, without a VM behind it, and looks at the lights in
// its status bar. It runs in vm-tests-window.exe, on the hidden desktop.
#include "../ui/theme.h"
#include "tests.h"
#include "tests_screen.h"
#include "window.h"

#include <stdio.h>

static int picture_width = SCREEN_WIDTH;
static uint32_t keys[16]; // what the guest got. The highest bit means "it came up"
static bool hears_button;
static int key_count, button_presses, restarts, closes, pauses, continues, taken_out;
static volatile LONG disk_uses, cd_uses;
static volatile bool cd_is_out;

static bool draw(void *context, VgaPicture *picture)
{
    (void)context;
    if (picture->width == picture_width) return false;
    picture->width = picture_width;
    picture->height = 200;
    for (int i = 0; i < picture->width * picture->height; i++) picture->pixels[i] = 0x123456;
    picture->pixels[1] = 0xFF8000; // the second pixel of the first row
    return true;
}

static bool press(void *context, uint16_t key, bool is_down)
{
    (void)context;
    if (key_count < ARRAYSIZE(keys)) keys[key_count++] = key | (is_down ? 0 : 0x80000000);
    return true;
}

static void move_mouse(void *context, int x, int y, int wheel, uint8_t buttons)
{
    (void)context, (void)x, (void)y, (void)wheel, (void)buttons;
}

static void look(void *context, Light *disk, Light *cd)
{
    (void)context;
    *disk = (Light){true, (uint32_t)disk_uses};
    *cd = (Light){!cd_is_out, (uint32_t)cd_uses};
}

static void restart(void *context)
{
    (void)context;
    restarts++;
}

static void pause_vm(void *context, bool paused)
{
    (void)context;
    if (paused) pauses++;
    else continues++;
}

static const char *change_cd(void *context, const char *path)
{
    (void)context;
    if (!path) taken_out++;
    return NULL;
}

static bool hears_power_button(void *context)
{
    (void)context;
    return hears_button;
}

static void press_power_button(void *context)
{
    (void)context;
    button_presses++;
}

static void close_wanted(void *context)
{
    (void)context;
    closes++;
}

static const WindowActions actions = {
    .draw = draw, .press = press, .move_mouse = move_mouse, .look = look, .restart = restart,
    .pause = pause_vm, .change_cd = change_cd, .hears_power_button = hears_power_button,
    .press_power_button = press_power_button, .close = close_wanted
};

// SendMessage waits until the window is done with the message, so the results are there afterwards.
static void click(Window *window, int tool)
{
    // The window's own thread may be placing the buttons again right now, for example for a light.
    RECT box = window->tools[tool].box;
    for (int i = 0; i < 50 && IsRectEmpty(&box); i++, Sleep(20)) box = window->tools[tool].box;
    LPARAM place = MAKELPARAM((box.left + box.right) / 2, (box.top + box.bottom) / 2);
    CHECK(IsRectEmpty(&box), false);
    SendMessageW(window->frame, WM_MOUSEMOVE, 0, place);
    SendMessageW(window->frame, WM_LBUTTONDOWN, MK_LBUTTON, place);
    SendMessageW(window->frame, WM_LBUTTONUP, 0, place);
}

static void press_key(Window *window, WPARAM key)
{
    SendMessageW(window->frame, WM_KEYDOWN, key, 1);
}

static void test_buttons(Window *window)
{
    click(window, TOOL_RESTART);
    CHECK(restarts, 1);
    // The button goes down on Restart, but comes up on the next one.
    RECT box = window->tools[TOOL_RESTART].box, next = window->tools[TOOL_KEYS].box;
    SendMessageW(window->frame, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(box.left + 5, box.top + 5));
    SendMessageW(window->frame, WM_LBUTTONUP, 0, MAKELPARAM(next.left + 5, next.top + 5));
    CHECK(restarts, 1);
    CHECK(key_count, 0);

    click(window, TOOL_KEYS);
    const uint32_t expected[] = {0x1D, 0x38, 0xE053, 0x8000E053, 0x80000038, 0x8000001D};
    CHECK(key_count, ARRAYSIZE(expected));
    for (int i = 0; i < ARRAYSIZE(expected); i++) CHECK(keys[i], expected[i]);
}

static void test_turn_off(Window *window)
{
    click(window, TOOL_OFF); // it only asks
    CHECK(window->asks, true);
    CHECK(IsRectEmpty(&window->tools[TOOL_RESTART].box), true);
    click(window, TOOL_CANCEL);
    CHECK(window->asks, false);
    click(window, TOOL_OFF);
    press_key(window, VK_RETURN); // the question starts at Cancel
    CHECK(window->asks, false);
    click(window, TOOL_OFF);
    press_key(window, VK_ESCAPE);
    CHECK(window->asks, false);
    click(window, TOOL_OFF); // a click on the guest's screen also means no
    SendMessageW(window->handle, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(50, 50));
    CHECK(window->asks, false);
    CHECK(window->has_mouse, true);
    SendMessageW(window->handle, WM_KILLFOCUS, 0, 0);
    CHECK(window->has_mouse, false);
    CHECK(closes, 0);

    click(window, TOOL_OFF);
    click(window, TOOL_YES);
    CHECK(closes, 1);
    click(window, TOOL_OFF);
    press_key(window, VK_TAB);
    press_key(window, VK_RETURN);
    CHECK(closes, 2);
}

// "Shut down" is only there if the guest hears the power button.
static void test_shut_down(Window *window)
{
    closes = 0;
    click(window, TOOL_OFF);
    CHECK(IsRectEmpty(&window->tools[TOOL_SHUT_DOWN].box), true);
    CHECK(window->tools[TOOL_YES].is_main, true);
    click(window, TOOL_CANCEL);

    hears_button = true;
    click(window, TOOL_OFF);
    CHECK(window->tools[TOOL_YES].is_main, false);
    CHECK(window->tools[TOOL_SHUT_DOWN].is_main, true);
    click(window, TOOL_SHUT_DOWN);
    CHECK(button_presses, 1);
    CHECK(window->asks, ASKS_NOTHING);
    CHECK(*window->notice != 0, true);
    CHECK(closes, 0); // the guest does the rest
    click(window, TOOL_OFF);
    click(window, TOOL_YES); // turning off at once still works
    CHECK(closes, 1);
    CHECK(button_presses, 1);
    click(window, TOOL_PAUSE);
    click(window, TOOL_OFF);
    click(window, TOOL_SHUT_DOWN); // this also ends the pause
    CHECK(window->is_paused, false);
    CHECK(button_presses, 2);
    pauses = 0;
}

static void test_pause(Window *window)
{
    key_count = 0;
    SendMessageW(window->handle, WM_KEYDOWN, 'A', 0x1E << 16 | 1);
    SendMessageW(window->handle, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(50, 50));
    CHECK(window->has_mouse, true);
    click(window, TOOL_PAUSE);
    CHECK(pauses, 1);
    CHECK(keys[1], 0x8000001E); // the key came up before
    CHECK(window->has_mouse, false);
    SendMessageW(window->handle, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(50, 50));
    CHECK(window->has_mouse, false); // nobody would use it
    click(window, TOOL_KEYS); // the button is off
    CHECK(key_count, 2);
    click(window, TOOL_PAUSE);
    CHECK(continues, 1);
    click(window, TOOL_PAUSE);
    click(window, TOOL_RESTART); // this also ends the pause
    CHECK(window->is_paused, false);
    CHECK(pauses, 2);
}

static void test_cd_button(Window *window)
{
    CHECK(wcscmp(window->cd_name, L"my disc.iso"), 0);
    click(window, TOOL_CD);
    CHECK(window->asks, ASKS_CD);
    CHECK(IsRectEmpty(&window->tools[TOOL_YES].box), true);
    click(window, TOOL_CANCEL);
    CHECK(taken_out, 0);
    click(window, TOOL_CD);
    press_key(window, VK_RIGHT); // from Cancel to "Take out"
    press_key(window, VK_RETURN);
    CHECK(taken_out, 1);
    CHECK(window->asks, ASKS_NOTHING);
    CHECK(window->cd_name[0], 0);

    // Now the guest opens the drive itself, while the window asks. The window has to close the file.
    wcscpy(window->cd_name, L"my disc.iso");
    click(window, TOOL_CD);
    CHECK(window->asks, ASKS_CD);
    cd_is_out = true;
    for (int i = 0; i < 100 && window->asks; i++) Sleep(20);
    CHECK(window->asks, ASKS_NOTHING);
    CHECK(taken_out, 2);
    CHECK(window->cd_name[0], 0);
    Sleep(200);
    CHECK(taken_out, 2); // only once
    cd_is_out = false;
}

// The picture must be the same in the file, pixel by pixel.
static void test_screenshot(Window *window)
{
    wchar_t folder[MAX_PATH], path[MAX_PATH + 100];
    GetTempPathW(MAX_PATH - 40, folder);
    swprintf(folder + wcslen(folder), 40, L"vm-screenshots-%lu", GetCurrentProcessId());
    CHECK(CreateDirectoryW(folder, NULL), true);
    window->screenshots = folder;
    click(window, TOOL_SCREENSHOT);
    click(window, TOOL_SCREENSHOT); // doesn't replace the first one
    CHECK(*window->notice != 0, true);

    WIN32_FIND_DATAW found;
    swprintf(path, ARRAYSIZE(path), L"%ls\\KodVisor *.png", folder);
    HANDLE search = FindFirstFileW(path, &found);
    int count = 0;
    if (search != INVALID_HANDLE_VALUE) {
        do {
            Picture picture;
            swprintf(path, ARRAYSIZE(path), L"%ls\\%ls", folder, found.cFileName);
            CHECK(picture_load(path, &picture), true);
            CHECK(picture.width, SCREEN_WIDTH);
            CHECK(picture.height, 200);
            int wrong = 0;
            for (int i = 0; picture.pixels && i < picture.width * picture.height; i++) {
                wrong += (picture.pixels[i] & 0xFFFFFF) != window->picture.pixels[i];
            }
            CHECK(wrong, 0);
            picture_free(&picture);
            DeleteFileW(path);
            count++;
        } while (FindNextFileW(search, &found));
        FindClose(search);
    }
    CHECK(count, 2);
    CHECK(RemoveDirectoryW(folder), true);
    click(window, TOOL_SCREENSHOT); // now the folder is gone
    CHECK(wcscmp(window->notice, L"Can't save in Pictures"), 0);
}

// Counts the orange pixels in one part of the status bar.
static int count_orange(Window *window, int from, int to)
{
    RECT size;
    GetClientRect(window->frame, &size);
    screen_read(window->frame);
    int count = 0;
    for (int y = size.bottom - draw_scale(&window->bars, STATUS_HEIGHT); y < size.bottom; y++) {
        for (int x = from; x < to; x++) count += (screen_pixels[y * size.right + x] & 0xFFFFFF) == THEME_MAIN;
    }
    return count;
}

static bool wait_for_light(Window *window, int from, int to, bool is_on, volatile LONG *uses)
{
    for (ULONGLONG start = GetTickCount64(); GetTickCount64() - start < PATIENCE; Sleep(20)) {
        if (uses) (*uses)++; // it works all the time
        if ((count_orange(window, from, to) > 0) == is_on) return true;
    }
    return false;
}

static void test_lights(Window *window)
{
    RECT size;
    GetClientRect(window->frame, &size);
    CHECK(screen_use_size(size.right, size.bottom), true);
    int middle = draw_scale(&window->bars, 18 + 90), end = draw_scale(&window->bars, 18 + 180);
    CHECK(wait_for_light(window, 0, size.right, false, NULL), true);
    CHECK(wait_for_light(window, 0, middle, true, &disk_uses), true);
    CHECK(count_orange(window, middle, size.right), 0);
    CHECK(wait_for_light(window, 0, middle, false, NULL), true);
    CHECK(wait_for_light(window, middle, end, true, &cd_uses), true);
    CHECK(wait_for_light(window, 0, size.right, false, NULL), true);
    SendMessageW(window->handle, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(50, 50)); // the guest has the mouse
    CHECK(wait_for_light(window, end, size.right, true, NULL), true);
    SendMessageW(window->handle, WM_KILLFOCUS, 0, 0);
    screen_use_size(SCREEN_WIDTH, SCREEN_HEIGHT);
}

// The bars must still fit around a narrow picture.
static void test_narrow(Window *window)
{
    CHECK(window->tools[TOOL_RESTART].text != NULL, true);
    picture_width = 320;
    RECT size, bars;
    for (int i = 0; i < 100 && window->picture.width != 320; i++) Sleep(20);
    SendMessageW(window->frame, WM_NULL, 0, 0); // waits until the window is done
    GetClientRect(window->handle, &size);
    GetClientRect(window->frame, &bars);
    CHECK(size.right, 320);
    CHECK(size.bottom, 200);
    CHECK(bars.right > 320, true);
    CHECK(window->tools[TOOL_RESTART].text == NULL, true);
    CHECK(window->tools[TOOL_SCREENSHOT].box.right < window->tools[TOOL_OFF].box.left, true);
    CHECK(window->tools[TOOL_OFF].box.right < bars.right, true);
    click(window, TOOL_OFF);
    CHECK(window->tools[TOOL_SHUT_DOWN].is_main, true); // with all its buttons
    CHECK(window->tools[TOOL_CANCEL].box.left > draw_scale(&window->bars, 200), true); // room for the text
    click(window, TOOL_CANCEL);
}

// Windows wants to restart, for example after an update. This has to be the last test.
static void test_end_of_windows(Window *window)
{
    wchar_t reason[MAX_STR_BLOCKREASON];
    DWORD size = ARRAYSIZE(reason);
    closes = 0;
    CHECK(SendMessageW(window->frame, WM_QUERYENDSESSION, 0, 0), FALSE);
    CHECK(ShutdownBlockReasonQuery(window->frame, reason, &size) != 0, true);
    SendMessageW(window->frame, WM_ENDSESSION, FALSE, 0); // the user went back
    CHECK(closes, 0);
    // The user restarts anyway. The window must not answer before the VM has ended.
    DWORD_PTR answer;
    CHECK(SendMessageTimeoutW(window->frame, WM_ENDSESSION, TRUE, 0, SMTO_NORMAL, 300, &answer), 0);
    CHECK(closes, 1);
    CHECK(IsWindow(window->frame) != 0, true); // window_destroy closes it
}

void test_toolbar(void)
{
    static Window window = {.has_cd_drive = true, .cd_file = "C:\\discs/my disc.iso"};
    bool opened = window_create(&window, NULL, &actions);
    CHECK(opened, true);
    if (!opened) return;
    test_buttons(&window);
    test_turn_off(&window);
    test_shut_down(&window);
    test_pause(&window);
    test_cd_button(&window);
    test_lights(&window);
    test_screenshot(&window);
    test_narrow(&window);
    test_end_of_windows(&window);
    window_destroy(&window);
}
