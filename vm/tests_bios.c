// Tests what the BIOS needs and works without a hypervisor. test.ps1 starts a real BIOS.
#include "settings.h"
#include "tests.h"

#include <string.h>

static void read_file(Settings *settings, uint16_t number, uint8_t *to, size_t size)
{
    settings_write(settings, 0, number);
    for (size_t i = 0; i < size; i++) to[i] = settings_read(settings, 1);
}

void test_bios(void)
{
    static Settings settings;
    uint8_t bytes[4 + 2 * SETTINGS_ENTRY_SIZE];
    settings_init(&settings);

    read_file(&settings, 0, bytes, 5);
    CHECK(memcmp(bytes, "QEMU\0", 5), 0); // zeros follow the end
    read_file(&settings, 1, bytes, 4);
    CHECK(bytes[0], 1);
    read_file(&settings, 0x19, bytes, 4);
    CHECK(bytes[3], 0); // no files yet

    char text[] = "hello";
    CHECK(settings_add(&settings, "etc/greeting", text, 5), true);
    text[0] = 'X'; // the device has its own copy
    static uint8_t big[0x10203];
    big[0x10202] = 7;
    CHECK(settings_add(&settings, "etc/big", big, sizeof(big)), true);

    // The list has the highest byte of each number first.
    read_file(&settings, 0x19, bytes, sizeof(bytes));
    CHECK(memcmp(bytes, "\0\0\0\2", 4), 0);
    CHECK(memcmp(bytes + 4, "\0\0\0\5" "\0\x20" "\0\0" "etc/greeting\0", 21), 0);
    CHECK(memcmp(bytes + 4 + SETTINGS_ENTRY_SIZE, "\0\1\2\3" "\0\x21" "\0\0" "etc/big\0", 16), 0);

    read_file(&settings, 0x20, bytes, 6);
    CHECK(memcmp(bytes, "hello\0", 6), 0);
    read_file(&settings, 0x20, bytes, 2); // choosing it again starts from the beginning
    CHECK(bytes[0], 'h');
    settings_write(&settings, 1, 'X'); // the guest can't change it
    CHECK(settings_read(&settings, 1), 'l');

    read_file(&settings, 0x21, big, sizeof(big));
    CHECK(big[0x10202], 7);
    read_file(&settings, 0x22, bytes, 1); // there's no such file
    CHECK(bytes[0], 0);
    read_file(&settings, 0xFFFF, bytes, 1);
    CHECK(bytes[0], 0);

    // What doesn't fit is refused.
    char name[SETTINGS_NAME_SIZE + 1];
    memset(name, 'n', sizeof(name));
    name[SETTINGS_NAME_SIZE] = 0;
    CHECK(settings_add(&settings, name, text, 1), false);
    name[SETTINGS_NAME_SIZE - 1] = 0;
    for (int i = 2; i < SETTINGS_MAX_FILES; i++) CHECK(settings_add(&settings, name, text, 1), true);
    CHECK(settings_add(&settings, "etc/one-more", text, 1), false);
    settings_destroy(&settings);
}
