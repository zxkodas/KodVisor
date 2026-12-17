// Text in and out, through the serial port.
#ifndef TERMINAL_H
#define TERMINAL_H

#include <stdint.h>

// Starts to listen to the keyboard. Interrupts must be set up first. Printing works
// without this.
void terminal_start(void);

void print_char(char c);
void print(const char *text);
void print_number(uint64_t number);

// Waits until the user writes a line and presses Enter. Stores at most size - 1
// characters, and ignores the keys that don't fit.
void read_line(char *line, int size);

#endif
