// Writes AML, the small language in which the ACPI tables describe the devices. It's made of
// names with values, and of boxes that contain more of them. acpi.c uses it.
#ifndef AML_H
#define AML_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *bytes;
    size_t room;
    size_t size;
    bool is_full; // something didn't fit, so the result is useless
} Aml;

// The start of a pair. Its value must follow. All names have 4 characters.
void aml_name(Aml *aml, const char *name);
void aml_number(Aml *aml, uint32_t value);
// A kind of device, such as "PNP0303", which is a keyboard. "kind" is the number at the end.
void aml_pnp_id(Aml *aml, uint16_t kind);

// Boxes. Give the result of "open" to "close", after writing what is inside.
size_t aml_open_scope(Aml *aml, const char *name); // a place that exists already
size_t aml_open_device(Aml *aml, const char *name);
size_t aml_open_package(Aml *aml, uint8_t count); // a list with this many values
void aml_close(Aml *aml, size_t box);

// A box with a list of what a device uses. The functions below write what is inside.
size_t aml_open_buffer(Aml *aml);
void aml_close_buffer(Aml *aml, size_t box);
void aml_uses_ports(Aml *aml, uint16_t first, uint8_t count); // nothing if count is 0
void aml_uses_irq(Aml *aml, int irq);

// A range that a bus can give to the devices on it.
typedef enum { AML_MEMORY = 0, AML_PORTS = 1, AML_BUSES = 2 } AmlRange;
void aml_offers(Aml *aml, AmlRange kind, uint32_t first, uint32_t last);

#endif
