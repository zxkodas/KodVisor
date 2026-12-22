// Starts a PC with our own start screen, setup.rom, and compares the logo with its drawing. Then
// FreeDOS has to start as always, which shows that the BIOS got the PC back as it was.
#include "../setup/logo.h"
#include "../ui/theme.h"
#include "tests.h"
#include "tests_screen.h"
#include "window.h"

#include <string.h>

#define LOGO_SIZE (32 * LOGO_SCALE)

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
        if (GetTickCount64() - start > PATIENCE) {
            printf("The logo %s\n", is_there ? "doesn't come" : "stays");
            CHECK(true, false);
            return 0;
        }
        Sleep(20);
    }
    return GetTickCount64();
}

static void press_escape(HWND window)
{
    fake_key(window, VK_ESCAPE, 0x01, false, true);
    fake_key(window, VK_ESCAPE, 0x01, false, false);
}

// Looks at the start screen, with or without a key, and then at what the disk starts. Returns how
// long the logo was there, in milliseconds.
static ULONGLONG watch_start(HWND window, bool use_key)
{
    ULONGLONG came = wait_for_logo(window, true);
    if (!came) return 0;
    if (use_key) press_escape(window);
    ULONGLONG went = wait_for_logo(window, false);
    if (went) screen_expect(window, "Booting from Hard Disk...");
    return went ? went - came : 0;
}

static void test_start(HWND window)
{
    ULONGLONG time = watch_start(window, false);
    if (time < 1500 || time > 3500) printf("The logo stayed for %llu ms\n", time);
    CHECK(time >= 1500 && time <= 3500, true);
    // The installer reads the disk and the keyboard, and its menu needs the graphics card's font.
    if (failures || !screen_expect(window, "What is your preferred language?")) return;

    // The restart button. The BIOS has to find our program again.
    int x = 30 * (int)GetDpiForSystem() / 96;
    HWND frame = GetAncestor(window, GA_ROOT);
    fake_mouse(frame, WM_LBUTTONDOWN, x, x, MK_LBUTTON);
    fake_mouse(frame, WM_LBUTTONUP, x, x, 0);
    time = watch_start(window, true);
    if (time >= 1500) printf("After Esc, the logo stayed for %llu ms\n", time);
    CHECK(time < 1500, true);
    if (!failures) screen_expect(window, "What is your preferred language?");
}

int main(int argc, char **argv)
{
    // vm.exe, the BIOS, the graphics card's program, setup.rom, and the disk with FreeDOS
    if (argc != 6) return 2;
    if (!screen_prepare(argv[3])) return 1;
    char options[1024];
    snprintf(options, sizeof(options), "--setup \"%s\" --disk \"%s\" --screen \"%s\" --bios \"%s\"",
             argv[4], argv[5], argv[3], argv[2]);
    PROCESS_INFORMATION process;
    if (screen_start_vm(argv[1], options, &process)) {
        HWND window = screen_wait_for_window();
        CHECK(window != NULL, true);
        if (window) test_start(window);
        screen_end_vm(window, &process);
    }
    if (failures) return 1;
    printf("ok      our start screen, and FreeDOS after it: %d checks\n", checks);
    return 0;
}
