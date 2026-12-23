// Intel's network card 82543GC, "PRO/1000 T". Unlike the virtio card of netcard.h, it's a copy of a
// real one, so older systems like Windows XP and ReactOS already have a driver for it. PCs with a
// BIOS can have it, on the PCI bus.
// Intel's manual for this family: "PCI/PCI-X Family of Gigabit Ethernet Controllers Software
// Developer's Manual".
//
// Not here: cutting big packets into small ones for the guest ("segmentation offload"), VLANs, and
// the lists of who the card listens to. It gives the guest everything that comes, and that's right,
// because the guest is alone in its network.
#ifndef INTEL_CARD_H
#define INTEL_CARD_H

#include "intel_wires.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define INTEL_CARD_VENDOR 0x8086
#define INTEL_CARD_DEVICE 0x1004
#define INTEL_CARD_REVISION 2
#define INTEL_CARD_SIZE 0x20000 // bytes of memory addresses, for the card's registers

// The other way to the registers: the first 4 ports take the offset of one, and the next 4 are its
// value. ReactOS's driver gives up without them.
#define INTEL_CARD_PORT_COUNT 8

#define INTEL_CARD_MAX_PACKET 1514
#define INTEL_CARD_REGISTERS (0x6000 / 4) // the ones behind them don't do anything

typedef struct {
    uint8_t *memory; // the guest's RAM
    size_t memory_size;
    void *context; // passed to send
    void (*send)(void *context, const uint8_t *packet, size_t size);
    uint32_t port_offset; // the register that the ports use
    uint32_t registers[INTEL_CARD_REGISTERS];
    uint32_t reasons; // why the card calls. It goes on until the guest reads them
    uint32_t wanted;  // the reasons that the guest wants to hear about
    // The packet that the guest is sending. Its pieces can come in different places.
    uint8_t packet[INTEL_CARD_MAX_PACKET + 1]; // 1 more, to notice longer ones
    size_t packet_size;
    uint8_t sums[16]; // where the checksums go that we add for the guest. See fill_checksums
    uint8_t sums_wanted;
    Eeprom eeprom;
    Phy phy;
} IntelCard;

// "send" receives each packet that the guest sends. It may call intel_card_receive.
void intel_card_init(IntelCard *card, uint8_t *memory, size_t memory_size, const uint8_t *mac,
                     void *context, void (*send)(void *context, const uint8_t *packet, size_t size));

// "offset" counts from the start of the card's addresses. The registers have 4 bytes.
uint32_t intel_card_read(IntelCard *card, uint32_t offset);
void intel_card_write(IntelCard *card, uint32_t offset, uint32_t value);

// The same through the ports. "port" counts from the first one.
uint32_t intel_card_read_port(IntelCard *card, uint16_t port);
void intel_card_write_port(IntelCard *card, uint16_t port, uint32_t value);

// A packet arrives. If the guest has no room for it, it's lost and this returns false.
bool intel_card_receive(IntelCard *card, const uint8_t *packet, size_t size);

// Does the card call the CPU now?
bool intel_card_is_calling(const IntelCard *card);

#endif
