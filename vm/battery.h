// The battery of the PC. It keeps the memory of the RTC while the PC is off, and the BIOS saves its
// settings there. For us, the battery is a small file.
#ifndef BATTERY_H
#define BATTERY_H

#include <stdint.h>

// Reads the file into "memory", which has RTC_MEMORY_SIZE bytes. A file that doesn't exist is a new
// battery, and changes nothing. Returns NULL, or what went wrong.
const char *battery_load(const char *path, uint8_t *memory);

// Writes the file. It returns the same.
const char *battery_save(const char *path, const uint8_t *memory);

#endif
