// Checks which keys our window gives. Then it starts a real BIOS with a screen, opens its menu
// with a key, and reads its text from the window.
//
// Windows can have several desktops, and only one is visible. This test makes another one, so
// no window appears while you work.
#include "tests.h"
#include "tests_screen.h"
#include "window.h"

#define GRAY 0xAAAAAA

// The CPU time that a process used, in milliseconds.
static ULONGLONG time_used(HANDLE process)
{
    FILETIME created, ended;
    ULARGE_INTEGER kernel, user; // both have the same two halves as a FILETIME
    GetProcessTimes(process, &created, &ended, (FILETIME *)&kernel, (FILETIME *)&user);
    return (kernel.QuadPart + user.QuadPart) / 10000;
}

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

#define UP 0x80000000

static void test_keys(void)
{
    static Window window;
    all_sent = CreateEventW(NULL, TRUE, FALSE, NULL); // TRUE: stays on once it's set
    bool opened = window_create(&window, NULL, draw, press, do_nothing);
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
    for (int i = 0; i < ARRAYSIZE(expected); i++) CHECK(keys[i], expected[i]);

    window_destroy(&window);
    CloseHandle(all_sent);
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
    ULONGLONG before = time_used(vm);
    Sleep(2000);
    ULONGLONG used = time_used(vm) - before;
    if (used > 200) printf("It used %llu ms of CPU in 2 seconds\n", used);
    CHECK(used <= 200, true);
}

int main(int argc, char **argv)
{
    if (argc != 4) return 2;
    if (!screen_prepare(argv[3])) return 1;

    test_keys();
    char options[1024];
    snprintf(options, sizeof(options), "--screen \"%s\" --bios \"%s\"", argv[3], argv[2]);
    PROCESS_INFORMATION process;
    if (screen_start_vm(argv[1], options, &process)) {
        HWND window = screen_wait_for_window();
        CHECK(window != NULL, true);
        if (window) test_screen(window, process.hProcess);
        screen_end_vm(window, &process);
    }
    if (failures) return 1;
    printf("ok      SeaBIOS in a window: %d checks\n", checks);
    return 0;
}
