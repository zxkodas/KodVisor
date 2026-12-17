// The hard disk. It does each command at once, so the guest never sees it busy.
// Some things are missing, because no guest needs them yet: a second disk on the same cable,
// addresses with cylinders and heads instead of a sector number, and DMA. That is when the
// disk writes to the memory itself, and the CPU can do something else meanwhile.
#include "disk.h"

#include <string.h>

// The ports.
enum {
    DATA = 0,
    ERROR_OR_FEATURES = 1, // what went wrong, when the guest reads it
    COUNT = 2,             // of sectors
    SECTOR_LOW = 3,        // these three are the number of the first sector
    SECTOR_MIDDLE = 4,
    SECTOR_HIGH = 5,
    DEVICE = 6,            // which disk, and the highest part of a short sector number
    STATUS_OR_COMMAND = 7
};

// In DEVICE.
#define USES_SECTOR_NUMBERS 0x40
#define SECOND_DISK 0x10

// In the status.
#define STATUS_BUSY 0x80
#define STATUS_READY 0x50 // two bits: the disk turns, and its head is in the right place
#define STATUS_DATA 0x08  // the guest has to read or write the data port now
#define STATUS_ERROR 0x01

// Errors.
#define ERROR_BAD_SECTOR 0x40
#define ERROR_NO_SUCH_SECTOR 0x10
#define ERROR_REFUSED 0x04

// In the control port.
#define CONTROL_READ_PREVIOUS 0x80
#define CONTROL_RESET 0x04
#define CONTROL_NO_INTERRUPTS 0x02

// Commands. "Long" ones have sector numbers of 48 bits instead of 28. With 28 bits, a disk
// can't have more than 128 GiB.
#define READ_SECTORS 0x20
#define READ_SECTORS_LONG 0x24
#define WRITE_SECTORS 0x30
#define WRITE_SECTORS_LONG 0x34
#define IDENTIFY 0xEC // "who are you?"

static void reset(Disk *disk)
{
    memset(disk->registers, 0, sizeof(disk->registers));
    memset(disk->previous, 0, sizeof(disk->previous));
    // Guests look at these two to know what is connected. A CD drive has other numbers.
    disk->registers[COUNT] = 1;
    disk->registers[SECTOR_LOW] = 1;
    disk->status = STATUS_READY;
    disk->error = 1; // after a reset this isn't an error. It means "I'm fine"
    disk->is_calling = false;
}

void disk_init(Disk *disk, const DiskStorage *storage)
{
    *disk = (Disk){.storage = *storage};
    reset(disk);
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
    }
    // Nobody needs to move 0 sectors, so 0 means one more than the biggest number.
    if (count == 0) count = is_long ? 0x10000 : 0x100;

    if (!(now[DEVICE] & USES_SECTOR_NUMBERS)) {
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
    // Old programs think of a disk as a stack of plates. A head reads each side, and each
    // head finds 63 sectors on one of its circles, or "cylinders". These numbers are
    // invented, but every VM uses them. They have limits, so big disks say less than they have.
    const int heads = 16, sectors = 63;
    uint64_t count = disk->storage.sector_count;
    uint64_t cylinders = count / (heads * sectors);
    if (cylinders > 16383) cylinders = 16383;
    uint64_t short_count = count < 0x0FFFFFFF ? count : 0x0FFFFFFF;

    memset(disk->block, 0, sizeof(disk->block));
    set_word(disk, 0, 0x0040); // a disk that can't be taken out
    set_word(disk, 1, cylinders);
    set_word(disk, 3, heads);
    set_word(disk, 6, sectors);
    set_text(disk, 10, 20, "1"); // serial number
    set_text(disk, 23, 8, "1.0");
    set_text(disk, 27, 40, "VM disk");
    set_word(disk, 49, 0x0200); // it knows sector numbers
    set_word(disk, 60, short_count);
    set_word(disk, 61, short_count >> 16);
    set_word(disk, 80, 0x0040); // it follows version 6 of the ATA rules
    set_word(disk, 83, 0x4400); // it knows the long commands
    set_word(disk, 84, 0x4000);
    set_word(disk, 86, 0x0400); // and they're on
    set_word(disk, 87, 0x4000);
    for (int i = 0; i < 4; i++) set_word(disk, 100 + i, count >> 16 * i);
    answer(disk, STATUS_DATA, 0);
}

static void start_command(Disk *disk, uint8_t command)
{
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
    return disk->line && !was_on;
}
