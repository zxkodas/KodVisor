// Starts Debian with its desktop, Xfce, from the disk where the user installed it with a UEFI. It
// logs in, reaches a web server through the network, and turns the PC off with the power button.
// This is the goal of stage 6. docs/lessons/20-debian.md shows how to install it.
#include "tests.h"
#include "tests_screen.h"
#include "tests_web.h"

#define WIDTH 1024
#define HEIGHT 768
#define BOOT_TIME 240000 // milliseconds. It takes about 25 seconds, and more if the PC is busy
#define DESKTOP_TIME 120000

// The names from the lesson. They are only for this test machine.
#define USER "test"
#define PASSWORD "kodvisor"

// The bar at the top has another color on each screen, also when a question makes it darker. The
// second place is something white in the middle.
typedef struct {
    const char *name;
    uint32_t bar; // at 400, 12
    int x, y;     // the white place
} Screen;

static const Screen login = {"the login screen", 0x333435, 512, 460};
static const Screen desktop = {"the desktop", 0xF6F5F4, 740, 380}; // the mouse of Xfce
static const Screen question = {"the question of the power button", 0x7B7B7A, 512, 460};

static bool is_near(uint32_t color, uint32_t expected)
{
    for (int shift = 0; shift < 24; shift += 8) {
        int apart = (int)(color >> shift & 0xFF) - (int)(expected >> shift & 0xFF);
        if (apart < -14 || apart > 14) return false;
    }
    return true;
}

static bool wait_for(HWND window, const Screen *screen, int milliseconds)
{
    RECT size = {0};
    uint32_t bar = 0, white = 0;
    checks++;
    for (ULONGLONG start = GetTickCount64(); GetTickCount64() - start < (ULONGLONG)milliseconds; Sleep(250)) {
        GetClientRect(window, &size);
        if (size.right != WIDTH || size.bottom != HEIGHT) continue; // the UEFI and GRUB have others
        screen_read(window);
        bar = screen_pixels[12 * WIDTH + 400];
        white = screen_pixels[screen->y * WIDTH + screen->x];
        if (is_near(bar, screen->bar) && is_near(white, 0xF8F8F8)) return true;
    }
    failures++;
    printf("FAILED  Debian didn't show %s. The screen has %ld x %ld pixels, and the colors are %06X and %06X\n",
           screen->name, size.right, size.bottom, bar & 0xFFFFFF, white & 0xFFFFFF);
    return false;
}

static void use_debian(HWND window, HANDLE vm, int port)
{
    if (!wait_for(window, &login, BOOT_TIME)) return;
    screen_measure(vm, "Debian's login");
    Sleep(2000); // it shows its fields a moment before they take keys
    fake_text(window, USER "\t");
    Sleep(500);
    fake_text(window, PASSWORD "\r");
    if (!wait_for(window, &desktop, DESKTOP_TIME)) return;

    char command[80];
    Sleep(5000); // the desktop still starts small programs
    snprintf(command, sizeof(command), "wget -qO /dev/null 10.0.2.2:%d/hello", port);
    fake_run(window, command);
    CHECK(web_expect_request("GET /hello", 60000), true);
    screen_check_rest(vm);

    // "Turn off" is on the right in our window, and "Shut down" comes to the same place. Then
    // Xfce asks, too, and the third button of that question is its own "Shut Down".
    HWND frame = GetAncestor(window, GA_ROOT);
    RECT size;
    GetClientRect(frame, &size);
    for (int i = 0; i < 2; i++) {
        fake_mouse(frame, WM_LBUTTONDOWN, size.right - 40, 26, MK_LBUTTON);
        fake_mouse(frame, WM_LBUTTONUP, size.right - 40, 26, 0);
        Sleep(500);
    }
    if (!wait_for(window, &question, 30000)) return;
    Sleep(1000);
    for (int i = 0; i < 2; i++) {
        fake_key(window, VK_RIGHT, 0x4D, true, true);
        fake_key(window, VK_RIGHT, 0x4D, true, false);
        Sleep(300);
    }
    fake_text(window, "\r");
    CHECK(WaitForSingleObject(vm, 120000), WAIT_OBJECT_0);
    CHECK(screen_log_has("[the guest turned itself off]"), true); // and not "you closed the VM"
}

int main(int argc, char **argv)
{
    // vm.exe, the UEFI, the graphics card's program, the disk, the UEFI's settings and a file for
    // the VM's output
    if (argc != 7) return 2;
    if (!screen_prepare(argv[3]) || !screen_use_size(WIDTH, HEIGHT)) return 1;
    int port = web_start();
    CHECK(port != 0, true);
    char options[1500];
    snprintf(options, sizeof(options), "--memory 1024 --network nat --share-port %d --clock utc --cd none "
             "--disk \"%s\" --uefi-settings \"%s\" --screen \"%s\" --bios \"%s\"",
             port, argv[4], argv[5], argv[3], argv[2]);
    screen_log = argv[6];
    PROCESS_INFORMATION process;
    if (screen_start_vm(argv[1], options, &process)) {
        HWND window = screen_wait_for_window();
        CHECK(window != NULL, true);
        if (window) use_debian(window, process.hProcess, port);
        screen_end_vm(window, &process);
    }
    if (failures) return 1; // and the file stays, to see what happened
    remove(screen_log);
    printf("ok      Debian shows its desktop, uses the network, and turns off after the power button: %d checks\n", checks);
    return 0;
}
