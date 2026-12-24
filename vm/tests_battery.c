// Tests the file that keeps the memory of the RTC. tests_setup.c uses it with the real BIOS.
#include "battery.h"
#include "devices.h"
#include "flash.h"
#include "tests.h"

#include <string.h>
#include <windows.h>

#define PATH "build\\tests-battery.bin"

static void write_file(size_t size)
{
    FILE *file = fopen(PATH, "wb");
    CHECK(file != NULL, true);
    if (!file) return;
    for (size_t i = 0; i < size; i++) fputc(7, file);
    fclose(file);
}

void test_battery(void)
{
    uint8_t saved[RTC_MEMORY_SIZE], memory[RTC_MEMORY_SIZE] = {5};
    remove(PATH);
    CHECK(battery_load(PATH, memory, RTC_MEMORY_SIZE) == NULL, true); // a new one
    CHECK(memory[0], 5);
    for (int i = 0; i < RTC_MEMORY_SIZE; i++) saved[i] = (uint8_t)(200 - i);
    CHECK(battery_save(PATH, saved, RTC_MEMORY_SIZE) == NULL, true);
    CHECK(battery_load(PATH, memory, RTC_MEMORY_SIZE) == NULL, true);
    CHECK(memcmp(memory, saved, sizeof(saved)), 0);
    CHECK(battery_save("build\\nothing\\battery.bin", saved, RTC_MEMORY_SIZE) != NULL, true);

    // If saving fails, the old file is still complete. Here it fails because another program has the
    // old file open, and lets others write to it but not replace it. So nobody may write into it.
    uint8_t changed[RTC_MEMORY_SIZE] = {1};
    HANDLE other_program = CreateFileA(PATH, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                       OPEN_EXISTING, 0, NULL);
    CHECK(other_program != INVALID_HANDLE_VALUE, true);
    CHECK(battery_save(PATH, changed, RTC_MEMORY_SIZE) != NULL, true);
    CloseHandle(other_program);
    CHECK(battery_load(PATH, memory, RTC_MEMORY_SIZE) == NULL, true);
    CHECK(memcmp(memory, saved, sizeof(saved)), 0);
    CHECK(GetFileAttributesA(PATH ".new"), INVALID_FILE_ATTRIBUTES); // nothing stays behind

    // Other files are refused, because we would write over them.
    static const size_t wrong[] = {0, RTC_MEMORY_SIZE - 1, RTC_MEMORY_SIZE + 1, 5000};
    for (int i = 0; i < sizeof(wrong) / sizeof(*wrong); i++) {
        write_file(wrong[i]);
        CHECK(battery_load(PATH, memory, RTC_MEMORY_SIZE) != NULL, true);
        CHECK(memcmp(memory, saved, sizeof(saved)), 0);
    }

    // The same for the settings of a UEFI, which are bigger.
    static uint8_t flash[FLASH_SIZE], other[FLASH_SIZE];
    CHECK(battery_load(PATH, flash, FLASH_SIZE) != NULL, true);
    for (int i = 0; i < FLASH_SIZE; i++) flash[i] = (uint8_t)(i / 7);
    CHECK(battery_save(PATH, flash, FLASH_SIZE) == NULL, true);
    CHECK(battery_load(PATH, other, FLASH_SIZE) == NULL, true);
    CHECK(memcmp(flash, other, FLASH_SIZE), 0);
    CHECK(battery_load(PATH, memory, RTC_MEMORY_SIZE) != NULL, true);
    remove(PATH);
}
