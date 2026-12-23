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
    // Settings. The guest can read them back.
    uint8_t line_control;  // how characters are sent. Bit 7 also changes what port 0 and 1 do
    uint8_t modem_control; // signals to the other side, and a test mode
    uint8_t interrupts;    // when the guest wants an interrupt
    uint8_t speed[2];
    uint8_t scratch;       // does nothing: the guest can keep any number here
    bool uses_buffers;     // the guest turned on the buffers of the 16550A
    // What is going on.
    uint8_t input;         // the character that arrived
    bool has_input;        // the guest hasn't read it yet
    bool sent;             // a character left, and the guest doesn't know it yet
    bool is_calling;       // there's a reason to interrupt
    bool must_call;        // and the CPU hasn't been told yet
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
#define IRQ_KEYBOARD 1
#define IRQ_SERIAL 4
#define IRQ_NETWORK 5
#define IRQ_RTC 8
#define IRQ_POWER 9 // always this one in PCs with this chip. See power.h
#define IRQ_MOUSE 12
#define IRQ_DISK 14 // the first cable. The second one has 15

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

// The device doesn't need the CPU anymore. Does nothing if the CPU took the call already.
void pic_cancel(Pic *pic, int irq);

bool pic_is_waiting(const Pic *pic, int irq);
bool pic_is_masked(const Pic *pic, int irq);
bool pic_is_in_service(const Pic *pic, int irq);

// Is there something to interrupt the CPU with? If so, pic_take_interrupt returns
// its vector. Don't call it otherwise.
bool pic_has_interrupt(const Pic *pic);
uint8_t pic_take_interrupt(Pic *pic);

// "offset" is the port minus the chip's first port.
void pic_write(PicChip *chip, uint16_t offset, uint8_t value);
uint8_t pic_read(const PicChip *chip, uint16_t offset);

// --- PIT: the timer ---
// Calls the CPU when the guest asked for it: once, or again and again. Each call is a
// "tick". The PIT doesn't look at the clock: the caller always says what time it is,
// in nanoseconds. So the tests can invent the time instead of waiting.

#define PIT_PORT 0x40
#define PIT_PORT_COUNT 4
#define PIT_CONTROL_PORT 0x61 // turns counter 2 on and off, and shows its output
#define PIT_COUNTER_COUNT 3
#define PIT_NEVER UINT64_MAX

typedef struct {
    uint64_t next_zero;  // when it reaches 0, or PIT_NEVER
    uint64_t left_over;  // the part of a nanosecond that didn't fit in next_zero
    uint64_t time_left;  // only while it's paused
    uint32_t count;      // where it starts counting down from, in the PIT's own unit
    uint8_t mode;
    uint8_t bytes;       // which bytes of the count the guest uses. 1: low, 2: high, 3: both
    uint8_t low_byte;
    bool has_low_byte;
    bool read_high_next; // the guest has read the low byte
    uint16_t frozen;     // the count when the guest asked to freeze it
    bool has_frozen;
    bool gate;           // it only counts while this is on
    bool tick_taken;     // it doesn't repeat, and its only tick is over
} PitCounter;

typedef struct {
    PitCounter counters[PIT_COUNTER_COUNT]; // only the first one interrupts the CPU
    uint64_t quiet_until; // no tick before this time. See pit_hold_ticks
    bool speaker;
} Pit;

void pit_init(Pit *pit);

// "offset" is the port minus PIT_PORT.
void pit_write(Pit *pit, uint16_t offset, uint8_t value, uint64_t now);
uint8_t pit_read(Pit *pit, uint16_t offset, uint64_t now);

// For PIT_CONTROL_PORT.
void pit_write_control(Pit *pit, uint8_t value, uint64_t now);
uint8_t pit_read_control(const Pit *pit, uint64_t now);

// When the next tick is due, or PIT_NEVER.
uint64_t pit_next_tick(const Pit *pit);

// Returns true once for each tick that is due. If several are late, call it again
// to get the next one.
bool pit_take_tick(Pit *pit, uint64_t now);
void pit_forget_late_ticks(Pit *pit, uint64_t now);

// Call this while the guest is busy with a tick. When it's done, a late tick still waits for a moment,
// a quarter of the normal time between two. Without that, two of them could come with nothing in
// between, which never happens on a real PC. DOS programs that wait for one exact number of the
// clock would miss it, and wait for an hour.
void pit_hold_ticks(Pit *pit, uint64_t now);

// --- RTC: the clock with the date ---
// A real one has a battery, so it knows the date even after the PC was off. Ours copies
// the date from Windows. The same chip has a bit of memory for the PC's settings.

#define RTC_PORT 0x70
#define RTC_PORT_COUNT 2
#define RTC_MEMORY_SIZE 128

typedef struct {
    uint8_t chosen; // the position that the guest will read or write
    uint8_t memory[RTC_MEMORY_SIZE];
    uint8_t reasons;    // why it called the CPU. The guest reads them, and that clears them
    uint64_t next_tick; // of the periodic interrupt. 0: not planned yet. PIT_NEVER: it's off
} Rtc;

void rtc_init(Rtc *rtc);
// When the PC restarts. The memory stays, because of the battery, but the calls stop.
void rtc_restart(Rtc *rtc);

// "offset" is the port minus RTC_PORT. "now" is in nanoseconds since the start of 1970,
// in UTC: the world's common time, without time zones.
void rtc_write(Rtc *rtc, uint16_t offset, uint8_t value);
uint8_t rtc_read(Rtc *rtc, uint16_t offset, uint64_t now);

// The periodic interrupt: the chip can call the CPU again and again, up to 8192 times per second.
// Systems like ReactOS and Windows use it to measure how fast the CPU is. Here "now" is the
// time of the PIT, which doesn't jump like the date can.
// When the next tick is due, or PIT_NEVER.
uint64_t rtc_next_tick(const Rtc *rtc);
// Returns true if a tick is due and the CPU must be called now.
bool rtc_take_tick(Rtc *rtc, uint64_t now);

#endif
