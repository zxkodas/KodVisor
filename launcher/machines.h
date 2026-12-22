// The machines that the user has. Each one is a folder with a small text file in it, called
// machine.ini, for example:
//   name = FreeDOS
//   disk = disk.img
//   cd = C:\Discs\games.iso
// A path without a drive starts in the machine's folder.
#ifndef MACHINES_H
#define MACHINES_H

#include <stdbool.h>
#include <windows.h>

#define PATH_ROOM 520 // characters
#define NAME_ROOM 100
#define MACHINE_DISKS 2
#define MACHINES_MAX 64
#define MACHINE_FILE L"machine.ini"
#define LOG_FILE L"vm.log" // where vm.exe prints, in the machine's folder. See start.c
#define USED_ROOM 40

typedef struct {
    wchar_t folder[PATH_ROOM];
    wchar_t name[NAME_ROOM];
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

// Says when that was, for example "Used yesterday", in USED_ROOM characters. "today" is a date on
// the user's clock.
void machine_used_text(FILETIME last_used, const SYSTEMTIME *today, wchar_t *text);

// Makes a full path from "path", which may start in "folder". Returns false if it's too long.
bool machine_full_path(const wchar_t *folder, const wchar_t *path, wchar_t *full);

#endif
