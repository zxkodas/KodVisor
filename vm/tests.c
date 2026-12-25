// Tests the parts of the VM that work without a hypervisor. The devices are in tests_devices.c
// and tests_network.c, and the way to the internet is in tests_nat.c.
// test.ps1 tests the complete VM.
#include "boot.h"
#include "linux.h"
#include "tests.h"

#include <string.h>

int checks, failures;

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

static void write_number(uint8_t *to, uint64_t value, size_t size)
{
    memcpy(to, &value, size);
}

static void test_linux(void)
{
    static uint8_t memory[4 * BOOT_PAGE_SIZE];
    static uint8_t kernel[3 * 512];
    const uint8_t initramfs[] = "disk";
    CHECK(linux_is_kernel(kernel, sizeof(kernel)), false);

    // A fake kernel with 2 old blocks and 1 block of code.
    memcpy(kernel + 0x202, "HdrS", 4);
    kernel[0x1F1] = 1;    // old blocks, without the first one
    kernel[0x201] = 0x62; // the header ends at 0x264
    kernel[0x236] = 1;    // it can start in 64-bit mode
    write_number(kernel + 0x206, 0x20F, 2);    // version
    write_number(kernel + 0x238, 10, 4);       // longest command line
    write_number(kernel + 0x258, 0x200000, 8); // where it wants to be
    write_number(kernel + 0x260, 0x100000, 4); // the space it needs
    kernel[1024] = 0x90;
    CHECK(linux_is_kernel(kernel, sizeof(kernel)), true);
    CHECK(linux_is_kernel(kernel, 0x210), false); // cut off

    HvStart start = boot_prepare(memory, sizeof(memory));
    CHECK(start.code_selector, 0x10); // Linux demands these two
    CHECK(start.data_selector, 0x18);
    CHECK(linux_load(memory, sizeof(memory), kernel, sizeof(kernel),
                     initramfs, sizeof(initramfs), "options", &start) == NULL, true);
    CHECK(start.entry, 0x200200);
    CHECK(memory[0x200000], 0x90);

    const uint8_t *facts = memory + start.argument;
    CHECK(linux_is_kernel(facts, 0x1000), true); // the header was copied
    CHECK(strcmp((char *)memory + (uint32_t)read64(facts, 0x228), "options"), 0);
    CHECK((uint32_t)read64(facts, 0x218), 0x7FF000); // the last page
    CHECK((uint32_t)read64(facts, 0x21C), sizeof(initramfs));
    CHECK(memcmp(memory + 0x7FF000, initramfs, sizeof(initramfs)), 0);
    CHECK(facts[0x1E8], 2); // two pieces of RAM, and the old PC area between them
    CHECK(read64(facts, 0x2D0 + 8), 0x9FC00);
    CHECK(read64(facts, 0x2E4), 0x100000);
    CHECK(read64(facts, 0x2E4 + 8), 0x700000);

    // What doesn't fit is refused, instead of written outside the memory.
    CHECK(linux_load(memory, sizeof(memory), kernel, sizeof(kernel), NULL, 0,
                     "too long options", &start) != NULL, true);
    CHECK(linux_load(memory, sizeof(memory), kernel, sizeof(kernel), initramfs, 0x500001,
                     "", &start) != NULL, true);
    CHECK(linux_load(memory, sizeof(memory), kernel, 1024, NULL, 0, "", &start) != NULL, true);
    write_number(kernel + 0x260, 0x600001, 4);
    CHECK(linux_load(memory, sizeof(memory), kernel, sizeof(kernel), NULL, 0,
                     "", &start) != NULL, true);
    write_number(kernel + 0x258, UINT64_MAX, 8);
    CHECK(linux_load(memory, sizeof(memory), kernel, sizeof(kernel), NULL, 0,
                     "", &start) != NULL, true);
}

int main(void)
{
    test_devices();
    test_bios();
    test_pci();
    test_power();
    test_acpi();
    test_lapic();
    test_flash();
    test_disk();
    test_cd();
    test_dma();
    test_ahci();
    test_keyboard();
    test_mouse();
    test_vga();
    test_vga_modes();
    test_vga_planar();
    test_network();
    test_intel_card();
    test_internet();
    test_tcp();
    test_nat_tcp();
    test_options();
    test_battery();
    test_boot();
    test_linux();

    if (failures) {
        printf("FAILED  vm: %d of %d checks\n", failures, checks);
        return 1;
    }
    printf("ok      vm parts: %d checks\n", checks);
    return 0;
}
