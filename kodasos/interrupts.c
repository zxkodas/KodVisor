#include "interrupts.h"

#include <intrin.h>
#include <stdint.h>

#define PIC_MAIN_COMMAND 0x20
#define PIC_MAIN_DATA 0x21
#define PIC_SECOND_COMMAND 0xA0
#define PIC_SECOND_DATA 0xA1
#define PIC_DONE 0x20

#define FIRST_VECTOR 32 // the CPU keeps 0 to 31 for its own errors
#define CODE_SELECTOR 0x10 // the code entry of the GDT. It must match vm/boot.c

// The IDT is the table where the CPU looks up which function to run for each vector.
// The address of the function is split into three, for historical reasons.
typedef struct {
    uint16_t address_low;
    uint16_t selector;
    uint8_t stack; // 0: keep using the current one
    uint8_t flags;
    uint16_t address_middle;
    uint32_t address_high;
    uint32_t unused;
} IdtEntry;

#define IDT_INTERRUPT 0x8E // the entry is in use, and interrupts are disabled inside

static IdtEntry idt[FIRST_VECTOR + 8];

#pragma pack(push, 1) // no gaps between the fields, because the CPU doesn't expect any
typedef struct {
    uint16_t last_byte;
    uint64_t address;
} IdtPointer;
#pragma pack(pop)

void interrupts_start(void)
{
    IdtPointer pointer = {sizeof(idt) - 1, (uint64_t)idt};
    __lidt(&pointer);

    // Each chip gets a setup command and three values.
    __outbyte(PIC_MAIN_COMMAND, 0x11);
    __outbyte(PIC_MAIN_DATA, FIRST_VECTOR); // for its line 0
    __outbyte(PIC_MAIN_DATA, 4);            // the second chip is on line 2
    __outbyte(PIC_MAIN_DATA, 1);            // the CPU is an x86
    __outbyte(PIC_SECOND_COMMAND, 0x11);
    __outbyte(PIC_SECOND_DATA, FIRST_VECTOR + 8);
    __outbyte(PIC_SECOND_DATA, 2);
    __outbyte(PIC_SECOND_DATA, 1);
    // Now the data ports choose which lines to ignore. A bit that is on means ignore.
    __outbyte(PIC_MAIN_DATA, 0xFF);
    __outbyte(PIC_SECOND_DATA, 0xFF);
    _enable();
}

void interrupts_listen(int irq, void (*function)(void))
{
    uint64_t address = (uint64_t)function;
    idt[FIRST_VECTOR + irq] = (IdtEntry){
        .address_low = (uint16_t)address,
        .selector = CODE_SELECTOR,
        .flags = IDT_INTERRUPT,
        .address_middle = (uint16_t)(address >> 16),
        .address_high = (uint32_t)(address >> 32),
    };
    __outbyte(PIC_MAIN_DATA, (uint8_t)(__inbyte(PIC_MAIN_DATA) & ~(1 << irq)));
}

void interrupts_done(void)
{
    __outbyte(PIC_MAIN_COMMAND, PIC_DONE);
}
