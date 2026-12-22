// Removes a machine: its folder goes to the recycle bin.
#ifndef REMOVE_H
#define REMOVE_H

#include "machines.h"

#define REMOVE_ROOM 3000 // characters

// Says which files go and which stay, in REMOVE_ROOM characters.
void remove_describe(const SavedMachine *machine, wchar_t *text);

// Files outside the machine's folder stay. Returns NULL, or why it didn't work.
const wchar_t *remove_machine(HWND window, const SavedMachine *machine);

#endif
