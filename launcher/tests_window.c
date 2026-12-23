// Uses the launcher as a user does: opens it on the hidden desktop, chooses and starts machines
// with keys and clicks, and looks at what the VM's window shows.
#include "../vm/tests.h"
#include "../vm/tests_screen.h"
#include "../vm/window.h"
#include "fields.h"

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
    static const char *const names[] = {"\\machine.ini", "\\vm.log", "\\screen.png", "\\bios-settings.bin", ""};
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
static void check_show_window(HWND launcher, HWND screen)
{
    HWND vm = GetAncestor(screen, GA_ROOT);
    ShowWindow(vm, SW_MINIMIZE);
    CHECK(IsIconic(vm), true);
    press(launcher, VK_RETURN);
    for (int i = 0; i < 100 && IsIconic(vm); i++) Sleep(50);
    CHECK(IsIconic(vm), false);
    Sleep(A_MOMENT);
    CHECK(FindWindowExW(NULL, vm, FRAME_CLASS, NULL) == NULL, true);
}

static void close_vm(HWND window, HANDLE process)
{
    PostMessageW(GetAncestor(window, GA_ROOT), WM_CLOSE, 0, 0);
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

// --- The form ---

static void press_times(HWND window, WPARAM key, int times)
{
    for (int i = 0; i < times; i++) press(window, key);
}

// Writes in one of the form's text fields. It waits until the field is there, because the launcher
// may still be busy with the last keys.
static void write_field(HWND launcher, Field field, const wchar_t *text)
{
    HWND edit = GetDlgItem(launcher, FIRST_FIELD_ID + field);
    for (int i = 0; i < 100 && !IsWindowVisible(edit); i++) Sleep(50);
    CHECK(IsWindowVisible(edit), true);
    SendMessageW(edit, WM_SETTEXT, 0, (LPARAM)text);
}

static void expect_form_closed(HWND launcher)
{
    HWND edit = GetDlgItem(launcher, FIRST_FIELD_ID + FIELD_NAME);
    for (int i = 0; i < 100 && IsWindowVisible(edit); i++) Sleep(50);
    CHECK(IsWindowVisible(edit), false);
}

static bool exists(const wchar_t *path)
{
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

// Makes a machine, starts FreeDOS in it, changes the machine, and removes it. Its name has a
// letter that isn't English. Tab goes through the items in the order of view.h.
static void test_form(HWND launcher, const wchar_t *home, const wchar_t *disk)
{
    wchar_t folder[PATH_ROOM], title[100];
    SavedMachine machine;
    swprintf(folder, PATH_ROOM, L"%ls\\DOS \xF1", home);
    press_times(launcher, VK_TAB, 3); // from the list to New machine
    press(launcher, VK_RETURN);
    write_field(launcher, FIELD_MEMORY, L"100");
    // This key goes to the text field, as from a real keyboard. There is no name yet, so it must not
    // close the form.
    press(GetDlgItem(launcher, FIRST_FIELD_ID + FIELD_MEMORY), VK_RETURN);
    Sleep(A_MOMENT);
    write_field(launcher, FIELD_NAME, L"DOS \xF1");
    press_times(launcher, VK_TAB, 3); // to "A file"
    press(launcher, VK_RETURN);
    write_field(launcher, FIELD_DISK, disk);
    press_times(launcher, VK_TAB, 2); // to the field, where Enter saves
    press(launcher, VK_RETURN);
    expect_form_closed(launcher);
    CHECK(machine_read(folder, &machine), true);
    CHECK(machine.memory, 100);
    CHECK(machine.has_network, true);
    CHECK(machine.has_utc_clock, false);
    CHECK(machine.has_uefi, false);
    CHECK(wcscmp(machine.disks[0], disk), 0);

    press(launcher, VK_RETURN); // it's chosen now, so this starts it
    HWND vm = screen_wait_for_window();
    CHECK(vm != NULL, true);
    if (!vm) return;
    screen_expect(vm, "What is your preferred language?");
    GetWindowTextW(GetAncestor(vm, GA_ROOT), title, ARRAYSIZE(title));
    CHECK(wcscmp(title, L"DOS \xF1 - KodVisor"), 0);
    close_vm(vm, open_vm(vm));
    // It leaves a picture of its last screen for the launcher.
    wchar_t path[PATH_ROOM];
    Picture picture;
    swprintf(path, PATH_ROOM, L"%ls\\" PICTURE_FILE, folder);
    CHECK(picture_load(path, &picture), true);
    CHECK(picture.width, SCREEN_WIDTH);
    CHECK(picture.height, SCREEN_HEIGHT);
    picture_free(&picture);

    press_times(launcher, VK_TAB, 2); // to Edit
    press(launcher, VK_RETURN);
    write_field(launcher, FIELD_NAME, L"Changed");
    press_times(launcher, VK_TAB, 2); // to "New disk"
    press(launcher, VK_RETURN);
    write_field(launcher, FIELD_SIZE, L"1");
    // Two items aren't there: the file of the disk, and its Browse.
    press_times(launcher, VK_TAB, ITEM_NETWORK_OFF - ITEM_DISK_NEW - 2);
    press(launcher, VK_RETURN);
    press_times(launcher, VK_TAB, 2); // to UTC
    press(launcher, VK_RETURN);
    press_times(launcher, VK_TAB, 2); // to UEFI
    press(launcher, VK_RETURN);
    press(launcher, VK_TAB); // to Save
    press(launcher, VK_RETURN);
    expect_form_closed(launcher);
    CHECK(machine_read(folder, &machine), true); // the folder keeps its name
    CHECK(wcscmp(machine.name, L"Changed"), 0);
    CHECK(machine.has_network, false);
    CHECK(machine.has_utc_clock, true);
    CHECK(machine.has_uefi, true);
    CHECK(wcscmp(machine.disks[0], L"disk.img"), 0);

    press_times(launcher, VK_TAB, 2);
    press(launcher, VK_RETURN);
    press_times(launcher, VK_TAB, ITEM_REMOVE - ITEM_NAME - 1); // one item isn't there: the size
    press(launcher, VK_RETURN);
    press(launcher, VK_RETURN); // the question starts at Cancel
    Sleep(A_MOMENT);
    CHECK(exists(folder), true);
    press(launcher, VK_RETURN); // asks again
    press(launcher, VK_TAB);
    press(launcher, VK_RETURN); // Remove
    expect_form_closed(launcher);
    for (int i = 0; i < 100 && exists(folder); i++) Sleep(50);
    CHECK(exists(folder), false);
    CHECK(exists(disk), true); // it's outside the machine's folder
}

int main(int argc, char **argv)
{
    // KodVisor.exe, the graphics card's program, a folder that we make and delete, and a disk
    // with FreeDOS
    if (argc != 5) return 2;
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
    if (screen_start_vm(argv[1], "", &process)) {
        wchar_t wide_home[PATH_ROOM], disk[PATH_ROOM];
        MultiByteToWideChar(CP_ACP, 0, home, -1, wide_home, PATH_ROOM);
        MultiByteToWideChar(CP_ACP, 0, argv[4], -1, disk, PATH_ROOM);
        HWND launcher = wait_for_launcher();
        CHECK(launcher != NULL, true);
        if (launcher) test_form(launcher, wide_home, disk);
        screen_end_vm(launcher, &process);
    }
    delete_machines(home);
    if (failures) return 1;
    printf("ok      the launcher makes, starts, changes and removes machines: %d checks\n", checks);
    return 0;
}
