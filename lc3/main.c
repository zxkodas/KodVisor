// Connects the LC-3 to a real Windows keyboard and console, then runs a program.
#include "lc3.h"

#include <conio.h>
#include <io.h>
#include <stdio.h>
#include <windows.h>

#define CTRL_C 3

// False when the input comes from a file or another program.
static bool real_keyboard;

static int read_key(void *context)
{
    (void)context;
    if (!real_keyboard) {
        int c = getchar();
        return c == EOF ? -1 : c;
    }

    int c = _getch();
    if (c == CTRL_C) return -1; // let the user quit
    if (c == 0 || c == 0xE0) {  // arrows and F-keys send two codes
        _getch();
        return 0;
    }
    return c == '\r' ? '\n' : c; // the LC-3 expects Enter as a new line
}

static bool key_waiting(void *context)
{
    (void)context;
    if (!real_keyboard) return true;
    if (_kbhit()) return true;
    Sleep(1); // programs ask this over and over, so rest to keep the CPU cool
    return false;
}

static void write_char(void *context, char c)
{
    (void)context;
    putchar(c);
}

static void flush(void *context)
{
    (void)context;
    fflush(stdout);
}

static bool load_file(Lc3 *vm, const char *path)
{
    // The biggest valid file: a load address plus a full memory.
    static uint8_t data[2 + LC3_MEMORY_SIZE * 2];

    FILE *file = fopen(path, "rb");
    if (!file) {
        printf("Can't open %s\n", path);
        return false;
    }
    size_t size = fread(data, 1, sizeof(data), file);
    bool complete = !ferror(file) && fgetc(file) == EOF;
    fclose(file);

    if (!complete || !lc3_load(vm, data, size)) {
        printf("%s is not a valid LC-3 program\n", path);
        return false;
    }
    return true;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        printf("Usage: lc3 program.obj\n");
        return 2;
    }

    static Lc3 vm; // static because it's too big to be comfortable on the stack
    lc3_init(&vm, (Lc3Console){NULL, read_key, key_waiting, write_char, flush});
    if (!load_file(&vm, argv[1])) return 2;

    real_keyboard = _isatty(_fileno(stdin)) != 0;

    // Games clear the screen with special codes. Windows has to be told to obey them.
    HANDLE screen = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD old_mode = 0;
    bool real_screen = GetConsoleMode(screen, &old_mode) != 0;
    if (real_screen) SetConsoleMode(screen, old_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);

    while (vm.status == LC3_RUNNING) {
        lc3_step(&vm);
    }

    if (vm.status == LC3_BAD_INSTRUCTION) {
        unsigned address = (uint16_t)(vm.pc - 1);
        printf("\n[stopped: bad instruction x%04X at x%04X]\n", vm.memory[address], address);
    } else if (vm.status == LC3_INPUT_CLOSED) {
        printf("\n[stopped: no more input]\n");
    } else {
        printf("\n[program finished]\n");
    }
    fflush(stdout);
    if (real_screen) SetConsoleMode(screen, old_mode);
    return vm.status == LC3_BAD_INSTRUCTION ? 1 : 0;
}
