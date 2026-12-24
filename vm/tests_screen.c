// To read the screen, this looks for each letter in the font, as the graphics card does, but in
// the other direction.
#include "tests_screen.h"
#include "tests.h"
#include "window.h"
#include "../ui/picture.h"

#include <psapi.h>
#include <stdlib.h>
#include <string.h>
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

#define COLUMNS 80
#define ROWS 25
#define REST_TIME 90000 // milliseconds

int checks, failures;
uint32_t *screen_pixels;

static uint8_t program[0x10000]; // the one of the graphics card, which has the font
static const uint8_t *font;      // 16 bytes for each letter
static HDC canvas; // what we draw there ends up in "screen_pixels"
static bool is_visible; // the windows are on the user's desktop
const char *screen_log;
static char desktop_name[32]; // each test program has its own, so two can run at the same time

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

bool screen_use_size(int width, int height)
{
    const BITMAPINFO format = {.bmiHeader = {
        .biSize = sizeof(BITMAPINFOHEADER), .biPlanes = 1, .biBitCount = 32,
        .biWidth = width, .biHeight = -height // negative: the first row is at the top
    }};
    if (!canvas) canvas = CreateCompatibleDC(NULL);
    HBITMAP bitmap = CreateDIBSection(canvas, &format, DIB_RGB_COLORS, (void **)&screen_pixels, NULL, 0);
    HGDIOBJ old = bitmap ? SelectObject(canvas, bitmap) : NULL;
    if (old) DeleteObject(old);
    return old != NULL;
}

void screen_read(HWND window)
{
    // This asks the window to paint here too. A window of our own program can't: it has another
    // thread, and that one may not use our canvas. Then Windows copies what the window shows.
    DWORD owner = 0;
    GetWindowThreadProcessId(window, &owner);
    PrintWindow(window, canvas, PW_CLIENTONLY | (owner == GetCurrentProcessId() ? PW_RENDERFULLCONTENT : 0));
    GdiFlush();
}

uint64_t screen_time_used(HANDLE process)
{
    FILETIME created, ended;
    ULARGE_INTEGER kernel, user; // both have the same two halves as a FILETIME
    GetProcessTimes(process, &created, &ended, (FILETIME *)&kernel, (FILETIME *)&user);
    return (kernel.QuadPart + user.QuadPart) / 10000;
}

bool screen_measure(HANDLE process, const char *moment)
{
    if (!getenv("VM_MEASURE")) return false;
    FILETIME created, unused, now;
    GetProcessTimes(process, &created, &unused, &unused, &unused);
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER start = {.LowPart = created.dwLowDateTime, .HighPart = created.dwHighDateTime};
    ULARGE_INTEGER end = {.LowPart = now.dwLowDateTime, .HighPart = now.dwHighDateTime};
    PROCESS_MEMORY_COUNTERS memory = {.cb = sizeof(memory)};
    GetProcessMemoryInfo(process, &memory, sizeof(memory));
    // "In RAM" is what was really there. "Reserved" is what Windows promised, with all of the guest's.
    printf("measure %s: %.1f s, CPU %.1f s, in RAM %llu MB, reserved %llu MB\n", moment,
           (end.QuadPart - start.QuadPart) / 1e7, screen_time_used(process) / 1000.0,
           (unsigned long long)memory.PeakWorkingSetSize >> 20, (unsigned long long)memory.PeakPagefileUsage >> 20);
    return true;
}

// When nobody does anything, a guest halts its CPU, and then our VM uses almost none of ours.
void screen_check_rest(HANDLE process)
{
    ULONGLONG start = GetTickCount64();
    uint64_t used;
    do {
        uint64_t before = screen_time_used(process);
        Sleep(3000);
        used = screen_time_used(process) - before;
    } while (used > 600 && GetTickCount64() - start < REST_TIME);
    if (used > 600) printf("It still used %llu ms of CPU in 3 seconds\n", used);
    CHECK(used <= 600, true);
}

static char read_letter(int row, int column)
{
    uint8_t shape[16] = {0};
    // The letters never touch their top left corner, so that's the color behind them.
    uint32_t background = screen_pixels[row * 16 * SCREEN_WIDTH + column * 9];
    for (int line = 0; line < 16; line++) {
        const uint32_t *pixel = screen_pixels + (row * 16 + line) * SCREEN_WIDTH + column * 9;
        for (int i = 0; i < 8; i++) shape[line] |= (pixel[i] != background ? 0x80 : 0) >> i;
    }
    for (int letter = ' '; letter < 127; letter++) {
        if (memcmp(font + letter * 16, shape, 16) == 0) return (char)letter;
    }
    return '?';
}

// Reads the window's text. Each row ends with a line end.
static void read_window(HWND window, char *text)
{
    screen_read(window);
    for (int row = 0; row < ROWS; row++) {
        for (int column = 0; column < COLUMNS; column++) *text++ = read_letter(row, column);
        *text++ = '\n';
    }
    *text = 0;
}

// If the window has another size than the guest's screen, nobody can read its text. Then these
// numbers say why.
static void print_sizes(HWND window)
{
    RECT picture, inside;
    HWND frame = GetAncestor(window, GA_ROOT);
    GetClientRect(window, &picture);
    GetClientRect(frame, &inside);
    printf("Its picture has %ld x %ld pixels, in a window of %ld x %ld%s. The PC's screen has %d x %d.\n",
           picture.right, picture.bottom, inside.right, inside.bottom, IsZoomed(frame) ? " (maximized)" : "",
           GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    // Once, the picture was moved by exactly the window's frame and toolbar. See ROADMAP.md.
    POINT origin = {0};
    GetViewportOrgEx(canvas, &origin);
    printf("Our canvas starts at %ld, %ld. It should be 0, 0.\n", origin.x, origin.y);
}

// The text says "?" for everything that isn't a letter of the font, so keep the picture too. It's next
// to the test program, in "build". The number is the one of the process, so nothing gets replaced.
static void save_failure(void)
{
    wchar_t program_path[MAX_PATH], path[MAX_PATH + 40];
    DWORD length = GetModuleFileNameW(NULL, program_path, MAX_PATH);
    if (length < 4 || length == MAX_PATH) return;
    program_path[length - 4] = 0; // without ".exe"
    swprintf(path, ARRAYSIZE(path), L"%ls-failed-%lu.png", program_path, GetCurrentProcessId());
    if (picture_save(path, screen_pixels, SCREEN_WIDTH, SCREEN_HEIGHT, 0, 0)) printf("The picture is %ls\n", path);
}

bool screen_expect(HWND window, const char *expected)
{
    char text[ROWS * (COLUMNS + 1) + 1];
    ULONGLONG start = GetTickCount64();
    checks++;
    do {
        read_window(window, text);
        if (strstr(text, expected)) return true;
        Sleep(50);
    } while (GetTickCount64() - start < PATIENCE);
    failures++;
    printf("FAILED  the window doesn't show \"%s\". It shows:\n%s", expected, text);
    print_sizes(window);
    save_failure();
    return false;
}

HWND screen_wait_for_window(void)
{
    ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < PATIENCE) {
        HWND window = FindWindowW(FRAME_CLASS, NULL); // only looks in our desktop
        if (window && IsWindowVisible(window)) return FindWindowExW(window, NULL, WINDOW_CLASS, NULL);
        Sleep(20);
    }
    return NULL;
}

bool screen_prepare(const char *font_path)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE); // or sizes are wrong
    is_visible = getenv("VM_TESTS_VISIBLE") != NULL;
    snprintf(desktop_name, sizeof(desktop_name), "vm-tests-%lu", GetCurrentProcessId());
    HDESK desktop = is_visible ? NULL : CreateDesktopA(desktop_name, NULL, NULL, 0, GENERIC_ALL, NULL);
    if ((is_visible || (desktop && SetThreadDesktop(desktop))) && find_font(font_path)
        && screen_use_size(SCREEN_WIDTH, SCREEN_HEIGHT)) return true;
    printf("FAILED  the window test can't start\n");
    return false;
}

bool screen_start_vm(const char *vm_path, const char *options, PROCESS_INFORMATION *process)
{
    char command[2048];
    snprintf(command, sizeof(command), "\"%s\" %s", vm_path, options);
    STARTUPINFOA startup = {.cb = sizeof(startup), .lpDesktop = is_visible ? NULL : desktop_name};
    SECURITY_ATTRIBUTES inherited = {.nLength = sizeof(inherited), .bInheritHandle = TRUE};
    HANDLE log = !screen_log ? NULL : CreateFileA(screen_log, GENERIC_WRITE, FILE_SHARE_READ, &inherited,
                                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (log == INVALID_HANDLE_VALUE) log = NULL;
    if (log) {
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = startup.hStdError = log;
    }
    // It gets a console that nobody sees, so its text doesn't mix with ours.
    BOOL started = CreateProcessA(NULL, command, NULL, NULL, log != NULL, CREATE_NO_WINDOW, NULL, NULL,
                                  &startup, process);
    if (log) CloseHandle(log); // the VM has its own
    CHECK(started, true);
    return started;
}

const char *screen_read_log(void)
{
    static char text[0x20000];
    FILE *file = fopen(screen_log, "rb");
    size_t size = file ? fread(text, 1, sizeof(text) - 1, file) : 0;
    if (file) fclose(file);
    text[size] = 0;
    for (size_t i = 0; i < size; i++) {
        if (!text[i]) text[i] = ' '; // a guest may write zeros, and they would end the text
    }
    return text;
}

bool screen_log_has(const char *expected)
{
    return strstr(screen_read_log(), expected) != NULL;
}

void screen_expect_off(HANDLE process)
{
    CHECK(WaitForSingleObject(process, PATIENCE), WAIT_OBJECT_0);
}

void screen_end_vm(HWND window, PROCESS_INFORMATION *process)
{
    if (window) {
        PostMessageW(GetAncestor(window, GA_ROOT), WM_CLOSE, 0, 0); // as when the user clicks on the X
        CHECK(WaitForSingleObject(process->hProcess, PATIENCE), WAIT_OBJECT_0);
        DWORD code = 99;
        GetExitCodeProcess(process->hProcess, &code);
        CHECK(code, 0);
    }
    TerminateProcess(process->hProcess, 1); // does nothing if it ended
    WaitForSingleObject(process->hProcess, PATIENCE);
    CloseHandle(process->hThread);
    CloseHandle(process->hProcess);
}

void fake_key(HWND window, WPARAM key, uint32_t number, bool is_extended, bool is_down)
{
    LPARAM details = 1 | number << 16 | (is_extended ? 1 << 24 : 0) | (is_down ? 0 : 0xC0000000);
    PostMessageW(window, is_down ? WM_KEYDOWN : WM_KEYUP, key, details);
}

void fake_text(HWND window, const char *text)
{
    // The letters in the order of their scan codes. A space means that the key isn't here.
    static const char normal[] = "  1234567890-=\b\tqwertyuiop[]\r asdfghjkl;'` \\zxcvbnm,./";
    static const char shifted[] = "  !@#$%^&*()_+  QWERTYUIOP{}  ASDFGHJKL:\"~ |ZXCVBNM<>?";
    for (; *text; text++) {
        const char *found = *text == ' ' ? NULL : strchr(normal, *text);
        const char *found_shifted = *text == ' ' || found ? NULL : strchr(shifted, *text);
        uint32_t number = found ? (uint32_t)(found - normal)
                        : found_shifted ? (uint32_t)(found_shifted - shifted) : 0x39; // space
        if (found_shifted) fake_key(window, VK_SHIFT, 0x2A, false, true);
        fake_key(window, 'A', number, false, true); // the window only looks at the scan code
        fake_key(window, 'A', number, false, false);
        if (found_shifted) fake_key(window, VK_SHIFT, 0x2A, false, false);
        Sleep(20); // a BIOS only remembers 15 keys that nobody has read yet
    }
}

void fake_run(HWND window, const char *command)
{
    fake_key(window, VK_LWIN, 0x5B, true, true);
    Sleep(50);
    fake_key(window, 'R', 0x13, false, true);
    Sleep(50);
    fake_key(window, 'R', 0x13, false, false);
    fake_key(window, VK_LWIN, 0x5B, true, false);
    Sleep(3000);
    for (; *command; command++) {
        fake_text(window, (char[]){*command, 0});
        Sleep(50); // the window looks for old commands that start like this one, after each key
    }
    fake_text(window, "\r");
}

void fake_mouse(HWND window, UINT message, int x, int y, WPARAM buttons)
{
    PostMessageW(window, message, buttons, MAKELPARAM(x, y));
}
