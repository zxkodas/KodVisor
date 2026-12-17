// Starts a real BIOS with a screen, and reads its text from the pixels of the window. It looks
// for each letter in the font, as the graphics card does, but in the other direction.
//
// Windows can have several desktops, and only one is visible. This test makes another one, so
// no window appears while you work.
#include "tests.h"
#include "window.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

#define PATIENCE 10000 // milliseconds
#define DESKTOP "vm-tests"
#define WIDTH 720
#define HEIGHT 400
#define COLUMNS 80
#define ROWS 25
#define GRAY 0xAAAAAA

int checks, failures;

static uint8_t program[0x10000]; // the one of the graphics card, which has the font
static const uint8_t *font;      // 16 bytes for each letter
static uint32_t *pixels;
static HDC canvas; // what we draw there ends up in "pixels"

// Finds the font by the shape of the letter A.
static bool find_font(const char *path)
{
    static const uint8_t letter_a[16] = {0, 0, 0x10, 0x38, 0x6C, 0xC6, 0xC6, 0xFE,
                                         0xC6, 0xC6, 0xC6, 0xC6};
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    size_t size = fread(program, 1, sizeof(program), file);
    fclose(file);
    for (size_t i = 'A' * 16; i + 16 * 256 <= size + 'A' * 16; i++) {
        if (memcmp(program + i, letter_a, 16) == 0) {
            font = program + i - 'A' * 16;
            return true;
        }
    }
    return false;
}

static bool make_canvas(void)
{
    const BITMAPINFO format = {.bmiHeader = {
        .biSize = sizeof(BITMAPINFOHEADER), .biPlanes = 1, .biBitCount = 32,
        .biWidth = WIDTH, .biHeight = -HEIGHT // negative: the first row is at the top
    }};
    canvas = CreateCompatibleDC(NULL);
    HBITMAP bitmap = CreateDIBSection(canvas, &format, DIB_RGB_COLORS, (void **)&pixels, NULL, 0);
    return bitmap && SelectObject(canvas, bitmap);
}

static char read_letter(int row, int column)
{
    uint8_t shape[16] = {0};
    for (int line = 0; line < 16; line++) {
        const uint32_t *pixel = pixels + (row * 16 + line) * WIDTH + column * 9;
        for (int i = 0; i < 8; i++) shape[line] |= (pixel[i] & 0xFFFFFF ? 0x80 : 0) >> i;
    }
    for (int letter = ' '; letter < 127; letter++) {
        if (memcmp(font + letter * 16, shape, 16) == 0) return (char)letter;
    }
    return '?';
}

// Reads the window's text. Each row ends with a line end.
static void read_window(HWND window, char *text)
{
    PrintWindow(window, canvas, PW_CLIENTONLY); // asks the window to paint here too
    GdiFlush();
    for (int row = 0; row < ROWS; row++) {
        for (int column = 0; column < COLUMNS; column++) *text++ = read_letter(row, column);
        *text++ = '\n';
    }
    *text = 0;
}

static void expect(HWND window, const char *expected)
{
    char text[ROWS * (COLUMNS + 1) + 1];
    ULONGLONG start = GetTickCount64();
    checks++;
    do {
        read_window(window, text);
        if (strstr(text, expected)) return;
        Sleep(50);
    } while (GetTickCount64() - start < PATIENCE);
    failures++;
    printf("FAILED  the window doesn't show \"%s\". It shows:\n%s", expected, text);
}

static HWND wait_for_window(void)
{
    ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < PATIENCE) {
        HWND window = FindWindowW(WINDOW_CLASS, NULL); // only looks in our desktop
        if (window && IsWindowVisible(window)) return window;
        Sleep(20);
    }
    return NULL;
}

// The CPU time that a process used, in milliseconds.
static ULONGLONG time_used(HANDLE process)
{
    FILETIME created, ended;
    ULARGE_INTEGER kernel, user; // both have the same two halves as a FILETIME
    GetProcessTimes(process, &created, &ended, (FILETIME *)&kernel, (FILETIME *)&user);
    return (kernel.QuadPart + user.QuadPart) / 10000;
}

static void test_screen(HANDLE vm)
{
    HWND window = wait_for_window();
    CHECK(window != NULL, true);
    if (!window) return;
    RECT size;
    GetClientRect(window, &size);
    CHECK(size.right, WIDTH);
    CHECK(size.bottom, HEIGHT);

    expect(window, "SeaBIOS (version rel-1.17.0");
    expect(window, "No bootable device.");
    int wrong = 0;
    for (int i = 0; i < WIDTH * HEIGHT; i++) {
        uint32_t color = pixels[i] & 0xFFFFFF;
        wrong += color != 0 && color != GRAY;
    }
    CHECK(wrong, 0);

    // The BIOS waits forever now, so the VM should use almost no CPU, even with its window.
    ULONGLONG before = time_used(vm);
    Sleep(2000);
    ULONGLONG used = time_used(vm) - before;
    if (used > 200) printf("It used %llu ms of CPU in 2 seconds\n", used);
    CHECK(used <= 200, true);

    PostMessageW(window, WM_CLOSE, 0, 0); // as when the user clicks on the X
    CHECK(WaitForSingleObject(vm, PATIENCE), WAIT_OBJECT_0);
    DWORD code = 99;
    GetExitCodeProcess(vm, &code);
    CHECK(code, 0);
}

int main(int argc, char **argv)
{
    if (argc != 4) return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE); // or sizes are wrong
    HDESK desktop = CreateDesktopA(DESKTOP, NULL, NULL, 0, GENERIC_ALL, NULL);
    if (!desktop || !SetThreadDesktop(desktop) || !find_font(argv[3]) || !make_canvas()) {
        printf("FAILED  the window test can't start\n");
        return 1;
    }

    char command[1024];
    snprintf(command, sizeof(command), "\"%s\" --screen \"%s\" --bios \"%s\"",
             argv[1], argv[3], argv[2]);
    STARTUPINFOA startup = {.cb = sizeof(startup), .lpDesktop = DESKTOP};
    PROCESS_INFORMATION process = {0};
    // It gets a console that nobody sees, so its text doesn't mix with ours.
    BOOL started = CreateProcessA(NULL, command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL,
                                  &startup, &process);
    CHECK(started, true);
    if (started) {
        test_screen(process.hProcess);
        TerminateProcess(process.hProcess, 1); // does nothing if it ended
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    if (failures) return 1;
    printf("ok      SeaBIOS in a window: %d checks\n", checks);
    return 0;
}
