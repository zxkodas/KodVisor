// Connects the CPU to the devices. The main loop is here: run the guest until it
// needs something, do it, and run it again.
#include "machine.h"

#include "boot.h"

#include <stdio.h>

// Called from other threads. The guest stops, so the main loop can give it the tick
// or the key that is due.
static void stop_guest(void *context)
{
    Machine *machine = context;
    hv_stop(&machine->hv);
}

bool machine_create(Machine *machine, size_t memory_size,
                    void *context, void (*write_char)(void *context, char c),
                    bool (*read_key)(void *context, char *key))
{
    *machine = (Machine){0}; // so machine_destroy is safe even if something fails here
    machine->context = context;
    machine->read_key = read_key;
    serial_init(&machine->serial, context, write_char);
    pic_init(&machine->pic);
    pit_init(&machine->pit);
    if (!hv_create(&machine->hv, memory_size)) return false;
    if (!alarm_create(&machine->alarm, machine, stop_guest)) {
        snprintf(machine->hv.error, sizeof(machine->hv.error), "starting the alarm failed");
        return false;
    }
    return true;
}

void machine_destroy(Machine *machine)
{
    alarm_destroy(&machine->alarm); // first, because its thread uses the hypervisor
    hv_destroy(&machine->hv);
}

void machine_wake(Machine *machine)
{
    alarm_ring(&machine->alarm);
}

static bool owns(uint16_t port, uint16_t first, uint16_t count)
{
    return port >= first && port < first + count;
}

// Finds the device that owns a port. Returns its answer if the guest is reading.
static uint32_t use_port(Machine *machine, const HvStop *stop)
{
    uint8_t value = (uint8_t)stop->value;

    if (owns(stop->port, SERIAL_PORT, SERIAL_PORT_COUNT)) {
        uint16_t offset = stop->port - SERIAL_PORT;
        if (!stop->is_write) return serial_read(&machine->serial, offset);
        serial_write(&machine->serial, offset, value);
        return 0;
    }
    if (owns(stop->port, PIC_MAIN_PORT, PIC_PORT_COUNT)) {
        uint16_t offset = stop->port - PIC_MAIN_PORT;
        if (!stop->is_write) return pic_read(&machine->pic.main, offset);
        pic_write(&machine->pic.main, offset, value);
        return 0;
    }
    if (owns(stop->port, PIC_SECOND_PORT, PIC_PORT_COUNT)) {
        uint16_t offset = stop->port - PIC_SECOND_PORT;
        if (!stop->is_write) return pic_read(&machine->pic.second, offset);
        pic_write(&machine->pic.second, offset, value);
        return 0;
    }
    if (owns(stop->port, PIT_PORT, PIT_PORT_COUNT) && stop->is_write) {
        pit_write(&machine->pit, stop->port - PIT_PORT, value, alarm_now());
        return 0;
    }
    // No device here. Real PCs ignore the write, and answer reads with all bits on.
    return 0xFFFFFFFF;
}

// Gives the guest a key, if there is one and it has read the previous one.
static void update_serial(Machine *machine)
{
    char key;
    if (serial_can_receive(&machine->serial) && machine->read_key(machine->context, &key)) {
        serial_receive(&machine->serial, key);
    }
    if (serial_take_call(&machine->serial)) pic_raise(&machine->pic, IRQ_SERIAL);
}

// The PIC can only remember one call from the timer. If the guest hasn't taken it
// yet, the next tick stays in the PIT until it does. So late ticks aren't lost.
static void update_timer(Machine *machine)
{
    uint64_t now = alarm_now();
    if (pic_is_masked(&machine->pic, IRQ_TIMER)) {
        // The guest isn't listening. Without this, all these ticks would arrive at
        // once when it starts to.
        pit_forget_late_ticks(&machine->pit, now);
    } else if (!pic_is_waiting(&machine->pic, IRQ_TIMER) && pit_take_tick(&machine->pit, now)) {
        pic_raise(&machine->pic, IRQ_TIMER);
    }
}

static void set_alarm(Machine *machine)
{
    // If the guest isn't listening, or still has a tick to take, then a new one
    // couldn't do anything.
    if (pic_is_masked(&machine->pic, IRQ_TIMER) || pic_is_waiting(&machine->pic, IRQ_TIMER)) return;
    if (machine->pit.next_tick != PIT_NEVER) alarm_set(&machine->alarm, machine->pit.next_tick);
}

MachineResult machine_run(Machine *machine, HvStop *last)
{
    Hypervisor *hv = &machine->hv;
    HvStart start = boot_prepare(hv->memory, hv->memory_size);
    if (!hv_start_64bit(hv, &start)) return MACHINE_FAILED;

    *last = (HvStop){0};
    bool halted = false;
    for (;;) {
        update_serial(machine);
        if (pic_has_interrupt(&machine->pic)) {
            if (last->can_interrupt) {
                if (!hv_interrupt(hv, pic_take_interrupt(&machine->pic))) return MACHINE_FAILED;
                halted = false; // an interrupt is what wakes a halted CPU
            } else if (!hv_stop_when_ready(hv)) {
                return MACHINE_FAILED;
            }
        }
        set_alarm(machine);

        if (halted) {
            // Our program sleeps too, so an idle guest costs nothing.
            alarm_wait(&machine->alarm);
            update_timer(machine);
            continue;
        }

        if (!hv_run(hv, last)) return MACHINE_FAILED;
        update_timer(machine);

        switch (last->reason) {
        case HV_STOP_IO:
            if (!hv_finish_io(hv, last, use_port(machine, last))) return MACHINE_FAILED;
            break;
        case HV_STOP_HALT:
            // A halted CPU sleeps until an interrupt wakes it. With interrupts
            // disabled it would sleep forever: the guest is off.
            if (!last->can_interrupt) return MACHINE_OFF;
            halted = true;
            break;
        case HV_STOP_READY:
        case HV_STOP_ASKED:
            break; // the work is at the top of the loop
        default:
            return MACHINE_CRASHED;
        }
    }
}
