// The devices inside the VM. They are plain C and don't know about Windows or the
// hypervisor, so the tests can use them alone.
#ifndef DEVICES_H
#define DEVICES_H

#include <stdbool.h>
#include <stdint.h>

// --- Serial port ---
// Sends and receives text one character at a time. Old PCs had it as a socket on the
// back. Today it's the simplest way to talk with a guest.

#define SERIAL_PORT 0x3F8   // where every PC has its first serial port
#define SERIAL_PORT_COUNT 8 // it uses 8 ports in a row, one per setting

typedef struct {
    void *context; // passed to write_char
    void (*write_char)(void *context, char c);
    uint8_t line_control; // how characters are sent. Bit 7 also changes what port 0 and 1 do
    uint8_t input;        // the character that arrived
    bool has_input;       // the guest hasn't read it yet
    bool call_on_input;   // the guest wants an interrupt when one arrives
    bool must_call;       // an interrupt is due
} Serial;

void serial_init(Serial *serial, void *context, void (*write_char)(void *context, char c));

// "offset" is the port minus SERIAL_PORT.
void serial_write(Serial *serial, uint16_t offset, uint8_t value);
uint8_t serial_read(Serial *serial, uint16_t offset);

// A character arrives. The port holds only one, so check serial_can_receive first.
bool serial_can_receive(const Serial *serial);
void serial_receive(Serial *serial, char c);

// Returns true once for each interrupt that is due.
bool serial_take_call(Serial *serial);

// --- PIC: the interrupt controller ---
// An interrupt is how a device says "I need you" to the CPU. The CPU leaves what it
// was doing, runs a function of the guest, and then goes on as if nothing happened.
// Each device has a line to the PIC, and the number of the line is its IRQ.
// A PC has two of these chips, with 8 lines each. The second is plugged into the first.

#define PIC_MAIN_PORT 0x20
#define PIC_SECOND_PORT 0xA0
#define PIC_PORT_COUNT 2 // for each chip

#define IRQ_TIMER 0
#define IRQ_SERIAL 4

// In waiting, in_service and mask, each bit is one line.
typedef struct {
    uint8_t waiting;      // the device called, and the CPU hasn't taken it yet
    uint8_t in_service;   // the CPU took it, and the guest isn't done yet
    uint8_t mask;         // the guest doesn't want to hear from these
    uint8_t first_vector; // line 0 uses this vector, line 1 the next one, and so on.
                          // A vector is the number that picks the guest's function
    uint8_t setup_step;   // which setup value comes next, or 0
    bool show_in_service; // what the guest sees when it reads the command port
} PicChip;

typedef struct {
    PicChip main;   // IRQ 0 to 7
    PicChip second; // IRQ 8 to 15
} Pic;

void pic_init(Pic *pic);

// A device calls the CPU. Calling again before the CPU takes it changes nothing.
void pic_raise(Pic *pic, int irq);
bool pic_is_waiting(const Pic *pic, int irq);
bool pic_is_masked(const Pic *pic, int irq);

// Is there something to interrupt the CPU with? If so, pic_take_interrupt returns
// its vector. Don't call it otherwise.
bool pic_has_interrupt(const Pic *pic);
uint8_t pic_take_interrupt(Pic *pic);

// "offset" is the port minus the chip's first port.
void pic_write(PicChip *chip, uint16_t offset, uint8_t value);
uint8_t pic_read(const PicChip *chip, uint16_t offset);

// --- PIT: the timer ---
// Calls the CPU again and again, at the speed that the guest chose. Each call is a
// "tick". The PIT doesn't look at the clock: the caller always says what time it is,
// in nanoseconds. So the tests can invent the time instead of waiting.

#define PIT_PORT 0x40
#define PIT_PORT_COUNT 4
#define PIT_NEVER UINT64_MAX

typedef struct {
    uint64_t next_tick; // when it's due, or PIT_NEVER
    uint64_t left_over; // the part of a nanosecond that didn't fit in next_tick
    uint32_t count;     // how long a tick is, in the PIT's own unit
    uint8_t bytes;      // which bytes of the count the guest sends. 1: low, 2: high, 3: both
    uint8_t low_byte;
    bool has_low_byte;
    bool repeats;       // the guest chose a mode that we support
} Pit;

void pit_init(Pit *pit);

// "offset" is the port minus PIT_PORT.
void pit_write(Pit *pit, uint16_t offset, uint8_t value, uint64_t now);

// Returns true once for each tick that is due. If several are late, call it again
// to get the next one.
bool pit_take_tick(Pit *pit, uint64_t now);
void pit_forget_late_ticks(Pit *pit, uint64_t now);

#endif
