// Numbers inside packets. They have their big end first, unlike in a PC: 0x0800 is the
// bytes 08 00.
#ifndef PACKET_H
#define PACKET_H

#include <stdint.h>

static inline uint16_t read16(const uint8_t *from)
{
    return (uint16_t)(from[0] << 8 | from[1]);
}

static inline uint32_t read32(const uint8_t *from)
{
    return (uint32_t)read16(from) << 16 | read16(from + 2);
}

static inline void write16(uint8_t *to, uint16_t value)
{
    to[0] = (uint8_t)(value >> 8);
    to[1] = (uint8_t)value;
}

static inline void write32(uint8_t *to, uint32_t value)
{
    write16(to, (uint16_t)(value >> 16));
    write16(to + 2, (uint16_t)value);
}

#endif
