#include "battery.h"
#include "devices.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

const char *battery_load(const char *path, uint8_t *memory)
{
    FILE *file = fopen(path, "rb");
    if (!file) return errno == ENOENT ? NULL : "can't open it";
    uint8_t bytes[RTC_MEMORY_SIZE + 1]; // one more, to notice a file that is too big
    size_t size = fread(bytes, 1, sizeof(bytes), file);
    fclose(file);
    // We write over this file later. So refuse any other one, such as a disk.
    if (size != RTC_MEMORY_SIZE) return "this isn't the memory of a PC's clock";
    memcpy(memory, bytes, RTC_MEMORY_SIZE);
    return NULL;
}

const char *battery_save(const char *path, const uint8_t *memory)
{
    FILE *file = fopen(path, "wb");
    if (!file) return "can't write it";
    size_t written = fwrite(memory, 1, RTC_MEMORY_SIZE, file);
    return fclose(file) == 0 && written == RTC_MEMORY_SIZE ? NULL : "can't write it";
}
