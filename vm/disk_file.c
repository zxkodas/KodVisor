#include "disk_file.h"

#include <windows.h>
#include <winioctl.h>

// Tells Windows where in the file to read or write. It takes the position in two halves.
static OVERLAPPED position_of(uint64_t sector)
{
    uint64_t position = sector * SECTOR_SIZE;
    return (OVERLAPPED){.Offset = (DWORD)position, .OffsetHigh = (DWORD)(position >> 32)};
}

static bool read_sectors(void *context, uint64_t sector, uint32_t count, uint8_t *bytes)
{
    OVERLAPPED position = position_of(sector);
    DWORD size = count * SECTOR_SIZE, moved = 0;
    return ReadFile(((DiskFile *)context)->handle, bytes, size, &moved, &position)
        && moved == size;
}

// Windows keeps what we write in memory for some seconds before it's really on the PC's disk.
// That's fast, and nothing is lost if our program ends or crashes. Only a power cut is bad, and
// guests ask for "flush" when something must survive that.
static bool write_sectors(void *context, uint64_t sector, uint32_t count, const uint8_t *bytes)
{
    OVERLAPPED position = position_of(sector);
    DWORD size = count * SECTOR_SIZE, moved = 0;
    return WriteFile(((DiskFile *)context)->handle, bytes, size, &moved, &position)
        && moved == size;
}

static bool flush(void *context)
{
    return FlushFileBuffers(((DiskFile *)context)->handle) != 0;
}

// A CD never changes, so its file can be shared with other programs, and can be read-only.
static bool refuse_write(void *context, uint64_t sector, uint32_t count, const uint8_t *bytes)
{
    (void)context, (void)sector, (void)count, (void)bytes;
    return false;
}

static const char *open_file(DiskFile *file, const char *path, DiskStorage *storage, bool is_cd)
{
    file->handle = NULL;
    HANDLE handle = CreateFileA(path, is_cd ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (handle == INVALID_HANDLE_VALUE) {
        switch (GetLastError()) {
        case ERROR_SHARING_VIOLATION: return "another program is using it";
        case ERROR_ACCESS_DENIED: return "Windows doesn't let us change it";
        default: return "can't open it";
        }
    }
    LARGE_INTEGER size;
    // A CD has blocks of 2048 bytes, and a file that ends in the middle of one is damaged.
    LONGLONG unit = is_cd ? 2048 : SECTOR_SIZE;
    if (!GetFileSizeEx(handle, &size) || size.QuadPart == 0 || size.QuadPart % unit) {
        CloseHandle(handle);
        return is_cd ? "this isn't a CD image" : "this isn't a disk";
    }
    file->handle = handle;
    *storage = (DiskStorage){
        .sector_count = size.QuadPart / SECTOR_SIZE,
        .context = file, .read = read_sectors, .write = is_cd ? refuse_write : write_sectors,
        .flush = flush
    };
    return NULL;
}

const char *disk_file_open(DiskFile *file, const char *path, DiskStorage *storage)
{
    return open_file(file, path, storage, false);
}

const char *disk_file_open_cd(DiskFile *file, const char *path, DiskStorage *storage)
{
    return open_file(file, path, storage, true);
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
