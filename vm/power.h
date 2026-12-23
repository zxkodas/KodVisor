// The power chip. The guest uses it to turn the PC off, and hears from it
// when the user presses the power button. It's the part of Intel's PIIX4 that
// follows ACPI, the standard for how a system and a PC talk about power. The guest learns where
// the ports are from the tables in acpi.c.
//
// The chip also has a clock, the "PM timer". It only counts, always at the same speed, so
// Windows and SeaBIOS like it to measure time.
//
// It's plain C. The caller always says what time it is, in nanoseconds, as with the PIT.
#ifndef POWER_H
#define POWER_H

#include <stdbool.h>
#include <stdint.h>

#define POWER_PORT 0x600 // where SeaBIOS puts the chip. The tables must say the same
#define POWER_PORT_UEFI 0xB000 // and where OVMF does
#define POWER_PORT_COUNT 64

// Positions of the parts that we have.
#define POWER_EVENTS 0  // what happened (2 bytes), and what the guest wants to hear about (2)
#define POWER_CONTROL 4 // turns the PC off
#define POWER_TIMER 8

// A PC starts without ACPI, for old systems. A system that knows it writes POWER_USE_ACPI to the
// first of these two ports. The second one just keeps a byte.
#define POWER_COMMAND_PORT 0xB2
#define POWER_COMMAND_PORT_COUNT 2
#define POWER_USE_ACPI 0xF1
#define POWER_LEAVE_ACPI 0xF0

typedef struct {
    uint16_t events;  // what happened. The guest clears a bit by writing a 1 there
    uint16_t wanted;  // the events that call the CPU
    uint16_t control;
    uint8_t note;     // the byte of the second command port
    uint64_t halves;  // how many times the timer's highest bit had changed when we last looked
    bool is_off;      // the guest turned the PC off
} Power;

void power_init(Power *power, uint64_t now);

// "offset" is the port minus the chip's first port.
void power_write(Power *power, uint16_t offset, uint8_t size, uint32_t value, uint64_t now);
uint32_t power_read(Power *power, uint16_t offset, uint8_t size, uint64_t now);

// For the two command ports.
void power_write_command(Power *power, uint16_t offset, uint8_t value);
uint8_t power_read_command(const Power *power, uint16_t offset);

// Does the chip call the CPU now? It goes on until the guest has cleared the event.
bool power_is_calling(Power *power, uint64_t now);

// The user presses the PC's power button. The chip only tells the guest, which can then close its
// programs and turn the PC off itself.
void power_press_button(Power *power);

// Does the guest want to hear about the button? Old systems without ACPI don't.
bool power_hears_button(const Power *power);

// When the timer will call the CPU, or PIT_NEVER.
uint64_t power_next_call(const Power *power);

#endif
