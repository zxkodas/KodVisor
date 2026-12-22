// Reads the real keyboard, or the text that another program sends us. It has its own
// thread, because reading means waiting until someone presses a key.
#ifndef KEYBOARD_H
#define KEYBOARD_H

#include <stdbool.h>

// How many characters can wait for the guest. It's a lot, so you can paste long texts.
#define KEYBOARD_ROOM 65536 // must be a power of 2, because the counters below overflow

typedef struct {
    void *context; // passed to the functions
    void (*pressed)(void *context);
    void (*pause)(void *context);
    void (*close)(void *context);
    // Characters travel from the keyboard's thread to the main one through this ring
    // buffer. Each thread changes only its own counter, so they don't disturb each other.
    char text[KEYBOARD_ROOM];
    volatile unsigned long added; // how many were ever put in
    volatile unsigned long taken; // how many were ever taken out
    bool is_console; // a real keyboard, not a file or another program
    // These belong to Windows.
    void *input;
    void *has_room; // signals that the guest took a character
    void *quit;
    void *thread;
} Keyboard;

// These functions are called from the keyboard's thread: "pressed" when there is a key to take,
// "pause" when the user presses Ctrl+Alt+P, and "close" with Ctrl+Alt+C, to close the VM.
bool keyboard_create(Keyboard *keyboard, void *context, void (*pressed)(void *context),
                     void (*pause)(void *context), void (*close)(void *context));
void keyboard_destroy(Keyboard *keyboard);

// Returns false if there is no key.
bool keyboard_take(Keyboard *keyboard, char *key);

#endif
