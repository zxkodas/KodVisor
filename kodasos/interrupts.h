// Lets devices interrupt the CPU. The PIC, the chip in between, is explained in
// vm/devices.h.
#ifndef INTERRUPTS_H
#define INTERRUPTS_H

#define IRQ_TIMER 0
#define IRQ_SERIAL 4

// Sets up the CPU and the PIC. Every device is still ignored after this.
void interrupts_start(void);

// Starts to listen to a device, with an IRQ from 0 to 7. "function" must be one of
// those made with INTERRUPT in entry.asm, because C can't save the registers.
void interrupts_listen(int irq, void (*function)(void));

// Call this at the end of each interrupt. Otherwise the PIC never calls again.
void interrupts_done(void);

// In entry.asm. Call it with interrupts disabled, after checking that there is
// nothing to do. They are enabled when it returns.
void sleep_until_interrupt(void);

#endif
