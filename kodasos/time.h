// Keeps time by counting the ticks of the timer.
#ifndef TIME_H
#define TIME_H

#include <stdint.h>

#define TICKS_PER_SECOND 100

// Starts the timer. Interrupts must be set up first.
void time_start(void);

// How many ticks have passed since time_start.
uint64_t time_ticks(void);

// Waits with the CPU asleep. This is how an OS should wait.
void time_sleep(uint64_t ticks);

// Waits with the CPU working all the time.
void time_stay_busy(uint64_t ticks);

#endif
