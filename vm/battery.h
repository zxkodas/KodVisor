// What the PC remembers while it's off. The memory of the RTC has a battery, and the BIOS saves its
// settings there. A UEFI has a flash chip for that. For us, each of them is a small file.
#ifndef BATTERY_H
#define BATTERY_H

#include <stddef.h>
#include <stdint.h>

// Reads the file into "memory", which has RTC_MEMORY_SIZE or FLASH_SIZE bytes. A file that doesn't
// exist means a new PC, and changes nothing. Returns NULL, or what went wrong.
const char *battery_load(const char *path, uint8_t *memory, size_t size);

// Writes the file. It returns the same.
const char *battery_save(const char *path, const uint8_t *memory, size_t size);

#endif
