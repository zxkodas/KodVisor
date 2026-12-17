#include "disk_file.h"

#include <windows.h>
#include <winioctl.h>

// Tells Windows where in the file to read or write. It takes the position in two halves.
static OVERLAPPED position_of(uint64_t sector)
{
    uint64_t position = sector * SECTOR_SIZE;
    return (OVERLAPPED){.Offset = (DWORD)position, .OffsetHigh = (DWORD)(position >> 32)};
}

static bool read_sector(void *context, uint64_t sector, uint8_t *bytes)
{
    OVERLAPPED position = position_of(sector);
    DWORD count = 0;
    return ReadFile(((DiskFile *)context)->handle, bytes, SECTOR_SIZE, &count, &position)
        && count == SECTOR_SIZE;
}

// Windows keeps what we write in memory for some seconds before it's really on the PC's disk.
// That's fast, and nothing is lost if our program ends or crashes. Only a power cut is bad.
static bool write_sector(void *context, uint64_t sector, const uint8_t *bytes)
{
    OVERLAPPED position = position_of(sector);
    DWORD count = 0;
    return WriteFile(((DiskFile *)context)->handle, bytes, SECTOR_SIZE, &count, &position)
        && count == SECTOR_SIZE;
}

const char *disk_file_open(DiskFile *file, const char *path, DiskStorage *storage)
{
    file->handle = NULL;
    HANDLE handle = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (handle == INVALID_HANDLE_VALUE) {
        switch (GetLastError()) {
        case ERROR_SHARING_VIOLATION: return "another program is using it";
        case ERROR_ACCESS_DENIED: return "Windows doesn't let us change it";
        default: return "can't open it";
        }
    }
    LARGE_INTEGER size;
    if (!GetFileSizeEx(handle, &size) || size.QuadPart == 0 || size.QuadPart % SECTOR_SIZE) {
        CloseHandle(handle);
        return "this isn't a disk";
    }
    file->handle = handle;
    *storage = (DiskStorage){
        .sector_count = size.QuadPart / SECTOR_SIZE,
        .context = file, .read = read_sector, .write = write_sector
    };
    return NULL;
}

void disk_file_close(DiskFile *file)
{
    if (file->handle) CloseHandle(file->handle);
    file->handle = NULL;
}

const char *disk_file_create(const char *path, uint64_t size)
{
    HANDLE handle = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (handle == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_FILE_EXISTS ? "that file already exists" : "can't create it";
    }
    // A "sparse" file has holes: Windows remembers where the zeros are instead of keeping them.
    // Some USB sticks can't do that. Then the file just takes all its space now.
    DWORD unused;
    DeviceIoControl(handle, FSCTL_SET_SPARSE, NULL, 0, NULL, 0, &unused, NULL);
    LARGE_INTEGER end = {.QuadPart = (LONGLONG)size};
    bool worked = SetFilePointerEx(handle, end, NULL, FILE_BEGIN) && SetEndOfFile(handle);
    CloseHandle(handle);
    if (worked) return NULL;
    DeleteFileA(path); // it's ours, and only half made
    return "there's no room for it";
}
