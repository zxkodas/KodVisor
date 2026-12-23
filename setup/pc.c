#include "pc.h"

#include <intrin.h>

// The clock's chip: write a position to the first port, and use it in the second.
#define RTC_POSITION_PORT 0x70
#define RTC_DATA_PORT 0x71
#define RTC_BINARY 0x04 // in RTC_STATUS_B: normal numbers. Otherwise each half is one digit
enum {
    RTC_SECOND = 0, RTC_MINUTE = 2, RTC_HOUR = 4, RTC_DAY = 7, RTC_MONTH = 8, RTC_YEAR = 9,
    RTC_STATUS_B = 0x0B, RTC_CENTURY = 0x32
};

#define KEYBOARD_PORT 0x64 // the keyboard's chip can also restart the PC, for historical reasons
#define RESTART 0xFE

// The ports of a drive, counted from the first one of its cable.
enum { DISK_DATA = 0, DISK_MIDDLE = 4, DISK_HIGH = 5, DISK_SELECT = 6, DISK_COMMAND = 7 };
#define DISK_CONTROL 0x206
#define DISK_CALLS 0x08    // in DISK_CONTROL, as SeaBIOS leaves it
#define DISK_NO_CALLS 0x0A // without interrupts, because we wait for the answer ourselves
#define IDENTIFY 0xEC      // "who are you?"
#define DISK_BUSY 0x80
#define DISK_HAS_DATA 0x08
#define ANSWER_WORDS 256

// The settings device, as in vm/settings.c. It has a list of files, and a floppy disk is one.
#define SETTINGS_NUMBER_PORT 0x510
#define SETTINGS_DATA_PORT 0x511
#define SETTINGS_LIST 0x19
#define ENTRY_SIZE 64
#define ENTRY_NUMBER 4 // where these are in an entry
#define ENTRY_NAME 8

uint8_t pc_load(int position)
{
    __outbyte(RTC_POSITION_PORT, (uint8_t)position);
    return __inbyte(RTC_DATA_PORT);
}

void pc_save(int position, uint8_t value)
{
    __outbyte(RTC_POSITION_PORT, (uint8_t)position);
    __outbyte(RTC_DATA_PORT, value);
}

static int load_number(int position)
{
    int value = pc_load(position);
    return pc_load(RTC_STATUS_B) & RTC_BINARY ? value : (value >> 4) * 10 + (value & 15);
}

void pc_read_clock(Clock *clock)
{
    // The time may change while we read it: at 10:59:59, we could get 10:00:00. So read again if
    // another second has started.
    do {
        clock->second = load_number(RTC_SECOND);
        clock->minute = load_number(RTC_MINUTE);
        clock->hour = load_number(RTC_HOUR);
        clock->day = load_number(RTC_DAY);
        clock->month = load_number(RTC_MONTH);
        clock->year = load_number(RTC_CENTURY) * 100 + load_number(RTC_YEAR);
    } while (clock->second != load_number(RTC_SECOND));
}

// Asks the drive on this cable who it is. The BIOS knows it too, but it only offers its functions
// for disks after our program has ended.
static Drive find_drive(uint16_t port, uint32_t *size)
{
    Drive drive = NO_DRIVE;
    __outbyte(port + DISK_CONTROL, DISK_NO_CALLS);
    __outbyte(port + DISK_SELECT, 0xA0); // the first drive of the cable
    __outbyte(port + DISK_COMMAND, IDENTIFY);
    uint8_t status = __inbyte(port + DISK_COMMAND);
    // Without a drive, nobody answers, and all bits are 0 or 1. A real one is never busy for long.
    for (int i = 0; i < 100000 && status != 0xFF && status & DISK_BUSY; i++) {
        status = __inbyte(port + DISK_COMMAND);
    }
    if (status == 0xFF || status == 0) {
        drive = NO_DRIVE;
    } else if (status & DISK_HAS_DATA) {
        static uint16_t answer[ANSWER_WORDS];
        for (int i = 0; i < ANSWER_WORDS; i++) answer[i] = __inword(port + DISK_DATA);
        // How many sectors of 512 bytes it has, in three parts. 2048 of them are 1 MB.
        *size = (answer[100] | (uint32_t)answer[101] << 16) >> 11 | (uint32_t)answer[102] << 21;
        if (!*size) *size = (answer[60] | (uint32_t)answer[61] << 16) >> 11; // an older place
        drive = HARD_DISK;
    } else if (__inbyte(port + DISK_MIDDLE) == 0x14 && __inbyte(port + DISK_HIGH) == 0xEB) {
        drive = CD; // it refuses this question, but leaves these two numbers
    }
    __outbyte(port + DISK_CONTROL, DISK_CALLS);
    return drive;
}

// Looks for a file whose name starts like this. Returns its number, or 0.
static uint16_t find_file(const char *wanted)
{
    uint16_t found = 0;
    __outword(SETTINGS_NUMBER_PORT, SETTINGS_LIST);
    uint32_t count = 0; // the highest byte comes first
    for (int i = 0; i < 4; i++) count = count << 8 | __inbyte(SETTINGS_DATA_PORT);
    for (uint32_t file = 0; file < count; file++) {
        uint8_t entry[ENTRY_SIZE]; // it ends with a 0
        for (int i = 0; i < ENTRY_SIZE; i++) entry[i] = __inbyte(SETTINGS_DATA_PORT);
        int same = 0;
        while (wanted[same] && entry[ENTRY_NAME + same] == (uint8_t)wanted[same]) same++;
        if (!wanted[same]) found = (uint16_t)(entry[ENTRY_NUMBER] << 8 | entry[ENTRY_NUMBER + 1]);
    }
    return found;
}

uint32_t pc_memory(void)
{
    // The BIOS also has a function for this, but it leaves out 16 MB. So we read what it reads:
    // the memory map. bios.c in "vm" writes it, with one piece: an address and a size.
    uint16_t file = find_file("etc/e820");
    if (!file) return 0;
    __outword(SETTINGS_NUMBER_PORT, file);
    uint32_t size = 0; // the lowest byte comes first here. 2 GB, our limit, fit in 32 bits
    for (int i = 0; i < 12; i++) {
        uint32_t byte = __inbyte(SETTINGS_DATA_PORT);
        if (i >= 8) size |= byte << 8 * (i - 8);
    }
    return size >> 20;
}

void pc_find_drives(Drives *drives)
{
    static const uint16_t ports[CABLES] = {0x1F0, 0x170};
    for (int i = 0; i < CABLES; i++) {
        drives->cables[i] = find_drive(ports[i], &drives->sizes[i]);
        drives->has[drives->cables[i]] = true;
    }
    drives->has[FLOPPY] = find_file("floppyimg/") != 0;
}

void pc_restart(void)
{
    for (;;) __outbyte(KEYBOARD_PORT, RESTART);
}
