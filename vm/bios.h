// Prepares the PC to start with its BIOS, the program that real PCs have built in. It finds
// the devices, offers simple functions to use them, and starts the system on a disk.
// Ours is SeaBIOS. It can also be OVMF, a UEFI: the newer kind of BIOS.
#ifndef BIOS_H
#define BIOS_H

#include "machine.h"

// Puts the BIOS in the machine. Afterwards, machine_run starts it if "start" is NULL.
// "uses_terminal" says whether it shows its text on the serial port, and takes keys from there.
// "has_menu" says whether it offers its menu to choose a disk, with the Esc key.
// Returns NULL, or what went wrong.
const char *bios_load(Machine *machine, const uint8_t *bios, size_t size, bool uses_terminal,
                      bool has_menu);

// Adds a screen. Each graphics card has its own program, and the BIOS uses it to show text.
// "program" is the one for ours. Call this after bios_load. It returns the same as that.
const char *bios_add_screen(Machine *machine, const uint8_t *program, size_t size);

// Adds our own start screen and setup, which the BIOS starts before it looks for a system. "program" is
// setup.rom, from the folder "setup". It needs a screen. It returns the same as bios_load.
const char *bios_add_setup(Machine *machine, const uint8_t *program, size_t size);

// Adds a floppy disk, which the BIOS keeps in the guest's memory. The guest can write on it, but
// the changes are gone when the PC restarts. If there is one, the BIOS starts the system on it,
// and not the one on a hard disk. It returns the same as bios_load.
const char *bios_add_floppy(Machine *machine, const uint8_t *bytes, size_t size);

// Adds a hard disk. There's room for DISK_CABLES of them. The BIOS starts the system that is on
// the first one. With a UEFI, it goes on the AHCI controller, and otherwise on an IDE cable.
void bios_add_disk(Machine *machine, const DiskStorage *storage);

// Adds a CD drive, with a disc in it. It goes on the second cable, so a hard disk can only be on
// the first. The BIOS starts from the CD if there's no hard disk with a system. Returns NULL, or
// what went wrong.
const char *bios_add_cd(Machine *machine, const DiskStorage *storage);

// Adds Intel's network card, which reaches the internet through this PC. It returns the same as
// bios_load.
const char *bios_add_network(Machine *machine);

// What the restart button of a PC does. Afterwards, machine_run starts the BIOS again.
void bios_restart(Machine *machine);

#endif
