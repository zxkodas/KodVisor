// Tests the parts of the VM that work without a hypervisor.
// test.ps1 tests the complete VM.
#include "boot.h"
#include "devices.h"
#include "linux.h"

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

static void test_serial_input(void)
{
    Serial serial;
    serial_init(&serial, NULL, write_char);

    CHECK(serial_read(&serial, 5) & 1, 0); // nothing arrived
    serial_receive(&serial, 'a');
    CHECK(serial_can_receive(&serial), false); // only one fits
    CHECK(serial_read(&serial, 5) & 1, 1);
    CHECK(serial_take_call(&serial), false); // the guest didn't ask for interrupts
    serial_write(&serial, 1, 1);             // now it does, and 'a' is still there
    CHECK(serial_take_call(&serial), true);
    CHECK(serial_take_call(&serial), false); // only once
    CHECK(serial_read(&serial, 0), 'a');
    CHECK(serial_read(&serial, 5) & 1, 0);
    CHECK(serial_can_receive(&serial), true);

    serial_write(&serial, 3, 0x80); // speed mode: port 1 is part of the speed now
    serial_write(&serial, 1, 0);
    serial_write(&serial, 3, 0x03);
    serial_receive(&serial, 'b');
    CHECK(serial_take_call(&serial), true); // so interrupts are still on
    serial_write(&serial, 1, 0);
    serial_read(&serial, 0);
    serial_receive(&serial, 'c');
    CHECK(serial_take_call(&serial), false);
}

// Does the setup that every PC does: IRQ 0 gets vector 32, and IRQ 8 gets vector 40.
static void set_up_pic(Pic *pic)
{
    pic_init(pic);
    const uint8_t main_values[] = {32, 4, 1}, second_values[] = {40, 2, 1};
    pic_write(&pic->main, 0, 0x11);
    pic_write(&pic->second, 0, 0x11);
    for (int i = 0; i < 3; i++) {
        pic_write(&pic->main, 1, main_values[i]);
        pic_write(&pic->second, 1, second_values[i]);
    }
}

static void test_pic(void)
{
    Pic pic;
    pic_init(&pic);
    pic_raise(&pic, 0);
    CHECK(pic_has_interrupt(&pic), false); // masked until the guest is ready

    set_up_pic(&pic);
    CHECK(pic_has_interrupt(&pic), false); // the setup forgot the old call
    pic_raise(&pic, 4);
    pic_raise(&pic, 0);
    CHECK(pic_read(&pic.main, 0), 0x11);
    CHECK(pic_take_interrupt(&pic), 32); // the lowest IRQ goes first
    CHECK(pic_is_waiting(&pic, 0), false);
    CHECK(pic_has_interrupt(&pic), false); // IRQ 4 waits until IRQ 0 is done
    pic_write(&pic.main, 0, 0x20);         // done
    CHECK(pic_take_interrupt(&pic), 36);
    pic_raise(&pic, 0); // IRQ 0 may interrupt the work for IRQ 4
    CHECK(pic_take_interrupt(&pic), 32);
    pic_write(&pic.main, 0, 0x0B); // show what is in service
    CHECK(pic_read(&pic.main, 0), 0x11);
    pic_write(&pic.main, 0, 0x20); // done with the most important: IRQ 0
    CHECK(pic_read(&pic.main, 0), 0x10);
    pic_write(&pic.main, 0, 0x64); // done with IRQ 4
    CHECK(pic_read(&pic.main, 0), 0);

    pic_write(&pic.main, 1, 0x01); // mask IRQ 0
    CHECK(pic_read(&pic.main, 1), 0x01);
    CHECK(pic_is_masked(&pic, 0), true);
    pic_raise(&pic, 0);
    CHECK(pic_has_interrupt(&pic), false);
    pic_write(&pic.main, 1, 0x00);
    CHECK(pic_take_interrupt(&pic), 32); // the call wasn't lost
}

static void test_second_pic(void)
{
    Pic pic;
    set_up_pic(&pic);
    pic_raise(&pic, 12);
    CHECK(pic_take_interrupt(&pic), 44);
    pic_raise(&pic, 14);
    pic_raise(&pic, 3);
    CHECK(pic_has_interrupt(&pic), false); // both are less important than IRQ 12
    pic_write(&pic.second, 0, 0x20);       // the guest must tell both chips
    pic_write(&pic.main, 0, 0x20);
    CHECK(pic_take_interrupt(&pic), 46); // the second chip is on line 2, before 3
}

static void test_pit(void)
{
    const uint64_t second = 1000000000;
    Pit pit;
    pit_init(&pit);
    CHECK(pit_take_tick(&pit, 100 * second), false); // not started

    // 100 ticks per second. The count is 11932, sent as two bytes.
    uint64_t now = 5 * second;
    pit_write(&pit, 3, 0x34, now);
    pit_write(&pit, 0, 11932 & 0xFF, now);
    CHECK(pit.next_tick, PIT_NEVER); // half a count isn't enough
    pit_write(&pit, 0, 11932 >> 8, now);
    CHECK(pit_take_tick(&pit, now), false);
    CHECK(pit_take_tick(&pit, now + 9999999), false); // almost 10 milliseconds
    CHECK(pit_take_tick(&pit, now + 10001000), true);
    CHECK(pit_take_tick(&pit, now + 10001000), false); // only once

    // A minute late: no tick is lost, and they don't drift.
    // 11932 counts are a bit more than 10 ms, so a minute has 5999 ticks, not 6000.
    int ticks = 1;
    while (pit_take_tick(&pit, now + 60 * second)) ticks++;
    CHECK(ticks, 5999);
    CHECK(pit.next_tick - now, 6000ull * 11932 * second / 1193182);

    pit_forget_late_ticks(&pit, now + 90 * second);
    CHECK(pit_take_tick(&pit, now + 90 * second), false);
    CHECK(pit_take_tick(&pit, now + 91 * second), true);

    // A count of 0 means 65536, which is the slowest: 18.2 ticks per second.
    pit_write(&pit, 3, 0x36, 0);
    CHECK(pit.next_tick, PIT_NEVER);
    pit_write(&pit, 0, 0, 0);
    pit_write(&pit, 0, 0, 0);
    CHECK(pit.next_tick, 54925401);

    pit_write(&pit, 3, 0xB6, 0); // this is for another counter
    CHECK(pit.next_tick, 54925401);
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
    test_serial();
    test_serial_input();
    test_pic();
    test_second_pic();
    test_pit();
    test_boot();
    test_linux();

    if (failures) {
        printf("FAILED  vm: %d of %d checks\n", failures, checks);
        return 1;
    }
    printf("ok      vm parts: %d checks\n", checks);
    return 0;
}
