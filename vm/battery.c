#include "battery.h"
#include "devices.h"
#include "flash.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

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

// First a new file, which then takes the place of the old one. If the PC turns off in the middle, or
// its disk is full, the old one is still complete. Half a file would be refused at the next start.
const char *battery_save(const char *path, const uint8_t *memory, size_t size)
{
    char new_path[1024];
    int length = snprintf(new_path, sizeof(new_path), "%s.new", path);
    if (length < 0 || length >= sizeof(new_path)) return "its name is too long";
    HANDLE file = CreateFileA(new_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return "can't write it";
    DWORD written = 0;
    // Without FlushFileBuffers, the new name could reach the disk before the bytes do.
    bool ok = WriteFile(file, memory, (DWORD)size, &written, NULL) && written == size
           && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok && MoveFileExA(new_path, path, MOVEFILE_REPLACE_EXISTING)) return NULL;
    DeleteFileA(new_path);
    return "can't write it";
}
