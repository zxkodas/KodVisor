// The program you start: loads a guest from a file, shows what it prints, and gives
// it what you type.
#include "battery.h"
#include "bios.h"
#include "boot.h"
#include "console.h"
#include "disk_file.h"
#include "keyboard.h"
#include "linux.h"
#include "machine.h"
#include "options.h"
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
    console_print(c);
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

static void restart_wanted(void *context)
{
    machine_restart(context);
}

static void power_button_pressed(void *context)
{
    machine_press_power_button(context);
}

static bool hears_power_button(void *context)
{
    return machine_hears_power_button(context);
}

static void pause_wanted(void *context, bool paused)
{
    machine_pause(context, paused);
}

// The key in the terminal pauses and goes on. With a window, its button does that.
static void pause_key(void *context)
{
    Machine *machine = context;
    if (!machine->has_screen) machine_pause(machine, !machine->pause);
}

static DiskFile cd_file; // the disc in the drive. Outside of main, because the window changes it

static const char *change_cd(void *context, const char *path)
{
    DiskFile new_file = {0};
    DiskStorage storage = {0}; // without sectors: no disc
    const char *problem = path ? disk_file_open_cd(&new_file, path, &storage) : NULL;
    if (problem) return problem;
    // The storage remembers where its DiskFile is, and that one is only here for now. So the
    // drive is empty for a moment, until the new file is in "cd_file".
    machine_change_cd(context, &(DiskStorage){0});
    disk_file_close(&cd_file);
    cd_file = new_file;
    storage.context = &cd_file;
    machine_change_cd(context, &storage);
    return NULL;
}

static void look(void *context, Light *disk, Light *cd)
{
    disk->is_there = machine_look_at_disks(context, false, &disk->uses);
    cd->is_there = machine_look_at_disks(context, true, &cd->uses);
}

static void move_mouse(void *context, int x, int y, int wheel, uint8_t buttons)
{
    machine_move_mouse(context, x, y, wheel, buttons);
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
                      const Options *options)
{
    const char *problem = bios_load(machine, bios->bytes, bios->size, !options->screen,
                                    !options->setup);
    if (options->has_utc_clock) machine->has_local_time = false;
    if (!problem && options->has_network) problem = bios_add_network(machine);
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
    static const WindowActions actions = {
        .draw = draw, .press = press, .move_mouse = move_mouse, .look = look,
        .restart = restart_wanted, .pause = pause_wanted, .change_cd = change_cd,
        .hears_power_button = hears_power_button, .press_power_button = power_button_pressed,
        .close = close_wanted
    };
    if (!window_create(window, machine, &actions)) {
        printf("Can't open a window\n");
        return false;
    }
    printf("The VM has its own window. It takes the keys there. Close it to close the VM.\n");
    return true;
}

// What the PC remembers while it's off. Each path can be NULL.
static bool load_batteries(Machine *machine, const Options *options)
{
    const char *path = options->pc_memory;
    const char *problem = path ? battery_load(path, machine->rtc.memory, RTC_MEMORY_SIZE) : NULL;
    if (!problem && options->uefi_settings) {
        path = options->uefi_settings;
        problem = machine->has_uefi ? battery_load(path, machine->flash.bytes, FLASH_SIZE)
                                    : "this BIOS isn't a UEFI";
    }
    if (problem) printf("Can't use %s: %s\n", path, problem);
    return !problem;
}

static bool add_disk(Machine *machine, DiskFile *file, const char *path)
{
    DiskStorage storage;
    const char *problem = disk_file_open(file, path, &storage);
    if (problem) printf("Can't use %s: %s\n", path, problem);
    else bios_add_disk(machine, &storage);
    return !problem;
}

static bool add_cd(Machine *machine, const char *path)
{
    DiskStorage storage = {0};
    const char *problem = path ? disk_file_open_cd(&cd_file, path, &storage) : NULL;
    if (!problem) problem = bios_add_cd(machine, &storage);
    if (problem) printf("Can't use %s: %s\n", path ? path : "the CD drive", problem);
    return !problem;
}

// "add" is the function of bios.h for this kind of file.
static bool add_file(Machine *machine, const char *path, const File *file,
                     const char *(*add)(Machine *machine, const uint8_t *bytes, size_t size))
{
    const char *problem = add(machine, file->bytes, file->size);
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

static void save_battery(const char *path, const uint8_t *memory, size_t size)
{
    const char *problem = path ? battery_save(path, memory, size) : NULL;
    if (problem) printf("Can't save %s: %s\n", path, problem);
}

static void save_batteries(const Machine *machine, const Options *options)
{
    save_battery(options->pc_memory, machine->rtc.memory, RTC_MEMORY_SIZE);
    save_battery(options->uefi_settings, machine->flash.bytes, FLASH_SIZE);
}

// Runs the guest and says how it ended. Returns the exit code for the program.
static int run(Machine *machine, const HvStart *start, const Options *options)
{
    HvStop last;
    DWORD old_mode = console_use_codes();
    MachineResult result = machine_run(machine, start, &last);
    while (must_restart(machine, result, &last)) {
        save_batteries(machine, options); // not only at the end, in case Windows ends us before it
        bios_restart(machine);
        result = machine_run(machine, NULL, &last);
    }
    save_batteries(machine, options);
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

// The launcher shows this picture with the machine. It isn't bigger than what fits there.
static void save_picture(Machine *machine, VgaPicture *picture, const char *path)
{
    wchar_t wide[1024];
    if (!picture->width || !MultiByteToWideChar(CP_ACP, 0, path, -1, wide, ARRAYSIZE(wide))) return;
    machine_draw(machine, picture); // the window doesn't draw while it's minimized
    if (!picture_save(wide, picture->pixels, picture->width, picture->height, 800, 600)) {
        printf("Can't save the picture %s\n", path);
    }
}

static int show_help(void)
{
    options_show_help();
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

    Options options;
    if (!options_read(argc, argv, &options)) return show_help();

    // Normally C may keep text for a while before it shows it. A prompt would come
    // too late, so turn that off.
    setvbuf(stdout, NULL, _IONBF, 0);

    const char *guest_path = options.bios ? options.bios : options.files[0];
    File guest = {0}, initramfs = {0}, screen = {0}, floppy = {0}, setup = {0};
    if (!read_file(guest_path, &guest)) return 2;
    if (options.files[1] && !read_file(options.files[1], &initramfs)) return 2;
    if (options.screen && !read_file(options.screen, &screen)) return 2;
    if (options.floppy && !read_file(options.floppy, &floppy)) return 2;
    if (options.setup && !read_file(options.setup, &setup)) return 2;
    bool is_linux = !options.bios && linux_is_kernel(guest.bytes, guest.size);

    Machine machine;
    static Keyboard keyboard; // "static" because they're big. They start with zeros
    static Window window;
    DiskFile disks[DISK_CABLES] = {0};
    HvStart start;
    int exit_code = 2;
    size_t memory = options.memory ? (size_t)options.memory * MIB
                  : is_linux || options.bios ? BIG_MEMORY : SMALL_MEMORY;
    window.name = options.name;
    window.has_cd_drive = options.has_cd_drive;
    window.cd_file = options.cd;
    if (!machine_create(&machine, memory, &keyboard, write_char, read_key)) {
        printf("Can't create the VM: %s\n", machine.hv.error);
    } else if (options.bios ? load_bios(&machine, guest_path, &guest, &options)
                         : load_guest(&machine, guest_path, &guest, &initramfs, &start)) {
        // The battery is first, because add_disk writes something in its memory, too.
        bool has_batteries = load_batteries(&machine, &options);
        int added = 0;
        while (has_batteries && added < options.disk_count && add_disk(&machine, &disks[added], options.disks[added])) added++;
        if (!has_batteries || added < options.disk_count) {
            // load_batteries or add_disk said why
        } else if (options.has_cd_drive && !add_cd(&machine, options.cd)) {
            // add_cd said why
        } else if ((options.floppy && !add_file(&machine, options.floppy, &floppy, bios_add_floppy))
                   || (options.setup && !add_file(&machine, options.setup, &setup, bios_add_setup))) {
            // add_file said why
        } else if (options.screen && !add_screen(&machine, &window, options.screen, &screen)) {
            // add_screen said why
        } else if (keyboard_create(&keyboard, &machine, key_pressed, pause_key, close_wanted)) {
            machine.network.shared_port = (uint16_t)options.shared_port;
            exit_code = run(&machine, options.bios ? NULL : &start, &options);
        } else {
            printf("Can't use the keyboard\n");
        }
    }
    window_destroy(&window); // first these two, because their threads use the machine
    keyboard_destroy(&keyboard);
    if (options.picture) save_picture(&machine, &window.picture, options.picture);
    machine_destroy(&machine);
    for (int i = 0; i < DISK_CABLES; i++) disk_file_close(&disks[i]);
    disk_file_close(&cd_file);
    free(guest.bytes);
    free(initramfs.bytes);
    free(screen.bytes);
    free(floppy.bytes);
    free(setup.bytes);
    return exit_code;
}
