// The LC-3: a small teaching computer, simulated in software.
// This file lists what the machine has. lc3.c says what it does.
#ifndef LC3_H
#define LC3_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LC3_MEMORY_SIZE 65536 // every address a 16-bit number can hold
#define LC3_START 0x3000      // programs start at this address

// The result of the last calculation: positive, zero or negative.
// Branch instructions look at this to decide whether to jump.
enum { FLAG_POSITIVE = 1, FLAG_ZERO = 2, FLAG_NEGATIVE = 4 };

typedef enum {
    LC3_RUNNING,
    LC3_HALTED,         // the program asked to stop
    LC3_INPUT_CLOSED,   // the program wanted a key, but there are no more
    LC3_BAD_INSTRUCTION // the program contains something the LC-3 can't do
} Lc3Status;

// The machine doesn't know about Windows. It uses these functions to reach
// the outside world, so the tests can plug in a fake keyboard and screen.
typedef struct {
    void *context;                      // passed to every function below
    int (*read_key)(void *context);     // waits for a key; -1 means no more keys
    bool (*key_waiting)(void *context); // has a key been pressed?
    void (*write_char)(void *context, char c);
    void (*flush)(void *context);       // make the printed text visible now
} Lc3Console;

typedef struct {
    uint16_t memory[LC3_MEMORY_SIZE];
    uint16_t reg[8]; // R0 to R7: the CPU's own tiny, fast storage
    uint16_t pc;     // program counter: address of the next instruction
    uint16_t flags;  // one of the FLAG_ values
    Lc3Status status;
    Lc3Console console;
} Lc3;

void lc3_init(Lc3 *vm, Lc3Console console);

// Copies a program file's contents into memory. False if it isn't valid.
bool lc3_load(Lc3 *vm, const uint8_t *data, size_t size);

// Runs one instruction.
void lc3_step(Lc3 *vm);

#endif
