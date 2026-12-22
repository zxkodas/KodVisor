// Tests what a pipe can't: special keys, Ctrl+C and Ctrl+Alt+C in a real console. It
// presses keys in its own console and reads the screen. test.ps1 starts it with a console
// that has no window, so nothing appears and your keyboard doesn't disturb it.
// It needs: vm.exe, a guest that is stuck, the Linux kernel and its initramfs.
#include "tests.h"

#include <stdbool.h>
#include <string.h>
#include <windows.h>
#pragma comment(lib, "user32.lib") // for MapVirtualKeyA

#define PATIENCE 10000 // milliseconds until we give up
#define CTRL_ALT (LEFT_CTRL_PRESSED | LEFT_ALT_PRESSED)

int checks, failures;

static HANDLE keyboard, screen;

static void press(WORD key, char character, DWORD held)
{
    INPUT_RECORD record = {.EventType = KEY_EVENT};
    record.Event.KeyEvent.bKeyDown = TRUE;
    record.Event.KeyEvent.wRepeatCount = 1;
    record.Event.KeyEvent.wVirtualKeyCode = key;
    // The number of the physical key. Without it, Windows takes different keys for one that
    // is being held, and joins them.
    record.Event.KeyEvent.wVirtualScanCode = (WORD)MapVirtualKeyA(key, MAPVK_VK_TO_VSC);
    record.Event.KeyEvent.uChar.AsciiChar = character;
    record.Event.KeyEvent.dwControlKeyState = held;
    DWORD count;
    WriteConsoleInputA(keyboard, &record, 1, &count);
}

static void type(const char *text)
{
    while (*text) press(0, *text++, 0);
}

static COORD cursor(void)
{
    CONSOLE_SCREEN_BUFFER_INFO info = {0};
    GetConsoleScreenBufferInfo(screen, &info);
    return info.dwCursorPosition;
}

// Reads a line of the screen, without the spaces at its end. "up" counts from the cursor.
static void read_screen(int up, char *line, DWORD size)
{
    COORD from = {0, (SHORT)(cursor().Y - up)};
    DWORD length = 0;
    if (from.Y >= 0) ReadConsoleOutputCharacterA(screen, line, size - 1, from, &length);
    while (length > 0 && line[length - 1] == ' ') length--;
    line[length] = 0;
}

// Waits until the line of the cursor and the one above are these.
static void expect(const char *above, const char *current)
{
    char lines[2][80];
    ULONGLONG start = GetTickCount64();
    do {
        Sleep(20);
        read_screen(1, lines[0], sizeof(lines[0]));
        read_screen(0, lines[1], sizeof(lines[1]));
        if ((!above || strcmp(lines[0], above) == 0) && strcmp(lines[1], current) == 0) {
            checks++;
            return;
        }
    } while (GetTickCount64() - start < PATIENCE);
    failures++;
    printf("FAILED  the screen says \"%s\" and \"%s\", expected \"%s\" and \"%s\"\n",
           lines[0], lines[1], above ? above : "(anything)", current);
}

static HANDLE start_vm(const char *program, const char *guest, const char *initramfs)
{
    char command[1024];
    snprintf(command, sizeof(command), "\"%s\" \"%s\" %s%s%s", program, guest,
             initramfs ? "\"" : "", initramfs ? initramfs : "", initramfs ? "\"" : "");
    STARTUPINFOA startup = {.cb = sizeof(startup), .dwFlags = STARTF_USESTDHANDLES,
                            .hStdInput = keyboard, .hStdOutput = screen, .hStdError = screen};
    PROCESS_INFORMATION process;
    if (!CreateProcessA(NULL, command, NULL, NULL, TRUE, 0, NULL, NULL, &startup, &process)) {
        return NULL;
    }
    CloseHandle(process.hThread);
    return process.hProcess;
}

// Presses Ctrl+Alt+C and checks that the VM ends and leaves the console as it was.
static void close_vm(HANDLE vm, DWORD mode_before)
{
    press('C', 0, CTRL_ALT);
    CHECK(WaitForSingleObject(vm, PATIENCE), WAIT_OBJECT_0);
    DWORD value = 99;
    GetExitCodeProcess(vm, &value);
    CHECK(value, 0);
    GetConsoleMode(screen, &value);
    CHECK(value, mode_before);
    expect("[you closed the VM]", "");
    TerminateProcess(vm, 1); // does nothing if it ended
    CloseHandle(vm);
}

// Ctrl+C is for the guest, so this program must survive it.
static BOOL WINAPI ignore_ctrl_c(DWORD event)
{
    return event == CTRL_C_EVENT;
}

// Starts a wait of 2 seconds, and pauses for 4 in the middle. The guest must still wait for the rest
// after the pause, about 1.5 seconds. "command" ends with that wait, and "end" comes after it.
static void test_pause(HANDLE vm, const char *command, const char *end)
{
    type(command);
    Sleep(500);
    press('P', 0, CTRL_ALT);
    Sleep(4000);
    char line[128];
    read_screen(0, line, sizeof(line));
    CHECK(strcmp(line, ""), 0); // still waiting
    CHECK(WaitForSingleObject(vm, 0), WAIT_TIMEOUT);
    ULONGLONG start = GetTickCount64();
    press('P', 0, CTRL_ALT);
    expect(NULL, end);
    int waited = (int)(GetTickCount64() - start);
    CHECK(waited > 1000 && waited < 2000, true);
    if (waited <= 1000 || waited >= 2000) printf("After the pause, it waited %d ms\n", waited);
}

static void test_linux(const char *program, const char *kernel, const char *initramfs, DWORD mode)
{
    HANDLE vm = start_vm(program, kernel, initramfs);
    CHECK(vm != NULL, true);
    expect(NULL, "vm:~#");

    type("cho 1X2");
    press(VK_LEFT, 0, 0);
    press(VK_LEFT, 0, 0);
    press(VK_DELETE, 0, 0);
    press(VK_HOME, 0, 0);
    type("e");
    press(VK_END, 0, 0);
    type("34");
    press(VK_BACK, '\b', 0);
    expect(NULL, "vm:~# echo 123");
    type("\r");
    expect("123", "vm:~#");
    press(VK_UP, 0, 0);
    expect("123", "vm:~# echo 123");
    press(VK_DOWN, 0, 0);
    expect("123", "vm:~#");

    // "cat" shows what it reads, so this also checks that it was running.
    type("cat\r");
    expect("vm:~# cat", "");
    type("meow\r");
    expect("meow", "");
    GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0);
    expect("^C", "vm:~#");

    test_pause(vm, "sleep 2\r", "vm:~#"); // Linux takes the time from the CPU's own clock

    // "resize" asks the console for its size. Both codes and answers must work for that.
    CONSOLE_SCREEN_BUFFER_INFO info = {0};
    GetConsoleScreenBufferInfo(screen, &info);
    char size[40];
    snprintf(size, sizeof(size), "%d %d", info.srWindow.Bottom - info.srWindow.Top + 1,
             info.srWindow.Right - info.srWindow.Left + 1);
    type("resize >/tmp/size; stty size\r");
    expect(size, "vm:~#");

    // vi uses the second screen. When the VM closes, the first one must come back.
    SHORT row = cursor().Y;
    type("vi\r");
    expect(NULL, "");
    Sleep(500);
    CHECK(cursor().Y, 0);
    close_vm(vm, mode);
    CHECK(cursor().Y > row, true);
}

static void test_kodasos(const char *program, const char *guest, DWORD mode)
{
    HANDLE vm = start_vm(program, guest, NULL);
    CHECK(vm != NULL, true);
    expect("Type help to see what I can do.", ">");
    test_pause(vm, "wait 2\r", ">");
    close_vm(vm, mode);
}

int main(int argc, char **argv)
{
    if (argc != 6) return 2;
    SECURITY_ATTRIBUTES inherit = {.nLength = sizeof(inherit), .bInheritHandle = TRUE};
    DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE, access = GENERIC_READ | GENERIC_WRITE;
    keyboard = CreateFileA("CONIN$", access, share, &inherit, OPEN_EXISTING, 0, NULL);
    screen = CreateFileA("CONOUT$", access, share, &inherit, OPEN_EXISTING, 0, NULL);
    SetConsoleCtrlHandler(NULL, FALSE); // the program that started us may have disabled it
    SetConsoleCtrlHandler(ignore_ctrl_c, TRUE);
    DWORD mode = 0;
    CHECK(GetConsoleMode(screen, &mode), true);

    // This guest never reads a key. Type some, so Ctrl+Alt+C comes after them.
    HANDLE vm = start_vm(argv[1], argv[2], NULL);
    CHECK(vm != NULL, true);
    type("is anybody there?");
    close_vm(vm, mode);

    test_kodasos(argv[1], argv[5], mode);
    test_linux(argv[1], argv[3], argv[4], mode);

    if (failures) return 1;
    printf("ok      keys in a console: %d checks\n", checks);
    return 0;
}
