// A hard disk, with the connection that PCs used from the 1980s on. It's called IDE, or ATA.
// A disk is a long row of sectors, pieces of 512 bytes, and each one has a number. The guest
// writes the number and a command to some ports. Then it moves the sector through another
// port, 2 bytes at a time.
// It's plain C, and doesn't know where the sectors are really kept. See disk_file.h for that.
#ifndef DISK_H
#define DISK_H

#include <stdbool.h>
#include <stdint.h>

// A PC has two cables for disks, with these ports. Each cable can have two disks, but ours only
// have one.
#define DISK_CABLES 2
#define DISK_PORT 0x1F0 // where every PC has its first disk
#define DISK_PORT_COUNT 8
#define DISK_CONTROL_PORT 0x3F6
#define DISK_NEXT_CABLE 0x80 // the second cable has its ports this much lower
#define SECTOR_SIZE 512

// Where the sectors are kept. Both functions return false if it didn't work. They're never
// called with a sector that doesn't exist.
typedef struct {
    uint64_t sector_count;
    void *context; // passed to the functions
    bool (*read)(void *context, uint64_t sector, uint8_t *bytes);
    bool (*write)(void *context, uint64_t sector, const uint8_t *bytes);
} DiskStorage;

typedef struct {
    DiskStorage storage; // sector_count is 0 if the cable is empty
    // What the guest wrote to each port. Big numbers don't fit in one byte, so the guest
    // writes to the same port twice, and the disk remembers both.
    uint8_t registers[DISK_PORT_COUNT];
    uint8_t previous[DISK_PORT_COUNT];
    uint8_t control;
    uint8_t status;
    uint8_t error;
    // The work that is going on.
    uint8_t block[SECTOR_SIZE]; // the sector that is moving through the port
    int position;               // the next byte in it
    bool is_writing;            // from the guest to the disk
    uint64_t next_sector;       // these come after the one in "block"
    uint32_t sectors_left;
    bool is_calling; // it did something, and the guest doesn't know it yet
    bool line;       // the wire to the PIC is on
} Disk;

// Also use this when the PC restarts. An empty cable doesn't need it: zeros are enough.
void disk_init(Disk *disk, const DiskStorage *storage);

// "offset" is the port minus the cable's first port. Only the first port moves more than 1 byte.
void disk_write(Disk *disk, uint16_t offset, uint8_t size, uint32_t value);
uint32_t disk_read(Disk *disk, uint16_t offset, uint8_t size);

// For the cable's control port.
void disk_write_control(Disk *disk, uint8_t value);
uint8_t disk_read_control(const Disk *disk);

// Returns true once for each interrupt that is due. Afterwards, "line" says whether the disk
// still wants it.
bool disk_take_call(Disk *disk);

#endif
