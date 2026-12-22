#include "alarm.h"

#include <windows.h>
#pragma comment(lib, "mincore.lib") // tells the linker where the clock function is

#define NANOSECONDS_PER_UNIT 100 // Windows measures time in these units

// Several threads ask for the time, so they take this lock. In Windows' units:
static SRWLOCK pause_lock = SRWLOCK_INIT;
static uint64_t paused_at;  // when the pause started, or 0 if there is none
static uint64_t all_pauses; // how long all the earlier ones were together

static uint64_t windows_time(void)
{
    ULONGLONG time;
    QueryUnbiasedInterruptTimePrecise(&time);
    return time;
}

uint64_t alarm_now(void)
{
    AcquireSRWLockShared(&pause_lock);
    uint64_t time = (paused_at ? paused_at : windows_time()) - all_pauses;
    ReleaseSRWLockShared(&pause_lock);
    return time * NANOSECONDS_PER_UNIT;
}

void alarm_stop_time(bool stopped)
{
    AcquireSRWLockExclusive(&pause_lock);
    uint64_t now = windows_time();
    if (stopped && !paused_at) {
        paused_at = now;
    } else if (!stopped && paused_at) {
        all_pauses += now - paused_at;
        paused_at = 0;
    }
    ReleaseSRWLockExclusive(&pause_lock);
}

void alarm_ring(Alarm *alarm)
{
    SetEvent(alarm->rang);       // wakes the main thread if it's in alarm_wait
    alarm->ring(alarm->context); // and this is for when it's somewhere else
}

static DWORD WINAPI run_thread(void *parameter)
{
    Alarm *alarm = parameter;
    const HANDLE events[] = {alarm->quit, alarm->timer};
    while (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
        alarm_ring(alarm);
    }
    return 0;
}

bool alarm_create(Alarm *alarm, void *context, void (*ring)(void *context))
{
    *alarm = (Alarm){.context = context, .ring = ring};
    // Normal timers can be 16 milliseconds late. That's longer than one tick.
    alarm->timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_ALL_ACCESS);
    alarm->rang = CreateEventW(NULL, FALSE, FALSE, NULL);
    alarm->quit = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!alarm->timer || !alarm->rang || !alarm->quit) return false;
    alarm->thread = CreateThread(NULL, 0, run_thread, alarm, 0, NULL);
    return alarm->thread != NULL;
}

void alarm_destroy(Alarm *alarm)
{
    if (alarm->thread) {
        // Wait for the thread to end, because it still uses what we delete below.
        SetEvent(alarm->quit);
        WaitForSingleObject(alarm->thread, INFINITE);
        CloseHandle(alarm->thread);
    }
    if (alarm->quit) CloseHandle(alarm->quit);
    if (alarm->rang) CloseHandle(alarm->rang);
    if (alarm->timer) CloseHandle(alarm->timer);
    *alarm = (Alarm){0};
}

void alarm_set(Alarm *alarm, uint64_t time)
{
    uint64_t now = alarm_now();
    LARGE_INTEGER due = {0}; // in the past, so it rings right now
    // A negative number means "this long from now".
    if (time > now) due.QuadPart = -(LONGLONG)((time - now) / NANOSECONDS_PER_UNIT);
    SetWaitableTimer(alarm->timer, &due, 0, NULL, NULL, FALSE);
}

void alarm_wait(Alarm *alarm)
{
    WaitForSingleObject(alarm->rang, INFINITE);
}
