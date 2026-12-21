// The program you start: loads a guest from a file, shows what it prints, and gives
// it what you type.
#include "bios.h"
#include "boot.h"
#include "disk_file.h"
#include "keyboard.h"
#include "linux.h"
#include "machine.h"
#include "window.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define SMALL_MEMORY (64 * 1024 * 1024) // 64 MiB, plenty for KodasOS
// 256 MiB, for Linux and for the systems that the BIOS starts. ReactOS can't install with less
#define BIG_MEMORY (256 * 1024 * 1024)

#define MIB (1024 * 1024)
#define MAX_DISK_SIZE (2 * 1024 * 1024) // in MiB. Old systems can't use more than 2 TiB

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

static bool draw(void *context, VgaPicture *picture)
{
    return machine_draw(context, picture);
}

static bool press(void *context, uint16_t key, bool is_down)
{
    return machine_press(context, key, is_down);
}

static void move_mouse(void *context, int x, int y, int wheel, uint8_t buttons)
{
    machine_move_mouse(context, x, y, wheel, buttons);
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

static bool load_bios(Machine *machine, const char *path, const File *bios,
                      bool has_screen)
{
    const char *problem = bios_load(machine, bios->bytes, bios->size, !has_screen);
    if (problem) printf("Can't start %s: %s\n", path, problem);
    return !problem;
}

static bool add_screen(Machine *machine, Window *window, const char *path, const File *program)
{
    const char *problem = bios_add_screen(machine, program->bytes, program->size);
    if (problem) {
        printf("Can't use %s: %s\n", path, problem);
        return false;
    }
    if (!window_create(window, machine, draw, press, move_mouse, close_wanted)) {
        printf("Can't open a window\n");
        return false;
    }
    printf("The VM has its own window. It takes the keys there. Close it to close the VM.\n");
    return true;
}

static bool add_disk(Machine *machine, DiskFile *file, const char *path)
{
    DiskStorage storage;
    const char *problem = disk_file_open(file, path, &storage);
    if (problem) printf("Can't use %s: %s\n", path, problem);
    else bios_add_disk(machine, &storage);
    return !problem;
}

static bool add_cd(Machine *machine, DiskFile *file, const char *path)
{
    DiskStorage storage;
    const char *problem = disk_file_open_cd(file, path, &storage);
    if (!problem) problem = bios_add_cd(machine, &storage);
    if (problem) printf("Can't use %s: %s\n", path, problem);
    return !problem;
}

static bool add_floppy(Machine *machine, const char *path, const File *floppy)
{
    const char *problem = bios_add_floppy(machine, floppy->bytes, floppy->size);
    if (problem) printf("Can't use %s: %s\n", path, problem);
    return !problem;
}

static void explain_crash(const HvStop *stop)
{
    unsigned long long address = stop->address;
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

// Does the PC start again now? Without a BIOS it doesn't, because nobody in the PC could start
// the guest again. With one, a crash is also a reason: a real CPU that can't go on restarts the
// PC. Some programs even crash on purpose for that.
static bool must_restart(const Machine *machine, MachineResult result, const HvStop *last)
{
    if (!machine->has_bios) return false;
    if (result == MACHINE_RESTARTED) {
        printf("\n[the guest restarts]\n");
        return true;
    }
    if (result == MACHINE_CRASHED && last->reason == HV_STOP_CRASH) {
        printf("\n[the guest crashed near address 0x%llX, so the PC restarts]\n",
               (unsigned long long)last->address);
        return true;
    }
    return false;
}

// Runs the guest and says how it ended. Returns the exit code for the program.
static int run(Machine *machine, const HvStart *start)
{
    HvStop last;
    DWORD old_mode = console_use_codes();
    MachineResult result = machine_run(machine, start, &last);
    while (must_restart(machine, result, &last)) {
        bios_restart(machine);
        result = machine_run(machine, NULL, &last);
    }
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

static int show_help(void)
{
    printf("Usage: vm [options] guest.bin\n"
           "       vm [options] linux-kernel [initramfs]\n"
           "       vm [options] --bios bios.bin\n"
           "       vm --new-disk disk.img 500\n"
           "--bios bios.bin    starts like a real PC, with this BIOS\n"
           "--screen vga.bin   adds a screen, in a window, with this program for its graphics\n"
           "                   card. It needs --bios\n"
           "--disk disk.img    adds a hard disk, which is this file. The guest changes it. It\n"
           "                   needs --bios. Use it twice for two disks. The first one starts\n"
           "--cd disc.iso      adds a CD drive with this disc, which the guest can't change. It\n"
           "                   needs --bios. The first disk starts, and if it can't, the CD\n"
           "--new-disk         makes the file for an empty disk, of 500 MB here, and ends\n"
           "--floppy disk.img  adds a floppy disk, and starts from it. The file never changes.\n"
           "                   It needs --bios\n"
           "--share-port 8000  lets the guest use port 8000 of this PC, as 10.0.2.2:8000\n"
           "Ctrl+Alt+C in the terminal closes the VM.\n");
    return 2;
}

static int make_disk(const char *path, const char *size_text)
{
    int size = atoi(size_text); // 0 if it isn't a number
    if (size < 1 || size > MAX_DISK_SIZE) return show_help();
    const char *problem = disk_file_create(path, (uint64_t)size * MIB);
    if (problem) printf("Can't make %s: %s\n", path, problem);
    else printf("%s is now an empty disk of %d MB\n", path, size);
    return problem ? 2 : 0;
}

int main(int argc, char **argv)
{
    if (argc == 4 && strcmp(argv[1], "--new-disk") == 0) return make_disk(argv[2], argv[3]);

    int shared_port = 0;
    const char *bios_path = NULL, *screen_path = NULL, *floppy_path = NULL, *cd_path = NULL;
    const char *disk_paths[DISK_CABLES];
    int disk_count = 0;
    int next = 1; // the next argument to look at
    for (; next + 1 < argc && strncmp(argv[next], "--", 2) == 0; next += 2) {
        const char *value = argv[next + 1];
        if (strcmp(argv[next], "--share-port") == 0) {
            shared_port = atoi(value);
            if (shared_port < 1 || shared_port > 65535) return show_help();
        } else if (strcmp(argv[next], "--bios") == 0) {
            bios_path = value;
        } else if (strcmp(argv[next], "--screen") == 0) {
            screen_path = value;
        } else if (strcmp(argv[next], "--floppy") == 0) {
            floppy_path = value;
        } else if (strcmp(argv[next], "--cd") == 0) {
            cd_path = value;
        } else if (strcmp(argv[next], "--disk") == 0) {
            if (disk_count == DISK_CABLES) return show_help();
            disk_paths[disk_count++] = value;
        } else {
            return show_help();
        }
    }
    int files = argc - next;
    if (bios_path ? files != 0 : files != 1 && files != 2) return show_help();
    if ((screen_path || floppy_path || cd_path || disk_count) && !bios_path) return show_help();

    // Normally C may keep text for a while before it shows it. A prompt would come
    // too late, so turn that off.
    setvbuf(stdout, NULL, _IONBF, 0);

    const char *guest_path = bios_path ? bios_path : argv[next];
    File guest = {0}, initramfs = {0}, screen = {0}, floppy = {0};
    if (!read_file(guest_path, &guest)) return 2;
    if (files == 2 && !read_file(argv[next + 1], &initramfs)) return 2;
    if (screen_path && !read_file(screen_path, &screen)) return 2;
    if (floppy_path && !read_file(floppy_path, &floppy)) return 2;
    bool is_linux = !bios_path && linux_is_kernel(guest.bytes, guest.size);

    Machine machine;
    static Keyboard keyboard; // "static" because they're big. They start with zeros
    static Window window;
    DiskFile disks[DISK_CABLES] = {0}, cd_file = {0};
    HvStart start;
    int exit_code = 2;
    if (!machine_create(&machine, is_linux || bios_path ? BIG_MEMORY : SMALL_MEMORY, &keyboard,
                        write_char, read_key)) {
        printf("Can't create the VM: %s\n", machine.hv.error);
    } else if (bios_path ? load_bios(&machine, guest_path, &guest, screen_path != NULL)
                         : load_guest(&machine, guest_path, &guest, &initramfs, &start)) {
        int added = 0;
        while (added < disk_count && add_disk(&machine, &disks[added], disk_paths[added])) added++;
        if (added < disk_count) {
            // add_disk said why
        } else if (cd_path && !add_cd(&machine, &cd_file, cd_path)) {
            // add_cd said why
        } else if (floppy_path && !add_floppy(&machine, floppy_path, &floppy)) {
            // add_floppy said why
        } else if (screen_path && !add_screen(&machine, &window, screen_path, &screen)) {
            // add_screen said why
        } else if (keyboard_create(&keyboard, &machine, key_pressed, close_wanted)) {
            machine.network.shared_port = (uint16_t)shared_port;
            exit_code = run(&machine, bios_path ? NULL : &start);
        } else {
            printf("Can't use the keyboard\n");
        }
    }
    window_destroy(&window); // first these two, because their threads use the machine
    keyboard_destroy(&keyboard);
    machine_destroy(&machine);
    for (int i = 0; i < DISK_CABLES; i++) disk_file_close(&disks[i]);
    disk_file_close(&cd_file);
    free(guest.bytes);
    free(initramfs.bytes);
    free(screen.bytes);
    free(floppy.bytes);
    return exit_code;
}
