#include "bus.h"

#include <time.h>
#include <windows.h>

void bus_lock(Machine *machine)
{
    AcquireSRWLockExclusive((SRWLOCK *)&machine->lock);
}

void bus_unlock(Machine *machine)
{
    ReleaseSRWLockExclusive((SRWLOCK *)&machine->lock);
}

void bus_lock_disks(Machine *machine)
{
    AcquireSRWLockExclusive((SRWLOCK *)&machine->disk_lock);
}

void bus_unlock_disks(Machine *machine)
{
    ReleaseSRWLockExclusive((SRWLOCK *)&machine->disk_lock);
}

static void use_screen_memory(Machine *machine, uint64_t address, uint8_t size, bool is_write,
                              uint64_t *value)
{
    uint32_t offset = (uint32_t)(address - VGA_ADDRESS);
    uint64_t answer = 0;
    bus_lock(machine);
    for (int i = 0; i < size; i++) { // the card uses one byte at a time
        if (is_write) vga_write_memory(&machine->vga, offset + i, (uint8_t)(*value >> 8 * i));
        else answer |= (uint64_t)vga_read_memory(&machine->vga, offset + i) << 8 * i;
    }
    bus_unlock(machine);
    if (!is_write) *value = answer;
}

static uint32_t use_screen_port(Machine *machine, uint16_t port, uint8_t size, bool is_write,
                                uint32_t written)
{
    uint32_t answer = 0;
    bus_lock(machine);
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
    bus_unlock(machine);
    return answer;
}

static uint8_t use_keyboard(Machine *machine, uint16_t port, bool is_write, uint8_t written)
{
    uint8_t answer = 0;
    bus_lock(machine);
    if (is_write) keyboard_chip_write(&machine->keyboard, port, written);
    else answer = keyboard_chip_read(&machine->keyboard, port);
    bus_unlock(machine);
    return answer;
}

// The registers of the AHCI controller. Returns false if the address isn't one of them.
static bool use_ahci(Machine *machine, uint64_t address, uint8_t size, bool is_write, uint64_t *value)
{
    uint64_t first = pci_memory_address(machine->ahci_function, PCI_AHCI_BAR);
    if (!first || address < first || address >= first + AHCI_SIZE) return false;
    uint32_t offset = (uint32_t)(address - first);
    bus_lock_disks(machine);
    if (!is_write) {
        *value = ahci_read(&machine->ahci, offset) >> 8 * (offset & 3);
        // Some registers are pairs, and a 64-bit guest may read both at once.
        if (size == 8) *value |= (uint64_t)ahci_read(&machine->ahci, offset + 4) << 32;
    } else if (size >= 4) { // the specification only allows whole registers
        ahci_write(&machine->ahci, offset, (uint32_t)*value);
        if (size == 8) ahci_write(&machine->ahci, offset + 4, (uint32_t)(*value >> 32));
    }
    bus_unlock_disks(machine);
    return true;
}

// Finds the device that owns a memory address. Returns false if there is none.
bool bus_use_address(void *context, uint64_t address, uint8_t size, bool is_write, uint64_t *value)
{
    Machine *machine = context;
    if (machine->has_screen && address >= VGA_ADDRESS && address < VGA_ADDRESS + VGA_SIZE) {
        use_screen_memory(machine, address, size, is_write, value);
        return true;
    }
    if (machine->hv.has_lapic && address >= LAPIC_ADDRESS && address < LAPIC_ADDRESS + LAPIC_SIZE) {
        uint32_t offset = (uint32_t)(address - LAPIC_ADDRESS);
        if (is_write) lapic_write(&machine->lapic, offset, (uint32_t)*value, alarm_now());
        else *value = lapic_read(&machine->lapic, offset, alarm_now());
        return true;
    }
    if (machine->has_uefi && address >= machine->hv.rom_address
        && address < machine->hv.rom_address + FLASH_SIZE) {
        uint32_t offset = (uint32_t)(address - machine->hv.rom_address);
        if (is_write) flash_write(&machine->flash, offset, size, *value);
        else *value = flash_read_status(&machine->flash);
        // The guest reads its bytes alone, which is fast. Only the status has to come from us.
        return hv_hide_rom(&machine->hv, flash_shows_status(&machine->flash) ? FLASH_SIZE : 0);
    }
    const PciFunction *network = machine->network_function;
    uint64_t card = network ? pci_memory_address(network, 0) : 0;
    if (card && address >= card && address < card + INTEL_CARD_SIZE) {
        uint32_t offset = (uint32_t)(address - card);
        if (is_write) intel_card_write(&machine->intel_card, offset, (uint32_t)*value);
        else *value = intel_card_read(&machine->intel_card, offset) >> 8 * (offset & 3);
        return true;
    }
    if (machine->ahci_function && use_ahci(machine, address, size, is_write, value)) return true;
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

static bool owns(uint16_t port, uint16_t first, uint16_t count)
{
    return port >= first && port < first + count;
}

// The date and time, in nanoseconds since 1970.
static uint64_t date_now(bool is_local)
{
    struct timespec now;
    timespec_get(&now, TIME_UTC);
    if (is_local) {
        // The RTC only understands UTC. So we take the date and hour of this time zone, and
        // find the moment when UTC shows the same.
        struct tm *date = localtime(&now.tv_sec);
        now.tv_sec = _mkgmtime(date);
    }
    return now.tv_sec * 1000000000ull + now.tv_nsec;
}

// After a write to a disk or its bus master, a move by DMA may be ready to happen.
static void run_dma(Machine *machine, Disk *disk)
{
    disk_dma_run(disk, machine->hv.memory, machine->hv.memory_size);
}

// The ports of the two cables for disks. Returns false if this port isn't one of them.
static bool use_disk(Machine *machine, uint16_t port, uint8_t size, bool is_write,
                     uint32_t written, uint32_t *answer)
{
    for (int i = 0; i < DISK_CABLES; i++) {
        Disk *disk = &machine->disks[i];
        uint16_t first = (uint16_t)(DISK_PORT - i * DISK_NEXT_CABLE);
        if (owns(port, first, DISK_PORT_COUNT)) {
            if (is_write) {
                disk_write(disk, port - first, size, written);
                run_dma(machine, disk);
            } else {
                *answer = disk_read(disk, port - first, size);
            }
            return true;
        }
        if (port == DISK_CONTROL_PORT - i * DISK_NEXT_CABLE) {
            if (is_write) disk_write_control(disk, (uint8_t)written);
            else *answer = disk_read_control(disk);
            return true;
        }
    }
    // The bus master's ports are where the BIOS put them, if the guest allows them.
    const PciFunction *ide = machine->ide_function;
    uint16_t dma_port = ide ? pci_port_address(ide, PCI_IDE_DMA_BAR) : 0;
    if (dma_port && owns(port, dma_port, PCI_IDE_DMA_PORT_COUNT)) {
        int cable = (port - dma_port) / DISK_DMA_PORT_COUNT;
        uint16_t offset = (port - dma_port) % DISK_DMA_PORT_COUNT;
        if (is_write) {
            disk_dma_write(&machine->disks[cable], offset, size, written);
            run_dma(machine, &machine->disks[cable]);
        } else {
            *answer = disk_dma_read(&machine->disks[cable], offset, size);
        }
        return true;
    }
    return false;
}

void bus_update_pci_calls(Machine *machine)
{
    if (machine->network_function) {
        machine->network_function->is_calling = intel_card_is_calling(&machine->intel_card);
    }
    if (machine->ahci_function) {
        machine->ahci_function->is_calling = ahci_is_calling(&machine->ahci);
    }
    // PCI devices call until the guest has done something about it, unlike the older ones, which
    // call once.
    uint32_t calling, used = pci_calls(&machine->pci, &calling);
    for (int irq = 0; irq < 16; irq++) {
        if (!(used >> irq & 1)) continue;
        if (calling >> irq & 1) pic_raise(&machine->pic, irq);
        else pic_cancel(&machine->pic, irq);
    }
}

void bus_pci_changed(Machine *machine)
{
    if (!machine->vga_function) return;
    // While the BIOS tries out the address, the pixels aren't there yet: the card only answers
    // when the guest allows it. If the address can't be used, they stay hidden, as on a real PC
    // with a wrong address. The guest then finds nothing there, but our program goes on.
    uint64_t address = pci_memory_address(machine->vga_function, 0);
    // To learn the size, a guest writes all 1s, and the address becomes the last 16 MiB under
    // 4 GiB, where the BIOS is. ReactOS does that while the card answers. The pixels must not
    // cover the BIOS or the RAM then: later, taking them away would take those away too.
    const Hypervisor *hv = &machine->hv;
    uint64_t end = address + hv->extra_size;
    if (address < hv->memory_size || (address < hv->rom_address + hv->rom_size
                                      && end > hv->rom_address)) {
        address = 0;
    }
    hv_move_memory(&machine->hv, address);
}

// The PCI tables. Only 4 bytes at once use the address port: 0xCF9, inside it, is another device.
static bool use_pci(Machine *machine, uint16_t port, uint8_t size, bool is_write,
                    uint32_t written, uint32_t *answer)
{
    if (port == PCI_ADDRESS_PORT && size == 4) {
        if (is_write) pci_write_address(&machine->pci, written);
        else *answer = pci_read_address(&machine->pci);
        return true;
    }
    if (!owns(port, PCI_DATA_PORT, PCI_DATA_PORT_COUNT)) return false;
    if (!is_write) {
        *answer = pci_read(&machine->pci, port - PCI_DATA_PORT, size);
        return true;
    }
    pci_write(&machine->pci, port - PCI_DATA_PORT, size, written);
    bus_pci_changed(machine);
    return true;
}

// The power chip's ports are where the BIOS put them. Returns false if this isn't one of them.
static bool use_power(Machine *machine, uint16_t port, uint8_t size, bool is_write,
                      uint32_t written, uint32_t *answer)
{
    Power *power = &machine->power;
    if (owns(port, POWER_COMMAND_PORT, POWER_COMMAND_PORT_COUNT)) {
        uint16_t offset = port - POWER_COMMAND_PORT;
        if (is_write) power_write_command(power, offset, (uint8_t)written);
        else *answer = power_read_command(power, offset);
        return true;
    }
    uint16_t first = pci_power_port(machine->power_function);
    if (!first || !owns(port, first, POWER_PORT_COUNT)) return false;
    if (is_write) power_write(power, port - first, size, written, alarm_now());
    else *answer = power_read(power, port - first, size, alarm_now());
    return true;
}

// The same for the ports of the network card.
static bool use_network(Machine *machine, uint16_t port, bool is_write, uint32_t written,
                        uint32_t *answer)
{
    const PciFunction *network = machine->network_function;
    uint16_t first = network ? pci_port_address(network, PCI_NETWORK_PORTS_BAR) : 0;
    if (!first || !owns(port, first, INTEL_CARD_PORT_COUNT)) return false;
    if (is_write) intel_card_write_port(&machine->intel_card, port - first, written);
    else *answer = intel_card_read_port(&machine->intel_card, port - first);
    return true;
}

// Finds the device that owns a port. Returns its answer if the guest is reading.
uint32_t bus_use_port(void *context, uint16_t port, uint8_t size, bool is_write, uint32_t written)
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
        if (!is_write) return rtc_read(&machine->rtc, offset, date_now(machine->has_local_time));
        rtc_write(&machine->rtc, offset, value);
        return 0;
    }
    if (port == KEYBOARD_DATA_PORT || port == KEYBOARD_COMMAND_PORT) {
        return use_keyboard(machine, port, is_write, value);
    }
    uint32_t pci_answer = 0;
    if (machine->has_bios && use_pci(machine, port, size, is_write, written, &pci_answer)) {
        return pci_answer;
    }
    uint32_t disk_answer = 0;
    if (machine->has_bios) {
        bus_lock_disks(machine);
        bool is_disk = use_disk(machine, port, size, is_write, written, &disk_answer);
        bus_unlock_disks(machine);
        if (is_disk) return disk_answer;
    }
    uint32_t power_answer = 0;
    if (machine->has_bios && use_power(machine, port, size, is_write, written, &power_answer)) {
        return power_answer;
    }
    uint32_t network_answer = 0;
    if (use_network(machine, port, is_write, written, &network_answer)) return network_answer;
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
    // No device here. Real PCs ignore the write, and answer reads with all bits on.
    return 0xFFFFFFFF;
}
