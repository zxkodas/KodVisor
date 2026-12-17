// KodasOS. It runs inside the VM, with no Windows and no C library below it: not even
// printf exists here, so we write what we need.
#include "interrupts.h"
#include "terminal.h"
#include "time.h"

#include <intrin.h>
#include <stdbool.h>

#define MAX_WAIT 3600 // seconds

// If the line starts with this word, returns what comes after it. Otherwise returns 0.
static const char *after_word(const char *line, const char *word)
{
    while (*word) {
        if (*line++ != *word++) return 0;
    }
    if (*line == 0) return line;
    return *line == ' ' ? line + 1 : 0; // so "echoes" isn't the word "echo"
}

static void show_time(void)
{
    uint64_t ticks = time_ticks();
    uint64_t hundredths = ticks % TICKS_PER_SECOND * 100 / TICKS_PER_SECOND;
    print("KodasOS started ");
    print_number(ticks / TICKS_PER_SECOND);
    print(hundredths < 10 ? ".0" : ".");
    print_number(hundredths);
    print(" seconds ago.\n");
}

static void wait_seconds(const char *text)
{
    uint64_t seconds = 0;
    bool valid = *text != 0;
    for (; *text && valid; text++) {
        seconds = seconds * 10 + (uint64_t)(*text - '0');
        valid = *text >= '0' && *text <= '9' && seconds <= MAX_WAIT;
    }
    if (valid) time_sleep(seconds * TICKS_PER_SECOND);
    else print("Write it like this: wait 3. The maximum is 3600 seconds.\n");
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

// test.ps1 compares these waits with the real clock.
static void test_clock(void)
{
    print("Sleeping for 1 second...\n");
    time_sleep(TICKS_PER_SECOND);
    print("Working for 1 second...\n");
    uint64_t start = __rdtsc();
    time_stay_busy(TICKS_PER_SECOND);
    uint64_t second = __rdtsc() - start;
    print("Ignoring the timer for half a second...\n");
    check_late_ticks(second);
}

// Returns false when it's time to turn off.
static bool run_command(const char *line)
{
    const char *rest;
    if (*line == 0) return true; // the user just pressed Enter
    if (after_word(line, "exit")) return false;

    if (after_word(line, "help")) {
        print("echo TEXT     repeat the text\n"
              "exit          turn off\n"
              "help          show this list\n"
              "test          check the clock\n"
              "time          show how long ago KodasOS started\n"
              "wait SECONDS  do nothing for a while\n");
    } else if ((rest = after_word(line, "echo")) != 0) {
        print(rest);
        print("\n");
    } else if (after_word(line, "test")) {
        test_clock();
    } else if (after_word(line, "time")) {
        show_time();
    } else if ((rest = after_word(line, "wait")) != 0) {
        wait_seconds(rest);
    } else {
        print("I don't know that command. Try help.\n");
    }
    return true;
}

void kernel_main(void)
{
    interrupts_start();
    time_start();
    terminal_start();

    // sizeof(void *) is the size of an address: 8 bytes means 64-bit code.
    print("Hello from KodasOS! I run in ");
    print_number(sizeof(void *) * 8);
    print("-bit mode.\nType help to see what I can do.\n");

    char line[80];
    do {
        print("> ");
        read_line(line, sizeof(line));
    } while (run_command(line));
}
