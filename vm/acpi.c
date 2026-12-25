// The guest finds the tables like this. Each arrow is an address:
//   RSDP -> RSDT -> FADT -> DSDT and FACS
// RSDP: where the list of tables is. The guest searches for it in the BIOS's memory.
// RSDT: the list of tables. Ours has only the FADT.
// FADT: the numbers of the power chip: its ports and its IRQ.
// DSDT: the devices, in a small language called AML. The guest has an interpreter for it.
// FACS: a few bytes that the BIOS and the system share. We only need it because it's required.
#include "acpi.h"
#include "aml.h"
#include "devices.h"
#include "pci.h"
#include "power.h"

#include <string.h>

// What SeaBIOS and OVMF choose for the slots 3 and 5. See pci_irq.
#define NETWORK_IRQ 11
#define AHCI_IRQ 10

#define TABLES_FILE "etc/acpi/tables"
#define RSDP_FILE "etc/acpi/rsdp"

#define HEADER_SIZE 36 // all tables except the RSDP and the FACS start with the same header
#define CHECKSUM 9     // its position in that header
#define FACS_SIZE 64
#define FACS_ALIGN 64  // its address must be a multiple of this
#define FADT_SIZE 116
#define RSDP_SIZE 20

// --- Orders for SeaBIOS ---
// Only SeaBIOS knows where in the memory there is room. So a table can't have the final addresses
// yet, nor its checksum. We give SeaBIOS a list of orders, and it finishes the tables.

#define MAX_ORDERS 10
#define NAME_SIZE 56

enum { COPY_FILE = 1, ADD_ADDRESS = 2, ADD_CHECKSUM = 3 };
enum { ANYWHERE = 1, BIOS_MEMORY = 2 }; // where COPY_FILE puts the file

typedef struct {
    uint32_t kind;
    union {
        struct {
            char file[NAME_SIZE];
            uint32_t align;
            uint8_t place;
        } copy;
        struct { // adds the address of file "to" to the number at "position"
            char file[NAME_SIZE];
            char to[NAME_SIZE];
            uint32_t position;
            uint8_t size;
        } address;
        struct {
            char file[NAME_SIZE];
            uint32_t position;
            uint32_t start; // the bytes that it's about
            uint32_t size;
        } checksum;
        uint8_t all[124];
    };
} Order;

typedef struct {
    Order list[MAX_ORDERS];
    int count;
} Orders;

static void order_copy(Orders *orders, const char *file, uint32_t align, uint8_t place)
{
    Order *order = &orders->list[orders->count++];
    order->kind = COPY_FILE;
    strcpy(order->copy.file, file);
    order->copy.align = align;
    order->copy.place = place;
}

// All our addresses lead to the file with the tables.
static void order_address(Orders *orders, const char *file, size_t position)
{
    Order *order = &orders->list[orders->count++];
    order->kind = ADD_ADDRESS;
    strcpy(order->address.file, file);
    strcpy(order->address.to, TABLES_FILE);
    order->address.position = (uint32_t)position;
    order->address.size = 4;
}

static void order_checksum(Orders *orders, const char *file, size_t position, size_t start,
                           size_t size)
{
    Order *order = &orders->list[orders->count++];
    order->kind = ADD_CHECKSUM;
    strcpy(order->checksum.file, file);
    order->checksum.position = (uint32_t)position;
    order->checksum.start = (uint32_t)start;
    order->checksum.size = (uint32_t)size;
}

// --- The devices ---

// A device on the main board, with the number that Microsoft gave to its kind. It has one or two
// groups of ports, and an IRQ.
static void add_old_device(Aml *aml, const char *name, uint16_t kind, uint16_t port, uint8_t ports,
                           uint16_t second_port, int irq)
{
    size_t device = aml_open_device(aml, name);
    aml_name(aml, "_HID"); // "hardware ID"
    aml_pnp_id(aml, kind);
    aml_name(aml, "_CRS"); // "current resource settings": what it uses
    size_t uses = aml_open_buffer(aml);
    aml_uses_ports(aml, port, ports);
    if (second_port) aml_uses_ports(aml, second_port, 1);
    aml_uses_irq(aml, irq);
    aml_close_buffer(aml, uses);
    aml_close(aml, device);
}

// Says which IRQ a PCI device has. The entry says: this slot with all its functions, the first wire
// (0), the IRQ directly (0), and which one.
static void add_pci_irq(Aml *aml, int slot, int irq)
{
    size_t entry = aml_open_package(aml, 4);
    aml_number(aml, slot << 16 | 0xFFFF);
    aml_number(aml, 0);
    aml_number(aml, 0);
    aml_number(aml, irq);
    aml_close(aml, entry);
}

static void add_pci_bus(Aml *aml, bool has_uefi)
{
    size_t bus = aml_open_device(aml, "PCI0");
    aml_name(aml, "_HID");
    aml_pnp_id(aml, 0x0A03);
    aml_name(aml, "_ADR"); // its address
    aml_number(aml, 0);
    // The ports and addresses that the PCI devices may get. 0xCF8 to 0xCFF are for the bus
    // itself.
    aml_name(aml, "_CRS");
    size_t uses = aml_open_buffer(aml);
    aml_offers(aml, AML_BUSES, 0, 0xFF);
    aml_uses_ports(aml, 0xCF8, 8);
    aml_offers(aml, AML_PORTS, 0, 0xCF7);
    aml_offers(aml, AML_PORTS, 0xD00, 0xFFFF);
    aml_offers(aml, AML_MEMORY, 0xA0000, 0xBFFFF);       // the old graphics card's memory
    // Where SeaBIOS puts the rest, or OVMF.
    aml_offers(aml, AML_MEMORY, has_uefi ? 0x80000000 : 0xE0000000, 0xFEBFFFFF);
    aml_close_buffer(aml, uses);
    // Only a PC with a UEFI has the AHCI controller. See bios_load.
    aml_name(aml, "_PRT");
    size_t irqs = aml_open_package(aml, has_uefi ? 2 : 1);
    add_pci_irq(aml, PCI_NETWORK_SLOT, NETWORK_IRQ);
    if (has_uefi) add_pci_irq(aml, PCI_AHCI_SLOT, AHCI_IRQ);
    aml_close(aml, irqs);

    // The chip with the parts of older PCs. It's in slot 1, function 0 of the bus.
    size_t old = aml_open_device(aml, "ISA_");
    aml_name(aml, "_ADR");
    aml_number(aml, 0x00010000);
    // SeaBIOS only looks for a keyboard if it's here.
    add_old_device(aml, "KBD_", 0x0303, 0x60, 1, 0x64, IRQ_KEYBOARD);
    add_old_device(aml, "MOU_", 0x0F13, 0, 0, 0, IRQ_MOUSE); // it uses the keyboard's ports
    add_old_device(aml, "COM1", 0x0501, SERIAL_PORT, SERIAL_PORT_COUNT, 0, IRQ_SERIAL);
    add_old_device(aml, "RTC_", 0x0B00, RTC_PORT, RTC_PORT_COUNT, 0, IRQ_RTC);
    aml_close(aml, old);
    aml_close(aml, bus);
}

static void add_devices(Aml *aml, bool has_uefi)
{
    // What to write to the power chip to turn the PC off ("sleep state 5"). The first number is
    // the kind of sleep, for SLEEP_KIND in power.c. The second one is for a second chip.
    aml_name(aml, "_S5_");
    size_t off = aml_open_package(aml, 4);
    for (int i = 0; i < 4; i++) aml_number(aml, 0);
    aml_close(aml, off);

    size_t all = aml_open_scope(aml, "\\_SB_"); // "system bus": all devices are inside
    add_pci_bus(aml, has_uefi);
    aml_close(aml, all);
}

// --- The tables ---

static void put16(uint8_t *to, uint16_t value)
{
    memcpy(to, &value, sizeof(value));
}

static void put32(uint8_t *to, uint32_t value)
{
    memcpy(to, &value, sizeof(value));
}

static void write_header(uint8_t *table, const char *name, uint32_t size)
{
    memcpy(table, name, 4);
    put32(table + 4, size);
    table[8] = 1; // the version of the table. 1 is what Windows XP knows
    memcpy(table + 10, "KODAS KODVISOR", 14); // who made it, and for which PC
    put32(table + 24, 1);
    memcpy(table + 28, "KODV", 4); // and with what program
    put32(table + 32, 1);
}

static void write_fadt(uint8_t *fadt, uint32_t facs, uint32_t dsdt, uint16_t power_port)
{
    write_header(fadt, "FACP", FADT_SIZE); // the FADT's name is FACP, for old reasons
    put32(fadt + 36, facs);
    put32(fadt + 40, dsdt);
    put16(fadt + 46, IRQ_POWER);
    put32(fadt + 48, POWER_COMMAND_PORT);
    fadt[52] = POWER_USE_ACPI;
    fadt[53] = POWER_LEAVE_ACPI;
    put32(fadt + 56, power_port + POWER_EVENTS);
    put32(fadt + 64, power_port + POWER_CONTROL);
    put32(fadt + 76, power_port + POWER_TIMER);
    fadt[88] = 4; // the sizes of these three, in ports
    fadt[89] = 2;
    fadt[91] = 4;
    put16(fadt + 96, 0xFFFF); // our CPU has no deeper ways to rest than "hlt"
    put16(fadt + 98, 0xFFFF);
    // Bit 0: the instruction "wbinvd" works. Bit 2: "hlt" works. Bits 5 and 6: the chip has no
    // sleep button and no alarm clock. Bit 4 would say that it has no power button either.
    put32(fadt + 112, 0x65);
}

bool acpi_add_tables(Settings *settings, bool has_uefi)
{
    // One file has all the tables except the RSDP. An address in it is the position in the file,
    // and SeaBIOS adds where the file starts.
    static uint8_t tables[2048];
    memset(tables, 0, sizeof(tables));

    memcpy(tables, "FACS", 4); // it comes first, so its address is a multiple of 64
    put32(tables + 4, FACS_SIZE);

    const uint32_t dsdt = FACS_SIZE;
    Aml aml = {.bytes = tables + dsdt, .room = 1024, .size = HEADER_SIZE};
    add_devices(&aml, has_uefi);
    if (aml.is_full) return false;
    write_header(tables + dsdt, "DSDT", (uint32_t)aml.size);

    const uint32_t fadt = (dsdt + (uint32_t)aml.size + 15) & ~15u;
    write_fadt(tables + fadt, 0, dsdt, has_uefi ? POWER_PORT_UEFI : POWER_PORT);

    const uint32_t rsdt = (fadt + FADT_SIZE + 15) & ~15u;
    const uint32_t rsdt_size = HEADER_SIZE + 4;
    write_header(tables + rsdt, "RSDT", rsdt_size);
    put32(tables + rsdt + HEADER_SIZE, fadt);

    uint8_t rsdp[RSDP_SIZE] = "RSD PTR "; // with the space. Its checksum is at 8
    memcpy(rsdp + 9, "KODAS ", 6);
    put32(rsdp + 16, rsdt);

    // Every table's bytes must add up to 0, and the addresses change them. So those come first.
    static Orders orders;
    orders = (Orders){0};
    order_copy(&orders, TABLES_FILE, FACS_ALIGN, ANYWHERE);
    order_copy(&orders, RSDP_FILE, 16, BIOS_MEMORY);
    order_address(&orders, TABLES_FILE, fadt + 36);
    order_address(&orders, TABLES_FILE, fadt + 40);
    order_address(&orders, TABLES_FILE, rsdt + HEADER_SIZE);
    order_address(&orders, RSDP_FILE, 16);
    order_checksum(&orders, TABLES_FILE, dsdt + CHECKSUM, dsdt, aml.size);
    order_checksum(&orders, TABLES_FILE, fadt + CHECKSUM, fadt, FADT_SIZE);
    order_checksum(&orders, TABLES_FILE, rsdt + CHECKSUM, rsdt, rsdt_size);
    order_checksum(&orders, RSDP_FILE, 8, 0, RSDP_SIZE);

    return settings_add(settings, TABLES_FILE, tables, rsdt + rsdt_size)
        && settings_add(settings, RSDP_FILE, rsdp, sizeof(rsdp))
        && settings_add(settings, "etc/table-loader", orders.list,
                        orders.count * sizeof(Order));
}
