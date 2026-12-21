// The bus master of the Intel IDE chip: the ports of one cable. The layout is the same in every
// PC since the 1990s, so all drivers know it:
//   port 0: command. Bit 0 starts or stops a move, bit 3 says which way.
//   port 2: status. See below.
//   ports 4 to 7: the address of a table in memory. It lists the pieces of memory to fill.
// The moves themselves aren't here yet: the disks say that they can't do DMA, so nobody asks.
#include "disk.h"

#define COMMAND 0
#define STATUS 2
#define TABLE 4

// Bits of the status. The guest clears ERROR and CALLED by writing a 1 there.
#define ERROR 0x02
#define CALLED DISK_DMA_CALLED // a driver looks here to know whether its cable called the CPU
#define DMA_ABLE 0x60   // the BIOS writes here which of the 2 disks may move data alone
#define COMMAND_BITS 0x09 // start and direction. The rest doesn't exist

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
