// The keyboard chip, like the 8042 chip of old PCs, together with the keyboard at the other
// end of its cable. It tells the guest each time a key goes down, and again when it comes up.
// Since 1987, it has a second cable, for a mouse (see mouse.h). It's plain C, so the tests can
// use it alone.
#ifndef KEYBOARD_CHIP_H
#define KEYBOARD_CHIP_H

#include "mouse.h"

#include <stdbool.h>
#include <stdint.h>

#define KEYBOARD_DATA_PORT 0x60
#define KEYBOARD_COMMAND_PORT 0x64

// A scan code is the number of a key. It depends on where the key is, not on the letter
// printed on it: the guest chooses the language. The first PCs had 83 keys with one byte each.
// Keys that came later, such as the arrows, have the byte 0xE0 before it.
#define KEY_EXTENDED 0xE000 // add this to the codes of the later keys
#define KEY_PAUSE 0xE11D    // this key is different from all the others

#define KEYBOARD_ANSWER_ROOM 8
#define KEYBOARD_KEY_ROOM 256

typedef struct {
    uint8_t config;    // the chip's settings. The guest reads and writes this byte
    uint8_t output;    // the byte that the guest reads next
    bool has_output;   // the guest hasn't read it yet
    bool from_mouse;   // "output" came from the mouse. The guest can see that
    uint8_t echo;      // a byte that the chip says as if it came from the mouse
    bool has_echo;
    bool must_call;    // and the CPU hasn't been told yet
    bool restart;      // the guest wants the PC to start again. This chip has a wire for that
    bool scanning;     // the keyboard tells about its keys
    uint8_t chip_command;     // this command waits for its second byte, or 0
    uint8_t keyboard_command; // the same, for a command to the keyboard
    // Bytes on their way to "output". Answers to commands go before keys.
    uint8_t answers[KEYBOARD_ANSWER_ROOM];
    uint8_t keys[KEYBOARD_KEY_ROOM];
    int answer_count;
    int key_count;
    Mouse mouse;
} KeyboardChip;

// Which interrupt the chip wants: the keyboard's (IRQ 1), or the mouse's (IRQ 12).
typedef enum { CHIP_CALLS_NOBODY, CHIP_CALLS_KEYBOARD, CHIP_CALLS_MOUSE } ChipCall;

void keyboard_chip_init(KeyboardChip *chip);

// "port" is one of the two above.
void keyboard_chip_write(KeyboardChip *chip, uint16_t port, uint8_t value);
uint8_t keyboard_chip_read(KeyboardChip *chip, uint16_t port);

// A key goes down or comes up. Returns false if there's no room for it.
bool keyboard_chip_press(KeyboardChip *chip, uint16_t key, bool is_down);

// Moves the next byte to "output", if it's free. "takes_input" says whether it can be a key or a
// byte from the mouse. Returns each interrupt once, when it's due. Call it after every change.
ChipCall keyboard_chip_update(KeyboardChip *chip, bool takes_input);

#endif
