// The questions that a guest can ask the CD drive: what it is, what it can do, and what is on the
// disc. The answers are tables of bytes, and SCSI's rules say what is where.
#include "atapi_parts.h"

#include "disk_ports.h"

#include <string.h>

#define REQUEST_SENSE 0x03
#define INQUIRY 0x12
#define READ_CAPACITY 0x25
#define READ_TOC 0x43
#define GET_CONFIGURATION 0x46
#define GET_EVENT_STATUS 0x4A
#define MODE_SENSE 0x5A

// The kinds of disc, which GET CONFIGURATION calls profiles.
#define PROFILE_NONE 0
#define PROFILE_CD 0x08
#define PROFILE_DVD 0x10
#define CD_MOST_BLOCKS (80 * 60 * 75) // 80 minutes. A bigger disc must be a DVD

uint32_t atapi_block_count(const Disk *disk)
{
    return (uint32_t)(disk->storage.sector_count / (CD_BLOCK_SIZE / SECTOR_SIZE));
}

uint32_t atapi_get_big(const uint8_t *from, int size)
{
    uint32_t value = 0;
    for (int i = 0; i < size; i++) value = value << 8 | from[i];
    return value;
}

static void put_big(uint8_t *to, uint32_t value)
{
    for (int i = 0; i < 4; i++) to[i] = (uint8_t)(value >> (24 - 8 * i));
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
    atapi_send(disk, 18, disk->cd.packet[4]);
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
    atapi_send(disk, 36, disk->cd.packet[4]);
}

static void read_capacity(Disk *disk)
{
    put_big(disk->cd.data, atapi_block_count(disk) - 1); // the number of the last block
    put_big(disk->cd.data + 4, CD_BLOCK_SIZE);
    atapi_send(disk, 8, 8);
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
        put_address(track + 4, atapi_block_count(disk), as_time);
    } else {
        atapi_fail(disk, SENSE_ILLEGAL_REQUEST, CODE_BAD_FIELD);
        return;
    }
    data[1] = (uint8_t)(size - 2); // how many bytes follow
    atapi_send(disk, (uint32_t)size, (uint32_t)atapi_get_big(packet + 7, 2));
}

// MODE SENSE: the drive's settings, in pages. Page 0x2A is what Linux wants: without it, Linux takes
// the drive for a very old one that can't open its tray.
static void mode_sense(Disk *disk)
{
    int page = disk->cd.packet[2] & 0x3F;
    bool wants_all = page == 0x3F;
    if (disk->cd.packet[2] >> 6 == 3) {
        atapi_fail(disk, SENSE_ILLEGAL_REQUEST, CODE_NOT_SAVED);
        return;
    }
    uint8_t *data = disk->cd.data;
    uint32_t size = 8;
    memset(data, 0, 64);
    data[2] = disk->storage.sector_count ? 0x01 : 0x70; // a disc with data, or none
    if (page == 0x01 || wants_all) { // mistakes while reading
        data[size] = 0x01;
        data[size + 1] = 6; // how many bytes follow, in every page
        data[size + 3] = 5; // how often it tries again
        size += 8;
    }
    if (page == 0x2A || wants_all) { // what the drive can do
        uint8_t *can = data + size;
        const int speed = 48 * 176; // "48x", in KB per second. One x is the speed of a music CD
        can[0] = 0x2A;
        can[1] = 18;
        can[2] = 0x0B; // it reads CD-R, CD-RW and DVD,
        can[4] = 0x70; // and discs that were written in several turns
        can[6] = 0x29 | (disk->cd.is_locked ? 0x02 : 0); // it has a tray, and a guest can open and lock it
        can[8] = can[14] = (uint8_t)(speed >> 8);
        can[9] = can[15] = (uint8_t)speed;
        can[12] = 512 >> 8; // KB of memory
        size += 20;
    }
    if (size == 8) {
        atapi_fail(disk, SENSE_ILLEGAL_REQUEST, CODE_BAD_FIELD);
        return;
    }
    data[1] = (uint8_t)(size - 2); // how many bytes follow
    atapi_send(disk, size, atapi_get_big(disk->cd.packet + 7, 2));
}

static int profile_of(const Disk *disk)
{
    if (!disk->storage.sector_count) return PROFILE_NONE;
    return atapi_block_count(disk) > CD_MOST_BLOCKS ? PROFILE_DVD : PROFILE_CD;
}

// GET CONFIGURATION: the kind of disc that is in the drive now, and a list of what it can do. Each
// entry has a number, a byte with "I can do it now", and its own size.
static void get_configuration(Disk *disk)
{
    const uint8_t *packet = disk->cd.packet;
    int which = packet[1] & 3; // 2 means only one entry. Otherwise all, from "first" on
    uint32_t first = atapi_get_big(packet + 2, 2);
    int profile = profile_of(disk);
    const uint8_t entries[][12] = {
        {0, 0, 0x03, 8, 0, PROFILE_DVD, profile == PROFILE_DVD, 0, 0, PROFILE_CD, profile == PROFILE_CD, 0},
        {0, 1, 0x0B, 8, 0, 0, 0, 2, 1}, // the kind of cable: ATAPI
        {0, 3, 0x03, 4, 0x29} // a disc that can be taken out, as in page 0x2A above
    };
    uint8_t *data = disk->cd.data;
    uint32_t size = 8;
    memset(data, 0, 8);
    data[7] = (uint8_t)profile;
    for (int i = 0; i < (int)(sizeof(entries) / sizeof(*entries)); i++) {
        uint32_t number = entries[i][1], entry_size = 4u + entries[i][3];
        if (which == 2 ? number != first : number < first) continue;
        memcpy(data + size, entries[i], entry_size);
        size += entry_size;
    }
    put_big(data, size - 4);
    atapi_send(disk, size, atapi_get_big(packet + 7, 2));
}

// GET EVENT STATUS: the guest asks for news every few seconds, for example to notice a new disc. Ours
// has only news about the disc. Each one is told once.
static void get_event_status(Disk *disk)
{
    const uint8_t *packet = disk->cd.packet;
    if (!(packet[1] & 1)) { // it wants to wait for news, and our drive doesn't call by itself
        atapi_fail(disk, SENSE_ILLEGAL_REQUEST, CODE_BAD_FIELD);
        return;
    }
    const uint8_t disc_news = 4;
    uint8_t *data = disk->cd.data;
    uint32_t size = 4;
    memset(data, 0, 8);
    data[3] = 1 << 4; // the kinds of news that there are: bit 4 is the disc
    if (packet[4] & 1 << disc_news) {
        size = 8;
        data[2] = disc_news;
        data[4] = disk->cd.event;
        data[5] = disk->storage.sector_count ? 0x02 : 0; // there is a disc
        disk->cd.event = EVENT_NONE;
    } else {
        data[2] = 0x80; // nothing that it asked for
    }
    data[1] = (uint8_t)(size - 4); // how many bytes come after these 4
    atapi_send(disk, size, atapi_get_big(packet + 7, 2));
}

bool atapi_answer(Disk *disk)
{
    switch (disk->cd.packet[0]) {
    case REQUEST_SENSE: request_sense(disk); return true;
    case INQUIRY: inquiry(disk); return true;
    case READ_CAPACITY:
        if (atapi_has_disc(disk)) read_capacity(disk);
        return true;
    case READ_TOC:
        if (atapi_has_disc(disk)) read_toc(disk);
        return true;
    case GET_CONFIGURATION: get_configuration(disk); return true;
    case GET_EVENT_STATUS: get_event_status(disk); return true;
    case MODE_SENSE: mode_sense(disk); return true;
    default: return false;
    }
}

void atapi_identify(Disk *disk)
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
    atapi_send(disk, SECTOR_SIZE, SECTOR_SIZE);
}
