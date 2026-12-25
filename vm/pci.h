// The PCI bus, where newer PCs keep most of their devices. Each device has a small table, its
// "configuration space" of 256 bytes, which says who made it, what kind of device it is and what
// it needs. The BIOS and the OS read these tables to find the devices, without guessing ports.
//
// A device can need memory addresses or ports. It doesn't choose them itself: each "BAR" (base
// address register) in its table says how much it needs, and the BIOS writes there where it
// gets it. So two devices never use the same addresses.
//
// It's plain C, so the tests can use it alone.
#ifndef PCI_H
#define PCI_H

#include <stdbool.h>
#include <stdint.h>

// The guest writes which table it wants, and the position in it, to the first port. Then it reads
// or writes that position through the other 4 ports.
#define PCI_ADDRESS_PORT 0xCF8
#define PCI_DATA_PORT 0xCFC
#define PCI_DATA_PORT_COUNT 4

#define PCI_MAX_FUNCTIONS 8
#define PCI_BARS 6

// Positions in each table.
#define PCI_VENDOR 0x00   // who made it: 2 bytes
#define PCI_DEVICE 0x02   // the maker's number for it: 2 bytes
#define PCI_COMMAND 0x04  // what it may do. See below
#define PCI_REVISION 0x08 // the version of the device
#define PCI_CLASS 0x09    // what kind of device: 3 bytes
#define PCI_HEADER 0x0E   // the kind of table. Bit 7: the device has more than one function
#define PCI_BAR0 0x10     // the first BAR. Each has 4 bytes
#define PCI_MAKER 0x2C    // who made the card around the chip, and their number for it: 2 bytes each
#define PCI_IRQ_LINE 0x3C // which IRQ the BIOS chose. Only the guest uses it
#define PCI_IRQ_PIN 0x3D  // 1 to 4: which of its 4 wires the device calls with. 0: none

// Bits of PCI_COMMAND. A device only answers at its ports and addresses if the guest allows it.
#define PCI_USES_PORTS 0x1
#define PCI_USES_MEMORY 0x2
#define PCI_MOVES_DATA 0x4 // it may use the memory itself, without the CPU (DMA)

// The last bits of a BAR say what it is. They never change.
#define PCI_BAR_PORTS 0x1
#define PCI_BAR_PREFETCH 0x8 // memory that works like RAM. The CPU may read it before it's needed

// The graphics card of QEMU and Bochs. Its program, vgabios-stdvga.bin, is made for these numbers.
#define PCI_VGA_VENDOR 0x1234
#define PCI_VGA_DEVICE 0x1111

// One device, or one part of a device, which PCI calls a "function". A chip with several parts
// has functions 0 to 7 at the same position on the bus.
typedef struct {
    uint8_t slot;     // its position on the bus, 0 to 31
    uint8_t function; // 0 to 7
    uint8_t table[256];
    uint32_t bar_sizes[PCI_BARS]; // in bytes, a power of 2. 0: this BAR isn't used
    bool is_power; // it's the power chip. See pci_add_power
    bool is_calling; // it wants the CPU now. See pci_calls
} PciFunction;

typedef struct {
    uint32_t address; // what the guest wrote to PCI_ADDRESS_PORT
    PciFunction functions[PCI_MAX_FUNCTIONS];
    int count;
} Pci;

// "kind" is the class, subclass and programming interface, in this order, in 3 bytes.
// Returns NULL if there's no room.
PciFunction *pci_add(Pci *pci, uint8_t slot, uint8_t function, uint16_t vendor, uint16_t device,
                     uint32_t kind);

// The function needs "size" bytes of memory, or ports if "bits" has PCI_BAR_PORTS.
void pci_add_bar(PciFunction *function, int bar, uint32_t size, uint8_t bits);

// What the PCI devices of a PC with an Intel 440FX chipset are, as in QEMU. Windows and ReactOS
// know them well. The graphics card comes in pci_add_vga, because not every PC has one.
// Returns the IDE function. One of its BARs has the ports of the bus master (see disk_dma.c),
// 8 for each cable.
#define PCI_IDE_DMA_BAR 4
#define PCI_IDE_DMA_PORT_COUNT 16
PciFunction *pci_add_chipset(Pci *pci);
PciFunction *pci_add_vga(Pci *pci, uint32_t pixels_size);
PciFunction *pci_add_power(Pci *pci); // see power.h

// A network card, with "size" bytes of memory addresses and some ports. It calls the CPU with its
// first wire.
#define PCI_NETWORK_SLOT 3
#define PCI_NETWORK_PORTS_BAR 2
PciFunction *pci_add_network(Pci *pci, uint16_t vendor, uint16_t device, uint8_t revision,
                             uint32_t size, uint32_t port_count);

// The disk controller for SATA disks (see ahci.h), with "size" bytes of memory addresses for its
// registers. The AHCI specification says that they are in BAR 5. It isn't in slot 4, because SeaBIOS
// and OVMF would give that one the network card's IRQ.
#define PCI_AHCI_SLOT 5
#define PCI_AHCI_BAR 5
PciFunction *pci_add_ahci(Pci *pci, uint32_t size);

// The IRQ that a function calls with, or 0 if it has none. Its wire goes to the ISA bridge, and
// the BIOS chose there which IRQ that means.
int pci_irq(const Pci *pci, const PciFunction *function);

// Looks which functions call now. Two of them can share an IRQ, and then it calls while at least
// one of them does. Returns the IRQs that belong to PCI, one bit for each, and "calling" gets those
// that call.
uint32_t pci_calls(const Pci *pci, uint32_t *calling);

// What a function's table says when the PC gets power: no addresses yet, and nothing allowed.
void pci_reset(Pci *pci);

void pci_write_address(Pci *pci, uint32_t value);
uint32_t pci_read_address(const Pci *pci);

// "offset" is the port minus PCI_DATA_PORT.
void pci_write(Pci *pci, uint16_t offset, uint8_t size, uint32_t value);
uint32_t pci_read(const Pci *pci, uint16_t offset, uint8_t size);

// Where the memory of this BAR is, or 0 if the guest can't use it now.
uint64_t pci_memory_address(const PciFunction *function, int bar);
// The same for a BAR of ports: its first port, or 0.
uint16_t pci_port_address(const PciFunction *function, int bar);
// The first port of the power chip, or 0. It has no BAR for them, but a setting of its own.
uint16_t pci_power_port(const PciFunction *power);

#endif
