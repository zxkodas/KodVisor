// AHCI, the way PCs talk to SATA disks since about 2005. It does the job of the old IDE ports and
// the bus master (see disk.h), in another way: the guest writes whole commands into its own memory,
// and then tells the controller where they are by writing one register. So the guest stops the VM a
// few times per command instead of once for every part of it.
//
// The controller has a "port" for each disk. A port has its registers, a "command list" in the
// guest's memory with 32 places ("slots"), and an area where the controller puts the disk's answers
// ("received FIS"; a FIS is a small packet that goes over a SATA cable).
//
// The commands themselves are those of disk.c. This file only passes them on and moves the bytes.
// Details are in the "Serial ATA AHCI" specification, and in Linux's drivers/ata/ahci.h.
//
// Not here: CD drives (ATAPI), and several commands at once ("NCQ"). Every command is finished
// before the guest's write returns, so there is nothing to gain from it.
#ifndef AHCI_H
#define AHCI_H

#include "disk.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AHCI_PORTS 2       // room for two hard disks
#define AHCI_SIZE 0x1000   // bytes of memory addresses, for the registers

typedef struct {
    Disk disk; // empty if its sector_count is 0
    uint32_t list, list_high; // the address of the command list
    uint32_t fis, fis_high;   // the address of the received FIS area
    uint32_t reasons;         // PxIS: what happened. The guest clears bits by writing 1s
    uint32_t wanted;          // PxIE: which of those should interrupt
    uint32_t command;         // PxCMD: only what the guest can change
    uint32_t control;         // PxSCTL: resets the cable
    uint32_t issued;          // PxCI: one bit for each slot that has a command
    int slot;                 // the last one that ran
    bool has_failed;          // after an error nothing runs, until the guest stops the port
} AhciPort;

typedef struct {
    uint8_t *memory; // the guest's RAM
    size_t memory_size;
    bool wants_interrupts; // GHC.IE, the switch for all ports
    AhciPort ports[AHCI_PORTS];
} Ahci;

void ahci_init(Ahci *ahci, uint8_t *memory, size_t memory_size);

// Puts a disk on a port. Without this, the port is empty.
void ahci_connect(Ahci *ahci, int port, const DiskStorage *storage);

// What a restart of the PC does: the disks stay, all the rest is new.
void ahci_restart(Ahci *ahci);

// "offset" counts from the start of the controller's addresses. The registers have 4 bytes.
uint32_t ahci_read(const Ahci *ahci, uint32_t offset);
void ahci_write(Ahci *ahci, uint32_t offset, uint32_t value);

// Does the controller call the CPU now?
bool ahci_is_calling(const Ahci *ahci);

#endif
