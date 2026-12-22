// What the launcher does when the user presses something. main.c hears the keys and the mouse,
// calls this, and draws the window again afterwards.
#ifndef ACTIONS_H
#define ACTIONS_H

#include "view.h"

// Reads the machines again, because the user may have changed them in another program.
void actions_load(Launcher *launcher);

// Looks which VMs are still running, and explains those that failed. Returns true if something
// changed.
bool actions_look(Launcher *launcher);

// Does what this item is for. "window" is for the windows that open over it.
void actions_press(Launcher *launcher, HWND window, int item);

#endif
