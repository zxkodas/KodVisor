// The PIC, like the 8259 chips of old PCs. It chooses which device may interrupt
// the CPU when several want to.
#include "devices.h"

// A chip has two ports.
enum {
    COMMAND = 0,
    DATA = 1
};

#define SETUP 0x10             // in COMMAND: start the setup, more values follow
#define CHOOSE_READ 0x08       // in COMMAND: choose what reading COMMAND shows
#define SECOND_CHIP_LINE 2     // the second chip is plugged in here, as if it were a device

void pic_init(Pic *pic)
{
    // Every line starts masked, so no device disturbs a guest that isn't ready.
    *pic = (Pic){.main = {.mask = 0xFF}, .second = {.mask = 0xFF}};
}

// Finds the line to serve next, or -1. Lower numbers are more important, and a
// device can only interrupt the work for a less important one.
static int next_line(const PicChip *chip, uint8_t waiting)
{
    for (int line = 0; line < 8; line++) {
        if (chip->in_service >> line & 1) return -1;
        if ((waiting & ~chip->mask) >> line & 1) return line;
    }
    return -1;
}

static int next_main_line(const Pic *pic)
{
    uint8_t waiting = pic->main.waiting;
    if (next_line(&pic->second, pic->second.waiting) >= 0) waiting |= 1 << SECOND_CHIP_LINE;
    return next_line(&pic->main, waiting);
}

// The CPU takes this line: it stops waiting, and stays in service until the guest
// says it's done.
static uint8_t take_line(PicChip *chip, int line)
{
    chip->waiting &= ~(1 << line);
    chip->in_service |= 1 << line;
    return (uint8_t)(chip->first_vector + line);
}

void pic_raise(Pic *pic, int irq)
{
    if (irq < 8) pic->main.waiting |= 1 << irq;
    else pic->second.waiting |= 1 << (irq - 8);
}

void pic_cancel(Pic *pic, int irq)
{
    if (irq < 8) pic->main.waiting &= ~(1 << irq);
    else pic->second.waiting &= ~(1 << (irq - 8));
}

bool pic_is_waiting(const Pic *pic, int irq)
{
    return ((pic->second.waiting << 8 | pic->main.waiting) >> irq & 1) != 0;
}

bool pic_is_masked(const Pic *pic, int irq)
{
    return ((pic->second.mask << 8 | pic->main.mask) >> irq & 1) != 0;
}

bool pic_is_in_service(const Pic *pic, int irq)
{
    return ((pic->second.in_service << 8 | pic->main.in_service) >> irq & 1) != 0;
}

bool pic_has_interrupt(const Pic *pic)
{
    return next_main_line(pic) >= 0;
}

uint8_t pic_take_interrupt(Pic *pic)
{
    int line = next_main_line(pic);
    uint8_t vector = take_line(&pic->main, line);
    if (line == SECOND_CHIP_LINE) {
        vector = take_line(&pic->second, next_line(&pic->second, pic->second.waiting));
    }
    return vector;
}

static void write_command(PicChip *chip, uint8_t value)
{
    if (value & SETUP) {
        *chip = (PicChip){.setup_step = 1}; // forgets everything, even the mask
    } else if (value & CHOOSE_READ) {
        if (value & 2) chip->show_in_service = value & 1;
    } else if (value >> 5 == 1) {
        // "I'm done" without saying with what: it's the most important one, which
        // is the lowest bit that is on. This trick turns that bit off.
        chip->in_service &= chip->in_service - 1;
    } else if (value >> 5 == 3) {
        chip->in_service &= ~(1 << (value & 7)); // "I'm done with this line"
    }
}

void pic_write(PicChip *chip, uint16_t offset, uint8_t value)
{
    if (offset == COMMAND) {
        write_command(chip, value);
        return;
    }
    // The setup is three values. Only the first matters to us: the others say how
    // the chips are wired and what CPU they have, and every PC has the same.
    switch (chip->setup_step) {
    case 1:
        chip->first_vector = value & 0xF8; // always a multiple of 8
        chip->setup_step = 2;
        break;
    case 2:
        chip->setup_step = 3;
        break;
    case 3:
        chip->setup_step = 0;
        break;
    default:
        chip->mask = value;
        break;
    }
}

uint8_t pic_read(const PicChip *chip, uint16_t offset)
{
    if (offset == DATA) return chip->mask;
    return chip->show_in_service ? chip->in_service : chip->waiting;
}
