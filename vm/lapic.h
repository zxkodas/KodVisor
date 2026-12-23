// The LAPIC ("local APIC"): the interrupt controller inside each CPU since the Pentium. It has a
// timer of its own, and it decides which interrupt is important enough to come now. The old PIC
// (pic.c) stays, connected to one of its wires. UEFI needs a LAPIC, and so do Windows since Vista
// and every PC with more than one CPU.
//
// It isn't used through ports, but through addresses near the end of 4 GiB.
// It's plain C. The caller always says what time it is, in nanoseconds, as with the PIT.
#ifndef LAPIC_H
#define LAPIC_H

#include <stdbool.h>
#include <stdint.h>

#define LAPIC_ADDRESS 0xFEE00000
#define LAPIC_SIZE 0x1000
#define LAPIC_NEVER UINT64_MAX

// Its timer counts this many times per second, before it's divided. A real one uses the clock of
// the main board. QEMU's has this speed, and OVMF, our UEFI, was made for it.
#define LAPIC_SPEED 1000000000

// Positions of its registers. Each has 4 bytes, and the next one comes 16 bytes later.
#define LAPIC_ID 0x20
#define LAPIC_VERSION 0x30
#define LAPIC_PRIORITY 0x80   // the CPU only wants interrupts above this
#define LAPIC_LEVEL 0xA0      // the same, but also counts the interrupt that it works on now
#define LAPIC_DONE 0xB0       // writing here ends that one ("end of interrupt")
#define LAPIC_GROUP 0xD0      // a name for messages between CPUs. We only keep it
#define LAPIC_GROUP_KIND 0xE0 // the same
#define LAPIC_SWITCH 0xF0     // bit 8 turns it on
#define LAPIC_WORKING 0x100   // 8 registers, a bit for each vector: the CPU works on it
#define LAPIC_WAITING 0x200   // 8 more: it waits for the CPU
#define LAPIC_ERRORS 0x280
#define LAPIC_MESSAGE 0x300   // sends an interrupt to a CPU
#define LAPIC_MESSAGE_TO 0x310
#define LAPIC_LINES 0x320     // what to do with each source of interrupts. See below
#define LAPIC_START 0x380     // the timer counts down from here to 0
#define LAPIC_COUNT 0x390     // where it is now
#define LAPIC_DIVIDE 0x3E0    // how much slower it counts

// The sources of interrupts: the timer, the heat, the CPU's counters, two wires, and errors.
#define LAPIC_LINE_COUNT 6
#define LAPIC_LINE_TIMER 0
#define LAPIC_LINE_PIC 3 // the first wire: the old PIC is connected here

typedef struct {
    uint32_t priority, group, group_kind, on_switch, message, message_to;
    uint32_t lines[LAPIC_LINE_COUNT];
    uint32_t working[8], waiting[8];
    uint32_t start, divide;
    uint64_t started; // when the timer began to count down
    uint64_t next_tick; // LAPIC_NEVER if it doesn't count
} Lapic;

void lapic_init(Lapic *lapic);

// "offset" is the address minus LAPIC_ADDRESS.
void lapic_write(Lapic *lapic, uint32_t offset, uint32_t value, uint64_t now);
uint32_t lapic_read(const Lapic *lapic, uint32_t offset, uint64_t now);

// Remembers the tick of the timer, if it's due. The second one says when to call this again.
void lapic_update(Lapic *lapic, uint64_t now);
uint64_t lapic_next_tick(const Lapic *lapic);

// Is there something to interrupt the CPU with? If so, lapic_take_interrupt returns its vector,
// and the CPU works on it from then on.
bool lapic_has_interrupt(const Lapic *lapic);
uint8_t lapic_take_interrupt(Lapic *lapic);

// Do the interrupts of the old PIC reach the CPU?
bool lapic_lets_pic_through(const Lapic *lapic);

#endif
