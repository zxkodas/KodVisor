// The devices inside the VM. They are plain C and don't know about Windows or the
// hypervisor, so the tests can use them alone.
#ifndef DEVICES_H
#define DEVICES_H

#include <stdbool.h>
#include <stdint.h>

// --- Serial port ---
// Sends text one character at a time. Old PCs had it as a socket on the back.
// Today it's the simplest way for a guest to talk to us.

#define SERIAL_PORT 0x3F8   // where every PC has its first serial port
#define SERIAL_PORT_COUNT 8 // it uses 8 ports in a row, one per setting

typedef struct {
    void *context; // passed to write_char
    void (*write_char)(void *context, char c);
    uint8_t line_control; // how characters are sent. Bit 7 also changes what port 0 and 1 do
} Serial;

void serial_init(Serial *serial, void *context, void (*write_char)(void *context, char c));

// "offset" is the port minus SERIAL_PORT.
void serial_write(Serial *serial, uint16_t offset, uint8_t value);
uint8_t serial_read(Serial *serial, uint16_t offset);

#endif
