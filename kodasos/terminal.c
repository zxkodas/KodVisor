#include "terminal.h"

#include "interrupts.h"

#include <intrin.h> // __inbyte and __outbyte: the CPU instructions that talk to devices
#include <stdbool.h>

#define SERIAL_DATA 0x3F8
#define SERIAL_INTERRUPTS 0x3F9
#define SERIAL_STATUS 0x3FD
#define SERIAL_HAS_INPUT 0x01 // in SERIAL_STATUS: a character arrived
#define SERIAL_READY 0x20     // in SERIAL_STATUS: it can take another character

#define BACKSPACE '\b'
#define DELETE 127 // some terminals send this one for Backspace
#define ESCAPE 27  // arrows and other special keys send Escape, "[" and a code

// Keys that arrived while nobody was reading. The oldest is at first_key. After the
// last place comes the first one again, so nothing has to move. This is called a ring
// buffer.
#define MAX_KEYS 16
static volatile char keys[MAX_KEYS];
static volatile int first_key, key_count;

void key_interrupt(void); // in entry.asm. It calls key_arrived

// If the buffer is full, the key stays in the serial port, and the ones after it wait
// outside. Call this with interrupts disabled, because it changes the buffer.
static void collect_keys(void)
{
    while (key_count < MAX_KEYS && (__inbyte(SERIAL_STATUS) & SERIAL_HAS_INPUT)) {
        keys[(first_key + key_count) % MAX_KEYS] = (char)__inbyte(SERIAL_DATA);
        key_count++;
    }
}

void key_arrived(void)
{
    collect_keys();
    interrupts_done();
}

void terminal_start(void)
{
    interrupts_listen(IRQ_SERIAL, key_interrupt);
    __outbyte(SERIAL_INTERRUPTS, 1); // interrupt when a character arrives
}

static char read_key(void)
{
    _disable();
    while (key_count == 0) {
        sleep_until_interrupt();
        _disable();
    }
    char key = keys[first_key];
    first_key = (first_key + 1) % MAX_KEYS;
    key_count--;
    collect_keys(); // there is room now, and a key may have been waiting for it
    _enable();
    return key;
}

void print_char(char c)
{
    while (!(__inbyte(SERIAL_STATUS) & SERIAL_READY)) {
        // wait for the last character to leave
    }
    __outbyte(SERIAL_DATA, (uint8_t)c);
}

void print(const char *text)
{
    while (*text) print_char(*text++);
}

void print_number(uint64_t number)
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

void read_line(char *line, int size)
{
    // A keyboard sends \r for Enter. Text from Windows programs has \r\n, and that
    // is one Enter, not two.
    static bool after_return;
    enum { NO_CODE, AFTER_ESCAPE, IN_CODE } state = NO_CODE;
    int length = 0;
    for (;;) {
        char key = read_key();
        bool second_half = key == '\n' && after_return;
        after_return = key == '\r';
        if (second_half) continue;

        // We have no use for special keys yet, so skip their codes. Those end in a letter
        // or in ~, and only have numbers before that.
        if (key == ESCAPE) {
            state = AFTER_ESCAPE;
            continue;
        }
        if (state == AFTER_ESCAPE && key == '[') {
            state = IN_CODE;
            continue;
        }
        bool in_code = state == IN_CODE;
        if (!in_code || key >= '@') state = NO_CODE;
        if (in_code) continue;

        if (key == '\r' || key == '\n') break;
        if (key == BACKSPACE || key == DELETE) {
            if (length == 0) continue;
            length--;
            print("\b \b"); // go back, cover the character with a space, go back again
        } else if ((uint8_t)key >= ' ' && length < size - 1) {
            line[length++] = key;
            print_char(key); // nobody else shows what the user types
        }
    }
    line[length] = 0;
    print_char('\n');
}
