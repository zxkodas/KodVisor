#include "mouse.h"

#include <string.h>

// Commands for the mouse. Those with a star have a second byte.
enum {
    SET_SCALING_1_TO_1 = 0xE6,
    SET_SCALING_2_TO_1 = 0xE7,
    SET_RESOLUTION = 0xE8, // *
    SAY_STATE = 0xE9,
    STREAM_MODE = 0xEA, // send packets by itself. That's the only mode we have
    WHO_ARE_YOU = 0xF2,
    SET_RATE = 0xF3, // *
    START_REPORTING = 0xF4,
    STOP_REPORTING = 0xF5,
    SET_DEFAULTS = 0xF6,
    RESET = 0xFF
};

#define OK 0xFA
#define NOT_UNDERSTOOD 0xFE
#define TEST_PASSED 0xAA

// "Who are you" gives one of these.
#define NORMAL_MOUSE 0x00
#define WHEEL_MOUSE 0x03 // Microsoft's IntelliMouse, from 1996

#define ALWAYS_ON 0x08 // in the first byte of a packet. It helps the guest find that byte
#define X_NEGATIVE 0x10
#define Y_NEGATIVE 0x20
#define BIGGEST_STEP 255 // a packet has 9 bits for each direction
#define MOST_SAVED 10000 // movement that waits for a stuck guest

static void set_defaults(Mouse *mouse)
{
    mouse->reporting = false;
    mouse->rate = 100;
    mouse->resolution = 2; // 4 steps per millimeter
    mouse->scaled = false;
    mouse->x = mouse->y = mouse->wheel = 0;
    mouse->buttons = mouse->held;
}

void mouse_init(Mouse *mouse)
{
    *mouse = (Mouse){0};
    set_defaults(mouse);
}

static void say(Mouse *mouse, uint8_t value)
{
    // A guest that gives many commands without reading the answers loses some.
    if (mouse->count < MOUSE_BYTE_ROOM) mouse->bytes[mouse->count++] = value;
}

// A guest that wants the wheel sets the rate to 200, 100 and 80, which makes no sense for other
// mice, and then asks "who are you". A mouse without a wheel just answers 0.
static void set_rate(Mouse *mouse, uint8_t value)
{
    mouse->rate = value;
    memmove(mouse->rates, mouse->rates + 1, 2);
    mouse->rates[2] = value;
    if (mouse->rates[0] == 200 && mouse->rates[1] == 100 && value == 80) mouse->has_wheel = true;
}

void mouse_write(Mouse *mouse, uint8_t value)
{
    uint8_t command = mouse->command;
    if (command) { // this is its second byte
        mouse->command = 0;
        if (command == SET_RATE) set_rate(mouse, value);
        else mouse->resolution = value & 3;
        say(mouse, OK);
        return;
    }
    // A packet that the guest hasn't read yet is gone: the answer must come first.
    if (mouse->sends_packet) mouse->count = 0;
    mouse->sends_packet = false;
    switch (value) {
    case SET_SCALING_1_TO_1:
    case SET_SCALING_2_TO_1:
        mouse->scaled = value == SET_SCALING_2_TO_1;
        say(mouse, OK);
        break;
    case SET_RESOLUTION:
    case SET_RATE:
        mouse->command = value;
        say(mouse, OK);
        break;
    case SAY_STATE: {
        // The buttons are in another order here: left, middle, right.
        uint8_t held = mouse->held;
        uint8_t buttons = (held & MOUSE_LEFT ? 4 : 0) | (held & MOUSE_MIDDLE ? 2 : 0)
                        | (held & MOUSE_RIGHT ? 1 : 0);
        say(mouse, OK);
        say(mouse, buttons | (mouse->reporting ? 0x20 : 0) | (mouse->scaled ? 0x10 : 0));
        say(mouse, mouse->resolution);
        say(mouse, mouse->rate);
        break;
    }
    case STREAM_MODE:
        say(mouse, OK);
        break;
    case WHO_ARE_YOU:
        say(mouse, OK);
        say(mouse, mouse->has_wheel ? WHEEL_MOUSE : NORMAL_MOUSE);
        break;
    case START_REPORTING:
    case STOP_REPORTING:
        mouse->reporting = value == START_REPORTING;
        mouse->x = mouse->y = mouse->wheel = 0;
        mouse->buttons = mouse->held;
        say(mouse, OK);
        break;
    case SET_DEFAULTS:
        set_defaults(mouse);
        say(mouse, OK);
        break;
    case RESET:
        set_defaults(mouse);
        mouse->has_wheel = false;
        say(mouse, OK);
        say(mouse, TEST_PASSED);
        say(mouse, NORMAL_MOUSE);
        break;
    default:
        say(mouse, NOT_UNDERSTOOD);
        break;
    }
}

static int limit(int value, int lowest, int highest)
{
    return value < lowest ? lowest : value > highest ? highest : value;
}

void mouse_move(Mouse *mouse, int x, int y, int wheel, uint8_t buttons)
{
    mouse->held = buttons;
    if (!mouse->reporting) {
        mouse->buttons = buttons;
        return; // the guest doesn't want to know
    }
    // In a packet, y grows upwards, and the wheel counts steps towards the user.
    mouse->x = limit(mouse->x + x, -MOST_SAVED, MOST_SAVED);
    mouse->y = limit(mouse->y - y, -MOST_SAVED, MOST_SAVED);
    if (mouse->has_wheel) mouse->wheel = limit(mouse->wheel - wheel, -MOST_SAVED, MOST_SAVED);
}

// Takes the next piece of the movement that waits. A big movement needs several packets.
static int take_step(int *saved, int biggest)
{
    int step = limit(*saved, -biggest, biggest);
    *saved -= step;
    return step;
}

static void send_packet(Mouse *mouse)
{
    int x = take_step(&mouse->x, BIGGEST_STEP), y = take_step(&mouse->y, BIGGEST_STEP);
    int wheel = take_step(&mouse->wheel, 7); // guests expect at most 8 steps at once
    mouse->buttons = mouse->held;
    say(mouse, mouse->buttons | ALWAYS_ON | (x < 0 ? X_NEGATIVE : 0) | (y < 0 ? Y_NEGATIVE : 0));
    say(mouse, (uint8_t)x); // the lowest 8 bits. The sign is in the first byte
    say(mouse, (uint8_t)y);
    if (mouse->has_wheel) say(mouse, (uint8_t)wheel);
    mouse->sends_packet = true;
}

bool mouse_take(Mouse *mouse, uint8_t *byte)
{
    // The packet is made when the guest has read everything before it. So a slow guest gets
    // fewer packets with bigger steps, and nothing is lost.
    bool changed = mouse->x || mouse->y || mouse->wheel || mouse->buttons != mouse->held;
    if (!mouse->count && mouse->reporting && changed) send_packet(mouse);
    if (!mouse->count) return false;
    *byte = mouse->bytes[0];
    memmove(mouse->bytes, mouse->bytes + 1, --mouse->count);
    return true;
}
