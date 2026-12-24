// A hard disk, with the connection that PCs used from the 1980s on. It's called IDE, or ATA.
// A disk is a long row of sectors, pieces of 512 bytes, and each one has a number. The guest
// writes the number and a command to some ports. Then it moves the sector through another
// port, 2 bytes at a time.
// It's plain C, and doesn't know where the sectors are really kept. See disk_file.h for that.
#ifndef DISK_H
#define DISK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A PC has two cables for disks, with these ports. Each cable can have two disks, but ours only
// have one.
#define DISK_CABLES 2
#define DISK_PORT 0x1F0 // where every PC has its first disk
#define DISK_PORT_COUNT 8
#define DISK_CONTROL_PORT 0x3F6
#define DISK_NEXT_CABLE 0x80 // the second cable has its ports this much lower
#define SECTOR_SIZE 512

// Where the sectors are kept. "read" and "write" move "count" sectors that come one after the other,
// because one big move is much faster than many small ones. They return false if it didn't work.
// Then some of the sectors may have moved. They're never called with one that doesn't exist.
typedef struct {
    uint64_t sector_count;
    void *context; // passed to the functions
    bool (*read)(void *context, uint64_t sector, uint32_t count, uint8_t *bytes);
    bool (*write)(void *context, uint64_t sector, uint32_t count, const uint8_t *bytes);
    // Returns when everything written so far would survive a power cut. A CD doesn't need it.
    bool (*flush)(void *context);
} DiskStorage;

typedef struct {
    DiskStorage storage; // sector_count is 0 if the cable or the CD drive is empty
    // What the guest wrote to each port. Big numbers don't fit in one byte, so the guest
    // writes to the same port twice, and the disk remembers both.
    uint8_t registers[DISK_PORT_COUNT];
    uint8_t previous[DISK_PORT_COUNT];
    uint8_t control;
    uint8_t status;
    uint8_t error;
    // For guests that say cylinder, head and sector. They may choose these two (SET GEOMETRY).
    int heads;
    int sectors_per_track;
    // The work that is going on.
    uint8_t block[SECTOR_SIZE]; // the sector that is moving through the port
    int position;               // the next byte in it
    bool is_writing;            // from the guest to the disk
    uint64_t next_sector;       // these come after the one in "block"
    uint32_t sectors_left;
    bool is_calling; // it did something, and the guest doesn't know it yet
    bool line;       // the wire to the PIC is on
    volatile uint32_t uses; // sectors that moved so far. The window's thread reads it, for a light
    // A CD drive is a Disk too, with other commands (see atapi.c). It reads the same kind of
    // storage, but its sectors are 2048 bytes, which are 4 of ours.
    bool is_cd;
    struct {
        uint8_t packet[12];       // the command that the guest sent
        uint8_t data[2048];       // what is moving to the guest now
        uint32_t size, position;  // how much of "data" is real, and how much has moved
        uint32_t chunk_end;       // the guest takes "data" in pieces, and this is the end of one
        uint32_t limit;           // the biggest piece that the guest said it can take
        uint32_t next_block;      // the next block of the CD that is still to load
        uint32_t blocks_left;
        int packet_position;      // how many bytes of the command came already
        bool wants_packet;
        bool lost_disc; // the user changed it in the middle of a command
        bool by_dma; // the guest asked for the answer by DMA
        uint8_t sense_key, sense_code; // why the last command failed
        uint8_t change; // the guest still has to hear about another disc. See atapi.c
        uint8_t event;  // the same, for guests that ask for news. See atapi_parts.h
        bool is_locked; // the guest doesn't want to lose the disc now
    } cd;
    // The cable's part of the bus master (see disk_dma.c).
    struct {
        uint8_t command;
        uint8_t status;
        uint32_t table; // where the list of memory pieces is
        bool pending;   // a command waits for the bus master to move its bytes
        uint8_t mode;   // the speed that the guest chose with SET FEATURES
    } dma;
} Disk;

// Also use this when the PC restarts. An empty cable doesn't need it: zeros are enough.
void disk_init(Disk *disk, const DiskStorage *storage);

// The same, but this cable has a CD drive. Its storage must not be written, and without sectors
// there's no disc in it.
void disk_init_cd(Disk *disk, const DiskStorage *storage);

// What a restart does: the cable keeps its storage and its kind, and all the rest is new.
void disk_restart(Disk *disk);

// "offset" is the port minus the cable's first port. Only the first port moves more than 1 byte.
void disk_write(Disk *disk, uint16_t offset, uint8_t size, uint32_t value);
uint32_t disk_read(Disk *disk, uint16_t offset, uint8_t size);

// For the cable's control port.
void disk_write_control(Disk *disk, uint8_t value);
uint8_t disk_read_control(const Disk *disk);

// Returns true once for each interrupt that is due. Afterwards, "line" says whether the disk
// still wants it.
bool disk_take_call(Disk *disk);

// The bus master: a part of the PCI IDE chip that can move sectors to and from the memory by
// itself ("DMA", direct memory access). The CPU only says where, so it doesn't have to carry
// each byte. Each cable has 8 of its ports: "offset" is the port minus the cable's first one.
#define DISK_DMA_PORT_COUNT 8
#define DISK_DMA_CALLED 0x04 // in its status: the cable called the CPU
void disk_dma_write(Disk *disk, uint16_t offset, uint8_t size, uint32_t value);
uint32_t disk_dma_read(const Disk *disk, uint16_t offset, uint8_t size);

// Moves what a command has waiting, if the guest started the bus master. Call it after each write
// to the disk's ports or the bus master's, because a guest may do those in any order. "memory" is
// the guest's memory, from its address 0.
void disk_dma_run(Disk *disk, uint8_t *memory, size_t memory_size);

#endif
