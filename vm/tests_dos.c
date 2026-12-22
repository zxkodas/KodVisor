// Starts FreeDOS from a hard disk and uses it like a person: with the keyboard and the screen.
// It writes files on two disks, restarts the PC from inside, closes the VM and starts it again.
// The files have to be there each time. At the end, DOS turns the PC off.
#include "tests.h"
#include "tests_screen.h"

static char options[1024];
static const char *vm_path;
static HANDLE vm;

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

// Without F5, everything that is on the disk starts. That's an installer, and we leave it.
static bool leave_installer(HWND window)
{
    if (!screen_expect(window, "What is your preferred language?")) return false;
    press(window, VK_RETURN, 0x1C, false); // English
    if (!screen_expect(window, "Do you want to proceed?")) return false;
    press(window, VK_DOWN, 0x50, true); // "No - Return to DOS"
    press(window, VK_RETURN, 0x1C, false);
    return screen_expect(window, "C:\\>");
}

static void write_files(HWND window)
{
    if (!screen_expect(window, "Booting from Hard Disk...") || !leave_installer(window)) return;

    type(window, "dir", "KERNEL   SYS        46,256");
    type(window, "echo The disk kept this.> kept.txt", "C:\\>");
    type(window, "type kept.txt", "The disk kept this.");
    // This program has 172 sectors. If one of them were wrong, the copy wouldn't work.
    type(window, "copy command.com second.com", "command.com =>> second.com");
    type(window, "dir second.com", "SECOND   COM        87,772");
}

// F5 starts DOS without anything else. Then it only knows the programs in C:\.
static bool start_simple_dos(HWND window)
{
    if (!screen_expect(window, "FreeDOS kernel")) return false;
    fake_key(window, VK_F5, 0x3F, false, true);
    fake_key(window, VK_F5, 0x3F, false, false);
    return screen_expect(window, "C:\\>");
}

static bool restart(HWND window)
{
    return type(window, "c:\\freedos\\bin\\fdapm warmboot", "Booting from Hard Disk...")
        && start_simple_dos(window);
}

// DOS takes the time from the RTC when it starts. It has to be the one of this time zone.
static void check_time(HWND window)
{
    SYSTEMTIME now;
    for (GetLocalTime(&now); now.wSecond < 5 || now.wSecond > 50; GetLocalTime(&now)) {
        Sleep(1000); // so the minute doesn't change while we ask
    }
    char expected[64];
    snprintf(expected, sizeof(expected), "Current time is %2d:%02d:",
             now.wHour % 12 ? now.wHour % 12 : 12, now.wMinute);
    type(window, "time /d", expected);
}

static void check_first_disk(HWND window)
{
    type(window, "type c:\\kept.txt", "The disk kept this.");
    type(window, "c:\\second /c echo The copy works.", "The copy works.");
}

static void check_second_disk(HWND window)
{
    type(window, "type d:\\kept.txt", "The other disk kept this.");
    type(window, "d:\\third /c echo The other copy works.", "The other copy works.");
}

// The second disk is empty. DOS needs a partition there, which is a part of a disk with its own
// letter. It only sees a new one after a restart.
static void use_second_disk(HWND window)
{
    if (!type(window, "fdisk /auto 2", "C:\\>") || !restart(window)) return;
    check_first_disk(window);
    if (!type(window, "c:\\freedos\\bin\\format d: /q /v:second", "Proceed with Format (YES/NO)?")) return;
    fake_text(window, "yes\r");
    if (!screen_expect(window, "QuickFormat complete.")) return;
    type(window, "echo The other disk kept this.> d:\\kept.txt", "C:\\>");
    type(window, "copy second.com d:\\third.com", "second.com =>> d:\\third.com");
    if (!restart(window)) return;
    check_first_disk(window);
    check_second_disk(window);
}

static void first_run(HWND window)
{
    write_files(window);
    if (!failures) check_time(window);
    if (!failures) use_second_disk(window);
}

// Turns the PC off while JEMMEX runs, a driver for more memory. An installed FreeDOS always has it.
// It crashed here when the BIOS couldn't turn the PC off and only halted the CPU.
static void turn_off(HWND window)
{
    static const char *const settings[] = {
        "DOS=HIGH", "DOS=UMB", "DOSDATA=UMB",
        "DEVICE=\\FREEDOS\\BIN\\JEMMEX.EXE NOEMS X=TEST I=TEST NOVME NOINVLPG",
        "SHELLHIGH=\\FREEDOS\\BIN\\COMMAND.COM \\FREEDOS\\BIN /E:2048 /P=\\FDAUTO.BAT"
    };
    if (!type(window, "del c:\\fdconfig.sys", "C:\\>")) return;
    for (int i = 0; i < ARRAYSIZE(settings); i++) {
        char command[128];
        snprintf(command, sizeof(command), "echo %s>> c:\\fdconfig.sys", settings[i]);
        if (!type(window, command, "C:\\>")) return;
    }
    if (!type(window, "c:\\freedos\\bin\\fdapm warmboot", "JemmEx loaded")
        || !leave_installer(window)) return;
    fake_text(window, "c:\\freedos\\bin\\fdapm poweroff\r");
    screen_expect_off(vm);
}

static void second_run(HWND window)
{
    if (!start_simple_dos(window)) return;
    check_first_disk(window);
    check_second_disk(window);
    if (!failures) turn_off(window);
}

static void with_vm(void (*steps)(HWND window))
{
    PROCESS_INFORMATION process;
    if (!screen_start_vm(vm_path, options, &process)) return;
    vm = process.hProcess;
    HWND window = screen_wait_for_window();
    CHECK(window != NULL, true);
    if (window) steps(window);
    screen_end_vm(window, &process);
}

int main(int argc, char **argv)
{
    // vm.exe, the BIOS, the graphics card's program, the disk with FreeDOS, and an empty one
    if (argc != 6) return 2;
    if (!screen_prepare(argv[3])) return 1;
    vm_path = argv[1];
    snprintf(options, sizeof(options), "--disk \"%s\" --disk \"%s\" --screen \"%s\" --bios \"%s\"",
             argv[4], argv[5], argv[3], argv[2]);
    with_vm(first_run);
    if (!failures) with_vm(second_run);
    if (failures) return 1;
    printf("ok      FreeDOS restarts and turns off, and both disks keep their files: %d checks\n", checks);
    return 0;
}
