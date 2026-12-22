// The CD drive's side of a disk cable. A CD drive speaks ATAPI: it's the hard disk's connection
// again, but the guest sends commands as "packets" of 12 bytes, the same ones that SCSI drives
// understand. disk.c calls these when the cable has a CD drive (disk->is_cd).
#ifndef ATAPI_H
#define ATAPI_H

#include "disk.h"

#define CD_BLOCK_SIZE 2048 // a CD has bigger sectors than a disk. We call them blocks

// After a reset, a drive says what it is with numbers in the registers. A CD drive says 0xEB14.
void atapi_set_signature(Disk *disk);

// The command that the guest wrote in the last register.
void atapi_command(Disk *disk, uint8_t command);

// The user puts in another disc, or takes it out if "storage" has no sectors.
void atapi_change_disc(Disk *disk, const DiskStorage *storage);

// The guest moves bytes through the data port: the packet goes in, and the answer comes out.
void atapi_write_data(Disk *disk, uint8_t size, uint32_t value);
uint32_t atapi_read_data(Disk *disk, uint8_t size);

// The same answer when the bus master takes it: the next bytes, or 0 if there are no more. Then
// the command ends, and "worked" says whether the guest took all of it.
uint32_t atapi_dma_part(Disk *disk, uint8_t **bytes);
void atapi_dma_end(Disk *disk, bool worked);

#endif
