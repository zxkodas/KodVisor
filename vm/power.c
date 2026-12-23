#include "power.h"
#include "devices.h"

#define SECOND 1000000000ull

// The timer's speed, in ticks per second. All PCs have the same. It has 24 bits, so it starts
// again from 0 every 4.7 seconds.
#define TIMER_SPEED 3579545
#define TIMER_MASK 0xFFFFFF
#define HALF 23 // the number of its highest bit

// The two events that we have. The timer's highest bit changed: with it, the guest can count how
// often the timer started again. And the user pressed the power button.
#define TIMER_EVENT 0x1
#define BUTTON_EVENT 0x100

// Bits of the control port.
#define ACPI_IS_ON 0x0001
#define SLEEP_KIND 0x1C00 // 0 means "off". The tables say so
#define SLEEP_NOW 0x2000

// Seconds and the rest go separately. All at once, the number would be too big after 86 minutes.
static uint64_t ticks_at(uint64_t now)
{
    return now / SECOND * TIMER_SPEED + now % SECOND * TIMER_SPEED / SECOND;
}

static uint64_t time_of(uint64_t ticks)
{
    // The 1 makes up for the rounding, so the tick has surely come at that time.
    return ticks / TIMER_SPEED * SECOND + ticks % TIMER_SPEED * SECOND / TIMER_SPEED + 1;
}

static void look_at_timer(Power *power, uint64_t now)
{
    uint64_t halves = ticks_at(now) >> HALF;
    if (halves != power->halves) power->events |= TIMER_EVENT;
    power->halves = halves;
}

void power_init(Power *power, uint64_t now)
{
    *power = (Power){.halves = ticks_at(now) >> HALF};
}

static void write_control(Power *power, uint16_t value)
{
    if (value & SLEEP_NOW) {
        // The other kinds are for sleeping. The tables don't offer them.
        if ((value & SLEEP_KIND) == 0) power->is_off = true;
        value &= ~SLEEP_NOW; // this bit is only an order, so it always reads as 0
    }
    // Only the command port changes ACPI_IS_ON.
    power->control = (value & ~ACPI_IS_ON) | (power->control & ACPI_IS_ON);
}

// Replaces one of the two bytes of a number.
static uint16_t with_byte(uint16_t number, int byte, uint8_t value)
{
    return (uint16_t)((number & ~(0xFF << 8 * byte)) | value << 8 * byte);
}

void power_write(Power *power, uint16_t offset, uint8_t size, uint32_t value, uint64_t now)
{
    look_at_timer(power, now); // so an event from before isn't lost, or cleared too late
    for (int i = 0; i < size; i++, offset++) {
        uint8_t byte = (uint8_t)(value >> 8 * i);
        int high = offset & 1;
        switch (offset & ~1) {
        case POWER_EVENTS: power->events &= ~(byte << 8 * high); break;
        case POWER_EVENTS + 2: power->wanted = with_byte(power->wanted, high, byte); break;
        case POWER_CONTROL: write_control(power, with_byte(power->control, high, byte)); break;
        }
    }
}

static uint8_t read_byte(const Power *power, uint16_t offset, uint32_t timer)
{
    int shift = 8 * (offset & 1);
    switch (offset & ~1) {
    case POWER_EVENTS: return (uint8_t)(power->events >> shift);
    case POWER_EVENTS + 2: return (uint8_t)(power->wanted >> shift);
    case POWER_CONTROL: return (uint8_t)(power->control >> shift);
    case POWER_TIMER:
    case POWER_TIMER + 2: return (uint8_t)(timer >> 8 * (offset - POWER_TIMER));
    default: return 0; // parts of the real chip that nobody has needed yet
    }
}

uint32_t power_read(Power *power, uint16_t offset, uint8_t size, uint64_t now)
{
    look_at_timer(power, now);
    uint32_t timer = ticks_at(now) & TIMER_MASK; // once, so its bytes belong together
    uint32_t answer = 0;
    for (int i = 0; i < size; i++) {
        answer |= (uint32_t)read_byte(power, (uint16_t)(offset + i), timer) << 8 * i;
    }
    return answer;
}

void power_write_command(Power *power, uint16_t offset, uint8_t value)
{
    if (offset == 1) power->note = value;
    else if (value == POWER_USE_ACPI) power->control |= ACPI_IS_ON;
    else if (value == POWER_LEAVE_ACPI) power->control &= ~ACPI_IS_ON;
}

uint8_t power_read_command(const Power *power, uint16_t offset)
{
    return offset == 1 ? power->note : 0;
}

bool power_is_calling(Power *power, uint64_t now)
{
    look_at_timer(power, now);
    return (power->control & ACPI_IS_ON) && (power->events & power->wanted);
}

void power_press_button(Power *power)
{
    power->events |= BUTTON_EVENT;
}

bool power_hears_button(const Power *power)
{
    return (power->control & ACPI_IS_ON) && (power->wanted & BUTTON_EVENT);
}

uint64_t power_next_call(const Power *power)
{
    bool is_waiting = (power->control & ACPI_IS_ON) && (power->wanted & TIMER_EVENT)
                   && !(power->events & TIMER_EVENT);
    return is_waiting ? time_of((power->halves + 1) << HALF) : PIT_NEVER;
}
