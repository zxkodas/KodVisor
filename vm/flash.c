#include "flash.h"

#include <stddef.h>
#include <string.h>

// UEFI calls a piece of flash a "volume". Ours starts with this header, and right after it comes the
// one of the table with the settings. The table has room until 0x40000. After it comes space where
// the UEFI prepares a change, in case the power goes away in the middle. It formats that part alone.
#define TABLE_END 0x40000

#pragma pack(push, 1)
typedef struct {
    uint8_t unused[16];
    uint8_t kind[16]; // a GUID: a number of 16 bytes that nobody else uses. This one says "settings"
    uint64_t size;
    char mark[4];
    uint32_t abilities;
    uint16_t header_size;
    uint16_t checksum; // the 2-byte numbers of this header add up to 0
    uint8_t zeros[3];
    uint8_t version;
    uint32_t blocks, block_size;
    uint32_t end[2];

    uint8_t table_kind[16]; // the GUID for "a table of settings that can be signed"
    uint32_t table_size;
    uint8_t is_formatted, is_healthy;
    uint8_t more_zeros[6];
} Headers;
#pragma pack(pop)

void flash_format(uint8_t *bytes)
{
    Headers headers = {
        .kind = {0x8D, 0x2B, 0xF1, 0xFF, 0x96, 0x76, 0x8B, 0x4C, 0xA9, 0x85, 0x27, 0x47, 0x07, 0x5B, 0x4F, 0x50},
        .size = FLASH_SIZE, .mark = {'_', 'F', 'V', 'H'}, .abilities = 0x4FEFF,
        .header_size = offsetof(Headers, table_kind), .version = 2,
        .blocks = FLASH_SIZE / FLASH_BLOCK, .block_size = FLASH_BLOCK,
        .table_kind = {0x78, 0x2C, 0xF3, 0xAA, 0x7B, 0x94, 0x9A, 0x43, 0xA1, 0x80, 0x2E, 0x14, 0x4E, 0xC3, 0x77, 0x92},
        .table_size = TABLE_END - offsetof(Headers, table_kind),
        .is_formatted = 0x5A, .is_healthy = 0xFE,
    };
    uint16_t sum = 0;
    for (int i = 0; i < headers.header_size; i += 2) {
        uint16_t number;
        memcpy(&number, (uint8_t *)&headers + i, sizeof(number));
        sum += number;
    }
    headers.checksum = (uint16_t)-sum;
    memset(bytes, 0xFF, FLASH_SIZE);
    memcpy(bytes, &headers, sizeof(headers));
}

void flash_init(Flash *flash, uint8_t *bytes)
{
    flash->bytes = bytes;
    flash->command = FLASH_READ;
}

void flash_write(Flash *flash, uint32_t offset, uint8_t size, uint64_t value)
{
    switch (flash->command) {
    case FLASH_WRITE:
    case FLASH_WRITE_TOO:
        for (int i = 0; i < size && offset + i < FLASH_SIZE; i++) {
            flash->bytes[offset + i] &= (uint8_t)(value >> 8 * i); // it can't make a 1 from a 0
        }
        flash->command = FLASH_READ_STATUS; // a real chip needs time, and then says "ready"
        return;
    case FLASH_ERASE:
        if ((uint8_t)value == FLASH_CONFIRM && offset < FLASH_SIZE) {
            memset(flash->bytes + offset / FLASH_BLOCK * FLASH_BLOCK, 0xFF, FLASH_BLOCK);
        }
        flash->command = FLASH_READ_STATUS;
        return;
    default:
        break;
    }
    switch ((uint8_t)value) {
    case FLASH_WRITE:
    case FLASH_WRITE_TOO:
    case FLASH_ERASE:
    case FLASH_READ:
        flash->command = (uint8_t)value;
        break;
    default: // FLASH_CLEAR_STATUS, FLASH_READ_STATUS, and some that OVMF doesn't use
        flash->command = FLASH_READ_STATUS;
        break;
    }
}

bool flash_shows_status(const Flash *flash)
{
    return flash->command != FLASH_READ;
}

uint64_t flash_read_status(const Flash *flash)
{
    (void)flash;
    // No errors. A real chip also has a bit that says "ready". OVMF looks for a 0 here to find
    // the chip, as QEMU's answers, and never waits for that bit.
    return 0;
}
