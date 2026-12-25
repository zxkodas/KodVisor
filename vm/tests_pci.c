// Tests the PCI bus without a hypervisor, the way a BIOS uses it. test.ps1 starts FreeDOS and
// KolibriOS, which need the BIOS to find the disks and the graphics card on it.
#include "pci.h"
#include "tests.h"

#include <stdio.h>
#include <string.h>

#define ENABLED 0x80000000u
#define PAM 0x59 // a setting of the host bridge: who may write the BIOS's memory

// Chooses a position in a table, as the guest does.
static void choose(Pci *pci, int slot, int function, int position)
{
    pci_write_address(pci, ENABLED | slot << 11 | function << 8 | (position & 0xFC));
}

static uint32_t read_at(Pci *pci, int slot, int function, int position, uint8_t size)
{
    choose(pci, slot, function, position);
    return pci_read(pci, position & 3, size);
}

static void write_at(Pci *pci, int slot, int function, int position, uint8_t size, uint32_t value)
{
    choose(pci, slot, function, position);
    pci_write(pci, position & 3, size, value);
}

// Looks at every position of the bus, and writes a line for each device that answers:
// "slot.function maker:device class". A function other than 0 is only there if function 0 says
// that the device has more.
static void list_devices(Pci *pci, char *list, size_t room)
{
    list[0] = 0;
    for (int slot = 0; slot < 32; slot++) {
        for (int function = 0; function < 8; function++) {
            uint32_t ids = read_at(pci, slot, function, PCI_VENDOR, 4);
            if ((ids & 0xFFFF) == 0xFFFF) {
                if (function == 0) break;
                continue;
            }
            uint32_t kind = read_at(pci, slot, function, 0x08, 4) >> 8;
            size_t used = strlen(list);
            snprintf(list + used, room - used, "%02X.%d %04X:%04X %06X\n", slot, function,
                     ids & 0xFFFF, ids >> 16, kind);
            bool has_more = read_at(pci, slot, 0, PCI_HEADER, 1) & 0x80;
            if (function == 0 && !has_more) break;
        }
    }
}

void test_pci(void)
{
    static Pci pci;
    PciFunction *ide = pci_add_chipset(&pci);
    PciFunction *power = pci_add_power(&pci);
    PciFunction *vga = pci_add_vga(&pci, 16 * 1024 * 1024);
    PciFunction *network = pci_add_network(&pci, 0x8086, 0x1004, 2, 0x20000, 8);
    char list[256];
    list_devices(&pci, list, sizeof(list));
    const char *expected = "00.0 8086:1237 060000\n" // host bridge
                           "01.0 8086:7000 060100\n" // ISA bridge
                           "01.1 8086:7010 010180\n" // the cables for disks
                           "01.3 8086:7113 068000\n" // power chip
                           "02.0 1234:1111 030000\n"  // graphics card
                           "03.0 8086:1004 020000\n"; // network card
    CHECK(strcmp(list, expected), 0);
    if (strcmp(list, expected) != 0) printf("The devices are:\n%s", list);

    // The address port keeps what the guest wrote, without the last 2 bits.
    pci_write_address(&pci, ENABLED | 0x1003);
    CHECK(pci_read_address(&pci), ENABLED | 0x1000);
    // Without bit 31, on another bus, or where there is nothing: all bits on.
    pci_write_address(&pci, 0);
    CHECK(pci_read(&pci, 0, 4), 0xFFFFFFFF);
    pci_write_address(&pci, ENABLED | 1 << 16);
    CHECK(pci_read(&pci, 0, 2), 0xFFFF);
    CHECK(read_at(&pci, 4, 0, PCI_VENDOR, 1), 0xFF);

    // The network card calls with its first wire. In slot 3, that's the third one of the bus, and
    // the ISA bridge knows which IRQ it has.
    CHECK(read_at(&pci, 3, 0, PCI_IRQ_PIN, 1), 1);
    CHECK(pci_irq(&pci, network), 0);
    write_at(&pci, 1, 0, 0x60, 4, 0x0B0A0980);
    CHECK(pci_irq(&pci, network), 10);
    write_at(&pci, 1, 0, 0x62, 1, 0x80); // leads nowhere
    CHECK(pci_irq(&pci, network), 0);
    CHECK(pci_irq(&pci, vga), 0); // it never calls

    // The AHCI controller in slot 5 has the first wire of the bus, so another IRQ. Its registers are
    // in BAR 5.
    PciFunction *ahci = pci_add_ahci(&pci, 0x1000);
    CHECK(read_at(&pci, 5, 0, PCI_REVISION, 4) >> 8, 0x010601);
    CHECK(read_at(&pci, 5, 0, PCI_IRQ_PIN, 1), 1);
    write_at(&pci, 1, 0, 0x60, 4, 0x0B0B0A0A); // what SeaBIOS and OVMF choose
    CHECK(pci_irq(&pci, ahci), 10);
    CHECK(pci_irq(&pci, network), 11);
    const int ahci_bar = PCI_BAR0 + PCI_AHCI_BAR * 4;
    write_at(&pci, 5, 0, ahci_bar, 4, 0xFFFFFFFF);
    CHECK(read_at(&pci, 5, 0, ahci_bar, 4), 0xFFFFF000);
    write_at(&pci, 5, 0, ahci_bar, 4, 0x80020000);
    CHECK(pci_memory_address(ahci, PCI_AHCI_BAR), 0);
    write_at(&pci, 5, 0, PCI_COMMAND, 2, PCI_USES_MEMORY);
    CHECK(pci_memory_address(ahci, PCI_AHCI_BAR), 0x80020000);

    // Each one calls with its own IRQ.
    uint32_t calling;
    CHECK(pci_calls(&pci, &calling), 1 << 10 | 1 << 11);
    CHECK(calling, 0);
    ahci->is_calling = true;
    pci_calls(&pci, &calling);
    CHECK(calling, 1 << 10);
    // If they share one, it calls until both are quiet.
    write_at(&pci, 1, 0, 0x60, 1, 11);
    network->is_calling = true;
    CHECK(pci_calls(&pci, &calling), 1 << 11);
    CHECK(calling, 1 << 11);
    ahci->is_calling = false;
    pci_calls(&pci, &calling);
    CHECK(calling, 1 << 11);
    network->is_calling = false;
    pci_calls(&pci, &calling);
    CHECK(calling, 0);
    // A wire that leads nowhere belongs to nobody.
    write_at(&pci, 1, 0, 0x60, 4, 0x80808080);
    CHECK(pci_calls(&pci, &calling), 0);

    // The BIOS asks how much memory the card needs: it writes all 1s, and the bits that stay 0
    // say the size. Bit 3 says that the memory works like RAM.
    write_at(&pci, 2, 0, PCI_BAR0, 4, 0xFFFFFFFF);
    CHECK(read_at(&pci, 2, 0, PCI_BAR0, 4), 0xFF000008);
    write_at(&pci, 2, 0, PCI_BAR0, 4, 0xFD123456); // only multiples of the size
    CHECK(read_at(&pci, 2, 0, PCI_BAR0, 4), 0xFD000008);
    write_at(&pci, 2, 0, PCI_BAR0 + 3, 1, 0xFC); // one byte of it
    CHECK(read_at(&pci, 2, 0, PCI_BAR0, 4), 0xFC000008);
    // A BAR that isn't used stays 0.
    write_at(&pci, 2, 0, PCI_BAR0 + 4, 4, 0xFFFFFFFF);
    CHECK(read_at(&pci, 2, 0, PCI_BAR0 + 4, 4), 0);

    // The memory is only there when the guest allows it.
    CHECK(pci_memory_address(vga, 0), 0);
    write_at(&pci, 2, 0, PCI_COMMAND, 2, PCI_USES_PORTS | PCI_USES_MEMORY | 0x100);
    CHECK(read_at(&pci, 2, 0, PCI_COMMAND, 2), PCI_USES_PORTS | PCI_USES_MEMORY);
    CHECK(pci_memory_address(vga, 0), 0xFC000000);

    // The bus master of the disks' chip needs 16 ports. Bit 0 says that they're ports.
    const int dma_bar = PCI_BAR0 + PCI_IDE_DMA_BAR * 4;
    write_at(&pci, 1, 1, dma_bar, 4, 0xFFFFFFFF);
    CHECK(read_at(&pci, 1, 1, dma_bar, 4), 0xFFFFFFF1);
    write_at(&pci, 1, 1, dma_bar, 4, 0xC000);
    CHECK(pci_port_address(ide, PCI_IDE_DMA_BAR), 0); // the guest doesn't allow them yet
    write_at(&pci, 1, 1, PCI_COMMAND, 2, PCI_USES_PORTS);
    CHECK(pci_port_address(ide, PCI_IDE_DMA_BAR), 0xC000);

    // What the device is can't change. Its own settings and the IRQ can.
    write_at(&pci, 2, 0, PCI_VENDOR, 4, 0);
    CHECK(read_at(&pci, 2, 0, PCI_VENDOR, 4), 0x11111234);
    write_at(&pci, 2, 0, PCI_IRQ_LINE, 1, 11);
    CHECK(read_at(&pci, 2, 0, PCI_IRQ_LINE, 1), 11);
    write_at(&pci, 0, 0, PAM, 1, 0x33);
    CHECK(read_at(&pci, 0, 0, 0x58, 4), 0x3300);
    write_at(&pci, 0, 0, 0x5A, 2, 0x3311); // through the 3rd data port, 2 bytes
    CHECK(read_at(&pci, 0, 0, 0x58, 4), 0x33113300);

    // The power chip's ports only answer if the BIOS allows it, in a setting of the chip.
    write_at(&pci, 1, 3, 0x40, 4, 0x601);
    CHECK(pci_power_port(power), 0);
    write_at(&pci, 1, 3, 0x80, 1, 1);
    CHECK(pci_power_port(power), 0x600);
    CHECK(read_at(&pci, 1, 3, 0x58, 4), 0x02000000); // SeaBIOS must not wait for SMM

    // A restart forgets what the guest wrote.
    pci_reset(&pci);
    CHECK(read_at(&pci, 2, 0, PCI_BAR0, 4), 0x8);
    CHECK(read_at(&pci, 2, 0, PCI_COMMAND, 2), 0);
    CHECK(pci_memory_address(vga, 0), 0);
    CHECK(pci_power_port(power), 0);
    CHECK(read_at(&pci, 1, 3, 0x58, 4), 0x02000000);
    CHECK(read_at(&pci, 2, 0, PCI_IRQ_LINE, 1), 0);
    CHECK(read_at(&pci, 0, 0, 0x58, 4), 0);
    CHECK(read_at(&pci, 2, 0, PCI_VENDOR, 4), 0x11111234);
}
