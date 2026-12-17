// Connects the CPU to the devices. The main loop is here: run the guest until it
// needs something, do it, and run it again.
#include "machine.h"

#include "boot.h"

bool machine_create(Machine *machine, size_t memory_size,
                    void *context, void (*write_char)(void *context, char c))
{
    serial_init(&machine->serial, context, write_char);
    return hv_create(&machine->hv, memory_size);
}

void machine_destroy(Machine *machine)
{
    hv_destroy(&machine->hv);
}

// Finds the device that owns a port. Returns its answer if the guest is reading.
static uint32_t use_port(Machine *machine, const HvStop *stop)
{
    if (stop->port >= SERIAL_PORT && stop->port < SERIAL_PORT + SERIAL_PORT_COUNT) {
        uint16_t offset = stop->port - SERIAL_PORT;
        if (!stop->is_write) return serial_read(&machine->serial, offset);
        serial_write(&machine->serial, offset, (uint8_t)stop->value);
        return 0;
    }
    // No device here. Real PCs ignore the write, and answer reads with all bits on.
    return 0xFFFFFFFF;
}

MachineResult machine_run(Machine *machine, HvStop *last)
{
    Hypervisor *hv = &machine->hv;
    HvStart start = boot_prepare(hv->memory, hv->memory_size);
    if (!hv_start_64bit(hv, &start)) return MACHINE_FAILED;

    for (;;) {
        if (!hv_run(hv, last)) return MACHINE_FAILED;

        switch (last->reason) {
        case HV_STOP_IO:
            if (!hv_finish_io(hv, last, use_port(machine, last))) return MACHINE_FAILED;
            break;
        case HV_STOP_HALT:
            // A halted CPU sleeps until a device wakes it. No device can do that
            // yet, so it would sleep forever: the guest is off.
            return MACHINE_OFF;
        default:
            return MACHINE_CRASHED;
        }
    }
}
