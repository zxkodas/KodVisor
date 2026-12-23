// Lets C use the functions of the BIOS. They're from the time of the first PCs: a program puts
// numbers in the CPU's registers and calls one of them with the instruction "int".
#ifndef BIOS_CALLS_H
#define BIOS_CALLS_H

#include <stdint.h>

// What the registers have before the call, and what they have after it. In entry.asm.
extern struct {
    uint16_t ax, bx, cx, dx, di, bp, es, flags;
} bios_registers;

#define FLAG_ZERO 0x40 // in "flags"

// The groups of functions. "ax" says which one of the group.
#define BIOS_SCREEN 0x10
#define BIOS_SYSTEM 0x15
#define BIOS_KEYBOARD 0x16

void bios_call(int number);

// The BIOS says and takes addresses in two parts.
#define BIOS_ADDRESS(segment, offset) ((void *)((uint32_t)(segment) * 16 + (offset)))

#endif
