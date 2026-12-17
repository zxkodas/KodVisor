// Tests the mouse alone, behind the keyboard chip. The tests move it, and play the part of the
// guest.
#include "keyboard_chip.h"
#include "tests.h"

#define NOTHING 0x1000 // no byte is that big
#define MOUSE 0x100    // added to a byte that has the mark "from the mouse"
#define COUNT(array) (int)(sizeof(array) / sizeof((array)[0]))

static void command(KeyboardChip *chip, uint8_t value)
{
    keyboard_chip_write(chip, KEYBOARD_COMMAND_PORT, value);
}

static void send(KeyboardChip *chip, uint8_t value)
{
    keyboard_chip_write(chip, KEYBOARD_DATA_PORT, value);
}

static void to_mouse(KeyboardChip *chip, uint8_t value)
{
    command(chip, 0xD4);
    send(chip, value);
}

static int next_byte(KeyboardChip *chip)
{
    keyboard_chip_update(chip, true);
    uint8_t status = keyboard_chip_read(chip, KEYBOARD_COMMAND_PORT);
    if (!(status & 0x01)) return NOTHING;
    return keyboard_chip_read(chip, KEYBOARD_DATA_PORT) | (status & 0x20 ? MOUSE : 0);
}

static void expect(KeyboardChip *chip, const int *bytes, int count)
{
    for (int i = 0; i < count; i++) CHECK(next_byte(chip), bytes[i]);
    CHECK(next_byte(chip), NOTHING);
}

#define EXPECT(chip, ...) do { \
        const int bytes[] = {__VA_ARGS__}; \
        expect(chip, bytes, COUNT(bytes)); \
    } while (0)

static void test_commands(void)
{
    KeyboardChip chip;
    keyboard_chip_init(&chip);
    command(&chip, 0xA9); // test the cable
    EXPECT(&chip, 0x00); // passed. The chip says that, not the mouse
    command(&chip, 0xD3);
    send(&chip, 0x5A);
    EXPECT(&chip, 0x5A | MOUSE);

    to_mouse(&chip, 0xFF); // reset
    EXPECT(&chip, 0xFA | MOUSE, 0xAA | MOUSE, 0x00 | MOUSE);
    to_mouse(&chip, 0xF2); // who are you?
    EXPECT(&chip, 0xFA | MOUSE, 0x00 | MOUSE);
    to_mouse(&chip, 0xE9); // the state: nothing reported, resolution 2, 100 packets per second
    EXPECT(&chip, 0xFA | MOUSE, 0x00 | MOUSE, 0x02 | MOUSE, 100 | MOUSE);
    to_mouse(&chip, 0x12); // doesn't exist
    EXPECT(&chip, 0xFE | MOUSE);

    // The secret knock for the wheel.
    static const uint8_t rates[] = {200, 100, 80};
    for (int i = 0; i < COUNT(rates); i++) {
        to_mouse(&chip, 0xF3);
        to_mouse(&chip, rates[i]);
        EXPECT(&chip, 0xFA | MOUSE, 0xFA | MOUSE);
    }
    to_mouse(&chip, 0xF2);
    EXPECT(&chip, 0xFA | MOUSE, 0x03 | MOUSE);
    to_mouse(&chip, 0xFF); // a reset forgets it
    EXPECT(&chip, 0xFA | MOUSE, 0xAA | MOUSE, 0x00 | MOUSE);
}

static void test_packets(void)
{
    KeyboardChip chip;
    keyboard_chip_init(&chip);
    mouse_move(&chip.mouse, 5, 5, 0, MOUSE_LEFT); // the guest doesn't want packets yet
    CHECK(next_byte(&chip), NOTHING);
    to_mouse(&chip, 0xF4);
    EXPECT(&chip, 0xFA | MOUSE);

    // Right and up. In a packet, y grows upwards. The left button is still down.
    mouse_move(&chip.mouse, 3, -2, 0, MOUSE_LEFT);
    EXPECT(&chip, 0x09 | MOUSE, 0x03 | MOUSE, 0x02 | MOUSE);
    // Too far for one packet: -300 is -255 and -45. Then the left button comes up.
    mouse_move(&chip.mouse, -300, 0, 0, 0);
    EXPECT(&chip, 0x18 | MOUSE, 0x01 | MOUSE, 0x00 | MOUSE,
                  0x18 | MOUSE, 0xD3 | MOUSE, 0x00 | MOUSE);
    // Two moves before the guest reads become one packet. The wheel needs the knock.
    mouse_move(&chip.mouse, 1, 1, 0, MOUSE_RIGHT | MOUSE_MIDDLE);
    mouse_move(&chip.mouse, 1, 1, 2, MOUSE_RIGHT | MOUSE_MIDDLE);
    EXPECT(&chip, 0x2E | MOUSE, 0x02 | MOUSE, 0xFE | MOUSE);
    mouse_move(&chip.mouse, 0, 0, 1, MOUSE_RIGHT | MOUSE_MIDDLE);
    CHECK(next_byte(&chip), NOTHING);

    static const uint8_t rates[] = {200, 100, 80};
    for (int i = 0; i < COUNT(rates); i++) {
        to_mouse(&chip, 0xF3);
        to_mouse(&chip, rates[i]);
    }
    for (int i = 0; i < 2 * COUNT(rates); i++) CHECK(next_byte(&chip), 0xFA | MOUSE);
    mouse_move(&chip.mouse, 0, 0, 2, 0); // two steps away from the user: -2 in the packet
    EXPECT(&chip, 0x08 | MOUSE, 0x00 | MOUSE, 0x00 | MOUSE, 0xFE | MOUSE);

    to_mouse(&chip, 0xF5); // be quiet
    mouse_move(&chip.mouse, 4, 4, 0, 0);
    EXPECT(&chip, 0xFA | MOUSE);
}

static void test_calls(void)
{
    KeyboardChip chip;
    keyboard_chip_init(&chip);
    to_mouse(&chip, 0xF4);
    // Without the bit for the mouse's interrupt, the byte waits. It calls when the guest turns
    // that on. A key never uses that interrupt.
    CHECK(keyboard_chip_update(&chip, true), CHIP_CALLS_NOBODY);
    command(&chip, 0x60);
    send(&chip, 0x47);
    CHECK(keyboard_chip_update(&chip, true), CHIP_CALLS_MOUSE);
    CHECK(keyboard_chip_read(&chip, KEYBOARD_DATA_PORT), 0xFA);
    keyboard_chip_press(&chip, 0x1E, true);
    CHECK(keyboard_chip_update(&chip, true), CHIP_CALLS_KEYBOARD);
    CHECK(keyboard_chip_read(&chip, KEYBOARD_DATA_PORT), 0x1E);

    // The guest is busy with the previous byte, or has turned the mouse off.
    mouse_move(&chip.mouse, 1, 0, 0, 0);
    CHECK(keyboard_chip_update(&chip, false), CHIP_CALLS_NOBODY);
    command(&chip, 0xA7);
    CHECK(keyboard_chip_update(&chip, true), CHIP_CALLS_NOBODY);
    command(&chip, 0xA8);
    CHECK(keyboard_chip_update(&chip, true), CHIP_CALLS_MOUSE);
    CHECK(keyboard_chip_read(&chip, KEYBOARD_COMMAND_PORT) & 0x21, 0x21);
}

// The guest is stuck, and the user moves the mouse like crazy.
static void test_stuck(void)
{
    KeyboardChip chip;
    keyboard_chip_init(&chip);
    to_mouse(&chip, 0xF4);
    EXPECT(&chip, 0xFA | MOUSE);
    for (int i = 0; i < 100000; i++) mouse_move(&chip.mouse, 1000, 0, 0, 0);
    int packets = 0;
    while (next_byte(&chip) != NOTHING) packets++;
    CHECK(packets, 3 * 40); // it remembers at most 10000 steps: 39 packets of 255, and the rest
}

void test_mouse(void)
{
    test_commands();
    test_packets();
    test_calls();
    test_stuck();
}
