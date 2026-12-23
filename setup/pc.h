// What our program finds out about the PC, and what it changes: the memory with the battery, the
// clock, and the drives.
#ifndef PC_H
#define PC_H

#include <stdbool.h>
#include <stdint.h>

// The kinds of drives that can start a system. SeaBIOS uses these numbers too.
typedef enum { NO_DRIVE = 0, FLOPPY = 1, HARD_DISK = 2, CD = 3 } Drive;
#define DRIVE_KINDS 3

#define CABLES 2 // each one has at most one drive in our PC

typedef struct {
    Drive cables[CABLES];
    uint32_t sizes[CABLES]; // of the hard disks, in MB
    bool has[DRIVE_KINDS + 1]; // by the kind
} Drives;

typedef struct {
    int year, month, day, hour, minute, second;
} Clock;

void pc_find_drives(Drives *drives);
uint32_t pc_memory(void); // in MB
void pc_read_clock(Clock *clock);

// The chip with the clock (RTC) also has 128 bytes of memory. A battery keeps them while the PC is
// off, so this is where a BIOS saves its settings.
uint8_t pc_load(int position);
void pc_save(int position, uint8_t value);

// Presses the restart button, so to say. Never returns.
void pc_restart(void);

#endif
