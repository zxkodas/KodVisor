// Tests the flash chip without a hypervisor. vm/tests_alpine.c uses it with a real UEFI.
#include "flash.h"
#include "tests.h"

#include <string.h>

static uint8_t bytes[FLASH_SIZE + 1]; // one more, to notice a write after the end

void test_flash(void)
{
    static Flash flash;
    memset(bytes, 0xFF, sizeof(bytes));
    flash_init(&flash, bytes);
    CHECK(flash_shows_status(&flash), false);

    // How OVMF looks for the chip: after a command, it isn't RAM and isn't a ROM.
    flash_write(&flash, 0, 1, FLASH_CLEAR_STATUS);
    CHECK(flash_shows_status(&flash), true);
    CHECK(flash_read_status(&flash), 0);
    flash_write(&flash, 0, 1, FLASH_READ);
    CHECK(flash_shows_status(&flash), false);
    CHECK(bytes[0], 0xFF); // the commands themselves change nothing

    flash_write(&flash, 0x1005, 1, FLASH_WRITE);
    flash_write(&flash, 0x1005, 1, 0xF0);
    CHECK(bytes[0x1005], 0xF0);
    flash_write(&flash, 0x1005, 1, FLASH_WRITE_TOO);
    flash_write(&flash, 0x1005, 1, FLASH_ERASE); // data here, and not a command
    CHECK(bytes[0x1005], 0x20); // only 1 to 0
    flash_write(&flash, 0x1005, 1, FLASH_WRITE);
    flash_write(&flash, 0x1005, 1, 0xFF);
    CHECK(bytes[0x1005], 0x20);
    flash_write(&flash, 0x1FFE, 1, FLASH_WRITE);
    flash_write(&flash, 0x1FFE, 4, 0x04030201);
    CHECK(memcmp(bytes + 0x1FFD, "\xFF\1\2\3\4\xFF", 6), 0);

    // A whole block at once, and only that one.
    flash_write(&flash, 0x1234, 1, FLASH_ERASE);
    flash_write(&flash, 0x1234, 1, FLASH_READ); // not confirmed
    CHECK(bytes[0x1005], 0x20);
    flash_write(&flash, 0x1234, 1, FLASH_ERASE);
    flash_write(&flash, 0x1234, 1, FLASH_CONFIRM);
    CHECK(bytes[0x1005], 0xFF);
    CHECK(bytes[0x1FFF], 0xFF);
    CHECK(bytes[0x2000], 3);

    // A new chip: the headers have the sizes that OVMF expects, and their checksum is right.
    flash_format(bytes);
    CHECK(memcmp(bytes + 0x28, "_FVH", 4), 0);
    uint16_t sum = 0;
    for (int i = 0; i < 0x48; i += 2) sum += (uint16_t)(bytes[i] | bytes[i + 1] << 8);
    CHECK(sum, 0);
    CHECK(memcmp(bytes + 0x58, "\xB8\xFF\3\0\x5A\xFE", 6), 0);
    CHECK(bytes[0x64], 0xFF);
    CHECK(bytes[FLASH_SIZE - 1], 0xFF);

    // At the end.
    flash_write(&flash, FLASH_SIZE - 1, 1, FLASH_WRITE);
    flash_write(&flash, FLASH_SIZE - 1, 4, 0);
    CHECK(bytes[FLASH_SIZE - 1], 0);
    CHECK(bytes[FLASH_SIZE], 0xFF);
    flash_write(&flash, FLASH_SIZE, 1, FLASH_ERASE);
    flash_write(&flash, FLASH_SIZE, 1, FLASH_CONFIRM);
    CHECK(bytes[FLASH_SIZE - 1], 0);
}
