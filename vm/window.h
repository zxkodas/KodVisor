// A window of Windows that shows the guest's screen. It has its own thread, because it has to
// answer the user even while the guest works.
#ifndef WINDOW_H
#define WINDOW_H

#include "vga.h"

#include <stdbool.h>

#define WINDOW_CLASS L"VM screen" // what Windows calls this kind of window. The tests use it

typedef struct {
    void *context; // passed to the functions
    bool (*draw)(void *context, VgaPicture *picture);
    void (*close)(void *context);
    VgaPicture picture; // what the window shows
    // These belong to Windows.
    void *handle; // the window itself
    void *ready;  // signals that the window exists, or that it failed
    void *thread;
} Window;

// Both functions are called from the window's thread: "draw" many times per second, and it
// returns false if nothing changed. "close" is called when the user closes the window, which
// stays open until window_destroy. The struct is big, so don't keep it on the stack.
bool window_create(Window *window, void *context, bool (*draw)(void *context, VgaPicture *picture),
                   void (*close)(void *context));
void window_destroy(Window *window); // also works if it was never created

#endif
