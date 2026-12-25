#include "bios.h"
#include "acpi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define END_OF_4_GIB 0x100000000ull
#define END_OF_1_MIB 0x100000
#define LOW_COPY_SIZE 0x20000 // 128 KiB, from 0xE0000
#define MAX_SIZE 0x1000000    // 16 MiB
#define PAGE_SIZE 0x1000      // the VM gets memory in pieces of this size

#define MAP_IS_RAM 1

// Where SeaBIOS looks, in the memory of the RTC, for how to number the cylinders and heads of
// a disk. It has 2 bits for each of 4 disks. 1 is the way that all newer PCs use, so disks from
// other PCs and VMs work here.
#define RTC_DISK_NUMBERS 0x39
#define MODERN_NUMBERS 0x55 // 01 01 01 01

// Tells SeaBIOS what it can't find out alone. The names are SeaBIOS's.
static bool add_settings(Machine *machine, bool uses_terminal, bool has_menu)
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
    uint8_t menu = has_menu;

    // OVMF, our UEFI, always gets 2 seconds for its logo, and Esc opens its menu. It doesn't know our
    // own start screen.
    settings->has_menu = machine->has_uefi;
    uint16_t logo_time = 2000;
    if (machine->has_uefi && !settings_add(settings, "etc/boot-menu-wait", &logo_time, sizeof(logo_time))) {
        return false;
    }

    // Without a disk, wait forever instead of trying again every minute.
    uint32_t never = UINT32_MAX;

    return settings_add(settings, "etc/e820", map, sizeof(map))
        && settings_add(settings, "etc/show-boot-menu", &menu, sizeof(menu))
        && settings_add(settings, "etc/boot-fail-wait", &never, sizeof(never))
        && acpi_add_tables(settings, machine->has_uefi);
}

// The end of the BIOS is also in the first 1 MiB, because 16-bit programs can't reach more. On a
// real PC, these 128 KiB lead to the ROM. SeaBIOS then copies all of itself to normal memory,
// after it has unlocked that memory with the PAM bytes of the host bridge. It keeps its variables
// between its code there. In our PC this memory is always normal RAM: the PAM bytes change
// nothing, and the guest can always write there. SeaBIOS doesn't mind.
static void copy_to_low_memory(Machine *machine)
{
    const Hypervisor *hv = &machine->hv;
    memcpy(hv->memory + END_OF_1_MIB - LOW_COPY_SIZE, hv->rom + hv->rom_size - LOW_COPY_SIZE,
           LOW_COPY_SIZE);
}

// A UEFI is also a BIOS for our PC: it's in the same chip, and starts at the same place. It's made of
// "volumes", and each one has this mark at its position 0x28.
static bool is_uefi(const uint8_t *bios, size_t size)
{
    return size >= 0x2C && memcmp(bios + 0x28, "_FVH", 4) == 0;
}

// The chip with the UEFI also has its settings, before the program.
static bool add_uefi(Machine *machine, const uint8_t *uefi, size_t size)
{
    size_t whole = FLASH_SIZE + size;
    uint8_t *chip = malloc(whole);
    if (!chip) {
        snprintf(machine->hv.error, sizeof(machine->hv.error), "there's no memory for it");
        return false;
    }
    flash_format(chip);
    memcpy(chip + FLASH_SIZE, uefi, size);
    bool added = hv_add_rom(&machine->hv, END_OF_4_GIB - whole, chip, whole);
    free(chip);
    flash_init(&machine->flash, machine->hv.rom);
    machine->has_uefi = true;
    machine->hv.has_lapic = true;
    return added;
}

const char *bios_load(Machine *machine, const uint8_t *bios, size_t size, bool uses_terminal,
                      bool has_menu)
{
    if (size < LOW_COPY_SIZE || size > MAX_SIZE || size % PAGE_SIZE != 0) {
        return "this isn't a BIOS";
    }
    // The BIOS is in two places, as in a real PC. The whole of it is in the ROM, at the end
    // of 4 GiB, where the CPU starts.
    bool added = is_uefi(bios, size) ? add_uefi(machine, bios, size)
                                     : hv_add_rom(&machine->hv, END_OF_4_GIB - size, bios, size);
    if (!added) return machine->hv.error;
    copy_to_low_memory(machine);
    if (!add_settings(machine, uses_terminal, has_menu)) return "there's no room for its settings";
    machine->ide_function = pci_add_chipset(&machine->pci);
    // The UEFI is much faster with AHCI: with the old ports, it waits 10 ms after every 32 KB. A BIOS
    // PC keeps the old ports, because Windows XP and older systems have no driver for AHCI.
    if (machine->has_uefi) machine->ahci_function = pci_add_ahci(&machine->pci, AHCI_SIZE);
    machine->power_function = pci_add_power(&machine->pci);
    machine->has_bios = true;
    machine->has_local_time = true; // DOS and Windows expect that. Linux prefers UTC
    return NULL;
}

// A program for a PCI card has a small table that says for which one. Ours is the "standard VGA"
// of QEMU and Bochs. Its position is at 0x18, and it starts with "PCIR". The numbers of the maker
// and the device come after that.
static bool is_for_our_card(const uint8_t *program, size_t size)
{
    if (size < 0x1A) return false;
    size_t at = program[0x18] | program[0x19] << 8;
    if (at + 8 > size || memcmp(program + at, "PCIR", 4) != 0) return false;
    uint16_t vendor = program[at + 4] | program[at + 5] << 8;
    uint16_t device = program[at + 6] | program[at + 7] << 8;
    return vendor == PCI_VGA_VENDOR && device == PCI_VGA_DEVICE;
}

const char *bios_add_network(Machine *machine)
{
    machine->network_function = pci_add_network(&machine->pci, INTEL_CARD_VENDOR, INTEL_CARD_DEVICE,
                                                INTEL_CARD_REVISION, INTEL_CARD_SIZE,
                                                INTEL_CARD_PORT_COUNT);
    return machine->network_function ? NULL : "there's no room on the PCI bus";
}

// The BIOS recognizes the programs that it can start by these two bytes.
static bool is_program(const uint8_t *program, size_t size)
{
    return size >= 2 && program[0] == 0x55 && program[1] == 0xAA;
}

const char *bios_add_screen(Machine *machine, const uint8_t *program, size_t size)
{
    if (!is_program(program, size)) return "this isn't the program of a graphics card";
    if (!is_for_our_card(program, size)) return "this is the program of another graphics card";
    if (!hv_remove_memory(&machine->hv, VGA_ADDRESS, VGA_SIZE)
        || !hv_add_memory(&machine->hv, VGA_PIXELS_SIZE)) {
        return machine->hv.error;
    }
    machine->vga.pixels = machine->hv.extra;
    machine->vga_function = pci_add_vga(&machine->pci, VGA_PIXELS_SIZE);
    // SeaBIOS starts the program of a PCI device from a file with its numbers in the name. The
    // program then asks the bus where the BIOS put the pixels.
    if (!settings_add(&machine->settings, "pci1234,1111.rom", program, size)) {
        return "there's no room for its settings";
    }
    machine->has_screen = true;
    return NULL;
}

const char *bios_add_setup(Machine *machine, const uint8_t *program, size_t size)
{
    if (!is_program(program, size)) return "this isn't a program for the BIOS";
    // SeaBIOS starts every file whose name begins with "genroms/", after those of the cards.
    if (!settings_add(&machine->settings, "genroms/setup.rom", program, size)) {
        return "there's no room for its settings";
    }
    return NULL;
}

const char *bios_add_floppy(Machine *machine, const uint8_t *bytes, size_t size)
{
    // The BIOS only knows the kinds of floppy disks that PCs have had, and it tells them apart by
    // their size, in KiB. It would silently ignore another file.
    static const size_t sizes[] = {160, 180, 320, 360, 720, 1200, 1440, 2880};
    bool is_floppy = false;
    for (int i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) is_floppy |= size == sizes[i] * 1024;
    if (!is_floppy) return "this isn't a floppy disk";
    // SeaBIOS copies a file that starts with "floppyimg/" to the end of the RAM. When a system
    // asks the BIOS for a piece of the floppy disk, it gets it from there. So we don't need a
    // floppy drive, which was a slow and complicated device.
    if (!settings_add(&machine->settings, "floppyimg/floppy.img", bytes, size)) {
        return "there's no room for its settings";
    }
    return NULL;
}

void bios_add_disk(Machine *machine, const DiskStorage *storage)
{
    if (machine->ahci_function) {
        int port = 0;
        while (machine->ahci.ports[port].disk.storage.sector_count) port++; // the first empty one
        ahci_connect(&machine->ahci, port, storage);
        return;
    }
    Disk *disk = machine->disks;
    while (disk->storage.sector_count) disk++; // the first cable that is empty
    disk_init(disk, storage);
    rtc_write(&machine->rtc, 0, RTC_DISK_NUMBERS); // choose the position
    rtc_write(&machine->rtc, 1, MODERN_NUMBERS);
}

const char *bios_add_cd(Machine *machine, const DiskStorage *storage)
{
    Disk *cd = &machine->disks[DISK_CABLES - 1];
    if (cd->storage.sector_count) return "the second cable has a disk already";
    disk_init_cd(cd, storage);
    return NULL;
}

void bios_restart(Machine *machine)
{
    machine_reset(machine);
    if (machine->has_uefi) {
        flash_init(&machine->flash, machine->hv.rom); // its bytes stay
        hv_hide_rom(&machine->hv, 0);
    }
    copy_to_low_memory(machine); // a new one, because the old variables say "already started"
}
