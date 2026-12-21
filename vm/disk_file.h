// Keeps the sectors of a disk in a file of Windows: sector 0 is its first 512 bytes, sector 1
// the next 512, and so on. Other programs call such a file a "raw disk image".
#ifndef DISK_FILE_H
#define DISK_FILE_H

#include "disk.h"

typedef struct {
    void *handle; // what Windows gave us for the open file, or NULL
} DiskFile;

// Opens the file and fills in "storage". While it's open, no other program can change it.
// Two VMs that write on the same disk would destroy its contents.
// Returns NULL, or what went wrong.
const char *disk_file_open(DiskFile *file, const char *path, DiskStorage *storage);
// The same for a CD image, a file with the contents of a CD, which is often called an ISO. The
// file is only read, and the guest can't change it.
const char *disk_file_open_cd(DiskFile *file, const char *path, DiskStorage *storage);
void disk_file_close(DiskFile *file); // also works if it was never open

// Makes a file for a new disk, full of zeros. Windows only uses space for the parts that the
// guest writes. Never replaces a file that exists. Returns NULL, or what went wrong.
const char *disk_file_create(const char *path, uint64_t size);

#endif
