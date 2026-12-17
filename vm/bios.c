#include "bios.h"

#include <string.h>

#define END_OF_4_GIB 0x100000000ull
#define END_OF_1_MIB 0x100000
#define LOW_COPY_SIZE 0x40000 // 256 KiB, from 0xC0000
#define MAX_SIZE 0x1000000    // 16 MiB
#define PAGE_SIZE 0x1000      // the VM gets memory in pieces of this size

#define MAP_IS_RAM 1

// Where SeaBIOS looks, in the memory of the RTC, for how to number the cylinders and heads of
// a disk. It has 2 bits for each of 4 disks. 1 is the way that all newer PCs use, so disks from
// other PCs and VMs work here.
#define RTC_DISK_NUMBERS 0x39
#define MODERN_NUMBERS 0x55 // 01 01 01 01

// Tells SeaBIOS what it can't find out alone. The names are SeaBIOS's.
static bool add_settings(Machine *machine, bool uses_terminal)
{
    Settings *settings = &machine->settings;

    // The memory map, a list of pieces of memory. Ours has one: all the RAM, from address 0.
    // Each piece has an address and a size of 8 bytes, and a type of 4 bytes.
    uint8_t map[20] = {0};
    uint64_t size = machine->hv.memory_size;
    uint32_t type = MAP_IS_RAM;
    memcpy(map + 8, &size, sizeof(size));
    memcpy(map + 16, &type, sizeof(type));

    // Without a screen, SeaBIOS can use the serial port for its text and keys. With one, it
    // doesn't, as on a real PC. Then the port is free for the programs of the guest.
    uint16_t text_port = SERIAL_PORT;
    if (uses_terminal && !settings_add(settings, "etc/sercon-port", &text_port, sizeof(text_port))) {
        return false;
    }

    // Offer the menu that asks which disk to start. It waits 2.5 seconds for the Esc key.
    uint8_t yes = 1;

    // Without a disk, wait forever instead of trying again every minute.
    uint32_t never = UINT32_MAX;

    return settings_add(settings, "etc/e820", map, sizeof(map))
        && settings_add(settings, "etc/show-boot-menu", &yes, sizeof(yes))
        && settings_add(settings, "etc/boot-fail-wait", &never, sizeof(never));
}

// The end of the BIOS is also in the first 1 MiB, because 16-bit programs can't reach more. That
// copy is in normal memory: SeaBIOS keeps its variables between its code. On a real PC it first
// has to unlock that memory.
static void copy_to_low_memory(Machine *machine)
{
    const Hypervisor *hv = &machine->hv;
    memcpy(hv->memory + END_OF_1_MIB - LOW_COPY_SIZE, hv->rom + hv->rom_size - LOW_COPY_SIZE,
           LOW_COPY_SIZE);
}

const char *bios_load(Machine *machine, const uint8_t *bios, size_t size, bool uses_terminal)
{
    if (size < LOW_COPY_SIZE || size > MAX_SIZE || size % PAGE_SIZE != 0) {
        return "this isn't a BIOS";
    }
    // The BIOS is in two places, as in a real PC. The whole of it is in the ROM, at the end
    // of 4 GiB, where the CPU starts.
    if (!hv_add_rom(&machine->hv, END_OF_4_GIB - size, bios, size)) return machine->hv.error;
    copy_to_low_memory(machine);
    if (!add_settings(machine, uses_terminal)) return "there's no room for its settings";
    machine->has_bios = true;
    machine->has_local_time = true; // DOS and Windows expect that. Linux prefers UTC
    return NULL;
}

const char *bios_add_screen(Machine *machine, const uint8_t *program, size_t size)
{
    // The BIOS recognizes the programs of cards by these two bytes, too.
    if (size < 2 || program[0] != 0x55 || program[1] != 0xAA) {
        return "this isn't the program of a graphics card";
    }
    if (!hv_remove_memory(&machine->hv, VGA_ADDRESS, VGA_SIZE)) return machine->hv.error;
    // SeaBIOS copies every file that starts with "vgaroms/" to low memory, and starts it.
    if (!settings_add(&machine->settings, "vgaroms/vgabios.bin", program, size)) {
        return "there's no room for its settings";
    }
    machine->has_screen = true;
    return NULL;
}

void bios_add_disk(Machine *machine, const DiskStorage *storage)
{
    Disk *disk = machine->disks;
    while (disk->storage.sector_count) disk++; // the first cable that is empty
    disk_init(disk, storage);
    rtc_write(&machine->rtc, 0, RTC_DISK_NUMBERS); // choose the position
    rtc_write(&machine->rtc, 1, MODERN_NUMBERS);
}

void bios_restart(Machine *machine)
{
    machine_reset(machine);
    copy_to_low_memory(machine); // a new one, because the old variables say "already started"
}
