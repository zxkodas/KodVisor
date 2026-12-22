// A clock and an alarm. The alarm works in its own thread: a part of our program
// that runs at the same time as the rest. It has to, because the main thread is
// stuck inside hv_run while the guest is busy, and can't look at the clock.
#ifndef ALARM_H
#define ALARM_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    void *context; // passed to ring
    void (*ring)(void *context);
    // These belong to Windows.
    void *timer;
    void *rang;
    void *quit;
    void *thread;
} Alarm;

// The time in nanoseconds. It stops while the PC is suspended, so the guest doesn't
// notice a pause instead of having to catch up with hours of ticks.
uint64_t alarm_now(void);

// Stops that time, or lets it go on from where it was. All the devices use it, so for them a pause
// never happened. Windows' timers don't know about it: an alarm still rings when it would have.
void alarm_stop_time(bool stopped);

// "ring" is called from another thread, so it must be safe to call at any moment.
bool alarm_create(Alarm *alarm, void *context, void (*ring)(void *context));
void alarm_destroy(Alarm *alarm);

// Rings once at this time, or right now if it has passed. Replaces the previous time.
// It may ring a bit early, so look at the clock and set it again if needed.
void alarm_set(Alarm *alarm, uint64_t time);

// Rings right now. Any thread can call this.
void alarm_ring(Alarm *alarm);

// Sleeps until the alarm rings. If it already rang since the last call, returns
// immediately.
void alarm_wait(Alarm *alarm);

#endif
