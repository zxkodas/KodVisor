// The keyboard, before any system starts.
#ifndef KEYS_H
#define KEYS_H

// Scan codes.
#define KEY_ESC 0x01
#define KEY_ENTER 0x1C
#define KEY_F2 0x3C
#define KEY_UP 0x48
#define KEY_LEFT 0x4B
#define KEY_RIGHT 0x4D
#define KEY_DOWN 0x50

// Returns the scan code of the next key. If there's none, it sleeps for a moment and returns 0.
int keys_take(void);

// Waits until no more keys come for a moment, and forgets them. Many people press Esc several times
// while a PC starts, and the second one would close what the first one opened.
void keys_forget(void);

#endif
