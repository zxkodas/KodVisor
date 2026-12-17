// A serial port like the 16550 chip of old PCs. For now it only sends.
#include "devices.h"

// What each of the 8 ports is for. We list only the ones we need.
enum {
    DATA = 0,         // a character to send
    LINE_CONTROL = 3,
    LINE_STATUS = 5
};

#define SPEED_MODE 0x80    // in LINE_CONTROL: port 0 and 1 now set the speed
#define READY_TO_SEND 0x60 // in LINE_STATUS: the last character has left

void serial_init(Serial *serial, void *context, void (*write_char)(void *context, char c))
{
    *serial = (Serial){.context = context, .write_char = write_char};
}

void serial_write(Serial *serial, uint16_t offset, uint8_t value)
{
    switch (offset) {
    case DATA:
        // Guests set a speed before they send. Ours is always instant, so we
        // ignore it, but we must not print it as if it were a character.
        if (!(serial->line_control & SPEED_MODE)) {
            serial->write_char(serial->context, (char)value);
        }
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
    switch (offset) {
    case LINE_CONTROL: return serial->line_control;
    case LINE_STATUS: return READY_TO_SEND;
    default: return 0;
    }
}
