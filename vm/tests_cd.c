// Tests the CD drive without a hypervisor, with blocks in memory: what the guest sees after a
// reset, and each command of a packet. The boot from a CD is in test.ps1.
#include "atapi.h"
#include "disk_file.h"
#include "tests.h"

#include <stdlib.h>
#include <string.h>

#define BLOCKS 40

// The ports, as in disk_ports.h.
enum { DATA, FEATURES, COUNT, LOW, MIDDLE, HIGH, DEVICE, STATUS };

#define READY 0x50
#define HAS_DATA 0x58
#define FAILED 0x51

static uint8_t sectors[BLOCKS * 4][SECTOR_SIZE];
static int writes;

static bool fake_read(void *context, uint64_t sector, uint32_t count, uint8_t *bytes)
{
    CHECK(context == sectors && sector + count <= BLOCKS * 4, true);
    memcpy(bytes, sectors[sector], (size_t)count * SECTOR_SIZE);
    return true;
}

static bool fake_write(void *context, uint64_t sector, uint32_t count, const uint8_t *bytes)
{
    (void)context, (void)sector, (void)count, (void)bytes;
    writes++;
    return false;
}

// Sends a packet, as the guest does it: the size it can take, the command, and 6 words.
static void send_packet(Disk *disk, uint16_t limit, const uint8_t *packet)
{
    disk_write(disk, DEVICE, 1, 0xA0);
    disk_write(disk, FEATURES, 1, 0);
    disk_write(disk, MIDDLE, 1, limit & 0xFF);
    disk_write(disk, HIGH, 1, limit >> 8);
    disk_write(disk, STATUS, 1, 0xA0);
    CHECK(disk_read(disk, STATUS, 1), HAS_DATA);
    CHECK(disk_read(disk, COUNT, 1), 1); // it waits for a command
    CHECK(disk_take_call(disk), false);
    for (int i = 0; i < 12; i += 2) disk_write(disk, DATA, 2, packet[i] | packet[i + 1] << 8);
}

static uint32_t chunk_size(Disk *disk)
{
    return disk_read(disk, MIDDLE, 1) | disk_read(disk, HIGH, 1) << 8;
}

// Reads one piece and says how big it was. Every piece comes with an interrupt.
static uint32_t read_chunk(Disk *disk, uint8_t *to)
{
    CHECK(disk_take_call(disk), true);
    CHECK(disk_read(disk, STATUS, 1), HAS_DATA);
    disk_take_call(disk); // the PC does this after each port: the guest saw it, so the wire is off
    CHECK(disk_read(disk, COUNT, 1), 2); // data for the guest
    uint32_t size = chunk_size(disk);
    for (uint32_t i = 0; i < size; i += 2) {
        uint32_t word = disk_read(disk, DATA, 2);
        to[i] = (uint8_t)word;
        to[i + 1] = (uint8_t)(word >> 8);
    }
    return size;
}

static void expect_done(Disk *disk)
{
    CHECK(disk_take_call(disk), true);
    CHECK(disk_read(disk, STATUS, 1), READY);
    disk_take_call(disk);
    CHECK(disk_read(disk, COUNT, 1), 3);
}

// A command with an answer in one piece.
static uint32_t answer_of(Disk *disk, const uint8_t *packet, uint8_t *to)
{
    send_packet(disk, 0xFFFE, packet);
    uint32_t size = read_chunk(disk, to);
    expect_done(disk);
    return size;
}

static void expect_failure(Disk *disk, uint8_t key, uint8_t code)
{
    CHECK(disk_take_call(disk), true);
    CHECK(disk_read(disk, STATUS, 1), FAILED);
    disk_take_call(disk);
    CHECK(disk_read(disk, FEATURES, 1), key << 4); // the error register
    uint8_t sense[18], request[12] = {0x03, 0, 0, 0, 18};
    CHECK(answer_of(disk, request, sense), 18);
    CHECK(sense[0], 0x70);
    CHECK(sense[2], key);
    CHECK(sense[12], code);
    // Asking is enough for the guest to know. The next time, nothing is wrong.
    CHECK(answer_of(disk, request, sense), 18);
    CHECK(sense[2], 0);
}

static void test_start(Disk *disk)
{
    // The numbers that tell SeaBIOS and others that this is a CD drive.
    CHECK(disk_read(disk, COUNT, 1), 1);
    CHECK(disk_read(disk, LOW, 1), 1);
    CHECK(disk_read(disk, MIDDLE, 1), 0x14);
    CHECK(disk_read(disk, HIGH, 1), 0xEB);
    // The commands of hard disks are for others. The drive says no, and what it is.
    disk_write(disk, STATUS, 1, 0xEC);
    CHECK(disk_read(disk, STATUS, 1), FAILED);
    CHECK(disk_read(disk, FEATURES, 1), 4);
    CHECK(disk_read(disk, HIGH, 1), 0xEB);
    disk_write(disk, STATUS, 1, 0x20);
    CHECK(disk_read(disk, STATUS, 1), FAILED);

    disk_take_call(disk); // the guest saw that
    disk_write(disk, STATUS, 1, 0xA1); // "who are you?" for drives with packets
    CHECK(chunk_size(disk), 512);
    uint8_t answer[512];
    read_chunk(disk, answer);
    expect_done(disk);
    CHECK(answer[0] | answer[1] << 8, 0x8580);
    CHECK(memcmp(answer + 54, "MVC -DOR M", 10), 0); // letters in pairs, the second one first
}

static void test_reading(Disk *disk)
{
    uint8_t answer[4096];
    uint8_t ready[12] = {0};
    send_packet(disk, 0xFFFE, ready);
    expect_done(disk);

    uint8_t capacity[12] = {0x25};
    CHECK(answer_of(disk, capacity, answer), 8);
    CHECK(answer[3], BLOCKS - 1);
    CHECK(answer[6], 8); // 2048 bytes per block

    uint8_t inquiry[12] = {0x12, 0, 0, 0, 36};
    CHECK(answer_of(disk, inquiry, answer), 36);
    CHECK(answer[0], 5);
    CHECK(memcmp(answer + 8, "KodVisor", 8), 0);
    inquiry[4] = 5; // the guest has room for 5 bytes only
    CHECK(answer_of(disk, inquiry, answer), 5);

    // Blocks 5, 6 and 7, with READ(10). Each one comes as a piece, with its own interrupt.
    uint8_t read[12] = {0x28, 0, 0, 0, 0, 5, 0, 0, 3};
    send_packet(disk, 2048, read);
    for (int block = 5; block < 8; block++) {
        CHECK(read_chunk(disk, answer), 2048);
        CHECK(answer[0] == block && answer[2047] == block, true);
    }
    expect_done(disk);

    // The same with READ(12), and the guest takes less: a block is 4 pieces of 512 bytes.
    uint8_t read12[12] = {0xA8, 0, 0, 0, 0, 39, 0, 0, 0, 1};
    send_packet(disk, 512, read12);
    for (int part = 0; part < 4; part++) {
        CHECK(read_chunk(disk, answer + part * 512), 512);
    }
    expect_done(disk);
    CHECK(answer[0] == 39 && answer[2047] == 39, true);

    // The sector number is part of what is read, so a wrong one shows. 0 blocks are no error.
    uint8_t nothing[12] = {0x28};
    send_packet(disk, 2048, nothing);
    expect_done(disk);
}

static void test_toc(Disk *disk)
{
    uint8_t answer[64];
    uint8_t toc[12] = {0x43, 0, 0, 0, 0, 0, 1, 0, 64};
    CHECK(answer_of(disk, toc, answer), 20);
    CHECK(answer[1], 18);
    CHECK(answer[5], 0x14); // a track with data
    CHECK(answer[6], 1);
    CHECK(answer[14], 0xAA); // where the tracks end
    CHECK(answer[19], BLOCKS);
    toc[1] = 2; // the same, with minutes, seconds and frames
    CHECK(answer_of(disk, toc, answer), 20);
    CHECK(answer[8] == 0 && answer[9] == 0 && answer[10] == 2 && answer[11] == 0, true);
    CHECK(answer[17] == 0 && answer[18] == 2 && answer[19] == 40, true); // block 40 and 150 more
    toc[1] = 0;
    toc[2] = 1; // the last session
    CHECK(answer_of(disk, toc, answer), 12);
    CHECK(answer[6], 1);
    toc[2] = 7;
    send_packet(disk, 0xFFFE, toc); // there's no such table
    expect_failure(disk, 5, 0x24);
}

static void test_mistakes(Disk *disk)
{
    uint8_t read[12] = {0x28, 0, 0, 0, 0, BLOCKS - 1, 0, 0, 2}; // one block too many
    send_packet(disk, 2048, read);
    expect_failure(disk, 5, 0x21);
    uint8_t strange[12] = {0x77};
    send_packet(disk, 2048, strange);
    expect_failure(disk, 5, 0x20);
    // Writing doesn't work. The guest would only get this far by mistake.
    disk_write(disk, DATA, 2, 0x1234);
    CHECK(writes, 0);
    // A reset takes the drive back to the start, and it's still a CD drive.
    disk_write_control(disk, 0x04);
    disk_write_control(disk, 0);
    CHECK(disk_read(disk, HIGH, 1), 0xEB);
    disk_restart(disk);
    CHECK(disk_read(disk, HIGH, 1), 0xEB);
    CHECK(disk_read(disk, STATUS, 1), READY);
}

static DiskStorage other_disc = {.sector_count = 80, .context = sectors, .read = fake_read, .write = fake_write};

static void test_change(Disk *disk)
{
    uint8_t answer[4096];
    uint8_t ready[12] = {0}, capacity[12] = {0x25}, inquiry[12] = {0x12, 0, 0, 0, 36};
    uint8_t read[12] = {0x28, 0, 0, 0, 0, 5, 0, 0, 3}, toc[12] = {0x43, 0, 0, 0, 0, 0, 1, 0, 64};

    // Without a disc, the drive is still there.
    atapi_change_disc(disk, &(DiskStorage){0});
    CHECK(disk_read(disk, STATUS, 1), READY);
    const uint8_t *const need_disc[] = {ready, capacity, read, toc};
    for (int i = 0; i < 4; i++) {
        send_packet(disk, 2048, need_disc[i]);
        expect_failure(disk, 2, 0x3A);
    }
    CHECK(answer_of(disk, inquiry, answer), 36);
    disk_restart(disk);
    CHECK(disk_read(disk, HIGH, 1), 0xEB);
    send_packet(disk, 2048, ready);
    expect_failure(disk, 2, 0x3A);

    // Another disc: the guest first hears that the drive was empty, and then that the disc is new.
    atapi_change_disc(disk, &other_disc);
    CHECK(answer_of(disk, inquiry, answer), 36); // this one always works
    send_packet(disk, 2048, ready);
    expect_failure(disk, 2, 0x3A);
    disk_write_control(disk, 0x04); // a reset doesn't hide the news
    disk_write_control(disk, 0);
    send_packet(disk, 2048, read);
    expect_failure(disk, 6, 0x28);
    send_packet(disk, 2048, ready);
    expect_done(disk);
    CHECK(answer_of(disk, capacity, answer), 8);
    CHECK(answer[3], 19); // 80 sectors are 20 blocks

    // In the middle of a command. The guest gets the block that was read, and then an error.
    send_packet(disk, 2048, read);
    CHECK(read_chunk(disk, answer), 2048); // this also loads the next one
    atapi_change_disc(disk, &(DiskStorage){0});
    CHECK(read_chunk(disk, answer), 2048);
    CHECK(answer[0], 6);
    expect_failure(disk, 2, 0x3A);

    // A restart: the BIOS knows nothing about the old disc, so the new one is no news.
    atapi_change_disc(disk, &other_disc);
    disk_restart(disk);
    send_packet(disk, 2048, ready);
    expect_done(disk);
}

// What the drive can do, as Linux asks it when it finds one.
static void test_abilities(Disk *disk)
{
    uint8_t answer[256];
    uint8_t mode[12] = {0x5A, 0, 0x2A, 0, 0, 0, 0, 0, 128};
    CHECK(answer_of(disk, mode, answer), 28);
    CHECK(answer[1], 26); // the bytes after the first two
    CHECK(answer[8] == 0x2A && answer[9] == 18, true);
    CHECK(answer[10] & 8, 8); // it reads DVDs
    CHECK(answer[14], 0x29); // a tray that can open and be locked
    mode[2] = 0x3F; // all pages
    CHECK(answer_of(disk, mode, answer), 36);
    CHECK(answer[8] == 0x01 && answer[16] == 0x2A, true);
    mode[8] = 10; // the guest has room for 10 bytes only
    CHECK(answer_of(disk, mode, answer), 10);
    mode[2] = 0x05; // a page for drives that write
    send_packet(disk, 0xFFFE, mode);
    expect_failure(disk, 5, 0x24);
    mode[2] = 0xEA; // the saved settings
    send_packet(disk, 0xFFFE, mode);
    expect_failure(disk, 5, 0x39);

    uint8_t configuration[12] = {0x46, 0, 0, 0, 0, 0, 0, 0, 128};
    CHECK(answer_of(disk, configuration, answer), 40);
    CHECK(answer[3], 36);
    CHECK(answer[7], 0x08); // the disc is a CD
    CHECK(answer[14], 0);   // so not a DVD
    CHECK(answer[18], 1);
    CHECK(answer[21] == 1 && answer[33] == 3, true); // the numbers of the other two entries
    configuration[1] = 2; // only one entry:
    configuration[3] = 3; // number 3
    CHECK(answer_of(disk, configuration, answer), 16);
    CHECK(answer[9], 3);
    configuration[3] = 9; // one that we don't have
    CHECK(answer_of(disk, configuration, answer), 8);
    static DiskStorage dvd = {.sector_count = 8000000, .context = sectors, .read = fake_read, .write = fake_write};
    DiskStorage old = disk->storage;
    disk->storage = dvd;
    CHECK(answer_of(disk, configuration, answer), 8);
    CHECK(answer[7], 0x10);
    disk->storage = old;
}

// The answer has the number of what happened, and whether there is a disc.
static void expect_news(Disk *disk, uint8_t event, bool has_disc)
{
    uint8_t answer[8], news[12] = {0x4A, 1, 0, 0, 0x10, 0, 0, 0, 8};
    CHECK(answer_of(disk, news, answer), 8);
    CHECK(answer[1] == 4 && answer[2] == 4 && answer[3] == 0x10, true);
    CHECK(answer[4], event);
    CHECK(answer[5], has_disc ? 2 : 0);
}

static void test_eject(Disk *disk)
{
    uint8_t answer[8], ready[12] = {0};
    uint8_t lock[12] = {0x1E, 0, 0, 0, 1}, tray[12] = {0x1B, 0, 0, 0, 2};
    disk_restart(disk);
    expect_news(disk, 0, true);
    send_packet(disk, 2048, lock);
    expect_done(disk);
    send_packet(disk, 2048, tray);
    expect_failure(disk, 5, 0x53); // it's locked
    lock[4] = 0;
    send_packet(disk, 2048, lock);
    expect_done(disk);
    tray[4] = 1; // it only starts to turn
    send_packet(disk, 2048, tray);
    expect_done(disk);
    CHECK(disk->storage.sector_count > 0, true);
    tray[4] = 2;
    send_packet(disk, 2048, tray);
    expect_done(disk);
    CHECK(disk->storage.sector_count, 0);
    send_packet(disk, 2048, ready);
    expect_failure(disk, 2, 0x3A);
    expect_news(disk, 3, false);
    expect_news(disk, 0, false); // each one is told once
    tray[4] = 3; // the guest can't bring the disc back
    send_packet(disk, 2048, tray);
    expect_done(disk);
    CHECK(disk->storage.sector_count, 0);
    atapi_change_disc(disk, &other_disc);
    disk_write_control(disk, 0x04); // a reset doesn't hide this either
    disk_write_control(disk, 0);
    expect_news(disk, 2, true);

    uint8_t news[12] = {0x4A, 1, 0, 0, 0x02, 0, 0, 0, 8}; // about something else
    CHECK(answer_of(disk, news, answer), 4);
    CHECK(answer[2], 0x80);
    news[1] = 0; // waiting for news
    send_packet(disk, 2048, news);
    expect_failure(disk, 5, 0x24);
}

static void test_file(void)
{
    char path[512];
    snprintf(path, sizeof(path), "%s\\vm-tests-cd.iso", getenv("TEMP"));
    FILE *stream = fopen(path, "wb");
    uint8_t block[2048] = {7};
    fwrite(block, 1, sizeof(block), stream);
    fwrite(block, 1, 512, stream); // half a block
    fclose(stream);
    DiskFile file;
    DiskStorage storage;
    CHECK(strcmp(disk_file_open_cd(&file, path, &storage), "this isn't a CD image"), 0);
    stream = fopen(path, "ab");
    fwrite(block, 1, 1536, stream); // now it has 2 blocks
    fclose(stream);
    const char *problem = disk_file_open_cd(&file, path, &storage);
    CHECK(problem == NULL, true);
    if (problem) return; // the rest needs the file
    CHECK(storage.sector_count, 8);
    CHECK(storage.read(storage.context, 4, 1, block), true);
    CHECK(block[0], 7);
    CHECK(storage.write(storage.context, 0, 1, block), false); // a CD is never written
    // Other programs can still look at it: it doesn't change.
    FILE *other = fopen(path, "rb");
    CHECK(other != NULL, true);
    if (other) fclose(other);
    disk_file_close(&file);
    remove(path);
}

void test_cd(void)
{
    for (int i = 0; i < BLOCKS * 4; i++) memset(sectors[i], i / 4, SECTOR_SIZE);
    static Disk disk;
    disk_init_cd(&disk, &(DiskStorage){
        .sector_count = BLOCKS * 4, .context = sectors, .read = fake_read, .write = fake_write
    });
    test_start(&disk);
    test_reading(&disk);
    test_toc(&disk);
    test_mistakes(&disk);
    test_abilities(&disk);
    test_change(&disk);
    test_eject(&disk);
    test_file();
}
