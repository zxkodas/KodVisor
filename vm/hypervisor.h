// Runs guest code on the real CPU.
// The "guest" is the system inside the VM. The "host" is Windows and our program.
// Only hypervisor.c knows about Windows Hypervisor Platform. Everyone else uses
// these functions, so we could replace it with another hypervisor later.
#ifndef HYPERVISOR_H
#define HYPERVISOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Called when the guest uses an address without RAM: a device may be there. Devices can have
// a port, a memory address or both. Returns false if there is none. "value" is what the
// guest wrote, or where the answer goes if it's reading.
typedef bool (*HvUseDevice)(void *context, uint64_t address, uint8_t size, bool is_write,
                            uint64_t *value);

typedef struct {
    void *vm;        // the handle Windows gave us for this VM
    uint8_t *memory; // the guest's RAM: guest address 0 is memory[0]
    size_t memory_size;
    uint64_t clock_speed; // of the CPU, in cycles per second
    void *emulator;       // the part of Windows that does the work of one instruction
    void *context;        // passed to use_device
    HvUseDevice use_device;
    char error[128]; // what went wrong, after a function returned false
} Hypervisor;

// What a 64-bit CPU needs to know before its first instruction.
// All of these are addresses in guest memory. boot.c explains the tables.
typedef struct {
    uint64_t entry;       // the first instruction
    uint64_t stack;       // the stack grows down from here
    uint64_t argument;    // goes in RSI, where Linux looks for facts about the PC
    uint64_t page_tables;
    uint64_t gdt;
    uint16_t gdt_size;    // in bytes
    uint16_t code_selector;
    uint16_t data_selector;
} HvStart;

// The guest runs by itself until it needs something from us. Then it stops.
typedef enum {
    HV_STOP_IO,         // it talked to a device through a port
    HV_STOP_DEVICE,     // it talked to a device at a memory address. That's already done
    HV_STOP_HALT,       // it ran hlt: "I have nothing to do"
    HV_STOP_CRASH,      // it made a mistake it couldn't handle
    HV_STOP_BAD_MEMORY, // it used an address where there is no RAM and no device
    HV_STOP_READY,      // it can take an interrupt now. See hv_stop_when_ready
    HV_STOP_ASKED,      // we asked for it with hv_stop
    HV_STOP_UNKNOWN     // something we don't support yet
} HvStopReason;

typedef struct {
    HvStopReason reason;
    uint64_t rip;             // address of the instruction where it stopped
    uint32_t code;            // the hypervisor's own number for the reason
    // Would the CPU take an interrupt here? The guest can disable them, for example
    // while it changes something that its interrupt code also uses.
    bool can_interrupt;
    uint64_t bad_address;     // only for HV_STOP_BAD_MEMORY
    // Only for HV_STOP_IO. A port is the number that picks a device.
    uint16_t port;
    uint8_t size;             // 1, 2 or 4 bytes
    bool is_write;            // true: guest to device. false: device to guest
    uint32_t value;           // what the guest wrote
    uint64_t rax;             // the register that ports use
    uint8_t instruction_size; // in bytes
} HvStop;

// Creates a VM with one CPU. memory_size must be a multiple of 4096.
bool hv_create(Hypervisor *hv, size_t memory_size, void *context, HvUseDevice use_device);
void hv_destroy(Hypervisor *hv);

// Puts the CPU in 64-bit mode, ready to run the first instruction.
bool hv_start_64bit(Hypervisor *hv, const HvStart *start);

// Runs the guest until it stops.
bool hv_run(Hypervisor *hv, HvStop *stop);

// Must follow every HV_STOP_IO, so the guest can go on.
// "answer" is what the device replies. It's ignored if the guest was writing.
bool hv_finish_io(Hypervisor *hv, const HvStop *stop, uint32_t answer);

// Makes the guest run its function for this vector as soon as hv_run is called.
// Only allowed once after each stop, and only if the stop said can_interrupt.
bool hv_interrupt(Hypervisor *hv, uint8_t vector);

// Asks for an HV_STOP_READY as soon as the guest can take an interrupt.
bool hv_stop_when_ready(Hypervisor *hv);

// Stops the guest from another thread. If it isn't running, the next hv_run stops
// immediately, so the request is never lost.
void hv_stop(Hypervisor *hv);

#endif
