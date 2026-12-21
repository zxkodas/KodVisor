// What disk.c and atapi.c share: the ports of a cable, and the numbers of its status and errors.
#ifndef DISK_PORTS_H
#define DISK_PORTS_H

// The ports.
enum {
    DATA = 0,
    ERROR_OR_FEATURES = 1, // what went wrong, when the guest reads it
    COUNT = 2,             // of sectors
    SECTOR_LOW = 3,        // these three are the number of the first sector
    SECTOR_MIDDLE = 4,
    SECTOR_HIGH = 5,
    DEVICE = 6,            // which disk, and the highest part of a short sector number
    STATUS_OR_COMMAND = 7
};

// In DEVICE.
#define USES_SECTOR_NUMBERS 0x40
#define SECOND_DISK 0x10

// In the status.
#define STATUS_BUSY 0x80
#define STATUS_READY 0x50 // two bits: the disk turns, and its head is in the right place
#define STATUS_DATA 0x08  // the guest has to read or write the data port now
#define STATUS_ERROR 0x01

// Errors.
#define ERROR_BAD_SECTOR 0x40
#define ERROR_NO_SUCH_SECTOR 0x10
#define ERROR_REFUSED 0x04

// In the control port.
#define CONTROL_READ_PREVIOUS 0x80
#define CONTROL_RESET 0x04
#define CONTROL_NO_INTERRUPTS 0x02

#endif
