// The settings device: how the BIOS learns what kind of PC it's in. Real PCs don't have it.
// QEMU, another VM program, invented it with the name "fw_cfg", and SeaBIOS knows it.
// It's like a shelf with small files. The guest writes a number to the first port, and then
// reads that file from the second port, one byte at a time.
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SETTINGS_PORT 0x510
#define SETTINGS_PORT_COUNT 2

#define SETTINGS_MAX_FILES 16
#define SETTINGS_ENTRY_SIZE 64 // of each file in the list of files
#define SETTINGS_NAME_SIZE 56  // with the 0 at the end

typedef struct {
    uint8_t *bytes;
    size_t size;
} SettingsFile;

// It has to start with zeros.
typedef struct {
    SettingsFile files[SETTINGS_MAX_FILES];
    int file_count;
    uint8_t list[4 + SETTINGS_MAX_FILES * SETTINGS_ENTRY_SIZE]; // as the guest sees it
    bool has_menu; // a UEFI shows its logo for a moment, and Esc opens its menu
    uint16_t chosen; // the number of the file that the guest is reading
    size_t position; // the next byte in it
} Settings;

void settings_destroy(Settings *settings);

// Adds a file with a copy of these bytes. Returns false if there's no room.
bool settings_add(Settings *settings, const char *name, const void *bytes, size_t size);

// "offset" is the port minus SETTINGS_PORT.
void settings_write(Settings *settings, uint16_t offset, uint32_t value);
uint8_t settings_read(Settings *settings, uint16_t offset);

#endif
