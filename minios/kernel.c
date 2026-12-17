// The mini OS. It runs inside the VM, with no Windows and no C library below it:
// not even printf exists here, so we write what we need.
#include <intrin.h> // __inbyte and __outbyte: the CPU instructions that talk to devices
#include <stdint.h>

#define SERIAL_DATA 0x3F8
#define SERIAL_STATUS 0x3FD
#define SERIAL_READY 0x20 // in SERIAL_STATUS: it can take another character

static void print_char(char c)
{
    while (!(__inbyte(SERIAL_STATUS) & SERIAL_READY)) {
        // wait for the last character to leave
    }
    __outbyte(SERIAL_DATA, (uint8_t)c);
}

static void print(const char *text)
{
    while (*text) print_char(*text++);
}

static void print_number(uint64_t number)
{
    // The digits come out last to first, so store them before printing.
    char digits[20];
    int count = 0;
    do {
        digits[count++] = (char)('0' + number % 10);
        number /= 10;
    } while (number > 0);
    while (count > 0) print_char(digits[--count]);
}

void kernel_main(void)
{
    print("Hello from the mini OS!\n");

    // sizeof(void *) is the size of an address: 8 bytes means 64-bit code.
    print("I run in ");
    print_number(sizeof(void *) * 8);
    print("-bit mode.\n");
}
