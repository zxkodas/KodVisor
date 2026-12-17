// Connects the CPU to the devices. The main loop is here: run the guest until it
// needs something, do it, and run it again.
#include "machine.h"

#include <stdio.h>
#include <time.h>
#include <windows.h>

// The keyboard chip of old PCs was also wired to the CPU's reset. We don't have the
// chip yet, but this is how guests restart a PC.
#define KEYBOARD_COMMAND_PORT 0x64
#define RESTART 0xFE

// Called from other threads. The guest stops, so the main loop can give it the tick
// or the key that is due.
static void stop_guest(void *context)
{
    Machine *machine = context;
    hv_stop(&machine->hv);
}

// The graphics card is the only device that two threads use: this one, and the window's. The
// lock makes one wait while the other is inside.
static void lock_screen(Machine *machine)
{
    AcquireSRWLockExclusive((SRWLOCK *)&machine->vga_lock);
}

static void unlock_screen(Machine *machine)
{
    ReleaseSRWLockExclusive((SRWLOCK *)&machine->vga_lock);
}

bool machine_draw(Machine *machine, VgaPicture *picture)
{
    lock_screen(machine);
    bool is_new = vga_draw(&machine->vga, alarm_now(), picture);
    unlock_screen(machine);
    return is_new;
}

static void use_screen_memory(Machine *machine, uint64_t address, uint8_t size, bool is_write,
                              uint64_t *value)
{
    uint32_t offset = (uint32_t)(address - VGA_ADDRESS);
    uint64_t answer = 0;
    lock_screen(machine);
    for (int i = 0; i < size; i++) { // the card uses one byte at a time
        if (is_write) vga_write_memory(&machine->vga, offset + i, (uint8_t)(*value >> 8 * i));
        else answer |= (uint64_t)vga_read_memory(&machine->vga, offset + i) << 8 * i;
    }
    unlock_screen(machine);
    if (!is_write) *value = answer;
}

static uint32_t use_screen_port(Machine *machine, uint16_t port, uint8_t size, bool is_write,
                                uint32_t written)
{
    uint32_t answer = 0;
    lock_screen(machine);
    if (port < VGA_PORT) {
        uint16_t offset = port - VGA_MODE_PORT;
        if (is_write) vga_write_mode(&machine->vga, offset, (uint16_t)written);
        else answer = vga_read_mode(&machine->vga, offset);
    } else {
        // Guests often write 2 bytes at once: the number of a setting for this port, and its
        // value for the next one.
        for (int i = 0; i < size; i++, port++) {
            if (is_write) vga_write(&machine->vga, port, (uint8_t)(written >> 8 * i));
            else answer |= (uint32_t)vga_read(&machine->vga, port) << 8 * i;
        }
    }
    unlock_screen(machine);
    return answer;
}

// Finds the device that owns a memory address. Returns false if there is none.
static bool use_address(void *context, uint64_t address, uint8_t size, bool is_write,
                        uint64_t *value)
{
    Machine *machine = context;
    if (machine->has_screen && address >= VGA_ADDRESS && address < VGA_ADDRESS + VGA_SIZE) {
        use_screen_memory(machine, address, size, is_write, value);
        return true;
    }
    if (address < NETCARD_ADDRESS || address >= NETCARD_ADDRESS + NETCARD_SIZE) {
        // Nothing is here. A BIOS tries such addresses on purpose, to find devices, and
        // real PCs answer with all bits on. KodasOS and Linux don't, so for them it's a bug.
        if (!is_write) *value = UINT64_MAX;
        return machine->has_bios;
    }
    uint64_t offset = address - NETCARD_ADDRESS;
    if (is_write) netcard_write(&machine->card, offset, size, (uint32_t)*value);
    else *value = netcard_read(&machine->card, offset, size);
    return true;
}

// The two ends of the network cable.
static void guest_sent(void *context, const uint8_t *packet, size_t size)
{
    Machine *machine = context;
    network_handle(&machine->network, packet, size);
}

static bool send_to_guest(void *context, const uint8_t *packet, size_t size)
{
    Machine *machine = context;
    return netcard_receive(&machine->card, packet, size);
}

// And the way from the gateway to the world.
static void send_to_world(void *context, const Conversation *who, const uint8_t *data, size_t size)
{
    Machine *machine = context;
    nat_send(&machine->nat, who, data, size);
}

static void world_answered(void *context, const Conversation *who, const uint8_t *data, size_t size)
{
    Machine *machine = context;
    network_receive(&machine->network, who, data, size);
}

static void world_calls(void *context) // from another thread
{
    machine_wake(context);
}

static bool owns(uint16_t port, uint16_t first, uint16_t count)
{
    return port >= first && port < first + count;
}

// The date and time, in nanoseconds since 1970.
static uint64_t date_now(void)
{
    struct timespec now;
    timespec_get(&now, TIME_UTC);
    return now.tv_sec * 1000000000ull + now.tv_nsec;
}

// Finds the device that owns a port. Returns its answer if the guest is reading.
static uint32_t use_port(void *context, uint16_t port, uint8_t size, bool is_write,
                         uint32_t written)
{
    Machine *machine = context;
    uint8_t value = (uint8_t)written;

    if (owns(port, SERIAL_PORT, SERIAL_PORT_COUNT)) {
        uint16_t offset = port - SERIAL_PORT;
        if (!is_write) return serial_read(&machine->serial, offset);
        serial_write(&machine->serial, offset, value);
        return 0;
    }
    if (owns(port, PIC_MAIN_PORT, PIC_PORT_COUNT)) {
        uint16_t offset = port - PIC_MAIN_PORT;
        if (!is_write) return pic_read(&machine->pic.main, offset);
        pic_write(&machine->pic.main, offset, value);
        return 0;
    }
    if (owns(port, PIC_SECOND_PORT, PIC_PORT_COUNT)) {
        uint16_t offset = port - PIC_SECOND_PORT;
        if (!is_write) return pic_read(&machine->pic.second, offset);
        pic_write(&machine->pic.second, offset, value);
        return 0;
    }
    if (owns(port, PIT_PORT, PIT_PORT_COUNT)) {
        uint16_t offset = port - PIT_PORT;
        if (!is_write) return pit_read(&machine->pit, offset, alarm_now());
        pit_write(&machine->pit, offset, value, alarm_now());
        return 0;
    }
    if (port == PIT_CONTROL_PORT) {
        if (!is_write) return pit_read_control(&machine->pit, alarm_now());
        pit_write_control(&machine->pit, value, alarm_now());
        return 0;
    }
    if (owns(port, RTC_PORT, RTC_PORT_COUNT)) {
        uint16_t offset = port - RTC_PORT;
        if (!is_write) return rtc_read(&machine->rtc, offset, date_now());
        rtc_write(&machine->rtc, offset, value);
        return 0;
    }
    if (machine->has_bios && owns(port, SETTINGS_PORT, SETTINGS_PORT_COUNT)) {
        uint16_t offset = port - SETTINGS_PORT;
        if (!is_write) return settings_read(&machine->settings, offset);
        settings_write(&machine->settings, offset, written);
        return 0;
    }
    if (machine->has_screen && (owns(port, VGA_PORT, VGA_PORT_COUNT)
                                || owns(port, VGA_MODE_PORT, VGA_MODE_PORT_COUNT))) {
        return use_screen_port(machine, port, size, is_write, written);
    }
    if (port == KEYBOARD_COMMAND_PORT && is_write && value == RESTART) {
        machine->restart = true;
        return 0;
    }
    // No device here. Real PCs ignore the write, and answer reads with all bits on.
    return 0xFFFFFFFF;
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
    rtc_init(&machine->rtc);
    settings_init(&machine->settings);
    network_init(&machine->network, machine, send_to_guest, send_to_world);
    if (!hv_create(&machine->hv, memory_size, machine, use_address, use_port)) return false;
    vga_init(&machine->vga, machine->hv.memory + VGA_TEXT_ADDRESS);
    netcard_init(&machine->card, machine->hv.memory, memory_size, machine, guest_sent);
    if (!alarm_create(&machine->alarm, machine, stop_guest)) {
        snprintf(machine->hv.error, sizeof(machine->hv.error), "starting the alarm failed");
        return false;
    }
    if (!nat_create(&machine->nat, &machine->network.tcp, machine, world_calls, world_answered)) {
        snprintf(machine->hv.error, sizeof(machine->hv.error), "starting the network failed");
        return false;
    }
    return true;
}

void machine_destroy(Machine *machine)
{
    network_destroy(&machine->network); // its connections have sockets of the NAT
    // In this order, because the threads of each one use the next one.
    nat_destroy(&machine->nat);
    alarm_destroy(&machine->alarm);
    hv_destroy(&machine->hv);
    settings_destroy(&machine->settings);
}

void machine_wake(Machine *machine)
{
    alarm_ring(&machine->alarm);
}

void machine_close(Machine *machine)
{
    machine->close = true;
    machine_wake(machine); // so the main loop notices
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
        // once when it starts to. A tick that doesn't repeat is
        // kept: the PIC remembers it until the guest listens.
        pit_forget_late_ticks(&machine->pit, now);
    }
    if (!pic_is_waiting(&machine->pic, IRQ_TIMER) && pit_take_tick(&machine->pit, now)) {
        pic_raise(&machine->pic, IRQ_TIMER);
    }
}

static void set_alarm(Machine *machine)
{
    uint64_t next = machine->network.tcp.next_time; // both use the same "never"
    // If the guest isn't listening, or still has a tick to take, then a new one
    // couldn't do anything.
    if (!pic_is_masked(&machine->pic, IRQ_TIMER) && !pic_is_waiting(&machine->pic, IRQ_TIMER)) {
        uint64_t next_tick = pit_next_tick(&machine->pit);
        if (next_tick < next) next = next_tick;
    }
    if (next != PIT_NEVER) alarm_set(&machine->alarm, next);
}

MachineResult machine_run(Machine *machine, const HvStart *start, HvStop *last)
{
    Hypervisor *hv = &machine->hv;
    if (!(start ? hv_start_64bit(hv, start) : hv_start_bios(hv))) return MACHINE_FAILED;

    *last = (HvStop){0};
    bool halted = false;
    for (;;) {
        if (machine->close) return MACHINE_CLOSED;
        update_serial(machine);
        nat_update(&machine->nat);
        tcp_update(&machine->network.tcp, alarm_now()); // after the NAT, which gives it data
        if (netcard_take_call(&machine->card)) pic_raise(&machine->pic, IRQ_NETWORK);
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
        case HV_STOP_IO: {
            uint32_t answer = use_port(machine, last->port, last->size, last->is_write,
                                       last->value);
            if (!hv_finish_io(hv, last, answer)) return MACHINE_FAILED;
            if (machine->restart) return MACHINE_RESTARTED;
            break;
        }
        case HV_STOP_HALT:
            // A halted CPU sleeps until an interrupt wakes it. With interrupts
            // disabled it would sleep forever: the guest is off.
            if (!last->can_interrupt) return MACHINE_OFF;
            halted = true;
            break;
        case HV_STOP_DEVICE: // use_address or use_port did it already
        case HV_STOP_READY:
        case HV_STOP_ASKED:
            break; // the work is at the top of the loop
        default:
            return MACHINE_CRASHED;
        }
    }
}
