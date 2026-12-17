// The whole virtual computer: a CPU with memory, plus its devices.
#ifndef MACHINE_H
#define MACHINE_H

#include "alarm.h"
#include "devices.h"
#include "hypervisor.h"
#include "nat.h"
#include "netcard.h"
#include "network.h"
#include "settings.h"
#include "vga.h"

typedef struct {
    Hypervisor hv;
    Serial serial;
    Pic pic;
    Pit pit;
    Rtc rtc;
    Settings settings; // empty if there is no BIOS
    Vga vga;
    void *vga_lock; // an SRWLOCK of Windows, because another thread calls machine_draw
    NetCard card;
    Network network; // what the card is connected to
    Nat nat;         // and what the network is connected to
    bool has_bios; // see bios.h
    bool has_screen;
    bool restart; // the guest asked for it
    volatile bool close; // the user asked for it. "volatile": another thread changes it
    Alarm alarm; // rings when the next tick is due
    void *context; // passed to read_key
    bool (*read_key)(void *context, char *key);
} Machine;

typedef enum {
    MACHINE_OFF,       // the guest turned itself off
    MACHINE_RESTARTED, // the guest wants the PC to start again
    MACHINE_CLOSED,    // the user closed it with machine_close
    MACHINE_CRASHED,   // the guest did something wrong
    MACHINE_FAILED     // Windows or our program did something wrong
} MachineResult;

// write_char receives everything the guest prints.
// read_key gives the next key and returns true, or returns false if there is none. It
// must not wait. When a new key comes, call machine_wake, which any thread can do.
// If this returns false, machine->hv.error says why. The machine must stay where it is
// in memory, because the alarm thread uses it.
bool machine_create(Machine *machine, size_t memory_size,
                    void *context, void (*write_char)(void *context, char c),
                    bool (*read_key)(void *context, char *key));
void machine_destroy(Machine *machine);
void machine_wake(Machine *machine);

// Makes a picture of the guest's screen. Any thread can call it. See vga_draw.
bool machine_draw(Machine *machine, VgaPicture *picture);

// Ends machine_run, even if the guest is stuck. Any thread can call it.
void machine_close(Machine *machine);

// Runs the guest that is in memory until it ends. "start" says where it begins. NULL means
// in the BIOS, as a real PC does.
// "last" says where and why it stopped.
MachineResult machine_run(Machine *machine, const HvStart *start, HvStop *last);

#endif
