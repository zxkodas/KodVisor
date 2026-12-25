// What disk.c, atapi.c, disk_dma.c and ahci.c share: the ports of a cable, the numbers of its status and
// errors, and the steps of a move by DMA.
#ifndef DISK_PORTS_H
#define DISK_PORTS_H

#include "disk.h"

#define DISK_DMA_MODE 0x42 // the speed after power on: Ultra DMA 2

void disk_dma_speeds(const Disk *disk, uint16_t *multiword, uint16_t *ultra);
bool disk_set_features(Disk *disk);

// The next bytes of the command that is waiting, or 0 if there are none left, or it failed.
uint32_t disk_dma_part(Disk *disk, uint8_t **bytes);
void disk_dma_moved(Disk *disk, uint32_t count); // "count" of those bytes are done
bool disk_dma_end(Disk *disk); // ends the command. False if the memory had too little room
// Many sectors at once, straight between the disk and "bytes". Returns how many bytes moved.
uint32_t disk_move_whole_sectors(Disk *disk, uint8_t *bytes, uint32_t room);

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
