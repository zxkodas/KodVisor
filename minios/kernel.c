// The mini OS. It runs inside the VM, with no Windows and no C library below it:
// not even printf exists here, so we write what we need.
#include "time.h"

#include <intrin.h> // __inbyte and __outbyte: the CPU instructions that talk to devices
#include <stdint.h>

#define SERIAL_DATA 0x3F8
#define SERIAL_STATUS 0x3FD
#define SERIAL_READY 0x20 // in SERIAL_STATUS: it can take another character

static void print_char(char c)
{
    while (!(__inbyte(SERIAL_STATUS) & SERIAL_READY)) {
        // wait for the last character to leave
    }
    __outbyte(SERIAL_DATA, (uint8_t)c);
}

static void print(const char *text)
{
    while (*text) print_char(*text++);
}

static void print_number(uint64_t number)
{
    // The digits come out last to first, so store them before printing.
    char digits[20];
    int count = 0;
    do {
        digits[count++] = (char)('0' + number % 10);
        number /= 10;
    } while (number > 0);
    while (count > 0) print_char(digits[--count]);
}

// Ignores interrupts for half a second, then checks that the ticks of that time
// arrive afterwards. We can't count ticks meanwhile, so we need another clock: the
// TSC, a counter inside the CPU. "second" is how much it counts in one second.
static void check_late_ticks(uint64_t second)
{
    uint64_t first_tick = time_ticks();
    uint64_t start = __rdtsc();
    _disable();
    while (__rdtsc() - start < second / 2) {
        // ignore the timer
    }
    _enable();

    // The late ticks should come almost at once. If they were lost, then waiting for
    // new ones takes another half a second.
    while (time_ticks() < first_tick + TICKS_PER_SECOND / 2 - 1) {
        // wait
    }
    uint64_t elapsed = __rdtsc() - start;
    print(elapsed < second * 3 / 4 ? "No tick was lost.\n" : "Some ticks were lost!\n");
}

void kernel_main(void)
{
    print("Hello from the mini OS!\n");

    // sizeof(void *) is the size of an address: 8 bytes means 64-bit code.
    print("I run in ");
    print_number(sizeof(void *) * 8);
    print("-bit mode.\n");

    time_start();
    print("Sleeping for 1 second...\n");
    time_sleep(TICKS_PER_SECOND);
    print("Working for 1 second...\n");
    uint64_t start = __rdtsc();
    time_stay_busy(TICKS_PER_SECOND);
    uint64_t second = __rdtsc() - start;
    print("Ignoring the timer for half a second...\n");
    check_late_ticks(second);
}
