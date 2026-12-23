// Tests the file that keeps the memory of the RTC. tests_setup.c uses it with the real BIOS.
#include "battery.h"
#include "devices.h"
#include "tests.h"

#include <string.h>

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
    CHECK(battery_load(PATH, memory) == NULL, true); // a new one
    CHECK(memory[0], 5);
    for (int i = 0; i < RTC_MEMORY_SIZE; i++) saved[i] = (uint8_t)(200 - i);
    CHECK(battery_save(PATH, saved) == NULL, true);
    CHECK(battery_load(PATH, memory) == NULL, true);
    CHECK(memcmp(memory, saved, sizeof(saved)), 0);
    CHECK(battery_save("build\\nothing\\battery.bin", saved) != NULL, true);

    // Other files are refused, because we would write over them.
    static const size_t wrong[] = {0, RTC_MEMORY_SIZE - 1, RTC_MEMORY_SIZE + 1, 5000};
    for (int i = 0; i < sizeof(wrong) / sizeof(*wrong); i++) {
        write_file(wrong[i]);
        CHECK(battery_load(PATH, memory) != NULL, true);
        CHECK(memcmp(memory, saved, sizeof(saved)), 0);
    }
    remove(PATH);
}
