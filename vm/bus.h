// The bus: the wires between the CPU and the devices. When the guest uses a port or an address
// that isn't memory, this finds the device that it belongs to.
#ifndef BUS_H
#define BUS_H

#include "machine.h"

// The hypervisor calls these two. "context" is the Machine.
uint32_t bus_use_port(void *context, uint16_t port, uint8_t size, bool is_write, uint32_t written);
bool bus_use_address(void *context, uint64_t address, uint8_t size, bool is_write, uint64_t *value);

// Call after the guest or a restart changed a PCI table. Moves the graphics card's pixels to
// where its table says.
void bus_pci_changed(Machine *machine);

// Passes the calls of the PCI devices on to the PIC. The main loop does it before the guest runs.
void bus_update_pci_calls(Machine *machine);

// Two threads use the graphics card and the keyboard chip: the main one, and the window's.
// Whoever uses them takes the lock first. Then the other one waits until it's free again.
void bus_lock(Machine *machine);
void bus_unlock(Machine *machine);

// The same for the disks. It's another lock, so a slow disk doesn't stop the window's picture.
void bus_lock_disks(Machine *machine);
void bus_unlock_disks(Machine *machine);

#endif
