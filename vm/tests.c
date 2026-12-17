// Tests the parts of the VM that work without a hypervisor.
// test.ps1 tests the complete VM.
#include "boot.h"
#include "devices.h"

#include <stdio.h>
#include <string.h>

static int checks, failures;

#define CHECK(actual, expected)                                               \
    do {                                                                      \
        unsigned long long a = (actual), e = (expected);                      \
        checks++;                                                             \
        if (a != e) {                                                         \
            failures++;                                                       \
            printf("FAILED  tests.c:%d  %s is 0x%llX, expected 0x%llX\n",     \
                   __LINE__, #actual, a, e);                                  \
        }                                                                     \
    } while (0)

// --- Fake screen ---

static char screen[16];
static size_t screen_length;

static void write_char(void *context, char c)
{
    (void)context;
    if (screen_length < sizeof(screen) - 1) screen[screen_length++] = c;
}

static void test_serial(void)
{
    Serial serial;
    serial_init(&serial, NULL, write_char);

    CHECK(serial_read(&serial, 5) & 0x20, 0x20); // ready to send
    serial_write(&serial, 0, 'H');
    serial_write(&serial, 3, 0x80); // speed mode: the next value isn't text
    CHECK(serial_read(&serial, 3), 0x80);
    serial_write(&serial, 0, 'X');
    serial_write(&serial, 3, 0x03); // back to normal
    serial_write(&serial, 0, 'i');
    CHECK(strcmp(screen, "Hi"), 0);
}

static uint64_t read64(const uint8_t *memory, uint64_t address)
{
    uint64_t value;
    memcpy(&value, memory + address, sizeof(value));
    return value;
}

// Translates an address the way the CPU does it. Returns 0 if it isn't mapped.
static uint64_t translate(const uint8_t *memory, uint64_t tables, uint64_t address)
{
    const uint64_t pointer = 0xFFFFFF000; // the part of an entry that is an address
    uint64_t entry = read64(memory, tables + (address >> 39 & 511) * 8);
    if (!(entry & 1)) return 0;
    entry = read64(memory, (entry & pointer) + (address >> 30 & 511) * 8);
    if (!(entry & 1)) return 0;
    entry = read64(memory, (entry & pointer) + (address >> 21 & 511) * 8);
    if (!(entry & 1)) return 0;
    return (entry & 0xFFFE00000) + (address & 0x1FFFFF);
}

static void test_boot(void)
{
    static uint8_t memory[4 * BOOT_PAGE_SIZE];
    HvStart start = boot_prepare(memory, sizeof(memory));

    CHECK(start.entry, BOOT_GUEST_ADDRESS);
    CHECK(translate(memory, start.page_tables, 0x100000), 0x100000);
    CHECK(translate(memory, start.page_tables, 0x7FFFFF), 0x7FFFFF); // the last byte
    CHECK(translate(memory, start.page_tables, 0x800000), 0);        // after the end
    CHECK(read64(memory, start.gdt), 0);
    CHECK(read64(memory, start.gdt + start.code_selector) >> 53 & 1, 1); // 64-bit code
}

int main(void)
{
    test_serial();
    test_boot();

    if (failures) {
        printf("FAILED  vm: %d of %d checks\n", failures, checks);
        return 1;
    }
    printf("ok      vm parts: %d checks\n", checks);
    return 0;
}
