// Prepares the PC to start with its BIOS, the program that real PCs have built in. It finds
// the devices, offers simple functions to use them, and starts the system on a disk.
// Ours is SeaBIOS.
#ifndef BIOS_H
#define BIOS_H

#include "machine.h"

// Puts the BIOS in the machine. Afterwards, machine_run starts it if "start" is NULL.
// Returns NULL, or what went wrong.
const char *bios_load(Machine *machine, const uint8_t *bios, size_t size);

#endif
