#include "lc3.h"

#include <string.h>

// The top 4 bits of every instruction say which operation it is.
enum {
    OP_BR = 0x0,   // branch: jump if the flags match
    OP_ADD = 0x1,
    OP_LD = 0x2,   // load from memory
    OP_ST = 0x3,   // store to memory
    OP_JSR = 0x4,  // call a function
    OP_AND = 0x5,
    OP_LDR = 0x6,  // load, address taken from a register
    OP_STR = 0x7,  // store, address taken from a register
    OP_RTI = 0x8,  // not supported
    OP_NOT = 0x9,
    OP_LDI = 0xA,  // load, address taken from memory
    OP_STI = 0xB,  // store, address taken from memory
    OP_JMP = 0xC,
    OP_RES = 0xD,  // unused
    OP_LEA = 0xE,  // load an address
    OP_TRAP = 0xF  // ask the system for something, like printing
};

enum {
    TRAP_GETC = 0x20,  // read a key
    TRAP_OUT = 0x21,   // print one character
    TRAP_PUTS = 0x22,  // print text, one character per memory cell
    TRAP_IN = 0x23,    // ask for a key and print it
    TRAP_PUTSP = 0x24, // print text, two characters per memory cell
    TRAP_HALT = 0x25
};

// These two addresses aren't memory. Reading them talks to the keyboard.
// Real PCs also control devices this way, so we'll meet it again later.
enum {
    KEYBOARD_STATUS = 0xFE00, // top bit is 1 when a key is waiting
    KEYBOARD_DATA = 0xFE02    // the key itself
};

// Widens a small signed number to 16 bits. Its top bit is the minus sign,
// so when that bit is 1 we fill everything to its left with 1s.
static uint16_t sign_extend(uint16_t value, int bits)
{
    if ((value >> (bits - 1)) & 1) {
        value |= (uint16_t)(0xFFFF << bits);
    }
    return value;
}

// Adds two 16-bit numbers. After 65535 it wraps around to 0.
static uint16_t add16(uint16_t a, uint16_t b)
{
    return (uint16_t)(a + b);
}

static uint16_t read_memory(Lc3 *vm, uint16_t address)
{
    if (address == KEYBOARD_STATUS) {
        vm->memory[KEYBOARD_STATUS] = 0;
        if (vm->console.key_waiting(vm->console.context)) {
            int key = vm->console.read_key(vm->console.context);
            if (key < 0) {
                vm->status = LC3_INPUT_CLOSED;
            } else {
                vm->memory[KEYBOARD_STATUS] = 0x8000;
                vm->memory[KEYBOARD_DATA] = (uint16_t)key;
            }
        }
    }
    return vm->memory[address];
}

static void write_memory(Lc3 *vm, uint16_t address, uint16_t value)
{
    vm->memory[address] = value;
}

// Puts a result in a register and remembers whether it was +, 0 or -.
static void set_register(Lc3 *vm, int r, uint16_t value)
{
    vm->reg[r] = value;
    if (value == 0) {
        vm->flags = FLAG_ZERO;
    } else if (value & 0x8000) {
        vm->flags = FLAG_NEGATIVE;
    } else {
        vm->flags = FLAG_POSITIVE;
    }
}

static void print_char(Lc3 *vm, uint16_t c)
{
    vm->console.write_char(vm->console.context, (char)(c & 0xFF));
}

// Reads a key into R0. Stops the machine if there are no more keys.
static bool read_key_to_r0(Lc3 *vm)
{
    int key = vm->console.read_key(vm->console.context);
    if (key < 0) {
        vm->status = LC3_INPUT_CLOSED;
        return false;
    }
    vm->reg[0] = (uint16_t)key;
    return true;
}

static void run_trap(Lc3 *vm, uint16_t number)
{
    vm->reg[7] = vm->pc; // a TRAP is a kind of call, so R7 gets the way back

    switch (number) {
    case TRAP_GETC:
        read_key_to_r0(vm);
        break;
    case TRAP_OUT:
        print_char(vm, vm->reg[0]);
        break;
    case TRAP_PUTS:
        // The count stops us from looping forever if the final 0 is missing.
        for (uint32_t i = 0; i < LC3_MEMORY_SIZE; i++) {
            uint16_t c = vm->memory[add16(vm->reg[0], (uint16_t)i)];
            if (c == 0) break;
            print_char(vm, c);
        }
        break;
    case TRAP_IN:
        for (const char *p = "Enter a character: "; *p; p++) {
            print_char(vm, (uint16_t)*p);
        }
        vm->console.flush(vm->console.context);
        if (read_key_to_r0(vm)) print_char(vm, vm->reg[0]);
        break;
    case TRAP_PUTSP:
        for (uint32_t i = 0; i < LC3_MEMORY_SIZE; i++) {
            uint16_t pair = vm->memory[add16(vm->reg[0], (uint16_t)i)];
            if ((pair & 0xFF) == 0) break;
            print_char(vm, pair & 0xFF);
            if ((pair >> 8) == 0) break;
            print_char(vm, pair >> 8);
        }
        break;
    case TRAP_HALT:
        vm->status = LC3_HALTED;
        break;
    default:
        vm->status = LC3_BAD_INSTRUCTION;
        break;
    }
    vm->console.flush(vm->console.context);
}

void lc3_init(Lc3 *vm, Lc3Console console)
{
    memset(vm, 0, sizeof(*vm));
    vm->pc = LC3_START;
    vm->flags = FLAG_ZERO;
    vm->status = LC3_RUNNING;
    vm->console = console;
}

bool lc3_load(Lc3 *vm, const uint8_t *data, size_t size)
{
    // A file is a list of 16-bit numbers. The first is the load address,
    // so a useful file has at least two. Each number is stored big half first.
    if (size < 4 || size % 2 != 0) return false;

    size_t address = (size_t)((data[0] << 8) | data[1]);
    size_t count = size / 2 - 1;
    if (count > LC3_MEMORY_SIZE - address) return false; // wouldn't fit

    for (size_t i = 0; i < count; i++) {
        const uint8_t *number = data + 2 + i * 2;
        vm->memory[address + i] = (uint16_t)((number[0] << 8) | number[1]);
    }
    return true;
}

// The heart of the machine: fetch an instruction, work out what it means, do it.
void lc3_step(Lc3 *vm)
{
    if (vm->status != LC3_RUNNING) return;

    uint16_t instr = read_memory(vm, vm->pc);
    vm->pc = add16(vm->pc, 1);

    // Cut the instruction into its parts. Each operation uses only some of them.
    int op = instr >> 12;
    int dr = (instr >> 9) & 7;  // destination register (or source, for stores)
    int sr1 = (instr >> 6) & 7; // first source register
    int sr2 = instr & 7;        // second source register
    uint16_t near_pc = add16(vm->pc, sign_extend(instr & 0x1FF, 9));
    uint16_t near_reg = add16(vm->reg[sr1], sign_extend(instr & 0x3F, 6));

    // ADD and AND take their second value from a register, or, when bit 5 is 1,
    // from the instruction itself.
    uint16_t second = (instr & 0x20) ? sign_extend(instr & 0x1F, 5) : vm->reg[sr2];

    switch (op) {
    case OP_ADD:
        set_register(vm, dr, add16(vm->reg[sr1], second));
        break;
    case OP_AND:
        set_register(vm, dr, vm->reg[sr1] & second);
        break;
    case OP_NOT:
        set_register(vm, dr, (uint16_t)~vm->reg[sr1]);
        break;
    case OP_BR:
        if (dr & vm->flags) vm->pc = near_pc; // here the dr bits say which flags to accept
        break;
    case OP_JMP:
        vm->pc = vm->reg[sr1];
        break;
    case OP_JSR: {
        uint16_t way_back = vm->pc;
        if (instr & 0x800) {
            vm->pc = add16(vm->pc, sign_extend(instr & 0x7FF, 11));
        } else {
            vm->pc = vm->reg[sr1];
        }
        vm->reg[7] = way_back;
        break;
    }
    case OP_LD:
        set_register(vm, dr, read_memory(vm, near_pc));
        break;
    case OP_LDI:
        set_register(vm, dr, read_memory(vm, read_memory(vm, near_pc)));
        break;
    case OP_LDR:
        set_register(vm, dr, read_memory(vm, near_reg));
        break;
    case OP_LEA:
        set_register(vm, dr, near_pc);
        break;
    case OP_ST:
        write_memory(vm, near_pc, vm->reg[dr]);
        break;
    case OP_STI:
        write_memory(vm, read_memory(vm, near_pc), vm->reg[dr]);
        break;
    case OP_STR:
        write_memory(vm, near_reg, vm->reg[dr]);
        break;
    case OP_TRAP:
        run_trap(vm, instr & 0xFF);
        break;
    case OP_RTI:
    case OP_RES:
    default:
        vm->status = LC3_BAD_INSTRUCTION;
        break;
    }
}
