// The hard disk. It does each command at once, so the guest never sees it busy.
// Some things are missing, because no guest needs them yet: a second disk on the same cable, and
// DMA. That is when the disk writes to the memory itself, and the CPU can do something else
// meanwhile.
#include "disk.h"

#include "atapi.h"
#include "disk_ports.h"

#include <string.h>

// Commands. "Long" ones have sector numbers of 48 bits instead of 28. With 28 bits, a disk
// can't have more than 128 GiB.
#define READ_SECTORS 0x20
#define READ_SECTORS_LONG 0x24
#define WRITE_SECTORS 0x30
#define WRITE_SECTORS_LONG 0x34
#define IDENTIFY 0xEC // "who are you?"
#define SET_GEOMETRY 0x91 // how many heads and sectors to pretend. See find_sector
// Commands with nothing to do here, which real disks accept. Systems send them while they start.
#define RECALIBRATE 0x10        // move the heads to the start. Ours has no heads
#define FLUSH_CACHE 0xE7        // write what's waiting in the disk's memory. We write at once
#define FLUSH_CACHE_LONG 0xEA
#define SET_FEATURES 0xEF       // speeds, caches and such

// Old programs think of a disk as a stack of plates. A head reads each side, and each head finds
// 63 sectors on one of its circles, or "cylinders". These numbers are invented, but every VM
// uses them.
#define HEADS 16
#define SECTORS_PER_TRACK 63

static void reset(Disk *disk)
{
    memset(disk->registers, 0, sizeof(disk->registers));
    memset(disk->previous, 0, sizeof(disk->previous));
    memset(&disk->cd, 0, sizeof(disk->cd));
    // Guests look at these to know what is connected. A CD drive has other numbers.
    disk->registers[COUNT] = 1;
    disk->registers[SECTOR_LOW] = 1;
    disk->heads = HEADS;
    disk->sectors_per_track = SECTORS_PER_TRACK;
    if (disk->is_cd) atapi_set_signature(disk);
    disk->status = STATUS_READY;
    disk->error = 1; // after a reset this isn't an error. It means "I'm fine"
    disk->is_calling = false;
}

void disk_init(Disk *disk, const DiskStorage *storage)
{
    *disk = (Disk){.storage = *storage};
    reset(disk);
}

void disk_init_cd(Disk *disk, const DiskStorage *storage)
{
    *disk = (Disk){.storage = *storage, .is_cd = true};
    reset(disk);
}

void disk_restart(Disk *disk)
{
    if (disk->is_cd) disk_init_cd(disk, &disk->storage);
    else disk_init(disk, &disk->storage);
}

// A command ends, or a sector can move. The guest gets an interrupt for both.
static void answer(Disk *disk, uint8_t status, uint8_t error)
{
    disk->status = STATUS_READY | status;
    disk->error = error;
    disk->position = 0;
    disk->is_calling = true;
}

static void fail(Disk *disk, uint8_t error)
{
    answer(disk, STATUS_ERROR, error);
}

// The number of the first sector, from the cylinder, head and sector that the guest wrote. Windows
// XP says it like this on small disks. Sectors count from 1, the others from 0. So sector 0
// doesn't exist, and gives a number that is too big for any disk.
static uint64_t find_sector(const Disk *disk)
{
    const uint8_t *now = disk->registers;
    int cylinder = now[SECTOR_MIDDLE] | now[SECTOR_HIGH] << 8;
    int head = now[DEVICE] & 0x0F, sector = now[SECTOR_LOW];
    if (sector == 0 || sector > disk->sectors_per_track || head >= disk->heads) {
        return UINT64_MAX / 2; // half, so adding the count to it still fits
    }
    return ((uint64_t)cylinder * disk->heads + head) * disk->sectors_per_track + sector - 1;
}

// Finds out which sectors the guest wants. Returns false if it can't have them.
static bool choose_sectors(Disk *disk, bool is_long)
{
    const uint8_t *now = disk->registers, *before = disk->previous;
    uint64_t sector = now[SECTOR_LOW] | now[SECTOR_MIDDLE] << 8 | now[SECTOR_HIGH] << 16;
    uint32_t count = now[COUNT];
    if (is_long) {
        sector |= (uint64_t)before[SECTOR_LOW] << 24 | (uint64_t)before[SECTOR_MIDDLE] << 32
                | (uint64_t)before[SECTOR_HIGH] << 40;
        count |= before[COUNT] << 8;
    } else {
        sector |= (uint64_t)(now[DEVICE] & 0x0F) << 24;
        if (!(now[DEVICE] & USES_SECTOR_NUMBERS)) sector = find_sector(disk);
    }
    // Nobody needs to move 0 sectors, so 0 means one more than the biggest number.
    if (count == 0) count = is_long ? 0x10000 : 0x100;

    if (is_long && !(now[DEVICE] & USES_SECTOR_NUMBERS)) { // these came after the old way
        fail(disk, ERROR_REFUSED);
        return false;
    }
    if (sector + count > disk->storage.sector_count) {
        fail(disk, ERROR_NO_SUCH_SECTOR);
        return false;
    }
    disk->next_sector = sector;
    disk->sectors_left = count;
    return true;
}

// Gets the next sector, so the guest can read it.
static void load_block(Disk *disk)
{
    if (!disk->storage.read(disk->storage.context, disk->next_sector, disk->block)) {
        fail(disk, ERROR_BAD_SECTOR);
        return;
    }
    disk->next_sector++;
    disk->sectors_left--;
    answer(disk, STATUS_DATA, 0);
}

// The guest filled the block.
static void save_block(Disk *disk)
{
    if (!disk->storage.write(disk->storage.context, disk->next_sector, disk->block)) {
        fail(disk, ERROR_REFUSED);
        return;
    }
    disk->next_sector++;
    disk->sectors_left--;
    answer(disk, disk->sectors_left ? STATUS_DATA : 0, 0);
}

// The answer to IDENTIFY is made of numbers of 2 bytes.
static void set_word(Disk *disk, int word, uint64_t value)
{
    disk->block[word * 2] = (uint8_t)value;
    disk->block[word * 2 + 1] = (uint8_t)(value >> 8);
}

// Texts have a fixed size, with spaces at the end. In each pair of letters, the second one
// goes first: in these numbers of 2 bytes, the first letter is the high half.
static void set_text(Disk *disk, int word, int size, const char *text)
{
    uint8_t *to = disk->block + word * 2;
    for (int i = 0; i < size; i++) to[i ^ 1] = *text ? *text++ : ' ';
}

static void identify(Disk *disk)
{
    // Cylinders have a limit, so big disks say less than they have.
    uint64_t count = disk->storage.sector_count;
    uint64_t cylinders = count / (HEADS * SECTORS_PER_TRACK);
    if (cylinders > 16383) cylinders = 16383;
    uint64_t short_count = count < 0x0FFFFFFF ? count : 0x0FFFFFFF;

    memset(disk->block, 0, sizeof(disk->block));
    set_word(disk, 0, 0x0040); // a disk that can't be taken out
    set_word(disk, 1, cylinders);
    set_word(disk, 3, HEADS);
    set_word(disk, 6, SECTORS_PER_TRACK);
    set_text(disk, 10, 20, "1"); // serial number
    set_text(disk, 23, 8, "1.0");
    set_text(disk, 27, 40, "VM disk");
    // Several sectors per interrupt (READ MULTIPLE): no. Bit 15 must be on anyway.
    set_word(disk, 47, 0x8000);
    set_word(disk, 49, 0x0200); // it knows sector numbers
    set_word(disk, 53, 0x0002); // words 64 to 70 are filled
    set_word(disk, 60, short_count);
    set_word(disk, 61, short_count >> 16);
    // The speeds when the CPU moves the data ("PIO modes"). Modes 0 to 2 always work, and 3 and
    // 4 are here. A guest picks one with SET FEATURES. For us they're all the same.
    set_word(disk, 64, 0x0003);
    for (int i = 65; i <= 68; i++) set_word(disk, i, 120); // the fastest timing, in nanoseconds
    set_word(disk, 80, 0x0040); // it follows version 6 of the ATA rules
    set_word(disk, 83, 0x7400); // it knows the long commands and both FLUSH CACHE
    set_word(disk, 84, 0x4000);
    set_word(disk, 86, 0x3400); // and they're on
    set_word(disk, 87, 0x4000);
    for (int i = 0; i < 4; i++) set_word(disk, 100 + i, count >> 16 * i);
    answer(disk, STATUS_DATA, 0);
}

static void start_command(Disk *disk, uint8_t command)
{
    if (disk->is_cd) {
        atapi_command(disk, command);
        return;
    }
    disk->is_writing = false;
    disk->sectors_left = 0;
    switch (command) {
    case READ_SECTORS:
    case READ_SECTORS_LONG:
        if (choose_sectors(disk, command == READ_SECTORS_LONG)) load_block(disk);
        break;
    case WRITE_SECTORS:
    case WRITE_SECTORS_LONG:
        if (!choose_sectors(disk, command == WRITE_SECTORS_LONG)) break;
        disk->is_writing = true;
        answer(disk, STATUS_DATA, 0);
        disk->is_calling = false; // the guest knows already that it has to give the first one
        break;
    case IDENTIFY:
        identify(disk);
        break;
    case SET_GEOMETRY:
        disk->heads = (disk->registers[DEVICE] & 0x0F) + 1; // the number of the last head
        disk->sectors_per_track = disk->registers[COUNT];
        answer(disk, 0, 0);
        break;
    case RECALIBRATE:
    case FLUSH_CACHE:
    case FLUSH_CACHE_LONG:
    case SET_FEATURES:
        answer(disk, 0, 0); // done
        break;
    default: // SeaBIOS tries a command for CD drives here, to see whether this is one
        fail(disk, ERROR_REFUSED);
        break;
    }
}

// The guest moved one more byte of the block.
static void move_on(Disk *disk)
{
    if (++disk->position < SECTOR_SIZE) return;
    if (disk->is_writing) save_block(disk);
    else if (disk->sectors_left) load_block(disk);
    else disk->status = STATUS_READY; // the guest has everything, so there's nothing to tell
}

// Is the disk that the guest talks to really there?
static bool is_there(const Disk *disk)
{
    return disk->storage.sector_count && !(disk->registers[DEVICE] & SECOND_DISK);
}

void disk_write(Disk *disk, uint16_t offset, uint8_t size, uint32_t value)
{
    if (offset == DATA) {
        if (disk->is_cd) {
            atapi_write_data(disk, size, value);
            return;
        }
        for (int i = 0; i < size; i++) {
            if (!(disk->status & STATUS_DATA) || !disk->is_writing) return;
            disk->block[disk->position] = (uint8_t)(value >> 8 * i);
            move_on(disk);
        }
        return;
    }
    disk->control &= ~CONTROL_READ_PREVIOUS;
    if (offset == STATUS_OR_COMMAND) {
        disk->is_calling = false;
        if (is_there(disk)) start_command(disk, (uint8_t)value);
        return;
    }
    disk->previous[offset] = disk->registers[offset];
    disk->registers[offset] = (uint8_t)value;
}

uint32_t disk_read(Disk *disk, uint16_t offset, uint8_t size)
{
    if (offset == DATA) {
        if (disk->is_cd) return atapi_read_data(disk, size);
        uint32_t value = 0;
        for (int i = 0; i < size; i++) {
            if (!(disk->status & STATUS_DATA) || disk->is_writing) break;
            value |= (uint32_t)disk->block[disk->position] << 8 * i;
            move_on(disk);
        }
        return value;
    }
    if (!is_there(disk)) return 0;
    switch (offset) {
    case ERROR_OR_FEATURES:
        return disk->error;
    case STATUS_OR_COMMAND:
        disk->is_calling = false; // now the guest knows
        return disk->status;
    default:
        return disk->control & CONTROL_READ_PREVIOUS ? disk->previous[offset]
                                                     : disk->registers[offset];
    }
}

void disk_write_control(Disk *disk, uint8_t value)
{
    // The guest turns the reset on, waits a moment, and turns it off again.
    if (value & CONTROL_RESET) disk->status = STATUS_BUSY;
    else if (disk->control & CONTROL_RESET) reset(disk);
    disk->control = value;
}

uint8_t disk_read_control(const Disk *disk)
{
    // The same as the normal status, but the guest can look without taking the call.
    return is_there(disk) ? disk->status : 0;
}

bool disk_take_call(Disk *disk)
{
    bool was_on = disk->line;
    disk->line = disk->is_calling && !(disk->control & CONTROL_NO_INTERRUPTS);
    bool calls = disk->line && !was_on;
    if (calls) disk->dma.status |= DISK_DMA_CALLED;
    return calls;
}
