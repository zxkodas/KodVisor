// The bus master of the Intel IDE chip: the ports of one cable. The layout is the same in every
// PC since the 1990s, so all drivers know it:
//   port 0: command. Bit 0 starts or stops a move, bit 3 says which way.
//   port 2: status. See below.
//   ports 4 to 7: the address of a table in memory. It lists the pieces of memory to fill.
// Each entry of the table is 8 bytes: an address, a size (0 means 64 KiB), and a mark on the
// last one. A guest needs such a list because what looks like one piece to a program is often
// scattered in the memory. The moves happen at once, so the guest never sees one going on.
#include "disk_ports.h"

#include <string.h>

#define COMMAND 0
#define STATUS 2
#define TABLE 4

// Bits of the status. The guest clears ERROR and CALLED by writing a 1 there.
#define ERROR 0x02
#define CALLED DISK_DMA_CALLED // a driver looks here to know whether its cable called the CPU
#define DMA_ABLE 0x60   // the BIOS writes here which of the 2 disks may move data alone
#define START 0x01
#define TO_MEMORY 0x08 // the direction: on means a read from the disk
#define COMMAND_BITS (START | TO_MEMORY) // the rest doesn't exist

#define ENTRY_SIZE 8
#define LAST_ENTRY 0x8000
#define MOST_ENTRIES 0x10000 // a table without its mark must still end

#define SET_SPEED 0x03 // the one of SET FEATURES that we remember

static uint8_t read_byte(const Disk *disk, uint16_t offset)
{
    switch (offset) {
    case COMMAND: return disk->dma.command;
    case STATUS: return disk->dma.status;
    case TABLE: case TABLE + 1: case TABLE + 2: case TABLE + 3:
        return (uint8_t)(disk->dma.table >> 8 * (offset - TABLE));
    default: return 0;
    }
}

static void write_byte(Disk *disk, uint16_t offset, uint8_t value)
{
    switch (offset) {
    case COMMAND:
        disk->dma.command = value & COMMAND_BITS;
        break;
    case STATUS:
        disk->dma.status &= ~(value & (ERROR | CALLED));
        disk->dma.status = (disk->dma.status & ~DMA_ABLE) | (value & DMA_ABLE);
        break;
    case TABLE: case TABLE + 1: case TABLE + 2: case TABLE + 3: {
        int shift = 8 * (offset - TABLE);
        disk->dma.table = (disk->dma.table & ~(0xFFu << shift)) | (uint32_t)value << shift;
        disk->dma.table &= ~3u; // the table starts at a multiple of 4
        break;
    }
    }
}

void disk_dma_write(Disk *disk, uint16_t offset, uint8_t size, uint32_t value)
{
    for (int i = 0; i < size && offset + i < DISK_DMA_PORT_COUNT; i++) {
        write_byte(disk, (uint16_t)(offset + i), (uint8_t)(value >> 8 * i));
    }
}

uint32_t disk_dma_read(const Disk *disk, uint16_t offset, uint8_t size)
{
    uint32_t value = 0;
    for (int i = 0; i < size && offset + i < DISK_DMA_PORT_COUNT; i++) {
        value |= (uint32_t)read_byte(disk, (uint16_t)(offset + i)) << 8 * i;
    }
    return value;
}

// The speeds for DMA: the old "multiword" modes and the faster "Ultra DMA" ones. We offer 0 to
// 2 of each, and they're all the same for us. Faster ones would need a special cable.
void disk_dma_speeds(const Disk *disk, uint16_t *multiword, uint16_t *ultra)
{
    int chosen = disk->dma.mode & 7;
    *multiword = (uint16_t)(0x0007 | ((disk->dma.mode & 0xF8) == 0x20 ? 0x100 << chosen : 0));
    *ultra = (uint16_t)(0x0007 | ((disk->dma.mode & 0xF8) == 0x40 ? 0x100 << chosen : 0));
}

// SET FEATURES. A guest says which speed it will use, and IDENTIFY shows it from then on.
bool disk_set_features(Disk *disk)
{
    if (disk->registers[ERROR_OR_FEATURES] != SET_SPEED) return true;
    uint8_t mode = disk->registers[COUNT];
    bool is_dma = mode >= 0x20;
    if (is_dma && ((mode & 0xF8) != 0x20 && (mode & 0xF8) != 0x40)) return false;
    if (is_dma && (mode & 7) > 2) return false;
    if (is_dma) disk->dma.mode = mode;
    return true;
}

// Moves as many whole sectors as fit in "room" straight between the disk and the guest's memory, all
// at once. Asking Windows for each sector alone took much longer. Returns how many bytes moved. After
// a 0, the slow way through "block" has to go on: for a CD, for a piece of memory that ends in the
// middle of a sector, and for a sector that fails, because the slow way finds out which one it is.
// The AHCI controller uses it too.
uint32_t disk_move_whole_sectors(Disk *disk, uint8_t *bytes, uint32_t room)
{
    bool is_between_sectors = disk->position == (disk->is_writing ? 0 : SECTOR_SIZE);
    if (disk->is_cd || !is_between_sectors) return 0;
    uint32_t count = room / SECTOR_SIZE;
    if (count > disk->sectors_left) count = disk->sectors_left;
    if (!count) return 0;
    const DiskStorage *storage = &disk->storage;
    bool worked = disk->is_writing ? storage->write(storage->context, disk->next_sector, count, bytes)
                                   : storage->read(storage->context, disk->next_sector, count, bytes);
    if (!worked) return 0;
    disk->uses += count;
    disk->next_sector += count;
    disk->sectors_left -= count;
    return count * SECTOR_SIZE;
}

// Goes through the table. Returns false if the memory that it names isn't enough, or isn't
// there: the guest chose the addresses, and they must not reach the memory of our program.
static bool move(Disk *disk, uint8_t *memory, size_t memory_size)
{
    bool to_memory = disk->dma.command & TO_MEMORY;
    if (to_memory == disk->is_writing) return false; // the disk goes the other way
    for (int i = 0; i < MOST_ENTRIES; i++) {
        uint64_t at = (uint64_t)disk->dma.table + (uint64_t)i * ENTRY_SIZE;
        if (at + ENTRY_SIZE > memory_size) return false;
        uint32_t address;
        uint16_t size, flags;
        memcpy(&address, memory + at, sizeof(address));
        memcpy(&size, memory + at + 4, sizeof(size));
        memcpy(&flags, memory + at + 6, sizeof(flags));
        address &= ~1u; // both are even numbers
        uint32_t room = size & ~1u ? size & ~1u : 0x10000;
        if ((uint64_t)address + room > memory_size) return false;
        while (room) {
            uint32_t moved = disk_move_whole_sectors(disk, memory + address, room);
            if (moved) {
                address += moved;
                room -= moved;
                continue;
            }
            uint8_t *bytes;
            uint32_t count = disk_dma_part(disk, &bytes);
            if (!count) return true; // all done, or the disk failed and said so
            if (count > room) count = room;
            if (to_memory) memcpy(memory + address, bytes, count);
            else memcpy(bytes, memory + address, count);
            disk_dma_moved(disk, count);
            address += count;
            room -= count;
            if (!disk->dma.pending) return true; // writing failed
        }
        if (flags & LAST_ENTRY) return true;
    }
    return false;
}

void disk_dma_run(Disk *disk, uint8_t *memory, size_t memory_size)
{
    if (!disk->dma.pending || !(disk->dma.command & START)) return;
    bool could_move = move(disk, memory, memory_size);
    if (disk->dma.pending && (!disk_dma_end(disk) || !could_move)) disk->dma.status |= ERROR;
}
