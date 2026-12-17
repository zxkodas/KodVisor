// Reads the real keyboard, or the text that another program sends us. It has its own
// thread, because reading means waiting until someone presses a key.
#ifndef KEYBOARD_H
#define KEYBOARD_H

#include <stdbool.h>

typedef struct {
    void *context; // passed to pressed
    void (*pressed)(void *context);
    // One key at a time travels from the keyboard's thread to the main one.
    // It's a number so that -1 can mean "no key".
    volatile long key;
    bool is_console; // a real keyboard, not a file or another program
    // These belong to Windows.
    void *input;
    void *taken; // signals that "key" is free again
    void *quit;
    void *thread;
} Keyboard;

// "pressed" is called from the keyboard's thread when there is a key to take.
bool keyboard_create(Keyboard *keyboard, void *context, void (*pressed)(void *context));
void keyboard_destroy(Keyboard *keyboard);

// Returns false if there is no key.
bool keyboard_take(Keyboard *keyboard, char *key);

#endif
