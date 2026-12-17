// Tests the keyboard chip alone. The tests press the keys, and play the part of the guest.
#include "devices.h"
#include "keyboard_chip.h"
#include "tests.h"

#define NOTHING 0x100 // no byte is that big

static void command(KeyboardChip *chip, uint8_t value)
{
    keyboard_chip_write(chip, KEYBOARD_COMMAND_PORT, value);
}

static void send(KeyboardChip *chip, uint8_t value)
{
    keyboard_chip_write(chip, KEYBOARD_DATA_PORT, value);
}

static int next_byte(KeyboardChip *chip)
{
    keyboard_chip_update(chip, true);
    if (!(keyboard_chip_read(chip, KEYBOARD_COMMAND_PORT) & 1)) return NOTHING;
    return keyboard_chip_read(chip, KEYBOARD_DATA_PORT);
}

static void test_keys(void)
{
    KeyboardChip chip;
    keyboard_chip_init(&chip);
    CHECK(next_byte(&chip), NOTHING);

    keyboard_chip_press(&chip, 0x1E, true); // the key A
    keyboard_chip_press(&chip, 0x1E, false);
    keyboard_chip_press(&chip, KEY_EXTENDED | 0x48, true); // the arrow up
    keyboard_chip_press(&chip, KEY_EXTENDED | 0x48, false);
    keyboard_chip_press(&chip, KEY_PAUSE, true);
    keyboard_chip_press(&chip, KEY_PAUSE, false);
    const uint8_t expected[] = {0x1E, 0x9E, 0xE0, 0x48, 0xE0, 0xC8,
                                0xE1, 0x1D, 0x45, 0xE1, 0x9D, 0xC5};
    for (int i = 0; i < sizeof(expected); i++) CHECK(next_byte(&chip), expected[i]);
    CHECK(next_byte(&chip), NOTHING);
}

static void test_calls(void)
{
    KeyboardChip chip;
    keyboard_chip_init(&chip);
    keyboard_chip_press(&chip, 0x1E, true);
    keyboard_chip_press(&chip, 0x1E, false);
    CHECK(keyboard_chip_update(&chip, false), false); // the guest isn't done with another key
    CHECK(keyboard_chip_update(&chip, true), true);
    CHECK(keyboard_chip_update(&chip, true), false); // only once for each byte
    CHECK(keyboard_chip_read(&chip, KEYBOARD_DATA_PORT), 0x1E);
    CHECK(keyboard_chip_read(&chip, KEYBOARD_DATA_PORT), 0x1E); // the same again
    CHECK(keyboard_chip_update(&chip, true), true);

    // Without interrupts, the byte waits. It calls when the guest turns them on.
    keyboard_chip_read(&chip, KEYBOARD_DATA_PORT);
    command(&chip, 0x60);
    send(&chip, 0x44);
    keyboard_chip_press(&chip, 0x30, true);
    CHECK(keyboard_chip_update(&chip, true), false);
    command(&chip, 0x60);
    send(&chip, 0x45);
    CHECK(keyboard_chip_update(&chip, true), true);
    CHECK(next_byte(&chip), 0x30);

    // While the keyboard is off, keys wait, but the chip still answers.
    command(&chip, 0xAD);
    keyboard_chip_press(&chip, 0x31, true);
    CHECK(next_byte(&chip), NOTHING);
    command(&chip, 0x20);
    CHECK(next_byte(&chip), 0x55);
    command(&chip, 0xAE);
    CHECK(next_byte(&chip), 0x31);
}

static void test_commands(void)
{
    KeyboardChip chip;
    keyboard_chip_init(&chip);
    command(&chip, 0xAA);
    CHECK(next_byte(&chip), 0x55);
    command(&chip, 0xAB);
    CHECK(next_byte(&chip), 0x00);
    command(&chip, 0xA9); // the mouse: there is none
    CHECK(next_byte(&chip) != 0, true);
    command(&chip, 0xD4); // a command for it. The chip says that nobody understood
    send(&chip, 0xFF);
    CHECK(next_byte(&chip), 0xFE);
    CHECK(next_byte(&chip), NOTHING);
    command(&chip, 0xD2);
    send(&chip, 0x77);
    CHECK(next_byte(&chip), 0x77);

    send(&chip, 0xFF); // reset
    CHECK(next_byte(&chip), 0xFA);
    CHECK(next_byte(&chip), 0xAA);
    send(&chip, 0xF2); // who are you?
    CHECK(next_byte(&chip), 0xFA);
    CHECK(next_byte(&chip), 0xAB);
    CHECK(next_byte(&chip), 0x41);
    send(&chip, 0xED); // the lights. The second byte isn't a command
    CHECK(next_byte(&chip), 0xFA);
    send(&chip, 0x02);
    CHECK(next_byte(&chip), 0xFA);
    send(&chip, 0x02);
    CHECK(next_byte(&chip), 0xFE); // and here it's one that doesn't exist

    send(&chip, 0xF5); // be quiet
    CHECK(next_byte(&chip), 0xFA);
    CHECK(keyboard_chip_press(&chip, 0x1E, true), true);
    send(&chip, 0xF4);
    CHECK(next_byte(&chip), 0xFA);
    CHECK(next_byte(&chip), NOTHING);

    CHECK(chip.restart, false);
    command(&chip, 0xFE);
    CHECK(chip.restart, true);
    keyboard_chip_init(&chip);
    command(&chip, 0xD1); // the other way to restart
    send(&chip, 0x03);
    CHECK(chip.restart, false);
    command(&chip, 0xD1);
    send(&chip, 0x02);
    CHECK(chip.restart, true);
}

// The guest is stuck, and the user presses keys like crazy.
static void test_full(void)
{
    KeyboardChip chip;
    keyboard_chip_init(&chip);
    int pressed = 0;
    while (pressed < 1000 && keyboard_chip_press(&chip, KEY_EXTENDED | 0x48, true)) pressed++;
    CHECK(pressed, 64);
    CHECK(keyboard_chip_press(&chip, KEY_PAUSE, true), false);
    // Every key that went down can still come up.
    for (int i = 0; i < pressed; i++) {
        CHECK(keyboard_chip_press(&chip, KEY_EXTENDED | 0x48, false), true);
    }
    CHECK(keyboard_chip_press(&chip, 0x1E, false), false);
    for (int i = 0; i < 100; i++) send(&chip, 0xEE); // and nobody reads the answers
    CHECK(next_byte(&chip), 0xEE);
}

// A call that isn't needed anymore must not reach the CPU.
static void test_cancel(void)
{
    Pic pic;
    pic_init(&pic);
    pic_write(&pic.main, 1, 0);
    pic_write(&pic.second, 1, 0);
    pic_raise(&pic, IRQ_KEYBOARD);
    pic_raise(&pic, 12);
    pic_cancel(&pic, IRQ_KEYBOARD);
    CHECK(pic_is_waiting(&pic, IRQ_KEYBOARD), false);
    CHECK(pic_is_waiting(&pic, 12), true);
    pic_cancel(&pic, 12);
    CHECK(pic_has_interrupt(&pic), false);
    pic_raise(&pic, IRQ_KEYBOARD);
    pic_take_interrupt(&pic);
    CHECK(pic_is_in_service(&pic, IRQ_KEYBOARD), true);
    pic_write(&pic.main, 0, 0x20); // done
    CHECK(pic_is_in_service(&pic, IRQ_KEYBOARD), false);
}

void test_keyboard(void)
{
    test_keys();
    test_calls();
    test_commands();
    test_full();
    test_cancel();
}
