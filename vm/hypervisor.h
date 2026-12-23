// Runs guest code on the real CPU.
// The "guest" is the system inside the VM. The "host" is Windows and our program.
// Only hypervisor.c, hypervisor_cpu.c and hypervisor_emulator.c know about Windows Hypervisor
// Platform. Everyone else uses these functions, so we could replace it with another one later.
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

// Called when the guest moves a whole block between a port and its memory, once for each
// piece of 1, 2 or 4 bytes. Returns the answer if the guest is reading. Simple uses of a port
// don't come here: for those, hv_run returns HV_STOP_IO.
typedef uint32_t (*HvUsePort)(void *context, uint16_t port, uint8_t size, bool is_write,
                              uint32_t value);

typedef struct {
    void *vm;        // the handle Windows gave us for this VM
    uint8_t *memory; // the guest's RAM: guest address 0 is memory[0]
    size_t memory_size;
    uint64_t hole_address; // RAM that the guest can't use. See hv_remove_memory
    size_t hole_size;      // 0 if there is none
    uint8_t *extra; // memory of a device, or NULL. See hv_add_memory
    uint64_t extra_address; // 0 while the guest can't see it
    size_t extra_size;
    uint8_t *rom; // memory that the guest can't change, or NULL. See hv_add_rom
    uint64_t rom_address;
    size_t rom_size;
    size_t rom_hidden; // so many of its first bytes. See hv_hide_rom
    uint64_t clock_speed; // of the CPU, in cycles per second
    bool has_lapic; // the CPU says that it has a LAPIC. See lapic.h. Set it before hv_run
    void *emulator;       // the part of Windows that does the work of one instruction
    void *context;        // passed to use_device and use_port
    HvUseDevice use_device;
    HvUsePort use_port;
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
    HV_STOP_DEVICE,     // it talked to a device in another way. That's already done
    HV_STOP_HALT,       // it ran hlt: "I have nothing to do"
    HV_STOP_CRASH,      // it made a mistake it couldn't handle
    HV_STOP_BAD_MEMORY, // it used an address where there is no RAM and no device
    HV_STOP_READY,      // it can take an interrupt now. See hv_stop_when_ready
    HV_STOP_ASKED,      // we asked for it with hv_stop
    HV_STOP_UNKNOWN     // something we don't support yet
} HvStopReason;

typedef struct {
    HvStopReason reason;
    uint64_t rip;             // the instruction where it stopped
    uint64_t address;         // where that is in memory. In 16-bit mode it isn't the same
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
bool hv_create(Hypervisor *hv, size_t memory_size, void *context, HvUseDevice use_device,
               HvUsePort use_port);
void hv_destroy(Hypervisor *hv);

// Copies these bytes to a place that the guest can read and run, but not change. Real PCs
// have a chip for that, called ROM. There can be only one. Both numbers must be multiples
// of 4096.
bool hv_add_rom(Hypervisor *hv, uint64_t address, const uint8_t *bytes, size_t size);

// Takes the first "size" bytes of the ROM away from the guest, or gives them back if it's 0. Then a
// device can answer there. It must be a multiple of 4096. Our program can always change the ROM's bytes.
bool hv_hide_rom(Hypervisor *hv, size_t size);

// Gets more memory for the guest, full of zeros, in hv->extra. The guest uses it as fast as its
// RAM, without stopping. It's for a device that looks there by itself, such as a graphics card
// with its pixels. There can be only one. "size" must be a multiple of 4096.
// The guest can't see it until hv_move_memory gives it an address.
bool hv_add_memory(Hypervisor *hv, size_t size);

// Puts that memory at this address for the guest, or hides it if "address" is 0. The address
// must be a multiple of 4096 and must not be used by anything else. The memory keeps its bytes.
// If it fails, the memory is hidden.
bool hv_move_memory(Hypervisor *hv, uint64_t address);

// Takes a piece of RAM away from the guest, so a device can have its addresses. There can be
// only one. Both numbers must be multiples of 4096.
bool hv_remove_memory(Hypervisor *hv, uint64_t address, size_t size);

// Puts the CPU in the state that it has when you turn on a PC. It starts in the ROM, which
// must end at 4 GiB. It doesn't matter what the CPU was doing before, so this also restarts it.
bool hv_start_bios(Hypervisor *hv);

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

// The CPU's own clock (the TSC), a counter that always goes on. Setting it back after a pause hides
// the pause from the guest. Only call these while the guest isn't running.
bool hv_read_clock(Hypervisor *hv, uint64_t *clock);
bool hv_write_clock(Hypervisor *hv, uint64_t clock);

#endif
