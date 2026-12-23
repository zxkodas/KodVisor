// See lapic.h. A vector is the number of an interrupt, 0 to 255. Its upper 4 bits are also how
// important it is: 0xE0 interrupts the work on 0x30, but not the other way around.
#include "lapic.h"

#include <string.h>

#define OUR_ID 0 // we have one CPU
// Version 0x14 is the LAPIC of a Pentium 4 and later. The upper half is the last line's number.
#define OUR_VERSION (0x14 | (LAPIC_LINE_COUNT - 1) << 16)

#define IS_ON 0x100 // a bit of LAPIC_SWITCH

// Bits of a line. The lowest 8 are the vector.
#define LINE_IS_OFF 0x10000
#define LINE_REPEATS 0x20000 // only for the timer. Otherwise it ticks once
#define LINE_KIND 0x700
#define LINE_ASKS_PIC 0x700  // the PIC says the vector

// Parts of a message.
#define MESSAGE_KIND 0x700   // 0: a normal interrupt. Others are for starting more CPUs
#define MESSAGE_BY_GROUP 0x800
#define MESSAGE_SHORTCUT(message) ((message) >> 18 & 3)
enum { TO_NUMBER = 0, TO_ITSELF = 1, TO_ALL = 2 };

void lapic_init(Lapic *lapic)
{
    *lapic = (Lapic){.group_kind = UINT32_MAX, .on_switch = 0xFF, .next_tick = LAPIC_NEVER};
    for (int i = 0; i < LAPIC_LINE_COUNT; i++) lapic->lines[i] = LINE_IS_OFF;
    // On a real PC, the BIOS does this. OVMF expects it from the hardware, as in QEMU.
    lapic->lines[LAPIC_LINE_PIC] = LINE_ASKS_PIC;
}

static void set_bit(uint32_t *bits, uint8_t vector, bool value)
{
    uint32_t bit = 1u << vector % 32;
    if (value) bits[vector / 32] |= bit;
    else bits[vector / 32] &= ~bit;
}

// Returns -1 if there is none.
static int highest(const uint32_t *bits)
{
    for (int vector = 255; vector >= 0; vector--) {
        if (bits[vector / 32] >> vector % 32 & 1) return vector;
    }
    return -1;
}

static uint32_t level(const Lapic *lapic)
{
    int working = highest(lapic->working);
    uint32_t work = working < 0 ? 0 : (uint32_t)working & 0xF0;
    return (lapic->priority & 0xF0) >= work ? lapic->priority : work;
}

// The divider's bits 0, 1 and 3 mean 2, 4, 8, ... 128, and the last one means 1.
static uint32_t divider(const Lapic *lapic)
{
    uint32_t number = (lapic->divide & 3) | (lapic->divide >> 1 & 4);
    return number == 7 ? 1 : 2u << number;
}

static uint64_t whole_time(const Lapic *lapic)
{
    return (uint64_t)lapic->start * divider(lapic) * (1000000000 / LAPIC_SPEED);
}

static uint32_t count_now(const Lapic *lapic, uint64_t now)
{
    if (!lapic->start) return 0;
    uint64_t passed = now - lapic->started, whole = whole_time(lapic);
    if (lapic->lines[LAPIC_LINE_TIMER] & LINE_REPEATS) passed %= whole;
    if (passed >= whole) return 0;
    return lapic->start - (uint32_t)(passed / (divider(lapic) * (1000000000 / LAPIC_SPEED)));
}

static void start_timer(Lapic *lapic, uint64_t now)
{
    lapic->started = now;
    lapic->next_tick = lapic->start ? now + whole_time(lapic) : LAPIC_NEVER;
}

static void send_message(Lapic *lapic)
{
    if (lapic->message & MESSAGE_KIND) return; // it's for other CPUs, and there are none
    bool is_for_us;
    switch (MESSAGE_SHORTCUT(lapic->message)) {
    case TO_ITSELF:
    case TO_ALL:
        is_for_us = true;
        break;
    case TO_NUMBER: {
        uint32_t to = lapic->message_to >> 24;
        is_for_us = lapic->message & MESSAGE_BY_GROUP ? (to & lapic->group >> 24) != 0
                                                      : to == OUR_ID || to == 0xFF;
        break;
    }
    default: // to all others
        is_for_us = false;
        break;
    }
    if (is_for_us) set_bit(lapic->waiting, (uint8_t)lapic->message, true);
}

void lapic_write(Lapic *lapic, uint32_t offset, uint32_t value, uint64_t now)
{
    if (offset >= LAPIC_LINES && offset < LAPIC_LINES + LAPIC_LINE_COUNT * 0x10 && offset % 16 == 0) {
        int line = (offset - LAPIC_LINES) / 0x10;
        if (!(lapic->on_switch & IS_ON)) value |= LINE_IS_OFF; // so it stays until it's turned on
        lapic->lines[line] = value;
        return;
    }
    switch (offset) {
    case LAPIC_PRIORITY:
        lapic->priority = value & 0xFF;
        break;
    case LAPIC_DONE: {
        int vector = highest(lapic->working);
        if (vector >= 0) set_bit(lapic->working, (uint8_t)vector, false);
        break;
    }
    case LAPIC_GROUP:
        lapic->group = value & 0xFF000000;
        break;
    case LAPIC_GROUP_KIND:
        lapic->group_kind = value | 0x0FFFFFFF;
        break;
    case LAPIC_SWITCH:
        lapic->on_switch = value & 0x1FF;
        if (value & IS_ON) break;
        for (int i = 0; i < LAPIC_LINE_COUNT; i++) lapic->lines[i] |= LINE_IS_OFF;
        break;
    case LAPIC_MESSAGE:
        lapic->message = value & ~0x1000u; // that bit says "still on its way". Ours arrive at once
        send_message(lapic);
        break;
    case LAPIC_MESSAGE_TO:
        lapic->message_to = value;
        break;
    case LAPIC_START:
        lapic->start = value;
        start_timer(lapic, now);
        break;
    case LAPIC_DIVIDE:
        lapic->divide = value & 0xB;
        start_timer(lapic, now);
        break;
    default:
        break; // the others can't be changed
    }
}

uint32_t lapic_read(const Lapic *lapic, uint32_t offset, uint64_t now)
{
    if (offset % 16) return 0; // the space between two registers
    if (offset >= LAPIC_LINES && offset < LAPIC_LINES + LAPIC_LINE_COUNT * 0x10) {
        return lapic->lines[(offset - LAPIC_LINES) / 0x10];
    }
    if (offset >= LAPIC_WORKING && offset < LAPIC_WORKING + 0x80) {
        return lapic->working[(offset - LAPIC_WORKING) / 0x10];
    }
    if (offset >= LAPIC_WAITING && offset < LAPIC_WAITING + 0x80) {
        return lapic->waiting[(offset - LAPIC_WAITING) / 0x10];
    }
    switch (offset) {
    case LAPIC_ID: return OUR_ID << 24;
    case LAPIC_VERSION: return OUR_VERSION;
    case LAPIC_PRIORITY: return lapic->priority;
    case LAPIC_LEVEL: return level(lapic);
    case LAPIC_GROUP: return lapic->group;
    case LAPIC_GROUP_KIND: return lapic->group_kind;
    case LAPIC_SWITCH: return lapic->on_switch;
    case LAPIC_MESSAGE: return lapic->message;
    case LAPIC_MESSAGE_TO: return lapic->message_to;
    case LAPIC_START: return lapic->start;
    case LAPIC_COUNT: return count_now(lapic, now);
    case LAPIC_DIVIDE: return lapic->divide;
    default: return 0; // LAPIC_ERRORS too: we make none
    }
}

void lapic_update(Lapic *lapic, uint64_t now)
{
    if (now < lapic->next_tick) return;
    uint32_t line = lapic->lines[LAPIC_LINE_TIMER];
    if (!(line & LINE_IS_OFF)) set_bit(lapic->waiting, (uint8_t)line, true);
    if (line & LINE_REPEATS) {
        // If we're so late that more ticks are due, those are lost, as on a real one.
        uint64_t whole = whole_time(lapic);
        lapic->next_tick = now + whole - (now - lapic->started) % whole;
    } else {
        lapic->next_tick = LAPIC_NEVER;
    }
}

uint64_t lapic_next_tick(const Lapic *lapic)
{
    // While the line is off, a tick changes nothing that we couldn't find out later.
    return lapic->lines[LAPIC_LINE_TIMER] & LINE_IS_OFF ? LAPIC_NEVER : lapic->next_tick;
}

bool lapic_has_interrupt(const Lapic *lapic)
{
    if (!(lapic->on_switch & IS_ON)) return false;
    int vector = highest(lapic->waiting);
    return vector >= 0 && ((uint32_t)vector & 0xF0) > (level(lapic) & 0xF0);
}

uint8_t lapic_take_interrupt(Lapic *lapic)
{
    uint8_t vector = (uint8_t)highest(lapic->waiting);
    set_bit(lapic->waiting, vector, false);
    set_bit(lapic->working, vector, true);
    return vector;
}

bool lapic_lets_pic_through(const Lapic *lapic)
{
    uint32_t line = lapic->lines[LAPIC_LINE_PIC];
    return !(line & LINE_IS_OFF) && (line & LINE_KIND) == LINE_ASKS_PIC;
}
