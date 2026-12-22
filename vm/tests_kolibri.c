// Starts KolibriOS from a floppy disk and looks at its desktop: the size, and the colors at some
// places. It opens the menu with a click of the mouse. Then it restarts the PC from inside, with
// the keyboard. That has to bring back the text mode, and then the desktop. At the end, it
// turns the PC off.
#include "tests.h"
#include "tests_screen.h"

#define DESKTOP_WIDTH 1024
#define DESKTOP_HEIGHT 768

#define BACKGROUND 0x182028
#define BAR 0x687796         // at the bottom, like the taskbar of Windows
#define MENU_BUTTON 0x006400
#define CHOSEN_ENTRY 0xF7F1E9 // in the menu, the one that Enter opens
#define RESTART_BUTTON 0x4FCF74

static uint32_t pixel_at(int x, int y)
{
    return screen_pixels[y * DESKTOP_WIDTH + x] & 0xFFFFFF;
}

static bool wait_for_size(HWND window, int width, int height)
{
    RECT size = {0};
    ULONGLONG start = GetTickCount64();
    while (size.right != width || size.bottom != height) {
        if (GetTickCount64() - start > PATIENCE) break;
        Sleep(50);
        GetClientRect(window, &size);
    }
    CHECK(size.right, width);
    CHECK(size.bottom, height);
    if (size.right != width || size.bottom != height) return false;
    CHECK(screen_use_size(width, height), true);
    return true;
}

static bool wait_for_color(HWND window, int x, int y, uint32_t color)
{
    ULONGLONG start = GetTickCount64();
    do {
        screen_read(window);
        if (pixel_at(x, y) == color) break;
        Sleep(50);
    } while (GetTickCount64() - start < PATIENCE);
    CHECK(pixel_at(x, y), color);
    return pixel_at(x, y) == color;
}

// How many pixels of the desktop have this color, in percent.
static int part_with(uint32_t color)
{
    int count = 0;
    for (int i = 0; i < DESKTOP_WIDTH * DESKTOP_HEIGHT; i++) {
        count += (screen_pixels[i] & 0xFFFFFF) == color;
    }
    return count * 100 / (DESKTOP_WIDTH * DESKTOP_HEIGHT);
}

static bool check_desktop(HWND window)
{
    if (!wait_for_size(window, DESKTOP_WIDTH, DESKTOP_HEIGHT)
        || !wait_for_color(window, 16, 748, MENU_BUTTON)) return false;
    CHECK(pixel_at(500, 755), BAR);
    // There's a drawing in the middle, but most of it is empty.
    if (!wait_for_color(window, 300, 300, BACKGROUND)) return false;
    Sleep(1000); // the icons come one by one
    screen_read(window);
    int background = part_with(BACKGROUND), bar = part_with(BAR);
    CHECK(background > 70 && background < 95, true);
    CHECK(bar >= 1 && bar <= 4, true);
    // Each corner has icons, so it can't be empty.
    static const POINT corners[] = {{0, 0}, {824, 0}, {0, 610}, {824, 540}};
    for (int i = 0; i < ARRAYSIZE(corners); i++) {
        int drawn = 0;
        for (int y = 0; y < 120; y++) {
            for (int x = 0; x < 200; x++) {
                drawn += pixel_at(corners[i].x + x, corners[i].y + y) != BACKGROUND;
            }
        }
        CHECK(drawn > 2000, true);
    }
    return true;
}

// Opens the menu and its entry "Shut down". There, Enter restarts the PC and End turns it off.
static bool open_shutdown(HWND window)
{
    fake_key(window, VK_LWIN, 0x5B, true, true);
    fake_key(window, VK_LWIN, 0x5B, true, false);
    if (!wait_for_color(window, 180, 726, CHOSEN_ENTRY)) return false;
    fake_text(window, "\r");
    if (!wait_for_color(window, 460, 430, RESTART_BUTTON)) return false;
    return true;
}

// Moves the mouse far to the bottom left, where the guest's cursor stops in the corner. From
// there, it goes a bit to the right and up, onto the menu's button, and clicks. The menu opens,
// and the second click closes it again.
static bool click_menu(HWND window)
{
    fake_mouse(window, WM_LBUTTONDOWN, 0, 0, MK_LBUTTON); // the guest gets the mouse
    fake_mouse(window, WM_LBUTTONUP, 0, 0, 0);
    // The places are only for counting steps, so they can be outside the window.
    for (int i = 1; i <= 40; i++) fake_mouse(window, WM_MOUSEMOVE, -30 * i, 30 * i, 0);
    Sleep(500); // so the last move comes in a packet of its own
    int x = -1200 + 10, y = 1200 - 10;
    fake_mouse(window, WM_MOUSEMOVE, x, y, 0);
    Sleep(200);
    screen_read(window);
    uint32_t desktop = pixel_at(180, 726); // what is there while the menu is closed
    for (int i = 0; i < 2; i++) {
        uint32_t entry = i == 0 ? CHOSEN_ENTRY : desktop; // the menu is open, and then closed
        fake_mouse(window, WM_LBUTTONDOWN, x, y, MK_LBUTTON);
        Sleep(100);
        fake_mouse(window, WM_LBUTTONUP, x, y, 0);
        if (!wait_for_color(window, 180, 726, entry)) return false;
    }
    return true;
}

static void use_kolibri(HWND window, HANDLE vm)
{
    if (!check_desktop(window)) return;

    // Nobody does anything, so the VM should rest. But it has to look at all the pixels, 30 times
    // per second, to see if the guest changed one.
    uint64_t before = screen_time_used(vm);
    Sleep(2000);
    uint64_t used = screen_time_used(vm) - before;
    if (used > 400) printf("It used %llu ms of CPU in 2 seconds\n", used);
    CHECK(used <= 400, true);

    if (!click_menu(window) || !open_shutdown(window)) return;
    fake_text(window, "\r");
    if (!wait_for_size(window, SCREEN_WIDTH, SCREEN_HEIGHT)) return;
    screen_expect(window, "Press ESC for boot menu.");
    if (!check_desktop(window) || !open_shutdown(window)) return;
    fake_key(window, VK_END, 0x4F, true, true);
    fake_key(window, VK_END, 0x4F, true, false);
    screen_expect_off(vm);
}

int main(int argc, char **argv)
{
    // vm.exe, the BIOS, the graphics card's program and the floppy disk
    if (argc != 5) return 2;
    if (!screen_prepare(argv[3])) return 1;
    char options[1024];
    snprintf(options, sizeof(options), "--floppy \"%s\" --screen \"%s\" --bios \"%s\"",
             argv[4], argv[3], argv[2]);
    PROCESS_INFORMATION process;
    if (screen_start_vm(argv[1], options, &process)) {
        HWND window = screen_wait_for_window();
        CHECK(window != NULL, true);
        if (window) use_kolibri(window, process.hProcess);
        screen_end_vm(window, &process);
    }
    if (failures) return 1;
    printf("ok      KolibriOS shows its desktop, takes a click, restarts and turns off: %d checks\n", checks);
    return 0;
}
