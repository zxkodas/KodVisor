// The settings that our setup saves: which drive starts first, and how long the start screen waits.
#ifndef ORDER_H
#define ORDER_H

#include "pc.h"

// Which drive starts first. The others follow, and get their turn if it can't start.
Drive order_first(const Drives *drives);
void order_save_first(Drive first);

// The same for only one start: restarts the PC, and the order is as before afterwards. Returns if
// this drive is the next one anyway.
void order_start_once(Drive first, const Drives *drives);

// Returns true if the PC is starting because of that, and puts the old order back.
bool order_end_once(void);

// Writes all the kinds of drives, in the order in which they start.
void order_list(Drive first, Drive *order); // DRIVE_KINDS

int order_wait(void); // in seconds
void order_save_wait(int seconds);

#endif
