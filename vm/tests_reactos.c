// Starts ReactOS from a hard disk where it is installed, and looks at its desktop: the size, the
// taskbar, the background and the names of the icons. Then the VM has to rest, because ReactOS
// has nothing to do. It has to reach a web server through the network. At the end, the power button has to turn the PC off. ReactOS needs the RTC's periodic interrupt, the bus master's ports and the
// disk's settings commands to get this far.
#include "tests.h"
#include "tests_screen.h"
#include "tests_web.h"

#define DESKTOP_WIDTH 800
#define DESKTOP_HEIGHT 600
#define BOOT_TIME 180000 // milliseconds. It takes about 40 seconds

#define TASKBAR 0x005087
// The background is a picture that goes from one blue to another, so each row has its color.
#define BACKGROUND_TOP 0x10478B    // at y = 10
#define BACKGROUND_MIDDLE 0x0E3F79 // at y = 300

static int port; // of our web server

static uint32_t pixel_at(int x, int y)
{
    return screen_pixels[y * DESKTOP_WIDTH + x] & 0xFFFFFF;
}

// Like screen_expect, with more patience: ReactOS starts many things before its desktop.
static bool wait_for_desktop(HWND window)
{
    RECT size = {0};
    ULONGLONG start = GetTickCount64();
    while (size.right != DESKTOP_WIDTH || size.bottom != DESKTOP_HEIGHT) {
        if (GetTickCount64() - start > BOOT_TIME) break;
        Sleep(200);
        GetClientRect(window, &size);
    }
    CHECK(size.right, DESKTOP_WIDTH);
    CHECK(size.bottom, DESKTOP_HEIGHT);
    if (size.right != DESKTOP_WIDTH || !screen_use_size(DESKTOP_WIDTH, DESKTOP_HEIGHT)) return false;
    do {
        screen_read(window);
        if (pixel_at(400, 590) == TASKBAR) return true;
        Sleep(200);
    } while (GetTickCount64() - start < BOOT_TIME);
    CHECK(pixel_at(400, 590), TASKBAR);
    return false;
}

static bool is_white(uint32_t color)
{
    return (color & 0xFF) > 0xE0 && (color >> 8 & 0xFF) > 0xE0 && (color >> 16) > 0xE0;
}

static void check_desktop(HWND window)
{
    Sleep(5000); // the icons and the clock come last
    screen_read(window);
    int taskbar = 0;
    for (int x = 60; x < 640; x++) taskbar += pixel_at(x, 590) == TASKBAR;
    CHECK(taskbar > 560, true); // the whole row, maybe with a button for a window
    CHECK(pixel_at(400, 10), BACKGROUND_TOP);
    CHECK(pixel_at(700, 300), BACKGROUND_MIDDLE);
    // The names under the icons on the left are white letters. Below them is the logo.
    int letters = 0;
    for (int y = 0; y < 320; y++) {
        for (int x = 0; x < 80; x++) letters += is_white(pixel_at(x, y));
    }
    CHECK(letters > 200, true);
    if (letters <= 200) printf("Only %d white pixels where the icons' names are\n", letters);
}

// The button "Turn off" of the window is on the right, and "Shut down" comes to the same place.
// ReactOS closes everything, and then turns the PC off itself.
static void press_power_button(HWND window, HANDLE vm)
{
    HWND frame = GetAncestor(window, GA_ROOT);
    RECT size;
    GetClientRect(frame, &size);
    for (int i = 0; i < 2; i++) {
        fake_mouse(frame, WM_LBUTTONDOWN, size.right - 40, 26, MK_LBUTTON);
        fake_mouse(frame, WM_LBUTTONUP, size.right - 40, 26, 0);
        Sleep(500);
    }
    CHECK(WaitForSingleObject(vm, BOOT_TIME), WAIT_OBJECT_0);
    CHECK(screen_log_has("[the guest turned itself off]"), true); // and not "you closed the VM"
}

// "dwnl" is a small program of ReactOS that downloads a file.
static void use_network(HWND window)
{
    char command[64];
    snprintf(command, sizeof(command), "dwnl http://10.0.2.2:%d/hello", port);
    fake_run(window, command);
    CHECK(web_expect_request("GET /hello", 60000), true);
    Sleep(2000); // its window closes
}

static void use_reactos(HWND window, HANDLE vm)
{
    if (!screen_expect(window, "Booting from Hard Disk...") || !wait_for_desktop(window)) return;
    check_desktop(window);

    screen_check_rest(vm);
    use_network(window);
    press_power_button(window, vm);
}

int main(int argc, char **argv)
{
    // vm.exe, the BIOS, the graphics card's program and the disk
    if (argc != 5) return 2;
    if (!screen_prepare(argv[3])) return 1;
    char options[1024];
    port = web_start();
    CHECK(port != 0, true);
    snprintf(options, sizeof(options), "--network nat --share-port %d --disk \"%s\" --screen \"%s\" --bios \"%s\"",
             port, argv[4], argv[3], argv[2]);
    char log[1024];
    snprintf(log, sizeof(log), "%s.log", argv[4]);
    screen_log = log;
    PROCESS_INFORMATION process;
    if (screen_start_vm(argv[1], options, &process)) {
        HWND window = screen_wait_for_window();
        CHECK(window != NULL, true);
        if (window) use_reactos(window, process.hProcess);
        screen_end_vm(window, &process);
    }
    remove(log);
    if (failures) return 1;
    printf("ok      ReactOS shows its desktop, uses the network, and the power button shuts it down: %d checks\n", checks);
    return 0;
}
