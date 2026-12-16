// Tests every LC-3 instruction with a fake keyboard and screen.
#include "lc3.h"

#include <stdio.h>
#include <string.h>

static int checks, failures;

#define CHECK(actual, expected)                                               \
    do {                                                                      \
        unsigned a = (unsigned)(actual), e = (unsigned)(expected);            \
        checks++;                                                             \
        if (a != e) {                                                         \
            failures++;                                                       \
            printf("FAILED  tests.c:%d  %s is x%04X, expected x%04X\n",       \
                   __LINE__, #actual, a, e);                                  \
        }                                                                     \
    } while (0)

// --- Fake keyboard and screen ---

static const char *keys; // what the fake user will type
static char screen[256];
static size_t screen_length;

static int read_key(void *context)
{
    (void)context;
    return *keys ? *keys++ : -1;
}

static bool key_waiting(void *context)
{
    (void)context;
    return *keys != 0;
}

static void write_char(void *context, char c)
{
    (void)context;
    if (screen_length < sizeof(screen) - 1) {
        screen[screen_length++] = c;
        screen[screen_length] = 0;
    }
}

static void flush(void *context)
{
    (void)context;
}

static Lc3 vm;

static void reset(const char *typed)
{
    keys = typed;
    screen_length = 0;
    screen[0] = 0;
    lc3_init(&vm, (Lc3Console){NULL, read_key, key_waiting, write_char, flush});
}

// Puts one instruction at x3000 and runs it.
static void run(uint16_t instruction)
{
    vm.pc = LC3_START;
    vm.memory[LC3_START] = instruction;
    lc3_step(&vm);
}

// --- Tests ---

static void test_math(void)
{
    reset("");
    vm.reg[1] = 5;
    vm.reg[2] = 7;
    run(0x1042); // ADD R0, R1, R2
    CHECK(vm.reg[0], 12);
    CHECK(vm.flags, FLAG_POSITIVE);
    CHECK(vm.pc, 0x3001);

    run(0x107B); // ADD R0, R1, #-5
    CHECK(vm.reg[0], 0);
    CHECK(vm.flags, FLAG_ZERO);

    run(0x1070); // ADD R0, R1, #-16 (the smallest number that fits)
    CHECK(vm.reg[0], 0xFFF5);
    CHECK(vm.flags, FLAG_NEGATIVE);

    vm.reg[1] = 0xFFFF;
    run(0x1061); // ADD R0, R1, #1 wraps around to 0
    CHECK(vm.reg[0], 0);

    vm.reg[1] = 0x0F0F;
    vm.reg[2] = 0x00FF;
    run(0x5042); // AND R0, R1, R2
    CHECK(vm.reg[0], 0x000F);
    run(0x5060); // AND R0, R1, #0
    CHECK(vm.reg[0], 0);
    CHECK(vm.flags, FLAG_ZERO);
    run(0x507F); // AND R0, R1, #-1 keeps every bit
    CHECK(vm.reg[0], 0x0F0F);

    run(0x907F); // NOT R0, R1
    CHECK(vm.reg[0], 0xF0F0);
    CHECK(vm.flags, FLAG_NEGATIVE);
}

static void test_jumps(void)
{
    reset("");
    vm.flags = FLAG_ZERO;
    run(0x0405); // BRz forward 5: taken
    CHECK(vm.pc, 0x3006);
    run(0x0A05); // BRnp forward 5: not taken
    CHECK(vm.pc, 0x3001);
    run(0x0FFE); // BRnzp back 2: always taken
    CHECK(vm.pc, 0x2FFF);

    vm.reg[3] = 0x4000;
    run(0xC0C0); // JMP R3
    CHECK(vm.pc, 0x4000);

    run(0x4810); // JSR forward 16
    CHECK(vm.pc, 0x3011);
    CHECK(vm.reg[7], 0x3001);

    run(0x40C0); // JSRR R3
    CHECK(vm.pc, 0x4000);
    CHECK(vm.reg[7], 0x3001);

    vm.reg[7] = 0x5000;
    run(0x41C0); // JSRR R7 must use the old R7 before replacing it
    CHECK(vm.pc, 0x5000);
    CHECK(vm.reg[7], 0x3001);
}

static void test_memory(void)
{
    reset("");
    vm.memory[0x3003] = 0x1234;
    run(0x2002); // LD R0, forward 2
    CHECK(vm.reg[0], 0x1234);
    CHECK(vm.flags, FLAG_POSITIVE);

    vm.memory[0x3003] = 0x5000;
    vm.memory[0x5000] = 0x8001;
    run(0xA002); // LDI R0, forward 2
    CHECK(vm.reg[0], 0x8001);
    CHECK(vm.flags, FLAG_NEGATIVE);

    vm.reg[1] = 0x5001;
    run(0x607F); // LDR R0, R1, #-1
    CHECK(vm.reg[0], 0x8001);

    run(0xE002); // LEA R0, forward 2
    CHECK(vm.reg[0], 0x3003);

    vm.reg[0] = 0xBEEF;
    run(0x3004); // ST R0, forward 4
    CHECK(vm.memory[0x3005], 0xBEEF);

    vm.memory[0x3003] = 0x6000;
    run(0xB002); // STI R0, forward 2
    CHECK(vm.memory[0x6000], 0xBEEF);

    run(0x7042); // STR R0, R1, #2
    CHECK(vm.memory[0x5003], 0xBEEF);
}

static void test_traps(void)
{
    reset("ab");
    run(0xF020); // GETC
    CHECK(vm.reg[0], 'a');
    CHECK(vm.reg[7], 0x3001);
    run(0xF021); // OUT
    CHECK(strcmp(screen, "a"), 0);
    run(0xF023); // IN
    CHECK(vm.reg[0], 'b');
    CHECK(strcmp(screen, "aEnter a character: b"), 0);
    run(0xF020); // GETC with no keys left
    CHECK(vm.status, LC3_INPUT_CLOSED);

    reset("");
    vm.reg[0] = 0x4000;
    vm.memory[0x4000] = 'H';
    vm.memory[0x4001] = 'i';
    run(0xF022); // PUTS
    CHECK(strcmp(screen, "Hi"), 0);

    reset("");
    vm.reg[0] = 0x4000;
    vm.memory[0x4000] = ('i' << 8) | 'H';
    vm.memory[0x4001] = '!';
    run(0xF024); // PUTSP
    CHECK(strcmp(screen, "Hi!"), 0);

    run(0xF025); // HALT
    CHECK(vm.status, LC3_HALTED);
}

static void test_keyboard_addresses(void)
{
    reset("k");
    vm.reg[1] = 0xFE00;
    run(0x6040); // LDR R0, R1, #0 reads the keyboard status
    CHECK(vm.reg[0], 0x8000);
    run(0x6042); // LDR R0, R1, #2 reads the key
    CHECK(vm.reg[0], 'k');
    run(0x6040); // no key is waiting now
    CHECK(vm.reg[0], 0);
}

static void test_bad_input(void)
{
    reset("");
    run(0x8000); // RTI
    CHECK(vm.status, LC3_BAD_INSTRUCTION);
    reset("");
    run(0xD000); // unused operation
    CHECK(vm.status, LC3_BAD_INSTRUCTION);
    reset("");
    run(0xF0FF); // unknown trap
    CHECK(vm.status, LC3_BAD_INSTRUCTION);

    const uint8_t good[] = {0x40, 0x00, 0x12, 0x34};
    const uint8_t odd[] = {0x40, 0x00, 0x12};
    const uint8_t last_cell[] = {0xFF, 0xFF, 0xAB, 0xCD};
    const uint8_t too_long[] = {0xFF, 0xFF, 0xAB, 0xCD, 0x00, 0x01};
    reset("");
    CHECK(lc3_load(&vm, good, sizeof(good)), true);
    CHECK(vm.memory[0x4000], 0x1234);
    CHECK(lc3_load(&vm, odd, sizeof(odd)), false);
    CHECK(lc3_load(&vm, good, 0), false);
    CHECK(lc3_load(&vm, last_cell, sizeof(last_cell)), true);
    CHECK(vm.memory[0xFFFF], 0xABCD);
    CHECK(lc3_load(&vm, too_long, sizeof(too_long)), false);
}

int main(void)
{
    test_math();
    test_jumps();
    test_memory();
    test_traps();
    test_keyboard_addresses();
    test_bad_input();
    printf("%s  %d checks, %d failed\n", failures ? "FAILED" : "ok    ", checks, failures);
    return failures ? 1 : 0;
}
