#include "pci.h"

#include <string.h>

#define ENABLED 0x80000000u // bit 31 of the address: the next data is for a table
#define BAR_END (PCI_BAR0 + PCI_BARS * 4)
#define OWN_SETTINGS 0x40 // from here on, each device has its own settings

// Numbers that PCI gave to the makers, and that they gave to their devices.
#define INTEL 0x8086
#define HOST_BRIDGE 0x1237 // the 440FX, which connects the CPU, the memory and the bus
#define ISA_BRIDGE 0x7000  // the PIIX3, a chip with the parts of older PCs
#define IDE 0x7010         // its second function: the two cables for disks
#define AHCI 0x2922        // the disk controller of the ICH9, a newer chip. QEMU has the same one
#define POWER 0x7113       // from the newer PIIX4, because the PIIX3 has no ACPI

#define ISA_SLOT 1
#define IRQ_CHOICES 0x60 // 4 settings of the ISA bridge: the IRQ for each wire of the bus

// Settings of the power chip.
#define POWER_ADDRESS 0x40 // its first port
#define SMM_IS_READY 0x5B  // bit 1. See pci_add_power
#define POWER_ENABLED 0x80 // bit 0: it answers at its ports

static void write16(uint8_t *at, uint16_t value)
{
    memcpy(at, &value, sizeof(value));
}

static uint32_t read32(const uint8_t *at)
{
    uint32_t value;
    memcpy(&value, at, sizeof(value));
    return value;
}

// The last bits of a BAR, which say what it is.
static uint8_t bar_bits(const uint8_t *bar)
{
    return bar[0] & (bar[0] & PCI_BAR_PORTS ? 0x3 : 0xF);
}

PciFunction *pci_add(Pci *pci, uint8_t slot, uint8_t function, uint16_t vendor, uint16_t device,
                     uint32_t kind)
{
    if (pci->count == PCI_MAX_FUNCTIONS) return NULL;
    PciFunction *added = &pci->functions[pci->count++];
    *added = (PciFunction){.slot = slot, .function = function};
    write16(added->table + PCI_VENDOR, vendor);
    write16(added->table + PCI_DEVICE, device);
    added->table[PCI_CLASS] = (uint8_t)kind;
    added->table[PCI_CLASS + 1] = (uint8_t)(kind >> 8);
    added->table[PCI_CLASS + 2] = (uint8_t)(kind >> 16);
    return added;
}

void pci_add_bar(PciFunction *function, int bar, uint32_t size, uint8_t bits)
{
    function->bar_sizes[bar] = size;
    function->table[PCI_BAR0 + bar * 4] = bits;
}

PciFunction *pci_add_chipset(Pci *pci)
{
    pci_add(pci, 0, 0, INTEL, HOST_BRIDGE, 0x060000); // class 6: bridge. 0: to the CPU
    PciFunction *isa = pci_add(pci, 1, 0, INTEL, ISA_BRIDGE, 0x060100); // 1: to the old devices
    isa->table[PCI_HEADER] = 0x80; // so the guest looks for function 1 too
    // Class 1: storage. Subclass 1: IDE. Bit 7 of the last byte: it has a "bus master", which
    // can move data itself. Its 16 ports are in BAR 4. ReactOS only looks at the second cable
    // if they're there. The other bits are 0: both cables keep their old ports and IRQs, so DOS
    // still finds them.
    PciFunction *ide = pci_add(pci, 1, 1, INTEL, IDE, 0x010180);
    pci_add_bar(ide, PCI_IDE_DMA_BAR, PCI_IDE_DMA_PORT_COUNT, PCI_BAR_PORTS);
    return ide;
}

PciFunction *pci_add_power(Pci *pci)
{
    // Class 6: bridge. Subclass 0x80: none of the usual ones.
    PciFunction *power = pci_add(pci, 1, 3, INTEL, POWER, 0x068000);
    if (!power) return NULL;
    power->is_power = true;
    // SMM is a hidden mode of the CPU for the BIOS. The hypervisor doesn't have it. SeaBIOS would
    // prepare it and wait forever for an answer, unless this bit says that it's done already.
    // QEMU does the same.
    power->table[SMM_IS_READY] = 0x02;
    return power;
}

PciFunction *pci_add_vga(Pci *pci, uint32_t pixels_size)
{
    // Class 3: display. Subclass 0: VGA.
    PciFunction *vga = pci_add(pci, 2, 0, PCI_VGA_VENDOR, PCI_VGA_DEVICE, 0x030000);
    if (vga) pci_add_bar(vga, 0, pixels_size, PCI_BAR_PREFETCH);
    return vga;
}

PciFunction *pci_add_network(Pci *pci, uint16_t vendor, uint16_t device, uint8_t revision,
                             uint32_t size, uint32_t port_count)
{
    // Class 2: network. Subclass 0: Ethernet, the usual kind with a cable.
    PciFunction *card = pci_add(pci, PCI_NETWORK_SLOT, 0, vendor, device, 0x020000);
    if (!card) return NULL;
    pci_add_bar(card, 0, size, 0);
    pci_add_bar(card, PCI_NETWORK_PORTS_BAR, port_count, PCI_BAR_PORTS);
    card->table[PCI_REVISION] = revision;
    write16(card->table + PCI_MAKER, vendor);
    write16(card->table + PCI_MAKER + 2, device);
    card->table[PCI_IRQ_PIN] = 1;
    return card;
}

PciFunction *pci_add_ahci(Pci *pci, uint32_t size)
{
    // Class 1: storage. Subclass 6: SATA. The last byte: it speaks AHCI. Systems choose their
    // driver by these three, not by the maker.
    PciFunction *ahci = pci_add(pci, PCI_AHCI_SLOT, 0, INTEL, AHCI, 0x010601);
    if (!ahci) return NULL;
    pci_add_bar(ahci, PCI_AHCI_BAR, size, 0);
    ahci->table[PCI_IRQ_PIN] = 1;
    return ahci;
}

int pci_irq(const Pci *pci, const PciFunction *function)
{
    int pin = function->table[PCI_IRQ_PIN];
    if (!pin) return 0;
    // The bus has 4 wires. Each slot has them in another order, so not all cards share the first.
    int wire = (pin - 1 + function->slot - 1) & 3;
    for (int i = 0; i < pci->count; i++) {
        const PciFunction *isa = &pci->functions[i];
        if (isa->slot != ISA_SLOT || isa->function != 0) continue;
        uint8_t choice = isa->table[IRQ_CHOICES + wire];
        return choice & 0x80 ? 0 : choice & 0xF; // bit 7: the wire leads nowhere
    }
    return 0;
}

uint32_t pci_calls(const Pci *pci, uint32_t *calling)
{
    uint32_t used = 0;
    *calling = 0;
    for (int i = 0; i < pci->count; i++) {
        int irq = pci_irq(pci, &pci->functions[i]);
        if (!irq) continue; // it never calls, or the BIOS hasn't chosen its IRQ yet
        used |= 1u << irq;
        if (pci->functions[i].is_calling) *calling |= 1u << irq;
    }
    return used;
}

void pci_reset(Pci *pci)
{
    pci->address = 0;
    for (int i = 0; i < pci->count; i++) {
        PciFunction *function = &pci->functions[i];
        function->table[PCI_COMMAND] = 0;
        // The BAR bits that say what it is stay. The address goes.
        for (int bar = 0; bar < PCI_BARS; bar++) {
            uint8_t *at = function->table + PCI_BAR0 + bar * 4;
            uint8_t bits = bar_bits(at);
            memset(at, 0, 4);
            at[0] = bits;
        }
        function->table[PCI_IRQ_LINE] = 0;
        memset(function->table + OWN_SETTINGS, 0, sizeof(function->table) - OWN_SETTINGS);
        if (function->is_power) function->table[SMM_IS_READY] = 0x02;
    }
}

void pci_write_address(Pci *pci, uint32_t value)
{
    pci->address = value & 0x80FFFFFC; // the last 2 bits are always 0: positions come in fours
}

uint32_t pci_read_address(const Pci *pci)
{
    return pci->address;
}

// The function that the address chooses, or NULL. We have only one bus, number 0.
static const PciFunction *chosen(const Pci *pci)
{
    uint32_t address = pci->address;
    if (!(address & ENABLED) || (address >> 16 & 0xFF) != 0) return NULL;
    uint8_t slot = address >> 11 & 31, function = address >> 8 & 7;
    for (int i = 0; i < pci->count; i++) {
        if (pci->functions[i].slot == slot && pci->functions[i].function == function) {
            return &pci->functions[i];
        }
    }
    return NULL;
}

// Only some bytes of a table can change. The rest says what the device is.
static void write_byte(PciFunction *function, uint8_t position, uint8_t value)
{
    uint8_t *table = function->table;
    if (position == PCI_COMMAND) {
        table[position] = value & (PCI_USES_PORTS | PCI_USES_MEMORY | PCI_MOVES_DATA);
    } else if (position >= PCI_BAR0 && position < BAR_END) {
        int bar = (position - PCI_BAR0) / 4;
        uint32_t size = function->bar_sizes[bar];
        if (!size) return; // an unused BAR stays 0, so the guest knows
        uint8_t *at = table + PCI_BAR0 + bar * 4;
        uint8_t bits = bar_bits(at);
        at[position % 4] = value;
        // The guest finds the size by writing all 1s and reading back. The bits that would be
        // inside the device's own range stay 0. So the address is always a multiple of the size.
        uint32_t address = read32(at) & ~(size - 1);
        address |= bits;
        memcpy(at, &address, sizeof(address));
    } else if (position == PCI_IRQ_LINE || position >= OWN_SETTINGS) {
        // The BIOS writes its IRQ choice here, and the chipset keeps settings from 0x40 on, such
        // as whether the BIOS's memory can be written (the "PAM" bytes of the host bridge).
        table[position] = value;
    }
}

void pci_write(Pci *pci, uint16_t offset, uint8_t size, uint32_t value)
{
    PciFunction *function = (PciFunction *)chosen(pci);
    if (!function) return; // nobody is there to hear it
    uint8_t position = (uint8_t)((pci->address & 0xFC) + offset);
    for (int i = 0; i < size; i++) {
        write_byte(function, (uint8_t)(position + i), (uint8_t)(value >> 8 * i));
    }
}

uint32_t pci_read(const Pci *pci, uint16_t offset, uint8_t size)
{
    const PciFunction *function = chosen(pci);
    // A place without a device answers with all bits on. Its maker would be 0xFFFF, which
    // isn't a real one, so the guest knows that nothing is there.
    if (!function) return size == 4 ? 0xFFFFFFFF : (1u << 8 * size) - 1;
    uint8_t position = (uint8_t)((pci->address & 0xFC) + offset);
    uint32_t answer = 0;
    for (int i = 0; i < size; i++) {
        answer |= (uint32_t)function->table[(uint8_t)(position + i)] << 8 * i;
    }
    return answer;
}

uint64_t pci_memory_address(const PciFunction *function, int bar)
{
    if (!(function->table[PCI_COMMAND] & PCI_USES_MEMORY)) return 0;
    return read32(function->table + PCI_BAR0 + bar * 4) & ~0xFu;
}

uint16_t pci_port_address(const PciFunction *function, int bar)
{
    if (!(function->table[PCI_COMMAND] & PCI_USES_PORTS)) return 0;
    return (uint16_t)(read32(function->table + PCI_BAR0 + bar * 4) & ~0x3u);
}

uint16_t pci_power_port(const PciFunction *power)
{
    if (!(power->table[POWER_ENABLED] & 1)) return 0;
    return (uint16_t)(read32(power->table + POWER_ADDRESS) & 0xFFC0); // a multiple of 64
}
