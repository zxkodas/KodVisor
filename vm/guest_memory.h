// Reading the guest's memory. Both network cards use this, so there's only one check to get right.
#ifndef GUEST_MEMORY_H
#define GUEST_MEMORY_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Finds a piece of the guest's memory. The guest chose the address, so it may be wrong.
// Then this returns NULL, instead of letting the guest touch the memory of our program.
static inline uint8_t *guest_memory(uint8_t *memory, size_t memory_size, uint64_t address, size_t size)
{
    if (address > memory_size || size > memory_size - address) return NULL;
    return memory + address;
}

// Numbers in a PC's memory have their small end first, like in our own program.
static inline uint64_t read_number(const uint8_t *from, size_t size)
{
    uint64_t value = 0;
    memcpy(&value, from, size);
    return value;
}

#endif
