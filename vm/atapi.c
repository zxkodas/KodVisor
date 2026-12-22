// The CD drive. It only reads, and it does each command at once, like the hard disk.
// Missing, because nothing we run needs it yet: a guest that opens the drive itself, and the
// commands that ask about its features (MODE SENSE, GET CONFIGURATION).
#include "atapi.h"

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
#define REQUEST_SENSE 0x03
#define INQUIRY 0x12
#define START_STOP_UNIT 0x1B
#define PREVENT_REMOVAL 0x1E
#define READ_CAPACITY 0x25
#define READ_10 0x28
#define READ_TOC 0x43
#define READ_12 0xA8

// Why a command failed: "sense" keys, and a code that says more.
#define SENSE_NOT_READY 2
#define SENSE_MEDIUM_ERROR 3
#define SENSE_ILLEGAL_REQUEST 5
#define SENSE_ATTENTION 6 // something happened that the guest didn't do
#define CODE_UNREADABLE 0x11
#define CODE_BAD_COMMAND 0x20
#define CODE_BAD_ADDRESS 0x21
#define CODE_BAD_FIELD 0x24
#define CODE_CHANGED 0x28
#define CODE_NO_DISC 0x3A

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

static uint32_t block_count(const Disk *disk)
{
    return (uint32_t)(disk->storage.sector_count / (CD_BLOCK_SIZE / SECTOR_SIZE));
}

// The ends of a command. The guest always gets an interrupt, and then reads the status.
static void finish(Disk *disk)
{
    disk->registers[COUNT] = REASON_DONE;
    disk->status = STATUS_READY;
    disk->error = 0;
    disk->is_calling = true;
    disk->dma.pending = false;
}

static void fail(Disk *disk, uint8_t key, uint8_t code)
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
    // A command may be in the middle of the old disc. It gets what the drive has read already, and
    // then it fails, because load_block looks for this.
    disk->cd.lost_disc = disk->cd.blocks_left > 0;
}

// Before a command that needs a disc. Returns false if it can't go on, and tells the guest why.
static bool has_disc(Disk *disk)
{
    if (!disk->storage.sector_count || disk->cd.change == CHANGE_SAY_EMPTY) {
        if (disk->cd.change == CHANGE_SAY_EMPTY) disk->cd.change = CHANGE_SAY_NEW;
        fail(disk, SENSE_NOT_READY, CODE_NO_DISC);
        return false;
    }
    if (disk->cd.change == CHANGE_SAY_NEW) {
        disk->cd.change = CHANGE_NONE;
        fail(disk, SENSE_ATTENTION, CODE_CHANGED);
        return false;
    }
    return true;
}

// Gets the next block of the CD. A block is 4 sectors of the file.
static bool load_block(Disk *disk)
{
    const int parts = CD_BLOCK_SIZE / SECTOR_SIZE;
    if (disk->cd.lost_disc) {
        fail(disk, SENSE_NOT_READY, CODE_NO_DISC);
        return false;
    }
    for (int i = 0; i < parts; i++) {
        uint64_t sector = (uint64_t)disk->cd.next_block * parts + i;
        disk->uses++;
        if (!disk->storage.read(disk->storage.context, sector, disk->cd.data + i * SECTOR_SIZE)) {
            fail(disk, SENSE_MEDIUM_ERROR, CODE_UNREADABLE);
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
            finish(disk);
            return;
        }
        if (!load_block(disk)) return;
    }
    start_chunk(disk);
}

// Sends "size" bytes of "data", or fewer if the guest asked for fewer.
static void send(Disk *disk, uint32_t size, uint32_t most)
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
    if (worked) finish(disk);
    else fail(disk, SENSE_ILLEGAL_REQUEST, CODE_BAD_FIELD);
}

static void put_big(uint8_t *to, uint32_t value)
{
    for (int i = 0; i < 4; i++) to[i] = (uint8_t)(value >> (24 - 8 * i));
}

static uint32_t get_big(const uint8_t *from, int size)
{
    uint32_t value = 0;
    for (int i = 0; i < size; i++) value = value << 8 | from[i];
    return value;
}

static void request_sense(Disk *disk)
{
    uint8_t *data = disk->cd.data;
    memset(data, 0, 18);
    data[0] = 0x70;
    data[2] = disk->cd.sense_key;
    data[7] = 10; // how many bytes follow
    data[12] = disk->cd.sense_code;
    disk->cd.sense_key = disk->cd.sense_code = 0; // now the guest knows
    send(disk, 18, disk->cd.packet[4]);
}

// Texts have a fixed size, with spaces at the end. In the answer to IDENTIFY, the two letters of
// each pair are swapped, like in disk.c.
static void set_text(uint8_t *to, int size, const char *text, bool swapped)
{
    for (int i = 0; i < size; i++) to[swapped ? i ^ 1 : i] = *text ? (uint8_t)*text++ : ' ';
}

static void inquiry(Disk *disk)
{
    uint8_t *data = disk->cd.data;
    memset(data, 0, 36);
    data[0] = 0x05; // a CD drive
    data[1] = 0x80; // the disc can be taken out
    data[3] = 0x21; // the form of this answer
    data[4] = 31;   // how many bytes follow
    set_text(data + 8, 8, "KodVisor", false);
    set_text(data + 16, 16, "Virtual CD-ROM", false);
    set_text(data + 32, 4, "1.0", false);
    send(disk, 36, disk->cd.packet[4]);
}

static void read_capacity(Disk *disk)
{
    put_big(disk->cd.data, block_count(disk) - 1); // the number of the last block
    put_big(disk->cd.data + 4, CD_BLOCK_SIZE);
    send(disk, 8, 8);
}

// Addresses on a CD are minutes, seconds and frames (75 per second), and they start 2 seconds
// late. Some programs ask for those, others for block numbers.
static void put_address(uint8_t *to, uint32_t block, bool as_time)
{
    if (!as_time) {
        put_big(to, block);
        return;
    }
    block += 150;
    to[0] = 0;
    to[1] = (uint8_t)(block / (75 * 60));
    to[2] = (uint8_t)(block / 75 % 60);
    to[3] = (uint8_t)(block % 75);
}

// The table of contents: a list of tracks. The CD has just one, with data. 0xAA is how a CD
// calls the point where its tracks end.
static void read_toc(Disk *disk)
{
    const uint8_t *packet = disk->cd.packet;
    bool as_time = packet[1] & 2;
    int format = packet[2] & 0x0F;
    if (format == 0) format = packet[9] >> 6; // old programs say it here
    uint8_t first = packet[6];
    uint8_t *data = disk->cd.data;
    memset(data, 0, 20);
    int size;
    if (format == 1) { // the last session. A CD can be written in several turns
        size = 12;
        data[2] = data[3] = 1;
        data[5] = 0x14;
        data[6] = 1;
    } else if (format == 0 && (first <= 1 || first == 0xAA)) {
        size = first == 0xAA ? 12 : 20;
        uint8_t *track = data + 4;
        data[2] = data[3] = 1;
        if (first != 0xAA) {
            track[1] = 0x14;
            track[2] = 1;
            put_address(track + 4, 0, as_time);
            track += 8;
        }
        track[1] = 0x14;
        track[2] = 0xAA;
        put_address(track + 4, block_count(disk), as_time);
    } else {
        fail(disk, SENSE_ILLEGAL_REQUEST, CODE_BAD_FIELD);
        return;
    }
    data[1] = (uint8_t)(size - 2); // how many bytes follow
    send(disk, (uint32_t)size, (uint32_t)get_big(packet + 7, 2));
}

static void read_blocks(Disk *disk, uint32_t first, uint32_t count)
{
    if ((uint64_t)first + count > block_count(disk)) {
        fail(disk, SENSE_ILLEGAL_REQUEST, CODE_BAD_ADDRESS);
        return;
    }
    disk->cd.next_block = first;
    disk->cd.blocks_left = count;
    disk->cd.size = disk->cd.position = 0;
    continue_transfer(disk);
}

// The packet is complete.
static void run_packet(Disk *disk)
{
    const uint8_t *packet = disk->cd.packet;
    switch (packet[0]) {
    case TEST_UNIT_READY:
        if (has_disc(disk)) finish(disk);
        break;
    case START_STOP_UNIT: // there's no tray to open
    case PREVENT_REMOVAL:
        finish(disk);
        break;
    case REQUEST_SENSE:
        request_sense(disk);
        break;
    case INQUIRY:
        inquiry(disk);
        break;
    case READ_CAPACITY:
        if (has_disc(disk)) read_capacity(disk);
        break;
    case READ_TOC:
        if (has_disc(disk)) read_toc(disk);
        break;
    case READ_10:
        if (has_disc(disk)) read_blocks(disk, get_big(packet + 2, 4), get_big(packet + 7, 2));
        break;
    case READ_12:
        if (has_disc(disk)) read_blocks(disk, get_big(packet + 2, 4), get_big(packet + 6, 4));
        break;
    default:
        fail(disk, SENSE_ILLEGAL_REQUEST, CODE_BAD_COMMAND);
        break;
    }
}

static void identify_packet(Disk *disk)
{
    uint8_t *data = disk->cd.data;
    memset(data, 0, SECTOR_SIZE);
    data[0] = 0x80; // word 0: a drive with packets,
    data[1] = 0x85; // that is a CD drive (type 5), with a disc that can be taken out
    set_text(data + 20, 20, "1", true); // serial number
    set_text(data + 46, 8, "1.0", true);
    set_text(data + 54, 40, "VM CD-ROM", true);
    data[98] = 0x00; // word 49: it knows block numbers
    data[99] = 0x03; // and DMA
    data[106] = 0x04; // word 53: word 88 is filled
    uint16_t multiword, ultra;
    disk_dma_speeds(disk, &multiword, &ultra);
    data[126] = (uint8_t)multiword, data[127] = (uint8_t)(multiword >> 8); // word 63
    data[176] = (uint8_t)ultra, data[177] = (uint8_t)(ultra >> 8);         // word 88
    disk->cd.limit = SECTOR_SIZE; // always all at once
    send(disk, SECTOR_SIZE, SECTOR_SIZE);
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
        identify_packet(disk);
        break;
    case DEVICE_RESET:
        atapi_set_signature(disk);
        disk->status = STATUS_READY;
        disk->error = 1;
        disk->is_calling = true;
        break;
    case SET_FEATURES:
        if (disk_set_features(disk)) finish(disk);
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
