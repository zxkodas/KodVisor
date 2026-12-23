// Tests the LAPIC without a hypervisor. test.ps1 also starts a UEFI, which uses it all the time.
#include "lapic.h"
#include "tests.h"

#define TIMER_LINE LAPIC_LINES
#define PIC_LINE (LAPIC_LINES + LAPIC_LINE_PIC * 0x10)
#define OFF 0x10000
#define REPEAT 0x20000

static Lapic lapic;

static void turn_on(void)
{
    lapic_init(&lapic);
    lapic_write(&lapic, LAPIC_SWITCH, 0x1FF, 0);
}

static void send(uint8_t vector) // to itself
{
    lapic_write(&lapic, LAPIC_MESSAGE, 0x40000 | vector, 0);
}

static void test_order(void)
{
    turn_on();
    CHECK(lapic_has_interrupt(&lapic), false);
    send(0x31);
    send(0x52);
    CHECK(lapic_read(&lapic, LAPIC_WAITING + 0x10, 0), 1u << 0x11); // vectors 0x20 to 0x3F
    CHECK(lapic_has_interrupt(&lapic), true);
    CHECK(lapic_take_interrupt(&lapic), 0x52); // the more important one first
    CHECK(lapic_read(&lapic, LAPIC_WORKING + 0x20, 0), 1u << 0x12);
    CHECK(lapic_read(&lapic, LAPIC_LEVEL, 0), 0x50);
    CHECK(lapic_has_interrupt(&lapic), false); // 0x31 waits until this work is done
    send(0x5F);
    CHECK(lapic_has_interrupt(&lapic), false); // as important as the work, so it waits too
    send(0x60);
    CHECK(lapic_has_interrupt(&lapic), true);
    CHECK(lapic_take_interrupt(&lapic), 0x60); // an interrupt in an interrupt
    lapic_write(&lapic, LAPIC_DONE, 0, 0);
    CHECK(lapic_has_interrupt(&lapic), false);
    lapic_write(&lapic, LAPIC_DONE, 0, 0);
    CHECK(lapic_take_interrupt(&lapic), 0x5F);
    lapic_write(&lapic, LAPIC_DONE, 0, 0);
    lapic_write(&lapic, LAPIC_PRIORITY, 0x30, 0); // only what is above 0x3F
    CHECK(lapic_has_interrupt(&lapic), false);
    lapic_write(&lapic, LAPIC_PRIORITY, 0x20, 0);
    CHECK(lapic_take_interrupt(&lapic), 0x31);
    lapic_write(&lapic, LAPIC_DONE, 0, 0);
    lapic_write(&lapic, LAPIC_DONE, 0, 0); // once too often does nothing
    CHECK(lapic_has_interrupt(&lapic), false);
}

static void test_messages(void)
{
    turn_on();
    lapic_write(&lapic, LAPIC_MESSAGE, 0xC0040, 0); // to all others
    lapic_write(&lapic, LAPIC_MESSAGE, 0x40500, 0); // "start again", which is for other CPUs
    lapic_write(&lapic, LAPIC_MESSAGE_TO, 1u << 24, 0);
    lapic_write(&lapic, LAPIC_MESSAGE, 0x41, 0); // to CPU 1
    CHECK(lapic_has_interrupt(&lapic), false);
    lapic_write(&lapic, LAPIC_GROUP, 0x01000000, 0);
    lapic_write(&lapic, LAPIC_MESSAGE, 0x842, 0); // to group 1
    CHECK(lapic_take_interrupt(&lapic), 0x42);
    lapic_write(&lapic, LAPIC_MESSAGE_TO, 0, 0);
    lapic_write(&lapic, LAPIC_MESSAGE, 0x1053, 0);
    CHECK(lapic_take_interrupt(&lapic), 0x53);
    CHECK(lapic_read(&lapic, LAPIC_MESSAGE, 0), 0x53); // it has arrived
}

static void test_timer(void)
{
    turn_on();
    CHECK(lapic_next_tick(&lapic), LAPIC_NEVER);
    lapic_write(&lapic, TIMER_LINE, 0x40, 0);
    lapic_write(&lapic, LAPIC_DIVIDE, 0xB, 0); // counts each nanosecond
    lapic_write(&lapic, LAPIC_START, 1000, 5000);
    CHECK(lapic_next_tick(&lapic), 6000);
    CHECK(lapic_read(&lapic, LAPIC_COUNT, 5400), 600);
    lapic_update(&lapic, 5999);
    CHECK(lapic_has_interrupt(&lapic), false);
    lapic_update(&lapic, 6010);
    CHECK(lapic_take_interrupt(&lapic), 0x40);
    CHECK(lapic_next_tick(&lapic), LAPIC_NEVER); // only once
    CHECK(lapic_read(&lapic, LAPIC_COUNT, 7000), 0);
    lapic_write(&lapic, LAPIC_DONE, 0, 0);

    lapic_write(&lapic, TIMER_LINE, REPEAT | 0x40, 0);
    lapic_write(&lapic, LAPIC_DIVIDE, 3, 0); // 16 times slower
    lapic_write(&lapic, LAPIC_START, 100, 10000);
    CHECK(lapic_next_tick(&lapic), 11600);
    lapic_update(&lapic, 11700); // a bit late, but the next one is on time
    CHECK(lapic_take_interrupt(&lapic), 0x40);
    CHECK(lapic_next_tick(&lapic), 13200);
    CHECK(lapic_read(&lapic, LAPIC_COUNT, 11760), 90);
    lapic_update(&lapic, 10000 + 1600 * 5 + 1); // two were lost
    CHECK(lapic_next_tick(&lapic), 10000 + 1600 * 6);
    lapic_write(&lapic, TIMER_LINE, OFF | 0x40, 0);
    CHECK(lapic_next_tick(&lapic), LAPIC_NEVER);
    lapic_write(&lapic, LAPIC_START, 0, 0);
    CHECK(lapic_read(&lapic, LAPIC_COUNT, 50), 0);
}

static void test_switch(void)
{
    lapic_init(&lapic);
    CHECK(lapic_lets_pic_through(&lapic), true); // an old system doesn't notice the LAPIC
    send(0x40);
    CHECK(lapic_has_interrupt(&lapic), false); // it's off
    lapic_write(&lapic, LAPIC_SWITCH, 0x1FF, 0);
    CHECK(lapic_lets_pic_through(&lapic), true);
    lapic_write(&lapic, PIC_LINE, 0x10700, 0);
    CHECK(lapic_lets_pic_through(&lapic), false);
    lapic_write(&lapic, PIC_LINE, 0x700, 0);
    CHECK(lapic_lets_pic_through(&lapic), true);
    lapic_write(&lapic, LAPIC_SWITCH, 0xFF, 0); // turning it off turns all lines off
    CHECK(lapic_lets_pic_through(&lapic), false);
    lapic_write(&lapic, PIC_LINE, 0x700, 0); // and they stay off
    CHECK(lapic_read(&lapic, PIC_LINE, 0), 0x10700);

    CHECK(lapic_read(&lapic, LAPIC_ID, 0), 0);
    CHECK(lapic_read(&lapic, LAPIC_VERSION, 0), 0x50014);
    lapic_write(&lapic, LAPIC_VERSION, 7, 0);
    CHECK(lapic_read(&lapic, LAPIC_VERSION, 0), 0x50014);
}

void test_lapic(void)
{
    test_order();
    test_messages();
    test_timer();
    test_switch();
}
