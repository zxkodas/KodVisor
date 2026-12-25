// Tests the AHCI controller without a hypervisor: the guest's memory is an array, and so is the
// disk. The test does what a driver does: it fills the lists in memory and writes the registers.
#include "ahci.h"
#include "tests.h"

#include <string.h>

// Registers, as in ahci.c.
enum { CAP = 0x00, GHC = 0x04, IS = 0x08, PI = 0x0C, VS = 0x10 };
#define PORT(register) (0x100 + (register))
enum { CLB = 0x00, CLBU = 0x04, FB = 0x08, FBU = 0x0C, PX_IS = 0x10, IE = 0x14, CMD = 0x18,
       TFD = 0x20, SIG = 0x24, SSTS = 0x28, SCTL = 0x2C, SERR = 0x30, CI = 0x38 };

#define SECTORS 400
#define BROKEN_SECTOR 300
#define LIST_AT 0x400
#define FIS_AT 0x800
#define TABLE_AT 0x1000
#define DATA_AT 0x10000
#define STOPPED 0x6u
#define RUNNING 0xC017u // started, with the FIS area

#define D2H 0x1u
#define PIO 0x2u
#define BAD_ADDRESS (1u << 29)
#define FAILED_BIT (1u << 30)

static uint8_t sectors[SECTORS][SECTOR_SIZE];
static uint8_t memory[0x40000];
static int calls, flushes;
static Ahci ahci;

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

static bool fake_flush(void *context)
{
    (void)context;
    flushes++;
    return true;
}

static uint32_t read(uint32_t offset) { return ahci_read(&ahci, offset); }
static void write(uint32_t offset, uint32_t value) { ahci_write(&ahci, offset, value); }

static void put(uint32_t at, uint64_t value, size_t size)
{
    memcpy(memory + at, &value, size);
}

static uint32_t number(uint32_t at)
{
    uint32_t value;
    memcpy(&value, memory + at, 4);
    return value;
}

// One memory piece of the command table.
static void piece(int i, uint64_t address, uint32_t size)
{
    put(TABLE_AT + 0x80 + i * 16, address, 8);
    put(TABLE_AT + 0x80 + i * 16 + 12, size - 1, 4);
}

// The command in slot 0: the FIS with the registers, and the header that says where it is.
static void prepare(uint8_t command, uint64_t sector, uint16_t count, bool is_write, int pieces)
{
    uint8_t *fis = memory + TABLE_AT;
    memset(fis, 0, 64);
    fis[0] = 0x27;
    fis[1] = 0x80;
    fis[2] = command;
    for (int i = 0; i < 3; i++) {
        fis[4 + i] = (uint8_t)(sector >> 8 * i);
        fis[8 + i] = (uint8_t)(sector >> (24 + 8 * i));
    }
    fis[7] = 0x40; // sector numbers, not cylinders
    fis[12] = (uint8_t)count;
    fis[13] = (uint8_t)(count >> 8);
    put(LIST_AT, 5u | (is_write ? 0x40u : 0) | (uint32_t)pieces << 16, 4);
    put(LIST_AT + 4, 0xFFFFFFFF, 4);
    put(LIST_AT + 8, TABLE_AT, 8);
}

// Stops and starts the port, and forgets what happened before. Then it runs slot 0.
static void issue(void)
{
    write(PORT(CMD), 0);
    write(PORT(PX_IS), UINT32_MAX);
    write(PORT(CMD), 0x11);
    write(PORT(CI), 1);
}

static void expect_done(uint32_t reasons, uint32_t moved)
{
    CHECK(read(PORT(CI)), 0);
    CHECK(read(PORT(PX_IS)), reasons);
    CHECK(read(PORT(TFD)), 0x50);
    CHECK(number(LIST_AT + 4), moved);
    CHECK(memory[FIS_AT + 0x40], 0x34);
    CHECK(memory[FIS_AT + 0x42], 0x50);
}

static void expect_failed(uint32_t reasons)
{
    CHECK(read(PORT(CI)), 1); // it stays until the port stops
    CHECK(read(PORT(PX_IS)), reasons);
    CHECK(read(PORT(TFD)) & 0x89, 0x01);
    write(PORT(CMD), 0);
    CHECK(read(PORT(CI)), 0);
    CHECK(read(PORT(CMD)), STOPPED);
}

static void start(void)
{
    const DiskStorage storage = {
        .sector_count = SECTORS, .read = fake_read, .write = fake_write, .flush = fake_flush
    };
    for (int i = 0; i < SECTORS; i++) memset(sectors[i], i, SECTOR_SIZE);
    memset(memory, 0, sizeof(memory));
    ahci_init(&ahci, memory, sizeof(memory));
    ahci_connect(&ahci, 0, &storage);

    // What the UEFI does first.
    write(GHC, 1);
    CHECK(read(GHC), 0x80000000);
    CHECK(read(CAP), 0x80141F01); // and no NCQ
    CHECK(read(PI), 3);
    CHECK(read(VS), 0x00010301);
    write(PORT(CLB), LIST_AT);
    write(PORT(CLBU), 0);
    write(PORT(FB), FIS_AT);
    write(PORT(FBU), 0);
    CHECK(read(PORT(CLB)), LIST_AT);
    CHECK(read(PORT(SSTS)), 0x113);
    CHECK(read(PORT(TFD)), 0x150);
    CHECK(read(PORT(SIG)), 0x101);
    CHECK(read(PORT(CMD)), STOPPED);
    write(PORT(CMD), 0x11);
    CHECK(read(PORT(CMD)), RUNNING);
    // The second port is empty, and its commands never finish.
    CHECK(read(0x180 + SSTS), 0);
    CHECK(read(0x180 + SIG), 0xFFFFFFFF);
    write(0x180 + CMD, 0x11);
    write(0x180 + CI, 1);
    CHECK(read(0x180 + CI), 1);
}

static void test_commands(void)
{
    // Who the disk is.
    piece(0, DATA_AT, SECTOR_SIZE);
    prepare(0xEC, 0, 0, false, 1);
    issue();
    expect_done(D2H | PIO, SECTOR_SIZE);
    CHECK(number(DATA_AT + 60 * 2), SECTORS);
    CHECK(memory[DATA_AT + 27 * 2 + 1] == 'V' && memory[DATA_AT + 27 * 2] == 'M', true);
    CHECK(memory[FIS_AT + 0x20] == 0x5F && memory[FIS_AT + 0x2F] == 0x50, true);

    // Reading into 3 pieces that don't end where the sectors end.
    memset(memory + DATA_AT, 0, 0x4000);
    piece(0, DATA_AT, 100);
    piece(1, DATA_AT + 0x1000, 1000);
    piece(2, DATA_AT + 0x2000, 3 * SECTOR_SIZE - 1100);
    prepare(0x25, 10, 3, false, 3);
    issue();
    expect_done(D2H, 3 * SECTOR_SIZE);
    CHECK(memory[DATA_AT + 99] == 10 && memory[DATA_AT + 100] == 0, true);
    CHECK(memory[DATA_AT + 0x1000 + 411] == 10 && memory[DATA_AT + 0x1000 + 412] == 11, true);
    CHECK(memory[DATA_AT + 0x2000 + 435] == 12 && memory[DATA_AT + 0x2000 + 436] == 0, true);

    // Many sectors, all at once. The number of the first one has 48 bits.
    piece(0, DATA_AT, 128 * SECTOR_SIZE);
    prepare(0x25, 0, 128, false, 1);
    calls = 0;
    issue();
    expect_done(D2H, 128 * SECTOR_SIZE);
    CHECK(memory[DATA_AT + 127 * SECTOR_SIZE], 127);
    CHECK(calls, 1);
    prepare(0x25, 0x1000000, 1, false, 1); // the high half matters: there's no such sector
    issue();
    expect_failed(D2H | FAILED_BIT);

    // Writing, and then saving.
    memset(memory + DATA_AT, 0xAB, 2 * SECTOR_SIZE);
    piece(0, DATA_AT, 700);
    piece(1, DATA_AT + 700, 324);
    prepare(0x35, 20, 2, true, 2);
    issue();
    expect_done(D2H, 2 * SECTOR_SIZE);
    CHECK(sectors[20][0] == 0xAB && sectors[21][511] == 0xAB && sectors[22][0] == 22, true);
    prepare(0xEA, 0, 0, false, 0);
    flushes = 0;
    issue();
    expect_done(D2H, 0);
    CHECK(flushes, 1);

    // The other kind of write, through the data port.
    memset(memory + DATA_AT, 0xCD, SECTOR_SIZE);
    piece(0, DATA_AT, SECTOR_SIZE);
    prepare(0x34, 30, 1, true, 1);
    issue();
    expect_done(D2H, SECTOR_SIZE);
    CHECK(sectors[30][0] == 0xCD && sectors[30][511] == 0xCD, true);
}

static void test_errors(void)
{
    piece(0, DATA_AT, 4 * SECTOR_SIZE);
    memset(memory + DATA_AT, 0, 4 * SECTOR_SIZE);
    prepare(0x25, BROKEN_SECTOR - 2, 4, false, 1);
    issue();
    CHECK(memory[DATA_AT + SECTOR_SIZE], (BROKEN_SECTOR - 1) & 0xFF); // the good ones arrive
    CHECK(memory[DATA_AT + 2 * SECTOR_SIZE], 0);
    CHECK(memory[FIS_AT + 0x42], 0x51);
    CHECK(memory[FIS_AT + 0x43], 0x40);
    // Nothing runs after an error, until the port stops.
    prepare(0xEA, 0, 0, false, 0);
    flushes = 0;
    write(PORT(CI), 1);
    CHECK(flushes, 0);
    expect_failed(D2H | FAILED_BIT);

    prepare(0x35, BROKEN_SECTOR, 1, true, 1);
    issue();
    expect_failed(D2H | FAILED_BIT);
    prepare(0xA1, 0, 0, false, 1); // a command for CD drives
    issue();
    expect_failed(D2H | FAILED_BIT);
    prepare(0x25, 0, 2, false, 1); // too little room in the list
    piece(0, DATA_AT, SECTOR_SIZE);
    issue();
    expect_failed(D2H | FAILED_BIT);
    prepare(0x25, 0, 1, true, 1); // the wrong direction
    issue();
    expect_failed(D2H | FAILED_BIT);
}

// Every address in the lists can be wrong.
static void test_bad_addresses(void)
{
    static const uint64_t bad[] = {sizeof(memory) - 16, sizeof(memory), 0x100000000,
                                   0xFFFFFFFFFFFFFF80};
    for (int i = 0; i < 4; i++) {
        prepare(0x25, 0, 1, false, 1); // a memory piece
        piece(0, bad[i], SECTOR_SIZE);
        issue();
        expect_failed(D2H | FAILED_BIT | BAD_ADDRESS);
        piece(0, DATA_AT, SECTOR_SIZE);

        put(LIST_AT + 8, bad[i], 8); // the command table
        issue();
        expect_failed(D2H | FAILED_BIT | BAD_ADDRESS);

        write(PORT(CLB), (uint32_t)bad[i]); // the command list
        write(PORT(CLBU), (uint32_t)(bad[i] >> 32));
        issue();
        expect_failed(D2H | FAILED_BIT | BAD_ADDRESS);
        write(PORT(CLB), LIST_AT);
        write(PORT(CLBU), 0);

        write(PORT(FB), (uint32_t)bad[i] | 0xF0); // the answers. The command itself works
        write(PORT(FBU), (uint32_t)(bad[i] >> 32));
        if (i == 0) write(PORT(FB), sizeof(memory)); // the low bits don't count there
        prepare(0x25, 0, 1, false, 1);
        issue();
        CHECK(read(PORT(PX_IS)), D2H | BAD_ADDRESS);
        write(PORT(FB), FIS_AT);
        write(PORT(FBU), 0);
    }
    // A list of pieces that goes past the end of the memory.
    uint32_t table = sizeof(memory) - 0x80;
    memcpy(memory + table, memory + TABLE_AT, 64);
    put(LIST_AT + 8, table, 8);
    issue();
    expect_failed(D2H | FAILED_BIT | BAD_ADDRESS);
}

static void test_interrupts_and_resets(void)
{
    piece(0, DATA_AT, SECTOR_SIZE);
    prepare(0x25, 1, 1, false, 1);
    issue();
    CHECK(ahci_is_calling(&ahci), false);
    write(PORT(IE), D2H);
    CHECK(read(IS), 1);
    CHECK(ahci_is_calling(&ahci), false); // the switch for all ports is still off
    write(GHC, 0x80000002);
    CHECK(read(GHC), 0x80000002);
    CHECK(ahci_is_calling(&ahci), true);
    write(PORT(PX_IS), D2H);
    write(IS, 1);
    CHECK(ahci_is_calling(&ahci), false);
    CHECK(read(PORT(SERR)), 0);

    // Linux resets the disk with two FIS that aren't commands.
    prepare(0, 0, 0, false, 0);
    memory[TABLE_AT + 1] = 0;
    memory[TABLE_AT + 15] = 0x04;
    issue();
    CHECK(read(PORT(CI)), 0);
    CHECK(read(PORT(TFD)) & 0x80, 0x80);
    CHECK(read(PORT(PX_IS)), 0);
    memory[TABLE_AT + 15] = 0;
    write(PORT(CI), 1);
    CHECK(read(PORT(CI)), 0);
    CHECK(read(PORT(TFD)), 0x150);
    CHECK(read(PORT(PX_IS)), D2H);

    // And the cable, after an error.
    prepare(0x25, SECTORS, 1, false, 1);
    issue();
    write(PORT(SCTL), 1);
    CHECK(read(PORT(SSTS)), 0);
    write(PORT(SCTL), 0);
    CHECK(read(PORT(SSTS)), 0x113);
    CHECK(read(PORT(TFD)), 0x150);

    // The whole controller, and a restart of the PC.
    write(GHC, 0x80000003);
    write(GHC, 1);
    CHECK(read(GHC), 0x80000000);
    CHECK(read(PORT(CMD)), STOPPED);
    CHECK(read(PORT(IE)) | read(PORT(PX_IS)) | read(PORT(CI)), 0);
    CHECK(read(PORT(CLB)), LIST_AT);
    ahci_restart(&ahci);
    CHECK(read(PORT(CLB)) | read(PORT(FB)), 0);
    CHECK(read(PORT(SIG)), 0x101); // the disk is still there
}

void test_ahci(void)
{
    start();
    test_commands();
    test_errors();
    test_bad_addresses();
    test_interrupts_and_resets();
}
