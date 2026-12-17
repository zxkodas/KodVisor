// Linux explains how to start it in "The Linux/x86 Boot Protocol":
// https://docs.kernel.org/arch/x86/boot.html
// The kernel file has two parts. The first is 16-bit code for old PCs, which we skip.
// It also holds the header: facts about the kernel. The second is the kernel itself,
// compressed. It starts with a small program that unpacks the rest.
#include "linux.h"

#include <string.h>

// Where we put what Linux reads at the start. boot.c already uses 0x1000 to 0x5000.
#define FACTS_ADDRESS 0x10000
#define FACTS_SIZE 0x1000
#define COMMAND_LINE_ADDRESS 0x20000

// The header. These positions are the same in the file and in the facts below.
#define HEADER 0x1F1
#define OLD_PART_SIZE 0x1F1   // in blocks of 512 bytes, without counting the first one
#define HEADER_LENGTH 0x201   // counted from MAGIC
#define MAGIC 0x202           // the text "HdrS"
#define VERSION 0x206         // of the boot protocol
#define LOADER 0x210          // who loads the kernel
#define INITRAMFS_ADDRESS 0x218
#define INITRAMFS_SIZE 0x21C
#define COMMAND_LINE 0x228    // its address
#define ABILITIES 0x236
#define COMMAND_LINE_MAX 0x238
#define FAVORITE_ADDRESS 0x258
#define SPACE_NEEDED 0x260    // to unpack itself
#define HEADER_END 0x264      // the end of what we use

#define OLDEST_VERSION 0x20C  // the first one with ABILITIES
#define CAN_START_IN_64BIT 1  // in ABILITIES
#define UNKNOWN_LOADER 0xFF   // we aren't one of the loaders that Linux knows
#define START_IN_64BIT 0x200  // where the 64-bit code is, counted from the kernel's start

// The facts: one page where the loader tells Linux about the PC. A BIOS would normally
// answer these questions. Only the map of the memory isn't part of the header.
#define MAP_LENGTH 0x1E8
#define MAP 0x2D0
#define MAP_ENTRY_SIZE 20
#define USABLE_MEMORY 1

#define OLD_PC_AREA 0x9FC00 // from here to 1 MiB, PCs have the BIOS and the screen
#define ONE_MIB 0x100000

static uint64_t read_number(const uint8_t *from, size_t size)
{
    uint64_t value = 0;
    memcpy(&value, from, size);
    return value;
}

static void write32(uint8_t *to, size_t value)
{
    uint32_t small = (uint32_t)value;
    memcpy(to, &small, sizeof(small));
}

static void add_memory(uint8_t *facts, uint64_t address, uint64_t size)
{
    uint8_t *entry = facts + MAP + facts[MAP_LENGTH] * MAP_ENTRY_SIZE;
    memcpy(entry, &address, sizeof(address));
    memcpy(entry + 8, &size, sizeof(size));
    write32(entry + 16, USABLE_MEMORY);
    facts[MAP_LENGTH]++;
}

bool linux_is_kernel(const uint8_t *file, size_t size)
{
    return size >= HEADER_END && memcmp(file + MAGIC, "HdrS", 4) == 0;
}

const char *linux_load(uint8_t *memory, size_t memory_size,
                       const uint8_t *kernel, size_t kernel_size,
                       const uint8_t *initramfs, size_t initramfs_size,
                       const char *command_line, HvStart *start)
{
    if (read_number(kernel + VERSION, 2) < OLDEST_VERSION
        || !(kernel[ABILITIES] & CAN_START_IN_64BIT)) {
        return "this Linux kernel is too old, or not 64-bit";
    }
    size_t old_part = (kernel[OLD_PART_SIZE] + 1) * 512;
    size_t header_size = MAGIC + kernel[HEADER_LENGTH] - HEADER;
    if (old_part >= kernel_size || HEADER + header_size > old_part) {
        return "the kernel file is incomplete";
    }

    // The kernel goes where it wants. It needs more space than its file, because it
    // unpacks itself there. The initramfs goes as high as possible, out of its way.
    uint64_t address = read_number(kernel + FAVORITE_ADDRESS, 8);
    uint64_t needed = read_number(kernel + SPACE_NEEDED, 4);
    size_t size = kernel_size - old_part;
    if (needed < size) needed = size;
    if (address < ONE_MIB || address > memory_size || needed > memory_size - address
        || initramfs_size > memory_size - address - needed) {
        return "Linux doesn't fit in the guest's memory";
    }
    size_t initramfs_address = (memory_size - initramfs_size) & ~(size_t)0xFFF;
    if (initramfs_address < address + needed) return "Linux doesn't fit in the guest's memory";

    size_t command_line_size = strlen(command_line) + 1;
    if (command_line_size > read_number(kernel + COMMAND_LINE_MAX, 4)) {
        return "the command line is too long";
    }

    memcpy(memory + address, kernel + old_part, size);
    if (initramfs_size) memcpy(memory + initramfs_address, initramfs, initramfs_size);
    memcpy(memory + COMMAND_LINE_ADDRESS, command_line, command_line_size);

    uint8_t *facts = memory + FACTS_ADDRESS;
    memset(facts, 0, FACTS_SIZE);
    memcpy(facts + HEADER, kernel + HEADER, header_size);
    facts[LOADER] = UNKNOWN_LOADER;
    write32(facts + COMMAND_LINE, COMMAND_LINE_ADDRESS);
    if (initramfs_size) {
        write32(facts + INITRAMFS_ADDRESS, initramfs_address);
        write32(facts + INITRAMFS_SIZE, initramfs_size);
    }
    add_memory(facts, 0, OLD_PC_AREA);
    add_memory(facts, ONE_MIB, memory_size - ONE_MIB);

    start->entry = address + START_IN_64BIT;
    start->argument = FACTS_ADDRESS;
    return NULL;
}
