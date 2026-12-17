// A serial port like the 16550 chip of old PCs.
#include "devices.h"

// What each of the 8 ports is for. We list only the ones we need.
enum {
    DATA = 0,             // write: a character to send. Read: the one that arrived
    INTERRUPT_ENABLE = 1, // when to call the CPU
    LINE_CONTROL = 3,
    LINE_STATUS = 5
};

#define CALL_ON_INPUT 0x01 // in INTERRUPT_ENABLE: when a character arrives
#define SPEED_MODE 0x80    // in LINE_CONTROL: port 0 and 1 now set the speed
#define HAS_INPUT 0x01     // in LINE_STATUS: a character arrived, and nobody read it yet
#define READY_TO_SEND 0x60 // in LINE_STATUS: the last character has left

void serial_init(Serial *serial, void *context, void (*write_char)(void *context, char c))
{
    *serial = (Serial){.context = context, .write_char = write_char};
}

// Guests set a speed before they use the port. Ours is always instant, so we ignore
// it, but we must not mistake it for a character or for another setting.
static bool is_speed(const Serial *serial, uint16_t offset)
{
    return (serial->line_control & SPEED_MODE) && offset <= INTERRUPT_ENABLE;
}

void serial_write(Serial *serial, uint16_t offset, uint8_t value)
{
    if (is_speed(serial, offset)) return;
    switch (offset) {
    case DATA:
        serial->write_char(serial->context, (char)value);
        break;
    case INTERRUPT_ENABLE:
        // A character may have arrived before the guest was listening.
        if (!serial->call_on_input && serial->has_input) serial->must_call = true;
        serial->call_on_input = (value & CALL_ON_INPUT) != 0;
        if (!serial->call_on_input) serial->must_call = false;
        break;
    case LINE_CONTROL:
        serial->line_control = value;
        break;
    default:
        break; // settings that don't change anything for us
    }
}

uint8_t serial_read(Serial *serial, uint16_t offset)
{
    if (is_speed(serial, offset)) return 0;
    switch (offset) {
    case DATA:
        serial->has_input = false; // now there's room for the next one
        return serial->input;
    case LINE_CONTROL: return serial->line_control;
    case LINE_STATUS: return READY_TO_SEND | (serial->has_input ? HAS_INPUT : 0);
    default: return 0;
    }
}

bool serial_can_receive(const Serial *serial)
{
    return !serial->has_input;
}

void serial_receive(Serial *serial, char c)
{
    serial->input = (uint8_t)c;
    serial->has_input = true;
    serial->must_call = serial->call_on_input;
}

bool serial_take_call(Serial *serial)
{
    bool call = serial->must_call;
    serial->must_call = false;
    return call;
}
