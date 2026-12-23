// The ACPI tables: a description of the PC in the guest's memory. On a real PC, the maker of the
// BIOS writes them. They say how to turn the PC off, and which devices it has that can't be found
// on the PCI bus, such as the keyboard.
#ifndef ACPI_H
#define ACPI_H

#include "settings.h"

// Gives the tables to the BIOS, which copies them to the guest's memory. A UEFI puts some devices in
// other places, and the tables have to say where.
// Returns false if there's no room.
bool acpi_add_tables(Settings *settings, bool has_uefi);

#endif
