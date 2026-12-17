// The PIT, like the 8254 chip of old PCs. The real chip has three counters. We only
// have the first one, because that's the one that interrupts the CPU. It can't be
// read yet, and it only does the modes that repeat: no guest needs more for now.
#include "devices.h"

// The ports.
enum {
    COUNTER = 0,
    COMMAND = 3
};

#define COUNTS_PER_SECOND 1193182 // a third of the frequency that old TVs needed
#define NANOSECONDS_PER_SECOND 1000000000ull

void pit_init(Pit *pit)
{
    *pit = (Pit){.next_tick = PIT_NEVER};
}

static void plan_next_tick(Pit *pit, uint64_t from)
{
    // The time between ticks is rarely a whole number of nanoseconds. Keep what is
    // left over for the next tick. If we dropped it, the guest's clock would drift.
    uint64_t scaled = pit->count * NANOSECONDS_PER_SECOND + pit->left_over;
    pit->next_tick = from + scaled / COUNTS_PER_SECOND;
    pit->left_over = scaled % COUNTS_PER_SECOND;
}

static void start(Pit *pit, uint32_t count, uint64_t now)
{
    pit->count = count ? count : 0x10000; // 0 means the maximum, which needs 17 bits
    pit->left_over = 0;
    plan_next_tick(pit, now);
}

void pit_write(Pit *pit, uint16_t offset, uint8_t value, uint64_t now)
{
    if (offset == COMMAND) {
        // The bits are CCBBMMM0: which counter, which bytes of the count will
        // follow, and the mode.
        uint8_t bytes = value >> 4 & 3;
        if (value >> 6 != 0 || bytes == 0) return; // another counter, or a request to read
        pit->bytes = bytes;
        pit->has_low_byte = false;
        pit->repeats = (value >> 1 & 2) != 0; // modes 2 and 3, also known as 6 and 7
        pit->next_tick = PIT_NEVER; // stopped until the new count arrives
    } else if (offset == COUNTER && pit->repeats) {
        if (pit->bytes == 1) {
            start(pit, value, now);
        } else if (pit->bytes == 2) {
            start(pit, value << 8, now);
        } else if (!pit->has_low_byte) { // both bytes, the low one first
            pit->low_byte = value;
            pit->has_low_byte = true;
        } else {
            pit->has_low_byte = false;
            start(pit, value << 8 | pit->low_byte, now);
        }
    }
}

bool pit_take_tick(Pit *pit, uint64_t now)
{
    if (now < pit->next_tick) return false;
    // Count from when the tick was due, not from now, so a late tick doesn't make
    // all the next ones late too.
    plan_next_tick(pit, pit->next_tick);
    return true;
}

void pit_forget_late_ticks(Pit *pit, uint64_t now)
{
    if (now >= pit->next_tick) start(pit, pit->count, now);
}
