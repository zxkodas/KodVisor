// The program you start: loads a guest from a file, shows what it prints, and gives
// it what you type.
#include "boot.h"
#include "keyboard.h"
#include "linux.h"
#include "machine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define SMALL_MEMORY (64 * 1024 * 1024)  // 64 MiB, plenty for KodasOS
#define LINUX_MEMORY (256 * 1024 * 1024) // 256 MiB

// Options for Linux:
// console=ttyS0  use the first serial port as the screen and keyboard
// earlycon=...   print there from the very start, before the normal driver is ready
// tsc=reliable   trust the CPU's clock. Linux only does that after comparing it with another
//                precise clock, and we have none. Without this, it wakes up 1000 times per
//                second even if it has nothing to do
// panic=-1       restart right after a fatal error, instead of stopping forever
// virtio_mmio... where the network card is: its size, its address and its IRQ. Linux can't
//                find it alone. Real cards are on a bus that can be searched, called PCI
#define LINUX_OPTIONS "console=ttyS0 earlycon=uart8250,io,0x3f8 tsc=reliable panic=-1" \
                      " virtio_mmio.device=%u@0x%X:%u"

typedef struct {
    uint8_t *bytes;
    size_t size;
} File;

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

static void close_wanted(void *context)
{
    machine_close(context);
}

// Linux changes colors and moves the cursor with codes between the text. The console only
// obeys them if we ask. Returns the old setting, or 0 if there is no console or it can't.
static DWORD console_use_codes(void)
{
    HANDLE console = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode;
    if (!GetConsoleMode(console, &mode)) return 0;
    return SetConsoleMode(console, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) ? mode : 0;
}

// The guest may have ended in the middle of something, such as a red text. These codes
// clean up:
// ESC 7       remember where the cursor is, because the next code moves it
// ESC[?1049l  leave the second screen, which programs like vi use
// ESC[!p      normal colors and a visible cursor
static void console_restore(DWORD old_mode)
{
    if (!old_mode) return;
    fputs("\x1b" "7\x1b[?1049l\x1b[!p", stdout);
    SetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), old_mode);
}

// Reads a whole file into memory. Use free(file->bytes) afterwards.
static bool read_file(const char *path, File *file)
{
    FILE *stream = fopen(path, "rb");
    if (!stream) {
        printf("Can't open %s\n", path);
        return false;
    }
    // The position of the end is the size.
    long size = fseek(stream, 0, SEEK_END) == 0 ? ftell(stream) : -1;
    rewind(stream);
    if (size > 0) file->bytes = malloc(size);
    if (file->bytes) file->size = fread(file->bytes, 1, size, stream);
    fclose(stream);

    if (size == 0) printf("%s is empty\n", path);
    else if (size < 0 || file->size != (size_t)size) printf("Can't read %s\n", path);
    else return true;
    return false;
}

// Puts the guest in the VM's memory. "initramfs" is empty if there is none.
static bool load_guest(Machine *machine, const char *path, const File *guest,
                       const File *initramfs, HvStart *start)
{
    uint8_t *memory = machine->hv.memory;
    size_t memory_size = machine->hv.memory_size;
    *start = boot_prepare(memory, memory_size);

    if (linux_is_kernel(guest->bytes, guest->size)) {
        char options[256];
        snprintf(options, sizeof(options), LINUX_OPTIONS,
                 NETCARD_SIZE, NETCARD_ADDRESS, IRQ_NETWORK);
        const char *problem = linux_load(memory, memory_size, guest->bytes, guest->size,
                                         initramfs->bytes, initramfs->size,
                                         options, start);
        if (problem) printf("Can't start %s: %s\n", path, problem);
        return !problem;
    }
    if (initramfs->size) {
        printf("%s isn't a Linux kernel, so it can't use a second file\n", path);
        return false;
    }
    if (guest->size > memory_size - BOOT_GUEST_ADDRESS) {
        printf("%s is too big for the guest's memory\n", path);
        return false;
    }
    memcpy(memory + BOOT_GUEST_ADDRESS, guest->bytes, guest->size);
    return true;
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
static int run(Machine *machine, const HvStart *start)
{
    HvStop last;
    DWORD old_mode = console_use_codes();
    MachineResult result = machine_run(machine, start, &last);
    console_restore(old_mode);
    switch (result) {
    case MACHINE_OFF:
        printf("\n[the guest turned itself off]\n");
        return 0;
    case MACHINE_RESTARTED:
        printf("\n[the guest restarted]\n");
        return 0;
    case MACHINE_CLOSED:
        printf("\n[you closed the VM]\n");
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
    int shared_port = 0;
    if (argc > 2 && strcmp(argv[1], "--share-port") == 0) {
        shared_port = atoi(argv[2]);
        if (shared_port < 1 || shared_port > 65535) argc = 0; // show the help
        argc -= 2;
        argv += 2;
    }
    if (argc != 2 && argc != 3) {
        printf("Usage: vm [options] guest.bin\n"
               "       vm [options] linux-kernel [initramfs]\n"
               "--share-port 8000  lets the guest use port 8000 of this PC, as 10.0.2.2:8000\n"
               "Ctrl+Alt+C closes the VM.\n");
        return 2;
    }
    // Normally C may keep text for a while before it shows it. A prompt would come
    // too late, so turn that off.
    setvbuf(stdout, NULL, _IONBF, 0);

    File guest = {0}, initramfs = {0};
    if (!read_file(argv[1], &guest)) return 2;
    if (argc == 3 && !read_file(argv[2], &initramfs)) return 2;
    size_t memory_size = linux_is_kernel(guest.bytes, guest.size) ? LINUX_MEMORY : SMALL_MEMORY;

    Machine machine;
    static Keyboard keyboard; // "static" because it's big. It starts with zeros
    HvStart start;
    int exit_code = 2;
    if (!machine_create(&machine, memory_size, &keyboard, write_char, read_key)) {
        printf("Can't create the VM: %s\n", machine.hv.error);
    } else if (load_guest(&machine, argv[1], &guest, &initramfs, &start)) {
        if (keyboard_create(&keyboard, &machine, key_pressed, close_wanted)) {
            machine.network.shared_port = (uint16_t)shared_port;
            exit_code = run(&machine, &start);
        } else {
            printf("Can't use the keyboard\n");
        }
    }
    keyboard_destroy(&keyboard); // first, because its thread uses the machine
    machine_destroy(&machine);
    free(guest.bytes);
    free(initramfs.bytes);
    return exit_code;
}
