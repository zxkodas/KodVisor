// Starts Alpine, a small Linux, from its CD, and uses what a Linux needs from our PC: the clock in
// UTC, Intel's network card, the CD drive that locks and ejects its disc, and the power button.
// The keys go to the window. The answers come from the serial port, because the guest draws its
// own letters in the window, and we can't read those.
#include "tests.h"
#include "tests_screen.h"
#include "tests_web.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BOOT_TIME 120000 // milliseconds. It takes about 10 seconds

static int port;

// Waits until the guest has written this to its serial port.
static bool expect_answer(const char *expected, int milliseconds)
{
    checks++;
    for (ULONGLONG start = GetTickCount64(); GetTickCount64() - start < (ULONGLONG)milliseconds; Sleep(50)) {
        if (screen_log_has(expected)) return true;
    }
    failures++;
    printf("FAILED  Alpine didn't answer \"%s\"\n", expected);
    return false;
}

// Runs a command in the guest, with its output on the serial port, and then waits for "answer".
static bool run(HWND window, const char *command, const char *answer)
{
    char line[400];
    snprintf(line, sizeof(line), "(%s) >/dev/ttyS0 2>&1\r", command);
    fake_text(window, line);
    return expect_answer(answer, 60000);
}

// The seconds since 1970, which both count in UTC. With a clock in local time, they'd be hours apart.
static void check_clock(HWND window)
{
    if (!run(window, "echo clock-$(date +%s)-end", "-end")) return;
    static char text[0x10000];
    FILE *file = fopen(screen_log, "rb");
    size_t size = file ? fread(text, 1, sizeof(text) - 1, file) : 0;
    if (file) fclose(file);
    text[size] = 0;
    const char *clock = strstr(text, "clock-");
    long long apart = clock ? time(NULL) - atoll(clock + 6) : 0;
    CHECK(clock != NULL, true);
    CHECK(apart >= -5 && apart <= 5, true);
    if (apart < -5 || apart > 5) printf("Alpine's clock is %lld seconds behind\n", apart);
}

// Alpine finds the card and its driver alone. It gets 5 MB and sends them back.
static void use_network(HWND window)
{
    char command[200];
    if (!run(window, "setup-interfaces -a -r; echo net-$?-end", "net-0-end")) return;
    snprintf(command, sizeof(command), "wget -qO t 10.0.2.2:%d/text; wget -qO- --post-file=t 10.0.2.2:%d/back", port, port);
    run(window, command, "thanks");
    CHECK(web_expect_echo(1000), true);
}

// The VM keeps the file of a disc open. So nobody else can have it alone while the disc is in.
static bool is_disc_in(const char *path)
{
    HANDLE file = CreateFileA(path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    return file == INVALID_HANDLE_VALUE;
}

// Alpine runs from the disc, so the drive is locked until Alpine lets go of it.
static void eject_disc(HWND window, const char *path)
{
    CHECK(is_disc_in(path), true);
    run(window, "eject /dev/sr0; echo locked-$?-end", "locked-");
    Sleep(500); // the window looks at the drive 30 times per second
    CHECK(is_disc_in(path), true);
    run(window, "rc-service modloop stop; umount /media/cdrom; eject /dev/sr0; echo free-$?-end", "free-0-end");
    Sleep(500);
    CHECK(is_disc_in(path), false);
}

// "Turn off" is on the right in the window, and "Shut down" comes to the same place. A program of
// Alpine, acpid, hears the power button.
static void press_power_button(HWND window, HANDLE vm)
{
    HWND frame = GetAncestor(window, GA_ROOT);
    RECT size;
    if (!run(window, "rc-service acpid start; echo power-$?-end", "power-0-end")) return;
    GetClientRect(frame, &size);
    for (int i = 0; i < 2; i++) {
        fake_mouse(frame, WM_LBUTTONDOWN, size.right - 40, 26, MK_LBUTTON);
        fake_mouse(frame, WM_LBUTTONUP, size.right - 40, 26, 0);
        Sleep(500);
    }
    CHECK(WaitForSingleObject(vm, 60000), WAIT_OBJECT_0);
    CHECK(screen_log_has("[the guest turned itself off]"), true); // and not "you closed the VM"
}

int main(int argc, char **argv)
{
    // vm.exe, the BIOS, the graphics card's program, the CD and a file for the VM's output
    if (argc != 6) return 2;
    if (!screen_prepare(argv[3])) return 1;
    char options[1024];
    port = web_start();
    CHECK(port != 0, true);
    snprintf(options, sizeof(options), "--network nat --share-port %d --clock utc --cd \"%s\" --screen \"%s\" --bios \"%s\"",
             port, argv[4], argv[3], argv[2]);
    screen_log = argv[5];
    PROCESS_INFORMATION process;
    if (screen_start_vm(argv[1], options, &process)) {
        HWND window = screen_wait_for_window();
        CHECK(window != NULL, true);
        if (window && expect_answer("localhost login:", BOOT_TIME)) {
            Sleep(1000); // the window's login comes at about the same time as the serial port's
            fake_text(window, "root\r");
            Sleep(2000);
            check_clock(window);
            use_network(window);
            screen_check_rest(process.hProcess);
            eject_disc(window, argv[4]);
            press_power_button(window, process.hProcess);
        }
        screen_end_vm(window, &process);
    }
    if (failures) return 1; // and the file stays, to see what happened
    remove(screen_log);
    printf("ok      Alpine starts from its CD, and uses the clock, the network, the CD drive and the power button: %d checks\n", checks);
    return 0;
}
