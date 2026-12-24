// Starts Windows XP from a hard disk where it is installed, and looks at its desktop: the start
// button, the taskbar, and the picture with the sky and the green hill. Then the VM has to rest.
// At the end, it has to get 5 MB through the network and send them back.
// The user can choose another size for XP's screen, so this works with any size.
#include "tests.h"
#include "tests_screen.h"
#include "tests_web.h"

#define BOOT_TIME 180000 // milliseconds. It takes about 60 seconds

// Both are in the middle of the taskbar, which is 30 pixels high.
#define START_BUTTON 0x3B9E3B // at x = 30
#define TASKBAR 0x245DDB
#define FROM_BOTTOM 15

static int width, height;

static uint32_t pixel_at(int x, int y)
{
    return screen_pixels[y * width + x] & 0xFFFFFF;
}

// Reads the picture in the size that the window has now. XP changes it while it starts.
static bool read_any_size(HWND window)
{
    RECT size;
    if (!GetClientRect(window, &size) || size.right < 640 || size.bottom < 400) return false;
    if (size.right != width || size.bottom != height) {
        if (!screen_use_size(size.right, size.bottom)) return false;
        width = size.right;
        height = size.bottom;
    }
    screen_read(window);
    return true;
}

static bool wait_for_desktop(HWND window)
{
    ULONGLONG start = GetTickCount64();
    checks++;
    do {
        if (read_any_size(window) && pixel_at(30, height - FROM_BOTTOM) == START_BUTTON
            && pixel_at(width / 2, height - FROM_BOTTOM) == TASKBAR) return true;
        Sleep(200);
    } while (GetTickCount64() - start < BOOT_TIME);
    failures++;
    printf("FAILED  Windows XP doesn't show its desktop. The window is %d x %d\n", width, height);
    return false;
}

// How many of 100 pixels in this part of the screen have more of one color than of another.
// "more" and "less" say where the color is in the number: 16 is red, 8 is green and 0 is blue.
static int percent_with(int right, int top, int bottom, int more, int less)
{
    int found = 0;
    for (int y = top; y < bottom; y++) {
        for (int x = 0; x < right; x++) {
            uint32_t color = pixel_at(x, y);
            found += (color >> more & 0xFF) > (color >> less & 0xFF);
        }
    }
    return found * 100 / (right * (bottom - top));
}

// Only the left half: near the clock, on the right, XP shows balloons.
static void check_desktop(HWND window)
{
    Sleep(3000); // the picture may come a bit after the taskbar
    if (!read_any_size(window)) return;
    int taskbar = 0;
    for (int x = 110; x < width / 2; x++) taskbar += pixel_at(x, height - FROM_BOTTOM) == TASKBAR;
    CHECK(taskbar * 100 / (width / 2 - 110) > 90, true);
    int sky = percent_with(width / 2, 0, height / 4, 0, 16);
    int hill = percent_with(width / 2, height * 6 / 10, height * 8 / 10, 8, 0);
    CHECK(sky > 80, true);
    CHECK(hill > 80, true);
    if (sky <= 80 || hill <= 80) printf("The sky is %d%% blue, and the hill %d%% green\n", sky, hill);
}

// XP has to find the card, install its own driver for it, and get an address, all alone.
static void use_network(HWND window, int port)
{
    char command[64];
    snprintf(command, sizeof(command), "mshta http://10.0.2.2:%d/", port);
    fake_run(window, command);
    CHECK(web_expect_echo(60000), true);
}

int main(int argc, char **argv)
{
    // vm.exe, the BIOS, the graphics card's program and the disk
    if (argc != 5) return 2;
    if (!screen_prepare(argv[3])) return 1;
    char options[1024];
    int port = web_start();
    CHECK(port != 0, true);
    snprintf(options, sizeof(options), "--network nat --share-port %d --disk \"%s\" --screen \"%s\" --bios \"%s\"",
             port, argv[4], argv[3], argv[2]);
    PROCESS_INFORMATION process;
    if (screen_start_vm(argv[1], options, &process)) {
        HWND window = screen_wait_for_window();
        CHECK(window != NULL, true);
        if (window && wait_for_desktop(window) && !screen_measure(process.hProcess, "Windows XP's desktop")) {
            check_desktop(window);
            screen_check_rest(process.hProcess);
            use_network(window, port);
        }
        screen_end_vm(window, &process);
    }
    if (failures) return 1;
    printf("ok      Windows XP shows its desktop, and 5 MB go through the network and back: %d checks\n", checks);
    return 0;
}
