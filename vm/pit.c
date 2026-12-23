// The PIT, like the 8254 chip of old PCs. It has three counters that count down, and
// something happens when they reach 0. Counter 0 interrupts the CPU. Counter 1 was for
// the memory of very old PCs. Counter 2 makes the beeps of the PC speaker, but guests
// also use it to measure time, because it doesn't interrupt anyone.
// We leave out the "read back" command, because no guest needs it yet.
#include "devices.h"

// The ports. 0, 1 and 2 are the counters.
enum { COMMAND = 3 };

// What a counter does when it reaches 0. Modes 1 and 5 are like 0 and 4, but they wait
// for the gate, the switch that lets a counter count.
enum {
    ONCE = 0,
    ONCE_AFTER_GATE = 1,
    REPEAT = 2,
    REPEAT_SQUARE = 3, // its output is on half of the time, which makes a sound
    ONCE_PULSE = 4,
    ONCE_PULSE_AFTER_GATE = 5
};

// The bits of the control port.
#define GATE 0x01
#define SPEAKER 0x02
#define MEMORY_REFRESH 0x10 // changes every 15 microseconds. Some guests wait for that
#define OUTPUT 0x20         // of counter 2

#define COUNTS_PER_SECOND 1193182 // a third of the frequency that old TVs needed
#define NANOSECONDS_PER_SECOND 1000000000ull
#define REFRESH_NANOSECONDS 15085

void pit_init(Pit *pit)
{
    *pit = (Pit){0};
    for (int i = 0; i < PIT_COUNTER_COUNT; i++) {
        pit->counters[i].next_zero = PIT_NEVER;
        pit->counters[i].gate = i != 2; // only counter 2 has a switch
    }
}

static bool repeats(const PitCounter *counter)
{
    return counter->mode == REPEAT || counter->mode == REPEAT_SQUARE;
}

static bool starts_with_gate(const PitCounter *counter)
{
    return counter->mode == ONCE_AFTER_GATE || counter->mode == ONCE_PULSE_AFTER_GATE;
}

static void plan_next_zero(PitCounter *counter, uint64_t from)
{
    // The time between ticks is rarely a whole number of nanoseconds. Keep what is
    // left over for the next tick. If we dropped it, the guest's clock would drift.
    uint64_t scaled = counter->count * NANOSECONDS_PER_SECOND + counter->left_over;
    counter->next_zero = from + scaled / COUNTS_PER_SECOND;
    counter->left_over = scaled % COUNTS_PER_SECOND;
}

static void pause(PitCounter *counter, uint64_t now)
{
    if (counter->next_zero == PIT_NEVER || now >= counter->next_zero) return;
    counter->time_left = counter->next_zero - now;
    counter->next_zero = PIT_NEVER;
}

static void start(PitCounter *counter, uint64_t now)
{
    counter->left_over = 0;
    counter->time_left = 0;
    counter->tick_taken = false;
    plan_next_zero(counter, now);
    if (!counter->gate) pause(counter, now);
}

static void set_gate(PitCounter *counter, bool gate, uint64_t now)
{
    if (gate == counter->gate) return;
    counter->gate = gate;
    if (!gate) {
        pause(counter, now);
    } else if (repeats(counter) || starts_with_gate(counter)) {
        if (counter->count) start(counter, now); // these begin again
    } else if (counter->time_left) {
        counter->next_zero = now + counter->time_left; // and these go on
        counter->time_left = 0;
    }
}

// --- Reading a counter ---

// Split in two, because a long time multiplied by the frequency wouldn't fit.
static uint64_t to_counts(uint64_t time)
{
    return time / NANOSECONDS_PER_SECOND * COUNTS_PER_SECOND
         + time % NANOSECONDS_PER_SECOND * COUNTS_PER_SECOND / NANOSECONDS_PER_SECOND;
}

static uint64_t counts_left(const PitCounter *counter, uint64_t now)
{
    uint64_t left = counter->time_left; // it's paused, or stopped if this is 0
    if (counter->next_zero != PIT_NEVER && now < counter->next_zero) {
        left = counter->next_zero - now;
    }
    if (left) {
        left = to_counts(left) + 1; // a part of a count is still a count
        return left < counter->count ? left : counter->count;
    }
    if (counter->next_zero == PIT_NEVER) return 0;
    uint64_t passed = to_counts(now - counter->next_zero);
    if (repeats(counter)) return counter->count - passed % counter->count;
    return 0 - passed; // the lowest 16 bits go on with 65535
}

static uint16_t current_count(const PitCounter *counter, uint64_t now)
{
    uint64_t left = counts_left(counter, now);
    if (counter->mode == REPEAT_SQUARE) { // counts two by two, and so does it twice
        left *= 2;
        if (left > counter->count) left -= counter->count;
    }
    return (uint16_t)left;
}

uint8_t pit_read(Pit *pit, uint16_t offset, uint64_t now)
{
    if (offset >= PIT_COUNTER_COUNT) return 0xFF; // the command port can't be read
    PitCounter *counter = &pit->counters[offset];
    uint16_t count = counter->has_frozen ? counter->frozen : current_count(counter, now);
    bool high = counter->bytes == 2 || counter->read_high_next;
    // With both bytes, the low one goes first.
    counter->read_high_next = counter->bytes == 3 && !high;
    if (!counter->read_high_next) counter->has_frozen = false;
    return (uint8_t)(high ? count >> 8 : count);
}

// --- Writing to a counter ---

static void write_command(Pit *pit, uint8_t value, uint64_t now)
{
    // The bits are CCBBMMM0: which counter, which bytes of the count will follow, and
    // the mode.
    uint8_t number = value >> 6, bytes = value >> 4 & 3, mode = value >> 1 & 7;
    if (number >= PIT_COUNTER_COUNT) return; // "read back"
    PitCounter *counter = &pit->counters[number];
    if (bytes == 0) {
        // Freeze the count, so it doesn't change between reading one byte and the other.
        if (!counter->has_frozen) counter->frozen = current_count(counter, now);
        counter->has_frozen = true;
        return;
    }
    counter->bytes = bytes;
    counter->mode = mode > 5 ? mode - 4 : mode; // 6 and 7 are other names for 2 and 3
    counter->has_low_byte = false;
    counter->read_high_next = false;
    counter->has_frozen = false;
    counter->count = 0;
    counter->time_left = 0;
    counter->next_zero = PIT_NEVER; // stopped until the new count arrives
}

void pit_write(Pit *pit, uint16_t offset, uint8_t value, uint64_t now)
{
    if (offset == COMMAND) {
        write_command(pit, value, now);
        return;
    }
    PitCounter *counter = &pit->counters[offset];
    uint32_t count = value;
    if (counter->bytes == 0) return; // the guest hasn't chosen a mode
    if (counter->bytes == 2) count = value << 8;
    if (counter->bytes == 3) { // both bytes, the low one first
        counter->has_low_byte = !counter->has_low_byte;
        if (counter->has_low_byte) {
            counter->low_byte = value;
            return;
        }
        count = value << 8 | counter->low_byte;
    }
    counter->count = count ? count : 0x10000; // 0 means the maximum, which needs 17 bits
    if (offset == 0) pit->quiet_until = 0; // that was for the old count
    if (!starts_with_gate(counter)) start(counter, now);
}

// --- The control port ---

static bool output(const PitCounter *counter, uint64_t now)
{
    if (counter->mode == REPEAT_SQUARE && counter->next_zero != PIT_NEVER) {
        return counts_left(counter, now) > counter->count / 2; // on in the first half
    }
    if (counter->mode == ONCE || counter->mode == ONCE_AFTER_GATE) {
        return counter->next_zero != PIT_NEVER && now >= counter->next_zero;
    }
    return true; // the others only turn it off for an instant
}

void pit_write_control(Pit *pit, uint8_t value, uint64_t now)
{
    pit->speaker = (value & SPEAKER) != 0; // we make no sound, but the guest can read it
    set_gate(&pit->counters[2], (value & GATE) != 0, now);
}

uint8_t pit_read_control(const Pit *pit, uint64_t now)
{
    const PitCounter *counter = &pit->counters[2];
    return (uint8_t)((counter->gate ? GATE : 0) | (pit->speaker ? SPEAKER : 0)
                   | (now / REFRESH_NANOSECONDS % 2 ? MEMORY_REFRESH : 0)
                   | (output(counter, now) ? OUTPUT : 0));
}

// --- Ticks ---

uint64_t pit_next_tick(const Pit *pit)
{
    const PitCounter *counter = &pit->counters[0];
    if (counter->tick_taken) return PIT_NEVER;
    // Only ticks that repeat can come too close to each other.
    return repeats(counter) && pit->quiet_until > counter->next_zero ? pit->quiet_until : counter->next_zero;
}

bool pit_take_tick(Pit *pit, uint64_t now)
{
    PitCounter *counter = &pit->counters[0];
    if (now < pit_next_tick(pit)) return false;
    // Count from when the tick was due, not from now, so a late tick doesn't make
    // all the next ones late too.
    if (repeats(counter)) plan_next_zero(counter, counter->next_zero);
    else counter->tick_taken = true;
    return true;
}

void pit_hold_ticks(Pit *pit, uint64_t now)
{
    uint64_t period = pit->counters[0].count * NANOSECONDS_PER_SECOND / COUNTS_PER_SECOND;
    pit->quiet_until = now + period / 4;
}

void pit_forget_late_ticks(Pit *pit, uint64_t now)
{
    // A tick that doesn't repeat is never forgotten: the guest would wait for it forever.
    PitCounter *counter = &pit->counters[0];
    if (repeats(counter) && now >= counter->next_zero) start(counter, now);
}
