// The RTC ("real-time clock"), like the MC146818 chip of old PCs. The guest writes a
// position to the first port, and then reads or writes that position in the second.
// It only tells the date. Two things are missing, because no guest needs them yet: it
// can't interrupt the CPU, and it ignores a guest that changes the date.
#include "devices.h"

#include <time.h>

// The ports.
enum {
    POSITION = 0,
    DATA = 1
};

// The positions with a meaning. The rest is memory.
enum {
    SECONDS = 0,
    MINUTES = 2,
    HOURS = 4,
    DAY_OF_WEEK = 6,
    DAY = 7,
    MONTH = 8,
    YEAR = 9,
    STATUS_A = 0x0A,
    STATUS_B = 0x0B,
    INTERRUPT_REASON = 0x0C,
    BATTERY = 0x0D,
    CENTURY = 0x32
};

#define CHANGING 0x80     // in STATUS_A: the time is about to change, so don't read it now
#define NORMAL_SPEED 0x26 // in STATUS_A
#define BINARY 0x04       // in STATUS_B: normal numbers instead of BCD
#define HOURS_24 0x02     // in STATUS_B: hours from 0 to 23, instead of 1 to 12
#define AFTERNOON 0x80    // in HOURS, only with 12 hours
#define BATTERY_OK 0x80

#define NANOSECONDS_PER_SECOND 1000000000ull
#define WARNING_TIME 244000 // the real chip warns this long before a change

void rtc_init(Rtc *rtc)
{
    *rtc = (Rtc){0};
    rtc->memory[STATUS_A] = NORMAL_SPEED;
    rtc->memory[STATUS_B] = HOURS_24;
}

void rtc_write(Rtc *rtc, uint16_t offset, uint8_t value)
{
    // Bit 7 of the position belongs to something else: it blocks urgent interrupts.
    if (offset == POSITION) rtc->chosen = value % RTC_MEMORY_SIZE;
    else rtc->memory[rtc->chosen] = value; // for the date, this is never read
}

// The chip normally uses BCD: each half of the byte is one decimal digit. So 59 is 0x59.
static uint8_t encode(const Rtc *rtc, int number)
{
    if (rtc->memory[STATUS_B] & BINARY) return (uint8_t)number;
    return (uint8_t)(number / 10 << 4 | number % 10);
}

static uint8_t encode_hours(const Rtc *rtc, int hours)
{
    if (rtc->memory[STATUS_B] & HOURS_24) return encode(rtc, hours);
    uint8_t value = encode(rtc, hours % 12 ? hours % 12 : 12);
    return hours >= 12 ? value | AFTERNOON : value;
}

uint8_t rtc_read(const Rtc *rtc, uint16_t offset, uint64_t now)
{
    if (offset == POSITION) return 0xFF; // can't be read

    const time_t seconds = now / NANOSECONDS_PER_SECOND;
    const struct tm *date = gmtime(&seconds); // splits it into year, month and so on
    switch (rtc->chosen) {
    case SECONDS: return encode(rtc, date->tm_sec);
    case MINUTES: return encode(rtc, date->tm_min);
    case HOURS: return encode_hours(rtc, date->tm_hour);
    case DAY_OF_WEEK: return encode(rtc, date->tm_wday + 1); // Sunday is 1
    case DAY: return encode(rtc, date->tm_mday);
    case MONTH: return encode(rtc, date->tm_mon + 1);      // C counts months from 0
    case YEAR: return encode(rtc, date->tm_year % 100);    // and years from 1900
    case CENTURY: return encode(rtc, date->tm_year / 100 + 19);
    case STATUS_A: {
        bool changing = now % NANOSECONDS_PER_SECOND >= NANOSECONDS_PER_SECOND - WARNING_TIME;
        return (rtc->memory[STATUS_A] & ~CHANGING) | (changing ? CHANGING : 0);
    }
    case INTERRUPT_REASON: return 0; // it never interrupts
    case BATTERY: return BATTERY_OK;
    default: return rtc->memory[rtc->chosen];
    }
}
