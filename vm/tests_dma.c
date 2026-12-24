// Tests the moves by DMA without a hypervisor: the guest's memory is an array, and the sectors
// are in another one.
#include "disk.h"
#include "tests.h"

#include <string.h>

// The ports, as in disk_ports.h.
enum { DATA, FEATURES, COUNT, LOW, MIDDLE, HIGH, DEVICE, STATUS };
// The bus master's ports.
enum { DMA_COMMAND = 0, DMA_STATUS = 2, DMA_TABLE = 4 };

#define SECTORS 400
#define READY 0x50
#define HAS_DATA 0x58
#define FAILED 0x51
#define READ_START 0x09  // start, from the disk to the memory
#define WRITE_START 0x01 // start, from the memory to the disk
#define TABLE_AT 0x100
#define BROKEN_SECTOR 300

static uint8_t sectors[SECTORS][SECTOR_SIZE];
static uint8_t memory[0x40000];
static int calls; // how often the disk had to read or write

static bool fake_read(void *context, uint64_t sector, uint32_t count, uint8_t *bytes)
{
    (void)context;
    calls++;
    if (sector <= BROKEN_SECTOR && BROKEN_SECTOR < sector + count) return false;
    memcpy(bytes, sectors[sector], (size_t)count * SECTOR_SIZE);
    return true;
}

static bool fake_write(void *context, uint64_t sector, uint32_t count, const uint8_t *bytes)
{
    (void)context;
    calls++;
    if (sector <= BROKEN_SECTOR && BROKEN_SECTOR < sector + count) return false;
    memcpy(sectors[sector], bytes, (size_t)count * SECTOR_SIZE);
    return true;
}

// As bus.c does it.
static void port(Disk *disk, uint16_t offset, uint8_t value)
{
    disk_write(disk, offset, 1, value);
    disk_dma_run(disk, memory, sizeof(memory));
}

static void master(Disk *disk, uint16_t offset, uint8_t size, uint32_t value)
{
    disk_dma_write(disk, offset, size, value);
    disk_dma_run(disk, memory, sizeof(memory));
}

// One line of the table of memory pieces.
static void entry(int number, uint32_t address, uint16_t size, bool is_last)
{
    uint8_t *to = memory + TABLE_AT + number * 8;
    uint16_t flags = is_last ? 0x8000 : 0;
    memcpy(to, &address, 4);
    memcpy(to + 4, &size, 2);
    memcpy(to + 6, &flags, 2);
}

static void command(Disk *disk, uint8_t number, uint32_t sector, uint8_t count)
{
    port(disk, COUNT, count);
    port(disk, LOW, sector & 0xFF);
    port(disk, MIDDLE, sector >> 8 & 0xFF);
    port(disk, HIGH, 0);
    port(disk, DEVICE, 0xE0);
    port(disk, STATUS, number);
}

// What a driver does: choose the table, give the command, start, and then look and stop.
static void move(Disk *disk, uint8_t number, uint32_t sector, uint8_t count, uint8_t start)
{
    master(disk, DMA_TABLE, 4, TABLE_AT);
    master(disk, DMA_STATUS, 1, 0x06); // forget the last call and error
    master(disk, DMA_COMMAND, 1, start & 0x08);
    command(disk, number, sector, count);
    CHECK(disk_take_call(disk), false); // nothing moves before the start
    CHECK(disk_read_control(disk), HAS_DATA);
    CHECK(disk_read(disk, DATA, 2), 0); // and nothing comes out of the data port
    master(disk, DMA_COMMAND, 1, start);
}

static void expect_end(Disk *disk, uint8_t status, uint8_t master_status)
{
    CHECK(disk_take_call(disk), true);
    CHECK(disk_read(disk, STATUS, 1), status);
    CHECK(disk_dma_read(disk, DMA_STATUS, 1), master_status);
    disk_take_call(disk); // the guest saw it, so the wire is off
    master(disk, DMA_COMMAND, 1, 0);
}

static void test_disk_moves(Disk *disk)
{
    for (int i = 0; i < SECTORS; i++) memset(sectors[i], i, SECTOR_SIZE);

    // 3 sectors into 3 pieces that don't end where the sectors end.
    memset(memory, 0, sizeof(memory));
    entry(0, 0x1000, 100, false);
    entry(1, 0x2000, 1000, false);
    entry(2, 0x3000, 3 * SECTOR_SIZE - 1100, true);
    move(disk, 0xC8, 10, 3, READ_START);
    expect_end(disk, READY, 0x04);
    CHECK(memory[0x1000] == 10 && memory[0x1063] == 10 && memory[0x1064] == 0, true);
    CHECK(memory[0x2000] == 10 && memory[0x2000 + 411] == 10, true);
    CHECK(memory[0x2000 + 412] == 11 && memory[0x2000 + 923] == 11, true);
    CHECK(memory[0x2000 + 924] == 12 && memory[0x2000 + 999] == 12, true);
    CHECK(memory[0x3000] == 12 && memory[0x3000 + 435] == 12 && memory[0x3000 + 436] == 0, true);

    // A size of 0 means 64 KiB. The start may also come before the command.
    entry(0, 0x10000, 0, true);
    master(disk, DMA_COMMAND, 1, READ_START);
    for (uint16_t i = COUNT; i <= HIGH; i++) port(disk, i, 0); // the long command's high halves
    calls = 0;
    command(disk, 0x25, 0, 128);
    expect_end(disk, READY, 0x04);
    CHECK(memory[0x10000 + 127 * SECTOR_SIZE], 127);
    CHECK(calls, 1); // all 128 sectors at once

    // Writing.
    memset(memory + 0x1000, 0xAB, 700);
    memset(memory + 0x5000, 0xCD, 324);
    entry(0, 0x1000, 700, false);
    entry(1, 0x5000, 324, true);
    move(disk, 0xCA, 20, 2, WRITE_START);
    expect_end(disk, READY, 0x04);
    CHECK(sectors[20][0] == 0xAB && sectors[21][187] == 0xAB, true);
    CHECK(sectors[21][188] == 0xCD && sectors[21][511] == 0xCD, true);
    CHECK(sectors[22][0], 22);

    // Whole sectors go straight to the disk, also from two pieces of memory.
    memset(memory + 0x1000, 0x11, 2 * SECTOR_SIZE);
    memset(memory + 0x5000, 0x22, SECTOR_SIZE);
    entry(0, 0x1000, 2 * SECTOR_SIZE, false);
    entry(1, 0x5000, SECTOR_SIZE, true);
    calls = 0;
    move(disk, 0xCA, 30, 3, WRITE_START);
    expect_end(disk, READY, 0x04);
    CHECK(sectors[30][0] == 0x11 && sectors[31][511] == 0x11, true);
    CHECK(sectors[32][0] == 0x22 && sectors[32][511] == 0x22 && sectors[33][0] == 33, true);
    CHECK(calls, 2);
}

static void test_wrong_moves(Disk *disk)
{
    // A table with too little room, one that points past the memory, and the wrong direction.
    entry(0, 0x1000, SECTOR_SIZE, true);
    move(disk, 0xC8, 0, 2, READ_START);
    expect_end(disk, FAILED, 0x06);
    entry(0, sizeof(memory) - 16, SECTOR_SIZE, true);
    move(disk, 0xC8, 0, 1, READ_START);
    expect_end(disk, FAILED, 0x06);
    entry(0, 0x1000, SECTOR_SIZE, true);
    move(disk, 0xC8, 0, 1, WRITE_START);
    expect_end(disk, FAILED, 0x06);

    // A sector that can't be read, and one that doesn't exist.
    move(disk, 0xC8, BROKEN_SECTOR, 1, READ_START);
    expect_end(disk, FAILED, 0x04);
    // One in the middle: the sectors before it still arrive.
    entry(0, 0x1000, 4 * SECTOR_SIZE, true);
    memset(memory + 0x1000, 0, 4 * SECTOR_SIZE);
    move(disk, 0xC8, BROKEN_SECTOR - 2, 4, READ_START);
    expect_end(disk, FAILED, 0x04);
    CHECK(memory[0x1000 + SECTOR_SIZE], (BROKEN_SECTOR - 1) & 0xFF);
    CHECK(memory[0x1000 + 2 * SECTOR_SIZE], 0);
    master(disk, DMA_STATUS, 1, 0x06);
    command(disk, 0xC8, SECTORS, 1);
    CHECK(disk_read(disk, STATUS, 1), FAILED);
    disk_take_call(disk);
}

// The guest chooses a speed, and IDENTIFY shows it.
static void test_speeds(Disk *disk)
{
    uint16_t words[256];
    port(disk, FEATURES, 0x03);
    port(disk, COUNT, 0x21); // multiword DMA 1
    port(disk, STATUS, 0xEF);
    CHECK(disk_read(disk, STATUS, 1), READY);
    port(disk, COUNT, 0x45); // Ultra DMA 5, which we don't offer
    port(disk, STATUS, 0xEF);
    CHECK(disk_read(disk, STATUS, 1), FAILED);
    port(disk, STATUS, 0xEC);
    for (int i = 0; i < 256; i++) words[i] = (uint16_t)disk_read(disk, DATA, 2);
    CHECK(words[63], 0x0207);
    CHECK(words[88], 0x0007);
    disk_take_call(disk);
}

// Sends a CD command whose answer comes by DMA.
static void packet(Disk *disk, const uint8_t *bytes)
{
    port(disk, FEATURES, 1);
    port(disk, STATUS, 0xA0);
    for (int i = 0; i < 12; i += 2) disk_write(disk, DATA, 2, bytes[i] | bytes[i + 1] << 8);
    disk_dma_run(disk, memory, sizeof(memory));
}

static void test_cd_moves(Disk *disk)
{
    for (int i = 0; i < SECTORS; i++) memset(sectors[i], i / 4, SECTOR_SIZE);
    memset(memory, 0, sizeof(memory));
    master(disk, DMA_TABLE, 4, TABLE_AT);
    master(disk, DMA_STATUS, 1, 0x06);

    // Blocks 2, 3 and 4, with one interrupt at the end.
    entry(0, 0x1000, 3000, false);
    entry(1, 0x8000, 3 * 2048 - 3000, true);
    const uint8_t read[12] = {0x28, 0, 0, 0, 0, 2, 0, 0, 3};
    packet(disk, read);
    CHECK(disk_take_call(disk), false);
    CHECK(disk_read(disk, DATA, 2), 0);
    master(disk, DMA_COMMAND, 1, READ_START);
    CHECK(disk_read(disk, COUNT, 1), 3);
    expect_end(disk, READY, 0x04);
    CHECK(memory[0x1000] == 2 && memory[0x1000 + 2048] == 3, true);
    CHECK(memory[0x8000] == 3 && memory[0x8000 + 3143] == 4, true);

    // A short answer too, and a command without one.
    master(disk, DMA_STATUS, 1, 0x06);
    entry(0, 0x1000, 8, true);
    const uint8_t capacity[12] = {0x25};
    master(disk, DMA_COMMAND, 1, READ_START);
    packet(disk, capacity);
    expect_end(disk, READY, 0x04);
    CHECK(memory[0x1003], SECTORS / 4 - 1);
    const uint8_t ready[12] = {0};
    packet(disk, ready);
    CHECK(disk_take_call(disk), true);
    CHECK(disk_read(disk, STATUS, 1), READY);
}

void test_dma(void)
{
    static Disk disk;
    const DiskStorage storage = {.sector_count = SECTORS, .read = fake_read, .write = fake_write};
    disk_init(&disk, &storage);
    test_disk_moves(&disk);
    test_wrong_moves(&disk);
    test_speeds(&disk);
    disk_init_cd(&disk, &storage);
    test_cd_moves(&disk);
}
