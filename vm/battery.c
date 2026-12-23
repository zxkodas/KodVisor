#include "battery.h"
#include "devices.h"
#include "flash.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

const char *battery_load(const char *path, uint8_t *memory, size_t size)
{
    FILE *file = fopen(path, "rb");
    if (!file) return errno == ENOENT ? NULL : "can't open it";
    static uint8_t bytes[FLASH_SIZE + 1]; // one more, to notice a file that is too big
    size_t found = fread(bytes, 1, size + 1, file);
    fclose(file);
    // We write over this file later. So refuse any other one, such as a disk.
    if (found != size) {
        return size == FLASH_SIZE ? "these aren't the settings of a UEFI"
                                  : "this isn't the memory of a PC's clock";
    }
    memcpy(memory, bytes, size);
    return NULL;
}

const char *battery_save(const char *path, const uint8_t *memory, size_t size)
{
    FILE *file = fopen(path, "wb");
    if (!file) return "can't write it";
    size_t written = fwrite(memory, 1, size, file);
    return fclose(file) == 0 && written == size ? NULL : "can't write it";
}
