// The program you start: loads a guest from a file and shows what it prints.
#include "boot.h"
#include "machine.h"

#include <stdio.h>

#define MEMORY_SIZE (64 * 1024 * 1024) // 64 MiB

static void write_char(void *context, char c)
{
    (void)context;
    putchar(c);
    // When the output goes to another program, Windows keeps the text until there is a
    // lot of it. Send each line when it ends, so the other program sees it in time.
    if (c == '\n') fflush(stdout);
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

int main(int argc, char **argv)
{
    if (argc != 2) {
        printf("Usage: vm guest.bin\n");
        return 2;
    }

    Machine machine;
    int exit_code = 2;
    if (!machine_create(&machine, MEMORY_SIZE, NULL, write_char)) {
        printf("Can't create the VM: %s\n", machine.hv.error);
    } else if (load_file(&machine, argv[1])) {
        HvStop last;
        switch (machine_run(&machine, &last)) {
        case MACHINE_OFF:
            printf("\n[the guest turned itself off]\n");
            exit_code = 0;
            break;
        case MACHINE_CRASHED:
            explain_crash(&last);
            exit_code = 1;
            break;
        case MACHINE_FAILED:
            printf("\n[the VM failed: %s]\n", machine.hv.error);
            break;
        }
    }
    machine_destroy(&machine);
    return exit_code;
}
