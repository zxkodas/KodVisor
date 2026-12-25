// The AHCI controller. The guest does this for each command:
// 1. It fills a slot of the command list. The slot says where the "command table" is.
// 2. In the table it puts the command (a FIS with the same registers as an IDE disk has), and a list
//    of the pieces of memory where the bytes go ("PRDT").
// 3. It writes the slot's bit to PxCI. Then we do the whole command right away.
// All these addresses come from the guest, so every one goes through guest_memory().
#include "ahci.h"

#include "disk_ports.h"
#include "guest_memory.h"

#include <string.h>

// Registers of the whole controller.
enum { CAP = 0x00, GHC = 0x04, IS = 0x08, PI = 0x0C, VS = 0x10 };

// The ports' registers start here, and each port has this many bytes.
#define PORTS_AT 0x100
#define PORT_BYTES 0x80
enum {
    CLB = 0x00, CLBU = 0x04, FB = 0x08, FBU = 0x0C, PX_IS = 0x10, IE = 0x14, CMD = 0x18,
    TFD = 0x20, SIG = 0x24, SSTS = 0x28, SCTL = 0x2C, SERR = 0x30, CI = 0x38
};

// CAP: what the controller can do. Addresses of 64 bits, the slowest SATA speed, only AHCI (no IDE
// ports besides), 32 slots. No NCQ (bit 30 off).
#define CAPABILITIES (1u << 31 | 1u << 20 | 1u << 18 | (SLOTS - 1) << 8 | (AHCI_PORTS - 1))
#define SLOTS 32
#define VERSION 0x00010301 // the specification 1.3.1

#define RESET_ALL 0x1u      // in GHC
#define INTERRUPTS_ON 0x2u
#define AHCI_ON (1u << 31)

#define START 0x1u     // in PxCMD: run the command list
#define POWERED 0x6u   // "spun up" and "powered on", which our disks always are
#define TAKE_FIS 0x10u // write answers into the FIS area
#define FIS_RUNS (1u << 14) // these two say that the work of the two bits above goes on. Ours
#define LIST_RUNS (1u << 15) // starts and stops at once, so they follow them

#define GOT_D2H 0x1u // in PxIS: the disk's answer is here ("device to host")
#define GOT_PIO 0x2u // the same, for a command whose data the disk "gives" without the bus master
#define GOT_LAST 0x20u // a piece of memory that asked for this has been used
#define BAD_ADDRESS (1u << 29) // a list pointed outside of the memory ("host bus fatal error")
#define COMMAND_FAILED (1u << 30) // the disk said so

// Command list, command table and FIS area.
#define SLOT_BYTES 32
#define SLOT_IS_WRITE 0x40u
#define TABLE_PIECES 0x80 // where the list of memory pieces starts in the command table
#define PIECE_BYTES 16
#define FIS_AREA 256
#define PIO_FIS_AT 0x20
#define D2H_FIS_AT 0x40
#define FIS_BYTES 20
#define FIS_TO_DISK 0x27
#define FIS_IS_COMMAND 0x80 // otherwise the FIS only changes the control register
#define FIS_FROM_DISK 0x34
#define FIS_PIO_SETUP 0x5F

#define SIGNATURE 0x00000101 // what a hard disk says after a reset. A CD drive says another thing
#define LINK_UP 0x113        // PxSSTS: a disk is there, at the first speed, and awake
#define NOTHING_THERE 0x7F   // PxTFD without a disk

static bool has_disk(const AhciPort *port)
{
    return port->disk.storage.sector_count != 0;
}

// A reset of the cable or of the whole controller: the disk starts again, as after power on.
static void reset_disk(AhciPort *port)
{
    if (has_disk(port)) disk_restart(&port->disk);
}

static void reset_controller(Ahci *ahci)
{
    ahci->wants_interrupts = false;
    for (int i = 0; i < AHCI_PORTS; i++) {
        AhciPort *port = &ahci->ports[i];
        port->reasons = port->wanted = port->command = port->control = port->issued = 0;
        port->slot = 0;
        port->has_failed = false;
        reset_disk(port); // the addresses of the lists stay, as in the specification
    }
}

void ahci_init(Ahci *ahci, uint8_t *memory, size_t memory_size)
{
    memset(ahci, 0, sizeof(*ahci));
    ahci->memory = memory;
    ahci->memory_size = memory_size;
}

void ahci_connect(Ahci *ahci, int port, const DiskStorage *storage)
{
    disk_init(&ahci->ports[port].disk, storage);
}

void ahci_restart(Ahci *ahci)
{
    reset_controller(ahci);
    for (int i = 0; i < AHCI_PORTS; i++) {
        AhciPort *port = &ahci->ports[i];
        port->list = port->list_high = port->fis = port->fis_high = 0;
    }
}

static uint64_t join(uint32_t low, uint32_t high)
{
    return (uint64_t)high << 32 | low;
}

// Ends the command with an error, however far it got.
static void give_up(Disk *disk)
{
    disk->dma.pending = false;
    disk->status = STATUS_READY | STATUS_ERROR;
    disk->error = ERROR_REFUSED;
}

// Moves some bytes between the disk and "bytes", at most "room". Returns 0 when the disk has no more
// to give or take.
static uint32_t move_some(Disk *disk, uint8_t *bytes, uint32_t room)
{
    if (disk->dma.pending) { // the command for the bus master: whole sectors at once if possible
        uint32_t moved = disk_move_whole_sectors(disk, bytes, room);
        if (moved) return moved;
        uint8_t *part;
        uint32_t count = disk_dma_part(disk, &part);
        if (count > room) count = room;
        if (!count) return 0;
        if (disk->is_writing) memcpy(part, bytes, count);
        else memcpy(bytes, part, count);
        disk_dma_moved(disk, count);
        return count;
    }
    if (!(disk->status & STATUS_DATA)) return 0;
    // Commands like IDENTIFY give their data through the data port, 2 bytes at a time.
    uint16_t word;
    if (disk->is_writing) {
        memcpy(&word, bytes, sizeof(word));
        disk_write(disk, DATA, 2, word);
    } else {
        word = (uint16_t)disk_read(disk, DATA, 2);
        memcpy(bytes, &word, sizeof(word));
    }
    return sizeof(word);
}

// Goes through the list of memory pieces. Returns false if one of them isn't in the memory.
// "moved" counts the bytes, and "reasons" gets the bit for a piece that asked for an interrupt.
static bool move_pieces(Ahci *ahci, Disk *disk, uint64_t table, int pieces, uint32_t *moved,
                        uint32_t *reasons)
{
    for (int i = 0; i < pieces && (disk->dma.pending || disk->status & STATUS_DATA); i++) {
        // "table" is inside the memory (checked by the caller), so adding to it can't go around.
        const uint8_t *piece = guest_memory(ahci->memory, ahci->memory_size,
                                            table + TABLE_PIECES + (uint64_t)i * PIECE_BYTES,
                                            PIECE_BYTES);
        if (!piece) return false;
        uint64_t address = read_number(piece, 8) & ~1ull;
        uint32_t last = (uint32_t)read_number(piece + 12, 4);
        uint32_t room = ((last & 0x3FFFFF) | 1) + 1; // it says one less, and is always even
        uint8_t *bytes = guest_memory(ahci->memory, ahci->memory_size, address, room);
        if (!bytes) return false;
        while (room) {
            uint32_t count = move_some(disk, bytes, room);
            if (!count) break;
            bytes += count;
            room -= count;
            *moved += count;
        }
        if (last & 1u << 31) *reasons |= GOT_LAST;
    }
    return true;
}

// The disk's registers as an answer, which the guest reads from its memory.
static void write_fis(uint8_t *fis, const Disk *disk, uint8_t type, uint8_t flags)
{
    memset(fis, 0, FIS_BYTES);
    fis[0] = type;
    fis[1] = flags;
    fis[2] = disk->status;
    fis[3] = disk->error;
    for (int i = 0; i < 3; i++) {
        fis[4 + i] = disk->registers[SECTOR_LOW + i];
        fis[8 + i] = disk->previous[SECTOR_LOW + i];
    }
    fis[7] = disk->registers[DEVICE];
    fis[12] = disk->registers[COUNT];
    fis[13] = disk->previous[COUNT];
}

// Tells the guest how it went. "pio_bytes" is for a command whose data came through the data port.
static void answer(Ahci *ahci, AhciPort *port, uint32_t pio_bytes)
{
    const Disk *disk = &port->disk;
    if (disk->status & STATUS_ERROR) {
        port->reasons |= COMMAND_FAILED;
        port->has_failed = true;
    }
    port->reasons |= GOT_D2H | (pio_bytes ? GOT_PIO : 0);
    if (!(port->command & TAKE_FIS)) return;
    uint8_t *area = guest_memory(ahci->memory, ahci->memory_size, join(port->fis & ~0xFFu,
                                 port->fis_high), FIS_AREA);
    if (!area) {
        port->reasons |= BAD_ADDRESS;
        return;
    }
    if (pio_bytes) { // Linux reads the status of such a command from here
        uint8_t *fis = area + PIO_FIS_AT;
        write_fis(fis, disk, FIS_PIO_SETUP, 0x60);
        fis[15] = disk->status;
        fis[16] = (uint8_t)pio_bytes;
        fis[17] = (uint8_t)(pio_bytes >> 8);
    }
    write_fis(area + D2H_FIS_AT, disk, FIS_FROM_DISK, 0x40);
}

// A FIS from the guest that isn't a command changes the control register. Linux resets a disk with
// two of them: one turns the reset on, the next one off. Only then does the disk answer.
static void use_control(Ahci *ahci, AhciPort *port, uint8_t control)
{
    bool was_in_reset = port->disk.control & CONTROL_RESET;
    disk_write_control(&port->disk, control);
    if (was_in_reset && !(control & CONTROL_RESET)) answer(ahci, port, 0);
}

// Sends the registers of a command FIS to the disk, as an IDE guest would write them one by one.
static void send_command(Disk *disk, const uint8_t *fis)
{
    // The "previous" values are the high halves of long numbers, so they go first.
    static const struct { uint8_t port, high, low; } registers[] = {
        {ERROR_OR_FEATURES, 11, 3}, {COUNT, 13, 12},      {SECTOR_LOW, 8, 4},
        {SECTOR_MIDDLE, 9, 5},      {SECTOR_HIGH, 10, 6},
    };
    for (size_t i = 0; i < sizeof(registers) / sizeof(registers[0]); i++) {
        disk_write(disk, registers[i].port, 1, fis[registers[i].high]);
        disk_write(disk, registers[i].port, 1, fis[registers[i].low]);
    }
    // A SATA cable has only one disk, so the "second disk" bit means nothing here.
    disk_write(disk, DEVICE, 1, fis[7] & ~SECOND_DISK);
    disk_write(disk, STATUS_OR_COMMAND, 1, fis[2]);
}

// Does the command in a slot.
static void run_slot(Ahci *ahci, AhciPort *port, int slot)
{
    Disk *disk = &port->disk;
    port->slot = slot;
    uint64_t list = join(port->list & ~0x3FFu, port->list_high);
    uint8_t *header = guest_memory(ahci->memory, ahci->memory_size, list, SLOTS * SLOT_BYTES);
    uint8_t *table = NULL;
    uint64_t table_address = 0;
    uint32_t flags = 0;
    if (header) {
        header += slot * SLOT_BYTES;
        flags = (uint32_t)read_number(header, 4);
        table_address = read_number(header + 8, 8) & ~0x7Full;
        table = guest_memory(ahci->memory, ahci->memory_size, table_address, TABLE_PIECES);
    }
    if (!table || table[0] != FIS_TO_DISK) {
        give_up(disk);
        port->reasons |= BAD_ADDRESS;
        answer(ahci, port, 0);
        return;
    }
    if (!(table[1] & FIS_IS_COMMAND)) {
        use_control(ahci, port, table[15]);
        port->issued &= ~(1u << slot);
        return;
    }

    send_command(disk, table);
    bool gives_data = disk->dma.pending || disk->status & STATUS_DATA;
    bool is_pio = gives_data && !disk->dma.pending && !disk->is_writing;
    uint32_t moved = 0;
    if (gives_data) {
        bool says_write = flags & SLOT_IS_WRITE;
        if (says_write != disk->is_writing) {
            give_up(disk);
        } else if (!move_pieces(ahci, disk, table_address, flags >> 16, &moved, &port->reasons)) {
            give_up(disk);
            port->reasons |= BAD_ADDRESS;
        }
    }
    // The list may have had too little room.
    if (disk->dma.pending) disk_dma_end(disk);
    else if (disk->status & STATUS_DATA) give_up(disk);

    memcpy(header + 4, &moved, sizeof(moved)); // how many bytes moved. The UEFI checks it
    answer(ahci, port, is_pio ? moved : 0);
    // A failed command stays issued, until the guest stops the port.
    if (!port->has_failed) port->issued &= ~(1u << slot);
}

static void run_commands(Ahci *ahci, AhciPort *port)
{
    for (int slot = 0; slot < SLOTS; slot++) {
        if (port->has_failed || !has_disk(port) || !(port->command & START)) return;
        if (port->issued & 1u << slot) run_slot(ahci, port, slot);
    }
}

// Which ports want to interrupt?
static uint32_t calling_ports(const Ahci *ahci)
{
    uint32_t bits = 0;
    for (int i = 0; i < AHCI_PORTS; i++) {
        if (ahci->ports[i].reasons & ahci->ports[i].wanted) bits |= 1u << i;
    }
    return bits;
}

bool ahci_is_calling(const Ahci *ahci)
{
    return ahci->wants_interrupts && calling_ports(ahci);
}

static uint32_t read_port(const AhciPort *port, uint32_t offset)
{
    // While the guest holds the cable in reset, the disk isn't there.
    bool is_there = has_disk(port) && (port->control & 0xF) != 1;
    switch (offset) {
    case CLB: return port->list;
    case CLBU: return port->list_high;
    case FB: return port->fis;
    case FBU: return port->fis_high;
    case PX_IS: return port->reasons;
    case IE: return port->wanted;
    case CMD:
        return port->command | POWERED | (uint32_t)port->slot << 8
             | (port->command & START ? LIST_RUNS : 0) | (port->command & TAKE_FIS ? FIS_RUNS : 0);
    case TFD: return is_there ? port->disk.status | port->disk.error << 8 : NOTHING_THERE;
    case SIG: return is_there ? SIGNATURE : UINT32_MAX;
    case SSTS: return is_there ? LINK_UP : 0;
    case SCTL: return port->control;
    case CI: return port->issued;
    default: return 0; // also PxSERR: our cable never has errors
    }
}

static void write_port(Ahci *ahci, AhciPort *port, uint32_t offset, uint32_t value)
{
    switch (offset) {
    case CLB: port->list = value; break;
    case CLBU: port->list_high = value; break;
    case FB: port->fis = value; break;
    case FBU: port->fis_high = value; break;
    case PX_IS: port->reasons &= ~value; break;
    case IE: port->wanted = value; break;
    case CMD:
        port->command = value & (START | TAKE_FIS);
        if (!(value & START)) { // stopping forgets the commands, and an error
            port->issued = 0;
            port->slot = 0;
            port->has_failed = false;
        }
        break;
    case SCTL:
        // 1 in the low bits holds the cable in reset. The disk restarts when the guest lets go.
        if ((port->control & 0xF) == 1 && (value & 0xF) != 1) reset_disk(port);
        port->control = value;
        break;
    case CI:
        if (port->command & START) port->issued |= value;
        run_commands(ahci, port);
        break;
    }
}

uint32_t ahci_read(const Ahci *ahci, uint32_t offset)
{
    offset &= ~3u;
    if (offset >= PORTS_AT) {
        uint32_t port = (offset - PORTS_AT) / PORT_BYTES;
        if (port >= AHCI_PORTS) return 0;
        return read_port(&ahci->ports[port], (offset - PORTS_AT) % PORT_BYTES);
    }
    switch (offset) {
    case CAP: return CAPABILITIES;
    case GHC: return AHCI_ON | (ahci->wants_interrupts ? INTERRUPTS_ON : 0);
    case IS: return calling_ports(ahci); // the guest clears a port's PxIS, and its bit goes too
    case PI: return (1u << AHCI_PORTS) - 1;
    case VS: return VERSION;
    default: return 0;
    }
}

void ahci_write(Ahci *ahci, uint32_t offset, uint32_t value)
{
    offset &= ~3u;
    if (offset >= PORTS_AT) {
        uint32_t port = (offset - PORTS_AT) / PORT_BYTES;
        if (port < AHCI_PORTS) {
            write_port(ahci, &ahci->ports[port], (offset - PORTS_AT) % PORT_BYTES, value);
        }
        return;
    }
    if (offset != GHC) return;
    // The reset is over at once, so the guest reads a 0 in that bit right away.
    if (value & RESET_ALL) reset_controller(ahci);
    else ahci->wants_interrupts = value & INTERRUPTS_ON;
}
