// Tests the hard disk without a hypervisor: first with sectors in memory, then with a real file.
// tests_dos.c starts a system from it.
#include "disk_file.h"
#include "tests.h"

#include <stdlib.h>
#include <string.h>

#define FAKE_COUNT 600
#define BROKEN_SECTOR 500 // can't be read or written

// The ports, as in disk.c.
enum { DATA, ERROR_PORT, COUNT, LOW, MIDDLE, HIGH, DEVICE, STATUS };

#define READY 0x50
#define HAS_DATA 0x58
#define FAILED 0x51

static uint8_t sectors[FAKE_COUNT][SECTOR_SIZE];

static bool fake_read(void *context, uint64_t sector, uint32_t count, uint8_t *bytes)
{
    CHECK(context == sectors && sector + count <= FAKE_COUNT, true);
    if (sector <= BROKEN_SECTOR && BROKEN_SECTOR < sector + count) return false;
    memcpy(bytes, sectors[sector], (size_t)count * SECTOR_SIZE);
    return true;
}

static bool fake_write(void *context, uint64_t sector, uint32_t count, const uint8_t *bytes)
{
    CHECK(context == sectors && sector + count <= FAKE_COUNT, true);
    if (sector <= BROKEN_SECTOR && BROKEN_SECTOR < sector + count) return false;
    memcpy(sectors[sector], bytes, (size_t)count * SECTOR_SIZE);
    return true;
}

static int flushes;
static bool flush_works = true;

static bool fake_flush(void *context)
{
    CHECK(context == sectors, true);
    flushes++;
    return flush_works;
}

static void command(Disk *disk, uint8_t number, uint32_t sector, uint8_t count)
{
    disk_write(disk, COUNT, 1, count);
    disk_write(disk, LOW, 1, sector & 0xFF);
    disk_write(disk, MIDDLE, 1, sector >> 8 & 0xFF);
    disk_write(disk, HIGH, 1, sector >> 16 & 0xFF);
    disk_write(disk, DEVICE, 1, 0xE0 | sector >> 24);
    disk_write(disk, STATUS, 1, number);
}

// The same with 48 bits. The high half of each number goes first.
static void long_command(Disk *disk, uint8_t number, uint64_t sector, uint16_t count)
{
    disk_write(disk, COUNT, 1, count >> 8);
    for (int i = 0; i < 3; i++) disk_write(disk, (uint16_t)(LOW + i), 1, sector >> (24 + 8 * i) & 0xFF);
    command(disk, number, (uint32_t)sector & 0xFFFFFF, (uint8_t)count);
}

static void test_reset(Disk *disk)
{
    // SeaBIOS looks for a disk like this: can these registers remember something?
    disk_write(disk, DEVICE, 1, 0xA0);
    disk_write(disk, COUNT, 1, 0x55);
    disk_write(disk, LOW, 1, 0xAA);
    CHECK(disk_read(disk, DEVICE, 1), 0xA0);
    CHECK(disk_read(disk, COUNT, 1), 0x55);
    CHECK(disk_read(disk, LOW, 1), 0xAA);
    disk_write_control(disk, 0x04);
    CHECK(disk_read_control(disk), 0x80);
    disk_write_control(disk, 0);
    CHECK(disk_read_control(disk), READY);
    CHECK(disk_read(disk, COUNT, 1), 1);
    CHECK(disk_read(disk, LOW, 1), 1);
    CHECK(disk_read(disk, MIDDLE, 1), 0);
    CHECK(disk_read(disk, HIGH, 1), 0);

    // The second disk isn't there, and its commands do nothing to the first.
    disk_write(disk, DEVICE, 1, 0xB0);
    CHECK(disk_read(disk, DEVICE, 1), 0);
    disk_write(disk, STATUS, 1, 0xEC);
    CHECK(disk_read(disk, STATUS, 1), 0);
    CHECK(disk_read_control(disk), 0);
    disk_write(disk, DEVICE, 1, 0xA0);
    CHECK(disk_read(disk, STATUS, 1), READY);
    CHECK(disk_take_call(disk), false);
}

static void test_identify(Disk *disk)
{
    uint16_t words[256];
    disk_write(disk, STATUS, 1, 0xEC);
    CHECK(disk_take_call(disk), true);
    CHECK(disk_take_call(disk), false); // only once
    CHECK(disk_read(disk, STATUS, 1), HAS_DATA);
    for (int i = 0; i < 256; i++) words[i] = (uint16_t)disk_read(disk, DATA, 2);
    CHECK(disk_read(disk, STATUS, 1), READY);
    CHECK(words[3], 16);
    CHECK(words[6], 63);
    CHECK(words[60], FAKE_COUNT);
    CHECK(words[100], FAKE_COUNT);
    CHECK(words[27], 'V' << 8 | 'M');
    CHECK(words[46], ' ' << 8 | ' ');
    CHECK(words[47], 0x8000); // no READ MULTIPLE
    CHECK(words[49], 0x0300); // sector numbers and DMA
    CHECK(words[53], 0x0006);
    CHECK(words[63], 0x0007); // the DMA speeds, and the one in use
    CHECK(words[88], 0x0407);
    CHECK(words[64], 3);      // PIO modes 3 and 4
    CHECK(words[82], 0x0020); // it keeps new sectors in memory, so guests must send FLUSH CACHE
    CHECK(words[83], 0x7400); // long commands, FLUSH CACHE and FLUSH CACHE LONG
    CHECK(words[85], 0x0020);
    CHECK(words[86], 0x3400);

    // A disk of 1 TiB says its full size only where there is room for it.
    Disk big;
    disk_init(&big, &(DiskStorage){.sector_count = 1ull << 31});
    disk_write(&big, STATUS, 1, 0xEC);
    for (int i = 0; i < 256; i++) words[i] = (uint16_t)disk_read(&big, DATA, 2);
    CHECK(words[1], 16383);
    CHECK(words[60], 0xFFFF);
    CHECK(words[61], 0x0FFF);
    CHECK(words[100], 0);
    CHECK(words[101], 0x8000);
}

static void test_moving(Disk *disk)
{
    // Write 2 sectors, with 2 and 4 bytes at a time.
    command(disk, 0x30, 300, 2);
    CHECK(disk_take_call(disk), false); // the first block doesn't call
    CHECK(disk_read(disk, DATA, 2), 0); // the wrong direction
    for (int i = 0; i < 256; i++) disk_write(disk, DATA, 2, i);
    CHECK(disk_take_call(disk), true);
    CHECK(disk->line, true);
    CHECK(disk_read(disk, STATUS, 1), HAS_DATA);
    CHECK(disk_take_call(disk), false);
    CHECK(disk->line, false); // reading the status took the call back
    for (int i = 0; i < 128; i++) disk_write(disk, DATA, 4, 0xAABBCC00 + i);
    CHECK(disk_take_call(disk), true);
    CHECK(disk_read(disk, STATUS, 1), READY);
    disk_write(disk, DATA, 2, 0x1234); // too much. It goes nowhere
    CHECK(sectors[300][510], 255);
    CHECK(sectors[301][0], 0);
    CHECK(sectors[301][3], 0xAA);
    CHECK(sectors[301][508], 127);
    CHECK(sectors[302][0], 0);

    // Read them back with the long command, and without interrupts.
    disk_write_control(disk, 0x02);
    long_command(disk, 0x24, 300, 2);
    CHECK(disk_take_call(disk), false);
    CHECK(disk_read_control(disk), HAS_DATA);
    for (int i = 0; i < 256; i++) CHECK(disk_read(disk, DATA, 2), i);
    for (int i = 0; i < 128; i++) CHECK(disk_read(disk, DATA, 4), 0xAABBCC00 + i);
    CHECK(disk_read(disk, STATUS, 1), READY);
    disk_write_control(disk, 0);

    // Moving 2 bytes and then 4 at a time doesn't go past the end of the block.
    command(disk, 0x20, 300, 1);
    CHECK(disk_read(disk, DATA, 2), 0);
    for (int i = 0; i < 200; i++) disk_read(disk, DATA, 4);
    CHECK(disk_read(disk, STATUS, 1), READY);

    // 0 means 256.
    command(disk, 0x20, 0, 0);
    int count = 0;
    while (disk_read(disk, STATUS, 1) == HAS_DATA && count < 1000000) {
        disk_read(disk, DATA, 4);
        count += 4;
    }
    CHECK(count, 256 * SECTOR_SIZE);

    // The high half of a register can be read too.
    disk_write(disk, COUNT, 1, 0x12);
    disk_write(disk, COUNT, 1, 0x34);
    disk_write_control(disk, 0x80);
    CHECK(disk_read(disk, COUNT, 1), 0x12);
    disk_write_control(disk, 0);
    CHECK(disk_read(disk, COUNT, 1), 0x34);
}

static void test_mistakes(Disk *disk)
{
    command(disk, 0x20, FAKE_COUNT - 1, 1); // the last one exists
    CHECK(disk_read(disk, STATUS, 1), HAS_DATA);
    command(disk, 0x20, FAKE_COUNT - 1, 2);
    CHECK(disk_take_call(disk), true);
    CHECK(disk_read(disk, STATUS, 1), FAILED);
    CHECK(disk_read(disk, ERROR_PORT, 1), 0x10);
    command(disk, 0x20, 1 << 24, 1); // the highest 4 bits count too
    CHECK(disk_read(disk, STATUS, 1), FAILED);
    long_command(disk, 0x34, 0xFFFFFFFFFFFF, 0);
    CHECK(disk_read(disk, STATUS, 1), FAILED);
    disk_write(disk, DATA, 2, 1); // it takes nothing

    command(disk, 0x20, BROKEN_SECTOR - 1, 2);
    for (int i = 0; i < 256; i++) disk_read(disk, DATA, 2);
    CHECK(disk_read(disk, STATUS, 1), FAILED);
    CHECK(disk_read(disk, ERROR_PORT, 1), 0x40);
    command(disk, 0x30, BROKEN_SECTOR, 2);
    for (int i = 0; i < 256; i++) disk_write(disk, DATA, 2, i);
    CHECK(disk_read(disk, STATUS, 1), FAILED);

    disk_write(disk, STATUS, 1, 0xA1); // for CD drives
    CHECK(disk_read(disk, STATUS, 1), FAILED);
    CHECK(disk_read(disk, ERROR_PORT, 1), 0x04);
    command(disk, 0x20, 0, 1);
    CHECK(disk_read(disk, STATUS, 1), HAS_DATA); // it works again
}

// The old way to say which sector: cylinder, head and sector.
static void old_command(Disk *disk, int cylinder, int head, int sector, uint8_t count)
{
    disk_write(disk, COUNT, 1, count);
    disk_write(disk, LOW, 1, sector);
    disk_write(disk, MIDDLE, 1, cylinder & 0xFF);
    disk_write(disk, HIGH, 1, cylinder >> 8);
    disk_write(disk, DEVICE, 1, 0xA0 | head);
    disk_write(disk, STATUS, 1, 0x20);
}

static void test_old_way(Disk *disk)
{
    disk_init(disk, &disk->storage); // the usual 16 heads and 63 sectors
    for (int i = 0; i < FAKE_COUNT; i++) sectors[i][0] = (uint8_t)(i * 7);
    old_command(disk, 0, 0, 1, 1); // the first one
    CHECK(disk_read(disk, DATA, 2) & 0xFF, 0);
    old_command(disk, 0, 0, 63, 2); // the end of the first track, and the start of the next
    CHECK(disk_read(disk, DATA, 2) & 0xFF, 62 * 7 & 0xFF);
    for (int i = 0; i < 255; i++) disk_read(disk, DATA, 2);
    CHECK(disk_read(disk, DATA, 2) & 0xFF, 63 * 7 & 0xFF);
    old_command(disk, 0, 2, 5, 1); // 2 * 63 + 4
    CHECK(disk_read(disk, DATA, 2) & 0xFF, 130 * 7 & 0xFF);

    // With 4 heads and 10 sectors, cylinder 2 starts at sector 80.
    disk_write(disk, COUNT, 1, 10);
    disk_write(disk, DEVICE, 1, 0xA3);
    disk_write(disk, STATUS, 1, 0x91);
    old_command(disk, 2, 3, 10, 1);
    CHECK(disk_read(disk, DATA, 2) & 0xFF, 119 * 7 & 0xFF);

    // None of these exists: sector 0, sector 11, head 4, and a cylinder after the end.
    static const int wrong[][3] = {{0, 0, 0}, {0, 0, 11}, {0, 4, 1}, {15, 0, 1}};
    for (int i = 0; i < 4; i++) {
        old_command(disk, wrong[i][0], wrong[i][1], wrong[i][2], 1);
        CHECK(disk_read(disk, STATUS, 1), FAILED);
        CHECK(disk_read(disk, ERROR_PORT, 1), 0x10);
    }
    disk_init(disk, &disk->storage);
}

// Commands that systems send while they start or end. They change nothing here, but must work.
static void test_settings(Disk *disk)
{
    // RECALIBRATE, SET GEOMETRY, FLUSH CACHE, FLUSH CACHE LONG, STANDBY IMMEDIATE, SET FEATURES
    static const uint8_t accepted[] = {0x10, 0x91, 0xE7, 0xEA, 0xE0, 0xEF};
    disk_read(disk, STATUS, 1);
    disk_take_call(disk); // the guest answered the last call, so the line is off now
    for (int i = 0; i < (int)sizeof(accepted); i++) {
        command(disk, accepted[i], 0, 0);
        CHECK(disk_take_call(disk), true);
        CHECK(disk_read(disk, STATUS, 1), READY);
        CHECK(disk_read(disk, ERROR_PORT, 1), 0);
        CHECK(disk_take_call(disk), false);
    }
    CHECK(flushes, 2); // for the two FLUSH CACHE, and for nothing else
    flush_works = false;
    command(disk, 0xE7, 0, 0); // the guest has to know that its data isn't safe
    CHECK(disk_read(disk, STATUS, 1), FAILED);
    flush_works = true;
    command(disk, 0xC6, 0, 8); // SET MULTIPLE: ours can't, and IDENTIFY says so
    CHECK(disk_read(disk, STATUS, 1), FAILED);
}

// The bus master's ports. The moves are in tests_dma.c.
static void test_bus_master(Disk *disk)
{
    disk_dma_write(disk, 4, 4, 0x12345677);
    CHECK(disk_dma_read(disk, 4, 4), 0x12345674); // the table starts at a multiple of 4
    disk_dma_write(disk, 0, 1, 0xFF);
    CHECK(disk_dma_read(disk, 0, 1), 0x09); // only "start" and "direction" exist
    disk_dma_write(disk, 0, 1, 0);
    CHECK(disk_dma_read(disk, 2, 1), 0x04); // the commands before called
    disk_dma_write(disk, 2, 1, 0x64); // the BIOS: clear that, and both disks may move data alone
    CHECK(disk_dma_read(disk, 2, 1), 0x60);
    command(disk, 0xE7, 0, 0);
    CHECK(disk_take_call(disk), true);
    CHECK(disk_dma_read(disk, 2, 1), 0x64); // the cable called
    disk_dma_write(disk, 2, 1, 0x64);       // writing a 1 there clears it
    CHECK(disk_dma_read(disk, 2, 1), 0x60);
    CHECK(disk_dma_read(disk, 0, 4), 0x00600000); // 4 ports at once
    disk_read(disk, STATUS, 1);
}

static void test_file(void)
{
    char path[512];
    snprintf(path, sizeof(path), "%s\\vm-tests-disk.img", getenv("TEMP"));
    uint8_t bytes[SECTOR_SIZE];
    DiskFile file, second;
    DiskStorage storage, unused;
    FILE *stream = fopen(path, "wb");
    CHECK(stream != NULL, true);
    if (!stream) return;
    for (int i = 0; i < 3 * SECTOR_SIZE; i++) fputc(i / SECTOR_SIZE, stream);
    fclose(stream);

    CHECK(disk_file_open(&file, path, &storage) == NULL, true);
    CHECK(storage.sector_count, 3);
    CHECK(strcmp(disk_file_open(&second, path, &unused), "another program is using it"), 0);
    disk_file_close(&second); // never open
    CHECK(storage.read(storage.context, 2, 1, bytes), true);
    CHECK(bytes[0] == 2 && bytes[511] == 2, true);
    memset(bytes, 7, sizeof(bytes));
    CHECK(storage.write(storage.context, 1, 1, bytes), true);
    CHECK(storage.flush(storage.context), true);
    disk_file_close(&file);

    CHECK(disk_file_open(&file, path, &storage) == NULL, true);
    const int expected[] = {0, 7, 2};
    for (int i = 0; i < 3; i++) {
        CHECK(storage.read(storage.context, i, 1, bytes), true);
        CHECK(bytes[0] == expected[i] && bytes[511] == expected[i], true);
    }
    disk_file_close(&file);

    stream = fopen(path, "ab");
    fputc(0, stream); // now it has half a sector
    fclose(stream);
    CHECK(strcmp(disk_file_open(&file, path, &storage), "this isn't a disk"), 0);
    remove(path);
    CHECK(strcmp(disk_file_open(&file, path, &storage), "can't open it"), 0);

    // An empty disk of 5 GiB. Its last sector is past the 4 GiB that fit in 32 bits.
    const uint64_t count = 10 * 1024 * 1024;
    CHECK(disk_file_create(path, count * SECTOR_SIZE) == NULL, true);
    CHECK(strcmp(disk_file_create(path, SECTOR_SIZE), "that file already exists"), 0);
    CHECK(disk_file_open(&file, path, &storage) == NULL, true);
    CHECK(storage.sector_count, count);
    CHECK(storage.read(storage.context, count - 1, 1, bytes), true);
    CHECK(bytes[0] == 0 && bytes[511] == 0, true);
    memset(bytes, 7, sizeof(bytes));
    CHECK(storage.write(storage.context, count - 1, 1, bytes), true);
    CHECK(storage.read(storage.context, count - 1 - 8 * 1024 * 1024, 1, bytes), true); // 4 GiB before
    CHECK(bytes[0], 0);
    disk_file_close(&file);
    remove(path);
    CHECK(strcmp(disk_file_create("Z:\\no\\such\\folder.img", SECTOR_SIZE), "can't create it"), 0);
}

// A cable without a disk must not look like one that has it.
static void test_empty_cable(void)
{
    static Disk disk;
    disk_write(&disk, COUNT, 1, 0x55);
    CHECK(disk_read(&disk, COUNT, 1), 0);
    disk_write(&disk, STATUS, 1, 0xEC);
    CHECK(disk_read(&disk, STATUS, 1), 0);
    CHECK(disk_read(&disk, DATA, 2), 0);
    disk_write_control(&disk, 0x04);
    disk_write_control(&disk, 0);
    CHECK(disk_read_control(&disk), 0);
    CHECK(disk_take_call(&disk), false);
}

void test_disk(void)
{
    static Disk disk;
    disk_init(&disk, &(DiskStorage){
        .sector_count = FAKE_COUNT, .context = sectors, .read = fake_read, .write = fake_write,
        .flush = fake_flush
    });
    test_reset(&disk);
    test_identify(&disk);
    test_moving(&disk);
    test_mistakes(&disk);
    test_old_way(&disk);
    test_settings(&disk);
    test_bus_master(&disk);
    test_file();
    test_empty_cable();
}
