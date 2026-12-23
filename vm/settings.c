#include "settings.h"

#include <stdlib.h>
#include <string.h>

// The ports.
enum {
    NUMBER = 0,
    DATA = 1
};

// The numbers with a meaning.
enum {
    SIGNATURE = 0, // four letters that say that this device is here
    VERSION = 1,
    MENU = 0x0E, // only OVMF reads this one. SeaBIOS has a file for it
    LIST = 0x19,
    FIRST_FILE = 0x20 // our files have this number and the next ones
};

void settings_destroy(Settings *settings)
{
    for (int i = 0; i < settings->file_count; i++) free(settings->files[i].bytes);
    settings->file_count = 0;
}

// PCs write the lowest byte of a number first, but the list has the highest one first.
static void write_number(uint8_t *to, size_t value, int size)
{
    for (int i = size - 1; i >= 0; i--) {
        to[i] = (uint8_t)value;
        value >>= 8;
    }
}

bool settings_add(Settings *settings, const char *name, const void *bytes, size_t size)
{
    int index = settings->file_count;
    if (index == SETTINGS_MAX_FILES || strlen(name) >= SETTINGS_NAME_SIZE || size == 0) return false;
    uint8_t *copy = malloc(size);
    if (!copy) return false;
    memcpy(copy, bytes, size);
    settings->files[index] = (SettingsFile){copy, size};
    settings->file_count++;

    // The list starts with how many files there are. Each one has its size, its number,
    // 2 bytes without use and its name.
    write_number(settings->list, settings->file_count, 4);
    uint8_t *entry = settings->list + 4 + index * SETTINGS_ENTRY_SIZE;
    write_number(entry, size, 4);
    write_number(entry + 4, FIRST_FILE + index, 2);
    strcpy((char *)entry + 8, name);
    return true;
}

void settings_write(Settings *settings, uint16_t offset, uint32_t value)
{
    if (offset != NUMBER) return; // the files can't be changed
    settings->chosen = (uint16_t)value;
    settings->position = 0;
}

// Finds the file that the guest chose. Its size is 0 if there's none with that number.
static SettingsFile chosen_file(Settings *settings)
{
    static uint8_t signature[] = {'Q', 'E', 'M', 'U'};
    static uint8_t version[] = {1, 0, 0, 0}; // reading from the port is the only way
    static uint8_t yes[] = {1, 0};
    int index = settings->chosen - FIRST_FILE;
    if (index >= 0 && index < settings->file_count) return settings->files[index];
    switch (settings->chosen) {
    case SIGNATURE: return (SettingsFile){signature, sizeof(signature)};
    case VERSION: return (SettingsFile){version, sizeof(version)};
    case MENU: return settings->has_menu ? (SettingsFile){yes, sizeof(yes)} : (SettingsFile){0};
    case LIST: return (SettingsFile){settings->list, sizeof(settings->list)};
    default: return (SettingsFile){0};
    }
}

uint8_t settings_read(Settings *settings, uint16_t offset)
{
    if (offset != DATA) return 0xFF; // can't be read
    SettingsFile file = chosen_file(settings);
    // Zeros follow the end. SeaBIOS counts on that: it reads a 0 for everything that we
    // don't have, such as "how many extra tables are there?".
    return settings->position < file.size ? file.bytes[settings->position++] : 0;
}
