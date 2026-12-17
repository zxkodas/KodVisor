#include "time.h"

#include <intrin.h>

// In entry.asm.
void timer_interrupt(void);
void sleep_until_interrupt(void);

// The PIC (interrupt controller) and the PIT (timer) are explained in vm/devices.h.
#define PIC_MAIN_COMMAND 0x20
#define PIC_MAIN_DATA 0x21
#define PIC_SECOND_COMMAND 0xA0
#define PIC_SECOND_DATA 0xA1
#define PIC_DONE 0x20

#define PIT_COUNTER 0x40
#define PIT_COMMAND 0x43
#define PIT_COUNTS_PER_SECOND 1193182

#define TIMER_VECTOR 32 // the CPU keeps 0 to 31 for its own errors
#define CODE_SELECTOR 8 // the code entry of the GDT. It must match vm/boot.c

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

static IdtEntry idt[TIMER_VECTOR + 1];

#pragma pack(push, 1) // no gaps between the fields, because the CPU doesn't expect any
typedef struct {
    uint16_t last_byte;
    uint64_t address;
} IdtPointer;
#pragma pack(pop)

// volatile: it changes behind the compiler's back, so read it from memory every time.
static volatile uint64_t ticks;

// Called by timer_interrupt.
void timer_tick(void)
{
    ticks++;
    __outbyte(PIC_MAIN_COMMAND, PIC_DONE); // otherwise the PIC never calls again
}

static void set_up_interrupts(void)
{
    uint64_t address = (uint64_t)timer_interrupt;
    idt[TIMER_VECTOR] = (IdtEntry){
        .address_low = (uint16_t)address,
        .selector = CODE_SELECTOR,
        .flags = IDT_INTERRUPT,
        .address_middle = (uint16_t)(address >> 16),
        .address_high = (uint32_t)(address >> 32),
    };
    IdtPointer pointer = {sizeof(idt) - 1, (uint64_t)idt};
    __lidt(&pointer);

    // Each chip gets a setup command and three values.
    __outbyte(PIC_MAIN_COMMAND, 0x11);
    __outbyte(PIC_MAIN_DATA, TIMER_VECTOR); // the timer is its line 0
    __outbyte(PIC_MAIN_DATA, 4);            // the second chip is on line 2
    __outbyte(PIC_MAIN_DATA, 1);            // the CPU is an x86
    __outbyte(PIC_SECOND_COMMAND, 0x11);
    __outbyte(PIC_SECOND_DATA, TIMER_VECTOR + 8);
    __outbyte(PIC_SECOND_DATA, 2);
    __outbyte(PIC_SECOND_DATA, 1);
    // Now the data ports choose which lines to ignore. Listen only to the timer.
    __outbyte(PIC_MAIN_DATA, 0xFE);
    __outbyte(PIC_SECOND_DATA, 0xFF);
}

void time_start(void)
{
    set_up_interrupts();

    const uint16_t count = PIT_COUNTS_PER_SECOND / TICKS_PER_SECOND;
    __outbyte(PIT_COMMAND, 0x34); // repeat forever, and the count comes in two bytes
    __outbyte(PIT_COUNTER, (uint8_t)count);
    __outbyte(PIT_COUNTER, (uint8_t)(count >> 8));
    _enable(); // let interrupts in
}

uint64_t time_ticks(void)
{
    return ticks;
}

void time_sleep(uint64_t wait)
{
    uint64_t end = ticks + wait;
    for (;;) {
        // Disabled, so the last tick can't come between the check and the sleep.
        _disable();
        if (ticks >= end) break;
        sleep_until_interrupt(); // enables them again
    }
    _enable();
}

void time_stay_busy(uint64_t wait)
{
    uint64_t end = ticks + wait;
    while (ticks < end) {
        // just keep asking
    }
}
