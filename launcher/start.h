// Starts vm.exe for a machine, and says later how that went.
#ifndef START_H
#define START_H

#include "machines.h"

#define COMMAND_ROOM 32768 // the longest command that Windows takes
#define END_ROOM 600       // characters of an explanation

typedef struct {
    wchar_t vm[PATH_ROOM];     // vm.exe
    wchar_t bios[PATH_ROOM];   // SeaBIOS
    wchar_t screen[PATH_ROOM]; // the program of the graphics card
    wchar_t setup[PATH_ROOM];  // our start screen and setup of the BIOS
    wchar_t uefi[PATH_ROOM];   // instead of the BIOS. Empty if the file is missing
} Programs;

// Looks for them next to our own program, and the BIOS files also in the project's pc folder.
// Returns NULL, or what is missing.
const wchar_t *start_find_programs(Programs *programs);

// Writes the command line, with COMMAND_ROOM characters. Returns false if a path is too long.
bool start_make_command(const SavedMachine *machine, const Programs *programs, wchar_t *command);

// Starts the VM and returns NULL, or says why it can't. Close "process" afterwards.
const wchar_t *start_machine(const SavedMachine *machine, const Programs *programs, HANDLE *process);

// Also knows it if the launcher was closed and opened again meanwhile.
bool start_is_running(const SavedMachine *machine);

// Brings the window of its VM to the front. Returns false if there is none.
bool start_show_window(const SavedMachine *machine);

// Explains why a VM ended with this exit code, with the last lines that it printed.
void start_explain_end(const SavedMachine *machine, DWORD code, wchar_t *text); // END_ROOM

#endif
