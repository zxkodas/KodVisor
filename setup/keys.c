#include "keys.h"
#include "bios.h"

#define REST_TIME 20000 // microseconds
#define QUIET_RESTS 5   // 0.1 seconds

// Lets the CPU sleep, so the VM doesn't keep the real one busy.
static void rest(void)
{
    bios_registers.ax = 0x8600;
    bios_registers.cx = 0; // the upper half of the time
    bios_registers.dx = REST_TIME;
    bios_call(BIOS_SYSTEM);
}

int keys_take(void)
{
    bios_registers.ax = 0x0100; // is there a key?
    bios_call(BIOS_KEYBOARD);
    if (bios_registers.flags & FLAG_ZERO) {
        rest();
        return 0;
    }
    bios_registers.ax = 0;
    bios_call(BIOS_KEYBOARD);
    return bios_registers.ax >> 8;
}

void keys_forget(void)
{
    for (int quiet = 0; quiet < QUIET_RESTS; quiet++) {
        if (keys_take()) quiet = -1; // start again
    }
}
