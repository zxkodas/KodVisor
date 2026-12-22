// Uses the launcher as a user does: opens it on the hidden desktop, starts a machine with Enter,
// and looks at what the VM's window shows.
#include "../vm/tests.h"
#include "../vm/tests_screen.h"

#include <stdlib.h>
#include <string.h>

#define LAUNCHER_CLASS L"KodVisor launcher"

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

static bool write_machine(const char *home)
{
    char path[MAX_PATH];
    CreateDirectoryA(home, NULL);
    snprintf(path, sizeof(path), "%s\\empty pc", home);
    CreateDirectoryA(path, NULL);
    snprintf(path, sizeof(path), "%s\\empty pc\\machine.ini", home);
    FILE *file = fopen(path, "w");
    if (!file) return false;
    fputs("name = A PC without disks\n", file);
    fclose(file);
    return true;
}

static void delete_machine(const char *home)
{
    static const char *const names[] = {"machine.ini", "vm.log"};
    char path[MAX_PATH];
    for (int i = 0; i < ARRAYSIZE(names); i++) {
        snprintf(path, sizeof(path), "%s\\empty pc\\%s", home, names[i]);
        DeleteFileA(path);
    }
    snprintf(path, sizeof(path), "%s\\empty pc", home);
    RemoveDirectoryA(path);
    RemoveDirectoryA(home);
}

// Presses Start and waits for the VM. Returns its process, or NULL. "window" is the VM's.
static HANDLE start(HWND launcher, HWND *window)
{
    press(launcher, VK_RETURN); // the first card has the focus
    *window = screen_wait_for_window();
    CHECK(*window != NULL, true);
    HANDLE process = *window ? open_vm(*window) : NULL;
    if (process) screen_expect(*window, "No bootable device.");
    return process;
}

static void close_vm(HWND window, HANDLE process)
{
    PostMessageW(window, WM_CLOSE, 0, 0);
    CHECK(WaitForSingleObject(process, PATIENCE), WAIT_OBJECT_0);
    TerminateProcess(process, 1); // does nothing if it ended
    CloseHandle(process);
}

int main(int argc, char **argv)
{
    // KodVisor.exe, the graphics card's program, and a folder that we make and delete
    if (argc != 4) return 2;
    if (!screen_prepare(argv[2]) || !write_machine(argv[3])) return 1;
    SetEnvironmentVariableA("KODVISOR_HOME", argv[3]);
    PROCESS_INFORMATION process;
    if (screen_start_vm(argv[1], "", &process)) { // any program works there
        HWND launcher = wait_for_launcher(), vm = NULL;
        CHECK(launcher != NULL, true);
        HANDLE running = launcher ? start(launcher, &vm) : NULL;
        if (running) {
            // While it runs, Enter does nothing. After it ends, it starts again.
            press(launcher, VK_RETURN);
            Sleep(1000);
            CHECK(FindWindowExW(NULL, vm, L"VM screen", NULL) == NULL, true);
            close_vm(vm, running);
            Sleep(1000); // the launcher looks 3 times per second
            running = start(launcher, &vm);
        }
        // The launcher closes, and the VM goes on.
        screen_end_vm(launcher, &process);
        if (running) {
            CHECK(WaitForSingleObject(running, 500), WAIT_TIMEOUT);
            // A new launcher knows that it's still running.
            if (screen_start_vm(argv[1], "", &process)) {
                launcher = wait_for_launcher();
                CHECK(launcher != NULL, true);
                if (launcher) press(launcher, VK_RETURN);
                Sleep(1000);
                CHECK(FindWindowExW(NULL, vm, L"VM screen", NULL) == NULL, true);
                screen_end_vm(launcher, &process);
            }
            close_vm(vm, running);
        }
    }
    delete_machine(argv[3]);
    if (failures) return 1;
    printf("ok      the launcher starts a machine: %d checks\n", checks);
    return 0;
}
