// The whole virtual computer: a CPU with memory, plus its devices.
#ifndef MACHINE_H
#define MACHINE_H

#include "ahci.h"
#include "alarm.h"
#include "devices.h"
#include "disk.h"
#include "flash.h"
#include "hypervisor.h"
#include "intel_card.h"
#include "keyboard_chip.h"
#include "lapic.h"
#include "nat.h"
#include "netcard.h"
#include "network.h"
#include "pci.h"
#include "power.h"
#include "settings.h"
#include "vga.h"

typedef struct {
    Hypervisor hv;
    Serial serial;
    Pic pic;
    Lapic lapic; // only used if hv.has_lapic
    Pit pit;
    Rtc rtc;
    Disk disks[DISK_CABLES]; // see bios_add_disk
    Ahci ahci; // the other place for hard disks. Only used if there is ahci_function
    Settings settings; // empty if there is no BIOS
    Pci pci;           // empty too
    PciFunction *vga_function; // the graphics card on it, or NULL
    PciFunction *ide_function; // the disks' chip on it, or NULL
    PciFunction *ahci_function; // the newer chip for disks on it, or NULL
    PciFunction *power_function; // the power chip on it, or NULL
    PciFunction *network_function; // the Intel network card on it, or NULL
    Power power;
    Vga vga;
    KeyboardChip keyboard;
    void *lock; // an SRWLOCK of Windows. See bus_lock
    void *disk_lock; // another one, because the window can change the CD. See bus_lock_disks
    // There are two network cards, but only one is connected. A guest without a BIOS has the first
    // one. The second one is there if network_function is.
    NetCard card;
    IntelCard intel_card;
    Network network; // what the card is connected to
    Nat nat;         // and what the network is connected to
    bool has_bios; // see bios.h
    bool has_uefi; // the BIOS is a UEFI
    Flash flash; // only used if has_uefi. It's the first part of hv.rom
    bool has_screen;
    bool has_local_time; // the RTC shows this PC's time zone. Otherwise it shows UTC
    volatile bool close; // the user asked for it. "volatile": another thread changes it
    volatile bool restart; // the same
    volatile bool pause;   // the same
    volatile bool power_button; // the same. The guest hears about it from the power chip
    Alarm alarm; // rings when the next tick is due
    void *context; // passed to read_key
    bool (*read_key)(void *context, char *key);
} Machine;

typedef enum {
    MACHINE_OFF,       // the guest turned itself off
    MACHINE_RESTARTED, // the guest or the user wants the PC to start again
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

// Makes the PC new: an empty memory, and devices that know nothing. The disks keep their data,
// and the RTC its memory, because it has a battery. Only call it while the machine isn't
// running. The guest is gone too, so use bios_restart, which brings the BIOS back.
void machine_reset(Machine *machine);

void machine_wake(Machine *machine);

// Makes a picture of the guest's screen. Any thread can call it. See vga_draw.
bool machine_draw(Machine *machine, VgaPicture *picture);

// A key of the screen's window goes down or comes up. Any thread can call it. See
// keyboard_chip_press.
bool machine_press(Machine *machine, uint16_t key, bool is_down);

// The window's mouse moves, or a button changes. Any thread can call it. See mouse_move.
void machine_move_mouse(Machine *machine, int x, int y, int wheel, uint8_t buttons);

// Ends machine_run, even if the guest is stuck. Any thread can call it.
void machine_close(Machine *machine);

// Ends machine_run with MACHINE_RESTARTED, as the restart button of a PC. Any thread can call it.
void machine_restart(Machine *machine);

// Presses the PC's power button. The guest closes its programs and turns the PC off itself, if it
// hears the button: machine_hears_power_button says so. Any thread can call both.
void machine_press_power_button(Machine *machine);
bool machine_hears_power_button(const Machine *machine);

// Stops the guest and its time until this is called with false. Until then, its keys and mouse do
// nothing. A restart also ends the pause. Any thread can call it.
void machine_pause(Machine *machine, bool paused);

// Puts another disc in the CD drive, or takes it out if "storage" has no sectors. Afterwards, the
// old storage isn't used anymore. There must be a drive. Any thread can call it.
void machine_change_cd(Machine *machine, const DiskStorage *storage);

// Looks at the hard disks, or at the CD drive. Returns false if there is no disk or disc. "uses" grows while
// they work. Any thread can call it.
bool machine_look_at_disks(const Machine *machine, bool is_cd, uint32_t *uses);

// Runs the guest that is in memory until it ends. "start" says where it begins. NULL means
// in the BIOS, as a real PC does.
// "last" says where and why it stopped.
MachineResult machine_run(Machine *machine, const HvStart *start, HvStop *last);

#endif
