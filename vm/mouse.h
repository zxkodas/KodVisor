// A PS/2 mouse, the round plug next to the keyboard's. It sits at the other end of the keyboard
// chip's second cable, and the guest talks to it through that chip. When it moves, it sends a
// "packet": 3 bytes with the buttons and how far it went. It's plain C, so the tests can use it
// alone.
#ifndef MOUSE_H
#define MOUSE_H

#include <stdbool.h>
#include <stdint.h>

// The buttons, with the bits that they have in a packet.
#define MOUSE_LEFT 0x01
#define MOUSE_RIGHT 0x02
#define MOUSE_MIDDLE 0x04

#define MOUSE_BYTE_ROOM 16

typedef struct {
    bool reporting;   // the guest wants packets. After a reset, it doesn't
    bool has_wheel;   // the guest knows about the wheel, so packets have a 4th byte
    uint8_t command;  // this command waits for its second byte, or 0
    uint8_t rate;     // packets per second that the guest asked for. We send them at once
    uint8_t resolution;
    bool scaled;      // "scaling 2:1". We only remember it, so the guest can read it
    uint8_t rates[3]; // the last three rates. Some of them unlock the wheel
    uint8_t buttons;  // those that the guest knows to be down
    uint8_t held;     // those that are down now
    int x, y, wheel;  // movement that the guest doesn't know about yet
    uint8_t bytes[MOUSE_BYTE_ROOM]; // on their way to the guest
    int count;
    bool sends_packet; // those bytes are a packet, not answers
} Mouse;

void mouse_init(Mouse *mouse);

// The guest sends a byte to the mouse.
void mouse_write(Mouse *mouse, uint8_t value);

// The user moves the mouse or presses its buttons. The numbers are as Windows gives them: y
// grows downwards, and "wheel" counts steps away from the user. "buttons" are those that are
// down now.
void mouse_move(Mouse *mouse, int x, int y, int wheel, uint8_t buttons);

// Gives the next byte for the guest, and returns false if there is none.
bool mouse_take(Mouse *mouse, uint8_t *byte);

#endif
