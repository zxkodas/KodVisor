// Tests each device alone. The tests invent the time and play the part of the guest.
#include "devices.h"
#include "tests.h"

#include <string.h>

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
    CHECK(pit_next_tick(&pit), PIT_NEVER); // half a count isn't enough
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
    CHECK(pit_next_tick(&pit) - now, 6000ull * 11932 * second / 1193182);

    pit_forget_late_ticks(&pit, now + 90 * second);
    CHECK(pit_take_tick(&pit, now + 90 * second), false);
    CHECK(pit_take_tick(&pit, now + 91 * second), true);

    // A count of 0 means 65536, which is the slowest: 18.2 ticks per second.
    pit_write(&pit, 3, 0x36, 0);
    CHECK(pit_next_tick(&pit), PIT_NEVER);
    pit_write(&pit, 0, 0, 0);
    pit_write(&pit, 0, 0, 0);
    CHECK(pit_next_tick(&pit), 54925401);

    pit_write(&pit, 3, 0xB6, 0); // this is for another counter
    CHECK(pit_next_tick(&pit), 54925401);
}


// What Linux does to find out which chip it has.
static void test_serial_identity(void)
{
    Serial serial;
    serial_init(&serial, NULL, write_char);
    serial_write(&serial, 1, 0xFF);
    CHECK(serial_read(&serial, 1), 0x0F); // only 4 interrupts exist
    serial_write(&serial, 1, 0);
    CHECK(serial_read(&serial, 2), 0x01); // no buffers yet, and no reason to call
    serial_write(&serial, 2, 0x01);
    CHECK(serial_read(&serial, 2), 0xC1); // a 16550A
    serial_write(&serial, 7, 0x5A);
    CHECK(serial_read(&serial, 7), 0x5A);

    serial_write(&serial, 3, 0x83); // the speed, which isn't mixed with the interrupts
    serial_write(&serial, 0, 12);
    serial_write(&serial, 1, 1);
    CHECK(serial_read(&serial, 0), 12);
    CHECK(serial_read(&serial, 1), 1);
    serial_write(&serial, 3, 0x03);
    CHECK(serial_read(&serial, 1), 0);

    CHECK(serial_read(&serial, 6), 0xB0); // somebody is listening
    serial_write(&serial, 4, 0x1A);       // the test mode
    CHECK(serial_read(&serial, 4), 0x1A);
    CHECK(serial_read(&serial, 6), 0x90);
    size_t printed = screen_length;
    serial_write(&serial, 0, 'L');
    CHECK(screen_length, printed);
    CHECK(serial_read(&serial, 0), 'L');
}

static void test_serial_reasons(void)
{
    Serial serial;
    serial_init(&serial, NULL, write_char);
    serial_write(&serial, 1, 2); // call when ready to send, and it's ready now
    CHECK(serial_take_call(&serial), true);
    CHECK(serial_read(&serial, 2), 0x02);
    CHECK(serial_read(&serial, 2), 0x01); // reading the reason was the answer
    CHECK(serial_take_call(&serial), false);
    serial_write(&serial, 0, '1');
    CHECK(serial_take_call(&serial), true); // ready for another one

    serial_write(&serial, 1, 3);
    serial_receive(&serial, 'x');
    CHECK(serial_read(&serial, 2), 0x04); // input is more important
    CHECK(serial_read(&serial, 2), 0x04); // and stays until the guest reads it
    serial_read(&serial, 0);
    CHECK(serial_read(&serial, 2), 0x02);

    serial_write(&serial, 1, 0);
    serial_write(&serial, 1, 2); // asking again calls again
    CHECK(serial_take_call(&serial), true);
    serial_write(&serial, 1, 0);

    serial_write(&serial, 1, 1);
    serial_receive(&serial, 'y');
    serial_write(&serial, 2, 0x03); // throw away the input
    CHECK(serial_can_receive(&serial), true);
    CHECK(serial_take_call(&serial), false);
}

// The PC was busy, so three ticks are late. They all come, but the guest can work in between.
static void test_pit_late_ticks(void)
{
    const uint64_t ms = 1000000, period = 54925401; // 65536 counts, as DOS has it
    Pit pit;
    pit_init(&pit);
    pit_write(&pit, 3, 0x34, 0);
    pit_write(&pit, 0, 0, 0);
    pit_write(&pit, 0, 0, 0);
    CHECK(pit_take_tick(&pit, period - 1), false);
    CHECK(pit_take_tick(&pit, 4 * period), true);
    uint64_t now = 4 * period + ms; // the guest is done with the first one after 1 ms
    pit_hold_ticks(&pit, now);
    CHECK(pit_take_tick(&pit, now), false);
    CHECK(pit_next_tick(&pit), now + period / 4);
    CHECK(pit_take_tick(&pit, now + period / 4), true);
    now += period / 4;
    CHECK(pit_take_tick(&pit, now), true); // nobody held this one
    pit_hold_ticks(&pit, now);
    CHECK(pit_next_tick(&pit) > 4 * period, true); // the next one is on time again
    CHECK(pit_take_tick(&pit, 5 * period), true);
}

static void test_pit_once(void)
{
    Pit pit;
    pit_init(&pit);
    pit_write(&pit, 3, 0x38, 0); // once, and the count comes in two bytes
    pit_write(&pit, 0, 1000 & 0xFF, 0);
    pit_write(&pit, 0, 1000 >> 8, 0);
    CHECK(pit_take_tick(&pit, 838000), false);
    pit_forget_late_ticks(&pit, 900000); // the guest waits for it, so it isn't forgotten
    CHECK(pit_take_tick(&pit, 900000), true);
    CHECK(pit_next_tick(&pit), PIT_NEVER);
    CHECK(pit_take_tick(&pit, 900000000), false);

    pit_write(&pit, 0, 1000 & 0xFF, 1000000); // a new count starts it again
    pit_write(&pit, 0, 1000 >> 8, 1000000);
    CHECK(pit_next_tick(&pit), 1838095);
}

static uint16_t read_count(Pit *pit, uint16_t counter, uint64_t now)
{
    uint8_t low = pit_read(pit, counter, now);
    return (uint16_t)(pit_read(pit, counter, now) << 8 | low);
}

static void test_pit_reading(void)
{
    Pit pit;
    pit_init(&pit);
    pit_write(&pit, 3, 0x34, 0); // repeat
    pit_write(&pit, 0, 1000 & 0xFF, 0);
    pit_write(&pit, 0, 1000 >> 8, 0);
    CHECK(read_count(&pit, 0, 0), 1000);
    CHECK(read_count(&pit, 0, 419100), 500);
    CHECK(read_count(&pit, 0, 838095 + 419100), 500); // nobody took the tick
    pit_write(&pit, 3, 0x00, 419100);                 // freeze the count
    pit_write(&pit, 3, 0x00, 500000);                 // the second time changes nothing
    CHECK(read_count(&pit, 0, 600000), 500);
    CHECK(read_count(&pit, 0, 0), 1000); // only for one read

    pit_write(&pit, 3, 0x36, 0); // this mode counts two by two
    pit_write(&pit, 0, 1000 & 0xFF, 0);
    pit_write(&pit, 0, 1000 >> 8, 0);
    CHECK(read_count(&pit, 0, 0), 1000);
    CHECK(read_count(&pit, 0, 209600), 500);
    CHECK(read_count(&pit, 0, 628600), 500);
}

// Linux measures the CPU's speed like this.
static void test_pit_counter_2(void)
{
    Pit pit;
    pit_init(&pit);
    pit_write(&pit, 3, 0xB0, 0); // once
    CHECK(pit_read_control(&pit, 0) & 0x23, 0);
    pit_write(&pit, 2, 1000 & 0xFF, 0);
    pit_write(&pit, 2, 1000 >> 8, 0);
    CHECK(read_count(&pit, 2, 500000), 1000); // its gate is closed, so it doesn't count

    const uint64_t now = 1000000;
    pit_write_control(&pit, 1, now);
    CHECK(read_count(&pit, 2, now + 419100), 500);
    CHECK(pit_read_control(&pit, now + 838000) & 0x23, 0x01);
    CHECK(pit_read_control(&pit, now + 838100) & 0x23, 0x21); // the time is over
    CHECK(read_count(&pit, 2, now + 838095), 0);
    CHECK(read_count(&pit, 2, now + 839000), 0xFFFF); // it goes on after 0
    CHECK(pit_take_tick(&pit, now + 900000), false);  // and doesn't interrupt

    pit_write(&pit, 2, 1000 & 0xFF, now);
    pit_write(&pit, 2, 1000 >> 8, now);
    pit_write_control(&pit, 0, now + 419100); // a pause in the middle
    pit_write_control(&pit, 3, now + 9000000);
    CHECK(read_count(&pit, 2, now + 9000000), 500);
    CHECK(pit_read_control(&pit, now + 9000000) & 0x23, 0x03);

    pit_write(&pit, 3, 0xB6, 0); // a sound: the output is on half of the time
    pit_write(&pit, 2, 1000 & 0xFF, 0);
    pit_write(&pit, 2, 1000 >> 8, 0);
    CHECK(pit_read_control(&pit, 200000) & 0x20, 0x20);
    CHECK(pit_read_control(&pit, 600000) & 0x20, 0);
    CHECK(pit_read_control(&pit, 838095 + 200000) & 0x20, 0x20);
}

static uint8_t read_rtc(Rtc *rtc, uint8_t position, uint64_t now)
{
    rtc_write(rtc, 0, position);
    return rtc_read(rtc, 1, now);
}

static void test_rtc(void)
{
    const uint64_t second = 1000000000;
    const uint64_t now = 1798761599 * second; // Thursday, 31 December 2026, 23:59:59
    Rtc rtc;
    rtc_init(&rtc);
    CHECK(read_rtc(&rtc, 0x00, now), 0x59);
    CHECK(read_rtc(&rtc, 0x02, now), 0x59);
    CHECK(read_rtc(&rtc, 0x04, now), 0x23);
    CHECK(read_rtc(&rtc, 0x06, now), 5);
    CHECK(read_rtc(&rtc, 0x07, now), 0x31);
    CHECK(read_rtc(&rtc, 0x08, now), 0x12);
    CHECK(read_rtc(&rtc, 0x89, now), 0x26); // bit 7 of the position isn't for us
    CHECK(read_rtc(&rtc, 0x32, now), 0x20);
    CHECK(read_rtc(&rtc, 0x09, now + second), 0x27);
    CHECK(read_rtc(&rtc, 0x0D, now), 0x80);

    CHECK(read_rtc(&rtc, 0x0A, now), 0x26);
    CHECK(read_rtc(&rtc, 0x0A, now + second - 1000), 0xA6); // about to change

    rtc_write(&rtc, 0, 0x0B);
    rtc_write(&rtc, 1, 0x04); // normal numbers, and 12 hours
    CHECK(read_rtc(&rtc, 0x02, now), 59);
    CHECK(read_rtc(&rtc, 0x04, now), 0x80 | 11);
    CHECK(read_rtc(&rtc, 0x04, now + second), 12); // midnight

    rtc_write(&rtc, 0, 0x40); // the memory
    rtc_write(&rtc, 1, 0xAB);
    CHECK(read_rtc(&rtc, 0x40, now), 0xAB);
}

// ReactOS turns the periodic interrupt on at 1024 Hz, and counts the calls.
static void test_rtc_periodic(void)
{
    const uint64_t ms = 1000000, period = 976562; // 1/1024 of a second, in nanoseconds
    Rtc rtc;
    rtc_init(&rtc);
    CHECK(rtc_next_tick(&rtc), PIT_NEVER); // off at first
    CHECK(rtc_take_tick(&rtc, 0), false);
    rtc_write(&rtc, 0, 0x0B);
    rtc_write(&rtc, 1, 0x42); // on, with 24 hours
    CHECK(rtc_take_tick(&rtc, 10 * ms), false); // this plans the first one
    CHECK(rtc_next_tick(&rtc), 10 * ms + period);
    CHECK(rtc_take_tick(&rtc, 10 * ms + period - 1), false);
    CHECK(rtc_take_tick(&rtc, 11 * ms), true);
    CHECK(rtc_take_tick(&rtc, 12 * ms), false); // nobody read the reasons, so no new call
    CHECK(read_rtc(&rtc, 0x0C, 0), 0xC0);       // a call, for the periodic interrupt
    CHECK(read_rtc(&rtc, 0x0C, 0), 0);          // reading cleared them
    CHECK(rtc_take_tick(&rtc, 13 * ms), true);
    read_rtc(&rtc, 0x0C, 0);
    CHECK(rtc_take_tick(&rtc, 1000 * ms), true); // after a long pause, only one call
    read_rtc(&rtc, 0x0C, 0);
    CHECK(rtc_take_tick(&rtc, 1000 * ms + 1), false);

    rtc_write(&rtc, 0, 0x0A);
    rtc_write(&rtc, 1, 0x2F); // rate 15: 2 Hz
    CHECK(rtc_take_tick(&rtc, 0), false);
    CHECK(rtc_next_tick(&rtc), 500 * ms);
    rtc_restart(&rtc); // turns it off, and keeps the rest
    CHECK(rtc_next_tick(&rtc), PIT_NEVER);
    CHECK(read_rtc(&rtc, 0x0B, 0), 0x02);
}

void test_devices(void)
{
    test_serial();
    test_serial_input();
    test_serial_identity();
    test_serial_reasons();
    test_pic();
    test_second_pic();
    test_pit();
    test_pit_late_ticks();
    test_pit_once();
    test_pit_reading();
    test_pit_counter_2();
    test_rtc();
    test_rtc_periodic();
}
