// Starts FreeDOS from a hard disk and uses it like a person: with the keyboard and the screen.
// It writes two files, closes the VM, starts it again, and looks whether they're still there.
#include "tests.h"
#include "tests_screen.h"

static char options[1024];
static const char *vm_path;

static void press(HWND window, WPARAM key, uint32_t number, bool is_extended)
{
    Sleep(1000); // FreeDOS throws away keys that come just when it shows a menu
    fake_key(window, key, number, is_extended, true);
    fake_key(window, key, number, is_extended, false);
}

// Types a command at the prompt, on an empty screen. "answer" must come at the start of a line,
// so the command itself doesn't count.
static bool type(HWND window, const char *command, const char *answer)
{
    fake_text(window, "cls\r");
    if (!screen_expect(window, "C:\\>")) return false;
    fake_text(window, command);
    fake_text(window, "\r");
    char line[128];
    snprintf(line, sizeof(line), "\n%s", answer);
    return screen_expect(window, line);
}

// The first time, start everything that is on the disk. That's an installer, and we leave it.
static void write_files(HWND window)
{
    if (!screen_expect(window, "Booting from Hard Disk...")
        || !screen_expect(window, "What is your preferred language?")) return;
    press(window, VK_RETURN, 0x1C, false); // English
    if (!screen_expect(window, "Do you want to proceed?")) return;
    press(window, VK_DOWN, 0x50, true); // "No - Return to DOS"
    press(window, VK_RETURN, 0x1C, false);
    if (!screen_expect(window, "C:\\>")) return;

    type(window, "dir", "KERNEL   SYS        46,256");
    type(window, "echo The disk kept this.> kept.txt", "C:\\>");
    type(window, "type kept.txt", "The disk kept this.");
    // This program has 172 sectors. If one of them were wrong, the copy wouldn't work.
    type(window, "copy command.com second.com", "command.com =>> second.com");
    type(window, "dir second.com", "SECOND   COM        87,772");
}

// The second time, F5 starts DOS without anything else.
static void find_files(HWND window)
{
    if (!screen_expect(window, "FreeDOS kernel")) return;
    fake_key(window, VK_F5, 0x3F, false, true);
    fake_key(window, VK_F5, 0x3F, false, false);
    if (!screen_expect(window, "C:\\>")) return;
    type(window, "type kept.txt", "The disk kept this.");
    type(window, "second /c echo The copy works.", "The copy works.");
}

static void with_vm(void (*steps)(HWND window))
{
    PROCESS_INFORMATION process;
    if (!screen_start_vm(vm_path, options, &process)) return;
    HWND window = screen_wait_for_window();
    CHECK(window != NULL, true);
    if (window) steps(window);
    screen_end_vm(window, &process);
}

int main(int argc, char **argv)
{
    if (argc != 5) return 2; // vm.exe, the BIOS, the graphics card's program, and the disk
    if (!screen_prepare(argv[3])) return 1;
    vm_path = argv[1];
    snprintf(options, sizeof(options), "--disk \"%s\" --screen \"%s\" --bios \"%s\"",
             argv[4], argv[3], argv[2]);
    with_vm(write_files);
    if (!failures) with_vm(find_files);
    if (failures) return 1;
    printf("ok      FreeDOS keeps its files: %d checks\n", checks);
    return 0;
}
