// What is at the other end of the network card's cable. For the guest it's a small network
// with one other computer: the "gateway", the door to the rest of the world. Our program
// plays that part.
//
// Each computer has two addresses. The MAC belongs to the card, and only works inside one
// network. The IP works across the world, and is written like 10.0.2.2.
#ifndef NETWORK_H
#define NETWORK_H

#include <stddef.h>
#include <stdint.h>

// 10.0.2.2. Addresses that start with 10 are for private networks, so nobody on the internet
// has them. VirtualBox uses this one too. initramfs/init gives 10.0.2.15 to the guest.
#define GATEWAY_IP 0x0A000202

typedef struct {
    void *context; // passed to to_guest
    void (*to_guest)(void *context, const uint8_t *packet, size_t size);
} Network;

void network_init(Network *network, void *context,
                  void (*to_guest)(void *context, const uint8_t *packet, size_t size));

// The guest sent this packet. If it needs an answer, to_guest is called before this returns.
void network_handle(Network *network, const uint8_t *packet, size_t size);

// Adds up the bytes in a special way. Packets carry the result, to notice damage on the way.
// For a good packet that includes it, this returns 0.
uint16_t network_checksum(const uint8_t *bytes, size_t size);

#endif
