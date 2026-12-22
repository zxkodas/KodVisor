// Uses the launcher as a user does: opens it on the hidden desktop, chooses and starts machines
// with keys and clicks, and looks at what the VM's window shows.
#include "../vm/tests.h"
#include "../vm/tests_screen.h"
#include "../vm/window.h"

#include <stdlib.h>
#include <string.h>

#define LAUNCHER_CLASS L"KodVisor launcher"
#define A_MOMENT 1000 // milliseconds. The launcher looks at its machines 3 times per second

static HWND wait_for_launcher(void)
{
    for (ULONGLONG start = GetTickCount64(); GetTickCount64() - start < PATIENCE; Sleep(20)) {
        HWND window = FindWindowW(LAUNCHER_CLASS, NULL);
        if (window && IsWindowVisible(window)) return window;
    }
    return NULL;
}

static void press(HWND window, WPARAM key)
{
    fake_key(window, key, 0, false, true);
    fake_key(window, key, 0, false, false);
}

// The VM's window belongs to another process, which the launcher started.
static HANDLE open_vm(HWND vm)
{
    DWORD id = 0;
    GetWindowThreadProcessId(vm, &id);
    return OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
}

static const char *const machines[] = {"1 good pc", "2 bad pc"};

static bool write_machines(const char *home)
{
    // The second one has a disk that doesn't exist, so it fails.
    static const char *const files[] = {"name = A PC without disks\n", "name = Broken PC\ndisk = missing.img\n"};
    char path[MAX_PATH];
    CreateDirectoryA(home, NULL);
    for (int i = 0; i < ARRAYSIZE(machines); i++) {
        snprintf(path, sizeof(path), "%s\\%s", home, machines[i]);
        CreateDirectoryA(path, NULL);
        strcat(path, "\\machine.ini");
        FILE *file = fopen(path, "w");
        if (!file) return false;
        fputs(files[i], file);
        fclose(file);
    }
    return true;
}

static void delete_machines(const char *home)
{
    static const char *const names[] = {"\\machine.ini", "\\vm.log", ""};
    char path[MAX_PATH];
    for (int i = 0; i < ARRAYSIZE(machines); i++) {
        for (int j = 0; j < ARRAYSIZE(names); j++) {
            snprintf(path, sizeof(path), "%s\\%s%s", home, machines[i], names[j]);
            if (*names[j]) DeleteFileA(path);
            else RemoveDirectoryA(path);
        }
    }
    RemoveDirectoryA(home);
}

static bool has_log(const char *home, int machine)
{
    char path[MAX_PATH];
    snprintf(path, sizeof(path), "%s\\%s\\vm.log", home, machines[machine]);
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

// Waits for the VM that the launcher starts. Returns its process, or NULL. "window" is the VM's.
static HANDLE expect_vm(HWND *window)
{
    *window = screen_wait_for_window();
    CHECK(*window != NULL, true);
    HANDLE process = *window ? open_vm(*window) : NULL;
    if (process) screen_expect(*window, "No bootable device.");
    return process;
}

// Enter must show the window that is there, and not start a second VM.
static void check_show_window(HWND launcher, HWND vm)
{
    ShowWindow(vm, SW_MINIMIZE);
    CHECK(IsIconic(vm), true);
    press(launcher, VK_RETURN);
    for (int i = 0; i < 100 && IsIconic(vm); i++) Sleep(50);
    CHECK(IsIconic(vm), false);
    Sleep(A_MOMENT);
    CHECK(FindWindowExW(NULL, vm, WINDOW_CLASS, NULL) == NULL, true);
}

static void close_vm(HWND window, HANDLE process)
{
    PostMessageW(window, WM_CLOSE, 0, 0);
    CHECK(WaitForSingleObject(process, PATIENCE), WAIT_OBJECT_0);
    TerminateProcess(process, 1); // does nothing if it ended
    CloseHandle(process);
    Sleep(A_MOMENT);
}

static void double_click(HWND window, int x, int y)
{
    fake_mouse(window, WM_LBUTTONDOWN, x, y, MK_LBUTTON);
    fake_mouse(window, WM_LBUTTONUP, x, y, 0);
    fake_mouse(window, WM_LBUTTONDBLCLK, x, y, MK_LBUTTON);
    fake_mouse(window, WM_LBUTTONUP, x, y, 0);
}

// The second machine fails, and the launcher shows a message until Enter.
static void test_choosing(HWND launcher, const char *home)
{
    CHECK(has_log(home, 0), false);
    press(launcher, VK_DOWN);
    press(launcher, VK_RETURN);
    Sleep(2 * A_MOMENT);
    CHECK(has_log(home, 0), false);
    CHECK(has_log(home, 1), true);
    press(launcher, VK_RETURN); // OK
    press(launcher, VK_END); // the one that was used is the first now
}

int main(int argc, char **argv)
{
    // KodVisor.exe, the graphics card's program, and a folder that we make and delete
    if (argc != 4) return 2;
    const char *home = argv[3];
    if (!screen_prepare(argv[2]) || !write_machines(home)) return 1;
    SetEnvironmentVariableA("KODVISOR_HOME", home);
    PROCESS_INFORMATION process;
    if (screen_start_vm(argv[1], "", &process)) { // any program works there
        HWND launcher = wait_for_launcher(), vm = NULL;
        CHECK(launcher != NULL, true);
        HANDLE running = NULL;
        if (launcher) {
            test_choosing(launcher, home);
            press(launcher, VK_RETURN);
            running = expect_vm(&vm);
        }
        if (running) {
            check_show_window(launcher, vm);
            close_vm(vm, running);
            // It's at the top now, because it was used last. A place in the first row of the list:
            RECT size;
            GetClientRect(launcher, &size);
            double_click(launcher, size.right - 100, 150 * (int)GetDpiForSystem() / 96);
            running = expect_vm(&vm);
        }
        // The launcher closes, and the VM goes on.
        screen_end_vm(launcher, &process);
        if (running) {
            CHECK(WaitForSingleObject(running, 500), WAIT_TIMEOUT);
            // A new launcher knows that it's still running, and finds its window.
            if (screen_start_vm(argv[1], "", &process)) {
                launcher = wait_for_launcher();
                CHECK(launcher != NULL, true);
                if (launcher) check_show_window(launcher, vm);
                screen_end_vm(launcher, &process);
            }
            close_vm(vm, running);
        }
    }
    delete_machines(home);
    if (failures) return 1;
    printf("ok      the launcher chooses and starts machines: %d checks\n", checks);
    return 0;
}
