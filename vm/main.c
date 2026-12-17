// The program you start: loads a guest from a file, shows what it prints, and gives
// it what you type.
#include "boot.h"
#include "keyboard.h"
#include "machine.h"

#include <stdio.h>

#define MEMORY_SIZE (64 * 1024 * 1024) // 64 MiB

static void write_char(void *context, char c)
{
    (void)context;
    putchar(c);
}

static bool read_key(void *context, char *key)
{
    return keyboard_take(context, key);
}

static void key_pressed(void *context)
{
    machine_wake(context);
}

static bool load_file(Machine *machine, const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        printf("Can't open %s\n", path);
        return false;
    }
    size_t space = machine->hv.memory_size - BOOT_GUEST_ADDRESS;
    size_t size = fread(machine->hv.memory + BOOT_GUEST_ADDRESS, 1, space, file);
    bool failed = ferror(file) != 0;
    bool too_big = !failed && fgetc(file) != EOF;
    fclose(file);

    if (failed) printf("Can't read %s\n", path);
    else if (too_big) printf("%s is too big for the guest's memory\n", path);
    else if (size == 0) printf("%s is empty\n", path);
    return !failed && !too_big && size > 0;
}

static void explain_crash(const HvStop *stop)
{
    unsigned long long address = stop->rip;
    switch (stop->reason) {
    case HV_STOP_CRASH:
        printf("\n[the guest crashed near address 0x%llX]\n", address);
        break;
    case HV_STOP_BAD_MEMORY:
        printf("\n[the guest used address 0x%llX, where there is no memory. It was at 0x%llX]\n",
               (unsigned long long)stop->bad_address, address);
        break;
    default:
        printf("\n[the guest did something we don't support yet (code 0x%X) at address 0x%llX]\n",
               stop->code, address);
        break;
    }
}

// Runs the guest and says how it ended. Returns the exit code for the program.
static int run(Machine *machine)
{
    HvStop last;
    switch (machine_run(machine, &last)) {
    case MACHINE_OFF:
        printf("\n[the guest turned itself off]\n");
        return 0;
    case MACHINE_CRASHED:
        explain_crash(&last);
        return 1;
    default:
        printf("\n[the VM failed: %s]\n", machine->hv.error);
        return 2;
    }
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        printf("Usage: vm guest.bin\n");
        return 2;
    }
    // Normally C may keep text for a while before it shows it. A prompt would come
    // too late, so turn that off.
    setvbuf(stdout, NULL, _IONBF, 0);

    Machine machine;
    Keyboard keyboard = {0};
    int exit_code = 2;
    if (!machine_create(&machine, MEMORY_SIZE, &keyboard, write_char, read_key)) {
        printf("Can't create the VM: %s\n", machine.hv.error);
    } else if (load_file(&machine, argv[1])) {
        if (keyboard_create(&keyboard, &machine, key_pressed)) exit_code = run(&machine);
        else printf("Can't use the keyboard\n");
    }
    keyboard_destroy(&keyboard); // first, because its thread uses the machine
    machine_destroy(&machine);
    return exit_code;
}
