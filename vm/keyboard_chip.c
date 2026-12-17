#include "keyboard_chip.h"

#include <string.h>

// What the guest sees when it reads the command port.
#define STATUS_HAS_OUTPUT 0x01
#define STATUS_TESTED 0x04   // the same bit as in the settings
#define STATUS_UNLOCKED 0x10 // old PCs had a lock with a real key for the keyboard
#define STATUS_FROM_MOUSE 0x20

// The bits of the settings.
#define CONFIG_CALL 0x01         // interrupt when a byte comes
#define CONFIG_MOUSE_CALL 0x02   // the same, for a byte from the mouse
#define CONFIG_TESTED 0x04       // the PC has tested its parts
#define CONFIG_KEYBOARD_OFF 0x10 // the keyboard has to wait
#define CONFIG_MOUSE_OFF 0x20
#define CONFIG_TRANSLATE 0x40    // see "translated"

// Commands for the chip, written to the command port. Those with a star have a second byte,
// which the guest writes to the data port.
enum {
    READ_CONFIG = 0x20,
    WRITE_CONFIG = 0x60, // *
    MOUSE_OFF = 0xA7,
    MOUSE_ON = 0xA8,
    TEST_MOUSE_CABLE = 0xA9,
    TEST_CHIP = 0xAA,
    TEST_KEYBOARD_CABLE = 0xAB,
    KEYBOARD_OFF = 0xAD,
    KEYBOARD_ON = 0xAE,
    READ_WIRES = 0xD0,
    WRITE_WIRES = 0xD1, // *
    SAY_AS_KEYBOARD = 0xD2, // * the guest gets this byte back
    SAY_AS_MOUSE = 0xD3, // *
    SEND_TO_MOUSE = 0xD4, // *
    RESTART = 0xFE
};

// The chip also has wires to other parts of the PC.
#define WIRE_RUN 0x01       // the PC restarts when this one is off
#define WIRE_ALL_MEMORY 0x02 // for programs from before 1984. Ours is always on

// Commands for the keyboard itself, written to the data port.
enum {
    SET_LIGHTS = 0xED, // * Caps Lock and so on. Ours has no lights
    ECHO = 0xEE,
    CHOOSE_CODES = 0xF0, // * which scan codes it uses. 0 asks for the number
    WHO_ARE_YOU = 0xF2,
    SET_REPEAT = 0xF3, // * how fast a key repeats. Windows already does that for us
    START_SCANNING = 0xF4,
    STOP_SCANNING = 0xF5,
    SET_DEFAULTS = 0xF6,
    SAY_AGAIN = 0xFE,
    RESET = 0xFF
};

#define OK 0xFA // the keyboard's answer to a command
#define NOT_UNDERSTOOD 0xFE
#define TEST_PASSED 0xAA // after a reset

void keyboard_chip_init(KeyboardChip *chip)
{
    // As a BIOS leaves it, because KodasOS and Linux start without one.
    *chip = (KeyboardChip){
        .config = CONFIG_CALL | CONFIG_TESTED | CONFIG_TRANSLATE, .scanning = true
    };
    mouse_init(&chip->mouse);
}

static void answer(KeyboardChip *chip, uint8_t value)
{
    // A guest that gives many commands without reading the answers loses some.
    if (chip->answer_count < KEYBOARD_ANSWER_ROOM) chip->answers[chip->answer_count++] = value;
}

// Keyboards since 1984 use newer scan codes ("set 2"), and the chip translates them into those
// of the first PC ("set 1"), so old programs still work. Windows gives us the old ones, so the
// keys need no translation. But the chip can't tell keys from answers, and changes some of
// those too. Guests know that.
static uint8_t translated(const KeyboardChip *chip, uint8_t original, uint8_t translation)
{
    return chip->config & CONFIG_TRANSLATE ? translation : original;
}

static void write_to_keyboard(KeyboardChip *chip, uint8_t value)
{
    chip->config &= ~CONFIG_KEYBOARD_OFF; // talking to it turns it on
    uint8_t command = chip->keyboard_command;
    if (command) { // this is its second byte
        chip->keyboard_command = 0;
        answer(chip, OK);
        if (command == CHOOSE_CODES && value == 0) answer(chip, translated(chip, 0x02, 0x41));
        return;
    }
    switch (value) {
    case SET_LIGHTS:
    case CHOOSE_CODES:
    case SET_REPEAT:
        chip->keyboard_command = value;
        answer(chip, OK);
        break;
    case ECHO:
        answer(chip, ECHO);
        break;
    case WHO_ARE_YOU:
        answer(chip, OK);
        answer(chip, 0xAB); // these two mean "a normal keyboard"
        answer(chip, translated(chip, 0x83, 0x41));
        break;
    case START_SCANNING:
    case SET_DEFAULTS:
        chip->scanning = true;
        answer(chip, OK);
        break;
    case STOP_SCANNING:
        chip->scanning = false;
        chip->key_count = 0;
        answer(chip, OK);
        break;
    case SAY_AGAIN:
        answer(chip, chip->output);
        break;
    case RESET:
        chip->scanning = true;
        chip->key_count = 0;
        answer(chip, OK);
        answer(chip, TEST_PASSED);
        break;
    default:
        answer(chip, NOT_UNDERSTOOD);
        break;
    }
}

static void write_config(KeyboardChip *chip, uint8_t value)
{
    uint8_t call = chip->from_mouse ? CONFIG_MOUSE_CALL : CONFIG_CALL;
    bool called = chip->config & call;
    chip->config = value;
    // The byte that is already there calls too, now that the guest wants to hear about it.
    if (!called && (value & call) && chip->has_output) chip->must_call = true;
}

static void write_command(KeyboardChip *chip, uint8_t value)
{
    chip->chip_command = 0;
    switch (value) {
    case READ_CONFIG: answer(chip, chip->config); break;
    case MOUSE_OFF: chip->config |= CONFIG_MOUSE_OFF; break;
    case MOUSE_ON: chip->config &= ~CONFIG_MOUSE_OFF; break;
    case TEST_MOUSE_CABLE: answer(chip, 0x00); break; // passed
    case TEST_CHIP:
        chip->config |= CONFIG_TESTED;
        answer(chip, 0x55); // passed
        break;
    case TEST_KEYBOARD_CABLE: answer(chip, 0x00); break; // passed
    case KEYBOARD_OFF: chip->config |= CONFIG_KEYBOARD_OFF; break;
    case KEYBOARD_ON: chip->config &= ~CONFIG_KEYBOARD_OFF; break;
    case READ_WIRES: answer(chip, WIRE_RUN | WIRE_ALL_MEMORY); break;
    case RESTART: chip->restart = true; break;
    case WRITE_CONFIG:
    case WRITE_WIRES:
    case SAY_AS_KEYBOARD:
    case SAY_AS_MOUSE:
    case SEND_TO_MOUSE:
        chip->chip_command = value;
        break;
    default: break; // real chips ignore what they don't know
    }
}

static void write_data(KeyboardChip *chip, uint8_t value)
{
    uint8_t command = chip->chip_command;
    chip->chip_command = 0;
    switch (command) {
    case WRITE_CONFIG: write_config(chip, value); break;
    case WRITE_WIRES:
        if (!(value & WIRE_RUN)) chip->restart = true;
        break;
    case SAY_AS_KEYBOARD: answer(chip, value); break;
    // Guests use this to test the mouse's cable: the byte comes back with the mark "mouse".
    case SAY_AS_MOUSE:
        chip->echo = value;
        chip->has_echo = true;
        break;
    case SEND_TO_MOUSE:
        chip->config &= ~CONFIG_MOUSE_OFF; // as with the keyboard, talking to it turns it on
        mouse_write(&chip->mouse, value);
        break;
    default: write_to_keyboard(chip, value); break;
    }
}

void keyboard_chip_write(KeyboardChip *chip, uint16_t port, uint8_t value)
{
    if (port == KEYBOARD_COMMAND_PORT) write_command(chip, value);
    else write_data(chip, value);
}

uint8_t keyboard_chip_read(KeyboardChip *chip, uint16_t port)
{
    if (port == KEYBOARD_COMMAND_PORT) {
        uint8_t status = STATUS_UNLOCKED | (chip->config & STATUS_TESTED);
        if (chip->has_output) status |= STATUS_HAS_OUTPUT;
        if (chip->has_output && chip->from_mouse) status |= STATUS_FROM_MOUSE;
        return status;
    }
    // Reading again gives the same byte, until the next one comes.
    chip->has_output = false;
    chip->must_call = false;
    return chip->output;
}

bool keyboard_chip_press(KeyboardChip *chip, uint16_t key, bool is_down)
{
    if (!chip->scanning) return true; // the guest doesn't want it

    uint8_t bytes[6];
    int count = 0;
    if (key == KEY_PAUSE) {
        // It says everything when it goes down, and nothing when it comes up.
        if (!is_down) return true;
        static const uint8_t pause[6] = {0xE1, 0x1D, 0x45, 0xE1, 0x9D, 0xC5};
        memcpy(bytes, pause, sizeof(pause));
        count = sizeof(pause);
    } else {
        if (key & KEY_EXTENDED) bytes[count++] = 0xE0;
        bytes[count++] = (uint8_t)((key & 0x7F) | (is_down ? 0 : 0x80));
    }
    // If the guest is stuck, new keys are lost. They can only fill half of the room. The other
    // half is for keys that come up: if one of those were lost, the guest would think that the
    // user holds it forever.
    int room = is_down ? KEYBOARD_KEY_ROOM / 2 : KEYBOARD_KEY_ROOM;
    if (chip->key_count + count > room) return false;
    memcpy(chip->keys + chip->key_count, bytes, count);
    chip->key_count += count;
    return true;
}

static uint8_t take_first(uint8_t *bytes, int *count)
{
    uint8_t first = bytes[0];
    memmove(bytes, bytes + 1, --*count);
    return first;
}

ChipCall keyboard_chip_update(KeyboardChip *chip, bool takes_input)
{
    if (!chip->has_output) {
        chip->from_mouse = false;
        if (chip->answer_count) {
            chip->output = take_first(chip->answers, &chip->answer_count);
            chip->has_output = true;
        } else if (chip->has_echo) { // it comes from the chip, so the guest can't stop it
            chip->output = chip->echo;
            chip->has_echo = false;
            chip->has_output = true;
            chip->from_mouse = true;
        } else if (chip->key_count && takes_input && !(chip->config & CONFIG_KEYBOARD_OFF)) {
            chip->output = take_first(chip->keys, &chip->key_count);
            chip->has_output = true;
        } else if (takes_input && !(chip->config & CONFIG_MOUSE_OFF)
                   && mouse_take(&chip->mouse, &chip->output)) {
            chip->has_output = true;
            chip->from_mouse = true;
        }
        uint8_t call = chip->from_mouse ? CONFIG_MOUSE_CALL : CONFIG_CALL;
        if (chip->has_output) chip->must_call = chip->config & call;
    }
    if (!chip->must_call) return CHIP_CALLS_NOBODY;
    chip->must_call = false;
    return chip->from_mouse ? CHIP_CALLS_MOUSE : CHIP_CALLS_KEYBOARD;
}
