#include "aml.h"

#include <string.h>

// The numbers of the language.
enum {
    NAME = 0x08,
    BYTE = 0x0A,
    WORD = 0x0B, // 2 bytes
    DWORD = 0x0C, // 4 bytes
    SCOPE = 0x10,
    BUFFER = 0x11,
    PACKAGE = 0x12,
    EXTENDED = 0x5B, // the next byte says what it is
    DEVICE = 0x82
};

// And of the list inside a buffer. The lowest bits of the first three are their size.
enum {
    IRQS = 0x22,
    PORTS = 0x47,
    END = 0x79,
    RANGE32 = 0x87, // with numbers of 4 bytes
    RANGE16 = 0x88
};

static void add(Aml *aml, const void *bytes, size_t size)
{
    if (size > aml->room - aml->size) {
        aml->is_full = true;
        return;
    }
    memcpy(aml->bytes + aml->size, bytes, size);
    aml->size += size;
}

static void add_byte(Aml *aml, uint8_t value)
{
    add(aml, &value, 1);
}

static void add_number(Aml *aml, uint32_t value, int size) // the lowest byte first
{
    add(aml, &value, size);
}

void aml_name(Aml *aml, const char *name)
{
    add_byte(aml, NAME);
    add(aml, name, 4);
}

void aml_number(Aml *aml, uint32_t value)
{
    int size = value <= 0xFF ? 1 : value <= 0xFFFF ? 2 : 4;
    add_byte(aml, size == 1 ? BYTE : size == 2 ? WORD : DWORD);
    add_number(aml, value, size);
}

void aml_pnp_id(Aml *aml, uint16_t kind)
{
    // "PNP" is squeezed into 2 bytes, 5 bits for each letter. Here the highest byte comes first.
    const uint8_t id[] = {DWORD, 0x41, 0xD0, (uint8_t)(kind >> 8), (uint8_t)kind};
    add(aml, id, sizeof(id));
}

// Each box says how long it is, but we only know that at the end. So we leave 2 bytes free.
static size_t open_box(Aml *aml)
{
    size_t box = aml->size;
    add_number(aml, 0, 2);
    return box;
}

void aml_close(Aml *aml, size_t box)
{
    if (aml->is_full) return;
    // The length counts its own 2 bytes. The first one has the lowest 4 bits, and says in its
    // highest 2 bits that one more byte follows.
    size_t length = aml->size - box;
    if (length > 0xFFF) {
        aml->is_full = true;
        return;
    }
    aml->bytes[box] = (uint8_t)(1 << 6 | (length & 0xF));
    aml->bytes[box + 1] = (uint8_t)(length >> 4);
}

size_t aml_open_scope(Aml *aml, const char *name)
{
    add_byte(aml, SCOPE);
    size_t box = open_box(aml);
    add(aml, name, strlen(name));
    return box;
}

size_t aml_open_device(Aml *aml, const char *name)
{
    add_byte(aml, EXTENDED);
    add_byte(aml, DEVICE);
    size_t box = open_box(aml);
    add(aml, name, 4);
    return box;
}

size_t aml_open_package(Aml *aml, uint8_t count)
{
    add_byte(aml, PACKAGE);
    size_t box = open_box(aml);
    add_byte(aml, count);
    return box;
}

#define BUFFER_START 5 // the length of the box (2), and the size of the content (3)

size_t aml_open_buffer(Aml *aml)
{
    add_byte(aml, BUFFER);
    size_t box = open_box(aml);
    add_byte(aml, WORD);
    add_number(aml, 0, 2); // the size of the content. It comes later, too
    return box;
}

void aml_close_buffer(Aml *aml, size_t box)
{
    add_byte(aml, END);
    add_byte(aml, 0); // instead of a checksum
    if (aml->is_full) return;
    uint16_t size = (uint16_t)(aml->size - box - BUFFER_START);
    memcpy(aml->bytes + box + 3, &size, sizeof(size));
    aml_close(aml, box);
}

void aml_uses_ports(Aml *aml, uint16_t first, uint8_t count)
{
    if (!count) return;
    add_byte(aml, PORTS);
    add_byte(aml, 1); // the device looks at all 16 bits of the port's number
    add_number(aml, first, 2); // the lowest and the highest place where it can be
    add_number(aml, first, 2);
    add_byte(aml, 1); // only matters if it could move
    add_byte(aml, count);
}

void aml_uses_irq(Aml *aml, int irq)
{
    add_byte(aml, IRQS);
    add_number(aml, 1u << irq, 2); // one bit for each IRQ
}

void aml_offers(Aml *aml, AmlRange kind, uint32_t first, uint32_t last)
{
    // For ports, 3 means all of them, not only those that very old cards can use. For memory, 1
    // means that it can be written.
    static const uint8_t details[] = {[AML_MEMORY] = 1, [AML_PORTS] = 3, [AML_BUSES] = 0};
    int size = kind == AML_MEMORY ? 4 : 2;
    add_byte(aml, size == 4 ? RANGE32 : RANGE16);
    add_number(aml, 3 + 5 * size, 2); // how many bytes follow
    add_byte(aml, (uint8_t)kind);
    add_byte(aml, 0x0C); // neither end can move
    add_byte(aml, details[kind]);
    add_number(aml, 0, size); // any address is fine, not only multiples of something
    add_number(aml, first, size);
    add_number(aml, last, size);
    add_number(aml, 0, size); // the CPU and the bus use the same numbers
    add_number(aml, last - first + 1, size);
}
