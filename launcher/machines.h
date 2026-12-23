// The machines that the user has. Each one is a folder with a small text file in it, called
// machine.ini, for example:
//   name = FreeDOS
//   memory = 512
//   disk = disk.img
//   cd = C:\Discs\games.iso
//   network = nat
//   clock = utc
//   firmware = uefi
// A path without a drive starts in the machine's folder.
#ifndef MACHINES_H
#define MACHINES_H

#include "../vm/options.h" // MEMORY_MIN

#include <stdbool.h>
#include <windows.h>

#define PATH_ROOM 520 // characters
#define NAME_ROOM 100
#define MACHINE_DISKS 2
#define MACHINES_MAX 64
#define MACHINE_FILE L"machine.ini"
#define LOG_FILE L"vm.log" // where vm.exe prints, in the machine's folder. See start.c
#define PICTURE_FILE L"screen.png" // its last screen, from vm.exe
#define MEMORY_FILE L"bios-settings.bin" // what the user saves in the setup of its BIOS
#define UEFI_FILE L"uefi-settings.bin"   // and what its UEFI remembers
#define USED_ROOM 40
#define MEMORY_NORMAL 256 // in MB, if the file doesn't say it. The limits are those of vm.exe

typedef struct {
    wchar_t folder[PATH_ROOM];
    wchar_t name[NAME_ROOM];
    int memory; // in MB, or 0 if the file doesn't say it
    bool has_utc_clock; // as Linux wants it. Windows and DOS want this PC's time
    bool has_uefi; // it starts with a UEFI, the newer kind of BIOS
    bool has_network; // it can reach the internet, through this PC
    // As they are in the file. Empty if the machine doesn't have it.
    wchar_t disks[MACHINE_DISKS][PATH_ROOM];
    wchar_t cd[PATH_ROOM];
    wchar_t floppy[PATH_ROOM];
    FILETIME last_used; // the date of its vm.log, or 0 if it never started
    const wchar_t *problem; // why it can't start, or NULL
} SavedMachine;

// Where the machines are: KodVisor in the user's folder, or KODVISOR_HOME if that is set.
bool machines_find_home(wchar_t *home); // with PATH_ROOM characters

// Reads the machine in this folder. Returns false if there is none. If its file has a mistake,
// it returns true and sets "problem".
bool machine_read(const wchar_t *folder, SavedMachine *machine);

// Writes the file of the machine. The folder must exist. Returns false if it can't, and then an
// older file stays as it was.
bool machine_write(const SavedMachine *machine);

// Reads all of them, and returns how many there are. The last used one is the first. Those that
// never started come at the end, in the order of their names.
int machines_list(const wchar_t *home, SavedMachine *list, int room);

// Reads a whole number. Returns false if it isn't between these two.
bool machine_read_number(const wchar_t *text, int min, int max, int *number);

// Makes a new folder for a machine with this name, and writes its path to "folder". The folder's
// name can be a bit different, because Windows doesn't allow all letters there, or because there
// is one already. Returns false if it can't.
bool machine_make_folder(const wchar_t *home, const wchar_t *name, wchar_t *folder);

// Says when that was, for example "Used yesterday", in USED_ROOM characters. "today" is a date on
// the user's clock.
void machine_used_text(FILETIME last_used, const SYSTEMTIME *today, wchar_t *text);

// "C:\file" and "\\server\file", but not "file", which starts in the machine's folder.
bool machine_path_is_full(const wchar_t *path);

// Makes a full path from "path", which may start in "folder". Returns false if it's too long.
bool machine_full_path(const wchar_t *folder, const wchar_t *path, wchar_t *full);

#endif
