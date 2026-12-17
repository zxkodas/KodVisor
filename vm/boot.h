// Prepares the guest's memory so that its CPU can start in 64-bit mode.
#ifndef BOOT_H
#define BOOT_H

#include "hypervisor.h"

#define BOOT_GUEST_ADDRESS 0x100000 // guests are loaded at 1 MiB, above the old PC area
#define BOOT_PAGE_SIZE 0x200000     // we give out memory in pages of 2 MiB
#define BOOT_MAX_MEMORY 0x40000000  // 1 GiB, all that one page directory can describe

// Writes the tables into guest memory and says where they are.
// memory_size must be a multiple of BOOT_PAGE_SIZE, and at most BOOT_MAX_MEMORY.
HvStart boot_prepare(uint8_t *memory, size_t memory_size);

#endif
