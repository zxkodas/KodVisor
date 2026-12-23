// The command line of vm.exe: which guest to start, and which parts the PC has.
#ifndef OPTIONS_H
#define OPTIONS_H

#include "disk.h"

#include <stdbool.h>

#define MEMORY_MIN 64 // in MB
#define MEMORY_MAX 2048

// Everything that isn't on the command line is NULL or 0.
typedef struct {
    const char *bios, *screen, *setup, *floppy, *cd, *picture, *pc_memory, *uefi_settings;
    const char *disks[DISK_CABLES];
    int disk_count;
    bool has_cd_drive; // "cd" is NULL if it's empty
    const char *name; // of the machine, for the title of the window
    int memory;       // in MB
    int shared_port;
    bool has_utc_clock; // the PC's clock shows UTC, as Linux wants it, and not the local time
    bool has_network; // for a PC with a BIOS. Without one, the guest always has it
    const char *files[2]; // without a BIOS: the guest, and maybe the initramfs
    int file_count;
} Options;

// The texts are parts of "argv", not copies. Returns false if the command makes no sense.
bool options_read(int argc, char **argv, Options *options);

void options_show_help(void);

#endif
