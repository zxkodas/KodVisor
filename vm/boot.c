// A real PC starts in a 16-bit mode from 1978, and its software climbs to 64-bit
// mode step by step. We skip the climb: we write the tables that 64-bit mode needs,
// then hypervisor.c switches the CPU to it directly.
#include "boot.h"

#include <string.h>

// Where each thing goes. The first 1 MiB is free, because guests are loaded above it.
#define GDT_ADDRESS 0x1000
#define PAGE_MAP_ADDRESS 0x2000       // level 4
#define PAGE_POINTERS_ADDRESS 0x3000  // level 3
#define PAGE_DIRECTORY_ADDRESS 0x4000 // level 2
#define STACK_TOP 0x80000

#define PAGE_PRESENT 0x01
#define PAGE_WRITABLE 0x02
#define PAGE_BIG 0x80 // this entry is a 2 MiB page, not a pointer to another table

static void write64(uint8_t *memory, size_t address, uint64_t value)
{
    memcpy(memory + address, &value, sizeof(value));
}

HvStart boot_prepare(uint8_t *memory, size_t memory_size)
{
    // Page tables translate the addresses that a program uses into real ones.
    // 64-bit mode requires them. Ours change nothing: address X leads to X.
    // The CPU follows them level by level, from 4 down to 2.
    write64(memory, PAGE_MAP_ADDRESS, PAGE_POINTERS_ADDRESS | PAGE_PRESENT | PAGE_WRITABLE);
    write64(memory, PAGE_POINTERS_ADDRESS, PAGE_DIRECTORY_ADDRESS | PAGE_PRESENT | PAGE_WRITABLE);
    for (size_t page = 0; page < memory_size / BOOT_PAGE_SIZE; page++) {
        write64(memory, PAGE_DIRECTORY_ADDRESS + page * 8,
                page * BOOT_PAGE_SIZE | PAGE_PRESENT | PAGE_WRITABLE | PAGE_BIG);
    }

    // The GDT lists the kinds of memory a program may use. It mattered in 32-bit
    // days. Now the CPU only needs one entry for code and one for data.
    // The first entry must be empty. We skip the second too, because Linux wants code
    // at 0x10 and data at 0x18.
    write64(memory, GDT_ADDRESS + 0x00, 0);
    write64(memory, GDT_ADDRESS + 0x08, 0);
    write64(memory, GDT_ADDRESS + 0x10, 0x00AF9B000000FFFF); // 64-bit code
    write64(memory, GDT_ADDRESS + 0x18, 0x00CF93000000FFFF); // data

    return (HvStart){
        .entry = BOOT_GUEST_ADDRESS,
        .stack = STACK_TOP,
        .page_tables = PAGE_MAP_ADDRESS,
        .gdt = GDT_ADDRESS,
        .gdt_size = 0x20,
        .code_selector = 0x10, // a selector is the position of an entry in the GDT
        .data_selector = 0x18,
    };
}
