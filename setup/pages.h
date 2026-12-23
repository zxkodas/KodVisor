// What the user sees after F2 and after Esc. Both draw on the open screen, and return when the PC
// should go on starting. They may also restart it.
#ifndef PAGES_H
#define PAGES_H

#include "pc.h"

void pages_setup(const Drives *drives);      // F2: the three pages
void pages_start_once(const Drives *drives); // Esc: what to start this one time

#endif
