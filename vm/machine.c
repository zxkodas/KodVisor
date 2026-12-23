// Puts the PC together. The main loop is here: run the guest until it
// needs something, do it, and run it again.
#include "machine.h"
#include "atapi.h"
#include "bus.h"

#include <stdio.h>
#include <string.h>
#include <windows.h>

// Called from other threads. The guest stops, so the main loop can give it the tick
// or the key that is due.
static void stop_guest(void *context)
{
    Machine *machine = context;
    hv_stop(&machine->hv);
}

bool machine_draw(Machine *machine, VgaPicture *picture)
{
    bus_lock(machine);
    bool is_new = vga_draw(&machine->vga, alarm_now(), picture);
    bus_unlock(machine);
    return is_new;
}

bool machine_press(Machine *machine, uint16_t key, bool is_down)
{
    if (machine->pause && is_down) return false; // otherwise it would come much later
    bus_lock(machine);
    bool has_room = keyboard_chip_press(&machine->keyboard, key, is_down);
    bus_unlock(machine);
    machine_wake(machine);
    return has_room;
}

void machine_move_mouse(Machine *machine, int x, int y, int wheel, uint8_t buttons)
{
    if (machine->pause) return;
    bus_lock(machine);
    mouse_move(&machine->keyboard.mouse, x, y, wheel, buttons);
    bus_unlock(machine);
    machine_wake(machine);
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
    if (machine->network_function) return intel_card_receive(&machine->intel_card, packet, size);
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

// Puts the devices in the state that they have when the PC gets power.
static void init_devices(Machine *machine)
{
    uint8_t *memory = machine->hv.memory;
    pic_init(&machine->pic);
    lapic_init(&machine->lapic);
    pit_init(&machine->pit);
    power_init(&machine->power, alarm_now());
    keyboard_chip_init(&machine->keyboard);
    vga_init(&machine->vga, memory + VGA_TEXT_ADDRESS, machine->hv.extra);
    netcard_init(&machine->card, memory, machine->hv.memory_size, machine, guest_sent);
    intel_card_init(&machine->intel_card, memory, machine->hv.memory_size, NETCARD_MAC, machine, guest_sent);
}

bool machine_create(Machine *machine, size_t memory_size,
                    void *context, void (*write_char)(void *context, char c),
                    bool (*read_key)(void *context, char *key))
{
    *machine = (Machine){0}; // so machine_destroy is safe even if something fails here
    machine->context = context;
    machine->read_key = read_key;
    serial_init(&machine->serial, context, write_char);
    rtc_init(&machine->rtc);
    network_init(&machine->network, machine, send_to_guest, send_to_world);
    if (!hv_create(&machine->hv, memory_size, machine, bus_use_address, bus_use_port)) return false;
    init_devices(machine);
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

void machine_reset(Machine *machine)
{
    bus_lock(machine); // the window may be drawing right now
    memset(machine->hv.memory, 0, machine->hv.memory_size);
    if (machine->hv.extra) memset(machine->hv.extra, 0, machine->hv.extra_size);
    init_devices(machine);
    bus_unlock(machine);
    pci_reset(&machine->pci);
    bus_pci_changed(machine);
    serial_init(&machine->serial, machine->serial.context, machine->serial.write_char);
    rtc_restart(&machine->rtc);
    bus_lock_disks(machine);
    for (int i = 0; i < DISK_CABLES; i++) {
        Disk *disk = &machine->disks[i];
        if (disk->storage.sector_count || disk->is_cd) disk_restart(disk);
    }
    bus_unlock_disks(machine);
    // The network isn't part of the PC, so it doesn't restart. Its old connections get no more
    // answers from the guest, and end.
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

void machine_restart(Machine *machine)
{
    machine->restart = true;
    machine_pause(machine, false);
}

void machine_press_power_button(Machine *machine)
{
    machine->power_button = true;
    machine_pause(machine, false); // a guest that stands still can't close anything
}

bool machine_hears_power_button(const Machine *machine)
{
    return power_hears_button(&machine->power);
}

void machine_pause(Machine *machine, bool paused)
{
    machine->pause = paused;
    machine_wake(machine);
}

void machine_change_cd(Machine *machine, const DiskStorage *storage)
{
    bus_lock_disks(machine);
    for (int i = 0; i < DISK_CABLES; i++) {
        if (machine->disks[i].is_cd) atapi_change_disc(&machine->disks[i], storage);
    }
    bus_unlock_disks(machine);
}

bool machine_look_at_disks(const Machine *machine, bool is_cd, uint32_t *uses)
{
    bool is_there = false;
    *uses = 0;
    for (int i = 0; i < DISK_CABLES; i++) {
        const Disk *disk = &machine->disks[i];
        if (!disk->storage.sector_count || disk->is_cd != is_cd) continue;
        is_there = true;
        *uses += disk->uses;
    }
    return is_there;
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

static void update_keyboard(Machine *machine)
{
    // A key waits until the guest is done with the previous one. DOS programs often read a key
    // and then let the BIOS read the same one again, and real keys never come that fast. The
    // mouse's bytes wait in the same way, because they come through the same port.
    bool takes_input = !pic_is_in_service(&machine->pic, IRQ_KEYBOARD)
                    && !pic_is_in_service(&machine->pic, IRQ_MOUSE);
    bus_lock(machine);
    ChipCall call = keyboard_chip_update(&machine->keyboard, takes_input);
    bool has_key = machine->keyboard.has_output && !machine->keyboard.from_mouse;
    bool has_mouse_byte = machine->keyboard.has_output && machine->keyboard.from_mouse;
    bus_unlock(machine);
    // A call for a byte that the guest found alone isn't needed anymore.
    if (call == CHIP_CALLS_KEYBOARD) pic_raise(&machine->pic, IRQ_KEYBOARD);
    else if (!has_key) pic_cancel(&machine->pic, IRQ_KEYBOARD);
    if (call == CHIP_CALLS_MOUSE) pic_raise(&machine->pic, IRQ_MOUSE);
    else if (!has_mouse_byte) pic_cancel(&machine->pic, IRQ_MOUSE);
}

static void update_disks(Machine *machine)
{
    bus_lock_disks(machine);
    for (int i = 0; i < DISK_CABLES; i++) {
        Disk *disk = &machine->disks[i];
        if (disk_take_call(disk)) pic_raise(&machine->pic, IRQ_DISK + i);
        else if (!disk->line) pic_cancel(&machine->pic, IRQ_DISK + i); // the guest saw it alone
    }
    bus_unlock_disks(machine);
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
    if (pic_is_waiting(&machine->pic, IRQ_TIMER) || pic_is_in_service(&machine->pic, IRQ_TIMER)) {
        pit_hold_ticks(&machine->pit, now);
    }
    if (!pic_is_waiting(&machine->pic, IRQ_TIMER) && pit_take_tick(&machine->pit, now)) {
        pic_raise(&machine->pic, IRQ_TIMER);
    }
    // The RTC needs no such care: it calls again only after the guest has answered.
    if (rtc_take_tick(&machine->rtc, now)) pic_raise(&machine->pic, IRQ_RTC);
}

static void update_power(Machine *machine)
{
    if (machine->power_button) {
        machine->power_button = false;
        power_press_button(&machine->power);
    }
    // Unlike the other devices, this one calls until the guest has done something about it.
    if (power_is_calling(&machine->power, alarm_now())) pic_raise(&machine->pic, IRQ_POWER);
    else pic_cancel(&machine->pic, IRQ_POWER);
}

static void update_network(Machine *machine)
{
    if (netcard_take_call(&machine->card)) pic_raise(&machine->pic, IRQ_NETWORK);
    if (!machine->network_function) return;
    int irq = pci_irq(&machine->pci, machine->network_function);
    if (!irq) return; // the BIOS hasn't chosen it yet
    // PCI devices also call until the guest has done something about it.
    if (intel_card_is_calling(&machine->intel_card)) pic_raise(&machine->pic, irq);
    else pic_cancel(&machine->pic, irq);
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
    uint64_t rtc_tick = rtc_next_tick(&machine->rtc);
    if (rtc_tick == 0) rtc_tick = alarm_now(); // just turned on: it plans its first tick now
    if (rtc_tick < next) next = rtc_tick;
    uint64_t power_call = power_next_call(&machine->power);
    if (power_call < next) next = power_call;
    if (machine->hv.has_lapic) {
        uint64_t tick = lapic_next_tick(&machine->lapic);
        if (tick < next) next = tick;
    }
    if (next != PIT_NEVER) alarm_set(&machine->alarm, next);
}

// Gives the CPU the interrupt that is due, if there is one, or asks for a stop when the CPU can take
// it. "woke" becomes true if it was given.
static bool give_interrupt(Machine *machine, const HvStop *last, bool *woke)
{
    bool has_lapic = machine->hv.has_lapic;
    if (has_lapic) lapic_update(&machine->lapic, alarm_now());
    bool from_lapic = has_lapic && lapic_has_interrupt(&machine->lapic);
    bool from_pic = pic_has_interrupt(&machine->pic)
                 && (!has_lapic || lapic_lets_pic_through(&machine->lapic));
    if (!from_lapic && !from_pic) return true;
    if (!last->can_interrupt) return hv_stop_when_ready(&machine->hv);
    *woke = true; // an interrupt is what wakes a halted CPU
    return hv_interrupt(&machine->hv, from_pic ? pic_take_interrupt(&machine->pic)
                                               : lapic_take_interrupt(&machine->lapic));
}

// Waits here while the user wants a pause. The guest's clocks stop meanwhile, except the date, which
// the RTC takes from Windows. So the guest works on as if nothing had happened, and a system that
// looks at the RTC again sees the right date.
static bool wait_for_end_of_pause(Machine *machine)
{
    if (!machine->pause) return true;
    uint64_t clock;
    if (!hv_read_clock(&machine->hv, &clock)) return false;
    alarm_stop_time(true);
    while (machine->pause && !machine->close) alarm_wait(&machine->alarm);
    alarm_stop_time(false);
    return hv_write_clock(&machine->hv, clock);
}

MachineResult machine_run(Machine *machine, const HvStart *start, HvStop *last)
{
    Hypervisor *hv = &machine->hv;
    if (!(start ? hv_start_64bit(hv, start) : hv_start_bios(hv))) return MACHINE_FAILED;

    *last = (HvStop){0};
    bool halted = false;
    for (;;) {
        if (!wait_for_end_of_pause(machine)) return MACHINE_FAILED;
        if (machine->close) return MACHINE_CLOSED;
        if (machine->restart) {
            machine->restart = false;
            return MACHINE_RESTARTED;
        }
        update_serial(machine);
        update_keyboard(machine);
        update_disks(machine);
        update_power(machine);
        nat_update(&machine->nat);
        tcp_update(&machine->network.tcp, alarm_now()); // after the NAT, which gives it data
        update_network(machine);
        bool woke = false;
        if (!give_interrupt(machine, last, &woke)) return MACHINE_FAILED;
        if (woke) halted = false;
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
            uint32_t answer = bus_use_port(machine, last->port, last->size, last->is_write,
                                           last->value);
            if (!hv_finish_io(hv, last, answer)) return MACHINE_FAILED;
            if (machine->keyboard.restart) return MACHINE_RESTARTED;
            if (machine->power.is_off) return MACHINE_OFF;
            break;
        }
        case HV_STOP_HALT:
            // A halted CPU sleeps until an interrupt wakes it. With interrupts
            // disabled it would sleep forever: the guest is off.
            if (!last->can_interrupt) return MACHINE_OFF;
            halted = true;
            break;
        case HV_STOP_DEVICE: // bus_use_address or bus_use_port did it already
        case HV_STOP_READY:
        case HV_STOP_ASKED:
            break; // the work is at the top of the loop
        default:
            return MACHINE_CRASHED;
        }
    }
}
