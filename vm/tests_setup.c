// Starts a PC with our own start screen, setup.rom, and compares the logo with its drawing. Then
// FreeDOS has to start as always, which shows that the BIOS got the PC back as it was. After that,
// it uses the setup to start a CD instead, once and then always.
#include "../setup/logo.h"
#include "../ui/theme.h"
#include "tests.h"
#include "tests_screen.h"
#include "window.h"

#include <string.h>

#define LOGO_SIZE (32 * LOGO_SCALE)

// Scan codes.
enum { ESCAPE = 0x01, ENTER = 0x1C, F2 = 0x3C, UP = 0x48, RIGHT = 0x4D, DOWN = 0x50 };

// The window shows what is on the start screen, except the texts.
static bool shows_logo(HWND window)
{
    static int expected[SCREEN_HEIGHT][SCREEN_WIDTH];
    if (!expected[0][0]) {
        for (int i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT; i++) expected[0][i] = THEME_GROUND;
        for (int i = 0; i < ARRAYSIZE(logo); i++) {
            const LogoPiece *piece = &logo[i];
            for (int y = 0; y < piece->height * LOGO_SCALE; y++) {
                for (int x = 0; x < piece->width * LOGO_SCALE; x++) {
                    expected[LOGO_TOP + piece->top * LOGO_SCALE + y]
                            [LOGO_LEFT + piece->left * LOGO_SCALE + x] = piece->color;
                }
            }
        }
    }
    screen_read(window);
    for (int i = 0; i < SCREEN_WIDTH * (LOGO_TOP + LOGO_SIZE); i++) {
        if ((int)(screen_pixels[i] & 0xFFFFFF) != expected[0][i]) return false;
    }
    return true;
}

// Waits until the logo is there, or gone. Returns the time when that happened, or 0.
static ULONGLONG wait_for_logo(HWND window, bool is_there)
{
    ULONGLONG start = GetTickCount64();
    while (shows_logo(window) != is_there) {
        // The CD can end the VM so quickly that we never see the window without the logo.
        if (!is_there && !IsWindow(window)) break;
        if (GetTickCount64() - start > PATIENCE) {
            printf("The logo %s\n", is_there ? "doesn't come" : "stays");
            CHECK(true, false);
            return 0;
        }
        Sleep(20);
    }
    return GetTickCount64();
}

static void press(HWND window, uint32_t number)
{
    bool is_arrow = number >= UP && number <= DOWN;
    fake_key(window, 'A', number, is_arrow, true); // the window only looks at the scan code
    fake_key(window, 'A', number, is_arrow, false);
}

// The restart button of the window. The BIOS has to find our program again.
static void press_restart(HWND window)
{
    int x = 30 * (int)GetDpiForSystem() / 96;
    HWND frame = GetAncestor(window, GA_ROOT);
    fake_mouse(frame, WM_LBUTTONDOWN, x, x, MK_LBUTTON);
    fake_mouse(frame, WM_LBUTTONUP, x, x, 0);
}

// Waits for the logo and presses a key, or none if it's 0. Returns how long the logo was there, in
// milliseconds.
static ULONGLONG watch_logo(HWND window, uint32_t key)
{
    ULONGLONG came = wait_for_logo(window, true);
    if (!came) return 0;
    if (key) press(window, key);
    ULONGLONG went = wait_for_logo(window, false);
    return went ? went - came : 0;
}

static void check_time(ULONGLONG time, ULONGLONG min, ULONGLONG max)
{
    if (time < min || time > max) printf("The logo stayed for %llu ms\n", time);
    CHECK(time >= min && time <= max, true);
}

// The logo comes and goes, and FreeDOS starts. Its installer reads the disk and the keyboard, and
// its menu needs the graphics card's font.
static void test_start(HWND window, HANDLE process)
{
    (void)process;
    check_time(watch_logo(window, 0), 1500, 3500);
    if (!screen_expect(window, "Booting from Hard Disk...")
        || !screen_expect(window, "What is your preferred language?")) return;

    press_restart(window);
    check_time(watch_logo(window, ENTER), 0, 1500);
    screen_expect(window, "Booting from Hard Disk...");

    press_restart(window); // F2, change something, and forget it
    watch_logo(window, F2);
    if (!screen_expect(window, "Memory              256 MB")) return;
    screen_expect(window, "First drive         Hard disk, ");
    screen_expect(window, "Second drive        CD drive");
    press(window, RIGHT);
    screen_expect(window, "Start first         Hard disk");
    press(window, ENTER);
    screen_expect(window, "Start first         CD drive");
    press(window, ESCAPE);
    screen_expect(window, "Leave without saving");
    press(window, DOWN);
    press(window, ENTER);
    screen_expect(window, "Booting from Hard Disk...");

    press_restart(window); // Esc several times at once counts as one, and later it closes the menu
    if (!wait_for_logo(window, true)) return;
    for (int i = 0; i < 4; i++) press(window, ESCAPE);
    if (!screen_expect(window, "Start as always")) return;
    press(window, ESCAPE);
    screen_expect(window, "Booting from Hard Disk...");
}

// The program on the CD stops the CPU, which ends the VM. FreeDOS never does that.
static void test_once(HWND window, HANDLE process)
{
    watch_logo(window, ESCAPE);
    if (!screen_expect(window, "Start as always")) return;
    press(window, DOWN);
    press(window, ENTER);
    screen_expect_off(process);
}

static void test_save(HWND window, HANDLE process)
{
    watch_logo(window, 0);
    if (!screen_expect(window, "Booting from Hard Disk...")) return; // the CD was for one time
    press_restart(window);
    watch_logo(window, F2);
    screen_expect(window, "Memory");
    press(window, RIGHT);
    screen_expect(window, "Start first         Hard disk");
    press(window, ENTER);
    screen_expect(window, "Start first         CD drive");
    press(window, DOWN);
    press(window, ENTER);
    screen_expect(window, "Start screen waits  5 seconds");
    press(window, RIGHT);
    screen_expect(window, "Save and restart");
    press(window, ENTER);
    check_time(watch_logo(window, 0), 4500, 6500);
    screen_expect_off(process);
}

static void test_saved(HWND window, HANDLE process)
{
    check_time(watch_logo(window, 0), 4500, 6500);
    screen_expect_off(process);
}

int main(int argc, char **argv)
{
    // vm.exe, the BIOS, the graphics card's program, setup.rom, the disk with FreeDOS, a CD that
    // starts, and a file for the battery, which we make
    if (argc != 8) return 2;
    if (!screen_prepare(argv[3])) return 1;
    char options[2048];
    snprintf(options, sizeof(options),
             "--setup \"%s\" --disk \"%s\" --cd \"%s\" --pc-memory \"%s\" --screen \"%s\" --bios \"%s\"",
             argv[4], argv[5], argv[6], argv[7], argv[3], argv[2]);
    DeleteFileA(argv[7]);
    // Each one is a new VM, so what it knows from the one before comes from the battery.
    void (*const tests[])(HWND window, HANDLE process) = {test_start, test_once, test_save, test_saved};
    for (int i = 0; i < ARRAYSIZE(tests) && !failures; i++) {
        PROCESS_INFORMATION process;
        if (!screen_start_vm(argv[1], options, &process)) break;
        HWND window = screen_wait_for_window();
        CHECK(window != NULL, true);
        if (window) tests[i](window, process.hProcess);
        screen_end_vm(window, &process);
    }
    DeleteFileA(argv[7]);
    if (failures) return 1;
    printf("ok      our start screen and setup, and what they start: %d checks\n", checks);
    return 0;
}
