// Tests the power chip and the ACPI tables without a hypervisor. test.ps1 starts systems that
// use both to turn the PC off.
#include "acpi.h"
#include "devices.h"
#include "power.h"
#include "tests.h"

#include <string.h>

#define SECOND 1000000000ull
#define TIMER_SPEED 3579545
#define HALF_TIME 2343484437 // nanoseconds until the timer's highest bit changes

void test_power(void)
{
    static Power power;
    power_init(&power, 0);

    // The timer has 24 bits. It also works after days.
    CHECK(power_read(&power, POWER_TIMER, 4, SECOND), TIMER_SPEED);
    CHECK(power_read(&power, POWER_TIMER, 4, 1000000 * SECOND), 1000000ull * TIMER_SPEED & 0xFFFFFF);
    CHECK(power_read(&power, POWER_TIMER + 1, 1, SECOND), TIMER_SPEED >> 8 & 0xFF);

    // It says when its highest bit changes, but only calls if the guest wants that and uses ACPI.
    power_init(&power, 0);
    CHECK(power_read(&power, POWER_EVENTS, 2, HALF_TIME - 1000), 0);
    CHECK(power_read(&power, POWER_EVENTS, 2, HALF_TIME + 1000), 1);
    power_write(&power, POWER_EVENTS, 2, 1, HALF_TIME + 1000); // writing a 1 clears it
    CHECK(power_read(&power, POWER_EVENTS, 2, HALF_TIME + 1000), 0);
    CHECK(power_next_call(&power), PIT_NEVER);
    power_write(&power, POWER_EVENTS + 2, 2, 1, HALF_TIME + 1000);
    CHECK(power_next_call(&power), PIT_NEVER);
    power_write_command(&power, 0, POWER_USE_ACPI);
    CHECK(power_read(&power, POWER_CONTROL, 2, HALF_TIME + 1000), 1);
    uint64_t next = power_next_call(&power);
    CHECK(next / 1000, 2ull * HALF_TIME / 1000);
    CHECK(power_is_calling(&power, next - 1000), false);
    CHECK(power_is_calling(&power, next), true);
    CHECK(power_is_calling(&power, next), true); // until the guest clears it
    CHECK(power_next_call(&power), PIT_NEVER);
    power_write(&power, POWER_EVENTS, 4, 0x00010001, next); // both numbers at once
    CHECK(power_is_calling(&power, next), false);
    CHECK(power_read(&power, POWER_EVENTS, 4, next), 0x00010000);

    // The power button. The guest hears it only if it wants to, and until it clears the event.
    power_press_button(&power);
    CHECK(power_hears_button(&power), false);
    CHECK(power_is_calling(&power, next), false);
    power_write(&power, POWER_EVENTS + 2, 2, 0x0100, next);
    CHECK(power_hears_button(&power), true);
    CHECK(power_is_calling(&power, next), true);
    CHECK(power_read(&power, POWER_EVENTS, 2, next), 0x0100);
    power_write(&power, POWER_EVENTS, 2, 0x0100, next);
    CHECK(power_is_calling(&power, next), false);

    // Turning off. The guest can't turn ACPI off here.
    power_write(&power, POWER_CONTROL, 2, 0x1C00, next); // only chooses a kind of sleep
    CHECK(power.is_off, false);
    power_write(&power, POWER_CONTROL, 2, 0x2400, next); // a kind that we don't have
    CHECK(power.is_off, false);
    CHECK(power_read(&power, POWER_CONTROL, 2, next), 0x0401);
    power_write(&power, POWER_CONTROL, 2, 0x2000, next);
    CHECK(power.is_off, true);

    power_write_command(&power, 1, 0x55);
    CHECK(power_read_command(&power, 1), 0x55);
    power_write_command(&power, 0, POWER_LEAVE_ACPI);
    CHECK(power_read(&power, POWER_CONTROL, 2, next) & 1, 0);
}

static const SettingsFile *find_file(const Settings *settings, const char *name)
{
    for (int i = 0; i < settings->file_count; i++) {
        const char *its_name = (const char *)settings->list + 4 + i * SETTINGS_ENTRY_SIZE + 8;
        if (strcmp(name, its_name) == 0) return &settings->files[i];
    }
    return NULL;
}

static uint32_t read32(const uint8_t *at)
{
    uint32_t value;
    memcpy(&value, at, sizeof(value));
    return value;
}

static uint8_t sum(const uint8_t *bytes, size_t size)
{
    uint8_t total = 0;
    while (size--) total += *bytes++;
    return total;
}

#define ADDRESS 0x0FF00000 // where our fake SeaBIOS says that it put the tables

// Obeys the orders as SeaBIOS does, but leaves the files where they are.
static void obey(const Settings *settings, const SettingsFile *orders)
{
    CHECK(orders->size % 128, 0);
    for (const uint8_t *at = orders->bytes; at < orders->bytes + orders->size; at += 128) {
        const SettingsFile *file = find_file(settings, (const char *)at + 4);
        CHECK(file != NULL, true);
        if (!file) return;
        uint32_t position = read32(at + (read32(at) == 2 ? 116 : 60));
        if (read32(at) == 2) { // an address
            uint32_t value = read32(file->bytes + position) + ADDRESS;
            CHECK(at[120], 4);
            memcpy(file->bytes + position, &value, 4);
        } else if (read32(at) == 3) { // a checksum
            CHECK(read32(at + 64) + read32(at + 68) <= file->size, true);
            file->bytes[position] -= sum(file->bytes + read32(at + 64), read32(at + 68));
        }
    }
}

// Follows an address to a table, and checks the table's name and checksum.
static const uint8_t *follow(const SettingsFile *tables, const uint8_t *at, const char *name)
{
    uint32_t position = read32(at) - ADDRESS;
    CHECK(position < tables->size, true);
    if (position >= tables->size) return NULL;
    const uint8_t *table = tables->bytes + position;
    CHECK(memcmp(table, name, 4), 0);
    CHECK(position + read32(table + 4) <= tables->size, true);
    if (strcmp(name, "FACS") != 0) CHECK(sum(table, read32(table + 4)), 0);
    else CHECK(position % 64, 0);
    return table;
}

// Counts how often these bytes are in the tables of a PC with a BIOS or a UEFI.
static int count_in_tables(bool has_uefi, const char *bytes, size_t size)
{
    static Settings settings;
    int count = 0;
    CHECK(acpi_add_tables(&settings, has_uefi), true);
    const SettingsFile *tables = find_file(&settings, "etc/acpi/tables");
    for (size_t i = 0; tables && i + size <= tables->size; i++) {
        if (memcmp(tables->bytes + i, bytes, size) == 0) count++;
    }
    settings_destroy(&settings);
    return count;
}

// Which IRQ the PCI devices have. The AHCI controller is only there with a UEFI.
static void test_pci_irqs(void)
{
    // A list of 4 numbers: the slot in the upper half of the first one, and the IRQ at the end.
    static const char network[] = "\x12\x4E\x00\x04\x0C\xFF\xFF\x03\x00\x0A\0\x0A\0\x0A\x0B";
    static const char ahci[] = "\x12\x4E\x00\x04\x0C\xFF\xFF\x05\x00\x0A\0\x0A\0\x0A\x0A";
    CHECK(count_in_tables(false, network, sizeof(network) - 1), 1);
    CHECK(count_in_tables(false, ahci, sizeof(ahci) - 1), 0);
    CHECK(count_in_tables(true, network, sizeof(network) - 1), 1);
    CHECK(count_in_tables(true, ahci, sizeof(ahci) - 1), 1);
}

void test_acpi(void)
{
    test_pci_irqs();
    static Settings settings;
    CHECK(acpi_add_tables(&settings, false), true);
    const SettingsFile *orders = find_file(&settings, "etc/table-loader");
    const SettingsFile *rsdp = find_file(&settings, "etc/acpi/rsdp");
    const SettingsFile *tables = find_file(&settings, "etc/acpi/tables");
    CHECK(orders && rsdp && tables, true);
    if (!orders || !rsdp || !tables) return;
    obey(&settings, orders);

    // The guest's way through the tables.
    CHECK(memcmp(rsdp->bytes, "RSD PTR ", 8), 0);
    CHECK(sum(rsdp->bytes, 20), 0);
    const uint8_t *rsdt = follow(tables, rsdp->bytes + 16, "RSDT");
    const uint8_t *fadt = rsdt ? follow(tables, rsdt + 36, "FACP") : NULL;
    const uint8_t *facs = fadt ? follow(tables, fadt + 36, "FACS") : NULL;
    const uint8_t *dsdt = fadt ? follow(tables, fadt + 40, "DSDT") : NULL;
    if (facs && dsdt) {
        CHECK(fadt[46], IRQ_POWER);
        CHECK(read32(fadt + 64), POWER_PORT + POWER_CONTROL);
        CHECK(read32(fadt + 112) & 1 << 4, 0); // there is a power button
        // The first name is _S5_, with a list of 4 zeros: how to turn off.
        CHECK(memcmp(dsdt + 36, "\x08_S5_\x12\x4B\x00\x04\x0A\0\x0A\0\x0A\0\x0A\0", 17), 0);
        // The box with the devices comes next, and goes exactly to the end of the table.
        const uint8_t *box = dsdt + 36 + 17;
        CHECK(box[0], 0x10);
        CHECK((box[1] & 0xF) + (box[2] << 4), dsdt + read32(dsdt + 4) - (box + 1));
    }
    settings_destroy(&settings);
}
