#include "time.h"

#include "interrupts.h"

#include <intrin.h>

// The PIT, the timer chip, is explained in vm/devices.h.
#define PIT_COUNTER 0x40
#define PIT_COMMAND 0x43
#define PIT_COUNTS_PER_SECOND 1193182

// volatile: it changes behind the compiler's back, so read it from memory every time.
static volatile uint64_t ticks;

void timer_interrupt(void); // in entry.asm. It calls timer_tick

void timer_tick(void)
{
    ticks++;
    interrupts_done();
}

void time_start(void)
{
    interrupts_listen(IRQ_TIMER, timer_interrupt);
    const uint16_t count = PIT_COUNTS_PER_SECOND / TICKS_PER_SECOND;
    __outbyte(PIT_COMMAND, 0x34); // repeat forever, and the count comes in two bytes
    __outbyte(PIT_COUNTER, (uint8_t)count);
    __outbyte(PIT_COUNTER, (uint8_t)(count >> 8));
}

uint64_t time_ticks(void)
{
    return ticks;
}

void time_sleep(uint64_t wait)
{
    uint64_t end = ticks + wait;
    for (;;) {
        // Disabled, so the last tick can't come between the check and the sleep.
        _disable();
        if (ticks >= end) break;
        sleep_until_interrupt();
    }
    _enable();
}

void time_stay_busy(uint64_t wait)
{
    uint64_t end = ticks + wait;
    while (ticks < end) {
        // just keep asking
    }
}
