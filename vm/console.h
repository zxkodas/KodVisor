// The terminal in which vm.exe runs.
#ifndef CONSOLE_H
#define CONSOLE_H

// Makes it obey the codes that Linux prints. Returns the old setting, or 0 if there's no terminal
// or it can't.
unsigned long console_use_codes(void);

// Shows one character from the guest. If the output goes to a file, such as the launcher's vm.log,
// it stops after 10 MB. Otherwise a guest that prints all the time would fill the PC's disk.
void console_print(char c);

// Cleans up after the guest. "old_mode" is what the other function returned.
void console_restore(unsigned long old_mode);

#endif
