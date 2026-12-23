#include "console.h"

#include <stdio.h>
#include <windows.h>

// Linux changes colors and moves the cursor with codes between the text. The console only
// obeys them if we ask. Returns the old setting, or 0 if there is no console or it can't.
unsigned long console_use_codes(void)
{
    HANDLE console = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode;
    if (!GetConsoleMode(console, &mode)) return 0;
    return SetConsoleMode(console, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) ? mode : 0;
}

// The guest may have ended in the middle of something, such as a red text. These codes
// clean up:
// ESC 7       remember where the cursor is, because the next code moves it
// ESC[?1049l  leave the second screen, which programs like vi use
// ESC[!p      normal colors and a visible cursor
void console_restore(unsigned long old_mode)
{
    if (!old_mode) return;
    fputs("\x1b" "7\x1b[?1049l\x1b[!p", stdout);
    SetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), old_mode);
}
