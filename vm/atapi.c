// The CD drive. It only reads, and it does each command at once, like the hard disk.
// This file has the connection, and the commands that do something. Those that only ask something are
// in atapi_answers.c.
#include "atapi_parts.h"

#include "disk_ports.h"

#include <string.h>

// The command that starts a packet, and the others that a CD drive knows by themselves.
#define DEVICE_RESET 0x08
#define PACKET 0xA0
#define IDENTIFY_PACKET 0xA1
#define SET_FEATURES 0xEF // speeds and such
#define BY_DMA 0x01 // in FEATURES, with PACKET: the bus master takes the answer

// In COUNT, while a packet is going on.
#define REASON_COMMAND 0x01 // the drive waits for the packet
#define REASON_TO_GUEST 0x02 // the drive has data for the guest
#define REASON_DONE 0x03

// The commands inside a packet. SCSI drives have them since the 1980s.
#define TEST_UNIT_READY 0x00
#define START_STOP_UNIT 0x1B
#define MOVE_TRAY 0x02 // in its byte 4: the guest wants the tray in or out
#define TRAY_IN 0x01   // and this says which one
#define PREVENT_REMOVAL 0x1E
#define READ_10 0x28
#define READ_12 0xA8

// A drive can't call the guest when the user changes the disc. It says it with an error on the next
// command. We say two things, one after the other, as if the drive had been open for a moment:
// some systems only look for a new disc after they have seen an empty drive. QEMU does it too.
enum { CHANGE_NONE, CHANGE_SAY_EMPTY, CHANGE_SAY_NEW };

void atapi_set_signature(Disk *disk)
{
    disk->registers[COUNT] = 1;
    disk->registers[SECTOR_LOW] = 1;
    disk->registers[SECTOR_MIDDLE] = 0x14;
    disk->registers[SECTOR_HIGH] = 0xEB;
}

// The ends of a command. The guest always gets an interrupt, and then reads the status.
void atapi_finish(Disk *disk)
{
    disk->registers[COUNT] = REASON_DONE;
    disk->status = STATUS_READY;
    disk->error = 0;
    disk->is_calling = true;
    disk->dma.pending = false;
}

void atapi_fail(Disk *disk, uint8_t key, uint8_t code)
{
    disk->cd.sense_key = key;
    disk->cd.sense_code = code;
    disk->registers[COUNT] = REASON_DONE;
    disk->status = STATUS_READY | STATUS_ERROR;
    disk->error = (uint8_t)(key << 4);
    disk->is_calling = true;
    disk->dma.pending = false;
}

// Disk commands that a CD drive doesn't have. It says no, and says what it is again.
static void refuse(Disk *disk)
{
    atapi_set_signature(disk);
    disk->status = STATUS_READY | STATUS_ERROR;
    disk->error = ERROR_REFUSED;
    disk->is_calling = true;
}

void atapi_change_disc(Disk *disk, const DiskStorage *storage)
{
    disk->storage = *storage;
    disk->cd.change = storage->sector_count ? CHANGE_SAY_EMPTY : CHANGE_NONE;
    disk->cd.event = storage->sector_count ? EVENT_NEW_DISC : EVENT_NO_DISC;
    // A command may be in the middle of the old disc. It gets what the drive has read already, and
    // then it fails, because load_block looks for this.
    disk->cd.lost_disc = disk->cd.blocks_left > 0;
}

// Before a command that needs a disc. Returns false if it can't go on, and tells the guest why.
bool atapi_has_disc(Disk *disk)
{
    if (!disk->storage.sector_count || disk->cd.change == CHANGE_SAY_EMPTY) {
        if (disk->cd.change == CHANGE_SAY_EMPTY) disk->cd.change = CHANGE_SAY_NEW;
        atapi_fail(disk, SENSE_NOT_READY, CODE_NO_DISC);
        return false;
    }
    if (disk->cd.change == CHANGE_SAY_NEW) {
        disk->cd.change = CHANGE_NONE;
        atapi_fail(disk, SENSE_ATTENTION, CODE_CHANGED);
        return false;
    }
    return true;
}

// Gets the next block of the CD. A block is 4 sectors of the file.
static bool load_block(Disk *disk)
{
    const int parts = CD_BLOCK_SIZE / SECTOR_SIZE;
    if (disk->cd.lost_disc) {
        atapi_fail(disk, SENSE_NOT_READY, CODE_NO_DISC);
        return false;
    }
    for (int i = 0; i < parts; i++) {
        uint64_t sector = (uint64_t)disk->cd.next_block * parts + i;
        disk->uses++;
        if (!disk->storage.read(disk->storage.context, sector, disk->cd.data + i * SECTOR_SIZE)) {
            atapi_fail(disk, SENSE_MEDIUM_ERROR, CODE_UNREADABLE);
            return false;
        }
    }
    disk->cd.next_block++;
    disk->cd.blocks_left--;
    disk->cd.size = CD_BLOCK_SIZE;
    disk->cd.position = 0;
    return true;
}

// Offers the guest the next piece of what is in "data". Its size goes in two registers, because
// the guest has to know how much to read.
static void start_chunk(Disk *disk)
{
    uint32_t chunk = disk->cd.size - disk->cd.position;
    uint32_t limit = disk->cd.limit & ~1u; // the guest reads 2 bytes at a time
    if (limit == 0) limit = 0xFFFE;
    if (chunk > limit) chunk = limit;
    disk->cd.chunk_end = disk->cd.position + chunk;
    disk->registers[SECTOR_MIDDLE] = (uint8_t)chunk;
    disk->registers[SECTOR_HIGH] = (uint8_t)(chunk >> 8);
    disk->registers[COUNT] = REASON_TO_GUEST;
    disk->status = STATUS_READY | STATUS_DATA;
    disk->error = 0;
    disk->is_calling = true;
}

// Goes on after the guest took a piece, and also starts the first one.
static void continue_transfer(Disk *disk)
{
    if (disk->cd.by_dma && (disk->cd.size || disk->cd.blocks_left)) {
        // There are no pieces and no interrupts in between: the bus master takes everything.
        disk->dma.pending = true;
        disk->registers[COUNT] = REASON_TO_GUEST;
        disk->status = STATUS_READY | STATUS_DATA;
        disk->error = 0;
        return;
    }
    if (disk->cd.position == disk->cd.size) {
        if (!disk->cd.blocks_left) {
            atapi_finish(disk);
            return;
        }
        if (!load_block(disk)) return;
    }
    start_chunk(disk);
}

// Sends "size" bytes of "data", or fewer if the guest asked for fewer.
void atapi_send(Disk *disk, uint32_t size, uint32_t most)
{
    disk->cd.size = size < most ? size : most;
    disk->cd.position = 0;
    disk->cd.blocks_left = 0;
    continue_transfer(disk);
}

uint32_t atapi_dma_part(Disk *disk, uint8_t **bytes)
{
    if (disk->cd.position == disk->cd.size) {
        if (!disk->cd.blocks_left || !load_block(disk)) return 0;
    }
    *bytes = disk->cd.data + disk->cd.position;
    return disk->cd.size - disk->cd.position;
}

void atapi_dma_end(Disk *disk, bool worked)
{
    if (worked) atapi_finish(disk);
    else atapi_fail(disk, SENSE_ILLEGAL_REQUEST, CODE_BAD_FIELD);
}

static void read_blocks(Disk *disk, uint32_t first, uint32_t count)
{
    if ((uint64_t)first + count > atapi_block_count(disk)) {
        atapi_fail(disk, SENSE_ILLEGAL_REQUEST, CODE_BAD_ADDRESS);
        return;
    }
    disk->cd.next_block = first;
    disk->cd.blocks_left = count;
    disk->cd.size = disk->cd.position = 0;
    continue_transfer(disk);
}

// Our drive has no tray. When the guest opens it ("Eject"), the disc is out at once, as if the user
// had been waiting for it. The window notices, and closes the file. Only the user can put one in.
static void start_or_stop(Disk *disk, uint8_t what)
{
    bool wants_out = (what & (MOVE_TRAY | TRAY_IN)) == MOVE_TRAY;
    if (wants_out && disk->cd.is_locked) {
        atapi_fail(disk, SENSE_ILLEGAL_REQUEST, CODE_LOCKED);
        return;
    }
    if (wants_out) atapi_change_disc(disk, &(DiskStorage){0});
    atapi_finish(disk);
}

// The packet is complete.
static void run_packet(Disk *disk)
{
    const uint8_t *packet = disk->cd.packet;
    switch (packet[0]) {
    case TEST_UNIT_READY:
        if (atapi_has_disc(disk)) atapi_finish(disk);
        break;
    case START_STOP_UNIT:
        start_or_stop(disk, packet[4]);
        break;
    case PREVENT_REMOVAL: // systems do this while they use a disc
        disk->cd.is_locked = packet[4] & 1;
        atapi_finish(disk);
        break;
    case READ_10:
        if (atapi_has_disc(disk)) read_blocks(disk, atapi_get_big(packet + 2, 4), atapi_get_big(packet + 7, 2));
        break;
    case READ_12:
        if (atapi_has_disc(disk)) read_blocks(disk, atapi_get_big(packet + 2, 4), atapi_get_big(packet + 6, 4));
        break;
    default:
        if (!atapi_answer(disk)) atapi_fail(disk, SENSE_ILLEGAL_REQUEST, CODE_BAD_COMMAND);
        break;
    }
}

void atapi_command(Disk *disk, uint8_t command)
{
    memset(&disk->cd.packet, 0, sizeof(disk->cd.packet));
    disk->cd.position = disk->cd.size = 0;
    disk->cd.blocks_left = 0;
    disk->cd.lost_disc = false;
    disk->cd.wants_packet = false;
    disk->cd.by_dma = false;
    disk->dma.pending = false;
    switch (command) {
    case PACKET:
        // Before the command, the guest said in 2 registers how much it takes at a time.
        disk->cd.limit = disk->registers[SECTOR_MIDDLE] | disk->registers[SECTOR_HIGH] << 8;
        disk->cd.by_dma = disk->registers[ERROR_OR_FEATURES] & BY_DMA;
        disk->cd.wants_packet = true;
        disk->cd.packet_position = 0;
        disk->registers[COUNT] = REASON_COMMAND;
        disk->status = STATUS_READY | STATUS_DATA;
        break; // no interrupt now: the guest is waiting for this and looks at the status
    case IDENTIFY_PACKET:
        atapi_identify(disk);
        break;
    case DEVICE_RESET:
        atapi_set_signature(disk);
        disk->status = STATUS_READY;
        disk->error = 1;
        disk->is_calling = true;
        break;
    case SET_FEATURES:
        if (disk_set_features(disk)) atapi_finish(disk);
        else refuse(disk);
        break;
    default: // all the commands for hard disks
        refuse(disk);
        break;
    }
}

void atapi_write_data(Disk *disk, uint8_t size, uint32_t value)
{
    for (int i = 0; i < size; i++) {
        if (!(disk->status & STATUS_DATA) || !disk->cd.wants_packet) return;
        disk->cd.packet[disk->cd.packet_position++] = (uint8_t)(value >> 8 * i);
        if (disk->cd.packet_position == (int)sizeof(disk->cd.packet)) {
            disk->cd.wants_packet = false;
            disk->status = STATUS_READY;
            run_packet(disk);
        }
    }
}

uint32_t atapi_read_data(Disk *disk, uint8_t size)
{
    uint32_t value = 0;
    for (int i = 0; i < size; i++) {
        if (!(disk->status & STATUS_DATA) || disk->cd.wants_packet || disk->dma.pending) break;
        value |= (uint32_t)disk->cd.data[disk->cd.position++] << 8 * i;
        if (disk->cd.position == disk->cd.chunk_end) continue_transfer(disk);
    }
    return value;
}
